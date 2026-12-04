#include "diagram/RouteOptimizer.h"

#include <QMap>
#include <QPair>
#include <QtMath>

#include <algorithm>
#include <cmath>

namespace svedit::diagram {
namespace {

constexpr qreal kLineWidth = 1.7;
constexpr qreal kGap = 8.0;
constexpr qreal kMinCenter = kLineWidth + kGap; // 9.7
constexpr qreal kLeadMin = 13.0;
constexpr qreal kHairpin = 40.0;
constexpr qreal kSnap = 6.0;
constexpr qreal kSqHalf = 3.0;
constexpr qreal kSqSize = 6.0;
constexpr qreal kTitleH = 24.0;
constexpr qreal kTitleClear = 4.0;
constexpr qreal kEps = 0.01;

bool nearly(qreal a, qreal b) { return qAbs(a - b) < kEps; }

bool horizontal(const QPointF &a, const QPointF &b) { return nearly(a.y(), b.y()); }
bool vertical(const QPointF &a, const QPointF &b) { return nearly(a.x(), b.x()); }

QRectF segmentRect(const QPointF &a, const QPointF &b, qreal halfWidth = 0.8)
{
	return QRectF(QPointF(qMin(a.x(), b.x()) - halfWidth, qMin(a.y(), b.y()) - halfWidth),
		QSizeF(qAbs(b.x() - a.x()) + 2.0 * halfWidth,
			qAbs(b.y() - a.y()) + 2.0 * halfWidth));
}

bool rectsOverlap(const QRectF &a, const QRectF &b, qreal pad = 0.0)
{
	return a.left() - pad < b.right() + pad && a.right() + pad > b.left() - pad
		&& a.top() - pad < b.bottom() + pad && a.bottom() + pad > b.top() - pad;
}

/// 0=W 1=E 2=N 3=S；与 Python face_of 的最小距离顺序一致。
int faceOf(const QRectF &rect, const QPointF &p)
{
	const qreal d[4] = { qAbs(p.x() - rect.left()), qAbs(p.x() - rect.right()),
		qAbs(p.y() - rect.top()), qAbs(p.y() - rect.bottom()) };
	int best = 0;
	for (int i = 1; i < 4; ++i)
		if (d[i] < d[best])
			best = i;
	return best;
}

bool faceIsHorizontal(int face) { return face == 0 || face == 1; }

QPointF portPoint(const QRectF &rect, int face, qreal along)
{
	switch (face) {
	case 0: return QPointF(rect.left() - kSnap, along);
	case 1: return QPointF(rect.right() + kSnap, along);
	case 2: return QPointF(along, rect.top() - kSnap);
	default: return QPointF(along, rect.bottom() + kSnap);
	}
}

QRectF portSquare(const QRectF &rect, int face, const QPointF &point)
{
	switch (face) {
	case 0: return QRectF(rect.left() - kSqSize, point.y() - kSqHalf, kSqSize, kSqSize);
	case 1: return QRectF(rect.right(), point.y() - kSqHalf, kSqSize, kSqSize);
	case 2: return QRectF(point.x() - kSqHalf, rect.top() - kSqSize, kSqSize, kSqSize);
	default: return QRectF(point.x() - kSqHalf, rect.bottom(), kSqSize, kSqSize);
	}
}

qreal pathLength(const QVector<QPointF> &points)
{
	qreal total = 0;
	for (int i = 1; i < points.size(); ++i)
		total += qAbs(points[i].x() - points[i - 1].x())
			+ qAbs(points[i].y() - points[i - 1].y());
	return total;
}

QVector<QPointF> orthogonalize(const QVector<QPointF> &points)
{
	if (points.isEmpty())
		return points;
	QVector<QPointF> result;
	result.append(points.first());
	for (int i = 1; i < points.size(); ++i) {
		const QPointF point = points.at(i);
		const QPointF last = result.last();
		if (nearly(point.x(), last.x()) || nearly(point.y(), last.y())) {
			result.append(point);
		} else {
			result.append(QPointF(point.x(), last.y()));
			result.append(point);
		}
	}
	QVector<QPointF> compact;
	for (const QPointF &point : result) {
		if (compact.isEmpty()
			|| !nearly(point.x(), compact.last().x())
			|| !nearly(point.y(), compact.last().y()))
			compact.append(point);
	}
	QVector<QPointF> final;
	if (compact.isEmpty())
		return final;
	final.append(compact.first());
	for (int i = 1; i + 1 < compact.size(); ++i) {
		const QPointF &a = final.last();
		const QPointF &b = compact.at(i);
		const QPointF &c = compact.at(i + 1);
		if ((nearly(a.x(), b.x()) && nearly(b.x(), c.x()))
			|| (nearly(a.y(), b.y()) && nearly(b.y(), c.y())))
			continue;
		final.append(b);
	}
	if (compact.size() > 1)
		final.append(compact.last());
	return final;
}

QVector<QPointF> shiftSegment(const QVector<QPointF> &points, int index, qreal delta)
{
	QVector<QPointF> result = points;
	if (index < 0 || index + 1 >= result.size())
		return result;
	const QPointF a = result.at(index);
	const QPointF b = result.at(index + 1);
	if (nearly(a.y(), b.y())) {
		result[index] = QPointF(a.x(), a.y() + delta);
		result[index + 1] = QPointF(b.x(), b.y() + delta);
	} else {
		result[index] = QPointF(a.x() + delta, a.y());
		result[index + 1] = QPointF(b.x() + delta, b.y());
	}
	return orthogonalize(result);
}

bool sharesEndpoint(const QPointF &a, const QPointF &b, const QPointF &c, const QPointF &d)
{
	const auto same = [](const QPointF &p, const QPointF &q) {
		return nearly(p.x(), q.x()) && nearly(p.y(), q.y());
	};
	return same(a, c) || same(a, d) || same(b, c) || same(b, d);
}

int crossingsBetween(const QVector<QPointF> &first, const QVector<QPointF> &second)
{
	int count = 0;
	for (int i = 1; i < first.size(); ++i) {
		const QPointF &a = first.at(i - 1);
		const QPointF &b = first.at(i);
		for (int j = 1; j < second.size(); ++j) {
			const QPointF &c = second.at(j - 1);
			const QPointF &d = second.at(j);
			if (vertical(a, b) && horizontal(c, d)) {
				if (qMin(c.x(), d.x()) < a.x() && a.x() < qMax(c.x(), d.x())
					&& qMin(a.y(), b.y()) < c.y() && c.y() < qMax(a.y(), b.y()))
					++count;
			} else if (horizontal(a, b) && vertical(c, d)) {
				if (qMin(a.x(), b.x()) < c.x() && c.x() < qMax(a.x(), b.x())
					&& qMin(c.y(), d.y()) < a.y() && a.y() < qMax(c.y(), d.y()))
					++count;
			}
		}
	}
	return count;
}

int conflictsBetween(const QVector<QPointF> &first, const QVector<QPointF> &second)
{
	int count = 0;
	for (int i = 1; i < first.size(); ++i) {
		const QPointF &a = first.at(i - 1);
		const QPointF &b = first.at(i);
		const bool firstH = horizontal(a, b);
		const bool firstV = vertical(a, b);
		if (!firstH && !firstV)
			continue;
		for (int j = 1; j < second.size(); ++j) {
			const QPointF &c = second.at(j - 1);
			const QPointF &d = second.at(j);
			const bool secondH = horizontal(c, d);
			const bool secondV = vertical(c, d);
			if (firstH != secondH || firstV != secondV)
				continue;
			if (!((firstH && secondH) || (firstV && secondV)))
				continue;
			const qreal lo1 = firstH ? qMin(a.x(), b.x()) : qMin(a.y(), b.y());
			const qreal hi1 = firstH ? qMax(a.x(), b.x()) : qMax(a.y(), b.y());
			const qreal lo2 = firstH ? qMin(c.x(), d.x()) : qMin(c.y(), d.y());
			const qreal hi2 = firstH ? qMax(c.x(), d.x()) : qMax(c.y(), d.y());
			if (qMin(hi1, hi2) - qMax(lo1, lo2) <= 0.8)
				continue;
			const qreal centerGap = firstH ? qAbs(a.y() - c.y()) : qAbs(a.x() - c.x());
			if (centerGap < kLineWidth) {
				++count;
			} else if (centerGap < kMinCenter && !sharesEndpoint(a, b, c, d)) {
				++count;
			}
		}
	}
	return count;
}

} // namespace

RouteOptimizer::RouteOptimizer(const QVector<ElkStyleBlock> &blocks,
	const QVector<OptimizeEdge> &edges, bool titlesBelow)
	: m_titlesBelow(titlesBelow)
{
	for (const ElkStyleBlock &block : blocks) {
		Block entry;
		entry.id = block.index;
		entry.rect = block.rect;
		entry.title = block.title;
		entry.titleWidth = block.titleWidth;
		m_blocks.insert(entry.id, entry);
	}
	for (const OptimizeEdge &edge : edges) {
		if (edge.from < 0 || edge.to < 0 || edge.path.size() < 2)
			continue;
		m_edges.insert(edge.id, edge);
		m_edgeOrder.append(edge.id);
	}
	std::sort(m_edgeOrder.begin(), m_edgeOrder.end());
}

const RouteOptimizer::Block *RouteOptimizer::blockById(int id) const
{
	auto it = m_blocks.constFind(id);
	return it == m_blocks.constEnd() ? nullptr : &it.value();
}

void RouteOptimizer::rebuildCache() const
{
	m_cross.clear();
	m_conf.clear();
	m_totalCross = 0;
	m_totalConf = 0;
	for (int i = 0; i < m_edgeOrder.size(); ++i) {
		const int first = m_edgeOrder.at(i);
		for (int j = i + 1; j < m_edgeOrder.size(); ++j) {
			const int second = m_edgeOrder.at(j);
			const auto key = qMakePair(qMin(first, second), qMax(first, second));
			const int cross = crossingsBetween(m_edges.value(first).path,
				m_edges.value(second).path);
			const int conf = conflictsBetween(m_edges.value(first).path,
				m_edges.value(second).path);
			m_cross.insert(key, cross);
			m_conf.insert(key, conf);
			m_totalCross += cross;
			m_totalConf += conf;
		}
	}
	m_cacheReady = true;
}

void RouteOptimizer::syncCache(const QHash<int, QVector<QPointF>> &paths) const
{
	if (!m_cacheReady) {
		rebuildCache();
		m_cachedPaths = paths;
		return;
	}
	QList<int> changed;
	for (int id : m_edgeOrder) {
		const QVector<QPointF> cached = m_cachedPaths.value(id);
		const QVector<QPointF> current = paths.value(id);
		if (cached != current)
			changed.append(id);
	}
	if (changed.isEmpty())
		return;
	if (changed.size() > 8) {
		// 变化太多时全量重建（与 Python 的 >8 阈值一致）。
		m_cross.clear();
		m_conf.clear();
		m_totalCross = 0;
		m_totalConf = 0;
		for (int i = 0; i < m_edgeOrder.size(); ++i) {
			const int first = m_edgeOrder.at(i);
			for (int j = i + 1; j < m_edgeOrder.size(); ++j) {
				const int second = m_edgeOrder.at(j);
				const auto key = qMakePair(qMin(first, second), qMax(first, second));
				const int cross = crossingsBetween(paths.value(first), paths.value(second));
				const int conf = conflictsBetween(paths.value(first), paths.value(second));
				m_cross.insert(key, cross);
				m_conf.insert(key, conf);
				m_totalCross += cross;
				m_totalConf += conf;
			}
		}
		return;
	}
	for (int id : changed) {
		for (int other : m_edgeOrder) {
			if (other == id)
				continue;
			const auto key = qMakePair(qMin(id, other), qMax(id, other));
			m_totalCross -= m_cross.value(key);
			m_totalConf -= m_conf.value(key);
			const int cross = crossingsBetween(paths.value(id), paths.value(other));
			const int conf = conflictsBetween(paths.value(id), paths.value(other));
			m_cross.insert(key, cross);
			m_conf.insert(key, conf);
			m_totalCross += cross;
			m_totalConf += conf;
		}
	}
	m_cachedPaths = paths;
}

RouteOptimizer::Report RouteOptimizer::score(const QHash<int, QVector<QPointF>> &paths) const
{
	syncCache(paths);
	Report report;
	report.crossings = m_totalCross;
	for (int id : m_edgeOrder) {
		const QVector<QPointF> &path = paths.value(id);
		report.bends += qMax(0, path.size() - 2);
		report.length += pathLength(path);
	}
	report.length = qRound(report.length * 10.0) / 10.0;
	return report;
}

bool RouteOptimizer::gates(const QHash<int, QVector<QPointF>> &paths, bool checkSquares) const
{
	Report report = score(paths);
	if (report.crossings < 0)
		return false;
	if (m_totalConf > 0)
		return false;
	if (checkSquares && squareHits(paths))
		return false;

	QVector<QRectF> bands;
	for (const Block &block : m_blocks) {
		const qreal drawn = block.titleWidth > 0
			? block.titleWidth : block.title.size() * 9.5 + 8.0;
		const qreal width = qMin(block.rect.width() + 30.0, qMax(24.0, drawn));
		bands.append(QRectF(block.rect.center().x() - width / 2,
			m_titlesBelow ? block.rect.bottom() : block.rect.top() - kTitleH,
			width, kTitleH));
	}

	for (int id : m_edgeOrder) {
		const QVector<QPointF> &path = paths.value(id);
		const OptimizeEdge &edge = m_edges.value(id);
		if (path.size() < 2)
			return false;
		// A12：端点沿面法向引出 ≥13px。
		const Block *source = blockById(edge.from);
		const Block *target = blockById(edge.to);
		if (!source || !target)
			return false;
		for (int side = 0; side < 2; ++side) {
			const Block *block = side == 0 ? source : target;
			const QPointF point = side == 0 ? path.first() : path.last();
			const QPointF inward = side == 0 ? path.at(1) : path.at(path.size() - 2);
			const int face = faceOf(block->rect, point);
			const bool perpendicular = faceIsHorizontal(face)
				? nearly(point.y(), inward.y()) : nearly(point.x(), inward.x());
			const qreal lead = std::hypot(inward.x() - point.x(), inward.y() - point.y());
			if (!perpendicular || lead < kLeadMin - kEps)
				return false;
		}
		// 发卡弯：同线反向平行段净距 < 40。
		for (int i = 1; i < path.size(); ++i) {
			const QPointF &a = path.at(i - 1);
			const QPointF &b = path.at(i);
			const bool firstH = horizontal(a, b);
			const bool firstV = vertical(a, b);
			if (!firstH && !firstV)
				continue;
			const qreal firstLo = firstH ? qMin(a.x(), b.x()) : qMin(a.y(), b.y());
			const qreal firstHi = firstH ? qMax(a.x(), b.x()) : qMax(a.y(), b.y());
			const qreal firstDelta = firstH ? b.x() - a.x() : b.y() - a.y();
			for (int j = i + 1; j < path.size(); ++j) {
				const QPointF &c = path.at(j - 1);
				const QPointF &d = path.at(j);
				if ((firstH && !horizontal(c, d)) || (firstV && !vertical(c, d)))
					continue;
				const qreal secondLo = firstH ? qMin(c.x(), d.x()) : qMin(c.y(), d.y());
				const qreal secondHi = firstH ? qMax(c.x(), d.x()) : qMax(c.y(), d.y());
				if (qMin(firstHi, secondHi) - qMax(firstLo, secondLo) <= 0.8)
					continue;
				const qreal secondDelta = firstH ? d.x() - c.x() : d.y() - c.y();
				if (firstDelta * secondDelta >= 0.0)
					continue;
				const qreal gap = firstH ? qAbs(a.y() - c.y()) : qAbs(a.x() - c.x());
				if (gap < kHairpin)
					return false;
			}
		}
		// 标题带与块体（与渲染器 A7 同口径：内缩 1px，首末段不豁免）。
		for (int i = 1; i < path.size(); ++i) {
			const QRectF rect = segmentRect(path.at(i - 1), path.at(i));
			for (const Block &block : m_blocks) {
				if (rectsOverlap(rect, block.rect.adjusted(1, 1, -1, -1)))
					return false;
			}
			for (const QRectF &band : bands) {
				if (rectsOverlap(rect, band.adjusted(-kTitleClear, -kTitleClear,
					kTitleClear, kTitleClear)))
					return false;
			}
		}
	}
	return true;
}

bool RouteOptimizer::squareHits(const QHash<int, QVector<QPointF>> &paths, int onlyEdge) const
{
	struct Square {
		int edge;
		bool atStart;
		QRectF rect;
	};
	QVector<Square> squares;
	for (int id : m_edgeOrder) {
		const QVector<QPointF> &path = paths.value(id);
		const OptimizeEdge &edge = m_edges.value(id);
		if (path.size() < 2)
			continue;
		const Block *source = blockById(edge.from);
		const Block *target = blockById(edge.to);
		if (!source || !target)
			continue;
		for (int side = 0; side < 2; ++side) {
			const Block *block = side == 0 ? source : target;
			const QPointF point = side == 0 ? path.first() : path.last();
			const int face = faceOf(block->rect, point);
			squares.append({ id, side == 0, portSquare(block->rect, face, point) });
		}
	}
	for (int id : m_edgeOrder) {
		if (onlyEdge >= 0 && id != onlyEdge)
			continue;
		const QVector<QPointF> &path = paths.value(id);
		if (path.size() < 2)
			continue;
		const int last = path.size() - 2;
		for (int i = 0; i < path.size() - 1; ++i) {
			const QRectF rect = segmentRect(path.at(i), path.at(i + 1));
			for (const Square &square : squares) {
				if (square.edge == id
					&& ((square.atStart && i == 0) || (!square.atStart && i == last)))
					continue;
				if (rectsOverlap(rect, square.rect.adjusted(-0.5, -0.5, 0.5, 0.5)))
					return true;
			}
		}
	}
	return false;
}

bool RouteOptimizer::firstSquareHit(const QHash<int, QVector<QPointF>> &paths,
	int *edge, int *segment) const
{
	struct Square {
		int edge;
		bool atStart;
		QRectF rect;
	};
	QVector<Square> squares;
	for (int id : m_edgeOrder) {
		const QVector<QPointF> &path = paths.value(id);
		const OptimizeEdge &item = m_edges.value(id);
		if (path.size() < 2)
			continue;
		const Block *source = blockById(item.from);
		const Block *target = blockById(item.to);
		if (!source || !target)
			continue;
		for (int side = 0; side < 2; ++side) {
			const Block *block = side == 0 ? source : target;
			const QPointF point = side == 0 ? path.first() : path.last();
			const int face = faceOf(block->rect, point);
			squares.append({ id, side == 0, portSquare(block->rect, face, point) });
		}
	}
	for (int id : m_edgeOrder) {
		const QVector<QPointF> &path = paths.value(id);
		if (path.size() < 2)
			continue;
		const int last = path.size() - 2;
		for (int i = 0; i < last; ++i) {
			const QRectF rect = segmentRect(path.at(i), path.at(i + 1));
			for (const Square &square : squares) {
				if (square.edge == id
					&& ((square.atStart && i == 0) || (!square.atStart && i == last)))
					continue;
				if (rectsOverlap(rect, square.rect.adjusted(-0.5, -0.5, 0.5, 0.5))) {
					if (edge)
						*edge = id;
					if (segment)
						*segment = i;
					return true;
				}
			}
		}
	}
	return false;
}

QVector<QPointF> RouteOptimizer::reanchor(const QVector<QPointF> &points,
	const Block &block, bool atStart, qreal along) const
{
	if (points.size() < 3)
		return QVector<QPointF>();
	const QPointF point = atStart ? points.first() : points.last();
	const QPointF lead = atStart ? points.at(1) : points.at(points.size() - 2);
	const int face = faceOf(block.rect, point);
	QPointF newPoint;
	QPointF newLead;
	if (faceIsHorizontal(face)) {
		if (!nearly(point.y(), lead.y()))
			return QVector<QPointF>();
		newPoint = QPointF(point.x(), along);
		newLead = QPointF(lead.x(), along);
	} else {
		if (!nearly(point.x(), lead.x()))
			return QVector<QPointF>();
		newPoint = QPointF(along, point.y());
		newLead = QPointF(along, lead.y());
	}
	QVector<QPointF> result;
	if (atStart) {
		result.append(newPoint);
		result.append(newLead);
		for (int i = 2; i < points.size(); ++i)
			result.append(points.at(i));
	} else {
		for (int i = 0; i + 2 < points.size(); ++i)
			result.append(points.at(i));
		result.append(newLead);
		result.append(newPoint);
	}
	return orthogonalize(result);
}

QVector<QVector<QPointF>> RouteOptimizer::joinStart(const QVector<QPointF> &points,
	const QPointF &point, const QPointF &lead, int k) const
{
	QVector<QVector<QPointF>> result;
	if (k < 0 || k >= points.size())
		return result;
	const QPointF target = points.at(k);
	QVector<QPointF> prefix;
	prefix.append(point);
	prefix.append(lead);
	if (nearly(lead.x(), target.x()) || nearly(lead.y(), target.y())) {
		QVector<QPointF> path = prefix;
		for (int i = k; i < points.size(); ++i)
			path.append(points.at(i));
		result.append(orthogonalize(path));
		return result;
	}
	const QPointF elbows[2] = { QPointF(lead.x(), target.y()),
		QPointF(target.x(), lead.y()) };
	for (const QPointF &elbow : elbows) {
		QVector<QPointF> path = prefix;
		path.append(elbow);
		for (int i = k; i < points.size(); ++i)
			path.append(points.at(i));
		result.append(orthogonalize(path));
	}
	return result;
}

QVector<QVector<QPointF>> RouteOptimizer::joinEnd(const QVector<QPointF> &points,
	const QPointF &point, const QPointF &lead, int k) const
{
	QVector<QVector<QPointF>> result;
	if (k < 0 || k >= points.size())
		return result;
	const QPointF target = points.at(k);
	QVector<QPointF> prefix;
	for (int i = 0; i <= k; ++i)
		prefix.append(points.at(i));
	if (nearly(lead.x(), target.x()) || nearly(lead.y(), target.y())) {
		QVector<QPointF> path = prefix;
		path.append(lead);
		path.append(point);
		result.append(orthogonalize(path));
		return result;
	}
	const QPointF elbows[2] = { QPointF(target.x(), lead.y()),
		QPointF(lead.x(), target.y()) };
	for (const QPointF &elbow : elbows) {
		QVector<QPointF> path = prefix;
		path.append(elbow);
		path.append(lead);
		path.append(point);
		result.append(orthogonalize(path));
	}
	return result;
}

QMap<QPair<int, int>, QVector<RouteOptimizer::PortItem>> RouteOptimizer::portGroups(
	const QHash<int, QVector<QPointF>> &paths) const
{
	QMap<QPair<int, int>, QVector<PortItem>> groups;
	for (int id : m_edgeOrder) {
		const QVector<QPointF> &path = paths.value(id);
		const OptimizeEdge &edge = m_edges.value(id);
		if (path.size() < 2)
			continue;
		for (int side = 0; side < 2; ++side) {
			const Block *block = blockById(side == 0 ? edge.from : edge.to);
			if (!block)
				continue;
			const QPointF point = side == 0 ? path.first() : path.last();
			const QPointF other = side == 0 ? path.last() : path.first();
			const int face = faceOf(block->rect, point);
			PortItem item;
			item.edge = id;
			item.atStart = side == 0;
			item.along = faceIsHorizontal(face) ? point.y() : point.x();
			item.other = faceIsHorizontal(face) ? other.y() : other.x();
			groups[qMakePair(block->id, face)].append(item);
		}
	}
	return groups;
}

void RouteOptimizer::sortPorts(QHash<int, QVector<QPointF>> &paths) const
{
	for (int pass = 0; pass < 4; ++pass) {
		bool improved = false;
		const auto groups = portGroups(paths);
		for (auto it = groups.constBegin(); it != groups.constEnd(); ++it) {
			if (it.value().size() < 2)
				continue;
			const Block *block = blockById(it.key().first);
			if (!block)
				continue;
			QVector<PortItem> items = it.value();
			std::sort(items.begin(), items.end(), [](const PortItem &a, const PortItem &b) {
				if (!nearly(a.other, b.other))
					return a.other < b.other;
				if (a.edge != b.edge)
					return a.edge < b.edge;
				return a.atStart < b.atStart;
			});
			QVector<qreal> alongSlots;
			for (const PortItem &item : it.value())
				alongSlots.append(item.along);
			std::sort(alongSlots.begin(), alongSlots.end());
			const Report current = score(paths);
			QHash<int, QVector<QPointF>> trial = paths;
			bool okay = true;
			for (int i = 0; i < items.size() && okay; ++i) {
				const QVector<QPointF> candidate = reanchor(paths.value(items.at(i).edge),
					*block, items.at(i).atStart, alongSlots.at(i));
				if (candidate.size() < 2) {
					okay = false;
					break;
				}
				trial[items.at(i).edge] = candidate;
			}
			if (!okay || !gates(trial))
				continue;
			const Report value = score(trial);
			if (value.crossings < current.crossings
				|| (value.crossings == current.crossings
					&& (value.bends < current.bends
						|| (value.bends == current.bends && value.length < current.length)))) {
				paths = trial;
				improved = true;
				break;
			}
		}
		if (!improved)
			break;
	}
}

void RouteOptimizer::swapPorts(QHash<int, QVector<QPointF>> &paths) const
{
	for (int pass = 0; pass < 4; ++pass) {
		bool improved = false;
		const auto groups = portGroups(paths);
		for (auto it = groups.constBegin(); it != groups.constEnd(); ++it) {
			if (it.value().size() < 2)
				continue;
			const Block *block = blockById(it.key().first);
			if (!block)
				continue;
			QVector<PortItem> items = it.value();
			std::sort(items.begin(), items.end(), [](const PortItem &a, const PortItem &b) {
				return a.along < b.along;
			});
			QVector<qreal> alongSlots;
			for (const PortItem &item : items)
				alongSlots.append(item.along);
			const Report current = score(paths);
			bool found = false;
			Report bestReport;
			QHash<int, QVector<QPointF>> best;
			for (int first = 0; first < items.size(); ++first) {
				for (int second = first + 1; second < items.size(); ++second) {
					QVector<qreal> assignment = alongSlots;
					std::swap(assignment[first], assignment[second]);
					QHash<int, QVector<QPointF>> trial = paths;
					bool okay = true;
					for (int i = 0; i < items.size() && okay; ++i) {
						const QVector<QPointF> candidate = reanchor(
							paths.value(items.at(i).edge), *block, items.at(i).atStart,
							assignment.at(i));
						if (candidate.size() < 2) {
							okay = false;
							break;
						}
						trial[items.at(i).edge] = candidate;
					}
					if (!okay || !gates(trial))
						continue;
					const Report value = score(trial);
					const bool better = value.crossings < current.crossings
						|| (value.crossings == current.crossings
							&& (value.bends < current.bends
								|| (value.bends == current.bends
									&& value.length < current.length)));
					if (!better)
						continue;
					if (!found || value.crossings < bestReport.crossings
						|| (value.crossings == bestReport.crossings
							&& (value.bends < bestReport.bends
								|| (value.bends == bestReport.bends
									&& value.length < bestReport.length)))) {
						found = true;
						bestReport = value;
						best = trial;
					}
				}
			}
			if (found) {
				paths = best;
				improved = true;
				break;
			}
		}
		if (!improved)
			break;
	}
}

void RouteOptimizer::permutePorts(QHash<int, QVector<QPointF>> &paths) const
{
	for (int pass = 0; pass < 3; ++pass) {
		bool improved = false;
		const auto groups = portGroups(paths);
		for (auto it = groups.constBegin(); it != groups.constEnd(); ++it) {
			if (it.value().size() < 2 || it.value().size() > 4)
				continue;
			const Block *block = blockById(it.key().first);
			if (!block)
				continue;
			QVector<PortItem> items = it.value();
			std::sort(items.begin(), items.end(), [](const PortItem &a, const PortItem &b) {
				return a.along < b.along;
			});
			QVector<qreal> alongSlots;
			for (const PortItem &item : items)
				alongSlots.append(item.along);
			const Report current = score(paths);
			bool found = false;
			Report bestReport;
			QHash<int, QVector<QPointF>> best;
			QVector<qreal> permutation = alongSlots;
			do {
				QHash<int, QVector<QPointF>> trial = paths;
				bool okay = true;
				for (int i = 0; i < items.size() && okay; ++i) {
					const QVector<QPointF> candidate = reanchor(
						paths.value(items.at(i).edge), *block, items.at(i).atStart,
						permutation.at(i));
					if (candidate.size() < 2) {
						okay = false;
						break;
					}
					trial[items.at(i).edge] = candidate;
				}
				if (!okay || !gates(trial))
					continue;
				const Report value = score(trial);
				const bool better = value.crossings < current.crossings
					|| (value.crossings == current.crossings
						&& (value.bends < current.bends
							|| (value.bends == current.bends
								&& value.length < current.length)));
				if (!better)
					continue;
				if (!found || value.crossings < bestReport.crossings
					|| (value.crossings == bestReport.crossings
						&& (value.bends < bestReport.bends
							|| (value.bends == bestReport.bends
								&& value.length < bestReport.length)))) {
					found = true;
					bestReport = value;
					best = trial;
				}
			} while (std::next_permutation(permutation.begin(), permutation.end()));
			if (found) {
				paths = best;
				improved = true;
				break;
			}
		}
		if (!improved)
			break;
	}
}

void RouteOptimizer::cyclePorts(QHash<int, QVector<QPointF>> &paths) const
{
	for (int pass = 0; pass < 3; ++pass) {
		bool improved = false;
		const auto groups = portGroups(paths);
		for (auto it = groups.constBegin(); it != groups.constEnd(); ++it) {
			if (it.value().size() < 3)
				continue;
			const Block *block = blockById(it.key().first);
			if (!block)
				continue;
			QVector<PortItem> items = it.value();
			std::sort(items.begin(), items.end(), [](const PortItem &a, const PortItem &b) {
				return a.along < b.along;
			});
			QVector<qreal> alongSlots;
			for (const PortItem &item : items)
				alongSlots.append(item.along);
			const Report current = score(paths);
			bool found = false;
			Report bestReport;
			QHash<int, QVector<QPointF>> best;
			for (int a = 0; a < items.size(); ++a) {
				for (int b = a + 1; b < items.size(); ++b) {
					for (int c = b + 1; c < items.size(); ++c) {
						const int combo[3] = { a, b, c };
						const int orders[2][3] = { { 1, 2, 0 }, { 2, 0, 1 } };
						for (const auto &order : orders) {
							QHash<int, QVector<QPointF>> trial = paths;
							bool okay = true;
							for (int k = 0; k < 3 && okay; ++k) {
								const PortItem &item = items.at(combo[order[k]]);
								const QVector<QPointF> candidate = reanchor(
									paths.value(item.edge), *block, item.atStart,
									alongSlots.at(combo[k]));
								if (candidate.size() < 2) {
									okay = false;
									break;
								}
								trial[item.edge] = candidate;
							}
							if (!okay || !gates(trial))
								continue;
							const Report value = score(trial);
							const bool better = value.crossings < current.crossings
								|| (value.crossings == current.crossings
									&& (value.bends < current.bends
										|| (value.bends == current.bends
											&& value.length < current.length)));
							if (!better)
								continue;
							if (!found || value.crossings < bestReport.crossings
								|| (value.crossings == bestReport.crossings
									&& (value.bends < bestReport.bends
										|| (value.bends == bestReport.bends
											&& value.length < bestReport.length)))) {
								found = true;
								bestReport = value;
								best = trial;
							}
						}
					}
				}
			}
			if (found) {
				paths = best;
				improved = true;
				break;
			}
		}
		if (!improved)
			break;
	}
}

void RouteOptimizer::slidePorts(QHash<int, QVector<QPointF>> &paths) const
{
	for (int pass = 0; pass < 3; ++pass) {
		bool improved = false;
		for (int id : m_edgeOrder) {
			const OptimizeEdge &edge = m_edges.value(id);
			QVector<QPointF> points = paths.value(id);
			if (points.size() < 2)
				continue;
			for (int side = 0; side < 2; ++side) {
				const Block *block = blockById(side == 0 ? edge.from : edge.to);
				if (!block)
					continue;
				const QPointF point = side == 0 ? points.first() : points.last();
				const int face = faceOf(block->rect, point);
				const qreal along = faceIsHorizontal(face) ? point.y() : point.x();
				const qreal low = faceIsHorizontal(face)
					? block->rect.top() + 10.0 : block->rect.left() + 10.0;
				const qreal high = faceIsHorizontal(face)
					? block->rect.bottom() - 10.0 : block->rect.right() - 10.0;
				QVector<qreal> candidates;
				const int start = side == 0 ? 2 : 0;
				const int end = side == 0 ? points.size() : points.size() - 2;
				for (int i = start; i < end; ++i) {
					const qreal value = faceIsHorizontal(face)
						? points.at(i).y() : points.at(i).x();
					if (value >= low && value <= high)
						candidates.append(qRound(value * 100.0) / 100.0);
				}
				for (qreal step : { -24.0, -16.0, -8.0, 8.0, 16.0, 24.0 }) {
					const qreal value = along + step;
					if (value >= low && value <= high)
						candidates.append(qRound(value * 100.0) / 100.0);
				}
				std::sort(candidates.begin(), candidates.end());
				candidates.erase(std::unique(candidates.begin(), candidates.end(),
					[](qreal a, qreal b) { return nearly(a, b); }), candidates.end());
				QVector<qreal> occupied;
				const auto groups = portGroups(paths);
				const QVector<PortItem> items = groups.value(qMakePair(block->id, face));
				for (const PortItem &item : items) {
					if (item.edge != id)
						occupied.append(item.along);
				}
				const Report current = score(paths);
				bool found = false;
				Report bestReport;
				QVector<QPointF> bestPath;
				for (qreal value : candidates) {
					if (qAbs(value - along) < 0.5 || value < low || value > high)
						continue;
					bool clash = false;
					for (qreal other : occupied) {
						if (qAbs(value - other) < 9.7) {
							clash = true;
							break;
						}
					}
					if (clash)
						continue;
					const QVector<QPointF> candidate = reanchor(points, *block, side == 0,
						value);
					if (candidate.size() < 2)
						continue;
					QHash<int, QVector<QPointF>> trial = paths;
					trial[id] = candidate;
					if (!gates(trial))
						continue;
					const Report valueReport = score(trial);
					if (valueReport.crossings > current.crossings)
						continue;
					const bool better = valueReport.crossings < current.crossings
						|| valueReport.bends < current.bends
						|| (valueReport.bends == current.bends
							&& valueReport.length + 2.0 < current.length);
					if (!better)
						continue;
					if (!found || valueReport.crossings < bestReport.crossings
						|| (valueReport.crossings == bestReport.crossings
							&& (valueReport.bends < bestReport.bends
								|| (valueReport.bends == bestReport.bends
									&& valueReport.length < bestReport.length)))) {
						found = true;
						bestReport = valueReport;
						bestPath = candidate;
					}
				}
				if (found) {
					paths[id] = bestPath;
					points = bestPath;
					improved = true;
				}
			}
		}
		if (!improved)
			break;
	}
}

void RouteOptimizer::switchFaces(QHash<int, QVector<QPointF>> &paths) const
{
	for (int pass = 0; pass < 8; ++pass) {
		bool improved = false;
		for (int id : m_edgeOrder) {
			if (cancelled())
				return;
			const OptimizeEdge &edge = m_edges.value(id);
			QVector<QPointF> points = paths.value(id);
			if (points.size() < 4)
				continue;
			for (int side = 0; side < 2; ++side) {
				const Block *owner = blockById(side == 0 ? edge.from : edge.to);
				const Block *other = blockById(side == 0 ? edge.to : edge.from);
				if (!owner || !other)
					continue;
				const QPointF point = side == 0 ? points.first() : points.last();
				const int oldFace = faceOf(owner->rect, point);
				const qreal dx = other->rect.center().x() - owner->rect.center().x();
				const qreal dy = other->rect.center().y() - owner->rect.center().y();
				QVector<QPair<int, qreal>> faces;
				faces.append(qMakePair(1, dx));
				faces.append(qMakePair(0, -dx));
				faces.append(qMakePair(3, dy));
				faces.append(qMakePair(2, -dy));
				std::stable_sort(faces.begin(), faces.end(),
					[](const QPair<int, qreal> &a, const QPair<int, qreal> &b) {
						return a.second > b.second;
					});
				const Report current = score(paths);
				bool found = false;
				Report bestReport;
				QVector<QPointF> bestPath;
				int bestFace = oldFace;
				for (const auto &facePair : faces) {
					const int face = facePair.first;
					if (face == oldFace)
						continue;
					const bool horizontalFace = faceIsHorizontal(face);
					const qreal low = horizontalFace
						? owner->rect.top() + 7.0 : owner->rect.left() + 7.0;
					const qreal high = horizontalFace
						? owner->rect.bottom() - 7.0 : owner->rect.right() - 7.0;
					QVector<qreal> values;
					const qreal otherAlong = horizontalFace
						? other->rect.center().y() : other->rect.center().x();
					values.append(qRound(qBound(low, otherAlong, high) * 100.0) / 100.0);
					if (face == 2) {
						const qreal drawn = owner->titleWidth > 0
							? owner->titleWidth : owner->title.size() * 9.5 + 8.0;
						const qreal width = qMin(owner->rect.width() + 30.0,
							qMax(24.0, drawn));
						const qreal bandLeft = owner->rect.center().x() - width / 2;
						values.append(qRound(qBound(low, bandLeft - 7.0, high) * 100.0) / 100.0);
						values.append(qRound(qBound(low, bandLeft + width + 7.0, high)
							* 100.0) / 100.0);
					}
					std::sort(values.begin(), values.end());
					values.erase(std::unique(values.begin(), values.end(),
						[](qreal a, qreal b) { return nearly(a, b); }), values.end());
					QVector<qreal> occupied;
					const auto groups = portGroups(paths);
					for (const PortItem &item : groups.value(qMakePair(owner->id, face))) {
						if (item.edge != id)
							occupied.append(item.along);
					}
					for (qreal along : values) {
						bool clash = false;
						for (qreal otherAlongValue : occupied) {
							if (qAbs(along - otherAlongValue) < 9.7) {
								clash = true;
								break;
							}
						}
						if (clash)
							continue;
						const QPointF newPoint = portPoint(owner->rect, face, along);
						const QPointF newLead = faceIsHorizontal(face)
							? QPointF(newPoint.x() + (face == 1 ? kLeadMin : -kLeadMin),
								along)
							: QPointF(along,
								newPoint.y() + (face == 3 ? kLeadMin : -kLeadMin));
						QVector<QVector<QPointF>> joins;
						if (side == 0) {
							for (int k : { 2, 3 }) {
								if (k < points.size())
									joins.append(joinStart(points, newPoint, newLead, k));
							}
						} else {
							for (int k : { points.size() - 3, points.size() - 4 }) {
								if (k >= 0 && k < points.size() - 1)
									joins.append(joinEnd(points, newPoint, newLead, k));
							}
						}
						for (const QVector<QPointF> &candidateList : joins) {
							const QVector<QPointF> candidate = candidateList;
							if (candidate.size() < 2)
								continue;
							if (pathLength(candidate) > pathLength(points) + 100.0)
								continue;
							QHash<int, QVector<QPointF>> trial = paths;
							trial[id] = candidate;
							if (!gates(trial))
								continue;
							const Report value = score(trial);
							if (value.crossings > current.crossings
								|| value.bends > current.bends)
								continue;
							if (!found || value.crossings < bestReport.crossings
								|| (value.crossings == bestReport.crossings
									&& (value.bends < bestReport.bends
										|| (value.bends == bestReport.bends
											&& value.length < bestReport.length)))) {
								found = true;
								bestReport = value;
								bestPath = candidate;
								bestFace = face;
							}
						}
					}
				}
				if (found) {
					paths[id] = bestPath;
					points = bestPath;
					improved = true;
					break;
				}
			}
			if (improved)
				break;
		}
		if (!improved)
			break;
	}
}

void RouteOptimizer::shiftLanes(QHash<int, QVector<QPointF>> &paths) const
{
	const qreal deltas[10] = { -48, -40, -32, -24, -16, 16, 24, 32, 40, 48 };
	for (int pass = 0; pass < 2; ++pass) {
		bool improved = false;
		for (int id : m_edgeOrder) {
			if (cancelled())
				return;
			QVector<QPointF> points = paths.value(id);
			if (points.size() < 4)
				continue;
			for (int index = 1; index + 2 < points.size(); ++index) {
				const QPointF &a = points.at(index);
				const QPointF &b = points.at(index + 1);
				const bool horizontalSegment = nearly(a.y(), b.y());
				const qreal length = horizontalSegment
					? qAbs(b.x() - a.x()) : qAbs(b.y() - a.y());
				if (length < 100.0)
					continue;
				const Report current = score(paths);
				bool found = false;
				Report bestReport;
				QVector<QPointF> bestPath;
				for (qreal delta : deltas) {
					const QVector<QPointF> candidate = shiftSegment(points, index, delta);
					if (candidate == points)
						continue;
					QHash<int, QVector<QPointF>> trial = paths;
					trial[id] = candidate;
					if (!gates(trial))
						continue;
					const Report value = score(trial);
					if (value.crossings > current.crossings
						|| value.bends > current.bends)
						continue;
					if (!found || value.crossings < bestReport.crossings
						|| (value.crossings == bestReport.crossings
							&& (value.bends < bestReport.bends
								|| (value.bends == bestReport.bends
									&& value.length < bestReport.length)))) {
						found = true;
						bestReport = value;
						bestPath = candidate;
					}
				}
				if (found) {
					paths[id] = bestPath;
					improved = true;
					break;
				}
			}
		}
		if (!improved)
			break;
	}
}

void RouteOptimizer::repairSquares(QHash<int, QVector<QPointF>> &paths) const
{
	const qreal deltas[26] = { 2, -2, 4, -4, 6, -6, 8, -8, 10, -10, 12, -12, 16, -16,
		20, -20, 24, -24, 30, -30, 32, -32, 40, -40, 48, -48 };
	for (int round = 0; round < 12; ++round) {
		int hitEdge = -1;
		int hitIndex = -1;
		if (!firstSquareHit(paths, &hitEdge, &hitIndex))
			break;
		const Report current = score(paths);
		bool found = false;
		Report bestReport;
		QVector<QPointF> bestPath;
		for (qreal delta : deltas) {
			const QVector<QPointF> candidate = shiftSegment(paths.value(hitEdge), hitIndex,
				delta);
			if (candidate == paths.value(hitEdge))
				continue;
			QHash<int, QVector<QPointF>> trial = paths;
			trial[hitEdge] = candidate;
			if (squareHits(trial, hitEdge))
				continue;
			if (!gates(trial, false))
				continue;
			const Report value = score(trial);
			if (value.crossings > current.crossings + 2 || value.bends > current.bends + 2)
				continue;
			if (!found || value.crossings < bestReport.crossings
				|| (value.crossings == bestReport.crossings
					&& (value.bends < bestReport.bends
						|| (value.bends == bestReport.bends
							&& value.length < bestReport.length)))) {
				found = true;
				bestReport = value;
				bestPath = candidate;
			}
		}
		if (!found)
			break;
		paths[hitEdge] = bestPath;
	}
}

RouteOptimizer::Report RouteOptimizer::report() const
{
	QHash<int, QVector<QPointF>> paths;
	for (int id : m_edgeOrder)
		paths.insert(id, m_edges.value(id).path);
	Report result = score(paths);
	result.gates = gates(paths);
	return result;
}

QHash<int, QVector<QPointF>> RouteOptimizer::run()
{
	return run(RunControl());
}

bool RouteOptimizer::cancelled() const
{
	return m_control.cancel && m_control.cancel->load();
}

void RouteOptimizer::reportProgress(int percent) const
{
	if (m_control.progress)
		m_control.progress->store(qBound(0, percent, 100));
}

QHash<int, QVector<QPointF>> RouteOptimizer::run(const RunControl &control)
{
	m_control = control;

	QHash<int, QVector<QPointF>> originals;
	for (int id : m_edgeOrder)
		originals.insert(id, m_edges.value(id).path);
	rebuildCache();

	reportProgress(5);
	QHash<int, QVector<QPointF>> paths = originals;
	repairSquares(paths);
	if (cancelled())
		return originals;
	reportProgress(10);
	sortPorts(paths);
	reportProgress(18);
	swapPorts(paths);
	reportProgress(28);
	permutePorts(paths);
	reportProgress(36);
	cyclePorts(paths);
	reportProgress(44);
	slidePorts(paths);
	if (cancelled())
		return originals;
	reportProgress(52);

	struct Variant {
		Report report;
		QHash<int, QVector<QPointF>> paths;
	};
	QVector<Variant> variants;
	const auto consider = [&variants, this](const QHash<int, QVector<QPointF>> &candidate) {
		if (!gates(candidate))
			return;
		variants.append({ score(candidate), candidate });
	};
	consider(paths);

	QHash<int, QVector<QPointF>> switched = paths;
	switchFaces(switched);
	if (cancelled())
		return originals;
	reportProgress(70);
	consider(switched);

	QHash<int, QVector<QPointF>> reordered = switched;
	sortPorts(reordered);
	swapPorts(reordered);
	permutePorts(reordered);
	cyclePorts(reordered);
	slidePorts(reordered);
	if (cancelled())
		return originals;
	reportProgress(88);
	consider(reordered);

	QHash<int, QVector<QPointF>> lanes = reordered;
	shiftLanes(lanes);
	reportProgress(100);
	if (cancelled())
		return originals;
	consider(lanes);

	if (variants.isEmpty())
		return originals;
	const auto less = [](const Report &a, const Report &b) {
		if (a.crossings != b.crossings)
			return a.crossings < b.crossings;
		if (a.bends != b.bends)
			return a.bends < b.bends;
		return a.length < b.length;
	};
	const Variant *best = &variants.first();
	for (const Variant &variant : variants) {
		if (less(variant.report, best->report))
			best = &variant;
	}
	return best->paths;
}

} // namespace svedit::diagram
