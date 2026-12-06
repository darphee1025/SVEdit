#include "analysis/SignalNavigation.h"

#include <QStringList>
#include <QtTest>

using svedit::analysis::SignalStep;
using svedit::analysis::SignalStepKind;
using svedit::analysis::findPortDefinition;
using svedit::analysis::portDeclarationCandidates;
using svedit::analysis::signalCycleSteps;

class TestSignalNavigation : public QObject {
	Q_OBJECT

private slots:
	void portDefinitionPrefersDirectionLine() {
		const QString ansi = QStringLiteral(
			"module m (\n"
			"  input logic a,\n"
			"  b,\n"
			"  output logic c\n"
			");\n"
			"endmodule\n");
		const auto a = findPortDefinition(ansi, QStringLiteral("a"), 0);
		QVERIFY(a.found);
		QCOMPARE(a.line, 1);
		const auto b = findPortDefinition(ansi, QStringLiteral("b"), 0);
		QVERIFY(b.found);
		QCOMPARE(b.line, 1);
		const auto c = findPortDefinition(ansi, QStringLiteral("c"), 0);
		QVERIFY(c.found);
		QCOMPARE(c.line, 3);

		const QString nonAnsi = QStringLiteral(
			"module m (a, b);\n"
			"  input a;\n"
			"  output b;\n"
			"endmodule\n");
		QCOMPARE(findPortDefinition(nonAnsi, QStringLiteral("a"), 0).line, 1);
		QCOMPARE(findPortDefinition(nonAnsi, QStringLiteral("b"), 0).line, 2);

		const QString oneLine = QStringLiteral(
			"module m (input logic a, output logic b);\nendmodule\n");
		QCOMPARE(findPortDefinition(oneLine, QStringLiteral("a"), 0).line, 0);
		QCOMPARE(findPortDefinition(oneLine, QStringLiteral("b"), 0).line, 0);
	}

	void portDefinitionUsesParsedPortLine() {
		// 解析器给出端口声明行时直接用它，不再「在带方向关键字的行里挑离光标最近的」。
		const QString text = QStringLiteral(
			"module m #(\n"
			"  parameter int W = 4\n"
			") (\n"
			"  input  logic [W-1:0] din,\n"
			"  output logic         dout\n"
			");\n"
			"  logic [W-1:0] din;\n"  // 脏代码：同名重复声明，比真声明更靠近光标
			"  assign dout = din;\n"
			"endmodule\n");
		const auto fromBottom = findPortDefinition(text, QStringLiteral("din"), 8);
		QVERIFY(fromBottom.found);
		QCOMPARE(fromBottom.line, 3);
		QCOMPARE(fromBottom.column, 23);
		const auto fromTop = findPortDefinition(text, QStringLiteral("din"), 0);
		QCOMPARE(fromTop.line, 3);
		// 非 ANSI 与跨行方向声明仍走文本扫描（解析行上没有方向关键字）。
		const QString nonAnsi = QStringLiteral(
			"module n (a, b);\n"
			"  input a;\n"
			"  output b;\n"
			"endmodule\n");
		QCOMPARE(findPortDefinition(nonAnsi, QStringLiteral("a"), 0).line, 1);
	}

	void cycleOrdersDefinitionAssignmentsThenUses() {
		const QString text = QStringLiteral(
			"module m;\n"
			"  logic clk;\n"
			"  logic [7:0] data;\n"
			"  logic [7:0] q;\n"
			"  assign data = q + 8'd1;\n"
			"  always_ff @(posedge clk) begin\n"
			"    data <= q;\n"
			"  end\n"
			"  assign out = data;\n"
			"endmodule\n");
		const QVector<SignalStep> steps = signalCycleSteps(text, QStringLiteral("data"), 3);
		QVERIFY(steps.size() >= 4);
		QVERIFY(steps.at(0).kind == SignalStepKind::Definition);
		QCOMPARE(steps.at(0).line, 2);
		QVERIFY(steps.at(1).kind == SignalStepKind::Assignment);
		QCOMPARE(steps.at(1).line, 4);
		QVERIFY(steps.at(2).kind == SignalStepKind::Assignment);
		QCOMPARE(steps.at(2).line, 6);
		QVERIFY(steps.at(3).kind == SignalStepKind::Use);
		QCOMPARE(steps.at(3).line, 8);
	}

	void cycleListsEachUseOnSameLine() {
		const QString text = QStringLiteral(
			"module m;\n"
			"  logic data;\n"
			"  logic y;\n"
			"  assign y = data + data;\n"
			"endmodule\n");
		const QVector<SignalStep> steps = signalCycleSteps(text, QStringLiteral("data"), 1);
		QCOMPARE(steps.size(), 3); // 定义 + 同一行两处使用
		QVERIFY(steps.at(0).kind == SignalStepKind::Definition);
		QVERIFY(steps.at(1).kind == SignalStepKind::Use);
		QVERIFY(steps.at(2).kind == SignalStepKind::Use);
		QVERIFY(steps.at(1).column < steps.at(2).column);
	}

	void parameterCycleHasUsesButNoAssignments() {
		const QString text = QStringLiteral(
			"module m #(\n"
			"  parameter int WIDTH = 8\n"
			") (\n"
			"  input logic [WIDTH-1:0] a,\n"
			"  output logic [WIDTH-1:0] y\n"
			");\n"
			"  logic [WIDTH-1:0] tmp;\n"
			"  assign tmp = a;\n"
			"endmodule\n");
		const QVector<SignalStep> steps = signalCycleSteps(text, QStringLiteral("WIDTH"), 0);
		QVERIFY(steps.size() >= 3);
		QVERIFY(steps.at(0).kind == SignalStepKind::Definition);
		QCOMPARE(steps.at(0).line, 1);
		for (int i = 1; i < steps.size(); ++i) {
			QVERIFY2(steps.at(i).kind != SignalStepKind::Assignment,
				"参数不应产生运行时赋值步骤");
		}
		QVERIFY(steps.at(1).kind == SignalStepKind::Use);
	}

	void portCycleSkipsHeaderAndListsAssignments() {
		const QString text = QStringLiteral(
			"module m (\n"
			"  input logic clk,\n"
			"  output logic [3:0] q\n"
			");\n"
			"  assign q = 4'd0;\n"
			"  assign y = q;\n"
			"endmodule\n");
		const QVector<SignalStep> steps = signalCycleSteps(text, QStringLiteral("q"), 0);
		QVERIFY(steps.size() >= 3);
		QVERIFY(steps.at(0).kind == SignalStepKind::Definition);
		QCOMPARE(steps.at(0).line, 2);
		QVERIFY(steps.at(1).kind == SignalStepKind::Assignment);
		QCOMPARE(steps.at(1).line, 4);
		QVERIFY(steps.at(2).kind == SignalStepKind::Use);
		QCOMPARE(steps.at(2).line, 5);
	}

	void nonAnsiPortHeaderIsNotACycleUse() {
		const QString text = QStringLiteral(
			"module m (a);\n"
			"  input a;\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QVector<SignalStep> steps = signalCycleSteps(text, QStringLiteral("a"), 0);
		QCOMPARE(steps.size(), 2);
		QVERIFY(steps.at(0).kind == SignalStepKind::Definition);
		QCOMPARE(steps.at(0).line, 1);
		QVERIFY(steps.at(1).kind == SignalStepKind::Use);
		QCOMPARE(steps.at(1).line, 2);
	}

	void portCandidatesCoverHeaderAndDirectionLine() {
		// 非 ANSI：端口表行（line16 类）与体内 `input foo;` 行（line36 类）各算一个候选，
		// 供「反复按跳转到定义」在两者之间循环。
		const QString text = QStringLiteral(
			"module m (\n"
			"  a,\n"
			"  b\n"
			");\n"
			"  input a;\n"
			"  output b;\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QVector<SignalStep> a = portDeclarationCandidates(text, QStringLiteral("a"), 0);
		QCOMPARE(a.size(), 2);
		QCOMPARE(a.at(0).line, 1);
		QCOMPARE(a.at(1).line, 4);
		QVERIFY(a.at(0).kind == SignalStepKind::Definition);
		QVERIFY(a.at(1).kind == SignalStepKind::Definition);
		QVERIFY(a.at(0).column >= 0);
		QCOMPARE(a.at(0).length, 1);
		const QVector<SignalStep> b = portDeclarationCandidates(text, QStringLiteral("b"), 6);
		QCOMPARE(b.size(), 2);
		QCOMPARE(b.at(0).line, 2);
		QCOMPARE(b.at(1).line, 5);
	}

	void portCandidatesSingleForAnsiHeader() {
		const QString text = QStringLiteral(
			"module m (\n"
			"  input  logic a,\n"
			"  output logic b\n"
			");\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QVector<SignalStep> a = portDeclarationCandidates(text, QStringLiteral("a"), 3);
		QCOMPARE(a.size(), 1);
		QCOMPARE(a.at(0).line, 1);
		const QVector<SignalStep> b = portDeclarationCandidates(text, QStringLiteral("b"), 0);
		QCOMPARE(b.size(), 1);
		QCOMPARE(b.at(0).line, 2);
	}

	void portCandidatesIgnoreInstanceConnectionsAndBodyDeclarations() {
		// `.input(sig)` 是实例连接、裸 `logic sig;` 是体内声明：都不是端口声明候选。
		const QString text = QStringLiteral(
			"module m (\n"
			"  a\n"
			");\n"
			"  input a;\n"
			"  logic a_n;\n"
			"  sub u_sub (\n"
			"    .input(a)\n"
			"  );\n"
			"endmodule\n");
		const QVector<SignalStep> a = portDeclarationCandidates(text, QStringLiteral("a"), 0);
		QCOMPARE(a.size(), 2);
		QCOMPARE(a.at(0).line, 1);
		QCOMPARE(a.at(1).line, 3);
	}

	void portCandidatesEmptyForUnknownPort() {
		const QString text = QStringLiteral("module m (\n  a\n);\n  input a;\nendmodule\n");
		QVERIFY(portDeclarationCandidates(text, QStringLiteral("zz"), 0).isEmpty());
		QVERIFY(portDeclarationCandidates(text, QString(), 0).isEmpty());
	}

	void portCycleStartsAtInputOutputDeclaration() {
		const QString text = QStringLiteral(
			"module m (\n"
			"  input logic a\n"
			");\n"
			"  logic y;\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QVector<SignalStep> steps = signalCycleSteps(text, QStringLiteral("a"), 0);
		QVERIFY(!steps.isEmpty());
		QVERIFY(steps.at(0).kind == SignalStepKind::Definition);
		QCOMPARE(steps.at(0).line, 1);
		QVERIFY(steps.size() >= 2);
		QVERIFY(steps.at(1).kind == SignalStepKind::Use);
	}
};

QTEST_MAIN(TestSignalNavigation)
#include "tst_signal_navigation.moc"
