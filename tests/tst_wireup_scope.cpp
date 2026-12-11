// 接线数据源：WireUpScope 只从项目索引 + HDL 解析取数，不需要模块图窗口。
#include "diagram/WireUpPlan.h"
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

	// 后代实例：路径、深度、各自模块的端口与定义文件都要齐，目标才能挑任意层级
	void descendantsCarryPathAndPorts() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		const QString cFile = QDir(dir.path()).filePath(QStringLiteral("c.sv"));
		const QString dFile = QDir(dir.path()).filePath(QStringLiteral("d.sv"));
		QVERIFY(writeFile(topFile, QStringLiteral(
			"module top(input logic clk);\n  m_c u_c (.clk(clk));\nendmodule\n")));
		QVERIFY(writeFile(cFile, QStringLiteral(
			"module m_c(input logic clk, input logic x);\n"
			"  m_d u_d (.clk(clk), .flag (x));\nendmodule\n")));
		QVERIFY(writeFile(dFile, QStringLiteral(
			"module m_d(input logic clk, input logic flag);\nendmodule\n")));

		const project::ProjectIndex index = buildIndex(dir.path(), {topFile, cFile, dFile});
		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			QString(), QString());
		QVERIFY(scope.isValid());
		QCOMPARE(scope.instances.size(), 2); // u_c + 它的子实例 u_d

		const int c = scope.indexForPath({QStringLiteral("u_c")});
		QVERIFY(c >= 0);
		QVERIFY(scope.instances.at(c).direct());
		QVERIFY(scope.instances.at(c).definitionFile.endsWith(QStringLiteral("c.sv")));

		const int d = scope.indexForPath({QStringLiteral("u_c"), QStringLiteral("u_d")});
		QVERIFY(d >= 0);
		QVERIFY(!scope.instances.at(d).direct());
		QCOMPARE(scope.instances.at(d).depth(), 2);
		QCOMPARE(scope.instances.at(d).pathText(), QStringLiteral("u_c.u_d"));
		QCOMPARE(scope.instances.at(d).moduleName, QStringLiteral("m_d"));
		QVERIFY(scope.instances.at(d).definitionFile.endsWith(QStringLiteral("d.sv")));
		QCOMPARE(scope.instances.at(d).ports.size(), 2);
		QCOMPARE(scope.instances.at(d).ports.at(1).name, QStringLiteral("flag"));
		// 源实例只能选直接子实例
		QCOMPARE(scope.instanceIndex(QStringLiteral("u_d")), -1);
	}

	// 跨层展开：目标深两层 → 两跳，中间模块拿到一个端口，最后一跳落在目标端口上
	void crossLevelHopsThreadThroughIntermediateModule() {
		WireUpScope scope;
		scope.parentModule = QStringLiteral("top");
		scope.parentFile = QStringLiteral("/tmp/top.sv");

		WireUpInstance a;
		a.path = QStringList{QStringLiteral("u_a")};
		a.instanceName = QStringLiteral("u_a");
		a.moduleName = QStringLiteral("m_a");
		a.definitionFile = QStringLiteral("/tmp/a.sv");
		a.ports.append(WireUpPort{QStringLiteral("dout"), QStringLiteral("output"), QString()});
		scope.instances.append(a);

		WireUpInstance c;
		c.path = QStringList{QStringLiteral("u_c")};
		c.instanceName = QStringLiteral("u_c");
		c.moduleName = QStringLiteral("m_c");
		c.definitionFile = QStringLiteral("/tmp/c.sv");
		scope.instances.append(c);

		WireUpInstance d;
		d.path = QStringList{QStringLiteral("u_c"), QStringLiteral("u_d")};
		d.instanceName = QStringLiteral("u_d");
		d.moduleName = QStringLiteral("m_d");
		d.definitionFile = QStringLiteral("/tmp/d.sv");
		d.ports.append(WireUpPort{QStringLiteral("flag"), QStringLiteral("input"), QString()});
		scope.instances.append(d);

		QString error;
		const QVector<WireHop> hops = buildWireHops(scope, QStringLiteral("u_a"),
			QStringLiteral("dout"), {QStringLiteral("u_c"), QStringLiteral("u_d")},
			QStringLiteral("flag"), QString(), QString(), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(hops.size(), 2);

		// 第一跳：父模块 top 里，u_a.dout → u_c 上新建的端口
		QCOMPARE(hops.at(0).parentModule, QStringLiteral("top"));
		QCOMPARE(hops.at(0).fromInstance, QStringLiteral("u_a"));
		QCOMPARE(hops.at(0).toInstance, QStringLiteral("u_c"));
		QVERIFY(hops.at(0).toPort.isEmpty());
		QCOMPARE(hops.at(0).newToPort.name, QStringLiteral("flag"));
		QCOMPARE(hops.at(0).newToPort.direction, QStringLiteral("input"));

		// 第二跳：父模块变成 m_c，源端是 m_c 自己的端口（fromInstance 为空）
		QCOMPARE(hops.at(1).parentModule, QStringLiteral("m_c"));
		QVERIFY(hops.at(1).parentFile.endsWith(QStringLiteral("c.sv")));
		QVERIFY(hops.at(1).fromInstance.isEmpty());
		QCOMPARE(hops.at(1).fromPort, QStringLiteral("flag"));
		QCOMPARE(hops.at(1).toInstance, QStringLiteral("u_d"));
		QCOMPARE(hops.at(1).toPort, QStringLiteral("flag"));
	}

	// 同层目标仍然是一跳；同一个实例当目标要报错
	void sameLevelStaysOneHopAndSelfIsRejected() {
		WireUpScope scope;
		scope.parentModule = QStringLiteral("top");
		scope.parentFile = QStringLiteral("/tmp/top.sv");
		for (const QString &name : {QStringLiteral("u_a"), QStringLiteral("u_b")}) {
			WireUpInstance item;
			item.path = QStringList{name};
			item.instanceName = name;
			item.moduleName = QStringLiteral("m_%1").arg(name.right(1));
			item.definitionFile = QStringLiteral("/tmp/%1.sv").arg(name);
			item.ports.append(WireUpPort{QStringLiteral("dout"), QStringLiteral("output"), QString()});
			item.ports.append(WireUpPort{QStringLiteral("din"), QStringLiteral("input"), QString()});
			scope.instances.append(item);
		}

		QString error;
		const QVector<WireHop> single = buildWireHops(scope, QStringLiteral("u_a"),
			QStringLiteral("dout"), {QStringLiteral("u_b")}, QStringLiteral("din"),
			QString(), QString(), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(single.size(), 1);
		QCOMPARE(single.first().toPort, QStringLiteral("din"));
		QCOMPARE(single.first().parentModule, QStringLiteral("top"));

		const QVector<WireHop> self = buildWireHops(scope, QStringLiteral("u_a"),
			QStringLiteral("dout"), {QStringLiteral("u_a")}, QStringLiteral("din"),
			QString(), QString(), &error);
		QVERIFY(self.isEmpty());
		QVERIFY(!error.isEmpty());
	}

	// 端到端：跨层 hop 真的能落成文本——中间模块加端口 + 两侧各一条连接
	void crossLevelChainProducesEditsInEveryFile() {
		WireUpScope scope;
		scope.parentModule = QStringLiteral("top");
		scope.parentFile = QStringLiteral("top.sv");

		WireUpInstance a;
		a.path = QStringList{QStringLiteral("u_a")};
		a.instanceName = QStringLiteral("u_a");
		a.moduleName = QStringLiteral("m_a");
		a.definitionFile = QStringLiteral("a.sv");
		a.ports.append(WireUpPort{QStringLiteral("dout"), QStringLiteral("output"), QString()});
		scope.instances.append(a);

		WireUpInstance c;
		c.path = QStringList{QStringLiteral("u_c")};
		c.instanceName = QStringLiteral("u_c");
		c.moduleName = QStringLiteral("m_c");
		c.definitionFile = QStringLiteral("c.sv");
		scope.instances.append(c);

		WireUpInstance d;
		d.path = QStringList{QStringLiteral("u_c"), QStringLiteral("u_d")};
		d.instanceName = QStringLiteral("u_d");
		d.moduleName = QStringLiteral("m_d");
		d.definitionFile = QStringLiteral("d.sv");
		d.ports.append(WireUpPort{QStringLiteral("flag"), QStringLiteral("input"), QString()});
		scope.instances.append(d);

		QHash<QString, QString> texts;
		// 源端口刻意还没连：已连的端口接线器只警告不重复添加（改线是另一件事）。
		texts.insert(QStringLiteral("top.sv"), QStringLiteral(
			"module top(input logic clk);\n"
			"  m_a u_a (.clk(clk));\n"
			"  m_c u_c (.clk(clk));\n"
			"endmodule\n"));
		texts.insert(QStringLiteral("a.sv"), QStringLiteral(
			"module m_a(input logic clk, output logic dout);\nendmodule\n"));
		texts.insert(QStringLiteral("c.sv"), QStringLiteral(
			"module m_c(input logic clk);\n"
			"  m_d u_d (.clk(clk));\nendmodule\n"));
		texts.insert(QStringLiteral("d.sv"), QStringLiteral(
			"module m_d(input logic clk, input logic flag);\nendmodule\n"));

		QString error;
		const QVector<WireHop> hops = buildWireHops(scope, QStringLiteral("u_a"),
			QStringLiteral("dout"), {QStringLiteral("u_c"), QStringLiteral("u_d")},
			QStringLiteral("flag"), QString(), QString(), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		const WirePlan plan = buildWirePlan(hops, texts);
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QStringLiteral("; "))));

		// 每个文件都要改：top（wire + 两条连接）、c（端口表 + wire + 连接）、
		// a.sv / d.sv 只是被引用，不该被改。
		QVERIFY(plan.touchedFiles.contains(QStringLiteral("top.sv")));
		QVERIFY(plan.touchedFiles.contains(QStringLiteral("c.sv")));
		QVERIFY(!plan.touchedFiles.contains(QStringLiteral("a.sv")));
		QVERIFY(!plan.touchedFiles.contains(QStringLiteral("d.sv")));

		bool parentWire = false;
		bool parentFrom = false;
		bool parentTo = false;
		bool middlePort = false;
		bool middleWire = false;
		bool middleConnect = false;
		for (const WireEdit &edit : plan.edits) {
			if (edit.file == QStringLiteral("top.sv")) {
				parentWire = parentWire || edit.text.contains(QStringLiteral("wire flag;"));
				parentFrom = parentFrom || edit.text.contains(QStringLiteral(".dout (flag)"));
				parentTo = parentTo || edit.text.contains(QStringLiteral(".flag (flag)"));
			} else if (edit.file == QStringLiteral("c.sv")) {
				middlePort = middlePort || edit.text.contains(QStringLiteral("input logic flag"));
				middleWire = middleWire || edit.text.contains(QStringLiteral("wire flag;"));
				middleConnect = middleConnect
					|| edit.text.contains(QStringLiteral(".flag (flag)"));
			}
		}
		QVERIFY2(parentWire && parentFrom && parentTo, "父层要 wire + 两条连接");
		QVERIFY2(middlePort, "中间模块要加输入端口");
		QVERIFY2(middleWire && middleConnect, "中间模块体内要有 wire 与连接");
	}

	// 不按深度剪枝：八层链路要全部展开出来
	void deepChainIsNotTruncated() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const int levels = 8;
		QStringList files;
		for (int level = 0; level < levels; ++level) {
			const QString file = QDir(dir.path()).filePath(
				QStringLiteral("m%1.sv").arg(level));
			QString text = QStringLiteral("module m%1(input logic clk);\n").arg(level);
			if (level + 1 < levels) {
				text += QStringLiteral("  m%1 u%1 (.clk(clk));\n").arg(level + 1);
			}
			text += QStringLiteral("endmodule\n");
			QVERIFY(writeFile(file, text));
			files.append(file);
		}
		const project::ProjectIndex index = buildIndex(dir.path(), files,
			QStringList{QStringLiteral("m0")});
		const WireUpScope scope = buildWireUpScope(QStringLiteral("m0"), index,
			QString(), QString());
		QVERIFY(scope.isValid());
		QCOMPARE(scope.instances.size(), levels - 1);
		QStringList deepest;
		for (int level = 1; level < levels; ++level)
			deepest.append(QStringLiteral("u%1").arg(level));
		QVERIFY2(scope.indexForPath(deepest) >= 0, "最后一层也要在树里");
		QCOMPARE(scope.instances.at(scope.indexForPath(deepest)).depth(), levels - 1);
	}

	// 大设计懒加载：超预算就只展开完第一层，更深的按需解析（resolvePath / childrenOf）
	void bigDesignLoadsFirstLevelOnly() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QString topText = QStringLiteral("module top(input logic clk);\n");
		for (int i = 0; i < 10; ++i)
			topText += QStringLiteral("  m_x u_x%1 (.clk(clk));\n").arg(i);
		topText += QStringLiteral("endmodule\n");
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QVERIFY(writeFile(topFile, topText));

		QString xText = QStringLiteral("module m_x(input logic clk);\n");
		for (int i = 0; i < 50; ++i)
			xText += QStringLiteral("  m_y u_y%1 (.clk(clk));\n").arg(i);
		xText += QStringLiteral("endmodule\n");
		const QString xFile = QDir(dir.path()).filePath(QStringLiteral("x.sv"));
		QVERIFY(writeFile(xFile, xText));
		const QString yFile = QDir(dir.path()).filePath(QStringLiteral("y.sv"));
		QVERIFY(writeFile(yFile, QStringLiteral(
			"module m_y(input logic clk, input logic d);\nendmodule\n")));

		const project::ProjectIndex index = buildIndex(dir.path(), {topFile, xFile, yFile});
		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			QString(), QString());
		QVERIFY(scope.isValid());
		// 10 个第一层；第二层有 500 个，超预算 300，所以停在第 1 层
		QCOMPARE(scope.instances.size(), 10);
		QCOMPARE(scope.loadedDepth, 1);
		QVERIFY(scope.hasLazyChildren);

		// 没预先展开的深层也能按路径解析出来（目标照样可选、可接线）
		WireUpInstance deep;
		QVERIFY(scope.resolvePath({QStringLiteral("u_x3"), QStringLiteral("u_y7")}, &deep));
		QCOMPARE(deep.moduleName, QStringLiteral("m_y"));
		QCOMPARE(deep.depth(), 2);
		QCOMPARE(deep.ports.size(), 2);
		// 按需取某一层的子实例
		const WireUpInstance first = scope.instances.first();
		QCOMPARE(scope.childrenOf(first).size(), 50);
	}

	// 递归例化：模块里例化自己，靠模块名链路止损，不能无限展开
	void recursiveInstantiationStops() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QVERIFY(writeFile(topFile, QStringLiteral(
			"module top(input logic clk);\n  m_rec u_r (.clk(clk));\nendmodule\n")));
		const QString recFile = QDir(dir.path()).filePath(QStringLiteral("rec.sv"));
		QVERIFY(writeFile(recFile, QStringLiteral(
			"module m_rec(input logic clk);\n  m_rec u_inner (.clk(clk));\nendmodule\n")));

		const project::ProjectIndex index = buildIndex(dir.path(), {topFile, recFile});
		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			QString(), QString());
		QVERIFY(scope.isValid());
		// u_r + u_r.u_inner；再往里就是同一个模块，停止下钻
		QCOMPARE(scope.instances.size(), 2);
		QVERIFY(!scope.recursionStops.isEmpty());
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