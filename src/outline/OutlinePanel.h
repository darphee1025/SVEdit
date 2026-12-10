// 当前文件大纲（R11）：module/interface/package/class + 参数/端口/信号/函数任务。
// 词法级结果，不冒充 elaboration；未闭合或无法解析时如实标注，不伪造层次。
#pragma once

#include "app/Theme.h"
#include "hdl/HdlStructure.h"
#include "outline/OutlineModel.h"
#include "app/TreeExpansionMemory.h"

#include <QWidget>

class QDockWidget;
class QLabel;
class QTreeWidget;
class QTreeWidgetItem;

namespace svedit {

class PanelMenuButton;

class TextInputController;
class TextInputEdit;
class FilterHighlightDelegate;

class OutlinePanel : public QWidget {
	Q_OBJECT

public:
	explicit OutlinePanel(QWidget *parent = nullptr);
	/// 绑定所在 dock：头行末尾出现「⋯」面板菜单，dock 的标题栏被摘掉。
	/// 传 nullptr（例如大纲嵌入项目层次时）按钮隐藏。
	void setPanelDock(QDockWidget *dock);

	void setDocument(const hdl::HdlDocument &document, const QString &sourceKey = QString());
	/// 通用大纲（非 HDL，如 Python）：纯「名称 + 行号 + 嵌套」，点击只跳行。
	/// 状态行由调用方按语言措辞给出；summary 为空只清状态行。
	void setEntries(const QVector<outline::Entry> &entries, const QString &summary,
		const QString &tooltip, bool warning, const QString &sourceKey = QString());
	void setUnavailable(const QString &reason);
	void clear();

	/// 主题切换后重发状态行：状态色来自当前主题的语义档位，不再硬编码。
	void refreshStatusColor();

	/// 与主窗口共用内置拼音控制器和开关。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

	/// 供测试/自动化：读取树内容。
	QTreeWidget *treeWidget() const { return m_tree; }
	/// F3 等键盘入口：激活当前大纲项（跳到对应行）。
	void activateCurrent();
	/// 按名称过滤大纲；空串恢复全部。匹配项及其祖先保持可见并展开。
	void applyFilter(const QString &text);

	/// 在信号（其次端口）中查找 text 里的标识符，展开祖先并选中、居中。
	/// text 可以是单个名称，也可以是包含名称的选区；找到时 via matched 返回实际名称。
	bool focusSignal(const QString &text, QString *matched = nullptr);

signals:
	/// 0 基行号；用户点击普通大纲项时发出。
	void lineActivated(int line);
	/// 端口项：hintLine 是端口在结构中的行号，主窗口据此定位到 input/output 行。
	void portActivated(const QString &name, int hintLine);
	/// 信号项：主窗口维护“定义→赋值→使用”循环。
	void signalActivated(const QString &name, int hintLine);
	/// 参数项：主窗口用与信号相同的循环模式浏览参数位置。
	void parameterActivated(const QString &name, int hintLine);
	/// 大纲右键“复制信号路径”：name 为信号/端口名，line 为声明行。
	void copySignalPathRequested(const QString &name, int line);
	/// 大纲右键“加入模块图”：name 为信号/端口名，line 为声明行。
	void addToDiagramRequested(const QString &name, int line);
	/// 大纲右键“绘制模块图”：实例先按实例展开，缺层次时回退模块定义。
	void drawModuleDiagramRequested(const QString &moduleName, const QString &contextPath,
		bool fromInstance);
	/// 大纲右键「接线到其他模块…」/「从此端口接线…」：在模块图里把端口连到另一个模块。
	/// moduleName 是当前模块；portName 非空表示从该端口出发（空 = 模块级）。
	void wireUpRequested(const QString &moduleName, const QString &portName);
	/// 双击子模块：要求打开该模块定义（与项目层次双击一致）。
	void instanceDefinitionRequested(const QString &moduleName, int line);
	/// 「隐式」分组右键：补 wire 声明。netName 非空只修那一处，空表示本文件全部。
	void implicitFixRequested(const QString &netName);
	/// 「隐式」分组右键：本文件不再标记隐式线网。
	void implicitMarksToggled(bool enabled);

private:
	PanelMenuButton *m_panelMenu = nullptr;
	void addUnit(const hdl::HdlUnit &unit, const hdl::HdlDocument &document);
	void addEntry(QTreeWidgetItem *parent, const outline::Entry &entry);
	void activateItem(QTreeWidgetItem *item, bool preferDefinition = false);
	void showContextMenu(const QPoint &pos);
	void setStatusLine(const QString &summary, const QString &tooltip, bool warning);
	/// 按当前主题的档位色重发状态行（主题切换时由主窗口调用）。
	void emitStatusLine();
	/// 重建前后的一对：换文档（sourceKey 变了）清空展开记忆，记下当前项与滚动位置；
	/// 构建完把默认展开记到每行，再按记忆还原。
	void beginRebuild(const QString &sourceKey);
	void finishRebuild();

	QTreeWidget *m_tree = nullptr;
	FilterHighlightDelegate *m_delegate = nullptr;
	TextInputEdit *m_filter = nullptr;
	QLabel *m_status = nullptr;
	TreeExpansionMemory m_memory;
	/// 上一次重建对应的文档标识（文件路径）；换文件时展开记忆作废。
	QString m_sourceKey;
	SemanticTier m_statusTier = SemanticTier::Success;
	QString m_statusSummary;
	QString m_statusTooltip;
};

} // namespace svedit
