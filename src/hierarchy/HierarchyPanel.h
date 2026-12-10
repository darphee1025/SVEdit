// 项目模块层次面板：实例树 + 项目文件列表；双击跳转，右键可打开模块定义。
#pragma once

#include "app/Theme.h"
#include "project/ProjectIndex.h"
#include "app/TreeExpansionMemory.h"

#include <QStackedWidget>
#include <QWidget>

class QDockWidget;
class QLabel;
class QMenu;
class QPoint;
class QStackedWidget;
class QTimer;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;

namespace svedit {

class PanelMenuButton;

class TextInputController;
class TextInputEdit;
class FilterHighlightDelegate;

class HierarchyPanel : public QWidget {
	Q_OBJECT

public:
	explicit HierarchyPanel(QWidget *parent = nullptr);
	/// 绑定所在 dock：头行末尾出现「⋯」面板菜单，dock 的标题栏被摘掉。
	/// 传 nullptr（例如大纲嵌入项目层次时）按钮隐藏。
	void setPanelDock(QDockWidget *dock);

	void setProject(const project::ResolvedProject &project, const project::ProjectIndex &index);
	void clear();

	/// 与主窗口共用内置拼音控制器和开关。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

	int rootItemCount() const;
	int fileItemCount() const;
	/// 当前是否在「文件」视图（配置/include 树）。
	bool filesMode() const { return m_stack && m_stack->currentIndex() == 1; }
	/// 切换模块层次/文件视图，不改变聚焦模块。
	void setFilesMode(bool files);
	/// F3 等键盘入口：激活当前层次/文件项（打开定义或实例位置）。
	void activateCurrent();

	/// 只显示该模块及其子模块（同名实例都保留为顶层）；返回是否找到。
	bool focusModule(const QString &moduleName);
	/// 取消聚焦，恢复完整项目层次（工具栏 TOP 按钮）。
	void clearModuleFocus();
	bool moduleFocused() const { return !m_focusModule.isEmpty(); }
	/// 当前聚焦的模块名；未聚焦为空。关闭项目时随项目状态一起保存。
	QString focusedModule() const { return m_focusModule; }

	/// 主题切换后重发状态行：状态色来自当前主题的语义档位，不再硬编码。
	void refreshStatusColor();

	/// 供测试：底部项目信息悬停菜单（内容在悬停时重建）。
	QMenu *infoMenu() const { return m_infoMenu; }

signals:
	void locationActivated(const QString &path, int line);
	/// 绘制模块图：moduleName 的定义；fromInstance 时用 contextPath 作为标题上下文。
	void moduleDiagramRequested(const QString &moduleName, const QString &definitionFile,
		int definitionLine, const QString &contextPath, bool fromInstance);
	/// 右键「接线到其他模块…」：在**父模块**的模块图里，把这个实例作为起点接线。
	/// parentModule 是父模块名；instanceName 是本行实例名。
	void wireUpRequested(const QString &parentModule, const QString &instanceName);
	void refreshRequested();

private:
	PanelMenuButton *m_panelMenu = nullptr;
	/// 右键菜单里「接线到其他模块…」对应的父模块名（空 = 用本行模块）。
	QString m_wireUpParentModule;
	struct WarningInfo {
		QString text;
		QString file;
		int line = -1;
	};

	void addNode(QTreeWidgetItem *parent, const project::HierarchyNode &node, bool isRoot,
		bool focusRoot = false);
	int addFocusMatches(const QVector<project::HierarchyNode> &nodes, const QString &moduleName);
	void rebuildTree();
	void updateFocusButton();
	void updateFocusStatus();
	/// 记录档位 + 摘要 + 悬停，并按当前主题色刷新状态行（聚焦态优先显示聚焦行）。
	void setStatusLine(SemanticTier tier, const QString &summary, const QString &tooltip);
	void activateItem(QTreeWidgetItem *item, bool preferDefinition = false);
	void showContextMenu(const QPoint &pos);
	void applyFilter();
	/// 过滤口径：模块树按行上看得见的名字；文件视图按「文件名，除非关键字带路径分隔符才按路径」。
	enum class FilterRowKind { ModuleName, FileRow };
	/// 递归过滤一棵子树，返回该行是否留下；只展开「后代里有命中」的枝干。
	bool filterItem(QTreeWidgetItem *item, const QString &needle, FilterRowKind kind);
	/// 文件视图某一行的路径（文件行取定义路径，`.f` 行取自身路径，虚拟分组没有路径）。
	static QString fileRowPath(QTreeWidgetItem *item);
	void populateFileTree(const project::ResolvedProject &project,
		const project::ProjectIndex &index);
	void activateFileItem(QTreeWidgetItem *item, bool openGroup);
	void updateModeButton();
	QTreeWidget *currentTree() const;
	void rebuildInfoMenu();
	void showInfoMenu();
	Q_INVOKABLE void showProjectInfoDialog();
	bool eventFilter(QObject *watched, QEvent *event) override;

	QStackedWidget *m_stack = nullptr;
	QTreeWidget *m_tree = nullptr;
	QTreeWidget *m_files = nullptr;
	FilterHighlightDelegate *m_treeDelegate = nullptr;
	FilterHighlightDelegate *m_filesDelegate = nullptr;
	/// 模块树与文件视图各自的展开记忆：刷新/重新加载后按用户留下的形状铺开。
	TreeExpansionMemory m_treeMemory;
	TreeExpansionMemory m_filesMemory;
	/// 上一次 setProject 的项目标识；换项目时展开记忆作废。
	QString m_projectKey;
	QLabel *m_status = nullptr;
	QToolButton *m_modeButton = nullptr;
	QToolButton *m_topButton = nullptr;
	QToolButton *m_refresh = nullptr;
	TextInputEdit *m_filter = nullptr;
	QMenu *m_infoMenu = nullptr;
	QTimer *m_infoTimer = nullptr;
	QStringList m_warnings;
	QVector<WarningInfo> m_warningInfos;
	QStringList m_projectFiles;
	int m_fileCount = 0;
	int m_missingCount = 0;
	int m_moduleCount = 0;
	int m_instanceCount = 0;
	int m_unresolvedCount = 0;
	int m_duplicateCount = 0;
	bool m_projectLoaded = false;
	QVector<project::HierarchyNode> m_roots;
	QString m_focusModule;
	SemanticTier m_statusTier = SemanticTier::Success;
	QString m_statusSummary;
	QString m_statusTooltip;
};

} // namespace svedit
