#include "PanelMenuButton.h"

#include <QDockWidget>
#include <QMenu>
#include <QWidget>

namespace svedit {

PanelMenuButton::PanelMenuButton(QWidget *parent)
	: CompactToolButton(parent) {
	setObjectName(QStringLiteral("panelMenuButton"));
	setText(QStringLiteral("⋯"));
	setToolTip(QStringLiteral("面板菜单：浮动 / 关闭"));
	styleMenuButton(this);
	m_menu = new QMenu(this);
	setPopupMode(QToolButton::InstantPopup);
	setMenu(m_menu);
	// 文字与可用性跟着当前停靠状态走，所以在弹出前重建
	connect(m_menu, &QMenu::aboutToShow, this, [this] {
		m_menu->clear();
		if (!m_dock)
			return;
		QAction *floatAction = m_menu->addAction(m_dock->isFloating()
			? QStringLiteral("停靠回原位") : QStringLiteral("浮动为独立窗口"));
		connect(floatAction, &QAction::triggered, this, [this] {
			if (m_dock)
				m_dock->setFloating(!m_dock->isFloating());
		});
		m_menu->addSeparator();
		QAction *closeAction = m_menu->addAction(QStringLiteral("关闭此面板"));
		closeAction->setToolTip(QStringLiteral("可在「视图」菜单里再打开"));
		connect(closeAction, &QAction::triggered, this, [this] {
			if (m_dock)
				m_dock->close();
		});
	});
	// 没绑定 dock 之前不出现，避免给内嵌面板挂一组无效动作
	setVisible(false);
}

void PanelMenuButton::applyTitleBar(bool showDefault) {
	if (!m_dock)
		return;
	if (showDefault) {
		// 传 nullptr 会恢复默认标题栏并删掉我们塞进去的空 widget，本地指针同步清空
		m_dock->setTitleBarWidget(nullptr);
		m_hiddenTitleBar = nullptr;
	} else {
		m_hiddenTitleBar = new QWidget(m_dock);
		m_hiddenTitleBar->setFixedHeight(0);
		m_dock->setTitleBarWidget(m_hiddenTitleBar);
	}
}

void PanelMenuButton::setDock(QDockWidget *dock) {
	if (dock == m_dock)
		return;
	if (m_dock) {
		QDockWidget *previous = m_dock;
		applyTitleBar(true);
		disconnect(previous, nullptr, this, nullptr);
	}
	m_dock = dock;
	if (m_dock) {
		applyTitleBar(false);
		// 浮动出来的窗口没有标题栏就没法拖动/关闭：浮动时恢复，重新停靠时再摘掉
		connect(m_dock, &QDockWidget::topLevelChanged, this, [this](bool floating) {
			applyTitleBar(floating);
		});
	}
	setVisible(m_dock != nullptr);
}

} // namespace svedit
