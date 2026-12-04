#include "hdl/BuiltinMethods.h"
#include "hdl/CodeCompletion.h"
#include "hdl/HdlTemplates.h"
#include "hdl/SystemRoutines.h"

#include <QDir>
#include <QFile>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;
using namespace svedit::hdl;

class TestCodeCompletion : public QObject {
	Q_OBJECT

private:
	static QString sampleText() {
		return QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"
			"module top(input clk, input [7:0] din, output [7:0] dout);\n"
			"  wire [7:0] data;\n"
			"  leaf u_leaf(.a(clk), .y(dout));\n"
			"endmodule\n");
	}

	static bool has(const QVector<CompletionEntry> &entries, const QString &text,
		const QString &kind = QString()) {
		for (const CompletionEntry &entry : entries) {
			if (entry.text == text && (kind.isEmpty() || entry.kind == kind))
				return true;
		}
		return false;
	}

private slots:
	void extractsPrefixAtCaret() {
		const QString text = QStringLiteral("module m;\n  be\nendmodule\n");
		int start = -1;
		QCOMPARE(completionPrefix(text, static_cast<int>(text.indexOf(QStringLiteral("be")) + 2),
			&start), QStringLiteral("be"));
		QCOMPARE(start, static_cast<int>(text.indexOf(QStringLiteral("be"))));
	}

	void collectsKeywordsSignalsAndProjectModules() {
		const QVector<CompletionEntry> entries = completionCandidates(sampleText(), 5,
			{QStringLiteral("fifo"), QStringLiteral("leaf")}, true);
		QVERIFY2(has(entries, QStringLiteral("begin"), QStringLiteral("关键字")), "应包含 begin");
		QVERIFY2(has(entries, QStringLiteral("always_ff"), QStringLiteral("关键字")),
			"SystemVerilog 关键字应包含 always_ff");
		QVERIFY2(has(entries, QStringLiteral("data"), QStringLiteral("信号")), "应包含当前模块信号");
		QVERIFY2(has(entries, QStringLiteral("din"), QStringLiteral("端口")), "应包含当前模块端口");
		QVERIFY2(has(entries, QStringLiteral("u_leaf"), QStringLiteral("实例")), "应包含实例名");
		QVERIFY2(has(entries, QStringLiteral("fifo"), QStringLiteral("模块")), "应包含项目模块");
		QVERIFY2(has(entries, QStringLiteral("$display"), QStringLiteral("系统任务")),
			"应包含系统任务");
		QVERIFY(!entries.isEmpty());
		QCOMPARE(entries.first().kind, QStringLiteral("端口")); // 当前作用域符号排在关键字前
		QCOMPARE(entries.last().kind, QStringLiteral("系统任务"));
		int beginIndex = -1;
		int beforeIndex = -1;
		for (int i = 0; i < entries.size(); ++i) {
			if (entries.at(i).text == QStringLiteral("begin"))
				beginIndex = i;
			if (entries.at(i).text == QStringLiteral("before"))
				beforeIndex = i;
		}
		QVERIFY(beginIndex >= 0);
		if (beforeIndex >= 0)
			QVERIFY2(beginIndex < beforeIndex, "常用 Verilog 关键字 begin 应排在 SV before 前");
	}

	void systemRoutinesCarryCallSignatures() {
		const QVector<CompletionEntry> entries = completionCandidates(sampleText(), 5, {}, true);
		QVERIFY2(has(entries, QStringLiteral("$display"), QStringLiteral("系统任务")),
			"应包含 $display");
		QVERIFY2(has(entries, QStringLiteral("$clog2"), QStringLiteral("系统函数")),
			"应包含 $clog2 并归为系统函数");
		for (const CompletionEntry &entry : entries) {
			if (entry.text == QStringLiteral("$display")) {
				QCOMPARE(entry.detail,
					QStringLiteral("$display(input string format, input ... args)"));
			}
			if (entry.text == QStringLiteral("$clog2"))
				QCOMPARE(entry.detail, QStringLiteral("$clog2(expression)"));
		}
	}

	void systemRoutineTableHasKindsAndReturnTypes() {
		const SystemRoutine *display = findSystemRoutine(QStringLiteral("$display"));
		QVERIFY(display);
		QCOMPARE(display->kind, QStringLiteral("task"));
		QVERIFY(display->signature.contains(QStringLiteral("format")));
		QVERIFY(display->returnType.isEmpty());
		const SystemRoutine *clog2 = findSystemRoutine(QStringLiteral("$clog2"));
		QVERIFY(clog2);
		QCOMPARE(clog2->kind, QStringLiteral("function"));
		QCOMPARE(clog2->returnType, QStringLiteral("int"));
		// $sscanf 与 $fscanf 同为按格式赋值的系统函数，必须进入同一张表（高亮/悬停共用）。
		const SystemRoutine *sscanf = findSystemRoutine(QStringLiteral("$sscanf"));
		QVERIFY(sscanf);
		QCOMPARE(sscanf->kind, QStringLiteral("function"));
		QCOMPARE(sscanf->returnType, QStringLiteral("int"));
		QVERIFY(sscanf->signature.contains(QStringLiteral("format")));
		QVERIFY(sscanf->returnNote.contains(QStringLiteral("参数个数")));
		const SystemRoutine *fopen = findSystemRoutine(QStringLiteral("$fopen"));
		QVERIFY(fopen);
		QVERIFY(fopen->returnNote.contains(QStringLiteral("打开失败")));
		QVERIFY(!findSystemRoutine(QStringLiteral("not_a_system_routine")));
		const SystemRoutine *ln = findSystemRoutine(QStringLiteral("$ln"));
		QVERIFY(ln);
		QCOMPARE(ln->returnType, QStringLiteral("real"));
		const SystemRoutine *hold = findSystemRoutine(QStringLiteral("$hold"));
		QVERIFY(hold);
		QCOMPARE(hold->kind, QStringLiteral("task"));
		QVERIFY(findSystemRoutine(QStringLiteral("$coverage_get")));
		QVERIFY(findSystemRoutine(QStringLiteral("$assertvacuousoff")));
		QVERIFY(findSystemRoutine(QStringLiteral("$q_add")));
		QVERIFY(findSystemRoutine(QStringLiteral("$async$and$array")));
		QVERIFY(findSystemRoutine(QStringLiteral("$dumpports")));
		QVERIFY(findSystemRoutine(QStringLiteral("$sdf_annotate")));
		const SystemRoutine *setup = findSystemRoutine(QStringLiteral("$setup"));
		QVERIFY(setup);
		QCOMPARE(setup->kind, QStringLiteral("task"));
		QVERIFY(setup->signature.contains(QStringLiteral("reference_event")));
		QSet<QString> names;
		for (const SystemRoutine &routine : systemRoutines()) {
			QVERIFY2(routine.name.startsWith(QLatin1Char('$')), qPrintable(routine.name));
			QVERIFY2(!names.contains(routine.name), qPrintable(routine.name));
			names.insert(routine.name);
			QVERIFY2(routine.kind == QLatin1String("task")
					|| routine.kind == QLatin1String("function"),
				qPrintable(routine.name));
		}
	}

	void builtinMethodTableCoversStandardGroups() {
		QSet<QString> names;
		for (const BuiltinMethod &method : builtinMethods()) {
			QVERIFY2(!method.name.isEmpty(), qPrintable(method.receiver));
			QVERIFY2(!method.receiver.isEmpty(), qPrintable(method.name));
			QVERIFY2(!names.contains(method.name), qPrintable(method.name));
			names.insert(method.name);
			QVERIFY2(method.signature.startsWith(method.name), qPrintable(method.name));
		}
		const BuiltinMethod *substr = findBuiltinMethod(QStringLiteral("substr"));
		QVERIFY(substr);
		QCOMPARE(substr->returnType, QStringLiteral("string"));
		QVERIFY(findBuiltinMethod(QStringLiteral("randomize")));
		QVERIFY(findBuiltinMethod(QStringLiteral("name")));
		QVERIFY(findBuiltinMethod(QStringLiteral("triggered")));
		QVERIFY(findBuiltinMethod(QStringLiteral("get")));
		QVERIFY(findBuiltinMethod(QStringLiteral("sample")));
	}

	void infersReceiverTypesFromScopeAndLocals() {
		const QString text = QStringLiteral(
			"module m;\n"                       // 0
			"  string s;\n"                     // 1
			"  int a[4];\n"                     // 2
			"  int q[$];\n"                     // 3
			"  int aa[string];\n"               // 4
			"  mailbox mb;\n"                   // 5
			"  local string title;\n"           // 6
			"  initial begin\n"                 // 7
			"    s.substr(0, 1);\n"             // 8
			"  end\n"                           // 9
			"endmodule\n");                     // 10
		const ReceiverTypeInfo stringVar = inferReceiverType(text, 8, QStringLiteral("s"));
		QVERIFY(stringVar.found);
		QCOMPARE(stringVar.type, QStringLiteral("string"));
		QCOMPARE(inferReceiverType(text, 8, QStringLiteral("a")).memory, QStringLiteral("[4]"));
		QCOMPARE(inferReceiverType(text, 8, QStringLiteral("q")).memory, QStringLiteral("[$]"));
		QCOMPARE(inferReceiverType(text, 8, QStringLiteral("aa")).memory,
			QStringLiteral("[string]"));
		QCOMPARE(inferReceiverType(text, 8, QStringLiteral("mb")).type, QStringLiteral("mailbox"));
		QCOMPARE(inferReceiverType(text, 8, QStringLiteral("title")).type,
			QStringLiteral("string"));
		QVERIFY(!inferReceiverType(text, 8, QStringLiteral("unknown")).found);

		const QString locals = QStringLiteral(
			"class c;\n"                                  // 0
			"  function void f(string s, int a[8]);\n"    // 1
			"    int q[$];\n"                             // 2
			"    s.substr(0, 1);\n"                       // 3
			"    a.size();\n"                             // 4
			"    q.push_back(1);\n"                       // 5
			"  endfunction\n"                             // 6
			"endclass\n");                                // 7
		QCOMPARE(inferReceiverType(locals, 4, QStringLiteral("s")).type,
			QStringLiteral("string"));
		QCOMPARE(inferReceiverType(locals, 4, QStringLiteral("a")).memory, QStringLiteral("[8]"));
		QCOMPARE(inferReceiverType(locals, 4, QStringLiteral("q")).memory, QStringLiteral("[$]"));

		const QString ports = QStringLiteral(
			"module p(input int values[4], input string key);\n"
			"endmodule\n");
		const ReceiverTypeInfo portArray = inferReceiverType(ports, 0,
			QStringLiteral("values"));
		QVERIFY(portArray.found);
		QCOMPARE(portArray.type, QStringLiteral("int"));
		QCOMPARE(portArray.memory, QStringLiteral("[4]"));
		QCOMPARE(inferReceiverType(ports, 0, QStringLiteral("key")).type,
			QStringLiteral("string"));

		const QString macroLocal = QStringLiteral(
			"class c;\n"                       // 0
			"  function void f();\n"           // 1
			"    `MY_IF vif;\n"                // 2
			"    vif.sig;\n"                   // 3
			"  endfunction\n"                  // 4
			"endclass\n");                     // 5
		QCOMPARE(inferReceiverType(macroLocal, 3, QStringLiteral("vif")).type,
			QStringLiteral("`MY_IF"));
	}

	void interfaceInstanceReceiverUsesInstanceType() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  bus_top_if bus_top_if();\n"
			"  initial x = bus_top_if.BUS_R0Type;\n"
			"endmodule\n");
		const ReceiverTypeInfo info = inferReceiverType(text, 2,
			QStringLiteral("bus_top_if"));
		QVERIFY2(info.found, "interface 实例名应能推出接口类型");
		QCOMPARE(info.type, QStringLiteral("bus_top_if"));
	}

	void builtinCandidatesFollowReceiverKind() {
		const QVector<CompletionEntry> strings = builtinMethodCandidates(
			QStringLiteral("string"), QString());
		QVERIFY(has(strings, QStringLiteral("substr"), QStringLiteral("字符串方法")));
		QVERIFY(has(strings, QStringLiteral("len")));
		QVERIFY(!has(strings, QStringLiteral("push_back")));
		for (const CompletionEntry &entry : strings) {
			if (entry.text != QStringLiteral("substr"))
				continue;
			QVERIFY2(entry.detail.contains(QStringLiteral("→ string")),
				qPrintable(entry.detail));
		}

		QVERIFY(has(builtinMethodCandidates(QStringLiteral("int"), QStringLiteral("[4]")),
			QStringLiteral("sort"), QStringLiteral("数组方法")));
		QVERIFY(has(builtinMethodCandidates(QStringLiteral("int"), QStringLiteral("[$]")),
			QStringLiteral("push_back"), QStringLiteral("队列方法")));
		QVERIFY(has(builtinMethodCandidates(QStringLiteral("int"), QStringLiteral("[string]")),
			QStringLiteral("exists"), QStringLiteral("关联数组方法")));
		QVERIFY(has(builtinMethodCandidates(QStringLiteral("mailbox"), QString()),
			QStringLiteral("put"), QStringLiteral("邮箱方法")));
		QVERIFY(builtinMethodCandidates(QStringLiteral("int"), QString()).isEmpty());
	}

	void elementSelectionDropsOneDimension() {
		const QString text = QStringLiteral(
			"module m;\n"                     // 0
			"  string names[2];\n"            // 1
			"  int grid[2][3];\n"             // 2
			"  int q[$];\n"                   // 3
			"  initial names[0].len();\n"     // 4
			"endmodule\n");                   // 5
		const ReceiverTypeInfo name = inferReceiverType(text, 4, QStringLiteral("names[0]"));
		QVERIFY(name.found);
		QCOMPARE(name.type, QStringLiteral("string"));
		QVERIFY(name.memory.isEmpty());
		const ReceiverTypeInfo grid = inferReceiverType(text, 4, QStringLiteral("grid[0]"));
		QVERIFY(grid.found);
		QCOMPARE(grid.memory, QStringLiteral("[3]"));
		const ReceiverTypeInfo scalar = inferReceiverType(text, 4, QStringLiteral("q[0]"));
		QVERIFY(scalar.found);
		QVERIFY(scalar.memory.isEmpty());
		QVERIFY(builtinMethodCandidates(scalar.type, scalar.memory).isEmpty());
		QVERIFY2(!inferReceiverType(text, 4, QStringLiteral("names[0][1]")).found,
			"维度剥完后的标量下标不应继续推断");
		QVERIFY(!inferReceiverType(text, 4, QStringLiteral("get_name().s")).found);
	}

	void verilogModeOmitsSystemVerilogOnlyKeywords() {
		const QVector<CompletionEntry> entries = completionCandidates(sampleText(), 5,
			{}, false);
		QVERIFY(has(entries, QStringLiteral("begin")));
		QVERIFY2(!has(entries, QStringLiteral("always_ff")), "Verilog 模式不列 SV 关键字");
	}

	void deduplicatesSameName() {
		const QVector<CompletionEntry> entries = completionCandidates(sampleText(), 5,
			{QStringLiteral("data")}, true);
		int count = 0;
		for (const CompletionEntry &entry : entries) {
			if (entry.text == QStringLiteral("data"))
				++count;
		}
		QCOMPARE(count, 1);
	}

	void autoCommentCandidatesCoverMarkers() {
		const QVector<CompletionEntry> entries = autoCommentCandidates();
		QVERIFY(entries.size() >= 15);
		bool arg = false;
		bool wire = false;
		bool inst = false;
		bool inoutModule = false;
		for (const CompletionEntry &entry : entries) {
			QCOMPARE(entry.kind, QStringLiteral("AUTO"));
			QVERIFY2(entry.snippet.endsWith(QStringLiteral("*/")),
				qPrintable(entry.text));
			if (entry.text == QStringLiteral("AUTOARG")) {
				arg = true;
				QVERIFY(entry.snippet.contains(QStringLiteral("AUTOARG*/")));
			}
			if (entry.text == QStringLiteral("AUTOWIRE")) {
				wire = true;
				QVERIFY(entry.snippet.contains(QStringLiteral("AUTOWIRE*/")));
			}
			if (entry.text == QStringLiteral("AUTOINST")) {
				inst = true;
				QVERIFY(entry.snippet.contains(QStringLiteral("AUTOINST*/")));
			}
			if (entry.text == QStringLiteral("AUTOINOUTMODULE")) {
				inoutModule = true;
				QVERIFY(entry.snippet.contains(QStringLiteral("${module}")));
			}
		}
		QVERIFY(arg);
		QVERIFY(wire);
		QVERIFY(inst);
		QVERIFY(inoutModule);
	}

	void snippetCandidatesCarryTemplatesAndStops() {
		const QVector<CompletionEntry> sv = snippetCandidates(true);
		int caseIndex = -1;
		for (int i = 0; i < sv.size(); ++i) {
			if (sv.at(i).text == QStringLiteral("case"))
				caseIndex = i;
		}
		QVERIFY2(caseIndex >= 0, "应提供 case 片段");
		const CompletionEntry &entry = sv.at(caseIndex);
		QCOMPARE(entry.kind, QStringLiteral("代码块"));
		QVERIFY2(!entry.snippet.isEmpty(), "片段必须带模板");
		QVERIFY(entry.snippet.contains(QStringLiteral("case (${expr})")));
		QVERIFY(entry.snippet.contains(QStringLiteral("endcase")));
		QVERIFY(entry.snippet.contains(QStringLiteral("${label}")));
		// 每个片段都带非空模板。
		for (const CompletionEntry &e : sv) {
			QCOMPARE(e.kind, QStringLiteral("代码块"));
			QVERIFY2(!e.snippet.isEmpty(), qPrintable(QStringLiteral("片段缺模板: %1").arg(e.text)));
		}
		// always_ff 只在 SystemVerilog 出现；Verilog 用 always。
		bool hasAlwaysFf = false;
		for (const CompletionEntry &e : sv)
			hasAlwaysFf = hasAlwaysFf || e.text == QStringLiteral("always_ff");
		QVERIFY(hasAlwaysFf);
		const QVector<CompletionEntry> vlog = snippetCandidates(false);
		bool vlogHasAlwaysFf = false;
		bool vlogHasAlways = false;
		for (const CompletionEntry &e : vlog) {
			vlogHasAlwaysFf = vlogHasAlwaysFf || e.text == QStringLiteral("always_ff");
			vlogHasAlways = vlogHasAlways || e.text == QStringLiteral("always");
		}
		QVERIFY(!vlogHasAlwaysFf);
		QVERIFY(vlogHasAlways);
	}

	void libraryCandidatesPutUserEntriesFirstAndCanHideBuiltins() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("rtl")));
		const auto write = [&dir](const QString &name, const QByteArray &text) {
			QFile file(QDir(dir.path()).filePath(name));
			if (!file.open(QIODevice::WriteOnly))
				return false;
			return file.write(text) == text.size();
		};
		QVERIFY(write(QStringLiteral("rtl/case.snippet"),
			"case (${expr})\n>${label}: begin\n>>${body}\n>end\nendcase\n"));
		QVERIFY(write(QStringLiteral("rtl/zz_sv.snippet"),
			"// svedit: lang=sv\nzz_sv_body\n"));
		QVERIFY(write(QStringLiteral("rtl/module.tmpl"),
			"module ${name};\nendmodule\n"));
		QString error;
		reloadUserTemplates(dir.path(), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));

		const QVector<CompletionEntry> entries =
			libraryCompletionCandidates(true, false);
		int userCase = -1;
		int builtinCase = -1;
		int userModule = -1;
		int builtinModule = -1;
		for (int i = 0; i < entries.size(); ++i) {
			const CompletionEntry &entry = entries.at(i);
			if (entry.text == QStringLiteral("case") && entry.kind == QStringLiteral("代码块")) {
				if (entry.detail.contains(QStringLiteral("用户片段")))
					userCase = i;
				else
					builtinCase = i;
			}
			if (entry.text == QStringLiteral("module") && entry.kind == QStringLiteral("模板")) {
				if (entry.detail.contains(QStringLiteral("用户模板")))
					userModule = i;
				else if (entry.detail.contains(QStringLiteral("内置模板")))
					builtinModule = i;
			}
		}
		QVERIFY(userCase >= 0);
		QVERIFY(builtinCase >= 0);
		QVERIFY2(userCase < builtinCase, "同名用户片段应排在内置片段前");
		QVERIFY(userModule >= 0);
		QVERIFY(builtinModule >= 0);
		QVERIFY2(userModule < builtinModule, "同名用户模板应排在内置模板前");
		QVERIFY(!entries.at(userModule).templateId.isEmpty());

		bool svOnlyInSv = false;
		for (const CompletionEntry &entry : entries) {
			if (entry.text == QStringLiteral("zz_sv"))
				svOnlyInSv = true;
		}
		QVERIFY(svOnlyInSv);
		const QVector<CompletionEntry> verilogEntries =
			libraryCompletionCandidates(false, false);
		for (const CompletionEntry &entry : verilogEntries)
			QVERIFY2(entry.text != QStringLiteral("zz_sv"),
				"lang=sv 的用户代码块不应进入 Verilog 补全");

		const QVector<CompletionEntry> hidden =
			libraryCompletionCandidates(true, true);
		int visibleCases = 0;
		int visibleModules = 0;
		for (const CompletionEntry &entry : hidden) {
			if (entry.text == QStringLiteral("case") && entry.kind == QStringLiteral("代码块")) {
				++visibleCases;
				QVERIFY(entry.detail.contains(QStringLiteral("用户片段")));
			}
			if (entry.text == QStringLiteral("module") && entry.kind == QStringLiteral("模板")) {
				++visibleModules;
				QVERIFY(entry.detail.contains(QStringLiteral("用户模板")));
			}
		}
		QCOMPARE(visibleCases, 1);
		QCOMPARE(visibleModules, 1);

		reloadUserTemplates(QStringLiteral("/nonexistent-svedit-templates"));
	}
};

QTEST_MAIN(TestCodeCompletion)
#include "tst_code_completion.moc"
