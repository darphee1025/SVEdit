#include "diagram/StateGraphView.h"

#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCursor>
#include <QFileInfo>
#include <QEvent>
#include <QFontMetricsF>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineF>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSet>
#include <QSizeGrip>
#include <QToolButton>
#include <QVBoxLayout>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <functional>

#include "app/Theme.h"

namespace svedit::diagram {

namespace {

constexpr qreal kNodeWidth = 190;
constexpr qreal kNodeHeight = 52;
constexpr qreal kColumnGap = 86;
constexpr qreal kTopY = 100;
constexpr qreal kRowGap = 300;
constexpr qreal kLeft = 48;
constexpr int kSmartMaxWidth = 150;

struct CanvasColors {
	QColor background;
	QColor panel;
	QColor text;
	QColor muted;
	QColor faint;
	QColor border;
	QColor header;
	QColor blue;
	QColor green;
	QColor warm;
};

CanvasColors colorsFor(const QString &themeId)
{
	const Theme &theme = themeById(themeId);
	CanvasColors colors;
	colors.background = theme.editor.background;
	colors.panel = theme.palette.color(QPalette::Base);
	colors.text = theme.editor.foreground;
	colors.muted = theme.editor.comment;
	colors.faint = theme.editor.lineNumberFore;
	colors.border = theme.palette.color(QPalette::Mid);
	colors.header = theme.palette.color(QPalette::AlternateBase);
	colors.blue = theme.editor.input;
	colors.green = theme.editor.output;
	colors.warm = theme.palette.color(QPalette::Active, QPalette::Link).isValid()
		? QColor(QStringLiteral("#a0522d")) : QColor(QStringLiteral("#a0522d"));
	return colors;
}

QFont uiFont(int pixelSize, bool bold = false)
{
	// 用应用统一字体：Qt5/CentOS 目标机上没有 Noto Sans CJK 时由启动入口的捆绑/系统字体兜底。
	QFont font = QApplication::font();
	font.setPixelSize(pixelSize);
	font.setBold(bold);
	return font;
}

QStringList wrapText(const QString &text, const QFont &font, qreal maxWidth)
{
	QFontMetricsF metrics(font);
	QStringList lines;
	QString current;
	const QStringList words = text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
	for (const QString &word : words) {
		const QString candidate = current.isEmpty() ? word : current + QLatin1Char(' ') + word;
		if (!current.isEmpty() && metrics.horizontalAdvance(candidate) > maxWidth) {
			lines << current;
			current = word;
		} else {
			current = candidate;
		}
	}
	if (!current.isEmpty())
		lines << current;
	if (lines.isEmpty())
		lines << text;
	if (lines.size() > 3)
		lines = lines.mid(0, 3);
	return lines;
}

qreal distanceToSegment(const QPointF &p, const QPointF &a, const QPointF &b)
{
	const qreal vx = b.x() - a.x();
	const qreal vy = b.y() - a.y();
	const qreal wx = p.x() - a.x();
	const qreal wy = p.y() - a.y();
	const qreal l2 = vx * vx + vy * vy;
	qreal t = 0;
	if (l2 > 0)
		t = std::clamp((wx * vx + wy * vy) / l2, 0.0, 1.0);
	return QLineF(p, QPointF(a.x() + vx * t, a.y() + vy * t)).length();
}

QPointF rectBoundaryPoint(const QRectF &rect, const QPointF &center,
	const QPointF &toward)
{
	const qreal dx = toward.x() - center.x();
	const qreal dy = toward.y() - center.y();
	if (qFuzzyIsNull(dx) && qFuzzyIsNull(dy))
		return center;
	const qreal tx = qFuzzyIsNull(dx) ? 1e9 : (rect.width() / 2) / std::abs(dx);
	const qreal ty = qFuzzyIsNull(dy) ? 1e9 : (rect.height() / 2) / std::abs(dy);
	const qreal t = std::min(tx, ty);
	return center + QPointF(dx * t, dy * t);
}

void drawArrow(QPainter &painter, const QPainterPath &path, const QColor &color, qreal width)
{
	painter.setBrush(Qt::NoBrush);
	painter.setPen(QPen(color, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	painter.drawPath(path);
	const QPointF tip = path.pointAtPercent(1.0);
	const QPointF back = path.pointAtPercent(0.985);
	const qreal angle = std::atan2(tip.y() - back.y(), tip.x() - back.x());
	const qreal size = 7.5;
	const qreal spread = 0.5;
	QPolygonF head;
	head << tip
		<< tip + QPointF(-size * std::cos(angle - spread), -size * std::sin(angle - spread))
		<< tip + QPointF(-size * std::cos(angle + spread), -size * std::sin(angle + spread));
	painter.setPen(Qt::NoPen);
	painter.setBrush(color);
	painter.drawPolygon(head);
}

} // namespace

class StateGraphCanvas : public QWidget {
public:
	StateGraphCanvas(const hdl::StateGraph &graph, const QString &themeId,
		QWidget *parent)
		: QWidget(parent), m_graph(graph), m_themeId(themeId)
	{
		setMouseTracking(true);
		setFocusPolicy(Qt::NoFocus);
		m_colors = colorsFor(themeId);
		rebuild();
	}

	std::function<void(int)> nodeActivated;
	std::function<void(int)> edgeActivated;

	void setConditionMode(int mode)
	{
		if (m_conditionMode == mode)
			return;
		m_conditionMode = mode;
		rebuild();
		update();
	}
	int conditionMode() const { return m_conditionMode; }

	void setLayoutMode(int mode)
	{
		if (m_layoutMode == mode)
			return;
		m_layoutMode = mode;
		rebuild();
		update();
	}
	int layoutMode() const { return m_layoutMode; }
	bool loopLayoutActive() const { return m_loopActive; }

	QPointF badgeCenter(int edgeIndex) const
	{
		for (const EdgeGeom &edge : m_edges) {
			if (edge.index == edgeIndex)
				return edge.numbered ? edge.labelRect.center() : QPointF();
		}
		return QPointF();
	}

	qreal badgeOwnLineDistance(int edgeIndex) const
	{
		for (const EdgeGeom &edge : m_edges) {
			if (edge.index != edgeIndex || !edge.numbered)
				continue;
			return pathDistance(edge.path, edge.labelRect.center());
		}
		return -1;
	}

	qreal badgeOtherLineClearance(int edgeIndex) const
	{
		for (const EdgeGeom &edge : m_edges) {
			if (edge.index != edgeIndex || !edge.numbered)
				continue;
			qreal best = 1e9;
			for (const EdgeGeom &other : m_edges) {
				if (other.index == edgeIndex)
					continue;
				best = std::min(best, pathDistance(other.path, edge.labelRect.center()));
			}
			return best;
		}
		return -1;
	}

	void applyTheme(const QString &themeId)
	{
		m_themeId = themeId;
		m_colors = colorsFor(themeId);
		rebuild();
		update();
	}

	void setSelectedEdge(int index)
	{
		if (m_selected == index)
			return;
		m_selected = index;
		update();
	}
	int selectedEdge() const { return m_selected; }

	QString conditionForEdge(int index) const
	{
		if (index < 0 || index >= m_graph.edges.size())
			return QString();
		const QString condition = m_graph.edges.at(index).condition;
		return condition.isEmpty() ? QStringLiteral("无条件（分支赋值）") : condition;
	}

	QString infoForEdge(int index) const
	{
		if (index < 0 || index >= m_graph.edges.size())
			return QString();
		const hdl::StateEdge &edge = m_graph.edges.at(index);
		const QString condition = edge.condition.isEmpty()
			? QStringLiteral("无条件（分支赋值）") : edge.condition;
		return QStringLiteral("条件 %1：%2\n%3 → %4 · 第 %5 行")
			.arg(index + 1).arg(condition)
			.arg(m_graph.nodes.at(edge.from).name,
				m_graph.nodes.at(edge.to).name)
			.arg(edge.line + 1);
	}

	QSize minimumSizeHint() const override { return QSize(320, 220); }

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		painter.setRenderHint(QPainter::TextAntialiasing, true);
		painter.fillRect(rect(), m_colors.background);
		fitTransform();
		painter.translate(m_offset);
		painter.scale(m_scale, m_scale);

		for (const EdgeGeom &edge : m_edges) {
			const bool selected = edge.index == m_selected;
			if (selected) {
				QColor halo = edge.color;
				halo.setAlpha(48);
				painter.setBrush(Qt::NoBrush);
				painter.setPen(QPen(halo, 7.0, Qt::SolidLine, Qt::RoundCap));
				painter.drawPath(edge.path);
			}
			drawArrow(painter, edge.path, edge.color, selected ? 2.8 : 1.7);
		}
		for (const EdgeGeom &edge : m_edges)
			drawEdgeLabel(painter, edge);
		for (const NodeGeom &node : m_nodes)
			drawNode(painter, node);
		drawLegend(painter);
	}

	void resizeEvent(QResizeEvent *event) override
	{
		QWidget::resizeEvent(event);
		fitTransform();
	}

	void mouseMoveEvent(QMouseEvent *event) override
	{
		const int hit = hitTest(event->pos());
		setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
	}

	void mousePressEvent(QMouseEvent *event) override
	{
		if (event->button() != Qt::LeftButton)
			return;
		fitTransform();
		const QPointF logical = (event->pos() - m_offset) / m_scale;
		const int node = nodeAt(logical);
		if (node >= 0) {
			if (nodeActivated)
				nodeActivated(node);
			return;
		}
		const int edge = edgeAt(logical);
		if (edge >= 0) {
			setSelectedEdge(edge);
			if (edgeActivated)
				edgeActivated(edge);
		}
	}

	void leaveEvent(QEvent *event) override
	{
		setCursor(Qt::ArrowCursor);
		QWidget::leaveEvent(event);
	}

private:
	struct NodeGeom {
		int graphIndex = -1;
		QRectF rect;
		int orderPos = -1;
		bool top = true;
	};

	struct EdgeGeom {
		int index = -1;
		QPainterPath path;
		QColor color;
		QRectF labelRect;
		QPointF labelPoint;
		QStringList lines;
		bool numbered = false;
		int number = 0;
	};

	void rebuild()
	{
		m_nodes.clear();
		m_edges.clear();
		m_loopActive = false;
		m_bounds = QRectF();
		m_legendTop = 0;
		if (m_graph.nodes.isEmpty())
			return;
		if (m_layoutMode == StateGraphView::LoopLayout && buildLoopLayout()) {
			fitTransform();
			return;
		}
		m_nodes.clear();
		m_edges.clear();
		rebuildSimple();
	}

	void rebuildSimple()
	{
		m_nodes.clear();
		m_edges.clear();
		const int count = m_graph.nodes.size();
		if (count <= 0)
			return;
		QVector<int> order;
		QSet<int> used;
		int cur = 0;
		for (int i = 0; i < count; ++i) {
			bool incoming = false;
			for (const hdl::StateEdge &edge : m_graph.edges) {
				if (edge.to == i) {
					incoming = true;
					break;
				}
			}
			if (!incoming) {
				cur = i;
				break;
			}
		}
		while (order.size() < count) {
			if (!used.contains(cur)) {
				order << cur;
				used << cur;
			}
			int next = -1;
			for (const hdl::StateEdge &edge : m_graph.edges) {
				if (edge.from == cur && !used.contains(edge.to)) {
					next = edge.to;
					break;
				}
			}
			if (next < 0) {
				for (int i = 0; i < count; ++i) {
					if (!used.contains(i)) {
						next = i;
						break;
					}
				}
			}
			if (next < 0)
				break;
			cur = next;
		}
		QVector<int> orderPos(count, -1);
		for (int i = 0; i < order.size(); ++i)
			orderPos[order.at(i)] = i;
		const int topCount = std::max(1, (count + 1) / 2);
		const qreal bottomY = kTopY + kRowGap;
		for (int pos = 0; pos < order.size(); ++pos) {
			const int nodeIndex = order.at(pos);
			const bool top = pos < topCount;
			const int slot = top ? pos : count - 1 - pos;
			NodeGeom node;
			node.graphIndex = nodeIndex;
			node.orderPos = pos;
			node.top = top;
			node.rect = QRectF(kLeft + slot * (kNodeWidth + kColumnGap),
				top ? kTopY : bottomY, kNodeWidth, kNodeHeight);
			m_nodes.append(node);
		}
		QRectF bounds;
		for (const NodeGeom &node : m_nodes)
			bounds = bounds.isNull() ? node.rect : bounds.united(node.rect);
		QVector<QRectF> occupied;
		for (const NodeGeom &node : m_nodes)
			occupied << node.rect.adjusted(-5, -5, 5, 5);

		for (int i = 0; i < m_graph.edges.size(); ++i) {
			const hdl::StateEdge &edge = m_graph.edges.at(i);
			const int fromPos = orderPos.value(edge.from, 0);
			const int toPos = orderPos.value(edge.to, 0);
			const NodeGeom *fromNode = nodeForGraphIndex(edge.from);
			const NodeGeom *toNode = nodeForGraphIndex(edge.to);
			if (!fromNode || !toNode)
				continue;
			QPainterPath path;
			QPointF start;
			QPointF end;
			const bool cycle = toPos == fromPos + 1 || (fromPos == count - 1 && toPos == 0);
			const bool closing = fromPos == count - 1 && toPos == 0;
			QColor color = m_colors.blue;
			if (closing)
				color = m_colors.green;
			else if (!cycle)
				color = toPos > fromPos ? m_colors.green : m_colors.warm;
			if (fromNode->top && toNode->top && toPos == fromPos + 1) {
				start = QPointF(fromNode->rect.right(), fromNode->rect.center().y());
				end = QPointF(toNode->rect.left(), toNode->rect.center().y());
				path.moveTo(start);
				path.lineTo(end);
			} else if (!fromNode->top && !toNode->top && toPos == fromPos + 1) {
				start = QPointF(fromNode->rect.left(), fromNode->rect.center().y());
				end = QPointF(toNode->rect.right(), toNode->rect.center().y());
				path.moveTo(start);
				path.lineTo(end);
			} else if (fromNode->top && toNode->top) {
				start = QPointF(fromNode->rect.center().x(), fromNode->rect.top());
				end = QPointF(toNode->rect.center().x(), toNode->rect.top());
				const qreal lift = 88;
				path.moveTo(start);
				path.cubicTo(start + QPointF(0, -lift), end + QPointF(0, -lift), end);
			} else if (!fromNode->top && !toNode->top) {
				start = QPointF(fromNode->rect.center().x(), fromNode->rect.bottom());
				end = QPointF(toNode->rect.center().x(), toNode->rect.bottom());
				const qreal drop = 88;
				path.moveTo(start);
				path.cubicTo(start + QPointF(0, drop), end + QPointF(0, drop), end);
			} else {
				const bool forward = toNode->rect.center().x() >= fromNode->rect.center().x();
				start = QPointF(fromNode->rect.center().x(),
					forward ? fromNode->rect.top() : fromNode->rect.bottom());
				end = QPointF(toNode->rect.center().x(),
					forward ? toNode->rect.bottom() : toNode->rect.top());
				const qreal midY = (start.y() + end.y()) / 2;
				path.moveTo(start);
				path.cubicTo(QPointF(start.x(), midY), QPointF(end.x(), midY), end);
			}
			EdgeGeom geom;
			geom.index = i;
			geom.path = path;
			geom.color = color;
			geom.number = i + 1;
			const QString condition = edge.condition.trimmed();
			QFont labelFont = uiFont(11);
			const bool fits = !condition.isEmpty()
				&& QFontMetricsF(labelFont).horizontalAdvance(condition) <= kSmartMaxWidth;
			const bool numbered = m_conditionMode == StateGraphView::Indexed
				|| (m_conditionMode == StateGraphView::Smart && !fits);
			geom.numbered = numbered;
			QVector<QRectF> candidates;
			const bool sameRowAdjacent = fromNode->top == toNode->top
				&& toPos == fromPos + 1;
			if (numbered) {
				const qreal radius = 9.5;
				const auto addPoint = [&](const QPointF &point) {
					candidates << QRectF(point.x() - radius, point.y() - radius,
						radius * 2, radius * 2);
				};
				if (sameRowAdjacent)
					addPoint(path.pointAtPercent(0.5));
				for (qreal t : {0.38, 0.62, 0.28, 0.72})
					addPoint(path.pointAtPercent(t));
				geom.lines = QStringList{QString::number(i + 1)};
			} else {
				const QString text = condition.isEmpty() ? QStringLiteral("—") : condition;
				geom.lines = wrapText(text, labelFont, 210);
				QFontMetricsF metrics(labelFont);
				qreal width = 0;
				for (const QString &line : geom.lines)
					width = std::max(width, metrics.horizontalAdvance(line));
				const qreal height = geom.lines.size() * metrics.height() + 6;
				const auto addCenter = [&](const QPointF &center) {
					candidates << QRectF(center.x() - width / 2 - 6,
						center.y() - height / 2, width + 12, height);
				};
				if (sameRowAdjacent) {
					const qreal midX = (fromNode->rect.center().x()
						+ toNode->rect.center().x()) / 2;
					addCenter(QPointF(midX, fromNode->top
						? fromNode->rect.top() - height / 2 - 8
						: fromNode->rect.bottom() + height / 2 + 8));
				}
				for (qreal t : {0.5, 0.38, 0.62, 0.28, 0.72})
					addCenter(path.pointAtPercent(t));
			}
			geom.labelRect = freeLabelRect(candidates, occupied);
			geom.labelPoint = geom.labelRect.center();
			occupied << geom.labelRect.adjusted(-3, -3, 3, 3);
			bounds = bounds.united(geom.labelRect);
			bounds = bounds.united(path.controlPointRect());
			m_edges.append(geom);
		}
		bounds = bounds.adjusted(-24, -24, 24, 24);
		m_legendTop = bounds.bottom() + 22;
		bounds.setBottom(m_legendTop + 22);
		m_bounds = bounds;
		fitTransform();
	}

	bool buildLoopLayout()
	{
		struct Cycle {
			QVector<int> nodes;
			QVector<int> edges;
		};

		const int nodeCount = int(m_graph.nodes.size());
		const int edgeCount = int(m_graph.edges.size());
		if (nodeCount < 4 || edgeCount < 4 || nodeCount > 100 || edgeCount > 300)
			return false;

		QVector<QVector<QPair<int, int>>> adjacency(nodeCount);
		for (int i = 0; i < edgeCount; ++i) {
			const hdl::StateEdge &edge = m_graph.edges.at(i);
			if (edge.from >= 0 && edge.from < nodeCount && edge.to >= 0
				&& edge.to < nodeCount && edge.from != edge.to) {
				adjacency[edge.from].append(qMakePair(edge.to, i));
			}
		}

		QVector<Cycle> cycles;
		constexpr int kMaxCycles = 200;
		constexpr int kMaxDfsSteps = 200000;
		int dfsSteps = 0;
		bool aborted = false;
		std::function<void(int, int, QVector<int> &, QVector<int> &, QVector<bool> &)> dfs;
		dfs = [&](int start, int current, QVector<int> &nodes, QVector<int> &edges,
			QVector<bool> &onPath) {
			if (aborted || cycles.size() >= kMaxCycles)
				return;
			if (++dfsSteps > kMaxDfsSteps) {
				aborted = true;
				return;
			}
			for (const QPair<int, int> &nextInfo : adjacency.at(current)) {
				const int next = nextInfo.first;
				const int edgeIndex = nextInfo.second;
				if (next == start) {
					if (edges.size() >= 2) {
						Cycle cycle;
						cycle.nodes = nodes;
						cycle.edges = edges;
						cycle.edges.append(edgeIndex);
						cycles.append(cycle);
					}
					continue;
				}
				if (next < start || onPath.at(next) || nodes.size() >= nodeCount)
					continue;
				onPath[next] = true;
				nodes.append(next);
				edges.append(edgeIndex);
				dfs(start, next, nodes, edges, onPath);
				edges.removeLast();
				nodes.removeLast();
				onPath[next] = false;
			}
		};
		for (int start = 0; start < nodeCount && cycles.size() < kMaxCycles; ++start) {
			QVector<int> nodes;
			nodes.append(start);
			QVector<int> edges;
			QVector<bool> onPath(nodeCount, false);
			onPath[start] = true;
			dfs(start, start, nodes, edges, onPath);
		}
		if (aborted)
			return false;

		int bestA = -1;
		int bestB = -1;
		int bestShared = -1;
		int bestScore = -1;
		for (int i = 0; i < cycles.size(); ++i) {
			const Cycle &a = cycles.at(i);
			if (a.edges.size() < 3)
				continue;
			for (int j = i + 1; j < cycles.size(); ++j) {
				const Cycle &b = cycles.at(j);
				if (b.edges.size() < 3)
					continue;
				int shared = -1;
				int sharedCount = 0;
				for (int edgeIndex : a.edges) {
					if (b.edges.contains(edgeIndex)) {
						shared = edgeIndex;
						++sharedCount;
						if (sharedCount > 1)
							break;
					}
				}
				if (sharedCount != 1)
					continue;
				const int score = int(a.edges.size() + b.edges.size());
				if (score > bestScore) {
					bestScore = score;
					bestA = i;
					bestB = j;
					bestShared = shared;
				}
			}
		}
		if (bestA < 0 || bestB < 0 || bestShared < 0)
			return false;

		const Cycle &cycleA = cycles.at(bestA);
		const Cycle &cycleB = cycles.at(bestB);
		const bool aIsMain = cycleA.edges.size() >= cycleB.edges.size();
		const Cycle &mainCycle = aIsMain ? cycleA : cycleB;
		const Cycle &smallCycle = aIsMain ? cycleB : cycleA;
		const hdl::StateEdge &sharedEdge = m_graph.edges.at(bestShared);
		const int mainStart = sharedEdge.from;
		const int sharedTo = sharedEdge.to;

		auto chainNodes = [&](const Cycle &cycle, QVector<int> *chain) {
			const int sharedPos = cycle.edges.indexOf(bestShared);
			if (sharedPos < 0)
				return false;
			const int count = int(cycle.nodes.size());
			chain->clear();
			for (int k = 2; k < count; ++k)
				chain->append(cycle.nodes.at((sharedPos + k) % count));
			return true;
		};
		QVector<int> topChain;
		QVector<int> bottomChain;
		if (!chainNodes(mainCycle, &topChain)
			|| !chainNodes(smallCycle, &bottomChain))
			return false;
		if (topChain.isEmpty() || bottomChain.isEmpty())
			return false;

		QSet<int> topSet;
		for (int node : topChain)
			topSet.insert(node);
		QSet<int> covered;
		covered.insert(mainStart);
		covered.insert(sharedTo);
		for (int node : topChain) {
			if (node == mainStart || node == sharedTo)
				return false;
			covered.insert(node);
		}
		for (int node : bottomChain) {
			if (node == mainStart || node == sharedTo || topSet.contains(node))
				return false;
			covered.insert(node);
		}
		if (covered.size() != nodeCount)
			return false;

		const QFont nameFont = uiFont(15, true);
		const QFont smallFont = uiFont(10);
		const QFontMetricsF nameMetrics(nameFont);
		const QFontMetricsF smallMetrics(smallFont);
		QVector<qreal> widths(nodeCount, 120.0);
		qreal maxWidth = 120.0;
		for (int i = 0; i < nodeCount; ++i) {
			const hdl::StateNode &node = m_graph.nodes.at(i);
			qreal width = std::max<qreal>(120.0,
				nameMetrics.horizontalAdvance(node.name) + 32.0);
			if (!node.tag.isEmpty())
				width += smallMetrics.horizontalAdvance(node.tag) + 18.0;
			width = std::min<qreal>(240.0, width);
			widths[i] = width;
			maxWidth = std::max(maxWidth, width);
		}

		constexpr qreal kBoxHeight = 40.0;
		constexpr qreal kMargin = 40.0;
		constexpr qreal kTopRowY = 70.0;
		constexpr qreal kMiddleRowY = 180.0;
		constexpr qreal kBottomRowY = 290.0;
		const qreal pitch = maxWidth + 40.0;
		const int columns = std::max(2, std::max(int(topChain.size()),
			int(bottomChain.size())));
		const qreal left = kMargin + maxWidth / 2.0;
		auto columnX = [&](qreal column) { return left + column * pitch; };
		auto addNode = [&](int graphIndex, qreal column, qreal y) {
			NodeGeom node;
			node.graphIndex = graphIndex;
			node.rect = QRectF(columnX(column) - widths.at(graphIndex) / 2.0,
				y - kBoxHeight / 2.0, widths.at(graphIndex), kBoxHeight);
			node.top = qFuzzyCompare(y, kTopRowY);
			m_nodes.append(node);
		};
		auto placeChain = [&](const QVector<int> &chain, qreal y) {
			const int count = int(chain.size());
			for (int i = 0; i < count; ++i) {
				const qreal column = count == 1 ? (columns - 1) / 2.0
					: i * (columns - 1) / qreal(count - 1);
				addNode(chain.at(i), column, y);
			}
		};
		placeChain(topChain, kTopRowY);
		placeChain(bottomChain, kBottomRowY);
		addNode(mainStart, columns - 1, kMiddleRowY);
		addNode(sharedTo, 0, kMiddleRowY);

		QSet<int> topEdges;
		QSet<int> bottomEdges;
		auto collectChainEdges = [&](const Cycle &cycle, QSet<int> *set) {
			const int sharedPos = cycle.edges.indexOf(bestShared);
			if (sharedPos < 0)
				return;
			const int count = int(cycle.edges.size());
			for (int k = 1; k < count; ++k)
				set->insert(cycle.edges.at((sharedPos + k) % count));
		};
		collectChainEdges(mainCycle, &topEdges);
		collectChainEdges(smallCycle, &bottomEdges);

		const int mainFinish = topChain.first();
		auto colorFor = [&](int from, int to) {
			if (to == mainFinish || from == mainFinish)
				return m_colors.green;
			if (to == mainStart)
				return m_colors.warm;
			return m_colors.blue;
		};

		QRectF bounds;
		for (const NodeGeom &node : m_nodes)
			bounds = bounds.isNull() ? node.rect : bounds.united(node.rect);

		auto nodeHits = [&](const QPainterPath &path) {
			int hits = 0;
			for (int i = 0; i <= 32; ++i) {
				const QPointF point = path.pointAtPercent(i / 32.0);
				for (const NodeGeom &node : m_nodes) {
					if (node.rect.adjusted(-4, -4, 4, 4).contains(point)) {
						++hits;
						break;
					}
				}
			}
			return hits;
		};

		int reverseCount = 0;
		for (int i = 0; i < edgeCount; ++i) {
			const hdl::StateEdge &edge = m_graph.edges.at(i);
			if (edge.from == edge.to)
				continue;
			const NodeGeom *fromNode = nodeForGraphIndex(edge.from);
			const NodeGeom *toNode = nodeForGraphIndex(edge.to);
			if (!fromNode || !toNode)
				continue;
			const QPointF start = rectBoundaryPoint(fromNode->rect,
				fromNode->rect.center(), toNode->rect.center());
			const QPointF end = rectBoundaryPoint(toNode->rect,
				toNode->rect.center(), fromNode->rect.center());
			const QPointF middle((start.x() + end.x()) / 2.0,
				(start.y() + end.y()) / 2.0);
			QPainterPath path;
			path.moveTo(start);
			if (i == bestShared) {
				path.quadTo(middle + QPointF(0, 4), end);
			} else if (edge.from == sharedTo && edge.to == mainStart) {
				path.quadTo(middle + QPointF(0, -45 - 12 * reverseCount), end);
				++reverseCount;
			} else if (topEdges.contains(i)) {
				const bool fromTop = topSet.contains(edge.from);
				const bool toTop = topSet.contains(edge.to);
				QPointF control = middle;
				if (fromTop && toTop)
					control += QPointF(0, -14);
				else if (edge.from == sharedTo || edge.to == sharedTo)
					control += QPointF(-14, 0);
				else
					control += QPointF(14, 0);
				path.quadTo(control, end);
			} else if (bottomEdges.contains(i)) {
				const bool fromBottom = !topSet.contains(edge.from)
					&& edge.from != mainStart && edge.from != sharedTo;
				const bool toBottom = !topSet.contains(edge.to)
					&& edge.to != mainStart && edge.to != sharedTo;
				QPointF control = middle;
				if (fromBottom && toBottom)
					control += QPointF(0, 14);
				else if (edge.from == sharedTo || edge.to == sharedTo)
					control += QPointF(-14, 0);
				else
					control += QPointF(14, 0);
				path.quadTo(control, end);
			} else {
				const QLineF line(start, end);
				const qreal length = line.length();
				const QPointF perpendicular = length > 0
					? QPointF(-(end.y() - start.y()) / length,
						(end.x() - start.x()) / length)
					: QPointF();
				QPainterPath first;
				first.moveTo(start);
				first.quadTo(middle + perpendicular * 26.0, end);
				QPainterPath second;
				second.moveTo(start);
				second.quadTo(middle - perpendicular * 26.0, end);
				path = nodeHits(first) <= nodeHits(second) ? first : second;
			}

			EdgeGeom geom;
			geom.index = i;
			geom.path = path;
			geom.color = colorFor(edge.from, edge.to);
			geom.number = i + 1;
			m_edges.append(geom);
			bounds = bounds.united(path.controlPointRect());
		}

		QVector<QRectF> nodeObstacles;
		for (const NodeGeom &node : m_nodes)
			nodeObstacles << node.rect.adjusted(-6, -6, 6, 6);
		QVector<QRectF> occupied = nodeObstacles;
		QVector<QRectF> badgeRects;

		for (EdgeGeom &edge : m_edges) {
			const hdl::StateEdge &source = m_graph.edges.at(edge.index);
			const QFont labelFont = uiFont(11);
			const QString condition = source.condition.trimmed();
			const bool fits = !condition.isEmpty()
				&& QFontMetricsF(labelFont).horizontalAdvance(condition)
					<= kSmartMaxWidth;
			const bool numbered = m_conditionMode == StateGraphView::Indexed
				|| (m_conditionMode == StateGraphView::Smart && !fits);
			edge.numbered = numbered;
			if (numbered) {
				constexpr qreal kRadius = 9.5;
				constexpr qreal kLineTarget = 28.0;
				QPointF bestPoint;
				qreal bestClearance = -1;
				qreal bestMidDistance = 1e9;
				for (int pass = 0; pass < 2 && bestClearance < 0; ++pass) {
					for (int step = 4; step <= 28; ++step) {
						const qreal percent = step / 32.0;
						const QPointF point = edge.path.pointAtPercent(percent);
						const QRectF rect(point.x() - kRadius, point.y() - kRadius,
							kRadius * 2, kRadius * 2);
						bool blocked = false;
						for (const QRectF &obstacle : nodeObstacles) {
							if (rect.intersects(obstacle)) {
								blocked = true;
								break;
							}
						}
						if (blocked)
							continue;
						if (pass == 0) {
							for (const QRectF &badge : badgeRects) {
								if (rect.adjusted(-16, -16, 16, 16).intersects(badge)) {
									blocked = true;
									break;
								}
							}
						}
						if (blocked)
							continue;
						qreal clearance = 1e9;
						for (const EdgeGeom &other : m_edges) {
							if (other.index == edge.index)
								continue;
							clearance = std::min(clearance,
								pathDistance(other.path, point));
						}
						const qreal midDistance = std::abs(percent - 0.5);
						const bool better = bestClearance < 0
							|| (clearance >= kLineTarget
								&& (bestClearance < kLineTarget
									|| midDistance < bestMidDistance))
							|| (clearance < kLineTarget && bestClearance < kLineTarget
								&& clearance > bestClearance);
						if (better) {
							bestPoint = point;
							bestClearance = clearance;
							bestMidDistance = midDistance;
						}
					}
				}
				if (bestClearance < 0)
					bestPoint = edge.path.pointAtPercent(0.5);
				edge.labelRect = QRectF(bestPoint.x() - kRadius,
					bestPoint.y() - kRadius, kRadius * 2, kRadius * 2);
				edge.labelPoint = bestPoint;
				edge.lines = QStringList{QString::number(edge.number)};
				badgeRects << edge.labelRect;
				occupied << edge.labelRect.adjusted(-16, -16, 16, 16);
			} else {
				const QString text = condition.isEmpty() ? QStringLiteral("—")
					: condition;
				edge.lines = wrapText(text, labelFont, 210);
				const QFontMetricsF metrics(labelFont);
				qreal width = 0;
				for (const QString &line : edge.lines)
					width = std::max(width, metrics.horizontalAdvance(line));
				const qreal height = edge.lines.size() * metrics.height() + 6;
				QVector<QRectF> candidates;
				for (qreal t : {0.5, 0.38, 0.62, 0.28, 0.72}) {
					const QPointF center = edge.path.pointAtPercent(t);
					candidates << QRectF(center.x() - width / 2 - 6,
						center.y() - height / 2, width + 12, height);
				}
				edge.labelRect = freeLabelRect(candidates, occupied);
				edge.labelPoint = edge.labelRect.center();
				occupied << edge.labelRect.adjusted(-3, -3, 3, 3);
			}
			bounds = bounds.united(edge.labelRect);
		}

		bounds = bounds.adjusted(-24, -24, 24, 24);
		m_legendTop = bounds.bottom() + 22;
		bounds.setBottom(m_legendTop + 22);
		m_bounds = bounds;
		m_loopActive = true;
		return true;
	}

	void fitTransform()
	{
		if (m_bounds.isNull() || width() <= 0 || height() <= 0) {
			m_scale = 1.0;
			m_offset = QPointF();
			return;
		}
		const qreal sx = width() / m_bounds.width();
		const qreal sy = height() / m_bounds.height();
		m_scale = std::clamp(std::min(sx, sy), 0.25, 1.25);
		m_offset = QPointF(width() / 2.0 - m_bounds.center().x() * m_scale,
			height() / 2.0 - m_bounds.center().y() * m_scale);
	}

	QRectF freeLabelRect(const QVector<QRectF> &bases, const QVector<QRectF> &occupied) const
	{
		static const QPointF offsets[] = {
			QPointF(0, 0), QPointF(0, -22), QPointF(0, 22),
			QPointF(0, -42), QPointF(0, 42), QPointF(-70, 0), QPointF(70, 0),
			QPointF(0, -64), QPointF(0, 64), QPointF(-96, 0), QPointF(96, 0),
			QPointF(-64, -32), QPointF(64, 32), QPointF(-64, 32), QPointF(64, -32)
		};
		for (const QRectF &base : bases) {
			for (const QPointF &offset : offsets) {
				const QRectF candidate = base.translated(offset);
				bool clash = false;
				for (const QRectF &rect : occupied) {
					if (candidate.intersects(rect)) {
						clash = true;
						break;
					}
				}
				if (!clash)
					return candidate;
			}
		}
		return bases.isEmpty() ? QRectF() : bases.first();
	}

	qreal pathDistance(const QPainterPath &path, const QPointF &point) const
	{
		if (path.isEmpty())
			return 1e9;
		qreal best = 1e9;
		QPointF previous = path.pointAtPercent(0.0);
		constexpr int kSamples = 48;
		for (int i = 1; i <= kSamples; ++i) {
			const QPointF current = path.pointAtPercent(i / qreal(kSamples));
			best = std::min(best, distanceToSegment(point, previous, current));
			previous = current;
		}
		return best;
	}

	const NodeGeom *nodeForGraphIndex(int graphIndex) const
	{
		for (const NodeGeom &node : m_nodes) {
			if (node.graphIndex == graphIndex)
				return &node;
		}
		return nullptr;
	}

	void drawNode(QPainter &painter, const NodeGeom &node) const
	{
		const hdl::StateNode &state = m_graph.nodes.at(node.graphIndex);
		const bool loop = m_layoutMode == StateGraphView::LoopLayout && m_loopActive;
		painter.setPen(QPen(m_colors.border, 1.1));
		painter.setBrush(m_colors.panel);
		painter.drawRoundedRect(node.rect, loop ? 16 : 4, loop ? 16 : 4);
		if (loop) {
			QFont nameFont = uiFont(15, true);
			QFont smallFont = uiFont(10);
			QFontMetricsF nameMetrics(nameFont);
			QFontMetricsF smallMetrics(smallFont);
			QRectF nameRect(node.rect.left() + 16, node.rect.top(),
				node.rect.width() - 32, node.rect.height());
			if (!state.tag.isEmpty()) {
				const qreal tagWidth = smallMetrics.horizontalAdvance(state.tag);
				nameRect.setRight(node.rect.right() - 16 - tagWidth - 10);
				painter.setFont(smallFont);
				painter.setPen(m_colors.muted);
				painter.drawText(QRectF(node.rect.right() - 16 - tagWidth,
					node.rect.top(), tagWidth, node.rect.height()),
					Qt::AlignRight | Qt::AlignVCenter, state.tag);
			}
			QString shown = state.name;
			if (nameMetrics.horizontalAdvance(shown) > nameRect.width())
				shown = nameMetrics.elidedText(shown, Qt::ElideRight, nameRect.width());
			painter.setFont(nameFont);
			painter.setPen(m_colors.text);
			painter.drawText(nameRect, Qt::AlignLeft | Qt::AlignVCenter, shown);
			return;
		}
		QFont nameFont = uiFont(13, true);
		QFontMetricsF metrics(nameFont);
		const qreal maxWidth = node.rect.width() - 20;
		if (metrics.horizontalAdvance(state.name) > maxWidth && maxWidth > 0) {
			const int adjusted = std::max(8, static_cast<int>(
				nameFont.pixelSize() * maxWidth / metrics.horizontalAdvance(state.name)));
			nameFont.setPixelSize(adjusted);
		}
		painter.setFont(nameFont);
		painter.setPen(m_colors.text);
		painter.drawText(QRectF(node.rect.left() + 10, node.rect.top() + 4,
			node.rect.width() - 20, 26), Qt::AlignLeft | Qt::AlignVCenter, state.name);
		QFont small = uiFont(9);
		painter.setFont(small);
		painter.setPen(m_colors.muted);
		if (!state.tag.isEmpty()) {
			painter.drawText(QRectF(node.rect.left() + 10, node.rect.bottom() - 18,
				node.rect.width() - 60, 15), Qt::AlignLeft | Qt::AlignVCenter,
				state.tag);
		}
		painter.setPen(m_colors.faint);
		painter.drawText(QRectF(node.rect.right() - 46, node.rect.bottom() - 18,
			38, 15), Qt::AlignRight | Qt::AlignVCenter,
			QString::number(state.line + 1));
	}

	void drawEdgeLabel(QPainter &painter, const EdgeGeom &edge) const
	{
		if (edge.numbered) {
			const bool selected = edge.index == m_selected;
			const QPointF center = edge.labelRect.center();
			const qreal radius = edge.labelRect.width() / 2;
			painter.setPen(QPen(edge.color, 1.4));
			painter.setBrush(selected ? edge.color : m_colors.panel);
			painter.drawEllipse(center, radius, radius);
			painter.setPen(selected ? m_colors.panel : edge.color);
			painter.setFont(uiFont(10, true));
			painter.drawText(edge.labelRect, Qt::AlignCenter,
				QString::number(edge.number));
			return;
		}
		painter.setPen(Qt::NoPen);
		painter.setBrush(m_colors.background);
		painter.drawRoundedRect(edge.labelRect, 3, 3);
		painter.setFont(uiFont(11));
		painter.setPen(edge.color);
		QFontMetricsF metrics(painter.font());
		const qreal lineHeight = metrics.height();
		qreal y = edge.labelRect.top() + 3;
		for (const QString &line : edge.lines) {
			painter.drawText(QRectF(edge.labelRect.left() + 6, y,
				edge.labelRect.width() - 12, lineHeight),
				Qt::AlignCenter, line);
			y += lineHeight;
		}
	}

	void drawLegend(QPainter &painter) const
	{
		painter.setFont(uiFont(10));
		const QFontMetricsF metrics(painter.font());
		const qreal y = m_legendTop;
		qreal x = m_bounds.left() + 8;
		const auto sample = [&](const QColor &color, const QString &text) {
			painter.setPen(QPen(color, 2));
			painter.drawLine(QPointF(x, y), QPointF(x + 26, y));
			painter.setPen(m_colors.muted);
			painter.drawText(QPointF(x + 32, y + metrics.ascent() / 2 - 1), text);
			x += 32 + metrics.horizontalAdvance(text) + 22;
		};
		sample(m_colors.blue, QStringLiteral("推进"));
		sample(m_colors.green, QStringLiteral("收尾 / 向前"));
		sample(m_colors.warm, QStringLiteral("回跳"));
	}

	int nodeAt(const QPointF &logical) const
	{
		for (const NodeGeom &node : m_nodes) {
			if (node.rect.contains(logical))
				return node.graphIndex;
		}
		return -1;
	}

	int edgeAt(const QPointF &logical) const
	{
		for (const EdgeGeom &edge : m_edges) {
			if (edge.labelRect.contains(logical))
				return edge.index;
			for (int i = 0; i <= 48; ++i) {
				const QPointF point = edge.path.pointAtPercent(i / 48.0);
				if (QLineF(point, logical).length() <= 8.0 / std::max(0.3, m_scale))
					return edge.index;
			}
		}
		return -1;
	}

	int hitTest(const QPoint &pos)
	{
		fitTransform();
		const QPointF logical = (pos - m_offset) / m_scale;
		if (nodeAt(logical) >= 0)
			return 1;
		if (edgeAt(logical) >= 0)
			return 2;
		return -1;
	}

	hdl::StateGraph m_graph;
	QString m_themeId;
	CanvasColors m_colors;
	int m_conditionMode = StateGraphView::Indexed;
	int m_layoutMode = StateGraphView::LoopLayout;
	bool m_loopActive = false;
	int m_selected = -1;
	qreal m_scale = 1.0;
	QPointF m_offset;
	QRectF m_bounds;
	qreal m_legendTop = 0;
	QVector<NodeGeom> m_nodes;
	QVector<EdgeGeom> m_edges;
};

StateGraphView::StateGraphView(const hdl::StateGraph &graph, const QString &filePath,
	const QString &themeId, QWidget *parent)
	: QWidget(parent), m_graph(graph), m_filePath(filePath), m_themeId(themeId)
{
	setObjectName(QStringLiteral("stateGraphView"));
	setWindowFlags(Qt::Tool | Qt::FramelessWindowHint);
	setMinimumSize(760, 400);
	setFocusPolicy(Qt::StrongFocus);
	setAttribute(Qt::WA_DeleteOnClose, false);
	buildUi();
	updateColors();
	updateTitle();
	if (QScreen *screen = QGuiApplication::screenAt(QCursor::pos()))
		resize(std::min(1080, screen->availableGeometry().width() - 80),
			std::min(700, screen->availableGeometry().height() - 80));
	else
		resize(1000, 660);
}

StateGraphView::~StateGraphView()
{
	installDismissFilter(false);
}

void StateGraphView::buildUi()
{
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	m_header = new QFrame(this);
	m_header->setObjectName(QStringLiteral("stateGraphHeader"));
	m_header->installEventFilter(this);
	auto *headerLayout = new QVBoxLayout(m_header);
	headerLayout->setContentsMargins(12, 5, 8, 5);
	headerLayout->setSpacing(2);

	m_titleRow = new QWidget(m_header);
	m_titleRow->installEventFilter(this);
	auto *titleLayout = new QHBoxLayout(m_titleRow);
	titleLayout->setContentsMargins(0, 0, 0, 0);
	titleLayout->setSpacing(8);
	m_title = new QLabel(m_titleRow);
	m_title->setObjectName(QStringLiteral("stateGraphTitle"));
	QFont titleFont = m_title->font();
	titleFont.setBold(true);
	m_title->setFont(titleFont);
	m_title->setAttribute(Qt::WA_TransparentForMouseEvents, true);
	titleLayout->addWidget(m_title);
	titleLayout->addStretch(1);

	m_pinButton = new QToolButton(m_titleRow);
	m_pinButton->setObjectName(QStringLiteral("stateGraphPin"));
	m_pinButton->setText(QStringLiteral("固定"));
	m_pinButton->setCheckable(true);
	m_pinButton->setAutoRaise(true);
	m_pinButton->setToolTip(QStringLiteral("F2 固定窗口（固定后点击其他位置不关闭）"));
	titleLayout->addWidget(m_pinButton);

	m_expandButton = new QToolButton(m_titleRow);
	m_expandButton->setObjectName(QStringLiteral("stateGraphExpand"));
	m_expandButton->setText(QStringLiteral("放大"));
	m_expandButton->setAutoRaise(true);
	m_expandButton->setToolTip(QStringLiteral("在标签页中打开"));
	titleLayout->addWidget(m_expandButton);

	m_closeButton = new QToolButton(m_titleRow);
	m_closeButton->setObjectName(QStringLiteral("stateGraphClose"));
	m_closeButton->setText(QStringLiteral("×"));
	m_closeButton->setAutoRaise(true);
	m_closeButton->setToolTip(QStringLiteral("关闭（Esc）"));
	titleLayout->addWidget(m_closeButton);

	m_metaRow = new QWidget(m_header);
	m_metaRow->installEventFilter(this);
	auto *metaLayout = new QHBoxLayout(m_metaRow);
	metaLayout->setContentsMargins(0, 0, 0, 0);
	metaLayout->setSpacing(8);
	m_subtitle = new QLabel(m_metaRow);
	m_subtitle->setObjectName(QStringLiteral("stateGraphSubtitle"));
	QFont subtitleFont = m_subtitle->font();
	subtitleFont.setPointSizeF(std::max(7.0, subtitleFont.pointSizeF() - 1.5));
	m_subtitle->setFont(subtitleFont);
	m_subtitle->setAttribute(Qt::WA_TransparentForMouseEvents, true);
	metaLayout->addWidget(m_subtitle);
	metaLayout->addStretch(1);

	auto *layoutLabel = new QLabel(QStringLiteral("布局"), m_metaRow);
	metaLayout->addWidget(layoutLabel);
	m_layoutCombo = new QComboBox(m_metaRow);
	m_layoutCombo->setObjectName(QStringLiteral("stateGraphLayout"));
	m_layoutCombo->addItem(QStringLiteral("简单布局"));
	m_layoutCombo->addItem(QStringLiteral("环路布局"));
	m_layoutCombo->setCurrentIndex(LoopLayout);
	m_layoutCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	m_layoutCombo->setMinimumWidth(m_layoutCombo->sizeHint().width() + 16);
	m_layoutCombo->setToolTip(QStringLiteral(
		"布局：简单布局 / 环路布局（双环 8 字；无共享边时回退简单布局）"));
	metaLayout->addWidget(m_layoutCombo);

	auto *modeLabel = new QLabel(QStringLiteral("条件"), m_metaRow);
	metaLayout->addWidget(modeLabel);
	m_modeCombo = new QComboBox(m_metaRow);
	m_modeCombo->setObjectName(QStringLiteral("stateGraphMode"));
	m_modeCombo->addItem(QStringLiteral("具体条件"));
	m_modeCombo->addItem(QStringLiteral("序号"));
	m_modeCombo->addItem(QStringLiteral("智能"));
	m_modeCombo->setCurrentIndex(Indexed);
	m_modeCombo->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	m_modeCombo->setMinimumWidth(m_modeCombo->sizeHint().width() + 16);
	m_modeCombo->setToolTip(QStringLiteral(
		"条件显示：具体条件 / 序号 / 智能（短条件写原文，长的用序号）"));
	metaLayout->addWidget(m_modeCombo);

	headerLayout->addWidget(m_titleRow);
	headerLayout->addWidget(m_metaRow);
	layout->addWidget(m_header);

	m_canvas = new StateGraphCanvas(m_graph, m_themeId, this);
	m_canvas->nodeActivated = [this](int node) {
		if (node < 0 || node >= m_graph.nodes.size())
			return;
		emit branchActivated(m_graph.nodes.at(node).line);
		// 弹窗跳到源码后让出位置；想边看图边改代码就先 F2 固定。
		if (!m_tabMode && !m_pinned)
			close();
	};
	m_canvas->edgeActivated = [this](int edge) { rebuildInfoForEdge(edge); };
	layout->addWidget(m_canvas, 1);

	m_infoFrame = new QFrame(this);
	m_infoFrame->setObjectName(QStringLiteral("stateGraphInfo"));
	auto *infoLayout = new QVBoxLayout(m_infoFrame);
	infoLayout->setContentsMargins(10, 6, 10, 6);
	m_infoLabel = new QLabel(m_infoFrame);
	m_infoLabel->setObjectName(QStringLiteral("stateGraphInfoLabel"));
	m_infoLabel->setWordWrap(true);
	m_infoLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	infoLayout->addWidget(m_infoLabel);
	m_infoFrame->hide();
	layout->addWidget(m_infoFrame);

	m_sizeGrip = new QSizeGrip(this);
	m_sizeGrip->resize(14, 14);
	m_sizeGrip->raise();

	connect(m_layoutCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int index) {
			if (m_canvas)
				m_canvas->setLayoutMode(index);
		});
	connect(m_modeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int index) {
			m_canvas->setConditionMode(index);
			setInfoText(QString());
		});
	connect(m_pinButton, &QToolButton::toggled, this, &StateGraphView::setPinned);
	connect(m_expandButton, &QToolButton::clicked, this,
		&StateGraphView::expandRequested);
	connect(m_closeButton, &QToolButton::clicked, this, &QWidget::close);
	updatePinButton();
}

void StateGraphView::updateColors()
{
	const CanvasColors colors = colorsFor(m_themeId);
	const bool border = !m_tabMode;
	setStyleSheet(QStringLiteral(
		"QWidget#stateGraphView { background: %1; color: %2;%3 }"
		"QFrame#stateGraphHeader { background: %4; border-bottom: 1px solid %5; }"
		"QLabel#stateGraphSubtitle { color: %6; }"
		"QFrame#stateGraphInfo { background: %7; border-top: 1px solid %5; }")
		.arg(colors.background.name(), colors.text.name(),
			border ? QStringLiteral(" border: 1px solid %1;").arg(colors.border.name())
				: QString(),
			colors.header.name(), colors.border.name(), colors.muted.name(),
			colors.panel.name()));
	QPalette infoPalette = m_infoLabel->palette();
	infoPalette.setColor(QPalette::WindowText, colors.text);
	m_infoLabel->setPalette(infoPalette);
	if (m_canvas)
		m_canvas->applyTheme(m_themeId);
}

void StateGraphView::applyTheme(const QString &themeId)
{
	m_themeId = themeId;
	updateColors();
}

void StateGraphView::updateTitle()
{
	const QString file = m_filePath.isEmpty()
		? QString() : QFileInfo(m_filePath).fileName();
	const QString location = file.isEmpty() ? QString()
		: QStringLiteral("%1:%2").arg(file).arg(m_graph.headerLine + 1);
	const QString fullTitle = QStringLiteral("状态跳转图 · case (%1)")
		.arg(m_graph.selector.isEmpty() ? QStringLiteral("…") : m_graph.selector);
	const QString fullSubtitle = location.isEmpty()
		? QStringLiteral("%1 个状态 / %2 条转移 · 自环省略")
			.arg(m_graph.nodes.size()).arg(m_graph.edges.size())
		: QStringLiteral("%1 · %2 个状态 / %3 条转移 · 自环省略")
			.arg(location).arg(m_graph.nodes.size()).arg(m_graph.edges.size());
	m_title->setToolTip(fullTitle);
	m_subtitle->setToolTip(fullSubtitle);
	m_title->setText(QFontMetricsF(m_title->font()).elidedText(fullTitle,
		Qt::ElideRight, 420));
	m_subtitle->setText(QFontMetricsF(m_subtitle->font()).elidedText(fullSubtitle,
		Qt::ElideRight, 560));
}

int StateGraphView::conditionMode() const
{
	return m_canvas ? m_canvas->conditionMode() : m_modeCombo->currentIndex();
}

void StateGraphView::setConditionMode(int mode)
{
	if (mode < FullConditions || mode > Smart)
		return;
	m_modeCombo->setCurrentIndex(mode);
}

int StateGraphView::layoutMode() const
{
	return m_canvas ? m_canvas->layoutMode() : m_layoutCombo->currentIndex();
}

void StateGraphView::setLayoutMode(int mode)
{
	if (mode < SimpleLayout || mode > LoopLayout)
		return;
	m_layoutCombo->setCurrentIndex(mode);
}

bool StateGraphView::loopLayoutActive() const
{
	return m_canvas && m_canvas->loopLayoutActive();
}

QPointF StateGraphView::badgeCenter(int edgeIndex) const
{
	return m_canvas ? m_canvas->badgeCenter(edgeIndex) : QPointF();
}

qreal StateGraphView::badgeOwnLineDistance(int edgeIndex) const
{
	return m_canvas ? m_canvas->badgeOwnLineDistance(edgeIndex) : -1;
}

qreal StateGraphView::badgeOtherLineClearance(int edgeIndex) const
{
	return m_canvas ? m_canvas->badgeOtherLineClearance(edgeIndex) : -1;
}

void StateGraphView::showAt(const QPoint &globalPos)
{
	QScreen *screen = QGuiApplication::screenAt(globalPos);
	const QRect available = screen ? screen->availableGeometry()
		: QGuiApplication::primaryScreen()->availableGeometry();
	QSize target = size();
	if (target.width() > available.width() - 40)
		target.setWidth(available.width() - 40);
	if (target.height() > available.height() - 40)
		target.setHeight(available.height() - 40);
	resize(target);
	QPoint pos = globalPos + QPoint(10, 10);
	if (pos.x() + width() > available.right())
		pos.setX(available.right() - width());
	if (pos.y() + height() > available.bottom())
		pos.setY(available.bottom() - height());
	pos.setX(std::max(available.left(), pos.x()));
	pos.setY(std::max(available.top(), pos.y()));
	move(pos);
	show();
	raise();
	activateWindow();
	setFocus();
	installDismissFilter(true);
}

void StateGraphView::setPinned(bool pinned)
{
	m_pinned = pinned;
	updatePinButton();
}

void StateGraphView::updatePinButton()
{
	if (!m_pinButton)
		return;
	m_pinButton->setChecked(m_pinned);
	m_pinButton->setText(m_pinned ? QStringLiteral("已固定") : QStringLiteral("固定"));
}

void StateGraphView::selectEdge(int index)
{
	if (!m_canvas)
		return;
	m_canvas->setSelectedEdge(index);
	rebuildInfoForEdge(index);
}

int StateGraphView::edgeCount() const
{
	return m_graph.edges.size();
}

QString StateGraphView::infoText() const
{
	return m_infoLabel ? m_infoLabel->text() : QString();
}

void StateGraphView::rebuildInfoForEdge(int index)
{
	if (!m_canvas || index < 0 || index >= m_graph.edges.size()) {
		setInfoText(QString());
		return;
	}
	setInfoText(m_canvas->infoForEdge(index));
}

void StateGraphView::setInfoText(const QString &text)
{
	if (!m_infoLabel || !m_infoFrame)
		return;
	if (text.isEmpty()) {
		m_infoFrame->hide();
		m_infoLabel->clear();
		return;
	}
	m_infoLabel->setText(text);
	m_infoFrame->show();
}

void StateGraphView::setTabMode(bool tabMode)
{
	if (m_tabMode == tabMode)
		return;
	m_tabMode = tabMode;
	installDismissFilter(false);
	if (m_pinButton)
		m_pinButton->setVisible(!tabMode);
	if (m_expandButton)
		m_expandButton->setVisible(!tabMode);
	if (m_closeButton)
		m_closeButton->setVisible(!tabMode);
	if (m_sizeGrip)
		m_sizeGrip->setVisible(!tabMode);
	if (m_titleRow)
		m_titleRow->setVisible(!tabMode);
	if (m_subtitle)
		m_subtitle->setVisible(!tabMode);
	if (tabMode) {
		setWindowFlags(Qt::Widget);
		setMinimumSize(360, 220);
	}
	updateColors();
}

void StateGraphView::installDismissFilter(bool install)
{
	if (install == m_dismissFilter)
		return;
	if (install) {
		qApp->installEventFilter(this);
		m_dismissFilter = true;
	} else {
		qApp->removeEventFilter(this);
		m_dismissFilter = false;
	}
}

bool StateGraphView::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == m_header || watched == m_titleRow || watched == m_metaRow) {
		auto *mouse = dynamic_cast<QMouseEvent *>(event);
		if (mouse && !m_tabMode) {
			if (event->type() == QEvent::MouseButtonPress && mouse->button() == Qt::LeftButton) {
				m_dragging = true;
				m_dragOffset = mouse->globalPos() - frameGeometry().topLeft();
				return true;
			}
			if (event->type() == QEvent::MouseMove && m_dragging) {
				move(mouse->globalPos() - m_dragOffset);
				return true;
			}
			if (event->type() == QEvent::MouseButtonRelease && m_dragging) {
				m_dragging = false;
				return true;
			}
		}
	}
	if (isVisible() && !m_tabMode) {
		if (event->type() == QEvent::KeyPress && isActiveWindow()) {
			auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_F2) {
				setPinned(!m_pinned);
				return true;
			}
			if (key->key() == Qt::Key_Escape) {
				close();
				return true;
			}
		}
		if (event->type() == QEvent::MouseButtonPress && !m_pinned) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (!frameGeometry().contains(mouse->globalPos())) {
				if (QWidget *popup = QApplication::activePopupWidget()) {
					if (popup->rect().contains(popup->mapFromGlobal(mouse->globalPos())))
						return false;
				}
				QWidget *target = qobject_cast<QWidget *>(watched);
				if (!target || !isAncestorOf(target)) {
					close();
					return false;
				}
			}
		}
	}
	return QWidget::eventFilter(watched, event);
}

void StateGraphView::keyPressEvent(QKeyEvent *event)
{
	if (event->key() == Qt::Key_F2) {
		setPinned(!m_pinned);
		event->accept();
		return;
	}
	if (event->key() == Qt::Key_Escape) {
		close();
		event->accept();
		return;
	}
	QWidget::keyPressEvent(event);
}

void StateGraphView::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	if (m_sizeGrip) {
		m_sizeGrip->move(width() - m_sizeGrip->width() - 2,
			height() - m_sizeGrip->height() - 2);
		m_sizeGrip->raise();
	}
}

void StateGraphView::closeEvent(QCloseEvent *event)
{
	installDismissFilter(false);
	emit closeRequested();
	QWidget::closeEvent(event);
}

} // namespace svedit::diagram
