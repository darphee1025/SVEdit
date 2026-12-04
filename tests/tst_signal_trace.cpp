#include "analysis/SignalTrace.h"
#include "hdl/HdlStructure.h"

#include <QtTest>

using namespace svedit;
using namespace svedit::analysis;

class TestSignalTrace : public QObject {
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

	static QVector<TraceUnit> sampleUnits() {
		QVector<TraceUnit> units;
		const hdl::HdlDocument document = hdl::parseHdl(sampleText());
		for (const hdl::HdlUnit &unit : document.units) {
			TraceUnit traceUnit;
			traceUnit.file = QStringLiteral("/project/sample.sv");
			traceUnit.unit = unit;
			units.append(traceUnit);
		}
		return units;
	}

	static SignalTracer tracer() {
		return SignalTracer(sampleUnits(), [](const QString &) { return sampleText(); });
	}

	static bool hasKind(const TraceResult &result, const QString &kind) {
		for (const TraceHit &hit : result.hits) {
			if (hit.kind == kind)
				return true;
		}
		return false;
	}

private slots:
	void parsesInstanceConnections() {
		const hdl::HdlDocument document = hdl::parseHdl(sampleText());
		QCOMPARE(document.units.size(), 2);
		const hdl::HdlUnit &top = document.units.at(1);
		QCOMPARE(top.instances.size(), 1);
		QCOMPARE(top.instances.first().moduleName, QStringLiteral("leaf"));
		const QVector<hdl::HdlConnection> &connections = top.instances.first().connections;
		QCOMPARE(connections.size(), 2);
		QCOMPARE(connections.at(0).port, QStringLiteral("a"));
		QCOMPARE(connections.at(0).expression, QStringLiteral("clk"));
		QCOMPARE(connections.at(1).port, QStringLiteral("y"));
		QCOMPARE(connections.at(1).expression, QStringLiteral("dout"));
	}

	void tracesLocalSignalDriversAndLoads() {
		const SignalTracer engine = tracer();
		const TraceResult drivers = engine.trace(QStringLiteral("data"), QStringLiteral("top"),
			QStringLiteral("/project/sample.sv"), 5, TraceMode::Drivers);
		QCOMPARE(drivers.direction, QStringLiteral("wire"));
		QVERIFY(hasKind(drivers, QStringLiteral("连续赋值")));
		QVERIFY(hasKind(drivers, QStringLiteral("过程赋值")));
		bool foundDin = false;
		for (const TraceHit &hit : drivers.hits) {
			if (hit.relatedSignal == QStringLiteral("din"))
				foundDin = true;
		}
		QVERIFY2(foundDin, "连续赋值的来源 din 应可继续追踪");

		const TraceResult loads = engine.trace(QStringLiteral("data"), QStringLiteral("top"),
			QStringLiteral("/project/sample.sv"), 5, TraceMode::Loads);
		QVERIFY(hasKind(loads, QStringLiteral("赋值右值")));
		QVERIFY2(loads.hits.size() >= 1, "至少应命中 always_ff 右侧的 data");
		QVERIFY2(!hasKind(loads, QStringLiteral("连续赋值")), "负载模式不得混入驱动");
		QVERIFY2(!hasKind(loads, QStringLiteral("过程赋值")), "负载模式不得混入过程驱动");
	}

	void tracesInstanceOutputIntoParent() {
		const SignalTracer engine = tracer();
		const TraceResult drivers = engine.trace(QStringLiteral("dout"), QStringLiteral("top"),
			QStringLiteral("/project/sample.sv"), 4, TraceMode::Drivers);
		QVERIFY2(hasKind(drivers, QStringLiteral("实例输出连接")),
			"dout 由 leaf 的 y 输出驱动");
		bool relatedLeaf = false;
		for (const TraceHit &hit : drivers.hits) {
			if (hit.relatedSignal == QStringLiteral("y")
				&& hit.relatedModule == QStringLiteral("leaf"))
				relatedLeaf = true;
		}
		QVERIFY(relatedLeaf);
	}

	void tracesPortToParentConnection() {
		const SignalTracer engine = tracer();
		const TraceResult loads = engine.trace(QStringLiteral("y"), QStringLiteral("leaf"),
			QStringLiteral("/project/sample.sv"), 0, TraceMode::Loads);
		QVERIFY2(hasKind(loads, QStringLiteral("父模块输出连接")),
			"leaf.y 在父层连接到 dout，应作为输出负载");
		bool relatedDout = false;
		for (const TraceHit &hit : loads.hits) {
			if (hit.relatedSignal == QStringLiteral("dout"))
				relatedDout = true;
		}
		QVERIFY(relatedDout);
	}

	void tracesAcrossFilesThroughProjectUnits() {
		const QString leafText = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QString topText = QStringLiteral(
			"module top(input clk, output dout);\n"
			"  leaf u_leaf(.a(clk), .y(dout));\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(leafText).units)
			units.append({QStringLiteral("/project/leaf.sv"), unit});
		for (const hdl::HdlUnit &unit : hdl::parseHdl(topText).units)
			units.append({QStringLiteral("/project/top.sv"), unit});
		SignalTracer engine(units, [leafText, topText](const QString &file) {
			return file.endsWith(QStringLiteral("leaf.sv")) ? leafText : topText;
		});
		const TraceResult loads = engine.trace(QStringLiteral("y"), QStringLiteral("leaf"),
			QStringLiteral("/project/leaf.sv"), 0, TraceMode::Loads);
		bool parentHit = false;
		for (const TraceHit &hit : loads.hits) {
			if (hit.kind == QStringLiteral("父模块输出连接")
				&& hit.file == QStringLiteral("/project/top.sv")
				&& hit.relatedSignal == QStringLiteral("dout"))
				parentHit = true;
		}
		QVERIFY2(parentHit, "跨文件父模块连接应带文件路径与相关信号");
	}

	void tracesFormalOutputPortIntoChild() {
		const SignalTracer engine = tracer();
		// 选中实例连接里的形式端口 y（而不是实际信号 dout）：驱动在 leaf 内部。
		const TraceResult drivers = engine.trace(QStringLiteral("y"), QStringLiteral("top"),
			QStringLiteral("/project/sample.sv"), 8, TraceMode::Drivers);
		QVERIFY2(!drivers.hits.isEmpty(), "形式输出端口应给出可进入子模块的追踪项");
		const TraceHit *intoLeaf = nullptr;
		for (const TraceHit &hit : drivers.hits) {
			if (hit.relatedSignal == QStringLiteral("y")
				&& hit.relatedModule == QStringLiteral("leaf")
				&& hit.relatedFile == QStringLiteral("/project/sample.sv")) {
				intoLeaf = &hit;
			}
		}
		QVERIFY2(intoLeaf != nullptr, "形式输出端口应指向 leaf.y 继续追踪");
		// 继续一步：进入 leaf 后应看到 y 的连续赋值驱动。
		const TraceResult inLeaf = engine.trace(intoLeaf->relatedSignal,
			intoLeaf->relatedModule, intoLeaf->relatedFile, intoLeaf->relatedLine,
			TraceMode::Drivers);
		QVERIFY2(hasKind(inLeaf, QStringLiteral("连续赋值")), "进入 leaf 后应找到 y 的驱动");
	}

	void tracesFormalOutputPortAcrossFiles() {
		const QString leafText = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QString topText = QStringLiteral(
			"module top(input clk, output dout);\n"
			"  leaf u_leaf(.a(clk), .y(dout));\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(leafText).units)
			units.append({QStringLiteral("/project/leaf.sv"), unit});
		for (const hdl::HdlUnit &unit : hdl::parseHdl(topText).units)
			units.append({QStringLiteral("/project/top.sv"), unit});
		SignalTracer engine(units, [leafText, topText](const QString &file) {
			return file.endsWith(QStringLiteral("leaf.sv")) ? leafText : topText;
		});
		const TraceResult drivers = engine.trace(QStringLiteral("y"), QStringLiteral("top"),
			QStringLiteral("/project/top.sv"), 1, TraceMode::Drivers);
		const TraceHit *hit = nullptr;
		for (const TraceHit &candidate : drivers.hits) {
			if (candidate.relatedModule == QStringLiteral("leaf")
				&& candidate.relatedFile == QStringLiteral("/project/leaf.sv"))
				hit = &candidate;
		}
		QVERIFY2(hit != nullptr, "跨文件形式输出端口应指向 leaf.sv");
		const TraceResult inLeaf = engine.trace(hit->relatedSignal, hit->relatedModule,
			hit->relatedFile, hit->relatedLine, TraceMode::Drivers);
		QVERIFY2(hasKind(inLeaf, QStringLiteral("连续赋值")), "跨文件继续追踪应找到驱动");
	}

	void tracesFormalInputPortFromParent() {
		const SignalTracer engine = tracer();
		// 选中形式输入端口 a：驱动来自父层的实际信号 clk。
		const TraceResult drivers = engine.trace(QStringLiteral("a"), QStringLiteral("top"),
			QStringLiteral("/project/sample.sv"), 8, TraceMode::Drivers);
		bool foundClk = false;
		for (const TraceHit &hit : drivers.hits) {
			if (hit.relatedSignal == QStringLiteral("clk"))
				foundClk = true;
		}
		QVERIFY2(foundClk, "形式输入端口应把父层实际信号作为驱动来源");
	}

	void processAssignmentTargetDoesNotBecomeSensitivitySignal() {
		const SignalTracer engine = tracer();
		const TraceResult loads = engine.trace(QStringLiteral("data"), QStringLiteral("top"),
			QStringLiteral("/project/sample.sv"), 5, TraceMode::Loads);
		for (const TraceHit &hit : loads.hits) {
			QVERIFY2(hit.relatedSignal != QStringLiteral("clk"),
				qPrintable(QStringLiteral("always_ff 的敏感信号被误当成赋值目标：%1")
					.arg(hit.detail)));
		}
	}

	void tracesPortDriverThroughNestedInstance() {
		const QString topText = QStringLiteral(
			"module top(input logic clk, input logic [7:0] din, output logic [7:0] dout);\n"
			"  logic [7:0] c_to_b;\n"
			"  A u_a(.clk(clk), .din(din), .c_out(c_to_b));\n"
			"  B u_b(.clk(clk), .din(c_to_b), .dout(dout));\n"
			"endmodule\n");
		const QString aText = QStringLiteral(
			"module A(input logic clk, input logic [7:0] din, output logic [7:0] c_out);\n"
			"  C u_c(.clk(clk), .din(din), .dout(c_out));\n"
			"endmodule\n");
		const QString bText = QStringLiteral(
			"module B(input logic clk, input logic [7:0] din, output logic [7:0] dout);\n"
			"  assign dout = din;\n"
			"endmodule\n");
		const QString cText = QStringLiteral(
			"module C(input logic clk, input logic [7:0] din, output logic [7:0] dout);\n"
			"  logic [7:0] stage;\n"
			"  assign stage = din;\n"
			"  assign dout = stage;\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(topText).units)
			units.append({QStringLiteral("/p/top.sv"), unit});
		for (const hdl::HdlUnit &unit : hdl::parseHdl(aText).units)
			units.append({QStringLiteral("/p/a.sv"), unit});
		for (const hdl::HdlUnit &unit : hdl::parseHdl(bText).units)
			units.append({QStringLiteral("/p/b.sv"), unit});
		for (const hdl::HdlUnit &unit : hdl::parseHdl(cText).units)
			units.append({QStringLiteral("/p/c.sv"), unit});
		SignalTracer engine(units, [topText, aText, bText, cText](const QString &file) {
			if (file.endsWith(QStringLiteral("top.sv"))) return topText;
			if (file.endsWith(QStringLiteral("a.sv"))) return aText;
			if (file.endsWith(QStringLiteral("b.sv"))) return bText;
			return cText;
		});

		const TraceResult topResult = engine.trace(QStringLiteral("c_to_b"),
			QStringLiteral("top"), QStringLiteral("/p/top.sv"), 2, TraceMode::Drivers);
		const TraceHit *toA = nullptr;
		for (const TraceHit &hit : topResult.hits) {
			if (hit.kind == QStringLiteral("实例输出连接")
				&& hit.relatedModule == QStringLiteral("A")
				&& hit.relatedSignal == QStringLiteral("c_out"))
				toA = &hit;
		}
		QVERIFY2(toA != nullptr, "c_to_b 应能跳到 A.c_out");

		const TraceResult inA = engine.trace(toA->relatedSignal, toA->relatedModule,
			toA->relatedFile, toA->relatedLine, TraceMode::Drivers);
		const TraceHit *toC = nullptr;
		for (const TraceHit &hit : inA.hits) {
			if (hit.kind == QStringLiteral("实例输出连接")
				&& hit.relatedModule == QStringLiteral("C")
				&& hit.relatedSignal == QStringLiteral("dout"))
				toC = &hit;
		}
		QVERIFY2(toC != nullptr, "A.c_out 应能跳到 C.dout");

		const TraceResult inC = engine.trace(toC->relatedSignal, toC->relatedModule,
			toC->relatedFile, toC->relatedLine, TraceMode::Drivers);
		QVERIFY2(hasKind(inC, QStringLiteral("连续赋值")), "C 内应找到 dout 的驱动");
	}

	void tracesSameNameParentConnection() {
		const QString text = QStringLiteral(
			"module leaf(input clk);\n"
			"  logic x;\n"
			"  assign x = clk;\n"
			"endmodule\n"
			"module mid(input clk);\n"
			"  leaf u_leaf(.clk(clk));\n"
			"endmodule\n"
			"module top(input clk);\n"
			"  mid u_mid(.clk(clk));\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			units.append({QStringLiteral("/p/chain.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });

		const TraceResult leaf = engine.trace(QStringLiteral("clk"), QStringLiteral("leaf"),
			QStringLiteral("/p/chain.sv"), 0, TraceMode::Drivers);
		const TraceHit *toMid = nullptr;
		for (const TraceHit &hit : leaf.hits) {
			if (hit.kind == QStringLiteral("父模块输入连接")
				&& hit.relatedModule == QStringLiteral("mid")
				&& hit.relatedSignal == QStringLiteral("clk"))
				toMid = &hit;
		}
		QVERIFY2(toMid, "同名父连接 .clk(clk) 应保留为可继续的下一层，而不是终点");

		const TraceResult mid = engine.trace(toMid->relatedSignal, toMid->relatedModule,
			toMid->relatedFile, toMid->relatedLine, TraceMode::Drivers);
		const TraceHit *toTop = nullptr;
		for (const TraceHit &hit : mid.hits) {
			if (hit.kind == QStringLiteral("父模块输入连接")
				&& hit.relatedModule == QStringLiteral("top")
				&& hit.relatedSignal == QStringLiteral("clk"))
				toTop = &hit;
		}
		QVERIFY2(toTop, "同名链路应能继续追到更上一层，由模块限定的访问集防循环");
	}

	void ignoresPreprocessorDirectiveLines() {
		const QString text = QStringLiteral(
			"module m(input a, output b);\n"
			"`ifdef FOO\n"
			"  wire t = a;\n"
			"`else\n"
			"  wire t = ~a;\n"
			"`endif\n"
			"  assign b = t;\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			units.append({QStringLiteral("/p/pp.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });
		const TraceResult drivers = engine.trace(QStringLiteral("b"),
			QStringLiteral("m"), QStringLiteral("/p/pp.sv"), 0, TraceMode::Drivers);
		bool foundAssign = false;
		for (const TraceHit &hit : drivers.hits) {
			QVERIFY2(!hit.detail.trimmed().startsWith(QLatin1String("`")),
				qPrintable(hit.detail));
			if (hit.line == 6 && hit.relatedSignal == QStringLiteral("t"))
				foundAssign = true;
		}
		QVERIFY2(foundAssign, "assign b = t 的来源仍应被追踪到");
	}

	void sameNamedChildPortIsNotAParentDriver() {
		// 外层 input BLK_RAM0 与子模块的 .BLK_RAM0(...) 同名：子模块内部连线不是它的驱动。
		const QString text = QStringLiteral(
			"module child(input [7:0] BLK_RAM0, output y);\n"
			"  assign y = 1'b0;\n"
			"endmodule\n"
			"module mid(input [7:0] BLK_RAM0);\n"
			"  wire [7:0] BLK_RAM0_REV;\n"
			"  assign BLK_RAM0_REV = BLK_RAM0;\n"
			"  child u_child(.BLK_RAM0(BLK_RAM0_REV), .y());\n"
			"endmodule\n"
			"module parent;\n"
			"  wire [7:0] net;\n"
			"  mid u_mid(.BLK_RAM0(net));\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			units.append({QStringLiteral("/p/same.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });

		const TraceResult drivers = engine.trace(QStringLiteral("BLK_RAM0"),
			QStringLiteral("mid"), QStringLiteral("/p/same.sv"), 3, TraceMode::Drivers);
		bool foundParent = false;
		for (const TraceHit &hit : drivers.hits) {
			QVERIFY2(hit.kind != QStringLiteral("实例输入连接")
					|| hit.relatedSignal != QStringLiteral("BLK_RAM0_REV"),
				"子模块同名端口的内部连线不能被当成外层信号的驱动");
			if (hit.kind == QStringLiteral("父模块输入连接")
				&& hit.relatedModule == QStringLiteral("parent")
				&& hit.relatedSignal == QStringLiteral("net"))
				foundParent = true;
		}
		QVERIFY2(foundParent, "真实驱动应来自父模块例化 .BLK_RAM0(net)");
	}

	void tracesAssignmentLoadTargets() {
		const QString text = QStringLiteral(
			"module m(input logic clk, input logic a, output logic y);\n"
			"  logic b;\n"
			"  always_ff @(posedge clk) begin\n"
			"    b <= a;\n"
			"  end\n"
			"  assign y = a;\n"
			"endmodule\n");
		const hdl::HdlDocument document = hdl::parseHdl(text);
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : document.units)
			units.append({QStringLiteral("/p/m.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });
		const TraceResult loads = engine.trace(QStringLiteral("a"), QStringLiteral("m"),
			QStringLiteral("/p/m.sv"), 2, TraceMode::Loads);
		QSet<QString> targets;
		for (const TraceHit &hit : loads.hits) {
			if (hit.locationIsRelated && hit.kind.contains(QStringLiteral("目标")))
				targets.insert(hit.relatedSignal);
		}
		QVERIFY2(targets.contains(QStringLiteral("y")), "assign y = a 的负载目标应为 y");
		QVERIFY2(targets.contains(QStringLiteral("b")), "b <= a 的负载目标应为 b");
		QVERIFY(hasKind(loads, QStringLiteral("连续赋值目标")));
		QVERIFY(hasKind(loads, QStringLiteral("过程赋值目标")));
		bool cleanContinuous = false;
		for (const TraceHit &hit : loads.hits) {
			if (hit.relatedSignal == QStringLiteral("y")
				&& hit.kind == QStringLiteral("连续赋值目标")) {
				cleanContinuous = hit.detail.trimmed().startsWith(QStringLiteral("assign"))
					&& !hit.detail.contains(QStringLiteral("end"));
			}
		}
		QVERIFY2(cleanContinuous, "end 后应把 assign 识别为独立的连续赋值");
	}

	void tracesSlicedContinuousAssignments() {
		const QString text = QStringLiteral(
			"module top(\n"
			"  input logic [7:0] src,\n"
			"  input logic sel,\n"
			"  input logic a,\n"
			"  input logic b,\n"
			"  output logic [9:0] bus\n"
			");\n"
			"  assign bus[9:2] = src;\n"
			"  assign bus[1:0] = sel ? a : b;\n"
			"endmodule\n");
		hdl::HdlUnit unit = hdl::parseHdl(text).units.first();
		TraceUnit traceUnit;
		traceUnit.file = QStringLiteral("/x.sv");
		traceUnit.unit = unit;
		SignalTracer engine({traceUnit}, [text](const QString &) { return text; });
		const TraceResult drivers = engine.trace(QStringLiteral("bus"), QStringLiteral("top"),
			QStringLiteral("/x.sv"), 5, TraceMode::Drivers);
		int continuous = 0;
		bool firstSlice = false;
		bool secondSlice = false;
		for (const TraceHit &hit : drivers.hits) {
			if (hit.kind != QStringLiteral("连续赋值"))
				continue;
			++continuous;
			if (hit.line == 7)
				firstSlice = true;
			if (hit.line == 8)
				secondSlice = true;
		}
		QVERIFY2(continuous >= 2, "两个切片赋值都应出现在驱动结果中");
		QVERIFY2(firstSlice, "bus[9:2] 的连续赋值应作为驱动");
		QVERIFY2(secondSlice, "bus[1:0] 的三元连续赋值应作为驱动");
	}

	void ignoresCommentsAndStrings() {
		const QString text = QStringLiteral(
			"module m(input a, output y);\n"
			"  // assign y = a;\n"
			"  assign y = 1'b0; /* a */\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		hdl::HdlUnit unit = hdl::parseHdl(text).units.first();
		TraceUnit traceUnit;
		traceUnit.file = QStringLiteral("/x.sv");
		traceUnit.unit = unit;
		units.append(traceUnit);
		SignalTracer engine(units, [text](const QString &) { return text; });
		const TraceResult loads = engine.trace(QStringLiteral("a"), QStringLiteral("m"),
			QStringLiteral("/x.sv"), 0, TraceMode::Loads);
		QVERIFY2(loads.hits.isEmpty(), "注释和字符串里的 a 不应算负载");
	}

	// 实例位置写的是 `define 宏（本文件没有 include 宏定义，文本里仍是宏名）：
	// 传入展开名字的 resolver 后，进入子模块与回到父层两个方向都不该丢。
	void tracesThroughMacroAliasedInstanceWithResolver() {
		const QString leafText = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QString topText = QStringLiteral(
			"module top(input clk, output dout);\n"
			"  `RAM u_leaf(.a(clk), .y(dout));\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(leafText).units)
			units.append({QStringLiteral("/project/leaf.sv"), unit});
		for (const hdl::HdlUnit &unit : hdl::parseHdl(topText).units)
			units.append({QStringLiteral("/project/top.sv"), unit});
		// 先确认解析留在文本里的是宏名，不是 leaf。
		QCOMPARE(units.at(1).unit.instances.first().moduleName, QStringLiteral("RAM"));

		const auto resolve = [](const QString &name) {
			return name == QStringLiteral("RAM") ? QStringLiteral("leaf") : name;
		};
		SignalTracer engine(units, [leafText, topText](const QString &file) {
			return file.endsWith(QStringLiteral("leaf.sv")) ? leafText : topText;
		}, resolve);

		const TraceResult intoChild = engine.trace(QStringLiteral("clk"), QStringLiteral("top"),
			QStringLiteral("/project/top.sv"), 0, TraceMode::Loads);
		bool hopIn = false;
		for (const TraceHit &hit : intoChild.hits) {
			if (hit.relatedModule == QStringLiteral("leaf")
				&& hit.relatedSignal == QStringLiteral("a"))
				hopIn = true;
		}
		QVERIFY2(hopIn, qPrintable(QStringLiteral("loads=%1 notes=%2")
			.arg(intoChild.hits.size()).arg(intoChild.notes.join(QLatin1Char('|')))));

		const TraceResult backToParent = engine.trace(QStringLiteral("a"), QStringLiteral("leaf"),
			QStringLiteral("/project/leaf.sv"), 0, TraceMode::Drivers);
		bool hopOut = false;
		for (const TraceHit &hit : backToParent.hits) {
			if (hit.kind == QStringLiteral("父模块输入连接")
				&& hit.file == QStringLiteral("/project/top.sv")
				&& hit.relatedSignal == QStringLiteral("clk"))
				hopOut = true;
		}
		QVERIFY2(hopOut, qPrintable(QStringLiteral("drivers=%1 notes=%2")
			.arg(backToParent.hits.size()).arg(backToParent.notes.join(QLatin1Char('|')))));
	}

	// 没有 resolver 时保持原口径：宏名子模块按「不在索引里」提示，不假装能追踪。
	void macroAliasedInstanceWithoutResolverStaysUnknown() {
		const QString leafText = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QString topText = QStringLiteral(
			"module top(input clk, output dout);\n"
			"  `RAM u_leaf(.a(clk), .y(dout));\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(leafText).units)
			units.append({QStringLiteral("/project/leaf.sv"), unit});
		for (const hdl::HdlUnit &unit : hdl::parseHdl(topText).units)
			units.append({QStringLiteral("/project/top.sv"), unit});
		SignalTracer engine(units, [leafText, topText](const QString &file) {
			return file.endsWith(QStringLiteral("leaf.sv")) ? leafText : topText;
		});
		const TraceResult result = engine.trace(QStringLiteral("clk"), QStringLiteral("top"),
			QStringLiteral("/project/top.sv"), 0, TraceMode::Loads);
		QVERIFY2(result.notes.join(QLatin1Char('|')).contains(QStringLiteral("RAM")),
			qPrintable(result.notes.join(QLatin1Char('|'))));
	}

	// .* 登记的是「按名字隐式连接」：追踪要按子模块端口展开成同名连接，两个方向都不能断。
	void tracesThroughStarConnectedInstance() {
		const QString text = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"
			"module top(input a, output y);\n"
			"  leaf u_leaf(.*);\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			units.append({QStringLiteral("/x.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });

		const TraceResult intoLeaf = engine.trace(QStringLiteral("a"), QStringLiteral("top"),
			QStringLiteral("/x.sv"), 5, TraceMode::Loads);
		QVERIFY2(hasKind(intoLeaf, QStringLiteral("实例输入连接")), qPrintable(QStringLiteral(
			"loads=%1 notes=%2").arg(intoLeaf.hits.size())
			.arg(intoLeaf.notes.join(QLatin1Char('|')))));

		const TraceResult backToParent = engine.trace(QStringLiteral("a"), QStringLiteral("leaf"),
			QStringLiteral("/x.sv"), 0, TraceMode::Drivers);
		bool parentHop = false;
		for (const TraceHit &hit : backToParent.hits) {
			if (hit.kind == QStringLiteral("父模块输入连接") && hit.relatedSignal == QStringLiteral("a"))
				parentHop = true;
		}
		QVERIFY2(parentHop, qPrintable(QStringLiteral("drivers=%1 notes=%2")
			.arg(backToParent.hits.size()).arg(backToParent.notes.join(QLatin1Char('|')))));
	}

	// 父层没有同名信号时 .* 连不上任何端口：不能凭空造出一条边来。
	void starConnectionOnlyLinksSameNamedSignals() {
		const QString text = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"
			"module top(input clk, output dout);\n"
			"  leaf u_leaf(.*);\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			units.append({QStringLiteral("/x.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });
		const TraceResult loads = engine.trace(QStringLiteral("clk"), QStringLiteral("top"),
			QStringLiteral("/x.sv"), 5, TraceMode::Loads);
		QVERIFY2(!hasKind(loads, QStringLiteral("实例输入连接")), qPrintable(QStringLiteral(
			"loads=%1").arg(loads.hits.size())));
	}

	// 显式写过 .a(...) 的端口不再被 .* 重复补一条同名连接。
	void starConnectionDoesNotOverrideExplicitPort() {
		const QString text = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"
			"module top(input a, input [7:0] data, output y);\n"
			"  leaf u_leaf(.*, .a(data));\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			units.append({QStringLiteral("/x.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });
		const TraceResult loads = engine.trace(QStringLiteral("a"), QStringLiteral("top"),
			QStringLiteral("/x.sv"), 5, TraceMode::Loads);
		QVERIFY2(!hasKind(loads, QStringLiteral("实例输入连接")), qPrintable(QStringLiteral(
			"loads=%1").arg(loads.hits.size())));
		const TraceResult yDrivers = engine.trace(QStringLiteral("y"), QStringLiteral("top"),
			QStringLiteral("/x.sv"), 5, TraceMode::Drivers);
		QVERIFY2(hasKind(yDrivers, QStringLiteral("实例输出连接")), qPrintable(QStringLiteral(
			"drivers=%1").arg(yDrivers.hits.size())));
	}

	// .*base 的匹配基准是基址的成员，不是本层同名信号：这一层不跨，也不凭空造边。
	void namedBaseWildcardDoesNotTraceThrough() {
		const QString text = QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"
			"module top(input a, output y);\n"
			"  leaf u_leaf(.*base);\n"
			"endmodule\n");
		QVector<TraceUnit> units;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(text).units)
			units.append({QStringLiteral("/x.sv"), unit});
		SignalTracer engine(units, [text](const QString &) { return text; });

		const TraceResult loads = engine.trace(QStringLiteral("a"), QStringLiteral("top"),
			QStringLiteral("/x.sv"), 5, TraceMode::Loads);
		QVERIFY2(!hasKind(loads, QStringLiteral("实例输入连接")), qPrintable(QStringLiteral(
			"loads=%1").arg(loads.hits.size())));
		const TraceResult drivers = engine.trace(QStringLiteral("a"), QStringLiteral("leaf"),
			QStringLiteral("/x.sv"), 0, TraceMode::Drivers);
		QVERIFY2(!hasKind(drivers, QStringLiteral("父模块输入连接")), qPrintable(QStringLiteral(
			"drivers=%1").arg(drivers.hits.size())));
		QVERIFY2(drivers.notes.join(QLatin1Char('|')).contains(QStringLiteral(".*base")),
			qPrintable(drivers.notes.join(QLatin1Char('|'))));
	}
};

QTEST_MAIN(TestSignalTrace)
#include "tst_signal_trace.moc"
