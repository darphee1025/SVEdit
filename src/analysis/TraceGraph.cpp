#include "analysis/TraceGraph.h"

#include <QFileInfo>
#include <QHash>
#include <QSet>

#include <algorithm>
#include <functional>

namespace svedit::analysis {
namespace {

QString groupKey(const TraceHit &hit, const QString &scopeFile) {
	const QString file = hit.file.isEmpty() ? scopeFile : hit.file;
	return file + QChar(0x1f) + QString::number(hit.line);
}

bool looksLikeDeclaration(const TraceHit &hit, const QString &signal) {
	if (hit.kind != QStringLiteral("引用"))
		return false;
	const QString text = hit.detail.trimmed();
	int end = 0;
	while (end < text.size() && !text.at(end).isSpace())
		++end;
	const QString first = text.left(end).toLower();
	static const QSet<QString> declarationWords{
		QStringLiteral("input"), QStringLiteral("output"), QStringLiteral("inout"),
		QStringLiteral("wire"), QStringLiteral("reg"), QStringLiteral("logic"),
		QStringLiteral("bit"), QStringLiteral("tri"), QStringLiteral("tri0"),
		QStringLiteral("tri1"), QStringLiteral("wand"), QStringLiteral("wor"),
		QStringLiteral("uwire"), QStringLiteral("supply0"), QStringLiteral("supply1"),
		QStringLiteral("integer"), QStringLiteral("real"), QStringLiteral("time"),
		QStringLiteral("parameter"), QStringLiteral("localparam"), QStringLiteral("genvar"),
		QStringLiteral("typedef")};
	if (!declarationWords.contains(first))
		return false;
	return signal.isEmpty() || text.contains(signal);
}

bool isDeclarationEcho(const TraceHit &hit, const TraceResult &result) {
	if (looksLikeDeclaration(hit, result.signal))
		return true;
	if (hit.kind != QStringLiteral("引用") || hit.line != result.line)
		return false;
	if (result.direction.isEmpty() || result.direction == QStringLiteral("未知"))
		return false;
	const QString detail = hit.detail.trimmed();
	return detail.isEmpty() || detail.startsWith(result.direction);
}

QString shortTag(const QString &kind) {
	if (kind.contains(QStringLiteral("目标")))
		return QStringLiteral("赋值目标");
	if (kind == QStringLiteral("实例输入连接"))
		return QStringLiteral("实例输入");
	if (kind == QStringLiteral("实例输出连接"))
		return QStringLiteral("实例输出");
	if (kind == QStringLiteral("父模块输入连接"))
		return QStringLiteral("父层输入");
	if (kind == QStringLiteral("父模块输出连接"))
		return QStringLiteral("父层输出");
	if (kind == QStringLiteral("实例输入端口"))
		return QStringLiteral("进入端口");
	if (kind == QStringLiteral("实例输出端口"))
		return QStringLiteral("离开端口");
	if (kind == QStringLiteral("赋值右值"))
		return QStringLiteral("右值");
	if (kind == QStringLiteral("条件/控制"))
		return QStringLiteral("控制");
	return kind;
}

struct HitGroup {
	QString file;
	int line = -1;
	int column = -1;
	bool hop = false;
	QVector<const TraceHit *> hits;
};

class GraphBuilder {
public:
	GraphBuilder(const SignalTracer &tracer, TraceGraph *graph, int maxDepth, int maxNodes)
		: m_tracer(tracer), m_graph(graph), m_maxDepth(maxDepth), m_maxNodes(maxNodes) {}

	int addRoot(const TraceResult &result) {
		TraceGraphNode root;
		root.id = 0;
		root.parent = -1;
		root.depth = 0;
		root.side = TraceGraphSide::Signal;
		root.module = result.module;
		root.file = result.file;
		root.line = result.line;
		root.column = result.column;
		root.kind = QStringLiteral("信号");
		root.tag = QStringLiteral("信号");
		root.detail = result.direction;
		root.symbol = result.signal;
		m_graph->nodes.append(root);
		return 0;
	}

	void buildHits(const TraceResult &result, int parent, int depth, TraceGraphSide side,
		QSet<QString> &visiting) {
		if (depth > m_maxDepth)
			return;
		QVector<HitGroup> groups;
		QHash<QString, int> byKey;
		for (const TraceHit &hit : result.hits) {
			if (isDeclarationEcho(hit, result))
				continue;
			const QString key = groupKey(hit, result.file);
			int index = byKey.value(key, -1);
			if (index < 0) {
				HitGroup group;
				group.file = hit.file.isEmpty() ? result.file : hit.file;
				group.line = hit.line;
				group.column = hit.column;
				group.hop = hit.moduleHop;
				index = groups.size();
				byKey.insert(key, index);
				groups.append(group);
			}
			groups[index].hits.append(&hit);
			groups[index].hop = groups.at(index).hop || hit.moduleHop;
			groups[index].column = std::min(groups.at(index).column, hit.column);
			if (hit.moduleHop)
				groups[index].column = hit.column;
		}
		const QString scopeFile = result.file;
		std::stable_sort(groups.begin(), groups.end(), [&scopeFile](const HitGroup &a,
			const HitGroup &b) {
			const bool aCurrent = a.file == scopeFile;
			const bool bCurrent = b.file == scopeFile;
			if (aCurrent != bCurrent)
				return aCurrent;
			if (a.file != b.file)
				return a.file < b.file;
			return a.line < b.line;
		});

		for (const HitGroup &group : groups) {
			if (m_graph->nodes.size() >= m_maxNodes) {
				m_graph->truncated = true;
				return;
			}
			const TraceHit *primary = nullptr;
			for (const TraceHit *hit : group.hits) {
				if (hit->moduleHop) {
					primary = hit;
					break;
				}
			}
			if (!primary) {
				for (const TraceHit *hit : group.hits) {
					if (hit->locationIsRelated) {
						primary = hit;
						break;
					}
				}
			}
			if (!primary && !group.hits.isEmpty())
				primary = group.hits.first();
			if (!primary)
				continue;

			TraceGraphNode node;
			node.id = m_graph->nodes.size();
			node.parent = parent;
			node.depth = depth;
			node.side = side;
			node.module = result.module;
			node.file = group.file;
			node.line = group.line;
			node.column = group.column;
			node.kind = primary->kind;
			node.tag = shortTag(primary->kind);
			node.detail = primary->detail.simplified();
			node.hop = group.hop;
			node.driver = side == TraceGraphSide::Drivers;
			node.load = side == TraceGraphSide::Loads;
			node.relatedSignal = primary->relatedSignal;
			node.relatedModule = primary->relatedModule;
			node.relatedFile = primary->relatedFile;
			node.relatedLine = primary->relatedLine;
			node.crossModule = !node.relatedModule.isEmpty()
				&& node.relatedModule != result.module;
			if ((primary->locationIsRelated || primary->moduleHop)
				&& !primary->relatedSignal.isEmpty())
				node.symbol = primary->relatedSignal;
			else
				node.symbol = result.signal;

			QStringList related;
			QHash<QString, const TraceHit *> relatedHit;
			for (const TraceHit *hit : group.hits) {
				if (hit->relatedSignal.isEmpty())
					continue;
				if (!relatedHit.contains(hit->relatedSignal)) {
					relatedHit.insert(hit->relatedSignal, hit);
					related.append(hit->relatedSignal);
				}
			}
			if (related.isEmpty() && !primary->relatedSignal.isEmpty()) {
				related.append(primary->relatedSignal);
				relatedHit.insert(primary->relatedSignal, primary);
			}

			m_graph->nodes.append(node);
			const int id = node.id;
			++m_graph->nodes[parent].children;
			if (side == TraceGraphSide::Drivers && !node.hop)
				++m_graph->driverCount;
			else if (side == TraceGraphSide::Loads && !node.hop)
				++m_graph->loadCount;

			if (related.isEmpty())
				continue;
			// 与追踪弹窗同一展开口径：普通赋值右侧的来源/目标只在当前层展示，
			// 只有“可继续”的连接（目标信号、跨模块、实例/父层连接）才递归。
			// 否则一个驱动表达式会把上游整棵逻辑树都拖进来。
			bool connectionHop = false;
			for (const TraceHit *hit : group.hits) {
				if (hit->relatedSignal.isEmpty())
					continue;
				if (hit->locationIsRelated || hit->moduleHop
					|| hit->relatedModule != result.module
					|| hit->kind == QStringLiteral("实例输出连接")
					|| hit->kind == QStringLiteral("实例输入连接")
					|| hit->kind == QStringLiteral("父模块输入连接")
					|| hit->kind == QStringLiteral("父模块输出连接")) {
					connectionHop = true;
					break;
				}
			}
			if (!connectionHop)
				continue;
			if (depth >= m_maxDepth) {
				m_graph->nodes[id].depthLimited = true;
				continue;
			}

			bool resolved = false;
			for (const QString &name : related) {
				const TraceHit *source = relatedHit.value(name);
				if (!source)
					continue;
				const QString childKey = source->relatedModule + QChar(0x1f) + name;
				if (visiting.contains(childKey))
					continue;
				const analysis::TraceResult child = m_tracer.trace(name,
					source->relatedModule, source->relatedFile,
					std::max(0, source->relatedLine), result.mode);
				if (child.hits.isEmpty())
					continue;
				resolved = true;
				visiting.insert(childKey);
				buildHits(child, id, depth + 1, side, visiting);
				visiting.remove(childKey);
				if (m_graph->truncated)
					return;
			}
			if (!resolved)
				m_graph->nodes[id].unresolved = true;
		}
	}

private:
	const SignalTracer &m_tracer;
	TraceGraph *m_graph;
	int m_maxDepth;
	int m_maxNodes;
};

void buildLanes(TraceGraph *graph) {
	QHash<QString, int> laneIndex;
	const QString rootKey = graph->module + QChar(0x1f) + graph->file;
	graph->lanes.clear();
	for (const TraceGraphNode &node : graph->nodes) {
		if (node.id == 0 && node.module.isEmpty())
			continue;
		const QString key = node.module + QChar(0x1f) + node.file;
		int index = laneIndex.value(key, -1);
		if (index < 0) {
			TraceGraphLane lane;
			lane.module = node.module;
			lane.file = node.file;
			index = graph->lanes.size();
			laneIndex.insert(key, index);
			graph->lanes.append(lane);
		}
		graph->lanes[index].nodes.append(node.id);
		if (node.driver)
			++graph->lanes[index].driverCount;
		if (node.load)
			++graph->lanes[index].loadCount;
	}

	// 驱动侧泳道在上，信号所在模块居中，负载侧在下；同一模块跨文件时分开。
	QVector<int> order;
	QSet<int> used;
	for (int i = 0; i < graph->lanes.size(); ++i) {
		const TraceGraphLane &lane = graph->lanes.at(i);
		const QString key = lane.module + QChar(0x1f) + lane.file;
		if (key == rootKey)
			continue;
		if (lane.driverCount > 0) {
			order.append(i);
			used.insert(i);
		}
	}
	for (int i = 0; i < graph->lanes.size(); ++i) {
		const TraceGraphLane &lane = graph->lanes.at(i);
		const QString key = lane.module + QChar(0x1f) + lane.file;
		if (key == rootKey) {
			order.append(i);
			used.insert(i);
			break;
		}
	}
	for (int i = 0; i < graph->lanes.size(); ++i) {
		if (!used.contains(i))
			order.append(i);
	}
	QVector<TraceGraphLane> ordered;
	ordered.reserve(order.size());
	for (int index : order)
		ordered.append(graph->lanes.at(index));
	graph->lanes = ordered;
	graph->moduleCount = graph->lanes.size();
}

} // namespace

TraceGraph buildTraceGraph(const SignalTracer &tracer, const QString &signal,
	const QString &module, const QString &file, int line, int maxDepth, int maxNodes) {
	TraceGraph graph;
	graph.signal = signal;
	graph.module = module;
	graph.file = file;
	graph.line = std::max(0, line);
	graph.column = 0;
	graph.direction = QStringLiteral("未知");

	if (signal.isEmpty())
		return graph;

	const TraceResult drivers = tracer.trace(signal, module, file, graph.line,
		TraceMode::Drivers);
	const TraceResult loads = tracer.trace(signal, module, file, graph.line,
		TraceMode::Loads);
	const TraceResult &meta = !drivers.hits.isEmpty() ? drivers
		: (!loads.hits.isEmpty() ? loads : drivers);
	graph.module = meta.module;
	graph.file = meta.file;
	graph.line = meta.line;
	graph.column = meta.column;
	graph.direction = meta.direction;
	graph.totalHits = drivers.hits.size() + loads.hits.size();
	graph.notes = drivers.notes + loads.notes;
	graph.notes.removeDuplicates();
	graph.notes.append(QStringLiteral(
		"信号路径图与追踪弹窗同源：词法级，不展开 generate/参数化；同一文件行合并为一个节点。"));

	GraphBuilder builder(tracer, &graph, std::max(1, maxDepth), std::max(16, maxNodes));
	builder.addRoot(meta);

	const QString rootKey = meta.module + QChar(0x1f) + signal;
	QSet<QString> driverVisiting;
	driverVisiting.insert(rootKey);
	builder.buildHits(drivers, 0, 1, TraceGraphSide::Drivers, driverVisiting);
	QSet<QString> loadVisiting;
	loadVisiting.insert(rootKey);
	builder.buildHits(loads, 0, 1, TraceGraphSide::Loads, loadVisiting);
	buildLanes(&graph);
	// 徽标统计按“末端”口径：边界跳转和中转赋值不算独立驱动/负载；
	// 与追踪弹窗的顶层命中数不同，避免 BLK27_BCBR 这类汇聚节点把数字撑大。
	graph.driverCount = 0;
	graph.loadCount = 0;
	for (const TraceGraphNode &node : graph.nodes) {
		if (node.hop || node.children != 0)
			continue;
		if (node.driver)
			++graph.driverCount;
		else if (node.load)
			++graph.loadCount;
	}

	if (graph.nodes.size() <= 1 && graph.notes.isEmpty()) {
		graph.notes.append(QStringLiteral("没有找到驱动或负载位置"));
	}
	return graph;
}

} // namespace svedit::analysis
