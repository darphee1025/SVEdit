// 跨模块接线纯逻辑层：父模块里的 net + 两条连接、必要时给模块加端口、方向校验、多跳合并。
#include "diagram/WireUpPlan.h"

#include <QHash>
#include <QtTest>

using namespace svedit;
using namespace svedit::diagram;

namespace {

hdl::HdlPort port(const QString &name, const QString &direction,
	const QString &width = QString()) {
	hdl::HdlPort p;
	p.name = name;
	p.direction = direction;
	p.width = width;
	return p;
}

WireHop hop(const QString &parentModule, const QString &parentFile,
	const QString &fromInstance, const QString &fromPort,
	const QString &toInstance, const QString &toPort,
	const QString &newPort = QString(), const QString &newDirection = QStringLiteral("input"),
	const QString &net = QString()) {
	WireHop h;
	h.parentModule = parentModule;
	h.parentFile = parentFile;
	h.fromInstance = fromInstance;
	h.fromPort = fromPort;
	h.fromModule = fromInstance == QStringLiteral("u_b")
		? QStringLiteral("m_b") : QStringLiteral("m_a");
	h.fromModuleFile = fromInstance == QStringLiteral("u_b")
		? QStringLiteral("b.sv") : QStringLiteral("a.sv");
	h.toInstance = toInstance;
	h.toPort = toPort;
	h.toModule = toInstance == QStringLiteral("u_a")
		? QStringLiteral("m_a") : QStringLiteral("m_b");
	h.toModuleFile = toInstance == QStringLiteral("u_a")
		? QStringLiteral("a.sv") : QStringLiteral("b.sv");
	if (!newPort.isEmpty())
		h.newToPort = port(newPort, newDirection);
	h.netName = net;
	return h;
}

QString applyEdits(const QString &text, const QVector<WireEdit> &edits, const QString &file) {
	QString result = text;
	QVector<WireEdit> list;
	for (const WireEdit &e : edits) {
		if (e.file == file)
			list.append(e);
	}
	std::sort(list.begin(), list.end(), [](const WireEdit &a, const WireEdit &b) {
		if (a.offset != b.offset)
			return a.offset > b.offset;
		return a.order > b.order;
	});
	for (const WireEdit &e : list)
		result.insert(e.offset, e.text);
	return result;
}

const QString kParent = QStringLiteral(
	"module top(input logic clk);\n"
	"  m_a u_a (.clk(clk));\n"
	"  m_b u_b (.clk(clk));\n"
	"endmodule\n");

const QString kModA = QStringLiteral(
	"module m_a(input logic clk, output logic dout);\n"
	"endmodule\n");

const QString kModB = QStringLiteral(
	"module m_b(input logic clk, input logic din);\n"
	"endmodule\n");

QHash<QString, QString> texts() {
	QHash<QString, QString> map;
	map.insert(QStringLiteral("top.sv"), kParent);
	map.insert(QStringLiteral("a.sv"), kModA);
	map.insert(QStringLiteral("b.sv"), kModB);
	return map;
}

} // namespace

class TestWireUpPlan : public QObject {
	Q_OBJECT
private slots:
	// 两端端口都已存在：只动父文件（wire + 两条连接），不碰模块定义
	void existingPortsOnlyTouchParent() {
		const QVector<WireHop> hops{hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QStringLiteral("din"), QString(),
			QStringLiteral("input"), QStringLiteral("sig"))};
		const WirePlan plan = buildWirePlan(hops, texts());
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		QCOMPARE(plan.touchedFiles.size(), 1);
		QCOMPARE(plan.touchedFiles.first(), QStringLiteral("top.sv"));
		const QString result = applyEdits(kParent, plan.edits, QStringLiteral("top.sv"));
		QVERIFY2(result.contains(QStringLiteral("wire sig;")), qPrintable(result));
		QVERIFY2(result.contains(QStringLiteral(".clk(clk), .dout (sig)")), qPrintable(result));
		QVERIFY2(result.contains(QStringLiteral(".clk(clk), .din (sig)")), qPrintable(result));
	}

	// 目标模块没有该端口：在 b.sv 里加一个 input，父文件里连上
	void createsPortOnTargetModule() {
		QVector<WireHop> hops{hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QString(),
			QStringLiteral("irq_en"), QStringLiteral("input"))};
		const WirePlan plan = buildWirePlan(hops, texts());
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		QCOMPARE(plan.touchedFiles.size(), 2);
		const QString b = applyEdits(kModB, plan.edits, QStringLiteral("b.sv"));
		QVERIFY2(b.contains(QStringLiteral("input logic irq_en")), qPrintable(b));
		const QString parent = applyEdits(kParent, plan.edits, QStringLiteral("top.sv"));
		QVERIFY2(parent.contains(QStringLiteral(".irq_en (irq_en)")), qPrintable(parent));
	}

	// 源端也没有该端口（模块级接线）：两个模块定义各加端口
	void createsPortOnBothModules() {
		WireHop h = hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QString(), QStringLiteral("u_b"), QString(),
			QStringLiteral("irq_en"), QStringLiteral("input"));
		h.newFromPort = port(QStringLiteral("irq_en"), QStringLiteral("output"));
		const WirePlan plan = buildWirePlan({h}, texts());
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		QCOMPARE(plan.touchedFiles.size(), 3);
		const QString a = applyEdits(kModA, plan.edits, QStringLiteral("a.sv"));
		QVERIFY2(a.contains(QStringLiteral("output logic irq_en")), qPrintable(a));
	}

	// 同向端口只告警、不阻断
	void sameDirectionWarns() {
		QString parent = kParent;
		parent.replace(QStringLiteral(".din(di)"), QStringLiteral(".din(di)"));
		QHash<QString, QString> map = texts();
		map.insert(QStringLiteral("top.sv"), parent);
		QVector<WireHop> hops{hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QString(),
			QStringLiteral("oops"), QStringLiteral("output"))};
		const WirePlan plan = buildWirePlan(hops, map);
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		QVERIFY(!plan.warnings.isEmpty());
	}

	// 实例不存在：报错、不产生编辑
	void missingInstanceFails() {
		QVector<WireHop> hops{hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_missing"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QStringLiteral("din"))};
		const WirePlan plan = buildWirePlan(hops, texts());
		QVERIFY(!plan.errors.isEmpty());
		QVERIFY(plan.edits.isEmpty());
	}

	// 两条 hop 合并：父文件里两处 wire/连接互不干扰
	void twoHopsMergeInParent() {
		QVector<WireHop> hops{
			hop(QStringLiteral("top"), QStringLiteral("top.sv"), QStringLiteral("u_a"),
				QStringLiteral("dout"), QStringLiteral("u_b"), QStringLiteral("din"),
				QString(), QStringLiteral("input"), QStringLiteral("n1")),
			hop(QStringLiteral("top"), QStringLiteral("top.sv"), QStringLiteral("u_b"),
				QStringLiteral("din"), QStringLiteral("u_a"), QStringLiteral("dout"),
				QString(), QStringLiteral("input"), QStringLiteral("n2"))};
		const WirePlan plan = buildWirePlan(hops, texts());
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		const QString parent = applyEdits(kParent, plan.edits, QStringLiteral("top.sv"));
		QVERIFY2(parent.contains(QStringLiteral("wire n1;")), qPrintable(parent));
		QVERIFY2(parent.contains(QStringLiteral("wire n2;")), qPrintable(parent));
		QVERIFY2(parent.contains(QStringLiteral(".din (n1)")), qPrintable(parent));
		QVERIFY2(parent.contains(QStringLiteral(".dout (n2)")), qPrintable(parent));
	}

	// 非 ANSI 端口表：端口表 + 体内声明两处
	void nonAnsiTargetModule() {
		QHash<QString, QString> map = texts();
		map.insert(QStringLiteral("b.sv"), QStringLiteral(
			"module m_b(clk, din);\n"
			"  input clk;\n"
			"  input din;\n"
			"endmodule\n"));
		QVector<WireHop> hops{hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QString(),
			QStringLiteral("irq_en"), QStringLiteral("input"))};
		const WirePlan plan = buildWirePlan(hops, map);
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		const QString b = applyEdits(map.value(QStringLiteral("b.sv")), plan.edits,
			QStringLiteral("b.sv"));
		QVERIFY2(b.contains(QStringLiteral("m_b(clk, din, irq_en)")), qPrintable(b));
		QVERIFY2(b.contains(QStringLiteral("input logic irq_en;")), qPrintable(b));
	}

	// 实例已经显式连过该端口：不重复添加，给告警
	void duplicateConnectionWarns() {
		QHash<QString, QString> map = texts();
		map.insert(QStringLiteral("top.sv"), QStringLiteral(
			"module top(input logic clk);\n"
			"  m_a u_a (.clk(clk));\n"
			"  m_b u_b (.clk(clk), .din(net_x));\n"
			"endmodule\n"));
		QVector<WireHop> hops{hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QStringLiteral("din"),
			QString(), QStringLiteral("input"), QStringLiteral("net_x"))};
		const WirePlan plan = buildWirePlan(hops, map);
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		QVERIFY(!plan.warnings.isEmpty());
		// 只加 u_a 那条连接，u_b 的不重复
		int dinConnections = 0;
		const QString parent = applyEdits(map.value(QStringLiteral("top.sv")), plan.edits,
			QStringLiteral("top.sv"));
		int index = 0;
		while ((index = parent.indexOf(QStringLiteral(".din"), index)) >= 0) {
			++dinConnections;
			++index;
		}
		QCOMPARE(dinConnections, 1);
	}

	// 多阶：第二阶引用第一阶在目标模块上新建的端口，不能重复插入端口声明
	void chainedHopsReuseCreatedPort() {
		// top 里有 u_a(m_a) / u_b(m_b)；第一阶 u_a.dout → u_b 新建 irq_en，
		// 第二阶从 u_b 的 irq_en 出发去另一个实例 u_c（m_c）。
		QHash<QString, QString> map = texts();
		map.insert(QStringLiteral("top.sv"), QStringLiteral(
			"module top(input logic clk);\n"
			"  m_a u_a (.clk(clk));\n"
			"  m_b u_b (.clk(clk));\n"
			"  m_c u_c (.clk(clk));\n"
			"endmodule\n"));
		map.insert(QStringLiteral("c.sv"), QStringLiteral(
			"module m_c(input logic clk, input logic in);\nendmodule\n"));
		WireHop first = hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QString(),
			QStringLiteral("irq_en"), QStringLiteral("input"));
		WireHop second;
		second.parentModule = QStringLiteral("top");
		second.parentFile = QStringLiteral("top.sv");
		second.fromInstance = QStringLiteral("u_b");
		second.fromModule = QStringLiteral("m_b");
		second.fromModuleFile = QStringLiteral("b.sv");
		second.fromPort = QStringLiteral("irq_en"); // 第一阶刚加的
		second.toInstance = QStringLiteral("u_c");
		second.toModule = QStringLiteral("m_c");
		second.toModuleFile = QStringLiteral("c.sv");
		second.toPort = QStringLiteral("in");
		second.netName = QStringLiteral("irq_en");
		const WirePlan plan = buildWirePlan({first, second}, map);
		QVERIFY2(plan.errors.isEmpty(), qPrintable(plan.errors.join(QLatin1Char('|'))));
		const QString b = applyEdits(map.value(QStringLiteral("b.sv")), plan.edits,
			QStringLiteral("b.sv"));
		// 端口声明只能出现一次
		int hits = 0;
		int at = 0;
		while ((at = b.indexOf(QStringLiteral("irq_en"), at)) >= 0) {
			++hits;
			++at;
		}
		QCOMPARE(hits, 1);
	}

	// 缺文件内容：报错
	void missingFileContentFails() {
		QHash<QString, QString> map = texts();
		map.remove(QStringLiteral("b.sv"));
		QVector<WireHop> hops{hop(QStringLiteral("top"), QStringLiteral("top.sv"),
			QStringLiteral("u_a"), QStringLiteral("dout"),
			QStringLiteral("u_b"), QStringLiteral("din"))};
		const WirePlan plan = buildWirePlan(hops, map);
		QVERIFY(!plan.errors.isEmpty());
	}
};

QTEST_MAIN(TestWireUpPlan)
#include "tst_wireup_plan.moc"