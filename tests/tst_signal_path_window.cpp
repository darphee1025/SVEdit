#include "app/SignalPathWindow.h"

#include "app/Theme.h"
#include "hdl/HdlStructure.h"

#include <QCoreApplication>
#include <QImage>
#include <QLabel>
#include <QScrollArea>
#include <QSignalSpy>
#include <QTextBrowser>
#include <QToolButton>
#include <QWheelEvent>
#include <QtTest>

using namespace svedit;
using namespace svedit::analysis;

class TestSignalPathWindow : public QObject {
	Q_OBJECT

private:
	static QString sampleText() {
		return QStringLiteral(
			"module leaf(input a, output y);\n"
			"  assign y = a;\n"
			"endmodule\n"
			"module top(input clk, input [7:0] din, output [7:0] dout);\n"
			"  wire [7:0] data;\n"
			"  assign data = din & 8'hff;\n"
			"  always_ff @(posedge clk) data <= data + 1;\n"
			"  leaf u_leaf(.a(clk), .y(dout));\n"
			"endmodule\n");
	}

	static QVector<TraceUnit> units() {
		QVector<TraceUnit> result;
		for (const hdl::HdlUnit &unit : hdl::parseHdl(sampleText()).units)
			result.append({QStringLiteral("/project/sample.sv"), unit});
		return result;
	}

	static SignalTracer tracer() {
		return SignalTracer(units(), [](const QString &) { return sampleText(); });
	}

	static TraceGraph graph() {
		return buildTraceGraph(tracer(), QStringLiteral("dout"),
			QStringLiteral("top"), QStringLiteral("/project/sample.sv"), 4);
	}

	static TraceGraph fanoutGraph() {
		TraceGraph result;
		result.signal = QStringLiteral("s");
		result.module = QStringLiteral("top");
		result.file = QStringLiteral("/project/fan.sv");
		result.line = 1;
		TraceGraphNode root;
		root.id = 0;
		root.side = TraceGraphSide::Signal;
		root.symbol = QStringLiteral("s");
		root.module = QStringLiteral("top");
		root.file = QStringLiteral("/project/fan.sv");
		root.line = 1;
		result.nodes.append(root);
		for (int i = 0; i < 3; ++i) {
			TraceGraphNode load;
			load.id = i + 1;
			load.parent = 0;
			load.depth = 1;
			load.side = TraceGraphSide::Loads;
			load.load = true;
			load.symbol = QStringLiteral("l%1").arg(i + 1);
			load.module = QStringLiteral("mod_a");
			load.file = QStringLiteral("/project/a.sv");
			load.line = 10 + i;
			result.nodes.append(load);
		}
		TraceGraphNode driver;
		driver.id = 4;
		driver.parent = 0;
		driver.depth = 1;
		driver.side = TraceGraphSide::Drivers;
		driver.driver = true;
		driver.symbol = QStringLiteral("d");
		driver.module = QStringLiteral("mod_d");
		driver.file = QStringLiteral("/project/d.sv");
		driver.line = 5;
		result.nodes.append(driver);
		result.driverCount = 1;
		result.loadCount = 3;
		result.moduleCount = 2;
		return result;
	}

	static TraceGraph deepGraph() {
		TraceGraph result;
		result.signal = QStringLiteral("s");
		result.module = QStringLiteral("m0");
		result.file = QStringLiteral("/project/m0.sv");
		result.line = 1;
		TraceGraphNode root;
		root.id = 0;
		root.side = TraceGraphSide::Signal;
		root.symbol = QStringLiteral("s");
		root.module = QStringLiteral("m0");
		root.file = QStringLiteral("/project/m0.sv");
		root.line = 1;
		result.nodes.append(root);
		for (int i = 1; i <= 8; ++i) {
			TraceGraphNode node;
			node.id = i;
			node.parent = i - 1;
			node.depth = i;
			node.side = TraceGraphSide::Loads;
			node.load = true;
			node.symbol = QStringLiteral("h%1").arg(i);
			node.module = QStringLiteral("m%1").arg(i);
			node.file = QStringLiteral("/project/m%1.sv").arg(i);
			node.line = 10;
			result.nodes.append(node);
		}
		TraceGraphNode driver;
		driver.id = 9;
		driver.parent = 0;
		driver.depth = 1;
		driver.side = TraceGraphSide::Drivers;
		driver.driver = true;
		driver.symbol = QStringLiteral("d");
		driver.module = QStringLiteral("md");
		driver.file = QStringLiteral("/project/md.sv");
		driver.line = 5;
		result.nodes.append(driver);
		result.driverCount = 1;
		result.loadCount = 8;
		result.moduleCount = 10;
		return result;
	}

	static TraceGraph driverChainGraph() {
		TraceGraph result;
		result.signal = QStringLiteral("z");
		result.module = QStringLiteral("top");
		result.file = QStringLiteral("/project/top.sv");
		result.line = 1;
		TraceGraphNode root;
		root.id = 0;
		root.side = TraceGraphSide::Signal;
		root.symbol = QStringLiteral("z");
		root.module = QStringLiteral("top");
		root.file = QStringLiteral("/project/top.sv");
		root.line = 1;
		result.nodes.append(root);
		// 7 级：1200 宽下驱动侧独占整幅也只有约 4 列，仍需要折行，才能验证行向。
		for (int i = 1; i <= 7; ++i) {
			TraceGraphNode node;
			node.id = i;
			node.parent = i - 1;
			node.depth = i;
			node.side = TraceGraphSide::Drivers;
			node.driver = true;
			node.symbol = QStringLiteral("o");
			node.module = QStringLiteral("m%1").arg(5 - i);
			node.file = QStringLiteral("/project/m%1.sv").arg(5 - i);
			node.line = 2;
			result.nodes.append(node);
		}
		result.driverCount = 7;
		result.moduleCount = 8;
		return result;
	}

	static AppSettings settings() {
		AppSettings result;
		result.theme = QStringLiteral("light");
		return result;
	}

	static QImage canvasImage(const SignalPathWindow &window) {
		return window.renderImage(1.0);
	}

	static void sendWheel(QWidget *target, const QPoint &pos, int delta) {
		QWheelEvent event(QPointF(pos), QPointF(target->mapToGlobal(pos)), QPoint(),
			QPoint(0, delta), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
		QCoreApplication::sendEvent(target, &event);
	}

private slots:
	/// 悬停片段与编辑器同源着色：关键字/数字不再是整行正文色（修复前只有一层 monospace）。
	void hoverSnippetUsesLexerColors() {
		TraceGraph g;
		g.signal = QStringLiteral("data");
		g.module = QStringLiteral("top");
		g.file = QStringLiteral("/project/sample.sv");
		g.line = 5;
		TraceGraphNode root;
		root.id = 0;
		root.side = TraceGraphSide::Signal;
		root.symbol = QStringLiteral("data");
		root.module = QStringLiteral("top");
		root.file = g.file;
		root.line = 5;
		root.column = 8;
		g.nodes << root;

		SignalPathWindow window(g, settings());
		window.setFileTextProvider([](const QString &) { return sampleText(); });
		const QString html = window.nodeHoverHtml(0);
		QVERIFY(!html.isEmpty());

		const EditorThemeColors editor = themeById(QStringLiteral("light")).editor;
		QVERIFY2(html.contains(QStringLiteral("color:%1").arg(editor.keyword.name())),
			qPrintable(QStringLiteral("缺少关键字色：").arg(html)));
		QVERIFY2(html.contains(QStringLiteral("color:%1").arg(editor.number.name())),
			qPrintable(QStringLiteral("缺少数字色：").arg(html)));
		// 修复前整行只有一个正文色；出现多种样式色才算真的走过词法器。
		QVERIFY2(html.count(QStringLiteral("color:")) > 3, qPrintable(html));
		// 行号列仍走 muted 色，目标行保留底色。
		QVERIFY(html.contains(QStringLiteral("background-color:")));
	}

	void defaultsToPathAndRenders() {
		SignalPathWindow window(graph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		QCOMPARE(window.mode(), SignalPathWindow::Mode::Path);
		QVERIFY(window.nodeCount() >= 3);
		QVERIFY(window.summaryText().contains(QStringLiteral("词法级")));
		const QImage image = canvasImage(window);
		QVERIFY(!image.isNull());
		QVERIFY(image.width() > 100);
		QVERIFY(image.height() > 100);
	}

	void switchesToLanesAndBack() {
		SignalPathWindow window(graph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(20);
		auto *laneButton = window.findChild<QToolButton *>(QStringLiteral("signalPathModeLane"));
		auto *pathButton = window.findChild<QToolButton *>(QStringLiteral("signalPathModePath"));
		QVERIFY(laneButton && pathButton);
		laneButton->click();
		QCOMPARE(window.mode(), SignalPathWindow::Mode::Lanes);
		QVERIFY(laneButton->isChecked());
		const QImage laneImage = canvasImage(window);
		QVERIFY(!laneImage.isNull());
		QVERIFY(laneImage.width() >= 900);
		pathButton->click();
		QCOMPARE(window.mode(), SignalPathWindow::Mode::Path);
		QVERIFY(pathButton->isChecked());
	}

	void nodeClickEmitsLocation() {
		SignalPathWindow window(graph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		int nodeId = -1;
		for (int i = 1; i < window.graph().nodes.size(); ++i) {
			if (!window.graph().nodes.at(i).file.isEmpty()) {
				nodeId = i;
				break;
			}
		}
		QVERIFY(nodeId > 0);
		const QPoint center = window.nodeCenter(nodeId);
		QVERIFY(center.x() >= 0);
		auto *canvas = window.findChild<QWidget *>(QStringLiteral("signalPathCanvasPath"));
		QVERIFY(canvas);
		QSignalSpy spy(&window, &SignalPathWindow::locationActivated);
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, center);
		QCOMPARE(spy.count(), 1);
		const QList<QVariant> args = spy.first();
		QVERIFY(args.at(1).toInt() >= 0);
		QVERIFY(!args.at(3).toString().isEmpty());
	}

	void wheelOnEmptyViewportZoomsPath() {
		SignalPathWindow window(graph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(50);
		auto *scroll = window.findChild<QScrollArea *>(QStringLiteral("signalPathPathScroll"));
		QVERIFY(scroll);
		const qreal before = window.pathZoom();
		// 适应窗口后画布四周留白属于视口本身，滚轮事件落在视口而不是画布上。
		sendWheel(scroll->viewport(), scroll->viewport()->rect().bottomRight() - QPoint(2, 2), 120);
		QVERIFY(window.pathZoom() > before);
	}

	void wheelZoomsLaneCanvas() {
		SignalPathWindow window(graph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(20);
		window.setMode(SignalPathWindow::Mode::Lanes);
		QTest::qWait(30);
		auto *canvas = window.findChild<QWidget *>(QStringLiteral("signalPathCanvasLane"));
		QVERIFY(canvas);
		const qreal before = window.laneZoom();
		sendWheel(canvas, canvas->rect().center(), 120);
		QVERIFY(window.laneZoom() > before);
	}

	void bothViewsFilterFanoutToFirstRoute() {
		SignalPathWindow window(fanoutGraph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		// 完整方块图与精简图共用选路口径：默认只画第 1 路，根卡 + 1 负载 + 1 驱动。
		QCOMPARE(window.pathVisibleNodeCount(), 3);
		QCOMPARE(window.pathRouteSummaries(), QStringList{QStringLiteral("mod_a 1/3")});
		auto *compact = window.findChild<QToolButton *>(QStringLiteral("signalPathCompact"));
		QVERIFY(compact);
		compact->click();
		QTest::qWait(30);
		QCOMPARE(window.pathVisibleNodeCount(), 3);
		QCOMPARE(window.pathRouteSummaries(), QStringList{QStringLiteral("mod_a 1/3")});
		const QImage image = canvasImage(window);
		QVERIFY(!image.isNull());
		compact->click();
		QTest::qWait(20);
		QCOMPARE(window.pathVisibleNodeCount(), 3);
		QCOMPARE(window.pathRouteSummaries(), QStringList{QStringLiteral("mod_a 1/3")});
	}

	void compactDeepChainFoldsUnlimitedRows() {
		SignalPathWindow window(deepGraph(), settings());
		window.resize(2400, 1000);
		window.show();
		QTest::qWait(30);
		auto *compact = window.findChild<QToolButton *>(QStringLiteral("signalPathCompact"));
		QVERIFY(compact);
		compact->click();
		QTest::qWait(80);
		QCOMPARE(window.pathVisibleNodeCount(), 10);
		// 2400 宽时单侧约 5 列：8 级折成 2 行，第二行从右到左。
		QCOMPARE(window.pathFoldRowCount(), 2);
		const QStringList expected{QStringLiteral("行 1 →"), QStringLiteral("行 2 ←")};
		QCOMPARE(window.pathRowLabels(), expected);
		const QImage image = canvasImage(window);
		QVERIFY(!image.isNull());
	}

	void compactDriverChainRowsRunLeftward() {
		SignalPathWindow window(driverChainGraph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		auto *compact = window.findChild<QToolButton *>(QStringLiteral("signalPathCompact"));
		QVERIFY(compact);
		compact->click();
		QTest::qWait(80);
		QCOMPARE(window.pathVisibleNodeCount(), 8);
		// 驱动侧独占整幅宽度（另一侧没有节点），7 级仍超宽 → 2 行；旧的半幅预算会折成 4 行。
		QCOMPARE(window.pathFoldRowCount(), 2);
		// 驱动侧深度越大越靠左，因此第一行向左推进，与负载侧的行向相反。
		const QStringList expected{QStringLiteral("行 1 ←"), QStringLiteral("行 2 →")};
		QCOMPARE(window.pathRowLabels(), expected);
		const QImage image = canvasImage(window);
		QVERIFY(!image.isNull());
	}

	/// 折起另一侧后，剩下的一侧改用整幅宽度算折点：原本要拐两行的链，现在一行放得下，
	/// 右侧不再留一条空白带。
	void foldingOtherSideWidensRowBudget() {
		SignalPathWindow window(deepGraph(), settings());
		window.resize(2400, 1000);
		window.show();
		QTest::qWait(30);
		auto *compact = window.findChild<QToolButton *>(QStringLiteral("signalPathCompact"));
		QVERIFY(compact);
		compact->click();
		QTest::qWait(80);
		// 两侧都在：负载侧只按半幅预算，8 级折成 2 行。
		QCOMPARE(window.pathFoldRowCount(), 2);

		window.setSideCollapsed(true, true);
		QTest::qWait(80);
		QCOMPARE(window.pathFoldRowCount(), 0);
		QVERIFY2(window.pathRowLabels().isEmpty(), qPrintable(window.pathRowLabels().join(',')));
		// 最右一级确实扩到更靠右的位置（半幅时它被折到第二行）。
		const QPoint deepest = window.nodeCenter(8);
		QVERIFY2(deepest.x() > 1400, "折起驱动侧后负载链应铺满整幅宽度");

		window.setSideCollapsed(true, false);
		QTest::qWait(80);
		QCOMPARE(window.pathFoldRowCount(), 2);
	}

	void initialFocusCollapsesOppositeSide() {
		auto visible = [this](SignalPathWindow::InitialFocus focus, bool compactMode) {
			SignalPathWindow window(fanoutGraph(), settings());
			window.resize(1200, 800);
			window.show();
			QTest::qWait(30);
			window.setInitialFocus(focus);
			QTest::qWait(30);
			if (compactMode) {
				auto *compact = window.findChild<QToolButton *>(
					QStringLiteral("signalPathCompact"));
				if (!compact)
					return -1;
				compact->click();
				QTest::qWait(60);
			}
			return window.pathVisibleNodeCount();
		};
		// 只看负载：驱动侧折起/隐藏，只剩根卡 + 第 1 路负载；只看驱动则反之。两种画法一致。
		QCOMPARE(visible(SignalPathWindow::InitialFocus::Loads, false), 2);
		QCOMPARE(visible(SignalPathWindow::InitialFocus::Drivers, false), 2);
		QCOMPARE(visible(SignalPathWindow::InitialFocus::Both, false), 3);
		QCOMPARE(visible(SignalPathWindow::InitialFocus::Loads, true), 2);
		QCOMPARE(visible(SignalPathWindow::InitialFocus::Drivers, true), 2);
		QCOMPARE(visible(SignalPathWindow::InitialFocus::Both, true), 3);
	}

	/// 页头「驱动 N」徽标可点：点一下折起驱动侧，再点恢复；文案跟着状态走。
	void driverBadgeClickTogglesDriverSide() {
		SignalPathWindow window(fanoutGraph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		auto *badge = window.findChild<QLabel *>(QStringLiteral("signalPathDriverBadge"));
		QVERIFY(badge);
		const int all = window.pathVisibleNodeCount();
		QVERIFY(!window.sideCollapsed(true));
		QCOMPARE(badge->text(), QStringLiteral("驱动 1"));

		QTest::mouseClick(badge, Qt::LeftButton);
		QTest::qWait(30);
		QVERIFY2(window.sideCollapsed(true), "点徽标应折起驱动侧");
		QVERIFY2(window.pathVisibleNodeCount() < all, "折起后驱动侧不再占布局");
		QVERIFY2(badge->text().endsWith(QStringLiteral("· 已折")), qPrintable(badge->text()));
		// 负载侧不受影响。
		QVERIFY(!window.sideCollapsed(false));

		QTest::mouseClick(badge, Qt::LeftButton);
		QTest::qWait(30);
		QVERIFY(!window.sideCollapsed(true));
		QCOMPARE(window.pathVisibleNodeCount(), all);
		QCOMPARE(badge->text(), QStringLiteral("驱动 1"));
	}

	/// 根卡统计行里的「驱动 N」「负载 N」同样可点，且与徽标共用一份状态。
	void rootSummaryTextTogglesSides() {
		SignalPathWindow window(fanoutGraph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(60);
		auto *canvas = window.findChild<QWidget *>(QStringLiteral("signalPathCanvasPath"));
		QVERIFY(canvas);
		const int all = window.pathVisibleNodeCount();

		const QPoint driverHit = window.summaryCenter(true);
		QVERIFY2(driverHit.x() >= 0, "根卡统计行应画出可点的驱动段");
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, driverHit);
		QTest::qWait(30);
		QVERIFY(window.sideCollapsed(true));
		QVERIFY(window.pathVisibleNodeCount() < all);
		auto *badge = window.findChild<QLabel *>(QStringLiteral("signalPathDriverBadge"));
		QVERIFY(badge);
		QVERIFY2(badge->text().endsWith(QStringLiteral("· 已折")),
			"画布侧改了状态，页头徽标必须同步");

		// 折起后统计行仍留在根卡上，再点一次恢复。
		const QPoint again = window.summaryCenter(true);
		QVERIFY(again.x() >= 0);
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, again);
		QTest::qWait(30);
		QVERIFY(!window.sideCollapsed(true));
		QCOMPARE(window.pathVisibleNodeCount(), all);

		const QPoint loadHit = window.summaryCenter(false);
		QVERIFY(loadHit.x() >= 0);
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, loadHit);
		QTest::qWait(30);
		QVERIFY(window.sideCollapsed(false));
		QVERIFY(!window.sideCollapsed(true));
	}

	/// 泳道模式按设计显示全部节点，徽标在那里不该改折叠状态。
	void badgesAreInertInLaneMode() {
		SignalPathWindow window(fanoutGraph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		window.setMode(SignalPathWindow::Mode::Lanes);
		QTest::qWait(60);
		auto *badge = window.findChild<QLabel *>(QStringLiteral("signalPathDriverBadge"));
		QVERIFY(badge);
		QTest::mouseClick(badge, Qt::LeftButton);
		QTest::qWait(30);
		QVERIFY2(!window.sideCollapsed(true), "泳道模式下点徽标不该折起该侧");
		QVERIFY2(badge->toolTip().contains(QStringLiteral("泳道模式")), qPrintable(badge->toolTip()));
	}

	void sideChipExpandsWholeSide() {
		SignalPathWindow window(fanoutGraph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		window.setInitialFocus(SignalPathWindow::InitialFocus::Loads);
		QTest::qWait(30);
		QCOMPARE(window.pathVisibleNodeCount(), 2);
		auto *canvas = window.findChild<QWidget *>(QStringLiteral("signalPathCanvasPath"));
		QVERIFY(canvas);
		// 完整方块图里也用根卡旁的 ＋ 恢复整侧。
		QPoint chip = window.sideChipCenter(true);
		QVERIFY(chip.x() >= 0);
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, chip);
		QTest::qWait(30);
		QCOMPARE(window.pathVisibleNodeCount(), 3);
		QCOMPARE(window.sideChipCenter(true), QPoint(-1, -1));

		window.setInitialFocus(SignalPathWindow::InitialFocus::Loads);
		auto *compact = window.findChild<QToolButton *>(QStringLiteral("signalPathCompact"));
		QVERIFY(compact);
		compact->click();
		QTest::qWait(60);
		QCOMPARE(window.pathVisibleNodeCount(), 2);
		chip = window.sideChipCenter(true);
		QVERIFY(chip.x() >= 0);
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, chip);
		QTest::qWait(60);
		QCOMPARE(window.pathVisibleNodeCount(), 3);
		QCOMPARE(window.sideChipCenter(true), QPoint(-1, -1));
	}

	void hidingDriversShiftsGraphLeft() {
		SignalPathWindow window(fanoutGraph(), settings());
		window.resize(1200, 800);
		window.show();
		QTest::qWait(30);
		const QPoint before = window.nodeCenter(0);
		QVERIFY(before.x() > 0);
		window.setInitialFocus(SignalPathWindow::InitialFocus::Loads);
		QTest::qWait(30);
		// 驱动侧不再占画布宽度，根卡随内容左移，右侧留给负载。
		const QPoint after = window.nodeCenter(0);
		QVERIFY(after.x() >= 0);
		QVERIFY(after.x() < before.x());
	}

	void narrowHeaderCollapsesSecondaryActions() {
		TraceGraph graph = fanoutGraph();
		graph.signal = QStringLiteral("a_long_signal_name_for_the_header");
		SignalPathWindow window(graph, settings());
		window.resize(1800, 800);
		window.show();
		QTest::qWait(50);
		auto *fit = window.findChild<QToolButton *>(QStringLiteral("signalPathFit"));
		auto *exportButton = window.findChild<QToolButton *>(
			QStringLiteral("signalPathExport"));
		auto *more = window.findChild<QToolButton *>(QStringLiteral("signalPathMore"));
		QVERIFY(fit && exportButton && more);
		QVERIFY(fit->isVisible());
		QVERIFY(!more->isVisible());
		// 窄到 Qt5 默认宽以下：低频按钮收进 ⋯，而不是被窗口边缘裁掉。
		window.resize(760, 800);
		QTest::qWait(50);
		QVERIFY(!fit->isVisible());
		QVERIFY(!exportButton->isVisible());
		QVERIFY(more->isVisible());
		window.resize(1800, 800);
		QTest::qWait(50);
		QVERIFY(fit->isVisible());
		QVERIFY(!more->isVisible());
	}

	void hoverShowsCodeSnippet() {
		SignalPathWindow window(graph(), settings());
		window.setFileTextProvider([](const QString &) { return sampleText(); });
		window.resize(1200, 800);
		window.show();
		QTest::qWait(50);
		int nodeId = -1;
		for (int i = 1; i < window.graph().nodes.size(); ++i) {
			if (!window.graph().nodes.at(i).file.isEmpty()) {
				nodeId = i;
				break;
			}
		}
		QVERIFY(nodeId > 0);
		auto *canvas = window.findChild<QWidget *>(QStringLiteral("signalPathCanvasPath"));
		QVERIFY(canvas);
		QTest::mouseMove(canvas, window.nodeCenter(nodeId));
		QTest::qWait(30);
		auto *tooltip = window.findChild<QWidget *>(QStringLiteral("hoverTooltip"));
		QVERIFY(tooltip);
		QVERIFY(tooltip->isVisible());
		auto *browser = tooltip->findChild<QTextBrowser *>(
			QStringLiteral("hoverTooltipBrowser"));
		QVERIFY(browser);
		const QString text = browser->toPlainText();
		QVERIFY(text.contains(QStringLiteral("sample.sv")));
		QVERIFY(text.contains(QStringLiteral("assign")));
	}

	void themeChangeKeepsRendering() {
		SignalPathWindow window(graph(), settings());
		window.resize(1000, 700);
		window.show();
		QTest::qWait(20);
		window.applyTheme(QStringLiteral("dark"));
		const QImage image = canvasImage(window);
		QVERIFY(!image.isNull());
		QVERIFY(image.width() > 100);
		QCOMPARE(window.mode(), SignalPathWindow::Mode::Path);
	}
};

QTEST_MAIN(TestSignalPathWindow)
#include "tst_signal_path_window.moc"
