// Lint 数据模型、外部输出解析与内置规则扫描的单元验收。
#include "lint/BuiltinLint.h"
#include "lint/LintCleanup.h"
#include "lint/LintParsers.h"
#include "lint/LintRunner.h"
#include "lint/LintTool.h"
#include "log/RunLog.h"
#include "settings/AppSettings.h"

#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

using namespace svedit;
using namespace svedit::issues;

namespace {

bool writeFile(const QString &path, const QByteArray &content)
{
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return false;
	return file.write(content) == content.size();
}

bool makeExecutable(const QString &path)
{
	if (!writeFile(path, QByteArray("#!/bin/sh\nexit 0\n")))
		return false;
	return QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup
		| QFileDevice::ReadOther | QFileDevice::ExeOther);
}

int countRule(const QVector<Issue> &issues, const QString &rule)
{
	int count = 0;
	for (const Issue &issue : issues) {
		if (issue.message.endsWith(QStringLiteral("（%1）").arg(rule)))
			++count;
	}
	return count;
}

const Issue *findMessage(const QVector<Issue> &issues, const QString &part)
{
	for (const Issue &issue : issues) {
		if (issue.message.contains(part))
			return &issue;
	}
	return nullptr;
}

} // namespace

class TestLint : public QObject {
	Q_OBJECT

private slots:
	void keywordRulesRoundTrip() {
		const QString text = QStringLiteral(
			"error|^E .*$\n"
			"# 注释行跳过\n"
			"\n"
			"warning|.*W .*$\n"
			"notice|note\n"
			"info|info");
		const QVector<lint::KeywordRule> rules = lint::parseKeywordRules(text);
		QCOMPARE(rules.size(), 4);
		QCOMPARE(rules.at(0).severity, Severity::Error);
		QCOMPARE(rules.at(1).severity, Severity::Warning);
		QCOMPARE(rules.at(2).severity, Severity::Notice);
		QCOMPARE(rules.at(3).severity, Severity::Info);
		QCOMPARE(lint::keywordRulesText(rules).split(QLatin1Char('\n')).size(), 4);
		// 不带前缀按 error；已解析的分级再读回一致。
		const QVector<lint::KeywordRule> plain = lint::parseKeywordRules(QStringLiteral("^ERR"));
		QCOMPARE(plain.size(), 1);
		QCOMPARE(plain.first().severity, Severity::Error);
		QCOMPARE(lint::parseKeywordRules(lint::keywordRulesText(rules)), rules);
	}

	void toolConfigJsonRoundTrip() {
		lint::ToolConfig tool;
		tool.id = QStringLiteral("custom-vcs");
		tool.name = QStringLiteral("VCS");
		tool.kind = lint::ToolKind::Custom;
		tool.workingDirectory = QStringLiteral("/opt/vcs");
		tool.arguments = QStringLiteral("/opt/vcs/bin/vcs -f {filelist}");
		tool.cleanupCommand = QStringLiteral("rm -rf csrc simv.daidir");
		tool.keywords = { { QStringLiteral("^Error-\\[(?<file>[^]]+)\\]"
			"(?<line>\\d+):(?<message>.*)$"), Severity::Error } };
		const lint::ToolConfig loaded = lint::toolFromJson(lint::toolToJson(tool));
		QCOMPARE(loaded, tool);

		lint::ToolConfig preset;
		preset.id = QStringLiteral("slang");
		preset.name = QStringLiteral("slang");
		preset.kind = lint::ToolKind::Slang;
		preset.path = QStringLiteral("/opt/eda/slang");
		preset.preset = true;
		preset.arguments = QStringLiteral("--error-limit=200");
		preset.argumentsInitialized = true;
		const lint::ToolConfig presetLoaded = lint::toolFromJson(lint::toolToJson(preset));
		QCOMPARE(presetLoaded, preset);
		QCOMPARE(lint::toolKindTitle(presetLoaded.kind), QStringLiteral("slang 预设"));
	}

	void legacyCustomToolMigratesToCommand() {
		lint::ToolConfig legacy;
		legacy.id = QStringLiteral("custom-vcs");
		legacy.name = QStringLiteral("VCS");
		legacy.kind = lint::ToolKind::Custom;
		legacy.path = QStringLiteral("/opt/vcs/bin/vcs");
		legacy.arguments = QStringLiteral("{tool} -f {filelist}");
		const lint::ToolConfig loaded = lint::toolFromJson(lint::toolToJson(legacy));
		QVERIFY2(loaded.path.isEmpty(), "迁移后不应再保留可执行文件字段");
		QCOMPARE(loaded.arguments,
			QStringLiteral("'/opt/vcs/bin/vcs' -f {filelist}"));

		lint::ToolConfig emptyCommand;
		emptyCommand.kind = lint::ToolKind::Custom;
		emptyCommand.path = QStringLiteral("/opt/x/bin/x");
		const lint::ToolConfig emptyLoaded = lint::toolFromJson(
			lint::toolToJson(emptyCommand));
		QCOMPARE(emptyLoaded.arguments, QStringLiteral("'/opt/x/bin/x' {files}"));
		QVERIFY(emptyLoaded.path.isEmpty());
	}

	void commandPlaceholdersAndWorkingDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("rtl")));
		lint::CommandContext context;
		context.projectDir = dir.path();
		context.files = QStringList{dir.filePath(QStringLiteral("rtl/a.sv")),
			dir.filePath(QStringLiteral("rtl/b.sv"))};
		context.includeDirs = QStringList{dir.filePath(QStringLiteral("inc"))};
		context.defines = QStringList{QStringLiteral("FOO=1")};
		context.top = QStringLiteral("top");
		context.tmpDir = dir.filePath(QStringLiteral("tmp"));
		lint::ToolConfig tool;
		tool.kind = lint::ToolKind::Custom;
		QString error;
		const QString command = lint::expandCommandPlaceholders(
			QStringLiteral("lint {files} -f {filelist} {incdirs} {defines} {top} "
				"{projectdir} {tmpdir}"), tool, context, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QVERIFY(command.contains(QStringLiteral("'%1' '%2'")
			.arg(context.files.at(0), context.files.at(1))));
		QVERIFY(command.contains(lint::shellQuote(
			dir.filePath(QStringLiteral("tmp/lint_files.f")))));
		QVERIFY(command.contains(QStringLiteral("'top'")));
		QVERIFY(command.contains(QStringLiteral("'FOO=1'")));

		tool.workingDirectory.clear();
		QCOMPARE(lint::resolveWorkingDirectory(tool, context, &error),
			QDir(dir.path()).absolutePath());
		tool.workingDirectory = QStringLiteral("rtl");
		QCOMPARE(lint::resolveWorkingDirectory(tool, context, &error),
			QDir(dir.path()).absoluteFilePath(QStringLiteral("rtl")));
		tool.workingDirectory = QStringLiteral("{projectdir}/rtl");
		QCOMPARE(lint::resolveWorkingDirectory(tool, context, &error),
			QDir(dir.path()).absoluteFilePath(QStringLiteral("rtl")));
		tool.workingDirectory = QStringLiteral("/no/such/dir");
		QVERIFY(lint::resolveWorkingDirectory(tool, context, &error).isEmpty());
		QVERIFY(!error.isEmpty());
	}

	void presetArgumentsInitializedOnlyOnce() {
		lint::ToolConfig slang;
		slang.kind = lint::ToolKind::Slang;
		slang.preset = true;
		QVERIFY(lint::initializePresetArguments(&slang));
		QCOMPARE(slang.arguments, QStringLiteral("--error-limit=200"));
		QVERIFY(slang.argumentsInitialized);

		lint::ToolConfig verilator;
		verilator.kind = lint::ToolKind::Verilator;
		verilator.preset = true;
		QVERIFY(lint::initializePresetArguments(&verilator));
		QCOMPARE(verilator.arguments, QStringLiteral("-Wno-EOFNEWLINE"));
		QVERIFY(verilator.argumentsInitialized);

		// 用户清空后保留空字符串，不再被默认值回填。
		slang.arguments.clear();
		QVERIFY(!lint::initializePresetArguments(&slang));
		QVERIFY(slang.arguments.isEmpty());

		// 迁移时不覆盖已有参数，只补初始化标记。
		lint::ToolConfig legacy;
		legacy.kind = lint::ToolKind::Slang;
		legacy.preset = true;
		legacy.arguments = QStringLiteral("--error-limit=300");
		QVERIFY(lint::initializePresetArguments(&legacy));
		QCOMPARE(legacy.arguments, QStringLiteral("--error-limit=300"));
		QVERIFY(legacy.argumentsInitialized);

		lint::ToolConfig custom;
		custom.kind = lint::ToolKind::Custom;
		custom.arguments = QStringLiteral("{tool} {files}");
		QVERIFY(!lint::initializePresetArguments(&custom));
		QCOMPARE(custom.arguments, QStringLiteral("{tool} {files}"));
		QVERIFY(!custom.argumentsInitialized);
	}

	void presetAndCustomExecutableLookup() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString slangRoot = dir.filePath(QStringLiteral("slang"));
		QVERIFY(QDir().mkpath(slangRoot + QStringLiteral("/bin")));
		QVERIFY(makeExecutable(slangRoot + QStringLiteral("/bin/slang")));
		lint::ToolConfig slang;
		slang.kind = lint::ToolKind::Slang;
		slang.path = slangRoot;
		QVERIFY(lint::toolAvailable(slang));
		QCOMPARE(lint::toolExecutable(slang),
			QDir(slangRoot).absoluteFilePath(QStringLiteral("bin/slang")));

		const QString verilatorRoot = dir.filePath(QStringLiteral("verilator"));
		QVERIFY(QDir().mkpath(verilatorRoot + QStringLiteral("/bin")));
		QVERIFY(makeExecutable(verilatorRoot + QStringLiteral("/bin/verilator_bin")));
		lint::ToolConfig verilator;
		verilator.kind = lint::ToolKind::Verilator;
		verilator.path = verilatorRoot;
		QVERIFY(lint::toolAvailable(verilator));

		const QString plain = dir.filePath(QStringLiteral("tool.sh"));
		QVERIFY(writeFile(plain, QByteArray("#!/bin/sh\n")));
		QVERIFY(QFile::setPermissions(plain, QFileDevice::ReadOwner | QFileDevice::WriteOwner));
		lint::ToolConfig custom;
		custom.kind = lint::ToolKind::Custom;
		custom.path = plain;
		QVERIFY(!lint::toolAvailable(custom));
	}

	void discoveryUsesEnvRoot() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("slang/bin"))));
		QVERIFY(makeExecutable(dir.filePath(QStringLiteral("slang/bin/slang"))));
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("verilator/bin"))));
		QVERIFY(makeExecutable(dir.filePath(QStringLiteral("verilator/bin/verilator_bin"))));
		const QByteArray previous = qgetenv("SVEDIT_EDA_DIR");
		qputenv("SVEDIT_EDA_DIR", dir.path().toUtf8());
		const QVector<lint::ToolConfig> found = lint::discoverPresetTools();
		if (previous.isEmpty())
			qunsetenv("SVEDIT_EDA_DIR");
		else
			qputenv("SVEDIT_EDA_DIR", previous);
		QCOMPARE(found.size(), 2);
		QCOMPARE(found.at(0).id, QStringLiteral("slang"));
		QCOMPARE(found.at(0).kind, lint::ToolKind::Slang);
		QVERIFY(found.at(0).preset);
		QCOMPARE(found.at(0).arguments, QStringLiteral("--error-limit=200"));
		QVERIFY(found.at(0).argumentsInitialized);
		QCOMPARE(found.at(1).id, QStringLiteral("verilator"));
		QCOMPARE(found.at(1).kind, lint::ToolKind::Verilator);
		QCOMPARE(found.at(1).arguments, QStringLiteral("-Wno-EOFNEWLINE"));
		QVERIFY(found.at(1).argumentsInitialized);
	}

	void parsesSlangJson() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString jsonPath = dir.filePath(QStringLiteral("diag.json"));
		QVERIFY(writeFile(jsonPath, QByteArrayLiteral(
			"[{\"severity\":\"error\",\"code\":\"expectedSemicolon\","
			"\"message\":\"expected ';'\",\"ranges\":[{\"start\":{\"file\":\"/proj/rtl/a.sv\","
			"\"line\":12,\"column\":5}}]},"
			"{\"severity\":\"warning\",\"message\":\"unused variable\","
			"\"location\":\"rtl/b.sv:9:3\"},"
			"{\"severity\":\"note\",\"message\":\"declared here\","
			"\"ranges\":[{\"start\":{\"file\":\"c.sv\",\"line\":1,\"column\":1}}]}]")));
		QString error;
		const QVector<Issue> issues = lint::parseSlangJsonFile(jsonPath,
			QStringLiteral("lint:slang"), dir.path(), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(issues.size(), 3);
		QCOMPARE(issues.at(0).severity, Severity::Error);
		QCOMPARE(issues.at(0).file, QStringLiteral("/proj/rtl/a.sv"));
		QCOMPARE(issues.at(0).line, 11);
		QCOMPARE(issues.at(0).column, 4);
		QVERIFY(issues.at(0).message.contains(QStringLiteral("[expectedSemicolon]")));
		QCOMPARE(issues.at(1).severity, Severity::Warning);
		QCOMPARE(issues.at(1).file, QDir(dir.path()).absoluteFilePath(QStringLiteral("rtl/b.sv")));
		QCOMPARE(issues.at(1).line, 8);
		QCOMPARE(issues.at(1).column, 2);
		QCOMPARE(issues.at(2).severity, Severity::Notice);
		QCOMPARE(issues.at(2).file, QDir(dir.path()).absoluteFilePath(QStringLiteral("c.sv")));
		QCOMPARE(issues.at(2).origin, QStringLiteral("lint:slang"));
	}

	void missingSlangJsonReportsError() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QString error;
		const QVector<Issue> issues = lint::parseSlangJsonFile(
			dir.filePath(QStringLiteral("none.json")), QStringLiteral("lint:slang"),
			dir.path(), &error);
		QVERIFY(issues.isEmpty());
		QVERIFY(!error.isEmpty());
	}

	void parsesVerilatorOutput() {
		const QString output = QStringLiteral(
			"%Warning-WIDTHEXPAND: /proj/x.sv:10:5: Operator ADD expects 8 bits\n"
			"%Error: /proj/y.sv:3:1: syntax error, unexpected ';'\n"
			"%Warning: /proj/z.sv:2: Can't find file\n"
			"%Error: Exiting due to 1 error(s)\n");
		const QVector<Issue> issues = lint::parseVerilatorOutput(output,
			QStringLiteral("lint:verilator"), QStringLiteral("/proj"));
		QCOMPARE(issues.size(), 3);
		QCOMPARE(issues.at(0).severity, Severity::Warning);
		QCOMPARE(issues.at(0).file, QStringLiteral("/proj/x.sv"));
		QCOMPARE(issues.at(0).line, 9);
		QCOMPARE(issues.at(0).column, 4);
		QVERIFY(issues.at(0).message.contains(QStringLiteral("[WIDTHEXPAND]")));
		QCOMPARE(issues.at(1).severity, Severity::Error);
		QCOMPARE(issues.at(1).file, QStringLiteral("/proj/y.sv"));
		QCOMPARE(issues.at(2).file, QStringLiteral("/proj/z.sv"));
		QCOMPARE(issues.at(2).line, 1);
		QCOMPARE(issues.at(2).column, -1);
	}

	void parsesXceliumKeywords() {
		const QString output = QStringLiteral(
			"xmvlog: *E,SVNOTY (/proj/rtl/a.sv,12|7): syntax error [SVNOTY]\n"
			"xmvlog: *W,DLWARN (/proj/rtl/a.sv,15|2): latch inferred\n"
			"UVM_ERROR @ 0: uvm_test_top [TEST] failed\n"
			"UVM_WARNING @ 5: uvm_test_top [TEST] warning\n"
			"*E,FOO: (/proj/b.sv,4|3): generic error\n"
			"unrelated line\n");
		const QVector<Issue> issues = lint::parseKeywordOutput(output,
			lint::xceliumKeywordRules(), QStringLiteral("lint:xcelium"),
			QStringLiteral("/proj"));
		QCOMPARE(issues.size(), 5);
		QCOMPARE(issues.at(0).severity, Severity::Error);
		QCOMPARE(issues.at(0).file, QStringLiteral("/proj/rtl/a.sv"));
		QCOMPARE(issues.at(0).line, 11);
		QCOMPARE(issues.at(0).column, 6);
		QVERIFY(issues.at(0).message.contains(QStringLiteral("syntax error")));
		QCOMPARE(issues.at(1).severity, Severity::Warning);
		QCOMPARE(issues.at(1).line, 14);
		QCOMPARE(issues.at(2).severity, Severity::Error);
		QVERIFY(issues.at(2).file.isEmpty());
		QCOMPARE(issues.at(2).line, -1);
		QVERIFY(issues.at(2).message.startsWith(QStringLiteral("UVM_ERROR")));
		QCOMPARE(issues.at(3).severity, Severity::Warning);
		QCOMPARE(issues.at(4).severity, Severity::Error);
		QCOMPARE(issues.at(4).file, QStringLiteral("/proj/b.sv"));
	}

	void parsesVcsKeywords() {
		const QString output = QStringLiteral(
			"Error-[SYNTAX] /proj/rtl/a.sv, line 12: syntax error\n"
			"Warning-[LCA_FEATURES] /proj/rtl/a.sv, 15: feature warning\n"
			"Error! \"/proj/rtl/b.sv\", line 4: invalid identifier\n"
			"Warning! /proj/rtl/c.sv, 8:9: width mismatch\n"
			"Error-[SYNTAX] /proj/rtl/d.sv 7 missing semicolon\n"
			"Error: /proj/rtl/e.sv:3:6: unknown module\n"
			"Warning: /proj/rtl/f.sv:9: unused signal\n"
			"UVM_ERROR @ 0: uvm_test_top [TEST] failed\n"
			"UVM_FATAL @ 1: uvm_test_top [TEST] fatal\n"
			"UVM_WARNING @ 2: uvm_test_top [TEST] warning\n"
			"unrelated line\n");
		const QVector<Issue> issues = lint::parseKeywordOutput(output,
			lint::vcsKeywordRules(), QStringLiteral("lint:vcs"), QStringLiteral("/proj"));
		QCOMPARE(issues.size(), 10);
		QCOMPARE(issues.at(0).severity, Severity::Error);
		QCOMPARE(issues.at(0).file, QStringLiteral("/proj/rtl/a.sv"));
		QCOMPARE(issues.at(0).line, 11);
		QCOMPARE(issues.at(0).message, QStringLiteral("syntax error"));
		QCOMPARE(issues.at(1).severity, Severity::Warning);
		QCOMPARE(issues.at(1).line, 14);
		QCOMPARE(issues.at(2).severity, Severity::Error);
		QCOMPARE(issues.at(2).file, QStringLiteral("/proj/rtl/b.sv"));
		QCOMPARE(issues.at(2).line, 3);
		QCOMPARE(issues.at(3).severity, Severity::Warning);
		QCOMPARE(issues.at(3).file, QStringLiteral("/proj/rtl/c.sv"));
		QCOMPARE(issues.at(3).line, 7);
		QCOMPARE(issues.at(3).column, 8);
		QCOMPARE(issues.at(4).line, 6);
		QCOMPARE(issues.at(5).column, 5);
		QCOMPARE(issues.at(6).line, 8);
		QVERIFY(issues.at(6).column < 0);
		QCOMPARE(issues.at(7).severity, Severity::Error);
		QVERIFY(issues.at(7).message.startsWith(QStringLiteral("UVM_ERROR")));
		QCOMPARE(issues.at(8).severity, Severity::Error);
		QVERIFY(issues.at(8).message.startsWith(QStringLiteral("UVM_FATAL")));
		QCOMPARE(issues.at(9).severity, Severity::Warning);
		QVERIFY(issues.at(9).message.startsWith(QStringLiteral("UVM_WARNING")));
	}

	void namedGroupsExtractLocation() {
		const QString output = QStringLiteral("a.sv:7:3: error: bad elbow\n");
		lint::KeywordRule rule;
		rule.severity = Severity::Error;
		rule.pattern = QStringLiteral("^(?<file>[^:]+):(?<line>\\d+):(?<col>\\d+):"
			"\\s*(?:error|warning):\\s*(?<message>.*)$");
		const QVector<Issue> issues = lint::parseKeywordOutput(output,
			{rule}, QStringLiteral("lint:x"), QStringLiteral("/root"));
		QCOMPARE(issues.size(), 1);
		QCOMPARE(issues.first().file, QStringLiteral("/root/a.sv"));
		QCOMPARE(issues.first().line, 6);
		QCOMPARE(issues.first().column, 2);
		QCOMPARE(issues.first().message, QStringLiteral("bad elbow"));
	}

	void parsesCompilerOutput() {
		const QVector<Issue> issues = lint::parseCompilerOutput(QStringLiteral(
			"rtl/a.sv:12:5: error: use of undeclared identifier 'foo'\n"
			"rtl/b.sv:3: warning: implicit wire\n"
			"total 2 errors\n"), QStringLiteral("lint:custom"), QStringLiteral("/proj"));
		QCOMPARE(issues.size(), 2);
		QCOMPARE(issues.at(0).severity, Severity::Error);
		QCOMPARE(issues.at(0).file, QStringLiteral("/proj/rtl/a.sv"));
		QCOMPARE(issues.at(0).line, 11);
		QCOMPARE(issues.at(0).column, 4);
		QCOMPARE(issues.at(1).severity, Severity::Warning);
		QCOMPARE(issues.at(1).column, -1);
	}

	void builtinRulesFindRealPatterns() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("bad.sv"));
		QVERIFY(writeFile(path, QByteArrayLiteral(
			"module bad(input logic clk, input logic b, output logic a);\n"
			"  always_comb begin\n"
			"    a <= b;\n"
			"  end\n"
			"  always_ff @(posedge clk) begin\n"
			"    a = b;\n"
			"  end\n"
			"  assign a = b;\n"
			"  always_comb begin\n"
			"    case (b)\n"
			"      1'b0: a = 1'b0;\n"
			"    endcase\n"
			"  end\n"
			"endmodule\n")));
		const QVector<Issue> issues = lint::scanBuiltinRules({path},
			QStringLiteral("lint:builtin"));
		QCOMPARE(countRule(issues, QStringLiteral("always-comb-nba")), 1);
		QCOMPARE(countRule(issues, QStringLiteral("always-ff-blocking")), 1);
		QCOMPARE(countRule(issues, QStringLiteral("multi-driver")), 1);
		QCOMPARE(countRule(issues, QStringLiteral("case-no-default")), 1);
		const Issue *multi = findMessage(issues, QStringLiteral("信号 a 同时被"));
		QVERIFY(multi);
		QCOMPARE(multi->severity, Severity::Warning);
		QCOMPARE(multi->line, 2);
		QCOMPARE(multi->column, 6);
		QCOMPARE(multi->file, QFileInfo(path).absoluteFilePath());
		const Issue *nba = findMessage(issues, QStringLiteral("always_comb 内使用了非阻塞赋值"));
		QVERIFY(nba);
		QCOMPARE(nba->line, 2);
		QCOMPARE(nba->column, 6);
		const Issue *caseIssue = findMessage(issues, QStringLiteral("case 分支没有 default"));
		QVERIFY(caseIssue);
		QCOMPARE(caseIssue->severity, Severity::Notice);
		QCOMPARE(caseIssue->line, 9);
	}

	void builtinRulesRespectSuppression() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("suppressed.sv"));
		QVERIFY(writeFile(path, QByteArrayLiteral(
			"module m(input logic b, output logic a);\n"
			"  always_comb begin\n"
			"    a <= b; // svedit lint_off always-comb-nba\n"
			"    a <= b;\n"
			"  end\n"
			"  always_comb begin\n"
			"    a <= b; // svedit lint_on always-comb-nba\n"
			"  end\n"
			"endmodule\n")));
		const QVector<Issue> issues = lint::scanBuiltinRules({path},
			QStringLiteral("lint:builtin"));
		QCOMPARE(countRule(issues, QStringLiteral("always-comb-nba")), 1);
		int line = -1;
		for (const Issue &issue : issues) {
			if (issue.message.contains(QStringLiteral("always-comb-nba")))
				line = issue.line;
		}
		QCOMPARE(line, 6);
	}

	void builtinNonAsciiRuleSkipsCommentsAndStrings() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("charset.sv"));
		QVERIFY(writeFile(path, QString::fromUtf8(
			"module m(input logic b, output logic a);\n"
			"  // 注释里的中文不报\n"
			"  string s = \"字符串里的中文不报\";\n"
			"  assign 甲 = 乙;\n"
			"  localparam W＝8;\n"
			"  assign ok = b; // svedit lint_off non-ascii\n"
			"  assign 丙 = b;\n"
			"  assign 丁 = b; // svedit lint_on non-ascii\n"
			"  assign 戊 = b;\n"
			"endmodule\n").toUtf8()));
		const QVector<Issue> issues = lint::scanBuiltinRules({path},
			QStringLiteral("lint:builtin"));
		// 注释、字符串不算；lint_off 与 lint_on 之间的行被抑制，
		// lint_on 所在行即恢复（与其它规则的同名指令语义一致）。
		QCOMPARE(countRule(issues, QStringLiteral("non-ascii")), 4);
		const Issue *twoChars = nullptr;
		const Issue *fullWidth = nullptr;
		const Issue *restored = nullptr;
		const Issue *afterRestore = nullptr;
		for (const Issue &issue : issues) {
			if (!issue.message.endsWith(QStringLiteral("（non-ascii）")))
				continue;
			QCOMPARE(issue.severity, Severity::Warning);
			QCOMPARE(issue.file, QFileInfo(path).absoluteFilePath());
			if (issue.line == 3)
				twoChars = &issue;
			else if (issue.line == 4)
				fullWidth = &issue;
			else if (issue.line == 7)
				restored = &issue;
			else if (issue.line == 8)
				afterRestore = &issue;
		}
		QVERIFY(twoChars && fullWidth && restored && afterRestore);
		QCOMPARE(twoChars->column, 9);
		QVERIFY(twoChars->message.contains(QStringLiteral("2 处非英文字符")));
		QVERIFY(twoChars->message.contains(QStringLiteral("甲")));
		QCOMPARE(fullWidth->column, 14);
		QVERIFY(fullWidth->message.contains(QStringLiteral("U+FF1D")));
		QVERIFY(restored->message.contains(QStringLiteral("丁")));
		QCOMPARE(afterRestore->column, 9);
		QVERIFY(afterRestore->message.contains(QStringLiteral("戊")));
	}

	void builtinRulesIgnoreCommentsStringsAndDeclarations() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("clean.sv"));
		QVERIFY(writeFile(path, QByteArrayLiteral(
			"module clean(input logic b, output logic a);\n"
			"  // always_comb begin a <= b; end\n"
			"  /* assign a = b;\n"
			"     always_ff @(posedge b) a = b; */\n"
			"  string s = \"a <= b; assign a = b;\";\n"
			"  always_comb begin\n"
			"    logic tmp;\n"
			"    tmp = b;\n"
			"    a = tmp;\n"
			"  end\n"
			"  always_ff @(posedge b) begin\n"
			"    a <= b;\n"
			"  end\n"
			"endmodule\n")));
		const QVector<Issue> issues = lint::scanBuiltinRules({path},
			QStringLiteral("lint:builtin"));
		QCOMPARE(issues.size(), 0);
	}

	void originIsOverridableForExternalRuns() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("x.sv"));
		QVERIFY(writeFile(path, QByteArrayLiteral(
			"module x;\n"
			"  always_comb begin\n"
			"    a <= 1'b0;\n"
			"  end\n"
			"endmodule\n")));
		const QVector<Issue> issues = lint::scanBuiltinRules({path},
			QStringLiteral("lint:custom-x"));
		QCOMPARE(issues.size(), 1);
		QCOMPARE(issues.first().origin, QStringLiteral("lint:custom-x"));
	}

	void runnerRunsCustomToolAndParsesOutput() {
		svedit::RunLog::instance().clear();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString script = dir.filePath(QStringLiteral("fake-lint.sh"));
		QVERIFY(writeFile(script, QByteArrayLiteral(
			"#!/bin/sh\n"
			"echo 'rtl/top.sv:4:2: error: broken elbow'\n"
			"exit 0\n")));
		QVERIFY(QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner));

		lint::ToolConfig tool;
		tool.id = QStringLiteral("custom-fake");
		tool.name = QStringLiteral("Fake");
		tool.kind = lint::ToolKind::Custom;
		tool.path = script;
		// 旧式 {tool} 仍兼容；新配置应直接写命令。
		tool.arguments = QStringLiteral("{tool}");
		tool.keywords = { lint::KeywordRule{QStringLiteral(
			"^(?<file>\\S+):(?<line>\\d+):(?<col>\\d+):\\s*(?<message>.*)$"),
			Severity::Error} };

		lint::LintRunner runner;
		lint::LintRunner::Context context;
		context.projectDir = dir.path();
		context.files = QStringList{dir.filePath(QStringLiteral("rtl/top.sv"))};
		bool finished = false;
		QVector<Issue> issues;
		QString summary;
		QEventLoop loop;
		QObject::connect(&runner, &lint::LintRunner::finished, &loop,
			[&](const QString &, const QString &, const QVector<Issue> &result,
				const QString &text, bool, bool) {
				issues = result;
				summary = text;
				finished = true;
				loop.quit();
			});
		QTimer::singleShot(10000, &loop, &QEventLoop::quit);
		runner.run(tool, context);
		loop.exec();
		QVERIFY(finished);
		QCOMPARE(issues.size(), 1);
		QCOMPARE(issues.first().file,
			QDir(dir.path()).absoluteFilePath(QStringLiteral("rtl/top.sv")));
		QCOMPARE(issues.first().line, 3);
		QCOMPARE(issues.first().column, 1);
		QCOMPARE(issues.first().message, QStringLiteral("error: broken elbow"));
		QCOMPARE(issues.first().origin, QStringLiteral("lint:custom-fake"));
		QVERIFY(summary.contains(QStringLiteral("1 个错误")));
		bool hasSource = false;
		bool hasOutput = false;
		bool hasFooter = false;
		for (const svedit::LogRecord &record : svedit::RunLog::instance().records()) {
			if (record.source == QStringLiteral("Lint:Fake"))
				hasSource = true;
			if (record.text.contains(QStringLiteral("rtl/top.sv:4:2")))
				hasOutput = true;
			if (record.footer)
				hasFooter = true;
		}
		QVERIFY(hasSource);
		QVERIFY(hasOutput);
		QVERIFY(hasFooter);
		svedit::RunLog::instance().clear();
	}

	void runnerUsesConfiguredWorkingDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString work = dir.filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(work));

		lint::ToolConfig tool;
		tool.id = QStringLiteral("custom-cwd");
		tool.name = QStringLiteral("Cwd");
		tool.kind = lint::ToolKind::Custom;
		tool.workingDirectory = work;
		// 新模型：命令自带可执行文件，不需要 {tool}，也不要求用 {files}。
		tool.arguments = QStringLiteral("pwd > ran.txt");

		lint::LintRunner runner;
		lint::LintRunner::Context context;
		context.projectDir = dir.path();
		// 自定义工具允许没有 SVEdit 文件集：命令自带工程流程也算合法输入。
		context.files.clear();
		bool finished = false;
		QVector<Issue> issues;
		QString summary;
		QEventLoop loop;
		QObject::connect(&runner, &lint::LintRunner::finished, &loop,
			[&](const QString &, const QString &, const QVector<Issue> &result,
				const QString &text, bool, bool) {
				issues = result;
				summary = text;
				finished = true;
				loop.quit();
			});
		QTimer::singleShot(10000, &loop, &QEventLoop::quit);
		runner.run(tool, context);
		loop.exec();
		QVERIFY(finished);
		QFile ran(QDir(work).filePath(QStringLiteral("ran.txt")));
		QVERIFY(ran.open(QIODevice::ReadOnly));
		QCOMPARE(QString::fromUtf8(ran.readAll()).trimmed(),
			QDir(work).absolutePath());
		QVERIFY(issues.isEmpty());
		QVERIFY(summary.contains(QStringLiteral("0 个错误")));
	}

	void shellProgramDefaultsAndRunnerHonorsShell() {
		lint::ToolConfig plain;
		QCOMPARE(lint::shellProgram(plain), QStringLiteral("/bin/sh"));
		plain.shell = QStringLiteral("  /bin/csh  ");
		QCOMPARE(lint::shellProgram(plain), QStringLiteral("/bin/csh"));
		const lint::ToolConfig restored = lint::toolFromJson(lint::toolToJson(plain));
		QCOMPARE(restored.shell, plain.shell);

		svedit::RunLog::instance().clear();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString work = dir.filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(work));
		lint::ToolConfig tool;
		tool.id = QStringLiteral("custom-shell");
		tool.name = QStringLiteral("Shell");
		tool.kind = lint::ToolKind::Custom;
		tool.workingDirectory = work;
		tool.shell = QStringLiteral("/bin/bash");
		tool.arguments = QStringLiteral("echo $0 > shell.txt");
		lint::LintRunner runner;
		lint::LintRunner::Context context;
		context.projectDir = dir.path();
		context.files.clear();
		bool finished = false;
		QEventLoop loop;
		QObject::connect(&runner, &lint::LintRunner::finished, &loop,
			[&](const QString &, const QString &, const QVector<Issue> &,
				const QString &, bool, bool) {
				finished = true;
				loop.quit();
			});
		QTimer::singleShot(10000, &loop, &QEventLoop::quit);
		runner.run(tool, context);
		loop.exec();
		QVERIFY(finished);
		QFile ran(QDir(work).filePath(QStringLiteral("shell.txt")));
		QVERIFY(ran.open(QIODevice::ReadOnly));
		QCOMPARE(QString::fromUtf8(ran.readAll()).trimmed(), QStringLiteral("/bin/bash"));
		bool shellLogged = false;
		for (const svedit::LogRecord &record : svedit::RunLog::instance().records()) {
			if (record.text == QStringLiteral("shell  /bin/bash -c"))
				shellLogged = true;
		}
		QVERIFY(shellLogged);
		svedit::RunLog::instance().clear();
	}

	void cleanupUsesConfiguredShell() {
		svedit::RunLog::instance().clear();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		lint::ToolConfig tool;
		tool.id = QStringLiteral("custom-cshell");
		tool.name = QStringLiteral("CShell");
		tool.kind = lint::ToolKind::Custom;
		tool.workingDirectory = dir.path();
		tool.shell = QStringLiteral("/bin/bash");
		tool.cleanupCommand = QStringLiteral("echo $0 > c.txt");
		lint::CommandContext context;
		context.projectDir = dir.path();
		lint::LintCleanup cleanup;
		QSignalSpy spy(&cleanup, &lint::LintCleanup::finished);
		cleanup.run({tool}, context);
		QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 10000);
		QCOMPARE(spy.first().at(0).toInt(), 1);
		QFile ran(dir.filePath(QStringLiteral("c.txt")));
		QVERIFY(ran.open(QIODevice::ReadOnly));
		QCOMPARE(QString::fromUtf8(ran.readAll()).trimmed(), QStringLiteral("/bin/bash"));
		svedit::RunLog::instance().clear();
	}

	void cleanupRunsAllToolsAndContinuesAfterFailure() {
		svedit::RunLog::instance().clear();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		lint::ToolConfig first;
		first.id = QStringLiteral("custom-a");
		first.name = QStringLiteral("A");
		first.kind = lint::ToolKind::Custom;
		first.workingDirectory = dir.path();
		first.cleanupCommand = QStringLiteral("printf A > a.txt");
		lint::ToolConfig failing;
		failing.id = QStringLiteral("custom-b");
		failing.name = QStringLiteral("B");
		failing.kind = lint::ToolKind::Custom;
		failing.workingDirectory = dir.path();
		failing.cleanupCommand = QStringLiteral("echo boom >&2; exit 3");
		lint::ToolConfig last;
		last.id = QStringLiteral("custom-c");
		last.name = QStringLiteral("C");
		last.kind = lint::ToolKind::Custom;
		last.cleanupCommand = QStringLiteral("printf C > c.txt");
		last.workingDirectory = dir.path();
		lint::ToolConfig skipped;
		skipped.id = QStringLiteral("custom-d");
		skipped.name = QStringLiteral("D");
		skipped.kind = lint::ToolKind::Custom;

		lint::CommandContext context;
		context.projectDir = dir.path();
		lint::LintCleanup cleanup;
		QSignalSpy spy(&cleanup, &lint::LintCleanup::finished);
		cleanup.run({first, failing, last, skipped}, context);
		QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 10000);
		const QList<QVariant> args = spy.first();
		QCOMPARE(args.at(0).toInt(), 2);
		QCOMPARE(args.at(1).toInt(), 1);
		QCOMPARE(args.at(2).toInt(), 1);
		QVERIFY(args.at(4).toString().contains(QStringLiteral("B")));
		QVERIFY(QFile::exists(dir.filePath(QStringLiteral("a.txt"))));
		QVERIFY(QFile::exists(dir.filePath(QStringLiteral("c.txt"))));
		QSet<QString> sources;
		bool failedFooter = false;
		for (const svedit::LogRecord &record : svedit::RunLog::instance().records()) {
			sources.insert(record.source);
			if (record.footer && record.failed
				&& record.source == QStringLiteral("Cleanup:B"))
				failedFooter = true;
		}
		QVERIFY(sources.contains(QStringLiteral("Cleanup:A")));
		QVERIFY(sources.contains(QStringLiteral("Cleanup:B")));
		QVERIFY(sources.contains(QStringLiteral("Cleanup:C")));
		QVERIFY(failedFooter);
		svedit::RunLog::instance().clear();
	}

	void cleanupWithoutCommandsFinishesImmediately() {
		lint::LintCleanup cleanup;
		QSignalSpy spy(&cleanup, &lint::LintCleanup::finished);
		lint::ToolConfig tool;
		tool.kind = lint::ToolKind::Custom;
		cleanup.run({tool}, lint::CommandContext());
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.first().at(0).toInt(), 0);
		QCOMPARE(spy.first().at(2).toInt(), 1);
		QVERIFY(spy.first().at(3).toString().contains(QStringLiteral("没有配置")));
	}

	void runnerPassesPresetExtraArguments() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString argsPath = dir.filePath(QStringLiteral("preset-args.txt"));
		QString escapedArgsPath = argsPath;
		escapedArgsPath.replace(QLatin1Char('\''), QLatin1String("'\\''"));
		const QString script = QStringLiteral(
			"#!/bin/sh\n"
			"out='%1'\n"
			": > \"$out\"\n"
			"prev=\n"
			"for a in \"$@\"; do\n"
			"  printf '%s\\n' \"$a\" >> \"$out\"\n"
			"  if [ \"$prev\" = \"--diag-json\" ]; then printf '[]' > \"$a\"; fi\n"
			"  prev=\"$a\"\n"
			"done\n"
			"exit 0\n").arg(escapedArgsPath);
		const auto makeToolRoot = [&](const QString &name, const QString &executable) {
			const QString root = dir.filePath(name);
			if (!QDir().mkpath(root + QStringLiteral("/bin")))
				return QString();
			const QString path = root + QStringLiteral("/bin/") + executable;
			if (!writeFile(path, script.toUtf8()))
				return QString();
			if (!QFile::setPermissions(path, QFileDevice::ReadOwner
				| QFileDevice::WriteOwner | QFileDevice::ExeOwner))
				return QString();
			return root;
		};

		lint::LintRunner runner;
		lint::LintRunner::Context context;
		context.projectDir = dir.path();
		context.files = QStringList{dir.filePath(QStringLiteral("rtl/top.sv"))};
		context.includeDirs = QStringList{dir.filePath(QStringLiteral("inc"))};
		context.defines = QStringList{QStringLiteral("WIDTH=8")};
		const auto runAndReadArgs = [&](const lint::ToolConfig &tool, QStringList *args) {
			bool finished = false;
			QEventLoop loop;
			QObject::connect(&runner, &lint::LintRunner::finished, &loop,
				[&](const QString &, const QString &, const QVector<Issue> &,
					const QString &, bool, bool) {
					finished = true;
					loop.quit();
				});
			QTimer::singleShot(10000, &loop, &QEventLoop::quit);
			runner.run(tool, context);
			loop.exec();
			if (!finished)
				return false;
			QFile file(argsPath);
			if (!file.open(QIODevice::ReadOnly))
				return false;
			*args = QString::fromLocal8Bit(file.readAll()).split(QLatin1Char('\n'));
			args->removeAll(QString());
			return true;
		};

		lint::ToolConfig slang;
		slang.id = QStringLiteral("slang");
		slang.name = QStringLiteral("slang");
		slang.kind = lint::ToolKind::Slang;
		slang.path = makeToolRoot(QStringLiteral("slang"), QStringLiteral("slang"));
		QVERIFY(!slang.path.isEmpty());
		slang.arguments = QStringLiteral("--error-limit=0 \"--custom-flag=a b\"");
		QStringList slangArgs;
		QVERIFY(runAndReadArgs(slang, &slangArgs));
		const int slangExtra = slangArgs.indexOf(QStringLiteral("--error-limit=0"));
		const int slangFile = slangArgs.indexOf(context.files.first());
		QVERIFY(slangExtra >= 0);
		QVERIFY(slangFile > slangExtra);
		QVERIFY(slangExtra > slangArgs.indexOf(QStringLiteral("-D")));
		QVERIFY(slangArgs.contains(QStringLiteral("--custom-flag=a b")));

		lint::ToolConfig verilator;
		verilator.id = QStringLiteral("verilator");
		verilator.name = QStringLiteral("Verilator");
		verilator.kind = lint::ToolKind::Verilator;
		verilator.path = makeToolRoot(QStringLiteral("verilator"),
			QStringLiteral("verilator_bin"));
		QVERIFY(!verilator.path.isEmpty());
		verilator.arguments = QStringLiteral("-Wno-EOFNEWLINE \"-Wno-WIDTH -Wno-UNUSEDSIGNAL\"");
		QStringList verilatorArgs;
		QVERIFY(runAndReadArgs(verilator, &verilatorArgs));
		const int verilatorExtra = verilatorArgs.indexOf(QStringLiteral("-Wno-EOFNEWLINE"));
		const int verilatorFile = verilatorArgs.indexOf(context.files.first());
		QVERIFY(verilatorExtra >= 0);
		QVERIFY(verilatorFile > verilatorExtra);
		QVERIFY(verilatorExtra > verilatorArgs.indexOf(QStringLiteral("-Wall")));
		QVERIFY(verilatorArgs.contains(QStringLiteral("-Wno-WIDTH -Wno-UNUSEDSIGNAL")));
	}

	void settingsPersistLintTools() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		AppSettings settings;
		lint::ToolConfig slang;
		slang.id = QStringLiteral("slang");
		slang.name = QStringLiteral("slang");
		slang.kind = lint::ToolKind::Slang;
		slang.path = QStringLiteral("/opt/eda/slang");
		slang.preset = true;
		lint::ToolConfig custom;
		custom.id = QStringLiteral("custom-vcs");
		custom.name = QStringLiteral("VCS");
		custom.kind = lint::ToolKind::Custom;
		custom.workingDirectory = QStringLiteral("/opt/vcs/run");
		custom.arguments = QStringLiteral("/opt/vcs/bin/vcs -f {filelist}");
		custom.cleanupCommand = QStringLiteral("rm -rf csrc");
		custom.keywords = { lint::KeywordRule{QStringLiteral("^Error: (?<message>.*)$"),
			Severity::Error} };
		settings.lintTools = {slang, custom};
		settings.lintSelectedTool = QStringLiteral("custom-vcs");
		settings.lintAutoDiscoveryDone = true;
		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));
		const AppSettings loaded = store.load(&error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(loaded.lintTools.size(), 2);
		QCOMPARE(loaded.lintTools.at(1), custom);
		QCOMPARE(loaded.lintSelectedTool, QStringLiteral("custom-vcs"));
		QVERIFY(loaded.lintAutoDiscoveryDone);
		QCOMPARE(loaded, settings);
	}

	void settingsMigrateLegacyCustomTool() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		lint::ToolConfig legacy;
		legacy.id = QStringLiteral("custom-old");
		legacy.name = QStringLiteral("Old");
		legacy.kind = lint::ToolKind::Custom;
		legacy.path = QStringLiteral("/opt/old/bin/old");
		legacy.arguments = QStringLiteral("{tool} --lint {files}");
		AppSettings settings;
		settings.lintTools = {legacy};
		settings.lintSelectedTool = legacy.id;
		settings.lintAutoDiscoveryDone = true;
		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));
		const AppSettings loaded = store.load(&error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(loaded.lintTools.size(), 1);
		QVERIFY(loaded.lintTools.first().path.isEmpty());
		QCOMPARE(loaded.lintTools.first().arguments,
			QStringLiteral("'/opt/old/bin/old' --lint {files}"));
	}
};

QTEST_GUILESS_MAIN(TestLint)
#include "tst_lint.moc"
