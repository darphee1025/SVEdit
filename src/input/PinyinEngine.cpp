#include "input/PinyinEngine.h"

#include "compat/QtCoreCompat.h"

#include <QByteArray>
#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>

#include <algorithm>
#include <cmath>
#include <functional>

namespace svedit {
namespace {
constexpr int kMaxQuery = 128;
constexpr int kShortTop = 256;
QString identity(const QString &word, const QString &pinyin) {
	return word + QLatin1Char('\t') + pinyin;
}
QString canonicalPinyin(QString pinyin) {
	pinyin = pinyin.toLower();
	pinyin.replace(QChar(0xfc), QLatin1Char('v'));
	pinyin.replace(QLatin1Char('\''), QLatin1Char(' '));
	return pinyin.simplified();
}
QString fuzzyKey(QString key) {
	key.replace(QStringLiteral("zh"), QStringLiteral("z"));
	key.replace(QStringLiteral("ch"), QStringLiteral("c"));
	key.replace(QStringLiteral("sh"), QStringLiteral("s"));
	key.replace(QLatin1Char('n'), QLatin1Char('l'));
	return key;
}
struct Query {
	QString key;
	QVector<int> ends;
	QSet<int> boundaries;
	bool complete = true;
	bool valid = true;
};
Query parseQuery(const QString &raw) {
	Query result;
	result.complete = raw.size() <= kMaxQuery;
	// 不截短成另一个完整查询：超过窗口仍可选前段，但不能当作全文补全。
	const int window = qMin(kMaxQuery, int(raw.size()));
	for (int i = 0; i < window; ++i) {
		QChar ch = raw.at(i).toLower();
		if (ch == QChar(0xfc)) ch = QLatin1Char('v');
		if (ch == QLatin1Char(' ') || ch == QLatin1Char('\'')) {
			if (!result.key.isEmpty()) {
				result.boundaries.insert(result.key.size());
				result.ends.last() = i + 1;
			}
		} else {
			if (result.key.size() >= kMaxQuery) {
				result.complete = false;
				break;
			}
			if (ch < QLatin1Char('a') || ch > QLatin1Char('z')) {
				result.valid = false;
				break;
			}
			result.key += ch;
			result.ends.append(i + 1);
		}
	}
	return result;
}
bool boundariesMatch(const PinyinEngine::Candidate &candidate, const Query &query, int length) {
	if (query.boundaries.isEmpty()) return true;
	QSet<int> syllableEnds;
	int offset = 0;
	for (const auto &syllable : candidate.pinyin.split(QLatin1Char(' '))) {
		offset += syllable.size();
		syllableEnds.insert(offset);
	}
	for (int boundary : query.boundaries) {
		if (boundary <= length && !syllableEnds.contains(boundary)) return false;
	}
	return true;
}
bool boundariesMatchRange(const PinyinEngine::Candidate &candidate, const Query &query, int start) {
	if (query.boundaries.isEmpty()) return true;
	QSet<int> syllableEnds;
	int offset = start;
	for (const auto &syllable : candidate.pinyin.split(QLatin1Char(' '))) {
		offset += syllable.size();
		syllableEnds.insert(offset);
	}
	for (int boundary : query.boundaries) {
		if (boundary > start && boundary <= start + candidate.key.size()
			&& !syllableEnds.contains(boundary)) return false;
	}
	return true;
}
// 小型 EDA 种子词只用于整句/简拼组合的相对排序；普通全拼查询不受影响。
double domainBoost(const QString &word) {
	static const QSet<QString> terms = {
		QStringLiteral("复位"), QStringLiteral("释放"), QStringLiteral("窗口"), QStringLiteral("时钟"),
		QStringLiteral("约束"), QStringLiteral("检查"), QStringLiteral("测试"), QStringLiteral("数据"),
		QStringLiteral("文件"), QStringLiteral("时序"), QStringLiteral("信号"), QStringLiteral("模块"),
		QStringLiteral("端口"), QStringLiteral("寄存器"), QStringLiteral("波形"), QStringLiteral("仿真"),
		QStringLiteral("综合"), QStringLiteral("断言"), QStringLiteral("覆盖"), QStringLiteral("验证"),
		QStringLiteral("设计"), QStringLiteral("实例"), QStringLiteral("参数"), QStringLiteral("接口"),
		QStringLiteral("逻辑"), QStringLiteral("组件"), QStringLiteral("函数"), QStringLiteral("任务"),
		QStringLiteral("性能"), QStringLiteral("错误"), QStringLiteral("警告"), QStringLiteral("信息"),
		QStringLiteral("问题"), QStringLiteral("需求"), QStringLiteral("增加"), QStringLiteral("删除"),
		QStringLiteral("修改"), QStringLiteral("选择"), QStringLiteral("确认"), QStringLiteral("取消"),
		QStringLiteral("开始"), QStringLiteral("结束"), QStringLiteral("完成"), QStringLiteral("运行"),
		QStringLiteral("编译"), QStringLiteral("驱动"), QStringLiteral("监视"), QStringLiteral("平台"),
		QStringLiteral("工具"), QStringLiteral("脚本"), QStringLiteral("文档"), QStringLiteral("说明"),
		QStringLiteral("工程"), QStringLiteral("实现"), QStringLiteral("要求"), QStringLiteral("目标"),
		QStringLiteral("计划"), QStringLiteral("注意"), QStringLiteral("理解"), QStringLiteral("使用"),
		QStringLiteral("支持"), QStringLiteral("包含"), QStringLiteral("默认"), QStringLiteral("启用"),
		QStringLiteral("禁用"), QStringLiteral("临时"), QStringLiteral("固定"), QStringLiteral("动态"),
		QStringLiteral("静态"), QStringLiteral("宽度"), QStringLiteral("深度"), QStringLiteral("长度"),
		QStringLiteral("编号"), QStringLiteral("名称"), QStringLiteral("类型"), QStringLiteral("数值"),
		QStringLiteral("数组"), QStringLiteral("中文"), QStringLiteral("输入"), QStringLiteral("输出"),
		QStringLiteral("拼音"), QStringLiteral("时间"), QStringLiteral("代码"), QStringLiteral("目录"),
		QStringLiteral("打开"), QStringLiteral("保存"), QStringLiteral("搜索"), QStringLiteral("替换"),
		QStringLiteral("设置"), QStringLiteral("注释")
	};
	return terms.contains(word) ? 3.5 : 0.0;
}
struct Ranked {
	PinyinEngine::Candidate candidate;
	int group = 0;
	double score = 0;
};
bool better(const Ranked &a, const Ranked &b) {
	if (a.group != b.group) return a.group < b.group;
	if (a.group == 1 && a.candidate.key.size() != b.candidate.key.size())
		return a.candidate.key.size() > b.candidate.key.size();
	if (a.score != b.score) return a.score > b.score;
	if (a.candidate.frequency != b.candidate.frequency) return a.candidate.frequency > b.candidate.frequency;
	if (a.candidate.word != b.candidate.word) return a.candidate.word < b.candidate.word;
	return a.candidate.pinyin < b.candidate.pinyin;
}
// 有界有序 top-N。绝大多数候选仅比较末项，不对整个前缀分组排序或保留全组。
class Top {
public:
	Top(int capacity, bool readings) : capacity(capacity), readings(readings) {}
	void add(const Ranked &entry) {
		// 末项也排不进的候选不可能改善已有的同词条目。
		if (rows.size() >= capacity && !better(entry, rows.constLast())) return;
		const QString id = readings ? identity(entry.candidate.word, entry.candidate.pinyin) : entry.candidate.word;
		if (ids.contains(id)) {
			for (int i = 0; i < rows.size(); ++i) {
				const auto &candidate = rows.at(i).candidate;
				if ((readings ? identity(candidate.word, candidate.pinyin) : candidate.word) == id) {
					if (!better(entry, rows.at(i))) return;
					rows.removeAt(i);
					break;
				}
			}
		}
		const auto position = std::lower_bound(rows.begin(), rows.end(), entry, better);
		rows.insert(position, entry);
		ids.insert(id);
		if (rows.size() > capacity) {
			const auto &removed = rows.last().candidate;
			ids.remove(readings ? identity(removed.word, removed.pinyin) : removed.word);
			rows.removeLast();
		}
	}
	QVector<Ranked> rows;
private:
	int capacity;
	bool readings;
	QSet<QString> ids;
};

constexpr char kIndexMagic[] = "SVEDITPI1";
constexpr quint32 kIndexVersion = 1;
constexpr quint32 kMaxIndexEntries = 2000000;
constexpr quint32 kMaxIndexItems = 5000000;
constexpr quint32 kMaxIndexStringBytes = 1024 * 1024;

QString indexCachePathForDictionary(const QString &dictionaryPath) {
	const QFileInfo info(dictionaryPath);
	if (!info.isFile())
		return QString();
	const QString adjacent = QDir(info.absolutePath()).filePath(info.completeBaseName() + QStringLiteral(".index"));
	if (QFileInfo::exists(adjacent))
		return adjacent;
	// 开发构建把缓存放在 build/resources/data；随包则与 TSV 相邻。
	const QString buildCandidate = QDir(QCoreApplication::applicationDirPath())
		.absoluteFilePath(QStringLiteral("../resources/data/") + info.completeBaseName() + QStringLiteral(".index"));
	return QFileInfo::exists(buildCandidate) ? buildCandidate : QString();
}

bool dictionaryFingerprint(const QString &path, qint64 *size, QByteArray *sha256, QString *errorText) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		if (errorText) *errorText = QStringLiteral("无法打开词库: %1").arg(path);
		return false;
	}
	if (size) *size = file.size();
	if (sha256) {
		QCryptographicHash hash(QCryptographicHash::Sha256);
		if (!hash.addData(&file)) {
			if (errorText) *errorText = QStringLiteral("无法读取词库: %1").arg(path);
			return false;
		}
		*sha256 = hash.result();
	}
	return true;
}

class IndexReader {
public:
	IndexReader(const QByteArray &data, QString *errorText) : m_data(data.constData()), m_size(data.size()), m_error(errorText) {}

	bool readU32(quint32 *value) {
		if (!require(4)) return false;
		const auto *p = reinterpret_cast<const unsigned char *>(m_data + m_pos);
		*value = (quint32(p[0]) << 24) | (quint32(p[1]) << 16) | (quint32(p[2]) << 8) | quint32(p[3]);
		m_pos += 4;
		return true;
	}
	bool readI32(qint32 *value) {
		quint32 raw = 0;
		if (!readU32(&raw)) return false;
		*value = static_cast<qint32>(raw);
		return true;
	}
	bool readU64(quint64 *value) {
		if (!require(8)) return false;
		const auto *p = reinterpret_cast<const unsigned char *>(m_data + m_pos);
		quint64 raw = 0;
		for (int i = 0; i < 8; ++i) raw = (raw << 8) | quint64(p[i]);
		*value = raw;
		m_pos += 8;
		return true;
	}
	bool readRaw(QByteArray *value, int maximum) {
		quint32 length = 0;
		if (!readU32(&length) || length > static_cast<quint32>(maximum) || !require(int(length))) return false;
		*value = QByteArray::fromRawData(m_data + m_pos, int(length));
		m_pos += int(length);
		return true;
	}
	bool readFixed(QByteArray *value, int size) {
		if (!require(size)) return false;
		*value = QByteArray::fromRawData(m_data + m_pos, size);
		m_pos += size;
		return true;
	}
	bool readString(QString *value) {
		QByteArray bytes;
		if (!readRaw(&bytes, int(kMaxIndexStringBytes))) return false;
		*value = QString::fromUtf8(bytes);
		return true;
	}
	bool readIntVector(QVector<int> *values, int maximumIndex) {
		quint32 count = 0;
		if (!readU32(&count) || count > kMaxIndexItems) return false;
		values->resize(int(count));
		for (int i = 0; i < values->size(); ++i) {
			quint32 index = 0;
			if (!readU32(&index) || index > static_cast<quint32>(maximumIndex)) return false;
			(*values)[i] = int(index);
		}
		return true;
	}
	bool readPairs(QVector<QPair<QString, int>> *pairs, int maximumIndex) {
		quint32 count = 0;
		if (!readU32(&count) || count > kMaxIndexItems) return false;
		pairs->resize(int(count));
		for (int i = 0; i < pairs->size(); ++i) {
			QString key;
			quint32 index = 0;
			if (!readString(&key) || !readU32(&index) || index > static_cast<quint32>(maximumIndex)) return false;
			(*pairs)[i] = qMakePair(key, int(index));
		}
		return true;
	}
	bool readHashVectors(QHash<QString, QVector<int>> *map, int maximumIndex) {
		quint32 count = 0;
		if (!readU32(&count) || count > 4096) return false;
		map->reserve(int(count));
		for (quint32 i = 0; i < count; ++i) {
			QString key;
			QVector<int> values;
			if (!readString(&key) || !readIntVector(&values, maximumIndex)) return false;
			map->insert(key, values);
		}
		return true;
	}
	bool readStringSet(QSet<QString> *set) {
		quint32 count = 0;
		if (!readU32(&count) || count > 4096) return false;
		set->reserve(int(count));
		for (quint32 i = 0; i < count; ++i) {
			QString value;
			if (!readString(&value)) return false;
			set->insert(value);
		}
		return true;
	}
	bool atEnd() const { return m_pos == m_size; }

private:
	bool require(int bytes) {
		if (bytes < 0 || m_pos > m_size - bytes) {
			if (m_error) *m_error = QStringLiteral("拼音索引缓存已截断");
			return false;
		}
		return true;
	}

	const char *m_data;
	int m_size;
	int m_pos = 0;
	QString *m_error;
};

void writeIndexString(QDataStream &out, const QString &value) {
	const QByteArray bytes = value.toUtf8();
	out << quint32(bytes.size());
	out.writeRawData(bytes.constData(), bytes.size());
}
void writeIndexIntVector(QDataStream &out, const QVector<int> &values) {
	out << quint32(values.size());
	for (int value : values) out << quint32(value);
}
void writeIndexPairs(QDataStream &out, const QVector<QPair<QString, int>> &pairs) {
	out << quint32(pairs.size());
	for (const auto &pair : pairs) {
		writeIndexString(out, pair.first);
		out << quint32(pair.second);
	}
}
void writeIndexHashVectors(QDataStream &out, const QHash<QString, QVector<int>> &map) {
	QStringList keys = map.keys();
	keys.sort();
	out << quint32(keys.size());
	for (const QString &key : keys) {
		writeIndexString(out, key);
		writeIndexIntVector(out, map.value(key));
	}
}
}

bool PinyinEngine::readEntries(const QString &path, QVector<Candidate> &target, QString *errorText) const {
	if (path.isEmpty()) {
		if (errorText) *errorText = QStringLiteral("词库路径为空");
		return false;
	}
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
		if (errorText) *errorText = QStringLiteral("无法打开词库: %1").arg(path);
		return false;
	}
	QTextStream in(&file);
	compat::setUtf8(in);
	int lineNumber = 0;
	int rejected = 0;
	const int before = target.size();
	while (!in.atEnd()) {
		const QString line = in.readLine();
		++lineNumber;
		if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) continue;
		const QStringList fields = line.split(QLatin1Char('\t'));
		if (fields.size() < 3) { ++rejected; continue; }
		const QString word = fields.at(0).trimmed();
		const QString pinyin = canonicalPinyin(fields.at(1));
		QString key = pinyin;
		key.remove(QLatin1Char(' '));
		bool ok = false;
		const int freq = fields.at(2).trimmed().toInt(&ok);
		if (word.isEmpty() || key.isEmpty() || !ok) { ++rejected; continue; }
		for (const QChar ch : key) {
			if (ch < QLatin1Char('a') || ch > QLatin1Char('z')) { ok = false; break; }
		}
		if (!ok) { ++rejected; continue; }
		target.append(Candidate{word, key, freq, pinyin, 0, false});
	}
	if (target.size() == before) {
		if (errorText) *errorText = QStringLiteral("词库没有有效条目（共读取 %1 行，丢弃 %2 行）").arg(lineNumber).arg(rejected);
		return false;
	}
	return true;
}

void PinyinEngine::rebuildIndex() {
	std::stable_sort(m_entries.begin(), m_entries.end(), [](const Candidate &a, const Candidate &b) {
		if (a.frequency != b.frequency) return a.frequency > b.frequency;
		if (a.word != b.word) return a.word < b.word;
		return a.pinyin < b.pinyin;
	});
	m_keyOrder.clear();
	m_shortPrefixTop.clear();
	m_shortSegmentTop.clear();
	m_initialOrder.clear();
	m_fuzzyOrder.clear();
	m_syllables.clear();
	m_prefixCache.clear();
	QSet<QString> seen;
	QHash<QString, QSet<QString>> cachedWords;
	QHash<QString, int> shortSingles;
	for (int i = 0; i < m_entries.size(); ++i) {
		const auto &entry = m_entries.at(i);
		const QString id = identity(entry.word, entry.pinyin);
		if (seen.contains(id)) continue;
		seen.insert(id);
		m_keyOrder.append(i);
		QString initials;
		for (const auto &syllable : entry.pinyin.split(QLatin1Char(' '))) {
			if (!syllable.isEmpty()) {
				initials += syllable.at(0);
				m_syllables.insert(syllable);
			}
		}
		if (!initials.isEmpty()) m_initialOrder.append(qMakePair(initials, i));
		m_fuzzyOrder.append(qMakePair(fuzzyKey(entry.key), i));
		for (int length = 1; length <= qMin(2, int(entry.key.size())); ++length) {
			const QString prefix = entry.key.left(length);
			auto &top = m_shortPrefixTop[prefix];
			// 旧词查询按字词去重；显式边界或分段查询使用独立的二分区间。
			if (top.size() < kShortTop && !cachedWords[prefix].contains(entry.word)) {
				top.append(i);
				cachedWords[prefix].insert(entry.word);
			}
			auto &segmentTop = m_shortSegmentTop[prefix];
			if (entry.key.size() > length) {
				if (segmentTop.size() < kShortTop) segmentTop.append(i);
				if (!shortSingles.contains(prefix) && entry.word.toUcs4().size() == 1) shortSingles.insert(prefix, i);
			}
		}
	}
	for (auto it = shortSingles.cbegin(); it != shortSingles.cend(); ++it)
		if (!m_shortSegmentTop[it.key()].contains(it.value())) m_shortSegmentTop[it.key()].append(it.value());
	std::sort(m_keyOrder.begin(), m_keyOrder.end(), [this](int a, int b) {
		const auto &left = m_entries.at(a);
		const auto &right = m_entries.at(b);
		if (left.key != right.key) return left.key < right.key;
		if (left.frequency != right.frequency) return left.frequency > right.frequency;
		if (left.word != right.word) return left.word < right.word;
		return left.pinyin < right.pinyin;
	});
	std::sort(m_initialOrder.begin(), m_initialOrder.end(), [this](const auto &a, const auto &b) {
		if (a.first != b.first) return a.first < b.first;
		const auto &left = m_entries.at(a.second);
		const auto &right = m_entries.at(b.second);
		if (left.frequency != right.frequency) return left.frequency > right.frequency;
		if (left.word != right.word) return left.word < right.word;
		return left.pinyin < right.pinyin;
	});
	std::sort(m_fuzzyOrder.begin(), m_fuzzyOrder.end(), [this](const auto &a, const auto &b) {
		if (a.first != b.first) return a.first < b.first;
		const auto &left = m_entries.at(a.second);
		const auto &right = m_entries.at(b.second);
		if (left.frequency != right.frequency) return left.frequency > right.frequency;
		if (left.word != right.word) return left.word < right.word;
		return left.pinyin < right.pinyin;
	});
	m_userRevision = 0;
}
bool PinyinEngine::loadDictionary(const QString &path, QString *errorText) {
	if (!path.isEmpty()) {
		const QString cachePath = indexCachePathForDictionary(path);
		if (!cachePath.isEmpty()) {
			QString cacheError;
			if (loadIndexCache(cachePath, path, &cacheError))
				return true;
		}
	}
	return loadDictionaryUncached(path, errorText);
}

bool PinyinEngine::loadDictionaryUncached(const QString &path, QString *errorText) {
	clear();
	if (!readEntries(path, m_entries, errorText)) { clear(); return false; }
	rebuildIndex();
	m_sourcePath = path;
	m_hasAppendedEntries = false;
	return true;
}

bool PinyinEngine::saveIndexCache(const QString &cachePath, QString *errorText) const {
	if (m_entries.isEmpty() || m_sourcePath.isEmpty() || m_hasAppendedEntries) {
		if (errorText) *errorText = QStringLiteral("只能保存未追加用户词的基础词库索引");
		return false;
	}
	qint64 sourceSize = 0;
	QByteArray sourceHash;
	if (!dictionaryFingerprint(m_sourcePath, &sourceSize, &sourceHash, errorText))
		return false;

	QByteArray payload;
	QBuffer buffer(&payload);
	if (!buffer.open(QIODevice::WriteOnly)) {
		if (errorText) *errorText = QStringLiteral("无法创建拼音索引缓存缓冲");
		return false;
	}
	QDataStream out(&buffer);
	out.setByteOrder(QDataStream::BigEndian);
	out.writeRawData(kIndexMagic, int(sizeof(kIndexMagic) - 1));
	out << kIndexVersion << quint64(sourceSize);
	out.writeRawData(sourceHash.constData(), sourceHash.size());
	out << quint32(m_entries.size());
	for (const Candidate &entry : m_entries) {
		writeIndexString(out, entry.word);
		writeIndexString(out, entry.key);
		writeIndexString(out, entry.pinyin);
		out << qint32(entry.frequency);
	}
	writeIndexIntVector(out, m_keyOrder);
	writeIndexPairs(out, m_initialOrder);
	writeIndexPairs(out, m_fuzzyOrder);
	writeIndexHashVectors(out, m_shortPrefixTop);
	writeIndexHashVectors(out, m_shortSegmentTop);
	QStringList syllables = m_syllables.values();
	syllables.sort();
	out << quint32(syllables.size());
	for (const QString &syllable : syllables) writeIndexString(out, syllable);
	if (out.status() != QDataStream::Ok) {
		if (errorText) *errorText = QStringLiteral("写入拼音索引缓存失败");
		return false;
	}
	QCryptographicHash checksum(QCryptographicHash::Sha256);
	checksum.addData(payload);
	const QByteArray digest = checksum.result();

	QSaveFile file(cachePath);
	if (!file.open(QIODevice::WriteOnly)) {
		if (errorText) *errorText = QStringLiteral("无法创建拼音索引缓存: %1").arg(cachePath);
		return false;
	}
	if (file.write(payload) != payload.size() || file.write(digest) != digest.size()) {
		if (errorText) *errorText = QStringLiteral("写入拼音索引缓存失败");
		return false;
	}
	if (!file.flush() || !file.commit()) {
		if (errorText) *errorText = QStringLiteral("提交拼音索引缓存失败: %1").arg(file.errorString());
		return false;
	}
	return true;
}

bool PinyinEngine::loadIndexCache(const QString &cachePath, const QString &dictionaryPath, QString *errorText) {
	QFile file(cachePath);
	if (!file.open(QIODevice::ReadOnly)) {
		if (errorText) *errorText = QStringLiteral("无法打开拼音索引缓存: %1").arg(cachePath);
		return false;
	}
	const QByteArray data = file.readAll();
	IndexReader reader(data, errorText);
	const auto fail = [errorText](const QString &message) {
		if (errorText) *errorText = message;
		return false;
	};
	QByteArray magic;
	quint32 version = 0;
	quint64 sourceSize = 0;
	QByteArray sourceHash;
	if (!reader.readFixed(&magic, int(sizeof(kIndexMagic) - 1)) || magic != QByteArray(kIndexMagic, int(sizeof(kIndexMagic) - 1)))
		return fail(QStringLiteral("拼音索引缓存格式不正确"));
	if (!reader.readU32(&version) || version != kIndexVersion)
		return fail(QStringLiteral("拼音索引缓存版本不受支持"));
	if (!reader.readU64(&sourceSize) || !reader.readFixed(&sourceHash, 32))
		return fail(QStringLiteral("拼音索引缓存头不完整"));
	qint64 actualSize = 0;
	QByteArray actualHash;
	if (!dictionaryFingerprint(dictionaryPath, &actualSize, &actualHash, errorText))
		return false;
	if (sourceSize != static_cast<quint64>(actualSize) || sourceHash != actualHash)
		return fail(QStringLiteral("拼音索引缓存与词库不一致"));

	clear();
	quint32 count = 0;
	if (!reader.readU32(&count) || count == 0 || count > kMaxIndexEntries)
		return fail(QStringLiteral("拼音索引缓存条目数无效"));
	m_entries.resize(int(count));
	for (Candidate &entry : m_entries) {
		if (!reader.readString(&entry.word) || !reader.readString(&entry.key) || !reader.readString(&entry.pinyin)
			|| !reader.readI32(&entry.frequency) || entry.word.isEmpty() || entry.key.isEmpty() || entry.pinyin.isEmpty())
			return fail(QStringLiteral("拼音索引缓存词条无效"));
		for (const QChar ch : entry.key) {
			if (ch < QLatin1Char('a') || ch > QLatin1Char('z'))
				return fail(QStringLiteral("拼音索引缓存包含非法拼音键"));
		}
		for (const QChar ch : entry.pinyin) {
			if ((ch < QLatin1Char('a') || ch > QLatin1Char('z')) && ch != QLatin1Char(' '))
				return fail(QStringLiteral("拼音索引缓存包含非法规范拼音"));
		}
	}
	const int maximumIndex = int(count) - 1;
	if (!reader.readIntVector(&m_keyOrder, maximumIndex)
		|| !reader.readPairs(&m_initialOrder, maximumIndex)
		|| !reader.readPairs(&m_fuzzyOrder, maximumIndex)
		|| !reader.readHashVectors(&m_shortPrefixTop, maximumIndex)
		|| !reader.readHashVectors(&m_shortSegmentTop, maximumIndex)
		|| !reader.readStringSet(&m_syllables))
		return fail(QStringLiteral("拼音索引缓存索引区无效"));
	QByteArray expectedChecksum;
	if (!reader.readFixed(&expectedChecksum, 32))
		return fail(QStringLiteral("拼音索引缓存校验和不完整"));
	QCryptographicHash actualChecksum(QCryptographicHash::Sha256);
	compat::addHashData(actualChecksum, data.constData(), data.size() - 32);
	if (expectedChecksum != actualChecksum.result())
		return fail(QStringLiteral("拼音索引缓存校验和不符"));
	if (!reader.atEnd())
		return fail(QStringLiteral("拼音索引缓存含多余数据"));
	m_sourcePath = dictionaryPath;
	m_hasAppendedEntries = false;
	m_userRevision = 0;
	return true;
}

bool PinyinEngine::validateIndexCache(const QString &cachePath,
	const QString &dictionaryPath, QString *errorText) {
	PinyinEngine validator;
	return validator.loadIndexCache(cachePath, dictionaryPath, errorText);
}

bool PinyinEngine::appendDictionary(const QString &path, QString *errorText) {
	QVector<Candidate> extra;
	if (!readEntries(path, extra, errorText)) return false;
	m_entries += extra;
	rebuildIndex();
	if (!m_sourcePath.isEmpty()) m_sourcePath += QStringLiteral(" + ");
	m_sourcePath += path;
	m_hasAppendedEntries = true;
	return true;
}
void PinyinEngine::clear() {
	m_entries.clear();
	m_sourcePath.clear();
	m_hasAppendedEntries = false;
	m_keyOrder.clear();
	m_shortPrefixTop.clear();
	m_shortSegmentTop.clear();
	m_initialOrder.clear();
	m_userInitialOrder.clear();
	m_fuzzyOrder.clear();
	m_userFuzzyOrder.clear();
	m_syllables.clear();
	m_prefixCache.clear();
	m_adjacency.clear();
	m_userRevision = 0;
}
void PinyinEngine::setUserStore(PinyinUserStore *store) {
	m_store = store;
	m_userRevision = 0;
}
PinyinUserStore *PinyinEngine::userStore() const { return m_store.data(); }
bool PinyinEngine::isReady() const {
	syncUserIndex();
	return !m_entries.isEmpty() || !m_userEntries.isEmpty();
}
void PinyinEngine::syncUserIndex() const {
	if (!m_store) {
		m_userEntries.clear();
		m_userKeyOrder.clear();
		m_userInitialOrder.clear();
		m_userFuzzyOrder.clear();
		m_learning.clear();
		m_userRevision = 0;
		return;
	}
	if (m_userRevision == m_store->revision()) return;
	m_userEntries.clear();
	m_learning.clear();
	for (const auto &learned : m_store->entries()) {
		QString key = learned.pinyin;
		key.remove(QLatin1Char(' '));
		Candidate candidate{learned.word, key, 20, learned.pinyin, 0, learned.userWord};
		const auto lower = std::lower_bound(m_keyOrder.begin(), m_keyOrder.end(), key,
			[this](int index, const QString &value) { return m_entries.at(index).key < value; });
		for (auto it = lower; it != m_keyOrder.end() && m_entries.at(*it).key == key; ++it) {
			const auto &entry = m_entries.at(*it);
			if (entry.word == learned.word && entry.pinyin == learned.pinyin) {
				candidate.frequency = entry.frequency;
				break;
			}
		}
		m_userEntries.append(candidate);
		m_learning.insert(identity(learned.word, learned.pinyin), learned);
	}
	m_userKeyOrder.resize(m_userEntries.size());
	m_userInitialOrder.clear();
	m_userFuzzyOrder.clear();
	for (int i = 0; i < m_userEntries.size(); ++i) {
		m_userKeyOrder[i] = i;
		QString initials;
		for (const auto &syllable : m_userEntries.at(i).pinyin.split(QLatin1Char(' ')))
			if (!syllable.isEmpty()) initials += syllable.at(0);
		if (!initials.isEmpty()) m_userInitialOrder.append(qMakePair(initials, i));
		m_userFuzzyOrder.append(qMakePair(fuzzyKey(m_userEntries.at(i).key), i));
	}
	std::sort(m_userKeyOrder.begin(), m_userKeyOrder.end(), [this](int a, int b) {
		return m_userEntries.at(a).key < m_userEntries.at(b).key;
	});
	std::sort(m_userInitialOrder.begin(), m_userInitialOrder.end(), [this](const auto &a, const auto &b) {
		if (a.first != b.first) return a.first < b.first;
		const auto &left = m_userEntries.at(a.second);
		const auto &right = m_userEntries.at(b.second);
		if (left.frequency != right.frequency) return left.frequency > right.frequency;
		return left.word < right.word;
	});
	std::sort(m_userFuzzyOrder.begin(), m_userFuzzyOrder.end(), [this](const auto &a, const auto &b) {
		if (a.first != b.first) return a.first < b.first;
		const auto &left = m_userEntries.at(a.second);
		const auto &right = m_userEntries.at(b.second);
		if (left.frequency != right.frequency) return left.frequency > right.frequency;
		return left.word < right.word;
	});
	m_userRevision = m_store->revision();
}
double PinyinEngine::adjacencyBonus(const QString &first, const QString &second) const {
	if (m_adjacency.isEmpty()) return 0.0;
	const int count = m_adjacency.value(first + QLatin1Char('\t') + second, 0);
	return count > 0 ? qMin(1.2, 0.35 * std::log1p(count)) : 0.0;
}

double PinyinEngine::score(const Candidate &candidate) const {
	double value = std::log1p(qMax(0, candidate.frequency));
	if (m_learning.isEmpty()) return value;
	const auto found = m_learning.constFind(identity(candidate.word, candidate.pinyin));
	if (found != m_learning.cend() && found->count > 0) {
		value += qMin(3.0, 0.45 * std::log1p(found->count));
		const qint64 age = qMax<qint64>(0, QDateTime::currentMSecsSinceEpoch() - found->lastUsed);
		if (found->lastUsed > 0) value += 0.2 / (1.0 + double(age) / (7.0 * 86400000.0));
	}
	return value;
}
bool PinyinEngine::containsWord(const QString &word, const QString &pinyin) const {
	const QString canonical = canonicalPinyin(pinyin);
	QString key = canonical;
	key.remove(QLatin1Char(' '));
	if (key.isEmpty()) return false;
	const auto lower = std::lower_bound(m_keyOrder.begin(), m_keyOrder.end(), key,
		[this](int index, const QString &value) { return m_entries.at(index).key < value; });
	for (auto it = lower; it != m_keyOrder.end() && m_entries.at(*it).key == key; ++it) {
		const auto &entry = m_entries.at(*it);
		if (entry.word == word && entry.pinyin == canonical) return true;
	}
	syncUserIndex();
	return m_learning.contains(identity(word, canonical));
}

QVector<PinyinEngine::Candidate> PinyinEngine::query(const QString &raw, int limit, bool segments) const {
	if (raw.isEmpty() || limit <= 0) return {};
	const Query input = parseQuery(raw);
	if (!input.valid || input.key.isEmpty() || (!segments && !input.complete)) return {};
	syncUserIndex();
	// 外部 limit 也有界，避免意外请求造成不受控的缓存/候选内存。
	limit = qMin(limit, 10000);
	Top top(limit, segments);
	Top single(1, true);
	auto offer = [&](const Candidate &source, int group, int matched) {
		if (!boundariesMatch(source, input, matched)) return;
		Candidate candidate = source;
		candidate.consumed = input.ends.at(matched - 1);
		if (!m_learning.isEmpty()) {
			const auto learned = m_learning.constFind(identity(candidate.word, candidate.pinyin));
			if (learned != m_learning.cend()) candidate.userWord = learned->userWord;
		}
		const Ranked entry{candidate, group, score(candidate)};
		top.add(entry);
		if (segments && candidate.word.toUcs4().size() == 1) single.add(entry);
	};
	auto exact = [&](const QVector<Candidate> &entries, const QVector<int> &order, const QString &key, int group) {
		const auto lower = std::lower_bound(order.begin(), order.end(), key,
			[&](int index, const QString &value) { return entries.at(index).key < value; });
		for (auto it = lower; it != order.end() && entries.at(*it).key == key; ++it)
			offer(entries.at(*it), group, key.size());
	};
	if (segments) {
		for (int length = 1; length <= input.key.size(); ++length) {
			const QString key = input.key.left(length);
			const int group = input.complete && length == input.key.size() ? 0 : 1;
			exact(m_entries, m_keyOrder, key, group);
			exact(m_userEntries, m_userKeyOrder, key, group);
		}
	} else {
		exact(m_entries, m_keyOrder, input.key, 0);
		exact(m_userEntries, m_userKeyOrder, input.key, 0);
	}
	if (input.complete) {
		auto eligible = [&](const Candidate &entry) {
			if (entry.key.size() <= input.key.size()) return false;
			// consumed 始终只取用户已输入的长度，补全不会吞掉后面的拼音。
			return boundariesMatch(entry, input, input.key.size());
		};
		auto prefix = [&](const QVector<Candidate> &entries, const QVector<int> &order, auto consume) {
			const auto lower = std::lower_bound(order.begin(), order.end(), input.key,
				[&](int index, const QString &value) { return entries.at(index).key < value; });
			for (auto it = lower; it != order.end() && entries.at(*it).key.startsWith(input.key); ++it)
				if (eligible(entries.at(*it))) consume(entries.at(*it));
		};
		constexpr int cacheTop = 120;
		const QString cacheKey = (segments ? QStringLiteral("S:") : QStringLiteral("W:")) + raw.toLower();
		QVector<Candidate> base;
		const auto cached = m_prefixCache.constFind(cacheKey);
		if (limit <= cacheTop && cached != m_prefixCache.cend()) {
			base = cached.value();
		} else {
			Top staticTop(qMax(limit, cacheTop), segments);
			Top staticSingle(1, true);
			auto collect = [&](const Candidate &entry) {
				const Ranked ranked{entry, 2, std::log1p(qMax(0, entry.frequency))};
				staticTop.add(ranked);
				if (segments && entry.word.toUcs4().size() == 1) staticSingle.add(ranked);
			};
			if (input.boundaries.isEmpty() && input.key.size() <= 2 && limit <= cacheTop) {
				const auto &shortTop = segments ? m_shortSegmentTop : m_shortPrefixTop;
				for (int index : shortTop.value(input.key))
					if (eligible(m_entries.at(index))) collect(m_entries.at(index));
			} else {
				prefix(m_entries, m_keyOrder, collect);
			}
			for (const auto &entry : staticTop.rows) base.append(entry.candidate);
			// 单字兜底独立于静态 top-N，冷/热缓存都不能被高频长词挤掉。
			if (!staticSingle.rows.isEmpty()) base.append(staticSingle.rows.first().candidate);
			if (limit <= cacheTop) {
				if (m_prefixCache.size() >= 512) m_prefixCache.clear();
				m_prefixCache.insert(cacheKey, base);
			}
		}
		for (const auto &entry : base) offer(entry, 2, input.key.size());
		// 学习增量独立召回：即便原来在静态 top-N 外，也能立即参与排序。
		prefix(m_userEntries, m_userKeyOrder, [&](const Candidate &entry) { offer(entry, 2, input.key.size()); });
	}
	QVector<Candidate> result;
	for (const auto &entry : top.rows) result.append(entry.candidate);
	if (segments && !single.rows.isEmpty()) {
		bool hasSingle = false;
		for (const auto &candidate : result) if (candidate.word.toUcs4().size() == 1) hasSingle = true;
		if (!hasSingle) {
			// limit=1 时完整精确的优先权不可破坏；其余情况下保留一个单字入口。
			if (result.size() < limit) result.append(single.rows.first().candidate);
			else if (limit > 1 || top.rows.first().group != 0) result.last() = single.rows.first().candidate;
		}
	}
	return result;
}
QVector<PinyinEngine::Candidate> PinyinEngine::lookup(const QString &raw, int limit) const {
	return query(raw, limit, false);
}
QVector<PinyinEngine::Candidate> PinyinEngine::lookupSegments(const QString &raw, int limit) const {
	return query(raw, limit, true);
}

bool PinyinEngine::hasExactKey(const QString &key) const {
	if (key.isEmpty()) return false;
	auto contains = [&](const QVector<Candidate> &entries, const QVector<int> &order) {
		const auto lower = std::lower_bound(order.begin(), order.end(), key,
			[&](int index, const QString &value) { return entries.at(index).key < value; });
		return lower != order.end() && entries.at(*lower).key == key;
	};
	return contains(m_entries, m_keyOrder) || contains(m_userEntries, m_userKeyOrder);
}

bool PinyinEngine::hasStrongExactWord(const QString &raw) const {
	const Query input = parseQuery(raw);
	// 无效或超长输入沿用保守策略：不主动扩展组合候选。
	if (!input.valid || !input.complete || input.key.isEmpty()) return true;
	syncUserIndex();
	bool strong = false;
	auto scan = [&](const QVector<Candidate> &entries, const QVector<int> &order, bool userEntries) {
		const auto lower = std::lower_bound(order.begin(), order.end(), input.key,
			[&](int index, const QString &value) { return entries.at(index).key < value; });
		for (auto it = lower; it != order.end() && entries.at(*it).key == input.key; ++it) {
			const Candidate &entry = entries.at(*it);
			if (boundariesMatch(entry, input, input.key.size())
				&& (userEntries || entry.frequency > 1)) {
				strong = true;
				return;
			}
		}
	};
	scan(m_entries, m_keyOrder, false);
	if (!strong) scan(m_userEntries, m_userKeyOrder, true);
	return strong;
}

bool PinyinEngine::hasKeyPrefix(const QString &key) const {
	if (key.isEmpty()) return false;
	auto starts = [&](const QVector<Candidate> &entries, const QVector<int> &order) {
		const auto lower = std::lower_bound(order.begin(), order.end(), key,
			[&](int index, const QString &value) { return entries.at(index).key < value; });
		return lower != order.end() && entries.at(*lower).key.startsWith(key);
	};
	return starts(m_entries, m_keyOrder) || starts(m_userEntries, m_userKeyOrder);
}

void PinyinEngine::setFuzzyEnabled(bool enabled) {
	m_fuzzy = enabled;
}

bool PinyinEngine::fuzzyEnabled() const {
	return m_fuzzy;
}

QVector<PinyinEngine::Candidate> PinyinEngine::lookupShorthand(const QString &raw, int limit) const {
	if (raw.isEmpty() || limit <= 0) return {};
	const Query input = parseQuery(raw);
	// 简拼只在输入不像任何完整拼音键前缀时补位，正常全拼顺序不受影响。
	if (!input.valid || !input.complete || input.key.size() < 2 || input.key.size() > 32) return {};
	syncUserIndex();
	if (hasExactKey(input.key) || hasKeyPrefix(input.key)) return {};
	struct Token {
		QString text;
		bool full = false;
	};
	struct Ranked {
		Candidate candidate;
		double gain = 0;
	};
	const int length = input.key.size();
	QVector<Token> tokens;
	QVector<Ranked> matches;
	QHash<QString, int> byId;
	int visits = 0;
	int processed = 0;
	auto hasInitialPrefix = [&](const QString &pattern) {
		auto starts = [&](const QVector<QPair<QString, int>> &index) {
			const auto lower = std::lower_bound(index.begin(), index.end(), pattern,
				[](const QPair<QString, int> &item, const QString &value) { return item.first < value; });
			return lower != index.end() && lower->first.startsWith(pattern);
		};
		return starts(m_initialOrder) || starts(m_userInitialOrder);
	};
	// 本次查询中词库只读，排序和路径扩展只需传递词条指针。
	struct WordMatch {
		int length = 0;
		const Candidate *candidate = nullptr;
		double gain = 0;
		int characters = 0;
	};
	struct Path {
		double score = 0;
		QVector<WordMatch> pieces;
	};
	auto process = [&]() {
		if (++processed > 24) return;
		QSet<int> ends;
		int offset = 0;
		for (const Token &token : tokens) {
			offset += token.text.size();
			ends.insert(offset);
		}
		for (int boundary : input.boundaries) {
			if (boundary > 0 && boundary < length && !ends.contains(boundary)) return;
		}
		const int tokenCount = tokens.size();
		QVector<QVector<WordMatch>> perStart(tokenCount);
		for (int start = 0; start < tokenCount; ++start) {
			QVector<WordMatch> local;
			for (int span = 1; span <= std::min(6, tokenCount - start); ++span) {
				QString pattern;
				for (int i = 0; i < span; ++i) pattern += tokens.at(start + i).text.at(0);
				auto add = [&](const Candidate &entry) {
					// 首字母索引已匹配每个音节的首字母，只需核对全拼部分。
					const QStringView syllables(entry.pinyin);
					int offset = 0;
					for (int i = 0; i < span; ++i) {
						const int space = syllables.indexOf(QLatin1Char(' '), offset);
						if ((space < 0) != (i == span - 1)) return;
						const auto &token = tokens.at(start + i);
						const int end = space < 0 ? int(syllables.size()) : space;
						if (token.full && syllables.mid(offset, end - offset) != token.text)
							return;
						offset = space + 1;
					}
					const int characters = entry.word.toUcs4().size();
					if (characters <= 0 || characters > 12) return;
					const double bonus = characters == 1 ? -8.0 : 1.2 + 0.4 * (characters - 2);
					local.append(WordMatch{span, &entry, score(entry) + domainBoost(entry.word) + bonus - 3.0,
						characters});
				};
				auto scan = [&](const QVector<Candidate> &entries, const QVector<QPair<QString, int>> &index) {
					const auto lower = std::lower_bound(index.begin(), index.end(), pattern,
						[](const QPair<QString, int> &item, const QString &value) { return item.first < value; });
					int scanned = 0;
					for (auto it = lower; it != index.end() && it->first == pattern && scanned < 4096; ++it, ++scanned)
						add(entries.at(it->second));
				};
				scan(m_entries, m_initialOrder);
				scan(m_userEntries, m_userInitialOrder);
			}
			std::sort(local.begin(), local.end(), [](const WordMatch &a, const WordMatch &b) {
				if (a.gain != b.gain) return a.gain > b.gain;
				if (a.characters != b.characters) return a.characters > b.characters;
				return a.candidate->word < b.candidate->word;
			});
			QSet<QString> seen;
			for (const WordMatch &match : local) {
				const QString id = identity(match.candidate->word, match.candidate->pinyin);
				if (seen.contains(id)) continue;
				seen.insert(id);
				perStart[start].append(match);
				if (perStart[start].size() == 8) break;
			}
		}
		QVector<QVector<Path>> best(tokenCount + 1);
		best[0].append(Path{});
		for (int start = 0; start < tokenCount; ++start) {
			for (const Path &path : best.at(start)) {
				for (const WordMatch &match : perStart.at(start)) {
					if (path.pieces.size() >= 6) continue;
					Path next = path;
					next.score += match.gain;
					if (!path.pieces.isEmpty())
						next.score += adjacencyBonus(path.pieces.last().candidate->word, match.candidate->word);
					next.pieces.append(match);
					auto &bucket = best[start + match.length];
					bucket.append(next);
					std::sort(bucket.begin(), bucket.end(), [](const Path &a, const Path &b) {
						if (a.score != b.score) return a.score > b.score;
						return a.pieces.size() < b.pieces.size();
					});
					if (bucket.size() > 6) bucket.resize(6);
				}
			}
		}
		for (const Path &path : best.last()) {
			if (path.pieces.isEmpty() || path.score < -5.0) continue;
			Candidate candidate;
			QStringList pinyin;
			for (const WordMatch &piece : path.pieces) {
				candidate.word += piece.candidate->word;
				pinyin.append(piece.candidate->pinyin);
				candidate.pieces.append(piece.candidate->word + QLatin1Char('\t') + piece.candidate->pinyin);
			}
			candidate.key = input.key;
			candidate.pinyin = pinyin.join(QLatin1Char(' '));
			candidate.consumed = raw.size();
			candidate.kind = Shorthand;
			const QString id = identity(candidate.word, candidate.pinyin);
			const auto found = byId.constFind(id);
			if (found != byId.cend()) {
				if (path.score <= matches.at(found.value()).gain) continue;
				matches[found.value()] = Ranked{candidate, path.score};
			} else {
				byId.insert(id, matches.size());
				matches.append(Ranked{candidate, path.score});
			}
		}
	};
	std::function<void(int, const QString &)> dfs = [&](int position, const QString &pattern) {
		if (++visits > 2048) return;
		if (position == length) {
			if (tokens.size() >= 1 && tokens.size() <= 8) process();
			return;
		}
		// 先尝试完整音节，再尝试单字母；只有仍可能匹配某个简拼前缀时才继续。
		for (int span = std::min(6, length - position); span >= 2; --span) {
			const QString syllable = input.key.mid(position, span);
			if (!m_syllables.contains(syllable)) continue;
			const QString next = pattern + syllable.at(0);
			if (!hasInitialPrefix(next)) continue;
			tokens.append(Token{syllable, true});
			dfs(position + span, next);
			tokens.removeLast();
		}
		const QString letter = QString(input.key.at(position));
		const QString next = pattern + letter;
		if (hasInitialPrefix(next)) {
			tokens.append(Token{letter, false});
			dfs(position + 1, next);
			tokens.removeLast();
		}
	};
	dfs(0, QString());
	std::sort(matches.begin(), matches.end(), [](const Ranked &a, const Ranked &b) {
		if (a.gain != b.gain) return a.gain > b.gain;
		if (a.candidate.frequency != b.candidate.frequency)
			return a.candidate.frequency > b.candidate.frequency;
		return a.candidate.word < b.candidate.word;
	});
	QVector<Candidate> result;
	for (const Ranked &match : matches) {
		result.append(match.candidate);
		if (result.size() >= limit) break;
	}
	return result;
}

QVector<PinyinEngine::Candidate> PinyinEngine::lookupFuzzy(const QString &raw, int limit) const {
	if (!m_fuzzy || raw.isEmpty() || limit <= 0) return {};
	const Query input = parseQuery(raw);
	if (!input.valid || !input.complete || input.key.size() < 2 || input.key.size() > 32)
		return {};
	if (!input.boundaries.isEmpty() || raw != input.key) return {};
	syncUserIndex();
	if (hasExactKey(input.key)) return {};
	struct Ranked {
		Candidate candidate;
		double gain = 0;
	};
	const QString key = fuzzyKey(input.key);
	QVector<Ranked> matches;
	QHash<QString, int> byId;
	auto scan = [&](const QVector<Candidate> &entries, const QVector<QPair<QString, int>> &index) {
		const auto lower = std::lower_bound(index.begin(), index.end(), key,
			[](const QPair<QString, int> &item, const QString &value) { return item.first < value; });
		int scanned = 0;
		for (auto it = lower; it != index.end() && it->first == key && scanned < 128; ++it, ++scanned) {
			const Candidate &entry = entries.at(it->second);
			Candidate candidate = entry;
			candidate.consumed = raw.size();
			candidate.kind = Fuzzy;
			const QString id = identity(candidate.word, candidate.pinyin);
			const double gain = score(entry) - 0.8;
			const auto found = byId.constFind(id);
			if (found != byId.cend()) {
				if (gain <= matches.at(found.value()).gain) continue;
				matches[found.value()] = Ranked{candidate, gain};
			} else {
				byId.insert(id, matches.size());
				matches.append(Ranked{candidate, gain});
			}
		}
	};
	scan(m_entries, m_fuzzyOrder);
	scan(m_userEntries, m_userFuzzyOrder);
	std::sort(matches.begin(), matches.end(), [](const Ranked &a, const Ranked &b) {
		if (a.gain != b.gain) return a.gain > b.gain;
		if (a.candidate.frequency != b.candidate.frequency)
			return a.candidate.frequency > b.candidate.frequency;
		return a.candidate.word < b.candidate.word;
	});
	QVector<Candidate> result;
	for (const Ranked &match : matches) {
		result.append(match.candidate);
		if (result.size() >= limit) break;
	}
	return result;
}

QVector<PinyinEngine::Candidate> PinyinEngine::lookupCorrected(const QString &raw, int limit) const {
	if (raw.isEmpty() || limit <= 0) return {};
	const Query input = parseQuery(raw);
	if (!input.valid || !input.complete || input.key.size() < 4 || input.key.size() > 32)
		return {};
	if (input.key != raw.toLower()) return {};
	syncUserIndex();
	if (hasExactKey(input.key) || hasKeyPrefix(input.key)) return {};
	struct Ranked {
		Candidate candidate;
		double gain = 0;
	};
	QVector<Ranked> matches;
	QHash<QString, int> byId;
	const QString key = input.key;
	int swapped = 0;
	for (int i = 0; i + 1 < key.size() && swapped < 8; ++i) {
		if (key.at(i) == key.at(i + 1)) continue;
		QString corrected = key;
		corrected[i] = key.at(i + 1);
		corrected[i + 1] = key.at(i);
		++swapped;
		// 只接受消耗整串的纠错候选。整串不是词库前缀时，分段查询只能命中短段。
		if (!hasKeyPrefix(corrected)) continue;
		const auto rows = query(corrected, 20, true);
		for (const Candidate &row : rows) {
			if (row.consumed != corrected.size()) continue;
			Candidate candidate = row;
			candidate.consumed = raw.size();
			candidate.kind = Corrected;
			candidate.correction = corrected;
			const QString id = identity(candidate.word, candidate.pinyin);
			const double gain = score(candidate);
			const auto found = byId.constFind(id);
			if (found != byId.cend()) {
				if (gain <= matches.at(found.value()).gain) continue;
				matches[found.value()] = Ranked{candidate, gain};
			} else {
				byId.insert(id, matches.size());
				matches.append(Ranked{candidate, gain});
			}
		}
	}
	std::sort(matches.begin(), matches.end(), [](const Ranked &a, const Ranked &b) {
		if (a.gain != b.gain) return a.gain > b.gain;
		if (a.candidate.frequency != b.candidate.frequency)
			return a.candidate.frequency > b.candidate.frequency;
		return a.candidate.word < b.candidate.word;
	});
	QVector<Candidate> result;
	for (const Ranked &match : matches) {
		result.append(match.candidate);
		if (result.size() >= limit) break;
	}
	return result;
}

QVector<PinyinEngine::Candidate> PinyinEngine::lookupSentence(const QString &raw, int limit) const {
	if (raw.isEmpty() || limit <= 0) return {};
	const Query input = parseQuery(raw);
	// 整句只处理一次完整输入；长串保持 P1 的分段行为，避免组合爆炸。
	if (!input.valid || !input.complete || input.key.size() < 3 || input.key.size() > 48)
		return {};
	syncUserIndex();
	limit = qBound(1, limit, 6);
	auto exact = [&](const QVector<Candidate> &entries, const QVector<int> &order, const QString &key,
		auto &&consume) {
		const auto lower = std::lower_bound(order.begin(), order.end(), key,
			[&](int index, const QString &value) { return entries.at(index).key < value; });
		for (auto it = lower; it != order.end() && entries.at(*it).key == key; ++it)
			consume(entries.at(*it));
	};
	// 强整词由普通候选负责；权重 1 的弱同音词不得阻断更有用的整句组合。
	if (hasStrongExactWord(raw)) return {};

	// 本次查询中词库只读，排序和路径扩展只需传递词条指针。
	struct Match {
		int length = 0;
		const Candidate *candidate = nullptr;
		double gain = 0;
		int characters = 0;
	};
	struct Path {
		double score = 0;
		int characters = 0;
		QVector<Match> pieces;
	};
	constexpr int kMaxWordKey = 36;
	constexpr int kMatchesPerStart = 8;
	constexpr int kBeam = 6;
	constexpr int kMaxPieces = 8;
	constexpr int kMaxCharacters = 24;
	const int length = input.key.size();
	QVector<QVector<Path>> best(length + 1);
	best[0].append(Path{});
	for (int start = 0; start < length; ++start) {
		// 所有转移都向右，未到达的位置无需查词或排序。
		if (best.at(start).isEmpty()) continue;
		QVector<Match> local;
		const int maxSpan = std::min(kMaxWordKey, length - start);
		for (int span = 1; span <= maxSpan; ++span) {
			const QString key = input.key.mid(start, span);
			auto collect = [&](const Candidate &entry) {
				if (!boundariesMatchRange(entry, input, start)) return;
				const int characters = entry.word.toUcs4().size();
				if (characters <= 0 || characters > 12) return;
				// 单字只作兜底：整词频率之和天然低于高频单字，必须显式惩罚碎字切分。
				const double wordBonus = characters == 1 ? -8.0 : 1.0 + 0.4 * (characters - 2);
				local.append(Match{span, &entry, score(entry) + domainBoost(entry.word) + wordBonus - 7.0,
					characters});
			};
			exact(m_entries, m_keyOrder, key, collect);
			exact(m_userEntries, m_userKeyOrder, key, collect);
		}
		std::sort(local.begin(), local.end(), [](const Match &a, const Match &b) {
			if (a.gain != b.gain) return a.gain > b.gain;
			if (a.characters != b.characters) return a.characters > b.characters;
			return a.candidate->word < b.candidate->word;
		});
		QSet<QString> seen;
		QVector<Match> kept;
		Match bestSingle;
		for (const Match &match : local) {
			const QString id = identity(match.candidate->word, match.candidate->pinyin);
			if (match.characters == 1 && bestSingle.length == 0) bestSingle = match;
			if (seen.contains(id)) continue;
			seen.insert(id);
			if (kept.size() < kMatchesPerStart) kept.append(match);
			if (kept.size() == kMatchesPerStart && bestSingle.length > 0) break;
		}
		// 单字兜底不能被同位置的高频词全部挤掉，否则组合可能无路可走。
		bool hasSingle = false;
		for (const Match &match : kept) hasSingle = hasSingle || match.characters == 1;
		if (!hasSingle && bestSingle.length > 0) kept.append(bestSingle);
		for (const Path &path : best.at(start)) {
			for (const Match &match : kept) {
				if (path.pieces.size() >= kMaxPieces || path.characters + match.characters > kMaxCharacters)
					continue;
				Path next = path;
				next.score += match.gain;
				if (!path.pieces.isEmpty())
					next.score += adjacencyBonus(path.pieces.last().candidate->word, match.candidate->word);
				next.characters += match.characters;
				next.pieces.append(match);
				auto &bucket = best[start + match.length];
				bucket.append(next);
				std::sort(bucket.begin(), bucket.end(), [](const Path &a, const Path &b) {
					if (a.score != b.score) return a.score > b.score;
					if (a.pieces.size() != b.pieces.size()) return a.pieces.size() < b.pieces.size();
					return a.characters > b.characters;
				});
				if (bucket.size() > kBeam) bucket.resize(kBeam);
			}
		}
	}
	QVector<Candidate> result;
	QSet<QString> seen;
	for (const Path &path : best.last()) {
		if (path.pieces.size() < 2 || path.score < -4.0) continue;
		bool hasWord = false;
		for (const Match &piece : path.pieces) hasWord = hasWord || piece.characters > 1;
		if (!hasWord) continue;
		Candidate candidate;
		QStringList pinyin;
		for (const Match &piece : path.pieces) {
			candidate.word += piece.candidate->word;
			pinyin.append(piece.candidate->pinyin);
			candidate.pieces.append(piece.candidate->word + QLatin1Char('\t') + piece.candidate->pinyin);
		}
		candidate.key = input.key;
		candidate.pinyin = pinyin.join(QLatin1Char(' '));
		candidate.consumed = raw.size();
		candidate.kind = Sentence;
		const QString id = identity(candidate.word, candidate.pinyin);
		if (seen.contains(id)) continue;
		seen.insert(id);
		result.append(candidate);
		if (result.size() >= limit) break;
	}
	return result;
}
void PinyinEngine::recordSelection(const QVector<Candidate> &segments) {
	if (!m_store || !m_store->learningEnabled() || segments.isEmpty()) return;
	// 整句候选展开为实际选中的词，保证每个词和整句都能按规范拼音学习。
	QVector<Candidate> selected;
	for (const auto &segment : segments) {
		if (segment.pieces.isEmpty()) {
			selected.append(segment);
			continue;
		}
		for (const QString &piece : segment.pieces) {
			const QString word = piece.section(QLatin1Char('\t'), 0, 0);
			QString pinyin = piece.section(QLatin1Char('\t'), 1, 1);
			QString key = pinyin;
			key.remove(QLatin1Char(' '));
			if (word.isEmpty() || key.isEmpty()) return;
			selected.append(Candidate{word, key, 1, pinyin, 1, false});
		}
	}
	if (selected.isEmpty()) return;
	QString combinedWord;
	QStringList combinedPinyin;
	QVector<QString> normalized;
	for (const auto &segment : selected) {
		QString pinyin;
		if (segment.consumed <= 0 || !PinyinUserStore::normalizeEntry(segment.word, segment.pinyin, &pinyin)) return;
		QString key = pinyin;
		key.remove(QLatin1Char(' '));
		if (key != segment.key) return;
		normalized.append(pinyin);
		combinedWord += segment.word;
		combinedPinyin.append(pinyin);
	}
	for (int i = 0; i < selected.size(); ++i)
		m_store->learn(selected.at(i).word, normalized.at(i), selected.at(i).userWord);
	for (int i = 1; i < selected.size(); ++i) {
		const QString pair = selected.at(i - 1).word + QLatin1Char('\t') + selected.at(i).word;
		if (!m_adjacency.contains(pair) && m_adjacency.size() >= 4096) continue;
		m_adjacency[pair] = qMin(1000, m_adjacency.value(pair, 0) + 1);
	}
	const int count = combinedWord.toUcs4().size();
	if (selected.size() > 1 && count >= 2 && count <= 12) {
		const QString pinyin = combinedPinyin.join(QLatin1Char(' '));
		if (PinyinUserStore::normalizeEntry(combinedWord, pinyin, nullptr))
			m_store->learn(combinedWord, pinyin, true);
	}
}

} // namespace svedit
