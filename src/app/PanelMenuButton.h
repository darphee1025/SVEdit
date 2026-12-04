#ifndef SVEDIT_PANELMENUBUTTON_H
#define SVEDIT_PANELMENUBUTTON_H

#include "Theme.h"

class QDockWidget;
class QMenu;

namespace svedit {

/// 面板头行右端的「⋯」菜单按钮：替代 dock 标题栏上的浮动 / 关闭两颗按钮。
///
/// 绑定 dock 后它会把该 dock 的标题栏换成一个空 widget（停靠时不占竖向空间），
/// 并在头行末尾提供「浮动为独立窗口 / 停靠回原位」「关闭此面板」两个动作。
///
/// 关键边界：浮动出来的窗口需要标题栏才能拖动和关闭，所以 dock 一旦转为浮动，
/// 这里立刻恢复默认标题栏；重新停靠时再摘掉。没绑定 dock 的面板（例如
/// 「大纲嵌入项目层次」时的内嵌大纲）按钮整体隐藏，避免出现无效动作。
class PanelMenuButton : public CompactToolButton {
	Q_OBJECT

public:
	explicit PanelMenuButton(QWidget *parent = nullptr);

	/// 绑定目标 dock；传 nullptr 表示解绑并恢复该 dock 的默认标题栏。
	void setDock(QDockWidget *dock);
	QDockWidget *dock() const { return m_dock; }

private:
	void applyTitleBar(bool showDefault);

	QDockWidget *m_dock = nullptr;
	/// 点击时按当前浮动状态重建动作
	QMenu *m_menu = nullptr;
	/// 交给 dock 持有的空标题栏；所有权在 dock 手里，摘除后本地指针置空。
	QWidget *m_hiddenTitleBar = nullptr;
};

} // namespace svedit

#endif // SVEDIT_PANELMENUBUTTON_H
