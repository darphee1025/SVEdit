// 模块图数据：端口、子实例、子模块间网络与 assign 目录。
#include "diagram/ModuleGraph.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;
using namespace svedit::diagram;

namespace {

void writeFile(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
	file.close();
}

project::ResolvedProject projectWithFiles(const QString &root, const QStringList &names) {
	project::ResolvedProject project;
	project.config.filePath = root + QStringLiteral("/test.svedit-project");
	project.config.projectDir = root;
	project.config.baseDir = root;
	project.config.workspaceRoot = root;
	project.config.name = QStringLiteral("test");
	for (const QString &name : names)
		project.files.append(QDir(root).filePath(name));
	return project;
}

/// 用临时工程建索引；顶层固定为 top，避免自动顶层识别干扰被测点。
void buildIndex(const QString &root, const QStringList &names, project::ProjectIndex *index) {
	project::ResolvedProject project = projectWithFiles(root, names);
	project.config.tops = QStringList{QStringLiteral("top")};
	QVERIFY2(index->build(project), qPrintable(index->warnings().join(QLatin1Char('|'))));
}

bool hasPort(const QVector<PortInfo> &ports, const QString &name, const QString &direction) {
	for (const PortInfo &port : ports) {
		if (port.name == name && port.direction == direction)
			return true;
	}
	return false;
}

} // namespace

class TestModuleGraph : public QObject {
	Q_OBJECT
private:
	static QString sample() {
		return QStringLiteral(
			"module top(input logic clk, input logic [7:0] din, output logic [7:0] dout);\n"
			"  logic [7:0] mid;\n"
			"  logic dbg;\n"
			"  assign mid = din;\n"
			"  assign dbg = mid;\n"
			"  u_a u_a(.clk(clk), .din(din), .dout(mid));\n"
			"  u_b u_b(.clk(clk), .din(mid), .dout(dout));\n"
			"endmodule\n");
	}

private slots:
	static ModuleGraph bundleFixture(const QStringList &forward, const QStringList &reverse,
		const QStringList &inputs, const QStringList &outputs) {
		ModuleGraph graph;
		graph.moduleName = QStringLiteral("top");
		graph.blocks.resize(2);
		graph.blocks[0].instanceName = QStringLiteral("u_a");
		graph.blocks[1].instanceName = QStringLiteral("u_b");
		for (const QString &name : inputs) {
			PortInfo port;
			port.name = name;
			port.direction = QStringLiteral("input");
			graph.topPorts.append(port);
			ConnectionInfo connection;
			connection.block = 0;
			connection.net = name;
			connection.parentSignal = name;
			connection.childInput = true;
			graph.connections.append(connection);
		}
		for (const QString &name : outputs) {
			PortInfo port;
			port.name = name;
			port.direction = QStringLiteral("output");
			graph.topPorts.append(port);
			ConnectionInfo connection;
			connection.block = 0;
			connection.net = name;
			connection.parentSignal = name;
			connection.childOutput = true;
			graph.connections.append(connection);
		}
		const auto link = [&graph](int from, int to, const QString &net) {
			ConnectionInfo producer;
			producer.block = from;
			producer.net = net;
			producer.parentSignal = net;
			producer.childOutput = true;
			graph.connections.append(producer);
			ConnectionInfo consumer;
			consumer.block = to;
			consumer.net = net;
			consumer.parentSignal = net;
			consumer.childInput = true;
			graph.connections.append(consumer);
		};
		for (const QString &net : forward)
			link(0, 1, net);
		for (const QString &net : reverse)
			link(1, 0, net);
		return graph;
	}

	void bundlesGroupByPairAndDirection() {
		const ModuleGraph graph = bundleFixture(
			{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")},
			{QStringLiteral("x"), QStringLiteral("y")}, {}, {});
		const QVector<BundleInfo> bundles = buildBundles(graph, {}, {});
		QCOMPARE(bundles.size(), 2);
		for (const BundleInfo &bundle : bundles) {
			QCOMPARE(bundle.kind, BundleKind::ModuleToModule);
			if (bundle.fromBlock == 0) {
				QCOMPARE(bundle.toBlock, 1);
				QCOMPARE(bundle.nets, (QStringList{QStringLiteral("a"), QStringLiteral("b"),
					QStringLiteral("c")}));
			} else {
				QCOMPARE(bundle.fromBlock, 1);
				QCOMPARE(bundle.toBlock, 0);
				QCOMPARE(bundle.nets, (QStringList{QStringLiteral("x"), QStringLiteral("y")}));
			}
		}
	}

	void singleNetDoesNotFormBundle() {
		const ModuleGraph graph = bundleFixture({QStringLiteral("only")}, {}, {}, {});
		QSet<QString> individual;
		const QVector<BundleInfo> bundles = buildBundles(graph, {}, {}, &individual);
		QVERIFY(bundles.isEmpty());
		QVERIFY(individual.contains(QStringLiteral("only")));
	}

	void splitAndHiddenNetsFallBackToIndividual() {
		const ModuleGraph graph = bundleFixture(
			{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}, {}, {}, {});
		QSet<QString> individual;
		const QVector<BundleInfo> splitBundles = buildBundles(graph, {},
			{QStringLiteral("b")}, &individual);
		QCOMPARE(splitBundles.size(), 1);
		QCOMPARE(splitBundles.first().nets,
			(QStringList{QStringLiteral("a"), QStringLiteral("c")}));
		QVERIFY(individual.contains(QStringLiteral("b")));

		QSet<QString> hiddenIndividual;
		const QVector<BundleInfo> hiddenBundles = buildBundles(graph,
			{QStringLiteral("c")}, {}, &hiddenIndividual);
		QCOMPARE(hiddenBundles.size(), 1);
		QCOMPARE(hiddenBundles.first().nets,
			(QStringList{QStringLiteral("a"), QStringLiteral("b")}));
		QVERIFY(!hiddenIndividual.contains(QStringLiteral("c")));

		QSet<QString> shrinkIndividual;
		const QVector<BundleInfo> shrinkBundles = buildBundles(graph,
			{QStringLiteral("b"), QStringLiteral("c")}, {}, &shrinkIndividual);
		QVERIFY(shrinkBundles.isEmpty());
		QVERIFY(shrinkIndividual.contains(QStringLiteral("a")));
	}

	void hiddenBlocksDropTheirConnections() {
		const ModuleGraph graph = bundleFixture(
			{QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}, {}, {}, {});
		QSet<QString> hiddenInstance;
		hiddenInstance.insert(QStringLiteral("u_a"));
		QSet<QString> individual;
		const QVector<BundleInfo> bundles = buildBundles(graph, {}, {}, &individual,
			hiddenInstance);
		QVERIFY(bundles.isEmpty());
		QVERIFY(individual.contains(QStringLiteral("a")));

		hiddenInstance.clear();
		hiddenInstance.insert(QStringLiteral("u_b"));
		const QVector<BundleInfo> consumerHidden = buildBundles(graph, {}, {}, nullptr,
			hiddenInstance);
		QVERIFY(consumerHidden.isEmpty());
	}

	void topBoundaryBundlesFollowTheirBlock() {
		const ModuleGraph graph = bundleFixture({}, {},
			{QStringLiteral("clk"), QStringLiteral("din")},
			{QStringLiteral("dout"), QStringLiteral("valid")});
		QSet<QString> individual;
		const QVector<BundleInfo> bundles = buildBundles(graph, {}, {}, &individual);
		QCOMPARE(bundles.size(), 2);
		QVERIFY(individual.isEmpty());
		for (const BundleInfo &bundle : bundles) {
			if (bundle.kind == BundleKind::TopInputToBlock) {
				QCOMPARE(bundle.fromBlock, -1);
				QCOMPARE(bundle.toBlock, 0);
				QCOMPARE(bundle.nets, (QStringList{QStringLiteral("clk"),
					QStringLiteral("din")}));
			} else {
				QCOMPARE(bundle.kind, BundleKind::BlockToTopOutput);
				QCOMPARE(bundle.fromBlock, 0);
				QCOMPARE(bundle.toBlock, -1);
				QCOMPARE(bundle.nets, (QStringList{QStringLiteral("dout"),
					QStringLiteral("valid")}));
			}
		}
	}

	void implicitNetsBecomeTheirOwnSignalCategory() {
		project::ProjectIndex index;
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("DUT_TOP"), QString(),
			-1, index, QStringLiteral(
				"module DUT_TOP (input logic clk);\n"
				"  wire [7:0] bus;\n"
				"  MOD_CDEF u_cdef (.MBY (MBY), .bus (bus));\n"
				"endmodule\n"));
		// 判定与大纲、源码标记同源：MBY 未声明只出现在连接里 → 隐式；bus 已声明 → 不是
		QVERIFY(graph.implicitSignals.contains(QStringLiteral("MBY")));
		QVERIFY(!graph.implicitSignals.contains(QStringLiteral("bus")));
		bool foundMby = false;
		bool foundBus = false;
		for (const SignalInfo &signal : graph.signalList) {
			if (signal.name == QStringLiteral("MBY")) {
				foundMby = true;
				QCOMPARE(signal.kind, QStringLiteral("implicit"));
				QVERIFY2(signal.implicitNet, "MBY 应标成隐式，筛选面板才单独成类");
				QVERIFY2(signal.structural,
					"隐式线网确实驱动一根网络，要能勾选显示/隐藏");
			}
			if (signal.name == QStringLiteral("bus")) {
				foundBus = true;
				QVERIFY(!signal.implicitNet);
			}
		}
		QVERIFY2(foundMby, "隐式线网要出现在信号清单里，否则筛选面板看不到它");
		QVERIFY(foundBus);
		// 隐式线网仍然形成连线（图上画得出）
		bool linked = false;
		for (const ConnectionInfo &connection : graph.connections) {
			if (connection.net == QStringLiteral("MBY"))
				linked = true;
		}
		QVERIFY(linked);
	}

	void defaultNetTypeNoneLeavesImplicitCategoryEmpty() {
		project::ProjectIndex index;
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("DUT_TOP"), QString(),
			-1, index, QStringLiteral(
				"`default_nettype none\n"
				"module DUT_TOP (input logic clk);\n"
				"  MOD_CDEF u_cdef (.MBY (MBY));\n"
				"endmodule\n"));
		QVERIFY(graph.implicitSignals.isEmpty());
		for (const SignalInfo &signal : graph.signalList)
			QVERIFY(!signal.implicitNet);
	}

	void buildsPortsBlocksAndChildLinks() {
		project::ProjectIndex index;
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), QString(),
			-1, index, sample());
		QCOMPARE(graph.moduleName, QStringLiteral("top"));
		QCOMPARE(graph.topPorts.size(), 3);
		QCOMPARE(graph.blocks.size(), 2);
		QCOMPARE(graph.blocks.at(0).instanceName, QStringLiteral("u_a"));
		QCOMPARE(graph.blocks.at(1).instanceName, QStringLiteral("u_b"));
		QCOMPARE(graph.connections.size(), 6);
		bool midLink = false;
		for (const ConnectionInfo &connection : graph.connections) {
			if (connection.net == QStringLiteral("mid"))
				midLink = true;
		}
		QVERIFY2(midLink, "子模块之间的 mid 网络应形成连线");
		QVERIFY(graph.structuralSignals.contains(QStringLiteral("mid")));
	}

	void collectsAssignOnlySignals() {
		project::ProjectIndex index;
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), QString(),
			-1, index, sample());
		bool foundDbg = false;
		bool foundMid = false;
		for (const SignalInfo &signal : graph.signalList) {
			if (signal.name == QStringLiteral("dbg")) {
				foundDbg = true;
				QVERIFY2(signal.assignOnly, "dbg 只经 assign 出现");
				QVERIFY(!signal.structural);
			}
			if (signal.name == QStringLiteral("mid")) {
				foundMid = true;
				QVERIFY2(signal.structural, "mid 同时参与子模块连接，应视为结构网络");
				QVERIFY(!signal.assignOnly);
			}
		}
		QVERIFY(foundDbg);
		QVERIFY(foundMid);
		QCOMPARE(graph.assigns.size(), 2);
	}

	void unresolvedChildrenAreMarked() {
		project::ProjectIndex index;
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), QString(),
			-1, index, sample());
		QCOMPARE(graph.blocks.size(), 2);
		QVERIFY(graph.blocks.at(0).unresolved);
		QVERIFY(!graph.warnings.isEmpty());
	}

	// 实例位置写的是 `define 宏（宏定义在别的文件、本文件没 include，所以文本里仍是宏名）：
	// 子模块单元按索引展开后的名字取，否则端口方向全成「未知」、块画成虚线。
	void macroAliasedChildUsesResolvedModule() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top(input clk, output y);\n"
			"  `RAM u_ram (.a(clk), .y(y));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/ram.sv"), QStringLiteral(
			"module ram(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/defs.sv"), QStringLiteral(
			"`define RAM ram\n"
			"module defs; endmodule\n"));
		project::ProjectIndex index;
		buildIndex(root, {QStringLiteral("top.sv"), QStringLiteral("ram.sv"),
			QStringLiteral("defs.sv")}, &index);
		const project::ProjectIndex::Definition top = index.definitions(QStringLiteral("top")).first();

		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), top.file,
			top.line, index);
		QCOMPARE(graph.blocks.size(), 1);
		QVERIFY2(!graph.blocks.at(0).unresolved, qPrintable(graph.warnings.join(QLatin1Char('|'))));
		// 块上仍写源码里的宏名，端口来自展开后的真模块。
		QCOMPARE(graph.blocks.at(0).moduleName, QStringLiteral("RAM"));
		QVERIFY2(hasPort(graph.blocks.at(0).ports, QStringLiteral("a"),
			QStringLiteral("input")), "a 端口应来自展开后的 ram");
		QVERIFY2(hasPort(graph.blocks.at(0).ports, QStringLiteral("y"),
			QStringLiteral("output")), "子块端口应来自 ram");
		bool inputKnown = false;
		bool outputKnown = false;
		for (const ConnectionInfo &connection : graph.connections) {
			if (connection.port == QStringLiteral("a"))
				inputKnown = connection.childInput && !connection.childOutput;
			if (connection.port == QStringLiteral("y"))
				outputKnown = connection.childOutput && !connection.childInput;
		}
		QVERIFY2(inputKnown, "a 是输入端口，方向应已知");
		QVERIFY2(outputKnown, "y 是输出端口，方向应已知");

		// 直接用宏名开图（在实例名上点「画模块图」走的就是这条路径）：根模块也要按展开名找。
		const project::ProjectIndex::Definition ram = index.definitions(QStringLiteral("RAM")).first();
		const ModuleGraph viaMacro = buildModuleGraph(QStringLiteral("RAM"), ram.file,
			ram.line, index);
		QCOMPARE(viaMacro.topPorts.size(), 2);
		QVERIFY2(!viaMacro.warnings.contains(QStringLiteral("未找到模块定义：RAM")),
			qPrintable(viaMacro.warnings.join(QLatin1Char('|'))));
	}

	// 同名模块重复定义：图沿用索引「第一个 wins」的选定，并把这件事说出来。
	void duplicateChildModulePicksFirstAndDiscloses() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top(input a);\n"
			"  dup u_dup (.a(a));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/dup_a.sv"), QStringLiteral(
			"module dup(input a, output p_first);\nendmodule\n"));
		writeFile(root + QStringLiteral("/dup_b.sv"), QStringLiteral(
			"module dup(input a, output p_second);\nendmodule\n"));
		project::ProjectIndex index;
		buildIndex(root, {QStringLiteral("top.sv"), QStringLiteral("dup_a.sv"),
			QStringLiteral("dup_b.sv")}, &index);
		QCOMPARE(index.definitions(QStringLiteral("dup")).size(), 2);
		const project::ProjectIndex::Definition top = index.definitions(QStringLiteral("top")).first();

		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), top.file,
			top.line, index);
		QCOMPARE(graph.blocks.size(), 1);
		QVERIFY2(hasPort(graph.blocks.at(0).ports, QStringLiteral("p_first"),
			QStringLiteral("output")), "应使用索引选定的那条定义（先索引到的）");
		QVERIFY2(!hasPort(graph.blocks.at(0).ports, QStringLiteral("p_second"),
			QStringLiteral("output")), "不该混入另一条同名定义");
		QString joined;
		for (const QString &warning : graph.warnings)
			joined += warning + QLatin1Char('|');
		QVERIFY2(joined.contains(QStringLiteral("重复定义 2 处")), qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral("dup_a.sv:1")), qPrintable(joined));
	}

	// .* 是「按名字隐式连接」：图上要按子模块端口展开成一根根真实的线，
	// 而不是画出一个名为 * 的假引脚，也不该把父层没有同名信号的端口连出来。
	void starConnectionsExpandToMatchingPorts() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top(input a, output y);\n"
			"  leaf u_leaf(.*);\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral(
			"module leaf(input a, output y, input orphan);\n"
			"  assign y = a;\n"
			"endmodule\n"));
		project::ProjectIndex index;
		buildIndex(root, {QStringLiteral("top.sv"), QStringLiteral("leaf.sv")}, &index);
		const project::ProjectIndex::Definition top
			= index.definitions(QStringLiteral("top")).first();

		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), top.file,
			top.line, index);
		QCOMPARE(graph.blocks.size(), 1);
		bool aDone = false;
		bool yDone = false;
		for (const ConnectionInfo &connection : graph.connections) {
			QVERIFY2(connection.port != QStringLiteral("*"), "通配不应登记成 * 端口");
			QVERIFY2(connection.port != QStringLiteral("orphan"),
				"父层没有同名信号时 .* 连不上这个端口");
			if (connection.port == QStringLiteral("a")) {
				aDone = connection.parentSignal == QStringLiteral("a")
					&& connection.net == QStringLiteral("a")
					&& connection.childInput && !connection.childOutput;
			}
			if (connection.port == QStringLiteral("y")) {
				yDone = connection.parentSignal == QStringLiteral("y")
					&& connection.childOutput && !connection.childInput;
			}
		}
		QVERIFY2(aDone, qPrintable(QStringLiteral("connections=%1")
			.arg(graph.connections.size())));
		QVERIFY2(yDone, qPrintable(QStringLiteral("connections=%1")
			.arg(graph.connections.size())));
		// 展开出来的连接要算进结构信号，侧栏才不会把它当未使用信号过滤掉。
		QVERIFY2(graph.structuralSignals.contains(QStringLiteral("a")),
			"隐式同名连接应算结构信号");
	}

	// 子模块没进索引时，.* 的端口清单无从得知：说清楚，不要静默少画。
	void starConnectionOnUnresolvedChildDiscloses() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top(input a);\n"
			"  missing u_x(.*);\n"
			"endmodule\n"));
		project::ProjectIndex index;
		buildIndex(root, {QStringLiteral("top.sv")}, &index);
		const project::ProjectIndex::Definition top
			= index.definitions(QStringLiteral("top")).first();

		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), top.file,
			top.line, index);
		QCOMPARE(graph.connections.size(), 0);
		QString joined;
		for (const QString &warning : graph.warnings)
			joined += warning + QLatin1Char('|');
		QVERIFY2(joined.contains(QStringLiteral("通配端口无法展开")), qPrintable(joined));
	}

	// .*base 按「base 的成员名」匹配端口，成员要类型解析才知道：
	// 既不能按父层同名信号乱连，也不能把 base 画成一根假引脚，只如实披露未展开。
	void namedBaseWildcardDisclosesInsteadOfDrawingPins() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top(input a, output y);\n"
			"  wire base;\n"
			"  leaf u_leaf(.*base);\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"));
		project::ProjectIndex index;
		buildIndex(root, {QStringLiteral("top.sv"), QStringLiteral("leaf.sv")}, &index);
		const project::ProjectIndex::Definition top
			= index.definitions(QStringLiteral("top")).first();

		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), top.file,
			top.line, index);
		QCOMPARE(graph.connections.size(), 0);
		QVERIFY2(!graph.structuralSignals.contains(QStringLiteral("base")),
			"基址不是端口，不应成为信号");
		QString joined;
		for (const QString &warning : graph.warnings)
			joined += warning + QLatin1Char('|');
		QVERIFY2(joined.contains(QStringLiteral(".*base")), qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral("暂不展开为引脚")), qPrintable(joined));
	}

	// 切片与拼接不等于声明名：简单引用要收敛到基名并登记为结构信号（否则筛选列表缺项、
	// 隐藏后线还在）；复合表达式记下引用到的信号，全部被隐藏时连接也不画。
	void slicedAndConcatenatedConnectionsUseBaseSignal() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top(input [7:0] din, output [7:0] dout);\n"
			"  wire [7:0] a;\n"
			"  leaf u_leaf(.x (a[3:0]), .y ({a[7], a[6]}), .z (din));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral(
			"module leaf(input [3:0] x, input y, input [7:0] z);\n"
			"endmodule\n"));
		project::ProjectIndex index;
		buildIndex(root, {QStringLiteral("top.sv"), QStringLiteral("leaf.sv")}, &index);
		const project::ProjectIndex::Definition top
			= index.definitions(QStringLiteral("top")).first();
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), top.file,
			top.line, index);
		QCOMPARE(graph.connections.size(), 3);

		bool sliceDone = false;
		bool concatDone = false;
		for (const ConnectionInfo &connection : graph.connections) {
			if (connection.port == QStringLiteral("x")) {
				sliceDone = connection.parentSignal == QStringLiteral("a")
					&& connection.net == QStringLiteral("a")
					&& connection.referencedSignals == QStringList{QStringLiteral("a")};
			}
			if (connection.port == QStringLiteral("y")) {
				concatDone = connection.parentSignal.isEmpty()
					&& connection.referencedSignals == QStringList{QStringLiteral("a")};
			}
		}
		QVERIFY2(sliceDone, "切片连接应收敛到基名 a");
		QVERIFY2(concatDone, "拼接连接应登记引用到的 a");
		QVERIFY2(graph.structuralSignals.contains(QStringLiteral("a")),
			"切片/拼接用到的声明信号也是结构信号，筛选列表要有");
		bool aListed = false;
		for (const SignalInfo &signal : graph.signalList)
			aListed = aListed || signal.name == QStringLiteral("a");
		QVERIFY2(aListed, "筛选列表应包含 a");

		// 只隐藏 a：切片与拼接两条都不画，din 那条仍在。
		QSet<QString> hidden{QStringLiteral("a")};
		QSet<QString> individual;
		const QVector<BundleInfo> bundles = buildBundles(graph, hidden, {},
			&individual, {}, 1);
		QSet<QString> visible = individual;
		for (const BundleInfo &bundle : bundles)
			for (const QString &net : bundle.nets)
				visible.insert(net);
		QVERIFY2(!visible.contains(QStringLiteral("a")), "隐藏 a 后切片/拼接连接不该留线");
		QVERIFY2(visible.contains(QStringLiteral("din")), "din 那条不受影响");

		// 全隐藏：一条线都不剩。
		QSet<QString> all;
		for (const SignalInfo &signal : graph.signalList)
			all.insert(signal.name);
		QSet<QString> remaining;
		const QVector<BundleInfo> none = buildBundles(graph, all, {}, &remaining, {}, 1);
		int leftovers = remaining.size();
		for (const BundleInfo &bundle : none)
			leftovers += bundle.nets.size();
		QCOMPARE(leftovers, 0);
	}

	// BlockInfo.file 记录的是**父模块文件**（实例所在处），不是子模块定义文件。
	// 接线写回时必须自己解析子模块定义文件，否则会把父文件当成子模块定义去解析。
	void blockFileIsParentFileNotChildDefinition() {
		const QString text = QStringLiteral(
			"module top(input logic clk);\n"
			"  m_a u_a (.clk(clk));\n"
			"  m_b u_b (.clk(clk));\n"
			"endmodule\n");
		const project::ProjectIndex index;
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"),
			QStringLiteral("/proj/top.sv"), 0, index, text);
		QVERIFY(!graph.blocks.isEmpty());
		for (const BlockInfo &block : graph.blocks)
			QCOMPARE(block.file, QStringLiteral("/proj/top.sv"));
	}

	// 束要带端口名：画布端口方块靠它反查「这个方块是哪个端口」。
	void bundleCarriesPortNames() {
		ModuleGraph graph;
		graph.moduleName = QStringLiteral("top");
		graph.blocks.resize(2);
		graph.blocks[0].instanceName = QStringLiteral("u_a");
		graph.blocks[1].instanceName = QStringLiteral("u_b");
		ConnectionInfo produce;
		produce.block = 0;
		produce.port = QStringLiteral("dout");
		produce.net = QStringLiteral("n1");
		produce.parentSignal = QStringLiteral("n1");
		produce.childOutput = true;
		graph.connections.append(produce);
		ConnectionInfo consume;
		consume.block = 1;
		consume.port = QStringLiteral("din");
		consume.net = QStringLiteral("n1");
		consume.parentSignal = QStringLiteral("n1");
		consume.childInput = true;
		graph.connections.append(consume);
		const QVector<BundleInfo> bundles = buildBundles(graph, {}, {}, nullptr, {}, 1);
		QCOMPARE(bundles.size(), 1);
		QVERIFY2(bundles.first().fromPorts.contains(QStringLiteral("dout")),
			"源端端口名应随束带出");
		QVERIFY2(bundles.first().toPorts.contains(QStringLiteral("din")),
			"目标端端口名应随束带出");
	}

	// 子模块单元来自项目索引时，隐式判定仍要用同一份文本解析出的文档：
	// `default_nettype none 生效时不能再报隐式线网。
	void diagramImplicitNetsHonourCurrentTextContext() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top(input clk);\n"
			"  leaf u_leaf(.x (zz_n));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral(
			"module leaf(input x);\n"
			"endmodule\n"));
		project::ProjectIndex index;
		buildIndex(root, {QStringLiteral("top.sv"), QStringLiteral("leaf.sv")}, &index);
		const project::ProjectIndex::Definition top
			= index.definitions(QStringLiteral("top")).first();
		const QString shadow = QStringLiteral(
			"`default_nettype none\n"
			"module top(input clk);\n"
			"  leaf u_leaf(.x (zz_n));\n"
			"endmodule\n");
		const ModuleGraph graph = buildModuleGraph(QStringLiteral("top"), top.file,
			top.line, index, shadow);
		QVERIFY2(graph.implicitSignals.isEmpty(),
			"`default_nettype none 下不应把 zz_n 登记为隐式线网");
	}
};

QTEST_MAIN(TestModuleGraph)
#include "tst_module_graph.moc"
