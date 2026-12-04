#include "diagram/GridChannelRouter.h"

#include <QMap>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <queue>

namespace svedit::diagram {
namespace {

constexpr qreal kLead = 13.0;
constexpr qreal kLineGap = 8.0;
constexpr qreal kMinCenterGap = 9.7;
constexpr qreal kObstacleClear = 4.0;
constexpr qreal kTurnCost = 12.0;
constexpr qreal kCrossCost = 90.0;
constexpr qreal kConflictCost = 100000.0;
constexpr qreal kEps = 0.01;

using Segment = QPair<QPointF, QPointF>;

bool nearly(qreal a, qreal b) { return qAbs(a - b) <= kEps; }
bool isHorizontal(const Segment &segment)
{
	return nearly(segment.first.y(), segment.second.y());
}
bool isVertical(const Segment &segment)
{
	return nearly(segment.first.x(), segment.second.x());
}

int faceOf(const QRectF &rect, const QPointF &point)
{
	const qreal d[4] = { qAbs(point.x() - rect.left()), qAbs(point.x() - rect.right()),
		qAbs(point.y() - rect.top()), qAbs(point.y() - rect.bottom()) };
	int face = 0;
	for (int i = 1; i < 4; ++i)
		if (d[i] < d[face])
			face = i;
	return face;
}

QPointF normalOf(int face)
{
	switch (face) {
	case 0: return QPointF(-1, 0);
	case 1: return QPointF(1, 0);
	case 2: return QPointF(0, -1);
	default: return QPointF(0, 1);
	}
}

QVector<Segment> segmentsOf(const QVector<QPointF> &points)
{
	QVector<Segment> result;
	for (int i = 1; i < points.size(); ++i)
		result.append(qMakePair(points.at(i - 1), points.at(i)));
	return result;
}

QVector<QPointF> simplifyPath(const QVector<QPointF> &points)
{
	QVector<QPointF> compact;
	for (const QPointF &point : points) {
		if (compact.isEmpty()
			|| std::hypot(point.x() - compact.last().x(),
				point.y() - compact.last().y()) > kEps)
			compact.append(point);
	}
	if (compact.size() < 3)
		return compact;
	QVector<QPointF> result;
	result.append(compact.first());
	for (int i = 1; i + 1 < compact.size(); ++i) {
		const QPointF &a = result.last();
		const QPointF &b = compact.at(i);
		const QPointF &c = compact.at(i + 1);
		const bool collinearX = nearly(a.x(), b.x()) && nearly(b.x(), c.x());
		const bool collinearY = nearly(a.y(), b.y()) && nearly(b.y(), c.y());
		if (!collinearX && !collinearY)
			result.append(b);
	}
	result.append(compact.last());
	return result;
}

bool touches(const Segment &first, const Segment &second)
{
	const QPointF firstPoints[2] = { first.first, first.second };
	const QPointF secondPoints[2] = { second.first, second.second };
	for (const QPointF &a : firstPoints) {
		for (const QPointF &b : secondPoints) {
			if (std::hypot(a.x() - b.x(), a.y() - b.y()) <= 0.8)
				return true;
		}
	}
	return false;
}

QPair<bool, bool> segmentRelation(const Segment &first, const Segment &second)
{
	const QPointF &a = first.first;
	const QPointF &b = first.second;
	const QPointF &c = second.first;
	const QPointF &d = second.second;
	const bool firstH = isHorizontal(first);
	const bool firstV = isVertical(first);
	const bool secondH = isHorizontal(second);
	const bool secondV = isVertical(second);
	if (firstH && secondH) {
		const qreal overlap = qMin(qMax(a.x(), b.x()), qMax(c.x(), d.x()))
			- qMax(qMin(a.x(), b.x()), qMin(c.x(), d.x()));
		if (overlap > 0.8) {
			const qreal gap = qAbs(a.y() - c.y());
			if (gap < kLineGap + 1.7)
				return qMakePair(true, false);
			if (gap < kMinCenterGap && !touches(first, second))
				return qMakePair(true, false);
		}
	} else if (firstV && secondV) {
		const qreal overlap = qMin(qMax(a.y(), b.y()), qMax(c.y(), d.y()))
			- qMax(qMin(a.y(), b.y()), qMin(c.y(), d.y()));
		if (overlap > 0.8) {
			const qreal gap = qAbs(a.x() - c.x());
			if (gap < kLineGap + 1.7)
				return qMakePair(true, false);
			if (gap < kMinCenterGap && !touches(first, second))
				return qMakePair(true, false);
		}
	} else if (firstH && secondV) {
		if (qMin(a.x(), b.x()) < c.x() && c.x() < qMax(a.x(), b.x())
			&& qMin(c.y(), d.y()) < a.y() && a.y() < qMax(c.y(), d.y()))
			return qMakePair(false, true);
	} else if (firstV && secondH) {
		if (qMin(a.y(), b.y()) < c.y() && c.y() < qMax(a.y(), b.y())
			&& qMin(c.x(), d.x()) < a.x() && a.x() < qMax(c.x(), d.x()))
			return qMakePair(false, true);
	}
	return qMakePair(false, false);
}

class SegmentIndex {
public:
	explicit SegmentIndex(const QVector<Segment> &used)
	{
		for (const Segment &segment : used) {
			if (isHorizontal(segment))
				m_horizontal.append(qMakePair(segment.first.y(), segment));
			else if (isVertical(segment))
				m_vertical.append(qMakePair(segment.first.x(), segment));
		}
		std::stable_sort(m_horizontal.begin(), m_horizontal.end(),
			[](const QPair<qreal, Segment> &a, const QPair<qreal, Segment> &b) {
				return a.first < b.first;
			});
		std::stable_sort(m_vertical.begin(), m_vertical.end(),
			[](const QPair<qreal, Segment> &a, const QPair<qreal, Segment> &b) {
				return a.first < b.first;
			});
		for (const auto &item : m_horizontal)
			m_horizontalKeys.append(item.first);
		for (const auto &item : m_vertical)
			m_verticalKeys.append(item.first);
	}

	qreal penalty(const Segment &segment) const
	{
		qreal extra = 0.0;
		const auto add = [&extra, &segment](const Segment &old) {
			const QPair<bool, bool> relation = segmentRelation(segment, old);
			if (relation.first)
				extra += kConflictCost;
			if (relation.second)
				extra += kCrossCost;
		};
		if (isHorizontal(segment)) {
			const qreal low = qMin(segment.first.x(), segment.second.x());
			const qreal high = qMax(segment.first.x(), segment.second.x());
			forEachInWindow(m_horizontal, m_horizontalKeys, segment.first.y(), add);
			forEachInRange(m_vertical, m_verticalKeys, low, high, add);
		} else if (isVertical(segment)) {
			const qreal low = qMin(segment.first.y(), segment.second.y());
			const qreal high = qMax(segment.first.y(), segment.second.y());
			forEachInWindow(m_vertical, m_verticalKeys, segment.first.x(), add);
			forEachInRange(m_horizontal, m_horizontalKeys, low, high, add);
		}
		return extra;
	}

private:
	static qreal window() { return qMax(kLineGap + 1.7, kMinCenterGap) + 0.01; }

	template <typename Function>
	static void forEachInWindow(const QVector<QPair<qreal, Segment>> &items,
		const QVector<qreal> &keys, qreal center, Function add)
	{
		const auto left = std::lower_bound(keys.constBegin(), keys.constEnd(),
			center - window());
		const auto right = std::upper_bound(keys.constBegin(), keys.constEnd(),
			center + window());
		for (auto it = left; it != right; ++it)
			add(items.at(int(it - keys.constBegin())).second);
	}

	template <typename Function>
	static void forEachInRange(const QVector<QPair<qreal, Segment>> &items,
		const QVector<qreal> &keys, qreal low, qreal high, Function add)
	{
		const auto left = std::lower_bound(keys.constBegin(), keys.constEnd(), low);
		const auto right = std::upper_bound(keys.constBegin(), keys.constEnd(), high);
		for (auto it = left; it != right; ++it)
			add(items.at(int(it - keys.constBegin())).second);
	}

	QVector<QPair<qreal, Segment>> m_horizontal;
	QVector<QPair<qreal, Segment>> m_vertical;
	QVector<qreal> m_horizontalKeys;
	QVector<qreal> m_verticalKeys;
};

struct QueueNode {
	double estimate = 0;
	double cost = 0;
	int x = 0;
	int y = 0;
	int direction = 0;
};

struct QueueCompare {
	bool operator()(const QueueNode &a, const QueueNode &b) const
	{
		if (!nearly(a.estimate, b.estimate)) return a.estimate > b.estimate;
		if (!nearly(a.cost, b.cost)) return a.cost > b.cost;
		if (a.x != b.x) return a.x > b.x;
		if (a.y != b.y) return a.y > b.y;
		return a.direction > b.direction;
	}
};

int directionIndex(const QPointF &vector)
{
	if (vector.x() > 0.5) return 0;
	if (vector.x() < -0.5) return 1;
	if (vector.y() > 0.5) return 2;
	return 3;
}

QVector<QPointF> routeAStar(const QPointF &start, const QPointF &end,
	const QVector<QRectF> &obstacles, const QVector<Segment> &used,
	const QVector<QRectF> &titles, const QPointF *startNormal,
	const QPointF *endNormal)
{
	const SegmentIndex index(used);
	const double offsets[] = { -90.0, -72.0, -56.0, -42.0, -30.0, -19.0, -6.0,
		6.0, 19.0, 32.0, 45.0, 60.0, 78.0 };
	QVector<double> xs{ start.x(), end.x() };
	QVector<double> ys{ start.y(), end.y() };
	for (const QRectF &obstacle : obstacles) {
		for (double offset : offsets) {
			xs.append(obstacle.left() + offset);
			xs.append(obstacle.right() + offset);
			ys.append(obstacle.top() + offset);
			ys.append(obstacle.bottom() + offset);
		}
		xs.append(obstacle.center().x());
		ys.append(obstacle.center().y());
	}
	std::sort(xs.begin(), xs.end());
	xs.erase(std::unique(xs.begin(), xs.end(),
		[](double a, double b) { return nearly(a, b); }), xs.end());
	std::sort(ys.begin(), ys.end());
	ys.erase(std::unique(ys.begin(), ys.end(),
		[](double a, double b) { return nearly(a, b); }), ys.end());

	const auto inside = [&obstacles](const QPointF &point) {
		for (const QRectF &obstacle : obstacles) {
			if (obstacle.left() + 0.01 < point.x()
				&& point.x() < obstacle.right() - 0.01
				&& obstacle.top() + 0.01 < point.y()
				&& point.y() < obstacle.bottom() - 0.01)
				return true;
		}
		return false;
	};
	const auto segmentBlocked = [&obstacles](const QPointF &a, const QPointF &b) {
		for (const QRectF &obstacle : obstacles) {
			if (nearly(a.y(), b.y())) {
				if (obstacle.top() + 0.01 < a.y()
					&& a.y() < obstacle.bottom() - 0.01) {
					const qreal low = qMin(a.x(), b.x());
					const qreal high = qMax(a.x(), b.x());
					if (high > obstacle.left() + 0.01
						&& low < obstacle.right() - 0.01)
						return true;
				}
			} else if (nearly(a.x(), b.x())) {
				if (obstacle.left() + 0.01 < a.x()
					&& a.x() < obstacle.right() - 0.01) {
					const qreal low = qMin(a.y(), b.y());
					const qreal high = qMax(a.y(), b.y());
					if (high > obstacle.top() + 0.01
						&& low < obstacle.bottom() - 0.01)
						return true;
				}
			}
		}
		return false;
	};

	if (inside(start) || inside(end))
		return QVector<QPointF>();

	QHash<qint64, int> xIndex;
	for (int i = 0; i < xs.size(); ++i)
		xIndex.insert(qRound64(xs.at(i) * 1000.0), i);
	QHash<qint64, int> yIndex;
	for (int i = 0; i < ys.size(); ++i)
		yIndex.insert(qRound64(ys.at(i) * 1000.0), i);
	const int startX = xIndex.value(qRound64(start.x() * 1000.0), -1);
	const int startY = yIndex.value(qRound64(start.y() * 1000.0), -1);
	const int endX = xIndex.value(qRound64(end.x() * 1000.0), -1);
	const int endY = yIndex.value(qRound64(end.y() * 1000.0), -1);
	if (startX < 0 || startY < 0 || endX < 0 || endY < 0)
		return QVector<QPointF>();

	const qint64 yCount = ys.size();
	const auto code = [yCount](int x, int y, int direction) -> quint64 {
		return (quint64(quint32(x)) * quint64(yCount) + quint64(quint32(y))) * 5
			+ quint64(quint32(direction));
	};
	QHash<quint64, double> best;
	QHash<quint64, quint64> previous;
	std::priority_queue<QueueNode, QVector<QueueNode>, QueueCompare> queue;
	best.insert(code(startX, startY, 4), 0.0);
	queue.push({ std::hypot(end.x() - start.x(), end.y() - start.y()), 0.0,
		startX, startY, 4 });

	const int directions[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 } };
	const int endDirection = endNormal
		? directionIndex(QPointF(-endNormal->x(), -endNormal->y())) : -1;

	while (!queue.empty()) {
		const QueueNode node = queue.top();
		queue.pop();
		const quint64 state = code(node.x, node.y, node.direction);
		if (node.cost > best.value(state, 1e18) + kEps)
			continue;
		if (node.x == endX && node.y == endY) {
			if (endDirection >= 0 && node.direction != endDirection)
				continue;
			QVector<QPointF> result;
			quint64 current = state;
			while (previous.contains(current)) {
				const quint64 position = current / 5;
				const int y = int(position % quint64(yCount));
				const int x = int(position / quint64(yCount));
				result.append(QPointF(xs.at(x), ys.at(y)));
				current = previous.value(current);
			}
			result.append(start);
			std::reverse(result.begin(), result.end());
			return result;
		}
		for (int newDirection = 0; newDirection < 4; ++newDirection) {
			const int dx = directions[newDirection][0];
			const int dy = directions[newDirection][1];
			const QPointF currentPoint(xs.at(node.x), ys.at(node.y));
			if (startNormal) {
				const qreal moveDot = dx * startNormal->x() + dy * startNormal->y();
				const qreal outward = (currentPoint.x() - start.x()) * startNormal->x()
					+ (currentPoint.y() - start.y()) * startNormal->y();
				if (outward < 2.0 * kLead && moveDot < -0.5)
					continue;
			}
			const int nextX = node.x + dx;
			const int nextY = node.y + dy;
			if (nextX < 0 || nextX >= xs.size() || nextY < 0 || nextY >= ys.size())
				continue;
			const QPointF nextPoint(xs.at(nextX), ys.at(nextY));
			if (inside(nextPoint) || segmentBlocked(currentPoint, nextPoint))
				continue;
			const Segment segment = qMakePair(currentPoint, nextPoint);
			qreal extra = index.penalty(segment);
			for (const QRectF &title : titles) {
				if (qMin(currentPoint.x(), nextPoint.x()) < title.right()
					&& qMax(currentPoint.x(), nextPoint.x()) > title.left()
					&& qMin(currentPoint.y(), nextPoint.y()) < title.bottom()
					&& qMax(currentPoint.y(), nextPoint.y()) > title.top())
					extra += 800.0;
			}
			if (node.direction != 4 && node.direction != newDirection)
				extra += kTurnCost;
			const qreal newCost = node.cost + qAbs(nextPoint.x() - currentPoint.x())
				+ qAbs(nextPoint.y() - currentPoint.y()) + extra;
			const quint64 newState = code(nextX, nextY, newDirection);
			if (newCost + kEps >= best.value(newState, 1e18))
				continue;
			best.insert(newState, newCost);
			previous.insert(newState, state);
			queue.push({ newCost + qAbs(nextPoint.x() - end.x())
					+ qAbs(nextPoint.y() - end.y()), newCost, nextX, nextY,
				newDirection });
		}
	}
	return QVector<QPointF>();
}

QPair<int, int> pathCost(const QVector<QPointF> &path, const QVector<Segment> &used,
	qreal *length = nullptr)
{
	int conflicts = 0;
	int crossings = 0;
	qreal total = 0;
	for (const Segment &segment : segmentsOf(path)) {
		for (const Segment &old : used) {
			const QPair<bool, bool> relation = segmentRelation(segment, old);
			if (relation.first)
				++conflicts;
			if (relation.second)
				++crossings;
		}
		total += qAbs(segment.second.x() - segment.first.x())
			+ qAbs(segment.second.y() - segment.first.y());
	}
	if (length)
		*length = total;
	return qMakePair(conflicts, crossings);
}

QVector<QPair<QPointF, QPointF>> faceCandidates(const QRectF &block, const QRectF &target)
{
	const qreal targetX = qBound(block.left() + 10.0, target.center().x(),
		block.right() - 10.0);
	const qreal targetY = qBound(block.top() + 10.0, target.center().y(),
		block.bottom() - 10.0);
	const qreal dx = target.center().x() - block.center().x();
	const qreal dy = target.center().y() - block.center().y();
	QVector<QPair<QPointF, QPointF>> result;
	if (qAbs(dx) >= qAbs(dy)) {
		result.append(qMakePair(QPointF(block.right() + 6.0, targetY), QPointF(1, 0)));
		result.append(qMakePair(QPointF(block.left() - 6.0, targetY), QPointF(-1, 0)));
	} else {
		result.append(qMakePair(QPointF(targetX, block.bottom() + 6.0), QPointF(0, 1)));
		result.append(qMakePair(QPointF(targetX, block.top() - 6.0), QPointF(0, -1)));
	}
	return result;
}

} // namespace

GridChannelRouter::GridChannelRouter(QVector<GridRouterBlock> blocks,
	QVector<GridRouterBundle> bundles)
	: m_blocks(std::move(blocks)), m_bundles(std::move(bundles))
{
	for (const GridRouterBlock &block : m_blocks) {
		const qreal width = qMin(block.rect.width() - 8.0,
			qMax(24.0, block.name.size() * 8.0 + 6.0));
		m_titleBands.append(QRectF(block.rect.center().x() - width / 2.0,
			block.rect.top() - 24.0, width, 24.0));
	}
}

GridRouterResult GridChannelRouter::run()
{
	GridRouterResult result;
	if (m_blocks.isEmpty() || m_bundles.isEmpty())
		return result;
	QMap<int, GridRouterBlock> byId;
	QVector<QRectF> rects;
	for (const GridRouterBlock &block : m_blocks) {
		byId.insert(block.id, block);
		rects.append(block.rect);
	}
	QMap<int, GridRouterBundle> bundleById;
	for (const GridRouterBundle &bundle : m_bundles) {
		if (!byId.contains(bundle.from) || !byId.contains(bundle.to))
			continue;
		bundleById.insert(bundle.index, bundle);
	}

	// ---- 端口分配：主轴选面，同面槽位按对端坐标排序 ----
	struct Request {
		int edge = -1;
		int side = 0;
		qreal along = 0;
	};
	QMap<QPair<int, int>, QVector<Request>> requests;
	for (const GridRouterBundle &bundle : bundleById) {
		for (int side = 0; side < 2; ++side) {
			const GridRouterBlock &block = byId.value(side == 0 ? bundle.from : bundle.to);
			const GridRouterBlock &other = byId.value(side == 0 ? bundle.to : bundle.from);
			const qreal dx = other.rect.center().x() - block.rect.center().x();
			const qreal dy = other.rect.center().y() - block.rect.center().y();
			int face = 0;
			if (qAbs(dx) >= qAbs(dy))
				face = dx >= 0 ? 1 : 0;
			else if (dy >= 0)
				face = 3;
			else
				face = dx >= 0 ? 1 : 0; // 顶面会穿过标题带，朝上改走侧面
			const qreal along = (face == 2 || face == 3)
				? qBound(block.rect.left() + 10.0, other.rect.center().x(),
					block.rect.right() - 10.0)
				: qBound(block.rect.top() + 10.0, other.rect.center().y(),
					block.rect.bottom() - 10.0);
			requests[qMakePair(block.id, face)].append({ bundle.index, side, along });
		}
	}
	QHash<int, QPointF> startPoints;
	QHash<int, QPointF> endPoints;
	for (auto it = requests.begin(); it != requests.end(); ++it) {
		const QRectF rect = byId.value(it.key().first).rect;
		const int face = it.key().second;
		QVector<Request> items = it.value();
		std::sort(items.begin(), items.end(), [](const Request &a, const Request &b) {
			if (!nearly(a.along, b.along)) return a.along < b.along;
			if (a.edge != b.edge) return a.edge < b.edge;
			return a.side < b.side;
		});
		const bool verticalFace = face == 2 || face == 3;
		const qreal low = verticalFace ? rect.left() + 10.0 : rect.top() + 10.0;
		const qreal high = verticalFace ? rect.right() - 10.0 : rect.bottom() - 10.0;
		const qreal step = items.size() > 1
			? qMin(kMinCenterGap + 1.5, (high - low) / (items.size() - 1)) : 0.0;
		qreal start = (low + high) / 2.0 - (items.size() - 1) * step / 2.0;
		start = qBound(low, start, high - (items.size() - 1) * step);
		for (int i = 0; i < items.size(); ++i) {
			const qreal along = start + i * step;
			QPointF point;
			switch (face) {
			case 0: point = QPointF(rect.left() - 6.0, along); break;
			case 1: point = QPointF(rect.right() + 6.0, along); break;
			case 2: point = QPointF(along, rect.top() - 6.0); break;
			default: point = QPointF(along, rect.bottom() + 6.0); break;
			}
			if (items.at(i).side == 0)
				startPoints.insert(items.at(i).edge, point);
			else
				endPoints.insert(items.at(i).edge, point);
		}
	}

	const auto routeFixed = [&](const QPointF &start, const QPointF &end,
		const QPointF &startNormal, const QPointF &endNormal,
		const QVector<Segment> &used) -> QVector<QPointF> {
		const QPointF startEscape = start + startNormal * kLead;
		const QPointF endEscape = end + endNormal * kLead;
		const QVector<QPointF> inner = routeAStar(startEscape, endEscape, rects, used,
			m_titleBands, &startNormal, &endNormal);
		if (inner.isEmpty())
			return QVector<QPointF>();
		QVector<QPointF> path{ start, startEscape };
		for (int i = 1; i + 1 < inner.size(); ++i)
			path.append(inner.at(i));
		path.append(endEscape);
		path.append(end);
		QVector<QPointF> deduped;
		for (const QPointF &point : path) {
			if (deduped.isEmpty() || deduped.last() != point)
				deduped.append(point);
		}
		return deduped;
	};

	const auto routeEdge = [&](int from, int to, const QVector<Segment> &used)
		-> QVector<QPointF> {
		QVector<QPointF> best;
		int bestConflicts = 1e9;
		int bestCrossings = 1e9;
		qreal bestLength = 0;
		for (const auto &startCandidate : faceCandidates(byId.value(from).rect,
			byId.value(to).rect)) {
			for (const auto &endCandidate : faceCandidates(byId.value(to).rect,
				byId.value(from).rect)) {
				const QVector<QPointF> path = routeFixed(startCandidate.first,
					endCandidate.first, startCandidate.second, endCandidate.second, used);
				if (path.isEmpty())
					continue;
				qreal length = 0;
				const QPair<int, int> cost = pathCost(path, used, &length);
				if (cost.first < bestConflicts
					|| (cost.first == bestConflicts && (cost.second < bestCrossings
						|| (cost.second == bestCrossings && length < bestLength)))) {
					best = path;
					bestConflicts = cost.first;
					bestCrossings = cost.second;
					bestLength = length;
				}
			}
		}
		return best;
	};

	// ---- 端点距离大的先布 ----
	QVector<QPair<qreal, int>> order;
	for (const GridRouterBundle &bundle : bundleById) {
		const QRectF fromRect = byId.value(bundle.from).rect;
		const QRectF toRect = byId.value(bundle.to).rect;
		order.append(qMakePair(-(qAbs(fromRect.center().x() - toRect.center().x())
			+ qAbs(fromRect.center().y() - toRect.center().y())), bundle.index));
	}
	std::sort(order.begin(), order.end());

	QMap<int, QVector<QPointF>> paths;
	QVector<Segment> used;
	for (const auto &entry : order) {
		const int index = entry.second;
		const GridRouterBundle bundle = bundleById.value(index);
		if (!startPoints.contains(index) || !endPoints.contains(index))
			continue;
		const QPointF start = startPoints.value(index);
		const QPointF end = endPoints.value(index);
		const QPointF startNormal = normalOf(faceOf(byId.value(bundle.from).rect, start));
		const QPointF endNormal = normalOf(faceOf(byId.value(bundle.to).rect, end));
		QVector<QPointF> path = routeFixed(start, end, startNormal, endNormal, used);
		if (path.isEmpty())
			path = routeEdge(bundle.from, bundle.to, used);
		if (path.isEmpty())
			continue;
		path = simplifyPath(path);
		paths.insert(index, path);
		used += segmentsOf(path);
	}

	// ---- 局部回炉：仍有 A11 冲突的边用其它所有线作障碍重路由 ----
	for (int pass = 0; pass < 3; ++pass) {
		bool changed = false;
		for (auto it = paths.begin(); it != paths.end(); ++it) {
			const int index = it.key();
			QVector<Segment> otherUsed;
			for (auto other = paths.begin(); other != paths.end(); ++other) {
				if (other.key() != index)
					otherUsed += segmentsOf(other.value());
			}
			qreal currentLength = 0;
			const QPair<int, int> currentCost = pathCost(it.value(), otherUsed,
				&currentLength);
			if (currentCost.first == 0)
				continue;
			const GridRouterBundle bundle = bundleById.value(index);
			const QPointF start = it.value().first();
			const QPointF end = it.value().last();
			const QPointF startNormal = normalOf(faceOf(byId.value(bundle.from).rect, start));
			const QPointF endNormal = normalOf(faceOf(byId.value(bundle.to).rect, end));
			const QVector<QPointF> candidate = routeFixed(start, end, startNormal,
				endNormal, otherUsed);
			if (candidate.isEmpty())
				continue;
			qreal candidateLength = 0;
			const QPair<int, int> candidateCost = pathCost(candidate, otherUsed,
				&candidateLength);
			if (candidateCost.first < currentCost.first
				&& candidateCost.second <= currentCost.second) {
				it.value() = simplifyPath(candidate);
				changed = true;
			}
		}
		if (!changed)
			break;
	}

	for (auto it = paths.begin(); it != paths.end(); ++it) {
		const GridRouterBundle bundle = bundleById.value(it.key());
		result.paths.insert(it.key(), it.value());
		result.endpoints.insert(it.key(), qMakePair(bundle.from, bundle.to));
	}
	return result;
}

} // namespace svedit::diagram
