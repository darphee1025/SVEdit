// 输出坞三页签：日志 / 问题 / 终端。三个面板共用同一顺序与激活态样式。
#pragma once

#include <QWidget>

class QToolButton;

namespace svedit {

class CompactToolButton;

class DockPageTabs : public QWidget {
	Q_OBJECT

public:
	enum class Page {
		Log = 0,
		Issues,
		Terminal,
	};
	Q_ENUM(Page)

	explicit DockPageTabs(QWidget *parent = nullptr);

	void setActivePage(Page page);
	Page activePage() const { return m_active; }
	/// 日志运行时在“日志”后加 ●（问题页原先的行为，三页统一保留这个信息位）。
	void setLogRunning(bool running);
	/// 问题数量大于 0 时显示“问题 N”（日志页原先的行为）。
	void setIssueCount(int count);
	QToolButton *buttonFor(Page page) const;

signals:
	void logRequested();
	void issuesRequested();
	void terminalRequested();

private:
	void refreshStyles();
	void refreshLabels();

	CompactToolButton *m_logTab = nullptr;
	CompactToolButton *m_issuesTab = nullptr;
	CompactToolButton *m_terminalTab = nullptr;
	Page m_active = Page::Log;
	bool m_logRunning = false;
	int m_issueCount = 0;
};

} // namespace svedit
