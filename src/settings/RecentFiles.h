// 最近打开文件历史：canonical 去重、按最近使用时间排序、上限与存在性过滤。
#pragma once

#include <QString>
#include <QVector>

namespace svedit {

struct RecentFileEntry {
	QString path;
	qint64 lastOpenedMs = 0;

	bool operator==(const RecentFileEntry &other) const {
		return path == other.path && lastOpenedMs == other.lastOpenedMs;
	}
};

namespace recent_files {

/// 最近打开文件最多保留 20 条：文件菜单、启动窗口与设置清洗共用。
constexpr int kRecentFileLimit = 20;
/// 每个项目最多记住 20 个最近查看的文件；重新打开项目时按设置的数量询问是否恢复。
constexpr int kProjectRecentFileLimit = 20;

/// 记录一次成功打开；非普通文件、空路径和重复项会被清理。
void recordRecentFile(QVector<RecentFileEntry> &entries, const QString &path,
	qint64 nowMs, int maxEntries = kRecentFileLimit);

/// 按 lastOpenedMs 降序去重并截断，供设置加载时清洗损坏/越界数据。
QVector<RecentFileEntry> sanitizeRecentFiles(const QVector<RecentFileEntry> &entries,
	int maxEntries = kRecentFileLimit);

/// 最近文件前 count 条；count <= 0 表示不限。
QVector<RecentFileEntry> topRecentFiles(const QVector<RecentFileEntry> &entries, int count);

/// 过滤掉已不存在的文件，供启动选择窗口与文件菜单使用。
QVector<RecentFileEntry> existingRecentFiles(const QVector<RecentFileEntry> &entries,
	int maxEntries = kRecentFileLimit);

void removeRecentFile(QVector<RecentFileEntry> &entries, const QString &path);

} // namespace recent_files
} // namespace svedit
