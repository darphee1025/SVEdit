// verilog-mode AUTO 验收：AUTOARG/AUTOINPUT/AUTOOUTPUT/AUTOWIRE/AUTOREG/
// AUTOINST/AUTOINSTPARAM、Local Variables 库路径、幂等与删除。
#include "auto/VerilogAuto.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;
using namespace svedit::auto_;

namespace {

QString writeFile(const QString &path, const QByteArray &content) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return QString();
	file.write(content);
	return path;
}

int countOccurrences(const QString &text, const QString &needle) {
	return text.count(needle);
}

} // namespace

class TestVerilogAuto : public QObject {
	Q_OBJECT

private slots:
	void parsesLocalVariablesBlock() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = dir.filePath(QStringLiteral("rtl/main.sv"));
		const QString text = QStringLiteral(
			"module main; endmodule\n"
			"// Local Variables:\n"
			"// verilog-library-directories:(\".\" \"subdir\" \"subdir2\")\n"
			"// verilog-library-files:(\"tech/cells.v\")\n"
			"// verilog-library-extensions:(\".v\" \".sv\")\n"
			"// End:\n");
		const LocalVariables variables = parseLocalVariables(text, file);
		QVERIFY(variables.found);
		QVERIFY(variables.directories.contains(dir.filePath(QStringLiteral("rtl"))));
		QVERIFY(variables.directories.contains(dir.filePath(QStringLiteral("rtl/subdir"))));
		QVERIFY(variables.directories.contains(dir.filePath(QStringLiteral("rtl/subdir2"))));
		QVERIFY(variables.files.contains(dir.filePath(QStringLiteral("rtl/tech/cells.v"))));
		QCOMPARE(variables.extensions, QStringList({ QStringLiteral(".v"), QStringLiteral(".sv") }));
	}

	void expandsInstAndBodyDeclarations() {
		const QString input = QStringLiteral(
			"module child (input [7:0] i, output [7:0] o, inout pad);\n"
			"endmodule\n"
			"\n"
			"module top (/*AUTOARG*/);\n"
			"  /*AUTOINPUT*/\n"
			"  /*AUTOOUTPUT*/\n"
			"  /*AUTOWIRE*/\n"
			"  /*AUTOREG*/\n"
			"  child u_child (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY(expanded.text.contains(QStringLiteral(".o (o[7:0])")));
		QVERIFY(expanded.text.contains(QStringLiteral(".pad (pad)")));
		QVERIFY(expanded.text.contains(QStringLiteral(".i (i[7:0])")));
		QVERIFY(expanded.text.contains(QStringLiteral("input [7:0] i;")));
		QVERIFY(expanded.text.contains(QStringLiteral("output [7:0] o;")));
		QVERIFY(expanded.text.contains(QStringLiteral("wire pad;")));
		QVERIFY(expanded.text.contains(QStringLiteral("// To u_child of child")));
		QVERIFY(expanded.text.contains(QStringLiteral("// From u_child of child")));
		// AUTOARG：输出在前、输入在后，引用 AUTOINPUT/AUTOOUTPUT 生成的端口。
		const int outputs = expanded.text.indexOf(QStringLiteral("// Outputs"));
		const int inputs = expanded.text.indexOf(QStringLiteral("// Inputs"));
		QVERIFY(outputs > 0 && inputs > outputs);
		const QString argPart = expanded.text.mid(outputs, inputs - outputs);
		QVERIFY2(argPart.contains(QStringLiteral("\n    o,")), qPrintable(argPart));
		QVERIFY2(!argPart.contains(QStringLiteral("\n    i")), qPrintable(argPart));
		QVERIFY(expanded.declarations >= 3);
		QCOMPARE(expanded.connections, 3);
		QVERIFY(expanded.expanded >= 5);

		const AutoResult again = expandAuto(expanded.text, QString());
		QCOMPARE(again.text, expanded.text);
		QCOMPARE(again.removed, 5);

		AutoResult deleted = deleteAuto(expanded.text);
		QVERIFY(deleted.removed >= 5);
		QVERIFY(!deleted.text.contains(QStringLiteral("// Beginning of automatic")));
		QVERIFY(deleted.text.contains(QStringLiteral("/*AUTOARG*/")));
		QVERIFY(deleted.text.contains(QStringLiteral("/*AUTOINST*/")));
		const AutoResult restored = expandAuto(deleted.text, QString());
		QCOMPARE(restored.text, expanded.text);
	}

	void explicitPinsAndParametersAreSkipped() {
		const QString input = QStringLiteral(
			"module child #(parameter W = 8, parameter D = 4)\n"
			"  (input [W-1:0] i, output [W-1:0] o);\n"
			"endmodule\n"
			"\n"
			"module top;\n"
			"  child #(/*AUTOINSTPARAM*/) u_child (.o(my_o), /*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY(expanded.text.contains(QStringLiteral(".W (W)")));
		QVERIFY(expanded.text.contains(QStringLiteral(".D (D)")));
		QVERIFY(expanded.text.contains(QStringLiteral(".i (i[W-1:0])")));
		QVERIFY(expanded.text.contains(QStringLiteral(".o(my_o)")));
		QVERIFY2(!expanded.text.contains(QStringLiteral(".o (o")), qPrintable(expanded.text));
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".W (W)")), 1);
		const AutoResult again = expandAuto(expanded.text, QString());
		QCOMPARE(again.text, expanded.text);
	}

	void resolvesModulesFromLocalVariables() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString rtl = dir.filePath(QStringLiteral("rtl"));
		writeFile(rtl + QStringLiteral("/lib/child.v"), QByteArray(
			"module child (input [3:0] ci, output [3:0] co);\nendmodule\n"));
		writeFile(rtl + QStringLiteral("/tech/blackbox.v"), QByteArray(
			"module bb (input bi, output bo);\nendmodule\n"));
		const QString input = QStringLiteral(
			"module top (/*AUTOARG*/);\n"
			"  /*AUTOINPUT*/\n"
			"  /*AUTOOUTPUT*/\n"
			"  child u_child (/*AUTOINST*/);\n"
			"  bb u_bb (/*AUTOINST*/);\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-library-directories:(\"lib\")\n"
			"// verilog-library-files:(\"tech/blackbox.v\")\n"
			"// End:\n");
		const AutoResult expanded = expandAuto(input, rtl + QStringLiteral("/top.sv"));
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY(expanded.text.contains(QStringLiteral(".ci (ci[3:0])")));
		QVERIFY(expanded.text.contains(QStringLiteral(".co (co[3:0])")));
		QVERIFY(expanded.text.contains(QStringLiteral(".bi (bi)")));
		QVERIFY(expanded.text.contains(QStringLiteral(".bo (bo)")));
	}

	void usesProjectResolverWhenNotInLibrary() {
		const QString input = QStringLiteral(
			"module top;\n"
			"  ext u_ext (/*AUTOINST*/);\n"
			"endmodule\n");
		const ModuleResolver resolver = [](const QString &name, ModuleInfo *info) {
			if (name != QLatin1String("ext"))
				return false;
			info->name = name;
			info->file = QStringLiteral("/proj/ext.sv");
			info->ports.append({ QStringLiteral("a"), QStringLiteral("input"),
				QString(), QStringLiteral("[1:0]") });
			info->ports.append({ QStringLiteral("b"), QStringLiteral("output"),
				QString(), QString() });
			return true;
		};
		const AutoResult expanded = expandAuto(input, QString(), resolver);
		QVERIFY(expanded.text.contains(QStringLiteral(".b (b)")));
		QVERIFY(expanded.text.contains(QStringLiteral(".a (a[1:0])")));
	}

	// 子模块端口集合按项目宏选分支：与大纲/索引/模块图同一口径，
	// 不能把未激活分支的端口生成到 AUTOINST 里。
	void autoInstUsesProjectMacrosForChildPorts() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/lib/child.v"), QByteArray(
			"module child (\n"
			"`ifdef SIM\n"
			"  input sim_a, output sim_o\n"
			"`else\n"
			"  input hw_a, output hw_o\n"
			"`endif\n"
			");\n"
			"endmodule\n"));
		const QString input = QStringLiteral(
			"module top;\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-library-directories:(\"lib\")\n"
			"// End:\n");
		AutoProjectContext project;
		project.macros.insert(QStringLiteral("SIM"), QStringLiteral("1"));
		const AutoResult sim = expandAuto(input, root + QStringLiteral("/top.v"), {}, project);
		QVERIFY2(sim.text.contains(QStringLiteral(".sim_a (sim_a)")), qPrintable(sim.text));
		QVERIFY2(!sim.text.contains(QStringLiteral("hw_a")), qPrintable(sim.text));
		const AutoResult hw = expandAuto(input, root + QStringLiteral("/top.v"));
		QVERIFY2(hw.text.contains(QStringLiteral(".hw_a (hw_a)")), qPrintable(hw.text));
		QVERIFY2(!hw.text.contains(QStringLiteral("sim_a")), qPrintable(hw.text));
	}

	void inputFilterLimitsGeneratedDeclarations() {
		const QString input = QStringLiteral(
			"module child (input a, input b, output o);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOINPUT(\"^a$\")*/\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		const int begin = expanded.text.indexOf(QStringLiteral("// Beginning of automatic AUTOINPUT"));
		const int end = expanded.text.indexOf(QStringLiteral("// End of automatics"), begin);
		QVERIFY(begin >= 0 && end > begin);
		const QString block = expanded.text.mid(begin, end - begin);
		QVERIFY2(block.contains(QStringLiteral("input a;")), qPrintable(block));
		QVERIFY2(!block.contains(QStringLiteral("input b;")), qPrintable(block));
	}


	void autoRegDeclaresUndeclaredBodyOutput() {
		const QString input = QStringLiteral(
			"module top (o, i);\n"
			"  output o;\n"
			"  input i;\n"
			"  /*AUTOREG*/\n"
			"  always @* o = i;\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("reg o;")), qPrintable(expanded.text));
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral("reg o;")), 1);
	}

	void autoRegSkipsAnsiOutput() {
		const QString input = QStringLiteral(
			"module top (output o, input i);\n"
			"  /*AUTOREG*/\n"
			"  always_comb o = i;\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(!expanded.text.contains(QStringLiteral("reg o;")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("// Beginning of automatic AUTOARG")),
			qPrintable(expanded.text));
	}

	void autoWireOnlyDeclaresSubmoduleOutputs() {
		const QString input = QStringLiteral(
			"module child (input [3:0] i, output [3:0] o);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOWIRE*/\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("wire [3:0] o;")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("wire [3:0] i;")),
			qPrintable(expanded.text));
	}

	void autoInstRegexCanContainAsterisk() {
		const QString input = QStringLiteral(
			"module child (input a, output o1, output o2);\n"
			"endmodule\n"
			"module top;\n"
			"  child u (/*AUTOINST(\"^o.*\")*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".o1 (o1)")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".o2 (o2)")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral(".a (a)")), qPrintable(expanded.text));
		const AutoResult again = expandAuto(expanded.text, QString());
		QCOMPARE(again.text, expanded.text);
	}


	void exampleProjectExpandsAllAutoKinds() {
		const QString path = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR)
			+ QStringLiteral("/verilog_auto/rtl/auto_top.sv");
		QFile file(path);
		QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(path));
		const QString input = QString::fromUtf8(file.readAll());
		file.close();
		const AutoResult expanded = expandAuto(input, path);
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY2(expanded.text.contains(QStringLiteral(".WIDTH (WIDTH)")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".din (din[WIDTH-1:0])")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".dout (dout[WIDTH-1:0])")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".pad (pad)")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("input [WIDTH-1:0] din;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("output [WIDTH-1:0] dout;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("wire pad;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("reg done;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("done,")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("dout,")), qPrintable(expanded.text));
		const AutoResult again = expandAuto(expanded.text, path);
		QCOMPARE(again.text, expanded.text);
	}


	void refreshesLegacyVerilogModeOutputWithoutDuplicates() {
		const QString input = QStringLiteral(
			"module child (input a, output b, output [3:0] c);\n"
			"endmodule\n"
			"module top (\n"
			"  /*AUTOARG*/\n"
			"  // Outputs\n"
			"  b,\n"
			"  c,\n"
			"  // Inputs\n"
			"  a\n"
			");\n"
			"  child u (/*AUTOINST*/\n"
			"           // Outputs\n"
			"           .b(b),\n"
			"           .c(c[3:0]),\n"
			"           // Inputs\n"
			"           .a(a));\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".b (b)")), 1);
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".c (c[3:0])")), 1);
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".a (a)")), 1);
		const AutoResult again = expandAuto(expanded.text, QString());
		QCOMPARE(again.text, expanded.text);
		const AutoResult deleted = deleteAuto(expanded.text);
		QVERIFY(!deleted.text.contains(QStringLiteral(".b (b)")));
		QVERIFY(!deleted.text.contains(QStringLiteral(".c (c[3:0])")));
		QVERIFY(!deleted.text.contains(QStringLiteral(".a (a)")));
		QVERIFY(deleted.text.contains(QStringLiteral("/*AUTOARG*/")));
		QVERIFY(deleted.text.contains(QStringLiteral("/*AUTOINST*/")));
		const AutoResult restored = expandAuto(deleted.text, QString());
		QCOMPARE(restored.text, expanded.text);
	}

	void explicitPinsBeforeAutoinstArePreserved() {
		const QString input = QStringLiteral(
			"module child (input a, output b);\n"
			"endmodule\n"
			"module top;\n"
			"  child u (.a(my_a), /*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".a(my_a)")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".b (b)")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral(".a (a)")), qPrintable(expanded.text));
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".a(")), 1);
	}

	void removesDanglingCommaWhenNoPortsAreGenerated() {
		const QString input = QStringLiteral(
			"module top (a, /*AUTOARG*/);\n"
			"  input a;\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("a /*AUTOARG*/")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("a, /*AUTOARG*/")),
			qPrintable(expanded.text));
	}


	void autoTemplateMapsNamesAndBusSlices() {
		const QString input = QStringLiteral(
			"module child (input [3:0] a, output [3:0] b, output c);\n"
			"endmodule\n"
			"module top;\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .a (my_a[]),\n"
			"       .b (my_b[]),\n"
			"       .c (my_c),\n"
			"       ); */\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY2(expanded.text.contains(QStringLiteral(".a (my_a[3:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".b (my_b[3:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".c (my_c)")), qPrintable(expanded.text));
		const AutoResult again = expandAuto(expanded.text, QString());
		QCOMPARE(again.text, expanded.text);
	}

	void autoTemplateDrivesDeclarationInference() {
		const QString input = QStringLiteral(
			"module child (input [3:0] a, output [3:0] b, output c);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOINPUT*/\n"
			"  /*AUTOOUTPUT*/\n"
			"  /*AUTOWIRE*/\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .a (my_a[]),\n"
			"       .b (my_b[]),\n"
			"       .c (my_c),\n"
			"       ); */\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("input [3:0] my_a;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("output [3:0] my_b;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("output my_c;")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("wire my_b;")), qPrintable(expanded.text));
	}

	void autoTemplateAtAndCustomRegex() {
		const QString input = QStringLiteral(
			"module child (input [3:0] din, input [3:0] dout);\n"
			"endmodule\n"
			"module top;\n"
			"  /* child AUTO_TEMPLATE \"_\\([a-z]+\\)\" (\n"
			"       .din (din_@[]),\n"
			"       .dout (dout_@[]),\n"
			"       ); */\n"
			"  child u_foo (/*AUTOINST*/);\n"
			"  child u_bar (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY2(expanded.text.contains(QStringLiteral(".din (din_foo[3:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".dout (dout_foo[3:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".din (din_bar[3:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".dout (dout_bar[3:0])")), qPrintable(expanded.text));
	}

	void autoTemplateRegexPortsAndBackrefs() {
		const QString input = QStringLiteral(
			"module child (input [3:0] req0_l, output [3:0] req1_l);\n"
			"endmodule\n"
			"module top;\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .req\\([0-9]+\\)_l (req_jtag_\\1[]),\n"
			"       ); */\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".req0_l (req_jtag_0[3:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".req1_l (req_jtag_1[3:0])")), qPrintable(expanded.text));
	}

	void autoTemplateHonorsNoHookup() {
		const QString input = QStringLiteral(
			"module child (output [3:0] b);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOWIRE*/\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .b (external_b[]), //AUTONOHOOKUP\n"
			"       ); */\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".b (external_b[3:0])")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("wire external_b;")), qPrintable(expanded.text));
	}

	void autoTemplateAppliesToMultipleModules() {
		const QString input = QStringLiteral(
			"module childA (input [1:0] a, output [1:0] b);\n"
			"endmodule\n"
			"module childB (input [1:0] a, output [1:0] b);\n"
			"endmodule\n"
			"module top;\n"
			"  /* childA AUTO_TEMPLATE\n"
			"     childB AUTO_TEMPLATE (\n"
			"       .a (common[]),\n"
			"       );\n"
			"  */\n"
			"  childA ua (/*AUTOINST*/);\n"
			"  childB ub (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".a (common[1:0])")), 2);
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".b (b[1:0])")), 2);
	}

	void autoTemplateUsesNearestAboveAndFallsBackBelow() {
		const QString input = QStringLiteral(
			"module child (input [1:0] a);\n"
			"endmodule\n"
			"module top;\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .a (first[]),\n"
			"       ); */\n"
			"  child u1 (/*AUTOINST*/);\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .a (second[]),\n"
			"       ); */\n"
			"  child u2 (/*AUTOINST*/);\n"
			"  child u3 (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".a (first[1:0])")), qPrintable(expanded.text));
		QCOMPARE(countOccurrences(expanded.text, QStringLiteral(".a (second[1:0])")), 2);

		const QString belowInput = QStringLiteral(
			"module child (input [1:0] a);\n"
			"endmodule\n"
			"module top;\n"
			"  child u (/*AUTOINST*/);\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .a (below[]),\n"
			"       ); */\n"
			"endmodule\n");
		const AutoResult below = expandAuto(belowInput, QString());
		QVERIFY2(below.text.contains(QStringLiteral(".a (below[1:0])")), qPrintable(below.text));
	}


	void autoTemplateLispFallsBackToSameName() {
		const QString input = QStringLiteral(
			"module child (input [1:0] a);\n"
			"endmodule\n"
			"module top;\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .a (sig[@\"(% (+ 1 @) 4)\"]),\n"
			"       ); */\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".a (a[1:0])")), qPrintable(expanded.text));
		QVERIFY2(!expanded.warnings.isEmpty(), "Lisp 模板应给出告警");
		QVERIFY2(expanded.warnings.join('\n').contains(QStringLiteral("Lisp")),
			qPrintable(expanded.warnings.join('\n')));
	}

	void autoTemplateDoesNotLeakAcrossModules() {
		const QString input = QStringLiteral(
			"module child (input [1:0] a);\n"
			"endmodule\n"
			"module top1;\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .a (wrong[]),\n"
			"       ); */\n"
			"endmodule\n"
			"module top2;\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".a (a[1:0])")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral(".a (wrong[1:0])")), qPrintable(expanded.text));
	}


	void autoRegInputDeclaresUndeclaredInputs() {
		const QString input = QStringLiteral(
			"module child (input a, input [3:0] b, inout io);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOREGINPUT*/\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("reg a;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("reg [3:0] b;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("reg io;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("// To u of child")), qPrintable(expanded.text));
	}

	void autoSenseBuildsSortedInputList() {
		const QString input = QStringLiteral(
			"module top (input a, input b, input c, output reg y, output reg z);\n"
			"  always @(/*AS*/) begin\n"
			"    y = a | b;\n"
			"    z = c & a;\n"
			"  end\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("always @(/*AS*/a or b or c)")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral(" or y")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral(" or z")), qPrintable(expanded.text));
	}

	void autoSenseKeepsExplicitSensitivity() {
		const QString input = QStringLiteral(
			"module top (input clk, input a, output reg y);\n"
			"  always @(posedge clk or /*AS*/) begin\n"
			"    y <= a;\n"
			"  end\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("posedge clk or /*AS*/a")),
			qPrintable(expanded.text));
	}

	void autoTieoffTiesOnlyUndrivenOutputs() {
		const QString input = QStringLiteral(
			"module top (output [3:0] a, output b, output c);\n"
			"  assign b = 1'b1;\n"
			"  /*AUTOTIEOFF*/\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("wire [3:0] a = 4'h0;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("wire c = 1'h0;")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("wire b =")), qPrintable(expanded.text));
	}

	void autoResetSkipsManualResetSignals() {
		const QString input = QStringLiteral(
			"module top (input clk, input rst_n, input [3:0] d,\n"
			"            output reg [3:0] q, output reg v);\n"
			"  always @(posedge clk or negedge rst_n) begin\n"
			"    if (!rst_n) begin\n"
			"      v <= 1'b0;\n"
			"      /*AUTORESET*/\n"
			"    end else begin\n"
			"      q <= d;\n"
			"      v <= 1'b1;\n"
			"    end\n"
			"  end\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("q <= 4'h0;")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("v <= 1'h0;")),
			qPrintable(expanded.text));
	}

	void autoInoutDeclaresUnusedSubmoduleInouts() {
		const QString input = QStringLiteral(
			"module child (inout [1:0] io, input a, output b);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOINOUT*/\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("inout [1:0] io;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("// To/From u of child")),
			qPrintable(expanded.text));
	}

	void autoInoutModuleCopiesPorts() {
		const QString input = QStringLiteral(
			"module source (input [1:0] i, output logic [1:0] o,\n"
			"               inout io, output reg r);\n"
			"endmodule\n"
			"module shell;\n"
			"  /*AUTOINOUTMODULE(\"source\")*/\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("output logic [1:0] o;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("output r;")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("output reg r;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("inout io;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("input [1:0] i;")),
			qPrintable(expanded.text));
	}

	void autoInoutParamCopiesParameters() {
		const QString input = QStringLiteral(
			"module source #(parameter W = 8, parameter D = 4, localparam L = 1) ();\n"
			"endmodule\n"
			"module shell;\n"
			"  /*AUTOINOUTPARAM(\"source\")*/\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("parameter W;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("parameter D;")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("parameter L")), qPrintable(expanded.text));
	}

	void autoOutputEveryDeclaresInternalSignals() {
		const QString input = QStringLiteral(
			"module top (output o, input i);\n"
			"  wire tempa;\n"
			"  logic [1:0] tempb;\n"
			"  assign tempa = i;\n"
			"  /*AUTOOUTPUTEVERY*/\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("output tempa;")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("output [1:0] tempb;")),
			qPrintable(expanded.text));
	}

	void autoUnusedListsUnconnectedInputs() {
		const QString input = QStringLiteral(
			"module child (input used, output o);\n"
			"endmodule\n"
			"module top (input used, input unused_a, inout unused_io);\n"
			"  /*AUTOUNUSED*/\n"
			"  child u (.used(used), /*AUTOINST*/);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("unused_a,")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("unused_io,")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("\n  used,")), qPrintable(expanded.text));
	}

	void autoUndefCollectsAndFiltersDefines() {
		const QString input = QStringLiteral(
			"`define A\n"
			"`define B\n"
			"`undef B\n"
			"module top;\n"
			"  /*AUTOUNDEF*/\n"
			"endmodule\n"
			"`define C\n"
			"module top2;\n"
			"  /*AUTOUNDEF(\"^C\")*/\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		const int firstBegin = expanded.text.indexOf(
			QStringLiteral("// Beginning of automatic AUTOUNDEF"));
		const int firstEnd = expanded.text.indexOf(QStringLiteral("// End of automatics"),
			firstBegin);
		QVERIFY(firstBegin >= 0 && firstEnd > firstBegin);
		const QString firstBlock = expanded.text.mid(firstBegin, firstEnd - firstBegin);
		QVERIFY2(firstBlock.contains(QStringLiteral("`undef A")), qPrintable(firstBlock));
		QVERIFY2(!firstBlock.contains(QStringLiteral("`undef B")), qPrintable(firstBlock));
		const int secondBegin = expanded.text.indexOf(
			QStringLiteral("// Beginning of automatic AUTOUNDEF"), firstEnd);
		const int secondEnd = expanded.text.indexOf(QStringLiteral("// End of automatics"),
			secondBegin);
		QVERIFY(secondBegin >= 0 && secondEnd > secondBegin);
		const QString secondBlock = expanded.text.mid(secondBegin, secondEnd - secondBegin);
		QVERIFY2(secondBlock.contains(QStringLiteral("`undef C")), qPrintable(secondBlock));
	}


	void autoInstStarAddsTemplateOverridesAndWires() {
		const QString input = QStringLiteral(
			"module child (input a, input [3:0] b, output [3:0] c);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOWIRE*/\n"
			"  /* child AUTO_TEMPLATE (\n"
			"       .b (bb[]),\n"
			"       ); */\n"
			"  child u (.*, .a(my_a));\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".*")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".a(my_a)")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".b (bb[3:0])")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("// Templated")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("wire [3:0] c;")),
			qPrintable(expanded.text));
		const AutoResult again = expandAuto(expanded.text, QString());
		QCOMPARE(again.text, expanded.text);
		const AutoResult deleted = deleteAuto(expanded.text);
		QVERIFY(!deleted.text.contains(QStringLiteral("// Beginning of automatic AUTOINSTSTAR")));
		QVERIFY(deleted.text.contains(QStringLiteral(".*")));
		QVERIFY(deleted.text.contains(QStringLiteral(".a(my_a)")));
	}


	void autoInjectAddsMarkersAndThenExpands() {
		const QString input = QStringLiteral(
			"module child (input i, input j, output o);\n"
			"endmodule\n"
			"module top (i, o);\n"
			"  input i;\n"
			"  input j;\n"
			"  output o;\n"
			"  always @(i or j) o = i | j;\n"
			"  child u (\n"
			"    .j(j),\n"
			"    .i(i)\n"
			"  );\n"
			"endmodule\n");
		const InjectResult injected = injectAuto(input, QString());
		QVERIFY(injected.changed);
		QCOMPARE(injected.argMarkers, 1);
		QCOMPARE(injected.senseMarkers, 1);
		QCOMPARE(injected.instMarkers, 1);
		QVERIFY2(injected.text.contains(QStringLiteral("AUTOARG")), qPrintable(injected.text));
		QVERIFY2(injected.text.contains(QStringLiteral("/*AS*/")), qPrintable(injected.text));
		QVERIFY2(injected.text.contains(QStringLiteral("/*AUTOINST*/")), qPrintable(injected.text));
		QVERIFY2(!injected.text.contains(QStringLiteral(".j(j)")), qPrintable(injected.text));
		QVERIFY2(!injected.text.contains(QStringLiteral(".i(i)")), qPrintable(injected.text));

		const InjectResult again = injectAuto(injected.text, QString());
		QVERIFY(!again.changed);
		QCOMPARE(again.argMarkers, 0);
		QCOMPARE(again.senseMarkers, 0);
		QCOMPARE(again.instMarkers, 0);

		const AutoResult expanded = expandAuto(injected.text, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("always @(/*AS*/i or j)")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".i (i)")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".j (j)")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".o (o)")), qPrintable(expanded.text));
	}


	void autoTemplateEvaluatesCommonLispArithmetic() {
		const QString input = QStringLiteral(R"VER(module child (input a);
endmodule
module top;
  /* child AUTO_TEMPLATE (
       .a (sig[@"(% (+ 1 @) 4)"]),
       );
  */
  child u2 (/*AUTOINST*/);
endmodule
)VER");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY2(expanded.text.contains(QStringLiteral(".a (sig[3])")), qPrintable(expanded.text));
	}

	void autoTemplateUsesDefineMacrosInLisp() {
		const QString input = QStringLiteral(R"VER(`define W 8
module child (input [7:0] a);
endmodule
module top;
  /* child AUTO_TEMPLATE (
       .a (sig[@"(+ vh-W @)"]),
       );
  */
  child u2 (/*AUTOINST*/);
endmodule
)VER");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY2(expanded.text.contains(QStringLiteral(".a (sig[10])")), qPrintable(expanded.text));
	}

	void autoTemplateSupportsMultidimensionalElement() {
		const QString input = QStringLiteral(R"VER(module child (output [3:0] pin);
endmodule
module top;
  /* child AUTO_TEMPLATE (
       .pin (ptl[].[@]),
       );
  */
  child u2 (/*AUTOINST*/);
endmodule
)VER");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".pin (ptl[2]/*[3:0].[2]*/)")),
			qPrintable(expanded.text));
	}

	void libraryFlagsAddDirectoriesFilesAndExtensions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		QDir().mkpath(root + QStringLiteral("/liba"));
		QDir().mkpath(root + QStringLiteral("/libb"));
		QDir().mkpath(root + QStringLiteral("/tech"));
		writeFile(root + QStringLiteral("/liba/child.v"), QByteArray(
			"module child (input [1:0] a);\nendmodule\n"));
		writeFile(root + QStringLiteral("/libb/child2.v"), QByteArray(
			"module child2 (input [2:0] b);\nendmodule\n"));
		writeFile(root + QStringLiteral("/tech/cells.v"), QByteArray(
			"module cell (output [1:0] y);\nendmodule\n"));
		writeFile(root + QStringLiteral("/tech/cells2.v"), QByteArray(
			"module cell2 (output [2:0] z);\nendmodule\n"));
		writeFile(root + QStringLiteral("/flags.vc"), QByteArray(
			"-v tech/cells2.v\n"));
		const QString input = QStringLiteral(
			"module top;\n"
			"  /*AUTOINPUT*/\n"
			"  /*AUTOWIRE*/\n"
			"  child u_child (/*AUTOINST*/);\n"
			"  child2 u_child2 (/*AUTOINST*/);\n"
			"  cell u_cell (/*AUTOINST*/);\n"
			"  cell2 u_cell2 (/*AUTOINST*/);\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-library-flags:(\"-y liba +incdir+libb +libext+.v -v tech/cells.v -f flags.vc\")\n"
			"// End:\n");
		const AutoResult expanded = expandAuto(input, root + QStringLiteral("/top.sv"));
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY2(expanded.text.contains(QStringLiteral(".a (a[1:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".b (b[2:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".y (y[1:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".z (z[2:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("wire [1:0] y;")),
			qPrintable(expanded.text));
	}

	void includeFileDefinesAndModulesPropagate() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/defs.svh"), QByteArray(
			"`define USE_CHILD\n"));
		writeFile(root + QStringLiteral("/child_def.svh"), QByteArray(
			"module child (input [2:0] d);\nendmodule\n"));
		const QString input = QStringLiteral(
			"`include \"defs.svh\"\n"
			"`include \"child_def.svh\"\n"
			"module top;\n"
			"`ifdef USE_CHILD\n"
			"  /*AUTOINPUT*/\n"
			"  child u (/*AUTOINST*/);\n"
			"`endif\n"
			"endmodule\n");
		writeFile(root + QStringLiteral("/top.sv"), input.toUtf8());
		const AutoResult expanded = expandAuto(input, root + QStringLiteral("/top.sv"));
		QVERIFY2(expanded.warnings.isEmpty(), qPrintable(expanded.warnings.join('\n')));
		QVERIFY2(expanded.text.contains(QStringLiteral(".d (d[2:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("input [2:0] d;")),
			qPrintable(expanded.text));
	}

	void inactiveConditionalMarkersAreSkipped() {
		const QString input = QStringLiteral(
			"module top;\n"
			"`ifdef OFF\n"
			"  /*AUTOWIRE*/\n"
			"  child u (/*AUTOINST*/);\n"
			"`endif\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(!expanded.text.contains(QStringLiteral("Beginning of automatic")),
			qPrintable(expanded.text));
	}


	void autoSenseAndResetHandleElseWithoutBegin() {
		const QString input = QStringLiteral(
			"module top (input clk, input rst_n, input a, input b,\n"
			"            output reg y, output reg z);\n"
			"  always @(/*AS*/)\n"
			"    if (rst_n) y = a;\n"
			"    else z = b;\n"
			"endmodule\n");
		AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("/*AS*/a or b or rst_n")),
			qPrintable(expanded.text));
		const QString resetInput = QStringLiteral(
			"module top2 (input clk, input rst_n, output reg y, output reg z);\n"
			"  always @(posedge clk) begin\n"
			"    if (!rst_n) begin\n"
			"      /*AUTORESET*/\n"
			"    end else begin\n"
			"      y <= 1'b1;\n"
			"      z <= 1'b1;\n"
			"    end\n"
			"  end\n"
			"endmodule\n");
		expanded = expandAuto(resetInput, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("y <= 1'h0;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("z <= 1'h0;")),
			qPrintable(expanded.text));
	}


	void autoLocalSettingsDriveTieoffAndUnused() {
		const QString input = QStringLiteral(
			"module child (input used);\n"
			"endmodule\n"
			"module top (output [3:0] o_l, output [3:0] p,\n"
			"            input used, input unused_a, input unused_b);\n"
			"  /*AUTOTIEOFF*/\n"
			"  child u (/*AUTOINST*/);\n"
			"  wire _unused = &{1'b0, /*AUTOUNUSED*/ 1'b0};\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-auto-tieoff-declaration:\"assign\"\n"
			"// verilog-active-low-regexp:\"_l$\"\n"
			"// verilog-auto-unused-ignore-regexp:\"^unused_b$\"\n"
			"// End:\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("assign o_l = ~4'h0;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("assign p = 4'h0;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("unused_a,")), qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("\n  unused_b,")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("\n  used,")), qPrintable(expanded.text));
	}

	void autoMarkerInsideLineCommentIsIgnored() {
		const QString input = QStringLiteral(
			"module top (input a, output reg y);\n"
			"  always @(*) begin\n"
			"    // @ (/*AS*/)\n"
			"    y = a;\n"
			"  end\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QCOMPARE(expanded.text, input);
		QVERIFY(expanded.warnings.isEmpty());
	}


	void autoWireMergesBusSlicesAndConcatenations() {
		const QString slices = QStringLiteral(
			"module child (output [1:0] o);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOWIRE*/\n"
			"  child u0 (.o(bus[1:0]));\n"
			"  child u1 (.o(bus[3:2]));\n"
			"endmodule\n");
		AutoResult expanded = expandAuto(slices, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("wire [3:0] bus;")),
			qPrintable(expanded.text));
		const QString concatenated = QStringLiteral(
			"module child (output [3:0] o);\n"
			"endmodule\n"
			"module top;\n"
			"  /*AUTOWIRE*/\n"
			"  child u (.o({a[1:0], b[1:0]}));\n"
			"endmodule\n");
		expanded = expandAuto(concatenated, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("wire [1:0] a;")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("wire [1:0] b;")),
			qPrintable(expanded.text));
	}

	void autoSenseExcludesMemories() {
		const QString input = QStringLiteral(
			"module top (input [3:0] addr, output reg y);\n"
			"  reg [7:0] mem [0:15];\n"
			"  always @(/*AS*/) y = mem[addr];\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("always @(/*AS*/ /*memory or*/ addr)")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("/*AS*/ mem")),
			qPrintable(expanded.text));
	}

	void autoResetHonorsBlockingInNonAndSkipsMemories() {
		const QString input = QStringLiteral(
			"module top (input clk, input rst_n, input a,\n"
			"            output reg q);\n"
			"  reg tmp;\n"
			"  reg [7:0] mem [0:3];\n"
			"  always @(posedge clk) begin\n"
			"    if (!rst_n) begin\n"
			"      /*AUTORESET*/\n"
			"    end else begin\n"
			"      tmp = a;\n"
			"      q <= tmp;\n"
			"      mem[0] <= 8'h1;\n"
			"    end\n"
			"  end\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-auto-reset-blocking-in-non:nil\n"
			"// End:\n");
		const AutoResult expanded = expandAuto(input, QString());
		const int begin = expanded.text.indexOf(
			QStringLiteral("// Beginning of automatic AUTORESET"));
		const int end = expanded.text.indexOf(QStringLiteral("// End of automatics"), begin);
		QVERIFY(begin >= 0 && end > begin);
		const QString block = expanded.text.mid(begin, end - begin);
		QVERIFY2(block.contains(QStringLiteral("q <= 1'h0;")), qPrintable(block));
		QVERIFY2(!block.contains(QStringLiteral("tmp")), qPrintable(block));
		QVERIFY2(!block.contains(QStringLiteral("mem")), qPrintable(block));
	}

	void autoResetWidthModesAndDelay() {
		const QString input = QStringLiteral(
			"module top (input clk, rst_n, output reg [3:0] q);\n"
			"  always @(posedge clk) begin\n"
			"    if (!rst_n) begin\n"
			"      /*AUTORESET*/\n"
			"    end else begin\n"
			"      q <= 4'hf;\n"
			"    end\n"
			"  end\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-auto-reset-widths:unbased\n"
			"// verilog-assignment-delay:\"#1 \"\n"
			"// End:\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("q <= #1 '0;")), qPrintable(expanded.text));
	}

	void autoInstParamValueExpandsWidths() {
		const QString input = QStringLiteral(
			"module child #(parameter W = 8) (input [W-1:0] d, output [W-1:0] q);\n"
			"endmodule\n"
			"module top;\n"
			"  child #(.W(10)) u (/*AUTOINST*/);\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-auto-inst-param-value:t\n"
			"// End:\n");
		AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".d (d[9:0])")), qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral(".q (q[9:0])")), qPrintable(expanded.text));

		QString withoutSetting = input;
		withoutSetting.replace(QStringLiteral("// verilog-auto-inst-param-value:t\n"), QString());
		expanded = expandAuto(withoutSetting, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".d (d[W-1:0])")),
			qPrintable(expanded.text));
	}

	void autoInstInterfacesBehindSetting() {
		const QString input = QStringLiteral(
			"interface my_if; endinterface\n"
			"module child (my_if.master bus, input clk);\n"
			"endmodule\n"
			"module top;\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-auto-inst-interfaced-ports:t\n"
			"// End:\n");
		AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral(".bus (bus.master)")),
			qPrintable(expanded.text));
		QVERIFY2(expanded.text.contains(QStringLiteral("// Interfaces")), qPrintable(expanded.text));

		QString withoutSetting = input;
		withoutSetting.replace(QStringLiteral("// verilog-auto-inst-interfaced-ports:t\n"), QString());
		expanded = expandAuto(withoutSetting, QString());
		QVERIFY2(!expanded.text.contains(QStringLiteral(".bus (bus.master)")),
			qPrintable(expanded.text));
	}


	void autoResetSkipsUserTypedOutputs() {
		const QString input = QStringLiteral(
			"module top (input clk, rst_n, output my_struct_t s, output reg q);\n"
			"  always @(posedge clk) begin\n"
			"    if (!rst_n) begin\n"
			"      /*AUTORESET*/\n"
			"    end else begin\n"
			"      s <= 0;\n"
			"      q <= 1'b1;\n"
			"    end\n"
			"  end\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		const int begin = expanded.text.indexOf(
			QStringLiteral("// Beginning of automatic AUTORESET"));
		const int end = expanded.text.indexOf(QStringLiteral("// End of automatics"), begin);
		QVERIFY(begin >= 0 && end > begin);
		const QString block = expanded.text.mid(begin, end - begin);
		QVERIFY2(block.contains(QStringLiteral("q <= 1'h0;")), qPrintable(block));
		QVERIFY2(!block.contains(QStringLiteral("s ")), qPrintable(block));
	}

	void autoInputInHeaderProducesAnsiPorts() {
		const QString input = QStringLiteral(
			"module top (\n"
			"  /*AUTOINPUT*/\n"
			");\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n"
			"module child (input [3:0] a);\n"
			"endmodule\n");
		const AutoResult expanded = expandAuto(input, QString());
		QVERIFY2(expanded.text.contains(QStringLiteral("input [3:0] a")),
			qPrintable(expanded.text));
		QVERIFY2(!expanded.text.contains(QStringLiteral("input [3:0] a;")),
			qPrintable(expanded.text));
	}

	void asPrefixCommentsAreNotSenseMarkers() {
		// `/*ASCII*/`、`/*ASSUMPTION ...*/` 是以 AS 开头的普通注释，
		// 只有精确的 `/*AS*/` 才是 AUTOSENSE 别名。
		const QString text = QStringLiteral(
			"module m;\n"
			"  /*ASCII art follows*/\n"
			"  /*ASSUMPTION: clk is free running*/\n"
			"  logic a;\n"
			"endmodule\n");
		const AutoResult result = expandAuto(text, QString());
		QCOMPARE(result.markersFound, false);
		QVERIFY2(result.warnings.isEmpty(), qPrintable(result.warnings.join(QLatin1Char(';'))));
		QCOMPARE(result.text, text);
	}
};

QTEST_MAIN(TestVerilogAuto)
#include "tst_verilog_auto.moc"
