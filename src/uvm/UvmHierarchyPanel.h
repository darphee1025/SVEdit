// UVM 层次面板：上方组件树、下方选中组件的端口/FIFO/句柄列表。
// 单击选择查看子元素，双击/Enter/F3 跳转。
#pragma once

#include "app/Theme.h"
#include "uvm/UvmIndex.h"
#include "app/TreeExpansionMemory.h"

#include <QWidget>

class QDockWidget;
class QLabel;
class QMenu;
class QPoint;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QStackedWidget;
class QTimer;

namespace svedit {

class PanelMenuButton;

class TextInputController;
class TextInputEdit;
class FilterHighlightDelegate;

class UvmHierarchyPanel : public QWidget {
	Q_OBJECT

public:
	/// 成员列表的继承范围：仅当前类 / 当前类 + 用户父类（排除 UVM 库）/ 全部。
	enum class MemberScope {
		OwnOnly = 0,
		UserParents = 1,
		All = 2,
	};

	explicit UvmHierarchyPanel(QWidget *parent = nullptr);
	/// 绑定所在 dock：头行末尾出现「⋯」面板菜单，dock 的标题栏被摘掉。
	/// 传 nullptr（例如大纲嵌入项目层次时）按钮隐藏。
	void setPanelDock(QDockWidget *dock);

	void setIndex(const uvm::UvmIndex &index);
	void clear();

	/// 与主窗口共用内置拼音控制器和开关。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

	int rootItemCount() const;
	int memberItemCount() const;
	int fileItemCount() const;
	bool filesMode() const { return m_filesMode; }
	QString selectedClassName() const;
	/// 成员列表的继承范围（顶部按钮/右键菜单切换，默认全部）。
	MemberScope memberScope() const { return m_memberScope; }
	void setMemberScope(MemberScope scope);
	/// 成员表列宽/隐藏列（跨会话由设置保存）。
	void setMemberColumnState(const QList<int> &widths, const QStringList &hiddenColumns);
	QList<int> memberColumnWidths() const;
	QStringList memberHiddenColumns() const;
	/// F3 等键盘入口：优先跳转当前成员，其次跳转当前组件。
	void activateCurrent();
	/// 供测试：悬停诊断菜单（内容在悬停时重建）。
	QMenu *diagnosticMenu() const { return m_diagMenu; }

	/// 主题切换后重发状态行：状态色来自当前主题的语义档位，不再硬编码。
	void refreshStatusColor();

signals:
	void locationActivated(const QString &path, int line);
	void refreshRequested();
	/// 用户拖动列宽或勾选隐藏列后发出；由主窗口写入设置。
	void memberColumnStateChanged(const QList<int> &widths, const QStringList &hiddenColumns);

private:
	PanelMenuButton *m_panelMenu = nullptr;
	/// 记录档位 + 摘要 + 悬停，并按当前主题色刷新状态行。
	void setStatusLine(SemanticTier tier, const QString &summary, const QString &tooltip);
	void emitStatusLine();
	void addNode(QTreeWidgetItem *parent, const uvm::Node &node, bool isRoot);
	const uvm::Node *nodeForItem(QTreeWidgetItem *item) const;
	void populateMembers(QTreeWidgetItem *item);
	bool activateNode(QTreeWidgetItem *item);
	bool activateMember(QTreeWidgetItem *item);
	void showTreeContextMenu(const QPoint &pos);
	void showMemberContextMenu(const QPoint &pos);
	void copyHierarchyPath(QTreeWidgetItem *item, const QPoint &globalPos);
	void applyFilter();
	bool filterItem(QTreeWidgetItem *item, const QString &needle);
	void showDiagnosticMenu();
	void showDiagnosticsDialog();
	void updateExpandCollapseButton();
	bool hasExpandedItems() const;
	void updateModeButton();
	void populateFileList(const uvm::UvmIndex &index);
	void activateFileItem(QTreeWidgetItem *item);
	void activateDiagnostic(int index);
	void rebuildDiagnosticMenu();
	void addMemberScopeMenu(QMenu *menu);
	void updateScopeButton();
	void showMemberHeaderMenu(const QPoint &pos);
	void applyMemberColumnWidths();
	void emitMemberColumnState();
	bool eventFilter(QObject *watched, QEvent *event) override;

	QVector<uvm::Node> m_roots;
	QStringList m_warnings;
	QVector<uvm::UvmDiagnostic> m_diagnostics;
	int m_classCount = 0;
	int m_componentClassCount = 0;
	int m_testClassCount = 0;
	int m_instanceCount = 0;
	int m_unresolvedCount = 0;

	QStackedWidget *m_viewStack = nullptr;
	QTreeWidget *m_tree = nullptr;
	FilterHighlightDelegate *m_treeDelegate = nullptr;
	FilterHighlightDelegate *m_filesDelegate = nullptr;
	QTreeWidget *m_files = nullptr;
	QWidget *m_membersBox = nullptr;
	QToolButton *m_modeButton = nullptr;
	QToolButton *m_scopeButton = nullptr;
	QToolButton *m_scopeArrow = nullptr;
	QMenu *m_scopeMenu = nullptr;
	QVector<QAction *> m_scopeActions;
	bool m_filesMode = false;
	QTreeWidget *m_members = nullptr;
	QLabel *m_selection = nullptr;
	QLabel *m_status = nullptr;
	QToolButton *m_expandCollapse = nullptr;
	QToolButton *m_refresh = nullptr;
	TextInputEdit *m_filter = nullptr;
	QMenu *m_diagMenu = nullptr;
	QTimer *m_diagTimer = nullptr;
	const uvm::UvmIndex *m_index = nullptr;
	/// 组件树与类文件列表各自的展开记忆：刷新/重建后按用户留下的形状铺开。
	TreeExpansionMemory m_treeMemory;
	TreeExpansionMemory m_filesMemory;
	MemberScope m_memberScope = MemberScope::All;
	QList<int> m_memberColumnWidths;
	QStringList m_memberHiddenColumns;
	bool m_applyingColumns = false;
	SemanticTier m_statusTier = SemanticTier::Success;
	QString m_statusSummary;
	QString m_statusTooltip;
};

} // namespace svedit
