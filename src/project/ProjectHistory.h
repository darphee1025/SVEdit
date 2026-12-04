// 最近项目历史：canonical 去重、按最近使用时间排序、Top N 与过滤，纯逻辑便于测试。
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit {

struct ProjectHistoryEntry {
	QString path;
	QString kind; ///< project / filelist / 其他成功打开的项目类型。
	qint64 lastOpenedMs = 0;

	bool operator==(const ProjectHistoryEntry &other) const {
		return path == other.path && kind == other.kind && lastOpenedMs == other.lastOpenedMs;
	}
};

namespace project {

/// 项目历史一律使用 canonical 绝对路径；空路径返回空串。
QString canonicalHistoryPath(const QString &path);

/// 根据后缀识别历史类型；当前支持 .svedit-project 与 .f。
QString historyKindForPath(const QString &path);

/// 记录一次成功打开：同一路径移到最前，不保留重复项；超出上限从尾部删除。
void recordRecentProject(QVector<ProjectHistoryEntry> &entries, const QString &path,
	const QString &kind, qint64 nowMs, int maxEntries = 50);

/// 按 lastOpenedMs 降序去重并截断，供设置加载时清洗损坏/越界数据。
QVector<ProjectHistoryEntry> sanitizeRecentProjects(const QVector<ProjectHistoryEntry> &entries,
	int maxEntries = 50);

/// 返回菜单顶部显示的最近项目；count <=0 表示不限。
QVector<ProjectHistoryEntry> topRecentProjects(const QVector<ProjectHistoryEntry> &entries,
	int count);

/// 在“所有项目”对话框中按项目名或完整路径过滤，保持最近优先顺序。
QVector<ProjectHistoryEntry> filterRecentProjects(const QVector<ProjectHistoryEntry> &entries,
	const QString &query);

/// 从历史中删除一个不存在或用户明确移除的路径。
void removeRecentProject(QVector<ProjectHistoryEntry> &entries, const QString &path);

} // namespace project

} // namespace svedit
