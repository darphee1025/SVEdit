// 标题内置时，把靠近顶角、从上方下来再拐进 W/E 面的入口改接顶边。
// 与 tools/elk_top_entries.py 规则一致；标题在上方时跳过会穿标题的入口。
#pragma once

#include "diagram/ElkTargetStyle.h"

#include <QVector>

namespace svedit::diagram {

struct ElkTopEntriesReport {
	int moved = 0;
};

ElkTopEntriesReport reattachTopEntries(QVector<ElkStyleBlock> &blocks,
	QVector<ElkStyleEdge> &edges, bool titlesInside, bool titlesBelow = false);

} // namespace svedit::diagram
