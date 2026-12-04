// 问题汇总面板：按文件/来源分组展示内置检查结果，支持范围、来源、档位与文本筛选。
#pragma once

#include "issues/Issues.h"

#include <QSet>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

class QAction;
class QDockWidget;
class QLabel;
class QLineEdit;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace svedit {

class CompactToolButton;
class DockPageTabs;
class PanelMenuButton;

class IssuesPanel : public QWidget {
	Q_OBJECT

public:
	struct FilterState {
		bool projectScope = true;
		QString source; ///< 空 = 全部内置来源
		int severity = 0; ///< 0 全部 / 1 仅错误 / 2 警告及以上 / 3 提示及以上
		int group = 0; ///< 0 按文件 / 1 按来源
		QString text;
	};

	explicit IssuesPanel(QWidget *parent = nullptr);

	/// 绑定所在 dock：头行末尾出现「⋯」面板菜单与固定关闭 ×，dock 的标题栏被摘掉。
	void setPanelDock(QDockWidget *dock);
	/// 日志页正在运行外部工具时，“日志”切换按钮带一个点。
	void setLogRunning(bool running);

	void setIssues(const QVector<issues::Issue> &issues);
	/// 外部来源（如 lint:slang）的显示名；来源键仍用于筛选与持久化。
	void setSourceTitles(const QHash<QString, QString> &titles);
	/// 只显示指定来源；空字符串表示全部内置来源。
	void setSourceFilter(const QString &source);
	/// 「当前」范围使用的文件（绝对路径）；空表示没有可限定的文件。
	void setCurrentFile(const QString &file);
	/// 没有打开项目时「项目」范围没有意义：禁用并回到「当前」。
	void setProjectAvailable(bool available);
	/// 位置列相对路径的基准目录（通常是工作目录根）；空则只显示文件名。
	void setLocationBaseDir(const QString &dir);

	FilterState filterState() const;
	/// 恢复筛选条件并重建；不发出 filterChanged（用于按项目恢复）。
	void setFilterState(const FilterState &state);
	bool projectScope() const;

	/// 主题切换后按新档位色重发一次。
	void refreshColors();

	/// 表头右键隐藏的列（`source` / `location`；问题列与严重度图标列不可隐藏）。
	QStringList hiddenColumns() const;
	/// 恢复隐藏列并立即应用；不发出 columnVisibilityChanged（用于启动时恢复）。
	void setHiddenColumns(const QStringList &columns);

signals:
	void issueActivated(const QString &file, int line, int column);
	void refreshRequested();
	void filterChanged();
	void columnVisibilityChanged(const QStringList &hidden);
	/// 请求切到同一输出坞里的日志页。
	void logRequested();
	/// 请求切到同一输出坞里的终端页。
	void terminalRequested();
	/// 打开输出坞设置弹层（anchor 为被点击的 ⚙）。
	void dockSettingsRequested(QWidget *anchor);
	/// 右键「在日志中定位」：origin 形如 lint:<tool-id>，message 为问题原文。
	void logLocateRequested(const QString &origin, const QString &message);
	/// 当前筛选结果条数，供日志页的“问题 N”按钮显示。
	void issueCountChanged(int count);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void showItemContextMenu(const QPoint &pos);

private:
	void rebuild();
	void rebuildSourceMenu();
	void rebuildSeverityMenu();
	void rebuildGroupMenu();
	void updateButtons();
	void addIssueItem(QTreeWidgetItem *parent, const issues::Issue &issue);
	void showColumnHeaderMenu(const QPoint &pos);
	void applyColumnVisibility();
	QString sourceTitle(const QString &origin) const;
	/// 窗口缩放时把剩余宽度只补进问题列，来源/位置保持用户设定的宽度。
	void fillMessageColumn();

	PanelMenuButton *m_panelMenu = nullptr;
	DockPageTabs *m_tabs = nullptr;
	CompactToolButton *m_closeButton = nullptr;
	QDockWidget *m_panelDock = nullptr;
	QToolButton *m_scopeButton = nullptr;
	QToolButton *m_sourceButton = nullptr;
	QToolButton *m_severityButton = nullptr;
	QToolButton *m_groupButton = nullptr;
	QLineEdit *m_search = nullptr;
	QTreeWidget *m_tree = nullptr;
	QLabel *m_status = nullptr;
	QLabel *m_liveLabel = nullptr;

	QVector<issues::Issue> m_issues;
	QString m_currentFile;
	QString m_locationBaseDir;
	QHash<QString, QString> m_sourceTitles;
	QAction *m_projectScopeAction = nullptr;
	bool m_projectAvailable = false;
	bool m_scopeUserSelected = false;
	bool m_fillingColumns = false;
	FilterState m_filter;
	int m_visibleLimit = 800;
	QSet<QString> m_collapsedGroups;
	/// 无位置汇总行默认收起；这里记「展开过」的 key（与 m_collapsedGroups 语义相反）。
	QSet<QString> m_expandedNoLoc;
	QStringList m_hiddenColumns;
};

} // namespace svedit
