// 状态跳转图视窗：默认环路布局、默认序号模式、三档切换、信息窗、弹窗→标签页。
#include "diagram/StateGraphView.h"
#include "hdl/CaseGraph.h"

#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QtTest>

using namespace svedit;

namespace {

const QString kFsm = QStringLiteral(
	"module m;\n"
	"always_comb begin\n"
	"  case (state)\n"
	"    IDLE: state_n = en ? RUN : IDLE;\n"
	"    RUN: if (done) state_n = IDLE;\n"
	"    default: state_n = RUN;\n"
	"  endcase\n"
	"end\n"
	"endmodule\n");

hdl::StateGraph loopGraph()
{
	hdl::StateGraph graph;
	graph.selector = QStringLiteral("state");
	graph.headerLine = 3;
	graph.signal = QStringLiteral("state_n");
	const auto node = [&](const QString &name, int line, const QString &tag = QString()) {
		hdl::StateNode item;
		item.name = name;
		item.line = line;
		item.tag = tag;
		item.explicitItem = true;
		graph.nodes.append(item);
	};
	node(QStringLiteral("SB_IDLE"), 4);
	node(QStringLiteral("SB_PREP"), 7);
	node(QStringLiteral("SB_MBSTART"), 10);
	node(QStringLiteral("SB_WAITMBDONE"), 13);
	node(QStringLiteral("SB_MBLP2START"), 22);
	node(QStringLiteral("SB_WAITMBLP2DONE"), 25);
	node(QStringLiteral("SB_CLEAN"), 30, QStringLiteral("default"));
	const auto edge = [&](int from, int to, const QString &condition, int line) {
		hdl::StateEdge item;
		item.from = from;
		item.to = to;
		item.condition = condition;
		item.line = line;
		graph.edges.append(item);
	};
	edge(0, 1, QStringLiteral("RX0C08_EN"), 5);
	edge(1, 2, QStringLiteral("SB_PREP_rdy"), 8);
	edge(2, 3, QStringLiteral("(~mbfifo_empty)&(~MBstart_stall)"), 11);
	edge(3, 4, QStringLiteral("MBLOOP_Done & need_loop_inPicBot"), 15);
	edge(3, 6, QStringLiteral("MBLOOP_Done & !need_loop_inPicBot & MB_islastInSB"), 17);
	edge(3, 2, QStringLiteral("MBLOOP_Done & !need_loop_inPicBot & !MB_islastInSB"), 19);
	edge(4, 5, QStringLiteral("(~MBstart_stall)"), 23);
	edge(5, 6, QStringLiteral("MBLOOP_Done & MB_islastInSB"), 27);
	edge(5, 2, QStringLiteral("MBLOOP_Done & !MB_islastInSB"), 28);
	edge(6, 0, QStringLiteral("SB_cleanDone"), 31);
	return graph;
}

} // namespace

class TestStateGraph : public QObject {
	Q_OBJECT

private slots:
	void defaultLayoutIsLoopAndComboSitsLeftOfCondition() {
		const hdl::StateGraph graph = loopGraph();
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"),
			QStringLiteral("sepia"));
		QCOMPARE(view.layoutMode(), static_cast<int>(diagram::StateGraphView::LoopLayout));
		QVERIFY(view.loopLayoutActive());
		auto *layoutCombo = view.findChild<QComboBox *>(QStringLiteral("stateGraphLayout"));
		auto *modeCombo = view.findChild<QComboBox *>(QStringLiteral("stateGraphMode"));
		QVERIFY(layoutCombo && modeCombo);
		QCOMPARE(layoutCombo->currentIndex(), 1);
		QCOMPARE(layoutCombo->itemText(0), QStringLiteral("简单布局"));
		QCOMPARE(layoutCombo->itemText(1), QStringLiteral("环路布局"));
		view.resize(1000, 660);
		view.show();
		QTest::qWait(30);
		QVERIFY(layoutCombo->mapTo(&view, QPoint(0, 0)).x()
			< modeCombo->mapTo(&view, QPoint(0, 0)).x());
		view.setLayoutMode(diagram::StateGraphView::SimpleLayout);
		QCOMPARE(view.layoutMode(), static_cast<int>(diagram::StateGraphView::SimpleLayout));
		QVERIFY(!view.loopLayoutActive());
		QVERIFY(!view.grab().isNull());
		view.setLayoutMode(diagram::StateGraphView::LoopLayout);
		QVERIFY(view.loopLayoutActive());
	}

	void loopLayoutKeepsNumberedBadgesOnTheirEdgesAndClearOfOtherLines() {
		const hdl::StateGraph graph = loopGraph();
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"),
			QStringLiteral("sepia"));
		QVERIFY(view.loopLayoutActive());
		QCOMPARE(view.conditionMode(), static_cast<int>(diagram::StateGraphView::Indexed));
		const int waistEdge = 2;
		const int chordEdge = 7;
		QVERIFY(view.badgeCenter(waistEdge) != QPointF());
		QVERIFY(view.badgeOwnLineDistance(waistEdge) >= 0.0);
		QVERIFY(view.badgeOwnLineDistance(waistEdge) < 0.8);
		QVERIFY(view.badgeOwnLineDistance(chordEdge) >= 0.0);
		QVERIFY(view.badgeOwnLineDistance(chordEdge) < 0.8);
		QVERIFY(view.badgeOtherLineClearance(waistEdge) > 18.0);
		QVERIFY(view.badgeOtherLineClearance(chordEdge) > 25.0);
		QVERIFY(!view.grab().isNull());
	}

	void edgeColorsFollowSourceStateAndFocusToggles() {
		const hdl::StateGraph graph = loopGraph();
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"),
			QStringLiteral("sepia"));
		QCOMPARE(view.edgeColor(3), view.edgeColor(4));
		QCOMPARE(view.edgeColor(3), view.edgeColor(5));
		QVERIFY(view.edgeColor(3) != view.edgeColor(2));
		QCOMPARE(view.focusedNode(), -1);
		view.focusStateNode(3);
		QCOMPARE(view.focusedNode(), 3);
		QCOMPARE(view.focusStep(), 1);
		view.focusStateNode(3);
		QCOMPARE(view.focusStep(), 2);
		view.focusStateNode(3);
		QCOMPARE(view.focusStep(), 3);
		view.focusStateNode(3);
		QCOMPARE(view.focusedNode(), -1);
		QCOMPARE(view.focusStep(), 0);
		view.focusStateNode(3);
		view.focusStateNode(4);
		QCOMPARE(view.focusedNode(), 4);
		QCOMPARE(view.focusStep(), 1);
		view.clearNodeFocus();
		QCOMPARE(view.focusedNode(), -1);
		QVERIFY(!view.grab().isNull());
	}

	void simpleLayoutMinimizesCrossings() {
		const hdl::StateGraph graph = loopGraph();
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"),
			QStringLiteral("sepia"));
		view.setLayoutMode(diagram::StateGraphView::SimpleLayout);
		QCOMPARE(view.simpleLayoutCrossingCount(), 0);
		QVERIFY(view.simpleLayoutBridgeCount() >= 1);
		QVERIFY(!view.grab().isNull());
	}

	void smallGraphFallsBackToSimpleUnderLoopMode() {
		hdl::StateGraph graph;
		QVERIFY(hdl::buildStateGraph(kFsm, 3, &graph));
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"),
			QStringLiteral("sepia"));
		QCOMPARE(view.layoutMode(), static_cast<int>(diagram::StateGraphView::LoopLayout));
		QVERIFY(!view.loopLayoutActive());
		QVERIFY(!view.grab().isNull());
	}

	void defaultsToIndexedAndShowsConditionOnSelect() {
		hdl::StateGraph graph;
		QVERIFY(hdl::buildStateGraph(kFsm, 3, &graph));
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"), QStringLiteral("sepia"));
		QCOMPARE(view.conditionMode(), static_cast<int>(diagram::StateGraphView::Indexed));
		QVERIFY(view.infoText().isEmpty());
		view.selectEdge(0);
		QVERIFY(view.infoText().contains(QStringLiteral("条件 1")));
		QVERIFY(view.infoText().contains(QStringLiteral("en")));
		QVERIFY(view.infoText().contains(QStringLiteral("第 4 行")));
		auto *combo = view.findChild<QComboBox *>(QStringLiteral("stateGraphMode"));
		QVERIFY(combo);
		QCOMPARE(combo->currentIndex(), 1);
		combo->setCurrentIndex(diagram::StateGraphView::FullConditions);
		QCOMPARE(view.conditionMode(), static_cast<int>(diagram::StateGraphView::FullConditions));
		QVERIFY(view.infoText().isEmpty());
		view.setConditionMode(diagram::StateGraphView::Smart);
		QCOMPARE(view.conditionMode(), static_cast<int>(diagram::StateGraphView::Smart));
		QVERIFY(!view.grab().isNull());
	}

	void tabModeHidesPopupButtons() {
		hdl::StateGraph graph;
		QVERIFY(hdl::buildStateGraph(kFsm, 3, &graph));
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"), QStringLiteral("sepia"));
		auto *pin = view.findChild<QToolButton *>(QStringLiteral("stateGraphPin"));
		auto *expand = view.findChild<QToolButton *>(QStringLiteral("stateGraphExpand"));
		auto *close = view.findChild<QToolButton *>(QStringLiteral("stateGraphClose"));
		QVERIFY(pin && expand && close);
		QVERIFY(pin->isVisibleTo(&view));
		view.setTabMode(true);
		QVERIFY(view.tabMode());
		QVERIFY(!pin->isVisibleTo(&view));
		QVERIFY(!expand->isVisibleTo(&view));
		QVERIFY(!close->isVisibleTo(&view));
		QVERIFY(view.minimumWidth() <= 360);
	}

	void unpinnedClosesOnOutsideClickAndPinnedStays() {
		hdl::StateGraph graph;
		QVERIFY(hdl::buildStateGraph(kFsm, 3, &graph));
		QPushButton outside;
		outside.resize(80, 30);
		outside.move(20, 20);
		outside.show();
		QTest::qWait(30);
		{
			diagram::StateGraphView view(graph, QStringLiteral("m.sv"),
				QStringLiteral("sepia"));
			view.showAt(QPoint(400, 300));
			QTest::qWait(30);
			QVERIFY(view.isVisible());
			QTest::mouseClick(&outside, Qt::LeftButton);
			QTest::qWait(30);
			QVERIFY(!view.isVisible());
		}
		{
			diagram::StateGraphView view(graph, QStringLiteral("m.sv"),
				QStringLiteral("sepia"));
			view.showAt(QPoint(400, 300));
			view.setPinned(true);
			QTest::qWait(30);
			QTest::mouseClick(&outside, Qt::LeftButton);
			QTest::qWait(30);
			QVERIFY(view.isVisible());
		}
	}

	void pinStateUpdatesButton() {
		hdl::StateGraph graph;
		QVERIFY(hdl::buildStateGraph(kFsm, 3, &graph));
		diagram::StateGraphView view(graph, QStringLiteral("m.sv"), QStringLiteral("sepia"));
		auto *pin = view.findChild<QToolButton *>(QStringLiteral("stateGraphPin"));
		QVERIFY(pin);
		view.setPinned(true);
		QVERIFY(view.pinned());
		QCOMPARE(pin->text(), QStringLiteral("已固定"));
		view.setPinned(false);
		QCOMPARE(pin->text(), QStringLiteral("固定"));
	}
};

QTEST_MAIN(TestStateGraph)
#include "tst_state_graph.moc"
