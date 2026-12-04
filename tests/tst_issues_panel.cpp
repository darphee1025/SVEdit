// 问题面板：按文件分组、来源/档位/范围/文本筛选与点击跳转。
#include "issues/IssuesPanel.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

using namespace svedit;

namespace {

issues::Issue makeIssue(const QString &file, int line, issues::Severity severity,
	const QString &origin, const QString &message) {
	issues::Issue issue;
	issue.file = file;
	issue.line = line;
	issue.column = 3;
	issue.severity = severity;
	issue.origin = origin;
	issue.message = message;
	return issue;
}

QVector<issues::Issue> sampleIssues(const QString &a, const QString &b) {
	return {
		makeIssue(a, 4, issues::Severity::Error, QStringLiteral("syntax"),
			QStringLiteral("括号未闭合：(")),
		makeIssue(a, 9, issues::Severity::Notice, QStringLiteral("implicit"),
			QStringLiteral("隐式线网 din")),
		makeIssue(b, 2, issues::Severity::Warning, QStringLiteral("project"),
			QStringLiteral("模块 top 重复定义 2 次")),
		makeIssue(QString(), -1, issues::Severity::Warning, QStringLiteral("uvm"),
			QStringLiteral("UVM 层次中有未解析的类")),
	};
}

QVector<QTreeWidgetItem *> issueRows(QTreeWidget *tree) {
	QVector<QTreeWidgetItem *> rows;
	for (QTreeWidgetItemIterator it(tree); *it; ++it) {
		QTreeWidgetItem *item = *it;
		if (!item->data(0, Qt::UserRole).toString().isEmpty()
			&& item->data(0, Qt::UserRole + 1).toInt() >= 0)
			rows.append(item);
	}
	return rows;
}

} // namespace

class TestIssuesPanel : public QObject {
	Q_OBJECT

private slots:
	void settingsGearLeadsHeaderAndEmits() {
		IssuesPanel panel;
		panel.resize(800, 400);
		panel.show();
		auto *gear = panel.findChild<QToolButton *>(
			QStringLiteral("issueSettingsButton"));
		auto *tabs = panel.findChild<QWidget *>(QStringLiteral("dockPageTabs"));
		QVERIFY(gear);
		QVERIFY(tabs);
		QTest::qWait(0);
		QVERIFY2(gear->x() < tabs->x(), "⚙ 应在三页切换按钮之前");
		QWidget *anchor = nullptr;
		connect(&panel, &IssuesPanel::dockSettingsRequested, &panel,
			[&anchor](QWidget *button) { anchor = button; });
		gear->click();
		QCOMPARE(anchor, static_cast<QWidget *>(gear));
	}

	void groupsByFileAndCountsRows() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		IssuesPanel panel;
		panel.setIssues(sampleIssues(a, b));
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);
		QCOMPARE(tree->topLevelItemCount(), 3); // uvm 无位置汇总 / a.sv / b.sv
		QTreeWidgetItem *band = tree->topLevelItem(0);
		QVERIFY2(band->text(1).contains(QStringLiteral("1 个警告")),
			qPrintable(band->text(1)));
		QCOMPARE(band->childCount(), 1);
		QVERIFY(!band->isExpanded()); // 汇总默认收起，点击展开看内容
		QVERIFY(tree->topLevelItem(1)->text(1).startsWith(QStringLiteral("a.sv")));
		QVERIFY(tree->topLevelItem(1)->text(1).contains(QStringLiteral("2")));
		QCOMPARE(tree->topLevelItem(1)->childCount(), 2);
		QCOMPARE(issueRows(tree).size(), 3); // 无位置条目不计入可跳转行

		auto *status = panel.findChild<QLabel *>(QStringLiteral("issueStatus"));
		QVERIFY(status != nullptr);
		QVERIFY2(status->text().contains(QStringLiteral("共 4 个问题")),
			qPrintable(status->text()));
		QVERIFY2(status->text().contains(QStringLiteral("错误 1")), qPrintable(status->text()));
		QVERIFY2(status->text().contains(QStringLiteral("警告 2")), qPrintable(status->text()));
		QVERIFY2(status->text().contains(QStringLiteral("提示 1")), qPrintable(status->text()));
	}

	void noLocationBandExpandsAndSurvivesRebuild() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		IssuesPanel panel;
		panel.resize(700, 400);
		panel.show();
		panel.setIssues(sampleIssues(a, dir.filePath(QStringLiteral("b.sv"))));
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);
		QTreeWidgetItem *band = tree->topLevelItem(0);
		QVERIFY(!band->isExpanded());
		QVERIFY(tree->visualItemRect(band->child(0)).isNull());

		tree->expandItem(band);
		QVERIFY(band->isExpanded());
		QVERIFY(!tree->visualItemRect(band->child(0)).isNull());
		QVERIFY2(band->child(0)->text(1).contains(QStringLiteral("未解析的类")),
			qPrintable(band->child(0)->text(1)));
		// 展开状态在同会话的重建后保留（下一次 Lint 收尾不会把展开中的汇总折回去）。
		panel.setIssues(sampleIssues(a, dir.filePath(QStringLiteral("b.sv"))));
		band = tree->topLevelItem(0);
		QVERIFY(band->isExpanded());

		tree->collapseItem(band);
		panel.setIssues(sampleIssues(a, dir.filePath(QStringLiteral("b.sv"))));
		band = tree->topLevelItem(0);
		QVERIFY(!band->isExpanded());
		// 点击汇总行本身（不是分支箭头）也要能展开。
		const QPoint center = tree->visualItemRect(band).center();
		QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, center);
		QVERIFY(band->isExpanded());
		QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, center);
		QVERIFY(!band->isExpanded());

		// 按来源分组时汇总行同样置顶，且不与来源分组重复计数。
		IssuesPanel::FilterState filter = panel.filterState();
		filter.group = 1;
		panel.setFilterState(filter);
		band = tree->topLevelItem(0);
		QVERIFY2(band->text(1).contains(QStringLiteral("1 个警告")),
			qPrintable(band->text(1)));
		QCOMPARE(band->childCount(), 1);

		// 无项目时范围固定为「当前文件」：无位置汇总行仍保留（问题不属于任何文件），
		// 否则无项目场景下汇总行永远不出现。
		IssuesPanel::FilterState currentOnly = panel.filterState();
		currentOnly.group = 0;
		currentOnly.projectScope = false;
		panel.setFilterState(currentOnly);
		panel.setCurrentFile(a);
		QTreeWidgetItem *bandCurrent = tree->topLevelItem(0);
		QVERIFY(bandCurrent != nullptr);
		QVERIFY2(bandCurrent->text(1).contains(QStringLiteral("1 个警告")),
			qPrintable(bandCurrent->text(1)));
	}

	void sourceAndSeverityFiltersNarrowTheList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		IssuesPanel panel;
		panel.setIssues(sampleIssues(a, b));
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);

		IssuesPanel::FilterState filter = panel.filterState();
		filter.source = QStringLiteral("implicit");
		panel.setFilterState(filter);
		QCOMPARE(issueRows(tree).size(), 1);
		QCOMPARE(issueRows(tree).first()->data(0, Qt::UserRole).toString(), a);

		filter = panel.filterState();
		filter.source.clear();
		filter.severity = 1; // 仅错误
		panel.setFilterState(filter);
		QCOMPARE(issueRows(tree).size(), 1);
		QVERIFY(issueRows(tree).first()->text(1).contains(QStringLiteral("括号未闭合")));

		filter = panel.filterState();
		filter.severity = 2; // 警告及以上
		panel.setFilterState(filter);
		QCOMPARE(issueRows(tree).size(), 2);

		auto *status = panel.findChild<QLabel *>(QStringLiteral("issueStatus"));
		QVERIFY2(status->text().contains(QStringLiteral("显示 3 / 共 4")),
			qPrintable(status->text()));
	}

	void externalSourceTitleAndRemoval() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		IssuesPanel panel;
		panel.setSourceTitles({{QStringLiteral("lint:slang"), QStringLiteral("slang")}});
		panel.setIssues({
			makeIssue(a, 1, issues::Severity::Error, QStringLiteral("lint:slang"),
				QStringLiteral("expected ';'")),
			makeIssue(b, 2, issues::Severity::Warning, QStringLiteral("implicit"),
				QStringLiteral("隐式线网 din")),
		});
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);
		panel.setSourceFilter(QStringLiteral("lint:slang"));
		QCOMPARE(issueRows(tree).size(), 1);
		QCOMPARE(issueRows(tree).first()->text(2), QStringLiteral("slang"));

		// 工具从设置里删除后，标题消失，筛选自动回到全部来源。
		panel.setSourceTitles({});
		QCOMPARE(panel.filterState().source, QString());
		QCOMPARE(issueRows(tree).size(), 2);
	}

	void currentScopeFollowsFile() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		IssuesPanel panel;
		panel.setIssues(sampleIssues(a, b));
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);

		IssuesPanel::FilterState filter = panel.filterState();
		filter.projectScope = false;
		panel.setFilterState(filter);
		panel.setCurrentFile(a);
		QCOMPARE(issueRows(tree).size(), 2);
		for (QTreeWidgetItem *item : issueRows(tree))
			QCOMPARE(item->data(0, Qt::UserRole).toString(), a);

		panel.setCurrentFile(b);
		QCOMPARE(issueRows(tree).size(), 1);
		QCOMPARE(issueRows(tree).first()->data(0, Qt::UserRole).toString(), b);
	}

	void projectScopeFollowsProjectAvailability() {
		IssuesPanel panel;
		QVERIFY(panel.projectScope());
		panel.setProjectAvailable(false);
		QVERIFY(!panel.projectScope());
		panel.setProjectAvailable(true);
		QVERIFY(panel.projectScope());
	}

	void textFilterMatchesMessageAndSource() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		IssuesPanel panel;
		panel.setIssues(sampleIssues(a, b));
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);

		IssuesPanel::FilterState filter = panel.filterState();
		filter.text = QStringLiteral("重复定义");
		panel.setFilterState(filter);
		QCOMPARE(issueRows(tree).size(), 1);
		QVERIFY(issueRows(tree).first()->text(1).contains(QStringLiteral("重复定义")));
	}

	void clickActivatesOnlyJumpableRows() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		IssuesPanel panel;
		panel.setIssues(sampleIssues(a, b));
		panel.resize(900, 420);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);
		tree->expandAll();
		QApplication::processEvents();

		QSignalSpy spy(&panel, &IssuesPanel::issueActivated);
		QTreeWidgetItem *row = issueRows(tree).first();
		const QRect rect = tree->visualItemRect(row);
		QVERIFY(rect.isValid());
		QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), row->data(0, Qt::UserRole).toString());
		QCOMPARE(spy.at(0).at(1).toInt(), row->data(0, Qt::UserRole + 1).toInt());

		QTreeWidgetItem *noLocation = nullptr;
		for (QTreeWidgetItemIterator it(tree); *it; ++it) {
			if ((*it)->data(0, Qt::UserRole + 1).toInt() == -1)
				noLocation = *it;
		}
		QVERIFY(noLocation != nullptr);
		QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier,
			tree->visualItemRect(noLocation).center());
		QCOMPARE(spy.count(), 1);
	}

	void columnsResizeAndHideFromHeaderMenu() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		IssuesPanel panel;
		panel.setIssues(sampleIssues(a, b));
		panel.resize(900, 420);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);
		QHeaderView *header = tree->header();
		QCOMPARE(header->sectionResizeMode(1), QHeaderView::Interactive);
		QCOMPARE(header->sectionResizeMode(2), QHeaderView::Interactive);
		QCOMPARE(header->sectionResizeMode(3), QHeaderView::Interactive);

		// 拖来源列只改来源列本身；问题列与位置列宽度保持不变（远端列不受牵连）。
		const int messageBefore = header->sectionSize(1);
		const int locationBefore = header->sectionSize(3);
		header->resizeSection(2, 140);
		QCoreApplication::processEvents();
		QCOMPARE(header->sectionSize(2), 140);
		QCOMPARE(header->sectionSize(1), messageBefore);
		QCOMPARE(header->sectionSize(3), locationBefore);
		// 拖位置列 likewise：问题列仍完全不变。
		header->resizeSection(3, 220);
		QCoreApplication::processEvents();
		QCOMPARE(header->sectionSize(3), 220);
		QCOMPARE(header->sectionSize(1), messageBefore);

		QSignalSpy spy(&panel, &IssuesPanel::columnVisibilityChanged);
		bool messageLocked = false;
		bool sawSourceToggle = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			QAction *source = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("问题"))
					messageLocked = action->isEnabled() == false;
				if (action->text() == QStringLiteral("来源"))
					source = action;
			}
			if (!source)
				return;
			sawSourceToggle = true;
			QTimer::singleShot(200, menu, &QMenu::close);
			QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
				menu->actionGeometry(source).center());
		});
		const QPoint pos(header->sectionSize(0) / 2, header->height() / 2);
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos, header->mapToGlobal(pos));
		QApplication::sendEvent(header, &event);
		QCoreApplication::processEvents();
		QVERIFY2(sawSourceToggle, "表头右键菜单缺少「来源」勾选项");
		QVERIFY2(messageLocked, "问题列必须锁定不可隐藏");
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.at(0).at(0).toStringList(), QStringList{QStringLiteral("source")});
		QVERIFY(tree->isColumnHidden(2));
		QVERIFY(!tree->isColumnHidden(3));

		// 程序化恢复与清洗：不认识的列与不可隐藏的问题列被忽略。
		panel.setHiddenColumns({QStringLiteral("source"), QStringLiteral("location"),
			QStringLiteral("message")});
		QCOMPARE(panel.hiddenColumns(),
			(QStringList{QStringLiteral("source"), QStringLiteral("location")}));
		QVERIFY(tree->isColumnHidden(2));
		QVERIFY(tree->isColumnHidden(3));
		panel.setHiddenColumns({});
		QVERIFY(!tree->isColumnHidden(2));
		QVERIFY(!tree->isColumnHidden(3));
	}

	void longListsOfferLoadMoreInsteadOfSilentTruncation() {
		IssuesPanel panel;
		QVector<issues::Issue> many;
		for (int i = 0; i < 810; ++i) {
			many.append(makeIssue(QStringLiteral("/p/a.sv"), i, issues::Severity::Notice,
				QStringLiteral("implicit"), QStringLiteral("隐式线网 n%1").arg(i)));
		}
		panel.setIssues(many);
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);
		QCOMPARE(issueRows(tree).size(), 800);
		QTreeWidgetItem *footer = nullptr;
		for (int i = 0; i < tree->topLevelItemCount(); ++i) {
			if (tree->topLevelItem(i)->text(1).contains(QStringLiteral("还有 10 条")))
				footer = tree->topLevelItem(i);
		}
		QVERIFY(footer != nullptr);
		QVERIFY(footer->text(1).contains(QStringLiteral("点击加载更多")));
	}

	void locationColumnShowsRelativePathWithBase() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString base = dir.path();
		const QString a = base + QStringLiteral("/rtl/core/a.sv");
		const auto issue = makeIssue(a, 4, issues::Severity::Error,
			QStringLiteral("syntax"), QStringLiteral("括号未闭合"));

		IssuesPanel panel;
		panel.setLocationBaseDir(base);
		panel.setIssues({issue});
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);
		const auto rows = issueRows(tree);
		QCOMPARE(rows.size(), 1);
		QCOMPARE(rows.first()->text(3), QStringLiteral("rtl/core/a.sv:5:4"));

		// 没有基准目录时回退到文件名，仍带行:列。
		IssuesPanel plain;
		plain.setIssues({issue});
		auto *plainTree = plain.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(plainTree != nullptr);
		QCOMPARE(issueRows(plainTree).first()->text(3), QStringLiteral("a.sv:5:4"));
	}

		void contextMenuOffersLogLocateForLintIssues()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		IssuesPanel panel;
		panel.resize(700, 400);
		panel.show();
		issues::Issue issue = makeIssue(a, 3, issues::Severity::Error,
			QStringLiteral("lint:t1"), QStringLiteral("boom error: something"));
		panel.setIssues({issue});
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree);
		QTreeWidgetItem *row = nullptr;
		for (QTreeWidgetItemIterator it(tree); *it; ++it) {
			if ((*it)->data(0, Qt::UserRole + 5).toString()
				== QLatin1String("lint:t1")) {
				row = *it;
				break;
			}
		}
		QVERIFY2(row, "lint issue row missing origin role");
		QSignalSpy spy(&panel, &IssuesPanel::logLocateRequested);
		bool sawAction = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			QAction *locate = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("在日志中定位"))
					locate = action;
			}
			if (!locate)
				return;
			sawAction = true;
			QTimer::singleShot(200, menu, &QMenu::close);
			QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
				menu->actionGeometry(locate).center());
		});
		const QPoint pos = tree->visualItemRect(row).center();
		QContextMenuEvent event(QContextMenuEvent::Mouse, pos,
			tree->viewport()->mapToGlobal(pos));
		QApplication::sendEvent(tree->viewport(), &event);
		QCoreApplication::processEvents();
		QVERIFY(sawAction);
		QTRY_COMPARE(spy.count(), 1);
		const QList<QVariant> args = spy.takeFirst();
		QCOMPARE(args.at(0).toString(), QStringLiteral("lint:t1"));
		QVERIFY(args.at(1).toString().contains(QStringLiteral("boom")));
	}

	void closeAndLogSwitchButtons() {
		QDockWidget dock;
		IssuesPanel panel;
		dock.setWidget(&panel);
		panel.setPanelDock(&dock);
		dock.show();
		QVERIFY(dock.isVisible());
		auto *close = panel.findChild<QToolButton *>(QStringLiteral("issueClose"));
		auto *logSwitch = panel.findChild<QToolButton *>(QStringLiteral("dockTabLog"));
		QVERIFY(close);
		QVERIFY(logSwitch);
		QVERIFY(!close->isHidden());
		QSignalSpy spy(&panel, &IssuesPanel::logRequested);
		logSwitch->click();
		QCOMPARE(spy.count(), 1);
		panel.setLogRunning(true);
		QVERIFY(logSwitch->text().contains(QStringLiteral("●")));
		panel.setLogRunning(false);
		QVERIFY(!logSwitch->text().contains(QStringLiteral("●")));
		close->click();
		QVERIFY(!dock.isVisible());
	}
};

QTEST_MAIN(TestIssuesPanel)
#include "tst_issues_panel.moc"
