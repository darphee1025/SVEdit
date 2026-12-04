// ELK 布局引擎桥接：把模块图的块/束/顶层 IO 汇聚点翻译成 ELK JSON，
// 在内嵌 QuickJS（third_party/quickjs）里运行 resources/elk/elk.bundled.js，
// 回填节点坐标与边折线。只做翻译与执行，不关心 Verilog 语义与绘制样式。
//
// 线程约定：QuickJS 运行时非线程安全，本类只在 GUI 线程使用（relayout 在主线程）。
// 引擎与已解析的 ELK 脚本在进程内复用，避免每次重排都重新解析 1.6MB 的 JS。
#pragma once

#include <QHash>
#include <QPointF>
#include <QSizeF>
#include <QString>
#include <QVector>

namespace svedit::diagram {

struct ElkEnginePort {
	QString id;   ///< 全局唯一；边通过端口 id 附着
	QString side; ///< EAST / WEST
};

struct ElkEngineNode {
	QString id;
	QSizeF size;
	bool io = false; ///< 顶层输入/输出汇聚点（渲染为小圆点）
	QVector<ElkEnginePort> ports;
};

struct ElkEngineEdge {
	QString id;
	QString source; ///< 节点 id 或端口 id
	QString target;
};

struct ElkEngineGraph {
	QVector<ElkEngineNode> nodes;
	QVector<ElkEngineEdge> edges;
	qreal aspectRatio = 1.6; ///< 期望画布宽高比；配合 MULTI_EDGE 绕页折行
	bool wrapping = true;   ///< 小图/测试可关掉绕页折行，得到严格的左→右分层
};

struct ElkEngineResult {
	bool ok = false;
	QString error;   ///< 引擎异常/脚本缺失/超时的中文说明
	qint64 elapsedMs = 0;
	QHash<QString, QPointF> nodePositions;       ///< id -> 左上角（尺寸不变）
	QHash<QString, QVector<QPointF>> edgePaths;  ///< edge id -> 折线（含首尾）
};

class ElkLayoutEngine {
public:
	/// ELK 脚本路径（ResourcePaths::elkBundleFile()）；为空时 run 直接失败。
	void setScriptPath(const QString &path) { m_scriptPath = path; }

	ElkEngineResult run(const ElkEngineGraph &graph);

private:
	struct Runtime;
	static Runtime &runtime(); ///< 进程内复用的 QuickJS 运行时（GUI 线程）
	QString m_scriptPath;
};

} // namespace svedit::diagram
