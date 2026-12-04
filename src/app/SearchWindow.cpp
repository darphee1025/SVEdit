#include "app/SearchWindow.h"

#include "search/SearchPanel.h"

#include <QApplication>
#include <QCloseEvent>
#include <QGuiApplication>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QShortcut>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit {

namespace {

int clampInt(int value, int minimum, int maximum) {
	if (maximum < minimum)
		return std::max(1, maximum);
	return std::clamp(value, minimum, maximum);
}

constexpr int kMinWidth = 420;
constexpr int kDefaultWidth = 480;
constexpr int kMaxWidth = 1000;
constexpr int kMinHeight = 240;
/// 旧版本的固定默认宽度：未手动调整过的窗口沿用到新的紧凑默认宽度。
constexpr int kLegacyDefaultWidth = 680;

} // namespace

SearchWindow::SearchWindow(QWidget *parent)
	: QWidget(parent, Qt::Window | Qt::WindowStaysOnTopHint) {
	setObjectName(QStringLiteral("searchWindow"));
	setWindowTitle(QStringLiteral("查找 / 替换 — SVEdit"));
	setAttribute(Qt::WA_QuitOnClose, false);

	m_panel = new SearchPanel(this);
	connect(m_panel, &SearchPanel::preferredSizeChanged, this,
		&SearchWindow::fitToContent);
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(2, 2, 2, 2);
	layout->setSpacing(0);
	layout->addWidget(m_panel);

	setMinimumSize(kMinWidth, kMinHeight);
	auto *escape = new QShortcut(QKeySequence(Qt::Key_Escape), this);
	escape->setContext(Qt::WindowShortcut);
	connect(escape, &QShortcut::activated, this, [this] {
		close();
		if (parentWidget())
			parentWidget()->activateWindow();
	});
	m_panel->installEventFilter(this);
	hide();
}

void SearchWindow::showSearchPanel() {
	if (!m_defaultApplied && !m_hasUserGeometry) {
		m_suppressGeometryNotification = true;
		applyDefaultGeometry();
		m_suppressGeometryNotification = false;
	}
	show();
	raise();
	activateWindow();
	enforceOnScreen();
	fitToContent();
	if (m_panel)
		m_panel->focusSearchField();
}

bool SearchWindow::restoreSavedGeometry(const QByteArray &savedGeometry) {
	if (savedGeometry.isEmpty())
		return false;
	m_suppressGeometryNotification = true;
	const bool restored = restoreGeometry(savedGeometry);
	if (restored) {
		setWindowState(Qt::WindowNoState);
		m_defaultApplied = true;
		m_hasUserGeometry = true;
		enforceOnScreen();
	}
	m_suppressGeometryNotification = false;
	if (restored && width() == kLegacyDefaultWidth) {
		const int target = clampInt(m_panel ? m_panel->sizeHint().width() : kDefaultWidth,
			kMinWidth, kMaxWidth);
		const QPoint center = geometry().center();
		resize(target, height());
		QRect moved = geometry();
		moved.moveCenter(center);
		move(moved.topLeft());
		enforceOnScreen();
	}
	return restored;
}

void SearchWindow::applyDefaultGeometry() {
	const QRect avail = targetAvailableGeometry();
	const int width = clampInt(m_panel ? m_panel->sizeHint().width() : kDefaultWidth,
		kDefaultWidth, kMaxWidth);
	const int height = m_panel ? m_panel->sizeHint().height() : 400;
	const int finalWidth = std::min(width, std::max(1, avail.width()));
	const int finalHeight = std::min(height, std::max(1, avail.height()));
	const QPoint center = avail.center();
	setMinimumSize(std::min(kMinWidth, finalWidth), std::min(kMinHeight, finalHeight));
	resize(finalWidth, finalHeight);
	move(center.x() - finalWidth / 2, center.y() - finalHeight / 2);
	m_defaultApplied = true;
	enforceOnScreen();
}

QRect SearchWindow::targetAvailableGeometry() const {
	QScreen *screenWidget = screen();
	if (!screenWidget && parentWidget())
		screenWidget = parentWidget()->screen();
	if (!screenWidget)
		screenWidget = QGuiApplication::primaryScreen();
	if (!screenWidget)
		return QRect(QPoint(0, 0), QSize(800, 600));
	QRect available = screenWidget->availableGeometry();
	if (available.width() <= 0 || available.height() <= 0)
		available = screenWidget->geometry();
	if (available.width() <= 0 || available.height() <= 0)
		available = QRect(QPoint(0, 0), QSize(800, 600));
	return available;
}

void SearchWindow::enforceOnScreen() {
	if (m_adjustingGeometry)
		return;
	const QRect avail = targetAvailableGeometry();
	m_adjustingGeometry = true;

	// 先保证窗口（含标题栏）能装进屏幕，再修位置；可用区优先级高于最小尺寸。
	QRect frame = frameGeometry();
	const int frameWidthOverhead = std::max(0, frame.width() - width());
	const int frameHeightOverhead = std::max(0, frame.height() - height());
	if (frame.width() > avail.width() || frame.height() > avail.height()) {
		const int allowedWidth = std::max(1, avail.width() - frameWidthOverhead);
		const int allowedHeight = std::max(1, avail.height() - frameHeightOverhead);
		setMinimumSize(std::min(kMinWidth, allowedWidth), std::min(kMinHeight, allowedHeight));
		resize(allowedWidth, allowedHeight);
		frame = frameGeometry();
	}

	int dx = 0;
	int dy = 0;
	if (frame.left() < avail.left())
		dx += avail.left() - frame.left();
	if (frame.top() < avail.top())
		dy += avail.top() - frame.top();
	if (frame.right() > avail.right())
		dx -= frame.right() - avail.right();
	if (frame.bottom() > avail.bottom())
		dy -= frame.bottom() - avail.bottom();

	const QPoint current = geometry().topLeft();
	if (dx != 0 || dy != 0)
		move(current + QPoint(dx, dy));
	m_adjustingGeometry = false;
	if (dx != 0 || dy != 0)
		scheduleClamp();
}

void SearchWindow::fitToContent() {
	if (!isVisible() || !m_panel)
		return;
	const int chromeWidth = std::max(0, frameGeometry().width() - width());
	const int chromeHeight = std::max(0, frameGeometry().height() - height());
	// 切换页签后规则列/动作列可能更宽：只加宽到内容自然宽度，不收窄用户设定的宽度。
	// Qt5 的 minimumSizeHint 允许复选框省略文字，所以这里按 sizeHint 兜底。
	const int availWidth = std::max(1, targetAvailableGeometry().width());
	const int targetWidth = std::min(std::max(width(),
		m_panel->sizeHint().width() + chromeWidth), availWidth);
	const int targetHeight = m_panel->sizeHint().height() + chromeHeight;
	if (targetWidth == width() && (targetHeight <= 0 || height() == targetHeight))
		return;
	m_adjustingGeometry = true;
	resize(targetWidth, targetHeight > 0 ? targetHeight : height());
	m_adjustingGeometry = false;
	enforceOnScreen();
}

void SearchWindow::scheduleClamp() {
	if (m_clampScheduled)
		return;
	m_clampScheduled = true;
	QTimer::singleShot(0, this, [this] {
		m_clampScheduled = false;
		enforceOnScreen();
	});
}

void SearchWindow::showEvent(QShowEvent *event) {
	QWidget::showEvent(event);
	scheduleClamp();
}

void SearchWindow::moveEvent(QMoveEvent *event) {
	QWidget::moveEvent(event);
	if (m_adjustingGeometry || m_suppressGeometryNotification)
		return;
	m_userAdjusted = true;
	emit geometryChanged();
	scheduleClamp();
}

void SearchWindow::resizeEvent(QResizeEvent *event) {
	QWidget::resizeEvent(event);
	if (m_adjustingGeometry || m_suppressGeometryNotification)
		return;
	m_userAdjusted = true;
	emit geometryChanged();
	scheduleClamp();
}

void SearchWindow::closeEvent(QCloseEvent *event) {
	// 关闭搜索窗只隐藏它，下次 Ctrl+F 仍复用同一窗口并恢复用户尺寸/位置。
	event->accept();
	hide();
	if (m_panel)
		m_panel->clearResults();
	if (!m_suppressGeometryNotification && (m_hasUserGeometry || m_userAdjusted))
		emit geometryChanged();
}

bool SearchWindow::eventFilter(QObject *watched, QEvent *event) {
	return QWidget::eventFilter(watched, event);
}

} // namespace svedit
