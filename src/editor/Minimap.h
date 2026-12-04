// 编辑区右侧代码地图：概览标尺（C）与结构色带（B）。
// 只消费 EditorView 采样好的行数据；单击/拖动通过 scrollRequested 交给编辑器滚动。
#pragma once

#include <QColor>
#include <QPair>
#include <QPixmap>
#include <QString>
#include <QVector>
#include <QWidget>

class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QToolButton;
class QTimer;

namespace svedit {

enum class MinimapMode {
	Off = 0,
	Ruler, ///< 16px 概览标尺：视口框 + 问题/查找/隐式标记
	Map,   ///< 84px 语义代码地图：左轨块范围 + 中间分类条 + 右轨标记
};

QString minimapModeKey(MinimapMode mode);
MinimapMode minimapModeFromKey(const QString &key);
/// 代码地图占用的宽度（像素）；Off 返回 0。
int minimapWidthForMode(MinimapMode mode);

/// B 档的画法主题：语义横条 / 聚合概览 / 视口窗口 / G3 保比例方块 / 折叠方块。
enum class MinimapTheme {
	Semantic = 0,
	Aggregate, ///< 超长文件按 2px 视觉行聚合（主分类色 + 最短缩进 + 最长行）
	Window,    ///< 只画视口附近的固定密度窗口（3px/行），左缘位置条
	G3,
	Blocks,
};
QString minimapThemeKey(MinimapTheme theme);
MinimapTheme minimapThemeFromKey(const QString &key);

/// 代码地图的语义分类；顺序稳定，tooltip/图例按它取名。
enum class MinimapCategory : quint8 {
	Blank = 0,
	Default,
	Comment,
	Preprocessor,
	Definition,
	Input,
	Output,
	Inout,
	Declaration,
	Instance,
	AlwaysFf,
	AlwaysComb,
	Initial,
	Assign,
	Routine,
	Control,
};

QString minimapCategoryName(MinimapCategory category);
QRgb minimapDefaultCategoryColor(MinimapCategory category);

/// 一行（或超长文件的若干行聚合）在代码地图里的结构摘要。
struct MinimapLine {
	quint16 indent = 0; ///< 行首空白列（Tab 按编辑器 Tab 宽度展开），上限 64
	quint16 length = 0; ///< 非空字符列数，上限 400
	QRgb color = 0;     ///< 分类色（由主题推导）
	MinimapCategory category = MinimapCategory::Default;
	/// 块内控制标记：0=无，1=if，2=case，3=分支（else/case 项），4=循环（for/while）。
	quint8 controlKind = 0;
};

/// always_ff / always_comb / initial 等块在左轨上的纵向范围。
struct MinimapBlock {
	int startLine = 0;
	int endLine = 0;
	QRgb color = 0;
	MinimapCategory category = MinimapCategory::Default;
};

struct MinimapMark {
	int line = 0;
	QRgb color = 0;
	int priority = 0; ///< 同一行多条时只画最高优先级
};

class MinimapWidget : public QWidget {
	Q_OBJECT

public:
	explicit MinimapWidget(QWidget *parent = nullptr);

	void setMode(MinimapMode mode);
	MinimapMode mode() const { return m_mode; }
	void setThemeMode(MinimapTheme theme);
	MinimapTheme themeMode() const { return m_themeMode; }

	void setTheme(const QColor &background, const QColor &foreground, const QColor &selection);
	/// lines 是等距采样/聚合结果；totalLines 是文档真实行数（用于视口与点击映射）。
	void setDocument(QVector<MinimapLine> lines, int totalLines, int linesPerBucket,
		QVector<MinimapBlock> blocks = {}, QVector<MinimapBlock> unitSpans = {});
	void setViewport(int firstVisibleLine, int visibleLines, int totalLines);
	void setMarks(QVector<MinimapMark> marks);

	/// 供测试与非 UI 调用：控件 y 坐标对应的 0 基文档行。
	int lineAtY(int y) const;
	/// 聚合桶对应的分类；越界返回 Blank。
	MinimapCategory categoryAtSourceLine(int line) const;
	/// 悬停 tooltip 文案（也供测试）。
	QString tooltipAtY(int y) const;

	QSize sizeHint() const override;

signals:
	/// 单击或拖动：请求把该行滚到视口顶部（编辑器负责 clamp 到末屏）。
	void scrollRequested(int line);
	/// 右上角主题按钮切换画法（key：semantic / g3 / blocks）。
	void themeModeChanged(const QString &key);

protected:
	bool event(QEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void leaveEvent(QEvent *event) override;

private:
	QRect viewportRect() const;
	void invalidateContent();
	void ensureContent();
	void rebuildContent();
	/// B 档的方块主题：G3 保比例 / blocks 折叠；方块 4px、类型固定 8 列。
	void paintBlockTheme(QPainter &painter, int heightPx, bool fold);
	void drawMarks(QPainter &painter);
	void requestLineAt(int y);
	void updateHoverTooltip(const QPoint &pos, bool force = false);
	/// 聚合/折叠主题：y 对应的视觉行下标；其他主题返回 -1。
	int visualRowAtY(int y) const;

	MinimapMode m_mode = MinimapMode::Off;
	MinimapTheme m_themeMode = MinimapTheme::Semantic;
	QToolButton *m_themeButton = nullptr;
	QTimer *m_themeHideTimer = nullptr;
	QColor m_background;
	QColor m_foreground;
	QColor m_selection;
	QVector<MinimapLine> m_lines;
	QVector<QPair<int, int>> m_foldRanges; ///< 折叠/聚合主题的视觉行 → 源行区间
	int m_densityContentHeight = 0; ///< 最小密度生效时的内容高度；0 = 占满
	/// 视口窗口主题：窗口首行（采样下标）、行数与每行像素高。
	int m_windowFirst = -1;
	int m_windowRows = 0;
	int m_windowRowH = 3;
	QVector<MinimapBlock> m_blocks;
	/// 语义构造范围（例化等）：预览“每构造最多 N 行方块”用。
	QVector<MinimapBlock> m_unitSpans;
	QVector<MinimapMark> m_marks;
	int m_totalLines = 0;
	int m_linesPerBucket = 1;
	int m_firstVisible = 0;
	int m_visibleLines = 0;
	bool m_contentDirty = true;
	bool m_dragging = false;
	int m_lastRequestedLine = -1;
	int m_hoverLine = -1;
	QString m_hoverText;
	QPixmap m_content;
};

} // namespace svedit
