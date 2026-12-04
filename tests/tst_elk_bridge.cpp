// ELK 布局引擎桥接测试：内嵌 QuickJS + 随包 elk.bundled.js 离线运行。
// 覆盖：基本布局、确定性、IO 汇聚点、端口附着、脚本缺失降级。
#include "diagram/ElkLayoutBridge.h"
#include "resources/ResourcePaths.h"

#include <QtTest>

using svedit::diagram::ElkEngineEdge;
using svedit::diagram::ElkEngineGraph;
using svedit::diagram::ElkEngineNode;
using svedit::diagram::ElkEngineResult;
using svedit::diagram::ElkLayoutEngine;

namespace {

ElkEngineGraph sampleGraph() {
	ElkEngineGraph graph;
	// ioIn --e0--> a --e1--> b --e2--> ioOut，a 另有一条回边到自身输入的束 e3
	ElkEngineNode ioIn;
	ioIn.id = QStringLiteral("ioIn");
	ioIn.size = QSizeF(12, 12);
	ioIn.io = true;
	ioIn.ports.append({QStringLiteral("ioInP"), QStringLiteral("EAST")});
	ElkEngineNode ioOut = ioIn;
	ioOut.id = QStringLiteral("ioOut");
	ioOut.ports.clear();
	ioOut.ports.append({QStringLiteral("ioOutP"), QStringLiteral("WEST")});
	ElkEngineNode a;
	a.id = QStringLiteral("0");
	a.size = QSizeF(150, 96);
	a.ports.append({QStringLiteral("p0t"), QStringLiteral("WEST")});
	a.ports.append({QStringLiteral("p1s"), QStringLiteral("EAST")});
	ElkEngineNode b = a;
	b.id = QStringLiteral("1");
	b.ports.clear();
	b.ports.append({QStringLiteral("p1t"), QStringLiteral("WEST")});
	b.ports.append({QStringLiteral("p2s"), QStringLiteral("EAST")});
	graph.nodes << ioIn << ioOut << a << b;
	graph.edges.append({QStringLiteral("m0"), QStringLiteral("ioInP"),
		QStringLiteral("p0t")});
	graph.edges.append({QStringLiteral("m1"), QStringLiteral("p1s"),
		QStringLiteral("p1t")});
	graph.edges.append({QStringLiteral("m2"), QStringLiteral("p2s"),
		QStringLiteral("ioOutP")});
	// 小图不折行，保证严格左→右的分层断言
	graph.wrapping = false;
	return graph;
}

} // namespace

class TestElkBridge : public QObject {
	Q_OBJECT

private slots:
	void scriptPathResolvesFromResources() {
		// 开发构建回落到源码树 resources/；发布包按相对路径。此测试保证资源可寻址。
		const QString path = svedit::ResourcePaths::elkBundleFile();
		QVERIFY2(!path.isEmpty(), "ELK 脚本应随包可寻址");
		QFile file(path);
		QVERIFY(file.open(QIODevice::ReadOnly));
		const QByteArray head = file.read(64);
		QVERIFY(head.size() > 16);
	}

	void layoutProducesPositionsAndPaths() {
		ElkLayoutEngine engine;
		engine.setScriptPath(svedit::ResourcePaths::elkBundleFile());
		const ElkEngineResult result = engine.run(sampleGraph());
		QVERIFY2(result.ok, qPrintable(result.error));
		QCOMPARE(result.nodePositions.size(), 4);
		QCOMPARE(result.edgePaths.size(), 3);
		for (const ElkEngineEdge &edge : sampleGraph().edges) {
			QVERIFY2(result.edgePaths.contains(edge.id),
				qPrintable(QStringLiteral("缺少边路径 %1").arg(edge.id)));
			QVERIFY(result.edgePaths.value(edge.id).size() >= 2);
		}
		// a 在 b 左边（分层右向）：e1 从 a 出发到 b
		const QPointF aPos = result.nodePositions.value(QStringLiteral("0"));
		const QPointF bPos = result.nodePositions.value(QStringLiteral("1"));
		QVERIFY2(aPos.x() < bPos.x(), "Sugiyama 右向分层应把源放在目标左侧");
		// ioIn 在最左
		QVERIFY(result.nodePositions.value(QStringLiteral("ioIn")).x()
			<= aPos.x());
	}

	void layoutIsDeterministic() {
		ElkLayoutEngine engine;
		engine.setScriptPath(svedit::ResourcePaths::elkBundleFile());
		const ElkEngineResult first = engine.run(sampleGraph());
		const ElkEngineResult second = engine.run(sampleGraph());
		QVERIFY(first.ok && second.ok);
		QString firstText, secondText;
		for (auto it = first.nodePositions.constBegin();
			it != first.nodePositions.constEnd(); ++it) {
			firstText += QStringLiteral("%1:%2,%3;")
				.arg(it.key(), QString::number(it.value().x()),
					QString::number(it.value().y()));
		}
		for (auto it = second.nodePositions.constBegin();
			it != second.nodePositions.constEnd(); ++it) {
			secondText += QStringLiteral("%1:%2,%3;")
				.arg(it.key(), QString::number(it.value().x()),
					QString::number(it.value().y()));
		}
		QCOMPARE(firstText, secondText);
		QCOMPARE(first.edgePaths, second.edgePaths);
	}

	void missingScriptFailsGracefully() {
		ElkLayoutEngine engine;
		engine.setScriptPath(QStringLiteral("/nonexistent/elk.bundled.js"));
		const ElkEngineResult result = engine.run(sampleGraph());
		QCOMPARE(result.ok, false);
		QVERIFY2(!result.error.isEmpty(), "失败必须给出原因（供降级提示）");
		QVERIFY(result.nodePositions.isEmpty());
	}

	void engineIsReusedAcrossRuns() {
		// 第二次运行复用已解析的 ELK（进程内缓存），耗时应显著低于首次；
		// 这里只断言两次都成功，耗时差异不作为硬性断言（CI 抖动）。
		ElkLayoutEngine engine;
		engine.setScriptPath(svedit::ResourcePaths::elkBundleFile());
		QVERIFY(engine.run(sampleGraph()).ok);
		QVERIFY(engine.run(sampleGraph()).ok);
	}
};

QTEST_GUILESS_MAIN(TestElkBridge)
#include "tst_elk_bridge.moc"
