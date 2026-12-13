// 内嵌终端：屏幕模型（ANSI 颜色/回车/退格/活动行）与真实 pty 的端到端验证（offscreen）。
#include "terminal/TerminalPanel.h"
#include "resources/BundledFont.h"
#ifdef SVEDIT_HAVE_GHOSTTY_VT
#include "terminal/GhosttyTerminalView.h"
#endif
#include "PtyGuard.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QKeyEvent>
#include <QLabel>
#include <QPointer>
#include <QMenu>
#include <QMouseEvent>
#include <QPlainTextEdit>
#include <QTextBlock>
#include <QTextCursor>
#include <QScrollBar>
#include <QToolButton>
#include <QToolTip>
#include <QSignalSpy>
#include <QWindow>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QTextDocument>
#include <QtTest>

using svedit::TerminalPanel;
using svedit::TerminalScreen;
using svedit::TerminalView;
#ifdef SVEDIT_HAVE_GHOSTTY_VT
using svedit::GhosttyTerminalView;
#endif

namespace {

QString runsText(const QVector<TerminalScreen::Run> &runs)
{
	QString text;
	for (const TerminalScreen::Run &run : runs)
		text += run.text;
	return text;
}

QVector<int> runsColors(const QVector<TerminalScreen::Run> &runs)
{
	QVector<int> colors;
	for (const TerminalScreen::Run &run : runs)
		colors.append(run.color);
	return colors;
}

} // namespace

class TestTerminal : public QObject {
	Q_OBJECT

private slots:
	void parserStripsAnsiAndHandlesCarriageReturn() {
		TerminalScreen screen;
		screen.feed("ab\r\x1b[31mcd\x1b[0m\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("cd\n"));
	}

	void parserHandlesBackspaceAndTabs() {
		TerminalScreen screen;
		screen.feed("abc\bX\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("abX\n"));
		screen.feed("abc\b \b");
		QCOMPARE(screen.currentText(), QStringLiteral("ab "));
		screen.feed("\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("ab \n"));
		screen.feed("a\tb\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("a\tb\n"));
	}

	void parserErasesToEndOfLineAfterBackspace() {
		// readline 的退格是 "\b" + EL（\x1b[K）：只左移光标不清字，显示会假装没退格。
		TerminalScreen screen;
		screen.feed("abc\b\x1b[K");
		QCOMPARE(screen.currentText(), QStringLiteral("ab"));
		screen.feed("\b\x1b[K");
		QCOMPARE(screen.currentText(), QStringLiteral("a"));
		screen.feed("\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("a\n"));
	}

	void parserFollowsReadlineCursorMoves() {
		// Ctrl-U：回车 + 右移到提示符末端 + EL；随后在行中插入字符时
		// readline 用 \x1b[C / \x1b[D 移动光标。
		TerminalScreen screen;
		screen.feed("P> echo abc");
		screen.feed("\r\x1b[C\x1b[C\x1b[C\x1b[K");
		QCOMPARE(screen.currentText(), QStringLiteral("P> "));
		screen.feed("ls");
		QCOMPARE(screen.currentText(), QStringLiteral("P> ls"));
		// readline 在行中插入时重印插入点之后的整段，再把光标移回插入位置。
		screen.feed("\x1b[D\x1b[DXls\x1b[D\x1b[D");
		QCOMPARE(screen.currentText(), QStringLiteral("P> Xls"));
		// 回到行首右移三列，用 \x1b[1P 删掉插入的 X。
		screen.feed("\r\x1b[3C\x1b[1P");
		QCOMPARE(screen.currentText(), QStringLiteral("P> ls"));
	}

	void parserClearsScreenOnEraseDisplay() {
		TerminalScreen screen;
		screen.feed("old line\nold live");
		screen.feed("\x1b[H\x1b[2J\x1b[3J");
		QVERIFY(screen.takeClearRequest());
		QVERIFY2(!screen.takeClearRequest(), "擦屏信号只应报一次");
		QCOMPARE(screen.currentText(), QString());
		QVERIFY2(screen.takeCompleted().isEmpty(), "擦屏前尚未取走的行不应再补回");
		screen.feed("P> ls\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("P> ls\n"));
		// CUP 的列参数与 Home：\x1b[H 回到行首。
		screen.feed("abc\x1b[HX");
		QCOMPARE(screen.currentText(), QStringLiteral("Xbc"));
	}

	void parserKeepsUtf8SplitAcrossFeeds() {
		TerminalScreen screen;
		const QByteArray chinese = QStringLiteral("中").toUtf8();
		QCOMPARE(chinese.size(), 3);
		screen.feed(chinese.left(1));
		screen.feed(chinese.mid(1, 1));
		screen.feed(chinese.mid(2) + "\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("中\n"));
	}

	void parserDropsOscTitleSequences() {
		TerminalScreen screen;
		screen.feed("\x1b]0;title\x07hello\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("hello\n"));
	}

	void parserKeepsSgrColors() {
		TerminalScreen screen;
		screen.feed("\x1b[31mred\x1b[0m plain\n");
		const QVector<TerminalScreen::Run> runs = screen.takeCompleted();
		QCOMPARE(runsText(runs), QStringLiteral("red plain\n"));
		const QVector<int> colors = runsColors(runs);
		// runs 按颜色合并：红段、复位后的普通段、换行段。
		QCOMPARE(colors, QVector<int>({1, -1, -1}));
		screen.feed("\x1b[92mbright\x1b[0m\n");
		QCOMPARE(runsColors(screen.takeCompleted()).value(0), 10);
	}

	void parserMaps256AndTrueColor() {
		TerminalScreen screen;
		screen.feed("\x1b[38;5;9mX\n");
		QCOMPARE(runsColors(screen.takeCompleted()).value(0), 9);
		screen.feed("\x1b[38;2;10;20;30mY\n");
		const QVector<int> colors = runsColors(screen.takeCompleted());
		QVERIFY((colors.value(0) & 0x1000000) != 0);
		QCOMPARE(colors.value(0) & 0xffffff, (10 << 16) | (20 << 8) | 30);
	}

	void parserExposesLiveLine() {
		TerminalScreen screen;
		screen.feed("prompt> ");
		QCOMPARE(screen.currentText(), QStringLiteral("prompt> "));
		QVERIFY(screen.takeCompleted().isEmpty());
		screen.feed("\r\n");
		QCOMPARE(runsText(screen.takeCompleted()), QStringLiteral("prompt> \n"));
		QCOMPARE(screen.currentText(), QString());
	}

	void terminalFontSizeAppliesToLineView() {
		TerminalPanel panel;
		panel.show();
		auto *view = panel.findChild<QPlainTextEdit *>(
			QStringLiteral("terminalText"));
		QVERIFY(view);
		panel.setTerminalFontSize(15);
		QCOMPARE(view->font().pointSize(), 15);
		panel.setTerminalFontSize(0);
		QVERIFY(view->font().pointSize() >= 8);
	}

	void terminalFontFamilyAppliesToBothBackends() {
		REQUIRE_PTY();
		TerminalPanel panel;
		panel.show();
		auto *line = panel.findChild<QPlainTextEdit *>(
			QStringLiteral("terminalText"));
		QVERIFY(line);
		line->appendPlainText(QStringLiteral("existing output"));
		const QString family = QFontDatabase::systemFont(
			QFontDatabase::FixedFont).family();
		QVERIFY(!family.isEmpty());
		panel.setTerminalFontFamily(family);
		QCOMPARE(line->font().family(), family);
		QCOMPARE(line->document()->defaultFont().family(), family);
#ifdef SVEDIT_HAVE_GHOSTTY_VT
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		panel.startShell(dir.path());
		auto *ghostty = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(ghostty);
		QCOMPARE(ghostty->font().family(), family);
		panel.stopShell();
#endif
		panel.setTerminalFontFamily(QString());
	}

	void selectingLineTerminalTextPublishesPrimarySelection() {
		REQUIRE_PTY();
		if (!QApplication::clipboard()->supportsSelection())
			QSKIP("platform has no X11 PRIMARY selection");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='P> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("P> ")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<QPlainTextEdit *>(QStringLiteral("terminalText"));
		QVERIFY(view);
		QApplication::clipboard()->setText(QStringLiteral("OLD_EDITOR_SELECTION"),
			QClipboard::Selection);
		view->selectAll();
		const QString selected = view->toPlainText();
		QVERIFY(!selected.isEmpty());
		const QPoint releasePos(5, 5);
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(releasePos),
			QPointF(view->viewport()->mapToGlobal(releasePos)), Qt::LeftButton,
			Qt::NoButton, Qt::NoModifier);
		QApplication::sendEvent(view->viewport(), &release);
		QCOMPARE(QApplication::clipboard()->text(QClipboard::Selection), selected);
		panel.stopShell();
	}

	void terminalDefaultsUseBundledFontAt13pt() {
		REQUIRE_PTY();
		TerminalPanel panel;
		panel.show();
		auto *line = panel.findChild<QPlainTextEdit *>(QStringLiteral("terminalText"));
		QVERIFY(line);
		const QString bundled = svedit::BundledFont::install().chosenFamily;
		QVERIFY(!bundled.isEmpty());
		QCOMPARE(line->font().family(), bundled);
		QCOMPARE(line->font().pointSize(), 13);
#ifdef SVEDIT_HAVE_GHOSTTY_VT
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		panel.startShell(dir.path());
		auto *ghostty = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(ghostty);
		QCOMPARE(ghostty->font().family(), bundled);
		QCOMPARE(ghostty->font().pointSize(), 13);
		panel.stopShell();
#endif
	}

	void middleButtonPastesPrimarySelectionInLineView() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='P> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("P> ")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<QPlainTextEdit *>(QStringLiteral("terminalText"));
		QVERIFY(view);
		QApplication::clipboard()->setText(QStringLiteral("echo MIDDLE_LINE\n"),
			QClipboard::Selection);
		QApplication::clipboard()->setText(QStringLiteral("echo MIDDLE_LINE\n"),
			QClipboard::Clipboard);
		QTest::mouseClick(view->viewport(), Qt::MiddleButton, Qt::NoModifier, QPoint(12, 12));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("MIDDLE_LINE")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void externalTerminalButtonAndCurrentDirectory() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		auto *button = panel.findChild<QToolButton *>(QStringLiteral("terminalExternal"));
		QVERIFY(button);
		QCOMPARE(button->text(), QStringLiteral("独立窗口"));
		QSignalSpy requested(&panel, &TerminalPanel::externalTerminalRequested);
		button->click();
		QCOMPARE(requested.count(), 1);

		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		QTRY_COMPARE(QFileInfo(panel.currentDirectory()).canonicalFilePath(),
			QFileInfo(dir.path()).canonicalFilePath());
		button->click();
		QCOMPARE(requested.count(), 2);
		panel.stopShell();
	}

	void ghosttyCursorShapeFollowsOsc22() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(720, 420);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		// 终端默认形状是 text（I 形）。
		QTRY_COMPARE(view->cursor().shape(), Qt::IBeamCursor);
		panel.sendBytes(QByteArrayLiteral("printf '\\033]22;pointer\\033\\\\'\n"));
		QTRY_COMPARE(view->cursor().shape(), Qt::PointingHandCursor);
		panel.sendBytes(QByteArrayLiteral("printf '\\033]22;default\\033\\\\'\n"));
		QTRY_COMPARE(view->cursor().shape(), Qt::ArrowCursor);
		panel.stopShell();
	}

#ifdef SVEDIT_HAVE_GHOSTTY_VT
	void middleButtonPastesPrimarySelectionInGhostty() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(720, 420);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='G> '\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("G> ")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		QApplication::clipboard()->setText(QStringLiteral("echo MIDDLE_GHOSTTY\n"),
			QClipboard::Selection);
		QApplication::clipboard()->setText(QStringLiteral("echo MIDDLE_GHOSTTY\n"),
			QClipboard::Clipboard);
		QTest::mouseClick(view, Qt::MiddleButton, Qt::NoModifier, QPoint(12, 12));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("MIDDLE_GHOSTTY")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void ghosttyCtrlClickOpensTerminalPath() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hit.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module hit; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='G> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("G>")),
			qPrintable(panel.plainText()));
		// 拆开路径，避免命令回显在实际输出前满足等待条件。
		panel.sendBytes(QByteArrayLiteral("printf './%s\\n' hit.sv\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("./hit.sv")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		const QStringList rows = panel.plainText().split(QLatin1Char('\n'));
		int row = -1;
		int column = -1;
		for (int i = rows.size() - 1; i >= 0; --i) {
			const int index = rows.at(i).indexOf(QStringLiteral("./hit.sv"));
			if (index >= 0) {
				row = i;
				column = index;
				break;
			}
		}
		QVERIFY(row >= 0);
		const QFontMetrics metrics(view->font());
		const int cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
		const int cellH = qMax(1, metrics.height());
		const QPoint pos(column * cellW + cellW / 2, row * cellH + cellH / 2);

		QSignalSpy spy(&panel, &TerminalPanel::pathOpenRequested);
		// 普通点击不打开任何东西。
		QTest::mouseClick(view, Qt::LeftButton, Qt::NoModifier, pos);
		QCOMPARE(spy.count(), 0);
		// Ctrl+点击命中相对路径，按 shell cwd 解析。
		QTest::mouseClick(view, Qt::LeftButton, Qt::ControlModifier, pos);
		QCOMPARE(spy.count(), 1);
		const QList<QVariant> args = spy.takeFirst();
		QCOMPARE(args.at(0).toString(), QFileInfo(file).canonicalFilePath());
		QCOMPARE(args.at(1).toInt(), 0);
		QCOMPARE(args.at(3).toBool(), false);

		// 应用开启鼠标上报后，Ctrl+点击仍归宿主（点击判定排在 shouldForwardMouse 之前）。
		panel.sendBytes(QByteArrayLiteral("printf '\\033[?1000h'\n"));
		QTest::qWait(120);
		QTest::mouseClick(view, Qt::LeftButton, Qt::ControlModifier, pos);
		QCOMPARE(spy.count(), 1);
		panel.sendBytes(QByteArrayLiteral("printf '\\033[?1000l'\n"));
		panel.stopShell();
	}

	void ghosttyHoverShowsNoPathTooltip() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hit.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module hit; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='G> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("G>")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("printf './%s\\n' hit.sv\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("./hit.sv")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		const QStringList rows = panel.plainText().split(QLatin1Char('\n'));
		int row = -1;
		int column = -1;
		for (int i = rows.size() - 1; i >= 0; --i) {
			const int index = rows.at(i).indexOf(QStringLiteral("./hit.sv"));
			if (index >= 0) {
				row = i;
				column = index;
				break;
			}
		}
		QVERIFY(row >= 0);
		const QFontMetrics metrics(view->font());
		const int cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
		const int cellH = qMax(1, metrics.height());
		const QPoint pos(column * cellW + cellW / 2, row * cellH + cellH / 2);

		QToolTip::hideText();
		QTest::mouseMove(view, pos);
		QTest::qWait(300);
		QVERIFY2(QToolTip::text().isEmpty(), qPrintable(QToolTip::text()));
		// 命中本身不受影响：Ctrl+点击照常发出请求。
		QSignalSpy spy(&panel, &TerminalPanel::pathOpenRequested);
		QTest::mouseClick(view, Qt::LeftButton, Qt::ControlModifier, pos);
		QCOMPARE(spy.count(), 1);
		panel.stopShell();
	}

	void ghosttyHoverHandOnlyWithCtrl() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hit.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module hit; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='G> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("G>")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("printf './%s\\n' hit.sv\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("./hit.sv")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		const QStringList rows = panel.plainText().split(QLatin1Char('\n'));
		int row = -1;
		int column = -1;
		for (int i = rows.size() - 1; i >= 0; --i) {
			const int index = rows.at(i).indexOf(QStringLiteral("./hit.sv"));
			if (index >= 0) {
				row = i;
				column = index;
				break;
			}
		}
		QVERIFY(row >= 0);
		const QFontMetrics metrics(view->font());
		const int cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
		const int cellH = qMax(1, metrics.height());
		const QPoint pos(column * cellW + cellW / 2, row * cellH + cellH / 2);

		QWindow *win = view->window()->windowHandle();
		QVERIFY(win);
		// 前面的用例可能留下全局修饰键状态；先清掉，QTest 合成的鼠标事件就不再带 Ctrl。
		QTest::keyRelease(win, Qt::Key_Control);
		view->setFocus();
		// QTest 在无按键时靠 QCursor::setPos 触发合成移动；光标若已停在目标上不会再有
		// 移动事件，先挪到别处再移到目标格，确保悬停真的发生。
		QTest::mouseMove(view, QPoint(2, 2));
		QTest::qWait(20);
		QTest::mouseMove(view, pos);
		QTest::qWait(300);
		// 悬停路径但没按 Ctrl：点击不会打开路径，光标不能变成手形。
		QVERIFY2(view->cursor().shape() != Qt::PointingHandCursor,
			"未按 Ctrl 的路径悬停不应显示手形");
		// 直接投递按键事件：QKeyEvent::modifiers() 对修饰键返回“事件发生后”的状态，
		// 按下 Ctrl 用事件前状态 NoModifier 构造、松开时反过来。
		QKeyEvent ctrlPress(QEvent::KeyPress, Qt::Key_Control, Qt::NoModifier);
		QApplication::sendEvent(view, &ctrlPress);
		QTRY_COMPARE(view->cursor().shape(), Qt::PointingHandCursor);
		QKeyEvent ctrlRelease(QEvent::KeyRelease, Qt::Key_Control, Qt::ControlModifier);
		QApplication::sendEvent(view, &ctrlRelease);
		QTRY_VERIFY2(view->cursor().shape() != Qt::PointingHandCursor,
			"松开 Ctrl 后应退出路径手形");
		// 还原全局修饰键状态，避免影响后续用例里 QTest 合成的鼠标事件。
		QTest::keyRelease(win, Qt::Key_Control);
		panel.stopShell();
	}

	void ghosttyContextMenuShowsPathActions() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hit.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module hit; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='G> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("G>")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("printf './%s\\n' hit.sv\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("./hit.sv")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		const QStringList rows = panel.plainText().split(QLatin1Char('\n'));
		int row = -1;
		int column = -1;
		for (int i = rows.size() - 1; i >= 0; --i) {
			const int index = rows.at(i).indexOf(QStringLiteral("./hit.sv"));
			if (index >= 0) {
				row = i;
				column = index;
				break;
			}
		}
		QVERIFY(row >= 0);
		const QFontMetrics metrics(view->font());
		const int cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
		const int cellH = qMax(1, metrics.height());
		const QPoint hitPos(column * cellW + cellW / 2, row * cellH + cellH / 2);

		QMenu *menu = view->createContextMenu(hitPos);
		QVERIFY(menu);
		QStringList data;
		for (QAction *action : menu->actions())
			data << action->data().toString();
		QVERIFY2(data.contains(QStringLiteral("terminal-path-open")),
			qPrintable(data.join(QLatin1Char(','))));
		QVERIFY(data.contains(QStringLiteral("terminal-path-copy")));
		delete menu;

		// 提示符行上没有路径：不出现路径项。
		const QPoint plainPos(cellW / 2, (rows.size() - 1) * cellH + cellH / 2);
		QMenu *plainMenu = view->createContextMenu(plainPos);
		QVERIFY(plainMenu);
		QStringList plainData;
		for (QAction *action : plainMenu->actions())
			plainData << action->data().toString();
		QVERIFY(!plainData.contains(QStringLiteral("terminal-path-open")));
		QVERIFY(!plainData.contains(QStringLiteral("terminal-path-copy")));
		delete plainMenu;
		panel.stopShell();
	}
#endif

	void lineCtrlClickOpensTerminalPath() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hit.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module hit; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='L> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("L> ")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("printf './%s\\n' hit.sv\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("./hit.sv")),
			qPrintable(panel.plainText()));
		auto *view = static_cast<TerminalView *>(panel.findChild<QPlainTextEdit *>(
			QStringLiteral("terminalText")));
		QVERIFY(view);
		QTextBlock block;
		for (QTextBlock candidate = view->document()->lastBlock();
			candidate.isValid(); candidate = candidate.previous()) {
			if (candidate.text().trimmed() == QLatin1String("./hit.sv")) {
				block = candidate;
				break;
			}
		}
		QVERIFY2(block.isValid(), qPrintable(view->toPlainText()));
		QTextCursor cursor(block);
		cursor.setPosition(block.position() + 2);
		const QRect rect = view->cursorRect(cursor);

		QSignalSpy spy(&panel, &TerminalPanel::pathOpenRequested);
		QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::NoModifier,
			rect.center());
		QCOMPARE(spy.count(), 0);
		QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier,
			rect.center());
		QCOMPARE(spy.count(), 1);
		const QList<QVariant> args = spy.takeFirst();
		QCOMPARE(args.at(0).toString(), QFileInfo(file).canonicalFilePath());
		QCOMPARE(args.at(3).toBool(), false);
		panel.stopShell();
	}

	void lineHoverShowsNoPathTooltip() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hit.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module hit; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='L> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("L> ")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("printf './%s\\n' hit.sv\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("./hit.sv")),
			qPrintable(panel.plainText()));
		auto *view = static_cast<TerminalView *>(panel.findChild<QPlainTextEdit *>(
			QStringLiteral("terminalText")));
		QVERIFY(view);
		QTextBlock block;
		for (QTextBlock candidate = view->document()->lastBlock();
			candidate.isValid(); candidate = candidate.previous()) {
			if (candidate.text().trimmed() == QLatin1String("./hit.sv")) {
				block = candidate;
				break;
			}
		}
		QVERIFY2(block.isValid(), qPrintable(view->toPlainText()));
		QTextCursor cursor(block);
		cursor.setPosition(block.position() + 2);
		const QRect rect = view->cursorRect(cursor);

		QToolTip::hideText();
		QTest::mouseMove(view->viewport(), rect.center());
		QTest::qWait(300);
		QVERIFY2(QToolTip::text().isEmpty(), qPrintable(QToolTip::text()));
		panel.stopShell();
	}

	void lineHoverHandOnlyWithCtrl() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hit.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module hit; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='L> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("L> ")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("printf './%s\\n' hit.sv\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("./hit.sv")),
			qPrintable(panel.plainText()));
		auto *view = static_cast<TerminalView *>(panel.findChild<QPlainTextEdit *>(
			QStringLiteral("terminalText")));
		QVERIFY(view);
		QTextBlock block;
		for (QTextBlock candidate = view->document()->lastBlock();
			candidate.isValid(); candidate = candidate.previous()) {
			if (candidate.text().trimmed() == QLatin1String("./hit.sv")) {
				block = candidate;
				break;
			}
		}
		QVERIFY2(block.isValid(), qPrintable(view->toPlainText()));
		QTextCursor cursor(block);
		cursor.setPosition(block.position() + 2);
		const QRect rect = view->cursorRect(cursor);

		QWindow *win = view->window()->windowHandle();
		QVERIFY(win);
		QTest::keyRelease(win, Qt::Key_Control);
		view->setFocus();
		// 同 ghostty：先挪开再回到目标格，避免光标已在原位置时收不到合成移动。
		QTest::mouseMove(view->viewport(), QPoint(2, 2));
		QTest::qWait(20);
		QTest::mouseMove(view->viewport(), rect.center());
		QTest::qWait(300);
		// 悬停路径但没按 Ctrl：点击不会打开路径，光标不能变成手形。
		QVERIFY2(view->viewport()->cursor().shape() != Qt::PointingHandCursor,
			"未按 Ctrl 的路径悬停不应显示手形");
		QKeyEvent ctrlPress(QEvent::KeyPress, Qt::Key_Control, Qt::NoModifier);
		QApplication::sendEvent(view, &ctrlPress);
		QTRY_COMPARE(view->viewport()->cursor().shape(), Qt::PointingHandCursor);
		QKeyEvent ctrlRelease(QEvent::KeyRelease, Qt::Key_Control, Qt::ControlModifier);
		QApplication::sendEvent(view, &ctrlRelease);
		QTRY_VERIFY2(view->viewport()->cursor().shape() != Qt::PointingHandCursor,
			"松开 Ctrl 后应退出路径手形");
		QTest::keyRelease(win, Qt::Key_Control);
		panel.stopShell();
	}

	void ghosttyCtrlClickOpensLsListedName() {
		REQUIRE_PTY();
		QTemporaryDir cwdDir;
		QTemporaryDir listedDir;
		QVERIFY(cwdDir.isValid() && listedDir.isValid());
		const QString file = QDir(listedDir.path()).filePath(
			QStringLiteral("listed.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module listed; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(cwdDir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='L> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("L>")),
			qPrintable(panel.plainText()));
		// 先 clear，让 ls 命令回显在输出行上方，便于验证“向上找 ls 目录”。
		panel.sendBytes(QStringLiteral("clear\n").toUtf8());
		panel.sendBytes(QStringLiteral("ls %1\n").arg(listedDir.path()).toUtf8());
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("listed.sv")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		const QStringList rows = panel.plainText().split(QLatin1Char('\n'));
		int row = -1;
		int column = -1;
		for (int i = rows.size() - 1; i >= 0; --i) {
			const int index = rows.at(i).indexOf(QStringLiteral("listed.sv"));
			if (index >= 0 && rows.at(i).trimmed() == QLatin1String("listed.sv")) {
				row = i;
				column = index;
				break;
			}
		}
		QVERIFY(row >= 0);
		const QFontMetrics metrics(view->font());
		const int cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
		const int cellH = qMax(1, metrics.height());
		const QPoint pos(column * cellW + cellW / 2, row * cellH + cellH / 2);
		QSignalSpy spy(&panel, &TerminalPanel::pathOpenRequested);
		QTest::mouseClick(view, Qt::LeftButton, Qt::ControlModifier, pos);
		QCOMPARE(spy.count(), 1);
		const QList<QVariant> args = spy.takeFirst();
		QCOMPARE(args.at(0).toString(), QFileInfo(file).canonicalFilePath());
		QCOMPARE(args.at(3).toBool(), false);
		panel.stopShell();
	}

	void lineCtrlClickOpensLsListedName() {
		REQUIRE_PTY();
		QTemporaryDir cwdDir;
		QTemporaryDir listedDir;
		QVERIFY(cwdDir.isValid() && listedDir.isValid());
		const QString file = QDir(listedDir.path()).filePath(
			QStringLiteral("listed.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module listed; endmodule\n");
		source.close();

		TerminalPanel panel;
		panel.resize(760, 460);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(cwdDir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='LL> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("LL>")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QStringLiteral("clear\n").toUtf8());
		panel.sendBytes(QStringLiteral("ls %1\n").arg(listedDir.path()).toUtf8());
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("listed.sv")),
			qPrintable(panel.plainText()));
		auto *view = static_cast<TerminalView *>(panel.findChild<QPlainTextEdit *>(
			QStringLiteral("terminalText")));
		QVERIFY(view);
		QTextBlock block;
		for (QTextBlock candidate = view->document()->lastBlock();
			candidate.isValid(); candidate = candidate.previous()) {
			if (candidate.text().trimmed() == QLatin1String("listed.sv")) {
				block = candidate;
				break;
			}
		}
		QVERIFY2(block.isValid(), qPrintable(view->toPlainText()));
		QTextCursor cursor(block);
		cursor.setPosition(block.position() + 2);
		const QRect rect = view->cursorRect(cursor);
		QSignalSpy spy(&panel, &TerminalPanel::pathOpenRequested);
		QTest::mouseClick(view->viewport(), Qt::LeftButton, Qt::ControlModifier,
			rect.center());
		QCOMPARE(spy.count(), 1);
		const QList<QVariant> args = spy.takeFirst();
		QCOMPARE(args.at(0).toString(), QFileInfo(file).canonicalFilePath());
		QCOMPARE(args.at(3).toBool(), false);
		panel.stopShell();
	}

	void ghosttyMouseSelectionCopiesText() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(720, 420);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='S> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("S>")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("echo SELECTME\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("SELECTME")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		view->setFocus();
		// 启动期提示符可能占多行，且回显与输出有先后：只认纯输出行，
		// 并等它真正出现后再按行定位。
		const auto outputRowOf = [&panel]() {
			const QStringList rows = panel.plainText().split(QLatin1Char('\n'));
			for (int i = 0; i < rows.size(); ++i) {
				if (rows.at(i).trimmed() == QStringLiteral("SELECTME"))
					return i;
			}
			return -1;
		};
		QTRY_VERIFY_WITH_TIMEOUT(outputRowOf() >= 0, 8000);
		const int outputRow = outputRowOf();
		QVERIFY2(outputRow >= 0, qPrintable(panel.plainText()));
		const QFontMetrics metrics(view->font());
		const int cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
		const int cellH = qMax(1, metrics.height());
		const QPoint start(1, outputRow * cellH + cellH / 2);
		const QPoint end(8 * cellW + cellW / 2, outputRow * cellH + cellH / 2);
		QApplication::clipboard()->setText(QString());
		QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
		QMouseEvent move(QEvent::MouseMove, QPointF(end),
			QPointF(view->mapToGlobal(end)), Qt::NoButton, Qt::LeftButton,
			Qt::NoModifier);
		QApplication::sendEvent(view, &move);
		QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, end);
		// 终端里选中文本后，X11 PRIMARY 应指向刚选中的内容，而不是更早的编辑器选区。
		if (QApplication::clipboard()->supportsSelection()) {
			QCOMPARE(QApplication::clipboard()->text(QClipboard::Selection),
				QStringLiteral("SELECTME"));
		}
		QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
		QStringList numbered;
		const QStringList debugRows = panel.plainText().split(QLatin1Char('\n'));
		for (int i = 0; i < debugRows.size(); ++i)
			numbered << QStringLiteral("%1:[%2]").arg(i).arg(debugRows.at(i));
		QVERIFY2(QApplication::clipboard()->text() == QStringLiteral("SELECTME"),
			qPrintable(QStringLiteral("row=%1 cellW=%2 cellH=%3 rows=%4")
				.arg(outputRow).arg(cellW).arg(cellH)
				.arg(numbered.join(QStringLiteral(" | ")))));
		panel.stopShell();
	}

	void ghosttyRectangleSelectionCopiesBlock() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(720, 420);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='R> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("R>")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("printf 'AAAA\\nBBBB\\nCCCC\\n'\n"));
		// 命令行回显里就含 CCCC（printf 参数），只等 contains 会在输出落地前提前返回；
		// 必须等"纯输出行"真正出现（与 ghosttyMouseSelectionCopiesText 同一口径）。
		const auto hasOutputRow = [&panel](const QString &value) {
			const QStringList rows = panel.plainText().split(QLatin1Char('\n'));
			for (const QString &row : rows) {
				if (row.trimmed() == value)
					return true;
			}
			return false;
		};
		QTRY_VERIFY2(hasOutputRow(QStringLiteral("CCCC")), qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		view->setFocus();
		QStringList rows = panel.plainText().split(QLatin1Char('\n'));
		int rowA = -1;
		int rowB = -1;
		for (int i = 0; i < rows.size(); ++i) {
			if (rows.at(i).trimmed() == QStringLiteral("AAAA"))
				rowA = i;
			else if (rows.at(i).trimmed() == QStringLiteral("BBBB"))
				rowB = i;
		}
		QVERIFY(rowA >= 0 && rowB > rowA);
		const QFontMetrics metrics(view->font());
		const int cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
		const int cellH = qMax(1, metrics.height());
		QApplication::clipboard()->setText(QString());
		QTest::mousePress(view, Qt::LeftButton, Qt::ControlModifier | Qt::ShiftModifier,
			QPoint(cellW / 2, rowA * cellH + cellH / 2));
		QMouseEvent move(QEvent::MouseMove,
			QPointF(cellW + cellW / 2, rowB * cellH + cellH / 2),
			QPointF(view->mapToGlobal(QPoint(cellW + cellW / 2,
				rowB * cellH + cellH / 2))),
			Qt::NoButton, Qt::LeftButton, Qt::ControlModifier | Qt::ShiftModifier);
		QApplication::sendEvent(view, &move);
		QTest::mouseRelease(view, Qt::LeftButton,
			Qt::ControlModifier | Qt::ShiftModifier,
			QPoint(cellW + cellW / 2, rowB * cellH + cellH / 2));
		QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
		QCOMPARE(QApplication::clipboard()->text(), QStringLiteral("AA\nBB"));
		panel.stopShell();
	}

	void ghosttyDragBeyondEdgeAutoscrolls() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(720, 420);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='A> '\n"));
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("A>")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("seq 1 60\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("60")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		auto *bar = view->findChild<QScrollBar *>(
			QStringLiteral("ghosttyTerminalScrollBar"));
		QVERIFY(bar);
		QTRY_VERIFY(bar->maximum() > 0);
		view->setFocus();
		const QPoint start(1, view->height() - 2);
		const QPoint outside(1, -20);
		QApplication::clipboard()->setText(QString());
		QTest::mousePress(view, Qt::LeftButton, Qt::NoModifier, start);
		QMouseEvent move(QEvent::MouseMove, QPointF(outside),
			QPointF(view->mapToGlobal(outside)), Qt::NoButton, Qt::LeftButton,
			Qt::NoModifier);
		QApplication::sendEvent(view, &move);
		// 拖到视口上方应自动滚回顶部（进入 scrollback）。
		QTRY_VERIFY_WITH_TIMEOUT(bar->value() == 0, 6000);
		QTest::mouseRelease(view, Qt::LeftButton, Qt::NoModifier, outside);
		QTest::keyClick(view, Qt::Key_C, Qt::ControlModifier | Qt::ShiftModifier);
		const QString copied = QApplication::clipboard()->text();
		QVERIFY2(copied.contains(QStringLiteral("1\n2")), qPrintable(copied));
		panel.stopShell();
	}

	void dockSettingsGearLeadsHeader() {
		TerminalPanel panel;
		panel.resize(720, 360);
		panel.show();
		auto *gear = panel.findChild<QToolButton *>(
			QStringLiteral("terminalSettingsButton"));
		auto *tabs = panel.findChild<QWidget *>(QStringLiteral("dockPageTabs"));
		QVERIFY(gear);
		QVERIFY(tabs);
		QTest::qWait(0);
		QVERIFY2(gear->x() < tabs->x(), "⚙ 应在三页切换按钮之前");
		QWidget *anchor = nullptr;
		connect(&panel, &TerminalPanel::dockSettingsRequested, &panel,
			[&anchor](QWidget *button) { anchor = button; });
		gear->click();
		QCOMPARE(anchor, static_cast<QWidget *>(gear));
	}

	void viewForwardsEditingKeys() {
		TerminalView view;
		QByteArray sent;
		view.setSendHandler([&sent](const QByteArray &bytes) { sent += bytes; });
		view.resize(320, 160);
		view.show();
		view.setFocus();
		QTest::keyClick(&view, Qt::Key_Tab);
		QCOMPARE(sent, QByteArrayLiteral("\t"));
		sent.clear();
		QTest::keyClick(&view, Qt::Key_Backtab);
		QCOMPARE(sent, QByteArrayLiteral("\x1b[Z"));
		sent.clear();
		QTest::keyClick(&view, Qt::Key_Backspace);
		QCOMPARE(sent, QByteArrayLiteral("\x7f"));
	}

	void backspaceErasesShellInputImmediately() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='P> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("P> ")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<QPlainTextEdit *>(QStringLiteral("terminalText"));
		QVERIFY(view);
		view->setFocus();
		panel.sendBytes(QByteArrayLiteral("echo abc"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("echo abc")),
			qPrintable(panel.plainText()));
		for (int i = 0; i < 3; ++i)
			QTest::keyClick(view, Qt::Key_Backspace);
		// 两种 terminfo 分别用 \b + EL 或 \b + 空格 + \b；后者会保留行尾空白格。
		QTRY_VERIFY2(panel.plainText().trimmed().endsWith(QStringLiteral("P> echo")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void tabCompletesFileNameInShell() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QFile target(dir.filePath(QStringLiteral("term_tab_target.txt")));
		QVERIFY(target.open(QIODevice::WriteOnly));
		target.close();
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='P> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("P> ")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<QPlainTextEdit *>(QStringLiteral("terminalText"));
		QVERIFY(view);
		view->setFocus();
		panel.sendBytes(QByteArrayLiteral("ls term_tab"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("ls term_tab")),
			qPrintable(panel.plainText()));
		QTest::keyClick(view, Qt::Key_Tab);
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("ls term_tab_target.txt")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void clearSequenceWipesTerminalScreen() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='P> '\n"));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("P> ")),
			qPrintable(panel.plainText()));
		panel.sendBytes(QByteArrayLiteral("echo TERM_MARK_BEFORE\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("TERM_MARK_BEFORE")),
			qPrintable(panel.plainText()));
		// clear(1) 的真实输出是 \x1b[H\x1b[2J\x1b[3J；用 printf 产生同样字节，
		// 不依赖目标机装没装 ncurses 的 clear。
		panel.sendBytes(QByteArrayLiteral("printf '\\033[H\\033[2J\\033[3J'\n"));
		QTRY_VERIFY2(!panel.plainText().contains(QStringLiteral("TERM_MARK_BEFORE")),
			qPrintable(panel.plainText()));
		QTRY_VERIFY2(panel.plainText().endsWith(QStringLiteral("P> ")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

#ifdef SVEDIT_HAVE_GHOSTTY_VT
	void backendSwitchNeedsRestart() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.setBackend(QStringLiteral("ghostty"));
		auto *status = panel.findChild<QLabel *>(QStringLiteral("terminalStatus"));
		QVERIFY(status);
		QCOMPARE(status->text(), QStringLiteral("运行中 · 重启后切换后端"));
		// 切换后端但未重启时再点“终端”，不得另起第二个 shell（也不得提前建完整终端会话）。
		panel.startShell(dir.path());
		QCOMPARE(panel.sessionCount(), 0);
		QVERIFY(panel.running());
		panel.stopShell();
		QVERIFY(!panel.running());
	}

	void ghosttyCapsulesCloseByContextMenuAndMiddleClick() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		for (int i = 0; i < 5; ++i)
			QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("s%1").arg(i))));
		TerminalPanel panel;
		panel.resize(1100, 320);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.startShell(dir.filePath(QStringLiteral("s0")));
		for (int i = 1; i < 5; ++i)
			panel.newSession(dir.filePath(QStringLiteral("s%1").arg(i)));
		QTRY_COMPARE(panel.sessionCount(), 5);
		panel.setTabsMode(QStringLiteral("capsules"));

		auto triggerAction = [](QMenu *menu, const QString &text) {
			for (QAction *action : menu->actions()) {
				if (action->text() == text) {
					action->trigger();
					return;
				}
			}
		};
		QMenu *menu = panel.createSessionContextMenu(1);
		QVERIFY(menu);
		triggerAction(menu, QStringLiteral("关闭右侧"));
		menu->deleteLater();
		QCOMPARE(panel.sessionCount(), 2);
		QCOMPARE(panel.activeSession(), 1);

		menu = panel.createSessionContextMenu(0);
		QVERIFY(menu);
		triggerAction(menu, QStringLiteral("关闭其它"));
		menu->deleteLater();
		QCOMPARE(panel.sessionCount(), 1);

		// 中键点击胶囊直接关闭。
		panel.newSession(dir.filePath(QStringLiteral("s3")));
		QTRY_COMPARE(panel.sessionCount(), 2);
		const QList<QToolButton *> buttons = panel.findChildren<QToolButton *>(
			QStringLiteral("terminalSessionButton"));
		QVERIFY(buttons.size() >= 2);
		QTest::mouseClick(buttons.first(), Qt::MiddleButton);
		QTRY_COMPARE(panel.sessionCount(), 1);
		panel.stopShell();
	}

	void ghosttyMultipleSessionsAndTabsModes() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("a"))));
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("b"))));
		TerminalPanel panel;
		panel.resize(1100, 320);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		QCOMPARE(panel.sessionCount(), 0);
		QCOMPARE(panel.tabsMode(), QStringLiteral("dropdown"));

		panel.startShell(dir.filePath(QStringLiteral("a")));
		QTRY_COMPARE(panel.sessionCount(), 1);
		QCOMPARE(panel.activeSession(), 0);
		QPointer<QToolButton> chip = panel.findChild<QToolButton *>(
			QStringLiteral("terminalSessionChip"));
		QVERIFY(chip);
		QTRY_VERIFY(chip->isVisible());
		QTRY_VERIFY2(chip->text().contains(QStringLiteral("1/1")), qPrintable(chip->text()));

		QCOMPARE(panel.newSession(dir.filePath(QStringLiteral("b"))), 1);
		QTRY_COMPARE(panel.sessionCount(), 2);
		QCOMPARE(panel.activeSession(), 1);
		QCOMPARE(panel.findChildren<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal")).size(), 2);
		QTRY_VERIFY2(chip->text().contains(QStringLiteral("2/2")), qPrintable(chip->text()));

		// 胶囊模式：每个会话一个按钮 + 新建按钮，下拉按钮消失。
		panel.setTabsMode(QStringLiteral("capsules"));
		QTRY_VERIFY(panel.findChildren<QToolButton *>(
			QStringLiteral("terminalSessionButton")).size() >= 2);
		QVERIFY(panel.findChild<QToolButton *>(QStringLiteral("terminalSessionNew")));
		QVERIFY(!chip || !chip->isVisible());

		panel.activateSession(0);
		QCOMPARE(panel.activeSession(), 0);
		panel.closeSession(0);
		QCOMPARE(panel.sessionCount(), 1);
		QCOMPARE(panel.activeSession(), 0);
		QVERIFY(panel.running());
		panel.closeSession(0);
		QCOMPARE(panel.sessionCount(), 0);
		QVERIFY(!panel.running());
		QVERIFY(panel.findChild<QLabel *>(QStringLiteral("terminalEmptyHint")));

		// 关光后回下拉模式，仍可重新起会话。
		panel.setTabsMode(QStringLiteral("dropdown"));
		panel.startShell(dir.path());
		QTRY_COMPARE(panel.sessionCount(), 1);
		QVERIFY(panel.running());
		panel.stopShell();
		QVERIFY(!panel.running());
	}

	void ghosttyOscTitleAndPwdParsing() {
		// 标题清洗：控制字符换空格后折叠，免得 vim 的标题把胶囊撑开或换行。
		QCOMPARE(GhosttyTerminalView::sanitizedTitle(
			QStringLiteral("top.sv\x07 - VIM\n")), QStringLiteral("top.sv - VIM"));
		QVERIFY(GhosttyTerminalView::sanitizedTitle(QString(300, QLatin1Char('x')))
			.size() == 200);

		// 本地 bash 的默认标题 `user@host: 路径`：本机去掉冗余的 user@host，远端保留 host。
		QCOMPARE(GhosttyTerminalView::normalizedTitle(
			QStringLiteral("demo@%1: ~/rtl/top").arg(QSysInfo::machineHostName())),
			QStringLiteral("~/rtl/top"));
		QCOMPARE(GhosttyTerminalView::normalizedTitle(
			QStringLiteral("demo@build01.invalid: ~/sim")),
			QStringLiteral("build01.invalid: ~/sim"));
		// 程序自己的标题（vim/make/tmux）不含 user@host，原样保留。
		QCOMPARE(GhosttyTerminalView::normalizedTitle(
			QStringLiteral("top.sv (~/rtl) - VIM")),
			QStringLiteral("top.sv (~/rtl) - VIM"));

		const QString host = QSysInfo::machineHostName();
		QCOMPARE(GhosttyTerminalView::localDirectoryFromPwd(
			QStringLiteral("file://%1/tmp/a%20b").arg(host)), QStringLiteral("/tmp/a b"));
		// 空 host（file:///path）与 localhost 都当本地。
		QCOMPARE(GhosttyTerminalView::localDirectoryFromPwd(
			QStringLiteral("file:///tmp/plain")), QStringLiteral("/tmp/plain"));
		// 远端 shell 报的目录不能拿来做本地路径。
		QVERIFY(GhosttyTerminalView::localDirectoryFromPwd(
			QStringLiteral("file://build01.invalid/workspace/sim")).isEmpty());
		// OSC 9 / OSC 1337 的裸路径形态。
		QCOMPARE(GhosttyTerminalView::localDirectoryFromPwd(QStringLiteral("CurrentDir=/tmp/x")),
			QStringLiteral("/tmp/x"));
		QVERIFY(GhosttyTerminalView::localDirectoryFromPwd(QStringLiteral("~/rel")).isEmpty());
		QVERIFY(GhosttyTerminalView::localDirectoryFromPwd(QString()).isEmpty());
	}

	void ghosttySessionTitleModes() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("rtl"))));
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("rtl2"))));
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("osc7dir"))));
		TerminalPanel panel;
		panel.resize(1100, 320);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		panel.setTabsMode(QStringLiteral("capsules"));
		panel.startShell(dir.filePath(QStringLiteral("rtl")));
		QTRY_COMPARE(panel.sessionCount(), 1);
		QCOMPARE(panel.sessionTitleMode(0), 2);

		const auto capsuleText = [&panel] {
			const QList<QToolButton *> buttons = panel.findChildren<QToolButton *>(
				QStringLiteral("terminalSessionButton"));
			for (QToolButton *button : buttons) {
				if (button->isVisible() && button->isChecked())
					return button->text();
			}
			for (QToolButton *button : buttons) {
				if (button->isVisible())
					return button->text();
			}
			return QString();
		};

		// 会话 0：OSC 7 目录优先于目录 · shell。
		panel.sendBytes(QByteArrayLiteral("printf '\\033]7;file://")
			+ QDir::toNativeSeparators(dir.filePath(QStringLiteral("osc7dir")))
				.toUtf8()
			+ QByteArrayLiteral("\\033\\\\'\n"));
		QTRY_VERIFY2(capsuleText().contains(QStringLiteral("osc7dir")),
			qPrintable(capsuleText()));
		panel.setSessionTitleMode(0, 1);
		QTRY_VERIFY2(capsuleText().contains(QStringLiteral("rtl")),
			qPrintable(capsuleText()));
		QVERIFY(!capsuleText().contains(QStringLiteral("osc7dir")));

		// 会话 1：没有 OSC 7，程序用 OSC 2 设标题；sleep 按住标题避免提示符覆盖。
		QCOMPARE(panel.newSession(dir.filePath(QStringLiteral("rtl2"))), 1);
		QTRY_COMPARE(panel.sessionCount(), 2);
		panel.sendBytes(QByteArrayLiteral(
			"printf '\\033]2;top.sv - VIM\\033\\\\'; exec sleep 30\n"));
		QTRY_VERIFY2(capsuleText().contains(QStringLiteral("top.sv")),
			qPrintable(capsuleText()));
		panel.setSessionTitleMode(1, 1);
		QTRY_VERIFY2(capsuleText().contains(QStringLiteral("rtl2")),
			qPrintable(capsuleText()));
		panel.setSessionTitleMode(1, 2);

		// 自定义标题优先级最高：任何模式下都显示。
		panel.setSessionCustomTitle(1, QStringLiteral("我的仿真"));
		QTRY_COMPARE(capsuleText(), QStringLiteral("我的仿真"));
		panel.setSessionTitleMode(1, 1);
		QTRY_COMPARE(capsuleText(), QStringLiteral("我的仿真"));

		// 右键“终端设置…”菜单：模式单选、自定义置顶与清除。
		auto menuByName = [&panel](const QString &prefix) -> QAction * {
			QMenu *menu = panel.createTerminalSettingsMenu(1);
			if (!menu)
				return nullptr;
			QAction *found = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text().startsWith(prefix))
					found = action;
			}
			menu->deleteLater();
			return found;
		};
		if (QMenu *menu = panel.createTerminalSettingsMenu(1)) {
			QAction *custom = nullptr;
			QAction *clear = nullptr;
			for (QAction *action : menu->actions()) {
				if (action->text().startsWith(QStringLiteral("自定义标题")))
					custom = action;
				else if (action->text() == QStringLiteral("清除自定义标题"))
					clear = action;
			}
			QVERIFY(custom);
			QVERIFY(clear);
			QVERIFY(custom->isChecked());
			QVERIFY(clear->isEnabled());
			clear->trigger();
			QVERIFY(panel.sessionCustomTitle(1).isEmpty());
			menu->deleteLater();
		}
		if (QAction *smart = menuByName(QStringLiteral("智能标题"))) {
			smart->trigger();
		}
		QTRY_VERIFY2(capsuleText().contains(QStringLiteral("top.sv")),
			qPrintable(capsuleText()));
		if (QAction *defaultTitle = menuByName(QStringLiteral("目录 · shell"))) {
			defaultTitle->trigger();
		}
		QTRY_VERIFY2(capsuleText().contains(QStringLiteral("rtl2")),
			qPrintable(capsuleText()));
		panel.stopShell();
	}

	void ghosttyBackendRunsInteractiveShell() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QFile target(dir.filePath(QStringLiteral("term_tab_target.txt")));
		QVERIFY(target.open(QIODevice::WriteOnly));
		target.close();
		TerminalPanel panel;
		panel.resize(720, 420);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		QCOMPARE(panel.backend(), QStringLiteral("ghostty"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='G> '\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("G> ")),
			qPrintable(panel.plainText()));
		auto *view = panel.findChild<GhosttyTerminalView *>(
			QStringLiteral("ghosttyTerminal"));
		QVERIFY(view);
		view->setFocus();
		QTest::keyClicks(view, QStringLiteral("echo GHOSTTY_OK"));
		QTest::keyClick(view, Qt::Key_Return);
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("GHOSTTY_OK")),
			qPrintable(panel.plainText()));
		QTest::keyClicks(view, QStringLiteral("ls term_tab"));
		QTest::keyClick(view, Qt::Key_Tab);
		QTRY_VERIFY2(panel.plainText().contains(
			QStringLiteral("ls term_tab_target.txt")), qPrintable(panel.plainText()));
		QTest::keyClick(view, Qt::Key_Return);
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("term_tab_target.txt")),
			qPrintable(panel.plainText()));
		// 回看：产生 scrollback 后滚动条出现，拉到顶部/底部均可往返（视口内容由
		// tst_ghostty_terminal::engineScrollsBackScrollback 用帧快照验证）。
		panel.sendBytes(QByteArrayLiteral("seq 1 60\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("60")),
			qPrintable(panel.plainText()));
		auto *scrollBar = view->findChild<QScrollBar *>(
			QStringLiteral("ghosttyTerminalScrollBar"));
		QVERIFY(scrollBar);
		QTRY_VERIFY(scrollBar->maximum() > 0);
		scrollBar->setValue(0);
		scrollBar->setValue(scrollBar->maximum());
		panel.sendBytes(QByteArrayLiteral("clear\n"));
		QTRY_VERIFY2(!panel.plainText().contains(QStringLiteral("GHOSTTY_OK")),
			qPrintable(panel.plainText()));
		panel.stopShell();
		QVERIFY(!panel.running());
	}
#endif

	void shellShowsPromptWithoutInput() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		// 活动行渲染：提示符不需要等下一次输入就会出现。
		panel.sendBytes(QByteArrayLiteral("PS1='SVPROMPT> '\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("SVPROMPT> ")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void repeatedEnterKeepsPromptsOnSeparateLines() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		panel.sendBytes(QByteArrayLiteral("PS1='P> '\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("P> ")),
			qPrintable(panel.plainText()));
		for (int i = 0; i < 5; ++i)
			panel.sendBytes(QByteArrayLiteral("\r"));
		QTRY_VERIFY2(panel.plainText().count(QStringLiteral("P> ")) >= 6,
			qPrintable(panel.plainText()));
		// 每个提示符独占一行：不允许出现同行粘连。
		QVERIFY2(!panel.plainText().contains(QStringLiteral("P>  P> ")),
			qPrintable(panel.plainText()));
		QVERIFY2(!panel.plainText().contains(QStringLiteral("P> P> ")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void shellRunsCommandsInDirectory() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		QSignalSpy runningSpy(&panel, &TerminalPanel::runningChanged);
		panel.startShell(dir.path());
		QVERIFY2(panel.running(), "shell did not start");
		QCOMPARE(runningSpy.count(), 1);

		panel.sendBytes(QByteArrayLiteral("echo SVEDIT_TERM_OK\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("SVEDIT_TERM_OK")),
			qPrintable(panel.plainText()));

		panel.sendBytes(QByteArrayLiteral("pwd\n"));
		const QString expected = QDir(dir.path()).canonicalPath();
		QTRY_VERIFY2(panel.plainText().contains(expected),
			qPrintable(panel.plainText()));

		panel.stopShell();
		QVERIFY(!panel.running());
		QTRY_COMPARE(runningSpy.count(), 2);
	}

	void secondStartOnlyCdsExistingShell() {
		REQUIRE_PTY();
		QTemporaryDir first;
		QTemporaryDir second;
		QVERIFY(first.isValid());
		QVERIFY(second.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.startShell(first.path());
		QVERIFY(panel.running());
		panel.startShell(second.path());
		QVERIFY(panel.running());
		// cd 的回显可能包含 /var 软链接，提示符也可能只显示末级目录。
		panel.sendBytes(QByteArrayLiteral("pwd -P\n"));
		const QString expected = QDir(second.path()).canonicalPath();
		QTRY_VERIFY2(panel.plainText().contains(expected), qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void shellOverrideIsUsed() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(640, 360);
		panel.show();
		panel.setBackend(QStringLiteral("line"));
		panel.setShellOverride(QStringLiteral("/bin/sh"));
		QCOMPARE(panel.shellOverride(), QStringLiteral("/bin/sh"));
		panel.startShell(dir.path());
		QVERIFY(panel.running());
		// dash/sh 与 bash 的提示符形态不同，只断言进程按配置启动且能执行命令。
		panel.sendBytes(QByteArrayLiteral("echo SH_OVERRIDE_OK\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("SH_OVERRIDE_OK")),
			qPrintable(panel.plainText()));
		panel.stopShell();
	}

	void ghosttyShellReceivesInjectedEnvironment() {
		REQUIRE_PTY();
		// fork 前预编码 envp 后，注入的环境变量与 TERM 仍要原样进到 shell。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		TerminalPanel panel;
		panel.resize(900, 300);
		panel.show();
		panel.setBackend(QStringLiteral("ghostty"));
		QMap<QString, QString> env;
		env.insert(QStringLiteral("SVEDIT_TERM_PROBE"), QStringLiteral("env-ok"));
		panel.startShell(dir.path(), env);
		QTRY_COMPARE(panel.sessionCount(), 1);
		panel.sendBytes(QByteArrayLiteral(
			"printf 'probe:%s term:%s\\n' \"$SVEDIT_TERM_PROBE\" \"$TERM\"\n"));
		QTRY_VERIFY2(panel.plainText().contains(QStringLiteral("probe:env-ok")),
			qPrintable(panel.plainText().right(300)));
		QTRY_VERIFY(panel.plainText().contains(QStringLiteral("term:xterm-256color")));
		panel.stopShell();
	}
};

QTEST_MAIN(TestTerminal)
#include "tst_terminal.moc"
