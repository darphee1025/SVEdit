#include "analysis/TraceGraph.h"

#include "hdl/HdlStructure.h"

#include <QtTest>

using namespace svedit;
using namespace svedit::analysis;

class TestTraceGraph : public QObject {
	Q_OBJECT

private:
	static QString sampleText() {
		return QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"
			"\n"
			"module top(input clk, input [7:0] din, output [7:0] dout);\n"
			"  wire [7:0] data;\n"
			"  assign data = din & 8'hff;\n"
			"  always_ff @(posedge clk) data <= data + 1;\n"
			"  leaf u_leaf(.a(clk), .y(dout));\n"
			"endmodule\n");
	}

	static QVector<TraceUnit> units() {
		QVector<TraceUnit> result;
		const hdl::HdlDocument document = hdl::parseHdl(sampleText());
		for (const hdl::HdlUnit &unit : document.units)
			result.append({QStringLiteral("/project/sample.sv"), unit});
		return result;
	}

	static SignalTracer tracer() {
		return SignalTracer(units(), [](const QString &) { return sampleText(); });
	}

	static QVector<const TraceGraphNode *> nodesAt(const TraceGraph &graph, int line) {
		QVector<const TraceGraphNode *> result;
		for (const TraceGraphNode &node : graph.nodes) {
			if (node.line == line)
				result.append(&node);
		}
		return result;
	}

	static int countSide(const TraceGraph &graph, TraceGraphSide side) {
		int count = 0;
		for (const TraceGraphNode &node : graph.nodes) {
			if (node.side == side)
				++count;
		}
		return count;
	}

private slots:
	void buildsBothDirections() {
		const SignalTracer engine = tracer();
		const TraceGraph graph = buildTraceGraph(engine, QStringLiteral("data"),
			QStringLiteral("top"), QStringLiteral("/project/sample.sv"), 5);
		QVERIFY(graph.hasContent());
		QCOMPARE(graph.nodes.first().side, TraceGraphSide::Signal);
		QCOMPARE(graph.nodes.first().symbol, QStringLiteral("data"));
		QVERIFY(countSide(graph, TraceGraphSide::Drivers) >= 2);
		QVERIFY(countSide(graph, TraceGraphSide::Loads) >= 1);
		QCOMPARE(graph.driverCount, 2);
		QCOMPARE(graph.loadCount, 1);
		QVERIFY(graph.moduleCount >= 1);
		for (const TraceGraphNode &node : graph.nodes) {
			if (node.load)
				QVERIFY2(node.relatedSignal != QStringLiteral("clk"),
					"敏感信号 clk 不应成为负载目标");
		}
	}

	void assignmentNodeUsesTracedSignalForClick() {
		const SignalTracer engine = tracer();
		const TraceGraph graph = buildTraceGraph(engine, QStringLiteral("data"),
			QStringLiteral("top"), QStringLiteral("/project/sample.sv"), 5);
		bool foundDriver = false;
		for (const TraceGraphNode &node : graph.nodes) {
			if (!node.driver || node.tag != QStringLiteral("连续赋值"))
				continue;
			foundDriver = true;
			QCOMPARE(node.symbol, QStringLiteral("data"));
		}
		QVERIFY(foundDriver);
	}

	void mergesTargetAndRightHandSideOnSameLine() {
		const SignalTracer engine = tracer();
		const TraceGraph graph = buildTraceGraph(engine, QStringLiteral("din"),
			QStringLiteral("top"), QStringLiteral("/project/sample.sv"), 5);
		const QVector<const TraceGraphNode *> line6 = nodesAt(graph, 6);
		QCOMPARE(line6.size(), 1);
		QVERIFY(line6.first()->load);
		QVERIFY(line6.first()->tag.contains(QStringLiteral("目标")));
		for (const TraceGraphNode &node : graph.nodes) {
			if (node.line != 6)
				continue;
			QVERIFY2(!node.tag.contains(QStringLiteral("右值")),
				"同一行的目标与右值不应各画一个节点");
		}
	}

	void filtersPortDeclarationEcho() {
		const SignalTracer engine = tracer();
		const TraceGraph graph = buildTraceGraph(engine, QStringLiteral("clk"),
			QStringLiteral("top"), QStringLiteral("/project/sample.sv"), 4);
		for (const TraceGraphNode &node : graph.nodes) {
			if (node.line != 4)
				continue;
			QVERIFY2(!node.tag.contains(QStringLiteral("引用")),
				qPrintable(QStringLiteral("声明行不应作为负载：%1").arg(node.detail)));
		}
	}

	void followsInstanceHopIntoChildLane() {
		const SignalTracer engine = tracer();
		const TraceGraph graph = buildTraceGraph(engine, QStringLiteral("dout"),
			QStringLiteral("top"), QStringLiteral("/project/sample.sv"), 4);
		QVERIFY(graph.hasContent());
		bool foundHop = false;
		bool foundLeafDriver = false;
		for (const TraceGraphNode &node : graph.nodes) {
			if (node.crossModule && node.relatedModule == QStringLiteral("leaf"))
				foundHop = true;
			if (node.module == QStringLiteral("leaf") && node.driver)
				foundLeafDriver = true;
		}
		QVERIFY2(foundHop, "dout 应通过实例输出连接进入 leaf");
		QVERIFY2(foundLeafDriver, "进入 leaf 后应看到 y 的驱动节点");
		QVERIFY(graph.lanes.size() >= 2);
		bool leafLane = false;
		for (const TraceGraphLane &lane : graph.lanes) {
			if (lane.module == QStringLiteral("leaf"))
				leafLane = true;
		}
		QVERIFY(leafLane);
	}

	void shortTagUsesCompactConnectionNames() {
		const QString text = QStringLiteral(
			"module child(input logic i, output logic o);\n"
			"  assign o = i;\n"
			"endmodule\n"
			"module top(input logic a, output logic b);\n"
			"  child u(.i(a), .o(b));\n"
			"endmodule\n");
		QVector<TraceUnit> list;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			list.append({QStringLiteral("/p/two.sv"), unit});
		SignalTracer engine(list, [text](const QString &) { return text; });

		const auto hasTag = [](const TraceGraph &graph, const QString &tag) {
			for (const TraceGraphNode &node : graph.nodes) {
				if (node.tag == tag)
					return true;
			}
			return false;
		};
		const TraceGraph loads = buildTraceGraph(engine, QStringLiteral("a"),
			QStringLiteral("top"), QStringLiteral("/p/two.sv"), 3);
		QVERIFY2(hasTag(loads, QStringLiteral("实例输入")),
			"实例输入连接的短标签应是“实例输入”");
		const TraceGraph drivers = buildTraceGraph(engine, QStringLiteral("b"),
			QStringLiteral("top"), QStringLiteral("/p/two.sv"), 3);
		QVERIFY2(hasTag(drivers, QStringLiteral("实例输出")),
			"实例输出连接的短标签应是“实例输出”");
		const TraceGraph parent = buildTraceGraph(engine, QStringLiteral("i"),
			QStringLiteral("child"), QStringLiteral("/p/two.sv"), 0);
		QVERIFY2(hasTag(parent, QStringLiteral("父层输入")),
			"父模块输入连接的短标签应是“父层输入”");
	}

	void keepsRootKeyOutOfRecursion() {
		const QString text = QStringLiteral(
			"module top(output y);\n"
			"  wire a;\n"
			"  assign a = a;\n"
			"  assign y = a;\n"
			"endmodule\n");
		QVector<TraceUnit> list;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			list.append({QStringLiteral("/project/self.sv"), unit});
		SignalTracer engine(list, [text](const QString &) { return text; });
		const TraceGraph graph = buildTraceGraph(engine, QStringLiteral("a"),
			QStringLiteral("top"), QStringLiteral("/project/self.sv"), 1);
		QVERIFY(graph.nodes.size() < 30);
		QVERIFY(graph.nodes.size() >= 2);
	}
};

QTEST_APPLESS_MAIN(TestTraceGraph)
#include "tst_trace_graph.moc"
