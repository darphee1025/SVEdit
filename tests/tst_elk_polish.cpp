#include "diagram/ElkPortSpacing.h"
#include "diagram/ElkSimplePolish.h"
#include "diagram/ElkTargetStyle.h"
#include "diagram/ElkTopEntries.h"

#include <QTest>

#include <algorithm>
#include <cmath>

using namespace svedit::diagram;

namespace {

QVector<ElkStyleBlock> twoBlocks() {
	ElkStyleBlock first;
	first.index = 0;
	first.rect = QRectF(0, 0, 150, 96);
	first.title = QStringLiteral("A");
	ElkStyleBlock second;
	second.index = 1;
	second.rect = QRectF(400, 0, 150, 96);
	second.title = QStringLiteral("B");
	return { first, second };
}

ElkStyleEdge makeEdge(int index, int from, int to, const QVector<QPointF> &path) {
	ElkStyleEdge edge;
	edge.index = index;
	edge.fromBlock = from;
	edge.toBlock = to;
	edge.raw = path;
	return edge;
}

qreal visibleStart(const QVector<QPointF> &path) {
	if (path.size() < 2)
		return 0;
	return std::hypot(path.at(1).x() - path.first().x(),
		path.at(1).y() - path.first().y()) - 6.0;
}

qreal visibleEnd(const QVector<QPointF> &path) {
	if (path.size() < 2)
		return 0;
	return std::hypot(path.at(path.size() - 2).x() - path.last().x(),
		path.at(path.size() - 2).y() - path.last().y()) - 6.0;
}

} // namespace

class TestElkPolish : public QObject {
	Q_OBJECT

private slots:
	void portSpacingUsesFourteenPixels() {
		QVector<ElkStyleBlock> blocks = twoBlocks();
		QVector<ElkStyleEdge> edges;
		for (int i = 0; i < 3; ++i) {
			const qreal y = 48.0 + i * 4.0;
			edges.append(makeEdge(i, 0, 1,
				{ QPointF(150, y), QPointF(400, y) }));
		}
		const ElkPortSpacingReport report = spaceElkPorts(blocks, edges, 14.0);
		QCOMPARE(report.cappedFaces, 0);
		QVector<qreal> source;
		QVector<qreal> target;
		for (const ElkStyleEdge &edge : edges) {
			source.append(edge.raw.first().y());
			target.append(edge.raw.last().y());
		}
		std::sort(source.begin(), source.end());
		std::sort(target.begin(), target.end());
		for (int i = 1; i < source.size(); ++i) {
			QVERIFY(source.at(i) - source.at(i - 1) >= 14.0 - 0.01);
			QVERIFY(target.at(i) - target.at(i - 1) >= 14.0 - 0.01);
		}
	}

	void simplePolishEnforcesLeadsAndLineGap() {
		QVector<ElkStyleBlock> blocks = twoBlocks();
		ElkStyleBlock third;
		third.index = 2;
		third.rect = QRectF(0, 120, 150, 96);
		third.title = QStringLiteral("C");
		ElkStyleBlock fourth;
		fourth.index = 3;
		fourth.rect = QRectF(400, 120, 150, 96);
		fourth.title = QStringLiteral("D");
		blocks.append(third);
		blocks.append(fourth);
		QVector<ElkStyleEdge> edges;
		edges.append(makeEdge(0, 0, 1, {
			QPointF(150, 48), QPointF(160, 48), QPointF(160, 20),
			QPointF(390, 20), QPointF(390, 48), QPointF(400, 48)
		}));
		edges.append(makeEdge(1, 2, 3, {
			QPointF(150, 168), QPointF(160, 168), QPointF(160, 22),
			QPointF(390, 22), QPointF(390, 168), QPointF(400, 168)
		}));
		const ElkSimplePolishReport report = polishElkSimple(blocks, edges, false);
		QCOMPARE(report.shortStart, 0);
		QCOMPARE(report.shortEnd, 0);
		QCOMPARE(report.lineConflicts, 0);
		for (const ElkStyleEdge &edge : edges) {
			QVERIFY(visibleStart(edge.raw) >= 6.0 - 0.05);
			QVERIFY(visibleEnd(edge.raw) >= 13.0 - 0.05);
		}
	}

	void topEntryMovesSideHookToTopEdge() {
		QVector<ElkStyleBlock> blocks = twoBlocks();
		ElkStyleBlock &target = blocks[1];
		target.rect = QRectF(400, 100, 150, 96);
		QVector<ElkStyleEdge> edges;
		edges.append(makeEdge(0, 0, 1, {
			QPointF(300, 0), QPointF(390, 0), QPointF(390, 105),
			QPointF(400, 105)
		}));
		const ElkTopEntriesReport report = reattachTopEntries(
			blocks, edges, true, false);
		QCOMPARE(report.moved, 1);
		const QVector<QPointF> &path = edges.first().raw;
		QVERIFY(path.size() >= 3);
		QCOMPARE(path.last().y(), 100.0);
		QVERIFY(path.last().x() >= 406.0 && path.last().x() <= 544.0);
		QCOMPARE(path.at(path.size() - 2).x(), path.last().x());
		QVERIFY(path.at(path.size() - 2).y() < path.last().y());
	}
};

QTEST_MAIN(TestElkPolish)
#include "tst_elk_polish.moc"
