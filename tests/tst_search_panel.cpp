// 查找窗口五页签、查找模式、文件类型与正则速查的界面级验收。
#include "search/SearchPanel.h"

#include "app/SearchWindow.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QRadioButton>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QWheelEvent>
#include <QtTest>

using svedit::SearchOptions;
using svedit::SearchPanel;

namespace {

template <typename T>
T *child(const SearchPanel &panel, const char *name) {
	return panel.findChild<T *>(QString::fromLatin1(name));
}

} // namespace

class TestSearchPanel : public QObject {
	Q_OBJECT

private slots:
	void compactsVerticalSpace() {
		SearchPanel panel;
		panel.resize(820, 400);
		panel.show();
		QTest::qWait(30);
		auto *tabs = child<QTabWidget>(panel, "searchTabs");
		QVERIFY(tabs != nullptr);
		// 纵向压缩：页签内容不能再用撑满窗口的方式制造大块空白。
		QVERIFY2(tabs->height() < 260, qPrintable(QString::number(tabs->height())));
		auto *results = child<QTreeWidget>(panel, "searchResults");
		QVERIFY(results != nullptr);
		QVERIFY(!results->isVisible());
	}

	void findActionsShareRightEdgeOnFindTab() {
		SearchPanel panel;
		panel.show();
		auto *count = child<QPushButton>(panel, "searchCountButton");
		auto *findDown = child<QPushButton>(panel, "searchFindButton");
		auto *findUp = child<QPushButton>(panel, "searchFindPrevButton");
		auto *all = child<QPushButton>(panel, "searchFindAllButton");
		QVERIFY(count != nullptr);
		QVERIFY(findDown != nullptr);
		QVERIFY(findUp != nullptr);
		QVERIFY(all != nullptr);
		QVERIFY(count->isVisible());
		QVERIFY(findDown->isVisible());
		QVERIFY(findUp->isVisible());
		QVERIFY(all->isVisible());
		const int downRight = findDown->mapTo(&panel, QPoint(findDown->width(), 0)).x();
		const int upRight = findUp->mapTo(&panel, QPoint(findUp->width(), 0)).x();
		const int countRight = count->mapTo(&panel, QPoint(count->width(), 0)).x();
		const int allRight = all->mapTo(&panel, QPoint(all->width(), 0)).x();
		QVERIFY2(qAbs(upRight - countRight) <= 4,
			qPrintable(QStringLiteral("向上/计数右边缘不一致：%1 vs %2")
				.arg(upRight).arg(countRight)));
		QVERIFY2(qAbs(countRight - allRight) <= 4,
			qPrintable(QStringLiteral("计数/全部右边缘不一致：%1 vs %2")
				.arg(countRight).arg(allRight)));
		// 向下/向上并排一行：向下在向上左侧且不重叠。
		QVERIFY2(downRight <= upRight,
			qPrintable(QStringLiteral("向下 %1 应在向上 %2 左侧").arg(downRight).arg(upRight)));
		QCOMPARE(findDown->mapTo(&panel, QPoint(0, 0)).y(),
			findUp->mapTo(&panel, QPoint(0, 0)).y());
		panel.setCurrentTab(1);
		QVERIFY(!count->isVisible());
		QVERIFY(!all->isVisible());
		panel.setCurrentTab(0);
		QVERIFY(count->isVisible());
		QVERIFY(all->isVisible());
	}

	void findFieldHugsActionColumnOnFindTab() {
		SearchPanel panel;
		panel.resize(panel.sizeHint().width(), 400);
		panel.show();
		QTest::qWait(30);
		auto *field = child<QLineEdit>(panel, "searchFindEdit");
		auto *findButton = child<QPushButton>(panel, "searchFindButton");
		QVERIFY(field != nullptr);
		QVERIFY(findButton != nullptr);
		const int fieldRight = field->mapTo(&panel, QPoint(field->width(), 0)).x();
		const int buttonLeft = findButton->mapTo(&panel, QPoint(0, 0)).x();
		// 输入框右缘与动作列之间不再堆出整块死空白。
		QVERIFY2(buttonLeft - fieldRight <= 20,
			qPrintable(QStringLiteral("输入框与查找按钮间距 %1px").arg(buttonLeft - fieldRight)));
		QVERIFY2(panel.sizeHint().width() <= 520,
			qPrintable(QStringLiteral("默认宽度 %1").arg(panel.sizeHint().width())));
	}

	void actionColumnFollowsCurrentTab() {
		SearchPanel panel;
		panel.resize(600, 400);
		panel.show();
		QTest::qWait(30);
		// 查找页的右端动作是“向上”，与“计数/全部”同一列。
		auto *findButton = child<QPushButton>(panel, "searchFindPrevButton");
		auto *markCopy = child<QPushButton>(panel, "searchMarkCopyButton");
		QVERIFY(findButton != nullptr);
		QVERIFY(markCopy != nullptr);
		panel.setCurrentTab(0);
		QTest::qWait(30);
		const int findLeft = findButton->mapTo(&panel, QPoint(0, 0)).x();
		panel.setCurrentTab(4);
		QTest::qWait(30);
		const int markLeft = markCopy->mapTo(&panel, QPoint(0, 0)).x();
		// 动作列按当前页签实际按钮取宽：长按钮页更靠左，短按钮页不被撑开。
		QVERIFY2(markLeft < findLeft,
			qPrintable(QStringLiteral("标记列 %1 应比查找列 %2 更靠左").arg(markLeft).arg(findLeft)));
		panel.setCurrentTab(0);
		QTest::qWait(30);
		QCOMPARE(findButton->mapTo(&panel, QPoint(0, 0)).x(), findLeft);
	}

	void cancelButtonOnlyAppearsWhileSearching() {
		SearchPanel panel;
		panel.show();
		auto *cancel = child<QToolButton>(panel, "searchCancelButton");
		QVERIFY(cancel != nullptr);
		QVERIFY(!cancel->isVisible());
		panel.setSearchRunning(true);
		QVERIFY(cancel->isVisible());
		QVERIFY(cancel->isEnabled());
		panel.setSearchRunning(false);
		QVERIFY(!cancel->isVisible());
	}

	void resultsRemainVisibleInCompactWindow() {
		SearchPanel panel;
		panel.resize(820, 400);
		panel.show();
		svedit::ScanReport report;
		report.filesScanned = 1;
		svedit::SearchMatch match;
		match.filePath = QStringLiteral("a.sv");
		match.line = 0;
		match.column = 0;
		match.length = 3;
		match.lineText = QStringLiteral("foo");
		report.matches.append(match);
		panel.showResults(report);
		QTest::qWait(20);
		auto *results = child<QTreeWidget>(panel, "searchResults");
		QVERIFY(results != nullptr);
		QVERIFY(results->isVisible());
		QVERIFY2(results->height() >= 40,
			qPrintable(QString::number(results->height())));
	}

	void resultColumnsResizeIndependently() {
		SearchPanel panel;
		panel.resize(820, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		svedit::ScanReport report;
		report.filesScanned = 1;
		svedit::SearchMatch match;
		match.filePath = QStringLiteral("a.sv");
		match.line = 0;
		match.column = 0;
		match.length = 3;
		match.lineText = QStringLiteral("foo");
		report.matches.append(match);
		panel.showResults(report);
		QTest::qWait(20);
		auto *results = child<QTreeWidget>(panel, "searchResults");
		QVERIFY(results != nullptr);
		QHeaderView *header = results->header();
		QCOMPARE(header->sectionResizeMode(0), QHeaderView::ResizeToContents);
		QCOMPARE(header->sectionResizeMode(1), QHeaderView::Interactive);
		QCOMPARE(header->sectionResizeMode(2), QHeaderView::Interactive);
		QCOMPARE(header->sectionResizeMode(3), QHeaderView::Interactive);
		QVERIFY(!header->stretchLastSection());

		// 拖行号列：文件/列号/内容列宽完全不变（远端没有 Stretch 吸收）。
		const int file0 = header->sectionSize(0);
		const int col0 = header->sectionSize(2);
		const int content0 = header->sectionSize(3);
		header->resizeSection(1, 80);
		QCoreApplication::processEvents();
		QCOMPARE(header->sectionSize(1), 80);
		QCOMPARE(header->sectionSize(0), file0);
		QCOMPARE(header->sectionSize(2), col0);
		QCOMPARE(header->sectionSize(3), content0);

		// 拖列号列：行号/内容列宽完全不变。
		const int line0 = header->sectionSize(1);
		header->resizeSection(2, 70);
		QCoreApplication::processEvents();
		QCOMPARE(header->sectionSize(2), 70);
		QCOMPARE(header->sectionSize(1), line0);
		QCOMPARE(header->sectionSize(3), content0);
	}

	void resultsGrowBelowOptionsWithoutMovingThem() {
		svedit::SearchWindow window;
		window.resize(900, 800);
		window.showSearchPanel();
		SearchPanel *panel = window.panel();
		auto *tabs = child<QTabWidget>(*panel, "searchTabs");
		auto *optionsRow = panel->findChild<QWidget *>(QStringLiteral("searchOptionsRow"));
		auto *results = child<QTreeWidget>(*panel, "searchResults");
		QVERIFY(tabs && optionsRow && results);
		panel->setCurrentTab(2);
		QTest::qWait(50);
		const int tabsTop = tabs->mapTo(panel, QPoint(0, 0)).y();
		const int optionsTop = optionsRow->mapTo(panel, QPoint(0, 0)).y();
		const int optionsBottom = optionsTop + optionsRow->height();

		svedit::ScanReport report;
		report.filesScanned = 1;
		svedit::SearchMatch match;
		match.filePath = QStringLiteral("a.sv");
		match.line = 0;
		match.column = 0;
		match.length = 3;
		match.lineText = QStringLiteral("foo");
		report.matches.append(match);
		panel->showResults(report);
		QTest::qWait(50);
		QVERIFY(results->isVisible());
		QCOMPARE(tabs->mapTo(panel, QPoint(0, 0)).y(), tabsTop);
		QCOMPARE(optionsRow->mapTo(panel, QPoint(0, 0)).y(), optionsTop);
		QVERIFY2(tabs->mapTo(panel, QPoint(0, 0)).y() + tabs->height() <= optionsTop,
			qPrintable(QStringLiteral("页签底 %1 压到选项顶 %2")
				.arg(tabs->mapTo(panel, QPoint(0, 0)).y() + tabs->height()).arg(optionsTop)));
		const int resultsTop = results->mapTo(panel, QPoint(0, 0)).y();
		QVERIFY2(resultsTop >= optionsBottom,
			qPrintable(QStringLiteral("结果顶 %1 压到选项底 %2").arg(resultsTop).arg(optionsBottom)));
		QVERIFY2(window.height() >= optionsBottom + results->height(),
			qPrintable(QStringLiteral("窗口高 %1 装不下选项底 %2 + 结果高 %3")
				.arg(window.height()).arg(optionsBottom).arg(results->height())));
	}

	void closesWindowWithResultsCleared() {
		svedit::ScanReport report;
		report.filesScanned = 1;
		svedit::SearchMatch match;
		match.filePath = QStringLiteral("a.sv");
		match.line = 0;
		match.column = 0;
		match.length = 3;
		match.lineText = QStringLiteral("foo");
		report.matches.append(match);

		svedit::SearchWindow window;
		SearchPanel *panel = window.panel();
		auto *results = panel->findChild<QTreeWidget *>(QStringLiteral("searchResults"));
		QVERIFY(results != nullptr);
		window.showSearchPanel();
		panel->showResults(report);
		QTest::qWait(20);
		QVERIFY(results->isVisible());
		QCOMPARE(results->topLevelItemCount(), 1);

		// 扫描还没跑完就关窗：取消它，且随后到达的那份报告不得把列表填回来
		QSignalSpy cancelSpy(panel, &SearchPanel::cancelRequested);
		panel->setSearchRunning(true);
		window.close();
		QCOMPARE(cancelSpy.count(), 1);
		QCOMPARE(results->topLevelItemCount(), 0);
		QVERIFY(results->isHidden());
		panel->showResults(report);
		QCOMPARE(results->topLevelItemCount(), 0);
		// 只作废取消那一次：重新起一次搜索后，迟到的作废标记不得牵连新结果
		panel->setSearchRunning(true);
		panel->setSearchRunning(false);
		panel->showResults(report);
		QCOMPARE(results->topLevelItemCount(), 1);
	}

	void exposesFiveTabs() {
		SearchPanel panel;
		panel.show();
		auto *tabs = child<QTabWidget>(panel, "searchTabs");
		QVERIFY(tabs != nullptr);
		QCOMPARE(tabs->count(), 5);
		QCOMPARE(tabs->tabText(0), QStringLiteral("查找"));
		QCOMPARE(tabs->tabText(1), QStringLiteral("替换"));
		QCOMPARE(tabs->tabText(2), QStringLiteral("目录中查找"));
		QCOMPARE(tabs->tabText(3), QStringLiteral("项目中查找"));
		QCOMPARE(tabs->tabText(4), QStringLiteral("标记"));
	}

	void allTabsFitWithoutScrolling() {
		SearchPanel panel;
		panel.resize(panel.sizeHint().width(), panel.sizeHint().height());
		panel.show();
		QTest::qWait(30);
		auto *tabs = child<QTabWidget>(panel, "searchTabs");
		QVERIFY(tabs != nullptr);
		QTabBar *bar = tabs->tabBar();
		QVERIFY(bar != nullptr);
		const QRect last = bar->tabRect(tabs->count() - 1);
		QVERIFY2(last.right() <= bar->width(),
			qPrintable(QStringLiteral("最后一个页签右边 %1 超出页签栏宽 %2（窗宽 %3）")
				.arg(last.right()).arg(bar->width()).arg(panel.width())));
	}

	void reflectsModesAndOptionsPerTab() {
		SearchPanel panel;
		panel.show();
		panel.setSearchText(QStringLiteral("alpha"));
		auto *caseBox = child<QCheckBox>(panel, "searchCase");
		auto *wordBox = child<QCheckBox>(panel, "searchWord");
		auto *loopBox = child<QCheckBox>(panel, "searchLoop");
		auto *recursiveBox = child<QCheckBox>(panel, "searchRecursive");
		auto *hiddenBox = child<QCheckBox>(panel, "searchHidden");
		auto *markLineBox = child<QCheckBox>(panel, "searchMarkLine");
		auto *clearPreviousBox = child<QCheckBox>(panel, "searchClearPrevious");
		auto *normal = child<QRadioButton>(panel, "searchModeNormal");
		auto *escaped = child<QRadioButton>(panel, "searchModeExpanded");
		auto *regex = child<QRadioButton>(panel, "searchModeRegex");
		auto *scopeCurrent = child<QRadioButton>(panel, "searchScopeCurrent");
		auto *scopeOpen = child<QRadioButton>(panel, "searchScopeOpenDocuments");
		auto *scopeSelection = child<QRadioButton>(panel, "searchScopeSelection");
		QVERIFY(caseBox && wordBox && loopBox);
		QVERIFY(recursiveBox && hiddenBox && markLineBox && clearPreviousBox);
		QVERIFY(normal && escaped && regex);
		QVERIFY(scopeCurrent && scopeOpen && scopeSelection);
		QVERIFY(loopBox->isChecked());
		QVERIFY(recursiveBox->isChecked());
		QVERIFY(!hiddenBox->isChecked());
		QVERIFY(scopeCurrent->isChecked());
		QVERIFY(!scopeOpen->isChecked());

		panel.setCurrentTab(2);
		QVERIFY(recursiveBox->isVisible());
		QVERIFY(hiddenBox->isVisible());
		QVERIFY(!loopBox->isVisible());
		QVERIFY(!scopeCurrent->isVisible());
		QVERIFY(!scopeOpen->isVisible());
		QVERIFY(!markLineBox->isVisible());

		panel.setProjectContext(true, false);
		panel.setCurrentTab(3);
		QVERIFY(caseBox->isVisible());
		QVERIFY(wordBox->isVisible());
		QVERIFY(!loopBox->isVisible());
		QVERIFY(!recursiveBox->isVisible());
		QVERIFY(!hiddenBox->isVisible());
		QVERIFY(!markLineBox->isVisible());
		QVERIFY(!scopeCurrent->isVisible());
		auto *projectAll = child<QPushButton>(panel, "searchProjectAllButton");
		QVERIFY(projectAll != nullptr);
		QVERIFY(projectAll->isVisible());

		panel.setCurrentTab(4);
		QVERIFY(markLineBox->isVisible());
		QVERIFY(clearPreviousBox->isVisible());
		QVERIFY(!loopBox->isVisible());
		QVERIFY(scopeCurrent->isVisible());
		QVERIFY(!scopeOpen->isEnabled());

		panel.setCurrentTab(1);
		escaped->setChecked(true);
		SearchOptions options = panel.options();
		QCOMPARE(options.pattern, QStringLiteral("alpha"));
		QVERIFY(options.useEscapes);
		QVERIFY(!options.useRegex);

		regex->setChecked(true);
		options = panel.options();
		QVERIFY(options.useRegex);
		QVERIFY(!options.useEscapes);

		normal->setChecked(true);
		loopBox->setChecked(false);
		caseBox->setChecked(true);
		wordBox->setChecked(true);
		options = panel.options();
		QVERIFY(!options.useEscapes);
		QVERIFY(!options.useRegex);
		QVERIFY(!options.wrapAround);
		QVERIFY(options.caseSensitive);
		QVERIFY(options.wholeWord);
	}

	void parsesFileTypesAndScope() {
		SearchPanel panel;
		panel.show();
		auto *types = child<QLineEdit>(panel, "searchFileTypesEdit");
		auto *projectTypes = child<QLineEdit>(panel, "searchProjectFileTypesEdit");
		auto *recursive = child<QCheckBox>(panel, "searchRecursive");
		auto *hidden = child<QCheckBox>(panel, "searchHidden");
		QVERIFY(types && projectTypes && recursive && hidden);

		panel.setProjectScope(true);
		QCOMPARE(panel.currentTab(), 2);
		types->setText(QStringLiteral("v sv; *.vh"));
		QCOMPARE(projectTypes->text(), types->text());
		recursive->setChecked(false);
		hidden->setChecked(true);
		SearchOptions options = panel.options();
		QCOMPARE(options.includeGlobs,
			(QStringList{QStringLiteral("*.v"), QStringLiteral("*.sv"), QStringLiteral("*.vh")}));
		QVERIFY(options.restrictToGlobs);
		QVERIFY(!options.recursive);
		QVERIFY(options.includeHidden);
		QVERIFY(panel.options().pattern.isEmpty());

		types->clear();
		options = panel.options();
		QVERIFY(!options.restrictToGlobs);
		QVERIFY(!options.includeGlobs.isEmpty());
		QVERIFY(projectTypes->text().isEmpty());

		panel.setProjectContext(true, false);
		panel.setWholeProjectScope(true);
		QVERIFY(panel.wholeProjectScope());
		QCOMPARE(panel.currentTab(), 3);
		projectTypes->setText(QStringLiteral("*.sv"));
		QCOMPARE(types->text(), QStringLiteral("*.sv"));
		options = panel.options();
		QCOMPARE(options.includeGlobs, QStringList{QStringLiteral("*.sv")});
		QVERIFY(options.restrictToGlobs);
		panel.setCurrentTab(0);
		QVERIFY(!panel.wholeProjectScope());
		panel.setCurrentTab(3);
		QVERIFY2(panel.wholeProjectScope(), "返回项目中查找页时应保留项目范围");
		panel.setWholeProjectScope(false);
		QCOMPARE(panel.currentTab(), 0);

		panel.setSelectionScope(true);
		QCOMPARE(panel.currentTab(), 0);
		QVERIFY(panel.selectionScope());
		panel.setSelectionScope(false);
		QVERIFY(!panel.selectionScope());
	}

	void projectPageAlwaysSearchesWholeProject() {
		SearchPanel panel;
		panel.show();
		panel.setProjectContext(true, true);
		panel.setWholeProjectScope(true);
		panel.setSearchText(QStringLiteral("foo"));
		auto *projectAll = child<QPushButton>(panel, "searchProjectAllButton");
		QVERIFY(projectAll != nullptr);
		QVERIFY(projectAll->isVisible());
		QSignalSpy wholeSpy(&panel, &SearchPanel::wholeProjectSearchRequested);
		QSignalSpy directorySpy(&panel, &SearchPanel::projectSearchRequested);
		projectAll->click();
		QCOMPARE(wholeSpy.count(), 1);
		QCOMPARE(directorySpy.count(), 0);
	}

	void scopeIsExclusiveAndRemembersOpenDocuments() {
		SearchPanel panel;
		panel.show();
		auto *current = child<QRadioButton>(panel, "searchScopeCurrent");
		auto *open = child<QRadioButton>(panel, "searchScopeOpenDocuments");
		auto *selection = child<QRadioButton>(panel, "searchScopeSelection");
		QVERIFY(current && open && selection);

		panel.setSelectionAvailable(true);
		QVERIFY(selection->isEnabled());
		open->setChecked(true);
		QVERIFY(panel.openDocumentsScope());
		QCOMPARE(panel.scope(), SearchPanel::Scope::OpenDocuments);
		selection->setChecked(true);
		QVERIFY(panel.selectionScope());
		QVERIFY(!panel.openDocumentsScope());

		open->setChecked(true);
		panel.setCurrentTab(4);
		QVERIFY2(current->isChecked(), "标记页不支持打开文档范围时应回到当前文档");
		QVERIFY(!open->isEnabled());
		panel.setCurrentTab(0);
		QVERIFY2(open->isChecked(), "返回查找页应恢复打开文档范围");

		selection->setChecked(true);
		panel.setSelectionAvailable(false);
		QVERIFY(current->isChecked());
		QVERIFY(!selection->isEnabled());

		panel.setCurrentTab(2);
		QVERIFY(!current->isVisible());
		QCOMPARE(panel.scope(), SearchPanel::Scope::CurrentDocument);
	}

	void allFollowsSelectedScope() {
		SearchPanel panel;
		panel.show();
		panel.setSearchText(QStringLiteral("foo"));
		bool fileAll = false;
		bool openAll = false;
		connect(&panel, &SearchPanel::findAllInFileRequested, this,
			[&](const SearchOptions &) { fileAll = true; });
		connect(&panel, &SearchPanel::openDocumentsSearchRequested, this,
			[&](const SearchOptions &) { openAll = true; });
		auto *all = child<QPushButton>(panel, "searchFindAllButton");
		QVERIFY(all != nullptr);
		all->click();
		QVERIFY(fileAll);
		QVERIFY(!openAll);
		child<QRadioButton>(panel, "searchScopeOpenDocuments")->setChecked(true);
		all->click();
		QVERIFY(openAll);
	}

	void directionButtonsEmitRequestedDirection() {
		SearchPanel panel;
		panel.show();
		panel.setSearchText(QStringLiteral("foo"));
		QSignalSpy spy(&panel, &SearchPanel::findRequested);
		auto *down = child<QPushButton>(panel, "searchFindButton");
		auto *up = child<QPushButton>(panel, "searchFindPrevButton");
		QVERIFY(down != nullptr);
		QVERIFY(up != nullptr);
		down->click();
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.takeFirst().at(0).toBool(), false);
		up->click();
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.takeFirst().at(0).toBool(), true);
		// 替换页的“查找”同样分向上/向下两处。
		panel.setCurrentTab(1);
		auto *replaceDown = child<QPushButton>(panel, "searchReplaceFindButton");
		auto *replaceUp = child<QPushButton>(panel, "searchReplaceFindPrevButton");
		QVERIFY(replaceDown != nullptr);
		QVERIFY(replaceUp != nullptr);
		replaceDown->click();
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.takeFirst().at(0).toBool(), false);
		replaceUp->click();
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.takeFirst().at(0).toBool(), true);
	}

	void findFieldRecordsHistoryAndOpensPopup() {
		SearchPanel panel;
		panel.resize(900, 520);
		panel.show();
		QTest::qWait(30);
		auto *find = child<QLineEdit>(panel, "searchFindEdit");
		QVERIFY(find != nullptr);

		panel.setSearchText(QStringLiteral("alpha"));
		child<QPushButton>(panel, "searchFindButton")->click();
		QCOMPARE(panel.findHistory(), QStringList{QStringLiteral("alpha")});
		panel.setSearchText(QStringLiteral("beta"));
		child<QPushButton>(panel, "searchCountButton")->click();
		QCOMPARE(panel.findHistory(),
			(QStringList{QStringLiteral("beta"), QStringLiteral("alpha")}));
		panel.setSearchText(QStringLiteral("alpha"));
		child<QPushButton>(panel, "searchFindButton")->click();
		QCOMPARE(panel.findHistory(),
			(QStringList{QStringLiteral("alpha"), QStringLiteral("beta")}));

		auto *arrow = panel.findChild<QAction *>(QStringLiteral("searchFindHistoryButton"));
		QVERIFY(arrow != nullptr);
		arrow->trigger();
		QMenu *menu = panel.findChild<QMenu *>(QStringLiteral("searchHistoryMenu"));
		QVERIFY(menu != nullptr);
		QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 1500);
		QAction *beta = nullptr;
		for (QAction *action : menu->actions()) {
			if (action->text() == QStringLiteral("beta"))
				beta = action;
		}
		QVERIFY(beta != nullptr);
		beta->trigger();
		QCOMPARE(find->text(), QStringLiteral("beta"));
		menu->hide();

		// 鼠标滚轮在输入框上同样弹出历史
		const QPointF center(find->width() / 2.0, find->height() / 2.0);
		QWheelEvent wheel(center, find->mapToGlobal(center.toPoint()), QPoint(0, 0),
			QPoint(0, 120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
		QApplication::sendEvent(find, &wheel);
		QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 1500);
		menu->hide();
	}

	void replaceFieldHasItsOwnHistory() {
		SearchPanel panel;
		panel.resize(900, 520);
		panel.show();
		QTest::qWait(30);
		panel.setCurrentTab(1);
		panel.setSearchText(QStringLiteral("foo"));
		auto *replace = child<QLineEdit>(panel, "searchReplaceEdit");
		QVERIFY(replace != nullptr);
		replace->setText(QStringLiteral("bar"));
		child<QPushButton>(panel, "searchReplaceButton")->click();
		QCOMPARE(panel.replaceHistory(), QStringList{QStringLiteral("bar")});
		QCOMPARE(panel.findHistory(), QStringList{QStringLiteral("foo")});

		auto *arrow = panel.findChild<QAction *>(QStringLiteral("searchReplaceHistoryButton"));
		QVERIFY(arrow != nullptr);
		arrow->trigger();
		QMenu *menu = panel.findChild<QMenu *>(QStringLiteral("searchHistoryMenu"));
		QVERIFY(menu != nullptr);
		QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 1500);
		menu->hide();
	}

	void historyIsCappedAndRestored() {
		SearchPanel panel;
		QStringList many;
		for (int i = 0; i < 30; ++i)
			many << QStringLiteral("pat%1").arg(i);
		panel.setFindHistory(many);
		QCOMPARE(panel.findHistory().size(), 20);
		QCOMPARE(panel.findHistory().first(), QStringLiteral("pat0"));
	}

	void typingSynchronizesAllFindFields() {
		SearchPanel panel;
		panel.show();
		auto *find = child<QLineEdit>(panel, "searchFindEdit");
		auto *replaceFind = child<QLineEdit>(panel, "searchFindReplaceEdit");
		auto *filesFind = child<QLineEdit>(panel, "searchFindFilesEdit");
		auto *markFind = child<QLineEdit>(panel, "searchFindMarkEdit");
		QVERIFY(find && replaceFind && filesFind && markFind);
		find->setFocus();
		QTest::keyClicks(find, QStringLiteral("alpha"));
		QCOMPARE(replaceFind->text(), QStringLiteral("alpha"));
		QCOMPARE(filesFind->text(), QStringLiteral("alpha"));
		QCOMPARE(markFind->text(), QStringLiteral("alpha"));
		QCOMPARE(panel.searchText(), QStringLiteral("alpha"));
	}

	void regexHelpShowsSymbolsAndInserts() {
		SearchPanel panel;
		panel.resize(900, 700);
		panel.show();
		auto *help = child<QToolButton>(panel, "searchRegexHelpButton");
		QVERIFY(help != nullptr);
		help->click();
		QPointer<QDialog> dialog = panel.findChild<QDialog *>(
			QStringLiteral("searchRegexHelpDialog"));
		QVERIFY(dialog != nullptr);
		QTRY_VERIFY(dialog->isVisible());
		auto *table = dialog->findChild<QTableWidget *>(
			QStringLiteral("searchRegexHelpTable"));
		QVERIFY(table != nullptr);
		QVERIFY(table->rowCount() >= 15);
		bool foundDigit = false;
		for (int row = 0; row < table->rowCount(); ++row) {
			if (table->item(row, 0) && table->item(row, 0)->text() == QStringLiteral("\\d"))
				foundDigit = true;
		}
		QVERIFY(foundDigit);

		table->setCurrentCell(2, 0);
		QPushButton *insert = nullptr;
		for (QPushButton *candidate : dialog->findChildren<QPushButton *>())
			if (candidate->text() == QStringLiteral("插入"))
				insert = candidate;
		QVERIFY(insert != nullptr);
		insert->click();
		QTRY_VERIFY(!dialog);
		auto *find = child<QLineEdit>(panel, "searchFindEdit");
		QVERIFY(find != nullptr);
		QVERIFY2(find->text().contains(QStringLiteral("\\d")), qPrintable(find->text()));
		auto *replaceFind = child<QLineEdit>(panel, "searchFindReplaceEdit");
		QVERIFY(replaceFind != nullptr);
		QCOMPARE(replaceFind->text(), find->text());
		auto *regex = child<QRadioButton>(panel, "searchModeRegex");
		QVERIFY(regex != nullptr);
		QVERIFY(regex->isChecked());
	}

	void escapeHelpShowsSymbolsAndInserts() {
		SearchPanel panel;
		panel.resize(900, 500);
		panel.show();
		auto *help = child<QToolButton>(panel, "searchEscapeHelpButton");
		QVERIFY(help != nullptr);
		help->click();
		QPointer<QDialog> dialog = panel.findChild<QDialog *>(
			QStringLiteral("searchEscapeHelpDialog"));
		QVERIFY(dialog != nullptr);
		QTRY_VERIFY(dialog->isVisible());
		auto *table = dialog->findChild<QTableWidget *>(
			QStringLiteral("searchEscapeHelpTable"));
		QVERIFY(table != nullptr);
		QVERIFY(table->rowCount() >= 5);
		QCOMPARE(table->item(0, 0)->text(), QStringLiteral("\\n"));
		table->setCurrentCell(0, 0);
		QPushButton *insert = nullptr;
		for (QPushButton *candidate : dialog->findChildren<QPushButton *>())
			if (candidate->text() == QStringLiteral("插入"))
				insert = candidate;
		QVERIFY(insert != nullptr);
		insert->click();
		QTRY_VERIFY(!dialog);
		auto *find = child<QLineEdit>(panel, "searchFindEdit");
		QVERIFY(find != nullptr);
		QVERIFY2(find->text().contains(QStringLiteral("\\n")), qPrintable(find->text()));
		auto *expanded = child<QRadioButton>(panel, "searchModeExpanded");
		QVERIFY(expanded != nullptr);
		QVERIFY(expanded->isChecked());
		auto *regex = child<QRadioButton>(panel, "searchModeRegex");
		QVERIFY(regex != nullptr);
		QVERIFY(!regex->isChecked());
	}

	void emitsActionsWithCurrentState() {
		SearchPanel panel;
		panel.show();
		panel.setSearchText(QStringLiteral("foo"));
		panel.setCurrentTab(1);
		auto *replace = child<QLineEdit>(panel, "searchReplaceEdit");
		QVERIFY(replace != nullptr);
		replace->setText(QStringLiteral("bar"));

		SearchOptions captured;
		QString capturedReplacement;
		connect(&panel, &SearchPanel::replaceRequested, this,
			[&](const SearchOptions &options, const QString &replacement) {
				captured = options;
				capturedReplacement = replacement;
			});
		child<QPushButton>(panel, "searchReplaceButton")->click();
		QCOMPARE(captured.pattern, QStringLiteral("foo"));
		QCOMPARE(capturedReplacement, QStringLiteral("bar"));

		bool replaceFile = false;
		bool replaceOpen = false;
		connect(&panel, &SearchPanel::replaceAllInFileRequested, this,
			[&](const SearchOptions &, const QString &) { replaceFile = true; });
		connect(&panel, &SearchPanel::replaceOpenDocumentsRequested, this,
			[&](const SearchOptions &, const QString &) { replaceOpen = true; });
		auto *replaceAll = child<QPushButton>(panel, "searchReplaceAllButton");
		QVERIFY(replaceAll != nullptr);
		replaceAll->click();
		QVERIFY(replaceFile);
		QVERIFY(!replaceOpen);
		child<QRadioButton>(panel, "searchScopeOpenDocuments")->setChecked(true);
		replaceAll->click();
		QVERIFY(replaceOpen);

		panel.setCurrentTab(4);
		auto *style = child<QComboBox>(panel, "searchMarkStyle");
		QVERIFY(style != nullptr);
		style->setCurrentIndex(2);
		auto *markLine = child<QCheckBox>(panel, "searchMarkLine");
		auto *clearPrevious = child<QCheckBox>(panel, "searchClearPrevious");
		QVERIFY(markLine && clearPrevious);
		markLine->setChecked(true);
		clearPrevious->setChecked(false);
		QColor capturedColor;
		bool capturedWholeLine = false;
		bool capturedClear = true;
		connect(&panel, &SearchPanel::markAllRequested, this,
			[&](const SearchOptions &, const QColor &color, bool wholeLine, bool clearPreviousFlag) {
				capturedColor = color;
				capturedWholeLine = wholeLine;
				capturedClear = clearPreviousFlag;
			});
		child<QPushButton>(panel, "searchMarkAllButton")->click();
		QVERIFY(capturedColor == panel.markColor());
		QVERIFY(capturedColor == QColor(0x43, 0xA0, 0x47));
		QVERIFY(capturedWholeLine);
		QVERIFY(!capturedClear);

		bool cleared = false;
		bool copied = false;
		connect(&panel, &SearchPanel::clearMarksRequested, this, [&] { cleared = true; });
		connect(&panel, &SearchPanel::copyMarkedTextRequested, this, [&] { copied = true; });
		auto *clearButton = child<QPushButton>(panel, "searchMarkClearButton");
		auto *copyButton = child<QPushButton>(panel, "searchMarkCopyButton");
		QVERIFY(clearButton && copyButton);
		clearButton->click();
		copyButton->click();
		QVERIFY(cleared);
		QVERIFY(copied);
	}
};

QTEST_MAIN(TestSearchPanel)
#include "tst_search_panel.moc"
