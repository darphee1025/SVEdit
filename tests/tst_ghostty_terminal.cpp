// libghostty-vt 封装：喂字节、取渲染快照、颜色/宽字符/滚动/键编码（offscreen，无窗口）。
#include "terminal/GhosttyTerminalEngine.h"
#include "terminal/TerminalTheme.h"

#include <QtTest>

#include <algorithm>
#include <cmath>

using svedit::GhosttyTerminalEngine;
using svedit::terminalAnsiPalette;
using svedit::terminalReadableColor;

namespace {

QString rowText(const GhosttyTerminalEngine::Frame &frame, int row)
{
	QString text;
	if (row < 0 || row >= frame.lines.size())
		return text;
	for (const auto &cell : frame.lines.at(row)) {
		if (!cell.spacer)
			text += cell.text;
	}
	return text;
}

qreal contrastRatio(const QColor &left, const QColor &right)
{
	const auto luminance = [](const QColor &color) {
		const auto channel = [](qreal value) {
			return value <= 0.03928 ? value / 12.92
				: std::pow((value + 0.055) / 1.055, 2.4);
		};
		return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF())
			+ 0.0722 * channel(color.blueF());
	};
	const qreal a = luminance(left);
	const qreal b = luminance(right);
	return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

} // namespace

class TestGhosttyTerminal : public QObject {
	Q_OBJECT

private slots:
	void engineRendersPlainText() {
		GhosttyTerminalEngine engine(20, 5);
		QVERIFY(engine.isValid());
		engine.feed(QByteArrayLiteral("hello\r\nworld"));
		const auto frame = engine.frame();
		QCOMPARE(frame.cols, 20);
		QCOMPARE(frame.rows, 5);
		QCOMPARE(rowText(frame, 0).left(5), QStringLiteral("hello"));
		QCOMPARE(rowText(frame, 1).left(5), QStringLiteral("world"));
		QVERIFY(frame.cursor.visible);
		QCOMPARE(frame.cursor.x, 5);
		QCOMPARE(frame.cursor.y, 1);
	}

	void engineResolvesThemeColorsAndBold() {
		GhosttyTerminalEngine engine(20, 3);
		const auto palette = terminalAnsiPalette(false);
		engine.setTheme(palette, QColor(QStringLiteral("#202020")).rgb(),
			QColor(QStringLiteral("#ffffff")).rgb());
		engine.feed(QByteArrayLiteral("\x1b[31mred\x1b[0m \x1b[1;32mbold\x1b[0m"));
		const auto frame = engine.frame();
		const auto &first = frame.lines.at(0).at(0);
		QCOMPARE(first.text, QStringLiteral("r"));
		QCOMPARE(first.fg.rgb() & 0xffffff, palette.at(1) & 0xffffff);
		const auto &bold = frame.lines.at(0).at(4);
		QCOMPARE(bold.text, QStringLiteral("b"));
		QVERIFY(bold.bold);
		// 粗体 + 基础绿 = 亮绿（主题第 10 色）。
		QCOMPARE(bold.fg.rgb() & 0xffffff, palette.at(10) & 0xffffff);
	}

	void lightBackgroundKeeps256ColorLinksReadable() {
		const QColor background(QStringLiteral("#f4ecd8"));
		const QColor link(QStringLiteral("#00ffff"));
		const QColor adjusted = terminalReadableColor(link, background);
		QVERIFY2(adjusted.lightness() < link.lightness(),
			"高亮青色在米色底上必须压暗");
		QVERIFY2(contrastRatio(adjusted, background) >= 3.0,
			qPrintable(QStringLiteral("adjusted contrast %1")
				.arg(contrastRatio(adjusted, background))));
		// 已经达标的目录蓝不跟着变，保留 LS_COLORS 的色相。
		const QColor directory(QStringLiteral("#005fff"));
		QCOMPARE(terminalReadableColor(directory, background).rgb(), directory.rgb());
		// 深色底上的同色仍然清晰，不改。
		QCOMPARE(terminalReadableColor(link, QColor(QStringLiteral("#1e1e1e"))).rgb(),
			link.rgb());

		GhosttyTerminalEngine engine(20, 3);
		engine.setTheme(terminalAnsiPalette(false), QColor(QStringLiteral("#3b3228")).rgb(),
			background.rgb());
		engine.feed(QByteArrayLiteral("\x1b[38;5;51mcyan\x1b[0m"));
		const auto frame = engine.frame();
		QCOMPARE(frame.lines.at(0).at(0).fg.rgb() & 0xffffff, adjusted.rgb() & 0xffffff);
	}

	void engineHandlesWideCharacters() {
		GhosttyTerminalEngine engine(10, 3);
		engine.feed(QStringLiteral("中A").toUtf8());
		const auto frame = engine.frame();
		const auto &wide = frame.lines.at(0).at(0);
		QCOMPARE(wide.text, QStringLiteral("中"));
		QVERIFY(wide.wide);
		// 行迭代器不产出宽字符的占位格；宽字符占两列，后续字符从第 3 列开始。
		QVERIFY(frame.lines.at(0).at(1).text.isEmpty());
		QCOMPARE(frame.lines.at(0).at(2).text, QStringLiteral("A"));
	}

	void engineScrollsBackScrollback() {
		GhosttyTerminalEngine engine(20, 2);
		QByteArray bytes;
		for (int i = 0; i < 9; ++i)
			bytes += QStringLiteral("line%1\r\n").arg(i).toUtf8();
		bytes += QStringLiteral("line9").toUtf8();
		engine.feed(bytes);
		const auto bottom = engine.frame();
		QCOMPARE(rowText(bottom, 0).left(6), QStringLiteral("line8"));
		QCOMPARE(rowText(bottom, 1).left(6), QStringLiteral("line9"));
		const auto bar = engine.scrollbar();
		QVERIFY(bar.total >= 10);
		engine.scrollRows(-3);
		const auto scrolled = engine.frame();
		QCOMPARE(rowText(scrolled, 0).left(6), QStringLiteral("line5"));
		engine.scrollToBottom();
		QCOMPARE(rowText(engine.frame(), 1).left(6), QStringLiteral("line9"));
	}

	void engineSelectsAndCopiesText() {
		GhosttyTerminalEngine engine(30, 4);
		engine.feed(QByteArrayLiteral("hello world\r\nsecond line"));
		QVERIFY(engine.selectViewportRange(0, 0, 4, 0));
		QVERIFY(engine.hasSelection());
		QCOMPARE(engine.selectionText(), QStringLiteral("hello"));
		QVERIFY(engine.selectViewportRange(0, 0, 10, 1));
		QCOMPARE(engine.selectionText(), QStringLiteral("hello world\nsecond line"));
		QVERIFY(engine.selectViewportRange(0, 0, 2, 1, true));
		QCOMPARE(engine.selectionText(), QStringLiteral("hel\nsec"));
		QVERIFY(engine.selectWordAt(8, 0));
		QCOMPARE(engine.selectionText(), QStringLiteral("world"));
		const auto frame = engine.frame();
		QVERIFY(frame.lines.at(0).at(6).selected);
		QVERIFY(engine.selectAll());
		QVERIFY(engine.hasSelection());
		engine.clearSelection();
		QVERIFY(!engine.hasSelection());
		QVERIFY(engine.selectionText().isEmpty());
	}

	void engineTracksMousePointerShape() {
		GhosttyTerminalEngine engine(20, 4);
		QCOMPARE(engine.mouseShape(), static_cast<int>(GHOSTTY_MOUSE_SHAPE_TEXT));
		engine.feed(QByteArrayLiteral("\x1b]22;pointer\x1b\\"));
		QCOMPARE(engine.mouseShape(),
			static_cast<int>(GHOSTTY_MOUSE_SHAPE_POINTER));
		engine.feed(QByteArrayLiteral("\x1b]22;default\x1b\\"));
		QCOMPARE(engine.mouseShape(),
			static_cast<int>(GHOSTTY_MOUSE_SHAPE_DEFAULT));
	}

	void engineEncodesMouseOnlyWhenTracking() {
		GhosttyTerminalEngine engine(10, 5);
		QVERIFY(!engine.mouseTracking());
		QVERIFY(engine.encodeMouse(GHOSTTY_MOUSE_ACTION_PRESS,
			GHOSTTY_MOUSE_BUTTON_LEFT, 15, 30, Qt::NoModifier, true, false,
			100, 100, 10, 15).isEmpty());

		engine.feed(QByteArrayLiteral("\x1b[?1000h\x1b[?1006h"));
		QVERIFY(engine.mouseTracking());
		const QByteArray press = engine.encodeMouse(GHOSTTY_MOUSE_ACTION_PRESS,
			GHOSTTY_MOUSE_BUTTON_LEFT, 15, 30, Qt::NoModifier, true, false,
			100, 100, 10, 15);
		QVERIFY2(press.contains("<0;2;3M"), press.toHex().constData());
		const QByteArray release = engine.encodeMouse(GHOSTTY_MOUSE_ACTION_RELEASE,
			GHOSTTY_MOUSE_BUTTON_LEFT, 15, 30, Qt::NoModifier, false, false,
			100, 100, 10, 15);
		QVERIFY2(release.contains("<0;2;3m"), release.toHex().constData());

		engine.feed(QByteArrayLiteral("\x1b[?1000l\x1b[?1006l"));
		QVERIFY(!engine.mouseTracking());
	}

	void engineReportsTitleFromOsc2() {
		GhosttyTerminalEngine engine(20, 4);
		QVERIFY(engine.isValid());
		QVERIFY(engine.title().isEmpty());
		QStringList seen;
		engine.setTitleHook([&seen](const QString &title) { seen.append(title); });

		engine.feed(QByteArrayLiteral("\x1b]2;top.sv - VIM\x1b\\"));
		QCOMPARE(engine.title(), QStringLiteral("top.sv - VIM"));
		QCOMPARE(seen.size(), 1);

		// 同一个标题重复上报不再回调（vimprompt 每次都发）。
		engine.feed(QByteArrayLiteral("\x1b]0;top.sv - VIM\x07"));
		QCOMPARE(seen.size(), 1);

		// 空标题表示程序清掉了标题。
		engine.feed(QByteArrayLiteral("\x1b]2;\x1b\\"));
		QVERIFY(engine.title().isEmpty());
		QCOMPARE(seen.size(), 2);
		QCOMPARE(seen.last(), QString());
	}

	void engineReportsRawPwdFromOsc7() {
		GhosttyTerminalEngine engine(20, 4);
		QStringList seen;
		engine.setPwdHook([&seen](const QString &pwd) { seen.append(pwd); });
		engine.feed(QByteArrayLiteral("\x1b]7;file://build01/workspace/sim\x1b\\"));
		QCOMPARE(engine.pwd(), QStringLiteral("file://build01/workspace/sim"));
		QCOMPARE(seen.size(), 1);
		// 库只负责搬运原始字节：URI 的 host/path 由宿主解析，engine 不做猜测。
		QVERIFY(engine.pwd().startsWith(QStringLiteral("file://")));
	}

	void viewportLineReturnsSingleRowSnapshot() {
		GhosttyTerminalEngine engine(20, 3);
		engine.feed(QStringLiteral("hello 中world").toUtf8());
		const auto line = engine.viewportLine(0);
		QCOMPARE(line.cols, 20);
		QCOMPARE(static_cast<int>(line.cells.size()), 20);
		QCOMPARE(static_cast<int>(line.spacers.size()), 20);
		QCOMPARE(static_cast<int>(line.hyperlinks.size()), 20);
		QString text;
		for (const QString &cell : line.cells)
			text += cell;
		QCOMPARE(text, QStringLiteral("hello 中world"));
		QCOMPARE(line.cells.at(6), QStringLiteral("中"));
		QVERIFY(line.spacers.at(7));
		QCOMPARE(line.cells.at(8), QStringLiteral("w"));
		// 拼接文本第 6 个字符是「中」后接的 'w'，它落在第 8 列。
		QCOMPARE(static_cast<int>(line.charColumns.size()), text.size());
		QCOMPARE(line.charColumns.at(7), 8);
		// 越界行号被 clamp，不应崩溃。
		QCOMPARE(engine.viewportLine(99).cols, 20);
	}

	void hyperlinkUriExposedPerCell() {
		GhosttyTerminalEngine engine(20, 3);
		engine.feed(QByteArrayLiteral(
			"\x1b]8;;file:///tmp/a.sv\x1b\\link\x1b]8;;\x1b\\"));
		QCOMPARE(engine.hyperlinkAt(0, 0), QStringLiteral("file:///tmp/a.sv"));
		QCOMPARE(engine.hyperlinkAt(3, 0), QStringLiteral("file:///tmp/a.sv"));
		QCOMPARE(engine.hyperlinkAt(6, 0), QString());
		const auto line = engine.viewportLine(0);
		QCOMPARE(line.hyperlinks.at(1), QStringLiteral("file:///tmp/a.sv"));
		QCOMPARE(line.cells.at(1), QStringLiteral("i"));
	}

	void engineEncodesCommonKeys() {
		GhosttyTerminalEngine engine(20, 3);
		QCOMPARE(engine.encodeKey(Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"), false),
			QByteArrayLiteral("\r"));
		QCOMPARE(engine.encodeKey(Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"), false),
			QByteArrayLiteral("\t"));
		QCOMPARE(engine.encodeKey(Qt::Key_Backspace, Qt::NoModifier, QString(), false),
			QByteArrayLiteral("\x7f"));
		QCOMPARE(engine.encodeKey(Qt::Key_C, Qt::ControlModifier, QStringLiteral("\x03"), false),
			QByteArrayLiteral("\x03"));
		QCOMPARE(engine.encodeKey(Qt::Key_Up, Qt::NoModifier, QString(), false),
			QByteArrayLiteral("\x1b[A"));
		QCOMPARE(engine.encodeKey(Qt::Key_Backtab, Qt::ShiftModifier, QStringLiteral("\x0b"), false),
			QByteArrayLiteral("\x1b[Z"));
	}
};

QTEST_MAIN(TestGhosttyTerminal)
#include "tst_ghostty_terminal.moc"