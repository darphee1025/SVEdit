// 目标风格几何断言测试：方块贴外缘、条距块面 ≥20、线不穿条/块、箭头端点语义、
// 标题避让与确定性。规则与 docs/模块图目标风格规格.md §1–§4 一一对应，
// 合成数据不依赖真实工程。
#include "diagram/ElkTargetStyle.h"

#include <QtTest>

using namespace svedit::diagram;

namespace {

QVector<ElkStyleBlock> sampleBlocks() {
	QVector<ElkStyleBlock> blocks;
	ElkStyleBlock a;
	a.index = 0;
	a.rect = QRectF(0, 0, 150, 96);
	a.title = QStringLiteral("Alpha");
	blocks.append(a);
	ElkStyleBlock b;
	b.index = 1;
	b.rect = QRectF(260, 0, 150, 96);
	b.title = QStringLiteral("Beta");
	blocks.append(b);
	ElkStyleBlock c;
	c.index = 2;
	c.rect = QRectF(0, 210, 150, 96);
	c.title = QStringLiteral("Gamma");
	blocks.append(c);
	return blocks;
}

QVector<ElkStyleEdge> sampleEdges() {
	QVector<ElkStyleEdge> edges;
	ElkStyleEdge e0;   // A → B，ELK 正交路径（端点落在块边框上）
	e0.index = 0;
	e0.fromBlock = 0;
	e0.toBlock = 1;
	e0.raw = {QPointF(150, 48), QPointF(250, 48)};
	edges.append(e0);
	ElkStyleEdge e1;   // B → C（目标在左下，ELK 会绕行）
	e1.index = 1;
	e1.fromBlock = 1;
	e1.toBlock = 2;
	e1.raw = {QPointF(410, 80), QPointF(485, 80), QPointF(485, 258),
		QPointF(150, 258)};
	edges.append(e1);
	ElkStyleEdge e2;   // 顶层输入 → A
	e2.index = 2;
	e2.fromBlock = -1;
	e2.toBlock = 0;
	e2.boundary = true;
	edges.append(e2);
	ElkStyleEdge e3;   // A → 顶层输出
	e3.index = 3;
	e3.fromBlock = 0;
	e3.toBlock = -1;
	e3.boundary = true;
	e3.output = true;
	edges.append(e3);
	return edges;
}

qreal rectsGap(const QRectF &a, const QRectF &b) {
	const qreal dx = std::max({b.left() - a.right(), a.left() - b.right(), 0.0});
	const qreal dy = std::max({b.top() - a.bottom(), a.top() - b.bottom(), 0.0});
	return std::max(dx, dy);
}

bool segsIntersectBars(const QVector<QPointF> &pts, const QVector<QRectF> &bars) {
	for (int i = 0; i + 1 < pts.size(); ++i) {
		const QRectF seg(QPointF(std::min(pts.at(i).x(), pts.at(i + 1).x()) - 0.8,
			std::min(pts.at(i).y(), pts.at(i + 1).y()) - 0.8),
			QPointF(std::max(pts.at(i).x(), pts.at(i + 1).x()) + 0.8,
				std::max(pts.at(i).y(), pts.at(i + 1).y()) + 0.8));
		for (const QRectF &bar : bars) {
			if (bar.adjusted(1.5, 1.5, -1.5, -1.5).intersects(seg))
				return true;
		}
	}
	return false;
}

} // namespace

class TestElkTargetStyle : public QObject {
	Q_OBJECT

private slots:
	void assertionsCleanOnSampleGraph() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		QVERIFY2(result.violations.isEmpty(),
			qPrintable(result.violations.join(QLatin1String("; "))));
		QVERIFY(!result.bounds.isNull());
	}

	void squaresSitOutsideBlocksWithInnerEdgeOnBorder() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		QVERIFY(!result.squares.isEmpty());
		const QVector<ElkStyleBlock> blocks = sampleBlocks();
		for (const ElkStyleSquare &sq : result.squares) {
			// A2：中心距最近块缘 = 3px（内缘贴边框）。
			qreal best = std::numeric_limits<qreal>::max();
			for (const ElkStyleBlock &block : blocks) {
				const QRectF &r = block.rect;
				if (r.left() - 0.5 <= sq.center.x() && sq.center.x() <= r.right() + 0.5)
					best = std::min(best, std::min(
						std::abs(sq.center.y() - r.top()),
						std::abs(sq.center.y() - r.bottom())));
				if (r.top() - 0.5 <= sq.center.y() && sq.center.y() <= r.bottom() + 0.5)
					best = std::min(best, std::min(
						std::abs(sq.center.x() - r.left()),
						std::abs(sq.center.x() - r.right())));
			}
			QVERIFY2(std::abs(best - 3.0) <= 0.6,
				qPrintable(QStringLiteral("square (%1,%2) dist %3")
					.arg(sq.center.x()).arg(sq.center.y()).arg(best)));
			// A1：方块整体在块外（内缘贴边框属设计行为，块体内缩比较）。
			const QRectF sqRect(sq.center - QPointF(3, 3), QSizeF(6, 6));
			for (const ElkStyleBlock &block : blocks)
				QVERIFY2(!sqRect.intersects(block.rect.adjusted(
					0.5, 0.5, -0.5, -0.5)), "方块不得压块体");
		}
	}

	void mmLineEndpointsReplacedBySquareOuterFaces() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		const ElkStyleLine *e0 = nullptr;
		for (const ElkStyleLine &line : result.lines) {
			if (line.edgeIndex == 0)
				e0 = &line;
		}
		QVERIFY(e0 != nullptr);
		// A 东面外缘 x=150+6=156，B 西面外缘 x=260-6=254，y 保持 ELK 给的 48。
		QCOMPARE(e0->pts.first(), QPointF(156, 48));
		QCOMPARE(e0->pts.last(), QPointF(254, 48));
		// mm 线按源模块暖色着色（首个源块取调色板第 0 色）。
		QCOMPARE(e0->color, QColor(0xd2, 0x69, 0x1e));
	}

	void barsKeepMinDistanceAndAvoidAllObstacles() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		QVERIFY(!result.bars.isEmpty());
		const QVector<ElkStyleBlock> blocks = sampleBlocks();
		QVector<QRectF> barRects;
		for (const ElkStyleBar &bar : result.bars) {
			// 最小条距：条到所属块面 ≥ 20px（GAP_MIN）。
			QVERIFY2(rectsGap(bar.rect, blocks.at(bar.block).rect) >= 19.9,
				qPrintable(QStringLiteral("bar-block gap %1")
					.arg(rectsGap(bar.rect, blocks.at(bar.block).rect))));
			// A8：条不压其他块体。
			for (int i = 0; i < blocks.size(); ++i) {
				if (i == bar.block)
					continue;
				QVERIFY2(!bar.rect.intersects(blocks.at(i).rect.adjusted(
					-0.5, -0.5, 0.5, 0.5)), "条压其他块体");
			}
			barRects.append(bar.rect);
		}
		// A8：条不压条、条不压方块。
		for (int i = 0; i < barRects.size(); ++i) {
			for (int j = i + 1; j < barRects.size(); ++j)
				QVERIFY(!barRects.at(i).adjusted(-0.5, -0.5, 0.5, 0.5)
					.intersects(barRects.at(j)));
		}
		for (const QRectF &bar : barRects) {
			for (const ElkStyleSquare &sq : result.squares)
				QVERIFY(!bar.adjusted(-0.5, -0.5, 0.5, 0.5).intersects(
					QRectF(sq.center - QPointF(3, 3), QSizeF(6, 6))));
		}
	}

	void linesAttachAndDoNotCrossBarsOrBlocks() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		QVector<QRectF> barRects;
		for (const ElkStyleBar &bar : result.bars)
			barRects.append(bar.rect);
		const QVector<ElkStyleBlock> blocks = sampleBlocks();
		for (const ElkStyleLine &line : result.lines) {
			QVERIFY(line.pts.size() >= 2);
			// A5：IO 线逐段正交。
			if (line.boundary) {
				for (int i = 0; i + 1 < line.pts.size(); ++i) {
					QVERIFY2(std::abs(line.pts.at(i).x() - line.pts.at(i + 1).x()) < 0.01
						|| std::abs(line.pts.at(i).y() - line.pts.at(i + 1).y()) < 0.01,
						"IO 线段必须正交");
				}
			}
			// A7：线不穿条/块体。
			QVERIFY2(!segsIntersectBars(line.pts, barRects), "线穿条");
			for (int i = 0; i + 1 < line.pts.size(); ++i) {
				const QRectF seg(QPointF(std::min(line.pts.at(i).x(),
					line.pts.at(i + 1).x()) - 0.8,
					std::min(line.pts.at(i).y(), line.pts.at(i + 1).y()) - 0.8),
					QPointF(std::max(line.pts.at(i).x(), line.pts.at(i + 1).x()) + 0.8,
						std::max(line.pts.at(i).y(), line.pts.at(i + 1).y()) + 0.8));
				for (const ElkStyleBlock &block : blocks)
					QVERIFY2(!block.rect.adjusted(1, 1, -1, -1).intersects(seg),
						"线穿块体");
			}
		}
	}

	void ioLinesUseDirectionalColors() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		int inputs = 0;
		int outputs = 0;
		for (const ElkStyleLine &line : result.lines) {
			if (!line.boundary)
				continue;
			if (line.input) {
				++inputs;
				QCOMPARE(line.color, elkStyleInputColor());
			} else {
				++outputs;
				QCOMPARE(line.color, elkStyleOutputColor());
			}
			// 箭头端点语义：输入线终点=方块侧（模块），输出线终点=条侧。
			const QPointF last = line.pts.last();
			bool atSquare = false;
			bool atBar = false;
			for (const ElkStyleSquare &sq : result.squares) {
				if ((sq.center - last).manhattanLength() <= 3.2)
					atSquare = true;
			}
			for (const ElkStyleBar &bar : result.bars) {
				if (bar.rect.adjusted(-1.2, -1.2, 1.2, 1.2).contains(last))
					atBar = true;
			}
			QVERIFY2(line.input ? atSquare : atBar, "箭头必须指向消费端");
		}
		QCOMPARE(inputs, 1);
		QCOMPARE(outputs, 1);
	}

	void titlesAreAvoidedOnSparseGraph() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		QCOMPARE(result.titleCrossings, 0);
	}

	void layoutIsDeterministic() {
		const ElkTargetStyleResult first =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		const ElkTargetStyleResult second =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges());
		QString firstText;
		QString secondText;
		for (const ElkStyleLine &line : first.lines) {
			for (const QPointF &p : line.pts)
				firstText += QStringLiteral("%1,%2;").arg(p.x()).arg(p.y());
			firstText += line.color.name() + QLatin1Char(';');
		}
		for (const ElkStyleLine &line : second.lines) {
			for (const QPointF &p : line.pts)
				secondText += QStringLiteral("%1,%2;").arg(p.x()).arg(p.y());
			secondText += line.color.name() + QLatin1Char(';');
		}
		QCOMPARE(firstText, secondText);
		QCOMPARE(first.bars.size(), second.bars.size());
		for (int i = 0; i < first.bars.size(); ++i)
			QCOMPARE(first.bars.at(i).rect, second.bars.at(i).rect);
	}

	void titleInsideSkipsTitleBands() {
		const ElkTargetStyleResult result =
			elkTargetStyleLayout(sampleBlocks(), sampleEdges(), false, true);
		QVERIFY2(result.violations.isEmpty(),
			qPrintable(result.violations.join(QLatin1String("; "))));
		QCOMPARE(result.titleCrossings, 0);
	}
};

QTEST_GUILESS_MAIN(TestElkTargetStyle)
#include "tst_elk_target_style.moc"
