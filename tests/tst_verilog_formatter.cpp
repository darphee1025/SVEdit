// Verilog/SV 缩进格式化验收：模块/实例端口、begin/end、case、generate、宏与块注释。
#include "format/VerilogFormatter.h"

#include <QFile>
#include <QString>
#include <QtTest>

using namespace svedit::format;

namespace {

QString readText(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return QString();
	return QString::fromUtf8(file.readAll());
}

} // namespace

class TestVerilogFormatter : public QObject {
	Q_OBJECT

private slots:
	void formatsBeginElseAndModulePorts() {
		const QString input = QStringLiteral(
			"module m(\n"
			"input a,\n"
			"output b\n"
			");\n"
			"always @(*) begin\n"
			"if(a) begin\n"
			"b = 1'b1;\n"
			"end else begin\n"
			"b = 1'b0;\n"
			"end\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m(\n"
			"         input  a,\n"
			"         output b\n"
			"        );\n"
			"    always @(*) begin\n"
			"        if(a) begin\n"
			"            b = 1'b1;\n"
			"        end else begin\n"
			"            b = 1'b0;\n"
			"        end\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		QVERIFY(result.changedLines > 0);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void formatsCaseForAndGenerate() {
		const QString input = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"case(sel)\n"
			"2'b00: y = 0;\n"
			"default: begin\n"
			"y = 1;\n"
			"end\n"
			"endcase\n"
			"end\n"
			"generate\n"
			"for(g=0;g<2;g++) begin: gen\n"
			"child #(\n"
			".P(1)\n"
			") u(\n"
			".a(a)\n"
			");\n"
			"end\n"
			"endgenerate\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    always_comb begin\n"
			"        case(sel)\n"
			"            2'b00: y = 0;\n"
			"            default: begin\n"
			"                y = 1;\n"
			"            end\n"
			"        endcase\n"
			"    end\n"
			"    generate\n"
			"        for(g=0;g<2;g++) begin: gen\n"
			"            child #(\n"
			"                    .P(1)\n"
			"            ) u(\n"
			"                    .a(a)\n"
			"                    );\n"
			"        end\n"
			"    endgenerate\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
	}

	void keepsDirectivesAndBlockCommentArt() {
		const QString input = QStringLiteral(
			"module m;\n"
			"`ifdef X\n"
			"// comment\n"
			"/* block\n"
			"   art\n"
			"*/\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    `ifdef X\n"
			"    // comment\n"
			"    /* block\n"
			"   art\n"
			"*/\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
	}

	void virtualInterfaceDeclarationDoesNotOpenBlock() {
		const QString input = QStringLiteral(
			"class c;\n"
			"virtual interface foo vif;\n"
			"function void f();\n"
			"endfunction\n"
			"endclass\n");
		const QString expected = QStringLiteral(
			"class c;\n"
			"    virtual interface foo vif;\n"
			"    function void f();\n"
			"    endfunction\n"
			"endclass\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
	}

	void preservesCrlf() {
		const QString input = QStringLiteral("module m;\r\nendmodule\r\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, input);
		QCOMPARE(result.changedLines, 0);
	}

	void supportsTabs() {
		const QString input = QStringLiteral(
			"module m;\n"
			"always @(*) begin\n"
			"x = 1;\n"
			"end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, true);
		QVERIFY2(result.text.contains(QStringLiteral("\talways")), qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("\t\tx = 1;")), qPrintable(result.text));
	}

	void formatsUvmFieldRegistrationBlocks() {
		const QString input = QStringLiteral(
			"class c extends uvm_object;\n"
			"`uvm_object_utils_begin(c)\n"
			"if (E) begin\n"
			"`uvm_field_int(a, UVM_DEFAULT)\n"
			"`uvm_field_string(b, UVM_DEFAULT)\n"
			"end\n"
			"`uvm_field_int(d, UVM_DEFAULT)\n"
			"`uvm_object_utils_end\n"
			"endclass\n"
			"class d extends uvm_component;\n"
			"`uvm_component_param_utils_begin(d)\n"
			"`uvm_field_string(s, UVM_DEFAULT)\n"
			"`uvm_component_param_utils_end\n"
			"endclass\n");
		const QString expected = QStringLiteral(
			"class c extends uvm_object;\n"
			"    `uvm_object_utils_begin(c)\n"
			"        if (E) begin\n"
			"            `uvm_field_int(a, UVM_DEFAULT)\n"
			"            `uvm_field_string(b, UVM_DEFAULT)\n"
			"        end\n"
			"        `uvm_field_int(d, UVM_DEFAULT)\n"
			"    `uvm_object_utils_end\n"
			"endclass\n"
			"class d extends uvm_component;\n"
			"    `uvm_component_param_utils_begin(d)\n"
			"        `uvm_field_string(s, UVM_DEFAULT)\n"
			"    `uvm_component_param_utils_end\n"
			"endclass\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		QVERIFY(result.changedLines >= 10);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void formatsRichExampleIdempotently() {
		const QString path = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR)
			+ QStringLiteral("/formatting/format_demo.sv");
		const QString input = readText(path);
		QVERIFY2(!input.isEmpty(), qPrintable(path));
		const FormatResult result = formatVerilog(input, 4, false);
		QVERIFY2(result.text.contains(QStringLiteral("\n    always_ff")), qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("\n    always_ff")),
			qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("\n            always_ff")),
			qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("\n                if (i == 0) begin")),
			qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("\n    endgenerate")), qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("\n`ifdef USE_ASSERTIONS")),
			qPrintable(result.text));
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}

	void uvmFieldMacrosAsSingleStatementBody() {
		// `if (...) 下一行 `uvm_field_* 是单语句体：要缩进且随后回退，不能把后一个宏顶到 if 层级。
		const QString input = QStringLiteral(
			"class c extends uvm_object;\n"
			"`uvm_object_utils_begin(c)\n"
			"if (E)\n"
			"`uvm_field_int(a, UVM_DEFAULT)\n"
			"if (F)\n"
			"`uvm_field_string(b, UVM_DEFAULT)\n"
			"`uvm_field_int(d, UVM_DEFAULT)\n"
			"`uvm_object_utils_end\n"
			"endclass\n");
		const QString expected = QStringLiteral(
			"class c extends uvm_object;\n"
			"    `uvm_object_utils_begin(c)\n"
			"        if (E)\n"
			"            `uvm_field_int(a, UVM_DEFAULT)\n"
			"        if (F)\n"
			"            `uvm_field_string(b, UVM_DEFAULT)\n"
			"        `uvm_field_int(d, UVM_DEFAULT)\n"
			"    `uvm_object_utils_end\n"
			"endclass\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void loneSemicolonClosingHeaderStaysUnindented() {
		// 头部跨行以单独的 `;` 收尾（如 `module foo\n;`）时不得多缩进一级。
		const FormatResult result = formatVerilog(
			QStringLiteral("module foo\n;\n  logic a;\nendmodule\n"), 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(1), QStringLiteral(";"));
		QCOMPARE(lines.at(2), QStringLiteral("    logic a;"));
	}

	void semicolonClosureWithStatementGetsBodyIndent() {
		// 分号后面同一行还有语句时，这行不是“孤立分号”，
		// 头部关闭后应按模块体缩进一级。
		const FormatResult result = formatVerilog(
			QStringLiteral("module foo\n; assign x = 1;\n  logic a;\nendmodule\n"), 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(1), QStringLiteral("    ; assign x = 1;"));
		QCOMPARE(lines.at(2), QStringLiteral("    logic a;"));
	}

	void macroInvocationFollowsBodyIndent() {
		// `uvm_info 等是宏调用语句，不是预处理指令，必须跟随 task 体缩进。
		const QString input = QStringLiteral(
			"task usp_rst();\n"
			"`uvm_info(\"TB\",\"Frame Start\",UVM_LOW)\n"
			"dut_if.delay_cycle(2);\n"
			"`uvm_info(\"TB\",\"Frame end\",UVM_LOW)\n"
			"return;\n"
			"endtask\n");
		const QString expected = QStringLiteral(
			"task usp_rst();\n"
			"    `uvm_info(\"TB\",\"Frame Start\",UVM_LOW)\n"
			"    dut_if.delay_cycle(2);\n"
			"    `uvm_info(\"TB\",\"Frame end\",UVM_LOW)\n"
			"    return;\n"
			"endtask\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void delayControlFollowsBodyIndent() {
		// 行首 # 是延时控制语句，不是指令，应跟随块缩进。
		const QString input = QStringLiteral(
			"initial begin\n"
			"#5;\n"
			"clk = 1;\n"
			"#10 clk = 0;\n"
			"end\n");
		const QString expected = QStringLiteral(
			"initial begin\n"
			"    #5;\n"
			"    clk = 1;\n"
			"    #10 clk = 0;\n"
			"end\n");
		QCOMPARE(formatVerilog(input, 4, false).text, expected);
	}

	void fileLevelDirectivesStayAtColumnZero() {
		// 文件级编译开关/属性始终顶格，即使在模块体内。
		const QString input = QStringLiteral(
			"module m;\n"
			"`timescale 1ns/1ps\n"
			"`default_nettype none\n"
			"`celldefine\n"
			"logic a;\n"
			"`endcelldefine\n"
			"`pragma protect begin\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"`timescale 1ns/1ps\n"
			"`default_nettype none\n"
			"`celldefine\n"
			"    logic a;\n"
			"`endcelldefine\n"
			"`pragma protect begin\n"
			"endmodule\n");
		QCOMPARE(formatVerilog(input, 4, false).text, expected);
	}

	void structureDirectivesFollowBodyIndent() {
		// 条件编译、宏定义、include 跟随结构层级，而非顶格。
		const QString input = QStringLiteral(
			"module m;\n"
			"`ifdef X\n"
			"logic a;\n"
			"`else\n"
			"logic b;\n"
			"`endif\n"
			"`include \"foo.svh\"\n"
			"`define W 8\n"
			"task t();\n"
			"`ifdef Y\n"
			"`uvm_info(\"TB\",\"x\",UVM_LOW)\n"
			"`endif\n"
			"endtask\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    `ifdef X\n"
			"    logic a;\n"
			"    `else\n"
			"    logic b;\n"
			"    `endif\n"
			"    `include \"foo.svh\"\n"
			"    `define W 8\n"
			"    task t();\n"
			"        `ifdef Y\n"
			"        `uvm_info(\"TB\",\"x\",UVM_LOW)\n"
			"        `endif\n"
			"    endtask\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void multilineMacroInvocationIndentsContinuation() {
		// 宏调用参数跨行时，续行对齐到左括号后一列（与普通调用/端口表同一规则）。
		const QString input = QStringLiteral(
			"task t();\n"
			"`uvm_info(\"TB\",\n"
			"$sformatf(\"v=%0d\", x),\n"
			"UVM_LOW)\n"
			"endtask\n");
		const QString expected = QStringLiteral(
			"task t();\n"
			"    `uvm_info(\"TB\",\n"
			"              $sformatf(\"v=%0d\", x),\n"
			"              UVM_LOW)\n"
			"endtask\n");
		QCOMPARE(formatVerilog(input, 4, false).text, expected);
	}

	void singleStatementBodiesFollowHeaderIndent() {
		// 无 begin/end 的体（if/else/for/while/always）也要比头多缩一级；
		// 带 begin 的体按块层级继续，不能因为“上一行是 if”就把 begin 顶格。
		const QString input = QStringLiteral(
			"module m;\n"
			"always_ff @(posedge clk)\n"
			"q <= d;\n"
			"always_comb begin\n"
			"if (a)\n"
			"x = 1;\n"
			"else if (b)\n"
			"x = 2;\n"
			"else\n"
			"x = 3;\n"
			"for (int i = 0; i < 2; i++)\n"
			"y = i;\n"
			"while (z)\n"
			"begin\n"
			"z = 0;\n"
			"end\n"
			"if (c) d = 1;\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    always_ff @(posedge clk)\n"
			"        q <= d;\n"
			"    always_comb begin\n"
			"        if (a)\n"
			"            x = 1;\n"
			"        else if (b)\n"
			"            x = 2;\n"
			"        else\n"
			"            x = 3;\n"
			"        for (int i = 0; i < 2; i++)\n"
			"            y = i;\n"
			"        while (z)\n"
			"            begin\n"
			"                z = 0;\n"
			"            end\n"
			"        if (c) d = 1;\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void singleStatementBodiesHandleDanglingElseAndMacros() {
		// 嵌套 if 的 else 对齐到最近的 if；无分号的 UVM 宏体与跨行宏调用也要正确结束。
		const QString input = QStringLiteral(
			"module m;\n"
			"initial begin\n"
			"if (a)\n"
			"if (b)\n"
			"x = 1;\n"
			"// fallback\n"
			"else\n"
			"x = 2;\n"
			"if (c)\n"
			"`uvm_info(\"TB\",\"x\",UVM_LOW)\n"
			"\n"
			"if (d)\n"
			"`uvm_info(\"TB\",\n"
			"\"y\",\n"
			"UVM_LOW)\n"
			"e = 3;\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    initial begin\n"
			"        if (a)\n"
			"            if (b)\n"
			"                x = 1;\n"
			"            // fallback\n"
			"            else\n"
			"                x = 2;\n"
			"        if (c)\n"
			"            `uvm_info(\"TB\",\"x\",UVM_LOW)\n"
			"\n"
			"        if (d)\n"
			"            `uvm_info(\"TB\",\n"
			"                      \"y\",\n"
			"                      UVM_LOW)\n"
			"        e = 3;\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void singleStatementBlocksAlignBeginAndElse() {
		// 单语句体是 begin 块时：begin 另起一行要再缩一级；begin 与 else/else-if 同行
		// 则层级由块本身负责，不能再多缩一级。
		const QString input = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"if (a)\n"
			"begin\n"
			"x = 1;\n"
			"end\n"
			"else begin\n"
			"x = 2;\n"
			"end\n"
			"if (c)\n"
			"begin\n"
			"x = 3;\n"
			"end\n"
			"else if (d) begin\n"
			"x = 4;\n"
			"end\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    always_comb begin\n"
			"        if (a)\n"
			"            begin\n"
			"                x = 1;\n"
			"            end\n"
			"        else begin\n"
			"            x = 2;\n"
			"        end\n"
			"        if (c)\n"
			"            begin\n"
			"                x = 3;\n"
			"            end\n"
			"        else if (d) begin\n"
			"            x = 4;\n"
			"        end\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void returnAndMacroAfterHeaderOnlyIfFollowBodyIndent() {
		// 用户截图形状：if 条件单行、体是 return; 或无分号的 `uvm_info，后面回到 task 体层级。
		const QString input = QStringLiteral(
			"task drive_transfer(base_trans tr);\n"
			"if(my_trans.MB2DB_FULLADDR[11:8] == 4'hd)\n"
			"return;\n"
			"if(my_trans.MB2DB_FULLADDR == 12'hC00)\n"
			"`uvm_info(\"TB\",\"Cmd Start with C00!\",UVM_LOW)\n"
			"\n"
			"dut_if.To_BUS_CMD_RDY = 1'b1;\n"
			"endtask\n");
		const QString expected = QStringLiteral(
			"task drive_transfer(base_trans tr);\n"
			"    if(my_trans.MB2DB_FULLADDR[11:8] == 4'hd)\n"
			"        return;\n"
			"    if(my_trans.MB2DB_FULLADDR == 12'hC00)\n"
			"        `uvm_info(\"TB\",\"Cmd Start with C00!\",UVM_LOW)\n"
			"\n"
			"    dut_if.To_BUS_CMD_RDY = 1'b1;\n"
			"endtask\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void lineStartParameterOverrideIsNotDirective() {
		// 行首 #( 是实例参数覆盖，不是指令，应跟随模块体缩进。
		const QString input = QStringLiteral(
			"module m;\n"
			"child #(\n"
			".P(1)\n"
			") u(\n"
			".a(a)\n"
			");\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    child #(\n"
			"            .P(1)\n"
			"    ) u(\n"
			"            .a(a)\n"
			"            );\n"
			"endmodule\n");
		QCOMPARE(formatVerilog(input, 4, false).text, expected);
	}

	void alignsPortListAndInstanceConnectionsToOpenParen() {
		// verilog-mode 口径：端口表与实例连接的续行对齐到左括号后一列，`);` 对齐到左括号。
		const QString input = QStringLiteral(
			"module top(\n"
			"input clk,\n"
			"input [`W-1:0] din,\n"
			"output [`W-1:0] dout\n"
			");\n"
			"sub u_sub(/*AUTOINST*/\n"
			"// Outputs\n"
			".dout (dout),\n"
			"// Inputs\n"
			".clk (clk),\n"
			".din (din));\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module top(\n"
			"           input           clk,\n"
			"           input [`W-1:0]  din,\n"
			"           output [`W-1:0] dout\n"
			"          );\n"
			"      sub u_sub(/*AUTOINST*/\n"
			"                // Outputs\n"
			"                .dout (dout),\n"
			"                // Inputs\n"
			"                .clk  (clk ),\n"
			"                .din  (din ));\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 6, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 6, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void alignmentUsesSpacesAfterIndentTabs() {
		const QString input = QStringLiteral(
			"module m(\n"
			"input a\n"
			");\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, true);
		QVERIFY2(result.text.contains(QStringLiteral("\n\t     input a\n")),
			qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("\n        );\n")),
			qPrintable(result.text));
	}

	void alignsRaggedInstancePortParensPerBlock() {
		// 同一实例连接表内：`(` 与 `)` 各自成一列，`// Templated` 之类后缀原样保留。
		const QString input = QStringLiteral(
			"module m;\n"
			"sub u_sub (\n"
			".aa (a),\n"
			".long_port_name   (value_long[3:0]),\n"
			".b(value),\n"
			".c (c),  // Templated\n"
			".d(d)\n"
			");\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    sub u_sub (\n"
			"               .aa             (a              ),\n"
			"               .long_port_name (value_long[3:0]),\n"
			"               .b              (value          ),\n"
			"               .c              (c              ), // Templated\n"
			"               .d              (d              )\n"
			"              );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void alignsSplitParameterBlockAndInstanceNameLine() {
		// `类型 #(` 参数块收尾后实例名另起一行：参数表对齐 `#(`，端口表对齐实例名的 `(`，
		// 端口表的括号列与行尾注释列照常参与对齐。
		const QString input = QStringLiteral(
			"module m;\n"
			"    my_div_pipe #(\n"
			"                  .a_width    (WIDTH_EXT       ),\n"
			"                  .b_width    (`ORG_PRJ_PICUW_W),\n"
			"                  .stall_mode (1'b0            ),\n"
			"                  .num_stages (STEPXDIV_STAGES )\n"
			"                 )\n"
			"    i_div_cal_stepx (\n"
			"        // Inputs\n"
			"        .a (div_a ),\n"
			"        .b (div_b ),\n"
			"        .clk (CLK ),\n"
			"        .en (div_en),\n"
			"        .rst_n (RST_n ),\n"
			"        // Outputs\n"
			"        .divide_by_0( ),\n"
			"        .quotient (stepx_div_quot ), // 商\n"
			"        .remainder (stepx_div_rem )\n"
			"    );\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    my_div_pipe #(\n"
			"                  .a_width    (WIDTH_EXT       ),\n"
			"                  .b_width    (`ORG_PRJ_PICUW_W),\n"
			"                  .stall_mode (1'b0            ),\n"
			"                  .num_stages (STEPXDIV_STAGES )\n"
			"                 )\n"
			"    i_div_cal_stepx (\n"
			"                     // Inputs\n"
			"                     .a           (div_a         ),\n"
			"                     .b           (div_b         ),\n"
			"                     .clk         (CLK           ),\n"
			"                     .en          (div_en        ),\n"
			"                     .rst_n       (RST_n         ),\n"
			"                     // Outputs\n"
			"                     .divide_by_0 (              ),\n"
			"                     .quotient    (stepx_div_quot), // 商\n"
			"                     .remainder   (stepx_div_rem )\n"
			"                    );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void alignsPortListOnParameterColumnWhenNameOnCloserLine() {
		// `) 实例名 (` 这种紧凑写法：实例名行回到实例语句的缩进，参数表、端口表和收尾 `);`
		// 共用 `#(` 后一列，不再被端口括号推到右边。
		const QString input = QStringLiteral(
			"module m;\n"
			"PRJ_TOP_FIFO #(\n"
			" .WIDTH (FIFO_WIDTH),\n"
			" .DEPTH (FIFO_DEPTH)\n"
			") u_fifo (\n"
			" .push    (fifo_push),\n"
			" .pop     (fifo_pop)\n"
			" );\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    PRJ_TOP_FIFO #(\n"
			"                   .WIDTH (FIFO_WIDTH),\n"
			"                   .DEPTH (FIFO_DEPTH)\n"
			"    ) u_fifo (\n"
			"                   .push (fifo_push),\n"
			"                   .pop  (fifo_pop )\n"
			"                   );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void alignsTrailingCommentsAcrossInstancePortRows() {
		// 括号列已经统一（verilog-mode 风格）时只补注释列，行尾注释与括号块内最长代码后一列对齐；
		// 没有注释的行不补尾随空格。
		const QString input = QStringLiteral(
			"module m;\n"
			"sub u_sub (\n"
			".aa (a    ),\t// Templated\n"
			".bb (bbbbb)\t\t// Templated\n"
			".cc (c    )\n"
			");\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    sub u_sub (\n"
			"               .aa (a    ), // Templated\n"
			"               .bb (bbbbb)  // Templated\n"
			"               .cc (c    )\n"
			"              );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void keepsUniformCommentColumnsAcrossInstancePortRows() {
		const QString input = QStringLiteral(
			"module m;\n"
			"    sub u_sub (\n"
			"               .aa (a    ), // Templated\n"
			"               .bb (bbbbb)  // Templated\n"
			"               .cc (c    )\n"
			"              );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, input);
		QCOMPARE(result.changedLines, 0);
	}

	void keepsBlockCommentsInsidePortValues() {
		const QString input = QStringLiteral(
			"module m;\n"
			"sub u (\n"
			".a (x /* ) */ y),\n"
			".bb (b)\n"
			");\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    sub u (\n"
			"           .a  (x /* ) */ y),\n"
			"           .bb (b          )\n"
			"          );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		QCOMPARE(formatVerilog(result.text, 4, false).changedLines, 0);
	}

	void keepsAlreadyAlignedPortColumns() {
		// emacs verilog-mode 风格的既有列对齐（最长端口名后不留空格）原样保留。
		const QString input = QStringLiteral(
			"module m;\n"
			"    sub u_sub (\n"
			"               .aa            (a              ),\n"
			"               .long_port_name(value_long[3:0]),\n"
			"               .b             (value          ),\n"
			"               .c             (c              ),  // Templated\n"
			"               .d             (d              )\n"
			"              );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, input);
		QCOMPARE(result.changedLines, 0);
	}

	void alignsContiguousSignalDeclarationsPerGroup() {
		// 连续声明按空行分组：名字列对齐到组内最长"类型 + 位宽"，注释列再对齐。
		const QString input = QStringLiteral(
			"module m;\n"
			"    wire [2:0] a;   // one\n"
			"    wire [15:0] long_name;  // two\n"
			"\n"
			"    wire b;    // three\n"
			"    wire [7:0] cc;   // four\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    wire [2:0]  a;         // one\n"
			"    wire [15:0] long_name; // two\n"
			"\n"
			"    wire       b;  // three\n"
			"    wire [7:0] cc; // four\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void alignsClassMemberVariableDeclarations() {
		// class 成员用 SV 变量类型（int/bit/…），也要按名字列对齐，并去掉名字与分号间多余空格。
		const QString input = QStringLiteral(
			"class MODTOP_SRCDEFBUF0 extends base_trans;\n"
			"  int FrameIdx ;\n"
			"  bit isMBEnd;\n"
			"  bit [1:0] BUS_R0Ch;\n"
			"  bit BUS_R0Type;\n"
			"  bit [10:0] BUS_R0MBIdx;\n"
			"  bit [159:0] toBUS_R0Data;\n"
			"endclass\n");
		const QString expected = QStringLiteral(
			"class MODTOP_SRCDEFBUF0 extends base_trans;\n"
			"    int         FrameIdx;\n"
			"    bit         isMBEnd;\n"
			"    bit [1:0]   BUS_R0Ch;\n"
			"    bit         BUS_R0Type;\n"
			"    bit [10:0]  BUS_R0MBIdx;\n"
			"    bit [159:0] toBUS_R0Data;\n"
			"endclass\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		QCOMPARE(formatVerilog(result.text, 4, false).changedLines, 0);
	}

	void alignsClassMembersWithQualifiers() {
		const QString input = QStringLiteral(
			"class c;\n"
			"  rand bit [7:0] a;\n"
			"  local int b;\n"
			"  protected static bit flag;\n"
			"  rand function int pick();\n"
			"endclass\n");
		const QString expected = QStringLiteral(
			"class c;\n"
			"    rand bit [7:0]       a;\n"
			"    local int            b;\n"
			"    protected static bit flag;\n"
			"    rand function int pick();\n"
			"endclass\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
	}

	void alignsTabSeparatedSignalDeclarations() {
		// 生成器常用 Tab 对齐；按空格列重排后列宽不再随 Tab 宽度漂移。
		const QString input = QStringLiteral(
			"module m;\n"
			"    wire [2:0]\ta;\t// one\n"
			"    wire\tlong_name;\t// two\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    wire [2:0] a;         // one\n"
			"    wire       long_name; // two\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		QCOMPARE(formatVerilog(result.text, 4, false).changedLines, 0);
	}

	void normalizesSpacesInsideRangesBeforeAligningDeclarations() {
		// 旧工具生成的位宽是“右对齐填空格”（`[          5:0]`）。名字列已经齐时
		// 不能整组跳过，要先按归一表头重建，否则直接格式化与“先压空格再格式化”
		// 的结果不同（用户 2026-11-14 截图：input [ 5:0] 被撑开）。
		const QString input = QStringLiteral(
			"module m (\n"
			"    input  [                       5:0] IDX,\n"
			"    input  [                      10:0] SBX,\n"
			"    output                              STALL\n"
			");\n"
			"    wire   [    3:0]  a;\n"
			"    wire [15:0]       b;\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m (\n"
			"          input [ 5:0]  IDX,\n"
			"          input [ 10:0] SBX,\n"
			"          output        STALL\n"
			"         );\n"
			"    wire [ 3:0] a;\n"
			"    wire [15:0] b;\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void keepsAlignedSignalDeclarationsUnchanged() {
		const QString input = QStringLiteral(
			"module m;\n"
			"    wire [2:0]  a;         // one\n"
			"    wire [15:0] long_name; // two\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, input);
		QCOMPARE(result.changedLines, 0);
	}

	void signalDeclarationGroupsResetAtNonDeclarationLines() {
		// 非声明行与单行组都不参与列计算。
		const QString input = QStringLiteral(
			"module m;\n"
			"    wire a; // x\n"
			"    assign b = a;\n"
			"    wire c; // y\n"
			"    wire [3:0] dd; // z\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    wire a; // x\n"
			"    assign b = a;\n"
			"    wire       c;  // y\n"
			"    wire [3:0] dd; // z\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		QCOMPARE(result.changedLines, 1);
	}

	void skipsDeclarationsItCannotSafelyRealign() {
		// 行尾块注释、跨行初始化都不在声明对齐范围内，也不把两侧并成一组。
		const QString input = QStringLiteral(
			"module m;\n"
			"    wire [1:0] a;\n"
			"    wire [7:0] bb; /* keep */\n"
			"    wire [3:0] c;\n"
			"    wire [5:0] dd = {c,\n"
			"        a};\n"
			"    wire [9:0] e;\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QVERIFY2(result.text.contains(QStringLiteral("wire [7:0] bb; /* keep */")),
			qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("wire [3:0] c;")),
			qPrintable(result.text));
		QVERIFY2(result.text.contains(QStringLiteral("wire [9:0] e;")),
			qPrintable(result.text));
	}

	void alignsPortsWithVariableTypes() {
		// input/output 的 SV 变量类型（int/bit/string）要并入表头，不能把类型当成端口名。
		const QString input = QStringLiteral(
			"module m(\n"
			"input int a,\n"
			"input bit [3:0] b,\n"
			"output string s\n"
			");\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m(\n"
			"         input int       a,\n"
			"         input bit [3:0] b,\n"
			"         output string   s\n"
			"        );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		QCOMPARE(formatVerilog(result.text, 4, false).changedLines, 0);
	}

	void alignsContiguousPortDeclarationsPerGroup() {
		// 端口声明（input/output/inout）同样按组对齐名字与行尾注释；
		// 空行和独立注释行都重新开始计算。
		const QString input = QStringLiteral(
			"module m(\n"
			"output BUS_W1Req,\n"
			"output [1:0] BUS_W1Ch, //0:Y CB:1 CR:2\n"
			"output [10:0] BUS_W1BlkIdx,// = {MBIdx[6:0],Blk4x4Idx[3:0]}\n"
			"input toBUS_W1Ack,\n"
			"\n"
			"//USP write LR stripebuf\n"
			"output BUS2stripe_rdy,\n"
			"output [4:0] BUS2stripe_IDX,\n"
			"output [7:0] BUS2stripe_Mask\n"
			");\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m(\n"
			"         output        BUS_W1Req,\n"
			"         output [1:0]  BUS_W1Ch,     //0:Y CB:1 CR:2\n"
			"         output [10:0] BUS_W1BlkIdx, // = {MBIdx[6:0],Blk4x4Idx[3:0]}\n"
			"         input         toBUS_W1Ack,\n"
			"\n"
			"         //USP write LR stripebuf\n"
			"         output       BUS2stripe_rdy,\n"
			"         output [4:0] BUS2stripe_IDX,\n"
			"         output [7:0] BUS2stripe_Mask\n"
			"        );\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	// 例化行里单行 `#( … )` 参数块的空白归一：`#(` 后不留空、`.NAME (值)` 贴紧成 `.NAME(值)`、
	// 参数之间统一 `, `、`)` 前不留空；端口列按变短后的实例行重算（line263 那类对齐残留）。
	void compactsSingleLineInstanceParameterBlock() {
		const QString input = QStringLiteral(
			"module top;\n"
			"ILF_UPS_WOUTPack4X8 #(                        .SEL_P001                (1)   ,   .SEL_P002                (2)                    ) u_pack_q (\n"
			".CLK (clk),\n"
			".RST_n (rst_n)\n"
			");\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(1), QStringLiteral(
			"    ILF_UPS_WOUTPack4X8 #(.SEL_P001(1), .SEL_P002(2)) u_pack_q ("));
		const QString pad(lines.at(1).size(), QLatin1Char(' '));
		QCOMPARE(lines.at(2), pad + QStringLiteral(".CLK   (clk  ),"));
		QCOMPARE(lines.at(3), pad + QStringLiteral(".RST_n (rst_n)"));
		QCOMPARE(lines.at(4), QString(lines.at(1).size() - 1, QLatin1Char(' '))
			+ QStringLiteral(");"));
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}

	// 参数块不能安全归一时（跨行、块内注释、空项、值里括号不配平）整行不动；
	// 位置参数只去首尾空白，值内部空白保留。
	void keepsParameterBlocksItCannotSafelyCompact() {
		const QString input = QStringLiteral(
			"module m;\n"
			"    sub #(\n"
			"        .A (1),\n"
			"        .B (2)\n"
			"    ) u (\n"
			"        .x (a)\n"
			"    );\n"
			"    with_comment #( .A (1) /* keep */ ) u2 (.x (a));\n"
			"    positional #( 8 , 16 ) u3 (.x (a));\n"
			"    expr #(.W (8 + 2), .B({1,2})) u4 (.x (a));\n"
			"`define MAKE_INST #( .A (1) ) sub u (.x (a));\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		// 跨行参数块仍按既有列规则排成 `.PARAM (值)`，没有被压成单行。
		QVERIFY(result.text.contains(QStringLiteral(".A (1),")));
		// 块内有注释：不搬动。
		QVERIFY(result.text.contains(QStringLiteral("#( .A (1) /* keep */ )")));
		// 位置参数：只去首尾空白、统一 `, `。
		QVERIFY(result.text.contains(QStringLiteral("#(8, 16)")));
		// 值内部空白保留，名字与括号贴紧。
		QVERIFY(result.text.contains(QStringLiteral("#(.W(8 + 2), .B({1,2}))")));
		// 宏定义保持文本（指令由主循环原样保留）。
		QVERIFY(result.text.contains(
			QStringLiteral("`define MAKE_INST #( .A (1) ) sub u (.x (a));")));
	}

	// 赋值语句拆成多行：续行首列 = 首行赋值符号右侧那一列（= 列 + 2）。
	// assign 连续赋值、声明初始化、过程赋值 `=` 与非阻塞 `<=` 同一规则；只重排缩进不重新折行。
	void alignsAssignmentContinuationsToAssignmentOperator() {
		const QString input = QStringLiteral(
			"module m;\n"
			"assign a_very_long_signal_name = some_long_expression_term +\n"
			"another_term +\n"
			"third_term;\n"
			"wire [7:0] q = aaa +\n"
			"bbb;\n"
			"always_comb begin\n"
			"q = aaa +\n"
			"bbb;\n"
			"end\n"
			"always_ff @(posedge clk) begin\n"
			"q <= aaa +\n"
			"bbb;\n"
			"end\n"
			"endmodule\n");
		const auto indentFor = [](const QString &head) {
			return QString(head.indexOf(QLatin1Char('=')) + 2, QLatin1Char(' '));
		};
		const QString assignHead = QStringLiteral(
			"    assign a_very_long_signal_name = some_long_expression_term +");
		const QString wireHead = QStringLiteral("    wire [7:0] q = aaa +");
		const QString procHead = QStringLiteral("        q = aaa +");
		const QString nonblockHead = QStringLiteral("        q <= aaa +");
		const QString expected = QStringLiteral("module m;\n")
			+ assignHead + QLatin1Char('\n')
			+ indentFor(assignHead) + QStringLiteral("another_term +\n")
			+ indentFor(assignHead) + QStringLiteral("third_term;\n")
			+ wireHead + QLatin1Char('\n')
			+ indentFor(wireHead) + QStringLiteral("bbb;\n")
			+ QStringLiteral("    always_comb begin\n")
			+ procHead + QLatin1Char('\n')
			+ indentFor(procHead) + QStringLiteral("bbb;\n")
			+ QStringLiteral("    end\n")
			+ QStringLiteral("    always_ff @(posedge clk) begin\n")
			+ nonblockHead + QLatin1Char('\n')
			+ indentFor(nonblockHead) + QStringLiteral("bbb;\n")
			+ QStringLiteral("    end\n")
			+ QStringLiteral("endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	// 括号内的续行改由「开括号后一列」对齐（拼接列表、跨行调用）；参数列表仍走参数块对齐；
	// 赋值符号续行只处理括号外的表达式，注释行与 case 项里的赋值续行保持赋值列对齐。
	void leavesOtherContinuationsAlone() {
		const QString input = QStringLiteral(
			"module m;\n"
			"wire [5:0] dd = {c,\n"
			"a};\n"
			"parameter int A = 1,\n"
			"B = 2;\n"
			"assign a = foo(1,\n"
			"2);\n"
			"assign long_name = aaa +\n"
			"// 注释行\n"
			"bbb;\n"
			"always_comb begin\n"
			"case (sel)\n"
			"2'b01: q = aaa +\n"
			"bbb;\n"
			"default: q = 1'b0;\n"
			"endcase\n"
			"end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(2), QStringLiteral("                     a};"));
		// 参数块不在这里「保持原样」：多行 parameter/localparam 由参数块对齐负责（见后两条用例）。
		QCOMPARE(lines.at(4), QStringLiteral("                  B = 2;"));
		QCOMPARE(lines.at(6), QStringLiteral("                   2);"));
		QCOMPARE(lines.at(8), QStringLiteral("    // 注释行"));
		QCOMPARE(lines.at(7), QStringLiteral("    assign long_name = aaa +"));
		QCOMPARE(lines.at(9), QStringLiteral("                       bbb;"));
		QCOMPARE(lines.at(12), QStringLiteral("            2'b01: q = aaa +"));
		QCOMPARE(lines.at(13), QStringLiteral("                       bbb;"));
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}

	// Tab 模式：续行先铺层级 Tab，再用空格补到目标列（与端口对齐同一套 alignmentPrefix）。
	void assignmentContinuationAlignmentKeepsTabsIndent() {
		const QString input = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"q = aaa +\n"
			"bbb;\n"
			"end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, true);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(2), QStringLiteral("\t\tq = aaa +"));
		QCOMPARE(lines.at(3), QStringLiteral("\t\t    bbb;"));
		const FormatResult again = formatVerilog(result.text, 4, true);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}

	// 多行 parameter/localparam 块：续行缩进到首行名字所在列，名字列与 = 列都对齐。
	void parameterBlockAlignsNamesAndEquals() {
		const QString input = QStringLiteral(
			"module m (input clk);\n"
			"localparam ST_IDLE = 'd8,\n"
			"ST_PF_F0='d0,\n"
			"ST_PF_F1='d1,\n"
			"ST_WAIT_RD = 'd9,\n"
			"ST_WAIT_FWD = 'd10;\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(1), QStringLiteral("    localparam ST_IDLE     = 'd8,"));
		QCOMPARE(lines.at(2), QStringLiteral("               ST_PF_F0    = 'd0,"));
		QCOMPARE(lines.at(3), QStringLiteral("               ST_PF_F1    = 'd1,"));
		QCOMPARE(lines.at(4), QStringLiteral("               ST_WAIT_RD  = 'd9,"));
		QCOMPARE(lines.at(5), QStringLiteral("               ST_WAIT_FWD = 'd10;"));
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}

	// 类型/位宽留在首行，值里的逗号与括号不影响切分；行尾注释归到同一列。
	void parameterBlockKeepsHeadAndCommentColumns() {
		const QString input = QStringLiteral(
			"module m (input clk);\n"
			"localparam int unsigned W = 8,\n"
			"D = 16;\n"
			"localparam [1:0] SE_IDLE = 2'd0,   // 空闲\n"
			"SE_F0=2'd2,   // 第一次前向\n"
			"SE_F1 = 2'd1;  // 第二次前向\n"
			"localparam A = {1, 2},\n"
			"B = \"x,y\",\n"
			"C = (1 + 2);\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(1), QStringLiteral("    localparam int unsigned W = 8,"));
		QCOMPARE(lines.at(2), QStringLiteral("                            D = 16;"));
		QCOMPARE(lines.at(3), QStringLiteral("    localparam [1:0] SE_IDLE = 2'd0, // 空闲"));
		QCOMPARE(lines.at(4), QStringLiteral("                     SE_F0   = 2'd2, // 第一次前向"));
		QCOMPARE(lines.at(5), QStringLiteral("                     SE_F1   = 2'd1; // 第二次前向"));
		QCOMPARE(lines.at(6), QStringLiteral("    localparam A = {1, 2},"));
		QCOMPARE(lines.at(7), QStringLiteral("               B = \"x,y\","));
		QCOMPARE(lines.at(8), QStringLiteral("               C = (1 + 2);"));
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}

	// 模块头 #() 与例化参数块由端口对齐负责，不被参数块对齐改写。
	void parameterBlockAlignmentLeavesHeaderAndInstanceBlocks() {
		const QString input = QStringLiteral(
			"module m #(\n"
			"parameter int A = 1,\n"
			"parameter int B = 2\n"
			") (\n"
			"input clk\n"
			");\n"
			"sub #(\n"
			".A(1),\n"
			".B(2)\n"
			") u_sub (\n"
			".clk(clk)\n"
			");\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(1), QStringLiteral("           parameter int A = 1,"));
		QCOMPARE(lines.at(2), QStringLiteral("           parameter int B = 2"));
		QCOMPARE(lines.at(7), QStringLiteral("          .A(1),"));
		QCOMPARE(lines.at(8), QStringLiteral("          .B(2)"));
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}

	// 跨行拼接/字符串列表：续行元素对齐到 `{` 后一列；跨行调用实参对齐到 `(` 后一列。
	// 以字符串开头的续行不能被当成收尾 `}` 而退一级。
	void alignsMultilineBraceListsToOpenBrace() {
		const QString input = QStringLiteral(
			"module m;\n"
			"r=$sscanf(ck_s,{\"%h %h\",\n"
			"\"%s %s\"},\n"
			"MBAddr,SAD_TYPE,\n"
			"SAD[0 +: 16]);\n"
			"assign {A[1],B[1],\n"
			"A[0],B[0]} = X;\n"
			"y = {P,\n"
			"Q};\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    r=$sscanf(ck_s,{\"%h %h\",\n"
			"                    \"%s %s\"},\n"
			"              MBAddr,SAD_TYPE,\n"
			"              SAD[0 +: 16]);\n"
			"    assign {A[1],B[1],\n"
			"            A[0],B[0]} = X;\n"
			"    y = {P,\n"
			"         Q};\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	// 端口声明组里的续行名字（不带 input/output）对齐到同组名字列；
	// 非 ANSI 端口声明（模块体内 input a, 换行 b;）同样适用。
	void alignsPortDeclarationContinuationNames() {
		const QString input = QStringLiteral(
			"module n\n"
			"(\n"
			"input SB_isPicTop,\n"
			"SB_isPicBot,\n"
			"input SB_isTileTop,\n"
			"SB_isTileBot\n"
			");\n"
			"endmodule\n"
			"module o;\n"
			"input a,\n"
			"b;\n"
			"endmodule\n"
			"module p\n"
			"(\n"
			"input a,\n"
			"b);\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module n\n"
			"    (\n"
			"     input SB_isPicTop,\n"
			"           SB_isPicBot,\n"
			"     input SB_isTileTop,\n"
			"           SB_isTileBot\n"
			"    );\n"
			"endmodule\n"
			"module o;\n"
			"    input a,\n"
			"          b;\n"
			"endmodule\n"
			"module p\n"
			"    (\n"
			"     input a,\n"
			"           b);\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	// case 标签单独占一行时，语句体比标签再缩进一级；同行语句/同行 begin 不再加一级。
	void caseItemBodyIndentsOneLevelWhenLabelAlone() {
		const QString input = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"case (state)\n"
			"IDLE:\n"
			"if (a) next = RUN;\n"
			"else if (b) next = IDLE;\n"
			"else next = HOLD;\n"
			"RUN: next = IDLE;\n"
			"default: // 注释\n"
			"next = IDLE;\n"
			"endcase\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    always_comb begin\n"
			"        case (state)\n"
			"            IDLE:\n"
			"                if (a) next = RUN;\n"
			"                else if (b) next = IDLE;\n"
			"                else next = HOLD;\n"
			"            RUN: next = IDLE;\n"
			"            default: // 注释\n"
			"                next = IDLE;\n"
			"        endcase\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void caseItemBeginOnNextLineKeepsBlockIndent() {
		const QString input = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"case (op)\n"
			"A:\n"
			"begin\n"
			"x = 1;\n"
			"end\n"
			"B: begin\n"
			"x = 2;\n"
			"end\n"
			"C: x = 3;\n"
			"endcase\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    always_comb begin\n"
			"        case (op)\n"
			"            A:\n"
			"                begin\n"
			"                    x = 1;\n"
			"                end\n"
			"            B: begin\n"
			"                x = 2;\n"
			"            end\n"
			"            C: x = 3;\n"
			"        endcase\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void caseItemBlockCommentAfterLabelCountsAsOwnLine() {
		const QString input = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"case (op)\n"
			"A: /* note */\n"
			"x = 1;\n"
			"B: /* note */ x = 2;\n"
			"endcase\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    always_comb begin\n"
			"        case (op)\n"
			"            A: /* note */\n"
			"                x = 1;\n"
			"            B: /* note */ x = 2;\n"
			"        endcase\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	void nestedCaseItemBodiesStackExtraLevels() {
		const QString input = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"case (outer)\n"
			"OUT:\n"
			"case (inner)\n"
			"A:\n"
			"x = 1;\n"
			"default:\n"
			"x = 2;\n"
			"endcase\n"
			"LAST: y = 0;\n"
			"endcase\n"
			"end\n"
			"endmodule\n");
		const QString expected = QStringLiteral(
			"module m;\n"
			"    always_comb begin\n"
			"        case (outer)\n"
			"            OUT:\n"
			"                case (inner)\n"
			"                    A:\n"
			"                        x = 1;\n"
			"                    default:\n"
			"                        x = 2;\n"
			"                endcase\n"
			"            LAST: y = 0;\n"
			"        endcase\n"
			"    end\n"
			"endmodule\n");
		const FormatResult result = formatVerilog(input, 4, false);
		QCOMPARE(result.text, expected);
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, expected);
		QCOMPARE(again.changedLines, 0);
	}

	// constraint / struct / with 的花括号是语句块，不按拼接列表对齐。
	void keepsStatementBraceBlocksIndented() {
		const QString input = QStringLiteral(
			"class c;\n"
			"typedef struct packed {\n"
			"logic a;\n"
			"} pair_t;\n"
			"constraint c_ok {\n"
			"if (b) {\n"
			"a < 10;\n"
			"} else {\n"
			"a > 1;\n"
			"}\n"
			"}\n"
			"function void f();\n"
			"obj.randomize() with {\n"
			"a inside {1,2};\n"
			"};\n"
			"endfunction\n"
			"endclass\n");
		const FormatResult result = formatVerilog(input, 4, false);
		const QStringList lines = result.text.split(QLatin1Char('\n'));
		QCOMPARE(lines.at(1), QStringLiteral("    typedef struct packed {"));
		QCOMPARE(lines.at(2), QStringLiteral("        logic a;"));
		QCOMPARE(lines.at(4), QStringLiteral("    constraint c_ok {"));
		QCOMPARE(lines.at(5), QStringLiteral("        if (b) {"));
		QCOMPARE(lines.at(6), QStringLiteral("            a < 10;"));
		QCOMPARE(lines.at(12), QStringLiteral("        obj.randomize() with {"));
		QCOMPARE(lines.at(13), QStringLiteral("            a inside {1,2};"));
		const FormatResult again = formatVerilog(result.text, 4, false);
		QCOMPARE(again.text, result.text);
		QCOMPARE(again.changedLines, 0);
	}
};

QTEST_MAIN(TestVerilogFormatter)
#include "tst_verilog_formatter.moc"
