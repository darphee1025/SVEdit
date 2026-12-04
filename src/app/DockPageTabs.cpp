#include "app/DockPageTabs.h"

#include "app/Theme.h"

#include <QHBoxLayout>
#include <QToolButton>

namespace svedit {

namespace {

QString activeTabStyle()
{
	// 非激活项保持头行按钮的普通文字；激活项用主题 link 色 + 2px 下划线。
	// 颜色与下划线都走 palette 角色，切换主题时不需要重写 QSS。
	return QStringLiteral(
		"QToolButton { color: palette(link); font-weight: 700;"
		" border-bottom: 2px solid palette(link); border-radius: 0px;"
		" padding-bottom: 0px; }"
		// 鼠标停在当前页时保持下划线，不要退回普通按钮的灰色 hover 方框。
		"QToolButton:hover { background: transparent; border-color: transparent;"
		" border-bottom: 2px solid palette(link); }"
		"QToolButton:pressed { background: palette(midlight); border-color: transparent;"
		" border-bottom: 2px solid palette(link); }");
}

} // namespace

DockPageTabs::DockPageTabs(QWidget *parent)
	: QWidget(parent) {
	setObjectName(QStringLiteral("dockPageTabs"));
	setAccessibleName(QStringLiteral("输出坞页面"));
	auto *layout = new QHBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(3);

	m_logTab = new CompactToolButton(this);
	m_logTab->setObjectName(QStringLiteral("dockTabLog"));
	m_logTab->setToolTip(QStringLiteral("切换到日志页"));
	stylePanelHeaderButton(m_logTab);
	connect(m_logTab, &QToolButton::clicked, this, &DockPageTabs::logRequested);
	layout->addWidget(m_logTab);

	m_issuesTab = new CompactToolButton(this);
	m_issuesTab->setObjectName(QStringLiteral("dockTabIssues"));
	m_issuesTab->setToolTip(QStringLiteral("切换到问题页"));
	stylePanelHeaderButton(m_issuesTab);
	connect(m_issuesTab, &QToolButton::clicked, this, &DockPageTabs::issuesRequested);
	layout->addWidget(m_issuesTab);

	m_terminalTab = new CompactToolButton(this);
	m_terminalTab->setObjectName(QStringLiteral("dockTabTerminal"));
	m_terminalTab->setToolTip(QStringLiteral("切换到终端页"));
	stylePanelHeaderButton(m_terminalTab);
	connect(m_terminalTab, &QToolButton::clicked, this, &DockPageTabs::terminalRequested);
	layout->addWidget(m_terminalTab);

	refreshLabels();
	refreshStyles();
}

void DockPageTabs::setActivePage(Page page)
{
	m_active = page;
	refreshStyles();
}

void DockPageTabs::setLogRunning(bool running)
{
	if (m_logRunning == running)
		return;
	m_logRunning = running;
	refreshLabels();
}

void DockPageTabs::setIssueCount(int count)
{
	const int next = qMax(0, count);
	if (m_issueCount == next)
		return;
	m_issueCount = next;
	refreshLabels();
}

QToolButton *DockPageTabs::buttonFor(Page page) const
{
	switch (page) {
	case Page::Log:
		return m_logTab;
	case Page::Issues:
		return m_issuesTab;
	case Page::Terminal:
		return m_terminalTab;
	}
	return nullptr;
}

void DockPageTabs::refreshStyles()
{
	const auto apply = [this](CompactToolButton *button, Page page) {
		if (!button)
			return;
		// 先恢复头行按钮的基准样式，再给当前页追加蓝字 + 下划线。
		stylePanelHeaderButton(button);
		const bool active = m_active == page;
		if (active) {
			button->setStyleSheet(button->styleSheet() + activeTabStyle());
			button->setAccessibleDescription(QStringLiteral("当前页"));
		} else {
			button->setAccessibleDescription(QString());
		}
	};
	apply(m_logTab, Page::Log);
	apply(m_issuesTab, Page::Issues);
	apply(m_terminalTab, Page::Terminal);
}

void DockPageTabs::refreshLabels()
{
	if (m_logTab)
		m_logTab->setText(m_logRunning ? QStringLiteral("日志 ●") : QStringLiteral("日志"));
	if (m_issuesTab) {
		m_issuesTab->setText(m_issueCount > 0
			? QStringLiteral("问题 %1").arg(m_issueCount) : QStringLiteral("问题"));
	}
	if (m_terminalTab)
		m_terminalTab->setText(QStringLiteral("终端"));
}

} // namespace svedit
