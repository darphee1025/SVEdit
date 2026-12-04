#include "diagram/ElkTopEntries.h"

#include <QHash>
#include <QMap>
#include <QPair>
#include <QRectF>

#include <cmath>

namespace svedit::diagram {

namespace {

using Path = QVector<QPointF>;

constexpr qreal kEps = 1e-6;
constexpr qreal kTopZone = 28.0;
constexpr qreal kTopLead = 19.0;
constexpr qreal kTopMargin = 6.0;
constexpr qreal kTopGap = 8.0;

bool nearly(qreal a, qreal b) { return std::abs(a - b) < kEps; }

Path simplify(const Path &input) {
	Path result;
	for (const QPointF &point : input) {
		if (!result.isEmpty()
			&& std::hypot(point.x() - result.last().x(),
				point.y() - result.last().y()) < kEps)
			continue;
		result.append(point);
		while (result.size() >= 3) {
			const QPointF &a = result.at(result.size() - 3);
			const QPointF &b = result.at(result.size() - 2);
			const QPointF &c = result.at(result.size() - 1);
			const bool sameX = nearly(a.x(), b.x()) && nearly(b.x(), c.x());
			const bool sameY = nearly(a.y(), b.y()) && nearly(b.y(), c.y());
			if (!sameX && !sameY)
				break;
			result.remove(result.size() - 2);
		}
	}
	return result;
}

int faceOf(const QRectF &rect, const QPointF &point) {
	const qreal distances[4] = {
		std::abs(point.x() - rect.left()),
		std::abs(point.x() - rect.right()),
		std::abs(point.y() - rect.top()),
		std::abs(point.y() - rect.bottom())
	};
	int best = 0;
	for (int i = 1; i < 4; ++i)
		if (distances[i] < distances[best])
			best = i;
	return best;
}

bool crossesTitle(qreal first, qreal second, const ElkStyleBlock &block) {
	const qreal width = block.titleWidth > 0
		? block.titleWidth : std::max<qreal>(24.0, block.title.size() * 8.0 + 6.0);
	const qreal left = block.rect.center().x() - width / 2.0;
	const qreal right = block.rect.center().x() + width / 2.0;
	const qreal low = std::min(first, second);
	const qreal high = std::max(first, second);
	return high > left && low < right;
}

qreal placeTop(const QMap<int, QVector<qreal>> &used, int block,
	qreal desired, const QRectF &rect) {
	const qreal low = rect.left() + kTopMargin;
	const qreal high = rect.right() - kTopMargin;
	QVector<qreal> candidates{ qBound(low, desired, high) };
	for (int step = 1; step < 8; ++step) {
		candidates.append(qBound(low, desired + step * kTopGap, high));
		candidates.append(qBound(low, desired - step * kTopGap, high));
	}
	const QVector<qreal> existing = used.value(block);
	for (qreal candidate : candidates) {
		bool free = true;
		for (qreal value : existing) {
			if (std::abs(candidate - value) < kTopGap - kEps) {
				free = false;
				break;
			}
		}
		if (free)
			return candidate;
	}
	return qBound(low, desired, high);
}

} // namespace

ElkTopEntriesReport reattachTopEntries(QVector<ElkStyleBlock> &blocks,
	QVector<ElkStyleEdge> &edges, bool titlesInside, bool titlesBelow) {
	ElkTopEntriesReport report;
	QMap<int, const ElkStyleBlock *> blockById;
	for (const ElkStyleBlock &block : blocks)
		blockById.insert(block.index, &block);
	const bool titlesAbove = !titlesInside && !titlesBelow;
	QMap<int, QVector<qreal>> usedTop;

	for (ElkStyleEdge &edge : edges) {
		if (edge.boundary || edge.fromBlock < 0 || edge.toBlock < 0
			|| edge.raw.size() < 3)
			continue;
		if (!blockById.contains(edge.fromBlock) || !blockById.contains(edge.toBlock))
			continue;
		Path points = edge.raw;
		bool modified = false;

		const ElkStyleBlock *target = blockById.value(edge.toBlock);
		if (target) {
			const QPointF last = points.last();
			const QPointF previous = points.at(points.size() - 2);
			const QPointF before = points.at(points.size() - 3);
			const int face = faceOf(target->rect, last);
			if ((face == 0 || face == 1)
				&& std::abs(last.y() - target->rect.top()) <= kTopZone
				&& nearly(last.y(), previous.y())
				&& nearly(previous.x(), before.x())
				&& before.y() < target->rect.top() - kTopLead) {
				const qreal topX = placeTop(usedTop, edge.toBlock, previous.x(),
					target->rect);
				if (!titlesAbove || !crossesTitle(previous.x(), topX, *target)) {
					Path adjusted = points.mid(0, points.size() - 2);
					adjusted.append(QPointF(previous.x(),
						target->rect.top() - kTopLead));
					adjusted.append(QPointF(topX, target->rect.top() - kTopLead));
					adjusted.append(QPointF(topX, target->rect.top()));
					points = simplify(adjusted);
					usedTop[edge.toBlock].append(topX);
					modified = true;
				}
			}
		}

		const ElkStyleBlock *source = blockById.value(edge.fromBlock);
		if (source) {
			const QPointF first = points.first();
			const QPointF second = points.at(1);
			const QPointF after = points.at(2);
			const int face = faceOf(source->rect, first);
			if ((face == 0 || face == 1)
				&& std::abs(first.y() - source->rect.top()) <= kTopZone
				&& nearly(first.y(), second.y())
				&& nearly(second.x(), after.x())
				&& after.y() < source->rect.top() - kTopLead) {
				const qreal topX = placeTop(usedTop, edge.fromBlock, second.x(),
					source->rect);
				if (!titlesAbove || !crossesTitle(second.x(), topX, *source)) {
					Path adjusted;
					adjusted.append(QPointF(topX, source->rect.top()));
					adjusted.append(QPointF(topX, source->rect.top() - kTopLead));
					adjusted.append(QPointF(second.x(), source->rect.top() - kTopLead));
					adjusted += points.mid(2);
					points = simplify(adjusted);
					usedTop[edge.fromBlock].append(topX);
					modified = true;
				}
			}
		}

		if (modified) {
			edge.raw = points;
			report.moved += 1;
		}
	}
	return report;
}

} // namespace svedit::diagram
