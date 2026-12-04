// 项目配置/文件列表行内路径解析测试。
#include "project/LineReference.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using svedit::project::LineReference;
using svedit::project::referenceAtLine;

class TestProjectLineReference : public QObject {
	Q_OBJECT

private:
	static void touch(const QString &path, const QByteArray &data = {}) {
		QDir().mkpath(QFileInfo(path).absolutePath());
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(data);
	}

private slots:
	void resolvesQuotedAndBareFileListEntries() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString top = QDir(root).filePath(QStringLiteral("rtl/top.sv"));
		const QString list = QDir(root).filePath(QStringLiteral("rtl/files.f"));
		touch(top, "module top; endmodule\n");
		touch(list, "top.sv\n");
		const QString document = QDir(root).filePath(QStringLiteral("rtl/files.f"));

		const LineReference bare = referenceAtLine(document, QStringLiteral("top.sv"), 2);
		QCOMPARE(bare.path, top);
		QVERIFY(bare.exists);
		QVERIFY(!bare.isDirectory);
		QVERIFY(!bare.isFileList);

		const LineReference quoted = referenceAtLine(document,
			QStringLiteral("  \"top.sv\"   // source"), 4);
		QCOMPARE(quoted.path, top);
	}

	void resolvesOptionsInProjectAndFileList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString inc = QDir(root).filePath(QStringLiteral("inc"));
		const QString nested = QDir(root).filePath(QStringLiteral("rtl/sub.f"));
		QVERIFY(QDir().mkpath(inc));
		touch(nested, "a.sv\n");
		const QString project = QDir(root).filePath(QStringLiteral("demo.svedit-project"));

		const LineReference include = referenceAtLine(project,
			QStringLiteral("+incdir+inc"), 3);
		QCOMPARE(include.path, inc);
		QVERIFY(include.exists);
		QVERIFY(include.isDirectory);

		const LineReference list = referenceAtLine(project, QStringLiteral("-f rtl/sub.f"), 0);
		QCOMPARE(list.path, nested);
		QVERIFY(list.isFileList);
	}

	void expandsNestedEnvironmentVariables() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		QVERIFY(QDir().mkpath(root + QStringLiteral("/design")));
		touch(root + QStringLiteral("/design/design_rtl.f"), "top.sv\n");
		const QString project = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		touch(project);

		qputenv("SVEDIT_TEST_DV_ROOT", root.toLocal8Bit());
		qputenv("SVEDIT_TEST_DV_PATH", "$SVEDIT_TEST_DV_ROOT/design");
		const LineReference ref = referenceAtLine(project,
			QStringLiteral("-f $SVEDIT_TEST_DV_PATH/design_rtl.f"), 4);
		qunsetenv("SVEDIT_TEST_DV_PATH");
		qunsetenv("SVEDIT_TEST_DV_ROOT");
		QCOMPARE(ref.path, root + QStringLiteral("/design/design_rtl.f"));
		QVERIFY(ref.exists);
		QVERIFY(ref.isFileList);
	}

	void reportsUnresolvedEnvironmentVariables() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString project = QDir(dir.path()).filePath(QStringLiteral("demo.svedit-project"));
		touch(project);
		qunsetenv("SVEDIT_TEST_MISSING_VAR");
		const LineReference ref = referenceAtLine(project,
			QStringLiteral("-f $SVEDIT_TEST_MISSING_VAR/design_rtl.f"), 4);
		QVERIFY(!ref.path.isEmpty());
		QVERIFY(!ref.exists);
		QCOMPARE(ref.unresolvedVariables,
			QStringList{QStringLiteral("SVEDIT_TEST_MISSING_VAR")});
	}

	void ignoresCommentsAndUnrelatedOptions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString project = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		QVERIFY(referenceAtLine(project, QStringLiteral("# -f missing.f"), 3).path.isEmpty());
		QVERIFY(referenceAtLine(project, QStringLiteral("-sverilog +define+FOO"), 2).path.isEmpty());
	}
};

QTEST_GUILESS_MAIN(TestProjectLineReference)
#include "tst_project_line_reference.moc"
