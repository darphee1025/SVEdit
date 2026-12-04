// 信号驱动/负载图的数据模型：把 SignalTracer 的递归结果整理成可绘制的节点树。
// 与追踪弹窗同源：词法级、最多 4 层、不展开 generate/参数化；同一文件行合并为一个节点。
#pragma once

#include "analysis/SignalTrace.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::analysis {

enum class TraceGraphSide {
	Signal,
	Drivers,
	Loads,
};

struct TraceGraphNode {
	int id = -1;
	int parent = -1;
	int depth = 0;
	TraceGraphSide side = TraceGraphSide::Signal;

	QString module;
	QString file;
	int line = -1;
	int column = -1;

	QString kind;   ///< 原始命中类别（连续赋值 / 实例输入连接 …）
	QString tag;    ///< 图上显示的短标签
	QString detail; ///< 代码片段或说明
	QString symbol; ///< 该节点应选中的信号名

	QString relatedSignal;
	QString relatedModule;
	QString relatedFile;
	int relatedLine = -1;

	bool hop = false;          ///< 跨模块的“进入模块”跳转（形式端口）
	bool crossModule = false;  ///< 相关信号位于另一个模块
	bool driver = false;       ///< 驱动侧节点
	bool load = false;         ///< 负载侧节点
	bool unresolved = false;   ///< 有可继续信号，但下一层没有命中
	bool depthLimited = false; ///< 有可继续信号，但已到 4 层上限
	int children = 0;          ///< 直接子节点数（图中的实际节点）
};

struct TraceGraphLane {
	QString module;
	QString file;
	QVector<int> nodes; ///< 节点 id，按绘制顺序
	int driverCount = 0;
	int loadCount = 0;
};

struct TraceGraph {
	QString signal;
	QString module;
	QString file;
	int line = 0;
	int column = 0;
	QString direction;

	QVector<TraceGraphNode> nodes;
	QVector<TraceGraphLane> lanes;
	QStringList notes;

	int driverCount = 0; ///< 非跳转的驱动节点数
	int loadCount = 0;   ///< 非跳转的负载节点数
	int moduleCount = 0;
	int totalHits = 0;   ///< 两向原始命中数（合并前）
	bool truncated = false;

	bool hasContent() const { return nodes.size() > 1; }
};

/// 同时追踪驱动与负载，构造以信号为根的图。
/// maxDepth 默认 4（与追踪弹窗一致）；maxNodes 防止病态工程把界面拖垮。
TraceGraph buildTraceGraph(const SignalTracer &tracer, const QString &signal,
	const QString &module, const QString &file, int line,
	int maxDepth = 4, int maxNodes = 400);

} // namespace svedit::analysis
