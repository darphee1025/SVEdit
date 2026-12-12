// case 分支扫描 / 状态跳转图推导：标签行、嵌套 case、三目与 if-else 条件、default 归属。
#include "hdl/CaseGraph.h"

#include <QString>
#include <QtTest>

using namespace svedit::hdl;

namespace {

const QString kFsm = QStringLiteral(
	"module fsm_demo;\n"
	"    always @(*) begin\n"
	"        state_n = state;\n"
	"        case (state)\n"
	"            SB_IDLE: begin\n"
	"                state_n = RX0C08_EN ? SB_PREP : SB_IDLE;\n"
	"            end\n"
	"            SB_PREP: begin\n"
	"                state_n = SB_PREP_rdy ? SB_MBSTART : SB_PREP;\n"
	"            end\n"
	"            SB_MBSTART: begin\n"
	"                state_n = (~mbfifo_empty)&(~MBstart_stall) ? SB_WAITMBDONE : SB_MBSTART;\n"
	"            end\n"
	"            SB_WAITMBDONE: begin\n"
	"                if (MBLOOP_Done)\n"
	"                    if (need_loop_inPicBot)\n"
	"                        state_n = SB_MBLP2START;\n"
	"                    else if (MB_islastInSB)\n"
	"                        state_n = SB_CLEAN;\n"
	"                    else\n"
	"                        state_n = SB_MBSTART;\n"
	"                else\n"
	"                    state_n = SB_WAITMBDONE;\n"
	"            end\n"
	"            SB_MBLP2START: begin\n"
	"                state_n = (~MBstart_stall) ? SB_WAITMBLP2DONE : SB_MBLP2START;\n"
	"            end\n"
	"            SB_WAITMBLP2DONE: begin\n"
	"                state_n = MBLOOP_Done? (MB_islastInSB ? SB_CLEAN : SB_MBSTART) : SB_WAITMBLP2DONE;\n"
	"            end\n"
	"            default: begin\n"
	"                state_n = SB_cleanDone ? SB_IDLE : SB_CLEAN;\n"
	"            end\n"
	"        endcase\n"
	"    end\n"
	"endmodule\n");

} // namespace

class TestCaseGraph : public QObject {
	Q_OBJECT

private slots:
	void findsCaseAtHeaderBranchAndEndcase() {
		CaseBlock block;
		QVERIFY(findCaseAt(kFsm, 3, &block));
		QCOMPARE(block.selector, QStringLiteral("state"));
		QCOMPARE(block.headerLine, 3);
		QCOMPARE(block.endLine, 33);
		QCOMPARE(block.items.size(), 7);
		QCOMPARE(block.items.at(0).label, QStringLiteral("SB_IDLE"));
		QCOMPARE(block.items.at(0).line, 4);
		QCOMPARE(block.items.at(0).labels, QStringList{QStringLiteral("SB_IDLE")});
		QVERIFY(block.items.at(6).isDefault);
		QCOMPARE(block.items.at(6).line, 30);
		// case 体内任意一行都属于最近的分支。
		QVERIFY(findCaseAt(kFsm, 16, &block));
		QCOMPARE(block.items.at(3).label, QStringLiteral("SB_WAITMBDONE"));
		QVERIFY(16 >= block.items.at(3).line && 16 <= block.items.at(3).endLine);
		// endcase 仍能找到 case，但不属于任何分支。
		QVERIFY(findCaseAt(kFsm, 33, &block));
		QVERIFY(33 > block.items.last().endLine);
	}

	void nestedCasePicksInnermostAndSkipsInnerItems() {
		const QString text = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"  case (op)\n"
			"    2'b00: begin : named\n"
			"      x = a ? b : c;\n"
			"    end\n"
			"    2'b01: begin\n"
			"      case (sel)\n"
			"        A: z = 0;\n"
			"        default: z = 1;\n"
			"      endcase\n"
			"    end\n"
			"    default: z = 2;\n"
			"  endcase\n"
			"end\n"
			"endmodule\n");
		CaseBlock outer;
		QVERIFY(findCaseAt(text, 3, &outer));
		QCOMPARE(outer.selector, QStringLiteral("op"));
		QCOMPARE(outer.items.size(), 3);
		QCOMPARE(outer.items.at(0).labels, QStringList{QStringLiteral("2'b00")});
		QCOMPARE(outer.items.at(1).labels, QStringList{QStringLiteral("2'b01")});
		QVERIFY(outer.items.at(2).isDefault);
		CaseBlock inner;
		QVERIFY(findCaseAt(text, 9, &inner));
		QCOMPARE(inner.selector, QStringLiteral("sel"));
		QCOMPARE(inner.items.size(), 2);
		QCOMPARE(inner.items.at(0).label, QStringLiteral("A"));
	}

	void buildsGraphFromTernariesAndIfElse() {
		StateGraph graph;
		QVERIFY(buildStateGraph(kFsm, 16, &graph));
		QCOMPARE(graph.selector, QStringLiteral("state"));
		QCOMPARE(graph.signal, QStringLiteral("state_n"));
		QCOMPARE(graph.nodes.size(), 7);
		QCOMPARE(graph.edges.size(), 10);
		QCOMPARE(graph.nodes.last().name, QStringLiteral("SB_CLEAN"));
		QCOMPARE(graph.nodes.last().tag, QStringLiteral("default"));
		const auto edge = [&graph](const QString &from, const QString &to) {
			for (const StateEdge &item : graph.edges) {
				if (graph.nodes.at(item.from).name == from
					&& graph.nodes.at(item.to).name == to)
					return item;
			}
			return StateEdge();
		};
		QCOMPARE(edge(QStringLiteral("SB_WAITMBDONE"), QStringLiteral("SB_MBLP2START")).condition,
			QStringLiteral("MBLOOP_Done & need_loop_inPicBot"));
		QCOMPARE(edge(QStringLiteral("SB_WAITMBDONE"), QStringLiteral("SB_MBSTART")).condition,
			QStringLiteral("MBLOOP_Done & !need_loop_inPicBot & !MB_islastInSB"));
		QCOMPARE(edge(QStringLiteral("SB_WAITMBLP2DONE"), QStringLiteral("SB_CLEAN")).condition,
			QStringLiteral("MBLOOP_Done & MB_islastInSB"));
		// 源码里没有空格的条件保持原样。
		QCOMPARE(edge(QStringLiteral("SB_MBSTART"), QStringLiteral("SB_WAITMBDONE")).condition,
			QStringLiteral("(~mbfifo_empty)&(~MBstart_stall)"));
	}

	void nonBlockingAndMultipleLabelsShareEdges() {
		const QString text = QStringLiteral(
			"module m;\n"
			"always_ff @(posedge clk)\n"
			"  case (state)\n"
			"    IDLE, WAIT: state_n <= en ? RUN : IDLE;\n"
			"    RUN: if (done) state_n <= IDLE;\n"
			"    default: state_n <= RUN;\n"
			"  endcase\n"
			"endmodule\n");
		StateGraph graph;
		QVERIFY(buildStateGraph(text, 3, &graph));
		QCOMPARE(graph.signal, QStringLiteral("state_n"));
		QCOMPARE(graph.nodes.size(), 4);
		QCOMPARE(graph.edges.size(), 5);
		QCOMPARE(graph.nodes.at(3).name, QStringLiteral("default"));
		QCOMPARE(graph.nodes.at(3).tag, QStringLiteral("其他状态"));
	}

	void noGraphWithoutStateAssignment() {
		const QString text = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"  case (sel)\n"
			"    A: y = 1;\n"
			"    default: y = 0;\n"
			"  endcase\n"
			"end\n"
			"endmodule\n");
		StateGraph graph;
		QVERIFY(!buildStateGraph(text, 4, &graph));
	}

	void handlesCrLfAndComments() {
		QString text = kFsm;
		text.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
		text.replace(QStringLiteral("            default:"),
			QStringLiteral("            // endcase in comment\n            default:"));
		StateGraph graph;
		QVERIFY(buildStateGraph(text, 16, &graph));
		QCOMPARE(graph.edges.size(), 10);
		QCOMPARE(graph.nodes.last().name, QStringLiteral("SB_CLEAN"));
	}
};

QTEST_MAIN(TestCaseGraph)
#include "tst_case_graph.moc"
