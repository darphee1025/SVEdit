// 简修后处理：ELK 快速结果上只做端点引出段与线间净距整理。
// - 方块外缘到首弯 >= 6px，末弯到箭头尖 >= 13px；
// - 线线不重合，中心距 >= 6px；
// - 端点方块不移动，端口顺序不变。
#pragma once

#include "diagram/ElkTargetStyle.h"

#include <QStringList>
#include <QVector>

namespace svedit::diagram {

struct ElkSimplePolishReport {
	int shortStart = 0;
	int shortEnd = 0;
	int lineConflicts = 0;
};

ElkSimplePolishReport polishElkSimple(QVector<ElkStyleBlock> &blocks,
	QVector<ElkStyleEdge> &edges, bool titlesInside, bool titlesBelow = false);

} // namespace svedit::diagram
