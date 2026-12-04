// 状态栏通知历史：持久化到状态目录，按条数/天数裁剪，支持未读、全部已读与清空。
#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

namespace svedit {

struct NotificationEntry {
	QString text;
	QDateTime createdAt;
	bool read = false;
};

class NotificationStore {
public:
	explicit NotificationStore(QString path = QString());

	void setPath(const QString &path) { m_path = path; }
	QString path() const { return m_path; }

	/// 默认 36 条 / 3 天；调用方负责随后 prune/save。
	void setLimits(int maxCount, int maxAgeDays);
	int maxCount() const { return m_maxCount; }
	int maxAgeDays() const { return m_maxAgeDays; }

	bool load(QString *error = nullptr);
	bool save(QString *error = nullptr) const;

	void add(const QString &text, const QDateTime &now = QDateTime::currentDateTime());
	void prune(const QDateTime &now = QDateTime::currentDateTime());

	/// 按时间从旧到新保存。
	const QVector<NotificationEntry> &entries() const { return m_entries; }
	/// 供通知中心显示：新通知在前。
	QVector<NotificationEntry> newestFirst() const;
	int unreadCount() const;
	void markAllRead();
	void clear();

private:
	QString m_path;
	int m_maxCount = 36;
	int m_maxAgeDays = 3;
	QVector<NotificationEntry> m_entries;
};

} // namespace svedit
