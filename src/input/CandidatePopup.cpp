#include "input/CandidatePopup.h"

#include <QApplication>
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QScreen>

#include <algorithm>

namespace svedit {
namespace {
constexpr int kPaddingX = 8;
constexpr int kPaddingY = 6;
constexpr int kGap = 4;
constexpr int kPrevious = -2;
}

CandidatePopup::CandidatePopup(QWidget *parent)
	: QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint
		| Qt::WindowDoesNotAcceptFocus) {
	setAttribute(Qt::WA_ShowWithoutActivating);
	setAttribute(Qt::WA_X11NetWmWindowTypeCombo);
	setFocusPolicy(Qt::NoFocus);
	setMouseTracking(true);
	setAccessibleName(QStringLiteral("中文输入候选"));
	setToolTip(QStringLiteral("数字 1-9 或点击选词；Space 确认；PgUp/PgDn 或 ,/. 翻页；"
		"左右键移动拼音光标；Backspace 删除，在已选词边界退回重选；"
		"Esc 取消；Enter 输入整串原始字母（保留大小写）。"));
}

int CandidatePopup::pageCount() const {
	return (static_cast<int>(m_candidates.size()) + PinyinEngine::kPageSize - 1) / PinyinEngine::kPageSize;
}

void CandidatePopup::setContent(const QString &preedit,
	const QVector<PinyinEngine::Candidate> &candidates, int page) {
	m_preedit = preedit;
	m_candidates = candidates;
	m_page = std::max(0, std::min(page, pageCount() - 1));
	m_hover = -1;
	m_pressed = -1;
	if (m_preedit.isEmpty()) {
		hide();
		return;
	}
	resize(contentSize());
	show();
	update();
}

void CandidatePopup::clear() {
	m_preedit.clear();
	m_candidates.clear();
	m_page = 0;
	m_hover = m_pressed = -1;
	hide();
}

void CandidatePopup::setThemeColors(const CandidateThemeColors &colors) {
	m_colors = colors;
	update();
}

int CandidatePopup::contentWidth() const {
	const int screenWidth = qApp->primaryScreen() ? qApp->primaryScreen()->availableGeometry().width() : 1280;
	return std::max(40, std::min({420, m_availableWidth - kPaddingX * 2,
		std::max(220, static_cast<int>(screenWidth * 0.35))}));
}

QVector<CandidatePopup::Item> CandidatePopup::candidateItems(int width) const {
	QVector<Item> items;
	const QFontMetrics fm = fontMetrics();
	const int lineHeight = std::max(22, fm.height() + kGap * 2);
	int x = kPaddingX;
	int y = kPaddingY + fm.height() + kGap;
	const int first = m_page * PinyinEngine::kPageSize;
	const int last = std::min(first + PinyinEngine::kPageSize, static_cast<int>(m_candidates.size()));
	for (int i = first; i < last; ++i) {
		const PinyinEngine::Candidate &candidate = m_candidates.at(i);
		QString text = QStringLiteral("%1 %2").arg(i - first + 1).arg(candidate.word);
		if (candidate.kind != PinyinEngine::Plain)
			text += candidate.kind == PinyinEngine::Sentence ? QStringLiteral("  整句")
				: candidate.kind == PinyinEngine::Shorthand ? QStringLiteral("  简拼")
				: candidate.kind == PinyinEngine::Corrected ? QStringLiteral("  纠错")
				: QStringLiteral("  模糊");
		const int itemWidth = std::min(width, fm.horizontalAdvance(text) + kGap * 2);
		if (x != kPaddingX && x + itemWidth > width + kPaddingX) {
			x = kPaddingX;
			y += lineHeight;
		}
		items.append(Item{i, QRect(x, y, itemWidth, lineHeight), text});
		x += itemWidth + kGap;
	}
	return items;
}

QSize CandidatePopup::contentSize() const {
	const QFontMetrics fm = fontMetrics();
	const auto items = candidateItems(contentWidth());
	const int bottom = items.isEmpty() ? kPaddingY + fm.height() * 2 + kGap * 3
		: items.last().rect.bottom() + kGap;
	return QSize(contentWidth() + kPaddingX * 2, bottom + fm.height() + kPaddingY + kGap);
}

bool CandidatePopup::canReselect() const {
	return m_preedit.contains(QStringLiteral("  "));
}

QRect CandidatePopup::previousRect() const {
	const QFontMetrics fm = fontMetrics();
	const int w = fm.horizontalAdvance(QStringLiteral("重选")) + kGap * 2;
	return QRect(width() - kPaddingX - w, height() - kPaddingY - fm.height() - kGap,
		w, fm.height() + kGap);
}

int CandidatePopup::hitTest(const QPoint &point) const {
	if (canReselect() && previousRect().contains(point))
		return kPrevious;
	for (const Item &item : candidateItems(contentWidth())) {
		if (item.rect.contains(point))
			return item.index;
	}
	return -1;
}

void CandidatePopup::placeNear(const QRect &caretRectGlobal, const QRect &available) {
	if (!isVisible())
		return;
	m_availableWidth = available.width();
	const QSize size = contentSize();
	int x = caretRectGlobal.left();
	int y = caretRectGlobal.bottom() + 2;
	if (y + size.height() > available.bottom())
		y = caretRectGlobal.top() - size.height() - 2;
	y = std::max(y, available.top());
	if (x + size.width() > available.right())
		x = available.right() - size.width() + 1;
	x = std::max(x, available.left());
	move(QPoint(x, y));
	resize(size);
	update();
}

void CandidatePopup::paintEvent(QPaintEvent *event) {
	Q_UNUSED(event);
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing, true);
	painter.setPen(m_colors.border);
	painter.setBrush(m_colors.background);
	painter.drawRoundedRect(rect().adjusted(0, 0, -1, -1), m_colors.radius, m_colors.radius);
	const QFontMetrics fm = fontMetrics();
	painter.setPen(m_colors.preedit);
	QString display = m_preedit;
	const int caret = display.indexOf(QLatin1Char('|'));
	if (caret >= 0 && fm.horizontalAdvance(display) > contentWidth()) {
		int start = caret;
		int end = caret + 1;
		while (start > 0 || end < display.size()) {
			const int nextStart = std::max(0, start - 1);
			const int nextEnd = std::min(static_cast<int>(display.size()), end + 1);
			if (fm.horizontalAdvance(display.mid(nextStart, nextEnd - nextStart)) > contentWidth() - 30)
				break;
			start = nextStart;
			end = nextEnd;
		}
		display = (start > 0 ? QStringLiteral("…") : QString()) + display.mid(start, end - start)
			+ (end < display.size() ? QStringLiteral("…") : QString());
	}
	painter.drawText(QRect(kPaddingX, kPaddingY, contentWidth(), fm.height()),
		Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(display, Qt::ElideRight, contentWidth()));
	if (m_colors.separator.isValid()) {
		painter.setPen(m_colors.separator);
		const int y = kPaddingY + fm.height() + kGap / 2;
		painter.drawLine(kPaddingX, y, kPaddingX + contentWidth() - 1, y);
	}

	const auto items = candidateItems(contentWidth());
	if (items.isEmpty()) {
		painter.setPen(m_colors.hint);
		painter.drawText(QRect(kPaddingX, kPaddingY + fm.height() + kGap, contentWidth(), fm.height() + kGap),
			Qt::AlignVCenter, QStringLiteral("无候选；修改拼音或 Enter 输入字母"));
	}
	for (const Item &item : items) {
		const bool selected = item.index == m_page * PinyinEngine::kPageSize;
		if (selected && m_colors.selectedBackground.isValid()) {
			painter.setPen(Qt::NoPen);
			painter.setBrush(m_colors.selectedBackground);
			painter.drawRoundedRect(item.rect.adjusted(1, 1, -1, -1), 8, 8);
		} else if (item.index == m_hover) {
			QColor highlight = m_colors.number;
			highlight.setAlpha(28);
			painter.fillRect(item.rect, highlight);
		}
		const QRect textRect = item.rect.adjusted(kGap, 0, -kGap, 0);
		painter.setPen(selected ? (m_colors.selectedText.isValid()
			? m_colors.selectedText : m_colors.number) : m_colors.candidate);
		painter.drawText(textRect, Qt::AlignLeft | Qt::AlignVCenter,
			fm.elidedText(item.text, Qt::ElideRight, textRect.width()));
	}
	const QRect previous = previousRect();
	painter.setPen(m_colors.hint);
	const QString hint = (m_colors.showPageNumber
		? QStringLiteral("%1/%2 页 · ").arg(m_page + 1).arg(std::max(1, pageCount())) : QString())
		+ QStringLiteral(",/. 翻页 · 数字/点击选词");
	const int hintWidth = (canReselect() ? previous.left() - kGap : width() - kPaddingX) - kPaddingX;
	painter.drawText(QRect(kPaddingX, previous.top(), hintWidth, previous.height()), Qt::AlignVCenter,
		fm.elidedText(hint, Qt::ElideRight, hintWidth));
	if (canReselect()) {
		painter.setPen(m_colors.number);
		painter.drawText(previous, Qt::AlignCenter, QStringLiteral("重选"));
	}
}

void CandidatePopup::mousePressEvent(QMouseEvent *event) {
	if (event->button() == Qt::LeftButton) {
		m_pressed = hitTest(event->pos());
		event->accept();
		return;
	}
	QWidget::mousePressEvent(event);
}

void CandidatePopup::mouseReleaseEvent(QMouseEvent *event) {
	if (event->button() == Qt::LeftButton) {
		const int released = hitTest(event->pos());
		const int pressed = m_pressed;
		m_pressed = -1;
		event->accept();
		if (released == pressed) {
			if (released >= 0)
				emit candidateActivated(released);
			else if (released == kPrevious)
				emit previousSegmentRequested();
		}
		return;
	}
	QWidget::mouseReleaseEvent(event);
}

void CandidatePopup::mouseMoveEvent(QMouseEvent *event) {
	m_hover = hitTest(event->pos());
	setCursor(m_hover != -1 ? Qt::PointingHandCursor : Qt::ArrowCursor);
	update();
}

void CandidatePopup::leaveEvent(QEvent *event) {
	m_hover = -1;
	update();
	QWidget::leaveEvent(event);
}

} // namespace svedit
