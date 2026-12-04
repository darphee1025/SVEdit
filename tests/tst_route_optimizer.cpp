// 端口/车道后处理：同面排序消除交叉、门槛保持。
#include "diagram/RouteOptimizer.h"

#include <QtTest>

#include <atomic>

using namespace svedit;
using namespace svedit::diagram;

class TestRouteOptimizer : public QObject {
	Q_OBJECT
private:
	static QVector<ElkStyleBlock> twoBlocks()
	{
		QVector<ElkStyleBlock> blocks;
		const auto add = [&blocks](int index, qreal x, const QString &title) {
			ElkStyleBlock block;
			block.index = index;
			block.rect = QRectF(x, 0, 150, 96);
			block.title = title;
			block.titleWidth = 24;
			blocks.append(block);
		};
		add(0, 0, QStringLiteral("A"));
		add(1, 400, QStringLiteral("B"));
		return blocks;
	}

	static RouteOptimizer::Report reportFor(const QVector<ElkStyleBlock> &blocks,
		const QVector<OptimizeEdge> &edges)
	{
		RouteOptimizer optimizer(blocks, edges, false);
		return optimizer.report();
	}

private slots:
	void reportsProgressAndAppliesOptimization()
	{
		const QVector<ElkStyleBlock> blocks = twoBlocks();
		QVector<OptimizeEdge> edges;
		OptimizeEdge first;
		first.id = 0;
		first.from = 0;
		first.to = 1;
		first.path = { QPointF(156, 30), QPointF(180, 30), QPointF(180, 80),
			QPointF(394, 80) };
		OptimizeEdge second;
		second.id = 1;
		second.from = 0;
		second.to = 1;
		second.path = { QPointF(156, 70), QPointF(220, 70), QPointF(220, 20),
			QPointF(394, 20) };
		edges << first << second;

		std::atomic<int> progress{0};
		std::atomic_bool cancel{false};
		RouteOptimizer optimizer(blocks, edges, false);
		RouteOptimizer::RunControl control;
		control.progress = &progress;
		control.cancel = &cancel;
		const QHash<int, QVector<QPointF>> paths = optimizer.run(control);
		QCOMPARE(progress.load(), 100);
		QVERIFY(paths.value(0) != first.path || paths.value(1) != second.path);
	}

	void cancelReturnsOriginalPaths()
	{
		const QVector<ElkStyleBlock> blocks = twoBlocks();
		QVector<OptimizeEdge> edges;
		OptimizeEdge first;
		first.id = 0;
		first.from = 0;
		first.to = 1;
		first.path = { QPointF(156, 30), QPointF(180, 30), QPointF(180, 80),
			QPointF(394, 80) };
		OptimizeEdge second;
		second.id = 1;
		second.from = 0;
		second.to = 1;
		second.path = { QPointF(156, 70), QPointF(220, 70), QPointF(220, 20),
			QPointF(394, 20) };
		edges << first << second;

		std::atomic<int> progress{0};
		std::atomic_bool cancel{true};
		RouteOptimizer optimizer(blocks, edges, false);
		RouteOptimizer::RunControl control;
		control.progress = &progress;
		control.cancel = &cancel;
		const QHash<int, QVector<QPointF>> paths = optimizer.run(control);
		QCOMPARE(paths.value(0), first.path);
		QCOMPARE(paths.value(1), second.path);
	}

	void sortsPortsAndRemovesCrossing()
	{
		const QVector<ElkStyleBlock> blocks = twoBlocks();
		QVector<OptimizeEdge> edges;
		OptimizeEdge first;
		first.id = 0;
		first.from = 0;
		first.to = 1;
		first.path = { QPointF(156, 30), QPointF(180, 30), QPointF(180, 80),
			QPointF(394, 80) };
		OptimizeEdge second;
		second.id = 1;
		second.from = 0;
		second.to = 1;
		second.path = { QPointF(156, 70), QPointF(220, 70), QPointF(220, 20),
			QPointF(394, 20) };
		edges << first << second;

		const RouteOptimizer::Report before = reportFor(blocks, edges);
		QVERIFY2(before.gates, "初始样例应满足门槛");
		QCOMPARE(before.crossings, 1);

		RouteOptimizer optimizer(blocks, edges, false);
		const QHash<int, QVector<QPointF>> paths = optimizer.run();
		QVERIFY(paths.contains(0));
		QVERIFY(paths.contains(1));

		QVector<OptimizeEdge> optimized;
		for (OptimizeEdge edge : edges) {
			edge.path = paths.value(edge.id);
			optimized << edge;
		}
		const RouteOptimizer::Report after = reportFor(blocks, optimized);
		QVERIFY2(after.gates, "优化后仍须满足全部门槛");
		QVERIFY2(after.crossings < before.crossings,
			qPrintable(QStringLiteral("crossings %1 -> %2")
				.arg(before.crossings).arg(after.crossings)));
		QVERIFY(after.bends <= before.bends);
	}

	void keepsPathsWhenNoImprovement()
	{
		const QVector<ElkStyleBlock> blocks = twoBlocks();
		QVector<OptimizeEdge> edges;
		OptimizeEdge single;
		single.id = 0;
		single.from = 0;
		single.to = 1;
		single.path = { QPointF(156, 48), QPointF(394, 48) };
		edges << single;
		RouteOptimizer optimizer(blocks, edges, false);
		const QHash<int, QVector<QPointF>> paths = optimizer.run();
		QCOMPARE(paths.value(0), single.path);
	}
};

QTEST_MAIN(TestRouteOptimizer)
#include "tst_route_optimizer.moc"
