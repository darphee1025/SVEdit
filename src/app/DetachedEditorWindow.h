// 从主窗口标签栏拖出的独立编辑窗口：标签栏 + 编辑区 + 路径栏 + 状态行。
// 没有菜单栏与大纲/问题/搜索面板；关闭时由主窗口按设置归位或关闭其中的标签。
#pragma once

#include <QWidget>

class QLabel;
class QTabWidget;

namespace svedit {

class MainWindow;
class PathBar;

class DetachedEditorWindow : public QWidget {
	Q_OBJECT

public:
	explicit DetachedEditorWindow(MainWindow *owner, QWidget *parent = nullptr);

	/// 主窗口创建的标签组挂进来（放在路径栏上方）。
	void attachGroup(QTabWidget *group);
	QTabWidget *group() const { return m_group; }
	PathBar *pathBar() const { return m_pathBar; }
	/// 状态行摘要：「行 x, 列 y · UTF-8 · LF · SystemVerilog」。
	void setStatusText(const QString &text);

signals:
	/// 用户点关闭：由主窗口按设置决定归位或关闭标签；处理完调用 closeNow()。
	void closeRequested();
	/// 窗口重新获得激活：主窗口据此把本窗口的标签组设为当前编辑器上下文。
	void activated();

protected:
	void closeEvent(QCloseEvent *event) override;
	void changeEvent(QEvent *event) override;

public:
	/// 主窗口处理完关闭策略后调用：放行这一次 close。
	void closeNow();

private:
	MainWindow *m_owner = nullptr;
	QTabWidget *m_group = nullptr;
	PathBar *m_pathBar = nullptr;
	QLabel *m_status = nullptr;
	bool m_allowClose = false;
};

} // namespace svedit
