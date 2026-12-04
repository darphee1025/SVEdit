#include "app/HoverTooltip.h"

#include <QApplication>
#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollBar>
#include <QStyle>
#include <QFontDatabase>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>

#include <cmath>
#include <algorithm>

namespace svedit {

namespace {
constexpr int kMaxContentWidth = 560;
constexpr int kMaxContentHeight = 340;
}

HoverTooltip::HoverTooltip(QWidget *parent)
	: QFrame(parent) {
	setObjectName(QStringLiteral("hoverTooltip"));
	// 未固定时用 ToolTip 窗口（不抢焦点，悬停不会打断编辑）；
	// 按 F2 时再换成可激活的 Tool 窗口，以便选中复制。
	setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
	setAttribute(Qt::WA_ShowWithoutActivating, true);
	setFocusPolicy(Qt::NoFocus);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(10, 7, 10, 7);
	layout->setSpacing(3);

	m_browser = new QTextBrowser(this);
	m_browser->setObjectName(QStringLiteral("hoverTooltipBrowser"));
	m_browser->setReadOnly(true);
	m_browser->setFrameShape(QFrame::NoFrame);
	m_browser->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_browser->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	m_browser->setOpenExternalLinks(false);
	m_browser->setOpenLinks(false);
	connect(m_browser, &QTextBrowser::anchorClicked, this,
		&HoverTooltip::linkActivated);
	// 链接必须能被鼠标点击：anchorClicked 只在 LinksAccessibleByMouse 打开时才发信号，
	// 少了它「重写」链接与隐式线网的修复动作点了都没反应（选中复制仍保留）。
	m_browser->setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard
		| Qt::LinksAccessibleByMouse | Qt::LinksAccessibleByKeyboard);
	m_browser->setContextMenuPolicy(Qt::DefaultContextMenu);
	// 只读浏览框在获得焦点时会画光标，固定在左上角很突兀。
	m_browser->setCursorWidth(0);
	QFont contentFont = QToolTip::font();
	contentFont.setPointSize(std::max(8, contentFont.pointSize()));
	m_browser->setFont(contentFont);
	layout->addWidget(m_browser);

	m_hint = new QLabel(QStringLiteral("F2 固定 · Esc 关闭"), this);
	m_hint->setObjectName(QStringLiteral("hoverTooltipHint"));
	QFont hintFont = contentFont;
	hintFont.setPointSize(std::max(7, contentFont.pointSize() - 1));
	m_hint->setFont(hintFont);
	m_hint->setTextFormat(Qt::PlainText);
	layout->addWidget(m_hint);
}

void HoverTooltip::applyColors(const QColor &background, const QColor &border,
	const QColor &text, const QColor &muted) {
	setStyleSheet(QStringLiteral(
		"QFrame#hoverTooltip { background: %1; border: 1px solid %2; border-radius: 4px; }"
		"QTextBrowser#hoverTooltipBrowser { background: transparent; border: none; color: %3; }")
		.arg(background.name(), border.name(), text.name()));
	m_hint->setStyleSheet(QStringLiteral("color: %1;").arg(muted.name()));
	QPalette palette = m_browser->palette();
	palette.setColor(QPalette::Base, background);
	palette.setColor(QPalette::Text, text);
	m_browser->setPalette(palette);
}

void HoverTooltip::setContent(const QString &html) {
	// 用独立文档量尺寸：QTextBrowser 会在 resize 时把自己的文档重排到视口宽度，
	// 直接读它的 document()->size() 会拿到未应用内容宽度的高度。
	QTextDocument measure;
	measure.setDefaultFont(m_browser->font());
	measure.setHtml(html);
	const QFontMetrics metrics(m_browser->font());
	// 代码行用等宽字体渲染，等宽字符比 UI 字体宽；两者取最大值，避免签名被提前折行。
	const QFontMetrics fixedMetrics(QFontDatabase::systemFont(QFontDatabase::FixedFont));
	int widest = m_hint->sizeHint().width();
	const QStringList plainLines = measure.toPlainText().split(QLatin1Char('\n'));
	for (const QString &line : plainLines) {
		widest = std::max(widest, std::max(metrics.horizontalAdvance(line),
			fixedMetrics.horizontalAdvance(line)));
	}
	int contentWidth = std::clamp(widest + 18, 240, kMaxContentWidth);
	measure.setTextWidth(contentWidth);
	int contentHeight = static_cast<int>(std::ceil(measure.size().height())) + 2;
	int pixelWidth = contentWidth;
	if (contentHeight > kMaxContentHeight) {
		pixelWidth += style()->pixelMetric(QStyle::PM_ScrollBarExtent);
		contentHeight = kMaxContentHeight;
	}
	m_browser->setHtml(html);
	m_browser->setFixedSize(pixelWidth, std::max(24, contentHeight));
	adjustSize();
}

void HoverTooltip::updateHtml(const QString &html) {
	if (html.isEmpty() || !isVisible())
		return;
	setContent(html);
}

void HoverTooltip::showHtml(const QString &html, const QPoint &globalPos,
	const QColor &background, const QColor &border, const QColor &text, const QColor &muted,
	bool forcePinned) {
	if (html.isEmpty() || (m_pinned && !forcePinned))
		return;
	applyColors(background, border, text, muted);
	setContent(html);
	if (forcePinned && !m_pinned)
		setPinned(true);

	const QScreen *screen = QGuiApplication::screenAt(globalPos);
	if (!screen)
		screen = QGuiApplication::primaryScreen();
	const QRect available = screen ? screen->availableGeometry() : QRect(globalPos, size());
	QPoint position = globalPos + QPoint(4, 18);
	position.setX(std::clamp(position.x(), available.left(),
		std::max(available.left(), available.right() - width() + 1)));
	position.setY(std::clamp(position.y(), available.top(),
		std::max(available.top(), available.bottom() - height() + 1)));
	move(position);
	show();
	raise();
	if (!m_filterInstalled) {
		qApp->installEventFilter(this);
		m_filterInstalled = true;
	}
}

void HoverTooltip::setPinned(bool pinned) {
	if (m_pinned == pinned)
		return;
	// 先置位：切换窗口类型会触发编辑器 focusOut → 主窗口收到 hover cleared，
	// 此时必须已经是“已固定”，否则提示窗会被立刻关掉。
	m_pinned = pinned;
	const QPoint position = pos();
	// 修改 flags 会异步产生一次 hide，用 m_switchingFlags 吃掉这次事件。
	// 仅对可见窗设置：隐藏状态（先点数据单元再首次固定）没有这次 hide，
	// 若置位会让下一次真正的 dismiss 被当成切换吃掉，固定状态卡住。
	m_switchingFlags = isVisible();
	setWindowFlags(pinned ? (Qt::Tool | Qt::FramelessWindowHint)
		: (Qt::ToolTip | Qt::FramelessWindowHint));
	setAttribute(Qt::WA_ShowWithoutActivating, !pinned);
	setFocusPolicy(pinned ? Qt::StrongFocus : Qt::NoFocus);
	m_hint->setText(pinned ? QStringLiteral("已固定 · Esc 或点击窗外关闭")
		: QStringLiteral("F2 固定 · Esc 关闭"));
	show();
	move(position);
	adjustSize();
	if (pinned) {
		m_previousFocus = QApplication::focusWidget();
		// setWindowFlags 的隐藏事件在队列里，下一轮事件循环再补一次显示并聚焦。
		QTimer::singleShot(0, this, [this] {
			if (!m_pinned)
				return;
			if (!isVisible())
				show();
			activateWindow();
			m_browser->setFocus();
		});
	}
	emit pinnedChanged(pinned);
}

void HoverTooltip::dismiss() {
	hide();
}

void HoverTooltip::hideEvent(QHideEvent *event) {
	if (m_switchingFlags) {
		// setWindowFlags 引发的隐藏：保留固定状态，稍后重新显示。
		m_switchingFlags = false;
		QFrame::hideEvent(event);
		return;
	}
	if (m_filterInstalled) {
		qApp->removeEventFilter(this);
		m_filterInstalled = false;
	}
	if (m_pinned) {
		m_pinned = false;
		emit pinnedChanged(false);
	}
	// 固定时焦点在提示窗里；关闭后交回打开前的控件（通常是编辑器）。
	if (m_previousFocus) {
		m_previousFocus->setFocus();
		m_previousFocus.clear();
	}
	setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
	setAttribute(Qt::WA_ShowWithoutActivating, true);
	setFocusPolicy(Qt::NoFocus);
	m_hint->setText(QStringLiteral("F2 固定 · Esc 关闭"));
	QFrame::hideEvent(event);
}

bool HoverTooltip::eventFilter(QObject *watched, QEvent *event) {
	if (isVisible()) {
		if (event->type() == QEvent::KeyPress) {
			auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_F2 && key->modifiers() == Qt::NoModifier) {
				setPinned(true);
				return true;
			}
			if (key->key() == Qt::Key_Escape) {
				dismiss();
				return true;
			}
		} else if (event->type() == QEvent::MouseButtonPress) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			const bool inside = frameGeometry().contains(mouse->globalPos());
			if (!m_pinned) {
				// 未固定：窗内点击交给文本浏览框（父类链接可直接点），窗外点击收起提示。
				if (inside)
					return false;
				dismiss();
				return false;
			}
			if (!inside) {
				// 固定时点击外部关闭提示窗，点击本身照常传给目标控件。
				dismiss();
				return false;
			}
		}
	}
	return QFrame::eventFilter(watched, event);
}

} // namespace svedit
