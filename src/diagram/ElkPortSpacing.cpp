#include "diagram/ElkPortSpacing.h"

#include <QHash>
#include <QMap>
#include <QPair>
#include <QRectF>

#include <algorithm>
#include <cmath>

namespace svedit::diagram {

namespace {

using Path = QVector<QPointF>;

enum Face { West = 0, East = 1, North = 2, South = 3 };

constexpr qreal kEps = 1e-6;
constexpr qreal kFaceMargin = 4.0;

bool nearly(qreal a, qreal b) { return std::abs(a - b) < kEps; }

Face faceOf(const QRectF &rect, const QPointF &point) {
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
	return static_cast<Face>(best);
}

qreal alongOf(Face face, const QPointF &point) {
	return face == West || face == East ? point.y() : point.x();
}

qreal faceBorder(const QRectF &rect, Face face) {
	switch (face) {
	case West: return rect.left();
	case East: return rect.right();
	case North: return rect.top();
	default: return rect.bottom();
	}
}

QString faceName(Face face) {
	switch (face) {
	case West: return QStringLiteral("W");
	case East: return QStringLiteral("E");
	case North: return QStringLiteral("N");
	default: return QStringLiteral("S");
	}
}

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

Path reanchorStart(const Path &points, const QRectF &rect, Face face,
	qreal oldAlong, qreal newAlong) {
	if (nearly(oldAlong, newAlong) || points.size() < 2)
		return points;
	const QPointF lead = points.at(1);
	if (face == West || face == East) {
		const qreal border = face == East ? rect.right() : rect.left();
		const qreal perpendicular = lead.x();
		if (!nearly(lead.y(), oldAlong)) {
			Path result{ QPointF(border, newAlong),
				QPointF(perpendicular, newAlong),
				QPointF(perpendicular, lead.y()) };
			result += points.mid(1);
			return simplify(result);
		}
		Path result{ QPointF(border, newAlong), QPointF(perpendicular, newAlong) };
		if (points.size() >= 3 && nearly(points.at(2).x(), perpendicular))
			result += points.mid(2);
		else {
			result.append(QPointF(perpendicular, oldAlong));
			result += points.mid(2);
		}
		return simplify(result);
	}
	const qreal border = face == South ? rect.bottom() : rect.top();
	const qreal perpendicular = lead.y();
	if (!nearly(lead.x(), oldAlong)) {
		Path result{ QPointF(newAlong, border), QPointF(newAlong, perpendicular),
			QPointF(lead.x(), perpendicular) };
		result += points.mid(1);
		return simplify(result);
	}
	Path result{ QPointF(newAlong, border), QPointF(newAlong, perpendicular) };
	if (points.size() >= 3 && nearly(points.at(2).y(), perpendicular))
		result += points.mid(2);
	else {
		result.append(QPointF(oldAlong, perpendicular));
		result += points.mid(2);
	}
	return simplify(result);
}

Path reanchorEnd(const Path &points, const QRectF &rect, Face face,
	qreal oldAlong, qreal newAlong) {
	if (nearly(oldAlong, newAlong) || points.size() < 2)
		return points;
	const int last = points.size() - 1;
	const QPointF lead = points.at(last - 1);
	if (face == West || face == East) {
		const qreal border = face == East ? rect.right() : rect.left();
		const qreal perpendicular = lead.x();
		Path result = points.mid(0, last);
		if (points.size() >= 3 && nearly(points.at(last - 2).x(), perpendicular)) {
			result = points.mid(0, last - 1);
			result.append(QPointF(perpendicular, newAlong));
			result.append(QPointF(border, newAlong));
		} else {
			result.append(QPointF(perpendicular, newAlong));
			result.append(QPointF(border, newAlong));
		}
		return simplify(result);
	}
	const qreal border = face == South ? rect.bottom() : rect.top();
	const qreal perpendicular = lead.y();
	Path result = points.mid(0, last);
	if (points.size() >= 3 && nearly(points.at(last - 2).y(), perpendicular)) {
		result = points.mid(0, last - 1);
		result.append(QPointF(newAlong, perpendicular));
		result.append(QPointF(newAlong, border));
	} else {
		result.append(QPointF(newAlong, perpendicular));
		result.append(QPointF(newAlong, border));
	}
	return simplify(result);
}

Path reanchorTwoPoint(const Path &points, qreal newStart, qreal newEnd) {
	const QPointF first = points.at(0);
	const QPointF last = points.at(1);
	if (nearly(first.y(), last.y())) {
		if (nearly(newStart, newEnd))
			return Path{ QPointF(first.x(), newStart), QPointF(last.x(), newStart) };
		const qreal middle = (first.x() + last.x()) / 2.0;
		return Path{ QPointF(first.x(), newStart), QPointF(middle, newStart),
			QPointF(middle, newEnd), QPointF(last.x(), newEnd) };
	}
	if (nearly(first.x(), last.x())) {
		if (nearly(newStart, newEnd))
			return Path{ QPointF(newStart, first.y()), QPointF(newStart, last.y()) };
		const qreal middle = (first.y() + last.y()) / 2.0;
		return Path{ QPointF(newStart, first.y()), QPointF(newStart, middle),
			QPointF(newEnd, middle), QPointF(newEnd, last.y()) };
	}
	return points;
}

bool orthogonal(const Path &points) {
	for (int i = 0; i + 1 < points.size(); ++i) {
		if (!nearly(points.at(i).x(), points.at(i + 1).x())
			&& !nearly(points.at(i).y(), points.at(i + 1).y()))
			return false;
	}
	return true;
}

struct Endpoint {
	int edge = -1;
	bool start = false;
	qreal along = 0;
};

} // namespace

ElkPortSpacingReport spaceElkPorts(QVector<ElkStyleBlock> &blocks,
	QVector<ElkStyleEdge> &edges, qreal gap) {
	ElkPortSpacingReport report;
	QMap<int, QRectF> rects;
	for (const ElkStyleBlock &block : blocks)
		rects.insert(block.index, block.rect);

	QMap<QPair<int, int>, QVector<Endpoint>> groups;
	for (int index = 0; index < edges.size(); ++index) {
		const ElkStyleEdge &edge = edges.at(index);
		if (edge.boundary || edge.fromBlock < 0 || edge.toBlock < 0
			|| edge.raw.size() < 2)
			continue;
		if (!rects.contains(edge.fromBlock) || !rects.contains(edge.toBlock))
			continue;
		const QRectF &from = rects.value(edge.fromBlock);
		const QRectF &to = rects.value(edge.toBlock);
		const Face startFace = faceOf(from, edge.raw.first());
		const Face endFace = faceOf(to, edge.raw.last());
		groups[{ edge.fromBlock, static_cast<int>(startFace) }].append(
			{ index, true, alongOf(startFace, edge.raw.first()) });
		groups[{ edge.toBlock, static_cast<int>(endFace) }].append(
			{ index, false, alongOf(endFace, edge.raw.last()) });
	}

	QHash<int, qreal> startAlong;
	QHash<int, qreal> endAlong;
	for (auto it = groups.begin(); it != groups.end(); ++it) {
		const int blockIndex = it.key().first;
		const Face face = static_cast<Face>(it.key().second);
		QVector<Endpoint> records = it.value();
		std::sort(records.begin(), records.end(),
			[](const Endpoint &a, const Endpoint &b) {
				if (!nearly(a.along, b.along))
					return a.along < b.along;
				if (a.edge != b.edge)
					return a.edge < b.edge;
				return a.start < b.start;
			});
		const QRectF rect = rects.value(blockIndex);
		const qreal low = (face == West || face == East)
			? rect.top() + kFaceMargin : rect.left() + kFaceMargin;
		const qreal high = (face == West || face == East)
			? rect.bottom() - kFaceMargin : rect.right() - kFaceMargin;
		const int count = records.size();
		QVector<qreal> positions(count, 0);
		qreal actual = gap;
		bool reached = true;
		if (count <= 1) {
			if (count == 1)
				positions[0] = qBound(low, records.first().along, high);
		} else {
			const qreal span = high - low;
			if (span < (count - 1) * gap) {
				actual = span / (count - 1);
				reached = false;
				for (int i = 0; i < count; ++i)
					positions[i] = low + i * actual;
				report.cappedFaces += 1;
				report.notes.append(QStringLiteral("块 %1 %2 面 %3 个端点，最大 %4px")
					.arg(blockIndex).arg(faceName(face)).arg(count)
					.arg(actual, 0, 'f', 1));
			} else {
				for (int i = 0; i < count; ++i)
					positions[i] = qBound(low, records.at(i).along, high);
				for (int i = 1; i < count; ++i)
					positions[i] = std::max(positions[i], positions[i - 1] + gap);
				if (positions.last() > high) {
					positions.last() = high;
					for (int i = count - 2; i >= 0; --i)
						positions[i] = std::min(positions[i], positions[i + 1] - gap);
				}
				if (positions.first() < low) {
					positions.first() = low;
					for (int i = 1; i < count; ++i)
						positions[i] = std::max(positions[i], positions[i - 1] + gap);
				}
				for (int i = 0; i < count; ++i) {
					const qreal original = qBound(low, records.at(i).along, high);
					if (nearly(positions[i], original))
						continue;
					QVector<qreal> trial = positions;
					trial[i] = original;
					bool valid = true;
					for (int j = 0; j + 1 < count; ++j) {
						if (trial.at(j + 1) - trial.at(j) < gap - 1e-6) {
							valid = false;
							break;
						}
					}
					if (valid)
						positions = trial;
				}
			}
		}
		for (int i = 0; i < count; ++i) {
			const Endpoint &record = records.at(i);
			if (record.start)
				startAlong.insert(record.edge, positions.at(i));
			else
				endAlong.insert(record.edge, positions.at(i));
		}
		Q_UNUSED(actual);
		Q_UNUSED(reached);
	}

	for (int index = 0; index < edges.size(); ++index) {
		ElkStyleEdge &edge = edges[index];
		if (edge.boundary || edge.fromBlock < 0 || edge.toBlock < 0
			|| edge.raw.size() < 2)
			continue;
		if (!rects.contains(edge.fromBlock) || !rects.contains(edge.toBlock))
			continue;
		const QRectF fromRect = rects.value(edge.fromBlock);
		const QRectF toRect = rects.value(edge.toBlock);
		const Face startFace = faceOf(fromRect, edge.raw.first());
		const Face endFace = faceOf(toRect, edge.raw.last());
		const qreal oldStart = alongOf(startFace, edge.raw.first());
		const qreal oldEnd = alongOf(endFace, edge.raw.last());
		const qreal newStart = startAlong.value(index, oldStart);
		const qreal newEnd = endAlong.value(index, oldEnd);
		Path path;
		if (edge.raw.size() == 2)
			path = reanchorTwoPoint(edge.raw, newStart, newEnd);
		else {
			path = reanchorStart(edge.raw, fromRect, startFace, oldStart, newStart);
			path = reanchorEnd(path, toRect, endFace, oldEnd, newEnd);
		}
		path = simplify(path);
		if (!orthogonal(path))
			path = edge.raw;
		if (path != edge.raw) {
			edge.raw = path;
			report.movedEdges += 1;
		}
	}
	return report;
}

} // namespace svedit::diagram
