#include "diagram/ElkSimplePolish.h"

#include <QHash>
#include <QMap>
#include <QRectF>

#include <algorithm>
#include <cmath>

namespace svedit::diagram {

namespace {

using Path = QVector<QPointF>;

constexpr qreal kEps = 1e-6;
constexpr qreal kSquareOuter = 6.0;
constexpr qreal kStartVisible = 6.0;
constexpr qreal kEndVisible = 13.0;
constexpr qreal kLineWidth = 1.7;
constexpr qreal kMinCenter = 6.0;
constexpr qreal kTitleH = 24.0;
constexpr int kMaxSteps = 60;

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

bool orthogonal(const Path &points) {
	for (int i = 0; i + 1 < points.size(); ++i) {
		if (!nearly(points.at(i).x(), points.at(i + 1).x())
			&& !nearly(points.at(i).y(), points.at(i + 1).y()))
			return false;
	}
	return true;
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

bool perpendicularLead(const QRectF &rect, const QPointF &point,
	const QPointF &inward, bool *horizontal) {
	const int face = faceOf(rect, point);
	*horizontal = nearly(point.y(), inward.y());
	const bool vertical = nearly(point.x(), inward.x());
	return face <= 1 ? *horizontal : vertical;
}

qreal leadDistance(const QPointF &point, const QPointF &inward) {
	return std::hypot(inward.x() - point.x(), inward.y() - point.y());
}

QRectF segmentRect(const QPointF &a, const QPointF &b) {
	return QRectF(QPointF(std::min(a.x(), b.x()), std::min(a.y(), b.y())),
		QPointF(std::max(a.x(), b.x()), std::max(a.y(), b.y())))
		.adjusted(-0.85, -0.85, 0.85, 0.85);
}

bool pathClear(const Path &points, const QMap<int, QRectF> &blocks,
	const QVector<QRectF> &bands, int source, int target) {
	for (int i = 0; i + 1 < points.size(); ++i) {
		const QRectF segment = segmentRect(points.at(i), points.at(i + 1));
		for (auto it = blocks.begin(); it != blocks.end(); ++it) {
			if ((i == 0 && it.key() == source)
				|| (i + 2 == points.size() && it.key() == target))
				continue;
			if (segment.intersects(it.value().adjusted(-1.0, -1.0, 1.0, 1.0)))
				return false;
		}
		for (const QRectF &band : bands) {
			if (segment.intersects(band.adjusted(-4.0, -4.0, 4.0, 4.0)))
				return false;
		}
	}
	return true;
}

struct EdgeInfo {
	int source = -1;
	int target = -1;
};

struct Conflict {
	int firstEdge = -1;
	int firstSegment = 0;
	int secondEdge = -1;
	int secondSegment = 0;
};

bool sharesEndpoint(const QPointF &a, const QPointF &b) {
	return std::hypot(a.x() - b.x(), a.y() - b.y()) < 0.6;
}

QVector<Conflict> lineConflicts(const QMap<int, Path> &paths) {
	QVector<Conflict> result;
	const QVector<int> ids = paths.keys().toVector();
	for (int first = 0; first < ids.size(); ++first) {
		const Path &firstPath = paths.value(ids.at(first));
		for (int second = first + 1; second < ids.size(); ++second) {
			const Path &secondPath = paths.value(ids.at(second));
			for (int i = 0; i + 1 < firstPath.size(); ++i) {
				const QPointF &a = firstPath.at(i);
				const QPointF &b = firstPath.at(i + 1);
				const bool firstHorizontal = nearly(a.y(), b.y());
				const bool firstVertical = nearly(a.x(), b.x());
				if (!firstHorizontal && !firstVertical)
					continue;
				for (int j = 0; j + 1 < secondPath.size(); ++j) {
					const QPointF &c = secondPath.at(j);
					const QPointF &d = secondPath.at(j + 1);
					const bool secondHorizontal = nearly(c.y(), d.y());
					const bool secondVertical = nearly(c.x(), d.x());
					if (firstHorizontal != secondHorizontal
						|| firstVertical != secondVertical)
						continue;
					const qreal lo1 = firstHorizontal ? std::min(a.x(), b.x())
						: std::min(a.y(), b.y());
					const qreal hi1 = firstHorizontal ? std::max(a.x(), b.x())
						: std::max(a.y(), b.y());
					const qreal lo2 = secondHorizontal ? std::min(c.x(), d.x())
						: std::min(c.y(), d.y());
					const qreal hi2 = secondHorizontal ? std::max(c.x(), d.x())
						: std::max(c.y(), d.y());
					if (std::min(hi1, hi2) - std::max(lo1, lo2) <= 0.8)
						continue;
					const qreal centerGap = firstHorizontal
						? std::abs(a.y() - c.y()) : std::abs(a.x() - c.x());
					const bool shared = sharesEndpoint(a, c)
						|| sharesEndpoint(a, d) || sharesEndpoint(b, c)
						|| sharesEndpoint(b, d);
					if (centerGap < kLineWidth) {
						result.append({ ids.at(first), i, ids.at(second), j });
					} else if (centerGap < kMinCenter && !shared) {
						result.append({ ids.at(first), i, ids.at(second), j });
					}
				}
			}
		}
	}
	return result;
}

Path shiftSegment(const Path &points, int index, qreal coordinate) {
	if (index < 0 || index + 1 >= points.size())
		return points;
	const QPointF a = points.at(index);
	const QPointF b = points.at(index + 1);
	Path result = points;
	if (nearly(a.y(), b.y())) {
		result[index] = QPointF(a.x(), coordinate);
		result[index + 1] = QPointF(b.x(), coordinate);
	} else if (nearly(a.x(), b.x())) {
		result[index] = QPointF(coordinate, a.y());
		result[index + 1] = QPointF(coordinate, b.y());
	} else {
		return points;
	}
	result = simplify(result);
	return orthogonal(result) ? result : points;
}

bool leadsValid(const Path &points, const QRectF &source, const QRectF &target) {
	if (points.size() < 2)
		return true;
	{
		const QPointF point = points.first();
		const QPointF inward = points.at(1);
		bool horizontal = false;
		if (perpendicularLead(source, point, inward, &horizontal)) {
			const qreal raw = leadDistance(point, inward);
			if (raw - kSquareOuter < kStartVisible - 0.05)
				return false;
		}
	}
	{
		const QPointF point = points.last();
		const QPointF inward = points.at(points.size() - 2);
		bool horizontal = false;
		if (perpendicularLead(target, point, inward, &horizontal)) {
			const qreal raw = leadDistance(point, inward);
			if (raw - kSquareOuter < kEndVisible - 0.05)
				return false;
		}
	}
	return true;
}

Path ensureLead(const Path &points, const QRectF &rect, bool atStart) {
	if (points.size() < 4)
		return points;
	const QPointF point = atStart ? points.first() : points.last();
	const QPointF inward = atStart ? points.at(1) : points.at(points.size() - 2);
	const QPointF second = atStart ? points.at(2) : points.at(points.size() - 3);
	const QPointF third = atStart ? points.at(3) : points.at(points.size() - 4);
	bool horizontal = false;
	if (!perpendicularLead(rect, point, inward, &horizontal))
		return points;
	const qreal minimum = kSquareOuter + (atStart ? kStartVisible : kEndVisible);
	const qreal raw = leadDistance(point, inward);
	if (raw >= minimum - 0.01)
		return points;
	Path result = points;
	if (horizontal) {
		if (!nearly(inward.x(), second.x())
			|| !nearly(second.y(), third.y()))
			return points;
		const qreal border = point.x();
		const qreal coordinate = point.x() < rect.center().x()
			? border - minimum : border + minimum;
		if (atStart) {
			result[1] = QPointF(coordinate, result[1].y());
			result[2] = QPointF(coordinate, result[2].y());
		} else {
			result[result.size() - 2] = QPointF(coordinate,
				result[result.size() - 2].y());
			result[result.size() - 3] = QPointF(coordinate,
				result[result.size() - 3].y());
		}
	} else {
		if (!nearly(inward.y(), second.y())
			|| !nearly(second.x(), third.x()))
			return points;
		const qreal coordinate = point.y() < rect.center().y()
			? point.y() - minimum : point.y() + minimum;
		if (atStart) {
			result[1] = QPointF(result[1].x(), coordinate);
			result[2] = QPointF(result[2].x(), coordinate);
		} else {
			result[result.size() - 2] = QPointF(
				result[result.size() - 2].x(), coordinate);
			result[result.size() - 3] = QPointF(
				result[result.size() - 3].x(), coordinate);
		}
	}
	result = simplify(result);
	return orthogonal(result) ? result : points;
}

} // namespace

ElkSimplePolishReport polishElkSimple(QVector<ElkStyleBlock> &blocks,
	QVector<ElkStyleEdge> &edges, bool titlesInside, bool titlesBelow) {
	ElkSimplePolishReport report;
	QMap<int, QRectF> rects;
	for (const ElkStyleBlock &block : blocks)
		rects.insert(block.index, block.rect);
	QVector<QRectF> bands;
	if (!titlesInside) {
		for (const ElkStyleBlock &block : blocks) {
			const qreal width = block.titleWidth > 0 ? block.titleWidth
				: std::max<qreal>(24.0, block.title.size() * 8.0 + 6.0);
			const qreal left = block.rect.center().x() - width / 2.0;
			const qreal top = titlesBelow ? block.rect.bottom()
				: block.rect.top() - kTitleH;
			bands.append(QRectF(left, top, width, kTitleH));
		}
	}

	QMap<int, Path> paths;
	QMap<int, EdgeInfo> infos;
	for (const ElkStyleEdge &edge : edges) {
		if (edge.boundary || edge.fromBlock < 0 || edge.toBlock < 0
			|| edge.raw.size() < 2)
			continue;
		if (!rects.contains(edge.fromBlock) || !rects.contains(edge.toBlock))
			continue;
		paths.insert(edge.index, simplify(edge.raw));
		infos.insert(edge.index, { edge.fromBlock, edge.toBlock });
	}

	for (auto it = paths.begin(); it != paths.end(); ++it) {
		const EdgeInfo info = infos.value(it.key());
		Path path = it.value();
		path = ensureLead(path, rects.value(info.source), true);
		path = ensureLead(path, rects.value(info.target), false);
		if (pathClear(path, rects, bands, info.source, info.target))
			it.value() = path;
	}

	for (int step = 0; step < kMaxSteps; ++step) {
		const QVector<Conflict> conflicts = lineConflicts(paths);
		if (conflicts.isEmpty())
			break;
		const int current = conflicts.size();
		bool accepted = false;
		for (const Conflict &conflict : conflicts) {
			const QVector<QPair<int, int>> options = {
				{ conflict.firstEdge, conflict.firstSegment },
				{ conflict.secondEdge, conflict.secondSegment }
			};
			for (const auto &option : options) {
				const int edge = option.first;
				const int segment = option.second;
				Path base = paths.value(edge);
				if (segment <= 0 || segment >= base.size() - 2)
					continue;
				const QPointF a = base.at(segment);
				const QPointF b = base.at(segment + 1);
				const bool horizontal = nearly(a.y(), b.y());
				if (!horizontal && !nearly(a.x(), b.x()))
					continue;
				const qreal currentCoord = horizontal ? a.y() : a.x();
				QVector<qreal> candidates;
				for (qreal delta : { 0.0, kMinCenter, 8.0, 10.0, 12.0,
						16.0, 20.0, 24.0, 32.0, 40.0 }) {
					candidates.append(currentCoord + delta);
					candidates.append(currentCoord - delta);
				}
				std::sort(candidates.begin(), candidates.end(),
					[ currentCoord ](qreal aValue, qreal bValue) {
						return std::abs(aValue - currentCoord)
							< std::abs(bValue - currentCoord);
					});
				for (qreal coordinate : candidates) {
					if (nearly(coordinate, currentCoord))
						continue;
					const Path candidate = shiftSegment(base, segment, coordinate);
					if (candidate == base)
						continue;
					const EdgeInfo info = infos.value(edge);
					if (!leadsValid(candidate, rects.value(info.source),
							rects.value(info.target))
						|| !pathClear(candidate, rects, bands,
							info.source, info.target))
						continue;
					QMap<int, Path> trial = paths;
					trial[edge] = candidate;
					if (lineConflicts(trial).size() < current) {
						paths = trial;
						accepted = true;
						break;
					}
				}
				if (accepted)
					break;
			}
			if (accepted)
				break;
		}
		if (!accepted) {
			// 先尝试成对平移冲突段，避免单段移动引入新冲突。
			for (const Conflict &conflict : conflicts) {
				const int firstEdge = conflict.firstEdge;
				const int secondEdge = conflict.secondEdge;
				const int firstSegment = conflict.firstSegment;
				const int secondSegment = conflict.secondSegment;
				Path firstBase = paths.value(firstEdge);
				Path secondBase = paths.value(secondEdge);
				if (firstSegment <= 0 || firstSegment >= firstBase.size() - 2
					|| secondSegment <= 0 || secondSegment >= secondBase.size() - 2)
					continue;
				const QPointF firstA = firstBase.at(firstSegment);
				const QPointF firstB = firstBase.at(firstSegment + 1);
				const QPointF secondA = secondBase.at(secondSegment);
				const QPointF secondB = secondBase.at(secondSegment + 1);
				const bool firstHorizontal = nearly(firstA.y(), firstB.y());
				const bool secondHorizontal = nearly(secondA.y(), secondB.y());
				if (firstHorizontal != secondHorizontal)
					continue;
				const qreal firstCoord = firstHorizontal ? firstA.y() : firstA.x();
				const qreal secondCoord = secondHorizontal ? secondA.y() : secondA.x();
				for (qreal firstDelta : { -18.0, -12.0, -6.0, 6.0, 12.0, 18.0 }) {
					for (qreal secondDelta : { -18.0, -12.0, -6.0, 6.0, 12.0, 18.0 }) {
						const Path first = shiftSegment(firstBase, firstSegment,
							firstCoord + firstDelta);
						const Path second = shiftSegment(secondBase, secondSegment,
							secondCoord + secondDelta);
						if (first == firstBase || second == secondBase)
							continue;
						const EdgeInfo firstInfo = infos.value(firstEdge);
						const EdgeInfo secondInfo = infos.value(secondEdge);
						if (!leadsValid(first, rects.value(firstInfo.source),
								rects.value(firstInfo.target))
							|| !leadsValid(second, rects.value(secondInfo.source),
								rects.value(secondInfo.target))
							|| !pathClear(first, rects, bands,
								firstInfo.source, firstInfo.target)
							|| !pathClear(second, rects, bands,
								secondInfo.source, secondInfo.target))
							continue;
						QMap<int, Path> trial = paths;
						trial[firstEdge] = first;
						trial[secondEdge] = second;
						if (lineConflicts(trial).isEmpty()) {
							paths = trial;
							accepted = true;
							break;
						}
					}
					if (accepted)
						break;
				}
				if (accepted)
					break;
			}
		}
		if (!accepted) {
			// 成组整理同一走廊内的平行段：按 6px 中心距重新排车道。
			for (const Conflict &conflict : conflicts) {
				Path base = paths.value(conflict.firstEdge);
				const int segment = conflict.firstSegment;
				if (segment <= 0 || segment >= base.size() - 2)
					continue;
				const QPointF a = base.at(segment);
				const QPointF b = base.at(segment + 1);
				const bool horizontal = nearly(a.y(), b.y());
				if (!horizontal && !nearly(a.x(), b.x()))
					continue;
				const qreal center = horizontal ? a.y() : a.x();
				const qreal low = horizontal ? std::min(a.x(), b.x())
					: std::min(a.y(), b.y());
				const qreal high = horizontal ? std::max(a.x(), b.x())
					: std::max(a.y(), b.y());
				struct Lane { int edge; int segment; qreal coordinate; };
				QVector<Lane> lanes;
				for (auto it = paths.begin(); it != paths.end(); ++it) {
					const Path &path = it.value();
					for (int index = 1; index < path.size() - 2; ++index) {
						const QPointF &p0 = path.at(index);
						const QPointF &p1 = path.at(index + 1);
						const bool itemHorizontal = nearly(p0.y(), p1.y());
						if (horizontal != itemHorizontal
							|| (!horizontal && !nearly(p0.x(), p1.x())))
							continue;
						const qreal itemLow = horizontal ? std::min(p0.x(), p1.x())
							: std::min(p0.y(), p1.y());
						const qreal itemHigh = horizontal ? std::max(p0.x(), p1.x())
							: std::max(p0.y(), p1.y());
						if (std::min(high, itemHigh) - std::max(low, itemLow) <= 0.8)
							continue;
						const qreal coordinate = horizontal ? p0.y() : p0.x();
						if (std::abs(coordinate - center) > 60.0)
							continue;
						lanes.append({ it.key(), index, coordinate });
					}
				}
				if (lanes.size() < 2)
					continue;
				std::sort(lanes.begin(), lanes.end(),
					[](const Lane &left, const Lane &right) {
						return left.coordinate < right.coordinate;
					});
				if (lanes.size() > 12)
					lanes = lanes.mid(0, 12);
				qreal average = 0;
				for (const Lane &lane : lanes)
					average += lane.coordinate;
				average /= lanes.size();
				for (qreal spacing : { 6.0, 7.0, 8.0, 10.0 }) {
					for (qreal offset : { -20.0, -10.0, 0.0, 10.0, 20.0 }) {
						QMap<int, Path> trial = paths;
						bool valid = true;
						for (int i = 0; i < lanes.size() && valid; ++i) {
							const qreal coordinate = average + offset
								+ (i - (lanes.size() - 1) / 2.0) * spacing;
							const Path shifted = shiftSegment(trial.value(lanes.at(i).edge),
								lanes.at(i).segment, coordinate);
							if (shifted == trial.value(lanes.at(i).edge)) {
								valid = false;
								break;
							}
							trial[lanes.at(i).edge] = shifted;
						}
						if (!valid)
							continue;
						for (auto it = trial.begin(); it != trial.end() && valid; ++it) {
							const EdgeInfo info = infos.value(it.key());
							valid = leadsValid(it.value(), rects.value(info.source),
								rects.value(info.target))
								&& pathClear(it.value(), rects, bands,
									info.source, info.target);
						}
						if (valid && lineConflicts(trial).isEmpty()) {
							paths = trial;
							accepted = true;
							break;
						}
					}
					if (accepted)
						break;
				}
				if (accepted)
					break;
			}
		}
		if (!accepted) {
			// 贪心卡住时，在冲突段附近做一次更宽的自由车道扫描，优先清零。
			for (const Conflict &conflict : conflicts) {
				const QVector<QPair<int, int>> options = {
					{ conflict.firstEdge, conflict.firstSegment },
					{ conflict.secondEdge, conflict.secondSegment }
				};
				for (const auto &option : options) {
					const int edge = option.first;
					const int segment = option.second;
					Path base = paths.value(edge);
					if (segment <= 0 || segment >= base.size() - 2)
						continue;
					const QPointF a = base.at(segment);
					const QPointF b = base.at(segment + 1);
					const bool horizontal = nearly(a.y(), b.y());
					if (!horizontal && !nearly(a.x(), b.x()))
						continue;
					const qreal currentCoord = horizontal ? a.y() : a.x();
					for (int delta = -80; delta <= 80; delta += 2) {
						if (delta == 0)
							continue;
						const Path candidate = shiftSegment(base, segment,
							currentCoord + delta);
						if (candidate == base)
							continue;
						const EdgeInfo info = infos.value(edge);
						if (!leadsValid(candidate, rects.value(info.source),
								rects.value(info.target))
							|| !pathClear(candidate, rects, bands,
								info.source, info.target))
							continue;
						QMap<int, Path> trial = paths;
						trial[edge] = candidate;
						if (lineConflicts(trial).isEmpty()) {
							paths = trial;
							accepted = true;
							break;
						}
					}
					if (accepted)
						break;
				}
				if (accepted)
					break;
			}
		}
		if (!accepted)
			break;
	}

	const QVector<Conflict> remaining = lineConflicts(paths);
	report.lineConflicts = remaining.size();
	if (report.lineConflicts > 0 && qEnvironmentVariableIsSet("SVEDIT_DEBUG_SIMPLE")) {
		for (const Conflict &conflict : remaining) {
			qWarning("线距冲突：%d 段%d vs %d 段%d",
				conflict.firstEdge, conflict.firstSegment,
				conflict.secondEdge, conflict.secondSegment);
			const Path a = paths.value(conflict.firstEdge);
			const Path b = paths.value(conflict.secondEdge);
			QStringList sa, sb;
			for (const QPointF &p : a) sa.append(QStringLiteral("(%1,%2)").arg(p.x()).arg(p.y()));
			for (const QPointF &p : b) sb.append(QStringLiteral("(%1,%2)").arg(p.x()).arg(p.y()));
			qWarning("  A path %s", qPrintable(sa.join(' ')));
			qWarning("  B path %s", qPrintable(sb.join(' ')));
			qWarning("  A %s", qPrintable(QStringLiteral("%1,%2 -> %3,%4")
				.arg(a.at(conflict.firstSegment).x()).arg(a.at(conflict.firstSegment).y())
				.arg(a.at(conflict.firstSegment + 1).x())
				.arg(a.at(conflict.firstSegment + 1).y())));
			qWarning("  B %s", qPrintable(QStringLiteral("%1,%2 -> %3,%4")
				.arg(b.at(conflict.secondSegment).x()).arg(b.at(conflict.secondSegment).y())
				.arg(b.at(conflict.secondSegment + 1).x())
				.arg(b.at(conflict.secondSegment + 1).y())));
		}
	}
	for (auto it = paths.begin(); it != paths.end(); ++it) {
		const EdgeInfo info = infos.value(it.key());
		const Path &path = it.value();
		if (path.size() >= 2) {
			const QPointF start = path.first();
			const QPointF startIn = path.at(1);
			bool horizontal = false;
			if (perpendicularLead(rects.value(info.source), start, startIn,
					&horizontal)
				&& leadDistance(start, startIn) - kSquareOuter
					< kStartVisible - 0.05)
				report.shortStart += 1;
			const QPointF end = path.last();
			const QPointF endIn = path.at(path.size() - 2);
			if (perpendicularLead(rects.value(info.target), end, endIn,
					&horizontal)
				&& leadDistance(end, endIn) - kSquareOuter
					< kEndVisible - 0.05)
				report.shortEnd += 1;
		}
		for (ElkStyleEdge &edge : edges) {
			if (edge.index == it.key()) {
				edge.raw = it.value();
				break;
			}
		}
	}
	return report;
}

} // namespace svedit::diagram
