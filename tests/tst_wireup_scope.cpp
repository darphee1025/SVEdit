// 接线数据源：WireUpScope 只从项目索引 + HDL 解析取数，不需要模块图窗口。
#include "diagram/WireUpScope.h"
#include "project/ProjectIndex.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;
using namespace svedit::diagram;

namespace {

bool writeFile(const QString &path, const QString &text) {
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return false;
	return file.write(text.toUtf8()) >= 0;
}

project::ProjectIndex buildIndex(const QString &root, const QStringList &files,
	const QStringList &tops = QStringList{QStringLiteral("top")}) {
	project::ResolvedProject resolved;
	resolved.config.baseDir = root;
	resolved.config.workspaceRoot = root;
	resolved.config.tops = tops;
	resolved.files = files;
	project::ProjectIndex index;
	index.build(resolved);
	return index;
}

} // namespace

class TestWireUpScope : public QObject {
	Q_OBJECT
private slots:
	// 父文件、子实例、各自的定义文件与端口都从索引解析出来
	void resolvesParentInstancesAndPorts() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		const QString aFile = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString bFile = QDir(dir.path()).filePath(QStringLiteral("b.sv"));
		QVERIFY(writeFile(topFile, QStringLiteral(
			"module top(input logic clk);\n"
			"  wire dout;\n"
			"  m_a u_a (.clk(clk), .dout (dout));\n"
			"  m_b u_b (.clk(clk), .din (dout));\n"
			"endmodule\n")));
		QVERIFY(writeFile(aFile, QStringLiteral(
			"module m_a(input logic clk, output logic [7:0] dout);\nendmodule\n")));
		QVERIFY(writeFile(bFile, QStringLiteral(
			"module m_b(input logic clk, input logic din);\nendmodule\n")));

		const project::ProjectIndex index
			= buildIndex(dir.path(), {topFile, aFile, bFile});

		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			QString(), QString());
		QVERIFY(scope.isValid());
		QCOMPARE(scope.parentModule, QStringLiteral("top"));
		QVERIFY2(scope.parentFile.endsWith(QStringLiteral("top.sv")),
			qPrintable(scope.parentFile));
		QCOMPARE(scope.instances.size(), 2);

		const int a = scope.instanceIndex(QStringLiteral("u_a"));
		QVERIFY(a >= 0);
		QCOMPARE(scope.instances.at(a).moduleName, QStringLiteral("m_a"));
		QVERIFY2(scope.instances.at(a).definitionFile.endsWith(QStringLiteral("a.sv")),
			qPrintable(scope.instances.at(a).definitionFile));
		// 端口表来自**子模块的定义文件**，不是父文件
		QCOMPARE(scope.instances.at(a).ports.size(), 2);
		QCOMPARE(scope.instances.at(a).ports.at(1).name, QStringLiteral("dout"));
		QCOMPARE(scope.instances.at(a).ports.at(1).direction, QStringLiteral("output"));
		QCOMPARE(scope.instances.at(a).ports.at(1).width, QStringLiteral("[7:0]"));

		const int b = scope.instanceIndex(QStringLiteral("u_b"));
		QVERIFY(b >= 0);
		QVERIFY(scope.instances.at(b).definitionFile.endsWith(QStringLiteral("b.sv")));
	}

	// 当前编辑器原文优先：刚加、还没保存也没进索引的实例也算数
	void unsavedEditorTextWins() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		const QString aFile = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		QVERIFY(writeFile(topFile, QStringLiteral(
			"module top(input logic clk);\n  m_a u_a (.clk(clk));\nendmodule\n")));
		QVERIFY(writeFile(aFile,
			QStringLiteral("module m_a(input logic clk);\nendmodule\n")));

		const project::ProjectIndex index = buildIndex(dir.path(), {topFile, aFile});

		const QString edited = QStringLiteral(
			"module top(input logic clk);\n"
			"  m_a u_a (.clk(clk));\n"
			"  m_a u_b (.clk(clk));\n"
			"endmodule\n");
		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			topFile, edited);
		QVERIFY(scope.isValid());
		QCOMPARE(scope.instances.size(), 2);
		QVERIFY(scope.instanceIndex(QStringLiteral("u_b")) >= 0);
	}

	// 子模块没有定义：范围仍可用（父模块在），端口留空并给出告警
	void missingDefinitionKeepsScopeUsable() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QVERIFY(writeFile(topFile, QStringLiteral(
			"module top(input logic clk);\n  m_missing u_x (.clk(clk));\nendmodule\n")));

		const project::ProjectIndex index = buildIndex(dir.path(), {topFile});

		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			QString(), QString());
		QVERIFY(scope.isValid());
		QCOMPARE(scope.instances.size(), 1);
		QVERIFY(scope.instances.first().ports.isEmpty());
		QVERIFY2(!scope.warnings.isEmpty(), "解析不到模块定义时要留一条告警");
	}

	// 父模块都找不到：范围无效，并给出告警而不是返回一个空壳
	void unknownParentIsReported() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const project::ProjectIndex index = buildIndex(dir.path(), {});
		const WireUpScope scope = buildWireUpScope(QStringLiteral("nope"), index,
			QString(), QString());
		QVERIFY(!scope.isValid());
		QVERIFY(!scope.warnings.isEmpty());
	}
};

QTEST_MAIN(TestWireUpScope)
#include "tst_wireup_scope.moc"