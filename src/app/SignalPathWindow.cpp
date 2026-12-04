#include "app/SignalPathWindow.h"

#include "app/HoverTooltip.h"
#include "app/Theme.h"
#include "editor/Language.h"
#include "editor/SnippetHighlight.h"

#include <QButtonGroup>
#include <QCheckBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSet>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <functional>

namespace svedit {
using analysis::TraceGraph;
using analysis::TraceGraphLane;
using analysis::TraceGraphNode;
using analysis::TraceGraphSide;
namespace {

QColor blend(const QColor &a, const QColor &b, qreal t)
{
	return QColor(qRound(a.red() + (b.red() - a.red()) * t),
		qRound(a.green() + (b.green() - a.green()) * t),
		qRound(a.blue() + (b.blue() - a.blue()) * t));
}

QColor tint(const QColor &color, qreal alpha)
{
	QColor result = color;
	result.setAlphaF(std::clamp(alpha, 0.0, 1.0));
	return result;
}

struct PathColors {
	QColor background;
	QColor card;
	QColor border;
	QColor text;
	QColor muted;
	QColor driver;
	QColor load;
	QColor hop;
	QColor signal;
	QColor cluster;
	QColor chip;
};

PathColors colorsFor(const QString &themeId)
{
	const Theme &theme = themeById(themeId);
	const EditorThemeColors &editor = theme.editor;
	PathColors colors;
	colors.background = editor.background;
	colors.text = editor.foreground;
	colors.muted = editor.lineNumberFore;
	colors.driver = editor.number;
	colors.load = editor.string;
	colors.hop = editor.uvmConstant;
	colors.signal = editor.classInstance;
	colors.card = theme.palette.color(QPalette::Base);
	if (!colors.card.isValid() || colors.card == colors.background)
		colors.card = blend(colors.background, colors.text, 0.035);
	colors.border = theme.palette.color(QPalette::Mid);
	if (!colors.border.isValid() || colors.border == colors.background)
		colors.border = blend(colors.background, colors.text, 0.22);
	colors.cluster = blend(colors.background, colors.text, 0.035);
	colors.chip = blend(colors.background, colors.text, 0.07);
	return colors;
}

QFont monoFont(const QFont &base)
{
	QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	font.setPointSizeF(std::max(8.0, base.pointSizeF() - 0.5));
	return font;
}

QString elide(const QFont &font, const QString &text, qreal width)
{
	return QFontMetrics(font).elidedText(text, Qt::ElideRight,
		std::max(0, qRound(width)));
}

void drawArrow(QPainter &painter, const QPointF &tip, const QColor &color,
	const QPointF &dir = QPointF(1.0, 0.0))
{
	const QPointF normal(-dir.y(), dir.x());
	QPolygonF arrow;
	arrow << tip << tip - dir * 8.0 + normal * 3.8
		<< tip - dir * 8.0 - normal * 3.8;
	painter.setPen(Qt::NoPen);
	painter.setBrush(color);
	painter.drawPolygon(arrow);
}

QString shortLocation(const TraceGraphNode &node)
{
	const QString name = node.file.isEmpty() ? QStringLiteral("当前文件")
		: QFileInfo(node.file).fileName();
	return QStringLiteral("%1:%2").arg(name).arg(node.line + 1);
}

QString nodeAccentTag(const TraceGraphNode &node)
{
	if (node.hop)
		return QStringLiteral("进入模块");
	if (node.crossModule)
		return node.tag;
	return node.tag;
}

// 悬停片段向词法器预热的行数：够恢复块注释/续行状态，又不至于让每次悬停吃满整篇文件。
constexpr int kSnippetWarmupLines = 120;

// 悬停片段：节点所在行前后各 2 行，目标行加底色；行号右对齐，代码用等宽字体并按
// 编辑器同一词法器着色（见 editor/SnippetHighlight），弹窗与源码不再两套颜色。
QString snippetHtml(const TraceGraphNode &node, const QString &text, const PathColors &colors,
	const EditorThemeColors &editor, const QString &languageKey, const QString &displayFile)
{
	QStringList rows;
	QString tag = nodeAccentTag(node);
	if (tag.isEmpty())
		tag = QStringLiteral("位置");
	rows << QStringLiteral("<b>%1</b> <span style=\"color:%2\">· %3</span>")
		.arg(node.symbol.toHtmlEscaped(), colors.muted.name(), tag.toHtmlEscaped());
	rows << QStringLiteral("<span style=\"color:%1\">%2:%3</span>")
		.arg(colors.muted.name(), displayFile.toHtmlEscaped())
		.arg(node.line + 1);

	bool codeShown = false;
	const QStringList lines = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
	if (node.line >= 0 && node.line < int(lines.size())) {
		codeShown = true;
		const int first = std::max(0, node.line - 2);
		const int last = std::min(int(lines.size()) - 1, node.line + 2);
		const QColor highlight = blend(colors.background, colors.text, 0.10);
		// 预热窗口一起交给词法器：块注释/续行的跨行状态靠它恢复，之后只取展示区。
		const int windowFirst = std::max(0, first - kSnippetWarmupLines);
		QStringList window;
		for (int i = windowFirst; i <= last; ++i) {
			QString code = lines.at(i);
			while (code.endsWith(QLatin1Char('\r')))
				code.chop(1);
			if (code.size() > 160)
				code = code.left(159) + QChar(0x2026);
			window << code;
		}
		const int warmCount = first - windowFirst;
		const QStringList rendered = highlightSnippetHtml(window.join(QLatin1Char('\n')),
			languageKey, warmCount, warmCount + (last - first), editor, 0);
		for (int i = 0; i < rendered.size(); ++i) {
			const int lineNumber = first + i;
			QString number = QString::number(lineNumber + 1).rightJustified(4, QLatin1Char(' '));
			number.replace(QLatin1Char(' '), QStringLiteral("&nbsp;"));
			const QString lineHtml = QStringLiteral(
				"<span style=\"font-family:monospace;color:%1\">%2&nbsp;</span>%3")
				.arg(colors.muted.name(), number, rendered.at(i));
			rows << (lineNumber == node.line
				? QStringLiteral("<span style=\"background-color:%1\">%2</span>")
					.arg(highlight.name(), lineHtml)
				: lineHtml);
		}
	}
	if (!codeShown && !node.detail.isEmpty()) {
		rows << QStringLiteral("<span style=\"font-family:monospace\">%1</span>")
			.arg(node.detail.toHtmlEscaped());
	}
	return rows.join(QStringLiteral("<br/>"));
}

/// 画根卡统计行。驱动/负载两段是可点的（点一下折起或恢复那一侧）；
/// 整串放不下时退回省略绘制且不可点——宁可少一个可点区，也不要指错地方。
/// summaryRects 非空时把可点段的内容坐标记下来，供画布命中测试（与这里画的完全一致）。
void drawCountsLine(QPainter &painter, const QRectF &area, const QColor &pen,
	const QColor &foldedPen, const QString &driverText, const QString &sep1,
	const QString &loadText, const QString &sep2, const QString &tailText,
	const QSet<int> &hiddenSides, QHash<int, QRectF> *summaryRects)
{
	const QFontMetrics fm(painter.font());
	const QString full = driverText + sep1 + loadText + sep2 + tailText;
	if (fm.horizontalAdvance(full) > area.width()) {
		painter.setPen(pen);
		painter.drawText(area, Qt::AlignLeft | Qt::AlignTop,
			elide(painter.font(), full, area.width()));
		return;
	}
	const QVector<QPair<QString, int>> parts = {
		{driverText, int(TraceGraphSide::Drivers)},
		{sep1, -1},
		{loadText, int(TraceGraphSide::Loads)},
		{sep2, -1},
		{tailText, -1},
	};
	qreal x = area.left();
	for (const QPair<QString, int> &part : parts) {
		const int width = fm.horizontalAdvance(part.first);
		// 已折起的那一侧用弱化色，让「点它会恢复」这件事看得出来。
		painter.setPen(part.second >= 0 && hiddenSides.contains(part.second)
			? foldedPen : pen);
		painter.drawText(QRectF(x, area.top(), width + 1.0, area.height()),
			Qt::AlignLeft | Qt::AlignTop, part.first);
		if (summaryRects && part.second >= 0)
			summaryRects->insert(part.second, QRectF(x, area.top(), width, fm.height()));
		x += width;
	}
}

void drawNodeCard(QPainter &painter, const TraceGraph &graph, const TraceGraphNode &node,
	const QRectF &rect, const PathColors &colors, bool root, const QFont &baseFont,
	bool arrowLeft = false, const QSet<int> &hiddenSides = QSet<int>(),
	QHash<int, QRectF> *summaryRects = nullptr)
{
	painter.save();
	painter.setRenderHint(QPainter::Antialiasing, true);
	const QColor accent = root ? colors.signal
		: (node.hop || node.crossModule ? colors.hop
			: (node.driver ? colors.driver : colors.load));
	if (!root && rect.height() < 40.0) {
		// 精简模式卡片：只留信号名，其他信息走悬停/展开。
		const QFont mono = monoFont(baseFont);
		painter.setPen(QPen(tint(accent, 0.5), 1.0));
		painter.setBrush(colors.card);
		painter.drawRoundedRect(rect, 6.0, 6.0);
		painter.setPen(Qt::NoPen);
		painter.setBrush(accent);
		painter.drawRoundedRect(QRectF(rect.left(), rect.top() + 4.0, 3.0,
			std::max(8.0, rect.height() - 8.0)), 1.5, 1.5);
		painter.setFont(mono);
		painter.setPen(colors.text);
		painter.drawText(rect.adjusted(13, 0, -22, 0), Qt::AlignLeft | Qt::AlignVCenter,
			elide(mono, node.symbol, std::max(0.0, rect.width() - 35.0)));
		painter.setFont(baseFont);
		painter.setPen(tint(accent, 0.8));
		painter.drawText(rect.adjusted(0, 0, -8, 0), Qt::AlignRight | Qt::AlignVCenter,
			arrowLeft ? QStringLiteral("←") : QStringLiteral("→"));
		painter.restore();
		return;
	}
	const QColor fill = root ? tint(colors.signal, 0.085) : colors.card;
	painter.setPen(QPen(root ? accent : tint(accent, 0.52), root ? 1.6 : 1.0));
	painter.setBrush(fill);
	painter.drawRoundedRect(rect, 8.0, 8.0);

	painter.setPen(Qt::NoPen);
	painter.setBrush(accent);
	painter.drawRoundedRect(QRectF(rect.left(), rect.top() + 8.0, 3.4,
		std::max(8.0, rect.height() - 16.0)), 1.7, 1.7);

	const QFont smallFont = [&] {
		QFont font = baseFont;
		font.setPointSizeF(std::max(7.5, baseFont.pointSizeF() - 2.0));
		return font;
	}();
	const QFont mono = monoFont(baseFont);
	painter.setFont(smallFont);
	if (root) {
		const bool compact = rect.height() < 120.0;
		QFont nameFont = baseFont;
		nameFont.setPointSizeF(std::max(10.0, baseFont.pointSizeF() + 1.5));
		nameFont.setBold(true);
		// 统计行拆成三段画：驱动/负载可点（折起该侧），分隔符与模块数不参与命中。
		const QString driverText = QStringLiteral("驱动 %1").arg(graph.driverCount);
		const QString loadText = QStringLiteral("负载 %1").arg(graph.loadCount);
		const QString tailText = QStringLiteral("模块 %1").arg(graph.moduleCount);
		const QString sep = QStringLiteral("  ·  ");
		// 精简根卡只有 220px 宽；Qt5 字体下全称放不下，用单字缩写（完整名称在页头徽标）。
		const QString shortDriver = QStringLiteral("驱%1").arg(graph.driverCount);
		const QString shortLoad = QStringLiteral("载%1").arg(graph.loadCount);
		const QString shortTail = QStringLiteral("模%1").arg(graph.moduleCount);
		const QString shortSep = QStringLiteral(" · ");
		const QString scope = node.module.isEmpty() ? QStringLiteral("当前文件") : node.module;
		if (compact) {
			if (rect.height() < 80.0) {
				// 精简模式的根卡：只留信号名与统计。
				painter.setFont(nameFont);
				painter.setPen(colors.signal);
				painter.drawText(rect.adjusted(14, 2, -10, 0),
					Qt::AlignLeft | Qt::AlignTop,
					elide(nameFont, node.symbol, rect.width() - 24));
				painter.setFont(smallFont);
				drawCountsLine(painter, rect.adjusted(14, 24, -10, 0), colors.muted, colors.muted,
					shortDriver, shortSep, shortLoad, shortSep, shortTail, hiddenSides,
					summaryRects);
				painter.restore();
				return;
			}
			painter.setFont(smallFont);
			painter.setPen(colors.muted);
			painter.drawText(rect.adjusted(14, 4, -10, 0), Qt::AlignLeft | Qt::AlignTop,
				QStringLiteral("被追踪信号"));
			painter.setFont(nameFont);
			painter.setPen(colors.signal);
			painter.drawText(rect.adjusted(14, 18, -10, 0), Qt::AlignLeft | Qt::AlignTop,
				elide(nameFont, node.symbol, rect.width() - 24));
			painter.setFont(smallFont);
			painter.setPen(colors.muted);
			painter.drawText(rect.adjusted(14, 40, -10, 0), Qt::AlignLeft | Qt::AlignTop,
				elide(smallFont, scope, rect.width() - 24));
			drawCountsLine(painter, rect.adjusted(14, 58, -10, 0), colors.text, colors.muted,
				driverText, sep, loadText, sep, tailText, hiddenSides, summaryRects);
			painter.restore();
			return;
		}
		painter.setPen(colors.muted);
		painter.drawText(rect.adjusted(16, 12, -12, 0), Qt::AlignLeft | Qt::AlignTop,
			QStringLiteral("被追踪信号"));
		nameFont.setPointSizeF(std::max(11.0, baseFont.pointSizeF() + 2.5));
		painter.setFont(nameFont);
		painter.setPen(colors.signal);
		painter.drawText(rect.adjusted(16, 30, -12, 0), Qt::AlignLeft | Qt::AlignTop,
			elide(nameFont, node.symbol, rect.width() - 30));
		painter.setFont(mono);
		painter.setPen(colors.text);
		painter.drawText(rect.adjusted(16, 56, -12, 0), Qt::AlignLeft | Qt::AlignTop,
			elide(mono, scope, rect.width() - 30));
		painter.setPen(colors.muted);
		painter.drawText(rect.adjusted(16, 74, -12, 0), Qt::AlignLeft | Qt::AlignTop,
			elide(smallFont, node.detail, rect.width() - 30));
		drawCountsLine(painter, rect.adjusted(16, 98, -12, 0), colors.text, colors.muted,
			driverText, sep, loadText, sep, tailText, hiddenSides, summaryRects);
		painter.setPen(colors.muted);
		painter.drawText(rect.adjusted(16, 118, -12, 0), Qt::AlignLeft | Qt::AlignTop,
			elide(smallFont, QStringLiteral("点击节点跳源码"), rect.width() - 30));
		painter.restore();
		return;
	}

	QString tag = nodeAccentTag(node);
	if (tag.isEmpty())
		tag = QStringLiteral("位置");
	QFont tagFont = smallFont;
	tagFont.setBold(true);
	painter.setFont(tagFont);
	const int tagWidth = QFontMetrics(tagFont).horizontalAdvance(tag) + 12;
	const QRectF tagRect(rect.left() + 12, rect.top() + 8, tagWidth, 18);
	painter.setPen(Qt::NoPen);
	painter.setBrush(tint(accent, 0.13));
	painter.drawRoundedRect(tagRect, 4.0, 4.0);
	painter.setPen(accent);
	painter.drawText(tagRect, Qt::AlignCenter, tag);

	painter.setFont(smallFont);
	painter.setPen(colors.muted);
	painter.drawText(rect.adjusted(12, 8, -10, 0), Qt::AlignRight | Qt::AlignTop,
		shortLocation(node));

	painter.setFont(mono);
	painter.setPen(colors.text);
	const qreal textLeft = rect.left() + 13;
	const qreal textWidth = rect.width() - 24;
	painter.drawText(QRectF(textLeft, rect.top() + 33, textWidth, 18),
		Qt::AlignLeft | Qt::AlignVCenter, elide(mono, node.detail, textWidth));
	QString second;
	if (node.unresolved)
		second = QStringLiteral("未找到下一层");
	else if (node.crossModule && !node.relatedModule.isEmpty())
		second = QStringLiteral("→ %1.%2").arg(node.relatedModule,
			node.relatedSignal.isEmpty() ? QStringLiteral("…") : node.relatedSignal);
	else if (!node.relatedSignal.isEmpty()) {
		second = (node.driver && !node.crossModule && !node.hop)
			? QStringLiteral("源 %1").arg(node.relatedSignal)
			: QStringLiteral("→ %1").arg(node.relatedSignal);
	}
	else if (!node.module.isEmpty())
		second = QStringLiteral("模块 %1").arg(node.module);
	painter.setFont(smallFont);
	painter.setPen(node.unresolved || node.depthLimited ? colors.muted : accent);
	painter.drawText(QRectF(textLeft, rect.top() + 52, textWidth, 16),
		Qt::AlignLeft | Qt::AlignVCenter, elide(smallFont, second, textWidth));
	painter.restore();
}

} // namespace

// 模块框头的路由多选弹层：勾选立即生效，弹层保持打开，点击外部/Esc 关闭。
class RoutePopup : public QFrame {
public:
	explicit RoutePopup(QWidget *parent) : QFrame(parent, Qt::Popup)
	{
		setObjectName(QStringLiteral("signalPathRoutePopup"));
		setFrameShape(QFrame::NoFrame);
		auto *outer = new QVBoxLayout(this);
		outer->setContentsMargins(8, 7, 8, 7);
		outer->setSpacing(3);
		m_head = new QLabel(this);
		QFont headFont = m_head->font();
		headFont.setBold(true);
		m_head->setFont(headFont);
		outer->addWidget(m_head);
		m_scroll = new QScrollArea(this);
		m_scroll->setObjectName(QStringLiteral("signalPathRouteScroll"));
		m_scroll->setFrameShape(QFrame::NoFrame);
		m_scroll->setWidgetResizable(true);
		m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		m_items = new QWidget(this);
		m_itemsLayout = new QVBoxLayout(m_items);
		m_itemsLayout->setContentsMargins(0, 0, 0, 0);
		m_itemsLayout->setSpacing(1);
		m_scroll->setWidget(m_items);
		outer->addWidget(m_scroll);
		m_foot = new QLabel(this);
		QFont footFont = m_foot->font();
		footFont.setPointSizeF(std::max(7.0, footFont.pointSizeF() - 1.0));
		m_foot->setFont(footFont);
		outer->addWidget(m_foot);
	}

	void openAt(const QPoint &chipGlobal, const QString &title, const PathColors &colors,
		const QString &footer, const QVector<QPair<int, QString>> &items,
		const QSet<int> &checked, const std::function<void(int, bool)> &onToggle)
	{
		setStyleSheet(QStringLiteral(
			"QFrame#signalPathRoutePopup { background: %1; border: 1px solid %2;"
			" border-radius: 8px; }"
			"QLabel { color: %3; }"
			"QCheckBox { color: %4; padding: 2px 6px; spacing: 7px; }"
			"QScrollArea { background: transparent; }"
			"QScrollArea > QWidget > QWidget { background: transparent; }")
			.arg(colors.card.name(), colors.border.name(), colors.muted.name(),
				colors.text.name()));
		m_head->setText(title);
		m_foot->setText(footer);
		while (QLayoutItem *item = m_itemsLayout->takeAt(0)) {
			if (QWidget *widget = item->widget())
				widget->deleteLater();
			delete item;
		}
		int widest = 0;
		const QFontMetrics metrics(m_items->font());
		for (const auto &entry : items) {
			auto *box = new QCheckBox(entry.second, m_items);
			box->setChecked(checked.contains(entry.first));
			const int id = entry.first;
			connect(box, &QCheckBox::toggled, this, [onToggle, id](bool on) {
				if (onToggle)
					onToggle(id, on);
			});
			m_itemsLayout->addWidget(box);
			widest = std::max(widest, metrics.horizontalAdvance(entry.second) + 44);
		}
		const int itemHeight = 25;
		const int listHeight = std::min(340,
			std::max(itemHeight, int(items.size()) * itemHeight));
		m_scroll->setFixedSize(std::clamp(widest, 220, 380), listHeight);
		m_foot->setVisible(!footer.isEmpty());
		adjustSize();
		move(clamped(chipGlobal));
		show();
		raise();
	}

	void moveToAnchor(const QPoint &chipGlobal)
	{
		adjustSize();
		move(clamped(chipGlobal));
	}

private:
	QPoint clamped(const QPoint &chipGlobal) const
	{
		const QScreen *screen = QGuiApplication::screenAt(chipGlobal);
		const QRect available = screen ? screen->availableGeometry()
			: QRect(chipGlobal, size());
		QPoint pos = chipGlobal + QPoint(0, 4);
		pos.setX(std::clamp(pos.x(), available.left(),
			std::max(available.left(), available.right() - width() + 1)));
		pos.setY(std::clamp(pos.y(), available.top(),
			std::max(available.top(), available.bottom() - height() + 1)));
		return pos;
	}

	QLabel *m_head = nullptr;
	QScrollArea *m_scroll = nullptr;
	QWidget *m_items = nullptr;
	QVBoxLayout *m_itemsLayout = nullptr;
	QLabel *m_foot = nullptr;
};

// ---------------------------------------------------------------------------
// A：分层路径图
// ---------------------------------------------------------------------------
class TracePathCanvas : public QWidget {
public:
	struct Cluster {
		QRectF rect;
		QString title;
		QString key;
		TraceGraphSide side = TraceGraphSide::Signal;
	};

	struct Frame {
		QRectF rect;
		QString key;
		QString title;
		TraceGraphSide side = TraceGraphSide::Loads;
		int depth = 0;
		QVector<int> nodes;
		bool collapsed = false;
		// 标题已经是“驱动侧/负载侧”时不再追加侧别，避免变成“负载侧 · 负载侧”。
		bool sideTitle = false;
		// 整侧都折起时只画一个 ＋，这一侧的框头条不再出现。
		bool sideHidden = false;
	};

	struct RouteGroup {
		int parent = -1;
		QString frameKey;
		QString clusterKey;
		QString title;
		QVector<int> all;
		QVector<int> shown;
		QRectF chip;
	};

	struct RowLabel {
		QRectF rect;
		QString text;
	};

	explicit TracePathCanvas(QWidget *parent = nullptr) : QWidget(parent)
	{
		setMouseTracking(true);
		setObjectName(QStringLiteral("signalPathCanvasPath"));
		setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	}

	void setGraph(const TraceGraph &graph, const PathColors &colors)
	{
		m_graph = graph;
		m_colors = colors;
		m_routeSelection.clear();
		m_collapsedFrames.clear();
		m_hiddenSides.clear();
		m_pendingCollapseSide = TraceGraphSide::Signal;
		m_openRouteKey.clear();
		if (m_routePopup)
			m_routePopup->hide();
		rebuildLayout();
		update();
	}

	void setCompact(bool compact)
	{
		if (m_compact == compact)
			return;
		m_compact = compact;
		m_openRouteKey.clear();
		if (m_routePopup)
			m_routePopup->hide();
		rebuildLayout();
		update();
	}

	bool compact() const { return m_compact; }

	/// 单侧聚焦：精简模式折起该侧全部模块框，完整方块图直接隐去该侧；Signal 表示不预置。
	void setInitialCollapseSide(TraceGraphSide side)
	{
		m_pendingCollapseSide = side;
		rebuildLayout();
		update();
	}

	/// 视口宽度变化时重排；返回折行行数是否变化（变化时窗口会重新适应窗口）。
	bool setViewportWidth(int width)
	{
		if (width <= 0 || width == m_viewportWidth)
			return false;
		const int before = m_foldRowCount;
		m_viewportWidth = width;
		rebuildLayout();
		update();
		return m_foldRowCount != before;
	}

	int foldRowCount() const { return m_foldRowCount; }

	void setColors(const PathColors &colors)
	{
		m_colors = colors;
		update();
	}

	void setZoom(qreal zoom)
	{
		const qreal next = std::clamp(zoom, 0.25, 2.4);
		if (qFuzzyCompare(next, m_zoom))
			return;
		m_zoom = next;
		resize(sizeHint());
		update();
	}

	qreal zoom() const { return m_zoom; }

	/// 以 widgetPos 下的逻辑点为中心缩放；空视口滚轮转发也走这里。
	void zoomAt(const QPointF &widgetPos, qreal factor)
	{
		const qreal next = std::clamp(m_zoom * factor, 0.25, 2.4);
		if (qFuzzyCompare(next, m_zoom))
			return;
		QScrollArea *area = scrollArea();
		const int oldH = area ? area->horizontalScrollBar()->value() : 0;
		const int oldV = area ? area->verticalScrollBar()->value() : 0;
		const QPointF viewportPos = widgetPos - QPointF(oldH, oldV);
		const QPointF logical = widgetPos / m_zoom;
		m_zoom = next;
		resize(sizeHint());
		if (area) {
			area->horizontalScrollBar()->setValue(
				qRound(logical.x() * m_zoom - viewportPos.x()));
			area->verticalScrollBar()->setValue(
				qRound(logical.y() * m_zoom - viewportPos.y()));
		}
		if (m_hoverNode >= 0) {
			m_hoverNode = -1;
			if (hoverCleared)
				hoverCleared();
		}
		update();
	}

	void fitToViewport(const QSize &viewport)
	{
		if (m_content.width() <= 1.0 || m_content.height() <= 1.0 || viewport.isEmpty())
			return;
		const qreal zx = (viewport.width() - 26.0) / m_content.width();
		const qreal zy = (viewport.height() - 26.0) / m_content.height();
		m_zoom = std::clamp(std::min(zx, zy), 0.3, 1.35);
		resize(sizeHint());
		if (QScrollArea *area = scrollArea()) {
			area->horizontalScrollBar()->setValue(
				std::max(0, (width() - viewport.width()) / 2));
			area->verticalScrollBar()->setValue(
				std::max(0, (height() - viewport.height()) / 2));
		}
		update();
	}

	QImage renderImage(qreal scale = 2.0) const
	{
		if (m_content.width() <= 0 || m_content.height() <= 0)
			return {};
		const qreal maxDimension = std::max(m_content.width(), m_content.height());
		const qreal pixelLimit = std::sqrt(60000000.0
			/ (m_content.width() * m_content.height()));
		scale = std::max(0.25, std::min({scale, 12000.0 / maxDimension, pixelLimit}));
		const int width = std::max(1, qRound(m_content.width() * scale));
		const int height = std::max(1, qRound(m_content.height() * scale));
		QImage image(width, height, QImage::Format_ARGB32_Premultiplied);
		image.fill(m_colors.background);
		QPainter painter(&image);
		painter.setRenderHint(QPainter::Antialiasing, true);
		painter.scale(scale, scale);
		painter.translate(-m_content.topLeft());
		paintContent(painter);
		return image;
	}

	QPoint nodeCenter(int nodeId) const
	{
		if (!m_rects.contains(nodeId))
			return QPoint(-1, -1);
		const QPointF center = m_rects.value(nodeId).center() - m_content.topLeft();
		return QPoint(qRound(center.x() * m_zoom), qRound(center.y() * m_zoom));
	}

	QPoint sideChipCenter(TraceGraphSide side) const
	{
		const QRectF chip = m_sideChips.value(int(side));
		if (chip.isNull() || m_zoom <= 0.0)
			return QPoint(-1, -1);
		const QPointF center = chip.center() - m_content.topLeft();
		return QPoint(qRound(center.x() * m_zoom), qRound(center.y() * m_zoom));
	}

	int visibleNodeCount() const { return m_rects.size(); }

	/// 页头徽标与根卡统计行共用：折起/恢复整侧，与根卡旁那个 ＋ 是同一份状态。
	void setSideHidden(TraceGraphSide side, bool hidden)
	{
		const int raw = int(side);
		if (hidden) {
			if (m_hiddenSides.contains(raw))
				return;
			m_hiddenSides.insert(raw);
		} else {
			if (!m_hiddenSides.remove(raw))
				return;
			for (const Frame &frame : m_frames) {
				if (int(frame.side) == raw)
					m_collapsedFrames.remove(frame.key);
			}
		}
		const int rowsBefore = m_foldRowCount;
		rebuildLayout();
		update();
		if (sidesChanged)
			sidesChanged();
		// 折行方案变了（例如折起一侧后另一侧改用整幅宽度，两行并成一列）时，
		// 沿用旧的缩放会横向溢出、冒出滚动条；交给窗口重新适应一次。
		if (layoutPlanChanged && m_compact && m_foldRowCount != rowsBefore)
			layoutPlanChanged();
	}

	bool isSideHidden(TraceGraphSide side) const { return m_hiddenSides.contains(int(side)); }

	/// 根卡统计行里可点段的中心（测试用）；该段没画出来时返回 (-1,-1)。
	QPoint summaryCenter(TraceGraphSide side) const
	{
		const QRectF run = m_summaryRects.value(int(side));
		if (run.isNull() || m_zoom <= 0.0)
			return QPoint(-1, -1);
		const QPointF center = run.center() - m_content.topLeft();
		return QPoint(qRound(center.x() * m_zoom), qRound(center.y() * m_zoom));
	}

	QStringList rowLabels() const
	{
		QStringList result;
		for (const RowLabel &label : m_rowLabels)
			result << label.text;
		result.sort();
		return result;
	}

	QStringList routeSummaries() const
	{
		QStringList result;
		for (auto it = m_routeGroups.begin(); it != m_routeGroups.end(); ++it) {
			QString title = it.value().title;
			for (const Frame &frame : m_frames) {
				if (frame.key == it.value().frameKey) {
					title = frame.title;
					break;
				}
			}
			result << QStringLiteral("%1 %2/%3").arg(title)
				.arg(it.value().shown.size()).arg(it.value().all.size());
		}
		result.sort();
		return result;
	}

	std::function<void(const TraceGraphNode &)> nodeActivated;
	std::function<void(int nodeId, const QPoint &globalPos)> nodeHovered;
	std::function<void()> hoverCleared;
	/// 整侧折起状态被画布自己改掉时（点 ＋ 或点统计行）通知窗口刷新页头徽标。
	std::function<void()> sidesChanged;
	/// 折起导致折行方案变化时通知窗口重新适应窗口（与视口缩放同一规则）。
	std::function<void()> layoutPlanChanged;

	QSize sizeHint() const override
	{
		return QSize(std::max(1, qRound(m_content.width() * m_zoom)),
			std::max(1, qRound(m_content.height() * m_zoom)));
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		painter.fillRect(rect(), m_colors.background);
		painter.setRenderHint(QPainter::Antialiasing, true);
		painter.scale(m_zoom, m_zoom);
		painter.translate(-m_content.topLeft());
		paintContent(painter);
	}

	void mousePressEvent(QMouseEvent *event) override
	{
		if (event->button() != Qt::LeftButton) {
			QWidget::mousePressEvent(event);
			return;
		}
		const QString chip = chipAt(event->pos());
		if (!chip.isEmpty()) {
			openRoutePopup(chip);
			return;
		}
		if (m_compact) {
			const QString fold = foldAt(event->pos());
			if (!fold.isEmpty()) {
				if (m_collapsedFrames.contains(fold))
					m_collapsedFrames.remove(fold);
				else
					m_collapsedFrames.insert(fold);
				rebuildLayout();
				update();
				return;
			}
		}
		const int chipSide = sideChipAt(event->pos());
		if (chipSide != -2) {
			setSideHidden(static_cast<TraceGraphSide>(chipSide), false);
			return;
		}
		// 根卡统计行上的「驱动 N」「负载 N」：点一下折起该侧，再点恢复（与 ＋ 同一状态）。
		const int textSide = summarySideAt(event->pos());
		if (textSide != -2) {
			setSideHidden(static_cast<TraceGraphSide>(textSide),
				!m_hiddenSides.contains(textSide));
			return;
		}
		m_pressedNode = nodeAt(event->pos());
		m_dragged = false;
		m_pressPos = event->pos();
		m_pressH = 0;
		m_pressV = 0;
		if (QScrollArea *area = scrollArea()) {
			m_pressH = area->horizontalScrollBar()->value();
			m_pressV = area->verticalScrollBar()->value();
		}
		if (m_pressedNode < 0)
			setCursor(Qt::ClosedHandCursor);
		if (m_hoverNode >= 0) {
			m_hoverNode = -1;
			if (hoverCleared)
				hoverCleared();
		}
	}

	void mouseMoveEvent(QMouseEvent *event) override
	{
		if (event->buttons() & Qt::LeftButton) {
			if (m_pressedNode >= 0) {
				if ((event->pos() - m_pressPos).manhattanLength() > 3)
					m_dragged = true;
				return;
			}
			if ((event->pos() - m_pressPos).manhattanLength() > 3)
				m_dragged = true;
			if (QScrollArea *area = scrollArea()) {
				const QPoint delta = event->pos() - m_pressPos;
				area->horizontalScrollBar()->setValue(m_pressH - delta.x());
				area->verticalScrollBar()->setValue(m_pressV - delta.y());
			}
			return;
		}
		const int hovered = nodeAt(event->pos());
		setCursor(hovered >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
		if (hovered != m_hoverNode) {
			m_hoverNode = hovered;
			if (hovered >= 0) {
				if (nodeHovered)
					nodeHovered(hovered, event->globalPos());
			} else if (hoverCleared) {
				hoverCleared();
			}
		}
	}

	void leaveEvent(QEvent *event) override
	{
		if (m_hoverNode >= 0) {
			m_hoverNode = -1;
			if (hoverCleared)
				hoverCleared();
		}
		QWidget::leaveEvent(event);
	}

	void mouseReleaseEvent(QMouseEvent *event) override
	{
		if (event->button() != Qt::LeftButton) {
			QWidget::mouseReleaseEvent(event);
			return;
		}
		setCursor(Qt::ArrowCursor);
		const int nodeId = m_pressedNode;
		m_pressedNode = -1;
		if (m_dragged)
			return;
		if (nodeId >= 0 && nodeId < m_graph.nodes.size() && nodeActivated)
			nodeActivated(m_graph.nodes.at(nodeId));
	}

	void wheelEvent(QWheelEvent *event) override
	{
		if (event->angleDelta().y() == 0)
			return;
		const qreal factor = event->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		zoomAt(event->position(), factor);
#else
		zoomAt(event->posF(), factor);
#endif
	}

private:
	QScrollArea *scrollArea() const
	{
		QWidget *viewport = parentWidget();
		return viewport ? qobject_cast<QScrollArea *>(viewport->parentWidget()) : nullptr;
	}

	qreal cardHeight(const TraceGraphNode &node) const
	{
		if (m_compact)
			return node.id == 0 ? 48.0 : 30.0;
		return node.side == TraceGraphSide::Signal ? 140.0 : 78.0;
	}

	qreal cardWidth(const TraceGraphNode &node) const
	{
		if (m_compact)
			return node.id == 0 ? 220.0 : 170.0;
		Q_UNUSED(node);
		return 300.0;
	}

	// 卡内箭头指向信号在本行的下一步：负载侧右行为正向，驱动侧向左为正向。
	bool cardAdvancesRight(const TraceGraphNode &node) const
	{
		if (!m_foldedNodes.contains(node.id))
			return true;
		const bool even = m_foldRow.value(node.id) % 2 == 0;
		return node.side == TraceGraphSide::Drivers ? !even : even;
	}

	qreal depthPitch() const { return m_compact ? 210.0 : 360.0; }
	qreal rowGap() const { return m_compact ? 14.0 : 22.0; }

	static QString moduleTitle(const TraceGraphNode &node)
	{
		return node.module.isEmpty() ? QFileInfo(node.file).fileName() : node.module;
	}

	QString frameKeyOf(const TraceGraphNode &node) const
	{
		return QString::number(int(node.side)) + QChar(0x1f) + moduleTitle(node)
			+ QChar(0x1f) + QString::number(node.depth);
	}

	QString clusterKeyOf(const TraceGraphNode &node) const
	{
		return QString::number(int(node.side)) + QChar(0x1f) + moduleTitle(node)
			+ QChar(0x1f) + node.file;
	}

	QString routeKeyOf(int parent, const TraceGraphNode &child) const
	{
		return frameKeyOf(child) + QChar(0x1f) + QString::number(parent);
	}

	void collectChildren()
	{
		m_allChildren.clear();
		for (const TraceGraphNode &node : m_graph.nodes) {
			if (node.parent >= 0)
				m_allChildren[node.parent].append(node.id);
		}
		m_visibleChildren.clear();
		m_routeGroups.clear();
		for (auto it = m_allChildren.begin(); it != m_allChildren.end(); ++it) {
			QVector<int> sorted = it.value();
			std::sort(sorted.begin(), sorted.end(), [this](int a, int b) {
				const TraceGraphNode &na = m_graph.nodes.at(a);
				const TraceGraphNode &nb = m_graph.nodes.at(b);
				if (na.depth != nb.depth)
					return na.depth < nb.depth;
				if (na.file != nb.file)
					return na.file < nb.file;
				return na.line < nb.line;
			});
			// 同模块同级的兄弟节点按框分组，框头 X/N 选路，未选中的连同子树不画。
			// 默认只选第一路，保证链仍然连通；至少保留一路，避免整框消失后无法再打开选择器。
			// 精简框与完整方块图共用这套选择：完整模式不再用“+N 分支”另开一套口径。
			QVector<QString> order;
			QHash<QString, QVector<int>> groups;
			for (int id : sorted) {
				const QString key = frameKeyOf(m_graph.nodes.at(id));
				if (!groups.contains(key))
					order.append(key);
				groups[key].append(id);
			}
			QVector<int> visible;
			for (const QString &key : order) {
				const QVector<int> group = groups.value(key);
				if (group.size() < 2) {
					visible += group;
					continue;
				}
				const QString routeKey = key + QChar(0x1f) + QString::number(it.key());
				const QSet<int> selected = m_routeSelection.value(routeKey);
				QSet<int> valid;
				for (int id : group) {
					if (selected.contains(id))
						valid.insert(id);
				}
				if (valid.isEmpty())
					valid.insert(group.first());
				m_routeSelection.insert(routeKey, valid);
				QVector<int> shown;
				for (int id : group) {
					if (valid.contains(id))
						shown.append(id);
				}
				visible += shown;
				const TraceGraphNode &first = m_graph.nodes.at(group.first());
				const QString title = moduleTitle(first) == moduleTitle(m_graph.nodes.at(0))
					? (first.side == TraceGraphSide::Drivers
						? QStringLiteral("驱动侧") : QStringLiteral("负载侧"))
					: moduleTitle(first);
				m_routeGroups.insert(routeKey, RouteGroup{it.key(), key,
					clusterKeyOf(first), title, group, shown, QRectF()});
			}
			m_visibleChildren.insert(it.key(), visible);
		}
	}

	void rebuildLayout()
	{
		m_rects.clear();
		m_clusters.clear();
		m_content = QRectF();
		if (m_graph.nodes.isEmpty())
			return;
		// 完整方块图没有模块框折叠按钮，单侧聚焦等价于整侧隐藏；精简模式由框折叠表达。
		if (!m_compact && m_pendingCollapseSide != TraceGraphSide::Signal) {
			m_hiddenSides.clear();
			m_hiddenSides.insert(int(m_pendingCollapseSide));
			m_pendingCollapseSide = TraceGraphSide::Signal;
		}
		collectChildren();

		QSet<int> visibleIds;
		visibleIds.insert(0);
		std::function<void(int)> collectVisible = [&](int id) {
			for (int child : m_visibleChildren.value(id)) {
				if (visibleIds.contains(child))
					continue;
				if (!m_compact && m_hiddenSides.contains(int(m_graph.nodes.at(child).side)))
					continue;
				visibleIds.insert(child);
				collectVisible(child);
			}
		};
		collectVisible(0);

		QHash<int, qreal> centerY;
		const qreal gap = rowGap();
		std::function<void(int, qreal &)> place = [&](int id, qreal &cursor) {
			const TraceGraphNode &node = m_graph.nodes.at(id);
			const QVector<int> children = m_visibleChildren.value(id);
			if (children.isEmpty()) {
				centerY.insert(id, cursor + cardHeight(node) / 2.0);
				cursor += cardHeight(node) + gap;
				return;
			}
			QVector<qreal> childCenters;
			for (int child : children) {
				place(child, cursor);
				childCenters.append(centerY.value(child));
			}
			centerY.insert(id, (childCenters.first() + childCenters.last()) / 2.0);
		};

		for (TraceGraphSide side : {TraceGraphSide::Drivers, TraceGraphSide::Loads}) {
			qreal cursor = 0.0;
			QVector<int> roots;
			for (int child : m_visibleChildren.value(0)) {
				if (m_graph.nodes.at(child).side == side)
					roots.append(child);
			}
			qreal first = 0.0;
			qreal last = 0.0;
			for (int i = 0; i < roots.size(); ++i) {
				place(roots.at(i), cursor);
				if (i == 0)
					first = centerY.value(roots.at(i));
				last = centerY.value(roots.at(i));
			}
			const qreal shift = roots.isEmpty() ? 0.0 : -(first + last) / 2.0;
			for (const TraceGraphNode &node : m_graph.nodes) {
				if (node.side != side || node.id == 0)
					continue;
				centerY[node.id] = centerY.value(node.id) + shift;
			}
		}
		centerY.insert(0, 0.0);

		// Z 折行：只在精简模式、单侧自然宽度超出可用宽度时启用；按深度分列、行向交替，
		// 折点落在模块框边界，两侧各自折，不跨根卡。行数不设上限，高度用完由滚动条承接。
		m_rowLabels.clear();
		m_foldRowCount = 0;
		m_foldedNodes.clear();
		m_foldRow.clear();
		if (m_compact && m_viewportWidth > 0) {
			constexpr qreal compactCardH = 30.0;
			constexpr qreal compactCardW = 170.0;
			const qreal rootHalf = cardWidth(m_graph.nodes.at(0)) / 2.0;
			// 另一侧有内容时各占半幅；另一侧整侧折起（或本来就没有节点）时，根卡会贴到画布左缘，
			// 这一侧就该用整幅宽度折行——否则拐弯点仍按半幅提前，右侧留出一条空白带。
			auto sideSpaceFor = [&](TraceGraphSide side) {
				const bool otherHidden = m_hiddenSides.contains(
					int(side == TraceGraphSide::Drivers ? TraceGraphSide::Loads
						: TraceGraphSide::Drivers));
				bool otherHasNodes = false;
				for (const TraceGraphNode &candidate : m_graph.nodes) {
					if (candidate.id != 0 && candidate.side
						== (side == TraceGraphSide::Drivers ? TraceGraphSide::Loads
							: TraceGraphSide::Drivers)) {
						otherHasNodes = true;
						break;
					}
				}
				const bool shared = !otherHidden && otherHasNodes;
				return shared ? m_viewportWidth / 2.0 - rootHalf - 26.0
					: m_viewportWidth - rootHalf - 72.0;
			};
			for (TraceGraphSide side : {TraceGraphSide::Drivers, TraceGraphSide::Loads}) {
				const qreal sideSpace = sideSpaceFor(side);
				const int columns = std::max(1, int(sideSpace / depthPitch()));
				QMap<int, QVector<int>> byDepth;
				int maxDepth = 0;
				for (int id : visibleIds) {
					if (id == 0)
						continue;
					const TraceGraphNode &node = m_graph.nodes.at(id);
					if (node.side != side)
						continue;
					byDepth[node.depth].append(id);
					maxDepth = std::max(maxDepth, node.depth);
				}
				if (maxDepth < 2 || maxDepth <= columns)
					continue;
				const qreal sign = side == TraceGraphSide::Drivers ? -1.0 : 1.0;
				const int rows = (maxDepth + columns - 1) / columns;

				QHash<int, qreal> depthHeight;
				for (auto it = byDepth.begin(); it != byDepth.end(); ++it) {
					QMap<QString, int> counts;
					for (int id : it.value())
						++counts[moduleTitle(m_graph.nodes.at(id))];
					qreal height = 0.0;
					for (auto c = counts.begin(); c != counts.end(); ++c) {
						height += 24.0 + c.value() * compactCardH
							+ (c.value() - 1) * rowGap() + 9.0 + 10.0;
					}
					depthHeight.insert(it.key(), std::max(30.0, height - 10.0));
				}
				QVector<qreal> rowHeight(rows, 30.0);
				for (auto it = byDepth.begin(); it != byDepth.end(); ++it) {
					const int row = (it.key() - 1) / columns;
					rowHeight[row] = std::max(rowHeight[row], depthHeight.value(it.key()));
				}
				QVector<qreal> rowTop(rows, 0.0);
				rowTop[0] = -rowHeight[0] / 2.0;
				for (int r = 1; r < rows; ++r)
					rowTop[r] = rowTop[r - 1] + rowHeight[r - 1] + 40.0;

				for (auto it = byDepth.begin(); it != byDepth.end(); ++it) {
					const int depth = it.key();
					const int row = (depth - 1) / columns;
					const int pos = (depth - 1) % columns;
					const int col = (row % 2 == 0) ? pos : (columns - 1 - pos);
					const qreal centerX = sign * depthPitch() * (col + 1);
					QMap<QString, QVector<int>> groups;
					for (int id : it.value())
						groups[moduleTitle(m_graph.nodes.at(id))].append(id);
					qreal y = rowTop[row];
					for (auto g = groups.begin(); g != groups.end(); ++g) {
						QVector<int> ids = g.value();
						std::sort(ids.begin(), ids.end());
						for (int k = 0; k < ids.size(); ++k) {
							const qreal centerYNode = y + 24.0 + k * (compactCardH + rowGap())
								+ compactCardH / 2.0;
							m_rects.insert(ids.at(k),
								QRectF(centerX - compactCardW / 2.0,
									centerYNode - compactCardH / 2.0,
									compactCardW, compactCardH));
							m_foldedNodes.insert(ids.at(k));
							m_foldRow.insert(ids.at(k), row);
						}
						y += 24.0 + ids.size() * compactCardH
							+ (ids.size() - 1) * rowGap() + 9.0 + 10.0;
					}
				}

				for (int r = 0; r < rows; ++r) {
					const bool forward = (r % 2 == 0);
					const int startCol = forward ? 0 : (columns - 1);
					const qreal x = sign * depthPitch() * (startCol + 1);
					// 行首箭头表示信号在本行的推进方向：负载侧向右为正向，驱动侧向左为正向。
					const bool advancesRight = side == TraceGraphSide::Loads ? forward : !forward;
					RowLabel label;
					label.text = QStringLiteral("行 %1 %2").arg(r + 1)
						.arg(advancesRight ? QStringLiteral("→") : QStringLiteral("←"));
					label.rect = QRectF(x - 80.0, rowTop[r] - 20.0, 160.0, 14.0);
					m_rowLabels.append(label);
				}
				m_foldRowCount = std::max(m_foldRowCount, rows);
			}
		}

		for (const TraceGraphNode &node : m_graph.nodes) {
			if (!visibleIds.contains(node.id))
				continue;
			if (m_rects.contains(node.id))
				continue; // 折行侧已按行/列摆好
			const qreal width = cardWidth(node);
			const qreal height = cardHeight(node);
			qreal centerX = 0.0;
			if (node.side == TraceGraphSide::Drivers)
				centerX = -depthPitch() * std::max(1, node.depth);
			else if (node.side == TraceGraphSide::Loads)
				centerX = depthPitch() * std::max(1, node.depth);
			m_rects.insert(node.id, QRectF(centerX - width / 2.0,
				centerY.value(node.id) - height / 2.0, width, height));
		}

		m_frames.clear();
		m_chipRects.clear();
		m_foldRects.clear();
		m_sideChips.clear();
		m_collapsedNodes.clear();
		if (m_compact) {
			// 精简模式：同侧、同模块、同级的节点合成一个模块框，框头可折叠、可按路由筛选。
			// 与根卡同模块时省掉模块名（“驱动侧 · 1”），Qt5 窄框头也放得下。
			const QString rootModule = moduleTitle(m_graph.nodes.at(0));
			QHash<QString, int> frameIndex;
			for (const TraceGraphNode &node : m_graph.nodes) {
				if (node.id == 0 || !visibleIds.contains(node.id))
					continue;
				const QString key = frameKeyOf(node);
				int index = frameIndex.value(key, -1);
				if (index < 0) {
					Frame frame;
					frame.key = key;
					frame.sideTitle = moduleTitle(node) == rootModule;
					frame.title = frame.sideTitle
						? (node.side == TraceGraphSide::Drivers
							? QStringLiteral("驱动侧") : QStringLiteral("负载侧"))
						: moduleTitle(node);
					frame.side = node.side;
					frame.depth = node.depth;
					index = m_frames.size();
					m_frames.append(frame);
					frameIndex.insert(key, index);
				}
				Frame &frame = m_frames[index];
				frame.nodes.append(node.id);
				const QRectF rect = m_rects.value(node.id);
				frame.rect = frame.rect.isNull() ? rect : frame.rect.united(rect);
			}

			QHash<QString, int> frameTitleCounts;
			for (const Frame &frame : m_frames)
				++frameTitleCounts[frame.title];
			for (Frame &frame : m_frames) {
				if (!frame.sideTitle && frameTitleCounts.value(frame.title) > 1) {
					frame.title += frame.side == TraceGraphSide::Drivers
						? QStringLiteral(" · 驱动侧") : QStringLiteral(" · 负载侧");
				}
			}

			QFont chipFont = font();
			chipFont.setPointSizeF(std::max(7.5, font().pointSizeF() - 2.5));
			const QFontMetrics chipMetrics(chipFont);

			for (Frame &frame : m_frames) {
				const QRectF cards = frame.rect;
				frame.rect = cards.adjusted(-11, -24, 11, 9);
				// 从单侧追踪结果打开时，先把另一侧整侧折起；用户点 ＋ 后可自行展开。
				// 与完整模式的整侧隐藏共用 m_hiddenSides，切换画法后聚焦状态不丢。
				if (m_pendingCollapseSide != TraceGraphSide::Signal
					&& frame.side == m_pendingCollapseSide)
					m_collapsedFrames.insert(frame.key);
				if (m_hiddenSides.contains(int(frame.side)))
					m_collapsedFrames.insert(frame.key);
				frame.collapsed = m_collapsedFrames.contains(frame.key);
				if (frame.collapsed) {
					const qreal strip = 30.0;
					frame.rect = QRectF(frame.rect.left(), cards.center().y() - strip / 2.0,
						frame.rect.width(), strip);
					for (int id : frame.nodes) {
						m_rects.remove(id);
						m_collapsedNodes.insert(id);
					}
				}
				m_foldRects.insert(frame.key,
					QRectF(frame.rect.right() - 24, frame.rect.top() + 3, 17, 17));
				QVector<QString> keys;
				for (auto it = m_routeGroups.begin(); it != m_routeGroups.end(); ++it) {
					if (it.value().frameKey == frame.key)
						keys.append(it.key());
				}
				std::sort(keys.begin(), keys.end(), [this](const QString &a, const QString &b) {
					return m_routeGroups.value(a).parent < m_routeGroups.value(b).parent;
				});
				qreal right = frame.rect.right() - 28.0;
				for (const QString &key : keys) {
					const RouteGroup &group = m_routeGroups.value(key);
					const QString text = QStringLiteral("%1/%2").arg(group.shown.size())
						.arg(group.all.size());
					const qreal chipWidth = chipMetrics.horizontalAdvance(text) + 20.0;
					const QRectF chip(right - chipWidth, frame.rect.top() + 3, chipWidth, 17);
					m_routeGroups[key].chip = chip;
					m_chipRects.insert(key, chip);
					right -= chipWidth + 4.0;
				}
			}

			// 一整侧全部折起时，该侧不再留框头条和文字，只在根卡旁留一个 ＋。
			QHash<int, int> sideTotal;
			QHash<int, int> sideCollapsed;
			for (const Frame &frame : m_frames) {
				++sideTotal[int(frame.side)];
				if (frame.collapsed)
					++sideCollapsed[int(frame.side)];
			}
			const QRectF rootRect = m_rects.value(0);
			for (auto it = sideTotal.begin(); it != sideTotal.end(); ++it) {
				const TraceGraphSide side = TraceGraphSide(it.key());
				if (sideCollapsed.value(it.key()) != it.value()) {
					m_hiddenSides.remove(it.key());
					continue;
				}
				m_hiddenSides.insert(it.key());
				QSet<QString> hidden;
				for (Frame &frame : m_frames) {
					if (frame.side != side)
						continue;
					frame.sideHidden = true;
					hidden.insert(frame.key);
					m_foldRects.remove(frame.key);
				}
				for (auto group = m_routeGroups.begin(); group != m_routeGroups.end(); ++group) {
					if (hidden.contains(group.value().frameKey))
						m_chipRects.remove(group.key());
				}
				const qreal size = 20.0;
				const QRectF chip = side == TraceGraphSide::Drivers
					? QRectF(rootRect.left() - 14.0 - size,
						rootRect.center().y() - size / 2.0, size, size)
					: QRectF(rootRect.right() + 14.0,
						rootRect.center().y() - size / 2.0, size, size);
				m_sideChips.insert(it.key(), chip);
			}
			m_pendingCollapseSide = TraceGraphSide::Signal;
		} else {
			// 模块分组背景：同一侧、同一模块、同一文件合成一个框。
			QHash<QString, Cluster> clusters;
			for (const TraceGraphNode &node : m_graph.nodes) {
				if (node.id == 0 || !visibleIds.contains(node.id))
					continue;
				const QString key = clusterKeyOf(node);
				Cluster &cluster = clusters[key];
				cluster.key = key;
				cluster.side = node.side;
				cluster.title = node.module.isEmpty() ? QFileInfo(node.file).fileName()
					: node.module;
				const QRectF rect = m_rects.value(node.id);
				cluster.rect = cluster.rect.isNull() ? rect : cluster.rect.united(rect);
			}
			QHash<QString, int> titleCounts;
			for (auto it = clusters.begin(); it != clusters.end(); ++it)
				++titleCounts[it.value().title];
			for (auto it = clusters.begin(); it != clusters.end(); ++it) {
				Cluster cluster = it.value();
				cluster.rect = cluster.rect.adjusted(-12, -34, 12, 12);
				if (titleCounts.value(cluster.title) > 1) {
					cluster.title += cluster.side == TraceGraphSide::Drivers
						? QStringLiteral(" · 驱动侧") : QStringLiteral(" · 负载侧");
				}
				m_clusters.append(cluster);
			}
			// 完整方块的模块框头同样挂选路芯片，默认第一路；点开与精简模式共用同一个选择器。
			QFont chipFont = font();
			chipFont.setPointSizeF(std::max(7.5, font().pointSizeF() - 2.5));
			const QFontMetrics chipMetrics(chipFont);
			for (Cluster &cluster : m_clusters) {
				QVector<QString> keys;
				for (auto it = m_routeGroups.begin(); it != m_routeGroups.end(); ++it) {
					if (it.value().clusterKey == cluster.key)
						keys.append(it.key());
				}
				std::sort(keys.begin(), keys.end(), [this](const QString &a, const QString &b) {
					return m_routeGroups.value(a).parent < m_routeGroups.value(b).parent;
				});
				qreal right = cluster.rect.right() - 12.0;
				for (const QString &key : keys) {
					const RouteGroup &group = m_routeGroups.value(key);
					const QString text = QStringLiteral("%1/%2").arg(group.shown.size())
						.arg(group.all.size());
					const qreal chipWidth = chipMetrics.horizontalAdvance(text) + 20.0;
					const QRectF chip(right - chipWidth, cluster.rect.top() + 4, chipWidth, 17);
					m_routeGroups[key].chip = chip;
					m_chipRects.insert(key, chip);
					right -= chipWidth + 4.0;
				}
			}
			// 完整方块图没有框折叠按钮，整侧聚焦等价于整侧隐藏；根卡旁留一个 ＋ 恢复。
			if (!m_hiddenSides.isEmpty()) {
				const QRectF rootRect = m_rects.value(0);
				const qreal size = 20.0;
				for (int raw : m_hiddenSides) {
					const TraceGraphSide side = TraceGraphSide(raw);
					const QRectF chip = side == TraceGraphSide::Drivers
						? QRectF(rootRect.left() - 14.0 - size,
							rootRect.center().y() - size / 2.0, size, size)
						: QRectF(rootRect.right() + 14.0,
							rootRect.center().y() - size / 2.0, size, size);
					m_sideChips.insert(raw, chip);
				}
			}
		}

		QRectF content;
		for (const QRectF &rect : m_rects)
			content = content.isNull() ? rect : content.united(rect);
		for (const Cluster &cluster : m_clusters)
			content = content.isNull() ? cluster.rect : content.united(cluster.rect);
		for (const Frame &frame : m_frames) {
			if (frame.sideHidden)
				continue;
			content = content.isNull() ? frame.rect : content.united(frame.rect);
		}
		for (const QRectF &chip : m_sideChips)
			content = content.isNull() ? chip : content.united(chip);
		for (const RowLabel &label : m_rowLabels)
			content = content.isNull() ? label.rect : content.united(label.rect);

		m_content = content.adjusted(-36, -24, 36, 36);
		if (m_content.width() < 320)
			m_content.setWidth(320);
		if (m_content.height() < 220)
			m_content.setHeight(220);
		resize(sizeHint());
	}

	void paintContent(QPainter &painter) const
	{
		if (m_graph.nodes.isEmpty())
			return;
		m_summaryRects.clear();
		const QFont base = font();
		if (m_compact)
			paintFrames(painter, base);
		else
			paintClusters(painter, base);
		paintSideChips(painter);

		auto drawWire = [&](const QPointF &start, const QPointF &end, TraceGraphSide side,
			qreal uturn = 0.0) {
			const QColor color = side == TraceGraphSide::Drivers
				? m_colors.driver : m_colors.load;
			QPainterPath path(start);
			if (uturn != 0.0) {
				// 折行转弯：先向外鼓出模块框，再落到下一行卡片的外侧边，避开框头与卡身。
				const qreal bx = start.x() + uturn * 30.0;
				const qreal bend = std::max(12.0, std::abs(end.y() - start.y()) * 0.35);
				const qreal down = end.y() >= start.y() ? 1.0 : -1.0;
				path.cubicTo(QPointF(bx, start.y() + down * bend),
					QPointF(bx, end.y() - down * bend), end);
			} else {
				const qreal dx = end.x() - start.x();
				const qreal dir = dx >= 0.0 ? 1.0 : -1.0;
				const qreal control = std::max(24.0, std::abs(dx) * 0.45);
				path.cubicTo(start + QPointF(dir * control, 0),
					end - QPointF(dir * control, 0), end);
			}
			painter.setPen(QPen(tint(color, 0.62), 1.8));
			painter.setBrush(Qt::NoBrush);
			painter.drawPath(path);
			const QPointF tail = path.pointAtPercent(1.0) - path.pointAtPercent(0.94);
			const qreal len = std::hypot(tail.x(), tail.y());
			const QPointF arrowDir = len > 0.001 ? tail / len : QPointF(1.0, 0.0);
			drawArrow(painter, end, tint(color, 0.8), arrowDir);
		};

		// 端点按空间方位选边：折行后同一侧的相邻深度可能反向，不能再固定右进左出。
		auto connect = [&](const QRectF &startRect, const QRectF &endRect,
			TraceGraphSide side, bool vertical, qreal uturn) {
			if (vertical) {
				const qreal outward = uturn;
				const QPointF start(startRect.center().x() + outward * startRect.width() / 2.0,
					startRect.center().y());
				const QPointF end(endRect.center().x() + outward * endRect.width() / 2.0,
					endRect.center().y());
				drawWire(start, end, side, outward);
				return;
			}
			const bool startLeft = startRect.center().x() < endRect.center().x();
			const QPointF start(startLeft ? startRect.right() : startRect.left(),
				startRect.center().y());
			const QPointF end(startLeft ? endRect.left() : endRect.right(),
				endRect.center().y());
			drawWire(start, end, side);
		};
		auto turnOf = [&](int fromId, int toId, TraceGraphSide side, bool *vertical) {
			*vertical = false;
			if (!m_foldedNodes.contains(fromId) || !m_foldedNodes.contains(toId))
				return 1.0;
			const int rowA = m_foldRow.value(fromId);
			const int rowB = m_foldRow.value(toId);
			if (rowA == rowB)
				return 1.0;
			*vertical = true;
			const int upper = std::min(rowA, rowB);
			const qreal sign = side == TraceGraphSide::Drivers ? -1.0 : 1.0;
			return sign * (upper % 2 == 0 ? 1.0 : -1.0);
		};

		for (const TraceGraphNode &node : m_graph.nodes) {
			if (!m_rects.contains(node.id))
				continue;
			for (int child : m_visibleChildren.value(node.id)) {
				if (!m_rects.contains(child))
					continue;
				const TraceGraphNode &childNode = m_graph.nodes.at(child);
				const QRectF parentRect = m_rects.value(node.id);
				const QRectF childRect = m_rects.value(child);
				const bool drivers = childNode.side == TraceGraphSide::Drivers;
				bool vertical = false;
				const qreal uturn = turnOf(node.id, child, childNode.side, &vertical);
				connect(drivers ? childRect : parentRect,
					drivers ? parentRect : childRect, childNode.side, vertical, uturn);
			}
		}

		// 折叠框：成员卡不画，父/子仍可见时从框边连出去，链不断。
		if (!m_collapsedNodes.isEmpty()) {
			QSet<QString> linkedParents;
			for (const Frame &frame : m_frames) {
				if (!frame.collapsed || frame.sideHidden)
					continue;
				for (int id : frame.nodes) {
					const TraceGraphNode &member = m_graph.nodes.at(id);
					if (member.parent >= 0 && m_rects.contains(member.parent)
						&& !m_collapsedNodes.contains(member.parent)) {
						const QString linkKey = QStringLiteral("%1|%2")
							.arg(member.parent).arg(frame.key);
						if (!linkedParents.contains(linkKey)) {
							linkedParents.insert(linkKey);
							const QRectF parentRect = m_rects.value(member.parent);
							bool vertical = false;
							const qreal uturn = turnOf(member.parent, id, member.side, &vertical);
							if (member.side == TraceGraphSide::Drivers)
								connect(frame.rect, parentRect, member.side, vertical, uturn);
							else
								connect(parentRect, frame.rect, member.side, vertical, uturn);
						}
					}
					for (int child : m_visibleChildren.value(id)) {
						if (!m_rects.contains(child))
							continue;
						const QRectF childRect = m_rects.value(child);
						bool vertical = false;
						const qreal uturn = turnOf(id, child, member.side, &vertical);
						if (member.side == TraceGraphSide::Drivers)
							connect(childRect, frame.rect, member.side, vertical, uturn);
						else
							connect(frame.rect, childRect, member.side, vertical, uturn);
					}
				}
			}
		}

		for (const TraceGraphNode &node : m_graph.nodes) {
			if (!m_rects.contains(node.id))
				continue;
			drawNodeCard(painter, m_graph, node, m_rects.value(node.id), m_colors,
				node.id == 0, base, !cardAdvancesRight(node), m_hiddenSides,
				node.id == 0 ? &m_summaryRects : nullptr);
		}
	}

	void paintClusters(QPainter &painter, const QFont &base) const
	{
		QFont titleFont = base;
		titleFont.setPointSizeF(std::max(7.5, base.pointSizeF() - 1.5));
		titleFont.setBold(true);
		QFont chipFont = base;
		chipFont.setPointSizeF(std::max(7.0, base.pointSizeF() - 2.5));
		chipFont.setBold(true);

		for (const Cluster &cluster : m_clusters) {
			const QColor accent = cluster.side == TraceGraphSide::Drivers
				? m_colors.driver : m_colors.load;
			painter.setPen(QPen(tint(m_colors.border, 0.7), 1.0, Qt::DashLine));
			painter.setBrush(tint(m_colors.cluster, 0.55));
			painter.drawRoundedRect(cluster.rect, 9.0, 9.0);

			QVector<QString> keys;
			for (auto it = m_routeGroups.begin(); it != m_routeGroups.end(); ++it) {
				if (it.value().clusterKey == cluster.key)
					keys.append(it.key());
			}
			std::sort(keys.begin(), keys.end(), [this](const QString &a, const QString &b) {
				return m_routeGroups.value(a).parent < m_routeGroups.value(b).parent;
			});
			qreal rightLimit = cluster.rect.right() - 12.0;
			for (const QString &key : keys) {
				const QRectF chip = m_routeGroups.value(key).chip;
				if (!chip.isNull())
					rightLimit = std::min(rightLimit, chip.left() - 4.0);
			}
			const qreal titleWidth = std::max(20.0, rightLimit - cluster.rect.left() - 12.0);
			painter.setFont(titleFont);
			painter.setPen(accent);
			painter.drawText(QRectF(cluster.rect.left() + 12, cluster.rect.top() + 5,
				titleWidth, 17), Qt::AlignLeft | Qt::AlignVCenter,
				elide(titleFont, cluster.title, titleWidth));

			for (const QString &key : keys) {
				const RouteGroup &group = m_routeGroups.value(key);
				if (group.chip.isNull())
					continue;
				painter.setPen(QPen(tint(accent, 0.72), 1.0));
				painter.setBrush(m_colors.card);
				painter.drawRoundedRect(group.chip, 4.0, 4.0);
				painter.setFont(chipFont);
				painter.setPen(accent);
				const QString text = QStringLiteral("%1/%2").arg(group.shown.size())
					.arg(group.all.size());
				painter.drawText(group.chip.adjusted(5, 0, -13, 0),
					Qt::AlignLeft | Qt::AlignVCenter, text);
				painter.setPen(m_colors.muted);
				painter.drawText(group.chip.adjusted(0, 0, -4, 0),
					Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("▾"));
			}
		}
	}

	void paintSideChips(QPainter &painter) const
	{
		for (auto it = m_sideChips.begin(); it != m_sideChips.end(); ++it) {
			const QColor accent = TraceGraphSide(it.key()) == TraceGraphSide::Drivers
				? m_colors.driver : m_colors.load;
			painter.setPen(QPen(tint(accent, 0.72), 1.0));
			painter.setBrush(m_colors.card);
			painter.drawRoundedRect(it.value(), 4.0, 4.0);
			painter.setPen(QPen(accent, 1.4));
			const QPointF center = it.value().center();
			painter.drawLine(QPointF(center.x() - 5.0, center.y()),
				QPointF(center.x() + 5.0, center.y()));
			painter.drawLine(QPointF(center.x(), center.y() - 5.0),
				QPointF(center.x(), center.y() + 5.0));
		}
	}

	void paintFrames(QPainter &painter, const QFont &base) const
	{
		QFont frameFont = base;
		frameFont.setPointSizeF(std::max(7.5, base.pointSizeF() - 1.5));
		frameFont.setBold(true);
		QFont chipFont = base;
		chipFont.setPointSizeF(std::max(7.0, base.pointSizeF() - 2.5));
		chipFont.setBold(true);

		QFont rowFont = base;
		rowFont.setPointSizeF(std::max(7.0, base.pointSizeF() - 2.0));
		painter.setFont(rowFont);
		painter.setPen(m_colors.muted);
		for (const RowLabel &label : m_rowLabels)
			painter.drawText(label.rect, Qt::AlignCenter, label.text);

		for (const Frame &frame : m_frames) {
			if (frame.sideHidden)
				continue;
			const QColor accent = frame.side == TraceGraphSide::Drivers
				? m_colors.driver : m_colors.load;
			painter.setPen(QPen(tint(accent, 0.62), 1.0, Qt::DashLine));
			painter.setBrush(tint(accent, 0.05));
			painter.drawRoundedRect(frame.rect, 9.0, 9.0);

			QVector<QString> keys;
			for (auto it = m_routeGroups.begin(); it != m_routeGroups.end(); ++it) {
				if (it.value().frameKey == frame.key)
					keys.append(it.key());
			}
			std::sort(keys.begin(), keys.end(), [this](const QString &a, const QString &b) {
				return m_routeGroups.value(a).parent < m_routeGroups.value(b).parent;
			});
			qreal rightLimit = frame.rect.right() - 28.0;
			for (const QString &key : keys) {
				const QRectF chip = m_routeGroups.value(key).chip;
				if (!chip.isNull())
					rightLimit = std::min(rightLimit, chip.left() - 4.0);
			}
			const qreal titleWidth = std::max(20.0, rightLimit - frame.rect.left() - 11.0);
			QString title = frame.title;
			if (keys.isEmpty())
				title += QStringLiteral(" · %1").arg(frame.nodes.size());
			painter.setFont(frameFont);
			painter.setPen(accent);
			painter.drawText(QRectF(frame.rect.left() + 11, frame.rect.top() + 3,
				titleWidth, 17), Qt::AlignLeft | Qt::AlignVCenter,
				elide(frameFont, title, titleWidth));

			for (const QString &key : keys) {
				const RouteGroup &group = m_routeGroups.value(key);
				if (group.chip.isNull())
					continue;
				painter.setPen(QPen(tint(accent, 0.72), 1.0));
				painter.setBrush(m_colors.card);
				painter.drawRoundedRect(group.chip, 4.0, 4.0);
				painter.setFont(chipFont);
				painter.setPen(accent);
				const QString text = QStringLiteral("%1/%2").arg(group.shown.size())
					.arg(group.all.size());
				painter.drawText(group.chip.adjusted(5, 0, -13, 0),
					Qt::AlignLeft | Qt::AlignVCenter, text);
				painter.setPen(m_colors.muted);
				painter.drawText(group.chip.adjusted(0, 0, -4, 0),
					Qt::AlignRight | Qt::AlignVCenter, QStringLiteral("▾"));
			}

			const QRectF fold = m_foldRects.value(frame.key);
			painter.setPen(QPen(tint(accent, 0.72), 1.0));
			painter.setBrush(m_colors.card);
			painter.drawRoundedRect(fold, 4.0, 4.0);
			// 自绘 ＋/－：全角字形在 Qt5 字体里可能缺字或被按钮裁切。
			painter.setPen(QPen(accent, 1.4));
			const QPointF center = fold.center();
			painter.drawLine(QPointF(center.x() - 4.0, center.y()),
				QPointF(center.x() + 4.0, center.y()));
			if (frame.collapsed) {
				painter.drawLine(QPointF(center.x(), center.y() - 4.0),
					QPointF(center.x(), center.y() + 4.0));
			}
		}
	}

	int nodeAt(const QPoint &widgetPos) const
	{
		if (m_zoom <= 0.0)
			return -1;
		const QPointF logical = QPointF(widgetPos) / m_zoom + m_content.topLeft();
		for (auto it = m_rects.begin(); it != m_rects.end(); ++it) {
			if (it.value().contains(logical))
				return it.key();
		}
		return -1;
	}

	QString chipAt(const QPoint &widgetPos) const
	{
		if (m_zoom <= 0.0)
			return {};
		const QPointF logical = QPointF(widgetPos) / m_zoom + m_content.topLeft();
		for (auto it = m_chipRects.begin(); it != m_chipRects.end(); ++it) {
			if (it.value().contains(logical))
				return it.key();
		}
		return {};
	}

	QString foldAt(const QPoint &widgetPos) const
	{
		if (m_zoom <= 0.0)
			return {};
		const QPointF logical = QPointF(widgetPos) / m_zoom + m_content.topLeft();
		for (auto it = m_foldRects.begin(); it != m_foldRects.end(); ++it) {
			if (it.value().contains(logical))
				return it.key();
		}
		return {};
	}

	int sideChipAt(const QPoint &widgetPos) const
	{
		if (m_zoom <= 0.0)
			return -2;
		const QPointF logical = QPointF(widgetPos) / m_zoom + m_content.topLeft();
		for (auto it = m_sideChips.begin(); it != m_sideChips.end(); ++it) {
			if (it.value().contains(logical))
				return it.key();
		}
		return -2;
	}

	/// 根卡统计行里的可点段（驱动/负载）；-2 表示没命中。
	int summarySideAt(const QPoint &widgetPos) const
	{
		if (m_zoom <= 0.0)
			return -2;
		const QPointF logical = QPointF(widgetPos) / m_zoom + m_content.topLeft();
		for (auto it = m_summaryRects.begin(); it != m_summaryRects.end(); ++it) {
			if (it.value().contains(logical))
				return it.key();
		}
		return -2;
	}

	void openRoutePopup(const QString &key)
	{
		const RouteGroup group = m_routeGroups.value(key);
		if (group.all.isEmpty())
			return;
		QString frameTitle = group.title;
		for (const Frame &frame : m_frames) {
			if (frame.key == group.frameKey) {
				frameTitle = frame.title;
				break;
			}
		}
		if (!m_routePopup)
			m_routePopup = new RoutePopup(this);
		m_openRouteKey = key;
		QVector<QPair<int, QString>> items;
		QSet<int> checked;
		for (int i = 0; i < group.all.size(); ++i) {
			const TraceGraphNode &node = m_graph.nodes.at(group.all.at(i));
			items.append({node.id, QStringLiteral("%1  %2").arg(i + 1).arg(node.symbol)});
			if (group.shown.contains(node.id))
				checked.insert(node.id);
		}
		const QRectF chip = m_chipRects.value(key);
		const QPoint anchor = mapToGlobal(chip.bottomLeft().toPoint());
		m_routePopup->openAt(anchor,
			QStringLiteral("%1 · %2 路").arg(frameTitle).arg(group.all.size()),
			m_colors, QStringLiteral("可多选，至少保留 1 路；未选中的不显示"),
			items, checked, [this, key](int id, bool on) {
				setRouteSelected(key, id, on);
			});
	}

	void setRouteSelected(const QString &key, int id, bool on)
	{
		const RouteGroup group = m_routeGroups.value(key);
		if (group.all.isEmpty())
			return;
		QSet<int> selected = m_routeSelection.value(key);
		if (on) {
			selected.insert(id);
		} else {
			if (selected.size() <= 1) {
				// 不允许把最后一路也关掉：整框会从图上消失，选择器就再也打不开了。
				openRoutePopup(key);
				return;
			}
			selected.remove(id);
		}
		m_routeSelection.insert(key, selected);
		rebuildLayout();
		update();
		if (m_routePopup && m_routePopup->isVisible()) {
			const QRectF chip = m_chipRects.value(key);
			if (!chip.isNull())
				m_routePopup->moveToAnchor(mapToGlobal(chip.bottomLeft().toPoint()));
		}
	}

	TraceGraph m_graph;
	PathColors m_colors;
	QHash<int, QRectF> m_rects;
	QHash<int, QVector<int>> m_allChildren;
	QHash<int, QVector<int>> m_visibleChildren;
	QVector<Cluster> m_clusters;
	QVector<Frame> m_frames;
	QHash<QString, RouteGroup> m_routeGroups;
	QHash<QString, QSet<int>> m_routeSelection;
	QSet<QString> m_collapsedFrames;
	QSet<int> m_collapsedNodes;
	// 整侧聚焦：方块图直接隐去该侧节点，精简图折起该侧全部模块框。两种画法共用。
	QSet<int> m_hiddenSides;
	QHash<QString, QRectF> m_chipRects;
	QHash<QString, QRectF> m_foldRects;
	QHash<int, QRectF> m_sideChips;
	// 根卡统计行里「驱动 N」「负载 N」两段的命中框，画的时候顺手记（与画出的位置同源）。
	mutable QHash<int, QRectF> m_summaryRects;
	QVector<RowLabel> m_rowLabels;
	QSet<int> m_foldedNodes;
	QHash<int, int> m_foldRow;
	TraceGraphSide m_pendingCollapseSide = TraceGraphSide::Signal;
	QPointer<RoutePopup> m_routePopup;
	QString m_openRouteKey;
	int m_viewportWidth = 0;
	int m_foldRowCount = 0;
	bool m_compact = false;
	QRectF m_content;
	qreal m_zoom = 1.0;
	QPoint m_pressPos;
	int m_pressH = 0;
	int m_pressV = 0;
	int m_pressedNode = -1;
	int m_hoverNode = -1;
	bool m_dragged = false;
};

// ---------------------------------------------------------------------------
// B：模块泳道图
// ---------------------------------------------------------------------------
class TraceLaneCanvas : public QWidget {
public:
	explicit TraceLaneCanvas(QWidget *parent = nullptr) : QWidget(parent)
	{
		setMouseTracking(true);
		setObjectName(QStringLiteral("signalPathCanvasLane"));
		setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	}

	void setGraph(const TraceGraph &graph, const PathColors &colors)
	{
		m_graph = graph;
		m_colors = colors;
		rebuildLayout();
		update();
	}

	void setColors(const PathColors &colors)
	{
		m_colors = colors;
		update();
	}

	void setViewportWidth(int width)
	{
		const int next = std::max(900, width);
		if (next == m_width)
			return;
		m_width = next;
		rebuildLayout();
		update();
	}

	qreal zoom() const { return m_zoom; }

	void zoomAt(const QPointF &widgetPos, qreal factor)
	{
		const qreal next = std::clamp(m_zoom * factor, 0.25, 2.4);
		if (qFuzzyCompare(next, m_zoom))
			return;
		QScrollArea *area = scrollArea();
		const int oldH = area ? area->horizontalScrollBar()->value() : 0;
		const int oldV = area ? area->verticalScrollBar()->value() : 0;
		const QPointF viewportPos = widgetPos - QPointF(oldH, oldV);
		const QPointF logical = widgetPos / m_zoom;
		m_zoom = next;
		resize(sizeHint());
		if (area) {
			area->horizontalScrollBar()->setValue(
				qRound(logical.x() * m_zoom - viewportPos.x()));
			area->verticalScrollBar()->setValue(
				qRound(logical.y() * m_zoom - viewportPos.y()));
		}
		clearHover();
		update();
	}

	QImage renderImage(qreal scale = 2.0) const
	{
		if (m_content.width() <= 0 || m_content.height() <= 0)
			return {};
		const qreal maxDimension = std::max(m_content.width(), m_content.height());
		const qreal pixelLimit = std::sqrt(60000000.0
			/ (m_content.width() * m_content.height()));
		scale = std::max(0.25, std::min({scale, 12000.0 / maxDimension, pixelLimit}));
		QImage image(std::max(1, qRound(m_content.width() * scale)),
			std::max(1, qRound(m_content.height() * scale)),
			QImage::Format_ARGB32_Premultiplied);
		image.fill(m_colors.background);
		QPainter painter(&image);
		painter.setRenderHint(QPainter::Antialiasing, true);
		painter.scale(scale, scale);
		paintContent(painter);
		return image;
	}

	QPoint nodeCenter(int nodeId) const
	{
		if (!m_rects.contains(nodeId))
			return QPoint(-1, -1);
		const QPointF center = m_rects.value(nodeId).center() * m_zoom;
		return QPoint(qRound(center.x()), qRound(center.y()));
	}

	std::function<void(const TraceGraphNode &)> nodeActivated;
	std::function<void(int nodeId, const QPoint &globalPos)> nodeHovered;
	std::function<void()> hoverCleared;

	QSize sizeHint() const override
	{
		return QSize(std::max(1, qRound(m_width * m_zoom)),
			std::max(1, qRound(m_content.height() * m_zoom)));
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter painter(this);
		painter.fillRect(rect(), m_colors.background);
		painter.setRenderHint(QPainter::Antialiasing, true);
		painter.scale(m_zoom, m_zoom);
		paintContent(painter);
	}

	void mousePressEvent(QMouseEvent *event) override
	{
		if (event->button() != Qt::LeftButton) {
			QWidget::mousePressEvent(event);
			return;
		}
		clearHover();
		const int id = nodeAt(event->pos());
		if (id >= 0 && id < m_graph.nodes.size() && nodeActivated)
			nodeActivated(m_graph.nodes.at(id));
	}

	void mouseMoveEvent(QMouseEvent *event) override
	{
		const int hovered = nodeAt(event->pos());
		setCursor(hovered >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
		if (hovered != m_hoverNode) {
			m_hoverNode = hovered;
			if (hovered >= 0) {
				if (nodeHovered)
					nodeHovered(hovered, event->globalPos());
			} else if (hoverCleared) {
				hoverCleared();
			}
		}
	}

	void leaveEvent(QEvent *event) override
	{
		clearHover();
		QWidget::leaveEvent(event);
	}

	void wheelEvent(QWheelEvent *event) override
	{
		if (event->angleDelta().y() == 0)
			return;
		const qreal factor = event->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		zoomAt(event->position(), factor);
#else
		zoomAt(event->posF(), factor);
#endif
	}

private:
	QScrollArea *scrollArea() const
	{
		QWidget *viewport = parentWidget();
		return viewport ? qobject_cast<QScrollArea *>(viewport->parentWidget()) : nullptr;
	}

	void clearHover()
	{
		if (m_hoverNode < 0)
			return;
		m_hoverNode = -1;
		if (hoverCleared)
			hoverCleared();
	}

	void rebuildLayout()
	{
		m_rects.clear();
		m_laneRects.clear();
		m_content = QRectF(0, 0, m_width, 0);
		if (m_graph.nodes.isEmpty())
			return;

		const qreal margin = 24.0;
		const qreal headerWidth = 196.0;
		const qreal contentX = margin + headerWidth + 22.0;
		const qreal contentWidth = m_width - contentX - margin;
		const qreal gap = 12.0;
		const qreal cardHeightValue = 82.0;
		const qreal rowGap = 10.0;
		int columns = std::max(1, int((contentWidth + gap) / (310.0 + gap)));
		columns = std::min(columns, 4);
		const qreal cardWidthValue = (contentWidth - (columns - 1) * gap) / columns;

		qreal y = 22.0;
		QFont base = font();
		const QFont mono = monoFont(base);
		QFont small = base;
		small.setPointSizeF(std::max(7.5, base.pointSizeF() - 1.5));
		const qreal headerHeight = 44.0;
		for (const TraceGraphLane &lane : m_graph.lanes) {
			const QVector<int> nodes = lane.nodes;
			if (nodes.isEmpty())
				continue;
			const int rows = (nodes.size() + columns - 1) / columns;
			const qreal laneHeight = headerHeight + rows * (cardHeightValue + rowGap) + 12.0;
			const QRectF laneRect(margin, y, m_width - margin * 2, laneHeight);
			m_laneRects.append({laneRect, lane});
			for (int i = 0; i < nodes.size(); ++i) {
				const int row = i / columns;
				const int col = i % columns;
				const QRectF card(contentX + col * (cardWidthValue + gap),
					y + headerHeight + row * (cardHeightValue + rowGap),
					cardWidthValue, cardHeightValue);
				m_rects.insert(nodes.at(i), card);
			}
			y += laneHeight + 12.0;
		}
		m_content.setHeight(y + 8.0);
		Q_UNUSED(mono);
		Q_UNUSED(small);
		resize(sizeHint());
	}

	void paintContent(QPainter &painter) const
	{
		if (m_graph.nodes.isEmpty())
			return;
		QFont base = font();
		QFont small = base;
		small.setPointSizeF(std::max(7.5, base.pointSizeF() - 1.5));
		const QFont mono = monoFont(base);


		for (const auto &entry : m_laneRects) {
			const QRectF laneRect = entry.first;
			const TraceGraphLane &lane = entry.second;
			painter.setPen(QPen(tint(m_colors.border, 0.65), 1.0));
			painter.setBrush(tint(m_colors.cluster, 0.42));
			painter.drawRoundedRect(laneRect, 9.0, 9.0);
			painter.setPen(QPen(tint(m_colors.border, 0.55), 1.0));
			painter.drawLine(QPointF(laneRect.left() + 196, laneRect.top() + 10),
				QPointF(laneRect.left() + 196, laneRect.bottom() - 10));

			painter.setFont([&] {
				QFont f = base;
				f.setBold(true);
				f.setPointSizeF(std::max(9.0, base.pointSizeF() + 0.8));
				return f;
			}());
			painter.setPen(m_colors.text);
			painter.drawText(laneRect.adjusted(14, 8, -14, 0),
				Qt::AlignLeft | Qt::AlignTop,
				elide(painter.font(), lane.module.isEmpty()
					? QStringLiteral("当前模块") : lane.module, 168));
			painter.setFont(small);
			painter.setPen(m_colors.muted);
			painter.drawText(laneRect.adjusted(14, 26, -14, 0),
				Qt::AlignLeft | Qt::AlignTop,
				elide(small, QFileInfo(lane.file).fileName(), 168));
			const QString counts = QStringLiteral("%1 项").arg(lane.nodes.size());
			painter.drawText(laneRect.adjusted(14, 8, -14, 0),
				Qt::AlignRight | Qt::AlignTop, counts);
		}

		// 左侧层次轨道
		if (!m_laneRects.isEmpty()) {
			const qreal railX = 24.0 + 196.0 - 10.0;
			for (int i = 0; i < m_laneRects.size(); ++i) {
				const QRectF laneRect = m_laneRects.at(i).first;
				const QColor color = i == 0 ? m_colors.driver
					: (i + 1 == m_laneRects.size() ? m_colors.load : m_colors.hop);
				painter.setPen(QPen(tint(color, 0.35), 2.0));
				if (i > 0)
					painter.drawLine(QPointF(railX, m_laneRects.at(i - 1).first.bottom() + 2),
						QPointF(railX, laneRect.top() + 22));
				painter.setBrush(m_colors.background);
				painter.setPen(QPen(tint(color, 0.7), 1.6));
				painter.drawEllipse(QPointF(railX, laneRect.top() + 22), 4.0, 4.0);
			}
		}

		for (const TraceGraphNode &node : m_graph.nodes) {
			drawNodeCard(painter, m_graph, node, m_rects.value(node.id), m_colors,
				node.id == 0, base);
		}
	}

	int nodeAt(const QPoint &pos) const
	{
		const QPointF logical = QPointF(pos) / m_zoom;
		for (auto it = m_rects.begin(); it != m_rects.end(); ++it) {
			if (it.value().contains(logical))
				return it.key();
		}
		return -1;
	}

	TraceGraph m_graph;
	PathColors m_colors;
	int m_width = 1000;
	qreal m_zoom = 1.0;
	int m_hoverNode = -1;
	QHash<int, QRectF> m_rects;
	QVector<QPair<QRectF, TraceGraphLane>> m_laneRects;
	QRectF m_content;
};

// ---------------------------------------------------------------------------
// 窗口
// ---------------------------------------------------------------------------
SignalPathWindow::SignalPathWindow(const TraceGraph &graph, const AppSettings &settings,
	QWidget *parent)
	: QWidget(parent), m_graph(graph), m_settings(settings), m_themeId(settings.theme)
{
	setObjectName(QStringLiteral("signalPathWindow"));
	setMinimumSize(760, 520);
	setAttribute(Qt::WA_DeleteOnClose, false);
	setAutoFillBackground(true);
	setPalette(themeById(m_themeId).palette);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(10, 8, 10, 8);
	layout->setSpacing(7);

	auto *header = new QHBoxLayout;
	header->setSpacing(8);
	auto *titleBlock = new QVBoxLayout;
	titleBlock->setSpacing(1);
	m_title = new QLabel(this);
	m_title->setObjectName(QStringLiteral("signalPathTitle"));
	QFont titleFont = m_title->font();
	titleFont.setBold(true);
	titleFont.setPointSizeF(std::max(10.0, titleFont.pointSizeF() + 3.0));
	m_title->setFont(titleFont);
	m_crumb = new QLabel(this);
	m_crumb->setObjectName(QStringLiteral("signalPathCrumb"));
	m_crumb->setTextInteractionFlags(Qt::TextSelectableByMouse);
	titleBlock->addWidget(m_title);
	titleBlock->addWidget(m_crumb);
	header->addLayout(titleBlock);
	header->addSpacing(4);
	m_driverBadge = new QLabel(this);
	m_loadBadge = new QLabel(this);
	m_moduleBadge = new QLabel(this);
	m_driverBadge->setObjectName(QStringLiteral("signalPathDriverBadge"));
	m_loadBadge->setObjectName(QStringLiteral("signalPathLoadBadge"));
	m_moduleBadge->setObjectName(QStringLiteral("signalPathModuleBadge"));
	for (QLabel *label : {m_driverBadge, m_loadBadge, m_moduleBadge}) {
		label->setTextFormat(Qt::PlainText);
		header->addWidget(label, 0, Qt::AlignVCenter);
	}
	// 驱动/负载两个徽标可点：点一下折起那一侧，再点恢复（与根卡统计行同一动作）。
	for (QLabel *label : {m_driverBadge, m_loadBadge})
		label->installEventFilter(this);
	header->addStretch(1);

	m_pathMode = new QToolButton(this);
	m_pathMode->setObjectName(QStringLiteral("signalPathModePath"));
	m_pathMode->setText(QStringLiteral("路径"));
	m_pathMode->setCheckable(true);
	m_pathMode->setToolTip(QStringLiteral("分层路径图：驱动在左、信号居中、负载在右"));
	stylePanelHeaderButton(m_pathMode);
	m_laneMode = new QToolButton(this);
	m_laneMode->setObjectName(QStringLiteral("signalPathModeLane"));
	m_laneMode->setText(QStringLiteral("泳道"));
	m_laneMode->setCheckable(true);
	m_laneMode->setToolTip(QStringLiteral("模块泳道图：全部端点按层次排列"));
	stylePanelHeaderButton(m_laneMode);
	auto *modeGroup = new QButtonGroup(this);
	modeGroup->setExclusive(true);
	modeGroup->addButton(m_pathMode);
	modeGroup->addButton(m_laneMode);
	m_pathMode->setChecked(true);
	header->addWidget(m_pathMode);
	header->addWidget(m_laneMode);
	header->addSpacing(4);

	m_compact = new QToolButton(this);
	m_compact->setObjectName(QStringLiteral("signalPathCompact"));
	m_compact->setText(QStringLiteral("精简"));
	m_compact->setCheckable(true);
	m_compact->setToolTip(QStringLiteral(
		"精简模式：卡片只显示信号名，同模块同级节点合成模块框，框头可选路/折叠"));
	stylePanelHeaderButton(m_compact);
	header->addWidget(m_compact);
	header->addSpacing(4);
	connect(m_compact, &QToolButton::toggled, this, [this](bool on) {
		m_pathCanvas->setCompact(on);
		updateSummary();
		if (m_mode == Mode::Path)
			QTimer::singleShot(0, this, [this] { fitPath(); });
	});

	m_fit = new QToolButton(this);
	m_fit->setObjectName(QStringLiteral("signalPathFit"));
	m_fit->setText(QStringLiteral("适应窗口"));
	stylePanelHeaderButton(m_fit);
	header->addWidget(m_fit);
	m_export = new QToolButton(this);
	m_export->setObjectName(QStringLiteral("signalPathExport"));
	m_export->setText(QStringLiteral("导出 PNG"));
	stylePanelHeaderButton(m_export);
	header->addWidget(m_export);

	// 窄窗口（Qt5 字体更宽 + 1180 默认宽）放不下时，把低频动作折进 ⋯，不让按钮被窗口裁掉。
	m_more = new QToolButton(this);
	m_more->setObjectName(QStringLiteral("signalPathMore"));
	m_more->setText(QStringLiteral("…"));
	m_more->setToolTip(QStringLiteral("更多操作"));
	m_more->setPopupMode(QToolButton::InstantPopup);
	stylePanelHeaderButton(m_more);
	auto *moreMenu = new QMenu(m_more);
	QAction *fitAction = moreMenu->addAction(QStringLiteral("适应窗口"));
	QAction *exportAction = moreMenu->addAction(QStringLiteral("导出 PNG…"));
	m_more->setMenu(moreMenu);
	header->addWidget(m_more);
	m_more->hide();
	m_headerLayout = header;
	layout->addLayout(header);

	connect(fitAction, &QAction::triggered, this, &SignalPathWindow::fitCurrent);
	connect(exportAction, &QAction::triggered, this, &SignalPathWindow::exportCurrent);

	m_stack = new QStackedWidget(this);
	m_stack->setObjectName(QStringLiteral("signalPathStack"));
	m_pathCanvas = new TracePathCanvas(this);
	m_pathScroll = new QScrollArea(this);
	m_pathScroll->setObjectName(QStringLiteral("signalPathPathScroll"));
	m_pathScroll->setFrameShape(QFrame::NoFrame);
	m_pathScroll->setWidgetResizable(false);
	m_pathScroll->setWidget(m_pathCanvas);
	m_pathScroll->viewport()->installEventFilter(this);
	m_stack->addWidget(m_pathScroll);
	m_laneCanvas = new TraceLaneCanvas(this);
	m_laneScroll = new QScrollArea(this);
	m_laneScroll->setObjectName(QStringLiteral("signalPathLaneScroll"));
	m_laneScroll->setFrameShape(QFrame::NoFrame);
	m_laneScroll->setWidgetResizable(false);
	m_laneScroll->setWidget(m_laneCanvas);
	m_laneScroll->viewport()->installEventFilter(this);
	m_stack->addWidget(m_laneScroll);
	layout->addWidget(m_stack, 1);

	m_summary = new QLabel(this);
	m_summary->setObjectName(QStringLiteral("signalPathSummary"));
	m_summary->setWordWrap(true);
	m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
	QFont summaryFont = m_summary->font();
	summaryFont.setPointSizeF(std::max(8.0, summaryFont.pointSizeF() - 0.5));
	m_summary->setFont(summaryFont);
	layout->addWidget(m_summary);

	auto notify = [this](const TraceGraphNode &node) {
		emit locationActivated(node.file, node.line, node.column, node.symbol);
	};
	m_pathCanvas->nodeActivated = notify;
	m_laneCanvas->nodeActivated = notify;

	auto showHover = [this](int id, const QPoint &globalPos) {
		if (id >= 0 && id < m_graph.nodes.size())
			showNodeHover(m_graph.nodes.at(id), globalPos);
	};
	auto clearHover = [this] { dismissNodeHover(); };
	m_pathCanvas->nodeHovered = showHover;
	m_laneCanvas->nodeHovered = showHover;
	m_pathCanvas->hoverCleared = clearHover;
	m_laneCanvas->hoverCleared = clearHover;
	// 画布内部改了整侧折起状态（点 ＋、点根卡统计行）时，页头徽标要跟着改文案。
	m_pathCanvas->sidesChanged = [this] {
		applySideBadge(m_driverBadge, true);
		applySideBadge(m_loadBadge, false);
	};
	m_pathCanvas->layoutPlanChanged = [this] {
		QTimer::singleShot(0, this, [this] { fitPath(); });
	};

	connect(m_pathMode, &QToolButton::clicked, this, [this] { setMode(Mode::Path); });
	connect(m_laneMode, &QToolButton::clicked, this, [this] { setMode(Mode::Lanes); });
	connect(m_fit, &QToolButton::clicked, this, &SignalPathWindow::fitCurrent);
	connect(m_export, &QToolButton::clicked, this, &SignalPathWindow::exportCurrent);

	PathColors colors = colorsFor(m_themeId);
	m_pathCanvas->setGraph(m_graph, colors);
	m_laneCanvas->setGraph(m_graph, colors);
	setMode(Mode::Path);
	rebuildHeader();
	updateSummary();
	QTimer::singleShot(0, this, [this] {
		if (m_pathScroll && m_pathScroll->viewport())
			m_pathCanvas->setViewportWidth(m_pathScroll->viewport()->width());
		if (m_mode == Mode::Path)
			fitPath();
		updateLaneWidth();
	});
}

SignalPathWindow::~SignalPathWindow() = default;

void SignalPathWindow::setFileTextProvider(std::function<QString(const QString &)> provider)
{
	m_fileText = std::move(provider);
}

void SignalPathWindow::setLanguageKeyProvider(std::function<QString(const QString &)> provider)
{
	m_languageKey = std::move(provider);
}

qreal SignalPathWindow::pathZoom() const
{
	return m_pathCanvas ? m_pathCanvas->zoom() : 1.0;
}

qreal SignalPathWindow::laneZoom() const
{
	return m_laneCanvas ? m_laneCanvas->zoom() : 1.0;
}

void SignalPathWindow::setGraph(const TraceGraph &graph, const AppSettings &settings)
{
	dismissNodeHover();
	m_graph = graph;
	m_settings = settings;
	m_themeId = settings.theme;
	const PathColors colors = colorsFor(m_themeId);
	m_pathCanvas->setGraph(m_graph, colors);
	m_laneCanvas->setGraph(m_graph, colors);
	rebuildHeader();
	updateSummary();
	if (m_mode == Mode::Path) {
		QTimer::singleShot(0, this, [this] { fitPath(); });
	} else {
		updateLaneWidth();
	}
}

void SignalPathWindow::setInitialFocus(InitialFocus focus)
{
	TraceGraphSide collapse = TraceGraphSide::Signal;
	if (focus == InitialFocus::Drivers)
		collapse = TraceGraphSide::Loads;
	else if (focus == InitialFocus::Loads)
		collapse = TraceGraphSide::Drivers;
	// 被追踪的一侧没有节点时不折：否则整图只剩根卡，看不出任何信息。
	if (collapse != TraceGraphSide::Signal) {
		bool hasFocusNodes = false;
		for (const analysis::TraceGraphNode &node : m_graph.nodes) {
			const TraceGraphSide wanted = collapse == TraceGraphSide::Drivers
				? TraceGraphSide::Loads : TraceGraphSide::Drivers;
			if (node.side == wanted) {
				hasFocusNodes = true;
				break;
			}
		}
		if (!hasFocusNodes)
			collapse = TraceGraphSide::Signal;
	}
	if (m_pathCanvas)
		m_pathCanvas->setInitialCollapseSide(collapse);
}

SignalPathWindow::Mode SignalPathWindow::mode() const
{
	return m_mode;
}

void SignalPathWindow::setMode(Mode mode)
{
	dismissNodeHover();
	m_mode = mode;
	m_pathMode->setChecked(mode == Mode::Path);
	m_laneMode->setChecked(mode == Mode::Lanes);
	m_stack->setCurrentIndex(mode == Mode::Path ? 0 : 1);
	if (mode == Mode::Path) {
		QTimer::singleShot(0, this, [this] { fitPath(); });
	} else {
		updateLaneWidth();
		m_laneScroll->verticalScrollBar()->setValue(0);
	}
	// 泳道模式没有整侧折叠，徽标退回只读信息态（tooltip 与手型光标也要变）。
	applySideBadge(m_driverBadge, true);
	applySideBadge(m_loadBadge, false);
}

void SignalPathWindow::applyTheme(const QString &themeId)
{
	if (themeId.isEmpty())
		return;
	m_themeId = themeId;
	m_settings.theme = themeId;
	setPalette(themeById(m_themeId).palette);
	const PathColors colors = colorsFor(m_themeId);
	m_pathCanvas->setColors(colors);
	m_laneCanvas->setColors(colors);
	rebuildHeader();
	updateSummary();
	update();
}

QImage SignalPathWindow::renderImage(qreal scale) const
{
	return m_mode == Mode::Path ? m_pathCanvas->renderImage(scale)
		: m_laneCanvas->renderImage(scale);
}

QPoint SignalPathWindow::nodeCenter(int nodeId) const
{
	return m_mode == Mode::Path ? m_pathCanvas->nodeCenter(nodeId)
		: m_laneCanvas->nodeCenter(nodeId);
}

QPoint SignalPathWindow::sideChipCenter(bool drivers) const
{
	return m_pathCanvas ? m_pathCanvas->sideChipCenter(drivers
		? TraceGraphSide::Drivers : TraceGraphSide::Loads) : QPoint(-1, -1);
}

QPoint SignalPathWindow::summaryCenter(bool drivers) const
{
	return m_pathCanvas ? m_pathCanvas->summaryCenter(drivers
		? TraceGraphSide::Drivers : TraceGraphSide::Loads) : QPoint(-1, -1);
}

bool SignalPathWindow::sideCollapsed(bool drivers) const
{
	return m_pathCanvas && m_pathCanvas->isSideHidden(drivers
		? TraceGraphSide::Drivers : TraceGraphSide::Loads);
}

/// 页头徽标与根卡统计行都走这里；泳道模式没有整侧折叠概念，忽略。
void SignalPathWindow::setSideCollapsed(bool drivers, bool collapsed)
{
	if (!m_pathCanvas)
		return;
	m_pathCanvas->setSideHidden(drivers ? TraceGraphSide::Drivers : TraceGraphSide::Loads,
		collapsed);
}

int SignalPathWindow::pathVisibleNodeCount() const
{
	return m_pathCanvas ? m_pathCanvas->visibleNodeCount() : 0;
}

QStringList SignalPathWindow::pathRouteSummaries() const
{
	return m_pathCanvas ? m_pathCanvas->routeSummaries() : QStringList();
}

int SignalPathWindow::pathFoldRowCount() const
{
	return m_pathCanvas ? m_pathCanvas->foldRowCount() : 0;
}

QStringList SignalPathWindow::pathRowLabels() const
{
	return m_pathCanvas ? m_pathCanvas->rowLabels() : QStringList();
}

QString SignalPathWindow::summaryText() const
{
	return m_summary ? m_summary->text() : QString();
}

bool SignalPathWindow::eventFilter(QObject *watched, QEvent *event)
{
	// 页头「驱动 N」「负载 N」徽标：点一下折起/恢复那一侧（只有路径模式有这个概念）。
	if (event->type() == QEvent::MouseButtonPress && m_mode == Mode::Path) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		if (mouse->button() == Qt::LeftButton && watched == m_driverBadge) {
			setSideCollapsed(true, !sideCollapsed(true));
			return true;
		}
		if (mouse->button() == Qt::LeftButton && watched == m_loadBadge) {
			setSideCollapsed(false, !sideCollapsed(false));
			return true;
		}
	}
	if (event->type() == QEvent::Wheel) {
		auto *wheel = static_cast<QWheelEvent *>(event);
		if (wheel->angleDelta().y() != 0) {
			const qreal factor = wheel->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
			const QPointF cursor = wheel->position();
#else
			const QPointF cursor = wheel->posF();
#endif
			// 视口空白区（画布缩到视口之内时的四周留白）收不到画布的 wheelEvent，
			// 在这里换算成画布坐标后转发，保证右侧/下侧留白也能缩放。
			if (m_pathScroll && watched == m_pathScroll->viewport()) {
				m_pathCanvas->zoomAt(cursor
					+ QPointF(m_pathScroll->horizontalScrollBar()->value(),
						m_pathScroll->verticalScrollBar()->value()), factor);
				return true;
			}
			if (m_laneScroll && watched == m_laneScroll->viewport()) {
				m_laneCanvas->zoomAt(cursor
					+ QPointF(m_laneScroll->horizontalScrollBar()->value(),
						m_laneScroll->verticalScrollBar()->value()), factor);
				return true;
			}
		}
	}
	if (event->type() == QEvent::Resize) {
		if (m_laneScroll && watched == m_laneScroll->viewport())
			updateLaneWidth();
		if (m_pathScroll && watched == m_pathScroll->viewport()) {
			// 视口变宽/变窄可能改变折行列数；只有折行方案真的变了才重新适应窗口，
			// 避免普通窗口缩放覆盖用户当前的缩放比例。
			if (m_pathCanvas->setViewportWidth(m_pathScroll->viewport()->width()))
				QTimer::singleShot(0, this, [this] { fitPath(); });
		}
	}
	return QWidget::eventFilter(watched, event);
}

void SignalPathWindow::rebuildHeader()
{
	if (!m_title)
		return;
	m_title->setText(QStringLiteral("信号路径图 · %1").arg(m_graph.signal));
	QString direction = m_graph.direction;
	if (direction.isEmpty())
		direction = QStringLiteral("未知方向");
	const QString file = m_graph.file.isEmpty() ? QStringLiteral("当前文件")
		: QFileInfo(m_graph.file).fileName();
	const QString crumbText = QStringLiteral("%1  ·  %2  ·  %3  ·  词法级")
		.arg(m_graph.module.isEmpty() ? QStringLiteral("当前模块") : m_graph.module,
			file, direction);
	// 模块/文件行是次要信息；限宽省略，别把页头撑到放不下右侧按钮。
	const QFontMetrics crumbMetrics(m_crumb->font());
	m_crumb->setText(crumbMetrics.elidedText(crumbText, Qt::ElideRight, 300));
	m_crumb->setToolTip(crumbText);
	if (m_summary)
		m_summary->setStyleSheet(QStringLiteral("color: %1;").arg(
			themeById(m_themeId).editor.lineNumberFore.name()));

	const PathColors colors = colorsFor(m_themeId);
	styleBadge(m_moduleBadge, QStringLiteral("模块 %1").arg(m_graph.moduleCount),
		colors.hop);
	m_moduleBadge->setToolTip(QStringLiteral("图内涉及的模块/文件泳道数"));
	applySideBadge(m_driverBadge, true);
	applySideBadge(m_loadBadge, false);
	updateHeaderFit();
}

/// 徽标底色/边框仍按该侧语义色推导，只有文字与可点性随折起状态变化。
void SignalPathWindow::styleBadge(QLabel *label, const QString &text, const QColor &color)
{
	if (!label)
		return;
	const PathColors colors = colorsFor(m_themeId);
	label->setText(text);
	const QColor background = blend(colors.background, color, 0.11);
	const QColor border = blend(colors.background, color, 0.45);
	label->setStyleSheet(QStringLiteral(
		"QLabel { color: %1; background: %2; border: 1px solid %3;"
		" border-radius: 9px; padding: 1px 7px; }")
		.arg(color.name(), background.name(), border.name()));
}

void SignalPathWindow::applySideBadge(QLabel *label, bool drivers)
{
	if (!label)
		return;
	const PathColors colors = colorsFor(m_themeId);
	const bool collapsed = sideCollapsed(drivers);
	const bool clickable = m_mode == Mode::Path && m_pathCanvas != nullptr;
	const QString name = drivers ? QStringLiteral("驱动") : QStringLiteral("负载");
	const int count = drivers ? m_graph.driverCount : m_graph.loadCount;
	// 折起时文字与底色都退到弱化档，一眼能看出「这一侧现在没画」。
	styleBadge(label, collapsed ? QStringLiteral("%1 %2 · 已折").arg(name).arg(count)
		: QStringLiteral("%1 %2").arg(name).arg(count),
		collapsed ? colors.muted : (drivers ? colors.driver : colors.load));
	QString tip = QStringLiteral("末端%1节点（不含边界跳转与中转赋值）").arg(name);
	if (clickable)
		tip += collapsed ? QStringLiteral(" · 点击恢复这一侧")
			: QStringLiteral(" · 点击折起这一侧（再点恢复）");
	else
		tip += QStringLiteral(" · 泳道模式显示全部节点，切到路径模式后可点击折叠");
	label->setToolTip(tip);
	label->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void SignalPathWindow::updateSummary()
{
	if (!m_summary)
		return;
	if (!m_graph.hasContent()) {
		m_summary->setText(QStringLiteral("没有找到驱动或负载位置。"));
		return;
	}
	QString text = QStringLiteral(
		"驱动 %1 · 负载 %2 · 模块 %3。点击节点跳源码；")
		.arg(m_graph.driverCount).arg(m_graph.loadCount).arg(m_graph.moduleCount);
	if (m_compact && m_compact->isChecked()) {
		text += QStringLiteral(
			"精简模式：同模块同级节点合成模块框，框头 X/N 可选路（默认第 1 路）、可折叠；"
			"未选中的路由不画；单侧超宽时按模块框边界自动 Z 折行，行向交替。");
	} else {
		text += QStringLiteral(
			"方块图与精简图共用模块框头 X/N 选路（默认第 1 路，未选中的分支不占布局）；"
			"点击页头「驱动 N」/「负载 N」或根卡上的同名文字可折起或恢复该侧，"
			"单侧追踪进入时另一侧整侧隐去，可用根卡旁的 ＋ 恢复。");
	}
	text += QStringLiteral(
		"泳道模式显示全部（最多 400 个节点）。递归最多 4 层。");
	if (m_graph.truncated)
		text += QStringLiteral(" 图已截断。");
	text += QStringLiteral(" 词法级结果，不展开 generate/参数化。");
	m_summary->setText(text);
}

void SignalPathWindow::fitPath()
{
	if (m_pathScroll && m_pathScroll->viewport())
		m_pathCanvas->fitToViewport(m_pathScroll->viewport()->size());
}

void SignalPathWindow::updateLaneWidth()
{
	if (m_laneScroll && m_laneScroll->viewport())
		m_laneCanvas->setViewportWidth(m_laneScroll->viewport()->width());
}

void SignalPathWindow::exportCurrent()
{
	const QString path = QFileDialog::getSaveFileName(this,
		QStringLiteral("导出信号路径图"),
		m_graph.signal.isEmpty() ? QStringLiteral("signal-path.png")
			: QStringLiteral("%1-path.png").arg(m_graph.signal),
		QStringLiteral("PNG 图片 (*.png)"));
	if (path.isEmpty())
		return;
	const QImage image = renderImage(2.0);
	if (image.isNull() || !image.save(path))
		QMessageBox::warning(this, QStringLiteral("导出失败"), path);
}

void SignalPathWindow::ensureHoverTooltip()
{
	if (m_hoverTooltip)
		return;
	m_hoverTooltip = new HoverTooltip(this);
}

QString SignalPathWindow::nodeHoverHtml(int nodeId) const
{
	if (nodeId < 0 || nodeId >= m_graph.nodes.size())
		return {};
	return nodeHoverHtmlFor(m_graph.nodes.at(nodeId));
}

QString SignalPathWindow::nodeHoverHtmlFor(const TraceGraphNode &node) const
{
	if (node.file.isEmpty() && node.detail.isEmpty())
		return {};
	QString text;
	if (!node.file.isEmpty()) {
		if (m_fileText) {
			text = m_fileText(node.file);
		} else {
			QFile source(node.file);
			if (source.open(QIODevice::ReadOnly))
				text = QString::fromUtf8(source.readAll());
		}
	}
	const Theme &theme = themeById(m_themeId);
	const PathColors colors = colorsFor(m_themeId);
	const QString languageKey = m_languageKey
		? m_languageKey(node.file)
		: lang::detectLanguageKey(node.file, lang::defaultSuffixMap());
	const QString display = node.file.isEmpty()
		? QStringLiteral("当前文件") : QFileInfo(node.file).fileName();
	return snippetHtml(node, text, colors, theme.editor, languageKey, display);
}

void SignalPathWindow::showNodeHover(const TraceGraphNode &node, const QPoint &globalPos)
{
	const QString html = nodeHoverHtmlFor(node);
	if (html.isEmpty())
		return;
	ensureHoverTooltip();
	if (m_hoverTooltip->pinned())
		return;
	const PathColors colors = colorsFor(m_themeId);
	m_hoverTooltip->showHtml(html, globalPos,
		colors.background, colors.border, colors.text, colors.muted);
}

void SignalPathWindow::dismissNodeHover()
{
	if (m_hoverTooltip && !m_hoverTooltip->pinned())
		m_hoverTooltip->dismiss();
}

void SignalPathWindow::hideEvent(QHideEvent *event)
{
	dismissNodeHover();
	QWidget::hideEvent(event);
}

void SignalPathWindow::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	updateHeaderFit();
}

void SignalPathWindow::fitCurrent()
{
	if (m_mode == Mode::Path)
		fitPath();
	else if (m_laneScroll)
		m_laneScroll->verticalScrollBar()->setValue(0);
}

void SignalPathWindow::updateHeaderFit()
{
	if (!m_headerLayout || !m_fit || !m_export || !m_more
		|| !m_driverBadge || !m_loadBadge || !m_moduleBadge)
		return;
	// 页头宽度取窗口内容区（左右各 10px 边距）；先按全量量一次，再看要不要折叠。
	const int avail = width() - 20;
	m_fit->show();
	m_export->show();
	m_more->hide();
	m_driverBadge->show();
	m_loadBadge->show();
	m_moduleBadge->show();
	m_headerLayout->invalidate();
	m_headerLayout->activate();
	if (m_headerLayout->sizeHint().width() <= avail)
		return;
	m_fit->hide();
	m_export->hide();
	m_more->show();
	m_headerLayout->invalidate();
	m_headerLayout->activate();
	if (m_headerLayout->sizeHint().width() <= avail)
		return;
	// 极窄时再让出徽标；计数仍可从根卡/摘要读到。
	m_driverBadge->hide();
	m_loadBadge->hide();
	m_moduleBadge->hide();
}

} // namespace svedit
