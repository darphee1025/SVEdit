#include "editor/DumpColumnRuler.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QFontMetrics>
#include <QMenu>
#include <QPaintEvent>
#include <QPainter>

#include <algorithm>

namespace svedit {

DumpColumnRuler::DumpColumnRuler(QWidget *parent)
	: QWidget(parent) {
	setObjectName(QStringLiteral("dumpColumnRuler"));
	setFocusPolicy(Qt::NoFocus);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setToolTip(QStringLiteral("右键设置列号从 0 还是 1 开始"));
	m_background = palette().color(QPalette::Base);
	m_evenBack = m_background;
	m_oddBack = m_background;
	m_text = palette().color(QPalette::Text);
	m_highlight = palette().color(QPalette::Highlight);
}

void DumpColumnRuler::setNumberBase(int base) {
	base = base == 0 ? 0 : 1;
	if (m_numberBase == base)
		return;
	m_numberBase = base;
	update();
}

void DumpColumnRuler::setColumns(const QVector<Column> &columns, int highlightedNumber) {
	m_columns = columns;
	m_highlighted = highlightedNumber;
	update();
}

void DumpColumnRuler::setColors(const QColor &background, const QColor &evenBack,
	const QColor &oddBack, const QColor &text, const QColor &highlight) {
	m_background = background;
	m_evenBack = evenBack;
	m_oddBack = oddBack;
	m_text = text;
	m_highlight = highlight;
	update();
}

QSize DumpColumnRuler::sizeHint() const {
	return QSize(240, fontMetrics().height() + 5);
}

void DumpColumnRuler::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.fillRect(rect(), m_background);
	const QFontMetrics metrics(font());
	const int height = this->height();

	// 行号槽上方空着，用「列号」标明这条带子的含义；列太靠左时不画。
	if (!m_columns.isEmpty()
		&& m_columns.first().start > metrics.horizontalAdvance(QStringLiteral("列号")) + 12) {
		painter.setPen(m_text);
		painter.drawText(QRect(6, 0, m_columns.first().start - 10, height - 1),
			Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("列号"));
	}

	for (int index = 0; index < m_columns.size(); ++index) {
		const Column &column = m_columns.at(index);
		if (column.end <= 0 || column.start >= width())
			continue;
		const int cellStart = std::max(0, column.start);
		const int cellEnd = std::min(width(), column.end);
		if (cellEnd <= cellStart)
			continue;
		const QRect cell(cellStart, 0, cellEnd - cellStart, height - 1);
		painter.fillRect(cell, column.even ? m_evenBack : m_oddBack);

		// 数字可以借用列两侧的间隙（最多各 4px），H=1 的窄列也能放下 1–2 位编号；
		// 再窄就退化为一根刻度，避免相邻数字互相压住。
		int labelStart = column.start;
		int labelEnd = column.end;
		if (index > 0) {
			const int gap = column.start - m_columns.at(index - 1).end;
			labelStart -= std::min(4, std::max(0, gap / 2));
		}
		if (index + 1 < m_columns.size()) {
			const int gap = m_columns.at(index + 1).start - column.end;
			labelEnd += std::min(4, std::max(0, gap / 2));
		}
		const QString label = QString::number(column.number - 1 + m_numberBase);
		const int textWidth = metrics.horizontalAdvance(label);
		const bool highlighted = column.number == m_highlighted;
		if (highlighted) {
			QFont bold = font();
			bold.setBold(true);
			painter.setFont(bold);
		}
		painter.setPen(highlighted ? m_highlight : m_text);
		if (labelEnd - labelStart >= textWidth + 2) {
			painter.drawText(QRect(labelStart, 0, labelEnd - labelStart, height - 1),
				Qt::AlignHCenter | Qt::AlignVCenter, label);
		} else {
			const int tick = (column.start + column.end) / 2;
			painter.fillRect(QRect(tick, height - 6, 1, 4), m_text);
		}
		if (highlighted) {
			painter.fillRect(QRect(cellStart, height - 4, cellEnd - cellStart, 3),
				m_highlight);
			painter.setFont(font());
		}
	}

	QColor separator = m_text;
	separator.setAlpha(64);
	painter.fillRect(QRect(0, height - 1, width(), 1), separator);
}

void DumpColumnRuler::contextMenuEvent(QContextMenuEvent *event) {
	QMenu menu(this);
	QAction *title = menu.addAction(QStringLiteral("列号起始"));
	title->setEnabled(false);
	QAction *fromZero = menu.addAction(QStringLiteral("从 0 开始"));
	QAction *fromOne = menu.addAction(QStringLiteral("从 1 开始"));
	fromZero->setCheckable(true);
	fromOne->setCheckable(true);
	(m_numberBase == 0 ? fromZero : fromOne)->setChecked(true);
	QAction *chosen = menu.exec(event->globalPos());
	if (chosen == fromZero)
		emit numberBaseRequested(0);
	else if (chosen == fromOne)
		emit numberBaseRequested(1);
}

} // namespace svedit
