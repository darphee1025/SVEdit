// 自适应高：把 ELK 端点沿块面重新分布到目标中心距，并给端点补正交引出。
// 与 tools/render_elk_fast_ports.py 的分布/重接规则一致；不改方块与 IO 条，
// 方块位置由目标风格按新端点重新计算。
#pragma once

#include "diagram/ElkTargetStyle.h"

#include <QStringList>
#include <QVector>

namespace svedit::diagram {

struct ElkPortSpacingReport {
	int cappedFaces = 0; ///< 面长度不足以放下目标间距的面数
	int movedEdges = 0;
	QStringList notes;
};

/// 默认目标：方块中心距 14px。
ElkPortSpacingReport spaceElkPorts(QVector<ElkStyleBlock> &blocks,
	QVector<ElkStyleEdge> &edges, qreal gap = 14.0);

} // namespace svedit::diagram
