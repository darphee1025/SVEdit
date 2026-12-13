#include "terminal/TerminalPanel.h"

#include "terminal/TerminalTheme.h"
#include "terminal/GhosttyTerminalView.h"
#include "terminal/TerminalSpawn.h"

#include "app/DockPageTabs.h"
#include "app/PanelMenuButton.h"
#include "resources/BundledFont.h"

#include <QApplication>
#include <QClipboard>
#include <QCursor>
#include <QContextMenuEvent>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QFont>
#include <QFocusEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMimeData>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProcessEnvironment>
#include <QScrollBar>
#include <QSocketNotifier>
#include <QStackedWidget>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextEdit>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#ifdef Q_OS_MACOS
#include <util.h>
#include <libproc.h>
#else
#include <pty.h>
#endif
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace svedit {

namespace {

constexpr int kMaxBlocks = 4000;
constexpr int kTrueColorFlag = 0x1000000;

QByteArray shellFallback()
{
	const QByteArray env = qgetenv("SHELL");
	if (!env.isEmpty() && QFileInfo::exists(QString::fromLocal8Bit(env)))
		return env;
	return QByteArrayLiteral("/bin/bash");
}

/// 标签标题截断：路径（含 /）保结尾，其余保两端——开头只留 /mnt 没有意义。
QString elideSessionTitle(const QFontMetrics &metrics, const QString &text, int width)
{
	const Qt::TextElideMode mode = text.contains(QLatin1Char('/'))
		? Qt::ElideLeft : Qt::ElideMiddle;
	return metrics.elidedText(text, mode, width);
}

/// 会话胶囊：左键切换；中键直接关闭；右键弹“关闭 / 关闭其它 / 关闭右侧”。
class SessionButton : public CompactToolButton {
public:
	explicit SessionButton(QWidget *parent = nullptr) : CompactToolButton(parent) {}

	std::function<void()> closeRequested;
	std::function<void(const QPoint &)> contextRequested;

protected:
	void mousePressEvent(QMouseEvent *event) override
	{
		if (event->button() == Qt::MiddleButton && closeRequested) {
			closeRequested();
			event->accept();
			return;
		}
		CompactToolButton::mousePressEvent(event);
	}

	void contextMenuEvent(QContextMenuEvent *event) override
	{
		if (contextRequested) {
			contextRequested(event->globalPos());
			event->accept();
			return;
		}
		CompactToolButton::contextMenuEvent(event);
	}
};

} // namespace

void TerminalScreen::feed(const QByteArray &bytes)
{
	for (const char raw : bytes) {
		const unsigned char ch = static_cast<unsigned char>(raw);
		switch (m_state) {
		case State::Escape:
			// CSI 以 0x40..0x7e 结束；OSC（ESC ]）到 BEL 或 ESC \ 结束。
			if (ch == '[') {
				m_state = State::Csi;
				m_csi.clear();
				m_csiPrivate = false;
			} else if (ch == ']') {
				m_state = State::Osc;
			} else if (ch == '\\') {
				m_state = State::Plain;
			} else if (ch < 0x20) {
				m_state = State::Plain; // 序列被控制字符打断
			} else if (ch >= 0x40 && ch <= 0x7e) {
				m_state = State::Plain;
			}
			continue;
		case State::Csi:
			if (ch >= 0x40 && ch <= 0x7e) {
				m_state = State::Plain;
				if (!m_csiPrivate)
					handleCsi(static_cast<char>(ch));
				m_csi.clear();
			} else if (m_csi.size() < 64) {
				if (ch == '?' || ch == '>')
					m_csiPrivate = true;
				m_csi.append(raw);
			}
			continue;
		case State::Osc:
			if (ch == 0x07 || ch == 0x1b)
				m_state = ch == 0x1b ? State::Escape : State::Plain;
			continue;
		case State::Plain:
			break;
		}
		if (ch == 0x1b) {
			m_state = State::Escape;
			continue;
		}
		if (ch == '\r') {
			m_col = 0;
			continue;
		}
		if (ch == '\b') {
			if (m_col > 0)
				--m_col;
			continue;
		}
		if (ch == '\n') {
			finishLine();
			continue;
		}
		if (ch == '\t') {
			insertText(QStringLiteral("\t"));
			continue;
		}
		if (ch < 0x20)
			continue; // 其它控制字符（BEL 等）忽略
		// UTF-8 组包：按首字节算出还需几个续字节，凑齐后整体插入。
		if (m_utf8Remaining > 0) {
			m_utf8.append(raw);
			if ((ch & 0xc0) == 0x80)
				--m_utf8Remaining;
			else
				m_utf8Remaining = 0; // 非法序列，直接丢弃重来
			if (m_utf8Remaining > 0)
				continue;
			insertText(QString::fromUtf8(m_utf8));
			m_utf8.clear();
			continue;
		}
		if (ch < 0x80) {
			insertText(QString(QChar(ch)));
			continue;
		}
		m_utf8.clear();
		m_utf8.append(raw);
		if ((ch & 0xe0) == 0xc0)
			m_utf8Remaining = 1;
		else if ((ch & 0xf0) == 0xe0)
			m_utf8Remaining = 2;
		else if ((ch & 0xf8) == 0xf0)
			m_utf8Remaining = 3;
		else
			m_utf8Remaining = 0;
		if (m_utf8Remaining == 0) {
			insertText(QString::fromUtf8(m_utf8));
			m_utf8.clear();
		}
	}
}

QVector<TerminalScreen::Run> TerminalScreen::takeCompleted()
{
	QVector<Run> runs = m_completed;
	m_completed.clear();
	return runs;
}

bool TerminalScreen::takeClearRequest()
{
	const bool requested = m_clearRequested;
	m_clearRequested = false;
	return requested;
}

QVector<TerminalScreen::Run> TerminalScreen::currentLine() const
{
	return runsOf(m_line, m_colors);
}

QVector<TerminalScreen::Run> TerminalScreen::runsOf(const QString &text,
	const QVector<int> &colors)
{
	QVector<Run> runs;
	for (int i = 0; i < text.size(); ++i) {
		const int color = i < colors.size() ? colors.at(i) : -1;
		if (!runs.isEmpty() && runs.last().color == color) {
			runs.last().text.append(text.at(i));
		} else {
			Run run;
			run.text = QString(text.at(i));
			run.color = color;
			runs.append(run);
		}
	}
	return runs;
}

void TerminalScreen::insertText(const QString &text)
{
	if (text.isEmpty())
		return;
	while (m_col > m_line.size()) {
		m_line.append(QLatin1Char(' '));
		m_colors.append(m_color);
	}
	for (const QChar ch : text) {
		if (m_col < m_line.size()) {
			m_line[m_col] = ch;
			m_colors[m_col] = m_color;
		} else {
			m_line.append(ch);
			m_colors.append(m_color);
		}
		++m_col;
	}
}

void TerminalScreen::finishLine()
{
	QVector<Run> runs = runsOf(m_line, m_colors);
	Run newline;
	newline.text = QStringLiteral("\n");
	runs.append(newline);
	m_completed += runs;
	m_line.clear();
	m_colors.clear();
	m_col = 0;
}

void TerminalScreen::handleCsi(char final)
{
	// 参数按空 = 默认值处理（"\x1b[K" 等价 "\x1b[0K"）。
	const QList<QByteArray> raw = m_csi.split(';');
	const auto param = [&raw](int index, int fallback) {
		if (index >= raw.size() || raw.at(index).isEmpty())
			return fallback;
		bool ok = false;
		const int value = raw.at(index).toInt(&ok);
		return ok ? value : fallback;
	};
	const int lineLength = static_cast<int>(m_line.size());
	switch (final) {
	case 'm':
		handleSgr();
		break;
	case 'K': { // EL：0 光标到行尾（退格/重绘），1 行首到光标，2 整行
		const int mode = param(0, 0);
		m_col = std::clamp(m_col, 0, lineLength);
		if (mode == 0) {
			m_line.truncate(m_col);
			m_colors.resize(m_col);
		} else if (mode == 1) {
			for (int i = 0; i < m_col; ++i) {
				m_line[i] = QLatin1Char(' ');
				m_colors[i] = m_color;
			}
		} else if (mode == 2) {
			m_line.clear();
			m_colors.clear();
		}
		break;
	}
	case 'J': { // ED：2 整屏（clear/Ctrl-L），3 滚动缓冲；0/1 与 EL 同义
		const int mode = param(0, 0);
		m_col = std::clamp(m_col, 0, lineLength);
		if (mode == 0) {
			m_line.truncate(m_col);
			m_colors.resize(m_col);
		} else if (mode == 1) {
			for (int i = 0; i < m_col; ++i) {
				m_line[i] = QLatin1Char(' ');
				m_colors[i] = m_color;
			}
		} else if (mode == 2 || mode == 3) {
			m_completed.clear();
			if (mode == 2) {
				m_line.clear();
				m_colors.clear();
			}
			m_clearRequested = true;
		}
		break;
	}
	case 'H':
	case 'f': { // CUP：行模型只有一行，取列（缺省 1）
		const int col = raw.size() >= 2 ? param(1, 1) : 1;
		m_col = std::clamp(col - 1, 0, lineLength);
		break;
	}
	case 'C': // CUF：光标右移
		m_col = std::min(lineLength, m_col + std::max(1, param(0, 1)));
		break;
	case 'D': // CUB：光标左移
		m_col = std::max(0, m_col - std::max(1, param(0, 1)));
		break;
	case 'G': // CHA：光标到第 n 列（1-based）
		m_col = std::clamp(param(0, 1) - 1, 0, lineLength);
		break;
	case 'P': { // DCH：删除光标处 n 个字符，后续左移
		if (m_col < lineLength) {
			const int count = std::max(1, param(0, 1));
			m_line.remove(m_col, count);
			m_colors.remove(m_col, count);
		}
		break;
	}
	case 'X': { // ECH：用空格覆盖 n 个字符，光标不动
		const int end = std::min(lineLength, m_col + std::max(1, param(0, 1)));
		for (int i = m_col; i < end; ++i) {
			m_line[i] = QLatin1Char(' ');
			m_colors[i] = m_color;
		}
		break;
	}
	default:
		break;
	}
}

void TerminalScreen::handleSgr()
{
	const QStringList params = QString::fromLatin1(m_csi)
		.split(QLatin1Char(';'));
	for (int i = 0; i < params.size(); ++i) {
		bool ok = false;
		const int value = params.at(i).isEmpty() ? 0 : params.at(i).toInt(&ok);
		if (!ok && !params.at(i).isEmpty())
			continue;
		if (value == 0) {
			m_color = -1;
			m_bold = false;
		} else if (value == 1) {
			m_bold = true;
		} else if (value == 22) {
			m_bold = false;
		} else if (value >= 30 && value <= 37) {
			m_color = value - 30 + (m_bold ? 8 : 0);
		} else if (value == 39) {
			m_color = -1;
		} else if (value >= 90 && value <= 97) {
			m_color = value - 90 + 8;
		} else if (value == 38) {
			// 38;5;n（256 色取近似索引）或 38;2;r;g;b（truecolor）。
			if (i + 2 < params.size() && params.at(i + 1) == QLatin1String("5")) {
				const int index = params.at(i + 2).toInt(&ok);
				if (ok)
					m_color = index < 16 ? index
						: (index >= 232 ? (index - 232) / 3
										: 8 + (index - 16) % 8);
				i += 2;
			} else if (i + 4 < params.size()
				&& params.at(i + 1) == QLatin1String("2")) {
				const int r = params.at(i + 2).toInt(&ok);
				if (!ok)
					continue;
				const int g = params.at(i + 3).toInt(&ok);
				if (!ok)
					continue;
				const int b = params.at(i + 4).toInt(&ok);
				if (!ok)
					continue;
				m_color = kTrueColorFlag | (std::clamp(r, 0, 255) << 16)
					| (std::clamp(g, 0, 255) << 8) | std::clamp(b, 0, 255);
				i += 4;
			}
		}
	}
}

TerminalView::TerminalView(QWidget *parent)
	: QPlainTextEdit(parent) {
	setReadOnly(true);
	setUndoRedoEnabled(false);
	setMaximumBlockCount(kMaxBlocks);
	setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	setFocusPolicy(Qt::StrongFocus);
	setTerminalFontSize(0);
	// 只读编辑框默认不接收输入法提交；这里要转发到 pty，显式打开。
	setAttribute(Qt::WA_InputMethodEnabled, true);
	m_cursorTimer = new QTimer(this);
	m_cursorTimer->setInterval(530);
	connect(m_cursorTimer, &QTimer::timeout, this, &TerminalView::blinkCursor);

	// 文字区事件走 viewport；hover 识别路径需要无按键的移动事件。
	viewport()->setMouseTracking(true);
	m_pathHoverTimer = new QTimer(this);
	m_pathHoverTimer->setSingleShot(true);
	m_pathHoverTimer->setInterval(130);
	connect(m_pathHoverTimer, &QTimer::timeout, this,
		&TerminalView::updatePathHover);
}

void TerminalView::setTerminalFontSize(int pointSize)
{
	m_fontPointSize = pointSize > 0 ? pointSize : 0;
	applyTerminalFont();
}

void TerminalView::setTerminalFontFamily(const QString &family)
{
	m_fontFamily = family.trimmed();
	applyTerminalFont();
}

void TerminalView::applyTerminalFont()
{
	QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	QString family = m_fontFamily;
	if (family == QLatin1String("svedit-bundled-mono")) {
		const QString bundled = BundledFont::install().chosenFamily;
		if (!bundled.isEmpty())
			family = bundled;
	}
	if (!family.isEmpty())
		font.setFamily(family);
	const int base = font.pointSize() > 0 ? font.pointSize() : 10;
	font.setPointSize(m_fontPointSize > 0 ? m_fontPointSize : std::max(8, base - 1));
	setFont(font);
	// 已写入的旧输出没有显式字体格式，必须同步文档默认字体才能一起换字形。
	if (document())
		document()->setDefaultFont(font);
	if (viewport())
		viewport()->update();
}

void TerminalView::blinkCursor()
{
	m_cursorOn = !m_cursorOn;
	if (viewport())
		viewport()->update();
}

void TerminalView::paintEvent(QPaintEvent *event)
{
	QPlainTextEdit::paintEvent(event);
	if (!hasFocus() || !m_cursorOn)
		return;
	// 活动行末尾画 2px 竖条光标；滚动离开视口时不画。
	QTextCursor cursor(document());
	cursor.movePosition(QTextCursor::End);
	const QRect rect = cursorRect(cursor);
	if (!viewport()->rect().intersects(rect))
		return;
	QPainter painter(viewport());
	painter.fillRect(QRect(rect.left(), rect.top() + 1, 2,
		std::max(1, rect.height() - 2)), palette().color(QPalette::Text));
}

void TerminalView::focusInEvent(QFocusEvent *event)
{
	QPlainTextEdit::focusInEvent(event);
	m_cursorOn = true;
	if (m_cursorTimer)
		m_cursorTimer->start();
	viewport()->update();
}

void TerminalView::focusOutEvent(QFocusEvent *event)
{
	QPlainTextEdit::focusOutEvent(event);
	// 失焦后收不到按键释放，Ctrl 状态按松开处理，避免回来时手形卡住。
	syncCtrlHeld(Qt::NoModifier);
	if (m_cursorTimer)
		m_cursorTimer->stop();
	m_cursorOn = false;
	viewport()->update();
}

void TerminalView::syncCtrlHeld(Qt::KeyboardModifiers modifiers)
{
	const bool ctrl = modifiers.testFlag(Qt::ControlModifier);
	if (ctrl == m_ctrlHeld)
		return;
	m_ctrlHeld = ctrl;
	refreshPathHoverCursor();
}

void TerminalView::refreshPathHoverCursor()
{
	if (!m_pathHoverActive || !viewport())
		return;
	viewport()->setCursor(m_ctrlHeld ? Qt::PointingHandCursor : Qt::IBeamCursor);
}

void TerminalView::keyPressEvent(QKeyEvent *event)
{
	syncCtrlHeld(event->modifiers());
	if (!m_send) {
		QPlainTextEdit::keyPressEvent(event);
		return;
	}
	m_cursorOn = true;
	if (m_cursorTimer && hasFocus())
		m_cursorTimer->start();
	const Qt::KeyboardModifiers modifiers = event->modifiers();
	const bool control = modifiers.testFlag(Qt::ControlModifier);
	switch (event->key()) {
	case Qt::Key_Return:
	case Qt::Key_Enter:
		m_send(QByteArrayLiteral("\r"));
		return;
	case Qt::Key_Backspace:
		m_send(QByteArrayLiteral("\x7f"));
		return;
	case Qt::Key_Tab:
		m_send(QByteArrayLiteral("\t"));
		return;
	case Qt::Key_Backtab:
		// Shift+Tab：readline 的向后补全。
		m_send(QByteArrayLiteral("\x1b[Z"));
		return;
	case Qt::Key_Escape:
		m_send(QByteArrayLiteral("\x1b"));
		return;
	case Qt::Key_Up:
		m_send(QByteArrayLiteral("\x1b[A"));
		return;
	case Qt::Key_Down:
		m_send(QByteArrayLiteral("\x1b[B"));
		return;
	case Qt::Key_Right:
		m_send(QByteArrayLiteral("\x1b[C"));
		return;
	case Qt::Key_Left:
		m_send(QByteArrayLiteral("\x1b[D"));
		return;
	case Qt::Key_Home:
		m_send(QByteArrayLiteral("\x1b[H"));
		return;
	case Qt::Key_End:
		m_send(QByteArrayLiteral("\x1b[F"));
		return;
	case Qt::Key_Delete:
		m_send(QByteArrayLiteral("\x1b[3~"));
		return;
	default:
		break;
	}
	if (control && event->key() >= Qt::Key_A && event->key() <= Qt::Key_Z) {
		// Ctrl+A..Z 送控制码；Ctrl+V 也直接发（终端里不粘贴）。
		QByteArray code(1, static_cast<char>(event->key() - Qt::Key_A + 1));
		m_send(code);
		return;
	}
	if (!event->text().isEmpty() && !control
		&& !modifiers.testFlag(Qt::AltModifier)) {
		m_send(event->text().toUtf8());
		return;
	}
	event->accept();
}

void TerminalView::keyReleaseEvent(QKeyEvent *event)
{
	syncCtrlHeld(event->modifiers());
	QPlainTextEdit::keyReleaseEvent(event);
}

bool TerminalView::focusNextPrevChild(bool)
{
	// 只读 QPlainTextEdit 的默认实现会把 Tab/Shift+Tab 交给焦点链，事件到不了
	// keyPressEvent，shell 就收不到补全。终端里的 Tab 属于 shell，不切焦点。
	return false;
}

void TerminalView::publishPrimarySelection()
{
	QString text = textCursor().selectedText();
	if (text.isEmpty())
		return;
	// QTextCursor 用 U+2029 表示段落分隔，X11 PRIMARY 需要普通换行。
	text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
	QApplication::clipboard()->setText(text, QClipboard::Selection);
}

void TerminalView::pastePrimarySelection()
{
	// X11 习惯：中键粘贴 PRIMARY 选区（不是 CLIPBOARD 剪贴板）。
	QClipboard *clipboard = QApplication::clipboard();
	QString text = clipboard->text(QClipboard::Selection);
	// X11 优先 PRIMARY；没有选区支持的平台（含 offscreen）退回普通剪贴板。
	if (text.isEmpty())
		text = clipboard->text(QClipboard::Clipboard);
	if (!m_send || text.isEmpty())
		return;
	QByteArray bytes = text.toUtf8();
	bytes.replace("\r\n", "\r");
	bytes.replace('\n', '\r');
	if (!bytes.isEmpty())
		m_send(bytes);
}

void TerminalView::setPathContext(std::function<QString()> cwd,
	std::function<QString()> projectRoot)
{
	m_pathCwd = std::move(cwd);
	m_pathRoot = std::move(projectRoot);
}

void TerminalView::setPathActivationHandler(
	std::function<void(const QString &, int, int, bool)> handler)
{
	m_pathActivated = std::move(handler);
}

TerminalPathHit TerminalView::pathHitAtViewportPos(const QPoint &pos) const
{
	const QString cwd = m_pathCwd ? m_pathCwd() : QString();
	const QString root = m_pathRoot ? m_pathRoot() : QString();
	// 有选区且选区整体是一条路径时优先打开选区。
	if (textCursor().hasSelection()) {
		QString text = textCursor().selectedText();
		text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
		const TerminalPathHit selected = detectTerminalPathInText(text, cwd, root);
		if (selected.isValid())
			return selected;
	}
	const QTextCursor cursor = cursorForPosition(pos);
	const QTextBlock block = cursor.block();
	const int charIndex = cursor.position() - block.position();
	TerminalPathHit hit = detectTerminalPathAtText(block.text(), charIndex, cwd,
		root);
	if (hit.isValid())
		return hit;
	// 窄启发：向上找最近一条 `ls <目录>` 回显，作为裸文件名的额外基准。
	if (charIndex >= 0 && charIndex < block.text().size()
		&& block.text().at(charIndex).isSpace()) {
		return hit;
	}
	QStringList bases;
	QTextBlock above = block.previous();
	for (int i = 0; above.isValid() && i < 200; ++i, above = above.previous()) {
		bases = terminalPathCommandBases(above.text(), cwd);
		if (!bases.isEmpty())
			break;
	}
	if (bases.isEmpty())
		return hit;
	return detectTerminalPathAtText(block.text(), charIndex, cwd, root, bases);
}

bool TerminalView::handlePathClick(const QPoint &viewportPos)
{
	if (!m_pathActivated)
		return false;
	const TerminalPathHit hit = pathHitAtViewportPos(viewportPos);
	if (!hit.isValid())
		return false;
	clearPathHover();
	m_pathActivated(hit.absolute, hit.line, hit.column,
		hit.kind == TerminalPathKind::Directory);
	return true;
}

void TerminalView::schedulePathHover(const QPoint &viewportPos)
{
	if (!m_pathHoverTimer)
		return;
	m_pathHoverPos = viewportPos;
	m_pathHoverTimer->start();
}

void TerminalView::updatePathHover()
{
	if (!m_pathActivated) {
		clearPathHover();
		return;
	}
	const TerminalPathHit hit = pathHitAtViewportPos(m_pathHoverPos);
	if (!hit.isValid()) {
		clearPathHover();
		return;
	}
	const QTextCursor cursor = cursorForPosition(m_pathHoverPos);
	const QTextBlock block = cursor.block();
	const QString line = block.text();
	const int lineSize = static_cast<int>(line.size());
	if (hit.charStart < 0 || hit.charEnd <= hit.charStart) {
		clearPathHover();
		return;
	}
	QTextCursor span(block);
	span.setPosition(block.position() + std::clamp(hit.charStart, 0, lineSize));
	span.setPosition(block.position() + std::clamp(hit.charEnd, 0, lineSize),
		QTextCursor::KeepAnchor);
	QTextCharFormat format;
	format.setUnderlineStyle(QTextCharFormat::SingleUnderline);
	format.setUnderlineColor(palette().color(QPalette::Link));
	QTextEdit::ExtraSelection extra;
	extra.cursor = span;
	extra.format = format;
	setExtraSelections({extra});
	m_pathHoverActive = true;
	// 点击需要 Ctrl；未按 Ctrl 时保持文本 I 形，不显示手形误导成可点。
	refreshPathHoverCursor();
}

void TerminalView::clearPathHover()
{
	if (m_pathHoverTimer)
		m_pathHoverTimer->stop();
	if (!m_pathHoverActive)
		return;
	m_pathHoverActive = false;
	setExtraSelections({});
	viewport()->setCursor(Qt::IBeamCursor);
}

void TerminalView::contextMenuEvent(QContextMenuEvent *event)
{
	QMenu *menu = createStandardContextMenu();
	const QPoint viewportPos = viewport()->mapFrom(this, event->pos());
	const TerminalPathHit hit = pathHitAtViewportPos(viewportPos);
	if (hit.isValid() && m_pathActivated) {
		auto *open = new QAction(hit.kind == TerminalPathKind::Directory
			? QStringLiteral("在文件树中定位")
			: QStringLiteral("在编辑器中打开"), menu);
		open->setData(QStringLiteral("terminal-path-open"));
		open->setToolTip(hit.absolute);
		auto *copyPath = new QAction(QStringLiteral("复制路径"), menu);
		copyPath->setData(QStringLiteral("terminal-path-copy"));
		copyPath->setToolTip(hit.absolute);
		connect(open, &QAction::triggered, this, [this, hit] {
			m_pathActivated(hit.absolute, hit.line, hit.column,
				hit.kind == TerminalPathKind::Directory);
		});
		connect(copyPath, &QAction::triggered, this, [hit] {
			QApplication::clipboard()->setText(hit.raw);
		});
		QAction *before = menu->actions().value(0);
		if (before) {
			menu->insertAction(before, open);
			menu->insertAction(before, copyPath);
			menu->insertSeparator(before);
		} else {
			menu->addAction(open);
			menu->addAction(copyPath);
		}
	}
	menu->exec(event->globalPos());
	delete menu;
}

void TerminalView::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::MiddleButton) {
		setFocus(Qt::MouseFocusReason);
		pastePrimarySelection();
		event->accept();
		return;
	}
	QPlainTextEdit::mousePressEvent(event);
}

void TerminalView::mouseReleaseEvent(QMouseEvent *event)
{
	QPlainTextEdit::mouseReleaseEvent(event);
	if (event->button() == Qt::LeftButton)
		publishPrimarySelection();
}

bool TerminalView::viewportEvent(QEvent *event)
{
	// QPlainTextEdit 的文字区事件走 viewport，中键点击不一定到 mousePressEvent。
	if (event->type() == QEvent::MouseButtonPress) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		// 路径点击优先于普通选择；未命中时保持原有左键语义。
		if (mouse->button() == Qt::LeftButton
			&& mouse->modifiers().testFlag(Qt::ControlModifier)
			&& !mouse->modifiers().testFlag(Qt::ShiftModifier)
			&& handlePathClick(mouse->pos())) {
			return true;
		}
		if (mouse->button() == Qt::MiddleButton) {
			setFocus(Qt::MouseFocusReason);
			pastePrimarySelection();
			return true;
		}
	} else if (event->type() == QEvent::MouseButtonRelease) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		if (mouse->button() == Qt::LeftButton) {
			const bool handled = QPlainTextEdit::viewportEvent(event);
			// 先让编辑框更新选区，再把选中的终端文本发布成 X11 PRIMARY。
			publishPrimarySelection();
			return handled;
		}
	} else if (event->type() == QEvent::MouseMove) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		syncCtrlHeld(mouse->modifiers());
		if (mouse->buttons() == Qt::NoButton)
			schedulePathHover(mouse->pos());
		else
			clearPathHover();
	} else if (event->type() == QEvent::Leave) {
		clearPathHover();
	}
	return QPlainTextEdit::viewportEvent(event);
}

void TerminalView::insertFromMimeData(const QMimeData *source)
{
	if (m_send && source) {
		QByteArray text = source->text().toUtf8();
		text.replace('\n', '\r');
		if (!text.isEmpty()) {
			m_send(text);
			return;
		}
	}
	QPlainTextEdit::insertFromMimeData(source);
}

void TerminalView::inputMethodEvent(QInputMethodEvent *event)
{
	if (m_send && !event->commitString().isEmpty()) {
		m_send(event->commitString().toUtf8());
		event->accept();
		return;
	}
	QPlainTextEdit::inputMethodEvent(event);
}

TerminalPanel::TerminalPanel(QWidget *parent)
	: QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);
	setupHeader();

	m_stack = new QStackedWidget(this);
	m_view = new TerminalView(this);
	m_view->setObjectName(QStringLiteral("terminalText"));
	m_view->setSendHandler([this](const QByteArray &bytes) { sendBytes(bytes); });
	m_view->setPathContext([this] { return currentDirectory(); },
		[this] { return m_projectRootProvider ? m_projectRootProvider() : QString(); });
	m_view->setPathActivationHandler(
		[this](const QString &path, int line, int column, bool directory) {
			emit pathOpenRequested(path, line, column, directory);
		});
	m_view->setPlaceholderText(QStringLiteral(
		"点工具栏“终端”或文件树右键“在终端中打开”启动 shell；"
		"这里是最小行式终端，全屏 curses 程序（vim/top）显示不了；"
		"可在输出坞设置的“终端后端”切到完整终端。"));
	m_stack->addWidget(m_view);
	// 完整终端的多个会话共用一个栈；空态页在关闭最后一个会话后显示。
	m_sessionStack = new QStackedWidget(this);
	m_emptyHint = new QLabel(QStringLiteral(
		"点工具栏“终端”或会话“＋”新建完整终端；多个会话可同时运行，切换只换可见视图。"),
		this);
	m_emptyHint->setObjectName(QStringLiteral("terminalEmptyHint"));
	m_emptyHint->setAlignment(Qt::AlignCenter);
	m_emptyHint->setWordWrap(true);
	m_emptyHint->setForegroundRole(QPalette::PlaceholderText);
	m_sessionStack->addWidget(m_emptyHint);
	m_stack->addWidget(m_sessionStack);
	layout->addWidget(m_stack, 1);
	// 默认后端是完整终端；设置尚未下推时也先显示对应页，避免闪一下行式空白。
	setBackend(m_backend);
	setTerminalFontFamily(m_terminalFontFamily);
	setTerminalFontSize(m_terminalFontSize);

	m_childTimer = new QTimer(this);
	m_childTimer->setInterval(500);
	connect(m_childTimer, &QTimer::timeout, this, &TerminalPanel::checkChild);
	// 会话标题（目录名）随 cd 变化；只更新文字，不重建工具栏按钮。
	m_sessionTitleTimer = new QTimer(this);
	m_sessionTitleTimer->setInterval(1000);
	connect(m_sessionTitleTimer, &QTimer::timeout, this,
		&TerminalPanel::updateSessionBarTexts);
	m_sessionTitleTimer->start();
}

void TerminalPanel::setupHeader()
{
	auto *layout = qobject_cast<QVBoxLayout *>(this->layout());
	auto *header = new QHBoxLayout;
	header->setSpacing(3);
	m_settingsButton = new CompactToolButton(this);
	m_settingsButton->setObjectName(QStringLiteral("terminalSettingsButton"));
	m_settingsButton->setText(QStringLiteral("⚙"));
	m_settingsButton->setToolTip(QStringLiteral(
		"输出坞设置：自动滚动、同源追加、问题高亮底色、默认 shell、终端后端与多开显示"));
	stylePanelHeaderButton(m_settingsButton);
	connect(m_settingsButton, &QToolButton::clicked, this,
		[this] { emit dockSettingsRequested(m_settingsButton); });
	header->addWidget(m_settingsButton);
	header->addSpacing(3);

	m_tabs = new DockPageTabs(this);
	m_tabs->setActivePage(DockPageTabs::Page::Terminal);
	connect(m_tabs, &DockPageTabs::issuesRequested, this, &TerminalPanel::issuesRequested);
	connect(m_tabs, &DockPageTabs::logRequested, this, &TerminalPanel::logRequested);
	header->addWidget(m_tabs);
	header->addSpacing(10);

	// 多会话区：胶囊模式放逐会话按钮，下拉模式放“当前会话”按钮；空时隐藏。
	m_sessionHost = new QWidget(this);
	m_sessionLayout = new QHBoxLayout(m_sessionHost);
	m_sessionLayout->setContentsMargins(0, 0, 0, 0);
	m_sessionLayout->setSpacing(4);
	header->addWidget(m_sessionHost);
	header->addSpacing(6);

	m_status = new QLabel(this);
	m_status->setObjectName(QStringLiteral("terminalStatus"));
	m_status->setForegroundRole(QPalette::PlaceholderText);
	header->addWidget(m_status);
	header->addStretch(1);

	m_external = new CompactToolButton(this);
	m_external->setObjectName(QStringLiteral("terminalExternal"));
	m_external->setText(QStringLiteral("独立窗口"));
	m_external->setToolTip(QStringLiteral(
		"在独立终端窗口中打开当前内嵌 shell 的目录；不结束内嵌 shell，也不改变默认设置"));
	stylePanelHeaderButton(m_external);
	connect(m_external, &QToolButton::clicked, this,
		&TerminalPanel::externalTerminalRequested);
	header->addWidget(m_external);

	m_restart = new CompactToolButton(this);
	m_restart->setObjectName(QStringLiteral("terminalRestart"));
	m_restart->setText(QStringLiteral("重启"));
	m_restart->setToolTip(QStringLiteral("结束当前 shell 并在同一目录重开"));
	stylePanelHeaderButton(m_restart);
	connect(m_restart, &QToolButton::clicked, this, &TerminalPanel::restartShell);
	header->addWidget(m_restart);

	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	m_close = new CompactToolButton(this);
	m_close->setObjectName(QStringLiteral("terminalClose"));
	m_close->setText(QStringLiteral("×"));
	m_close->setToolTip(QStringLiteral("关闭面板（可在「视图」菜单里再打开）"));
	m_close->setFixedSize(22, 22);
	stylePanelHeaderButton(m_close);
	m_close->setVisible(false);
	connect(m_close, &QToolButton::clicked, this, [this] {
		if (m_dock)
			m_dock->close();
	});
	header->addWidget(m_close);
	layout->addLayout(header);

}

void TerminalPanel::setPanelDock(QDockWidget *dock)
{
	m_dock = dock;
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
	if (m_close)
		m_close->setVisible(dock != nullptr);
}

void TerminalPanel::setShellOverride(const QString &shell)
{
	m_shellOverride = shell.trimmed();
	for (GhosttyTerminalView *view : m_sessions) {
		if (view)
			view->setShellOverride(m_shellOverride);
	}
}

void TerminalPanel::setTerminalFontSize(int pointSize)
{
	m_terminalFontSize = pointSize > 0 ? pointSize : 0;
	if (m_view)
		m_view->setTerminalFontSize(m_terminalFontSize);
	for (GhosttyTerminalView *view : m_sessions) {
		if (view)
			view->setTerminalFontSize(m_terminalFontSize);
	}
}

void TerminalPanel::setTerminalFontFamily(const QString &family)
{
	m_terminalFontFamily = family.trimmed();
	if (m_view)
		m_view->setTerminalFontFamily(m_terminalFontFamily);
	for (GhosttyTerminalView *view : m_sessions) {
		if (view)
			view->setTerminalFontFamily(m_terminalFontFamily);
	}
}

bool TerminalPanel::running() const
{
	if (m_masterFd >= 0)
		return true;
	for (const GhosttyTerminalView *view : m_sessions) {
		if (view && view->running())
			return true;
	}
	return false;
}

GhosttyTerminalView *TerminalPanel::activeGhostty() const
{
	return sessionAt(m_activeSession);
}

GhosttyTerminalView *TerminalPanel::sessionAt(int index) const
{
	if (index < 0 || index >= m_sessions.size())
		return nullptr;
	return m_sessions.at(index);
}

void TerminalPanel::setBackend(const QString &backend)
{
	// 默认是完整终端；非法值回落到默认，而不是旧的行式。
	const QString normalized = backend == QLatin1String("line")
		? QStringLiteral("line") : QStringLiteral("ghostty");
	m_backend = normalized;
	if (!running() && m_stack) {
		m_stack->setCurrentWidget(normalized == QLatin1String("ghostty")
			? static_cast<QWidget *>(m_sessionStack)
			: static_cast<QWidget *>(m_view));
	} else if (running() && !m_runningBackend.isEmpty()
		&& m_runningBackend != normalized) {
		m_status->setText(QStringLiteral("运行中 · 重启后切换后端"));
	}
}

void TerminalPanel::applyTheme()
{
	for (GhosttyTerminalView *view : m_sessions) {
		if (view)
			view->applyTheme();
	}
}

void TerminalPanel::setProjectRootProvider(std::function<QString()> provider)
{
	m_projectRootProvider = std::move(provider);
}

static QString shellDirectory(qint64 pid)
{
#ifdef Q_OS_MACOS
	proc_vnodepathinfo paths{};
	if (proc_pidinfo(int(pid), PROC_PIDVNODEPATHINFO, 0, &paths, sizeof(paths)) != sizeof(paths))
		return {};
	return QFile::decodeName(paths.pvi_cdir.vip_path);
#else
	return QFileInfo(QStringLiteral("/proc/%1/cwd").arg(pid)).symLinkTarget();
#endif
}

QString TerminalPanel::sessionDirectory(GhosttyTerminalView *view) const
{
	if (view && view->childPid() > 0) {
		const QString target = shellDirectory(view->childPid());
		if (!target.isEmpty() && QFileInfo(target).isDir())
			return target;
	}
	// /proc 读不到时（hidepid、容器、子进程已退出）用 shell 自己报的目录兜底。
	if (view) {
		const QString reported = view->workingDirectory();
		if (!reported.isEmpty() && QFileInfo(reported).isDir())
			return reported;
	}
	if (!m_lastDirectory.isEmpty() && QFileInfo(m_lastDirectory).isDir())
		return m_lastDirectory;
	return QDir::homePath();
}

QString TerminalPanel::currentDirectory() const
{
	qint64 pid = m_childPid;
	if (m_runningBackend == QLatin1String("ghostty")) {
		if (GhosttyTerminalView *view = activeGhostty())
			pid = view->childPid();
	}
	if (pid > 0) {
		const QString target = shellDirectory(pid);
		if (!target.isEmpty() && QFileInfo(target).isDir())
			return target;
	}
	if (!m_lastDirectory.isEmpty() && QFileInfo(m_lastDirectory).isDir())
		return m_lastDirectory;
	return QDir::homePath();
}

QString TerminalPanel::effectiveShell() const
{
	if (m_shellOverride.isEmpty())
		return QString::fromLocal8Bit(shellFallback());
	return m_shellOverride;
}

QString TerminalPanel::effectiveDirectory(const QString &directory) const
{
	if (!directory.isEmpty() && QFileInfo(directory).isDir())
		return directory;
	return QDir::homePath();
}

void TerminalPanel::startShell(const QString &directory,
	const QMap<QString, QString> &extraEnv)
{
	// 已有一个后端在跑而设置又切了后端：不在旧 shell 之外另起一个，等“重启”。
	if (running() && !m_runningBackend.isEmpty()
		&& m_runningBackend != m_backend) {
		m_status->setText(QStringLiteral("运行中 · 重启后切换后端"));
		return;
	}
	if (m_backend == QLatin1String("ghostty")) {
		m_runningBackend = QStringLiteral("ghostty");
		m_stack->setCurrentWidget(m_sessionStack);
		m_lastDirectory = effectiveDirectory(directory);
		m_lastEnv = extraEnv;
		if (GhosttyTerminalView *view = activeGhostty()) {
			// 已有会话：切回可见，并让 shell 自己 cd 到新目录（不丢历史）。
			view->startShell(directory, extraEnv);
			activateSession(m_activeSession);
		} else {
			newSession(directory, extraEnv);
		}
		return;
	}
	m_runningBackend = QStringLiteral("line");
	if (m_stack)
		m_stack->setCurrentWidget(m_view);
	if (m_masterFd >= 0) {
		// 已经在跑：切回可见；目录不同则让 shell 自己 cd 过去（不重启丢历史）。
		m_lastEnv = extraEnv.isEmpty() ? m_lastEnv : extraEnv;
		if (!directory.isEmpty() && QFileInfo(directory).isDir()) {
			QByteArray quoted = QDir::toNativeSeparators(directory).toUtf8();
			quoted.replace("'", "'\\''");
			sendBytes("cd '" + quoted + "'\r");
			m_lastDirectory = directory;
		}
		return;
	}

	struct winsize size {};
	const QFontMetrics metrics = m_view ? m_view->fontMetrics() : QFontMetrics(font());
	const int cols = m_view ? std::max(40, (m_view->viewport()->width() - 8)
		/ std::max(1, metrics.horizontalAdvance(QLatin1Char('M')))) : 80;
	const int rows = m_view ? std::max(10, (m_view->viewport()->height() - 8)
		/ std::max(1, metrics.height())) : 24;
	size.ws_col = static_cast<unsigned short>(cols);
	size.ws_row = static_cast<unsigned short>(rows);

	const QString dir = effectiveDirectory(directory);
	m_lastDirectory = dir;
	m_lastEnv = extraEnv;
	const QString shell = effectiveShell();
	QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
	environment.insert(QStringLiteral("TERM"), QStringLiteral("xterm-256color"));
	for (auto it = extraEnv.constBegin(); it != extraEnv.constEnd(); ++it) {
		if (!it.key().trimmed().isEmpty() && !it.value().trimmed().isEmpty())
			environment.insert(it.key(), it.value());
	}
	// fork 之前把 argv/envp 全部编码好：子进程只 execve，不分配内存（见 TerminalSpawn.h）。
	const TerminalSpawn spawn = TerminalSpawn::prepare(shell, dir, environment);
	int master = -1;
	const pid_t pid = forkpty(&master, nullptr, nullptr, &size);
	if (pid < 0) {
		appendRuns({{QStringLiteral("\n[无法启动终端：%1]\n")
			.arg(QString::fromLocal8Bit(std::strerror(errno))), -1}});
		return;
	}
	if (pid == 0)
		spawn.exec();

	m_masterFd = master;
	fcntl(m_masterFd, F_SETFL, fcntl(m_masterFd, F_GETFL, 0) | O_NONBLOCK);
	m_childPid = pid;
	m_screen = TerminalScreen();
	m_liveText.clear();
	m_liveStart = m_view->document()->characterCount() - 1;
	appendRuns({{QStringLiteral("$ %1  （%2）\n")
		.arg(shell, QDir::toNativeSeparators(dir)), -1}});

	m_readNotifier = new QSocketNotifier(m_masterFd, QSocketNotifier::Read, this);
	connect(m_readNotifier, &QSocketNotifier::activated, this, [this] {
		drainOutput();
	});
	m_writeNotifier = new QSocketNotifier(m_masterFd, QSocketNotifier::Write, this);
	m_writeNotifier->setEnabled(false);
	connect(m_writeNotifier, &QSocketNotifier::activated, this, [this] {
		if (m_writeBuffer.isEmpty())
			return;
		const ssize_t written = ::write(m_masterFd, m_writeBuffer.constData(),
			static_cast<size_t>(m_writeBuffer.size()));
		if (written > 0)
			m_writeBuffer.remove(0, static_cast<int>(written));
		if (m_writeBuffer.isEmpty())
			m_writeNotifier->setEnabled(false);
	});
	m_childTimer->start();
	// shell 的首个提示符可能先于读取通知器到达；先主动抽一次，避免 Qt5 下
	// 要等到第一次输入才看到提示符。
	QTimer::singleShot(0, this, [this] { drainOutput(); });
	QTimer::singleShot(120, this, [this] { drainOutput(); });
	m_status->setText(QStringLiteral("运行中"));
	emit runningChanged(true);
	m_view->setFocus();
}

void TerminalPanel::stopShell()
{
	for (GhosttyTerminalView *view : m_sessions) {
		if (view && view->running())
			view->stopShell();
	}
	if (m_childTimer)
		m_childTimer->stop();
	if (m_readNotifier) {
		m_readNotifier->setEnabled(false);
		m_readNotifier->deleteLater();
		m_readNotifier = nullptr;
	}
	if (m_writeNotifier) {
		m_writeNotifier->setEnabled(false);
		m_writeNotifier->deleteLater();
		m_writeNotifier = nullptr;
	}
	if (m_masterFd >= 0) {
		::close(m_masterFd);
		m_masterFd = -1;
	}
	if (m_childPid > 0) {
		::kill(static_cast<pid_t>(m_childPid), SIGHUP);
		int status = 0;
		for (int i = 0; i < 20; ++i) {
			const pid_t done = ::waitpid(static_cast<pid_t>(m_childPid), &status, WNOHANG);
			if (done == static_cast<pid_t>(m_childPid) || done < 0)
				break;
			usleep(10 * 1000);
		}
		m_childPid = -1;
	}
	m_writeBuffer.clear();
	m_liveText.clear();
	if (m_status)
		m_status->setText(QStringLiteral("已退出"));
	emit runningChanged(false);
}

void TerminalPanel::restartShell()
{
	const QString dir = m_lastDirectory;
	const QMap<QString, QString> env = m_lastEnv;
	if (m_backend == QLatin1String("ghostty")) {
		// 多会话时“重启”只作用于当前可见会话，其他会话保持运行。
		if (GhosttyTerminalView *view = activeGhostty()) {
			view->stopShell();
			view->startShell(dir, env);
			updateRunningState();
			return;
		}
	}
	stopShell();
	if (m_backend == QLatin1String("ghostty")) {
		newSession(dir, env);
		return;
	}
	startShell(dir, env);
}

void TerminalPanel::sendBytes(const QByteArray &bytes)
{
	if (bytes.isEmpty())
		return;
	if (m_masterFd < 0) {
		if (m_runningBackend == QLatin1String("ghostty")) {
			if (GhosttyTerminalView *view = activeGhostty())
				view->sendBytes(bytes);
		}
		return;
	}
	m_writeBuffer += bytes;
	const ssize_t written = ::write(m_masterFd, m_writeBuffer.constData(),
		static_cast<size_t>(m_writeBuffer.size()));
	if (written > 0)
		m_writeBuffer.remove(0, static_cast<int>(written));
	if (!m_writeBuffer.isEmpty() && m_writeNotifier)
		m_writeNotifier->setEnabled(true);
}

void TerminalPanel::drainOutput()
{
	if (m_masterFd < 0)
		return;
	QByteArray chunk;
	char buffer[4096];
	while (true) {
		const ssize_t got = ::read(m_masterFd, buffer, sizeof(buffer));
		if (got > 0) {
			chunk.append(buffer, static_cast<int>(got));
			continue;
		}
		if (got == 0) {
			checkChild();
			break;
		}
		if (errno == EAGAIN || errno == EWOULDBLOCK)
			break;
		if (errno == EINTR)
			continue;
		checkChild();
		break;
	}
	if (chunk.isEmpty())
		return;
	m_screen.feed(chunk);
	renderScreen();
}

void TerminalPanel::renderScreen()
{
	if (!m_view)
		return;
	const bool clearRequested = m_screen.takeClearRequest();
	const QVector<TerminalScreen::Run> completed = m_screen.takeCompleted();
	const QVector<TerminalScreen::Run> live = m_screen.currentLine();
	const QString liveText = m_screen.currentText();
	if (!clearRequested && completed.isEmpty() && liveText == m_liveText)
		return;
	// 输出改写文档后旧的 hover 命中失效。
	m_view->clearPathHover();
	QScrollBar *bar = m_view->verticalScrollBar();
	m_atBottom = clearRequested || bar->value() >= bar->maximum() - 2;
	// clear / Ctrl-L 走 ED：显示文档即“屏幕+滚动缓冲”，整块清掉后再画活动行。
	QTextDocument *document = m_view->document();
	if (clearRequested) {
		m_view->clear();
		m_liveStart = 0;
		m_liveText.clear();
	}
	// 活动行是文档末尾一段 [m_liveStart, end)：按字符偏移重建，避免块级删除
	// 在活动行折行/空行时把上一行的换行一起吃掉（Qt5 实窗曾出现提示符连成一行）。
	QTextCursor tail(document);
	tail.setPosition(m_liveStart);
	tail.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
	tail.removeSelectedText();
	QTextCursor cursor(document);
	cursor.setPosition(m_liveStart);
	if (!completed.isEmpty()) {
		insertRuns(cursor, completed);
		m_liveStart = cursor.position();
	}
	if (!live.isEmpty())
		insertRuns(cursor, live);
	m_liveText = liveText;
	if (m_atBottom)
		bar->setValue(bar->maximum());
}

void TerminalPanel::insertRuns(QTextCursor &cursor,
	const QVector<TerminalScreen::Run> &runs)
{
	const QColor defaultColor = m_view->palette().color(QPalette::Text);
	for (const TerminalScreen::Run &run : runs) {
		QTextCharFormat format;
		const QColor color = ansiColor(run.color);
		format.setForeground(color.isValid() ? color : defaultColor);
		cursor.insertText(run.text, format);
	}
}

void TerminalPanel::appendRuns(const QVector<TerminalScreen::Run> &runs)
{
	if (!m_view || runs.isEmpty())
		return;
	QScrollBar *bar = m_view->verticalScrollBar();
	m_atBottom = bar->value() >= bar->maximum() - 2;
	QTextCursor cursor(m_view->document());
	cursor.movePosition(QTextCursor::End);
	insertRuns(cursor, runs);
	m_liveStart = m_view->document()->characterCount() - 1;
	if (m_atBottom)
		bar->setValue(bar->maximum());
}

QColor TerminalPanel::ansiColor(int color) const
{
	if (color < 0)
		return QColor();
	if ((color & kTrueColorFlag) != 0) {
		const int rgb = color & 0xffffff;
		return QColor((rgb >> 16) & 0xff, (rgb >> 8) & 0xff, rgb & 0xff);
	}
	const bool darkBase = m_view
		? m_view->palette().color(QPalette::Base).lightness() < 128
		: palette().color(QPalette::Base).lightness() < 128;
	return terminalAnsiColor(color, darkBase);
}

void TerminalPanel::checkChild()
{
	if (m_childPid <= 0) {
		if (m_childTimer)
			m_childTimer->stop();
		return;
	}
	int status = 0;
	const pid_t done = ::waitpid(static_cast<pid_t>(m_childPid), &status, WNOHANG);
	if (done != static_cast<pid_t>(m_childPid))
		return;
	const int code = WIFEXITED(status) ? WEXITSTATUS(status)
		: (WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1);
	stopShell();
	appendRuns({{QStringLiteral("\n[进程已退出，退出码 %1]\n").arg(code), -1}});
}

QString TerminalPanel::plainText() const
{
	if (m_runningBackend == QLatin1String("ghostty")) {
		if (GhosttyTerminalView *view = activeGhostty())
			return view->plainText();
	}
	return m_view ? m_view->toPlainText() : QString();
}

// ---- 多会话 -------------------------------------------------------------

void TerminalPanel::setTabsMode(const QString &mode)
{
	const QString normalized = mode == QLatin1String("capsules")
		? QStringLiteral("capsules") : QStringLiteral("dropdown");
	if (m_tabsMode == normalized)
		return;
	m_tabsMode = normalized;
	rebuildSessionBar();
}

void TerminalPanel::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	// 胶囊能显示几个取决于可用宽度；变宽/变窄都重排一次（下拉模式不重建）。
	if (m_tabsMode == QLatin1String("capsules") && m_sessionHost
		&& m_sessionHost->isVisible()) {
		rebuildSessionBar();
	}
}

int TerminalPanel::newSession(const QString &directory,
	const QMap<QString, QString> &extraEnv)
{
	if (m_backend != QLatin1String("ghostty") || !m_sessionStack)
		return -1;
	if (m_sessions.size() >= 8) {
		m_status->setText(QStringLiteral("会话数已达上限（8）"));
		return -1;
	}
	QString dir = directory;
	if (dir.isEmpty() || !QFileInfo(dir).isDir()) {
		if (GhosttyTerminalView *current = activeGhostty())
			dir = sessionDirectory(current);
		else
			dir = m_lastDirectory;
	}
	if (dir.isEmpty() || !QFileInfo(dir).isDir())
		dir = QDir::homePath();

	auto *view = new GhosttyTerminalView(this);
	view->setObjectName(QStringLiteral("ghosttyTerminal"));
	view->setShellOverride(m_shellOverride);
	view->setTerminalFontFamily(m_terminalFontFamily);
	view->setTerminalFontSize(m_terminalFontSize);
	view->setPathContext([this, view] { return sessionDirectory(view); },
		[this] { return m_projectRootProvider ? m_projectRootProvider() : QString(); });
	connect(view, &GhosttyTerminalView::pathActivated, this,
		[this](const QString &path, int line, int column, bool directory) {
			emit pathOpenRequested(path, line, column, directory);
		});
	connect(view, &GhosttyTerminalView::runningChanged, this,
		[this, view](bool) {
			updateRunningState();
			if (view == activeGhostty())
				updateSessionBarTexts();
		});
	// 标题/目录回调发生在 VT 解析栈里：只改文字，不重建控件。
	connect(view, &GhosttyTerminalView::titleChanged, this,
		[this](const QString &) { updateSessionBarTexts(); });
	connect(view, &GhosttyTerminalView::workingDirectoryChanged, this,
		[this](const QString &) { updateSessionBarTexts(); });
	connect(view, &GhosttyTerminalView::settingsRequested, this,
		[this, view] { showTerminalSettingsMenu(view); });

	m_sessions.append(view);
	m_sessionStack->addWidget(view);
	m_activeSession = m_sessions.size() - 1;
	m_runningBackend = QStringLiteral("ghostty");
	m_lastDirectory = effectiveDirectory(dir);
	m_lastEnv = extraEnv;
	if (m_stack)
		m_stack->setCurrentWidget(m_sessionStack);
	view->applyTheme();
	view->startShell(dir, extraEnv);
	activateSession(m_activeSession);
	rebuildSessionBar();
	return m_activeSession;
}

void TerminalPanel::activateSession(int index)
{
	if (index < 0 || index >= m_sessions.size())
		return;
	m_activeSession = index;
	GhosttyTerminalView *view = m_sessions.at(index);
	if (m_backend == QLatin1String("ghostty")) {
		m_runningBackend = QStringLiteral("ghostty");
		if (m_stack)
			m_stack->setCurrentWidget(m_sessionStack);
		m_sessionStack->setCurrentWidget(view);
		m_lastDirectory = sessionDirectory(view);
	}
	updateSessionBarTexts();
	updateRunningState();
	if (view)
		view->setFocus();
}

void TerminalPanel::closeSession(int index)
{
	if (index < 0 || index >= m_sessions.size())
		return;
	GhosttyTerminalView *view = m_sessions.takeAt(index);
	if (view) {
		m_customTitles.remove(view);
		m_titleModes.remove(view);
		view->stopShell();
		m_sessionStack->removeWidget(view);
		view->deleteLater();
	}
	if (m_sessions.isEmpty()) {
		m_activeSession = -1;
		m_sessionStack->setCurrentWidget(m_emptyHint);
		m_status->setText(QStringLiteral("未启动"));
		rebuildSessionBar();
		emit runningChanged(false);
		return;
	}
	m_activeSession = std::clamp(index, 0, static_cast<int>(m_sessions.size()) - 1);
	rebuildSessionBar();
	activateSession(m_activeSession);
}

QString TerminalPanel::sessionLabel(int index) const
{
	GhosttyTerminalView *view = sessionAt(index);
	// 自定义标题优先级最高（任何模式都覆盖）。
	const QString custom = m_customTitles.value(view);
	if (!custom.isEmpty())
		return custom;
	const QString shellFile = QFileInfo(effectiveShell()).fileName();
	const QString shellText = shellFile.isEmpty() ? QStringLiteral("shell") : shellFile;
	const int mode = m_titleModes.value(view, 2);
	if (mode == 2 && view) {
		// 智能标题：优先程序用 OSC 7 报的目录，其次 OSC 2 标题，最后回退目录 · shell。
		const QString reported = view->workingDirectory();
		if (!reported.isEmpty()) {
			const QString base = reported == QDir::homePath() ? QStringLiteral("~")
				: QFileInfo(reported).fileName();
			return QStringLiteral("%1 · %2").arg(
				base.isEmpty() ? QStringLiteral("/") : base, shellText);
		}
		const QString title = view->title();
		if (!title.isEmpty())
			return title;
	}
	const QString dir = sessionDirectory(view);
	QString dirName = dir == QDir::homePath() ? QStringLiteral("~")
		: QFileInfo(dir).fileName();
	if (dirName.isEmpty())
		dirName = QStringLiteral("/");
	return QStringLiteral("%1 · %2").arg(dirName, shellText);
}

int TerminalPanel::sessionTitleMode(int index) const
{
	return m_titleModes.value(sessionAt(index), 2);
}

void TerminalPanel::setSessionTitleMode(int index, int mode)
{
	GhosttyTerminalView *view = sessionAt(index);
	if (!view)
		return;
	m_titleModes.insert(view, mode == 1 ? 1 : 2);
	updateSessionBarTexts();
}

void TerminalPanel::setSessionCustomTitle(int index, const QString &title)
{
	GhosttyTerminalView *view = sessionAt(index);
	if (!view)
		return;
	// 与 OSC 标题同一套清洗：控制字符、长标题都不能撑破胶囊。
	QString cleaned = GhosttyTerminalView::sanitizedTitle(title).left(60);
	if (cleaned == m_customTitles.value(view))
		return;
	if (cleaned.isEmpty())
		m_customTitles.remove(view);
	else
		m_customTitles.insert(view, cleaned);
	rebuildSessionBar();
}

QString TerminalPanel::sessionCustomTitle(int index) const
{
	return m_customTitles.value(sessionAt(index));
}

void TerminalPanel::promptSessionCustomTitle(int index)
{
	if (!sessionAt(index))
		return;
	bool accepted = false;
	const QString text = QInputDialog::getText(this, QStringLiteral("自定义标题"),
		QStringLiteral("会话标题（留空 = 清除自定义标题）："), QLineEdit::Normal,
		m_customTitles.value(sessionAt(index)), &accepted);
	if (accepted)
		setSessionCustomTitle(index, text);
}

void TerminalPanel::updateRunningState()
{
	int runningCount = 0;
	for (GhosttyTerminalView *view : m_sessions) {
		if (view && view->running())
			++runningCount;
	}
	const bool any = m_masterFd >= 0 || runningCount > 0;
	if (m_backend == QLatin1String("ghostty")
		&& m_runningBackend == QLatin1String("ghostty")) {
		if (m_sessions.isEmpty())
			m_status->setText(QStringLiteral("未启动"));
		else if (runningCount > 1)
			m_status->setText(QStringLiteral("运行中 %1/%2")
				.arg(runningCount).arg(m_sessions.size()));
		else if (runningCount == 1)
			m_status->setText(QStringLiteral("运行中"));
		else
			m_status->setText(QStringLiteral("已退出"));
	}
	emit runningChanged(any);
}

void TerminalPanel::rebuildSessionBar()
{
	if (!m_sessionHost || !m_sessionLayout)
		return;
	while (QLayoutItem *item = m_sessionLayout->takeAt(0)) {
		if (QWidget *widget = item->widget()) {
			widget->hide();
			widget->deleteLater();
		}
		delete item;
	}
	m_sessionButtons.clear();
	m_newSessionButton = nullptr;
	m_overflowButton = nullptr;
	m_sessionChip = nullptr;

	const bool show = m_backend == QLatin1String("ghostty")
		&& m_runningBackend != QLatin1String("line") && !m_sessions.isEmpty();
	m_sessionHost->setVisible(show);
	if (!show)
		return;

	if (m_tabsMode == QLatin1String("capsules")) {
		const auto hint = [](QWidget *widget) {
			return widget && widget->isVisible() ? widget->sizeHint().width() : 0;
		};
		const int fixed = hint(m_settingsButton) + hint(m_tabs) + hint(m_status)
			+ hint(m_external) + hint(m_restart) + hint(m_panelMenu) + hint(m_close)
			+ 40;
		const int avail = std::max(120, width() - fixed);
		const int spacing = 4;
		const int reserve = 26 + 22 + spacing * 3;
		int used = 0;
		int visible = 0;
		const QFontMetrics metrics(font());
		for (int i = 0; i < m_sessions.size(); ++i) {
			const QString full = sessionLabel(i);
			const int width = std::min(120,
				metrics.horizontalAdvance(full) + 18);
			if (visible > 0 && used + width + spacing + reserve > avail)
				break;
			auto *button = new SessionButton(m_sessionHost);
			button->setObjectName(QStringLiteral("terminalSessionButton"));
			button->setText(elideSessionTitle(metrics, full, 120));
			button->setToolTip(sessionDirectory(sessionAt(i))
				+ QStringLiteral("\n右键：关闭 / 关闭其它 / 关闭右侧；中键：关闭"));
			button->setCheckable(true);
			button->setChecked(i == m_activeSession);
			QFont font = button->font();
			font.setBold(i == m_activeSession);
			button->setFont(font);
			stylePanelHeaderButton(button);
			button->closeRequested = [this, i] { closeSession(i); };
			button->contextRequested = [this, i](const QPoint &globalPos) {
				if (QMenu *menu = createSessionContextMenu(i)) {
					menu->exec(globalPos);
					menu->deleteLater();
				}
			};
			connect(button, &QToolButton::clicked, this,
				[this, i] { activateSession(i); });
			m_sessionLayout->addWidget(button);
			m_sessionButtons.append(button);
			used += width + spacing;
			++visible;
		}
		if (visible < m_sessions.size()) {
			m_overflowButton = new CompactToolButton(m_sessionHost);
			m_overflowButton->setObjectName(QStringLiteral("terminalSessionOverflow"));
			m_overflowButton->setText(QStringLiteral("›"));
			m_overflowButton->setToolTip(QStringLiteral("更多会话"));
			stylePanelHeaderButton(m_overflowButton);
			QMenu *menu = new QMenu(m_overflowButton);
			for (int i = visible; i < m_sessions.size(); ++i) {
				QAction *action = menu->addAction(sessionLabel(i));
				action->setCheckable(true);
				action->setChecked(i == m_activeSession);
				connect(action, &QAction::triggered, this,
					[this, i] { activateSession(i); });
			}
			menu->addSeparator();
			QMenu *closeMenu = menu->addMenu(QStringLiteral("关闭会话"));
			for (int i = 0; i < m_sessions.size(); ++i) {
				QAction *action = closeMenu->addAction(sessionLabel(i));
				connect(action, &QAction::triggered, this,
					[this, i] { closeSession(i); });
			}
			m_overflowButton->setMenu(menu);
			m_sessionLayout->addWidget(m_overflowButton);
		}
		m_newSessionButton = new CompactToolButton(m_sessionHost);
		m_newSessionButton->setObjectName(QStringLiteral("terminalSessionNew"));
		m_newSessionButton->setText(QStringLiteral("＋"));
		m_newSessionButton->setToolTip(QStringLiteral("新建终端（在当前会话目录）"));
		stylePanelHeaderButton(m_newSessionButton);
		connect(m_newSessionButton, &QToolButton::clicked, this,
			[this] { newSession(); });
		m_sessionLayout->addWidget(m_newSessionButton);
	} else {
		m_sessionChip = new CompactToolButton(m_sessionHost);
		m_sessionChip->setObjectName(QStringLiteral("terminalSessionChip"));
		stylePanelHeaderButton(m_sessionChip);
		m_sessionChip->setToolTip(QStringLiteral("切换终端会话 / 新建"));
		connect(m_sessionChip, &QToolButton::clicked, this,
			&TerminalPanel::showSessionMenu);
		m_sessionLayout->addWidget(m_sessionChip);
	}
	updateSessionBarTexts();
}

void TerminalPanel::updateSessionBarTexts()
{
	if (!m_sessionHost || !m_sessionHost->isVisible())
		return;
	const QFontMetrics metrics(font());
	if (m_tabsMode == QLatin1String("capsules")) {
		for (int i = 0; i < m_sessionButtons.size(); ++i) {
			QToolButton *button = m_sessionButtons.at(i);
			const QString full = sessionLabel(i);
			button->setText(elideSessionTitle(metrics, full, 120));
			button->setToolTip(sessionDirectory(sessionAt(i))
				+ QStringLiteral("\n右键：关闭 / 关闭其它 / 关闭右侧；中键：关闭"));
			button->setChecked(i == m_activeSession);
			QFont font = button->font();
			font.setBold(i == m_activeSession);
			button->setFont(font);
		}
	} else if (m_sessionChip && m_activeSession >= 0) {
		const QString suffix = QStringLiteral("  %1/%2 ▾")
			.arg(m_activeSession + 1).arg(m_sessions.size());
		const int labelWidth = std::max(60,
			240 - metrics.horizontalAdvance(suffix));
		m_sessionChip->setText(elideSessionTitle(metrics,
			sessionLabel(m_activeSession), labelWidth) + suffix);
		m_sessionChip->setToolTip(sessionDirectory(activeGhostty()));
	}
}

QMenu *TerminalPanel::createSessionContextMenu(int index)
{
	if (index < 0 || index >= m_sessions.size())
		return nullptr;
	auto *menu = new QMenu(this);
	QAction *rename = menu->addAction(QStringLiteral("自定义标题…"));
	rename->setData(QStringLiteral("session-title-edit"));
	connect(rename, &QAction::triggered, this,
		[this, index] { promptSessionCustomTitle(index); });
	QAction *reset = menu->addAction(QStringLiteral("清除自定义标题"));
	reset->setData(QStringLiteral("session-title-reset"));
	reset->setEnabled(!m_customTitles.value(sessionAt(index)).isEmpty());
	connect(reset, &QAction::triggered, this,
		[this, index] { setSessionCustomTitle(index, QString()); });
	menu->addSeparator();
	QAction *close = menu->addAction(QStringLiteral("关闭"));
	connect(close, &QAction::triggered, this,
		[this, index] { closeSession(index); });
	QAction *others = menu->addAction(QStringLiteral("关闭其它"));
	others->setEnabled(m_sessions.size() > 1);
	connect(others, &QAction::triggered, this, [this, index] {
		QVector<int> indices;
		for (int i = 0; i < m_sessions.size(); ++i) {
			if (i != index)
				indices.append(i);
		}
		closeSessionsAt(indices, sessionAt(index));
	});
	QAction *right = menu->addAction(QStringLiteral("关闭右侧"));
	right->setEnabled(index + 1 < m_sessions.size());
	connect(right, &QAction::triggered, this, [this, index] {
		QVector<int> indices;
		for (int i = index + 1; i < m_sessions.size(); ++i)
			indices.append(i);
		closeSessionsAt(indices, sessionAt(index));
	});
	return menu;
}

void TerminalPanel::closeSessionsAt(const QVector<int> &indices,
	GhosttyTerminalView *keep)
{
	QVector<int> sorted = indices;
	std::sort(sorted.begin(), sorted.end(), std::greater<int>());
	for (int index : sorted) {
		if (index < 0 || index >= m_sessions.size())
			continue;
		GhosttyTerminalView *view = m_sessions.takeAt(index);
		if (view) {
			m_customTitles.remove(view);
			m_titleModes.remove(view);
			view->stopShell();
			m_sessionStack->removeWidget(view);
			view->deleteLater();
		}
	}
	if (m_sessions.isEmpty()) {
		m_activeSession = -1;
		m_sessionStack->setCurrentWidget(m_emptyHint);
		m_status->setText(QStringLiteral("未启动"));
		rebuildSessionBar();
		emit runningChanged(false);
		return;
	}
	const int keepIndex = keep ? m_sessions.indexOf(keep) : -1;
	m_activeSession = keepIndex >= 0 ? keepIndex
		: std::clamp(m_activeSession, 0, static_cast<int>(m_sessions.size()) - 1);
	rebuildSessionBar();
	activateSession(m_activeSession);
}

void TerminalPanel::showTerminalSettingsMenu(GhosttyTerminalView *view)
{
	const int index = m_sessions.indexOf(view);
	if (index < 0)
		return;
	if (QMenu *menu = createTerminalSettingsMenu(index)) {
		menu->exec(QCursor::pos());
		menu->deleteLater();
	}
}

QMenu *TerminalPanel::createTerminalSettingsMenu(int index)
{
	GhosttyTerminalView *view = sessionAt(index);
	if (!view)
		return nullptr;
	const bool hasCustom = !m_customTitles.value(view).isEmpty();
	const int mode = m_titleModes.value(view, 2);
	auto *menu = new QMenu(this);
	menu->addSection(QStringLiteral("标签标题"));
	QAction *defaultTitle = menu->addAction(QStringLiteral("目录 · shell"));
	defaultTitle->setCheckable(true);
	defaultTitle->setChecked(mode == 1 && !hasCustom);
	defaultTitle->setData(QStringLiteral("title-mode-default"));
	connect(defaultTitle, &QAction::triggered, this, [this, index] {
		m_customTitles.remove(sessionAt(index));
		setSessionTitleMode(index, 1);
		rebuildSessionBar();
	});
	QAction *smartTitle = menu->addAction(QStringLiteral("智能标题（OSC 7 / OSC 2）"));
	smartTitle->setCheckable(true);
	smartTitle->setChecked(mode == 2 && !hasCustom);
	smartTitle->setData(QStringLiteral("title-mode-smart"));
	connect(smartTitle, &QAction::triggered, this, [this, index] {
		m_customTitles.remove(sessionAt(index));
		setSessionTitleMode(index, 2);
		rebuildSessionBar();
	});
	QAction *customTitle = menu->addAction(QStringLiteral("自定义标题…"));
	customTitle->setCheckable(true);
	customTitle->setChecked(hasCustom);
	customTitle->setData(QStringLiteral("title-mode-custom"));
	connect(customTitle, &QAction::triggered, this,
		[this, index] { promptSessionCustomTitle(index); });
	QAction *clearCustom = menu->addAction(QStringLiteral("清除自定义标题"));
	clearCustom->setEnabled(hasCustom);
	connect(clearCustom, &QAction::triggered, this,
		[this, index] { setSessionCustomTitle(index, QString()); });
	menu->addSeparator();
	QAction *restart = menu->addAction(QStringLiteral("重启当前会话"));
	connect(restart, &QAction::triggered, this, [this] { restartShell(); });
	QAction *close = menu->addAction(QStringLiteral("关闭此会话"));
	connect(close, &QAction::triggered, this,
		[this, index] { closeSession(index); });
	return menu;
}

void TerminalPanel::showSessionMenu()
{
	if (!m_sessionChip || m_sessions.isEmpty())
		return;
	QMenu menu(this);
	for (int i = 0; i < m_sessions.size(); ++i) {
		QAction *action = menu.addAction(sessionLabel(i));
		action->setCheckable(true);
		action->setChecked(i == m_activeSession);
		action->setToolTip(sessionDirectory(sessionAt(i)));
		connect(action, &QAction::triggered, this,
			[this, i] { activateSession(i); });
	}
	menu.addSeparator();
	QAction *rename = menu.addAction(QStringLiteral("自定义标题…"));
	rename->setData(QStringLiteral("session-title-edit"));
	connect(rename, &QAction::triggered, this,
		[this] { promptSessionCustomTitle(m_activeSession); });
	QAction *reset = menu.addAction(QStringLiteral("清除自定义标题"));
	reset->setData(QStringLiteral("session-title-reset"));
	reset->setEnabled(!m_customTitles.value(sessionAt(m_activeSession)).isEmpty());
	connect(reset, &QAction::triggered, this,
		[this] { setSessionCustomTitle(m_activeSession, QString()); });
	menu.addSeparator();
	QAction *create = menu.addAction(QStringLiteral("新建终端"));
	connect(create, &QAction::triggered, this, [this] { newSession(); });
	QAction *close = menu.addAction(QStringLiteral("关闭当前会话"));
	connect(close, &QAction::triggered, this,
		[this] { closeSession(m_activeSession); });
	menu.exec(m_sessionChip->mapToGlobal(QPoint(0, m_sessionChip->height())));
}

} // namespace svedit
