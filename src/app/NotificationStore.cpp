#include "app/NotificationStore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>

#include <algorithm>

namespace svedit {

NotificationStore::NotificationStore(QString path)
	: m_path(std::move(path)) {
}

void NotificationStore::setLimits(int maxCount, int maxAgeDays) {
	m_maxCount = std::max(1, maxCount);
	m_maxAgeDays = std::max(1, maxAgeDays);
}

bool NotificationStore::load(QString *error) {
	if (error)
		error->clear();
	m_entries.clear();
	if (m_path.isEmpty())
		return true;
	QFile file(m_path);
	if (!file.exists())
		return true;
	if (!file.open(QIODevice::ReadOnly)) {
		if (error)
			*error = QStringLiteral("无法读取通知历史：%1").arg(file.errorString());
		return false;
	}
	QJsonParseError parseError;
	const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
	if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
		if (error)
			*error = QStringLiteral("通知历史格式错误：%1").arg(parseError.errorString());
		return false;
	}
	for (const QJsonValue &value : document.object().value(QStringLiteral("entries")).toArray()) {
		const QJsonObject object = value.toObject();
		NotificationEntry entry;
		entry.text = object.value(QStringLiteral("text")).toString().trimmed();
		entry.createdAt = QDateTime::fromString(object.value(QStringLiteral("time")).toString(),
			Qt::ISODateWithMs);
		if (!entry.createdAt.isValid())
			entry.createdAt = QDateTime::fromString(object.value(QStringLiteral("time")).toString(),
				Qt::ISODate);
		entry.read = object.value(QStringLiteral("read")).toBool(false);
		if (!entry.text.isEmpty() && entry.createdAt.isValid())
			m_entries.append(entry);
	}
	std::sort(m_entries.begin(), m_entries.end(), [](const NotificationEntry &a,
		const NotificationEntry &b) { return a.createdAt < b.createdAt; });
	prune();
	return true;
}

bool NotificationStore::save(QString *error) const {
	if (error)
		error->clear();
	if (m_path.isEmpty())
		return true;
	QDir().mkpath(QFileInfo(m_path).absolutePath());
	QJsonArray entries;
	for (const NotificationEntry &entry : m_entries) {
		QJsonObject object;
		object.insert(QStringLiteral("text"), entry.text);
		object.insert(QStringLiteral("time"), entry.createdAt.toString(Qt::ISODateWithMs));
		object.insert(QStringLiteral("read"), entry.read);
		entries.append(object);
	}
	QJsonObject root;
	root.insert(QStringLiteral("version"), 1);
	root.insert(QStringLiteral("entries"), entries);
	QSaveFile file(m_path);
	if (!file.open(QIODevice::WriteOnly)) {
		if (error)
			*error = QStringLiteral("无法写入通知历史：%1").arg(file.errorString());
		return false;
	}
	file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
	if (!file.commit()) {
		if (error)
			*error = QStringLiteral("无法保存通知历史：%1").arg(file.errorString());
		return false;
	}
	return true;
}

void NotificationStore::add(const QString &text, const QDateTime &now) {
	const QString trimmed = text.trimmed();
	if (trimmed.isEmpty())
		return;
	NotificationEntry entry;
	entry.text = trimmed;
	entry.createdAt = now.isValid() ? now : QDateTime::currentDateTime();
	entry.read = false;
	m_entries.append(entry);
	prune(entry.createdAt);
	save();
}

void NotificationStore::prune(const QDateTime &now) {
	const QDateTime cutoff = now.addDays(-m_maxAgeDays);
	QVector<NotificationEntry> kept;
	kept.reserve(m_entries.size());
	for (const NotificationEntry &entry : m_entries) {
		if (entry.createdAt.isValid() && entry.createdAt >= cutoff)
			kept.append(entry);
	}
	if (kept.size() > m_maxCount)
		kept = kept.mid(kept.size() - m_maxCount);
	m_entries = std::move(kept);
}

QVector<NotificationEntry> NotificationStore::newestFirst() const {
	QVector<NotificationEntry> result = m_entries;
	std::reverse(result.begin(), result.end());
	return result;
}

int NotificationStore::unreadCount() const {
	int count = 0;
	for (const NotificationEntry &entry : m_entries) {
		if (!entry.read)
			++count;
	}
	return count;
}

void NotificationStore::markAllRead() {
	bool changed = false;
	for (NotificationEntry &entry : m_entries) {
		if (!entry.read) {
			entry.read = true;
			changed = true;
		}
	}
	if (changed)
		save();
}

void NotificationStore::clear() {
	if (m_entries.isEmpty())
		return;
	m_entries.clear();
	save();
}

} // namespace svedit
