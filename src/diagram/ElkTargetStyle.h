// 目标风格的 ELK 结果后处理：端口方块贴外缘、就近 IO 条放置梯队、线端附着语义。
// 规格见 docs/模块图目标风格规格.md；tools/render_target_style.py 是同一规格的
// 可执行参照（Python mock），本单元与其保持 1:1 等价，几何断言 A1–A8 内建，
// A10（标题穿越）只计数不判失败——「尽量避让」的度量。
//
// 线程约定：纯函数，无 GUI/状态依赖；relayout 在主线程调用。
#pragma once

#include <QColor>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVector>

class QPainterPath;

namespace svedit::diagram {

struct ElkStyleBlock {
	int index = -1;
	QRectF rect;
	QString title;        ///< 块名
	qreal titleWidth = 0; ///< 实测绘制宽（字体相关）；0 时按字符数保守估算
};

struct ElkStyleEdge {
	int index = -1;          ///< 对应 bundles 下标（绘制侧据此回填 BundleLayout）
	int fromBlock = -1;
	int toBlock = -1;
	bool boundary = false;   ///< from/to 越界：顶层 IO，走就近条，不进 ELK
	bool output = false;     ///< boundary 且为块→顶层输出（条为绿色、箭头指向条）
	QVector<QPointF> raw;    ///< ELK 回传折线（仅 mm 边有效）
};

struct ElkStyleSquare {
	QPointF center;          ///< 中心 = 块缘外 3px（内缘贴边框，整体在块外）
	/// 产生这个方块的束下标（-1 = 未知，例如按坐标补齐的占位方块）。
	int edgeIndex = -1;
	/// 方块贴在哪个块上（-1 = 顶层边界端，不贴块）。
	int block = -1;
};

struct ElkStyleBar {
	int block = -1;
	bool input = true;
	QRectF rect;             ///< 近缘距块面 ≥ GAP_MIN(20px)
};

struct ElkStyleLine {
	int edgeIndex = -1;      ///< bundles 下标
	bool boundary = false;
	bool input = false;      ///< io 专用：顶层输入（箭头指向模块）
	QColor color;
	QVector<QPointF> pts;    ///< 端点已替换为附着点（条近缘 / 方块外缘）
};

struct ElkTargetStyleResult {
	QVector<ElkStyleSquare> squares;
	QVector<ElkStyleBar> bars;
	QVector<ElkStyleLine> lines;
	QRectF bounds;            ///< 全部几何外接矩形（画布尺寸据此留边）
	QStringList violations;   ///< 几何断言违规（空 = 通过）
	int titleCrossings = 0;
};

/// titlesBelow：标题带在块下方（设置「模块图标题位置=下方」时），避让与穿越
/// 计数随带的位置翻转。
ElkTargetStyleResult elkTargetStyleLayout(const QVector<ElkStyleBlock> &blocks,
	const QVector<ElkStyleEdge> &edges, bool titlesBelow = false,
	bool titleInside = false);

/// 折线转圆角路径（mm 线与 Z 形 IO 线共用；radius 见规格 CORNER_R=11）。
QPainterPath elkStyleRoundedPath(const QVector<QPointF> &points, qreal radius);

inline QColor elkStyleInputColor() { return QColor(0x3b, 0x82, 0xd0); }
inline QColor elkStyleOutputColor() { return QColor(0x3f, 0xa4, 0x55); }
inline QColor elkStyleSquareColor() { return QColor(0x74, 0x77, 0xd6); }
inline QColor elkStyleSquareEdge() { return QColor(0x3d, 0x4b, 0x78); }

/// 模块图目标风格的源模块线色盘（同一源模块同色；回绕 9 色）。
QColor moduleLineColorAt(int index);

} // namespace svedit::diagram
