#include "app/FilterHighlightDelegate.h"
#include "app/Theme.h"

#include <QApplication>
#include <QFontMetrics>
#include <QPainter>
#include <QPointF>
#include <QRect>
#include <QStyle>
#include <QStyleOptionViewItem>

#include <algorithm>

namespace svedit {

QVector<FilterMatchSpan> filterMatchSpans(const QString &text, const QString &needle) {
	QVector<FilterMatchSpan> spans;
	if (needle.isEmpty() || text.isEmpty() || needle.size() > text.size())
		return spans;
	const int step = std::max(1, static_cast<int>(needle.size()));
	for (int from = 0; from <= text.size() - step;) {
		const int at = text.indexOf(needle, from, Qt::CaseInsensitive);
		if (at < 0)
			break;
		spans.append({at, static_cast<int>(needle.size())});
		from = at + step;
	}
	return spans;
}

QColor filterMatchColor() {
	return currentTheme().editor.keyword;
}

bool filterNeedleHasPath(const QString &needle) {
	return needle.contains(QLatin1Char('/')) || needle.contains(QLatin1Char('\\'));
}

bool filterMatchesFileRow(const QString &displayName, const QString &path, const QString &needle) {
	if (needle.isEmpty())
		return true;
	if (!filterNeedleHasPath(needle))
		return displayName.contains(needle, Qt::CaseInsensitive);
	// 显式写了路径：正反斜杠都当分隔符，按整条路径命中。
	QString wanted = needle;
	wanted.replace(QLatin1Char('\\'), QLatin1Char('/'));
	QString candidate = path;
	candidate.replace(QLatin1Char('\\'), QLatin1Char('/'));
	return candidate.contains(wanted, Qt::CaseInsensitive);
}

void paintFilterHighlightedText(QPainter *painter, const QStyleOptionViewItem &opt,
	const QString &text, const QString &needle) {
	const QWidget *widget = opt.widget;
	QStyle *style = widget ? widget->style() : QApplication::style();
	const QRect rect = style->subElementRect(QStyle::SE_ItemViewItemText, &opt, widget);
	if (!painter || rect.isEmpty() || text.isEmpty())
		return;
	const QFont normalFont = opt.font;
	const QFontMetrics normalMetrics(normalFont);
	// 与默认委托同口径的单行右省略；先按正常字重省略，命中段加粗后可能略宽，
	// 由下面的裁切保证不压到行界。
	const QString shown = normalMetrics.horizontalAdvance(text) > rect.width()
		? normalMetrics.elidedText(text, opt.textElideMode, rect.width()) : text;
	const QVector<FilterMatchSpan> spans = filterMatchSpans(shown, needle);
	const bool selected = opt.state & QStyle::State_Selected;
	const QColor normalColor = opt.palette.color(
		selected ? QPalette::HighlightedText : QPalette::Text);
	const QColor matchColor = selected ? normalColor : filterMatchColor();
	int x = rect.left();
	if (opt.displayAlignment & Qt::AlignRight)
		x = rect.right() - normalMetrics.horizontalAdvance(shown) - 1;
	else if (opt.displayAlignment & Qt::AlignHCenter)
		x = rect.center().x() - normalMetrics.horizontalAdvance(shown) / 2;
	const int y = rect.top() + (rect.height() - normalMetrics.height()) / 2
		+ normalMetrics.ascent();

	QFont boldFont(normalFont);
	boldFont.setBold(true);
	const QFontMetrics boldMetrics(boldFont);

	painter->save();
	painter->setClipRect(rect);
	auto drawChunk = [&](int start, int length, bool matched) {
		if (length <= 0)
			return;
		const QString chunk = shown.mid(start, length);
		painter->setFont(matched ? boldFont : normalFont);
		painter->setPen(matched ? matchColor : normalColor);
		painter->drawText(QPoint(x, y), chunk);
		x += (matched ? boldMetrics : normalMetrics).horizontalAdvance(chunk);
	};
	int cursor = 0;
	for (const FilterMatchSpan &span : spans) {
		drawChunk(cursor, span.start - cursor, false);
		drawChunk(span.start, span.length, true);
		cursor = span.start + span.length;
	}
	drawChunk(cursor, shown.size() - cursor, false);
	painter->restore();
}

FilterHighlightDelegate::FilterHighlightDelegate(QObject *parent)
	: QStyledItemDelegate(parent) {
}

void FilterHighlightDelegate::setNeedle(const QString &needle) {
	m_needle = needle;
}

void FilterHighlightDelegate::paint(QPainter *painter, const QStyleOptionViewItem &option,
	const QModelIndex &index) const {
	if (m_needle.isEmpty()) {
		QStyledItemDelegate::paint(painter, option, index);
		return;
	}
	QStyleOptionViewItem opt(option);
	initStyleOption(&opt, index);
	const QString text = opt.text;
	// 先按空文本走一遍默认绘制：行底色、图标、焦点框一次画好，文字由分段绘制接手。
	opt.text.clear();
	const QWidget *widget = opt.widget;
	QStyle *style = widget ? widget->style() : QApplication::style();
	style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);
	if (!text.isEmpty())
		paintFilterHighlightedText(painter, opt, text, m_needle);
}

} // namespace svedit