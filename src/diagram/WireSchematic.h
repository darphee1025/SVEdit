// 接线对话框里的示意图：A →（B C D E）→（F G）→ H 的定稿画法。
//   * A、H 画圆角实框；中间模块只画一根竖线（开口括号）+ 名字，竖线同时是左右边界；
//   * 名字上下交错，位于竖线内侧；线与名字绝不同行；
//   * 进箭头尖端贴在竖线外侧（甲案）；绿段开口朝左、竖线在右；蓝段开口朝右、竖线在左；
//   * E 没有括号（内部自连），只写名字；
//   * 长名字按宽度分档：窄括号 / 宽括号 / 宽括号 + 路径行。
// 规格与取舍见 跨模块接线方案.md §10。
#pragma once

#include <QColor>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QWidget>

namespace svedit::diagram {

/// 示意图里的一个中间模块。
struct SchematicStep {
	QString name;
	QString path;       ///< 实例路径（档 C 第二行）；空表示不显示
	bool green = true;  ///< 绿段（输出侧）还是蓝段（跨层输入侧）
	bool bracket = true;///< false = E 那种内部自连，不画括号
	bool staggerTop = true; ///< 名字放在上带还是下带
};

/// 示意图控件的输入：起点名、终点名、中间步骤。
struct SchematicModel {
	QString startName = QStringLiteral("A");
	QString endName = QStringLiteral("H");
	QVector<SchematicStep> steps;
};

/// 依据步数、名字实测宽度与可用宽度生成画布坐标（纯逻辑，便于单测）。
struct SchematicLayout {
	struct Node {
		QRectF box;        ///< 实框（起止）；中间模块为空矩形
		QRectF bracket;    ///< 括号竖线与收口范围（空 = 不画）
		QPointF textAt;    ///< 名字绘制锚点（baseline）
		QRectF line;       ///< 名字占位矩形（用于避让断言）
		bool hasBox = false;
		bool hasBracket = false;
		bool isEnd = false;
		bool green = true;
		bool top = true;
		/// 边界竖线的 x：绿段 = 括号右缘，蓝段 = 括号左缘；起止模块 = 框缘。
		qreal boundaryX = 0;
		/// 线进入该模块的落点（与 boundaryX 相同；单独留字段便于将来区分进/出侧）。
		qreal entryX = 0;
	};
	struct Arrow {
		QPointF tip;
		QPointF from;
		bool green = true;
		/// 是否画箭头尖。落在「内部连线」模块（无括号，如 E）上的那根不画：
		/// 线在该模块内部自连，前后两段合成一条，只有一个箭头。
		bool head = true;
	};
	QVector<Node> nodes;
	QVector<Arrow> arrows;
	qreal arrowY = 0;   ///< 所有线与箭头共用的水平行
	qreal width = 0;
	qreal height = 0;
	QStringList notes; ///< 降级说明（缩字号、加宽、横向滚动）
};

/// 生成布局。availableWidth 是控件可用宽（px），字体用于实测名字宽度。
SchematicLayout buildSchematicLayout(const SchematicModel &model,
	const QFont &font, int availableWidth);

/// 画布控件：只负责画与滚动，不做业务判断。
class WireSchematic : public QWidget {
	Q_OBJECT
public:
	explicit WireSchematic(QWidget *parent = nullptr);
	void setModel(const SchematicModel &model);
	void setColors(const QColor &panel, const QColor &text, const QColor &muted,
		const QColor &border, const QColor &green, const QColor &blue);
	QSize sizeHint() const override;

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	SchematicModel m_model;
	QFont m_font;
	QColor m_panel{0xff, 0xff, 0xff};
	QColor m_text{0x1f, 0x23, 0x27};
	QColor m_muted{0x8a, 0x93, 0xa2};
	QColor m_border{0xcf, 0xd4, 0xdc};
	QColor m_green{0x3f, 0xa4, 0x55};
	QColor m_blue{0x3b, 0x82, 0xd0};
};

} // namespace svedit::diagram