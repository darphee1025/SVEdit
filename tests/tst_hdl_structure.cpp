// HDL 结构解析验收（R10/R11 共用底座）：ANSI/非 ANSI 端口、参数、信号、函数/任务、
// 注释与字符串隔离、未闭合容错、例化代码生成。
#include "hdl/HdlStructure.h"

#include <QFile>
#include <QtTest>

using namespace svedit::hdl;

namespace {

QString fixture(const QString &name) {
	QFile file(QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR) + QLatin1Char('/') + name);
	if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
		return QString();
	return QString::fromUtf8(file.readAll());
}

/// 隐式线网检测的便捷视图：按出现顺序取名字，去重后排序，便于逐项断言。
QStringList implicitNameSet(const HdlUnit &unit, const HdlDocument &document) {
	QStringList names;
	for (const HdlImplicitNet &net : findImplicitNets(unit, document)) {
		if (!names.contains(net.name))
			names << net.name;
	}
	names.sort();
	return names;
}

} // namespace

class TestHdlStructure : public QObject {
	Q_OBJECT

private slots:
	void parsesAnsiModuleFromFixture() {
		const HdlDocument doc = parseHdl(fixture(QStringLiteral("F-A_fifo.sv")));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.at(0);
		QCOMPARE(unit.kind, QStringLiteral("module"));
		QCOMPARE(unit.name, QStringLiteral("fifo"));
		QVERIFY(unit.closed());

		// WIDTH/DEPTH 在头部，PTR_W 是体内 localparam，大纲两者都要显示
		QCOMPARE(unit.params.size(), 3);
		QCOMPARE(unit.params.at(0).name, QStringLiteral("WIDTH"));
		QCOMPARE(unit.params.at(1).name, QStringLiteral("DEPTH"));
		QCOMPARE(unit.params.at(2).name, QStringLiteral("PTR_W"));
		QCOMPARE(unit.params.at(2).kind, QStringLiteral("localparam"));

		QCOMPARE(unit.ports.size(), 5);
		QCOMPARE(unit.ports.at(0).name, QStringLiteral("clk"));
		QCOMPARE(unit.ports.at(0).direction, QStringLiteral("input"));
		QCOMPARE(unit.ports.at(3).name, QStringLiteral("wr_en"));
		QCOMPARE(unit.ports.at(4).name, QStringLiteral("dout"));
		QCOMPARE(unit.ports.at(4).direction, QStringLiteral("output"));
		QCOMPARE(unit.ports.at(4).width, QStringLiteral("[WIDTH-1:0]"));

		// PTR_W 是 localparam（已在 params 里），信号列表从 logic 声明开始
		QVERIFY(!unit.declarations.isEmpty());
		QCOMPARE(unit.declarations.at(0).name, QStringLiteral("ptr"));
		QCOMPARE(unit.declarations.at(0).width, QStringLiteral("[PTR_W-1:0]"));
	}

	void parsesMultiLineLocalParamAfterBlockEnd() {
		// 图片 2 的现场：块结束（endcase/end）之后的多行 localparam。
		// 曾经的恢复逻辑只保留声明首行，续行名字 SE_F0/SE_F1 整段丢失（不高亮）。
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module m(input clk, output logic q);\n"
			"always_comb begin\n"
			"  case (sel)\n"
			"    2'b00: q = 1'b0;\n"
			"    default: q = 1'b1;\n"
			"  endcase\n"
			"end\n"
			"localparam SE_IDLE = 2'd0,\n"
			"           SE_F0   = 2'd2,\n"
			"           SE_F1   = 2'd1;\n"
			"endmodule\n"));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.at(0);
		QStringList names;
		for (const HdlNamed &param : unit.params)
			names << param.name;
		QVERIFY(names.contains(QStringLiteral("SE_IDLE")));
		QVERIFY(names.contains(QStringLiteral("SE_F0")));
		QVERIFY(names.contains(QStringLiteral("SE_F1")));
	}

	void parsesNonAnsiPorts() {
		const HdlDocument doc = parseHdl(fixture(QStringLiteral("legacy.v")));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.at(0);
		QCOMPARE(unit.name, QStringLiteral("legacy"));
		// 非 ANSI：端口表只有名字，方向来自体内声明
		QCOMPARE(unit.ports.size(), 4);
		QStringList names;
		QStringList dirs;
		for (const HdlPort &port : unit.ports) {
			names << port.name;
			dirs << port.direction;
		}
		QCOMPARE(names, QStringList({QStringLiteral("clk"), QStringLiteral("rst_n"),
			QStringLiteral("a"), QStringLiteral("y")}));
		QCOMPARE(dirs, QStringList({QStringLiteral("input"), QStringLiteral("input"),
			QStringLiteral("input"), QStringLiteral("output")}));
	}

	void ansiPortListInheritsDirectionTypeAndWidth() {
		const QString text = QStringLiteral(
			"module multi (\n"
			"  input logic clk,\n"
			"  output reg [79:0] d0, d1,\n"
			"  d2,\n"
			"  input [3:0] a, b\n"
			");\n"
			"endmodule\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.at(0);
		QCOMPARE(unit.ports.size(), 6);
		auto port = [&](const QString &name) -> HdlPort {
			for (const HdlPort &candidate : unit.ports) {
				if (candidate.name == name)
					return candidate;
			}
			return HdlPort{};
		};
		QCOMPARE(port(QStringLiteral("clk")).direction, QStringLiteral("input"));
		QCOMPARE(port(QStringLiteral("d0")).direction, QStringLiteral("output"));
		QCOMPARE(port(QStringLiteral("d1")).direction, QStringLiteral("output"));
		QCOMPARE(port(QStringLiteral("d2")).direction, QStringLiteral("output"));
		QCOMPARE(port(QStringLiteral("d1")).type, QStringLiteral("reg"));
		QCOMPARE(port(QStringLiteral("d2")).width, QStringLiteral("[79:0]"));
		QCOMPARE(port(QStringLiteral("a")).direction, QStringLiteral("input"));
		QCOMPARE(port(QStringLiteral("b")).direction, QStringLiteral("input"));
		QCOMPARE(port(QStringLiteral("b")).width, QStringLiteral("[3:0]"));
	}

	void ansiContinuationCanOverrideWidth() {
		const QString text = QStringLiteral(
			"module widths (\n"
			"  output logic [7:0] a,\n"
			"  [3:0] b, c\n"
			");\n"
			"endmodule\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.at(0);
		QCOMPARE(unit.ports.size(), 3);
		QCOMPARE(unit.ports.at(0).width, QStringLiteral("[7:0]"));
		QCOMPARE(unit.ports.at(1).width, QStringLiteral("[3:0]"));
		QCOMPARE(unit.ports.at(2).width, QStringLiteral("[3:0]"));
		for (const HdlPort &port : unit.ports)
			QCOMPARE(port.direction, QStringLiteral("output"));
	}

	void ignoresCommentsAndStrings() {
		const QString text = QStringLiteral(
			"// module commented_out(a);\n"
			"/* module also_gone(b);\n"
			"   endmodule */\n"
			"module real( input logic a );\n"
			"  string s = \"module fake(x); endmodule\";\n"
			"endmodule\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 1);
		QCOMPARE(doc.units.at(0).name, QStringLiteral("real"));
		QCOMPARE(doc.units.at(0).ports.size(), 1);
		QVERIFY(doc.units.at(0).closed());
	}

	void unclosedModuleIsReportedNotFaked() {
		const QString text = QStringLiteral("module broken(\n  input logic a\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 1);
		QCOMPARE(doc.units.at(0).closed(), false);
		QVERIFY2(!doc.notes.isEmpty(), "未闭合必须在大纲里有说明");
		QVERIFY(doc.notes.join(QLatin1Char('|')).contains(QStringLiteral("未找到")));
		QCOMPARE(doc.diagnostics.size(), doc.notes.size());
		bool sawUnclosed = false;
		bool sawHeader = false;
		for (const HdlDiagnostic &diagnostic : doc.diagnostics) {
			QCOMPARE(diagnostic.line, 0);
			if (diagnostic.code == QLatin1String("hdl.unclosed-unit")) {
				sawUnclosed = true;
				QCOMPARE(diagnostic.offset, 0);
				QCOMPARE(diagnostic.column, 0);
				QVERIFY(doc.notes.contains(diagnostic.message));
			}
			if (diagnostic.code == QLatin1String("hdl.header-missing-semicolon"))
				sawHeader = true;
		}
		QVERIFY(sawUnclosed);
		QVERIFY(sawHeader);
	}

	void structureDiagnosticsUseUtf8ColumnsAndCrLfLines() {
		const HdlDocument doc = parseHdl(QString::fromUtf8(
			"// 中文注释\r\n  module 名字;\r\n"));
		QCOMPARE(doc.diagnostics.size(), 1);
		const HdlDiagnostic &diagnostic = doc.diagnostics.first();
		QCOMPARE(diagnostic.code, QStringLiteral("hdl.unclosed-unit"));
		QCOMPARE(diagnostic.line, 1);
		QCOMPARE(diagnostic.column, 2);
		QVERIFY(diagnostic.message.contains(QStringLiteral("名字")));
		QVERIFY(doc.notes.contains(diagnostic.message));
	}

	void virtualInterfaceFieldIsNotAnInterfaceUnit() {
		const QString text = QStringLiteral(
			"class my_env extends uvm_env;\n"
			"    protected virtual interface tb_top_if vif;\n"
			"    function new(string name, uvm_component parent);\n"
			"        super.new(name, parent);\n"
			"    endfunction\n"
			"endclass : my_env\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 1);
		QCOMPARE(doc.units.at(0).kind, QStringLiteral("class"));
		QCOMPARE(doc.units.at(0).name, QStringLiteral("my_env"));
		QVERIFY(doc.units.at(0).closed());
		QVERIFY2(doc.notes.isEmpty(), qPrintable(doc.notes.join(QLatin1Char('|'))));
	}

	void recordsFunctionsTasksAndPackages() {
		const QString text = QStringLiteral(
			"package pkg;\n"
			"  function automatic int add(int a, int b);\n"
			"    return a + b;\n"
			"  endfunction\n"
			"  task run_phase(uvm_phase phase);\n"
			"  endtask\n"
			"endpackage\n"
			"class my_driver extends uvm_driver;\n"
			"endclass\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 2);
		QCOMPARE(doc.units.at(0).kind, QStringLiteral("package"));
		QCOMPARE(doc.units.at(0).routines.size(), 2);
		QCOMPARE(doc.units.at(0).routines.at(0).name, QStringLiteral("add"));
		QCOMPARE(doc.units.at(0).routines.at(0).signature,
			QStringLiteral("function automatic int add(int a, int b)"));
		QCOMPARE(doc.units.at(0).routines.at(0).returnType, QStringLiteral("int"));
		QCOMPARE(doc.units.at(0).routines.at(1).name, QStringLiteral("run_phase"));
		QVERIFY(doc.units.at(0).routines.at(1).returnType.isEmpty());
		QCOMPARE(doc.units.at(1).kind, QStringLiteral("class"));
		QCOMPARE(doc.units.at(1).name, QStringLiteral("my_driver"));
	}

	void recordsExternAndOutOfClassRoutines() {
		const QString text = QStringLiteral(
			"class my_driver extends uvm_driver;\n"
			"  extern function void build_phase(uvm_phase phase);\n"
			"  extern task run_phase(uvm_phase phase);\n"
			"  pure virtual function void check();\n"
			"  virtual function void configure();\n"
			"  function void local_fn();\n"
			"  endfunction\n"
			"endclass\n"
			"function void my_driver::build_phase(uvm_phase phase);\n"
			"endfunction\n"
			"task my_driver::run_phase(uvm_phase phase);\n"
			"endtask\n"
			"function automatic int standalone(int a);\n"
			"  return a;\n"
			"endfunction\n"
			"`define DECL_FN function void macro_fn();\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 1);
		QStringList classRoutines;
		for (const HdlRoutine &routine : doc.units.first().routines)
			classRoutines << routine.kind + QLatin1Char(' ') + routine.name;
		QCOMPARE(classRoutines,
			(QStringList{QStringLiteral("function build_phase"),
				QStringLiteral("task run_phase"), QStringLiteral("function check"),
				QStringLiteral("function configure"), QStringLiteral("function local_fn")}));
		QCOMPARE(doc.units.first().declarations.size(), 0);
		QCOMPARE(doc.externalRoutines.size(), 3);
		QCOMPARE(doc.externalRoutines.at(0).kind, QStringLiteral("function"));
		QCOMPARE(doc.externalRoutines.at(0).scope, QStringLiteral("my_driver"));
		QCOMPARE(doc.externalRoutines.at(0).name, QStringLiteral("build_phase"));
		QCOMPARE(doc.externalRoutines.at(0).line, 8);
		QCOMPARE(doc.externalRoutines.at(1).kind, QStringLiteral("task"));
		QCOMPARE(doc.externalRoutines.at(1).scope, QStringLiteral("my_driver"));
		QCOMPARE(doc.externalRoutines.at(1).name, QStringLiteral("run_phase"));
		QCOMPARE(doc.externalRoutines.at(1).line, 10);
		QCOMPARE(doc.externalRoutines.at(2).name, QStringLiteral("standalone"));
		QVERIFY(doc.externalRoutines.at(2).scope.isEmpty());
		QCOMPARE(doc.externalRoutines.at(2).line, 12);
		QCOMPARE(doc.externalRoutines.at(2).signature,
			QStringLiteral("function automatic int standalone(int a)"));
		QCOMPARE(doc.externalRoutines.at(2).returnType, QStringLiteral("int"));
		QCOMPARE(doc.externalRoutines.at(0).signature,
			QStringLiteral("function void my_driver::build_phase(uvm_phase phase)"));
		QVERIFY(doc.externalRoutines.at(0).returnType.isEmpty());
		QCOMPARE(doc.externalRoutines.at(1).signature,
			QStringLiteral("task my_driver::run_phase(uvm_phase phase)"));
		QVERIFY(doc.externalRoutines.at(1).returnType.isEmpty());
		for (const HdlRoutine &routine : doc.externalRoutines)
			QVERIFY(routine.name != QStringLiteral("macro_fn"));
	}

	void recordsRoutineReturnTypesAndMultiLineHeaders() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"class worker;\n"
			"  function new(string name);\n"
			"  endfunction\n"
			"endclass\n"
			"module top;\n"
			"  function automatic logic [7:0] pick(input int idx,\n"
			"                                      input logic [7:0] data);\n"
			"  endfunction\n"
			"  task automatic wait_cycles(input int n);\n"
			"  endtask\n"
			"endmodule\n"));
		QCOMPARE(doc.units.size(), 2);
		const HdlRoutine &ctor = doc.units.at(0).routines.first();
		QCOMPARE(ctor.name, QStringLiteral("new"));
		QCOMPARE(ctor.signature, QStringLiteral("function new(string name)"));
		QVERIFY(ctor.returnType.isEmpty());
		QCOMPARE(doc.units.at(1).routines.size(), 2);
		const HdlRoutine &pick = doc.units.at(1).routines.at(0);
		QCOMPARE(pick.signature,
			QStringLiteral("function automatic logic [7:0] pick(input int idx, "
				"input logic [7:0] data)"));
		QCOMPARE(pick.returnType, QStringLiteral("logic [7:0]"));
		const HdlRoutine &wait = doc.units.at(1).routines.at(1);
		QCOMPARE(wait.kind, QStringLiteral("task"));
		QVERIFY(wait.returnType.isEmpty());
	}

	void generateInstanceUsesNamedConnections() {
		const HdlDocument doc = parseHdl(fixture(QStringLiteral("F-A_fifo.sv")));
		QCOMPARE(doc.units.size(), 1);
		const QString text = generateInstance(doc.units.at(0), QStringLiteral("u_fifo"));
		QVERIFY2(text.contains(QStringLiteral("fifo #(")), qPrintable(text));
		QVERIFY(text.contains(QStringLiteral("    .WIDTH (WIDTH),")));
		QVERIFY(text.contains(QStringLiteral("    .DEPTH (DEPTH)")));
		// localparam 不能被例化覆盖，不得出现在 #(...) 里
		QVERIFY2(!text.contains(QStringLiteral("PTR_W")), qPrintable(text));
		QVERIFY(text.contains(QStringLiteral(") u_fifo (")));
		QVERIFY(text.contains(QStringLiteral("    .clk (clk),")));
		QVERIFY(text.contains(QStringLiteral("    .dout (dout)")));
		QVERIFY(!text.contains(QStringLiteral("dout),"))); // 最后一项不带尾逗号
	}

	void extractsModuleInstancesWithoutFalsePositives() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  logic a;\n"
			"  sub u0 (.a(a));\n"
			"  sub #(.W(8)) u1 (.a(a)), u2 (.a(a));\n"
			"  sub u_arr[3:0] (.a(a));\n"
			"  sub_t declaration_only;\n"
			"  generate\n"
			"    if (W > 8) begin : g\n"
			"      wide u3 (.a(a));\n"
			"    end\n"
			"  endgenerate\n"
			"  assign a = a;\n"
			"  function void f();\n"
			"    sub fake (.a(a));\n"
			"  endfunction\n"
			"endmodule\n");
		const HdlDocument doc = parseHdl(text);
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.at(0);
		QCOMPARE(unit.instances.size(), 5);

		QStringList names;
		QStringList modules;
		for (const HdlInstance &instance : unit.instances) {
			names << instance.instanceName;
			modules << instance.moduleName;
		}
		QCOMPARE(names, QStringList({QStringLiteral("u0"), QStringLiteral("u1"),
			QStringLiteral("u2"), QStringLiteral("u_arr"), QStringLiteral("u3")}));
		QCOMPARE(modules, QStringList({QStringLiteral("sub"), QStringLiteral("sub"),
			QStringLiteral("sub"), QStringLiteral("sub"), QStringLiteral("wide")}));
		QVERIFY(unit.instances.at(3).arrayed);
		QVERIFY(!unit.instances.at(3).inGenerate);
		QVERIFY(unit.instances.at(4).inGenerate);
		QCOMPARE(unit.instances.at(1).line, 3);
	}

	void interfaceTasksAreNotParsedAsInstances() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"interface bus_if(input logic clk);\n"
			"  task automatic drive(input logic v);\n"
			"    data <= v;\n"
			"  endtask\n"
			"  initial begin\n"
			"    drive(1'b1);\n"
			"  end\n"
			"  sub_if u_sub();\n"
			"endinterface\n"));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.first();
		QCOMPARE(unit.kind, QStringLiteral("interface"));
		QCOMPARE(unit.routines.size(), 1);
		QCOMPARE(unit.routines.first().name, QStringLiteral("drive"));
		QCOMPARE(unit.instances.size(), 1);
		QCOMPARE(unit.instances.first().moduleName, QStringLiteral("sub_if"));
		QCOMPARE(unit.instances.first().instanceName, QStringLiteral("u_sub"));
		for (const HdlInstance &instance : unit.instances)
			QVERIFY(instance.moduleName != QStringLiteral("drive"));
	}

	void starConnectionIsModelledAsWildcard() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top (input clk);\n"
			"  child u_a (.*, .a(x), .b(y));\n"
			"  child u_b ( . * , .a(x) );\n"
			"endmodule\n"));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.first();
		QCOMPARE(unit.instances.size(), 2);

		for (int index = 0; index < unit.instances.size(); ++index) {
			const HdlInstance &instance = unit.instances.at(index);
			QStringList ports;
			int stars = 0;
			for (const HdlConnection &connection : instance.connections) {
				if (connection.wildcard) {
					++stars;
					// .* 不是名为 * 的端口，也没有表达式：位置留给用端子的地方展开。
					QVERIFY2(connection.port.isEmpty(), "通配连接不应登记端口名");
					QVERIFY2(connection.expression.isEmpty(), "通配连接不应登记表达式");
					QCOMPARE(connection.position, -1);
					QCOMPARE(connection.line, index + 1);
					continue;
				}
				ports << connection.port;
			}
			QCOMPARE(stars, 1);
			if (index == 0)
				QCOMPARE(ports, QStringList({QStringLiteral("a"), QStringLiteral("b")}));
			else
				QCOMPARE(ports, QStringList({QStringLiteral("a")}));
		}
	}

	// .*base 是「按 base 的成员名匹配端口」的一条通配连接，不是多出来的位置连接：
	// 基址吃进 wildcardBase，剩下的连接与位置编号都不能被它带偏。
	void namedBaseStarStaysASingleWildcard() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top (input clk);\n"
			"  child u_a (.*base);\n"
			"  child u_b (.a (x), .*rest, .b (y));\n"
			"  child u_c (p, .*tail, q);\n"
			"  child u_d (.*base.member);\n"
			"endmodule\n"));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.first();
		QCOMPARE(unit.instances.size(), 4);

		const HdlInstance &u_a = unit.instances.at(0);
		QCOMPARE(u_a.connections.size(), 1);
		QCOMPARE(u_a.connections.first().wildcard, true);
		QCOMPARE(u_a.connections.first().wildcardBase, QStringLiteral("base"));
		QVERIFY2(u_a.connections.first().port.isEmpty(), "基址不应登记成端口名");
		QVERIFY2(u_a.connections.first().expression.isEmpty(), "基址不应登记成表达式");
		QCOMPARE(u_a.connections.first().position, -1);

		const HdlInstance &u_b = unit.instances.at(1);
		QCOMPARE(u_b.connections.size(), 3);
		QCOMPARE(u_b.connections.at(0).port, QStringLiteral("a"));
		QCOMPARE(u_b.connections.at(1).wildcardBase, QStringLiteral("rest"));
		QCOMPARE(u_b.connections.at(2).port, QStringLiteral("b"));

		// 位置连接编号不能被通配基址吃掉一格（p=0、q=1）。
		const HdlInstance &u_c = unit.instances.at(2);
		QCOMPARE(u_c.connections.size(), 3);
		QCOMPARE(u_c.connections.at(0).position, 0);
		QCOMPARE(u_c.connections.at(1).wildcard, true);
		QCOMPARE(u_c.connections.at(1).wildcardBase, QStringLiteral("tail"));
		QCOMPARE(u_c.connections.at(2).position, 1);

		const HdlInstance &u_d = unit.instances.at(3);
		QCOMPARE(u_d.connections.size(), 1);
		QCOMPARE(u_d.connections.first().wildcardBase, QStringLiteral("base.member"));
	}

	void typedefClassForwardDeclarationIsIgnored() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"typedef class fwd;\nclass real_c;\nendclass\n"));
		QCOMPARE(doc.units.size(), 1);
		QCOMPARE(doc.units.first().name, QStringLiteral("real_c"));
		QVERIFY(doc.notes.isEmpty());
	}

	void collectsEnumMembersFromTypedefEnum() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"package tb_base;\n"
			"  typedef enum {L_NORMAL, L_FRMBG, L_BERST} ck_lineMode_e;\n"
			"  typedef enum logic [5:0] {RISC_D='d0, RISC_I='d1, AES='d2} risc_e;\n"
			"  typedef struct { logic a; } pkt_t;\n"  // 非 enum，不应贡献成员
			"endpackage\n"));
		QCOMPARE(doc.units.size(), 1);
		const QStringList &members = doc.units.first().enumMembers;
		QVERIFY2(members.contains(QStringLiteral("L_FRMBG")), "应收集 L_FRMBG");
		QVERIFY(members.contains(QStringLiteral("L_NORMAL")));
		QVERIFY(members.contains(QStringLiteral("L_BERST")));
		QVERIFY(members.contains(QStringLiteral("RISC_D")));
		QVERIFY(members.contains(QStringLiteral("AES")));
		QVERIFY2(!members.contains(QStringLiteral("a")), "struct 成员不当作枚举");
		QVERIFY2(!members.contains(QStringLiteral("pkt_t")), "枚举类型名本身不是成员");
	}

	void emptyPortListStillGeneratesInstance() {
		HdlUnit unit;
		unit.kind = QStringLiteral("module");
		unit.name = QStringLiteral("tick_gen");
		const QString text = generateInstance(unit, QStringLiteral("u_tick"));
		QVERIFY2(text.contains(QStringLiteral("tick_gen u_tick (")), qPrintable(text));
	}

	// ---- 隐式线网：只作为实例端口连接表达式出现、父层从未声明的标识符 ----

	void flagsUndeclaredConnectionExpressions() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    DUT_TOP_BLK2CDEF_EXT2P u_blk (\n"
			"        .CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX),\n"
			"        .P0 (P0)\n"
			"    );\n"
			"    MOD_CDEF u_cdef (\n"
			"        .CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX)\n"
			"    );\n"
			"endmodule\n"));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.first();
		const QVector<HdlImplicitNet> nets = findImplicitNets(unit, doc);
		// 同名线网在两处出现都算一条（编辑器要逐处画标记），P0 同理
		QCOMPARE(nets.size(), 3);
		QCOMPARE(implicitNameSet(unit, doc),
			QStringList({QStringLiteral("CDEF_E2P_MBYIDX"), QStringLiteral("P0")}));
		const HdlImplicitNet &first = nets.first();
		QCOMPARE(first.name, QStringLiteral("CDEF_E2P_MBYIDX"));
		QCOMPARE(first.line, 2);          // 0 基：u_blk 的连接行
		QCOMPARE(first.port, QStringLiteral("CDEF_E2P_MBYIDX"));
		QCOMPARE(first.instance, QStringLiteral("u_blk"));
		QCOMPARE(first.length, 15);
		// 表达式紧跟在 "( " 之后：列 = 连接起始列 + 前缀字节数
		QCOMPARE(first.column, 26);
	}

	void declaredSignalsAndPortsSuppressImplicitNets() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top (input logic clk, output logic [3:0] P0);\n"
			"    wire [15:0] CDEF_E2P_MBYIDX;\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX), .P0 (P0), .C (clk));\n"
			"endmodule\n"));
		QCOMPARE(findImplicitNets(doc.units.first(), doc).size(), 0);
	}

	void skipsLiteralsHierarchyMembersScopeQualifiersAndMacros() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"`define MBYIDX_W 4\n"
			"module top (input logic clk);\n"
			"    wire [3:0] bus;\n"
			"    sub u_sub ();\n"
			"    sub u_a (\n"
			"        .a (1'b0),\n"
			"        .b (8'hFF),\n"
			"        .c (3'd5),\n"
			"        .d (u_sub.q),\n"
			"        .e (pkg::WIDTH),\n"
			"        .f (`MBYIDX_W),\n"
			"        .g (bus[1:0]),\n"
			"        .h (~bus),\n"
			"        .i ({bus, 1'b1}),\n"
			"        .j (clk),\n"
			"        .k ($signed(bus)),\n"
			"        .l (bus + 1)\n"
			"    );\n"
			"endmodule\n"));
		QCOMPARE(findImplicitNets(doc.units.first(), doc).size(), 0);
	}

	void positionalConnectionsAreAlsoChecked() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    wire ok;\n"
			"    sub u (ok, nope);\n"
			"endmodule\n"));
		const QVector<HdlImplicitNet> nets = findImplicitNets(doc.units.first(), doc);
		QCOMPARE(nets.size(), 1);
		QCOMPARE(nets.first().name, QStringLiteral("nope"));
		QVERIFY2(nets.first().port.isEmpty(), qPrintable(nets.first().port));
	}

	void wildcardConnectionsAreNotGuessed() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    wire x, y;\n"
			"    sub u (.*);\n"
			"    sub v (.*base);\n"
			"    sub w (.a (x), .*rest, .b (y));\n"
			"endmodule\n"));
		QCOMPARE(findImplicitNets(doc.units.first(), doc).size(), 0);
	}

	void namedBaseAfterWildcardIsNotANet() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    sub w (.a (declared_a), .*rest, .b (declared_b));\n"
			"endmodule\n"));
		QCOMPARE(implicitNameSet(doc.units.first(), doc),
			QStringList({QStringLiteral("declared_a"), QStringLiteral("declared_b")}));
	}

	// 块结束词（end/endcase）与预处理指令不带分号，会把后面的声明挤进同一条“语句”；
	// 声明收集要能从语句尾部认出声明，否则 CFG_WIDTH_Q_* 这类写法会被误报成隐式线网。
	void declarationsAfterBlockKeywordsAreCollected() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top (input clk);\n"
			"    reg a;\n"
			"    always @(*) begin\n"
			"        case (clk) 1'b0: a = 1'b0; endcase\n"
			"    end\n"
			"    reg [14:0] W0, W1, W2;\n"
			"    `ifndef FOO\n"
			"    wire [3:0] guarded;\n"
			"    `endif\n"
			"    sub u (.a (W0[3:0]), .b (W1), .c (guarded));\n"
			"endmodule\n"));
		QCOMPARE(doc.units.size(), 1);
		const HdlUnit &unit = doc.units.first();
		QSet<QString> declared;
		for (const HdlNamed &declaration : unit.declarations)
			declared.insert(declaration.name);
		QVERIFY2(declared.contains(QStringLiteral("W0")), "end 之后的 reg 声明要收进来");
		QVERIFY2(declared.contains(QStringLiteral("W1")), "多名字声明要逐个收");
		QVERIFY2(declared.contains(QStringLiteral("guarded")), "`ifndef 之后的声明要收进来");
		QCOMPARE(findImplicitNets(unit, doc).size(), 0);
	}

	// fork 的 join/join_any/join_none 不带分号，后面紧跟的 task/function 不能被
	// 挤进「join_none end task foo();」这条语句里漏收（否则任务名不高亮，大纲也缺）。
	void routinesAfterForkJoinBlocksAreCollected() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    initial begin\n"
			"        fork\n"
			"            a();\n"
			"        join_none\n"
			"    end\n"
			"    task first_task();\n"
			"    endtask\n"
			"    initial begin\n"
			"        fork\n"
			"            b();\n"
			"        join\n"
			"    end\n"
			"    task second_task();\n"
			"    endtask\n"
			"    initial fork c(); join_any\n"
			"    task third_task();\n"
			"    endtask\n"
			"endmodule\n"));
		QCOMPARE(doc.units.size(), 1);
		QStringList names;
		for (const HdlRoutine &routine : doc.units.first().routines)
			names << routine.name;
		QVERIFY2(names.contains(QStringLiteral("first_task")), "join_none 之后的 task 要收进来");
		QVERIFY2(names.contains(QStringLiteral("second_task")), "join 之后的 task 要收进来");
		QVERIFY2(names.contains(QStringLiteral("third_task")), "join_any 之后的 task 要收进来");
	}

	// 端口表里夹着的预处理指令行要被整行跳过：裸文本解析时指令后的宏名
	// 不能被当成位置连接表达式（soc_av1_disable 这类误报的来源）。
	void directivesInsidePortListAreSkipped() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    sub u (\n"
			"        .a (a),\n"
			"        `ifndef SIM\n"
			"        .b (b),\n"
			"        `else\n"
			"        .b (1'b0),\n"
			"        `endif\n"
			"        .c (c)\n"
			"    );\n"
			"endmodule\n"));
		QCOMPARE(implicitNameSet(doc.units.first(), doc),
			QStringList({QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c")}));
	}

	// 过程块里的局部声明是块作用域，不能当模块级声明去抑制同名隐式线网。
	void blockLocalDeclarationsDoNotSuppressNets() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    always @(*) begin\n"
			"        logic tmp;\n"
			"        tmp = 1'b0;\n"
			"    end\n"
			"    sub u (.a (tmp));\n"
			"endmodule\n"));
		QCOMPARE(implicitNameSet(doc.units.first(), doc), QStringList({QStringLiteral("tmp")}));
	}

	// 声明行号要落在声明本身那一行，而不是语句起点（上一行的 end / 指令行）。
	void declarationLineIsTheDeclarationItself() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    always @(*) begin\n"
			"        case (1'b0) 1'b0: ; endcase\n"
			"    end\n"
			"    reg [3:0] after_end;\n"
			"endmodule\n"));
		const HdlUnit &unit = doc.units.first();
		int line = -1;
		for (const HdlNamed &declaration : unit.declarations) {
			if (declaration.name == QStringLiteral("after_end"))
				line = declaration.line;
		}
		QCOMPARE(line, 4);
	}

	void genvarAndLoopVariablesAreNotNets() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module top;\n"
			"    generate\n"
			"        for (genvar i = 0; i < 4; i = i + 1) begin : g\n"
			"            sub u (.x (sig[i]), .y (i));\n"
			"        end\n"
			"    endgenerate\n"
			"endmodule\n"));
		QCOMPARE(implicitNameSet(doc.units.first(), doc),
			QStringList({QStringLiteral("sig")}));
	}

	void defaultNetTypeNoneMeansNoImplicitNets() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"`default_nettype none\n"
			"module top;\n"
			"    sub u (.x (undeclared_sig));\n"
			"endmodule\n"));
		QVERIFY(doc.defaultNetTypeNone);
		QCOMPARE(findImplicitNets(doc.units.first(), doc).size(), 0);
	}

	void macroNamesWithBacktickAreNeverNets() {
		// 真实工程反馈：位宽宏 `` `ORG_PRJ_PICUW_W-1:0 `` 定义在别的文件里，
		// 被当成本层未声明信号 → 隐式分组误报。反引号后面是宏名，不是线网引用。
		const HdlDocument doc = parseHdl(QStringLiteral(
			"module DUT_TOP (\n"
			"    input  [`ORG_PRJ_BLK_EXT2P_INFO_W-1:0] DUT_BLK2CDEF_EXT2P_INFO,\n"
			"    input  [`ORG_PRJ_PICUW_W-1:0] picuw\n"
			");\n"
			"    MOD_CDEF u_cdef (\n"
			"        .info (DUT_BLK2CDEF_EXT2P_INFO),\n"
			"        .w    (`ORG_PRJ_PICUW_W-1),\n"
			"        .en   (ORG_MOD_CDEF_MBINFO_W)\n"
			"    );\n"
			"endmodule\n"));
		// DUT_BLK2CDEF_EXT2P_INFO 是端口（已声明）；`ORG_* 是宏引用；
		// 只有不带反引号的 ORG_MOD_CDEF_MBINFO_W 才是真正的未声明信号。
		QCOMPARE(implicitNameSet(doc.units.first(), doc),
			QStringList({QStringLiteral("ORG_MOD_CDEF_MBINFO_W")}));
	}

	void packageAndClassUnitsAreNotScanned() {
		const HdlDocument doc = parseHdl(QStringLiteral(
			"package p;\n"
			"    parameter logic [3:0] W = 4;\n"
			"endpackage\n"
			"class c;\n"
			"    sub u (.x (undeclared_sig));\n"
			"endclass\n"));
		for (const HdlUnit &unit : doc.units)
			QCOMPARE(findImplicitNets(unit, doc).size(), 0);
	}
};

QTEST_MAIN(TestHdlStructure)
#include "tst_hdl_structure.moc"
