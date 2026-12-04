// 输出坞三页签：固定顺序、激活态样式与计数/运行标记。
#include "app/DockPageTabs.h"

#include <QSignalSpy>
#include <QToolButton>
#include <QtTest>

using svedit::DockPageTabs;

class TestDockPageTabs : public QObject {
	Q_OBJECT

private slots:
	void orderIsFixedAndActiveStyleMoves() {
		DockPageTabs tabs;
		tabs.resize(240, 32);
		tabs.show();
		QTest::qWait(0);
		auto *log = tabs.findChild<QToolButton *>(QStringLiteral("dockTabLog"));
		auto *issues = tabs.findChild<QToolButton *>(QStringLiteral("dockTabIssues"));
		auto *terminal = tabs.findChild<QToolButton *>(QStringLiteral("dockTabTerminal"));
		QVERIFY(log && issues && terminal);
		QCOMPARE(log->text(), QStringLiteral("日志"));
		QCOMPARE(issues->text(), QStringLiteral("问题"));
		QCOMPARE(terminal->text(), QStringLiteral("终端"));
		QVERIFY2(log->x() < issues->x() && issues->x() < terminal->x(),
			"页签顺序必须是 日志 → 问题 → 终端");

		tabs.setActivePage(DockPageTabs::Page::Log);
		QVERIFY(log->styleSheet().contains(QStringLiteral("border-bottom")));
		QVERIFY(!issues->styleSheet().contains(QStringLiteral("border-bottom")));
		QVERIFY(!terminal->styleSheet().contains(QStringLiteral("border-bottom")));

		tabs.setActivePage(DockPageTabs::Page::Issues);
		QVERIFY(!log->styleSheet().contains(QStringLiteral("border-bottom")));
		QVERIFY(issues->styleSheet().contains(QStringLiteral("border-bottom")));
		QCOMPARE(issues->accessibleDescription(), QStringLiteral("当前页"));

		tabs.setActivePage(DockPageTabs::Page::Terminal);
		QVERIFY(terminal->styleSheet().contains(QStringLiteral("border-bottom")));
		QVERIFY(!issues->styleSheet().contains(QStringLiteral("border-bottom")));
	}

	void clicksEmitPageRequests() {
		DockPageTabs tabs;
		tabs.show();
		auto *log = tabs.findChild<QToolButton *>(QStringLiteral("dockTabLog"));
		auto *issues = tabs.findChild<QToolButton *>(QStringLiteral("dockTabIssues"));
		auto *terminal = tabs.findChild<QToolButton *>(QStringLiteral("dockTabTerminal"));
		QVERIFY(log && issues && terminal);
		QSignalSpy logSpy(&tabs, &DockPageTabs::logRequested);
		QSignalSpy issuesSpy(&tabs, &DockPageTabs::issuesRequested);
		QSignalSpy terminalSpy(&tabs, &DockPageTabs::terminalRequested);
		log->click();
		issues->click();
		terminal->click();
		QCOMPARE(logSpy.count(), 1);
		QCOMPARE(issuesSpy.count(), 1);
		QCOMPARE(terminalSpy.count(), 1);
	}

	void countAndRunningMarkersStayInsideTheirTabs() {
		DockPageTabs tabs;
		auto *log = tabs.findChild<QToolButton *>(QStringLiteral("dockTabLog"));
		auto *issues = tabs.findChild<QToolButton *>(QStringLiteral("dockTabIssues"));
		QVERIFY(log && issues);
		tabs.setIssueCount(3);
		QVERIFY(issues->text().contains(QStringLiteral("3")));
		QCOMPARE(log->text(), QStringLiteral("日志"));
		tabs.setLogRunning(true);
		QVERIFY(log->text().contains(QStringLiteral("●")));
		QVERIFY(issues->text().contains(QStringLiteral("3")));
		tabs.setLogRunning(false);
		tabs.setIssueCount(0);
		QCOMPARE(log->text(), QStringLiteral("日志"));
		QCOMPARE(issues->text(), QStringLiteral("问题"));
	}
};

QTEST_MAIN(TestDockPageTabs)
#include "tst_dock_page_tabs.moc"
