// 代码地图（C 概览标尺 / B 结构色带）的宽度、右边距、可见性与点击定位。
// 真实观感（主题、字体、路径栏位置）仍以 Qt6/Qt5 实窗截图验收。
#include "app/Theme.h"
#include "editor/EditorView.h"
#include "editor/Minimap.h"

#include <QAction>
#include <QApplication>
#include <QSignalSpy>
#include <QTest>
#include <QTimer>
#include <QToolButton>

#include <Scintilla.h>

#include <algorithm>

using svedit::EditorView;
using svedit::MinimapCategory;
using svedit::MinimapMode;
using svedit::MinimapWidget;
using svedit::themeById;

namespace {

QString sampleText(int declarations) {
	QStringList lines;
	lines << QStringLiteral("// code map sample\n");
	lines << QStringLiteral("module demo_map;\n");
	for (int i = 0; i < declarations; ++i) {
		lines << QStringLiteral("  // block %1\n").arg(i);
		lines << QStringLiteral("  logic [7:0] signal_%1;\n").arg(i);
		lines << QStringLiteral("  always_comb begin\n")
			<< QStringLiteral("    if (signal_%1 == 8'h00)\n").arg(i)
			<< QStringLiteral("      signal_%1 = 8'h01;\n").arg(i)
			<< QStringLiteral("  end\n");
	}
	lines << QStringLiteral("endmodule\n");
	return lines.join(QString());
}

MinimapWidget *minimapOf(EditorView &view) {
	return view.findChild<MinimapWidget *>(QStringLiteral("editorMinimap"));
}

} // namespace

class TestEditorMinimap : public QObject {
	Q_OBJECT

private slots:
	void defaultsToOffWithoutReservedSpace() {
		EditorView view;
		view.resize(960, 640);
		view.show();
		QTest::qWait(20);

		QCOMPARE(view.minimapMode(), MinimapMode::Off);
		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);
		QVERIFY(minimap->isHidden());
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINRIGHT)), 1);
	}

	void mapAndRulerReserveTheirWidth() {
		EditorView view;
		view.resize(960, 640);
		QString failure;
		QVERIFY2(view.installHdlLexer(&failure), qPrintable(failure));
		view.setDocumentText(sampleText(80));
		view.show();
		QTest::qWait(20);

		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);

		view.setMinimapMode(MinimapMode::Map);
		QTest::qWait(20);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINRIGHT)), 84);
		QCOMPARE(minimap->width(), 84);
		QVERIFY(minimap->isVisible());
		QCOMPARE(minimap->height(), view.viewport()->height());
		// 只贴在编辑视口右缘（竖向滚动条左侧），不会伸到路径栏区域。
		QCOMPARE(minimap->geometry().right(), view.viewport()->geometry().right());
		QCOMPARE(minimap->geometry().top(), view.viewport()->geometry().top());

		view.setMinimapMode(MinimapMode::Ruler);
		QTest::qWait(20);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINRIGHT)), 16);
		QCOMPARE(minimap->width(), 16);
		QVERIFY(minimap->isVisible());

		view.setMinimapMode(MinimapMode::Off);
		QTest::qWait(20);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINRIGHT)), 1);
		QVERIFY(minimap->isHidden());
	}

	void clickRequestsScrollToClickedLine() {
		EditorView view;
		view.resize(960, 640);
		view.setDocumentText(sampleText(160));
		view.show();
		QTest::qWait(20);

		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);
		view.setMinimapMode(MinimapMode::Map);
		QTest::qWait(20);
		QVERIFY(minimap->isVisible());

		QSignalSpy requested(minimap, &MinimapWidget::scrollRequested);
		QVERIFY(requested.isValid());
		const int y = minimap->height() / 2;
		const int clickedLine = minimap->lineAtY(y);
		QTest::mouseClick(minimap, Qt::LeftButton, Qt::NoModifier, QPoint(10, y));

		QCOMPARE(requested.count(), 1);
		QCOMPARE(requested.takeFirst().at(0).toInt(), clickedLine);
		const int total = static_cast<int>(view.send(SCI_GETLINECOUNT));
		const int visible = std::max(1, static_cast<int>(view.send(SCI_LINESONSCREEN)));
		const int expectedTop = std::clamp(clickedLine, 0, std::max(0, total - visible));
		QCOMPARE(static_cast<int>(view.send(SCI_GETFIRSTVISIBLELINE)), expectedTop);
	}

	void dragRepeatedlyScrollsWithoutMovingCaret() {
		EditorView view;
		view.resize(960, 640);
		view.setDocumentText(sampleText(160));
		view.show();
		QTest::qWait(20);
		view.setMinimapMode(MinimapMode::Map);
		QTest::qWait(20);
		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);
		QVERIFY(minimap->isVisible());
		const int caretLine = view.currentLine();

		QSignalSpy requested(minimap, &MinimapWidget::scrollRequested);
		QVERIFY(requested.isValid());
		const int y1 = minimap->height() / 4;
		const int y2 = minimap->height() * 3 / 4;
		QTest::mousePress(minimap, Qt::LeftButton, Qt::NoModifier, QPoint(10, y1));
		QTest::mouseMove(minimap, QPoint(10, y2));
		QTest::mouseRelease(minimap, Qt::LeftButton, Qt::NoModifier, QPoint(10, y2));

		QVERIFY2(requested.count() >= 2,
			qPrintable(QStringLiteral("drag emitted %1 times").arg(requested.count())));
		const int total = static_cast<int>(view.send(SCI_GETLINECOUNT));
		const int visible = std::max(1, static_cast<int>(view.send(SCI_LINESONSCREEN)));
		const int expectedTop = std::clamp(minimap->lineAtY(y2), 0,
			std::max(0, total - visible));
		QTRY_COMPARE(static_cast<int>(view.send(SCI_GETFIRSTVISIBLELINE)), expectedTop);
		QCOMPARE(view.currentLine(), caretLine);
	}

	void clickInRulerAlsoScrolls() {
		EditorView view;
		view.resize(960, 640);
		view.show();
		QTest::qWait(20);
		// 启动顺序：设置先落到空白编辑器，文件文本随后载入；总行数必须跟着更新。
		view.setMinimapMode(MinimapMode::Ruler);
		view.setDocumentText(sampleText(160));
		QTest::qWait(20);
		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);
		QVERIFY(minimap->isVisible());

		const int y = minimap->height() / 2;
		const int clickedLine = minimap->lineAtY(y);
		QTest::mouseClick(minimap, Qt::LeftButton, Qt::NoModifier, QPoint(8, y));
		const int total = static_cast<int>(view.send(SCI_GETLINECOUNT));
		const int visible = std::max(1, static_cast<int>(view.send(SCI_LINESONSCREEN)));
		const int expectedTop = std::clamp(clickedLine, 0, std::max(0, total - visible));
		QTRY_COMPARE(static_cast<int>(view.send(SCI_GETFIRSTVISIBLELINE)), expectedTop);
	}

	void verticalScrollDoesNotMoveMinimap() {
		EditorView view;
		view.resize(960, 640);
		view.setDocumentText(sampleText(160));
		view.show();
		QTest::qWait(20);
		view.setMinimapMode(MinimapMode::Map);
		QTest::qWait(20);
		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);
		QVERIFY(minimap->isVisible());

		const QPoint before = minimap->mapToGlobal(QPoint(0, 0));
		const QSize beforeSize = minimap->size();
		// Scintilla 的滚动优化会直接 scroll viewport；代码地图不能跟着卷走。
		view.send(SCI_LINESCROLL, 0, 40);
		QTest::qWait(20);
		QVERIFY2(static_cast<int>(view.send(SCI_GETFIRSTVISIBLELINE)) > 0,
			"scrolling did not move the editor");
		QCOMPARE(minimap->mapToGlobal(QPoint(0, 0)), before);
		QCOMPARE(minimap->size(), beforeSize);
	}

	void lineAtYSpansTheWholeDocument() {
		EditorView view;
		view.resize(960, 640);
		view.setDocumentText(sampleText(40));
		view.show();
		QTest::qWait(20);
		view.setMinimapMode(MinimapMode::Ruler);
		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);
		QVERIFY(minimap->height() > 0);

		const int total = static_cast<int>(view.send(SCI_GETLINECOUNT));
		QCOMPARE(minimap->lineAtY(0), 0);
		QCOMPARE(minimap->lineAtY(minimap->height() - 1), total - 1);
		const int half = minimap->lineAtY(minimap->height() / 2);
		QVERIFY(half > 0);
		QVERIFY(half < total - 1);
	}

	void semanticCategoriesAndTooltip() {
		const QString text = QStringLiteral(
			"module m;\n"
			"  input logic clk;\n"
			"  output logic q;\n"
			"  logic a;\n"
			"  // note\n"
			"  child u_child (.a(a));\n"
			"  always_ff @(posedge clk) begin\n"
			"    q <= a;\n"
			"  end\n"
			"  always_comb begin\n"
			"    a = q;\n"
			"  end\n"
			"  always @(*) begin\n"
			"    a = q;\n"
			"  end\n"
			"  always @(posedge clk) begin\n"
			"    q <= a;\n"
			"  end\n"
			"  always @(a or q) begin\n"
			"    a = q;\n"
			"  end\n"
			"  assign q = a;\n"
			"endmodule\n");
		EditorView view;
		view.resize(960, 640);
		view.setDocumentText(text);
		view.show();
		QTest::qWait(20);
		view.setMinimapMode(MinimapMode::Map);
		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);
		// 静态 toolTip 会在悬停计时后顶掉分类提示，控件必须保持为空。
		QVERIFY(minimap->toolTip().isEmpty());
		const QStringList source = text.split(QLatin1Char('\n'));
		auto lineOf = [&source](const QString &needle) {
			for (int i = 0; i < source.size(); ++i) {
				if (source.at(i).contains(needle))
					return i;
			}
			return -1;
		};
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("input logic clk"))),
			MinimapCategory::Input);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("output logic q"))),
			MinimapCategory::Output);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("logic a;"))),
			MinimapCategory::Declaration);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("// note"))),
			MinimapCategory::Comment);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("u_child"))),
			MinimapCategory::Instance);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("always_ff"))),
			MinimapCategory::AlwaysFf);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("always_comb"))),
			MinimapCategory::AlwaysComb);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("always @(*)"))),
			MinimapCategory::AlwaysComb);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("always @(posedge clk)"))),
			MinimapCategory::AlwaysFf);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("always @(a or q)"))),
			MinimapCategory::AlwaysComb);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("assign q"))),
			MinimapCategory::Assign);
		QCOMPARE(minimap->categoryAtSourceLine(lineOf(QStringLiteral("endmodule"))),
			MinimapCategory::Definition);

		const int inputLine = lineOf(QStringLiteral("input logic clk"));
		const int total = static_cast<int>(view.send(SCI_GETLINECOUNT));
		const int y = std::clamp(static_cast<int>((inputLine + 0.5) * minimap->height() / total),
			0, minimap->height() - 1);
		QVERIFY2(minimap->tooltipAtY(y).contains(QStringLiteral("输入端口")),
			qPrintable(minimap->tooltipAtY(y)));
	}

	void themeKeysRoundTrip() {
		QCOMPARE(svedit::minimapThemeKey(svedit::MinimapTheme::Semantic),
			QStringLiteral("semantic"));
		QCOMPARE(svedit::minimapThemeKey(svedit::MinimapTheme::Aggregate),
			QStringLiteral("aggregate"));
		QCOMPARE(svedit::minimapThemeKey(svedit::MinimapTheme::Window),
			QStringLiteral("window"));
		QCOMPARE(svedit::minimapThemeKey(svedit::MinimapTheme::G3),
			QStringLiteral("g3"));
		QCOMPARE(svedit::minimapThemeKey(svedit::MinimapTheme::Blocks),
			QStringLiteral("blocks"));
		QCOMPARE(svedit::minimapThemeFromKey(QStringLiteral("AGGREGATE")),
			svedit::MinimapTheme::Aggregate);
		QCOMPARE(svedit::minimapThemeFromKey(QStringLiteral("window")),
			svedit::MinimapTheme::Window);
		QCOMPARE(svedit::minimapThemeFromKey(QStringLiteral("BLOCKS")),
			svedit::MinimapTheme::Blocks);
		QCOMPARE(svedit::minimapThemeFromKey(QStringLiteral("unknown")),
			svedit::MinimapTheme::Semantic);
	}

	void aggregateThemeMapsVisualRowsToSourceRanges() {
		QVector<svedit::MinimapLine> lines;
		for (int i = 0; i < 2000; ++i) {
			svedit::MinimapLine line;
			line.indent = static_cast<quint16>(i % 4);
			line.length = static_cast<quint16>(10 + i % 20);
			line.color = qRgb(0x2a, 0x9d, 0x8f);
			line.category = (i % 7 == 0) ? MinimapCategory::AlwaysFf
				: MinimapCategory::Assign;
			if (i % 23 == 0)
				line.controlKind = 2;
			lines.append(line);
		}
		MinimapWidget widget;
		widget.setGeometry(200, 200, 84, 400);
		widget.setTheme(svedit::themeById(QStringLiteral("sepia")).editor.background,
			svedit::themeById(QStringLiteral("sepia")).editor.foreground, QColor());
		widget.show();
		widget.setMode(MinimapMode::Map);
		widget.setDocument(lines, lines.size(), 1);
		widget.setViewport(0, 40, lines.size());
		widget.setThemeMode(svedit::MinimapTheme::Aggregate);
		QApplication::processEvents();
		QVERIFY(!widget.grab().isNull());

		// 2000 行聚合到约 200 个视觉行：每个视觉行覆盖一段连续源行。
		QCOMPARE(widget.lineAtY(0), 0);
		const int midLine = widget.lineAtY(200);
		QVERIFY2(midLine > 900 && midLine < 1100, qPrintable(QString::number(midLine)));
		QVERIFY(widget.lineAtY(399) > 1900);
		QVERIFY(widget.tooltipAtY(200).contains(QStringLiteral("第")));

		// 切回语义横条后不再按聚合行映射。
		widget.setThemeMode(svedit::MinimapTheme::Semantic);
		QApplication::processEvents();
		QVERIFY(!widget.grab().isNull());
		const int semanticLine = widget.lineAtY(200);
		QVERIFY2(qAbs(semanticLine - 1000) < 60, qPrintable(QString::number(semanticLine)));
	}

	void windowThemeFollowsViewport() {
		QVector<svedit::MinimapLine> lines;
		for (int i = 0; i < 4000; ++i) {
			svedit::MinimapLine line;
			line.length = 20;
			line.indent = 2;
			line.color = qRgb(0xcb, 0x4b, 0x16);
			line.category = MinimapCategory::AlwaysFf;
			lines.append(line);
		}
		MinimapWidget widget;
		widget.setGeometry(200, 200, 84, 300);
		widget.show();
		widget.setMode(MinimapMode::Map);
		widget.setDocument(lines, lines.size(), 1);
		widget.setViewport(2000, 60, lines.size());
		widget.setThemeMode(svedit::MinimapTheme::Window);
		QApplication::processEvents();
		QVERIFY(!widget.grab().isNull());

		// 300px / 3px = 100 行窗口，中心对准视口。
		QVERIFY(widget.lineAtY(0) > 1900);
		QVERIFY(widget.lineAtY(0) < 2000);
		QVERIFY(widget.lineAtY(299) < 2100);
		// 滚动后窗口内容跟随：重建并更新映射。
		widget.setViewport(3000, 60, lines.size());
		QApplication::processEvents();
		QVERIFY(!widget.grab().isNull());
		QVERIFY(widget.lineAtY(0) > 2900);
		QVERIFY(widget.lineAtY(299) < 3100);
	}

	void semanticThemeCapsShortFileAtThreePixelsPerLine() {
		QVector<svedit::MinimapLine> lines;
		for (int i = 0; i < 50; ++i) {
			svedit::MinimapLine line;
			line.length = 12;
			line.color = qRgb(0x5f, 0x7d, 0x3a);
			line.category = MinimapCategory::Assign;
			lines.append(line);
		}
		MinimapWidget widget;
		widget.setGeometry(200, 200, 84, 600);
		widget.show();
		widget.setMode(MinimapMode::Map);
		widget.setDocument(lines, lines.size(), 1);
		widget.setViewport(0, 20, lines.size());
		QApplication::processEvents();
		QVERIFY(!widget.grab().isNull());
		// 50 行只占 150px：y=149 是最后一行，再往下仍是最后一行。
		QCOMPARE(widget.lineAtY(149), 49);
		QCOMPARE(widget.lineAtY(500), 49);
		// 3px/行：y=20 落在第 7 行（20*50/150）。
		QCOMPARE(widget.lineAtY(20), 6);
		QVERIFY(widget.tooltipAtY(20).contains(QStringLiteral("第 7 行")));
	}

	void themeButtonAppearsOnHoverAndHidesOnTimeout() {
		MinimapWidget widget;
		// 离屏平台的鼠标默认在 (0,0)，把控件挪开，避免 show 时自动收到 Enter。
		widget.setGeometry(200, 200, 84, 600);
		widget.show();
		widget.setMode(MinimapMode::Map);
		QApplication::processEvents();
		auto *button = widget.findChild<QToolButton *>(
			QStringLiteral("minimapThemeButton"));
		QVERIFY(button);
		QVERIFY(!button->isVisible());

		// 鼠标经过色带其它位置不显示按钮。
		QTest::mouseMove(&widget, QPoint(20, 300));
		QVERIFY(!button->isVisible());
		// 只有进入右上角按钮区域才出现。
		QTest::mouseMove(&widget, button->geometry().center());
		QVERIFY(button->isVisible());
		// 离开按钮区域后开始 5 秒隐藏计时。
		QTest::mouseMove(&widget, QPoint(20, 300));
		QTimer *hideTimer = nullptr;
		for (QTimer *timer : widget.findChildren<QTimer *>()) {
			if (timer->isSingleShot() && timer->interval() == 5000)
				hideTimer = timer;
		}
		QVERIFY(hideTimer);
		QVERIFY(hideTimer->isActive());
		QMetaObject::invokeMethod(hideTimer, "timeout", Qt::DirectConnection);
		QVERIFY(!button->isVisible());
	}

	void controlLaneAndRightMarkerLanePaint() {
		QVector<svedit::MinimapLine> lines;
		for (int i = 0; i < 20; ++i) {
			svedit::MinimapLine line;
			line.length = 16;
			line.indent = 2;
			line.color = qRgb(0x5f, 0x7d, 0x3a);
			line.category = MinimapCategory::Assign;
			lines.append(line);
		}
		lines[0].controlKind = 2; // case：11px 满宽品红
		MinimapWidget widget;
		widget.setGeometry(200, 200, 84, 100);
		widget.show();
		widget.setMode(MinimapMode::Map);
		widget.setDocument(lines, lines.size(), 1);
		widget.setViewport(0, 10, lines.size());
		svedit::MinimapMark mark;
		mark.line = 0;
		mark.color = qRgb(0xd0, 0x30, 0x30);
		mark.priority = 2;
		widget.setMarks({mark});
		QApplication::processEvents();
		const QImage image = widget.grab().toImage();
		QVERIFY(!image.isNull());
		// 控制列：x = 84 - 8 - 14 + 3 = 65 起，case 占满 11px。
		const QColor control = image.pixelColor(70, 0);
		QVERIFY2(control.red() > control.green() + 80,
			qPrintable(control.name()));
		// 右轨 3px 空白 + 5px 标记（x=78..82 为标记，76..77 为空白）。
		const QColor gap = image.pixelColor(76, 0);
		const QColor marked = image.pixelColor(80, 0);
		QVERIFY2(qAbs(gap.red() - gap.green()) < 24 && qAbs(gap.green() - gap.blue()) < 24,
			qPrintable(gap.name()));
		QVERIFY2(marked.red() > marked.green() + 100, qPrintable(marked.name()));
	}

	void bothModesPaintWithSepiaTheme() {
		EditorView view;
		view.resize(960, 640);
		QString failure;
		QVERIFY2(view.installHdlLexer(&failure), qPrintable(failure));
		view.setDocumentText(sampleText(120));
		view.setTheme(themeById(QStringLiteral("sepia")).editor);
		view.show();
		QTest::qWait(20);
		MinimapWidget *minimap = minimapOf(view);
		QVERIFY(minimap);

		view.setMinimapMode(MinimapMode::Map);
		QPixmap map = minimap->grab();
		QVERIFY(!map.isNull());
		QCOMPARE(map.width(), minimap->width());
		QCOMPARE(map.height(), minimap->height());

		view.setMinimapMode(MinimapMode::Ruler);
		QPixmap ruler = minimap->grab();
		QVERIFY(!ruler.isNull());
		QCOMPARE(ruler.width(), 16);
	}
};

QTEST_MAIN(TestEditorMinimap)
#include "tst_editor_minimap.moc"
