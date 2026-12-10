// 接线预览示意图：定稿画法（一根竖线即边界、名字与线不同行、箭头贴边界、E 无括号、
// 绿前蓝后、长名分档）的几何断言。纯布局，不依赖窗口。
#include "diagram/WireSchematic.h"

#include <QFont>
#include <QFontMetrics>
#include <QtTest>

using namespace svedit::diagram;

namespace {

SchematicModel sampleModel() {
	SchematicModel model;
	model.startName = QStringLiteral("A");
	model.endName = QStringLiteral("H");
	const QStringList names{QStringLiteral("CTL"), QStringLiteral("SRCX"),
		QStringLiteral("CMD"), QStringLiteral("E"), QStringLiteral("FETCH"),
		QStringLiteral("STRIPE")};
	for (int i = 0; i < names.size(); ++i) {
		SchematicStep step;
		step.name = names.at(i);
		// 颜色以「进入该模块的那一段」为准：A→…→E 绿，E→…→H 蓝。
		// E 本身标绿（进入 E 的那段仍是绿），离开 E 的那段由下一模块的 green=false 决定。
		step.green = i < 4;
		step.bracket = names.at(i) != QStringLiteral("E"); // E 无括号
		step.staggerTop = (i % 2) == 0;
		model.steps.append(step);
	}
	return model;
}

QFont testFont() {
	QFont font(QStringLiteral("Noto Sans CJK SC"));
	font.setPointSize(10);
	return font;
}

} // namespace

class TestWireSchematic : public QObject {
	Q_OBJECT
private slots:
	// 起止有实框，中间节点都没有
	void startAndEndPaintedAsBoxes() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		QCOMPARE(layout.nodes.size(), 8); // A + 6 + H
		QVERIFY(layout.nodes.first().hasBox);
		QVERIFY(layout.nodes.last().hasBox);
		QVERIFY(!layout.nodes.first().isEnd);
		QVERIFY(layout.nodes.last().isEnd);
		for (int i = 1; i < layout.nodes.size() - 1; ++i)
			QVERIFY(!layout.nodes.at(i).hasBox);
	}

	// E 不画括号，其余中间模块都画
	void internalConnectionHasNoBracket() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		const int eIndex = 1 + 3; // steps 下标 3 是 E
		QVERIFY(!layout.nodes.at(eIndex).hasBracket);
		for (int i = 1; i < layout.nodes.size() - 1; ++i) {
			if (i == eIndex)
				continue;
			QVERIFY2(layout.nodes.at(i).hasBracket, "除 E 外都应有括号");
		}
	}

	// 名字与线不同行：每个名字要么整块在线之上，要么整块在线之下，都留净空
	void namesNeverShareTheLineRow() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		const qreal lineY = layout.arrowY;
		QVERIFY(lineY > 0);
		int above = 0;
		int below = 0;
		for (int i = 1; i < layout.nodes.size() - 1; ++i) {
			const SchematicLayout::Node &node = layout.nodes.at(i);
			const bool isAbove = node.line.bottom() <= lineY - 5;
			const bool isBelow = node.line.top() >= lineY + 5;
			QVERIFY2(isAbove || isBelow,
				qPrintable(QStringLiteral("节点 %1 的名字压线").arg(i)));
			++(isAbove ? above : below);
		}
		QVERIFY2(above > 0 && below > 0, "上下两带都应被用到（交错）");
	}

	// 括号以线为中心上下对称（这是「括号偏上」那个缺陷的护栏）
	void bracketIsCentredOnLineRow() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		for (int i = 1; i < layout.nodes.size() - 1; ++i) {
			const SchematicLayout::Node &node = layout.nodes.at(i);
			if (!node.hasBracket)
				continue;
			QVERIFY2(qAbs(node.bracket.center().y() - layout.arrowY) < 1.0,
				qPrintable(QStringLiteral("节点 %1 的括号没以线为中心（偏 %2px）")
					.arg(i).arg(node.bracket.center().y() - layout.arrowY)));
		}
		// 起止实框也必须以线为中线
		QVERIFY(qAbs(layout.nodes.first().box.center().y() - layout.arrowY) < 1.0);
		QVERIFY(qAbs(layout.nodes.last().box.center().y() - layout.arrowY) < 1.0);
	}

	// 箭头数 = 模块数 − 1，且每根箭头尖端贴在下一模块边界上
	void oneArrowBetweenEachPair() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		QCOMPARE(layout.arrows.size(), layout.nodes.size() - 1);
		for (int i = 0; i < layout.arrows.size(); ++i) {
			const SchematicLayout::Arrow &arrow = layout.arrows.at(i);
			const SchematicLayout::Node &next = layout.nodes.at(i + 1);
			QVERIFY2(qAbs(arrow.tip.x() - next.boundaryX) < 0.01,
				qPrintable(QStringLiteral("第 %1 个箭头尖端没贴住下一模块边界").arg(i)));
			QVERIFY2(qAbs(arrow.from.x() - layout.nodes.at(i).boundaryX) < 0.01,
				qPrintable(QStringLiteral("第 %1 段线的起点不在上一模块边界").arg(i)));
		}
	}

	// 内部连线模块（E，无括号）两侧只留一个箭头：落到它上面的那根不带尖
	void internalConnectionKeepsSingleArrow() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		const int eIndex = 1 + 3; // steps 下标 3 是 E
		// 箭头 i 连接 nodes[i] → nodes[i+1]；落到 E 上的那根是 i = eIndex - 1
		QVERIFY(!layout.arrows.at(eIndex - 1).head);
		// E 之后的那根必须有尖，保证「E 这一带只有一个箭头」
		QVERIFY(layout.arrows.at(eIndex).head);
		// 除 E 外，落到带括号模块上的箭头都要有尖
		for (int i = 0; i + 1 < layout.nodes.size(); ++i) {
			const int target = i + 1;
			if (target == eIndex || target == layout.nodes.size() - 1)
				continue;
			QVERIFY2(layout.arrows.at(i).head,
				qPrintable(QStringLiteral("箭头 %1 应有尖").arg(i)));
		}
	}

	// 颜色在 E 处翻转：E 之前的箭头绿、之后蓝
	void colorFlipsAtInternalNode() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		// 箭头 i 连接 nodes[i] → nodes[i+1]，颜色取 steps[i] 的 green。
		// E 是下标 3 的步骤，所以 arrows[3]（CMD→E）仍是绿，arrows[4]（E→FETCH）转蓝。
		QVERIFY(layout.arrows.at(0).green);
		QVERIFY(layout.arrows.at(2).green);
		QVERIFY2(layout.arrows.at(3).green, "进入 E 的那段应仍是绿");
		QVERIFY2(!layout.arrows.at(4).green, "离开 E 的那段应转蓝");
		QVERIFY(!layout.arrows.last().green);
	}

	// 长名字把括号撑宽，但不截断
	void longNameWidensBracket() {
		SchematicModel model;
		model.steps.append([] {
			SchematicStep step;
			step.name = QStringLiteral("CMD_INFO_UPS");
			return step;
		}());
		model.steps.append([] {
			SchematicStep step;
			step.name = QStringLiteral("C");
			step.staggerTop = false;
			return step;
		}());
		const SchematicLayout layout = buildSchematicLayout(model, testFont(), 2000);
		const qreal longWidth = layout.nodes.at(1).bracket.width();
		const qreal shortWidth = layout.nodes.at(2).bracket.width();
		QVERIFY2(longWidth > shortWidth + 30, "长名字应把括号撑宽");
		const QFontMetrics metrics(testFont());
		QVERIFY2(longWidth >= metrics.horizontalAdvance(QStringLiteral("CMD_INFO_UPS")) + 10,
			"括号必须能放下完整名字，不截断");
	}

	// 可用宽不足时只压缩间隙，不缩字号、不丢节点
	void narrowWidthKeepsAllNodes() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 300);
		QCOMPARE(layout.nodes.size(), 8);
		QVERIFY(layout.width > 300); // 允许横向滚动
		QVERIFY(!layout.notes.isEmpty());
	}

	// 把定稿画面渲染成 PNG（SVEDIT_SCHEMATIC_PNG 指定路径时才写），供人工核对。
	void renderToPng() {
		const QString path = qEnvironmentVariable("SVEDIT_SCHEMATIC_PNG");
		if (path.isEmpty())
			QSKIP("未指定 SVEDIT_SCHEMATIC_PNG");
		WireSchematic widget;
		widget.setModel(sampleModel());
		widget.resize(900, 120);
		QImage image(900, 120, QImage::Format_ARGB32);
		image.fill(Qt::white);
		widget.render(&image);
		QVERIFY2(image.save(path), qPrintable(path));
	}

	// 交错：上带与下带的名字 baseline 不同
	void namesAreStaggered() {
		const SchematicLayout layout = buildSchematicLayout(sampleModel(), testFont(), 900);
		const qreal top = layout.nodes.at(1).textAt.y();
		const qreal bottom = layout.nodes.at(2).textAt.y();
		QVERIFY2(qAbs(top - bottom) > 8, "相邻模块名应在不同带上");
	}
};

QTEST_MAIN(TestWireSchematic)
#include "tst_wire_schematic.moc"