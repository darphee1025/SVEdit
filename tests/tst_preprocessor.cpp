// 条件编译预处理验收：分支选择、嵌套、undef、函数式/多行宏、include 收集与行号保持。
#include "hdl/Preprocessor.h"

#include <QtTest>

using namespace svedit;

class TestPreprocessor : public QObject {
	Q_OBJECT

private:
	static QStringList lines(const QString &text) {
		return text.split(QLatin1Char('\n'));
	}

private slots:
	void choosesIfdefBranchAndPreservesLines() {
		const QString text = QStringLiteral(
			"`define USE_B\n"
			"module top;\n"
			"`ifdef USE_B\n"
			"  B u_b();\n"
			"`else\n"
			"  A u_a();\n"
			"`endif\n"
			"endmodule\n");
		const hdl::PreprocessResult result = hdl::preprocess(text);
		QCOMPARE(result.lines.size(), lines(text).size());
		QCOMPARE(lines(result.shadow).size(), lines(text).size());
		QCOMPARE(result.shadow.size(), text.size());
		QVERIFY(!result.defines.isEmpty());
		QCOMPARE(result.defines.first().name, QStringLiteral("USE_B"));
		QVERIFY(result.lines.at(3).kind == hdl::ConditionalLineKind::Active);
		QVERIFY(result.lines.at(5).kind == hdl::ConditionalLineKind::Inactive);
		QVERIFY(lines(result.shadow).at(3).contains(QStringLiteral("B u_b")));
		QVERIFY(!lines(result.shadow).at(5).contains(QStringLiteral("A u_a")));
		QVERIFY(lines(result.shadow).at(2).trimmed().isEmpty());
		QVERIFY(result.lines.at(2).directive);
		QVERIFY(result.lines.at(2).hint.contains(QStringLiteral("已定义")));
		QVERIFY(result.lines.at(4).hint.contains(QStringLiteral("未启用")));
		QVERIFY(result.hasInactive);
		QVERIFY(result.inactiveLines >= 1);
	}

	void handlesNestedElsifAndUnknownConditions() {
		const QString text = QStringLiteral(
			"`define A\n"
			"`ifdef A\n"
			"`ifdef B\n"
			"  x\n"
			"`elsif C\n"
			"  y\n"
			"`else\n"
			"  z\n"
			"`endif\n"
			"`else\n"
			"  q\n"
			"`endif\n");
		const hdl::PreprocessResult result = hdl::preprocess(text);
		const QStringList shadow = lines(result.shadow);
		QVERIFY(!shadow.at(3).contains(QLatin1Char('x')));
		QVERIFY(!shadow.at(5).contains(QLatin1Char('y')));
		QVERIFY(shadow.at(7).contains(QLatin1Char('z')));
		QVERIFY(!shadow.at(10).contains(QLatin1Char('q')));
		// 未知宏按未定义处理是正常设计，不应产生警告。
		QVERIFY(result.warnings.isEmpty());
		QVERIFY(result.lines.at(2).directive);
		QVERIFY(result.lines.at(2).conditionKnown == false);
	}

	void nestedBlockInsideUnknownOuterIsInactive() {
		// 外层宏未定义时，嵌套的 ifdef/else/endif 本身也属于未启用区域，要一并淡显；
		// 外层 endif 是边界，保持可读。
		const QString text = QStringLiteral(
			"`ifdef OUTER\n"
			"  wire a;\n"
			"`ifdef INNER\n"
			"  wire b;\n"
			"`else\n"
			"  wire c;\n"
			"`endif\n"
			"`endif\n");
		const hdl::PreprocessResult result = hdl::preprocess(text);
		QVERIFY(result.lines.at(0).kind == hdl::ConditionalLineKind::Active);
		QVERIFY(result.lines.at(1).kind == hdl::ConditionalLineKind::Inactive);
		QVERIFY(result.lines.at(2).kind == hdl::ConditionalLineKind::Inactive);
		QVERIFY(result.lines.at(2).hint.contains(QStringLiteral("外层未启用")));
		QVERIFY(result.lines.at(4).kind == hdl::ConditionalLineKind::Inactive);
		QVERIFY(result.lines.at(6).kind == hdl::ConditionalLineKind::Inactive);
		QVERIFY(result.lines.at(7).kind == hdl::ConditionalLineKind::Active);
	}

	void handlesDirectivesOnSameLine() {
		// 真实工程写法：`ifdef X .PORT(A), `endif 全在一行，行尾的 `endif 必须关掉本行的 ifdef。
		const QString text = QStringLiteral(
			"module top;\n"
			"  `ifdef SIM .VP9_MODE(VP9_CODEC), `endif\n"
			"  .OTHER(1)\n"
			"endmodule\n");
		{
			const hdl::PreprocessResult result = hdl::preprocess(text);
			const QStringList shadow = lines(result.shadow);
			QVERIFY(result.lines.at(1).directive);
			QCOMPARE(result.lines.at(1).directiveName, QStringLiteral("ifdef"));
			QVERIFY(result.lines.at(1).condition == QStringLiteral("SIM"));
			QVERIFY(result.lines.at(1).kind == hdl::ConditionalLineKind::Inactive);
			QVERIFY(shadow.at(1).trimmed().isEmpty());
			QVERIFY2(shadow.at(2).contains(QStringLiteral(".OTHER")),
				"同一行的 `endif 之后必须恢复正常分支，否则后面全部行都被当成未启用");
			QVERIFY2(result.warnings.isEmpty(), qPrintable(result.warnings.join(QLatin1Char('|'))));
		}
		{
			hdl::PreprocessOptions options;
			options.predefined = hdl::projectMacros(QStringList{QStringLiteral("SIM=1")});
			const hdl::PreprocessResult result = hdl::preprocess(text, options);
			const QStringList shadow = lines(result.shadow);
			QVERIFY2(shadow.at(1).contains(QStringLiteral(".VP9_MODE")),
				"条件成立时同一行的代码要保留在原来的列位置");
			QVERIFY(!shadow.at(1).contains(QStringLiteral("endif")));
			QVERIFY(result.lines.at(1).kind == hdl::ConditionalLineKind::Active);
		}
	}

	void undefDisablesBranch() {
		const QString text = QStringLiteral(
			"`define X\n"
			"`undef X\n"
			"`ifdef X\n"
			"  bad\n"
			"`else\n"
			"  good\n"
			"`endif\n");
		const hdl::PreprocessResult result = hdl::preprocess(text);
		const QStringList shadow = lines(result.shadow);
		QVERIFY(!shadow.at(3).contains(QStringLiteral("bad")));
		QVERIFY(shadow.at(5).contains(QStringLiteral("good")));
	}

	void collectsActiveIncludesOnly() {
		const QString text = QStringLiteral(
			"`include \"first.svh\"\n"
			"`ifdef OFF\n"
			"`include \"hidden.svh\"\n"
			"`endif\n"
			"`include <pkg/defs.svh>\n");
		const hdl::PreprocessResult result = hdl::preprocess(text);
		QCOMPARE(result.includes.size(), 2);
		QCOMPARE(result.includes.at(0).path, QStringLiteral("first.svh"));
		QCOMPARE(result.includes.at(0).angled, false);
		QCOMPARE(result.includes.at(1).path, QStringLiteral("pkg/defs.svh"));
		QCOMPARE(result.includes.at(1).angled, true);
	}

	void readsFunctionLikeAndMultilineMacros() {
		const QString text = QStringLiteral(
			"`define ADD(a,b) ((a)+(b))\n"
			"`define MULTI(x) \\\n"
			"  x + 1\n"
			"`define EMPTY\n");
		const QVector<hdl::MacroDecl> macros = hdl::scanMacros(text);
		QCOMPARE(macros.size(), 3);
		QCOMPARE(macros.at(0).name, QStringLiteral("ADD"));
		QVERIFY(macros.at(0).functionLike);
		QCOMPARE(macros.at(0).parameters, QStringLiteral("a,b"));
		QCOMPARE(macros.at(0).value, QStringLiteral("((a)+(b))"));
		QCOMPARE(macros.at(1).name, QStringLiteral("MULTI"));
		QVERIFY(macros.at(1).functionLike);
		QCOMPARE(macros.at(1).parameters, QStringLiteral("x"));
		QCOMPARE(macros.at(1).value, QStringLiteral("x + 1"));
		QCOMPARE(macros.at(1).endLine, 2);
		QCOMPARE(macros.at(2).name, QStringLiteral("EMPTY"));
		QVERIFY(!macros.at(2).functionLike);
		QVERIFY(macros.at(2).value.isEmpty());
	}

	void acceptsPredefinedProjectMacros() {
		hdl::PreprocessOptions options;
		options.predefined.insert(QStringLiteral("WIDTH"), QStringLiteral("8"));
		const QString text = QStringLiteral(
			"`ifdef WIDTH\n"
			"  active\n"
			"`else\n"
			"  inactive\n"
			"`endif\n");
		const hdl::PreprocessResult result = hdl::preprocess(text, options);
		QVERIFY(lines(result.shadow).at(1).contains(QStringLiteral("active")));
		QVERIFY(!lines(result.shadow).at(3).contains(QStringLiteral("inactive")));
		QVERIFY(result.lines.at(0).hint.contains(QStringLiteral("已定义")));
	}

	void warnsOnUnbalancedConditionals() {
		const hdl::PreprocessResult missingEnd = hdl::preprocess(QStringLiteral(
			"`ifdef A\n"
			"x\n"));
		QCOMPARE(missingEnd.warnings.size(), 1);
		QCOMPARE(missingEnd.diagnostics.size(), 1);
		QCOMPARE(missingEnd.diagnostics.first().code,
			QStringLiteral("preprocess.unclosed-ifdef"));
		QCOMPARE(missingEnd.diagnostics.first().line, 0);
		QCOMPARE(missingEnd.diagnostics.first().column, 0);
		QCOMPARE(missingEnd.warnings.first(),
			QStringLiteral("第 1 行：%1").arg(missingEnd.diagnostics.first().message));

		const hdl::PreprocessResult strayEnd = hdl::preprocess(QStringLiteral("`endif\n"));
		QCOMPARE(strayEnd.diagnostics.size(), 1);
		QCOMPARE(strayEnd.diagnostics.first().code,
			QStringLiteral("preprocess.orphan-endif"));
		QCOMPARE(strayEnd.diagnostics.first().line, 0);
	}

	void diagnosticsKeepUtf8ColumnsAndWorkWithoutBranchEvaluation() {
		const QString text = QString::fromUtf8(
			"// 中文注释\r\n  `else\r\n`ifdef A\r\n");
		hdl::PreprocessOptions options;
		options.evaluate = false;
		const hdl::PreprocessResult result = hdl::preprocess(text, options);
		QCOMPARE(result.warnings.size(), 2);
		QCOMPARE(result.diagnostics.size(), 2);
		QCOMPARE(result.diagnostics.at(0).code, QStringLiteral("preprocess.orphan-else"));
		QCOMPARE(result.diagnostics.at(0).line, 1);
		QCOMPARE(result.diagnostics.at(0).column, 2);
		QCOMPARE(result.diagnostics.at(1).code, QStringLiteral("preprocess.unclosed-ifdef"));
		QCOMPARE(result.diagnostics.at(1).line, 2);
		QCOMPARE(result.diagnostics.at(1).column, 0);

		// 不跟随 include 时，不能把未启用的 include 检查误报为实时问题。
		options.followIncludes = false;
		const hdl::PreprocessResult includeOff = hdl::preprocess(
			QStringLiteral("`include \"missing.svh\"\n"), options);
		QVERIFY(includeOff.diagnostics.isEmpty());
		QVERIFY(includeOff.warnings.isEmpty());
	}

	void propagatesMacrosFromIncludedFileAtIncludePoint() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString defsPath = dir.filePath(QStringLiteral("defs.svh"));
		{
			QFile defs(defsPath);
			QVERIFY(defs.open(QIODevice::WriteOnly));
			defs.write("`define FOO 1\n");
		}
		const QString mainPath = dir.filePath(QStringLiteral("main.sv"));
		const QString text = QStringLiteral(
			"`include \"defs.svh\"\n"
			"`ifdef FOO\n"
			"  active\n"
			"`else\n"
			"  inactive\n"
			"`endif\n");
		hdl::PreprocessOptions options;
		options.file = mainPath;
		options.followIncludes = true;
		const hdl::PreprocessResult result = hdl::preprocess(text, options);
		const QStringList shadow = lines(result.shadow);
		QVERIFY(shadow.at(2).contains(QStringLiteral("active")));
		QVERIFY(!shadow.at(4).contains(QStringLiteral("inactive")));
		QVERIFY(result.finalMacros.contains(QStringLiteral("FOO")));
		QCOMPARE(result.includedFiles.size(), 1);
		QCOMPARE(QFileInfo(result.includedFiles.first()).fileName(), QStringLiteral("defs.svh"));
		QCOMPARE(shadow.size(), lines(text).size());
		QVERIFY(result.warnings.isEmpty());
	}

	void reportsMissingAndCyclicIncludesWithoutHanging() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString aPath = dir.filePath(QStringLiteral("a.svh"));
		const QString bPath = dir.filePath(QStringLiteral("b.svh"));
		{
			QFile a(aPath);
			QVERIFY(a.open(QIODevice::WriteOnly));
			a.write("`include \"b.svh\"\n`define A 1\n");
		}
		{
			QFile b(bPath);
			QVERIFY(b.open(QIODevice::WriteOnly));
			b.write("`include \"a.svh\"\n`define B 1\n");
		}
		const QString mainPath = dir.filePath(QStringLiteral("main.sv"));
		hdl::PreprocessOptions options;
		options.file = mainPath;
		options.followIncludes = true;
		const hdl::PreprocessResult result = hdl::preprocess(QStringLiteral(
			"`include \"a.svh\"\n"
			"`include \"missing.svh\"\n"
			"`ifdef B\n"
			"  has_b\n"
			"`endif\n"), options);
		QVERIFY(result.finalMacros.contains(QStringLiteral("A")));
		QVERIFY(result.finalMacros.contains(QStringLiteral("B")));
		QCOMPARE(result.includedFiles.size(), 2);
		QVERIFY(result.warnings.join(QLatin1Char('|')).contains(QStringLiteral("missing.svh")));
		QVERIFY(result.warnings.join(QLatin1Char('|')).contains(QStringLiteral("循环")));
		bool sawMissing = false;
		bool sawCycle = false;
		for (const hdl::PreprocessDiagnostic &diagnostic : result.diagnostics) {
			if (diagnostic.code == QLatin1String("preprocess.include-missing")) {
				sawMissing = true;
				QCOMPARE(diagnostic.file, mainPath);
				QCOMPARE(diagnostic.line, 1);
				QCOMPARE(diagnostic.column, 0);
			}
			if (diagnostic.code == QLatin1String("preprocess.include-cycle")) {
				sawCycle = true;
				QCOMPARE(diagnostic.file, bPath);
				QCOMPARE(diagnostic.line, 0);
				QCOMPARE(diagnostic.column, 0);
			}
		}
		QVERIFY(sawMissing);
		QVERIFY(sawCycle);
		QVERIFY(lines(result.shadow).at(3).contains(QStringLiteral("has_b")));
	}

	void skipsOversizedIncludeWithoutReadingItAll() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString bigPath = dir.filePath(QStringLiteral("big.svh"));
		{
			QFile big(bigPath);
			QVERIFY(big.open(QIODevice::WriteOnly));
			QVERIFY(big.resize(8 * 1024 * 1024 + 1));
		}
		hdl::PreprocessOptions options;
		options.file = dir.filePath(QStringLiteral("main.sv"));
		options.followIncludes = true;
		const hdl::PreprocessResult result = hdl::preprocess(
			QStringLiteral("`include \"big.svh\"\n"), options);
		QVERIFY2(result.warnings.join(QLatin1Char('|')).contains(QStringLiteral("8MiB")),
			qPrintable(result.warnings.join(QLatin1Char('|'))));
		QCOMPARE(result.diagnostics.size(), 1);
		QCOMPARE(result.diagnostics.first().code,
			QStringLiteral("preprocess.include-too-large"));
		QCOMPARE(result.diagnostics.first().file, options.file);
		QCOMPARE(result.diagnostics.first().line, 0);
		QVERIFY(result.includedFiles.isEmpty());
	}

	void ignoresDirectivesInCommentsAndStrings() {
		const QString text = QStringLiteral(
			"// `ifdef FAKE\n"
			"/* `ifdef ALSO_FAKE */\n"
			"`define REAL 1\n"
			"`ifdef REAL\n"
			"  good\n"
			"`endif\n");
		const hdl::PreprocessResult result = hdl::preprocess(text);
		QVERIFY(result.lines.at(0).directive == false);
		QVERIFY(result.lines.at(1).directive == false);
		QVERIFY(lines(result.shadow).at(4).contains(QStringLiteral("good")));
	}
};

QTEST_MAIN(TestPreprocessor)
#include "tst_preprocessor.moc"
