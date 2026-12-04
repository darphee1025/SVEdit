// 驱动/负载纵向追踪树弹窗：行点击、F2 固定、Esc 关闭。
#include "app/TracePopup.h"

#include <QApplication>
#include <QLabel>
#include <QMouseEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QToolButton>
#include <QtTest>

using svedit::TracePopup;
using svedit::TracePopupRow;

class TestTracePopup : public QObject {
	Q_OBJECT
private:
	static QVector<TracePopupRow> sampleRows() {
		TracePopupRow first;
		first.stepText = QStringLiteral("1");
		first.dotColor = QColor(QStringLiteral("#a3306b"));
		first.connector = QStringLiteral("├─");
		first.where = QStringLiteral("SOC_TOP.sv:118");
		first.detail = QStringLiteral("q <= q + 1;");
		first.tag = QStringLiteral("过程赋值");
		TracePopupRow second;
		second.stepText = QStringLiteral("2");
		second.dotColor = QColor(QStringLiteral("#2b5f8a"));
		second.connector = QStringLiteral("└─");
		second.where = QStringLiteral("tb.sv:42");
		second.detail = QStringLiteral("u_top.q");
		second.tag = QStringLiteral("实例输出连接");
		return {first, second};
	}

	static void show(TracePopup &popup, int offset = 40) {
		popup.showRows(sampleRows(), QStringLiteral("驱动 · q"),
			QColor(QStringLiteral("#f4ecd8")), QColor(QStringLiteral("#d8c9a8")),
			QColor(QStringLiteral("#3b3228")), QColor(QStringLiteral("#8a7a63")),
			QPoint(offset, offset));
	}

	static void sendKey(QWidget *target, int key) {
		QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
		QApplication::sendEvent(target, &event);
	}

private slots:
	void stepNumberingGlobalAndHierarchical() {
		QVector<int> counters;
		int globalStep = 0;
		QCOMPARE(TracePopup::nextStepText(false, 0, &counters, &globalStep),
			QStringLiteral("1"));
		QCOMPARE(TracePopup::nextStepText(false, 3, &counters, &globalStep),
			QStringLiteral("2"));
		QVERIFY(counters.isEmpty());

		counters.clear();
		globalStep = 0;
		QCOMPARE(TracePopup::nextStepText(true, 0, &counters, &globalStep),
			QStringLiteral("1"));
		QCOMPARE(TracePopup::nextStepText(true, 1, &counters, &globalStep),
			QStringLiteral("1.1"));
		QCOMPARE(TracePopup::nextStepText(true, 1, &counters, &globalStep),
			QStringLiteral("1.2"));
		QCOMPARE(TracePopup::nextStepText(true, 0, &counters, &globalStep),
			QStringLiteral("2"));
		QCOMPARE(TracePopup::nextStepText(true, 1, &counters, &globalStep),
			QStringLiteral("2.1"));
	}

	void rowClickEmitsIndex() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		show(popup);
		QVERIFY(popup.isVisible());
		QSignalSpy spy(&popup, &TracePopup::rowActivated);
		const QList<QWidget *> rows = popup.findChildren<QWidget *>(
			QStringLiteral("tracePopupRow"));
		QVERIFY(rows.size() >= 2);
		QWidget *firstRow = rows.first();
		const QPoint center = firstRow->rect().center();
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(center),
			QPointF(firstRow->mapToGlobal(center)), Qt::LeftButton, Qt::NoButton,
			Qt::NoModifier);
		QApplication::sendEvent(firstRow, &release);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toInt(), 0);
	}

	void graphButtonEmitsRequest() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		show(popup);
		QVERIFY(popup.isVisible());
		auto *button = popup.findChild<QToolButton *>(
			QStringLiteral("tracePopupGraphButton"));
		QVERIFY(button != nullptr);
		QVERIFY(!button->isHidden());
		QSignalSpy spy(&popup, &TracePopup::graphRequested);
		button->click();
		QCOMPARE(spy.count(), 1);
	}

	void headerSkipsActivationAndMoreRequestsNextPage() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		QVector<TracePopupRow> rows;
		TracePopupRow header;
		header.stepText = QStringLiteral("1");
		header.dotColor = QColor(QStringLiteral("#a3306b"));
		header.where = QStringLiteral("模块 child");
		header.detail = QStringLiteral("2 处");
		header.tag = QStringLiteral("跨模块");
		header.header = true;
		header.hasChildren = true;
		TracePopupRow child;
		child.stepText = QStringLiteral("1.1");
		child.dotColor = QColor(QStringLiteral("#2b5f8a"));
		child.connector = QStringLiteral("└─");
		child.where = QStringLiteral("top.sv:6");
		child.detail = QStringLiteral("child u_x(.i(sig));");
		child.depth = 1;
		TracePopupRow more;
		more.stepText = QStringLiteral("＋");
		more.dotColor = QColor(QStringLiteral("#8a7a63"));
		more.where = QStringLiteral("还有更多");
		more.detail = QStringLiteral("点击继续显示");
		more.tag = QStringLiteral("未显示");
		more.more = true;
		rows << header << child << more;
		popup.showRows(rows, QStringLiteral("负载 · sig"),
			QColor(QStringLiteral("#f4ecd8")), QColor(QStringLiteral("#d8c9a8")),
			QColor(QStringLiteral("#3b3228")), QColor(QStringLiteral("#8a7a63")),
			QPoint(40, 40));
		QVERIFY(popup.isVisible());
		QSignalSpy activated(&popup, &TracePopup::rowActivated);
		QSignalSpy moreSpy(&popup, &TracePopup::moreRequested);
		const QList<QWidget *> rowWidgets = popup.findChildren<QWidget *>(
			QStringLiteral("tracePopupRow"));
		QVERIFY(rowWidgets.size() >= 3);
		const auto click = [](QWidget *row) {
			const QPoint center = row->rect().center();
			QMouseEvent release(QEvent::MouseButtonRelease, QPointF(center),
				QPointF(row->mapToGlobal(center)), Qt::LeftButton, Qt::NoButton,
				Qt::NoModifier);
			QApplication::sendEvent(row, &release);
		};
		QVERIFY(!rowWidgets.at(1)->isHidden());
		click(rowWidgets.at(0));
		QCOMPARE(activated.count(), 0);
		QCOMPARE(moreSpy.count(), 0);
		QVERIFY(rowWidgets.at(1)->isHidden());
		click(rowWidgets.at(0));
		QVERIFY(!rowWidgets.at(1)->isHidden());
		click(rowWidgets.at(2));
		QCOMPARE(activated.count(), 0);
		QCOMPARE(moreSpy.count(), 1);
	}

	void updateRowsReplacesContentWhilePinned() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		show(popup);
		sendKey(&host, Qt::Key_F2);
		QVERIFY(popup.pinned());
		QVector<TracePopupRow> rows = sampleRows();
		TracePopupRow third;
		third.stepText = QStringLiteral("3");
		third.dotColor = QColor(QStringLiteral("#2b5f8a"));
		third.connector = QStringLiteral("└─");
		third.where = QStringLiteral("leaf.sv:9");
		third.detail = QStringLiteral("assign y = x;");
		third.tag = QStringLiteral("连续赋值");
		rows << third;
		popup.updateRows(rows, QColor(QStringLiteral("#3b3228")),
			QColor(QStringLiteral("#8a7a63")));
		QVERIFY(popup.pinned());
		QVERIFY(popup.isVisible());
		QCOMPARE(popup.findChildren<QWidget *>(QStringLiteral("tracePopupRow")).size(),
			rows.size());
	}

	void f2PinsAndEscapeDismisses() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		show(popup);
		QVERIFY(popup.isVisible());
		QVERIFY(!popup.pinned());
		sendKey(&host, Qt::Key_F2);
		QVERIFY(popup.pinned());
		QVERIFY(!popup.testAttribute(Qt::WA_ShowWithoutActivating));
		sendKey(&host, Qt::Key_Escape);
		QVERIFY(!popup.isVisible());
		QVERIFY(!popup.pinned());
	}

	void pinnedPopupIgnoresNewRows() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		show(popup);
		sendKey(&host, Qt::Key_F2);
		QVERIFY(popup.pinned());
		const int before = popup.findChildren<QWidget *>(
			QStringLiteral("tracePopupRow")).size();
		show(popup, 90);
		QCOMPARE(popup.findChildren<QWidget *>(QStringLiteral("tracePopupRow")).size(),
			before);
	}

	void hierarchicalBadgeWidensForDottedStep() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		QVector<TracePopupRow> rows = sampleRows();
		rows[0].stepText = QStringLiteral("1.1.1");
		popup.showRows(rows, QStringLiteral("驱动 · q"),
			QColor(QStringLiteral("#f4ecd8")), QColor(QStringLiteral("#d8c9a8")),
			QColor(QStringLiteral("#3b3228")), QColor(QStringLiteral("#8a7a63")),
			QPoint(40, 40));
		QLabel *badge = nullptr;
		for (QLabel *label : popup.findChildren<QLabel *>()) {
			if (label->text() == QStringLiteral("1.1.1")) {
				badge = label;
				break;
			}
		}
		QVERIFY2(badge, "层级编号标签应存在");
		QVERIFY2(badge->width() > 18,
			"1.1.1 这类层级编号应扩宽为圆角矩形，不能按 18px 圆点裁切");
		QVERIFY2(badge->width() >= QFontMetrics(badge->font())
			.horizontalAdvance(QStringLiteral("1.1.1")) + 10,
			"编号徽标宽度应容纳完整文本");
	}

	void expanderCollapsesDescendantRows() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		QVector<TracePopupRow> rows;
		const auto add = [&](const QString &step, int depth, bool hasChildren) {
			TracePopupRow row;
			row.stepText = step;
			row.dotColor = QColor(QStringLiteral("#a3306b"));
			row.connector = QStringLiteral("├─");
			row.where = QStringLiteral("f.sv:1");
			row.detail = QStringLiteral("assign x = y;");
			row.depth = depth;
			row.hasChildren = hasChildren;
			rows.append(row);
		};
		add(QStringLiteral("1"), 0, true);
		add(QStringLiteral("1.1"), 1, false);
		add(QStringLiteral("1.2"), 1, true);
		add(QStringLiteral("1.2.1"), 2, false);
		popup.showRows(rows, QStringLiteral("驱动 · x"),
			QColor(QStringLiteral("#f4ecd8")), QColor(QStringLiteral("#d8c9a8")),
			QColor(QStringLiteral("#3b3228")), QColor(QStringLiteral("#8a7a63")),
			QPoint(40, 40));
		const QList<QWidget *> rowWidgets = popup.findChildren<QWidget *>(
			QStringLiteral("tracePopupRow"));
		const QList<QToolButton *> expanders = popup.findChildren<QToolButton *>(
			QStringLiteral("tracePopupExpander"));
		QCOMPARE(rowWidgets.size(), 4);
		QCOMPARE(expanders.size(), 4);
		QVERIFY(!rowWidgets.at(1)->isHidden());
		expanders.at(0)->click();
		QVERIFY(rowWidgets.at(0)->isHidden() == false);
		QVERIFY(rowWidgets.at(1)->isHidden());
		QVERIFY(rowWidgets.at(2)->isHidden());
		QVERIFY(rowWidgets.at(3)->isHidden());
		QCOMPARE(expanders.at(0)->text(), QStringLiteral("＋"));
		expanders.at(0)->click();
		QVERIFY(!rowWidgets.at(1)->isHidden());
		QVERIFY(!rowWidgets.at(2)->isHidden());
		QVERIFY(!rowWidgets.at(3)->isHidden());
		QCOMPARE(expanders.at(0)->text(), QStringLiteral("－"));

		QToolButton *toggleAll = popup.findChild<QToolButton *>(
			QStringLiteral("traceExpandCollapseButton"));
		QVERIFY2(toggleAll, "标题栏应有全部折叠/展开按钮");
		QVERIFY(toggleAll->isVisible());
		QCOMPARE(toggleAll->text(), QStringLiteral("折叠"));
		toggleAll->click();
		QVERIFY(rowWidgets.at(1)->isHidden());
		QVERIFY(rowWidgets.at(2)->isHidden());
		QVERIFY(rowWidgets.at(3)->isHidden());
		QCOMPARE(toggleAll->text(), QStringLiteral("展开"));
		toggleAll->click();
		QVERIFY(!rowWidgets.at(1)->isHidden());
		QVERIFY(!rowWidgets.at(2)->isHidden());
		QVERIFY(!rowWidgets.at(3)->isHidden());
		QCOMPARE(toggleAll->text(), QStringLiteral("折叠"));
	}

	void oneLayerInitialExpansionHidesDescendants() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		QVector<TracePopupRow> rows;
		const auto add = [&](const QString &step, int depth, bool hasChildren) {
			TracePopupRow row;
			row.stepText = step;
			row.dotColor = QColor(QStringLiteral("#a3306b"));
			row.connector = QStringLiteral("├─");
			row.where = QStringLiteral("f.sv:1");
			row.detail = QStringLiteral("assign x = y;");
			row.depth = depth;
			row.hasChildren = hasChildren;
			rows.append(row);
		};
		add(QStringLiteral("1"), 0, true);
		add(QStringLiteral("1.1"), 1, true);
		add(QStringLiteral("1.1.1"), 2, false);
		add(QStringLiteral("2"), 0, false);
		popup.showRows(rows, QStringLiteral("驱动 · x"),
			QColor(QStringLiteral("#f4ecd8")), QColor(QStringLiteral("#d8c9a8")),
			QColor(QStringLiteral("#3b3228")), QColor(QStringLiteral("#8a7a63")),
			QPoint(40, 40), false);
		const QList<QWidget *> rowWidgets = popup.findChildren<QWidget *>(
			QStringLiteral("tracePopupRow"));
		QVERIFY(rowWidgets.size() >= 4);
		QVERIFY(!rowWidgets.at(0)->isHidden());
		QVERIFY(rowWidgets.at(1)->isHidden());
		QVERIFY(rowWidgets.at(2)->isHidden());
		QVERIFY(!rowWidgets.at(3)->isHidden());
		QToolButton *toggleAll = popup.findChild<QToolButton *>(
			QStringLiteral("traceExpandCollapseButton"));
		QVERIFY(toggleAll);
		QCOMPARE(toggleAll->text(), QStringLiteral("展开"));
		const QList<QToolButton *> expanders = popup.findChildren<QToolButton *>(
			QStringLiteral("tracePopupExpander"));
		QVERIFY(expanders.size() >= 2);
		QCOMPARE(expanders.first()->text(), QStringLiteral("＋"));
	}

	// 默认宽度可配置（设置 → 编辑「追踪树弹窗宽度」）。
	void defaultWidthIsConfigurable() {
		TracePopup popup;
		popup.setDefaultWidth(700);
		show(popup);
		// offscreen 屏宽 800：900 会被钳到屏幕宽，用 700 验证设置项确实生效。
		QCOMPARE(popup.width(), 700);
	}

	// 行多到出现竖直滚动条时，缩放手柄要让到滚动条左侧，不能被盖住、也不能点不到。
	void scrollbarDoesNotCoverSizeGrip() {
		TracePopup popup;
		popup.setDefaultWidth(600); // 留出加宽空间（offscreen 屏宽 800）
		QVector<TracePopupRow> rows;
		for (int i = 0; i < 60; ++i) {
			TracePopupRow row;
			row.stepText = QString::number(i + 1);
			row.dotColor = QColor(QStringLiteral("#2b5f8a"));
			row.connector = QStringLiteral("├─");
			row.where = QStringLiteral("tb.sv:%1").arg(10 + i);
			row.detail = QStringLiteral("assign q%1 = q%1 + 1;").arg(i);
			row.tag = QStringLiteral("驱动");
			row.depth = 0;
			rows.append(row);
		}
		popup.showRows(rows, QStringLiteral("追踪驱动 · q"),
			QColor(QStringLiteral("#f4ecd8")), QColor(QStringLiteral("#d8c9a8")),
			QColor(QStringLiteral("#3b3228")), QColor(QStringLiteral("#8a7a63")),
			QPoint(40, 40), true);
		sendKey(&popup, Qt::Key_F2);
		QVERIFY(popup.pinned());
		QCoreApplication::processEvents();
		auto *scroll = popup.findChild<QScrollArea *>(QStringLiteral("tracePopupScroll"));
		QWidget *grip = popup.findChild<QWidget *>(QStringLiteral("tracePopupSizeGrip"));
		QVERIFY(scroll && grip && grip->isVisible());
		QScrollBar *bar = scroll->verticalScrollBar();
		QVERIFY2(bar->isVisible(), "60 行时应有竖直滚动条");
		const QPoint barLeft = bar->mapTo(&popup, QPoint(0, 0));
		QVERIFY2(grip->geometry().right() < barLeft.x(),
			qPrintable(QStringLiteral("grip right=%1 barLeft=%2 width=%3")
				.arg(grip->geometry().right()).arg(barLeft.x()).arg(popup.width())));
		QCOMPARE(popup.childAt(grip->geometry().center()), grip);
		// 让位之后仍能拖动放大。
		const int beforeWidth = popup.width();
		const QPoint gripLocal = grip->rect().center();
		const QPoint gripGlobal = grip->mapToGlobal(gripLocal);
		QMouseEvent press(QEvent::MouseButtonPress, QPointF(gripLocal), QPointF(gripGlobal),
			Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(grip, &press);
		QMouseEvent move(QEvent::MouseMove, QPointF(gripLocal),
			QPointF(gripGlobal + QPoint(80, 60)), Qt::NoButton, Qt::LeftButton,
			Qt::NoModifier);
		QApplication::sendEvent(grip, &move);
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(gripLocal),
			QPointF(gripGlobal + QPoint(80, 60)), Qt::LeftButton, Qt::NoButton,
			Qt::NoModifier);
		QApplication::sendEvent(grip, &release);
		QVERIFY2(popup.width() > beforeWidth, "缩放手柄仍应可拖动");
	}

	void pinnedPopupMovesAndResizesFromCorner() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		TracePopup popup;
		popup.setDefaultWidth(500); // 留出加宽空间（offscreen 屏宽 800）
		show(popup);
		sendKey(&host, Qt::Key_F2);
		QVERIFY(popup.pinned());
		QWidget *grip = popup.findChild<QWidget *>(
			QStringLiteral("tracePopupSizeGrip"));
		QWidget *header = popup.findChild<QWidget *>(
			QStringLiteral("tracePopupHeader"));
		QVERIFY2(grip, "固定后应出现右下角缩放手柄");
		QVERIFY2(header, "固定后应有可拖动的标题栏");
		QVERIFY(grip->isVisible());
		const int beforeWidth = popup.width();
		const int beforeHeight = popup.height();
		const QPoint gripLocal = grip->rect().center();
		const QPoint gripGlobal = grip->mapToGlobal(gripLocal);
		QMouseEvent press(QEvent::MouseButtonPress, QPointF(gripLocal), QPointF(gripGlobal),
			Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(grip, &press);
		QMouseEvent move(QEvent::MouseMove, QPointF(gripLocal),
			QPointF(gripGlobal + QPoint(110, 90)), Qt::NoButton, Qt::LeftButton,
			Qt::NoModifier);
		QApplication::sendEvent(grip, &move);
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(gripLocal),
			QPointF(gripGlobal + QPoint(110, 90)), Qt::LeftButton, Qt::NoButton,
			Qt::NoModifier);
		QApplication::sendEvent(grip, &release);
		QVERIFY2(popup.width() >= beforeWidth + 100, "拖右下角应加宽弹窗");
		QVERIFY2(popup.height() >= beforeHeight + 80, "拖右下角应加高弹窗");

		const QPoint beforePos = popup.pos();
		const QPoint headerLocal = header->rect().center();
		const QPoint headerGlobal = header->mapToGlobal(headerLocal);
		QMouseEvent headerPress(QEvent::MouseButtonPress, QPointF(headerLocal),
			QPointF(headerGlobal), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(header, &headerPress);
		QMouseEvent headerMove(QEvent::MouseMove, QPointF(headerLocal),
			QPointF(headerGlobal + QPoint(40, 25)), Qt::NoButton, Qt::LeftButton,
			Qt::NoModifier);
		QApplication::sendEvent(header, &headerMove);
		QMouseEvent headerRelease(QEvent::MouseButtonRelease, QPointF(headerLocal),
			QPointF(headerGlobal + QPoint(40, 25)), Qt::LeftButton, Qt::NoButton,
			Qt::NoModifier);
		QApplication::sendEvent(header, &headerRelease);
		QCOMPARE(popup.pos(), beforePos + QPoint(40, 25));
	}
};

QTEST_MAIN(TestTracePopup)
#include "tst_trace_popup.moc"
