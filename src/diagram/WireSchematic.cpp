#include "diagram/WireSchematic.h"

#include "app/Theme.h"

#include <QApplication>
#include <QFontMetrics>
#include <QPainter>
#include <QPaintEvent>
#include <QPolygonF>

#include <algorithm>

namespace svedit::diagram {
namespace {

constexpr qreal kBoxH = 28.0;        ///< 起止实框高
constexpr qreal kBoxMinW = 70.0;     ///< 起止实框最小宽
constexpr qreal kGapPreferred = 30.0;
constexpr qreal kGapMin = 14.0;
constexpr qreal kBracketMinW = 34.0;
constexpr qreal kTopMargin = 8.0;
constexpr qreal kBottomMargin = 8.0;
constexpr qreal kNameClear = 7.0;    ///< 名字与线的最小净空（上带在线之上、下带在线之下）
constexpr qreal kBracketPad = 4.0;   ///< 括号上/下沿到最近名字行的留白
constexpr qreal kArrowLen = 12.0;
constexpr qreal kArrowHalf = 6.0;

int nameWidth(const QString &name, const QFont &font) {
	return QFontMetrics(font).horizontalAdvance(name);
}

} // namespace

/// 几何约定（与 跨模块接线方案.md §10 一致）：
///   * 线固定在一条水平行 lineY 上；起止实框以 lineY 为中心；
///   * 中间模块画一根竖线 = 边界：绿段在括号右缘，蓝段在括号左缘；
///     括号整体 <b>以 lineY 为中心上下对称</b>，不再整体偏在线之上；
///   * 名字分上带（线之上）/下带（线之下）交错，两带都不碰线；
///   * 进箭头尖端落在下一模块的边界竖线上（甲案：始终从左侧接近）。
SchematicLayout buildSchematicLayout(const SchematicModel &model,
	const QFont &font, int availableWidth) {
	SchematicLayout layout;
	const int count = model.steps.size(); // 0 = 只有起止两个模块（单跳）
	const QFontMetrics metrics(font);
	const qreal ascent = metrics.ascent();
	const qreal descent = metrics.descent();

	// ---- 宽度：起止实框固定，中间括号按名字实测宽 ----
	QVector<qreal> widths;
	widths.reserve(count + 2);
	widths.append(std::max(kBoxMinW, qreal(nameWidth(model.startName, font)) + 28.0));
	for (const SchematicStep &step : model.steps)
		widths.append(std::max(kBracketMinW, qreal(nameWidth(step.name, font)) + 18.0));
	widths.append(std::max(kBoxMinW, qreal(nameWidth(model.endName, font)) + 28.0));

	// ---- 间隙：首选 30px；可用宽不够就压到 14px；再不够则横向滚动 ----
	const int gaps = count + 1;
	qreal contentW = 0;
	for (qreal w : widths)
		contentW += w;
	qreal gap = kGapPreferred;
	if (availableWidth > 0) {
		const qreal wanted = (availableWidth - contentW) / gaps;
		if (wanted < kGapPreferred)
			gap = std::max(kGapMin, wanted);
		if (wanted < kGapMin)
			layout.notes.append(QStringLiteral("内容超出可用宽，已横向滚动"));
	}

	// ---- 纵向：括号以 lineY 为中心对称；上带底边、下带顶边各离线 kNameClear ----
	const qreal topBaseline = -(kNameClear + descent); // 相对 lineY
	const qreal bottomBaseline = kNameClear + ascent;  // 相对 lineY
	const qreal halfBracket = kNameClear + ascent + descent + kBracketPad;
	const qreal lineY = kTopMargin + halfBracket;
	layout.height = lineY + std::max(halfBracket, kBoxH / 2) + kBottomMargin;
	layout.width = contentW + gap * gaps;

	// ---- 节点 ----
	qreal x = 0;
	QVector<qreal> xs;
	xs.reserve(widths.size());
	for (int i = 0; i < widths.size(); ++i) {
		xs.append(x);
		x += widths.at(i) + gap;
	}

	for (int i = 0; i < widths.size(); ++i) {
		const bool first = i == 0;
		const bool last = i == widths.size() - 1;
		const SchematicStep *step = (!first && !last) ? &model.steps.at(i - 1) : nullptr;
		SchematicLayout::Node node;
		if (first || last) {
			node.hasBox = true;
			node.isEnd = last;
			node.box = QRectF(xs.at(i), lineY - kBoxH / 2, widths.at(i), kBoxH);
			node.boundaryX = last ? node.box.left() : node.box.right();
			node.entryX = last ? node.box.left() : node.box.right();
		} else if (step) {
			node.green = step->green;
			node.top = step->staggerTop;
			const bool drawBracket = step->bracket || !step->path.isEmpty();
			if (drawBracket) {
				node.hasBracket = true;
				node.bracket = QRectF(xs.at(i), lineY - halfBracket,
					widths.at(i), halfBracket * 2);
			}
			// 边界竖线：绿段在括号右缘（线从左侧穿到它），蓝段在左缘。
			node.boundaryX = step->green
				? xs.at(i) + widths.at(i)
				: xs.at(i);
			node.entryX = node.boundaryX;
			const qreal nameY = lineY + (step->staggerTop ? topBaseline : bottomBaseline);
			node.textAt = QPointF(xs.at(i) + widths.at(i) / 2, nameY);
			node.line = QRectF(xs.at(i) + 4, nameY - ascent,
				std::max(10.0, widths.at(i) - 8), metrics.height());
		}
		layout.nodes.append(node);
	}

	// ---- 箭头：每两模块之间恰一个；起于前一模块边界，尖端落在下一模块边界上 ----
	// 内部连线模块（无括号，如 E）不设箭头：线在其内部自连，前后两段合成一条，
	// 否则 E 两侧会各出现一个箭头（用户指出过）。
	for (int i = 0; i + 1 < xs.size(); ++i) {
		const SchematicLayout::Node &next = layout.nodes.at(i + 1);
		SchematicLayout::Arrow arrow;
		arrow.green = (i < count) ? model.steps.at(i).green : false;
		arrow.from = QPointF(layout.nodes.at(i).boundaryX, lineY);
		arrow.tip = QPointF(next.boundaryX, lineY);
		// 落在「中间且没有括号」的模块上时只连线、不画尖。
		if (i + 1 >= 1 && i + 1 <= count) {
			const SchematicStep &target = model.steps.at(i);
			if (!target.bracket && target.path.isEmpty())
				arrow.head = false;
		}
		layout.arrowY = lineY;
		layout.arrows.append(arrow);
	}
	layout.arrowY = lineY;
	return layout;
}

WireSchematic::WireSchematic(QWidget *parent) : QWidget(parent) {
	m_font = QApplication::font();
	m_font.setPointSize(std::max(8, m_font.pointSize() - 1));
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void WireSchematic::setModel(const SchematicModel &model) {
	m_model = model;
	updateGeometry();
	update();
}

void WireSchematic::setColors(const QColor &panel, const QColor &text, const QColor &muted,
	const QColor &border, const QColor &green, const QColor &blue) {
	m_panel = panel;
	m_text = text;
	m_muted = muted;
	m_border = border;
	m_green = green;
	m_blue = blue;
	update();
}

QSize WireSchematic::sizeHint() const {
	const SchematicLayout layout = buildSchematicLayout(m_model, m_font, width());
	return QSize(int(layout.width), int(layout.height));
}

void WireSchematic::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing, true);
	painter.setRenderHint(QPainter::TextAntialiasing, true);
	painter.fillRect(rect(), m_panel);
	const SchematicLayout layout = buildSchematicLayout(m_model, m_font, width());
	painter.setFont(m_font);
	const QFontMetrics metrics(m_font);

	// 线 + 箭头：从上一模块边界画到下一模块边界，箭头尖端正好落在边界竖线上。
	for (const SchematicLayout::Arrow &arrow : layout.arrows) {
		const QColor color = arrow.green ? m_green : m_blue;
		const qreal tipX = arrow.tip.x();
		painter.setPen(QPen(color, 1.8, Qt::SolidLine, Qt::RoundCap));
		// 有尖的段线只画到尖端前（给箭头让位）；无尖的段画满，保证穿过内部连线模块
		// （如 E）时线是连续的——用户要求「D 直接到 F」，E 处不能留断口。
		const qreal lineEnd = arrow.head && tipX - kArrowLen > arrow.from.x()
			? tipX - kArrowLen : tipX;
		painter.drawLine(arrow.from, QPointF(lineEnd, arrow.tip.y()));
		if (!arrow.head)
			continue;
		QPolygonF head;
		head << QPointF(tipX, arrow.tip.y())
			<< QPointF(tipX - kArrowLen, arrow.tip.y() - kArrowHalf)
			<< QPointF(tipX - kArrowLen, arrow.tip.y() + kArrowHalf);
		painter.setPen(Qt::NoPen);
		painter.setBrush(color);
		painter.drawPolygon(head);
	}

	// 括号（一根竖线 + 上下收口短横）、实框、名字
	for (int i = 0; i < layout.nodes.size(); ++i) {
		const SchematicLayout::Node &node = layout.nodes.at(i);
		if (node.hasBox) {
			painter.setPen(QPen(m_border, 1.6));
			painter.setBrush(QColor(0xe7, 0xd9, 0xf5));
			painter.drawRoundedRect(node.box, 7, 7);
			painter.setPen(m_text);
			painter.drawText(node.box, Qt::AlignCenter,
				node.isEnd ? m_model.endName : m_model.startName);
			continue;
		}
		if (i - 1 < 0 || i - 1 >= m_model.steps.size())
			continue;
		const SchematicStep &step = m_model.steps.at(i - 1);
		if (node.hasBracket) {
			// 竖线在绿段右缘 / 蓝段左缘；收口横线从竖线向开口方向伸出。
			const qreal vx = step.green ? node.bracket.right() : node.bracket.left();
			const qreal arm = 9;
			const qreal toX = step.green ? vx - arm : vx + arm;
			painter.setPen(QPen(QColor(0xb4, 0x8a, 0xd6), 1.8));
			painter.drawLine(QPointF(vx, node.bracket.top()),
				QPointF(vx, node.bracket.bottom()));
			painter.drawLine(QPointF(vx, node.bracket.top()),
				QPointF(toX, node.bracket.top()));
			painter.drawLine(QPointF(vx, node.bracket.bottom()),
				QPointF(toX, node.bracket.bottom()));
		}
		painter.setPen(QColor(0x8a, 0x53, 0xc9));
		painter.drawText(QRectF(node.line.left(), node.textAt.y() - metrics.ascent(),
			node.line.width(), metrics.height()), Qt::AlignHCenter | Qt::AlignTop,
			step.name);
		if (!step.path.isEmpty()) {
			QFont small = m_font;
			small.setPointSize(std::max(7, m_font.pointSize() - 1));
			painter.setFont(small);
			painter.setPen(m_muted);
			const qreal pathY = step.staggerTop
				? node.textAt.y() + QFontMetrics(small).height()
				: node.textAt.y() - 2;
			painter.drawText(QRectF(node.line.left(),
				pathY - QFontMetrics(small).ascent(), node.line.width(),
				QFontMetrics(small).height()), Qt::AlignHCenter | Qt::AlignTop,
				step.path);
			painter.setFont(m_font);
		}
	}
}

} // namespace svedit::diagram