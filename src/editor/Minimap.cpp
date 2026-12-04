#include "editor/Minimap.h"

#include <QCursor>
#include <QHash>
#include <QHelpEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <algorithm>
#include <cmath>
#include <limits>

namespace svedit {

namespace {

constexpr int kRulerWidth = 16;
constexpr int kMapWidth = 84;
constexpr int kMarkHeight = 2;

/// 方块主题的类型列（8 组）：结构 / 声明 / 赋值组合 / 时序 / 例化 / 函数任务 /
/// 注释预处理 / 控制。
int minimapTypeGroup(MinimapCategory category) {
	switch (category) {
	case MinimapCategory::Definition:
	case MinimapCategory::Input:
	case MinimapCategory::Output:
	case MinimapCategory::Inout:
		return 0;
	case MinimapCategory::Declaration:
		return 1;
	case MinimapCategory::Assign:
	case MinimapCategory::AlwaysComb:
	case MinimapCategory::Default:
		return 2;
	case MinimapCategory::AlwaysFf:
	case MinimapCategory::Initial:
		return 3;
	case MinimapCategory::Instance:
		return 4;
	case MinimapCategory::Routine:
		return 5;
	case MinimapCategory::Comment:
	case MinimapCategory::Preprocessor:
		return 6;
	case MinimapCategory::Control:
		return 7;
	case MinimapCategory::Blank:
		break;
	}
	return 2;
}
constexpr int kBlockLaneWidth = 9;
/// 右侧标记轨：3px 空白 + 5px 问题/查找标记。
constexpr int kMarkerLaneWidth = 8;
constexpr int kMarkerWidth = 5;
/// 默认主条右侧让出的控制列：3px 分隔 + 11px 控制标记。
constexpr int kControlGap = 3;
constexpr int kControlLaneWidth = 11;
constexpr int kControlTotal = kControlGap + kControlLaneWidth;
constexpr int kBarLeft = 12;

} // namespace

QString minimapCategoryName(MinimapCategory category) {
	switch (category) {
	case MinimapCategory::Blank:
		return QStringLiteral("空行");
	case MinimapCategory::Default:
		return QStringLiteral("普通语句");
	case MinimapCategory::Comment:
		return QStringLiteral("注释");
	case MinimapCategory::Preprocessor:
		return QStringLiteral("预处理器");
	case MinimapCategory::Definition:
		return QStringLiteral("模块/类定义");
	case MinimapCategory::Input:
		return QStringLiteral("输入端口");
	case MinimapCategory::Output:
		return QStringLiteral("输出端口");
	case MinimapCategory::Inout:
		return QStringLiteral("双向端口");
	case MinimapCategory::Declaration:
		return QStringLiteral("声明");
	case MinimapCategory::Instance:
		return QStringLiteral("子模块例化");
	case MinimapCategory::AlwaysFf:
		return QStringLiteral("时序块");
	case MinimapCategory::AlwaysComb:
		return QStringLiteral("组合块");
	case MinimapCategory::Initial:
		return QStringLiteral("initial/final 块");
	case MinimapCategory::Assign:
		return QStringLiteral("assign 赋值");
	case MinimapCategory::Routine:
		return QStringLiteral("函数/任务");
	case MinimapCategory::Control:
		return QStringLiteral("控制语句");
	}
	return QStringLiteral("普通语句");
}

QRgb minimapDefaultCategoryColor(MinimapCategory category) {
	switch (category) {
	case MinimapCategory::Comment:
		return qRgb(0x8a, 0x7a, 0x63);
	case MinimapCategory::Preprocessor:
		return qRgb(0x9a, 0x5b, 0x00);
	case MinimapCategory::Input:
		return qRgb(0x1f, 0x5f, 0x8a);
	case MinimapCategory::Output:
		return qRgb(0x3a, 0x6b, 0x3a);
	case MinimapCategory::Inout:
		return qRgb(0x6f, 0x4a, 0x9e);
	case MinimapCategory::Instance:
		return qRgb(0xa3, 0x30, 0x6b);
	case MinimapCategory::AlwaysFf:
		return qRgb(0xcb, 0x4b, 0x16);
	case MinimapCategory::AlwaysComb:
		return qRgb(0x2a, 0x9d, 0x8f);
	case MinimapCategory::Initial:
		return qRgb(0x8a, 0x3f, 0x6b);
	case MinimapCategory::Assign:
		return qRgb(0x5f, 0x7d, 0x3a);
	case MinimapCategory::Routine:
		return qRgb(0x8a, 0x5a, 0x00);
	case MinimapCategory::Control:
		return qRgb(0x6b, 0x5b, 0x45);
	case MinimapCategory::Definition:
	case MinimapCategory::Declaration:
	case MinimapCategory::Default:
	case MinimapCategory::Blank:
		break;
	}
	return qRgb(0x3b, 0x32, 0x28);
}

QString minimapModeKey(MinimapMode mode) {
	switch (mode) {
	case MinimapMode::Ruler:
		return QStringLiteral("ruler");
	case MinimapMode::Map:
		return QStringLiteral("map");
	case MinimapMode::Off:
		break;
	}
	return QStringLiteral("off");
}

MinimapMode minimapModeFromKey(const QString &key) {
	const QString normalized = key.trimmed().toLower();
	if (normalized == QLatin1String("ruler"))
		return MinimapMode::Ruler;
	if (normalized == QLatin1String("map"))
		return MinimapMode::Map;
	return MinimapMode::Off;
}

QString minimapThemeKey(MinimapTheme theme) {
	switch (theme) {
	case MinimapTheme::Aggregate:
		return QStringLiteral("aggregate");
	case MinimapTheme::Window:
		return QStringLiteral("window");
	case MinimapTheme::G3:
		return QStringLiteral("g3");
	case MinimapTheme::Blocks:
		return QStringLiteral("blocks");
	case MinimapTheme::Semantic:
		break;
	}
	return QStringLiteral("semantic");
}

MinimapTheme minimapThemeFromKey(const QString &key) {
	const QString normalized = key.trimmed().toLower();
	if (normalized == QLatin1String("aggregate"))
		return MinimapTheme::Aggregate;
	if (normalized == QLatin1String("window"))
		return MinimapTheme::Window;
	if (normalized == QLatin1String("g3"))
		return MinimapTheme::G3;
	if (normalized == QLatin1String("blocks"))
		return MinimapTheme::Blocks;
	return MinimapTheme::Semantic;
}

int minimapWidthForMode(MinimapMode mode) {
	switch (mode) {
	case MinimapMode::Ruler:
		return kRulerWidth;
	case MinimapMode::Map:
		return kMapWidth;
	case MinimapMode::Off:
		break;
	}
	return 0;
}

MinimapWidget::MinimapWidget(QWidget *parent)
	: QWidget(parent) {
	setAttribute(Qt::WA_OpaquePaintEvent);
	setAttribute(Qt::WA_NoSystemBackground);
	setAutoFillBackground(false);
	setFocusPolicy(Qt::NoFocus);
	setMouseTracking(true);
	setCursor(Qt::PointingHandCursor);
	setAccessibleName(QStringLiteral("代码地图"));
	// 不设静态 toolTip：悬停时由 updateHoverTooltip 显示当前行的分类文案，
	// QWidget 的静态提示会在悬停计时后把分类提示顶掉。
	setAccessibleDescription(QStringLiteral("单击或拖动定位；悬停查看代码分类"));

	const QPalette colors = palette();
	m_background = colors.color(QPalette::Base);
	m_foreground = colors.color(QPalette::Text);
	m_selection = colors.color(QPalette::Highlight);

	m_themeButton = new QToolButton(this);
	m_themeButton->setObjectName(QStringLiteral("minimapThemeButton"));
	m_themeButton->setText(QStringLiteral("主题"));
	m_themeButton->setAutoRaise(true);
	m_themeButton->setFocusPolicy(Qt::NoFocus);
	m_themeButton->setCursor(Qt::PointingHandCursor);
	m_themeButton->setToolTip(QStringLiteral("代码地图主题"));
	m_themeButton->setFixedSize(42, 20);
	m_themeButton->hide();
	m_themeButton->installEventFilter(this);
	connect(m_themeButton, &QToolButton::clicked, this, [this] {
		QMenu menu(this);
		const auto addChoice = [this, &menu](const QString &key, const QString &label) {
			QAction *action = menu.addAction(label);
			action->setCheckable(true);
			action->setChecked(m_themeMode == minimapThemeFromKey(key));
			action->setData(key);
		};
		addChoice(QStringLiteral("semantic"), QStringLiteral("语义横条（默认）"));
		addChoice(QStringLiteral("aggregate"), QStringLiteral("聚合概览（2px/行）"));
		addChoice(QStringLiteral("window"), QStringLiteral("视口窗口（3px/行）"));
		addChoice(QStringLiteral("g3"), QStringLiteral("G3：每构造 3 行"));
		addChoice(QStringLiteral("blocks"), QStringLiteral("折叠方块 + 类型列"));
		QAction *chosen = menu.exec(m_themeButton->mapToGlobal(
			QPoint(0, m_themeButton->height())));
		if (chosen) {
			const QString key = chosen->data().toString();
			setThemeMode(minimapThemeFromKey(key));
			emit themeModeChanged(minimapThemeKey(m_themeMode));
		}
		if (m_themeButton) {
			m_themeButton->show();
			m_themeHideTimer->start();
		}
	});

	m_themeHideTimer = new QTimer(this);
	m_themeHideTimer->setSingleShot(true);
	m_themeHideTimer->setInterval(5000);
	connect(m_themeHideTimer, &QTimer::timeout, this, [this] {
		if (m_themeButton) {
			const QRect hotspot = m_themeButton->geometry().adjusted(-2, -2, 2, 2);
			if (hotspot.contains(mapFromGlobal(QCursor::pos()))) {
				m_themeHideTimer->start();
				return;
			}
			m_themeButton->hide();
		}
	});
}

void MinimapWidget::setMode(MinimapMode mode) {
	if (m_mode == mode)
		return;
	m_mode = mode;
	setCursor(mode == MinimapMode::Off ? Qt::ArrowCursor : Qt::PointingHandCursor);
	if (m_themeButton && mode != MinimapMode::Map) {
		m_themeHideTimer->stop();
		m_themeButton->hide();
	}
	invalidateContent();
}

void MinimapWidget::setThemeMode(MinimapTheme theme) {
	if (m_themeMode == theme)
		return;
	m_themeMode = theme;
	invalidateContent();
	update();
}

void MinimapWidget::setTheme(const QColor &background, const QColor &foreground,
	const QColor &selection) {
	if (background.isValid())
		m_background = background;
	if (foreground.isValid())
		m_foreground = foreground;
	if (selection.isValid())
		m_selection = selection;
	invalidateContent();
}

void MinimapWidget::setDocument(QVector<MinimapLine> lines, int totalLines,
	int linesPerBucket, QVector<MinimapBlock> blocks, QVector<MinimapBlock> unitSpans) {
	m_lines = std::move(lines);
	m_blocks = std::move(blocks);
	m_unitSpans = std::move(unitSpans);
	m_totalLines = std::max(totalLines, static_cast<int>(m_lines.size()));
	m_linesPerBucket = std::max(1, linesPerBucket);
	invalidateContent();
}

void MinimapWidget::setViewport(int firstVisibleLine, int visibleLines, int totalLines) {
	const int nextTotal = std::max(1, totalLines);
	const int nextFirst = std::max(0, firstVisibleLine);
	const int nextVisible = std::max(0, visibleLines);
	if (m_totalLines == nextTotal && m_firstVisible == nextFirst
		&& m_visibleLines == nextVisible)
		return;
	m_totalLines = nextTotal;
	m_firstVisible = nextFirst;
	m_visibleLines = nextVisible;
	// 视口窗口主题只画视口附近的固定密度窗口，视口移动要重建内容。
	if (m_themeMode == MinimapTheme::Window)
		m_contentDirty = true;
	update();
}

void MinimapWidget::setMarks(QVector<MinimapMark> marks) {
	// 同一行只保留最高优先级的一条，避免大文件里标记互相叠画。
	QHash<int, MinimapMark> best;
	for (const MinimapMark &mark : marks) {
		if (mark.line < 0)
			continue;
		auto it = best.find(mark.line);
		if (it == best.end() || mark.priority > it->priority)
			best.insert(mark.line, mark);
	}
	// Qt5 的 QHash::values() 返回 QList，QVector 与它不是同一类型；
	// Qt6 两者已合并。显式拷入成员，保证两版都能编译。
	m_marks.clear();
	m_marks.reserve(best.size());
	for (auto it = best.constBegin(); it != best.constEnd(); ++it)
		m_marks.append(it.value());
	std::sort(m_marks.begin(), m_marks.end(),
		[](const MinimapMark &left, const MinimapMark &right) {
			return left.line < right.line;
		});
	update();
}

int MinimapWidget::visualRowAtY(int y) const {
	if (m_mode != MinimapMode::Map)
		return -1;
	if (m_themeMode == MinimapTheme::Window)
		return m_windowFirst < 0 || m_windowRows <= 0
			? -1 : std::clamp(y / std::max(1, m_windowRowH), 0, m_windowRows - 1);
	if ((m_themeMode == MinimapTheme::Aggregate
		|| m_themeMode == MinimapTheme::Blocks) && !m_foldRanges.isEmpty()) {
		const int mapHeight = std::max(1,
			m_densityContentHeight > 0 ? m_densityContentHeight : height());
		const int rows = m_foldRanges.size();
		return std::clamp(static_cast<int>(
			static_cast<qint64>(std::clamp(y, 0, mapHeight - 1)) * rows / mapHeight),
			0, rows - 1);
	}
	return -1;
}

int MinimapWidget::lineAtY(int y) const {
	const int total = std::max(1, m_totalLines);
	const int heightPx = std::max(1, height());
	const int mapHeight = m_densityContentHeight > 0 ? m_densityContentHeight : heightPx;
	const int clamped = std::clamp(y, 0, mapHeight - 1);
	if (m_mode == MinimapMode::Map && m_themeMode == MinimapTheme::Window
		&& m_windowFirst >= 0) {
		const int line = m_windowFirst + clamped / std::max(1, m_windowRowH);
		return std::clamp(line, 0, total - 1);
	}
	if (m_mode == MinimapMode::Map
		&& (m_themeMode == MinimapTheme::Aggregate
			|| m_themeMode == MinimapTheme::Blocks)
		&& !m_foldRanges.isEmpty()) {
		const int row = visualRowAtY(clamped);
		if (row >= 0) {
			// 折叠/聚合区间登记的是采样下标；换回源行号再交给滚动。
			const int bucket = std::max(1, m_linesPerBucket);
			return std::clamp(m_foldRanges.at(row).first * bucket, 0, total - 1);
		}
	}
	const int line = static_cast<int>(static_cast<qint64>(clamped) * total / mapHeight);
	return std::clamp(line, 0, total - 1);
}

MinimapCategory MinimapWidget::categoryAtSourceLine(int line) const {
	if (m_lines.isEmpty() || line < 0)
		return MinimapCategory::Blank;
	const int bucket = line / std::max(1, m_linesPerBucket);
	if (bucket < 0 || bucket >= m_lines.size())
		return MinimapCategory::Blank;
	return m_lines.at(bucket).category;
}

QString MinimapWidget::tooltipAtY(int y) const {
	const int line = lineAtY(y);
	const MinimapCategory category = categoryAtSourceLine(line);
	if (m_themeMode == MinimapTheme::Aggregate && !m_foldRanges.isEmpty()) {
		const int row = visualRowAtY(y);
		if (row >= 0) {
			const QPair<int, int> range = m_foldRanges.at(row);
			if (range.second > range.first) {
				return QStringLiteral("第 %1–%2 行 · %3")
					.arg(range.first + 1).arg(range.second + 1)
					.arg(minimapCategoryName(category));
			}
		}
	}
	const int step = std::max(1, m_linesPerBucket);
	const int first = (line / step) * step + 1;
	const int last = std::min(std::max(1, m_totalLines), first + step - 1);
	if (first < last) {
		return QStringLiteral("第 %1–%2 行 · %3")
			.arg(first).arg(last).arg(minimapCategoryName(category));
	}
	return QStringLiteral("第 %1 行 · %2")
		.arg(line + 1).arg(minimapCategoryName(category));
}

QSize MinimapWidget::sizeHint() const {
	return QSize(minimapWidthForMode(m_mode), 256);
}

QRect MinimapWidget::viewportRect() const {
	const int total = std::max(1, m_totalLines);
	const int heightPx = m_densityContentHeight > 0 ? m_densityContentHeight : height();
	const int margin = 2;
	const int inner = std::max(1, heightPx - margin * 2);
	if (m_mode == MinimapMode::Map && m_themeMode == MinimapTheme::Window
		&& m_windowFirst >= 0) {
		// 视口窗口：视口框按窗口内行号定位，不再按整份文件比例换算。
		const int rowH = std::max(1, m_windowRowH);
		const int top = margin + (std::clamp(m_firstVisible, 0, total - 1)
			- m_windowFirst) * rowH;
		const int boxHeight = std::max(6, std::max(1, m_visibleLines) * rowH);
		return QRect(1, std::clamp(top, margin,
			std::max(margin, margin + inner - boxHeight)),
			std::max(1, width() - 2), std::min(boxHeight, inner));
	}
	if (m_mode == MinimapMode::Map
		&& (m_themeMode == MinimapTheme::Aggregate
			|| m_themeMode == MinimapTheme::Blocks)
		&& !m_foldRanges.isEmpty()) {
		const int rows = m_foldRanges.size();
		const int bucket = std::max(1, m_linesPerBucket);
		const int firstLine = std::clamp(m_firstVisible / bucket, 0, rows - 1);
		const int lastIndex = std::clamp(
			(m_firstVisible + std::max(1, m_visibleLines) - 1) / bucket, 0, rows - 1);
		int firstRow = 0;
		for (int r = 0; r < rows; ++r) {
			if (m_foldRanges.at(r).second >= firstLine) {
				firstRow = r;
				break;
			}
		}
		int lastRow = rows - 1;
		for (int r = rows - 1; r >= 0; --r) {
			if (m_foldRanges.at(r).first <= lastIndex) {
				lastRow = r;
				break;
			}
		}
		if (firstRow == 0 && lastRow == rows - 1)
			return QRect(1, margin, std::max(1, width() - 2), inner);
		int top = margin + static_cast<int>(
			static_cast<qint64>(firstRow) * inner / rows);
		int boxHeight = std::max(6, static_cast<int>(
			static_cast<qint64>(lastRow - firstRow + 1) * inner / rows));
		top = std::clamp(top, margin, std::max(margin, margin + inner - boxHeight));
		return QRect(1, top, std::max(1, width() - 2), boxHeight);
	}
	const int first = std::clamp(m_firstVisible, 0, total - 1);
	const int visible = std::clamp(m_visibleLines, 1, total);
	int top = margin + static_cast<int>(static_cast<qint64>(first) * inner / total);
	int boxHeight = static_cast<int>(static_cast<qint64>(visible) * inner / total);
	if (visible >= total || first + visible >= total) {
		top = margin;
		boxHeight = inner;
	} else {
		boxHeight = std::max(m_mode == MinimapMode::Ruler ? 10 : 6, boxHeight);
		top = std::clamp(top, margin, std::max(margin, margin + inner - boxHeight));
	}
	return QRect(1, top, std::max(1, width() - 2), boxHeight);
}

void MinimapWidget::invalidateContent() {
	m_contentDirty = true;
	update();
}

void MinimapWidget::ensureContent() {
	const qreal dpr = devicePixelRatioF();
	const QSize wanted(std::max(1, qRound(width() * dpr)),
		std::max(1, qRound(height() * dpr)));
	if (!m_contentDirty && m_content.size() == wanted)
		return;
	rebuildContent();
}

void MinimapWidget::rebuildContent() {
	m_contentDirty = false;
	m_foldRanges.clear();
	m_windowFirst = -1;
	m_windowRows = 0;
	const qreal dpr = std::max<qreal>(1.0, devicePixelRatioF());
	const int pixelWidth = std::max(1, qRound(width() * dpr));
	const int pixelHeight = std::max(1, qRound(height() * dpr));
	m_content = QPixmap(pixelWidth, pixelHeight);
	m_content.fill(m_background);
	if (m_mode != MinimapMode::Map || m_lines.isEmpty() || width() <= 0 || height() <= 0)
		return;

	QPainter painter(&m_content);
	painter.scale(dpr, dpr);
	painter.setRenderHint(QPainter::Antialiasing, false);

	const int total = std::max(1, m_totalLines);
	const int heightPx = height();
	const int count = m_lines.size();
	const bool blockTheme = (m_themeMode == MinimapTheme::G3
		|| m_themeMode == MinimapTheme::Blocks);
	// 视觉行高：默认主题每行最多 3px（短文件留白），聚合主题固定 2px/行；
	// 视口窗口与方块主题占满高度。
	int contentH = heightPx;
	if (m_themeMode == MinimapTheme::Aggregate) {
		const int rows = std::min(count, std::max(1, heightPx / 2));
		contentH = std::max(2, rows * 2);
	} else if (m_themeMode == MinimapTheme::Semantic && count > 0
		&& static_cast<qint64>(count) * 3 < heightPx) {
		contentH = count * 3;
	}
	m_densityContentHeight = contentH < heightPx ? contentH : 0;
	const int paintH = m_densityContentHeight > 0 ? m_densityContentHeight : heightPx;
	// 左轨：always_ff / always_comb / initial 的纵向块带。
	// 窗口主题的左缘改画窗口位置条，不画块带。
	if (m_themeMode != MinimapTheme::Window) {
		for (const MinimapBlock &block : m_blocks) {
			const int first = std::clamp(block.startLine, 0, total - 1);
			const int last = std::clamp(block.endLine, first, total - 1);
			const int y1 = static_cast<int>(static_cast<qint64>(first) * paintH / total);
			const int y2 = static_cast<int>(static_cast<qint64>(last + 1) * paintH / total);
			QColor color = QColor::fromRgb(block.color);
			if (!color.isValid())
				color = QColor::fromRgb(minimapDefaultCategoryColor(block.category));
			QColor fill = color;
			fill.setAlpha(38);
			painter.fillRect(QRect(2, y1, kBlockLaneWidth - 4, std::max(1, y2 - y1)), fill);
			QColor edge = color;
			edge.setAlpha(190);
			painter.fillRect(QRect(2, y1, 2, std::max(1, y2 - y1)), edge);
		}
	}

	// B 档方块主题：G3 保比例 / blocks 折叠；方块 4px、类型固定 8 列、横纵间距 2px。
	const bool blocksTheme = blockTheme;
	if (blocksTheme && width() > 0) {
		const bool drawBand = true;
		const int maxRows = 3;
		const int square = 4;
		const int gap = 2;
		const bool even = false;
		const bool fullWidth = false;
		const bool alignCenter = false;
		const int bins = 10;
		const int vgap = 2;
		const bool typeMode = true;
		const int typeGroups = 8;
		const bool densityMode = false;
		const int rowH = square + vgap;
		const int count = m_lines.size();
		const int usable = std::max(12, width() - kBarLeft - kMarkerLaneWidth - 2);
		const int usableEven = fullWidth
			? std::max(12, width() - kBarLeft - 2) : usable;
		const int maxFit = std::max(1, (usableEven + gap) / (square + gap));
		const int perRow = maxFit;
		const int cellW = std::max(square, usable / bins);
		auto colorOf = [](const MinimapLine &line) {
			QColor color = QColor::fromRgb(line.color);
			if (!color.isValid())
				color = QColor::fromRgb(minimapDefaultCategoryColor(line.category));
			color.setAlpha(230);
			return color;
		};
		const auto indexOfLine = [this, count](int line) {
			return std::clamp(line / std::max(1, m_linesPerBucket), 0, count - 1);
		};
		// 每行画方块：默认按 5 个缩进槽放，even 模式沿整行等距放 N 个。
		auto binRow = [this, cellW, square, even, perRow, gap, usableEven, bins,
			typeMode, typeGroups, densityMode, &painter, &colorOf](int first, int last,
			int y, const QVector<bool> *skip) {
			if (typeMode) {
				// 5 组：结构 / 端口例化 / 过程块 / 赋值控制 / 注释预处理。
				// 8 组：结构(定义+端口) / 声明 / 赋值组合 / 时序 / 例化 / 函数任务 /
				//       注释预处理 / 控制语句；普通语句并入“赋值组合”。
				auto groupOf = [](MinimapCategory category) {
					return minimapTypeGroup(category);
				};
				int groupSample[8] = {-1, -1, -1, -1, -1, -1, -1, -1};
				QVector<int> valid;
				for (int i = first; i < last; ++i) {
					if (skip && skip->at(i))
						continue;
					const MinimapLine &line = m_lines.at(i);
					if (line.length == 0)
						continue;
					valid.append(i);
					const int group = groupOf(line.category);
					if (groupSample[group] < 0)
						groupSample[group] = i;
				}
				for (int g = 0; g < typeGroups; ++g) {
					if (groupSample[g] < 0)
						continue;
					const int x = kBarLeft + g * cellW + (cellW - square) / 2;
					painter.fillRect(QRect(x, y, square, square),
						colorOf(m_lines.at(groupSample[g])));
				}
				if (densityMode && !valid.isEmpty()) {
					const int densityColumns = std::max(0, bins - typeGroups);
					for (int c = 0; c < densityColumns; ++c) {
						const int pick = valid.at(std::min(
							static_cast<int>(valid.size()) - 1,
							static_cast<int>(qint64(c) * valid.size() / densityColumns)));
						const int x = kBarLeft + (typeGroups + c) * cellW
							+ (cellW - square) / 2;
						painter.fillRect(QRect(x, y, square, square),
							colorOf(m_lines.at(pick)));
					}
				}
				return;
			}
			if (even) {
				QVector<int> valid;
				for (int i = first; i < last; ++i) {
					if (skip && skip->at(i))
						continue;
					if (m_lines.at(i).length > 0)
						valid.append(i);
				}
				if (valid.isEmpty())
					return;
				const int totalW = perRow * square + std::max(0, perRow - 1) * gap;
				const int startX = kBarLeft + std::max(0, (usableEven - totalW) / 2);
				for (int k = 0; k < perRow; ++k) {
					const int pick = valid.at(std::min(static_cast<int>(valid.size()) - 1,
						static_cast<int>(qint64(k) * valid.size() / perRow)));
					const int x = startX + k * (square + gap);
					painter.fillRect(QRect(x, y, square, square),
						colorOf(m_lines.at(pick)));
				}
				return;
			}
			int counts[12][16] = {{0}};
			int sample[12][16];
			for (int b = 0; b < bins; ++b)
				for (int c = 0; c < 16; ++c)
					sample[b][c] = -1;
			for (int i = first; i < last; ++i) {
				if (skip && skip->at(i))
					continue;
				const MinimapLine &line = m_lines.at(i);
				if (line.length == 0)
					continue;
				const int category = static_cast<int>(line.category);
				if (category < 0 || category >= 16)
					continue;
				const int column = std::min<int>(line.indent / 4, bins - 1);
				if (sample[column][category] < 0)
					sample[column][category] = i;
				++counts[column][category];
			}
			for (int b = 0; b < bins; ++b) {
				int best = -1;
				for (int c = 0; c < 16; ++c) {
					if (counts[b][c] > 0 && (best < 0 || counts[b][c] > counts[b][best]))
						best = c;
				}
				if (best < 0)
					continue;
				const int x = kBarLeft + b * cellW + (cellW - square) / 2;
				painter.fillRect(QRect(x, y, square, square),
					colorOf(m_lines.at(sample[b][best])));
			}
		};

		QVector<MinimapBlock> spans = m_unitSpans;
		spans += m_blocks;
		QVector<bool> covered(count, false);
		QVector<MinimapBlock> visibleSpans;
		for (const MinimapBlock &span : spans) {
			int first = indexOfLine(span.startLine);
			int last = indexOfLine(span.endLine);
			if (last < first)
				std::swap(first, last);
			if (last >= count)
				last = count - 1;
			for (int i = first; i <= last; ++i)
				covered[i] = true;
			MinimapBlock view = span;
			view.startLine = first;
			view.endLine = last;
			visibleSpans.append(view);
		}

		// 折叠 Y 预览：构造只占 1–3 行高度，其余代码重新铺开。
		if (m_themeMode == MinimapTheme::Blocks) {
			struct VRow {
				int first = 0;
				int last = 0;
				int span = 0; ///< 0=普通行，否则为 visibleSpans 下标 + 1
				int barSpan = 0; ///< 2=同类竖条跨 2 行；-1=竖条的占位续行
				int group = 0;
				QRgb barColor = 0;
			};
			QVector<MinimapBlock> sortedSpans = visibleSpans;
			std::sort(sortedSpans.begin(), sortedSpans.end(),
				[](const MinimapBlock &a, const MinimapBlock &b) {
					return a.startLine < b.startLine;
				});
			auto glyphRowsFor = [maxRows](int length) {
				// 构造行预算：小构造 1 行，中构造 2 行，大构造 3 行。
				int rows = 1;
				if (length >= 8)
					rows = 2;
				if (length >= 24)
					rows = 3;
				return std::min(maxRows, rows);
			};
			int spanRowsTotal = 0;
			for (const MinimapBlock &span : sortedSpans)
				spanRowsTotal += glyphRowsFor(span.endLine - span.startLine + 1);
			int uncovered = 0;
			for (int i = 0; i < count; ++i) {
				if (!covered[i])
					++uncovered;
			}
			const int slotCount = std::max(1, heightPx / rowH);
			const int available = std::max(1, slotCount - spanRowsTotal);
			const int perGroup = std::max(1, (uncovered + available - 1) / available);
			QVector<VRow> vrows;
			int line = 0;
			int spanCursor = 0;
			while (line < count) {
				int nextSpan = -1;
				int nextStart = count;
				for (int s = spanCursor; s < sortedSpans.size(); ++s) {
					if (sortedSpans.at(s).startLine >= line) {
						nextSpan = s;
						nextStart = sortedSpans.at(s).startLine;
						break;
					}
				}
				if (nextSpan >= 0 && nextStart == line
					&& sortedSpans.at(nextSpan).endLine > line) {
					const MinimapBlock &span = sortedSpans.at(nextSpan);
					const int length = span.endLine - line + 1;
					const int glyphRows = glyphRowsFor(length);
					// 3 行同类（例化/过程块）压成一根竖条，只占一行高度。
					if (glyphRows >= 3) {
						int representative = -1;
						for (int i = line; i <= span.endLine && i < count; ++i) {
							if (m_lines.at(i).length > 0) {
								representative = i;
								break;
							}
						}
						if (representative >= 0) {
							QColor color = QColor::fromRgb(m_lines.at(representative).color);
							if (!color.isValid()) {
								color = QColor::fromRgb(minimapDefaultCategoryColor(
									m_lines.at(representative).category));
							}
							vrows.append(VRow{line, span.endLine, nextSpan + 1, 2,
								minimapTypeGroup(m_lines.at(representative).category),
								color.rgb()});
							vrows.append(VRow{line, span.endLine, nextSpan + 1, -1,
								minimapTypeGroup(m_lines.at(representative).category),
								color.rgb()});
							line = span.endLine + 1;
							spanCursor = nextSpan + 1;
							continue;
						}
					}
					for (int r = 0; r < glyphRows; ++r) {
						const int subFirst = line + static_cast<int>(
							qint64(r) * length / glyphRows);
						const int subLast = line + static_cast<int>(
							qint64(r + 1) * length / glyphRows) - 1;
						vrows.append(VRow{subFirst, std::max(subFirst, subLast),
							nextSpan + 1});
					}
					line = span.endLine + 1;
					spanCursor = nextSpan + 1;
					continue;
				}
				int end = std::min(count, line + perGroup);
				if (nextSpan >= 0 && nextStart > line)
					end = std::min(end, nextStart);
				if (end <= line)
					end = line + 1;
				vrows.append(VRow{line, end - 1, 0});
				line = end;
			}
			if (vrows.isEmpty()) {
				QColor lane = m_foreground;
				lane.setAlpha(20);
				painter.setPen(lane);
				painter.drawLine(kBlockLaneWidth - 1, 0, kBlockLaneWidth - 1,
					heightPx - 1);
				if (!fullWidth)
					painter.drawLine(width() - kMarkerLaneWidth, 0,
						width() - kMarkerLaneWidth, heightPx - 1);
				return;
			}
			// 视觉行超出槽数时合并相邻普通行，保证槽高 ≥ rowH，方块之间始终有纵距。
			while (vrows.size() > slotCount) {
				QVector<VRow> merged;
				merged.reserve(vrows.size());
				bool changed = false;
				for (int r = 0; r < vrows.size(); ++r) {
					if (r + 1 < vrows.size() && vrows.at(r).span == 0
						&& vrows.at(r + 1).span == 0) {
						merged.append(VRow{vrows.at(r).first, vrows.at(r + 1).last, 0});
						++r;
						changed = true;
					} else {
						merged.append(vrows.at(r));
					}
				}
				vrows = merged;
				if (!changed)
					break;
			}
			// 仍超出槽数时，从最短的构造开始合并它的行，保证行高回到 6px。
			while (vrows.size() > slotCount) {
				int best = -1;
				int bestLength = std::numeric_limits<int>::max();
				for (int r = 0; r + 1 < vrows.size(); ++r) {
					if (vrows.at(r).span <= 0 || vrows.at(r).span != vrows.at(r + 1).span
						|| vrows.at(r).barSpan != 0 || vrows.at(r + 1).barSpan != 0)
						continue;
					const MinimapBlock &span = sortedSpans.at(vrows.at(r).span - 1);
					const int length = span.endLine - span.startLine;
					if (length < bestLength) {
						bestLength = length;
						best = r;
					}
				}
				if (best < 0)
					break;
				vrows[best].last = vrows.at(best + 1).last;
				vrows.remove(best + 1);
			}
			m_foldRanges.reserve(vrows.size());
			for (const VRow &row : vrows)
				m_foldRanges.append(qMakePair(row.first, row.last));
			const double slotH = static_cast<double>(heightPx) / vrows.size();
			if (drawBand) {
				int r = 0;
				while (r < vrows.size()) {
					if (vrows.at(r).span <= 0) {
						++r;
						continue;
					}
					const int spanId = vrows.at(r).span;
					const int startRow = r;
					while (r < vrows.size() && vrows.at(r).span == spanId)
						++r;
					const MinimapBlock &span = sortedSpans.at(spanId - 1);
					QColor color = QColor::fromRgb(span.color);
					if (!color.isValid())
						color = QColor::fromRgb(minimapDefaultCategoryColor(
							span.category));
					color.setAlpha(24);
					const int y1 = static_cast<int>(std::floor(startRow * slotH));
					const int y2 = static_cast<int>(std::floor(r * slotH));
					painter.fillRect(QRect(kBarLeft, y1,
						std::max(1, width() - kMarkerLaneWidth - kBarLeft),
						std::max(1, y2 - y1)), color);
				}
			}
			for (int r = 0; r < vrows.size(); ++r) {
				const int y = static_cast<int>(std::floor(
					r * slotH + std::max(0.0, (slotH - rowH) / 2)));
				const VRow &row = vrows.at(r);
				if (row.barSpan < 0)
					continue;
				if (row.barSpan > 0) {
					// 同类 3 行压成竖条：宽度与方块相同（4px），跨 barSpan 行。
					QColor color = QColor::fromRgb(row.barColor);
					color.setAlpha(230);
					const int x = kBarLeft + row.group * cellW + (cellW - square) / 2;
					const int height = std::max(square,
						static_cast<int>(std::lround(row.barSpan * slotH)) - vgap);
					painter.fillRect(QRect(x, y, square, height), color);
					continue;
				}
				binRow(row.first, row.last + 1, y, nullptr);
			}
			QColor lane = m_foreground;
			lane.setAlpha(20);
			painter.setPen(lane);
			painter.drawLine(kBlockLaneWidth - 1, 0, kBlockLaneWidth - 1, heightPx - 1);
			if (!fullWidth)
				painter.drawLine(width() - kMarkerLaneWidth, 0,
					width() - kMarkerLaneWidth, heightPx - 1);
			return;
		}

		// 构造范围淡带（可选）。
		if (drawBand) {
			for (const MinimapBlock &span : visibleSpans) {
				if (span.endLine <= span.startLine)
					continue;
				QColor color = QColor::fromRgb(span.color);
				if (!color.isValid())
					color = QColor::fromRgb(minimapDefaultCategoryColor(span.category));
				color.setAlpha(24);
				const int y1 = static_cast<int>(static_cast<qint64>(span.startLine)
					* heightPx / count);
				const int y2 = static_cast<int>(static_cast<qint64>(span.endLine + 1)
					* heightPx / count);
				painter.fillRect(QRect(kBarLeft, y1,
					std::max(1, width() - kMarkerLaneWidth - kBarLeft),
					std::max(1, y2 - y1)), color);
			}
		}

		// 未被构造覆盖的普通行：同样 5 个缩进槽，但只取未被覆盖的采样行。
		const int rows = std::clamp(heightPx / rowH, 1, std::max(1, count));
		for (int r = 0; r < rows; ++r) {
			const int first = static_cast<int>(qint64(r) * count / rows);
			const int last = std::min(count,
				std::max(first + 1, static_cast<int>(qint64(r + 1) * count / rows)));
			bool any = false;
			for (int i = first; i < last && !any; ++i)
				any = !covered[i] && m_lines.at(i).length > 0;
			if (!any)
				continue;
			binRow(first, last, r * rowH, &covered);
		}

		// 每个构造最多 maxRows 行方块，沿构造的纵向范围均匀放。
		for (const MinimapBlock &span : visibleSpans) {
			const int first = span.startLine;
			const int last = span.endLine;
			if (last <= first)
				continue;
			const qint64 y1 = static_cast<qint64>(first) * heightPx / count;
			const qint64 y2 = static_cast<qint64>(last + 1) * heightPx / count;
			if (y2 - y1 < 2)
				continue;
			const int glyphRows = std::min(maxRows, std::max(1,
				static_cast<int>(std::lround(static_cast<double>(y2 - y1) / rowH))));
			const int window = std::max(1, (last - first + 1) / glyphRows);
			for (int k = 0; k < glyphRows; ++k) {
				const int center = first + (glyphRows == 1 ? 0
					: static_cast<int>(qint64(k) * (last - first) / (glyphRows - 1)));
				int rowFirst = std::clamp(center - window / 2, first, last);
				const int rowLast = std::min(last + 1, rowFirst + window);
				rowFirst = std::min(rowFirst, rowLast);
				// 同一构造的方块行紧贴：默认从构造起点往下排，居中模式整体居中。
				qint64 y = y1;
				if (alignCenter)
					y = y1 + std::max<qint64>(0,
						(y2 - y1 - static_cast<qint64>(glyphRows) * rowH) / 2);
				else
					y = y1 + static_cast<qint64>(k) * rowH;
				binRow(rowFirst, rowLast, static_cast<int>(y), nullptr);
			}
		}

		QColor lane = m_foreground;
		lane.setAlpha(20);
		painter.setPen(lane);
		painter.drawLine(kBlockLaneWidth - 1, 0, kBlockLaneWidth - 1, heightPx - 1);
		if (!fullWidth)
			painter.drawLine(width() - kMarkerLaneWidth, 0, width() - kMarkerLaneWidth,
				heightPx - 1);
		return;
	}

	// ---- 行条类主题：语义横条 / 聚合概览 / 视口窗口 ----
	// 三者共用“分类色 + 缩进 + 长度”的画法，区别只在视觉行高与取行方式。
	const int controlX = width() - kMarkerLaneWidth - kControlTotal + kControlGap;
	const int usableWidth = std::max(12,
		width() - kBarLeft - kMarkerLaneWidth - kControlTotal - 2);
	const auto colorOf = [](const MinimapLine &line) {
		QColor color = QColor::fromRgb(line.color);
		if (!color.isValid())
			color = QColor::fromRgb(minimapDefaultCategoryColor(line.category));
		color.setAlpha(225);
		return color;
	};
	const auto drawControlMark = [&painter, controlX](quint8 kind, int y) {
		int markWidth = 6;
		QColor mark;
		switch (kind) {
		case 1: markWidth = 8; mark = QColor(QStringLiteral("#2F6FB2")); break;
		case 2: markWidth = 11; mark = QColor(QStringLiteral("#C2185B")); break;
		case 3: markWidth = 6; mark = QColor(QStringLiteral("#8C96A5")); break;
		case 4: markWidth = 5; mark = QColor(QStringLiteral("#B58900")); break;
		default: return;
		}
		mark.setAlpha(235);
		painter.fillRect(QRect(controlX, y, markWidth, 2), mark);
	};
	int maxLen = 40;
	for (const MinimapLine &line : m_lines)
		maxLen = std::max(maxLen, static_cast<int>(line.length));
	const double scale = static_cast<double>(usableWidth) / std::clamp(maxLen, 40, 220);
	const auto drawBar = [this, &painter, &colorOf, scale, usableWidth](
		const MinimapLine &line, int y, int barHeight) {
		if (line.length == 0)
			return;
		const int indent = std::min<int>(line.indent, 26);
		const int x = kBarLeft + std::min(indent * 3 / 2, usableWidth - 2);
		int lengthPx = std::max(2, static_cast<int>(std::round(line.length * scale)));
		lengthPx = std::min(lengthPx, std::max(2, usableWidth - (x - kBarLeft)));
		painter.fillRect(QRect(x, y, lengthPx, barHeight), colorOf(line));
	};

	if (m_themeMode == MinimapTheme::Window) {
		if (count > 0) {
			const int rowH = 3;
			const int winRows = std::max(1, heightPx / rowH);
			const int bucket = std::max(1, m_linesPerBucket);
			const int center = (m_firstVisible + std::max(1, m_visibleLines) / 2) / bucket;
			const int winFirst = std::clamp(center - winRows / 2, 0,
				std::max(0, count - winRows));
			m_windowFirst = winFirst;
			m_windowRows = winRows;
			m_windowRowH = rowH;
			for (int k = 0; k < winRows; ++k) {
				const MinimapLine &line = m_lines.at(std::min(count - 1, winFirst + k));
				drawBar(line, k * rowH, 2);
				drawControlMark(line.controlKind, k * rowH);
			}
			// 左缘：窗口在整份文件中的位置（至少 10px，便于看见）。
			QColor laneBack = m_background;
			painter.fillRect(QRect(0, 0, kBlockLaneWidth, heightPx), laneBack);
			const int y1 = static_cast<int>(
				static_cast<qint64>(winFirst) * heightPx / count);
			const int y2 = static_cast<int>(
				static_cast<qint64>(winFirst + winRows) * heightPx / count);
			QColor marker = m_foreground;
			marker.setAlpha(140);
			painter.fillRect(QRect(1, y1, 4, std::max(10, y2 - y1)), marker);
		}
	} else if (m_themeMode == MinimapTheme::Aggregate) {
		// 聚合概览：固定 2px/视觉行；每行取主分类色 + 最短缩进 + 最长行。
		if (count > 0) {
			const int rows = std::max(1, paintH / 2);
			const int visualRows = std::min(count, rows);
			const auto controlRank = [](quint8 kind) {
				switch (kind) {
				case 2: return 3;
				case 1: return 2;
				case 4: return 1;
				case 3: return 0;
				default: return -1;
				}
			};
			m_foldRanges.reserve(visualRows);
			for (int r = 0; r < visualRows; ++r) {
				const int first = static_cast<int>(qint64(r) * count / visualRows);
				const int last = std::min(count, std::max(first + 1,
					static_cast<int>(qint64(r + 1) * count / visualRows)));
				m_foldRanges.append(qMakePair(first, last - 1));
				int counts[16] = {0};
				int sample[16];
				for (int c = 0; c < 16; ++c)
					sample[c] = -1;
				int maxLength = 0;
				int minIndent = 64;
				quint8 control = 0;
				for (int i = first; i < last; ++i) {
					const MinimapLine &line = m_lines.at(i);
					if (controlRank(line.controlKind) > controlRank(control))
						control = line.controlKind;
					if (line.length == 0)
						continue;
					const int category = static_cast<int>(line.category);
					if (category < 0 || category >= 16)
						continue;
					if (sample[category] < 0)
						sample[category] = i;
					++counts[category];
					maxLength = std::max(maxLength, static_cast<int>(line.length));
					minIndent = std::min(minIndent, static_cast<int>(line.indent));
				}
				int best = -1;
				for (int c = 0; c < 16; ++c) {
					if (counts[c] > 0 && (best < 0 || counts[c] > counts[best]))
						best = c;
				}
				MinimapLine row;
				if (best >= 0) {
					row = m_lines.at(sample[best]);
					row.indent = static_cast<quint16>(minIndent);
					row.length = static_cast<quint16>(maxLength);
					row.category = static_cast<MinimapCategory>(best);
				}
				row.controlKind = control;
				drawBar(row, r * 2, 2);
				drawControlMark(control, r * 2);
			}
		}
	} else if (count > 0) {
		// 语义横条：逐行绘制；短文件按 3px 下限留白，超长文件如实压缩。
		for (int i = 0; i < count; ++i) {
			const qreal y0 = static_cast<qreal>(i) * paintH / count;
			const qreal y1 = static_cast<qreal>(i + 1) * paintH / count;
			const int barHeight = std::clamp(
				static_cast<int>(std::round((y1 - y0) * 0.5)), 1, 2);
			const int y = static_cast<int>(std::floor(y0));
			drawBar(m_lines.at(i), y, barHeight);
			drawControlMark(m_lines.at(i).controlKind, y);
		}
	}

	// 轨道分隔线只做很轻的提示，不能盖过分类色；控制列左侧 3px 作为纯空白。
	QColor lane = m_foreground;
	lane.setAlpha(20);
	painter.setPen(lane);
	painter.drawLine(kBlockLaneWidth - 1, 0, kBlockLaneWidth - 1, paintH - 1);
	painter.drawLine(width() - kMarkerLaneWidth, 0, width() - kMarkerLaneWidth,
		paintH - 1);
}

void MinimapWidget::drawMarks(QPainter &painter) {
	if (m_marks.isEmpty())
		return;
	const int total = std::max(1, m_totalLines);
	const int heightPx = m_densityContentHeight > 0
		? m_densityContentHeight : std::max(1, height());
	const int markWidth = m_mode == MinimapMode::Ruler ? 3 : kMarkerWidth;
	const int x = std::max(0, width() - markWidth - 1);
	const bool foldMap = (m_themeMode == MinimapTheme::Aggregate
		|| m_themeMode == MinimapTheme::Blocks) && !m_foldRanges.isEmpty();
	const int foldRows = m_foldRanges.size();
	const int bucket = std::max(1, m_linesPerBucket);
	for (const MinimapMark &mark : m_marks) {
		int y = -1;
		if (m_mode == MinimapMode::Map && m_themeMode == MinimapTheme::Window
			&& m_windowFirst >= 0) {
			const int row = mark.line / bucket - m_windowFirst;
			if (row < 0 || row >= m_windowRows)
				continue;
			y = row * std::max(1, m_windowRowH);
		} else if (m_mode == MinimapMode::Map && foldMap) {
			const int row = std::clamp(
				static_cast<int>(static_cast<qint64>(mark.line) * foldRows / total),
				0, foldRows - 1);
			y = std::clamp(
				static_cast<int>(static_cast<qint64>(row) * heightPx / foldRows),
				0, heightPx - 1);
		} else {
			y = std::clamp(
				static_cast<int>(static_cast<qint64>(mark.line) * heightPx / total),
				0, heightPx - 1);
		}
		QColor color = QColor::fromRgb(mark.color);
		if (!color.isValid())
			color = m_foreground;
		painter.fillRect(QRect(x, y, markWidth, kMarkHeight), color);
	}
}

bool MinimapWidget::eventFilter(QObject *watched, QEvent *event) {
	if (watched == m_themeButton) {
		if (event->type() == QEvent::Enter && m_themeHideTimer)
			m_themeHideTimer->stop();
		else if (event->type() == QEvent::Leave && m_themeHideTimer)
			m_themeHideTimer->start();
	}
	return QWidget::eventFilter(watched, event);
}

bool MinimapWidget::event(QEvent *event) {
	// 主题按钮只在鼠标经过地图时出现；离开地图/按钮 5 秒后隐藏。
	// 悬停计时到点后 Qt 会发 ToolTip 事件；控件没有静态 toolTip 时默认处理会
	// 把 mouseMove 已经弹出的分类提示收掉，这里强制重弹同一条并吞掉事件。
	if (event->type() == QEvent::ToolTip && m_mode == MinimapMode::Map
		&& !m_dragging && !m_lines.isEmpty()) {
		auto *help = static_cast<QHelpEvent *>(event);
		updateHoverTooltip(help->pos(), true);
		return true;
	}
	return QWidget::event(event);
}

void MinimapWidget::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing, false);
	painter.fillRect(rect(), m_background);
	if (m_mode == MinimapMode::Map) {
		ensureContent();
		if (!m_content.isNull())
			painter.drawPixmap(rect(), m_content);
	}

	const QRect viewport = viewportRect();
	QColor viewportFill = m_selection;
	viewportFill.setAlpha(m_mode == MinimapMode::Ruler ? 90 : 45);
	QColor viewportBorder = m_foreground;
	viewportBorder.setAlpha(m_mode == MinimapMode::Ruler ? 120 : 95);
	painter.fillRect(viewport, viewportFill);
	painter.setPen(viewportBorder);
	painter.drawRect(viewport.adjusted(0, 0, -1, -1));

	drawMarks(painter);

	QColor separator = m_foreground;
	separator.setAlpha(38);
	painter.setPen(separator);
	painter.drawLine(0, 0, 0, height() - 1);
}

void MinimapWidget::resizeEvent(QResizeEvent *event) {
	QWidget::resizeEvent(event);
	if (m_themeButton) {
		m_themeButton->setGeometry(width() - m_themeButton->width() - 2, 2,
			m_themeButton->width(), m_themeButton->height());
		m_themeButton->raise();
	}
	invalidateContent();
}

void MinimapWidget::requestLineAt(int y) {
	const int line = lineAtY(y);
	if (line == m_lastRequestedLine)
		return;
	m_lastRequestedLine = line;
	emit scrollRequested(line);
}

void MinimapWidget::mousePressEvent(QMouseEvent *event) {
	if (event->button() != Qt::LeftButton) {
		event->ignore();
		return;
	}
	m_dragging = true;
	m_lastRequestedLine = -1;
	m_hoverLine = -1;
	m_hoverText.clear();
	QToolTip::hideText();
	requestLineAt(event->pos().y());
	event->accept();
}

void MinimapWidget::mouseMoveEvent(QMouseEvent *event) {
	// 按下后到释放前都处于隐式鼠标抓取；用状态位判断比读 buttons() 更稳，
	// 也覆盖合成事件/触摸板拖动时按钮位缺失的情况。
	if (m_dragging) {
		requestLineAt(event->pos().y());
		event->accept();
		return;
	}
	// 主题按钮只在鼠标进入右上角按钮区域时出现。
	if (m_mode == MinimapMode::Map && m_themeButton) {
		const QRect hotspot = m_themeButton->geometry().adjusted(-2, -2, 2, 2);
		if (hotspot.contains(event->pos())) {
			m_themeHideTimer->stop();
			if (!m_themeButton->isVisible()) {
				m_themeButton->show();
				m_themeButton->raise();
			}
		} else if (m_themeButton->isVisible()) {
			if (!m_themeHideTimer->isActive())
				m_themeHideTimer->start();
		}
	}
	updateHoverTooltip(event->pos());
	QWidget::mouseMoveEvent(event);
}

void MinimapWidget::leaveEvent(QEvent *event) {
	if (m_hoverLine >= 0 || !m_hoverText.isEmpty())
		QToolTip::hideText();
	m_hoverLine = -1;
	m_hoverText.clear();
	if (m_themeButton && m_themeButton->isVisible() && m_themeHideTimer)
		m_themeHideTimer->start();
	QWidget::leaveEvent(event);
}

void MinimapWidget::updateHoverTooltip(const QPoint &pos, bool force) {
	if (m_mode != MinimapMode::Map || m_lines.isEmpty()) {
		if (!m_hoverText.isEmpty())
			QToolTip::hideText();
		m_hoverLine = -1;
		m_hoverText.clear();
		return;
	}
	const int line = lineAtY(pos.y());
	const QString text = tooltipAtY(pos.y());
	if (!force && line == m_hoverLine && text == m_hoverText)
		return;
	m_hoverLine = line;
	m_hoverText = text;
	QToolTip::showText(mapToGlobal(pos), text, this);
}

void MinimapWidget::mouseReleaseEvent(QMouseEvent *event) {
	if (event->button() != Qt::LeftButton) {
		QWidget::mouseReleaseEvent(event);
		return;
	}
	if (m_dragging)
		requestLineAt(event->pos().y());
	m_dragging = false;
	m_lastRequestedLine = -1;
	event->accept();
}

} // namespace svedit
