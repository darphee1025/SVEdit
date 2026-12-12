// 任务/书签面板：汇总注释中的任务标签，支持范围、排序与标签过滤。
#pragma once

#include "tasks/TaskScanner.h"

#include <QWidget>

class QDockWidget;
class QAction;
class QLabel;
class QMenu;
class QToolButton;
class QTreeWidget;

namespace svedit {

class PanelMenuButton;

class TasksPanel : public QWidget {
	Q_OBJECT

public:
	explicit TasksPanel(QWidget *parent = nullptr);
	/// 绑定所在 dock：头行末尾出现「⋯」面板菜单，dock 的标题栏被摘掉。
	/// 传 nullptr（例如大纲嵌入项目层次时）按钮隐藏。
	void setPanelDock(QDockWidget *dock);

	void setTasks(const QVector<tasks::TaskItem> &tasks);
	void setTags(const QVector<TaskTag> &tags);
	/// 主题切换后按新的语义色重建列表（优先级颜色随主题推导）。
	void refreshColors();
	void setProjectAvailable(bool available);
	bool projectScope() const;

signals:
	void scopeChanged(bool project);
	void refreshRequested();
	void taskActivated(const QString &file, int line);

private:
	PanelMenuButton *m_panelMenu = nullptr;
	void rebuild();
	void rebuildTagFilter();
	void updateScopeButton();
	void updateSortButton();
	void updateTagButton();

	QVector<tasks::TaskItem> m_tasks;
	QVector<TaskTag> m_tags;
	QToolButton *m_scopeButton = nullptr;
	QToolButton *m_sortButton = nullptr;
	QToolButton *m_tagFilterButton = nullptr;
	QMenu *m_scopeMenu = nullptr;
	QMenu *m_sortMenu = nullptr;
	QMenu *m_tagMenu = nullptr;
	QAction *m_projectAction = nullptr;
	int m_scopeIndex = 1;
	bool m_projectAvailable = false;
	bool m_scopeUserSelected = false;
	int m_sortIndex = 0;
	QString m_tagFilterKey;
	QTreeWidget *m_tree = nullptr;
	QLabel *m_status = nullptr;
};

} // namespace svedit
