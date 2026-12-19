#include "analysis/SignalJump.h"
#include "hdl/HdlStructure.h"

#include <QtTest>

using namespace svedit;
using namespace svedit::analysis;

namespace {

const QString kChildFile = QStringLiteral("/project/child.sv");
const QString kMidFile = QStringLiteral("/project/mid.sv");
const QString kTopFile = QStringLiteral("/project/top.sv");

QString childText() {
	return QStringLiteral(
		"module child (\n"
		"  a,\n"
		"  y\n"
		");\n"
		"  input a;\n"
		"  output y;\n"
		"  assign y = a;\n"
		"endmodule\n");
}

QString midText() {
	return QStringLiteral(
		"module mid (\n"
		"  clk,\n"
		"  dout\n"
		");\n"
		"  input clk;\n"
		"  output dout;\n"
		"  wire w;\n"
		"  assign w = clk;\n"
		"  assign dout = w;\n"
		"  child u_child (\n"
		"    .a(w),\n"
		"    .y(dout)\n"
		"  );\n"
		"endmodule\n");
}

QString topText() {
	return QStringLiteral(
		"module top (\n"
		"  clk\n"
		");\n"
		"  input clk;\n"
		"  wire m_dout;\n"
		"  mid u_mid (\n"
		"    .clk(clk),\n"
		"    .dout(m_dout)\n"
		"  );\n"
		"endmodule\n");
}

QString textOfFile(const QString &file) {
	if (file == kChildFile)
		return childText();
	if (file == kMidFile)
		return midText();
	if (file == kTopFile)
		return topText();
	return QString();
}

/// 行内容（去首尾空白）等于 needle 的行号；找不到返回 -1。
int lineOf(const QString &text, const QString &needle) {
	const QStringList lines = text.split(QLatin1Char('\n'));
	for (int i = 0; i < lines.size(); ++i) {
		if (lines.at(i).trimmed() == needle)
			return i;
	}
	return -1;
}

/// 行内第 occurrence 次出现 token 的 UTF-8 字节列。
int columnOf(const QString &text, int line, const QString &token, int occurrence = 0) {
	const QString lineText = text.split(QLatin1Char('\n')).value(line);
	int from = 0;
	for (int i = 0; i <= occurrence; ++i) {
		const int index = lineText.indexOf(token, from);
		if (index < 0)
			return -1;
		if (i == occurrence)
			return lineText.left(index).toUtf8().size();
		from = index + token.size();
	}
	return -1;
}

JumpWorld world() {
	JumpWorld result;
	for (const QString &file : {kChildFile, kMidFile, kTopFile}) {
		const hdl::HdlDocument document = hdl::parseHdl(textOfFile(file));
		for (const hdl::HdlUnit &unit : document.units)
			result.units.append({file, unit});
	}
	result.textProvider = [](const QString &file) { return textOfFile(file); };
	return result;
}

JumpScope scopeOf(const QString &file, const QString &module) {
	JumpScope scope;
	scope.file = file;
	scope.text = textOfFile(file);
	const hdl::HdlDocument document = hdl::parseHdl(scope.text);
	for (const hdl::HdlUnit &unit : document.units) {
		if (unit.name == module) {
			scope.unit = unit;
			break;
		}
	}
	return scope;
}

bool hasKind(const QVector<JumpSite> &sites, JumpKind kind) {
	for (const JumpSite &site : sites) {
		if (site.kind == kind)
			return true;
	}
	return false;
}

} // namespace

class TestSignalJump : public QObject {
	Q_OBJECT

private slots:
	void driverPathsCrossBothDirections() {
		const auto down = driverPaths(world(), scopeOf(kTopFile, "top"), "m_dout", 4);
		QCOMPARE(down.paths.size(), 2);
		QVERIFY(!down.truncated);
		QCOMPARE(down.paths.last().last().file, kChildFile);
		QCOMPARE(down.paths.last().last().line, 6);
		const auto up = driverPaths(world(), scopeOf(kChildFile, "child"), "a", 4);
		QCOMPARE(up.paths.size(), 1);
		QCOMPARE(up.paths.first().last().symbol, QString("w"));
		QCOMPARE(up.paths.first().last().kind, JumpKind::LocalAssignment);
	}

	void localAssignmentSitesListEveryAssignment() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const QVector<JumpSite> sites = assignmentSites(jumpWorld, mid, QStringLiteral("w"),
			lineOf(midText(), QStringLiteral("assign w = clk;")));
		QCOMPARE(sites.size(), 1);
		QVERIFY(sites.at(0).kind == JumpKind::LocalAssignment);
		QCOMPARE(sites.at(0).line, lineOf(midText(), QStringLiteral("assign w = clk;")));
		QCOMPARE(sites.at(0).symbol, QStringLiteral("w"));
	}

	void childOutputConnectionIsABoundarySite() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const QVector<JumpSite> sites = assignmentSites(jumpWorld, mid, QStringLiteral("dout"),
			lineOf(midText(), QStringLiteral("assign dout = w;")));
		QCOMPARE(sites.size(), 2);
		QVERIFY(sites.at(0).kind == JumpKind::LocalAssignment);
		QVERIFY(sites.at(1).kind == JumpKind::ChildConnection);
		// 边界落点选在形式端口名上，用户能看出是哪个端口把信号接出来的。
		QCOMPARE(sites.at(1).line, lineOf(midText(), QStringLiteral(".y(dout)")));
		QCOMPARE(sites.at(1).symbol, QStringLiteral("y"));
		QCOMPARE(sites.at(1).instanceName, QStringLiteral("u_child"));
	}

	void connectionContextPicksTheConnectionUnderCaret() {
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const int line = lineOf(midText(), QStringLiteral(".y(dout)"));
		const int onPort = columnOf(midText(), line, QStringLiteral("y"));
		const ConnectionContext portContext = connectionContextAt(mid.unit, mid.text, line, onPort);
		QVERIFY(portContext.inConnection);
		QCOMPARE(portContext.connection.port, QStringLiteral("y"));
		QCOMPARE(portContext.instance.instanceName, QStringLiteral("u_child"));

		const int onExpression = columnOf(midText(), line, QStringLiteral("dout"));
		const ConnectionContext expressionContext = connectionContextAt(mid.unit, mid.text, line,
			onExpression);
		QVERIFY(expressionContext.inConnection);
		QCOMPARE(expressionContext.connection.port, QStringLiteral("y"));

		const int instanceLine = lineOf(midText(), QStringLiteral("child u_child ("));
		const ConnectionContext instanceContext = connectionContextAt(mid.unit, mid.text, instanceLine,
			columnOf(midText(), instanceLine, QStringLiteral("u_child")));
		QVERIFY(instanceContext.onInstanceLine);
		QVERIFY(!instanceContext.inConnection);

		const ConnectionContext outside = connectionContextAt(mid.unit, mid.text,
			lineOf(midText(), QStringLiteral("assign w = clk;")), 2);
		QVERIFY(!outside.onInstanceLine);
		QVERIFY(!outside.inConnection);
	}

	void boundaryAtChildOutputEntersChildPortDeclaration() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const int line = lineOf(midText(), QStringLiteral(".y(dout)"));
		const ConnectionContext context = connectionContextAt(mid.unit, mid.text, line,
			columnOf(midText(), line, QStringLiteral("y")));
		const BoundaryContinuation continuation = boundaryContinuation(jumpWorld, mid, context,
			QStringLiteral("y"));
		QVERIFY(continuation.found);
		QVERIFY(continuation.enterChild);
		QCOMPARE(continuation.site.file, kChildFile);
		QVERIFY(continuation.site.kind == JumpKind::ChildPortDeclaration);
		// 非 ANSI 端口：落在 `output y;` 那一行，而不是端口表行。
		QCOMPARE(continuation.site.line, lineOf(childText(), QStringLiteral("output y;")));
		QCOMPARE(continuation.site.symbol, QStringLiteral("y"));
	}

	void boundaryAtChildInputContinuesWithParentSignal() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const int line = lineOf(midText(), QStringLiteral(".a(w),"));
		const ConnectionContext context = connectionContextAt(mid.unit, mid.text, line,
			columnOf(midText(), line, QStringLiteral("w")));
		const BoundaryContinuation continuation = boundaryContinuation(jumpWorld, mid, context,
			QStringLiteral("w"));
		QVERIFY(continuation.found);
		QVERIFY(!continuation.enterChild);
		QCOMPARE(continuation.signal, QStringLiteral("w"));
	}

	void inputPortWithoutParentFallsBackToDeclarationLine() {
		const JumpWorld jumpWorld = world();
		const JumpScope top = scopeOf(kTopFile, QStringLiteral("top"));
		const QVector<JumpSite> sites = inputPortAssignmentSites(jumpWorld, top,
			QStringLiteral("clk"));
		QCOMPARE(sites.size(), 1);
		QVERIFY(sites.at(0).kind == JumpKind::LocalPortDeclaration);
		QCOMPARE(sites.at(0).line, lineOf(topText(), QStringLiteral("input clk;")));
	}

	void inputPortWithParentJumpsToParentConnection() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const QVector<JumpSite> sites = inputPortAssignmentSites(jumpWorld, mid,
			QStringLiteral("clk"));
		QCOMPARE(sites.size(), 1);
		QVERIFY(sites.at(0).kind == JumpKind::ParentConnection);
		QCOMPARE(sites.at(0).file, kTopFile);
		QCOMPARE(sites.at(0).line, lineOf(topText(), QStringLiteral(".clk(clk),")));
		QCOMPARE(sites.at(0).symbol, QStringLiteral("clk"));
		QCOMPARE(sites.at(0).instanceName, QStringLiteral("u_mid"));
	}

	void upSitesUsePortSemanticsAndInternalSignalSemantics() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const QVector<JumpSite> port = upSites(jumpWorld, mid, QStringLiteral("dout"));
		QCOMPARE(port.size(), 1);
		QVERIFY(port.at(0).kind == JumpKind::ParentConnection);
		QCOMPARE(port.at(0).file, kTopFile);

		const QVector<JumpSite> internal = upSites(jumpWorld, mid, QStringLiteral("w"));
		QCOMPARE(internal.size(), 1);
		QVERIFY(internal.at(0).kind == JumpKind::ParentInstance);
		QCOMPARE(internal.at(0).file, kTopFile);
		QCOMPARE(internal.at(0).line, lineOf(topText(), QStringLiteral("mid u_mid (")));
		QCOMPARE(internal.at(0).symbol, QStringLiteral("u_mid"));

		// 顶层模块没有父模块：端口退回本模块声明行，内部信号没有可退回的位置。
		const JumpScope top = scopeOf(kTopFile, QStringLiteral("top"));
		const QVector<JumpSite> topPort = upSites(jumpWorld, top, QStringLiteral("clk"));
		QCOMPARE(topPort.size(), 1);
		QVERIFY(topPort.at(0).kind == JumpKind::LocalPortDeclaration);
		QCOMPARE(topPort.at(0).line, lineOf(topText(), QStringLiteral("input clk;")));
		QVERIFY(upSites(jumpWorld, top, QStringLiteral("m_dout")).isEmpty());
	}

	void enterSiteFollowsCaretContext() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const int connectionLine = lineOf(midText(), QStringLiteral(".a(w),"));
		const JumpSite inConnection = enterSite(jumpWorld, mid,
			connectionContextAt(mid.unit, mid.text, connectionLine,
				columnOf(midText(), connectionLine, QStringLiteral("a"))));
		QVERIFY(inConnection.valid);
		QVERIFY(inConnection.kind == JumpKind::ChildPortDeclaration);
		QCOMPARE(inConnection.file, kChildFile);
		QCOMPARE(inConnection.line, lineOf(childText(), QStringLiteral("input a;")));

		const int instanceLine = lineOf(midText(), QStringLiteral("child u_child ("));
		const JumpSite onInstance = enterSite(jumpWorld, mid,
			connectionContextAt(mid.unit, mid.text, instanceLine,
				columnOf(midText(), instanceLine, QStringLiteral("u_child"))));
		QVERIFY(onInstance.valid);
		QVERIFY(onInstance.kind == JumpKind::ChildModule);
		QCOMPARE(onInstance.file, kChildFile);
		QCOMPARE(onInstance.line, 0);

		const JumpSite nowhere = enterSite(jumpWorld, mid,
			connectionContextAt(mid.unit, mid.text, lineOf(midText(), QStringLiteral("wire w;")), 2));
		QVERIFY(!nowhere.valid);
	}

	void nextSiteCyclesFromCaretAndWraps() {
		const JumpWorld jumpWorld = world();
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const QVector<JumpSite> sites = assignmentSites(jumpWorld, mid, QStringLiteral("dout"),
			lineOf(midText(), QStringLiteral("assign dout = w;")));
		QCOMPARE(sites.size(), 2);

		// 光标不在任何落点上：取光标之后的第一个落点。
		const int fromTop = nextSiteIndex(sites, kMidFile, 0, 0);
		QCOMPARE(fromTop, 0);
		// 光标正落在第一个落点上：下一个（第二个）。
		const int fromFirst = nextSiteIndex(sites, kMidFile, sites.at(0).line, sites.at(0).column);
		QCOMPARE(fromFirst, 1);
		// 光标正落在最后一个落点上：回绕到第一个。
		const int fromLast = nextSiteIndex(sites, kMidFile, sites.at(1).line, sites.at(1).column);
		QCOMPARE(fromLast, 0);
		// 落点之后没有更靠后的同文件位置：回绕到第一个。
		QCOMPARE(nextSiteIndex(sites, kMidFile, 999, 0), 0);
		QCOMPARE(siteIndexAt(sites, kMidFile, 999, 0), -1);
		QCOMPARE(nextSiteIndex({}, kMidFile, 0, 0), -1);
	}

	void unknownChildModuleYieldsNoBoundarySite() {
		JumpWorld jumpWorld = world();
		QVector<TraceUnit> kept;
		for (const TraceUnit &unit : jumpWorld.units) {
			if (unit.unit.name != QStringLiteral("child"))
				kept.append(unit);
		}
		jumpWorld.units = kept;
		const JumpScope mid = scopeOf(kMidFile, QStringLiteral("mid"));
		const QVector<JumpSite> sites = assignmentSites(jumpWorld, mid, QStringLiteral("dout"),
			lineOf(midText(), QStringLiteral("assign dout = w;")));
		QVERIFY(!hasKind(sites, JumpKind::ChildConnection));
		const int line = lineOf(midText(), QStringLiteral(".y(dout)"));
		const ConnectionContext context = connectionContextAt(mid.unit, mid.text, line,
			columnOf(midText(), line, QStringLiteral("y")));
		QVERIFY(!boundaryContinuation(jumpWorld, mid, context, QStringLiteral("y")).found);
		QVERIFY(!enterSite(jumpWorld, mid, context).valid);
	}
};

QTEST_MAIN(TestSignalJump)
#include "tst_signal_jump.moc"
