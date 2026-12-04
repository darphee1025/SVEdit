// 符号定位：端口/信号/参数/例程/实例/模块/宏的本地声明解析。
#include "hdl/HdlSymbols.h"

#include <QtTest>

using namespace svedit::hdl;

namespace {

const QString kDesign = QStringLiteral(
	"module top #(\n"
	"  parameter int WIDTH = 8\n"
	") (\n"
	"  input logic clk,\n"
	"  output logic [WIDTH-1:0] dout\n"
	");\n"
	"  logic [WIDTH-1:0] acc;\n"
	"  function automatic int add(int a);\n"
	"    return a;\n"
	"  endfunction\n"
	"  leaf u_leaf (.clk(clk));\n"
	"endmodule\n"
	"\n"
	"module leaf;\n"
	"endmodule\n");

} // namespace

class TestHdlSymbols : public QObject {
	Q_OBJECT

private slots:
	void resolvesDeclarationsInCurrentUnit() {
		const SymbolLocation port = resolveLocalSymbol(kDesign, QStringLiteral("clk"), false, 6);
		QVERIFY(port.found());
		QCOMPARE(port.kind, SymbolKind::Port);
		QCOMPARE(port.line, 3);
		QCOMPARE(port.context, QStringLiteral("top"));
		QCOMPARE(port.detail, QStringLiteral("input logic clk"));

		const SymbolLocation width = resolveLocalSymbol(kDesign, QStringLiteral("WIDTH"), false, 6);
		QVERIFY(width.found());
		QCOMPARE(width.kind, SymbolKind::Parameter);
		QCOMPARE(width.line, 1);
		QVERIFY(width.detail.contains(QStringLiteral("WIDTH")));

		const SymbolLocation signal = resolveLocalSymbol(kDesign, QStringLiteral("acc"), false, 7);
		QVERIFY(signal.found());
		QCOMPARE(signal.kind, SymbolKind::Signal);
		QCOMPARE(signal.line, 6);

		const SymbolLocation routine = resolveLocalSymbol(kDesign, QStringLiteral("add"), false, 8);
		QVERIFY(routine.found());
		QCOMPARE(routine.kind, SymbolKind::Routine);
		QCOMPARE(routine.line, 7);
		QCOMPARE(routine.signature, QStringLiteral("function automatic int add(int a)"));
		QCOMPARE(routine.returnType, QStringLiteral("int"));
		QCOMPARE(routine.routineKind, QStringLiteral("function"));
	}

	void resolvesFileLevelAndOutOfClassRoutines() {
		const QString text = QStringLiteral(
			"class w;\n"
			"  extern function int foo(input int a);\n"
			"endclass\n"
			"function int w::foo(input int a);\n"
			"  return a;\n"
			"endfunction\n"
			"task helper(input int n);\n"
			"endtask\n"
			"module top;\n"
			"  initial helper(1);\n"
			"endmodule\n");
		const SymbolLocation foo = resolveLocalSymbol(text, QStringLiteral("foo"), false, 4);
		QVERIFY(foo.found());
		QCOMPARE(foo.kind, SymbolKind::Routine);
		QCOMPARE(foo.context, QStringLiteral("w"));
		QCOMPARE(foo.signature, QStringLiteral("function int w::foo(input int a)"));
		QCOMPARE(foo.returnType, QStringLiteral("int"));
		QCOMPARE(foo.line, 3);

		// 模块内调用文件级 task：单元里没有同名例程时回退到文件级定义。
		const SymbolLocation helper = resolveLocalSymbol(text, QStringLiteral("helper"), false, 9);
		QVERIFY(helper.found());
		QCOMPARE(helper.routineKind, QStringLiteral("task"));
		QVERIFY(helper.returnType.isEmpty());
		QCOMPARE(helper.signature, QStringLiteral("task helper(input int n)"));
		QCOMPARE(helper.line, 6);
	}

	void resolvesInstanceAndModule() {
		const SymbolLocation instance = resolveLocalSymbol(kDesign, QStringLiteral("u_leaf"), false, 11);
		QVERIFY(instance.found());
		QCOMPARE(instance.kind, SymbolKind::Instance);
		QCOMPARE(instance.line, 10);
		QCOMPARE(instance.context, QStringLiteral("leaf"));

		const SymbolLocation module = resolveLocalSymbol(kDesign, QStringLiteral("leaf"), false, 11);
		QVERIFY(module.found());
		QCOMPARE(module.kind, SymbolKind::Module);
		QCOMPARE(module.line, 13);
	}

	void resolvesMacrosOnlyAtBacktickUse() {
		const QString text = QStringLiteral(
			"`define WIDE 16\n"
			"module m;\n"
			"  logic [`WIDE-1:0] x;\n"
			"endmodule\n");
		const SymbolLocation macro = resolveLocalSymbol(text, QStringLiteral("WIDE"), true, 2);
		QVERIFY(macro.found());
		QCOMPARE(macro.kind, SymbolKind::Macro);
		QCOMPARE(macro.line, 0);
		QCOMPARE(macro.detail, QStringLiteral("16"));

		const SymbolLocation plain = resolveLocalSymbol(text, QStringLiteral("WIDE"), false, 2);
		QVERIFY(!plain.found());
	}

	void resolvesFunctionLikeAndMultilineMacros() {
		const QString text = QStringLiteral(
			"`define ADD(a,b) ((a)+(b))\n"
			"`define MULTI(x) \\\n"
			"  x + 1\n"
			"module m;\n"
			"  logic [`ADD(1,2)-1:0] x;\n"
			"endmodule\n");
		const SymbolLocation add = resolveLocalSymbol(text, QStringLiteral("ADD"), true, 4);
		QVERIFY(add.found());
		QCOMPARE(add.kind, SymbolKind::Macro);
		QCOMPARE(add.line, 0);
		QVERIFY2(add.detail.contains(QStringLiteral("ADD(a,b)")), qPrintable(add.detail));
		QVERIFY2(add.detail.contains(QStringLiteral("((a)+(b))")), qPrintable(add.detail));

		const QVector<MacroDecl> macros = scanMacros(text);
		QCOMPARE(macros.size(), 2);
		QCOMPARE(macros.at(1).name, QStringLiteral("MULTI"));
		QVERIFY(macros.at(1).functionLike);
		QCOMPARE(macros.at(1).parameters, QStringLiteral("x"));
		QCOMPARE(macros.at(1).value, QStringLiteral("x + 1"));
		QCOMPARE(macros.at(1).endLine, 2);
	}

	void parsesMacroWithMultilineParameterList() {
		// 参数表跨行（反斜杠续行）的函数式宏不能被丢弃：
		// 否则 `ifdef 会把该宏判为未定义、续行泄漏为普通代码。
		const QString text = QStringLiteral(
			"`define PACK(\\\n"
			"  a, b) {a, b}\n"
			"`ifdef PACK\n"
			"module kept;\nendmodule\n"
			"`endif\n");
		const QVector<MacroDecl> macros = scanMacros(text);
		QCOMPARE(macros.size(), 1);
		QCOMPARE(macros.at(0).name, QStringLiteral("PACK"));
		QVERIFY(macros.at(0).functionLike);
		QCOMPARE(macros.at(0).parameters, QStringLiteral("a, b"));
		QCOMPARE(macros.at(0).value, QStringLiteral("{a, b}"));
		QCOMPARE(macros.at(0).endLine, 1);
	}

	void selectsDeclarationFromReferenceLine() {
		const QString text = QStringLiteral(
			"module a;\n"
			"  logic shared;\n"
			"endmodule\n"
			"module b;\n"
			"  logic shared;\n"
			"endmodule\n");
		const SymbolLocation inB = resolveLocalSymbol(text, QStringLiteral("shared"), false, 4);
		QVERIFY(inB.found());
		QCOMPARE(inB.line, 4);
		const SymbolLocation inA = resolveLocalSymbol(text, QStringLiteral("shared"), false, 1);
		QVERIFY(inA.found());
		QCOMPARE(inA.line, 1);
	}

	void selectsExactIdentifierOnSharedDeclarationLine() {
		// 同一行声明两个前缀相关的名字时，列必须落在查的那个名字自己身上。
		const QString text = QStringLiteral(
			"module pfx (\n"
			"  input logic clk_en, clk\n"
			");\n"
			"  logic [1:0] din_vld, din;\n"
			"  assign x = clk & din;\n"
			"endmodule\n");
		const SymbolLocation clk = resolveLocalSymbol(text, QStringLiteral("clk"), false, 4);
		QVERIFY(clk.found());
		QCOMPARE(clk.line, 1);
		QCOMPARE(clk.column, 22);
		const SymbolLocation din = resolveLocalSymbol(text, QStringLiteral("din"), false, 4);
		QVERIFY(din.found());
		QCOMPARE(din.line, 3);
		QCOMPARE(din.column, 23);
		// 同行只有前缀名时不返回它的下标，而是判定「这一行没有这个名字」。
		QCOMPARE(indexOfIdentifier(QStringLiteral("  logic din_vld, din;"),
			QStringLiteral("din")), 17);
		QCOMPARE(indexOfIdentifier(QStringLiteral("  logic din_vld;"),
			QStringLiteral("din")), -1);
		QCOMPARE(indexOfIdentifier(QStringLiteral("  logic din_vld;"),
			QStringLiteral("dout")), -1);
	}

	void unknownSymbolIsNotFound() {
		QVERIFY(!resolveLocalSymbol(kDesign, QStringLiteral("not_there"), false, 6).found());
		QVERIFY(!resolveLocalSymbol(kDesign, QString(), false, 6).found());
	}
};

QTEST_MAIN(TestHdlSymbols)
#include "tst_hdl_symbols.moc"
