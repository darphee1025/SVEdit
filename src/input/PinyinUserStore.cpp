#include "input/PinyinUserStore.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QTimer>
#include <QUuid>

#include <algorithm>
#include <cmath>

namespace svedit {
namespace {
constexpr int kMaxEntries = 10000;
constexpr int kMaxCount = 1000000000;
// 包含最多 2 万个删除版本以及跨文件提交日志的最坏情况。
constexpr int kMaxBytes = 32 * 1024 * 1024;
QString identity(const QString &word, const QString &pinyin) {
	return word + QLatin1Char('\t') + pinyin;
}
QString token() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
int sumCount(int a, int b) { return int(qMin<qint64>(kMaxCount, qint64(a) + b)); }
bool saveBytes(const QString &path, const QByteArray &bytes, QString *error) {
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
		*error = QStringLiteral("无法原子保存 %1: %2").arg(path, file.errorString());
		return false;
	}
	return true;
}
}

struct PinyinUserStore::Data {
	using Map = QHash<QString, Entry>;
	struct Snapshot {
		Map learned;
		Map imported;
		QString clearVersion;
		QString rankVersion;
		QHash<QString, QString> deleted;
		bool journal = false;
	};
	enum Kind { Learn, Import, Remove, Reset, Clear };
	struct Operation {
		Kind kind = Learn;
		Entry entry;
		QString clearVersion;
		QString rankVersion;
		QString entryVersion;
		QString version;
	};
	PinyinUserStore *owner;
	QTimer timer;
	QString path;
	Snapshot state;
	QVector<Operation> pending;
	QHash<QString, int> coalesced;
	quint64 revision = 1;
	quint64 commitSerial = 0;
	bool enabled = true;
	bool repair = false;

	explicit Data(PinyinUserStore *q) : owner(q) {
		timer.setSingleShot(true);
		timer.setInterval(1000);
		QObject::connect(&timer, &QTimer::timeout, q, [q] { q->flush(); });
	}
	bool fail(const QString &message, QString *error) const {
		if (error) *error = message;
		emit owner->errorOccurred(message);
		return false;
	}
	void notify() {
		++revision;
		emit owner->changed();
	}
	QString importsPath() const {
		return QFileInfo(path).dir().filePath(QStringLiteral("pinyin_imports.tsv"));
	}
	/// 旧版人工维护的用户词库：只由引擎只读追加，学习存储不得改写。
	QString legacyPath() const {
		return QFileInfo(path).dir().filePath(QStringLiteral("pinyin_user.tsv"));
	}
	static int size(const Snapshot &s) {
		int count = s.imported.size();
		for (auto it = s.learned.cbegin(); it != s.learned.cend(); ++it)
			if (!s.imported.contains(it.key())) ++count;
		return count;
	}
	static bool readBytes(const QString &path, QByteArray *bytes, QString *error) {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxBytes) {
			*error = QStringLiteral("无法读取或文件过大: %1 (%2)").arg(path, file.errorString());
			return false;
		}
		*bytes = file.read(kMaxBytes + 1);
		if (file.error() != QFile::NoError || bytes->size() > kMaxBytes) {
			*error = QStringLiteral("读取失败或文件过大: %1").arg(path);
			return false;
		}
		return true;
	}
	static bool parseTsv(const QByteArray &bytes, Map *result, QString *error) {
		const QString text = QString::fromUtf8(bytes);
		if (text.toUtf8() != bytes) {
			*error = QStringLiteral("用户词库不是有效 UTF-8");
			return false;
		}
		Map parsed;
		int rows = 0;
		const auto lines = text.split(QLatin1Char('\n'));
		for (QString line : lines) {
			if (line.endsWith(QLatin1Char('\r'))) line.chop(1);
			if (line.startsWith(QChar(0xfeff))) line.remove(0, 1);
			if (line.trimmed().isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
			const auto fields = line.split(QLatin1Char('\t'));
			bool ok = false;
			const int count = fields.size() == 3 ? fields.at(2).toInt(&ok) : -1;
			QString pinyin;
			if (++rows > kMaxEntries || line.size() > 4096 || fields.size() != 3 || !ok ||
				count < 0 || count > kMaxCount ||
				!PinyinUserStore::normalizeEntry(fields.at(0), fields.at(1), &pinyin)) {
				*error = QStringLiteral("无效用户词库行或超过 %1 条上限（第 %2 条）").arg(kMaxEntries).arg(rows);
				return false;
			}
			const Entry entry{fields.at(0), pinyin, count, 0, true};
			const QString id = identity(entry.word, entry.pinyin);
			if (!parsed.contains(id) || parsed.value(id).count < count) parsed.insert(id, entry);
		}
		*result = parsed;
		return true;
	}
	static QByteArray tsv(const Map &map) {
		QStringList keys = map.keys();
		keys.sort();
		QByteArray bytes("# word\tpinyin\tfreq\n");
		for (const auto &id : keys) {
			const Entry &entry = map[id];
			bytes += entry.word.toUtf8() + '\t' + entry.pinyin.toUtf8() + '\t' +
				QByteArray::number(entry.count) + '\n';
		}
		return bytes;
	}
	static bool readSnapshot(const QString &path, const QString &userPath, Snapshot *result, QString *error) {
		Snapshot s;
		QJsonObject root;
		if (QFileInfo::exists(path)) {
			QByteArray bytes;
			if (!readBytes(path, &bytes, error)) return false;
			QJsonParseError parse;
			const auto document = QJsonDocument::fromJson(bytes, &parse);
			if (parse.error != QJsonParseError::NoError || !document.isObject()) {
				*error = QStringLiteral("学习文件损坏: %1").arg(path);
				return false;
			}
			root = document.object();
			if (root.value(QStringLiteral("version")).toInt() != 1 ||
				!root.value(QStringLiteral("clearVersion")).isString() ||
				!root.value(QStringLiteral("rankVersion")).isString() ||
				!root.value(QStringLiteral("entries")).isArray() ||
				!root.value(QStringLiteral("deleted")).isObject()) {
				*error = QStringLiteral("不支持或无效的学习文件格式");
				return false;
			}
			s.clearVersion = root.value(QStringLiteral("clearVersion")).toString();
			s.rankVersion = root.value(QStringLiteral("rankVersion")).toString();
			const auto array = root.value(QStringLiteral("entries")).toArray();
			const auto deleted = root.value(QStringLiteral("deleted")).toObject();
			if (array.size() > kMaxEntries || deleted.size() > 20000) {
				*error = QStringLiteral("学习文件超过记录上限");
				return false;
			}
			for (auto it = deleted.begin(); it != deleted.end(); ++it) {
				if (!it.value().isString() || it.key().size() > 1024 || it.value().toString().size() > 64) {
					*error = QStringLiteral("无效的删除版本");
					return false;
				}
				s.deleted.insert(it.key(), it.value().toString());
			}
			for (const auto &value : array) {
				const auto object = value.toObject();
				Entry entry;
				entry.word = object.value(QStringLiteral("word")).toString();
				const double count = object.value(QStringLiteral("count")).toDouble(-1);
				const double last = object.value(QStringLiteral("lastUsed")).toDouble(-1);
				if (!PinyinUserStore::normalizeEntry(entry.word, object.value(QStringLiteral("pinyin")).toString(), &entry.pinyin) ||
					count < 0 || count > kMaxCount || count != std::floor(count) ||
					last < 0 || last > 9007199254740991.0 || last != std::floor(last) ||
					!object.value(QStringLiteral("userWord")).isBool()) {
					*error = QStringLiteral("学习文件含无效词条");
					return false;
				}
				entry.count = int(count);
				entry.lastUsed = qint64(last);
				entry.userWord = object.value(QStringLiteral("userWord")).toBool();
				const QString id = identity(entry.word, entry.pinyin);
				if (s.learned.contains(id)) {
					*error = QStringLiteral("学习文件含重复词条");
					return false;
				}
				s.learned.insert(id, entry);
			}
		}
		// 导入文件与 JSON 之间的提交日志：崩溃或第二次原子写失败也不会出现半笔导入。
		if (root.contains(QStringLiteral("userDictionary"))) {
			if (!root.value(QStringLiteral("userDictionary")).isString()) {
				*error = QStringLiteral("无效的用户词库提交日志");
				return false;
			}
			if (!parseTsv(root.value(QStringLiteral("userDictionary")).toString().toUtf8(), &s.imported, error)) return false;
			s.journal = true;
		} else if (QFileInfo::exists(userPath)) {
			QByteArray bytes;
			if (!readBytes(userPath, &bytes, error) || !parseTsv(bytes, &s.imported, error)) return false;
		}
		if (size(s) > kMaxEntries) {
			*error = QStringLiteral("本地词条超过 %1 条上限").arg(kMaxEntries);
			return false;
		}
		*result = s;
		return true;
	}
	static QByteArray json(const Snapshot &s, bool journal) {
		QJsonObject root;
		root.insert(QStringLiteral("version"), 1);
		root.insert(QStringLiteral("clearVersion"), s.clearVersion);
		root.insert(QStringLiteral("rankVersion"), s.rankVersion);
		QJsonObject deleted;
		for (auto it = s.deleted.cbegin(); it != s.deleted.cend(); ++it) deleted.insert(it.key(), it.value());
		root.insert(QStringLiteral("deleted"), deleted);
		QJsonArray array;
		QStringList keys = s.learned.keys();
		keys.sort();
		for (const auto &id : keys) {
			const Entry &entry = s.learned[id];
			QJsonObject object;
			object.insert(QStringLiteral("word"), entry.word);
			object.insert(QStringLiteral("pinyin"), entry.pinyin);
			object.insert(QStringLiteral("count"), entry.count);
			object.insert(QStringLiteral("lastUsed"), double(entry.lastUsed));
			object.insert(QStringLiteral("userWord"), entry.userWord);
			array.append(object);
		}
		root.insert(QStringLiteral("entries"), array);
		if (journal) root.insert(QStringLiteral("userDictionary"), QString::fromUtf8(tsv(s.imported)));
		return QJsonDocument(root).toJson(QJsonDocument::Compact);
	}
	static bool apply(Snapshot &s, const Operation &op) {
		const QString id = identity(op.entry.word, op.entry.pinyin);
		if (op.kind == Clear) {
			s.learned.clear();
			s.clearVersion = op.version;
			s.rankVersion = op.version;
		} else if (op.kind == Reset) {
			for (auto it = s.learned.begin(); it != s.learned.end(); ++it) {
				it->count = 0;
				it->lastUsed = 0;
			}
			for (auto it = s.imported.begin(); it != s.imported.end(); ++it) it->count = 0;
			s.rankVersion = op.version;
		} else if (op.kind == Remove) {
			s.learned.remove(id);
			s.imported.remove(id);
			s.deleted.insert(id, op.version);
		} else {
			// 只合并增量，旧快照在删除/清空/重置以后不能恢复旧词或旧排序。
			if (op.clearVersion != s.clearVersion || op.rankVersion != s.rankVersion ||
				op.entryVersion != s.deleted.value(id)) return true;
			if (!s.learned.contains(id) && !s.imported.contains(id) && size(s) >= kMaxEntries) return false;
			if (op.kind == Import) {
				s.imported.insert(id, op.entry);
			} else {
				Entry entry = s.learned.value(id, Entry{op.entry.word, op.entry.pinyin, 0, 0, false});
				entry.count = sumCount(entry.count, op.entry.count);
				entry.lastUsed = qMax(entry.lastUsed, op.entry.lastUsed);
				entry.userWord = entry.userWord || op.entry.userWord;
				s.learned.insert(id, entry);
			}
		}
		return true;
	}
	Operation operation(Kind kind, const Entry &entry = Entry{}) const {
		Operation op;
		op.kind = kind;
		op.entry = entry;
		op.clearVersion = state.clearVersion;
		op.rankVersion = state.rankVersion;
		op.entryVersion = state.deleted.value(identity(entry.word, entry.pinyin));
		if (kind == Clear || kind == Reset || kind == Remove) op.version = token();
		return op;
	}
	bool enqueue(const Operation &op, QString *error = nullptr) {
		const QString id = identity(op.entry.word, op.entry.pinyin);
		const int existing = op.kind == Learn ? coalesced.value(id, -1) : -1;
		if (existing < 0 && pending.size() >= 30000)
			return fail(QStringLiteral("待保存学习操作过多，请稍后重试"), error);
		if (!apply(state, op)) return fail(QStringLiteral("本地学习已达 %1 条上限").arg(kMaxEntries), error);
		if (existing >= 0) {
			auto &entry = pending[existing].entry;
			entry.count = sumCount(entry.count, op.entry.count);
			entry.lastUsed = qMax(entry.lastUsed, op.entry.lastUsed);
			entry.userWord = entry.userWord || op.entry.userWord;
		} else {
			if (op.kind == Learn) coalesced.insert(id, pending.size());
			else coalesced.clear();
			pending.append(op);
		}
		if (!path.isEmpty()) timer.start();
		notify();
		return true;
	}
};

bool PinyinUserStore::normalizeEntry(const QString &word, const QString &pinyin, QString *normalized) {
	const auto characters = word.toUcs4();
	if (characters.isEmpty() || characters.size() > 64) return false;
	for (uint ch : characters) {
		if (!((ch >= 0x3400 && ch <= 0x4dbf) || (ch >= 0x4e00 && ch <= 0x9fff) ||
			(ch >= 0xf900 && ch <= 0xfaff) || (ch >= 0x20000 && ch <= 0x2fa1f) ||
			(ch >= 0x30000 && ch <= 0x323af))) return false;
	}
	QString canonical = pinyin.toLower();
	canonical.replace(QChar(0xfc), QLatin1Char('v'));
	canonical.replace(QLatin1Char('\''), QLatin1Char(' '));
	canonical = canonical.simplified();
	const auto syllables = canonical.split(QLatin1Char(' '));
	if (syllables.size() != characters.size()) return false;
	static const QSet<QString> valid = [] {
		const QString list = QStringLiteral(
			"a ai an ang ao ba bai ban bang bao bei ben beng bi bian biao bie bin bing bo bu "
			"ca cai can cang cao ce cen ceng cha chai chan chang chao che chen cheng chi chong chou chu chua chuai chuan chuang chui chun chuo ci cong cou cu cuan cui cun cuo "
			"da dai dan dang dao de dei den deng di dia dian diao die ding diu dong dou du duan dui dun duo "
			"e ei en eng er fa fan fang fei fen feng fo fou fu ga gai gan gang gao ge gei gen geng gong gou gu gua guai guan guang gui gun guo "
			"ha hai han hang hao he hei hen heng hm hng hong hou hu hua huai huan huang hui hun huo "
			"ji jia jian jiang jiao jie jin jing jiong jiu ju juan jue jun ka kai kan kang kao ke kei ken keng kong kou ku kua kuai kuan kuang kui kun kuo "
			"la lai lan lang lao le lei leng li lia lian liang liao lie lin ling liu lo long lou lu luan lun luo lv lve "
			"m ma mai man mang mao me mei men meng mi mian miao mie min ming miu mo mou mu "
			"n na nai nan nang nao ne nei nen neng ng ni nian niang niao nie nin ning niu nong nou nu nuan nun nuo nv nve "
			"o ou pa pai pan pang pao pei pen peng pi pian piao pie pin ping po pou pu "
			"qi qia qian qiang qiao qie qin qing qiong qiu qu quan que qun ran rang rao re ren reng ri rong rou ru ruan rui run ruo "
			"sa sai san sang sao se sen seng sha shai shan shang shao she shei shen sheng shi shou shu shua shuai shuan shuang shui shun shuo si song sou su suan sui sun suo "
			"ta tai tan tang tao te teng ti tian tiao tie ting tong tou tu tuan tui tun tuo "
			"wa wai wan wang wei wen weng wo wu xi xia xian xiang xiao xie xin xing xiong xiu xu xuan xue xun "
			"ya yan yang yao ye yi yin ying yo yong you yu yuan yue yun za zai zan zang zao ze zei zen zeng zha zhai zhan zhang zhao zhe zhei zhen zheng zhi zhong zhou zhu zhua zhuai zhuan zhuang zhui zhun zhuo zi zong zou zu zuan zui zun zuo");
		QSet<QString> result;
		for (const auto &syllable : list.split(QLatin1Char(' '))) result.insert(syllable);
		return result;
	}();
	for (const auto &syllable : syllables)
		if (!valid.contains(syllable)) return false;
	if (normalized) *normalized = canonical;
	return true;
}

PinyinUserStore::PinyinUserStore(QObject *parent) : QObject(parent), d(new Data(this)) {}
PinyinUserStore::~PinyinUserStore() {
	d->timer.stop();
	if (!d->pending.isEmpty() || d->repair) flush();
}
quint64 PinyinUserStore::revision() const { return d->revision; }
QVector<PinyinUserStore::Entry> PinyinUserStore::entries() const {
	Data::Map combined = d->state.imported;
	for (auto it = d->state.learned.cbegin(); it != d->state.learned.cend(); ++it) {
		Entry entry = it.value();
		if (combined.contains(it.key())) {
			entry.count = sumCount(entry.count, combined.value(it.key()).count);
			entry.userWord = true;
		}
		combined.insert(it.key(), entry);
	}
	QStringList keys = combined.keys();
	keys.sort();
	QVector<Entry> result;
	result.reserve(keys.size());
	for (const auto &id : keys) result.append(combined.value(id));
	return result;
}
void PinyinUserStore::setLearningEnabled(bool enabled) { d->enabled = enabled; }
bool PinyinUserStore::learningEnabled() const { return d->enabled; }

bool PinyinUserStore::load(const QString &path, QString *error) {
	if (error) error->clear();
	if (path.isEmpty()) return d->fail(QStringLiteral("学习文件路径为空"), error);
	if ((!d->pending.isEmpty() || d->repair) && !flush(error)) return false;
	const QString absolute = QFileInfo(path).absoluteFilePath();
	QLockFile lock(absolute + QStringLiteral(".lock"));
	if (!lock.tryLock(0)) return d->fail(QStringLiteral("学习文件锁不可用: %1").arg(absolute), error);
	Data::Snapshot state;
	QString message;
	const QFileInfo location(absolute);
	const QString imports = location.dir().filePath(QStringLiteral("pinyin_imports.tsv"));
	const QString legacy = location.dir().filePath(QStringLiteral("pinyin_user.tsv"));
	if (absolute == imports || absolute == legacy)
		return d->fail(QStringLiteral("学习 JSON 不能与用户词库 TSV 使用同一路径"), error);
	if (!Data::readSnapshot(absolute, imports, &state, &message)) return d->fail(message, error);
	d->path = absolute;
	d->state = state;
	d->repair = state.journal;
	if (d->repair) d->timer.start();
	lock.unlock();
	d->notify();
	return true;
}

bool PinyinUserStore::flush(QString *error) {
	if (error) error->clear();
	if (d->pending.isEmpty() && !d->repair) return true;
	if (d->path.isEmpty()) return d->fail(QStringLiteral("尚未指定学习文件路径"), error);
	QLockFile lock(d->path + QStringLiteral(".lock"));
	bool committed = false;
	auto failure = [&](const QString &message) {
		lock.unlock();
		d->timer.start();
		if (committed) d->notify();
		return d->fail(message, error);
	};
	if (!lock.tryLock(0)) return failure(QStringLiteral("学习文件正被其他实例使用或不可写: %1").arg(d->path));
	Data::Snapshot merged;
	QString message;
	if (!Data::readSnapshot(d->path, d->importsPath(), &merged, &message)) return failure(message);
	const QByteArray previousImports = Data::tsv(merged.imported);
	for (const auto &operation : d->pending) {
		if (!Data::apply(merged, operation)) return failure(QStringLiteral("合并后超过本地词条上限"));
	}
	if (merged.deleted.size() > 20000) {
		// 切换全局版本后才压缩墓碑，任意旧实例的增量仍会被拒绝。
		merged.clearVersion = token();
		merged.deleted.clear();
	}
	const QByteArray imports = Data::tsv(merged.imported);
	const bool journal = merged.journal || imports != previousImports;
	if (!saveBytes(d->path, Data::json(merged, journal), &message)) return failure(message);
	++d->commitSerial;
	// JSON 已提交：后面的 TSV/清理失败也绝不能重复应用计数增量。
	merged.journal = journal;
	d->state = merged;
	d->pending.clear();
	d->coalesced.clear();
	d->repair = journal;
	committed = true;
	if (journal) {
		if (!saveBytes(d->importsPath(), imports, &message)) return failure(message);
		if (!saveBytes(d->path, Data::json(merged, false), &message)) return failure(message);
		d->state.journal = false;
		d->repair = false;
	}
	d->timer.stop();
	lock.unlock();
	// 所有磁盘提交完成且解锁后发信号，槽中的新学习不会被本次 flush 吞掉。
	d->notify();
	return true;
}

void PinyinUserStore::learn(const QString &word, const QString &pinyin, bool userWord) {
	if (!d->enabled) return;
	QString normalized;
	if (!normalizeEntry(word, pinyin, &normalized)) {
		d->fail(QStringLiteral("学习词条必须为汉字且规范音节数与字数一致"), nullptr);
		return;
	}
	d->enqueue(d->operation(Data::Learn, Entry{word, normalized, 1, QDateTime::currentMSecsSinceEpoch(), userWord}));
}
bool PinyinUserStore::removeEntry(const QString &word, const QString &pinyin, QString *error) {
	if (error) error->clear();
	QString normalized;
	if (!normalizeEntry(word, pinyin, &normalized)) return d->fail(QStringLiteral("无效词条"), error);
	if (!d->enqueue(d->operation(Data::Remove, Entry{word, normalized, 0, 0, false}), error)) return false;
	return d->path.isEmpty() || flush(error);
}
bool PinyinUserStore::resetRanking(QString *error) {
	if (error) error->clear();
	if (!d->enqueue(d->operation(Data::Reset), error)) return false;
	return d->path.isEmpty() || flush(error);
}
bool PinyinUserStore::clearLearning(QString *error) {
	if (error) error->clear();
	if (!d->enqueue(d->operation(Data::Clear), error)) return false;
	return d->path.isEmpty() || flush(error);
}
bool PinyinUserStore::importTsv(const QString &path, QString *error) {
	if (error) error->clear();
	QByteArray bytes;
	Data::Map imported;
	QString message;
	if (!Data::readBytes(path, &bytes, &message) || !Data::parseTsv(bytes, &imported, &message))
		return d->fail(message, error);
	Data::Snapshot preview = d->state;
	QVector<Data::Operation> operations;
	for (auto it = imported.cbegin(); it != imported.cend(); ++it) {
		const auto op = d->operation(Data::Import, it.value());
		if (!Data::apply(preview, op)) return d->fail(QStringLiteral("导入后超过本地词条上限"), error);
		operations.append(op);
	}
	if (d->pending.size() + operations.size() > 30000)
		return d->fail(QStringLiteral("待保存操作过多，无法导入"), error);
	if (operations.isEmpty()) return true;
	// 全部验证后一次提交。持久化失败时保留旧导入内容，不留下半份新词库。
	const int previousPending = d->pending.size();
	const quint64 serial = d->commitSerial;
	d->pending += operations;
	d->coalesced.clear();
	if (d->path.isEmpty()) {
		d->state = preview;
		d->notify();
		return true;
	}
	if (flush(error)) return true;
	if (d->commitSerial != serial) {
		// JSON 日志已原子提交，导入已经生效；物化 TSV 的错误另由信号报告并重试。
		if (error) error->clear();
		return true;
	}
	d->pending.remove(previousPending, operations.size());
	d->coalesced.clear();
	if (d->pending.isEmpty() && !d->repair) d->timer.stop();
	return false;
}
bool PinyinUserStore::exportTsv(const QString &path, QString *error) const {
	if (error) error->clear();
	const QString absolute = QFileInfo(path).absoluteFilePath();
	if (path.isEmpty() || (!d->path.isEmpty() && (absolute == d->path
		|| absolute == d->importsPath() || absolute == d->legacyPath())))
		return d->fail(QStringLiteral("导出路径不能覆盖正在使用的学习文件或用户词库"), error);
	Data::Map map;
	for (const auto &entry : entries()) map.insert(identity(entry.word, entry.pinyin), entry);
	QString message;
	if (!saveBytes(absolute, Data::tsv(map), &message)) return d->fail(message, error);
	return true;
}

} // namespace svedit
