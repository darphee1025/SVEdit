// .svedit-project：EDA 文本选项、环境变量、base/workspace、文件列表合并与缺失文件记录。
#include "project/ProjectFile.h"
#include "project/LineReference.h"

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

// 引用测试临时设置进程环境，断言提前退出时也恢复原值。
class ReferenceTestEnv {
public:
	ReferenceTestEnv(const char *name, const QByteArray &value = QByteArray())
		: m_name(name), m_previous(qgetenv(name)) {
		if (value.isNull())
			qunsetenv(name);
		else
			qputenv(name, value);
	}
	~ReferenceTestEnv() {
		if (m_previous.isNull())
			qunsetenv(m_name.constData());
		else
			qputenv(m_name.constData(), m_previous);
	}

private:
	QByteArray m_name;
	QByteArray m_previous;
};

} // namespace

class TestProjectConfig : public QObject {
	Q_OBJECT

private slots:
	void resolvedEnvironmentExpandsProjectReferences() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral("module top; endmodule\n"));
		writeFile(root + QStringLiteral("/p.svedit-project"),
			QStringLiteral("-name envtest\n"
				"-env ROOT=${PROJECT_DIR}/rtl\n"
				"-env ALIAS=$ROOT/lib\n"
				"-base .\n"
				"-file top.sv\n"));
		QString error;
		const ResolvedProject project = loadProject(
			root + QStringLiteral("/p.svedit-project"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		const QMap<QString, QString> env = resolvedProjectEnvironment(project.config);
		QCOMPARE(env.value(QStringLiteral("PROJECT_DIR")), QDir(root).absolutePath());
		QCOMPARE(env.value(QStringLiteral("ROOT")),
			QDir(root).absoluteFilePath(QStringLiteral("rtl")));
		QCOMPARE(env.value(QStringLiteral("ALIAS")),
			QDir(root).absoluteFilePath(QStringLiteral("rtl/lib")));
	}

	void expandsEnvironmentAndMergesFilelist() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral("module top; endmodule\n"));
		writeFile(root + QStringLiteral("/rtl/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/rtl/b.sv"), QStringLiteral("module b; endmodule\n"));
		writeFile(root + QStringLiteral("/files.f"),
			QStringLiteral("rtl/a.sv\nrtl/b.sv\nmissing.sv\n"));
		QDir().mkpath(root + QStringLiteral("/inc"));
		writeFile(root + QStringLiteral("/demo.svedit-project"),
			QStringLiteral("# EDA 风格项目文件\n"
				"-name demo\n"
				"-env RTL=${PROJECT_DIR}/rtl\n"
				"-base ${PROJECT_DIR}\n"
				"-workspace ${PROJECT_DIR}\n"
				"-file top.sv\n"
				"-f files.f\n"
				"-include inc\n"
				"-define SIM=1\n"
				"-top top\n"));

		QString error;
		const ResolvedProject project = loadProject(root + QStringLiteral("/demo.svedit-project"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.config.name, QStringLiteral("demo"));
		QCOMPARE(project.config.baseDir, QDir(root).absolutePath());
		QCOMPARE(project.config.workspaceRoot, QDir(root).absolutePath());
		QCOMPARE(project.config.tops, QStringList{QStringLiteral("top")});
		QCOMPARE(project.files.size(), 4);
		QCOMPARE(project.files.at(0), QDir(root).filePath(QStringLiteral("top.sv")));
		QCOMPARE(project.files.at(1), QDir(root).filePath(QStringLiteral("rtl/a.sv")));
		QCOMPARE(project.files.at(2), QDir(root).filePath(QStringLiteral("rtl/b.sv")));
		QCOMPARE(project.files.at(3), QDir(root).filePath(QStringLiteral("missing.sv")));
		QCOMPARE(project.missingFiles, QStringList{QDir(root).filePath(QStringLiteral("missing.sv"))});
		QCOMPARE(project.includeDirs, QStringList{QDir(root).filePath(QStringLiteral("inc"))});
		QCOMPARE(project.defines, QStringList{QStringLiteral("SIM=1")});
	}

	void loadsUvmSourceAndWarnsWhenIncomplete() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb.sv"),
			QStringLiteral("class t; endclass\n"));
		writeFile(root + QStringLiteral("/uvm/src/base/uvm_object.svh"),
			QStringLiteral("class uvm_object; endclass\n"));
		writeFile(root + QStringLiteral("/uvm/src/uvm_pkg.sv"),
			QStringLiteral("`include \"base/uvm_object.svh\"\n"));
		writeFile(root + QStringLiteral("/p.svedit-project"),
			QStringLiteral("-file tb.sv\n-uvm_home uvm\n-uvm\n"));

		QString error;
		const ResolvedProject project = loadProject(root + QStringLiteral("/p.svedit-project"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QVERIFY(project.config.uvmEnabled);
		QCOMPARE(project.config.uvmHome, QDir(root).filePath(QStringLiteral("uvm")));
		QCOMPARE(project.uvmFiles.size(), 2);
		QVERIFY(project.uvmFiles.contains(QDir(root).filePath(
			QStringLiteral("uvm/src/base/uvm_object.svh"))));
		QCOMPARE(project.files.size(), 3);

		writeFile(root + QStringLiteral("/home-only.svedit-project"),
			QStringLiteral("-file tb.sv\n-uvm_home uvm\n"));
		const ResolvedProject homeOnly = loadProject(
			root + QStringLiteral("/home-only.svedit-project"), &error);
		QVERIFY(homeOnly.uvmFiles.isEmpty());
		bool warned = false;
		for (const QString &warning : homeOnly.warnings) {
			if (warning.contains(QStringLiteral("未加 -uvm")))
				warned = true;
		}
		QVERIFY(warned);

		writeFile(root + QStringLiteral("/enabled-only.svedit-project"),
			QStringLiteral("-file tb.sv\n-uvm\n"));
		const ResolvedProject enabledOnly = loadProject(
			root + QStringLiteral("/enabled-only.svedit-project"), &error);
		QVERIFY(enabledOnly.uvmFiles.isEmpty());
		warned = false;
		for (const QString &warning : enabledOnly.warnings) {
			if (warning.contains(QStringLiteral("同时设置 -uvm_home")))
				warned = true;
		}
		QVERIFY(warned);
	}

	void supportsQuotedPathsCommentsAndBareFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/rtl dir/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/p.svedit-project"),
			QStringLiteral("# 注释\n"
				"-name \"Demo Project\"   # 行尾注释\n"
				"-file \"rtl dir/a.sv\"\n"
				"-top top\n"));

		QString error;
		const ResolvedProject project = loadProject(root + QStringLiteral("/p.svedit-project"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.config.name, QStringLiteral("Demo Project"));
		QCOMPARE(project.files, QStringList{QDir(root).filePath(QStringLiteral("rtl dir/a.sv"))});
	}

	void filelistBaseCanUseContainingDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/lists/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/lists/list.f"), QStringLiteral("a.sv\n"));
		writeFile(root + QStringLiteral("/p.svedit-project"),
			QStringLiteral("-filelistBase file\n-f lists/list.f\n"));

		QString error;
		const ResolvedProject project = loadProject(root + QStringLiteral("/p.svedit-project"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.files, QStringList{QDir(root).filePath(QStringLiteral("lists/a.sv"))});
	}

	void generatedHeaderIsCommentOnlyAndParses() {
		const QString header = projectFileCommentHeader();
		QVERIFY(header.contains(QStringLiteral("-filelistBase")));
		QVERIFY(header.contains(QStringLiteral("示例")));
		for (const QString &line : header.split(QLatin1Char('\n'))) {
			if (!line.trimmed().isEmpty())
				QVERIFY2(line.startsWith(QLatin1Char('#')), qPrintable(line));
		}

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/generated.svedit-project"),
			header + QStringLiteral("-name generated\n-base .\n-file a.sv\n"));
		QString error;
		const ResolvedProject project = loadProject(root + QStringLiteral("/generated.svedit-project"),
			&error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.config.name, QStringLiteral("generated"));
		QCOMPARE(project.files, QStringList{QDir(root).filePath(QStringLiteral("a.sv"))});
		QVERIFY(project.warnings.isEmpty());
	}

	void reportsEmptyOrUnknownProject() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/empty.svedit-project"), QStringLiteral("# 只有注释\n"));
		writeFile(root + QStringLiteral("/unknown.svedit-project"), QStringLiteral("-mystery value\n"));

		QString error;
		const ResolvedProject empty = loadProject(root + QStringLiteral("/empty.svedit-project"), &error);
		QVERIFY(!error.isEmpty());
		QVERIFY(empty.files.isEmpty());

		error.clear();
		const ResolvedProject unknown = loadProject(root + QStringLiteral("/unknown.svedit-project"), &error);
		QVERIFY(!error.isEmpty());
		QVERIFY(!unknown.warnings.isEmpty());
		QVERIFY(unknown.files.isEmpty());
	}

	void warningsCarryConfigAndFileListLineLocations() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/a.sv"), QStringLiteral("module a; endmodule\n"));
		const QString listPath = root + QStringLiteral("/list.f");
		writeFile(listPath, QStringLiteral("$UNDEF_IN_LIST/a.sv\n"));
		const QString projectPath = root + QStringLiteral("/p.svedit-project");
		writeFile(projectPath, QStringLiteral(
			"-mystery x\n"
			"-file a.sv\n"
			"-f $UNDEF_DIR/list.f\n"
			"-f missing-list.f\n"
			"-f list.f\n"));

		QString error;
		const ResolvedProject project = loadProject(projectPath, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		const QString joined = project.warnings.join(QLatin1Char('\n'));
		QVERIFY2(joined.contains(QStringLiteral("%1:1：忽略未知项目选项").arg(projectPath)),
			qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral("%1:3：未定义环境变量 $UNDEF_DIR").arg(projectPath)),
			qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral("%1:4：找不到文件列表").arg(projectPath)),
			qPrintable(joined));
		QVERIFY2(joined.contains(QStringLiteral("%1:1：未定义环境变量 $UNDEF_IN_LIST").arg(listPath)),
			qPrintable(joined));
	}

	void directFilelistUsesBaseAndWorkspace() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/proj/rtl/a.sv"), QStringLiteral("module a; endmodule\n"));
		writeFile(root + QStringLiteral("/proj/file.f"), QStringLiteral("rtl/a.sv\n"));

		QString error;
		const ResolvedProject project = loadFileListProject(root + QStringLiteral("/proj/file.f"),
			root + QStringLiteral("/proj"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.files, QStringList{QDir(root).filePath(QStringLiteral("proj/rtl/a.sv"))});
		QCOMPARE(project.config.baseDir, QDir(root).filePath(QStringLiteral("proj")));
		QCOMPARE(project.config.workspaceRoot, QDir(root).filePath(QStringLiteral("proj")));
	}

	void resolvesTildeAndAbsolutePaths() {
		const QString home = QDir::homePath();
		QCOMPARE(resolvePath(QStringLiteral("~/x"), QStringLiteral("/tmp")),
			QDir::cleanPath(home + QStringLiteral("/x")));
		QCOMPARE(resolvePath(QStringLiteral("/abs/y"), QStringLiteral("/tmp")),
			QStringLiteral("/abs/y"));
	}

	void refProjectEnv() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const ReferenceTestEnv processRoot("SVEDIT_TEST_REF_ROOT", "/wrong-process-root");
		const ReferenceTestEnv processProjectDir("PROJECT_DIR", "/wrong-project-dir");
		const QString top = root + QStringLiteral("/rtl/top.sv");
		const QString list = root + QStringLiteral("/lists/nested.f");
		writeFile(top, QStringLiteral("module top; endmodule\n"));
		writeFile(list, QStringLiteral("${SVEDIT_TEST_REF_RTL}/top.sv\n"));
		QVERIFY(QDir().mkpath(root + QStringLiteral("/base")));
		writeFile(root + QStringLiteral("/p.svedit-project"),
			QStringLiteral("-env SVEDIT_TEST_REF_ROOT=${PROJECT_DIR}\n"
				"-env SVEDIT_TEST_REF_RTL=$SVEDIT_TEST_REF_ROOT/rtl\n"
				"-env PROJECT_DIR=/wrong-env-project-dir\n"
				"-base ${PROJECT_DIR}/base\n"
				"-f ${PROJECT_DIR}/lists/nested.f\n"));
		QString error;
		const ResolvedProject project = loadProject(root + QStringLiteral("/p.svedit-project"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.files, QStringList{top});
		for (const QString &line : {QStringLiteral("$SVEDIT_TEST_REF_ROOT/rtl/top.sv"),
			QStringLiteral("${SVEDIT_TEST_REF_RTL}/top.sv"),
			QStringLiteral("${PROJECT_DIR}/rtl/top.sv")}) {
			const LineReference ref = referenceAtLine(list, line, 0,
				project.config.baseDir, &project.config);
			QCOMPARE(ref.path, project.files.first());
			QVERIFY(ref.exists);
			QVERIFY(ref.unresolvedVariables.isEmpty());
		}
		// 活动项目目录只控制变量；显式 base 和默认文档目录仍各自生效。
		QCOMPARE(referenceAtLine(list, QStringLiteral("local.sv"), 0,
			project.config.baseDir, &project.config).path, root + QStringLiteral("/base/local.sv"));
		QCOMPARE(referenceAtLine(list, QStringLiteral("local.sv"), 0,
			QString(), &project.config).path, root + QStringLiteral("/lists/local.sv"));
	}

	void refMissingEnv() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const ReferenceTestEnv missing("SVEDIT_TEST_REF_MISSING");
		const ReferenceTestEnv other("SVEDIT_TEST_REF_OTHER");
		ProjectConfig project;
		project.projectDir = dir.path();
		project.env.insert(QStringLiteral("ALIAS"),
			QStringLiteral("${SVEDIT_TEST_REF_MISSING}/$SVEDIT_TEST_REF_OTHER/$SVEDIT_TEST_REF_MISSING"));
		const LineReference ref = referenceAtLine(dir.filePath(QStringLiteral("nested/files.f")),
			QStringLiteral("-f $ALIAS/files.f"), 0, dir.path(), &project);
		QCOMPARE(ref.unresolvedVariables, (QStringList{QStringLiteral("SVEDIT_TEST_REF_MISSING"),
			QStringLiteral("SVEDIT_TEST_REF_OTHER")}));
		QVERIFY(!ref.exists);
		QVERIFY(ref.isFileList);
		QVERIFY(ref.path.contains(QStringLiteral("${SVEDIT_TEST_REF_MISSING}")));
	}

	void refProcessEnv() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		writeFile(dir.filePath(QStringLiteral("rtl/top.sv")), QStringLiteral("module top; endmodule\n"));
		const ReferenceTestEnv root("SVEDIT_TEST_REF_ROOT", dir.path().toLocal8Bit());
		const ReferenceTestEnv rtl("SVEDIT_TEST_REF_RTL", "${SVEDIT_TEST_REF_ROOT}/rtl");
		const ReferenceTestEnv alias("SVEDIT_TEST_REF_ALIAS", "$SVEDIT_TEST_REF_RTL");
		const ReferenceTestEnv processProjectDir("PROJECT_DIR", "/wrong-project-dir");
		const QString document = dir.filePath(QStringLiteral("files.f"));
		const LineReference ref = referenceAtLine(document, QStringLiteral("$SVEDIT_TEST_REF_ALIAS/top.sv"), 0);
		QCOMPARE(ref.path, dir.filePath(QStringLiteral("rtl/top.sv")));
		QVERIFY(ref.exists);
		QVERIFY(ref.unresolvedVariables.isEmpty());
		QCOMPARE(referenceAtLine(document, QStringLiteral("${PROJECT_DIR}/rtl/top.sv"), 0).path, ref.path);
		ProjectConfig project;
		project.projectDir = dir.path();
		// 活动项目未定义的变量仍回退到进程环境。
		QCOMPARE(referenceAtLine(document, QStringLiteral("$SVEDIT_TEST_REF_ALIAS/top.sv"), 0,
			QString(), &project).path, ref.path);
	}

	void refEscapedDollar() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const ReferenceTestEnv known("SVEDIT_TEST_REF_LITERAL", "should-not-expand");
		const ReferenceTestEnv missing("SVEDIT_TEST_REF_MISSING");
		const ReferenceTestEnv process("SVEDIT_TEST_REF_PROCESS", "$$SVEDIT_TEST_REF_LITERAL");
		ProjectConfig project;
		project.projectDir = dir.path();
		project.env.insert(QStringLiteral("LITERAL"), QStringLiteral("$$SVEDIT_TEST_REF_LITERAL"));
		project.env.insert(QStringLiteral("ALIAS"), QStringLiteral("${LITERAL}"));
		project.env.insert(QStringLiteral("PROCESS_ALIAS"), QStringLiteral("$SVEDIT_TEST_REF_PROCESS"));
		const QString document = dir.filePath(QStringLiteral("files.f"));
		for (const QString &line : {QStringLiteral("$$SVEDIT_TEST_REF_LITERAL/top.sv"),
			QStringLiteral("$ALIAS/top.sv"), QStringLiteral("$SVEDIT_TEST_REF_PROCESS/top.sv"),
			QStringLiteral("$PROCESS_ALIAS/top.sv")}) {
			const LineReference ref = referenceAtLine(document, line, 0, QString(), &project);
			QCOMPARE(ref.path, dir.filePath(QStringLiteral("$SVEDIT_TEST_REF_LITERAL/top.sv")));
			QVERIFY(ref.unresolvedVariables.isEmpty());
		}
		const LineReference ref = referenceAtLine(document,
			QStringLiteral("$${SVEDIT_TEST_REF_MISSING}/$$SVEDIT_TEST_REF_MISSING/top.sv"), 0);
		QCOMPARE(ref.path, dir.filePath(QStringLiteral("${SVEDIT_TEST_REF_MISSING}/$SVEDIT_TEST_REF_MISSING/top.sv")));
		QVERIFY(ref.unresolvedVariables.isEmpty());
	}

	void refCyclicEnv() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		ProjectConfig project;
		project.projectDir = dir.path();
		project.env.insert(QStringLiteral("FIRST"), QStringLiteral("${SECOND}"));
		project.env.insert(QStringLiteral("SECOND"), QStringLiteral("$FIRST"));
		const QString document = dir.filePath(QStringLiteral("files.f"));
		const LineReference ref = referenceAtLine(document, QStringLiteral("$FIRST/top.sv"), 0,
			QString(), &project);
		QCOMPARE(ref.unresolvedVariables, QStringList{QStringLiteral("FIRST")});
		const ReferenceTestEnv process("SVEDIT_TEST_REF_LOOP", "$SVEDIT_TEST_REF_LOOP/more");
		const LineReference loop = referenceAtLine(document, QStringLiteral("$SVEDIT_TEST_REF_LOOP/top.sv"), 0);
		QCOMPARE(loop.unresolvedVariables, QStringList{QStringLiteral("SVEDIT_TEST_REF_LOOP")});
		QVERIFY(loop.path.size() < document.size() + 100);
	}
};

QTEST_MAIN(TestProjectConfig)
#include "tst_project_config.moc"
