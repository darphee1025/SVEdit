#pragma once

#include "diagram/ElkTargetStyle.h"

#include <QHash>
#include <QMap>
#include <QPair>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QVector>

#include <atomic>

namespace svedit::diagram {

struct OptimizeEdge {
	int id = -1;          ///< bundles 下标
	int from = -1;        ///< 源块下标（<0 表示顶层边界，不参与优化）
	int to = -1;          ///< 目标块下标
	QVector<QPointF> path;///< 原始正交折线（至少两点）
};

/// 模块图连线的端口/车道后处理（ELK 精修与网格精修共用）。
///
/// 在已有的正交折线上做：端口方块避让、同面排序/交换/全排列/三槽轮换、
/// 沿面滑动、四面换边、整段车道平移。每一步都必须过 A11 8px 净距、A12 13px
/// 引出、发卡、标题带、块体、端口方块六类门槛，且（交叉, 拐弯, 长度）严格
/// 变优才接受。块与标题均由调用方给出，优化器不依赖具体布局引擎。
class RouteOptimizer {
public:
	RouteOptimizer(const QVector<ElkStyleBlock> &blocks, const QVector<OptimizeEdge> &edges,
		bool titlesBelow = false);

	/// 后台运行用的进度（0-100）与取消标志；两者都可为空。
	struct RunControl {
		std::atomic<int> *progress = nullptr;
		std::atomic_bool *cancel = nullptr;
	};

	/// 返回按 edge id 的优化后路径；没有任何候选通过门槛时返回原始路径。
	QHash<int, QVector<QPointF>> run();
	/// control 非空时定期写进度；cancel 置位后尽快返回原始路径。
	QHash<int, QVector<QPointF>> run(const RunControl &control);

	/// 供测试/诊断：当前路径的（交叉, 拐弯, 长度）与门槛结果。
	struct Report {
		int crossings = 0;
		int bends = 0;
		double length = 0;
		bool gates = false;
	};
	Report report() const;

private:
	struct Block {
		int id = -1;
		QRectF rect;
		QString title;
		qreal titleWidth = 0;
	};
	struct PortItem {
		int edge = -1;
		bool atStart = false;
		qreal along = 0;
		qreal other = 0;
	};

	void rebuildCache() const;
	void syncCache(const QHash<int, QVector<QPointF>> &paths) const;
	Report score(const QHash<int, QVector<QPointF>> &paths) const;
	bool gates(const QHash<int, QVector<QPointF>> &paths, bool checkSquares = true) const;
	bool squareHits(const QHash<int, QVector<QPointF>> &paths, int onlyEdge = -1) const;
	bool firstSquareHit(const QHash<int, QVector<QPointF>> &paths, int *edge,
		int *segment) const;

	QMap<QPair<int, int>, QVector<PortItem>> portGroups(
		const QHash<int, QVector<QPointF>> &paths) const;

	void sortPorts(QHash<int, QVector<QPointF>> &paths) const;
	void swapPorts(QHash<int, QVector<QPointF>> &paths) const;
	void permutePorts(QHash<int, QVector<QPointF>> &paths) const;
	void cyclePorts(QHash<int, QVector<QPointF>> &paths) const;
	void slidePorts(QHash<int, QVector<QPointF>> &paths) const;
	void switchFaces(QHash<int, QVector<QPointF>> &paths) const;
	void shiftLanes(QHash<int, QVector<QPointF>> &paths) const;
	void repairSquares(QHash<int, QVector<QPointF>> &paths) const;

	const Block *blockById(int id) const;
	QVector<QPointF> reanchor(const QVector<QPointF> &points, const Block &block,
		bool atStart, qreal along) const;
	QVector<QVector<QPointF>> joinStart(const QVector<QPointF> &points, const QPointF &point,
		const QPointF &lead, int k) const;
	QVector<QVector<QPointF>> joinEnd(const QVector<QPointF> &points, const QPointF &point,
		const QPointF &lead, int k) const;

	RunControl m_control;
	bool cancelled() const;
	void reportProgress(int percent) const;

	QMap<int, Block> m_blocks;
	QMap<int, OptimizeEdge> m_edges;
	QList<int> m_edgeOrder;
	bool m_titlesBelow = false;

	// 两两线对缓存（只重算受影响的线对）。
	mutable QHash<int, QVector<QPointF>> m_cachedPaths;
	mutable QMap<QPair<int, int>, int> m_cross;
	mutable QMap<QPair<int, int>, int> m_conf;
	mutable int m_totalCross = 0;
	mutable int m_totalConf = 0;
	mutable bool m_cacheReady = false;
};

} // namespace svedit::diagram
