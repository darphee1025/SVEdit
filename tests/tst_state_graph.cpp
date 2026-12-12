// 状态跳转图视窗：默认序号模式、三档切换、信息窗显示实际条件、弹窗→标签页。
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

} // namespace

class TestStateGraph : public QObject {
	Q_OBJECT

private slots:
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
