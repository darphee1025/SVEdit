// 从源码注释中提取 FIXME/TODO/INFO/MARK 及用户自定义任务标签。
#pragma once

#include "settings/AppSettings.h"

#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QVector>

namespace svedit::tasks {

struct TaskItem {
	QString file;
	int line = -1; ///< 0 基
	QString tag;
	QString text;
	TaskPriority priority = TaskPriority::Medium;
	/// 标签在行内的起始列（QChar 口径，0 基）；编辑器用它给标签词单独上样式。
	int column = 0;
};

class TaskMatcher {
public:
	void setTags(const QVector<TaskTag> &tags);
	QVector<TaskItem> scan(const QString &text, const QString &filePath) const;

private:
	QVector<TaskTag> m_tags;
	QHash<QString, TaskTag> m_byLower;
	QRegularExpression m_pattern;
};

/// 只扫描 // 与 /* */ 注释；字符串中的标签不会被识别。标签大小写不敏感。
QVector<TaskItem> scanTasks(const QString &text, const QString &filePath,
	const QVector<TaskTag> &tags);

} // namespace svedit::tasks
