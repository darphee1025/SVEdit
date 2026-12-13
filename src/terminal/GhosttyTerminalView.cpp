#include "terminal/GhosttyTerminalView.h"

#include "terminal/GhosttyTerminalEngine.h"
#include "terminal/TerminalTheme.h"
#include "terminal/TerminalSpawn.h"
#include "resources/BundledFont.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSocketNotifier>
#include <QSysInfo>
#include <QTimer>
#include <QUrl>
#include <QWheelEvent>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
#ifdef Q_OS_MACOS
#include <util.h>
#else
#include <pty.h>
#endif
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace svedit {

namespace {

constexpr int kScrollRowsPerWheelStep = 3;

/// 空 host / localhost / 本机名（含短名）都算本机；ssh 与容器里的远端名不算。
bool isLocalHostName(const QString &host)
{
	if (host.isEmpty()
		|| host.compare(QLatin1String("localhost"), Qt::CaseInsensitive) == 0)
		return true;
	const QString machine = QSysInfo::machineHostName();
	return host.compare(machine, Qt::CaseInsensitive) == 0
		|| host.compare(machine.section(QLatin1Char('.'), 0, 0),
			Qt::CaseInsensitive) == 0;
}

GhosttyMouseButton ghosttyMouseButtonFor(Qt::MouseButton button)
{
	switch (button) {
	case Qt::LeftButton:
		return GHOSTTY_MOUSE_BUTTON_LEFT;
	case Qt::RightButton:
		return GHOSTTY_MOUSE_BUTTON_RIGHT;
	case Qt::MiddleButton:
		return GHOSTTY_MOUSE_BUTTON_MIDDLE;
	case Qt::XButton1:
		return GHOSTTY_MOUSE_BUTTON_FOUR;
	case Qt::XButton2:
		return GHOSTTY_MOUSE_BUTTON_FIVE;
	default:
		return GHOSTTY_MOUSE_BUTTON_UNKNOWN;
	}
}

Qt::CursorShape cursorShapeFor(int shape)
{
	switch (shape) {
	case GHOSTTY_MOUSE_SHAPE_HELP:
		return Qt::WhatsThisCursor;
	case GHOSTTY_MOUSE_SHAPE_POINTER:
		return Qt::PointingHandCursor;
	case GHOSTTY_MOUSE_SHAPE_PROGRESS:
		return Qt::BusyCursor;
	case GHOSTTY_MOUSE_SHAPE_WAIT:
		return Qt::WaitCursor;
	case GHOSTTY_MOUSE_SHAPE_CELL:
	case GHOSTTY_MOUSE_SHAPE_CROSSHAIR:
		return Qt::CrossCursor;
	case GHOSTTY_MOUSE_SHAPE_TEXT:
	case GHOSTTY_MOUSE_SHAPE_VERTICAL_TEXT:
		return Qt::IBeamCursor;
	case GHOSTTY_MOUSE_SHAPE_ALIAS:
		return Qt::DragLinkCursor;
	case GHOSTTY_MOUSE_SHAPE_COPY:
		return Qt::DragCopyCursor;
	case GHOSTTY_MOUSE_SHAPE_MOVE:
	case GHOSTTY_MOUSE_SHAPE_ALL_SCROLL:
		return Qt::SizeAllCursor;
	case GHOSTTY_MOUSE_SHAPE_NO_DROP:
	case GHOSTTY_MOUSE_SHAPE_NOT_ALLOWED:
		return Qt::ForbiddenCursor;
	case GHOSTTY_MOUSE_SHAPE_GRAB:
		return Qt::OpenHandCursor;
	case GHOSTTY_MOUSE_SHAPE_GRABBING:
		return Qt::ClosedHandCursor;
	case GHOSTTY_MOUSE_SHAPE_COL_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_E_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_W_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_EW_RESIZE:
		return Qt::SizeHorCursor;
	case GHOSTTY_MOUSE_SHAPE_ROW_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_N_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_S_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_NS_RESIZE:
		return Qt::SizeVerCursor;
	case GHOSTTY_MOUSE_SHAPE_NE_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_SW_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_NESW_RESIZE:
		return Qt::SizeBDiagCursor;
	case GHOSTTY_MOUSE_SHAPE_NW_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_SE_RESIZE:
	case GHOSTTY_MOUSE_SHAPE_NWSE_RESIZE:
		return Qt::SizeFDiagCursor;
	default:
		return Qt::ArrowCursor;
	}
}

QByteArray shellFallback()
{
	const QByteArray env = qgetenv("SHELL");
	if (!env.isEmpty() && QFileInfo::exists(QString::fromLocal8Bit(env)))
		return env;
	return QByteArrayLiteral("/bin/bash");
}

} // namespace

GhosttyTerminalView::GhosttyTerminalView(QWidget *parent)
	: QWidget(parent) {
	setFocusPolicy(Qt::StrongFocus);
	setAttribute(Qt::WA_InputMethodEnabled, true);
	setAutoFillBackground(false);
	setMouseTracking(true);

	m_scrollBar = new QScrollBar(Qt::Vertical, this);
	m_scrollBar->setObjectName(QStringLiteral("ghosttyTerminalScrollBar"));
	m_scrollBar->setSingleStep(1);
	m_scrollBar->hide();
	connect(m_scrollBar, &QScrollBar::valueChanged, this,
		&GhosttyTerminalView::handleScrollbarMoved);

	m_updateTimer = new QTimer(this);
	m_updateTimer->setSingleShot(true);
	m_updateTimer->setInterval(16);
	connect(m_updateTimer, &QTimer::timeout, this, [this] { update(); });

	m_childTimer = new QTimer(this);
	m_childTimer->setInterval(500);
	connect(m_childTimer, &QTimer::timeout, this, &GhosttyTerminalView::checkChild);

	m_autoscrollTimer = new QTimer(this);
	m_autoscrollTimer->setInterval(50);
	connect(m_autoscrollTimer, &QTimer::timeout, this,
		&GhosttyTerminalView::autoscrollTick);

	m_hoverTimer = new QTimer(this);
	m_hoverTimer->setSingleShot(true);
	m_hoverTimer->setInterval(130);
	connect(m_hoverTimer, &QTimer::timeout, this, &GhosttyTerminalView::updateHover);
	m_hoverCell = QPoint(-1, -1);

	updateCellMetrics();
}

GhosttyTerminalView::~GhosttyTerminalView()
{
	// 析构期间父面板的 stack 可能已在拆：不要发 runningChanged。
	blockSignals(true);
	stopAutoscroll();
	stopShell();
	delete m_engine;
	m_engine = nullptr;
}

void GhosttyTerminalView::updateCellMetrics()
{
	m_font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	QString family = m_fontFamilyOverride;
	if (family == QLatin1String("svedit-bundled-mono")) {
		const QString bundled = BundledFont::install().chosenFamily;
		if (!bundled.isEmpty())
			family = bundled;
	}
	if (!family.isEmpty())
		m_font.setFamily(family);
	const int base = m_font.pointSize() > 0 ? m_font.pointSize() : 10;
	m_font.setPointSize(m_fontPointOverride > 0 ? m_fontPointOverride
		: qMax(8, base - 1));
	setFont(m_font);
	m_boldFont = m_font;
	m_boldFont.setBold(true);
	m_italicFont = m_font;
	m_italicFont.setItalic(true);
	const QFontMetrics metrics(m_font);
	m_cellW = qMax(1, metrics.horizontalAdvance(QLatin1Char('M')));
	m_cellH = qMax(1, metrics.height());
	m_ascent = metrics.ascent();
}

void GhosttyTerminalView::setTerminalFontSize(int pointSize)
{
	m_fontPointOverride = pointSize > 0 ? pointSize : 0;
	updateCellMetrics();
	syncGridToSize(m_masterFd >= 0);
	updateScrollbar();
	update();
}

void GhosttyTerminalView::setTerminalFontFamily(const QString &family)
{
	m_fontFamilyOverride = family.trimmed();
	updateCellMetrics();
	syncGridToSize(m_masterFd >= 0);
	updateScrollbar();
	update();
}

void GhosttyTerminalView::applyTheme()
{
	const bool darkBase = palette().color(QPalette::Base).lightness() < 128;
	const QVector<QRgb> palette16 = terminalAnsiPalette(darkBase);
	const QColor fg = palette().color(QPalette::Text);
	const QColor bg = palette().color(QPalette::Base);
	updateCellMetrics();
	if (m_engine)
		m_engine->setTheme(palette16, fg.rgb(), bg.rgb());
	syncGridToSize(false);
	update();
}

int GhosttyTerminalView::viewportWidth() const
{
	const int bar = m_scrollBar && m_scrollBar->isVisible() ? m_scrollBarWidth : 0;
	return qMax(1, width() - bar);
}

int GhosttyTerminalView::viewportHeight() const
{
	return qMax(1, height());
}

QString GhosttyTerminalView::effectiveShell() const
{
	if (m_shellOverride.isEmpty())
		return QString::fromLocal8Bit(shellFallback());
	return m_shellOverride;
}

QString GhosttyTerminalView::effectiveDirectory(const QString &directory) const
{
	if (!directory.isEmpty() && QFileInfo(directory).isDir())
		return directory;
	return QDir::homePath();
}

void GhosttyTerminalView::startShell(const QString &directory,
	const QMap<QString, QString> &extraEnv)
{
	if (running()) {
		m_lastEnv = extraEnv.isEmpty() ? m_lastEnv : extraEnv;
		if (!directory.isEmpty() && QFileInfo(directory).isDir()) {
			QByteArray quoted = QDir::toNativeSeparators(directory).toUtf8();
			quoted.replace("'", "'\\''");
			sendBytes("cd '" + quoted + "'\r");
			m_lastDirectory = directory;
		}
		setFocus();
		return;
	}
	startPty(directory, extraEnv);
}

void GhosttyTerminalView::startPty(const QString &directory,
	const QMap<QString, QString> &extraEnv)
{
	updateCellMetrics();
	const int cols = qMax(2, viewportWidth() / m_cellW);
	const int rows = qMax(2, viewportHeight() / m_cellH);

	delete m_engine;
	m_engine = new GhosttyTerminalEngine(cols, rows);
	m_engine->setWriteHook([this](const QByteArray &bytes) { sendBytes(bytes); });
	// 新 shell 起来后旧的标题与目录都不作数，先清掉再等程序自己上报。
	m_title.clear();
	m_workingDirectory.clear();
	m_engine->setTitleHook([this](const QString &raw) {
		const QString title = normalizedTitle(raw);
		if (title == m_title)
			return;
		m_title = title;
		emit titleChanged(title);
	});
	m_engine->setPwdHook([this](const QString &raw) {
		const QString directory = localDirectoryFromPwd(raw);
		if (directory == m_workingDirectory)
			return;
		m_workingDirectory = directory;
		emit workingDirectoryChanged(directory);
	});
	applyTheme();
	if (!m_engine->isValid()) {
		delete m_engine;
		m_engine = nullptr;
		return;
	}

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

	struct winsize size {};
	size.ws_col = static_cast<unsigned short>(m_engine->cols());
	size.ws_row = static_cast<unsigned short>(m_engine->rows());
	// fork 之前把 argv/envp 全部编码好：子进程只 execve，不分配内存（见 TerminalSpawn.h）。
	const TerminalSpawn spawn = TerminalSpawn::prepare(shell, dir, environment);
	int master = -1;
	const pid_t pid = forkpty(&master, nullptr, nullptr, &size);
	if (pid < 0) {
		m_engine->feed(QStringLiteral("\r\n[无法启动终端：%1]\r\n")
			.arg(QString::fromLocal8Bit(std::strerror(errno))).toUtf8());
		update();
		return;
	}
	if (pid == 0)
		spawn.exec();

	m_masterFd = master;
	fcntl(m_masterFd, F_SETFL, fcntl(m_masterFd, F_GETFL, 0) | O_NONBLOCK);
	m_childPid = pid;
	m_engine->feed(QStringLiteral("$ %1  （%2）\r\n")
		.arg(shell, QDir::toNativeSeparators(dir)).toUtf8());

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
	QTimer::singleShot(0, this, [this] { drainOutput(); });
	QTimer::singleShot(120, this, [this] { drainOutput(); });
	updateCursorShape();
	updateScrollbar();
	update();
	setFocus();
	emit runningChanged(true);
}

void GhosttyTerminalView::stopShell()
{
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
			const pid_t done = ::waitpid(static_cast<pid_t>(m_childPid), &status,
				WNOHANG);
			if (done == static_cast<pid_t>(m_childPid) || done < 0)
				break;
			usleep(10 * 1000);
		}
		m_childPid = -1;
	}
	m_writeBuffer.clear();
	updateScrollbar();
	update();
	emit runningChanged(false);
}

void GhosttyTerminalView::sendBytes(const QByteArray &bytes)
{
	if (m_masterFd < 0 || bytes.isEmpty())
		return;
	m_writeBuffer += bytes;
	const ssize_t written = ::write(m_masterFd, m_writeBuffer.constData(),
		static_cast<size_t>(m_writeBuffer.size()));
	if (written > 0)
		m_writeBuffer.remove(0, static_cast<int>(written));
	if (!m_writeBuffer.isEmpty() && m_writeNotifier)
		m_writeNotifier->setEnabled(true);
}

void GhosttyTerminalView::drainOutput()
{
	if (m_masterFd < 0)
		return;
	QByteArray chunk;
	char buffer[8192];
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
	if (m_engine)
		m_engine->feed(chunk);
	// 输出会改写当前行，旧 hover 命中立即失效。
	clearHover();
	updateCursorShape();
	updateScrollbar();
	scheduleUpdate();
}

void GhosttyTerminalView::checkChild()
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
	if (m_engine) {
		m_engine->feed(QStringLiteral("\r\n[进程已退出，退出码 %1]\r\n")
			.arg(code).toUtf8());
	}
	updateScrollbar();
	update();
}

void GhosttyTerminalView::scheduleUpdate()
{
	if (m_updateTimer && !m_updateTimer->isActive())
		m_updateTimer->start();
}

void GhosttyTerminalView::syncGridToSize(bool notifyPty)
{
	if (!m_engine)
		return;
	const int cols = qMax(2, viewportWidth() / m_cellW);
	const int rows = qMax(2, viewportHeight() / m_cellH);
	m_engine->resize(cols, rows, m_cellW, m_cellH);
	if (notifyPty && m_masterFd >= 0) {
		struct winsize size {};
		size.ws_col = static_cast<unsigned short>(cols);
		size.ws_row = static_cast<unsigned short>(rows);
		ioctl(m_masterFd, TIOCSWINSZ, &size);
	}
}

void GhosttyTerminalView::updateScrollbar()
{
	if (!m_scrollBar || !m_engine)
		return;
	const auto bar = m_engine->scrollbar();
	const bool needed = bar.total > bar.len;
	const bool wasVisible = m_scrollBar->isVisible();
	m_updatingScrollbar = true;
	m_scrollBar->setVisible(needed);
	if (needed) {
		m_scrollBar->setRange(0, static_cast<int>(bar.total - bar.len));
		m_scrollBar->setPageStep(static_cast<int>(qMax<quint64>(1, bar.len)));
		m_scrollBar->setValue(static_cast<int>(bar.offset));
	}
	m_updatingScrollbar = false;
	if (wasVisible != needed) {
		m_scrollBarWidth = qMax(10, m_scrollBar->sizeHint().width());
		m_scrollBar->setGeometry(width() - m_scrollBarWidth, 0, m_scrollBarWidth,
			height());
		syncGridToSize(false);
		scheduleUpdate();
	}
}

void GhosttyTerminalView::handleScrollbarMoved(int value)
{
	if (m_updatingScrollbar || !m_engine)
		return;
	const auto bar = m_engine->scrollbar();
	if (static_cast<quint64>(value) + bar.len >= bar.total) {
		m_engine->scrollToBottom();
	} else {
		m_engine->scrollToRow(static_cast<quint64>(qMax(0, value)));
	}
	scheduleUpdate();
}

void GhosttyTerminalView::scrollBySteps(int steps)
{
	if (!m_engine || steps == 0)
		return;
	clearHover();
	m_engine->scrollRows(-static_cast<qint64>(steps) * kScrollRowsPerWheelStep);
	const auto bar = m_engine->scrollbar();
	if (bar.offset + bar.len >= bar.total)
		m_engine->scrollToBottom();
	updateScrollbar();
	scheduleUpdate();
}

void GhosttyTerminalView::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	clearHover();
	if (m_scrollBar) {
		m_scrollBarWidth = qMax(10, m_scrollBar->sizeHint().width());
		m_scrollBar->setGeometry(width() - m_scrollBarWidth, 0, m_scrollBarWidth,
			height());
	}
	syncGridToSize(true);
	scheduleUpdate();
}

void GhosttyTerminalView::paintEvent(QPaintEvent *)
{
	QPainter painter(this);
	const QColor defaultBg = palette().color(QPalette::Base);
	painter.fillRect(rect(), defaultBg);
	if (!m_engine) {
		painter.setPen(palette().color(QPalette::PlaceholderText));
		painter.drawText(rect().adjusted(m_cellW, m_cellH, -m_cellW, -m_cellH),
			Qt::AlignCenter | Qt::TextWordWrap,
			QStringLiteral("点工具栏“终端”或文件树右键“在终端中打开”启动完整终端"));
		return;
	}
	const GhosttyTerminalEngine::Frame frame = m_engine->frame();
	const QColor defaultFg = palette().color(QPalette::Text);
	const QColor selectionColor = palette().color(QPalette::Highlight);
	const int visibleRows = qMin(frame.rows, static_cast<int>(frame.lines.size()));
	for (int y = 0; y < visibleRows; ++y) {
		const auto &line = frame.lines.at(y);
		const int cols = qMin(frame.cols, static_cast<int>(line.size()));
		for (int x = 0; x < cols; ++x) {
			const auto &cell = line.at(x);
			if (cell.spacer)
				continue;
			const int cellWidth = cell.wide ? m_cellW * 2 : m_cellW;
			const QRect rect(x * m_cellW, y * m_cellH, cellWidth, m_cellH);
			QColor fg = cell.fg.isValid() ? cell.fg : defaultFg;
			if (cell.hasBg)
				painter.fillRect(rect, cell.bg);
			if (cell.selected) {
				QColor tint = selectionColor;
				tint.setAlpha(60);
				painter.fillRect(rect, tint);
			}
			if (!cell.text.isEmpty()) {
				painter.setFont(cell.bold ? m_boldFont
					: (cell.italic ? m_italicFont : m_font));
				painter.setPen(fg);
				painter.drawText(QPointF(x * m_cellW, y * m_cellH + m_ascent),
					cell.text);
				if (cell.underline) {
					const int underlineY = y * m_cellH + m_ascent + 1;
					painter.drawLine(QPointF(x * m_cellW, underlineY),
						QPointF(x * m_cellW + cellWidth - 1, underlineY));
				}
			}
		}
	}

	// 光标：有焦点时才画；块光标把该格文字用背景色重绘。
	if (hasFocus() && frame.cursor.visible && frame.cursor.y >= 0
		&& frame.cursor.y < visibleRows) {
		const int cursorX = qBound(0, frame.cursor.x, frame.cols - 1);
		const QRect rect(cursorX * m_cellW, frame.cursor.y * m_cellH, m_cellW,
			m_cellH);
		switch (frame.cursor.style) {
		case 0: // bar
			painter.fillRect(QRect(rect.left(), rect.top() + 2, 2,
				qMax(1, rect.height() - 4)), frame.cursorColor);
			break;
		case 2: // underline
			painter.fillRect(QRect(rect.left(), rect.bottom() - 2, rect.width(), 2),
				frame.cursorColor);
			break;
		case 3: { // hollow block
			QPen pen(frame.cursorColor);
			pen.setWidth(1);
			painter.setPen(pen);
			painter.drawRect(rect.adjusted(0, 0, -1, -1));
			break;
		}
		default: { // block
			painter.fillRect(rect, frame.cursorColor);
			if (cursorX < frame.lines.at(frame.cursor.y).size()) {
				const auto &cell = frame.lines.at(frame.cursor.y).at(cursorX);
				if (!cell.text.isEmpty() && !cell.wide) {
					painter.setFont(cell.bold ? m_boldFont
						: (cell.italic ? m_italicFont : m_font));
					painter.setPen(defaultBg);
					painter.drawText(QPointF(rect.left(),
						rect.top() + m_ascent), cell.text);
				}
			}
			break;
		}
		}
	}

	// 悬停路径的 1px 下划线：主题 link 色，不写死色值。
	if (m_hoverHit.isValid() && frame.cols > 0 && m_hoverCell.y() >= 0
		&& m_hoverCell.y() < visibleRows) {
		const int startX = qBound(0, m_hoverHit.cellStart, frame.cols - 1);
		const int endX = qBound(startX, m_hoverHit.cellEnd, frame.cols - 1);
		QPen pen(palette().color(QPalette::Link));
		pen.setWidth(1);
		painter.setPen(pen);
		const int underlineY = m_hoverCell.y() * m_cellH + m_cellH - 2;
		painter.drawLine(QPointF(startX * m_cellW, underlineY),
			QPointF((endX + 1) * m_cellW - 1, underlineY));
	}
}

void GhosttyTerminalView::syncCtrlHeld(Qt::KeyboardModifiers modifiers)
{
	const bool ctrl = modifiers.testFlag(Qt::ControlModifier);
	if (ctrl == m_ctrlHeld)
		return;
	m_ctrlHeld = ctrl;
	updateCursorShape();
}

void GhosttyTerminalView::keyPressEvent(QKeyEvent *event)
{
	// 路径点击需要 Ctrl，悬停手形也跟着 Ctrl；键事件先同步状态再照常送 pty。
	syncCtrlHeld(event->modifiers());
	if (!m_engine || !running()) {
		QWidget::keyPressEvent(event);
		return;
	}
	if (event->modifiers().testFlag(Qt::ControlModifier)
		&& event->modifiers().testFlag(Qt::ShiftModifier)) {
		if (event->key() == Qt::Key_V) {
			pasteClipboard();
			return;
		}
		if (event->key() == Qt::Key_C) {
			copySelection();
			return;
		}
		if (event->key() == Qt::Key_A) {
			if (m_engine)
				m_engine->selectAll();
			update();
			return;
		}
	}
	if (event->modifiers().testFlag(Qt::ShiftModifier)
		&& event->key() == Qt::Key_PageUp) {
		scrollBySteps(5);
		return;
	}
	if (event->modifiers().testFlag(Qt::ShiftModifier)
		&& event->key() == Qt::Key_PageDown) {
		scrollBySteps(-5);
		return;
	}
	const QByteArray bytes = m_engine->encodeKey(event->key(), event->modifiers(),
		event->text(), event->isAutoRepeat());
	if (!bytes.isEmpty())
		sendBytes(bytes);
	event->accept();
}

void GhosttyTerminalView::keyReleaseEvent(QKeyEvent *event)
{
	syncCtrlHeld(event->modifiers());
	QWidget::keyReleaseEvent(event);
}

void GhosttyTerminalView::inputMethodEvent(QInputMethodEvent *event)
{
	if (!event->commitString().isEmpty() && running()) {
		sendBytes(event->commitString().toUtf8());
		event->accept();
		return;
	}
	QWidget::inputMethodEvent(event);
}

void GhosttyTerminalView::wheelEvent(QWheelEvent *event)
{
	int delta = event->angleDelta().y();
	if (delta == 0)
		delta = event->pixelDelta().y();
	if (delta == 0)
		return;
	if (shouldForwardMouse(event->modifiers())) {
		const QPoint pos = event->position().toPoint();
		const Qt::MouseButton button = delta > 0 ? Qt::XButton1 : Qt::XButton2;
		sendMouseEvent(GHOSTTY_MOUSE_ACTION_PRESS, button, pos,
			event->modifiers(), false, false);
		sendMouseEvent(GHOSTTY_MOUSE_ACTION_RELEASE, button, pos,
			event->modifiers(), false, false);
		event->accept();
		return;
	}
	int steps = delta / 120;
	if (steps == 0)
		steps = delta > 0 ? 1 : -1;
	scrollBySteps(steps);
	event->accept();
}

QPoint GhosttyTerminalView::cellAt(const QPoint &pos) const
{
	const int cols = m_engine ? qMax(0, m_engine->cols() - 1) : 0;
	const int rows = m_engine ? qMax(0, m_engine->rows() - 1) : 0;
	return QPoint(qBound(0, pos.x() / qMax(1, m_cellW), cols),
		qBound(0, pos.y() / qMax(1, m_cellH), rows));
}

bool GhosttyTerminalView::shouldForwardMouse(Qt::KeyboardModifiers mods) const
{
	// Shift 强制本地选择（真终端同款逃生口），其余情况应用开了上报就转发。
	return m_engine && m_engine->mouseTracking()
		&& !mods.testFlag(Qt::ShiftModifier);
}

void GhosttyTerminalView::sendMouseEvent(int action, Qt::MouseButton button,
	const QPoint &pos, Qt::KeyboardModifiers mods, bool anyButtonPressed,
	bool clearButton)
{
	if (!m_engine)
		return;
	const QByteArray bytes = m_engine->encodeMouse(
		static_cast<GhosttyMouseAction>(action), ghosttyMouseButtonFor(button),
		pos.x(), pos.y(), mods, anyButtonPressed, clearButton,
		viewportWidth(), viewportHeight(), m_cellW, m_cellH);
	if (!bytes.isEmpty())
		sendBytes(bytes);
}

void GhosttyTerminalView::updateSelectionTo(const QPoint &pos)
{
	if (!m_engine)
		return;
	m_lastMousePos = pos;
	const QPoint cell = cellAt(pos);
	m_lastDragCell = cell;
	m_dragged = true;
	const quint32 endScreenY = static_cast<quint32>(m_engine->scrollbar().offset)
		+ static_cast<quint32>(cell.y());
	m_engine->selectScreenRange(m_anchorX, m_anchorScreenY, cell.x(), endScreenY,
		m_rectangleSelection);
	update();
}

void GhosttyTerminalView::updateAutoscroll(const QPoint &pos)
{
	int direction = 0;
	if (pos.y() < 0)
		direction = -1;
	else if (pos.y() >= height())
		direction = 1;
	if (direction == 0) {
		stopAutoscroll();
		return;
	}
	m_autoscrollDir = direction;
	if (m_autoscrollTimer && !m_autoscrollTimer->isActive())
		m_autoscrollTimer->start();
}

void GhosttyTerminalView::stopAutoscroll()
{
	m_autoscrollDir = 0;
	if (m_autoscrollTimer)
		m_autoscrollTimer->stop();
}

void GhosttyTerminalView::updateCursorShape()
{
	Qt::CursorShape shape = Qt::ArrowCursor;
	if (m_selecting) {
		shape = Qt::IBeamCursor;
	} else if (m_hoverHit.isValid() && m_ctrlHeld) {
		// 普通点击不打开路径，未按 Ctrl 时保持终端请求的形状，避免误导成可点。
		shape = Qt::PointingHandCursor;
	} else if (m_engine) {
		shape = cursorShapeFor(m_engine->mouseShape());
	}
	if (cursor().shape() != shape)
		setCursor(shape);
}

void GhosttyTerminalView::autoscrollTick()
{
	if (!m_selecting || !m_engine || m_autoscrollDir == 0) {
		stopAutoscroll();
		return;
	}
	const auto before = m_engine->scrollbar();
	m_engine->scrollRows(m_autoscrollDir < 0 ? -2 : 2);
	const auto after = m_engine->scrollbar();
	updateScrollbar();
	const int edgeY = m_autoscrollDir < 0 ? 0 : qMax(0, m_engine->rows() - 1);
	const quint32 endScreenY = static_cast<quint32>(after.offset)
		+ static_cast<quint32>(edgeY);
	m_engine->selectScreenRange(m_anchorX, m_anchorScreenY,
		m_lastDragCell.x(), endScreenY, m_rectangleSelection);
	update();
	if (before.offset == after.offset)
		stopAutoscroll(); // 已到顶/底
}

void GhosttyTerminalView::pasteClipboard()
{
	if (!running())
		return;
	const QString text = QApplication::clipboard()->text();
	if (text.isEmpty())
		return;
	QByteArray bytes = text.toUtf8();
	bytes.replace("\r\n", "\r");
	bytes.replace('\n', '\r');
	sendBytes(bytes);
}

void GhosttyTerminalView::copySelection()
{
	if (!m_engine)
		return;
	const QString text = m_engine->selectionText();
	if (!text.isEmpty())
		QApplication::clipboard()->setText(text);
}

void GhosttyTerminalView::publishPrimarySelection()
{
	if (!m_engine)
		return;
	const QString text = m_engine->selectionText();
	// 选中即取得 X11 PRIMARY；Ctrl+Shift+C 仍单独写 CLIPBOARD。
	if (!text.isEmpty())
		QApplication::clipboard()->setText(text, QClipboard::Selection);
}

void GhosttyTerminalView::setPathContext(std::function<QString()> cwd,
	std::function<QString()> projectRoot)
{
	m_cwdProvider = std::move(cwd);
	m_projectRootProvider = std::move(projectRoot);
}

bool GhosttyTerminalView::pathInsideRoot(const QString &root, const QString &path)
{
	const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
	const QString canonicalPath = QFileInfo(path).canonicalFilePath();
	if (canonicalRoot.isEmpty() || canonicalPath.isEmpty())
		return false;
	return canonicalPath == canonicalRoot
		|| canonicalPath.startsWith(canonicalRoot + QLatin1Char('/'));
}

TerminalPathHit GhosttyTerminalView::cellPathHitAt(const QPoint &pos) const
{
	if (!m_engine)
		return TerminalPathHit();
	const QPoint cell = cellAt(pos);
	const GhosttyTerminalEngine::LineSnapshot line = m_engine->viewportLine(
		cell.y());
	int x = cell.x();
	// 落在宽字符占位格上时回退到 leading cell。
	while (x > 0 && x < line.spacers.size() && line.spacers.at(x))
		--x;
	const QString cwd = m_cwdProvider ? m_cwdProvider() : QString();
	const QString root = m_projectRootProvider ? m_projectRootProvider() : QString();
	TerminalPathHit hit = detectTerminalPath(line.cells, line.hyperlinks, x, cwd,
		root);
	if (hit.isValid())
		return hit;
	// 窄启发：裸文件名可能来自 `ls <目录>` 的输出。向上找最近一条 ls 命令回显，
	// 只用它给出的目录作为额外基准（cwd 已优先尝试过）。
	const QString cellText = line.cells.value(x);
	if (cellText.isEmpty() || cellText.trimmed().isEmpty())
		return hit;
	QStringList bases;
	const int oldestRow = qMax(0, cell.y() - 30);
	for (int y = cell.y() - 1; y >= oldestRow; --y) {
		const GhosttyTerminalEngine::LineSnapshot above = m_engine->viewportLine(y);
		QString text;
		for (int col = 0; col < above.cells.size(); ++col) {
			if (above.spacers.value(col))
				continue;
			const QString &cell = above.cells.at(col);
			text += cell.isEmpty() ? QStringLiteral(" ") : cell;
		}
		bases = terminalPathCommandBases(text, cwd);
		if (!bases.isEmpty())
			break;
	}
	if (bases.isEmpty())
		return hit;
	return detectTerminalPath(line.cells, line.hyperlinks, x, cwd, root, bases);
}

TerminalPathHit GhosttyTerminalView::pathHitAt(const QPoint &pos) const
{
	// 有选区且选区整体是一条路径时优先打开选区。
	if (m_engine && m_engine->hasSelection()) {
		const TerminalPathHit selected = detectTerminalPathInText(
			m_engine->selectionText(),
			m_cwdProvider ? m_cwdProvider() : QString(),
			m_projectRootProvider ? m_projectRootProvider() : QString());
		if (selected.isValid())
			return selected;
	}
	return cellPathHitAt(pos);
}

void GhosttyTerminalView::scheduleHover(const QPoint &pos)
{
	if (!m_engine || !m_hoverTimer)
		return;
	const QPoint cell = cellAt(pos);
	if (cell == m_hoverCell && m_hoverTimer->isActive())
		return;
	m_hoverCell = cell;
	if (m_hoverHit.isValid()) {
		m_hoverHit = TerminalPathHit();
		updateCursorShape();
		update();
	}
	m_hoverTimer->start();
}

void GhosttyTerminalView::updateHover()
{
	if (!m_engine || m_hoverCell.x() < 0 || m_hoverCell.y() < 0)
		return;
	const QPoint pos(m_hoverCell.x() * m_cellW + m_cellW / 2,
		m_hoverCell.y() * m_cellH + m_cellH / 2);
	m_hoverHit = pathHitAt(pos);
	updateCursorShape();
	update();
}

void GhosttyTerminalView::clearHover()
{
	const bool had = m_hoverHit.isValid()
		|| (m_hoverTimer && m_hoverTimer->isActive());
	if (m_hoverTimer)
		m_hoverTimer->stop();
	m_hoverHit = TerminalPathHit();
	m_hoverCell = QPoint(-1, -1);
	if (!had)
		return;
	updateCursorShape();
	update();
}

void GhosttyTerminalView::activateHit(const TerminalPathHit &hit)
{
	if (!hit.isValid())
		return;
	clearHover();
	emit pathActivated(hit.absolute, hit.line, hit.column,
		hit.kind == TerminalPathKind::Directory);
}

void GhosttyTerminalView::mousePressEvent(QMouseEvent *event)
{
	setFocus(Qt::MouseFocusReason);
	// 路径点击优先于鼠标上报：应用开了 mouse tracking 时 Ctrl+点击仍归宿主。
	if (event->button() == Qt::LeftButton
		&& event->modifiers().testFlag(Qt::ControlModifier)
		&& !event->modifiers().testFlag(Qt::ShiftModifier)) {
		const TerminalPathHit hit = pathHitAt(event->pos());
		if (hit.isValid()) {
			activateHit(hit);
			event->accept();
			return;
		}
	}
	clearHover();
	const bool forward = shouldForwardMouse(event->modifiers());
	if (forward && event->button() != Qt::NoButton) {
		sendMouseEvent(GHOSTTY_MOUSE_ACTION_PRESS, event->button(),
			event->pos(), event->modifiers(), true, false);
		m_forwardPress = true;
		event->accept();
		return;
	}
	if (event->button() == Qt::LeftButton && m_engine) {
		const QPoint cell = cellAt(event->pos());
		m_anchorX = cell.x();
		m_anchorScreenY = static_cast<quint32>(m_engine->scrollbar().offset)
			+ static_cast<quint32>(cell.y());
		m_rectangleSelection = event->modifiers().testFlag(Qt::ControlModifier)
			&& event->modifiers().testFlag(Qt::ShiftModifier);
		m_selecting = true;
		m_dragged = false;
		m_lastMousePos = event->pos();
		m_lastDragCell = cell;
		m_engine->selectScreenRange(m_anchorX, m_anchorScreenY, m_anchorX,
			m_anchorScreenY, m_rectangleSelection);
		updateCursorShape();
		update();
	} else if (event->button() == Qt::MiddleButton) {
		QClipboard *clipboard = QApplication::clipboard();
		QString text = clipboard->text(QClipboard::Selection);
		// X11 优先 PRIMARY；没有选区支持的平台（含 offscreen）退回普通剪贴板。
		if (text.isEmpty())
			text = clipboard->text(QClipboard::Clipboard);
		if (running() && !text.isEmpty()) {
			QByteArray bytes = text.toUtf8();
			bytes.replace("\r\n", "\r");
			bytes.replace('\n', '\r');
			sendBytes(bytes);
		}
	}
	event->accept();
}

void GhosttyTerminalView::mouseMoveEvent(QMouseEvent *event)
{
	syncCtrlHeld(event->modifiers());
	if (m_selecting || event->buttons() != Qt::NoButton) {
		clearHover();
	} else {
		scheduleHover(event->pos());
	}
	if (shouldForwardMouse(event->modifiers())) {
		const Qt::MouseButtons buttons = event->buttons();
		Qt::MouseButton held = Qt::NoButton;
		if (buttons & Qt::LeftButton)
			held = Qt::LeftButton;
		else if (buttons & Qt::RightButton)
			held = Qt::RightButton;
		else if (buttons & Qt::MiddleButton)
			held = Qt::MiddleButton;
		sendMouseEvent(GHOSTTY_MOUSE_ACTION_MOTION, held, event->pos(),
			event->modifiers(), buttons != Qt::NoButton, held == Qt::NoButton);
		event->accept();
		return;
	}
	if (m_selecting && m_engine && (event->buttons() & Qt::LeftButton)) {
		updateSelectionTo(event->pos());
		updateAutoscroll(event->pos());
		event->accept();
		return;
	}
	QWidget::mouseMoveEvent(event);
}

void GhosttyTerminalView::mouseReleaseEvent(QMouseEvent *event)
{
	if (m_forwardPress) {
		sendMouseEvent(GHOSTTY_MOUSE_ACTION_RELEASE, event->button(),
			event->pos(), event->modifiers(), false, false);
		m_forwardPress = false;
		event->accept();
		return;
	}
	if (m_selecting) {
		m_selecting = false;
		stopAutoscroll();
		if (!m_dragged && m_engine) {
			m_engine->clearSelection();
			update();
		} else {
			// 拖选/矩形选结束后让 X11 PRIMARY 指向终端里刚选中的文本。
			publishPrimarySelection();
		}
		m_rectangleSelection = false;
		updateCursorShape();
		event->accept();
		return;
	}
	QWidget::mouseReleaseEvent(event);
}

void GhosttyTerminalView::mouseDoubleClickEvent(QMouseEvent *event)
{
	// Ctrl+双击的第一击已经打开路径，第二击不再选词。
	if (event->button() == Qt::LeftButton
		&& event->modifiers().testFlag(Qt::ControlModifier)
		&& !event->modifiers().testFlag(Qt::ShiftModifier)) {
		event->accept();
		return;
	}
	const bool forward = shouldForwardMouse(event->modifiers());
	if (forward && event->button() == Qt::LeftButton) {
		sendMouseEvent(GHOSTTY_MOUSE_ACTION_PRESS, event->button(),
			event->pos(), event->modifiers(), true, false);
		m_forwardPress = true;
		event->accept();
		return;
	}
	if (event->button() == Qt::LeftButton && m_engine) {
		m_selecting = false;
		stopAutoscroll();
		const QPoint cell = cellAt(event->pos());
		m_engine->selectWordAt(cell.x(), cell.y());
		publishPrimarySelection();
		updateCursorShape();
		update();
		event->accept();
		return;
	}
	QWidget::mouseDoubleClickEvent(event);
}

QMenu *GhosttyTerminalView::createContextMenu(const QPoint &widgetPos)
{
	auto *menu = new QMenu(this);
	const TerminalPathHit hit = pathHitAt(widgetPos);
	if (hit.isValid()) {
		QAction *open = menu->addAction(hit.kind == TerminalPathKind::Directory
			? QStringLiteral("在文件树中定位")
			: QStringLiteral("在编辑器中打开"));
		open->setData(QStringLiteral("terminal-path-open"));
		open->setToolTip(hit.absolute);
		QAction *copyPath = menu->addAction(QStringLiteral("复制路径"));
		copyPath->setData(QStringLiteral("terminal-path-copy"));
		copyPath->setToolTip(hit.absolute);
		connect(open, &QAction::triggered, this,
			[this, hit] { activateHit(hit); });
		connect(copyPath, &QAction::triggered, this, [hit] {
			QApplication::clipboard()->setText(hit.raw);
		});
		menu->addSeparator();
	}
	QAction *copy = menu->addAction(QStringLiteral("复制"));
	copy->setEnabled(m_engine && m_engine->hasSelection());
	QAction *paste = menu->addAction(QStringLiteral("粘贴"));
	paste->setEnabled(running());
	menu->addSeparator();
	QAction *selectAll = menu->addAction(QStringLiteral("全选"));
	QAction *hint = menu->addAction(
		QStringLiteral("Ctrl+Shift 拖拽 = 矩形选择；应用占用鼠标时 Shift 强制本地选择"));
	hint->setEnabled(false);
	selectAll->setEnabled(m_engine && m_engine->cols() > 0);
	QAction *settings = menu->addAction(QStringLiteral("终端设置…"));
	settings->setData(QStringLiteral("terminal-settings"));
	connect(copy, &QAction::triggered, this, &GhosttyTerminalView::copySelection);
	connect(paste, &QAction::triggered, this, &GhosttyTerminalView::pasteClipboard);
	connect(settings, &QAction::triggered, this, &GhosttyTerminalView::settingsRequested);
	connect(selectAll, &QAction::triggered, this, [this] {
		if (!m_engine)
			return;
		m_engine->selectAll();
		publishPrimarySelection();
		update();
	});
	return menu;
}

void GhosttyTerminalView::contextMenuEvent(QContextMenuEvent *event)
{
	// 应用开启了鼠标上报时右键属于它；Shift+右键才弹本地菜单。
	if (shouldForwardMouse(event->modifiers())) {
		event->accept();
		return;
	}
	QMenu *menu = createContextMenu(event->pos());
	menu->exec(event->globalPos());
	menu->deleteLater();
	event->accept();
}

void GhosttyTerminalView::leaveEvent(QEvent *event)
{
	clearHover();
	QWidget::leaveEvent(event);
}

void GhosttyTerminalView::focusInEvent(QFocusEvent *event)
{
	QWidget::focusInEvent(event);
	update();
}

void GhosttyTerminalView::focusOutEvent(QFocusEvent *event)
{
	// 失焦后收不到按键释放，Ctrl 状态按松开处理，避免回来时手形卡住。
	syncCtrlHeld(Qt::NoModifier);
	QWidget::focusOutEvent(event);
	update();
}

bool GhosttyTerminalView::focusNextPrevChild(bool)
{
	// Tab/Shift+Tab 属于 shell（补全/反向补全），不切焦点。
	return false;
}

QString GhosttyTerminalView::plainText() const
{
	return m_engine ? m_engine->plainText() : QString();
}

QString GhosttyTerminalView::sanitizedTitle(const QString &raw)
{
	// 标题是任何程序都能写的字符串：控制字符换空格、折叠空白、限长，免得撑破胶囊。
	QString text;
	text.reserve(raw.size());
	for (const QChar ch : raw) {
		const ushort code = ch.unicode();
		if (code < 0x20 || (code >= 0x7f && code <= 0x9f))
			text.append(QLatin1Char(' '));
		else
			text.append(ch);
	}
	return text.simplified().left(200);
}

QString GhosttyTerminalView::normalizedTitle(const QString &raw)
{
	const QString title = sanitizedTitle(raw);
	// bash 的默认标题是 `\u@\h: \w`（deepin 默认就开了）。本机上 user@host 纯属冗余，
	// 还会把真正有用的路径挤掉（120px 胶囊只显示得出 “demo@demo-deepi…”）。
	static const QRegularExpression promptTitle(
		QStringLiteral("^([^@\\s]+)@([^:\\s]+):\\s*(.+)$"));
	const QRegularExpressionMatch match = promptTitle.match(title);
	if (!match.hasMatch())
		return title;
	const QString host = match.captured(2);
	const QString rest = match.captured(3).trimmed();
	if (rest.isEmpty())
		return title;
	// 本机：只留路径；远端（ssh）：留 “host: 路径”，还能看出在哪台机器上。
	return isLocalHostName(host) ? rest
		: QStringLiteral("%1: %2").arg(host, rest);
}

QString GhosttyTerminalView::localDirectoryFromPwd(const QString &raw)
{
	const QString value = raw.trimmed();
	if (value.isEmpty())
		return QString();
	QString bare = value;
	if (bare.startsWith(QLatin1String("CurrentDir="), Qt::CaseInsensitive))
		bare = bare.mid(11);
	if (bare.startsWith(QLatin1String("file://"), Qt::CaseInsensitive)) {
		const QUrl url(bare);
		if (!url.isValid()
			|| url.scheme().compare(QLatin1String("file"), Qt::CaseInsensitive) != 0)
			return QString();
		const QString host = url.host();
		if (!isLocalHostName(host)) {
			// ssh/容器里远端 shell 报的目录在本机不存在，不能拿它开文件。
			return QString();
		}
		// 不用 toLocalFile()：带 host 的 file:// 在 Qt 里会变成 UNC 形式（//host/path）。
		const QString path = url.path(QUrl::FullyDecoded);
		return path.startsWith(QLatin1Char('/')) ? path : QString();
	}
	// OSC 9 / OSC 1337 的裸路径形态。
	return bare.startsWith(QLatin1Char('/')) ? bare : QString();
}

} // namespace svedit