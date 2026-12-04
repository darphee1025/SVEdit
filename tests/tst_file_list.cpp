// .f 解析：路径基准、注释/续行/引号、嵌套 -f、+incdir+、+define+、-v、环境变量与缺失条目。
#include "project/FileList.h"
#include "project/ProjectFile.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit::project;

namespace {

void writeFile(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
}

} // namespace

class TestFileList : public QObject {
	Q_OBJECT

private slots:
	void parsesNestedOptionsAndQuotes() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/rtl/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/rtl/sub/b.sv"), QStringLiteral("module b; endmodule\n"));
		writeFile(root + QStringLiteral("/rtl/space name.sv"), QStringLiteral("module s; endmodule\n"));
		writeFile(root + QStringLiteral("/lib/c.v"), QStringLiteral("module c; endmodule\n"));
		QDir().mkpath(root + QStringLiteral("/inc"));
		writeFile(root + QStringLiteral("/nested.f"),
			QStringLiteral("rtl/a.sv\nrtl/sub/b.sv\n"));
		writeFile(root + QStringLiteral("/main.f"),
			QStringLiteral("// 注释\n"
				"$ROOT/rtl/a.sv\n"
				"\"rtl/space name.sv\"\n"
				"+incdir+$ROOT/inc\n"
				"+define+FOO=1+BAR\n"
				"-v lib/c.v\n"
				"-f nested.f\n"
				"# 井号注释\n"
				"missing.sv\n"));

		EnvExpander env(root, {{QStringLiteral("ROOT"), root}});
		const FileListResult result = parseFileList(root + QStringLiteral("/main.f"), root, false, env);

		QCOMPARE(result.files.size(), 5);
		QCOMPARE(result.files.at(0), QDir(root).filePath(QStringLiteral("rtl/a.sv")));
		QCOMPARE(result.files.at(1), QDir(root).filePath(QStringLiteral("rtl/space name.sv")));
		QCOMPARE(result.files.at(2), QDir(root).filePath(QStringLiteral("lib/c.v")));
		QCOMPARE(result.files.at(3), QDir(root).filePath(QStringLiteral("rtl/sub/b.sv")));
		QCOMPARE(result.files.at(4), QDir(root).filePath(QStringLiteral("missing.sv")));
		QCOMPARE(result.includeDirs, QStringList{QDir(root).filePath(QStringLiteral("inc"))});
		QCOMPARE(result.defines, (QStringList{QStringLiteral("FOO=1"), QStringLiteral("BAR")}));
		QVERIFY(result.warnings.isEmpty());
	}

	void resolvesRelativeToFilelistDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/lists/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/lists/sub/b.sv"), QStringLiteral("module b; endmodule\n"));
		writeFile(root + QStringLiteral("/lists/sub/list.f"), QStringLiteral("b.sv\n"));
		writeFile(root + QStringLiteral("/lists/main.f"),
			QStringLiteral("a.sv\n-f sub/list.f\n"));

		EnvExpander env(root, {});
		const FileListResult result = parseFileList(root + QStringLiteral("/lists/main.f"),
			root, true, env);

		QCOMPARE(result.files.size(), 2);
		QCOMPARE(result.files.at(0), QDir(root).filePath(QStringLiteral("lists/a.sv")));
		QCOMPARE(result.files.at(1), QDir(root).filePath(QStringLiteral("lists/sub/b.sv")));
	}

	void handlesContinuationAndWildcards() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/rtl/one.sv"), QStringLiteral("module one; endmodule\n"));
		writeFile(root + QStringLiteral("/rtl/two.sv"), QStringLiteral("module two; endmodule\n"));
		writeFile(root + QStringLiteral("/main.f"),
			QStringLiteral("rtl/one.sv \\\nrtl/two.sv\nrtl/t*.sv\n"));

		EnvExpander env(root, {});
		const FileListResult result = parseFileList(root + QStringLiteral("/main.f"), root, false, env);

		QCOMPARE(result.files.size(), 2);
		QCOMPARE(result.files.at(0), QDir(root).filePath(QStringLiteral("rtl/one.sv")));
		QCOMPARE(result.files.at(1), QDir(root).filePath(QStringLiteral("rtl/two.sv")));
	}

	void fileListLocalEnvAllowsSameNameDifferentValues() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/one/one.sv"), QStringLiteral("module one; endmodule\n"));
		writeFile(root + QStringLiteral("/two/two.sv"), QStringLiteral("module two; endmodule\n"));
		writeFile(root + QStringLiteral("/one/parent_after.sv"),
			QStringLiteral("module after; endmodule\n"));
		writeFile(root + QStringLiteral("/nested.f"),
			QStringLiteral("# svedit-env SRC=%1/two\n$SRC/two.sv\n").arg(root));
		writeFile(root + QStringLiteral("/first.f"),
			QStringLiteral("# svedit-env SRC=%1/one\n$SRC/one.sv\n").arg(root));
		writeFile(root + QStringLiteral("/second.f"),
			QStringLiteral("# svedit-env SRC=%1/two\n-f nested.f\n").arg(root));
		writeFile(root + QStringLiteral("/parent.f"),
			QStringLiteral("# svedit-env SRC=%1/one\n$SRC/one.sv\n-f nested.f\n"
				"$SRC/parent_after.sv\n").arg(root));

		EnvExpander env(root, {});
		const FileListResult first = parseFileList(root + QStringLiteral("/first.f"),
			root, false, env);
		const FileListResult second = parseFileList(root + QStringLiteral("/second.f"),
			root, false, env);
		QCOMPARE(first.files, QStringList{QDir(root).filePath(QStringLiteral("one/one.sv"))});
		QCOMPARE(second.files, QStringList{QDir(root).filePath(QStringLiteral("two/two.sv"))});

		// 嵌套列表覆盖当前值；返回父列表后恢复父列表的 SRC。
		const FileListResult parent = parseFileList(root + QStringLiteral("/parent.f"),
			root, false, env);
		QCOMPARE(parent.files.size(), 3);
		QCOMPARE(parent.files.at(0), QDir(root).filePath(QStringLiteral("one/one.sv")));
		QCOMPARE(parent.files.at(1), QDir(root).filePath(QStringLiteral("two/two.sv")));
		QCOMPARE(parent.files.at(2), QDir(root).filePath(QStringLiteral("one/parent_after.sv")));
	}

	void envStartEndBlocksSwitchValuesInPlace() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/base/base.sv"), QStringLiteral("module base; endmodule\n"));
		writeFile(root + QStringLiteral("/base/after_outer.sv"),
			QStringLiteral("module after_outer; endmodule\n"));
		writeFile(root + QStringLiteral("/one/one.sv"), QStringLiteral("module one; endmodule\n"));
		writeFile(root + QStringLiteral("/one/after_inner.sv"),
			QStringLiteral("module after_inner; endmodule\n"));
		writeFile(root + QStringLiteral("/two/two.sv"), QStringLiteral("module two; endmodule\n"));
		writeFile(root + QStringLiteral("/open/open_end.sv"),
			QStringLiteral("module open_end; endmodule\n"));
		writeFile(root + QStringLiteral("/main.f"), QStringLiteral(
			"# svedit-env SRC=%1/base\n"
			"$SRC/base.sv\n"
			"# svedit-env start\n"
			"# svedit-env SRC=%1/one\n"
			"$SRC/one.sv\n"
			"# svedit-env start SRC=%1/two\n"
			"$SRC/two.sv\n"
			"# svedit-env end\n"
			"$SRC/after_inner.sv\n"
			"# svedit-env end\n"
			"$SRC/after_outer.sv\n"
			"# svedit-env end\n"
			"# svedit-env start SRC=%1/open\n"
			"$SRC/open_end.sv\n").arg(root));

		EnvExpander env(root, {});
		const FileListResult result = parseFileList(root + QStringLiteral("/main.f"),
			root, false, env);
		QCOMPARE(result.files.size(), 6);
		QCOMPARE(result.files.at(0), QDir(root).filePath(QStringLiteral("base/base.sv")));
		QCOMPARE(result.files.at(1), QDir(root).filePath(QStringLiteral("one/one.sv")));
		QCOMPARE(result.files.at(2), QDir(root).filePath(QStringLiteral("two/two.sv")));
		QCOMPARE(result.files.at(3), QDir(root).filePath(QStringLiteral("one/after_inner.sv")));
		QCOMPARE(result.files.at(4), QDir(root).filePath(QStringLiteral("base/after_outer.sv")));
		QCOMPARE(result.files.at(5), QDir(root).filePath(QStringLiteral("open/open_end.sv")));
		bool unmatchedEnd = false;
		bool unclosedStart = false;
		for (const QString &warning : result.warnings) {
			unmatchedEnd = unmatchedEnd || warning.contains(QStringLiteral("没有匹配的 start"));
			unclosedStart = unclosedStart || warning.contains(QStringLiteral("未闭合"));
		}
		QVERIFY(unmatchedEnd);
		QVERIFY(unclosedStart);
	}

	void ignoresKnownSimulatorOptions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/main.f"),
			QStringLiteral("-full64\n-sverilog\n+libext+.sv\n"
				"-timescale 1ns/1ps\n-ntb_opts uvm-1.2\nrtl/a.sv\n"));
		QDir().mkpath(root + QStringLiteral("/rtl"));
		QFile::rename(root + QStringLiteral("/a.sv"), root + QStringLiteral("/rtl/a.sv"));

		EnvExpander env(root, {});
		const FileListResult result = parseFileList(root + QStringLiteral("/main.f"), root, false, env);
		QCOMPARE(result.files, QStringList{QDir(root).filePath(QStringLiteral("rtl/a.sv"))});
		QVERIFY(result.warnings.isEmpty());
	}

	void conditionalBranches_data() {
		QTest::addColumn<bool>("enabled");
		QTest::addColumn<QStringList>("predefined");
		QTest::addColumn<QStringList>("selected");
		QTest::newRow("undefined") << true << QStringList()
			<< QStringList{QStringLiteral("real.v"), QStringLiteral("tail.v")};
		QTest::newRow("defined-zero") << true << QStringList{QStringLiteral("FAKEVIDEO=0")}
			<< QStringList{QStringLiteral("fake.v"), QStringLiteral("tail.v")};
		QTest::newRow("disabled") << false << QStringList()
			<< QStringList{QStringLiteral("fake.v"), QStringLiteral("real.v"), QStringLiteral("tail.v")};
	}

	void conditionalBranches() {
		QFETCH(bool, enabled);
		QFETCH(QStringList, predefined);
		QFETCH(QStringList, selected);
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("main.lst"));
		writeFile(path, QStringLiteral(
			"  #ifdef FAKEVIDEO // conditional\n"
			"fake.v\n"
			"#else\n"
			"real.v\n"
			"#endif\n"
			"tail.v\n"));
		FileListOptions options;
		options.evaluateConditionals = enabled;
		options.predefined = predefined;
		EnvExpander env(dir.path(), {});
		const FileListResult result = parseFileList(path, dir.path(), false, env, options);
		QStringList expected;
		for (const QString &name : selected)
			expected.append(dir.filePath(name));
		QCOMPARE(result.files, expected);
		QVERIFY(result.warnings.isEmpty());
		QVERIFY(result.defines.isEmpty());
	}

	void conditionalMacrosFollowNestedListOrder() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("nested.f")), QStringLiteral(
			"#ifdef PARENT\n"
			"nested.v\n"
			"+define+CHILD=0\n"
			"#endif\n"));
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"#ifdef LATER\n"
			"wrong-before.v\n"
			"#else\n"
			"before.v\n"
			"#endif\n"
			"-DPARENT\n"
			"-f nested.f\n"
			"#ifdef MISSING\n"
			"+define+LEAKED\n"
			"#ifndef ALSO_MISSING\n"
			"wrong-nested.v\n"
			"#endif\n"
			"#elsif CHILD\n"
			"#ifndef LEAKED\n"
			"after.v\n"
			"#endif\n"
			"#else\n"
			"wrong-else.v\n"
			"#endif\n"
			"-D LATER=1\n"
			"#ifdef LATER\n"
			"late.v\n"
			"#endif\n"));
		EnvExpander env(dir.path(), {});
		const FileListResult result = parseFileList(path, dir.path(), false, env);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("before.v")),
			dir.filePath(QStringLiteral("nested.v")), dir.filePath(QStringLiteral("after.v")),
			dir.filePath(QStringLiteral("late.v"))}));
		QCOMPARE(result.defines, (QStringList{QStringLiteral("PARENT"),
			QStringLiteral("CHILD=0"), QStringLiteral("LATER=1")}));
		QVERIFY(result.warnings.isEmpty());
	}

	void fileDefinesAndUndefsDriveLaterBranches() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"#ifndef DW_SIM_VER\n"
			"#define DW_SIM_VER\n"
			"#endif\n"
			"#ifdef DW_SIM_VER\n"
			"sim.v\n"
			"#endif\n"
			"#undef DW_SIM_VER\n"
			"#ifdef DW_SIM_VER\n"
			"wrong.v\n"
			"#else\n"
			"real.v\n"
			"#endif\n"));
		EnvExpander env(dir.path(), {});
		const FileListResult result = parseFileList(path, dir.path(), false, env);
		// #define/#undef 就地生效：定义后的分支收文件，取消定义后的分支不收。
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("sim.v")),
			dir.filePath(QStringLiteral("real.v"))}));
		QVERIFY(result.warnings.isEmpty());
	}

	void missingIncludeDirWarningCarriesSourceLocation() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"top.v\n"
			"-incdir $ROOT/nope\n"
			"+incdir+$ALSO_NOPE\n"));
		EnvExpander env(dir.path(), {});
		const FileListResult result = parseFileList(path, dir.path(), false, env);
		QStringList located;
		for (const QString &warning : result.warnings) {
			if (warning.contains(QStringLiteral("includeDir 不存在")))
				located << warning;
		}
		QCOMPARE(located.size(), 2);
		if (located.size() == 2) {
			// 带上“文件:行：”前缀，项目提示与编辑器都能定位到具体行。
			QVERIFY2(located.at(0).contains(QStringLiteral(":2：")), qPrintable(located.at(0)));
			QVERIFY2(located.at(1).contains(QStringLiteral(":3：")), qPrintable(located.at(1)));
		}
	}

	void inactiveBranchesHaveNoPathOrEnvironmentEffects() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"# svedit-env SRC=base\n"
			"#ifdef OFF\n"
			"# svedit-env SRC=wrong\n"
			"# svedit-env start SRC=also-wrong\n"
			"-f $SVEDIT_UNDEFINED_CONDITIONAL_TEST/missing.f\n"
			"+incdir+missing-dir\n"
			"+define+LEAK\n"
			"missing*.v\n"
			"# svedit-env end\n"
			"#else\n"
			"$SRC/base.v\n"
			"# svedit-env SRC=selected\n"
			"# svedit-env start SRC=block\n"
			"$SRC/inner.v\n"
			"# svedit-env end\n"
			"$SRC/selected.v\n"
			"#endif\n"
			"$SRC/after.v\n"));
		EnvExpander env(dir.path(), {{QStringLiteral("SRC"), QStringLiteral("project")}});
		const FileListResult result = parseFileList(path, dir.path(), false, env);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("base/base.v")),
			dir.filePath(QStringLiteral("block/inner.v")), dir.filePath(QStringLiteral("selected/selected.v")),
			dir.filePath(QStringLiteral("selected/after.v"))}));
		QVERIFY(result.defines.isEmpty());
		QVERIFY(result.includeDirs.isEmpty());
		QVERIFY(result.warnings.isEmpty());
		QVERIFY(env.warnings().isEmpty());
		QCOMPARE(env.expand(QStringLiteral("$SRC")), QStringLiteral("project"));
	}

	void ignoresConditionalDirectivesInCommentsAndQuotedPaths() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"# ordinary comment /*\n"
			"before.v\n"
			"/*\n"
			"#ifdef OFF\n"
			"# svedit-env SRC=wrong\n"
			"*/\n"
			"// #ifdef OFF\n"
			"\"#ifdef named.v\"\n"
			"#ifndef ABSENT /* valid comment */\n"
			"$SRC/active.v\n"
			"#endif\n"));
		EnvExpander env(dir.path(), {{QStringLiteral("SRC"), QStringLiteral("rtl")}});
		const FileListResult result = parseFileList(path, dir.path(), false, env);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("before.v")),
			dir.filePath(QStringLiteral("#ifdef named.v")), dir.filePath(QStringLiteral("rtl/active.v"))}));
		QVERIFY(result.warnings.isEmpty());
	}

	void preservesEnvDirectiveWildcards_data() {
		QTest::addColumn<bool>("enabled");
		QTest::newRow("conditions-on") << true;
		QTest::newRow("conditions-off") << false;
	}

	void preservesEnvDirectiveWildcards() {
		QFETCH(bool, enabled);
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("rtl/a.sv")), QStringLiteral("module a; endmodule\n"));
		writeFile(dir.filePath(QStringLiteral("sub/b.sv")), QStringLiteral("module b; endmodule\n"));
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"# svedit-env SOURCES=rtl/*.sv\n"
			"$SOURCES\n"
			"# svedit-env start SOURCES=sub/*.sv\n"
			"$SOURCES\n"
			"# svedit-env end\n"
			"after.sv\n"));
		EnvExpander env(dir.path(), {});
		FileListOptions options;
		options.evaluateConditionals = enabled;
		const FileListResult result = parseFileList(path, dir.path(), false, env, options);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("rtl/a.sv")),
			dir.filePath(QStringLiteral("sub/b.sv")), dir.filePath(QStringLiteral("after.sv"))}));
		QVERIFY(result.warnings.isEmpty());
		QVERIFY(env.warnings().isEmpty());
	}

	void allowsCommentsAdjacentToConditionalDirectives() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"#ifdef ABSENT\n"
			"wrong.v\n"
			"#endif// no whitespace\n"
			"after.v\n"
			"#ifdef ABSENT\n"
			"wrong-again.v\n"
			"#else/* no whitespace */\n"
			"else.v\n"
			"#endif/* closed */\n"
			"#ifndef/* separator */ABSENT\n"
			"ifndef.v\n"
			"#endif\n"));
		EnvExpander env(dir.path(), {});
		const FileListResult result = parseFileList(path, dir.path(), false, env);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("after.v")),
			dir.filePath(QStringLiteral("else.v")), dir.filePath(QStringLiteral("ifndef.v"))}));
		QVERIFY(result.warnings.isEmpty());
	}

	void diagnosesMalformedConditionalsAndKeepsNestedStacksSeparate() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("nested.f")), QStringLiteral("#endif\nchild.v\n"));
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral(
			"#ifdef \\\n"
			"\n"
			"bad.v\n"
			"#else\n"
			"-f nested.f\n"
			"#else\n"
			"duplicate.v\n"
			"#elsif FOUND\n"
			"after-else.v\n"
			"#endif\n"
			"#ifndef ABSENT\n"
			"good.v\n"));
		EnvExpander env(dir.path(), {});
		FileListOptions options;
		options.predefined = QStringList{QStringLiteral("FOUND")};
		const FileListResult result = parseFileList(path, dir.path(), false, env, options);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("child.v")),
			dir.filePath(QStringLiteral("good.v"))}));
		const QString warnings = result.warnings.join(QLatin1Char('\n'));
		QVERIFY(warnings.contains(QStringLiteral("main.f:1：#ifdef 需要一个宏名")));
		QVERIFY(warnings.contains(QStringLiteral("nested.f:1：#endif 没有匹配")));
		QVERIFY(warnings.contains(QStringLiteral("main.f:6：#else 之后")));
		QVERIFY(warnings.contains(QStringLiteral("main.f:8：#else 之后")));
		QVERIFY(warnings.contains(QStringLiteral("main.f:11：#ifdef/#ifndef 未闭合")));
	}

	void projectMacrosSeedAllFileListsAndSettingCanDisableSelection() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("chosen.v")), QStringLiteral("module chosen; endmodule\n"));
		writeFile(dir.filePath(QStringLiteral("other.v")), QStringLiteral("module other; endmodule\n"));
		writeFile(dir.filePath(QStringLiteral("first.f")), QStringLiteral(
			"#ifdef PROJECT_FLAG\n+define+FROM_FIRST\n#endif\n"));
		writeFile(dir.filePath(QStringLiteral("second.lst")), QStringLiteral(
			"#ifdef FROM_FIRST\nchosen.v\n#else\nother.v\n#endif\n"));
		const QString path = dir.filePath(QStringLiteral("main.svedit-project"));
		writeFile(path, QStringLiteral("-f first.f\n-f second.lst\n-define PROJECT_FLAG=0\n"));
		QString error;
		const ResolvedProject enabled = loadProject(path, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(enabled.files, QStringList{dir.filePath(QStringLiteral("chosen.v"))});
		QVERIFY(enabled.warnings.isEmpty());
		const ResolvedProject disabled = loadProject(path, &error, false);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(disabled.files, (QStringList{dir.filePath(QStringLiteral("chosen.v")),
			dir.filePath(QStringLiteral("other.v"))}));
		QVERIFY(disabled.warnings.isEmpty());
	}

	void analyzesInMemoryMacrosAndNestedFolds() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("chosen.sv")), QString());
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, QStringLiteral("disk-only.sv\n"));
		const QString text = QStringLiteral(
			"#define KEEP 0 /* value */\n"
			"#ifdef OFF // absent\n"
			"#define LEAK 1\n"
			"#undef KEEP\n"
			"#ifndef INNER\n"
			"off.sv\n"
			"#else\n"
			"also-off.sv\n"
			"#endif\n"
			"#else\n"
			"#ifdef KEEP\n"
			"chosen.sv\n"
			"#endif\n"
			"#endif\n"
			"#undef KEEP// done\n"
			"#ifdef KEEP\n"
			"removed.sv\n"
			"#elsif LEAK\n"
			"leaked.sv\n"
			"#else\n"
			"chosen.sv\n"
			"#endif\n");
		EnvExpander env(dir.path(), {});
		const FileListResult result = analyzeFileList(text, path, dir.path(), false, env);
		QCOMPARE(result.files, QStringList{dir.filePath(QStringLiteral("chosen.sv"))});
		QVERIFY(result.defines.isEmpty());
		QVERIFY(result.warnings.isEmpty());
		QCOMPARE(result.lines.size(), 23);
		QVERIFY(result.lines.at(0).directive);
		QCOMPARE(result.lines.at(0).hint, QStringLiteral("KEEP · 已定义"));
		QCOMPARE(result.lines.at(1).hint, QStringLiteral("OFF · 未定义 → 本分支不生效"));
		for (int line : {2, 3}) {
			QVERIFY(!result.lines.at(line).active);
			QVERIFY(result.lines.at(line).directive);
			QCOMPARE(result.lines.at(line).hint, QStringLiteral("未启用"));
		}
		QVERIFY(result.lines.at(4).header);
		QCOMPARE(result.lines.at(4).foldLevel, 1);
		for (int line : {6, 8}) {
			QVERIFY(!result.lines.at(line).active);
			QCOMPARE(result.lines.at(line).foldLevel, 2);
		}
		QVERIFY(result.lines.at(9).active);
		QVERIFY(result.lines.at(11).active);
		QCOMPARE(result.lines.at(12).foldLevel, 2);
		QCOMPARE(result.lines.at(13).foldLevel, 1);
		QCOMPARE(result.lines.at(14).hint, QStringLiteral("KEEP · 已取消定义"));
		QVERIFY(!result.lines.at(16).active);
		QVERIFY(result.lines.at(17).active);
		QVERIFY(!result.lines.at(18).active);
		QVERIFY(result.lines.at(20).active);
		QCOMPARE(result.lines.last().foldLevel, 0);
		QVERIFY(result.lines.last().active);
	}

	void analyzesNestedMacrosAndRestoresSourceLocations() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("lists/chosen.sv")), QString());
		writeFile(dir.filePath(QStringLiteral("lists/child.f")), QStringLiteral(
			"#ifdef PARENT\n"
			"#define CHILD 42\n"
			"#undef PARENT\n"
			"+define+EXPORTED=0\n"
			"-incdir nested-missing\n"
			"#endif\n"
			"#endif\n"));
		const QString path = dir.filePath(QStringLiteral("lists/main.f"));
		const QString text = QStringLiteral(
			"-DPARENT\n"
			"-f child.f +incdir+root-missing\n"
			"#ifdef CHILD\n"
			"chosen.sv\n"
			"#endif\n"
			"#ifdef PARENT\n"
			"wrong.sv\n"
			"#endif\n"
			"#ifdef EXPORTED\n"
			"chosen.sv\n"
			"#endif\n"
			"+define+AGAIN=0\n"
			"#undef AGAIN\n"
			"+define+AGAIN=0\n"
			"#ifdef AGAIN\n"
			"chosen.sv\n"
			"#endif\n"
			"-D SEPARATE=0\n"
			"#ifdef SEPARATE\n"
			"chosen.sv\n"
			"#endif\n"
			"#ifdef PRESET\n"
			"chosen.sv\n"
			"#endif\n");
		writeFile(path, text);
		FileListOptions options;
		options.predefined = QStringList{QStringLiteral("PRESET=0")};
		EnvExpander env(dir.path(), {});
		const FileListResult result = analyzeFileList(text, path, dir.path(), true, env, options);
		const FileListResult parsed = parseFileList(path, dir.path(), true, env, options);
		QCOMPARE(result.files, QStringList{dir.filePath(QStringLiteral("lists/chosen.sv"))});
		QCOMPARE(result.files, parsed.files);
		QCOMPARE(result.defines, parsed.defines);
		QCOMPARE(result.warnings, parsed.warnings);
		QVERIFY(parsed.lines.isEmpty());
		QCOMPARE(result.defines, (QStringList{QStringLiteral("PARENT"),
			QStringLiteral("EXPORTED=0"), QStringLiteral("AGAIN=0"), QStringLiteral("SEPARATE=0")}));
		QCOMPARE(result.lines.size(), 25);
		for (int line : {3, 9, 15, 19, 22})
			QVERIFY(result.lines.at(line).active);
		QVERIFY(!result.lines.at(6).active);
		QCOMPARE(result.lines.at(1).warnings.size(), 1);
		QVERIFY(result.lines.at(1).warnings.first().contains(path + QStringLiteral(":2：")));
		QVERIFY(result.lines.at(1).warnings.first().contains(QStringLiteral("root-missing")));
		QCOMPARE(result.warnings.size(), 3);
		QVERIFY(result.warnings.at(0).contains(QStringLiteral("child.f:5：")));
		QVERIFY(result.warnings.at(1).contains(QStringLiteral("child.f:7：")));
		for (int i = 0; i < result.lines.size(); ++i)
			if (i != 1)
				QVERIFY(result.lines.at(i).warnings.isEmpty());
	}

	void analysisPreservesScopedEnvAndSkipsInactiveEffects() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		for (const QString &folder : {QStringLiteral("base"), QStringLiteral("block"),
			QStringLiteral("child"), QStringLiteral("chosen")})
			writeFile(dir.filePath(folder + QStringLiteral("/a.sv")), QString());
		writeFile(dir.filePath(QStringLiteral("nested.f")), QStringLiteral(
			"# svedit-env SRC=child\n$SRC/a.sv\n"));
		const QString text = QStringLiteral(
			"$SRC/a.sv\n"
			"# svedit-env SRC=base\n"
			"#ifdef OFF\n"
			"# svedit-env SRC=$SVEDIT_ANALYSIS_UNDEFINED\n"
			"# svedit-env start SRC=wrong\n"
			"-f $SVEDIT_ANALYSIS_UNDEFINED/wrong.f\n"
			"+incdir+$SVEDIT_ANALYSIS_UNDEFINED\n"
			"+define+LEAK=$SVEDIT_ANALYSIS_UNDEFINED\n"
			"-D LEAK2=$SVEDIT_ANALYSIS_UNDEFINED\n"
			"\"$SVEDIT_ANALYSIS_UNDEFINED/*.sv\"\n"
			"# svedit-env end\n"
			"#else\n"
			"# svedit-env SRC=chosen\n"
			"# svedit-env start SRC=block\n"
			"$SRC/a.sv\n"
			"-f nested.f\n"
			"$SRC/a.sv\n"
			"# svedit-env end\n"
			"$SRC/a.sv\n"
			"#endif\n"
			"$SRC/a.sv\n");
		const QString path = dir.filePath(QStringLiteral("unsaved.f"));
		QVERIFY(!QFileInfo::exists(path));
		EnvExpander env(dir.path(), {{QStringLiteral("SRC"), QStringLiteral("project")}});
		const FileListResult result = analyzeFileList(text, path, dir.path(), false, env);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("base/a.sv")),
			dir.filePath(QStringLiteral("block/a.sv")), dir.filePath(QStringLiteral("child/a.sv")),
			dir.filePath(QStringLiteral("chosen/a.sv"))}));
		QVERIFY(result.defines.isEmpty());
		QVERIFY(result.includeDirs.isEmpty());
		QVERIFY(result.warnings.isEmpty());
		QVERIFY(env.warnings().isEmpty());
		QCOMPARE(env.expand(QStringLiteral("$SRC")), QStringLiteral("project"));
		for (int i = 3; i <= 10; ++i) {
			QVERIFY(!result.lines.at(i).active);
			QVERIFY(result.lines.at(i).warnings.isEmpty());
		}
	}

	void analysisChecksOnlyActivePathsAndEveryIncludeDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("exists"))));
		writeFile(dir.filePath(QStringLiteral("exists.sv")), QString());
		const QString text = QStringLiteral(
			"+incdir+exists+missing-one+missing-two\n"
			"-I missing-one\n"
			"-incdir missing-three\n"
			"missing.sv\n"
			"-v missing-lib.sv\n"
			"-f missing.f\n"
			"+define+VALUE=not/a/path\n"
			"-D OTHER=not/a/path\n"
			"-DTHIRD=not/a/path\n"
			"-y not/a/path\n"
			"-timescale 1ns/1ps\n"
			"-timescale=1ns/1ps\n"
			"-ntb_opts uvm-1.2\n"
			"-vexists.sv\n"
			"#ifdef OFF\n"
			"+incdir+inactive\n"
			"inactive.sv\n"
			"-f inactive.f\n"
			"#endif\n"
			"missing.sv\n");
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, text);
		EnvExpander env(dir.path(), {});
		const FileListResult result = analyzeFileList(text, path, dir.path(), false, env);
		const FileListResult parsed = parseFileList(path, dir.path(), false, env);
		QCOMPARE(result.files, parsed.files);
		QCOMPARE(result.defines, parsed.defines);
		QCOMPARE(result.includeDirs, parsed.includeDirs);
		QCOMPARE(parsed.warnings.size(), 5);
		QCOMPARE(result.lines.at(0).warnings.size(), 2);
		for (const QString &warning : result.lines.at(0).warnings)
			QVERIFY(warning.startsWith(path + QStringLiteral(":1：includeDir 不存在：")));
		for (int line : {1, 2, 3, 4, 5, 19})
			QCOMPARE(result.lines.at(line).warnings.size(), 1);
		for (int line : {6, 7, 8, 10, 11, 12, 13, 15, 16, 17, 20})
			QVERIFY(result.lines.at(line).warnings.isEmpty());
		QCOMPARE(result.lines.at(9).warnings.size(), 1);
		QVERIFY(result.lines.at(9).warnings.first().startsWith(QStringLiteral("-y 库目录未展开")));
	}

	void analysisTracksPhysicalLinesThroughCommentsAndContinuations() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("exists.sv")), QString());
		const QString text = QStringLiteral(
			"\r\n"
			"/* #ifdef OFF\r\n"
			"#define BAD */\r\n"
			"#ifndef BAD /* ok */\r\n"
			"exists.sv \\\r\n"
			"/* pad */ \"missing file.sv\" \\\r\n"
			"-I missing-inc\r\n"
			"-f \\\r\n"
			"missing.f\r\n"
			"#endif// closed\r\n");
		const QString path = dir.filePath(QStringLiteral("main.f"));
		EnvExpander env(dir.path(), {});
		const FileListResult result = analyzeFileList(text, path, dir.path(), false, env);
		QCOMPARE(result.lines.size(), 11);
		for (int line : {0, 1, 2}) {
			QVERIFY(!result.lines.at(line).directive);
			QCOMPARE(result.lines.at(line).foldLevel, 0);
		}
		QVERIFY(result.lines.at(3).header);
		QCOMPARE(result.lines.at(3).hint, QStringLiteral("BAD · 未定义 → 本分支生效"));
		for (int i = 4; i <= 9; ++i)
			QCOMPARE(result.lines.at(i).foldLevel, 1);
		for (int line : {5, 6, 8})
			QCOMPARE(result.lines.at(line).warnings.size(), 1);
		QVERIFY(result.lines.at(5).warnings.first().contains(QStringLiteral("main.f:6：")));
		QVERIFY(result.lines.at(6).warnings.first().contains(QStringLiteral("main.f:7：")));
		for (int line : {4, 7, 9, 10})
			QVERIFY(result.lines.at(line).warnings.isEmpty());
		QCOMPARE(result.lines.last().foldLevel, 0);
		QVERIFY(result.lines.last().active);
		QCOMPARE(result.files, (QStringList{dir.filePath(QStringLiteral("exists.sv")),
			dir.filePath(QStringLiteral("missing file.sv"))}));
		const FileListResult empty = analyzeFileList(QString(), path, dir.path(), false, env);
		QCOMPARE(empty.lines.size(), 1);
		QVERIFY(empty.lines.first().active);
		QVERIFY(empty.warnings.isEmpty());
	}

	void analysisLocatesMalformedDuplicateAndUnclosedDirectives() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("child.f")), QStringLiteral("#endif\n"));
		writeFile(dir.filePath(QStringLiteral("exists.sv")), QString());
		const QString text = QStringLiteral(
			"#ifdef \\\n"
			"\n"
			"bad.sv\n"
			"#else\n"
			"-f child.f\n"
			"#else\n"
			"duplicate.sv\n"
			"#elsif FOUND\n"
			"after-else.sv\n"
			"#endif extra\n"
			"#define 1BAD\n"
			"#undef\n"
			"#ifndef ABSENT\n"
			"# svedit-env start\n"
			"exists.sv\n");
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, text);
		EnvExpander env(dir.path(), {});
		const FileListResult result = analyzeFileList(text, path, dir.path(), false, env);
		QCOMPARE(result.warnings, parseFileList(path, dir.path(), false, env).warnings);
		QCOMPARE(result.lines.size(), 16);
		for (int line : {0, 5, 7, 9, 10, 11, 12, 13})
			QCOMPARE(result.lines.at(line).warnings.size(), 1);
		QVERIFY(result.lines.at(0).warnings.first().contains(QStringLiteral("main.f:1：")));
		QVERIFY(result.lines.at(12).warnings.first().contains(QStringLiteral("main.f:13：")));
		for (int line : {1, 2, 3, 4, 6, 8, 14, 15})
			QVERIFY(result.lines.at(line).warnings.isEmpty());
		QCOMPARE(result.lines.at(10).hint, QStringLiteral("未启用"));
		QCOMPARE(result.lines.at(11).hint, QStringLiteral("未启用"));
		QVERIFY(result.warnings.join(QLatin1Char('\n')).contains(QStringLiteral("child.f:1：")));
	}

	void disabledConditionalAnalysisStillFoldsWithoutChangingEnvSemantics() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		for (const QString &name : {QStringLiteral("a"), QStringLiteral("b"),
			QStringLiteral("c"), QStringLiteral("d")})
			writeFile(dir.filePath(QStringLiteral("selected/%1.sv").arg(name)), QString());
		const QString text = QStringLiteral(
			"#define MADE 1\n"
			"#ifdef MADE\n"
			"# svedit-env SRC=wrong\n"
			"$SRC/a.sv\n"
			"#ifndef ABSENT\n"
			"#else\n"
			"$SRC/b.sv\n"
			"#endif\n"
			"#else\n"
			"$SRC/c.sv\n"
			"#endif\n"
			"#undef PRESET\n"
			"#ifdef PRESET\n"
			"$SRC/d.sv\n"
			"#endif\n"
			"# svedit-env SRC=selected\n");
		const QString path = dir.filePath(QStringLiteral("main.f"));
		writeFile(path, text);
		FileListOptions options;
		options.evaluateConditionals = false;
		options.predefined = QStringList{QStringLiteral("PRESET")};
		EnvExpander env(dir.path(), {{QStringLiteral("SRC"), QStringLiteral("project")}});
		const FileListResult result = analyzeFileList(text, path, dir.path(), false, env, options);
		const FileListResult parsed = parseFileList(path, dir.path(), false, env, options);
		QCOMPARE(result.files, parsed.files);
		QCOMPARE(result.files.size(), 4);
		QVERIFY(result.warnings.isEmpty());
		QVERIFY(result.defines.isEmpty());
		QCOMPARE(env.expand(QStringLiteral("$SRC")), QStringLiteral("project"));
		const QVector<int> levels{0, 0, 1, 1, 1, 2, 2, 2, 1, 1, 1, 0, 0, 1, 1, 0, 0};
		QCOMPARE(result.lines.size(), levels.size());
		for (int i = 0; i < levels.size(); ++i) {
			QVERIFY(result.lines.at(i).active);
			QCOMPARE(result.lines.at(i).foldLevel, levels.at(i));
			QCOMPARE(result.lines.at(i).header, i == 1 || i == 4 || i == 12);
		}
		QCOMPARE(result.lines.at(0).hint, QStringLiteral("未启用"));
		QCOMPARE(result.lines.at(11).hint, QStringLiteral("未启用"));
	}

	void envAndNestedListWarningsCarrySourceLocation() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString listPath = QDir(root).filePath(QStringLiteral("main.f"));
		writeFile(listPath, QStringLiteral(
			"$UNDEF_ONE/a.sv\n"
			"+incdir+$UNDEF_TWO/inc\n"
			"-f missing.f\n"));
		EnvExpander env(root, {});
		const FileListResult result = parseFileList(listPath, root, false, env);
		const QString joined = result.warnings.join(QLatin1Char('\n'));
		QVERIFY2(joined.contains(QStringLiteral(
			"%1:1：未定义环境变量 $UNDEF_ONE").arg(listPath)), qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral(
			"%1:2：未定义环境变量 $UNDEF_TWO").arg(listPath)), qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral(
			"%1:3：找不到文件列表").arg(listPath)), qPrintable(joined));
		QVERIFY2(env.warnings().isEmpty(), "带位置的告警必须从汇总中取走，避免重复出现无位置条目");
	}

	void reportsCycleAndMissingNestedList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/a.f"), QStringLiteral("-f b.f\n"));
		writeFile(root + QStringLiteral("/b.f"), QStringLiteral("-f a.f\n-f missing.f\n"));

		EnvExpander env(root, {});
		const FileListResult result = parseFileList(root + QStringLiteral("/a.f"), root, false, env);

		QVERIFY(result.files.isEmpty());
		const QString joined = result.warnings.join(QLatin1Char('\n'));
		QVERIFY(joined.contains(QStringLiteral("循环")));
		QVERIFY(joined.contains(QStringLiteral("找不到文件列表")));
		// 错误发生在 b.f 的两行上：位置应指向调用处，而不是无位置汇总。
		const QString bPath = root + QStringLiteral("/b.f");
		QVERIFY2(joined.contains(QStringLiteral("%1:1：文件列表存在循环引用").arg(bPath)),
			qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral("%1:2：找不到文件列表").arg(bPath)),
			qPrintable(joined));
	}

	// 保留树形条目：父 .f、行号、顺序；同一文件在不同父下各记一条（文件视图要按来源展开）。
	void entriesKeepParentLineAndOrder() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/rtl/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/rtl/b.sv"), QStringLiteral("module b; endmodule\n"));
		writeFile(root + QStringLiteral("/nested.f"),
			QStringLiteral("rtl/b.sv\n"));
		writeFile(root + QStringLiteral("/main.f"),
			QStringLiteral("rtl/a.sv\n"
				"-f nested.f\n"
				"missing.sv\n"));

		EnvExpander env(root, {});
		const FileListResult result = parseFileList(root + QStringLiteral("/main.f"), root,
			false, env);
		const QString main = QFileInfo(root + QStringLiteral("/main.f")).absoluteFilePath();
		const QString nested = QFileInfo(root + QStringLiteral("/nested.f")).absoluteFilePath();
		QCOMPARE(result.entries.size(), 4);
		auto entry = [&](const QString &path, const QString &parent) -> const FileListEntry * {
			for (const FileListEntry &candidate : result.entries) {
				if (candidate.path == path && candidate.parent == parent)
					return &candidate;
			}
			return nullptr;
		};
		const FileListEntry *aMain = entry(QDir(root).filePath(QStringLiteral("rtl/a.sv")), main);
		QVERIFY(aMain != nullptr);
		QCOMPARE(aMain->kind, FileListEntryKind::File);
		QCOMPARE(aMain->line, 0);
		const FileListEntry *nestedEntry = entry(nested, main);
		QVERIFY(nestedEntry != nullptr);
		QCOMPARE(nestedEntry->kind, FileListEntryKind::FileList);
		QCOMPARE(nestedEntry->line, 1);
		const FileListEntry *bNested = entry(QDir(root).filePath(QStringLiteral("rtl/b.sv")), nested);
		QVERIFY(bNested != nullptr);
		QCOMPARE(bNested->line, 0);
		const FileListEntry *missing = entry(QDir(root).filePath(QStringLiteral("missing.sv")), main);
		QVERIFY(missing != nullptr);
		QCOMPARE(missing->line, 2);
		for (int i = 1; i < result.entries.size(); ++i)
			QVERIFY(result.entries.at(i).order > result.entries.at(i - 1).order);
	}
};

QTEST_MAIN(TestFileList)
#include "tst_file_list.moc"
