// 信号路径图窗口：A 分层路径图 / B 模块泳道图，共用 TraceGraph 数据。
// 只读视图；点击节点回到源码，导出当前模式的全图 PNG。
#pragma once

#include "analysis/TraceGraph.h"
#include "settings/AppSettings.h"

#include <QImage>
#include <QPoint>
#include <QWidget>

#include <functional>

class QHideEvent;
class QLabel;
class QScrollArea;
class QStackedWidget;
class QToolButton;

class QHBoxLayout;
class QResizeEvent;

namespace svedit {

class HoverTooltip;
class TracePathCanvas;
class TraceLaneCanvas;

class SignalPathWindow : public QWidget {
	Q_OBJECT

public:
	enum class Mode {
		Path,
		Lanes,
	};

	/// 从追踪结果打开路径图时的初始焦点：只展开被追踪的一侧，另一侧全部折起。
	enum class InitialFocus {
		Both,
		Drivers,
		Loads,
	};

	explicit SignalPathWindow(const analysis::TraceGraph &graph, const AppSettings &settings,
		QWidget *parent = nullptr);
	~SignalPathWindow() override;

	void setGraph(const analysis::TraceGraph &graph, const AppSettings &settings);
	/// 设下次精简布局时自动折起与焦点相对的一侧；Both 取消该行为。
	void setInitialFocus(InitialFocus focus);
	const analysis::TraceGraph &graph() const { return m_graph; }
	QString signal() const { return m_graph.signal; }

	/// 悬停代码片段取文：优先由主窗口提供打开中的编辑缓冲区，未命中再读磁盘。
	/// 未设置时按磁盘 UTF-8 读取。
	void setFileTextProvider(std::function<QString(const QString &)> provider);
	/// 悬停片段着色用的语言键（跟随设置里的后缀映射）；未设置时按默认后缀判定。
	void setLanguageKeyProvider(std::function<QString(const QString &)> provider);
	/// 当前缩放（测试与状态展示用）。
	qreal pathZoom() const;
	qreal laneZoom() const;

	Mode mode() const;
	void setMode(Mode mode);
	void applyTheme(const QString &themeId);

	/// 导出当前模式全图（不受视口缩放影响）。
	QImage renderImage(qreal scale = 2.0) const;
	/// 供测试/定位：节点在窗口内的中心点；节点不存在返回 (-1,-1)。
	QPoint nodeCenter(int nodeId) const;
	/// 整侧折起时的 `＋` 在画布内的中心点；该侧没有此按钮时返回 (-1,-1)。
	QPoint sideChipCenter(bool drivers) const;
	/// 根卡统计行里「驱动 N」/「负载 N」两段的中心（点击即折起/恢复该侧；测试定位用）。
	QPoint summaryCenter(bool drivers) const;
	/// 整侧折起状态：页头徽标、根卡统计行与根卡旁的 ＋ 共用同一份状态。
	bool sideCollapsed(bool drivers) const;
	void setSideCollapsed(bool drivers, bool collapsed);
	int nodeCount() const { return m_graph.nodes.size(); }
	/// 精简模式下实际画出的节点数，以及各框头的“已选/共”摘要（如 `mod_a 1/3`）。
	int pathVisibleNodeCount() const;
	QStringList pathRouteSummaries() const;
	/// 当前 Z 折行的行数与行标签（未折行为 0 / 空）。
	int pathFoldRowCount() const;
	QStringList pathRowLabels() const;
	QString summaryText() const;
	/// 某节点悬停弹窗的 HTML（与真正弹出的内容逐字相同；测试与自检用）。
	QString nodeHoverHtml(int nodeId) const;

signals:
	void locationActivated(const QString &file, int line, int column, const QString &symbol);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private:
	void rebuildHeader();
	/// 徽标通用外观（圆角胶囊 + 该色底纹），文字与颜色由调用方决定。
	void styleBadge(QLabel *label, const QString &text, const QColor &color);
	/// 驱动/负载徽标的文案、弱化色、手型光标与 tooltip（按折起状态与当前模式）。
	void applySideBadge(QLabel *label, bool drivers);
	void updateSummary();
	void fitPath();
	void fitCurrent();
	void updateHeaderFit();
	void updateLaneWidth();
	void exportCurrent();
	void ensureHoverTooltip();
	void showNodeHover(const analysis::TraceGraphNode &node, const QPoint &globalPos);
	QString nodeHoverHtmlFor(const analysis::TraceGraphNode &node) const;
	void dismissNodeHover();

	analysis::TraceGraph m_graph;
	AppSettings m_settings;
	QString m_themeId;

	QLabel *m_title = nullptr;
	QLabel *m_crumb = nullptr;
	QLabel *m_driverBadge = nullptr;
	QLabel *m_loadBadge = nullptr;
	QLabel *m_moduleBadge = nullptr;
	QLabel *m_summary = nullptr;
	QToolButton *m_pathMode = nullptr;
	QToolButton *m_laneMode = nullptr;
	QToolButton *m_compact = nullptr;
	QToolButton *m_fit = nullptr;
	QToolButton *m_export = nullptr;
	QToolButton *m_more = nullptr;
	QHBoxLayout *m_headerLayout = nullptr;
	QStackedWidget *m_stack = nullptr;
	QScrollArea *m_pathScroll = nullptr;
	QScrollArea *m_laneScroll = nullptr;
	TracePathCanvas *m_pathCanvas = nullptr;
	TraceLaneCanvas *m_laneCanvas = nullptr;
	HoverTooltip *m_hoverTooltip = nullptr;
	std::function<QString(const QString &)> m_fileText;
	std::function<QString(const QString &)> m_languageKey;
	Mode m_mode = Mode::Path;
};

} // namespace svedit
