#pragma once

#include <QHash>
#include <QPair>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

namespace svedit::diagram {

struct GridRouterBlock {
	int id = -1;
	QRectF rect;
	QString name;
};

struct GridRouterBundle {
	int index = -1;
	int from = -1;
	int to = -1;
};

struct GridRouterResult {
	QHash<int, QVector<QPointF>> paths;              ///< bundle 下标 -> 折线
	QHash<int, QPair<int, int>> endpoints;           ///< bundle 下标 -> (源块, 目标块)
};

/// 4×3 网格之后的独立正交通道路由（A*）。
///
/// 约束：模块外 4px 障碍、端点 13px 法向引出、平行线 8px 净距、标题带高代价、
/// 交叉与转弯计入代价；路由完成后用“其它所有线”为障碍做局部回炉。
class GridChannelRouter {
public:
	GridChannelRouter(QVector<GridRouterBlock> blocks, QVector<GridRouterBundle> bundles);

	GridRouterResult run();

private:
	QVector<GridRouterBlock> m_blocks;
	QVector<GridRouterBundle> m_bundles;
	QVector<QRectF> m_titleBands;
};

} // namespace svedit::diagram
