#include "compat/StateDirectory.h"
#include "clipboard/ClipboardHistory.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#include <algorithm>

namespace svedit::clipboard {

namespace {

QString truncateUtf8(const QString &text, int limit, bool *truncated) {
	if (text.toUtf8().size() <= limit) {
		*truncated = false;
		return text;
	}
	// 二分找能放进 limit 字节的最长前缀；不拆代理对。
	int low = 0;
	int high = text.size();
	while (low < high) {
		const int mid = (low + high + 1) / 2;
		if (text.left(mid).toUtf8().size() <= limit)
			low = mid;
		else
			high = mid - 1;
	}
	if (low > 0 && text.at(low - 1).isHighSurrogate())
		--low;
	*truncated = true;
	return text.left(low) + QStringLiteral("…");
}

} // namespace

ClipboardHistory::ClipboardHistory(QString storePath)
	: m_storePath(std::move(storePath)) {
}

QString ClipboardHistory::defaultStorePath() {
	const QString stateDir = stateDirectoryOverride();
	if (!stateDir.isEmpty())
		return QDir(stateDir).filePath(QStringLiteral("clipboard-pins.json"));
	const QString config = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
	return QDir(config).filePath(QStringLiteral("clipboard-pins.json"));
}

int ClipboardHistory::pinnedCount() const {
	int count = 0;
	for (const Entry &entry : m_entries) {
		if (entry.pinned)
			++count;
	}
	return count;
}

int ClipboardHistory::recentCount() const {
	return m_entries.size() - pinnedCount();
}

void ClipboardHistory::normalize() {
	QVector<Entry> pinned;
	QVector<Entry> recent;
	for (const Entry &entry : m_entries) {
		if (entry.text.isEmpty())
			continue;
		if (entry.pinned)
			pinned.append(entry);
		else
			recent.append(entry);
	}
	// 固定项最多 kMaxPinned：保留最早的 kMaxPinned 条（后来的超限不进入）。
	while (pinned.size() > kMaxPinned)
		pinned.removeLast();
	// 最近区按时间新 → 旧。
	std::stable_sort(recent.begin(), recent.end(), [](const Entry &a, const Entry &b) {
		return a.time > b.time;
	});
	while (recent.size() > recentLimit())
		recent.removeLast();
	m_entries = pinned + recent;
}

QVector<int> ClipboardHistory::filtered(const QString &needle) const {
	QVector<int> result;
	const QString trimmed = needle.trimmed();
	for (int i = 0; i < m_entries.size(); ++i) {
		if (trimmed.isEmpty() || m_entries.at(i).text.contains(trimmed, Qt::CaseInsensitive))
			result.append(i);
	}
	return result;
}

int ClipboardHistory::addText(const QString &text, const QString &file, int line) {
	if (text.isEmpty())
		return -1;
	bool truncated = false;
	const QString stored = truncateUtf8(text, kMaxItemBytes, &truncated);
	// 去重：同文本先摘掉旧条目（保留固定标记；新调用没带来源时沿用旧来源）。
	int insertAt = -1;
	bool wasPinned = false;
	Entry previous;
	for (int i = 0; i < m_entries.size(); ++i) {
		if (m_entries.at(i).text != stored)
			continue;
		previous = m_entries.takeAt(i);
		wasPinned = previous.pinned;
		break;
	}
	Entry entry;
	entry.text = stored;
	entry.file = file.isEmpty() ? previous.file : QFileInfo(file).absoluteFilePath();
	entry.line = file.isEmpty() ? previous.line : line;
	if (entry.file.isEmpty())
		entry.line = -1;
	entry.time = QDateTime::currentDateTime();
	entry.truncated = truncated || previous.truncated;
	if (wasPinned) {
		entry.pinned = true;
		// 固定项插回固定区末尾之前的位置附近：保持固定块连续，插到固定区最后。
		int pinnedEnd = 0;
		while (pinnedEnd < m_entries.size() && m_entries.at(pinnedEnd).pinned)
			++pinnedEnd;
		m_entries.insert(pinnedEnd, entry);
		insertAt = pinnedEnd;
		// 固定条目的时间变了：把落盘文件里的时间也更新（数量不变，失败只记错误）。
		save();
	} else {
		// 最近区插到固定块之后的最前。
		int recentStart = 0;
		while (recentStart < m_entries.size() && m_entries.at(recentStart).pinned)
			++recentStart;
		m_entries.insert(recentStart, entry);
		insertAt = recentStart;
		while (recentCount() > kMaxRecent) {
			for (int i = m_entries.size() - 1; i >= 0; --i) {
				if (!m_entries.at(i).pinned) {
					m_entries.removeAt(i);
					break;
				}
			}
		}
	}
	return insertAt;
}

bool ClipboardHistory::setPinned(int index, bool pinned) {
	if (index < 0 || index >= m_entries.size())
		return false;
	if (m_entries.at(index).pinned == pinned)
		return true;
	if (pinned && pinnedCount() >= kMaxPinned)
		return false;
	Entry entry = m_entries.takeAt(index);
	entry.pinned = pinned;
	if (pinned) {
		int pinnedEnd = 0;
		while (pinnedEnd < m_entries.size() && m_entries.at(pinnedEnd).pinned)
			++pinnedEnd;
		m_entries.insert(pinnedEnd, entry);
	} else {
		int recentStart = 0;
		while (recentStart < m_entries.size() && m_entries.at(recentStart).pinned)
			++recentStart;
		m_entries.insert(recentStart, entry);
		while (recentCount() > kMaxRecent) {
			for (int i = m_entries.size() - 1; i >= 0; --i) {
				if (!m_entries.at(i).pinned) {
					m_entries.removeAt(i);
					break;
				}
			}
		}
	}
	save();
	return true;
}

void ClipboardHistory::remove(int index) {
	if (index < 0 || index >= m_entries.size())
		return;
	const bool wasPinned = m_entries.at(index).pinned;
	m_entries.removeAt(index);
	if (wasPinned)
		save();
}

void ClipboardHistory::clearRecent() {
	for (int i = m_entries.size() - 1; i >= 0; --i) {
		if (!m_entries.at(i).pinned)
			m_entries.removeAt(i);
	}
}

void ClipboardHistory::load() {
	m_lastError.clear();
	QFile file(m_storePath);
	if (!file.exists())
		return;
	if (!file.open(QIODevice::ReadOnly)) {
		m_lastError = QStringLiteral("无法读取剪贴板固定项：%1").arg(file.errorString());
		return;
	}
	if (file.size() > kMaxStoreBytes) {
		m_lastError = QStringLiteral("剪贴板固定项文件超过 %1 KB，已忽略")
			.arg(kMaxStoreBytes / 1024);
		return;
	}
	QJsonParseError parseError{};
	const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
	if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
		m_lastError = QStringLiteral("剪贴板固定项文件格式错误：%1")
			.arg(parseError.errorString());
		return;
	}
	const QJsonArray array = document.object().value(QStringLiteral("entries")).toArray();
	QVector<Entry> loaded;
	for (const QJsonValue &value : array) {
		const QJsonObject object = value.toObject();
		Entry entry;
		entry.text = object.value(QStringLiteral("text")).toString();
		if (entry.text.isEmpty())
			continue;
		entry.file = object.value(QStringLiteral("file")).toString();
		entry.line = object.value(QStringLiteral("line")).toInt(-1);
		entry.time = QDateTime::fromString(object.value(QStringLiteral("time")).toString(),
			Qt::ISODateWithMs);
		if (!entry.time.isValid())
			entry.time = QDateTime::currentDateTime();
		entry.pinned = true;
		entry.truncated = object.value(QStringLiteral("truncated")).toBool(false);
		loaded.append(entry);
	}
	// 固定项置顶；最近区不动（本次运行的历史为空，重启后只剩固定项）。
	m_entries = loaded + m_entries;
	normalize();
}

bool ClipboardHistory::save() {
	m_lastError.clear();
	QJsonArray array;
	int totalBytes = 0;
	for (const Entry &entry : m_entries) {
		if (!entry.pinned)
			continue;
		bool truncated = entry.truncated;
		const QString text = truncateUtf8(entry.text, kMaxPinnedStoreBytes, &truncated);
		totalBytes += text.toUtf8().size();
		if (totalBytes > kMaxStoreBytes) {
			m_lastError = QStringLiteral("固定项总大小超过 %1 KB，较早的条目未写入")
				.arg(kMaxStoreBytes / 1024);
			break;
		}
		QJsonObject object;
		object.insert(QStringLiteral("text"), text);
		object.insert(QStringLiteral("truncated"), truncated);
		if (!entry.file.isEmpty()) {
			object.insert(QStringLiteral("file"), entry.file);
			object.insert(QStringLiteral("line"), entry.line);
		}
		object.insert(QStringLiteral("time"),
			entry.time.toString(Qt::ISODateWithMs));
		array.append(object);
	}
	if (array.isEmpty()) {
		QFile::remove(m_storePath);
		return true;
	}
	const QJsonObject root{{QStringLiteral("version"), 1},
		{QStringLiteral("entries"), array}};
	const QFileInfo info(m_storePath);
	if (!info.absoluteDir().exists())
		QDir().mkpath(info.absolutePath());
	QSaveFile file(m_storePath);
	if (!file.open(QIODevice::WriteOnly)) {
		m_lastError = QStringLiteral("无法写入剪贴板固定项：%1").arg(file.errorString());
		return false;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	if (!file.commit()) {
		m_lastError = QStringLiteral("无法写入剪贴板固定项：%1").arg(file.errorString());
		return false;
	}
	return true;
}

} // namespace svedit::clipboard