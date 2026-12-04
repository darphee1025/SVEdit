#include "editor/CompletionPopup.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace svedit {
namespace {

QString elided(const QFontMetrics &metrics, const QString &text, int width) {
	return metrics.elidedText(text, Qt::ElideRight, std::max(0, width));
}

} // namespace

CompletionPopup::CompletionPopup(QWidget *parent)
	: QWidget(parent, Qt::ToolTip | Qt::FramelessWindowHint) {
	setAttribute(Qt::WA_ShowWithoutActivating);
	setFocusPolicy(Qt::NoFocus);
	setMouseTracking(true);
}

void CompletionPopup::setEntries(const QVector<hdl::CompletionEntry> &entries,
	const QString &prefix) {
	m_prefix = prefix;
	m_visible.clear();
	for (const hdl::CompletionEntry &entry : entries) {
		if (prefix.isEmpty() || entry.text.startsWith(prefix, Qt::CaseInsensitive))
			m_visible.append(entry);
	}
	if (m_visible.isEmpty()) {
		clear();
		return;
	}
	m_selected = 0;
	m_first = 0;
	m_hoverRow = -1;
	ensureSelectionVisible();

	const int rows = std::min(kMaxVisibleRows, static_cast<int>(m_visible.size()));
	const int height = kHeaderHeight + rows * kRowHeight + kFooterHeight + 2;
	resize(kWidth, height);
	update();
}

void CompletionPopup::clear() {
	m_visible.clear();
	m_prefix.clear();
	m_selected = 0;
	m_first = 0;
	m_hoverRow = -1;
	hide();
}

QString CompletionPopup::selectedText() const {
	if (m_selected < 0 || m_selected >= m_visible.size())
		return QString();
	return m_visible.at(m_selected).text;
}

hdl::CompletionEntry CompletionPopup::selectedEntry() const {
	if (m_selected < 0 || m_selected >= m_visible.size())
		return hdl::CompletionEntry{};
	return m_visible.at(m_selected);
}

void CompletionPopup::moveSelection(int delta) {
	if (m_visible.isEmpty())
		return;
	m_selected = std::clamp(m_selected + delta, 0, static_cast<int>(m_visible.size()) - 1);
	ensureSelectionVisible();
	update();
}

void CompletionPopup::movePage(int direction) {
	if (direction != 0)
		moveSelection(direction * kMaxVisibleRows);
}

void CompletionPopup::ensureSelectionVisible() {
	const int rows = std::min(kMaxVisibleRows, static_cast<int>(m_visible.size()));
	if (m_selected < m_first)
		m_first = m_selected;
	else if (m_selected >= m_first + rows)
		m_first = m_selected - rows + 1;
	m_first = std::clamp(m_first, 0,
		std::max(0, static_cast<int>(m_visible.size()) - rows));
}

void CompletionPopup::placeNear(const QRect &caretRectGlobal, const QRect &available) {
	const int margin = 2;
	if (available.width() > 80)
		resize(std::min(kWidth, available.width() - 8), height());
	int x = caretRectGlobal.left();
	int y = caretRectGlobal.bottom() + margin;
	if (y + height() > available.bottom())
		y = caretRectGlobal.top() - height() - margin;
	x = std::clamp(x, available.left(), std::max(available.left(), available.right() - width()));
	y = std::clamp(y, available.top(), std::max(available.top(), available.bottom() - height()));
	move(x, y);
}

int CompletionPopup::rowAt(const QPoint &point) const {
	if (!rect().contains(point))
		return -1;
	const int y = point.y() - 1 - kHeaderHeight;
	if (y < 0)
		return -1;
	const int row = y / kRowHeight;
	const int rows = std::min(kMaxVisibleRows, static_cast<int>(m_visible.size()));
	if (row < 0 || row >= rows)
		return -1;
	const int index = m_first + row;
	if (index < 0 || index >= m_visible.size())
		return -1;
	return index;
}

void CompletionPopup::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing);
	const QPalette pal = palette();
	const QColor border = pal.color(QPalette::Mid);
	const QColor base = pal.color(QPalette::Base);
	const QColor text = pal.color(QPalette::Text);
	const QColor dim = pal.color(QPalette::PlaceholderText);

	QPainterPath path;
	path.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 5, 5);
	painter.fillPath(path, base);
	painter.setPen(border);
	painter.drawPath(path);

	const QRect header(1, 1, width() - 2, kHeaderHeight);
	painter.fillRect(header, pal.color(QPalette::AlternateBase));
	painter.setPen(text);
	QFont headerFont = font();
	headerFont.setPointSizeF(std::max(8.0, font().pointSizeF() - 0.5));
	headerFont.setBold(true);
	painter.setFont(headerFont);
	const QString shownPrefix = m_prefix.isEmpty() ? QStringLiteral("全部") : m_prefix;
	painter.drawText(header.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
		QStringLiteral("代码补全 · %1 · %2 项").arg(shownPrefix).arg(m_visible.size()));
	painter.setFont(font());
	painter.setPen(dim);
	painter.drawText(header.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight,
		QStringLiteral("Enter 插入"));

	QFont rowFont = font();
	painter.setFont(rowFont);
	const QFontMetrics metrics(rowFont);
	const int contentLeft = 10;
	const int kindWidth = 74;
	const int textWidth = width() - contentLeft - kindWidth - 18;
	const int rows = std::min(kMaxVisibleRows, static_cast<int>(m_visible.size()));
	for (int row = 0; row < rows; ++row) {
		const int index = m_first + row;
		if (index >= m_visible.size())
			break;
		const QRect rowRect(1, kHeaderHeight + row * kRowHeight, width() - 2, kRowHeight);
		if (index == m_selected) {
			painter.fillRect(rowRect, pal.color(QPalette::Highlight));
		} else if (index == m_hoverRow) {
			painter.fillRect(rowRect, pal.color(QPalette::AlternateBase));
		}
		const hdl::CompletionEntry &entry = m_visible.at(index);
		painter.setPen(index == m_selected ? pal.color(QPalette::HighlightedText) : text);
		painter.drawText(rowRect.adjusted(contentLeft, 0, -kindWidth - 10, 0),
			Qt::AlignVCenter | Qt::AlignLeft, elided(metrics, entry.text, textWidth));
		painter.setPen(index == m_selected ? pal.color(QPalette::HighlightedText) : dim);
		painter.drawText(rowRect.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight,
			elided(metrics, entry.kind, kindWidth));
	}

	const QRect footer(1, height() - kFooterHeight - 1, width() - 2, kFooterHeight);
	painter.setPen(dim);
	// “Enter 插入”已在表头右侧，底部只留位置与退出，给明细栏腾出宽度。
	const QString hint = QStringLiteral("%1/%2 · Esc 关闭")
		.arg(m_selected + 1).arg(m_visible.size());
	const int hintWidth = metrics.horizontalAdvance(hint) + 10;
	const QString detail = (m_selected >= 0 && m_selected < m_visible.size())
		? m_visible.at(m_selected).detail : QString();
	painter.drawText(footer.adjusted(8, 0, -hintWidth - 8, 0), Qt::AlignVCenter | Qt::AlignLeft,
		elided(metrics, detail.isEmpty() ? QStringLiteral("↑↓ 选择 · PgUp/PgDn 翻页") : detail,
			width() - hintWidth - 24));
	painter.drawText(footer.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignRight,
		elided(metrics, hint, width() - 24));
}

void CompletionPopup::mousePressEvent(QMouseEvent *event) {
	const int index = rowAt(event->pos());
	if (index >= 0) {
		m_selected = index;
		update();
		emit entryActivated(index);
		event->accept();
		return;
	}
	QWidget::mousePressEvent(event);
}

void CompletionPopup::mouseMoveEvent(QMouseEvent *event) {
	const int index = rowAt(event->pos());
	if (index != m_hoverRow) {
		m_hoverRow = index;
		update();
	}
	QWidget::mouseMoveEvent(event);
}

void CompletionPopup::leaveEvent(QEvent *event) {
	m_hoverRow = -1;
	update();
	QWidget::leaveEvent(event);
}

} // namespace svedit
