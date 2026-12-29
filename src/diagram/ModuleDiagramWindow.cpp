#include "resources/FontPolicy.h"
#include "diagram/ModuleDiagramWindow.h"

#include "diagram/ElkLayoutBridge.h"
#include "diagram/ElkPortSpacing.h"
#include "diagram/ElkSimplePolish.h"
#include "diagram/ElkTargetStyle.h"
#include "diagram/ElkTopEntries.h"
#include "diagram/GridChannelRouter.h"
#include "diagram/RouteOptimizer.h"

#include "app/Theme.h"
#include "editor/EditorView.h"
#include "resources/ResourcePaths.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QElapsedTimer>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QGridLayout>
#include <QIcon>
#include <QKeyEvent>
#include <cmath>
#include <limits>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMenu>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPainterPathStroker>
#include <QEventLoop>
#include <QPointer>
#include <QProgressDialog>
#include <QScreen>
#include <QScrollArea>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include <QSplitter>
#include <QToolButton>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <atomic>
#include <thread>
#include <cmath>
#include <functional>

namespace {

/// 在后台线程执行 work，主线程循环刷新进度对话框并处理“取消”；
/// 返回 work 是否正常完成且未被取消。work 只能碰纯数据，不得访问控件。
bool runWithProgress(QWidget *parent, const QString &label,
	const std::function<bool(std::atomic<int> &, std::atomic_bool &)> &work)
{
	auto *dialog = new QProgressDialog(label, QStringLiteral("取消"), 0, 100, parent);
	dialog->setWindowModality(Qt::WindowModal);
	dialog->setMinimumDuration(150);
	dialog->setAutoClose(false);
	dialog->setAutoReset(false);
	dialog->setValue(0);
	std::atomic<int> progress{0};
	std::atomic_bool cancel{false};
	std::atomic_bool done{false};
	std::atomic_bool ok{false};
	std::thread worker([&work, &progress, &cancel, &done, &ok] {
		ok = work(progress, cancel);
		done = true;
	});
	QPointer<QProgressDialog> guard(dialog);
	while (!done.load()) {
		QApplication::processEvents(QEventLoop::AllEvents, 20);
		if (!guard) {
			cancel = true;
			break;
		}
		dialog->setValue(progress.load());
		if (dialog->wasCanceled())
			cancel = true;
		QThread::msleep(5);
	}
	worker.join();
	if (guard)
		dialog->close();
	return ok.load() && !cancel.load();
}

} // namespace

namespace svedit::diagram {
namespace {

constexpr qreal kBlockWidth = 150.0;
constexpr qreal kBlockGapX = 190.0;
constexpr qreal kBlockGapY = 28.0;
constexpr qreal kPortWidth = 120.0;
constexpr qreal kPortHeight = 28.0;
// 四边总线最多占两条车道；结构连线只在内侧区域选路。
constexpr qreal kRouteInsetX = 56.0;
constexpr qreal kRouteInsetTop = 76.0;
constexpr qreal kBusClearance = 12.0;
// ELK 目标风格（docs/模块图目标风格规格.md）：块体固定 150×96，标题在块外上方。
constexpr qreal kElkBlockHeight = 96.0;
constexpr qreal kElkAdaptiveMinHeight = 40.0;
constexpr qreal kElkPortGap = 14.0;
constexpr qreal kElkCornerR = 11.0;

int elkFaceOf(const QRectF &rect, const QPointF &point) {
	const qreal distances[4] = {
		std::abs(point.x() - rect.left()),
		std::abs(point.x() - rect.right()),
		std::abs(point.y() - rect.top()),
		std::abs(point.y() - rect.bottom())
	};
	int best = 0;
	for (int i = 1; i < 4; ++i)
		if (distances[i] < distances[best])
			best = i;
	return best;
}


/// 把未转义的 `*` 视同 `.*`（glob 习惯）；已写成 `.*` 时保持原样。
QString normalizeSearchPattern(const QString &pattern) {
	QString result;
	result.reserve(pattern.size() * 2);
	bool lastWasUnescapedDot = false;
	for (int i = 0; i < pattern.size(); ++i) {
		const QChar ch = pattern.at(i);
		if (ch == QLatin1Char('\\') && i + 1 < pattern.size()) {
			result.append(ch);
			result.append(pattern.at(++i));
			lastWasUnescapedDot = false;
			continue;
		}
		if (ch == QLatin1Char('*')) {
			if (!lastWasUnescapedDot)
				result.append(QLatin1Char('.'));
			result.append(ch);
			lastWasUnescapedDot = false;
			continue;
		}
		result.append(ch);
		lastWasUnescapedDot = ch == QLatin1Char('.');
	}
	return result;
}

/// 搜索框匹配：能用正则就按正则（不区分大小写，`*` 视同 `.*`），
/// 正则非法时回落为字面子串。
bool textMatches(const QString &pattern, const QString &text) {
	const QString trimmed = pattern.trimmed();
	if (trimmed.isEmpty())
		return true;
	const QRegularExpression expression(normalizeSearchPattern(trimmed),
		QRegularExpression::CaseInsensitiveOption);
	if (expression.isValid())
		return expression.match(text).hasMatch();
	return text.contains(trimmed, Qt::CaseInsensitive);
}

bool signalHidden(const DiagramViewState &state, const QString &name) {
	return state.hidden.contains(name);
}

QString portStateKey(const QString &instanceName, const QString &port) {
	return instanceName + QLatin1Char('|') + port;
}

QColor withAlpha(QColor color, int alpha) {
	color.setAlpha(alpha);
	return color;
}

/// UI 次要文字：前景色按比例混到底色上，保证浅色主题也不会淡到看不见。
QColor blendMuted(const QColor &foreground, const QColor &background, qreal amount = 0.68) {
	return QColor(qRound(foreground.red() * amount + background.red() * (1.0 - amount)),
		qRound(foreground.green() * amount + background.green() * (1.0 - amount)),
		qRound(foreground.blue() * amount + background.blue() * (1.0 - amount)));
}

/// 侧栏样式写死主题色：它自身带样式表，运行时切主题时 palette() 会被缓存。
QString diagramSidebarStyle(const Theme &theme) {
	const QColor panel = theme.palette.color(QPalette::Base);
	const QColor border = theme.palette.color(QPalette::Mid);
	const QColor text = theme.editor.foreground;
	return QStringLiteral(
		"QWidget#diagramSidebar { background: %1; border-left: 1px solid %2;"
		" color: %3; }"
		"QWidget#diagramSidebar QLabel { color: %3; }"
		"QWidget#diagramSidebar QCheckBox { color: %3; }"
		"QWidget#diagramSidebar QToolButton { color: %3; }"
		"QWidget#diagramSidebar QComboBox { color: %3; }")
		.arg(panel.name(), border.name(), text.name());
}

void drawArrow(QPainter &painter, const QPointF &from, const QPointF &to) {
	const QLineF line(from, to);
	if (line.length() < 2)
		return;
	const double angle = std::atan2(-line.dy(), line.dx());
	const double size = 5.0;
	const QPointF p1 = to - QPointF(std::cos(angle - M_PI / 7.0) * size,
		-std::sin(angle - M_PI / 7.0) * size);
	const QPointF p2 = to - QPointF(std::cos(angle + M_PI / 7.0) * size,
		-std::sin(angle + M_PI / 7.0) * size);
	QPolygonF head;
	head << to << p1 << p2;
	painter.setBrush(painter.pen().color());
	painter.drawPolygon(head);
}

QStringList g_bundleSearchHistory;
QStringList g_portSearchHistory;
QStringList g_moduleSearchHistory;
QStringList g_signalSearchHistory;

/// 搜索框右端的小三角：用当前文字色画三角，主题切换后随应用调色板重建。
QIcon searchHistoryArrowIcon() {
	const QColor color = QApplication::palette().color(QPalette::Text);
	QPixmap pixmap(14, 14);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(Qt::NoPen);
	painter.setBrush(color);
	QPolygonF triangle;
	triangle << QPointF(3.2, 5.2) << QPointF(10.8, 5.2) << QPointF(7.0, 10.0);
	painter.drawPolygon(triangle);
	return QIcon(pixmap);
}

/// 带历史小三角的 QLineEdit：点三角或滚轮在搜索框上滚动，弹出/关闭历史。
class SearchHistoryEdit : public QLineEdit {
public:
	SearchHistoryEdit(QStringList *history, const QString &role, QWidget *parent = nullptr)
		: QLineEdit(parent), m_history(history), m_role(role) {
		setObjectName(role + QStringLiteral("Edit"));
		QAction *arrow = addAction(searchHistoryArrowIcon(), QLineEdit::TrailingPosition);
		arrow->setObjectName(role + QStringLiteral("HistoryButton"));
		arrow->setToolTip(QStringLiteral(
			"显示搜索历史（也可在输入框上滚动鼠标滚轮）"));
		connect(arrow, &QAction::triggered, this, [this] { toggleHistory(); });
		connect(this, &QLineEdit::returnPressed, this, [this] { remember(); });
		connect(this, &QLineEdit::editingFinished, this, [this] { remember(); });
		m_rememberTimer.setSingleShot(true);
		m_rememberTimer.setInterval(1200);
		connect(&m_rememberTimer, &QTimer::timeout, this, [this] { remember(); });
		connect(this, &QLineEdit::textChanged, this,
			[this](const QString &) { m_rememberTimer.start(); });
	}

	void toggleHistory() {
		remember();
		if (m_menu && m_menu->isVisible()) {
			m_menu->close();
			return;
		}
		ensureMenu();
		rebuildHistoryMenu();
		m_menu->popup(mapToGlobal(QPoint(0, height())));
	}

	const QStringList &history() const { return *m_history; }

protected:
	void wheelEvent(QWheelEvent *event) override {
		if (event) {
			toggleHistory();
			event->accept();
		}
	}

	bool eventFilter(QObject *watched, QEvent *event) override {
		if (watched == m_menu && event->type() == QEvent::Wheel
			&& m_menu && m_menu->isVisible()) {
			m_menu->close();
			return true;
		}
		return QLineEdit::eventFilter(watched, event);
	}

private:
	void ensureMenu() {
		if (m_menu)
			return;
		m_menu = new QMenu(this);
		m_menu->setObjectName(m_role + QStringLiteral("HistoryMenu"));
		m_menu->installEventFilter(this);
	}

	void rebuildHistoryMenu() {
		m_menu->clear();
		if (!m_history || m_history->isEmpty()) {
			QAction *empty = m_menu->addAction(QStringLiteral("暂无搜索历史"));
			empty->setEnabled(false);
			return;
		}
		for (const QString &entry : *m_history) {
			QString label = entry;
			if (label.size() > 48)
				label = label.left(47) + QChar(0x2026);
			QAction *action = m_menu->addAction(label);
			action->setToolTip(entry);
			connect(action, &QAction::triggered, this, [this, entry] {
				setText(entry);
				setFocus();
				end(false);
			});
		}
		m_menu->addSeparator();
		QAction *clear = m_menu->addAction(QStringLiteral("清空历史"));
		connect(clear, &QAction::triggered, this, [this] {
			if (m_history)
				m_history->clear();
			if (m_menu)
				m_menu->close();
		});
	}

	void remember() {
		if (!m_history)
			return;
		const QString text = this->text().trimmed();
		if (text.isEmpty())
			return;
		m_history->removeAll(text);
		m_history->prepend(text);
		while (m_history->size() > 20)
			m_history->removeLast();
		if (m_menu && m_menu->isVisible())
			rebuildHistoryMenu();
	}

	QStringList *m_history = nullptr;
	QString m_role;
	QMenu *m_menu = nullptr;
	QTimer m_rememberTimer;
};

} // namespace

class ModuleDiagramCanvas : public QWidget {
public:
	ModuleDiagramCanvas(const ModuleGraph &graph, const AppSettings &settings,
		DiagramViewState *state, QWidget *parent = nullptr)
		: QWidget(parent), m_graph(graph), m_settings(settings), m_state(state) {
		setMouseTracking(true);
		setFocusPolicy(Qt::StrongFocus);
		setMinimumSize(420, 320);
		const Theme &theme = themeById(m_settings.theme);
		m_colors.background = theme.editor.background;
		m_colors.panel = theme.palette.color(QPalette::Base);
		m_colors.text = theme.editor.foreground;
		m_colors.muted = blendMuted(theme.editor.foreground, theme.editor.background);
		m_colors.border = theme.palette.color(QPalette::Mid);
		m_colors.data = theme.editor.input;
		m_colors.output = theme.editor.output;
		m_colors.link = theme.editor.portConnect;
		m_colors.header = theme.palette.color(QPalette::AlternateBase);
		m_colors.manual = QColor(QStringLiteral("#a0522d"));
		relayout();
	}

	std::function<void(const QString &, int)> locationActivated;
	std::function<void(const QString &, const QString &, int)> blockActivated;
	std::function<void(const BundleInfo &, const QPoint &)> bundleActivated;
	std::function<void(int block, const QSet<QString> &autoPorts, const QPoint &)>
		portsActivated;
	/// 接线请求：模块级（在模块块上右键）与端口级（在端口方块上右键）。
	std::function<void(int block, const QPoint &)> moduleWireRequested;
	std::function<void(int block, const QString &port, const QPoint &)> portWireRequested;
	/// 布局完成后的状态提示（如“精修：未找到更优解”）。
	std::function<void(const QString &)> statusNote;

	void refresh() {
		relayout();
		update();
	}

	/// 侧栏切换引擎/风格：只改布局相关设置，主题与筛选状态不变。
	void applySettings(const AppSettings &settings) {
		m_settings = settings;
		relayout();
	}
	/// 只改配色：不重排布局，立即重绘。
	void applyColorSettings(const AppSettings &settings) {
		m_settings = settings;
		update();
	}
	/// 运行时切主题：刷新缓存色后重绘，几何不变。
	void applyTheme(const Theme &theme) {
		m_settings.theme = theme.id;
		m_colors.background = theme.editor.background;
		m_colors.panel = theme.palette.color(QPalette::Base);
		m_colors.text = theme.editor.foreground;
		m_colors.muted = blendMuted(theme.editor.foreground, theme.editor.background);
		m_colors.border = theme.palette.color(QPalette::Mid);
		m_colors.data = theme.editor.input;
		m_colors.output = theme.editor.output;
		m_colors.link = theme.editor.portConnect;
		m_colors.header = theme.palette.color(QPalette::AlternateBase);
		m_colors.manual = QColor(QStringLiteral("#a0522d"));
		update();
	}
	const QSet<QString> &hiddenSignals() const { return m_state->hidden; }
	const QSet<QString> &shownPorts() const { return m_state->shownPorts; }
	const QSet<QString> &hiddenBlocks() const { return m_state->hiddenBlocks; }
	void restoreSignals(const QSet<QString> &hidden,
		const QSet<QString> &shownPorts,
		const QSet<QString> &hiddenBlocks) {
		m_state->hidden = hidden;
		m_state->shownPorts = shownPorts;
		m_state->hiddenBlocks = hiddenBlocks;
		refresh();
	}
	void setHiddenSignal(const QString &name, bool hidden) {
		if (hidden)
			m_state->hidden.insert(name);
		else
			m_state->hidden.remove(name);
		refresh();
	}
	void fitToViewport(const QSize &viewport) {
		if (viewport.isEmpty() || m_canvasSize.isEmpty())
			return;
		const qreal sx = qreal(viewport.width()) / m_canvasSize.width();
		const qreal sy = qreal(viewport.height()) / m_canvasSize.height();
		m_fitMode = true;
		m_zoom = std::clamp(std::min(sx, sy), 0.2, 2.6);
		resize(scaledCanvasSize());
		update();
	}

	void resetZoom() {
		m_fitMode = false;
		m_zoom = 1.0;
		resize(m_canvasSize);
		update();
	}

	/// 单击方块循环：输入线 → 输出线 → 双向 → 复位；Esc 或空白处退出。
	void advanceFocus(int block) {
		if (m_focusBlock != block || m_focusStep == 0)
			m_focusStep = 1;
		else
			m_focusStep = m_focusStep >= 3 ? 0 : m_focusStep + 1;
		m_focusBlock = m_focusStep == 0 ? -1 : block;
		update();
	}

	void resetFocus() {
		if (m_focusStep == 0 && m_focusBlock < 0)
			return;
		m_focusStep = 0;
		m_focusBlock = -1;
		update();
	}

	bool focusActive() const { return m_focusStep > 0 && m_focusBlock >= 0; }

	bool bundleIncoming(int index) const {
		if (index < 0 || index >= m_bundles.size())
			return false;
		const BundleInfo &info = m_bundles.at(index).info;
		return info.toBlock == m_focusBlock && info.toBlock >= 0;
	}

	bool bundleOutgoing(int index) const {
		if (index < 0 || index >= m_bundles.size())
			return false;
		const BundleInfo &info = m_bundles.at(index).info;
		return info.fromBlock == m_focusBlock && info.fromBlock >= 0;
	}

	bool bundleActive(int index) const {
		if (!focusActive())
			return true;
		const bool in = bundleIncoming(index);
		const bool out = bundleOutgoing(index);
		if (m_focusStep == 1)
			return in;
		if (m_focusStep == 2)
			return out;
		return in || out;
	}

	bool blockKeep(int block) const {
		if (!focusActive() || block < 0)
			return true;
		if (block == m_focusBlock)
			return true;
		for (int index = 0; index < m_bundles.size(); ++index) {
			if (!bundleActive(index))
				continue;
			const BundleInfo &info = m_bundles.at(index).info;
			if (bundleIncoming(index) && info.fromBlock == block)
				return true;
			if (bundleOutgoing(index) && info.toBlock == block)
				return true;
		}
		return false;
	}

	qreal blockOpacity(int block) const {
		return !focusActive() || blockKeep(block) ? 1.0 : 0.22;
	}

	qreal bundleOpacity(int index) const {
		return !focusActive() || bundleActive(index) ? 1.0 : 0.18;
	}

	/// 端口方块没有记录所属块：按贴面 3px 的位置反查。
	int squareOwner(const QPointF &center) const {
		for (int index = 0; index < m_blocks.size(); ++index) {
			const BlockLayout &layout = m_blocks.at(index);
			if (layout.block < 0 || !layout.rect.isValid())
				continue;
			const QRectF r = layout.rect;
			const bool insideY = center.y() >= r.top() - 0.6
				&& center.y() <= r.bottom() + 0.6;
			const bool insideX = center.x() >= r.left() - 0.6
				&& center.x() <= r.right() + 0.6;
			if ((insideY && (std::abs(center.x() - (r.left() - 3.0)) < 0.6
					|| std::abs(center.x() - (r.right() + 3.0)) < 0.6))
				|| (insideX && (std::abs(center.y() - (r.top() - 3.0)) < 0.6
					|| std::abs(center.y() - (r.bottom() + 3.0)) < 0.6)))
				return layout.block;
		}
		return -1;
	}

	/// 端口方块命中：方块 6px，给 5px 半径的容差（缩放到 100% 时手指可点）。
	/// 命中返回方块下标；多个方块重叠时取最近的。
	int portSquareAt(const QPointF &point) const {
		int best = -1;
		qreal bestDistance = 25.0; // 容差半径 5px²
		for (int i = 0; i < m_elkSquares.size(); ++i) {
			const QPointF delta = m_elkSquares.at(i) - point;
			const qreal d = delta.x() * delta.x() + delta.y() * delta.y();
			if (d < bestDistance) {
				bestDistance = d;
				best = i;
			}
		}
		return best;
	}

	/// 方块所属模块下的端口名：由束的方向（from/to）与方块所在块共同决定。
	QString portNameAt(int square) const {
		if (square < 0 || square >= m_squareOwners.size())
			return QString();
		const SquareOwner &owner = m_squareOwners.at(square);
		if (owner.edge < 0 || owner.edge >= m_bundles.size() || owner.block < 0)
			return QString();
		const BundleInfo &bundle = m_bundles.at(owner.edge).info;
		if (bundle.fromBlock == owner.block && !bundle.fromPorts.isEmpty())
			return bundle.fromPorts.first();
		if (bundle.toBlock == owner.block && !bundle.toPorts.isEmpty())
			return bundle.toPorts.first();
		return QString();
	}

	QSize scaledCanvasSize() const {
		return QSize(std::max(1, qRound(m_canvasSize.width() * m_zoom)),
			std::max(1, qRound(m_canvasSize.height() * m_zoom)));
	}

	QScrollArea *scrollArea() const {
		QWidget *viewport = parentWidget();
		return viewport ? qobject_cast<QScrollArea *>(viewport->parentWidget()) : nullptr;
	}

	QImage renderImage(qreal scale = 2.0) const {
		const QSize logical = m_canvasSize;
		QImage image(std::max(1, int(logical.width() * scale)),
			std::max(1, int(logical.height() * scale)), QImage::Format_ARGB32_Premultiplied);
		image.fill(m_colors.background);
		QPainter painter(&image);
		painter.scale(scale, scale);
		paintContent(painter);
		return image;
	}
	QSize sizeHint() const override { return m_canvasSize; }

protected:
	bool eventFilter(QObject *watched, QEvent *event) override {
		if (m_fitMode && event->type() == QEvent::Resize) {
			if (auto *viewport = qobject_cast<QWidget *>(watched))
				fitToViewport(viewport->size());
		}
		return QWidget::eventFilter(watched, event);
	}

	void paintEvent(QPaintEvent *) override {
		QPainter painter(this);
		painter.fillRect(rect(), m_colors.background);
		painter.scale(m_zoom, m_zoom);
		paintContent(painter);
	}

	void wheelEvent(QWheelEvent *event) override {
		const qreal factor = event->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12;
		const qreal next = std::clamp(m_zoom * factor, 0.35, 2.6);
		if (qFuzzyCompare(next, m_zoom))
			return;
		m_fitMode = false;
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
		const QPointF cursor = event->position();
#else
		const QPointF cursor = event->posF();
#endif
		QScrollArea *area = scrollArea();
		const int oldH = area ? area->horizontalScrollBar()->value() : 0;
		const int oldV = area ? area->verticalScrollBar()->value() : 0;
		const QPointF viewportPos = cursor - QPointF(oldH, oldV);
		const QPointF logical = cursor / m_zoom;
		m_zoom = next;
		resize(scaledCanvasSize());
		if (area) {
			area->horizontalScrollBar()->setValue(
				qRound(logical.x() * m_zoom - viewportPos.x()));
			area->verticalScrollBar()->setValue(
				qRound(logical.y() * m_zoom - viewportPos.y()));
		}
		update();
	}

	void mousePressEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton)
			return;
		const QPointF point = event->pos() / m_zoom;
		const int bundle = bundleAt(point);
		if (bundle >= 0) {
			resetFocus();
			if (bundleActivated)
				bundleActivated(m_bundles.at(bundle).info, event->globalPos());
			return;
		}
		const int block = blockAt(point);
		if (block >= 0) {
			advanceFocus(m_hitBlocks.at(block).block);
			return;
		}
		resetFocus();
		if (hitAt(point, true))
			return;
		m_panning = true;
		// 用全局坐标：滚动条移动会改变画布局部坐标，局部位移会把滚动量重复计入。
		m_panStartGlobal = event->globalPos();
		if (QScrollArea *area = scrollArea()) {
			m_panOrigin = QPointF(area->horizontalScrollBar()->value(),
				area->verticalScrollBar()->value());
		} else {
			m_panOrigin = QPointF();
		}
		setCursor(Qt::ClosedHandCursor);
	}

	void mouseMoveEvent(QMouseEvent *event) override {
		if (m_panning) {
			if (QScrollArea *area = scrollArea()) {
				const QPoint delta = event->globalPos() - m_panStartGlobal;
				area->horizontalScrollBar()->setValue(
					qRound(m_panOrigin.x()) - delta.x());
				area->verticalScrollBar()->setValue(
					qRound(m_panOrigin.y()) - delta.y());
			}
			return;
		}
		const QPointF logical = event->pos() / m_zoom;
		const int hover = bundleAt(logical);
		if (hover != m_hoverBundle) {
			m_hoverBundle = hover;
			update();
		}
		QString hoverToolTip;
		const int hoveredBlock = blockAt(logical);
		if (hoveredBlock >= 0) {
			const BlockInfo &block = m_graph.blocks.at(m_hitBlocks.at(hoveredBlock).block);
			int ins = 0;
			int outs = 0;
			for (const PortInfo &port : block.ports) {
				if (port.direction == QLatin1String("output"))
					++outs;
				else
					++ins;
			}
			hoverToolTip = QStringLiteral("%1\n%2 入 · %3 出")
				.arg(block.moduleName + (block.unresolved
					? QStringLiteral("  [未解析]") : QString()))
				.arg(ins).arg(outs);
		}
		if (hoverToolTip != toolTip())
			setToolTip(hoverToolTip);
		setCursor(hover >= 0 || hitAt(logical, false)
			? Qt::PointingHandCursor : Qt::OpenHandCursor);
	}

	void keyPressEvent(QKeyEvent *event) override {
		if (event->key() == Qt::Key_Escape) {
			resetFocus();
			return;
		}
		QWidget::keyPressEvent(event);
	}

	void leaveEvent(QEvent *) override {
		if (m_hoverBundle >= 0) {
			m_hoverBundle = -1;
			update();
		}
		setCursor(Qt::OpenHandCursor);
	}

	void mouseReleaseEvent(QMouseEvent *event) override {
		if (event->button() == Qt::LeftButton && m_panning) {
			m_panning = false;
			setCursor(Qt::OpenHandCursor);
		}
	}

	void mouseDoubleClickEvent(QMouseEvent *event) override {
		if (event->button() != Qt::LeftButton)
			return;
		const QPointF point = event->pos() / m_zoom;
		const int block = blockAt(point);
		if (block < 0)
			return;
		const HitBlock &hit = m_hitBlocks.at(block);
		resetFocus();
		if (locationActivated)
			locationActivated(hit.file, hit.line);
	}

	void contextMenuEvent(QContextMenuEvent *event) override {
		const QPointF point = event->pos() / m_zoom;
		// 端口方块优先：右键落在端口方块上时给「从此端口接线…」，不落到整块的菜单。
		if (const int square = portSquareAt(point); square >= 0) {
			const SquareOwner &owner = m_squareOwners.at(square);
			const QString portName = portNameAt(square);
			if (owner.block >= 0 && owner.block < m_graph.blocks.size()
				&& !portName.isEmpty()) {
				const BlockInfo &block = m_graph.blocks.at(owner.block);
				QMenu portMenu(this);
				QAction *wireFrom = portMenu.addAction(
					QStringLiteral("从此端口接线…"));
				wireFrom->setToolTip(QStringLiteral("把 %1.%2 连到另一个模块")
					.arg(block.instanceName, portName));
				portMenu.addSeparator();
				QAction *ports = nullptr;
				if (!block.ports.isEmpty())
					ports = portMenu.addAction(QStringLiteral("查看端口清单"));
				QAction *jump = portMenu.addAction(QStringLiteral("跳转到例化代码"));
				const QAction *chosen = portMenu.exec(event->globalPos());
				if (chosen == wireFrom && portWireRequested)
					portWireRequested(owner.block, portName, event->globalPos());
				else if (ports && chosen == ports && portsActivated) {
					QSet<QString> autoKeys;
					const QString prefix = block.instanceName + QLatin1Char('|');
					for (const QString &key : m_autoPortKeys) {
						if (key.startsWith(prefix))
							autoKeys.insert(key);
					}
					portsActivated(owner.block, autoKeys, event->globalPos());
				} else if (chosen == jump && locationActivated)
					locationActivated(block.file, block.line);
				return;
			}
		}
		const int block = blockAt(point);
		if (block < 0)
			return;
		const HitBlock &hit = m_hitBlocks.at(block);
		QMenu menu(this);
		QAction *ports = nullptr;
		if (!m_graph.blocks.at(hit.block).ports.isEmpty())
			ports = menu.addAction(QStringLiteral("查看端口清单"));
		QAction *jump = menu.addAction(QStringLiteral("跳转到例化代码"));
		QAction *draw = menu.addAction(QStringLiteral("绘制此模块的模块图"));
		menu.addSeparator();
		QAction *wireUp = menu.addAction(QStringLiteral("接线到其他模块…"));
		wireUp->setToolTip(QStringLiteral("为 %1 增加端口并连到另一个模块")
			.arg(hit.module));
		const QAction *chosen = menu.exec(event->globalPos());
		if (chosen == jump && locationActivated)
			locationActivated(hit.file, hit.line);
		else if (chosen == draw && blockActivated)
			blockActivated(hit.module, hit.file, hit.line);
		else if (chosen == wireUp && moduleWireRequested)
			moduleWireRequested(hit.block, event->globalPos());
		else if (ports && chosen == ports && portsActivated) {
			QSet<QString> autoKeys;
			const QString prefix = m_graph.blocks.at(hit.block).instanceName
				+ QLatin1Char('|');
			for (const QString &key : m_autoPortKeys) {
				if (key.startsWith(prefix))
					autoKeys.insert(key);
			}
			portsActivated(hit.block, autoKeys, event->globalPos());
		}
	}

private:
	struct Colors {
		QColor background;
		QColor panel;
		QColor text;
		QColor muted;
		QColor border;
		QColor data;
		QColor output;
		QColor link;
		QColor header;
		QColor manual;
	};
	struct BlockLayout {
		QRectF rect;
		QString elkTitle;   ///< ELK 目标风格的短名（去 u_<模块>_ 公共前缀）
		int block = -1;
		QHash<QString, QPointF> leftAnchors;
		QHash<QString, QPointF> rightAnchors;
		QVector<QPair<QString, QPointF>> leftLabels;
		QVector<QPair<QString, QPointF>> rightLabels;
	};

	struct BundleLayout {
		BundleInfo info;
		QColor styleColor;      ///< ELK 目标风格线色（mm=源模块暖色；io 蓝/绿）
		QVector<QPointF> poly;  ///< 折线（箭头方向与端点语义用）
		bool elkInput = false;  ///< io 线：顶层输入（箭头指模块）
		QPointF start;
		QPointF end;
		QPointF arrowTip;
		QPointF arrowDir{1, 0};
		QLineF startBar;
		QLineF endBar;
		QString caption;
		QRectF captionRect;
		bool rightward = true;
		bool drawArrow = true;
		bool boundary = false;
		bool output = false;
		QVector<int> highlightBlocks;
		QPainterPath path;
		QPainterPath hitPath;
	};
	struct HitBlock {
		QRectF rect;
		QString module;
		QString file;
		int line = 0;
		int block = -1;
	};

	void relayout() {
		resetFocus();
		if (statusNote)
			statusNote(QString());
		const int count = m_graph.blocks.size();
		m_elkMode = false;
		m_elkBars.clear();
		m_elkSquares.clear();
		m_squareOwners.clear();
		m_blocks.clear();
		m_blocks.resize(count);
		m_bundles.clear();
		m_hoverBundle = -1;
		m_hitBlocks.clear();

		// 先定束：束决定参与布局的模块与连线。
		QSet<QString> individualNets;
		const QVector<BundleInfo> bundles = buildBundles(m_graph, m_state->hidden,
			QSet<QString>(), &individualNets, m_state->hiddenBlocks);
		// ELK 画布把“单网束”也画成一条线：未成束的单根网络按 minNets=1 重新聚合，
		// 否则只有零散单线的模块图会是空的（只剩图例）。
		const QVector<BundleInfo> displayBundles = buildBundles(m_graph, m_state->hidden,
			QSet<QString>(), nullptr, m_state->hiddenBlocks, 1);
		m_autoPortKeys.clear();
		// 引擎：网格精修 / ELK（快速或精修）；两套都失败时保留空画布。
		if (m_settings.diagramScheme == QLatin1String("grid")
			&& runGridRelayout(displayBundles))
			return;
		if (runElkRelayout(displayBundles))
			return;
		m_canvasSize = QSize(760, 420);
		if (m_fitMode) {
			if (QScrollArea *area = scrollArea())
				fitToViewport(area->viewport()->size());
			else
				resize(scaledCanvasSize());
		} else {
			resize(scaledCanvasSize());
		}
		updateGeometry();
	}

	/// ELK 引擎路径（目标风格）：块间束建为 ELK 图（块级边，无 IO 点节点），
	/// 顶层 IO 走每模块就近条；ELK 回填坐标后交给 ElkTargetStyle 做端口方块/
	/// 条放置/线端语义后处理。规则见 docs/模块图目标风格规格.md。
	/// 细线（未成束网络）与行内错落不在本路径——ELK 模式只画束与 IO 条。
	/// 网格精修：4×3 摆放 + 独立通道路由 + 端口/车道后处理。
	bool runGridRelayout(const QVector<BundleInfo> &bundles) {
		const int count = m_graph.blocks.size();
		QSet<int> visible;
		for (const BundleInfo &bundle : bundles) {
			if (bundle.fromBlock >= 0)
				visible.insert(bundle.fromBlock);
			if (bundle.toBlock >= 0)
				visible.insert(bundle.toBlock);
		}
		if (visible.isEmpty())
			return false;

		const bool titlesBelow = m_settings.diagramTitlePosition == QLatin1String("bottom");
		constexpr int columns = 4;
		constexpr qreal columnGap = 140.0;
		constexpr qreal rowGap = 140.0;
		QVector<int> order;
		for (int i = 0; i < count; ++i)
			if (visible.contains(i))
				order.append(i);

		QVector<diagram::ElkStyleBlock> styleBlocks;
		QVector<diagram::GridRouterBlock> routerBlocks;
		for (int position = 0; position < order.size(); ++position) {
			const int i = order.at(position);
			BlockLayout &layout = m_blocks[i];
			layout.block = i;
			layout.rect = QRectF((position % columns) * (kBlockWidth + columnGap),
				(position / columns) * (kElkBlockHeight + rowGap),
				kBlockWidth, kElkBlockHeight);
			const BlockInfo &block = m_graph.blocks.at(i);
			QString shortName = block.instanceName;
			const QString prefix = QStringLiteral("u_") + m_graph.moduleName
				+ QLatin1Char('_');
			if (shortName.startsWith(prefix))
				shortName.remove(0, prefix.size());
			layout.elkTitle = shortName;
			diagram::ElkStyleBlock sb;
			sb.index = i;
			sb.rect = layout.rect;
			sb.title = shortName;
			QFont titleFont = diagramFont(QApplication::font());
			titleFont.setBold(true);
			const QFontMetricsF titleMetrics(titleFont);
			sb.titleWidth = std::min(titleMetrics.horizontalAdvance(shortName),
				kBlockWidth + 30.0);
			styleBlocks.append(sb);
			routerBlocks.append({ i, layout.rect, shortName });
		}

		QVector<diagram::GridRouterBundle> routerBundles;
		for (int i = 0; i < bundles.size(); ++i) {
			const BundleInfo &bundle = bundles.at(i);
			if (bundle.fromBlock < 0 || bundle.toBlock < 0)
				continue;
			routerBundles.append({ i, bundle.fromBlock, bundle.toBlock });
		}
		diagram::GridChannelRouter router(routerBlocks, routerBundles);
		const diagram::GridRouterResult routed = router.run();
		QHash<int, QVector<QPointF>> paths;
		{
			QVector<diagram::OptimizeEdge> optimizable;
			for (const diagram::GridRouterBundle &bundle : routerBundles) {
				const QVector<QPointF> path = routed.paths.value(bundle.index);
				if (path.size() >= 2)
					optimizable.append({ bundle.index, bundle.from, bundle.to, path });
			}
			diagram::RouteOptimizer optimizer(styleBlocks, optimizable, titlesBelow);
			QHash<int, QVector<QPointF>> optimized;
			const bool completed = runWithProgress(this,
				QStringLiteral("正在精修端口/车道…"),
				[&optimizer, &optimized](std::atomic<int> &progress,
					std::atomic_bool &cancel) {
					diagram::RouteOptimizer::RunControl control;
					control.progress = &progress;
					control.cancel = &cancel;
					optimized = optimizer.run(control);
					return true;
				});
			if (!completed) {
				if (statusNote)
					statusNote(QStringLiteral("精修已取消"));
			} else {
				paths = optimized;
			}
			// 优化器可能整组拒绝：退回路由结果。
			for (const diagram::GridRouterBundle &bundle : routerBundles) {
				if (!paths.contains(bundle.index))
					paths.insert(bundle.index, routed.paths.value(bundle.index));
			}
		}

		QVector<diagram::ElkStyleEdge> styleEdges;
		for (int i = 0; i < bundles.size(); ++i) {
			const BundleInfo &bundle = bundles.at(i);
			diagram::ElkStyleEdge se;
			se.index = i;
			se.fromBlock = bundle.fromBlock;
			se.toBlock = bundle.toBlock;
			se.boundary = bundle.fromBlock < 0 || bundle.toBlock < 0;
			se.output = bundle.kind == BundleKind::BlockToTopOutput;
			if (!se.boundary)
				se.raw = paths.value(i);
			styleEdges.append(se);
		}
		if (m_settings.diagramTitleInside)
			diagram::reattachTopEntries(styleBlocks, styleEdges, true, titlesBelow);
		const diagram::ElkTargetStyleResult style =
			diagram::elkTargetStyleLayout(styleBlocks, styleEdges, titlesBelow,
				m_settings.diagramTitleInside);
		return applyElkStyle(style, bundles);
	}

	bool runElkRelayout(const QVector<BundleInfo> &bundles) {
		const int count = m_graph.blocks.size();
		m_blocks.clear();
		m_blocks.resize(count);
		m_bundles.clear();
		m_hoverBundle = -1;
		m_hitBlocks.clear();
		m_elkBars.clear();
		m_elkSquares.clear();
		m_squareOwners.clear();

		QSet<int> visibleBlocks;
		for (const BundleInfo &bundle : bundles) {
			if (bundle.fromBlock >= 0)
				visibleBlocks.insert(bundle.fromBlock);
			if (bundle.toBlock >= 0)
				visibleBlocks.insert(bundle.toBlock);
		}

		const QString scheme = m_settings.diagramScheme;
		const bool adaptive = m_settings.diagramAdaptiveHeight
			&& scheme != QLatin1String("grid");
		const bool simple = scheme == QLatin1String("simple");
		const bool refine = scheme == QLatin1String("refine");
		const bool titleInside = m_settings.diagramTitleInside;
		const bool titlesBelow =
			m_settings.diagramTitlePosition == QLatin1String("bottom");

		QMap<int, QSizeF> sizes;
		for (int i = 0; i < count; ++i) {
			if (visibleBlocks.contains(i))
				sizes.insert(i, QSizeF(kBlockWidth, kElkBlockHeight));
		}
		const auto buildGraph = [&] {
			diagram::ElkEngineGraph graph;
			for (int i = 0; i < count; ++i) {
				if (!visibleBlocks.contains(i))
					continue;
				diagram::ElkEngineNode node;
				node.id = QString::number(i);
				node.size = sizes.value(i, QSizeF(kBlockWidth, kElkBlockHeight));
				graph.nodes.append(node);
			}
			// 只有块间束参与布局；顶层 IO 由就近条表达，不进 ELK 图。
			for (int i = 0; i < bundles.size(); ++i) {
				const BundleInfo &bundle = bundles.at(i);
				if (bundle.fromBlock < 0 || bundle.toBlock < 0)
					continue;
				diagram::ElkEngineEdge edge;
				edge.id = QStringLiteral("m%1").arg(i);
				edge.source = QString::number(bundle.fromBlock);
				edge.target = QString::number(bundle.toBlock);
				graph.edges.append(edge);
			}
			return graph;
		};

		m_elkEngine.setScriptPath(ResourcePaths::elkBundleFile());
		diagram::ElkEngineResult result;
		if (adaptive) {
			for (int iteration = 0; iteration < 5; ++iteration) {
				result = m_elkEngine.run(buildGraph());
				if (!result.ok) {
					m_blocks.clear();
					m_blocks.resize(count);
					return false;
				}
				QMap<int, QRectF> rects;
				for (auto it = sizes.cbegin(); it != sizes.cend(); ++it) {
					rects.insert(it.key(), QRectF(result.nodePositions.value(
						QString::number(it.key())), it.value()));
				}
				QMap<int, int> faceCounts;
				for (int i = 0; i < bundles.size(); ++i) {
					const BundleInfo &bundle = bundles.at(i);
					if (bundle.fromBlock < 0 || bundle.toBlock < 0)
						continue;
					const QVector<QPointF> path = result.edgePaths.value(
						QStringLiteral("m%1").arg(i));
					if (path.size() < 2)
						continue;
					for (int at : { 0, 1 }) {
						const int block = at == 0 ? bundle.fromBlock : bundle.toBlock;
						const QPointF point = at == 0 ? path.first() : path.last();
						if (!rects.contains(block))
							continue;
						const int face = elkFaceOf(rects.value(block), point);
						if (face == 0 || face == 1)
							faceCounts[block] += 1;
					}
				}
				bool changed = false;
				for (auto it = sizes.begin(); it != sizes.end(); ++it) {
					const int faces = faceCounts.value(it.key(), 0);
					const qreal height = faces <= 0 ? kElkBlockHeight
						: std::max(kElkAdaptiveMinHeight,
							(faces - 1) * kElkPortGap + 9.0);
					if (std::abs(height - it.value().height()) > 0.5) {
						it.value().setHeight(height);
						changed = true;
					}
				}
				if (!changed)
					break;
			}
		} else {
			result = m_elkEngine.run(buildGraph());
			if (!result.ok) {
				m_blocks.clear();
				m_blocks.resize(count);
				return false;
			}
		}

		QVector<diagram::ElkStyleBlock> styleBlocks;
		QVector<diagram::ElkStyleEdge> styleEdges;
		for (int i = 0; i < count; ++i) {
			if (!visibleBlocks.contains(i))
				continue;
			const QPointF pos = result.nodePositions.value(QString::number(i));
			const QSizeF size = sizes.value(i, QSizeF(kBlockWidth, kElkBlockHeight));
			BlockLayout &layout = m_blocks[i];
			layout.block = i;
			layout.rect = QRectF(pos, size);
			const BlockInfo &block = m_graph.blocks.at(i);
			QString shortName = block.instanceName;
			const QString prefix = QStringLiteral("u_") + m_graph.moduleName
				+ QLatin1Char('_');
			if (shortName.startsWith(prefix))
				shortName.remove(0, prefix.size());
			layout.elkTitle = shortName;
			diagram::ElkStyleBlock sb;
			sb.index = i;
			sb.rect = layout.rect;
			sb.title = shortName;
			QFont titleFont = diagramFont(QApplication::font());
			titleFont.setBold(true);
			const QFontMetricsF titleMetrics(titleFont);
			sb.titleWidth = std::min(titleMetrics.horizontalAdvance(shortName),
				size.width() + 30.0);
			styleBlocks.append(sb);
		}
		for (int i = 0; i < bundles.size(); ++i) {
			const BundleInfo &bundle = bundles.at(i);
			diagram::ElkStyleEdge se;
			se.index = i;
			se.fromBlock = bundle.fromBlock;
			se.toBlock = bundle.toBlock;
			se.boundary = bundle.fromBlock < 0 || bundle.toBlock < 0;
			se.output = bundle.kind == BundleKind::BlockToTopOutput;
			if (!se.boundary)
				se.raw = result.edgePaths.value(QStringLiteral("m%1").arg(i));
			styleEdges.append(se);
		}

		if (refine) {
			QVector<diagram::OptimizeEdge> optimizable;
			QHash<int, QVector<QPointF>> rawPaths;
			for (const diagram::ElkStyleEdge &edge : styleEdges) {
				if (edge.boundary || edge.raw.size() < 2)
					continue;
				diagram::OptimizeEdge item;
				item.id = edge.index;
				item.from = edge.fromBlock;
				item.to = edge.toBlock;
				item.path = edge.raw;
				optimizable.append(item);
				rawPaths.insert(edge.index, edge.raw);
			}
			if (!optimizable.isEmpty()) {
				diagram::RouteOptimizer optimizer(styleBlocks, optimizable, titlesBelow);
				QHash<int, QVector<QPointF>> optimized;
				const bool completed = runWithProgress(this,
					QStringLiteral("正在精修端口/车道…"),
					[&optimizer, &optimized](std::atomic<int> &progress,
						std::atomic_bool &cancel) {
						diagram::RouteOptimizer::RunControl control;
						control.progress = &progress;
						control.cancel = &cancel;
						optimized = optimizer.run(control);
						return true;
					});
				if (!completed) {
					if (statusNote)
						statusNote(QStringLiteral("精修已取消"));
				} else {
					for (diagram::ElkStyleEdge &edge : styleEdges) {
						if (!edge.boundary && optimized.contains(edge.index))
							edge.raw = optimized.value(edge.index);
					}
					if (statusNote) {
						const bool changed = optimized != rawPaths;
						statusNote(changed ? QStringLiteral("精修：已应用")
							: QStringLiteral("精修：未找到更优解"));
					}
				}
			}
		}

		if (titleInside) {
			const diagram::ElkTopEntriesReport top = diagram::reattachTopEntries(
				styleBlocks, styleEdges, true, titlesBelow);
			Q_UNUSED(top);
		}
		if (adaptive) {
			const diagram::ElkPortSpacingReport spacing = diagram::spaceElkPorts(
				styleBlocks, styleEdges, kElkPortGap);
			if (!spacing.notes.isEmpty() && statusNote)
				statusNote(spacing.notes.first());
		}
		if (simple) {
			const diagram::ElkSimplePolishReport polish = diagram::polishElkSimple(
				styleBlocks, styleEdges, titleInside, titlesBelow);
			if (qEnvironmentVariableIsSet("SVEDIT_DEBUG_SIMPLE")
				&& (polish.shortStart || polish.shortEnd || polish.lineConflicts))
				qWarning("简修诊断：首弯不足 %d、末弯不足 %d、线距冲突 %d",
					polish.shortStart, polish.shortEnd, polish.lineConflicts);
			if (statusNote && (polish.shortStart || polish.shortEnd
					|| polish.lineConflicts))
				statusNote(QStringLiteral("简修：首弯不足 %1、末弯不足 %2、线距冲突 %3")
					.arg(polish.shortStart).arg(polish.shortEnd)
					.arg(polish.lineConflicts));
		}

		const diagram::ElkTargetStyleResult style =
			diagram::elkTargetStyleLayout(styleBlocks, styleEdges, titlesBelow,
				titleInside);
		if (qEnvironmentVariableIsSet("SVEDIT_DEBUG_BARS")) {
			for (const diagram::ElkStyleBar &bar : style.bars)
				qWarning("UNIT 条 块%d %s rect=(%.0f,%.0f %.0fx%.0f)", bar.block,
					bar.input ? "in" : "out", bar.rect.x(), bar.rect.y(),
					bar.rect.width(), bar.rect.height());
		}
		return applyElkStyle(style, bundles);
	}

	/// 目标风格几何落地：线、视口、命中块、条与方块。
	bool applyElkStyle(const diagram::ElkTargetStyleResult &style,
		const QVector<BundleInfo> &bundles) {
		const int count = m_graph.blocks.size();
		if (style.titleCrossings > 0)
			qWarning("模块图标题带穿越 %d 处（尽量级）", style.titleCrossings);
		if (!style.violations.isEmpty()) {
			// 几何断言违规不阻塞绘制，但必须可见——规格要求发布图全绿。
			qWarning("模块图目标风格断言违规：%d 项", style.violations.size());
			for (const QString &issue : style.violations)
				qWarning("  %s", qPrintable(issue));
		}

		for (const diagram::ElkStyleLine &line : style.lines) {
			const BundleInfo &info = bundles.at(line.edgeIndex);
			BundleLayout bl;
			bl.info = info;
			bl.poly = line.pts;
			bl.styleColor = line.color;
			bl.elkInput = line.input;
			bl.path = diagram::elkStyleRoundedPath(line.pts, kElkCornerR);
			QPainterPathStroker stroker;
			stroker.setWidth(8);
			bl.hitPath = stroker.createStroke(bl.path);
			bl.start = line.pts.first();
			bl.end = line.pts.last();
			bl.boundary = line.boundary;
			bl.output = info.kind == BundleKind::BlockToTopOutput;
			bl.rightward = bl.end.x() >= bl.start.x();
			bl.drawArrow = true;
			bl.arrowTip = bl.end;
			const QPointF tail = line.pts.at(line.pts.size() - 2);
			const QPointF dir = bl.end - tail;
			const qreal len = std::sqrt(dir.x() * dir.x() + dir.y() * dir.y());
			bl.arrowDir = len > 0.001 ? QPointF(dir.x() / len, dir.y() / len)
				: QPointF(1, 0);
			bl.highlightBlocks.append(info.fromBlock);
			bl.highlightBlocks.append(info.toBlock);
			m_bundles.append(bl);
		}
		// 视口：按全部几何求界（含 ELK 绕页路线/条/方块），标题区预留 90px。
		const QRectF bounds = style.bounds;
		const QPointF origin(30.0 - bounds.left(), 90.0 - bounds.top());
		for (int i = 0; i < count; ++i) {
			if (m_blocks.at(i).block < 0)
				continue;
			m_blocks[i].rect.translate(origin);
			const BlockInfo &block = m_graph.blocks.at(i);
			HitBlock hit;
			hit.rect = m_blocks.at(i).rect;
			hit.module = block.moduleName;
			hit.file = block.file;
			hit.line = block.line;
			hit.block = i;
			m_hitBlocks.append(hit);
		}
		QPainterPathStroker stroker;
		stroker.setWidth(8);
		for (BundleLayout &bl : m_bundles) {
			for (QPointF &p : bl.poly)
				p += origin;
			bl.path.translate(origin);
			bl.hitPath = stroker.createStroke(bl.path);
			bl.start += origin;
			bl.end += origin;
			bl.arrowTip += origin;
		}
		m_elkBars.clear();
		for (const diagram::ElkStyleBar &bar : style.bars) {
			ElkStyleBar translated = bar;
			translated.rect.translate(origin);
			m_elkBars.append(translated);
		}
		m_elkSquares.clear();
		m_squareOwners.clear();
		m_squareOwners.clear();
		for (const diagram::ElkStyleSquare &sq : style.squares) {
			m_elkSquares.append(sq.center + origin);
			m_squareOwners.append(SquareOwner{sq.edgeIndex, sq.block});
		}

		m_canvasSize = QSize(std::max(760, int(bounds.width()) + 60),
			std::max(420, int(bounds.height()) + 120));
		m_elkMode = true;
		updateGeometry();
		return true;
	}
	/// ELK 目标风格绘制：条 → 块（标题在外）→ 线 → 方块 → 箭头 → 图例。
	/// 顺序即 z-order：线永不盖箭头，方块贴块缘外。
	void paintElkContent(QPainter &painter, const QFont &ui, const QFont &mono) const {
		Q_UNUSED(mono);
		const auto overrideColor = [](const QString &value, const QColor &fallback) {
			const QColor color(value);
			return color.isValid() ? color : fallback;
		};
		const QColor inputBusColor = overrideColor(m_settings.diagramInputBusColor,
			diagram::elkStyleInputColor());
		const QColor outputBusColor = overrideColor(m_settings.diagramOutputBusColor,
			diagram::elkStyleOutputColor());
		const QColor inputLineColor = overrideColor(m_settings.diagramInputLineColor,
			diagram::elkStyleInputColor());
		const QColor outputLineColor = overrideColor(m_settings.diagramOutputLineColor,
			diagram::elkStyleOutputColor());
		const bool darkPanel = m_colors.panel.lightness() < 128;
		const qreal barTint = darkPanel ? 0.30 : 0.18;
		const QColor inputBarFill = m_settings.diagramInputBusColor.isEmpty()
			? QColor(0xd8, 0xe6, 0xf8) : blendMuted(inputBusColor, m_colors.panel, barTint);
		const QColor outputBarFill = m_settings.diagramOutputBusColor.isEmpty()
			? QColor(0xdd, 0xf0, 0xe2) : blendMuted(outputBusColor, m_colors.panel, barTint);
		const auto blockFillColor = [this, darkPanel]() {
			if (m_settings.diagramBlockFill == QLatin1String("elegant"))
				return darkPanel ? QColor(0x3a, 0x35, 0x60) : QColor(0xd9, 0xd6, 0xf6);
			if (m_settings.diagramBlockFill == QLatin1String("custom")) {
				const QColor custom(m_settings.diagramBlockFillCustom);
				if (custom.isValid())
					return custom;
			}
			return m_colors.panel;
		};
		const auto blockBorderColor = [this](bool unresolved) {
			if (unresolved)
				return m_colors.manual;
			if (m_settings.diagramBlockFill == QLatin1String("elegant"))
				return QColor(0x8f, 0x93, 0xd9);
			return m_colors.border;
		};
		const auto bundleLineColor = [this, inputLineColor, outputLineColor](
			const BundleLayout &bundle) {
			if (bundle.elkInput || bundle.info.kind == BundleKind::TopInputToBlock
				|| bundle.info.kind == BundleKind::TopInputBus)
				return inputLineColor;
			if (bundle.boundary || bundle.output
				|| bundle.info.kind == BundleKind::BlockToTopOutput
				|| bundle.info.kind == BundleKind::TopOutputBus)
				return outputLineColor;
			return bundle.styleColor.isValid() ? bundle.styleColor
				: (bundle.elkInput ? inputLineColor : outputLineColor);
		};
		// IO 条
		for (const ElkStyleBar &bar : m_elkBars) {
			painter.setOpacity(blockOpacity(bar.block));
			painter.setPen(QPen(bar.input ? inputBusColor : outputBusColor, 1.4));
			painter.setBrush(bar.input ? inputBarFill : outputBarFill);
			painter.drawRoundedRect(bar.rect, 3, 3);
		}
		// 块体 + 标题（标题在块外上方，标题带即据此避让）
		for (const BlockLayout &layout : m_blocks) {
			if (layout.block < 0 || !layout.rect.isValid())
				continue;
			const BlockInfo &block = m_graph.blocks.at(layout.block);
			painter.setPen(QPen(blockBorderColor(block.unresolved),
				block.unresolved ? 1.2 : 1.0,
				block.unresolved ? Qt::DashLine : Qt::SolidLine));
			painter.setOpacity(blockOpacity(layout.block));
			painter.setBrush(blockFillColor());
			painter.drawRoundedRect(layout.rect, 3, 3);
			QFont titleFont = ui;
			titleFont.setBold(true);
			painter.setPen(m_colors.text);
			// 标题按实测宽居中、不裁剪（Qt5 字体更宽，矩形绘制会截断长实例名）；
			// 超出块宽 +30 时按比例缩字号，避免相邻长标题互相压字。
			const QFontMetricsF titleMetrics(titleFont);
			const qreal titleRaw = titleMetrics.horizontalAdvance(block.instanceName);
			const qreal maxTitleW = layout.rect.width() + 30.0;
			if (titleRaw > maxTitleW) {
				QFontInfo titleInfo(titleFont);
				titleFont.setPixelSize(std::max(8,
					qRound(titleInfo.pixelSize() * maxTitleW / titleRaw)));
			}
			painter.setFont(titleFont);
			const QString titleText = layout.elkTitle.isEmpty()
				? block.instanceName : layout.elkTitle;
			const QFontMetricsF scaledMetrics(titleFont);
			const qreal titleW = scaledMetrics.horizontalAdvance(titleText);
			if (m_settings.diagramTitleInside) {
				const qreal maxInside = std::max<qreal>(12.0,
					layout.rect.width() - 16.0);
				if (titleW > maxInside && titleW > 0.01) {
					QFontInfo titleInfo(titleFont);
					titleFont.setPixelSize(std::max(8,
						qRound(titleInfo.pixelSize() * maxInside / titleW)));
					painter.setFont(titleFont);
				}
				painter.drawText(QPointF(layout.rect.left() + 8.0,
					layout.rect.top() + 18.0), titleText);
			} else {
				// 标题位置与几何单元的标题带同一约定：上方基线 top-9，下方基线 bottom+18。
				const bool titlesBelow =
					m_settings.diagramTitlePosition == QLatin1String("bottom");
				const qreal titleBaseline = titlesBelow
					? layout.rect.bottom() + 18.0 : layout.rect.top() - 9.0;
				painter.drawText(QPointF(layout.rect.center().x() - titleW / 2,
					titleBaseline), titleText);
			}
		}
		// 线（mm 按源模块着色；io 蓝/绿）
		painter.setBrush(Qt::NoBrush);
		for (int i = 0; i < m_bundles.size(); ++i) {
			const BundleLayout &bundle = m_bundles.at(i);
			const QColor lineColor = bundleLineColor(bundle);
			painter.setOpacity(bundleOpacity(i));
			if (i == m_hoverBundle) {
				painter.setPen(QPen(withAlpha(lineColor, 46), 10.7, Qt::SolidLine,
					Qt::RoundCap, Qt::RoundJoin));
				painter.drawPath(bundle.path);
			}
			if (focusActive() && bundleActive(i)) {
				painter.setPen(QPen(withAlpha(lineColor, 34), 9.0, Qt::SolidLine,
					Qt::RoundCap, Qt::RoundJoin));
				painter.drawPath(bundle.path);
			}
			const qreal width = focusActive() && bundleActive(i) ? 2.2 : 1.7;
			painter.setPen(QPen(lineColor, width, Qt::SolidLine, Qt::RoundCap,
				Qt::RoundJoin));
			painter.drawPath(bundle.path);
		}
		// 端口方块（整体在块外，内缘贴边框）
		for (const QPointF &c : m_elkSquares) {
			painter.setOpacity(blockOpacity(squareOwner(c)));
			painter.setPen(QPen(diagram::elkStyleSquareEdge(), 0.8));
			painter.setBrush(diagram::elkStyleSquareColor());
			painter.drawRect(QRectF(c.x() - 3, c.y() - 3, 6, 6));
		}
		// 箭头最后画：每线恰一个，指在消费端（输入→模块、输出→条、mm→目标块）
		for (int bundleIndex = 0; bundleIndex < m_bundles.size(); ++bundleIndex) {
			const BundleLayout &bundle = m_bundles.at(bundleIndex);
			if (bundle.poly.size() < 2)
				continue;
			painter.setOpacity(bundleOpacity(bundleIndex));
			const QColor lineColor = bundleLineColor(bundle);
			const QPointF tip = bundle.poly.last();
			const QPointF prev = bundle.poly.at(bundle.poly.size() - 2);
			QLineF seg(prev, tip);
			if (seg.length() < 0.5)
				continue;
			const double angle = std::atan2(-seg.dy(), seg.dx());
			const QPointF base = tip - QPointF(std::cos(angle) * 7.0,
				-std::sin(angle) * 7.0);
			const QPointF normal(-std::sin(angle), -std::cos(angle));
			QPolygonF head;
			head << tip << base + normal * 4.0 << base - normal * 4.0;
			painter.setPen(Qt::NoPen);
			painter.setBrush(lineColor);
			painter.drawPolygon(head);
		}
		painter.setOpacity(1.0);
		// 图例（右上角顶带；蓝条=输入、绿条=输出、紫方块=连接点）。
		// 行高与外框都按字体度量算：Qt5（基线容器/目标机）的中文字体行高比 Qt6 大，
		// 写死 22px 行距会让三行字互相压住（实窗 2026-12-11 抓到）。
		painter.setFont(ui);
		const QFontMetricsF legendMetrics(ui);
		const QStringList legendLabels{QStringLiteral("输入"), QStringLiteral("输出"),
			QStringLiteral("连接点")};
		qreal legendLabelWidth = 0;
		for (const QString &label : legendLabels)
			legendLabelWidth = std::max(legendLabelWidth,
				legendMetrics.horizontalAdvance(label));
		const qreal legendRowHeight = std::max<qreal>(18.0, legendMetrics.height() + 4.0);
		const qreal legendBoxWidth = 48 + legendLabelWidth;
		const qreal legendBoxHeight = legendRowHeight * 3 + 8;
		const qreal lx = m_canvasSize.width() - legendBoxWidth - 20;
		const qreal ly = 18;
		painter.setPen(QPen(m_colors.border, 1));
		painter.setBrush(withAlpha(m_colors.panel, 235));
		painter.drawRoundedRect(QRectF(lx - 10, ly - 8, legendBoxWidth, legendBoxHeight),
			6, 6);
		const qreal legendBarOffset = (legendRowHeight - 8.0) / 2.0;
		painter.setPen(QPen(inputBusColor, 1.4));
		painter.setBrush(inputBarFill);
		painter.drawRoundedRect(QRectF(lx, ly + legendBarOffset, 28, 8), 3, 3);
		painter.setPen(QPen(outputBusColor, 1.4));
		painter.setBrush(outputBarFill);
		painter.drawRoundedRect(QRectF(lx, ly + legendRowHeight + legendBarOffset, 28, 8),
			3, 3);
		painter.setPen(QPen(diagram::elkStyleSquareEdge(), 0.8));
		painter.setBrush(diagram::elkStyleSquareColor());
		painter.drawRect(QRectF(lx + 11, ly + legendRowHeight * 2 + (legendRowHeight - 6) / 2.0,
			6, 6));
		painter.setPen(m_colors.text);
		for (int row = 0; row < legendLabels.size(); ++row) {
			painter.drawText(QPointF(lx + 38, ly + legendRowHeight * row
				+ (legendRowHeight + legendMetrics.ascent() - legendMetrics.descent()) / 2.0),
				legendLabels.at(row));
		}
		// 悬停高亮
		if (m_hoverBundle >= 0 && m_hoverBundle < m_bundles.size()) {
			const BundleLayout &bundle = m_bundles.at(m_hoverBundle);
			const QColor lineColor = bundleLineColor(bundle);
			painter.setBrush(Qt::NoBrush);
			painter.setPen(QPen(lineColor, 2.0));
			for (int block : bundle.highlightBlocks) {
				if (block < 0 || block >= m_blocks.size() || m_blocks.at(block).block < 0)
					continue;
				painter.drawRoundedRect(m_blocks.at(block).rect.adjusted(-2, -2, 2, 2),
					8, 8);
			}
		}
		// 单击高亮的块：同色辉光 + 加粗原有边框，不再画额外的蓝色外框。
		if (focusActive() && m_focusBlock >= 0 && m_focusBlock < m_blocks.size()) {
			const BlockLayout &layout = m_blocks.at(m_focusBlock);
			if (layout.block >= 0 && layout.rect.isValid()) {
				const BlockInfo &block = m_graph.blocks.at(layout.block);
				const QColor border = block.unresolved ? m_colors.manual : m_colors.border;
				painter.setOpacity(1.0);
				painter.setBrush(Qt::NoBrush);
				painter.setPen(QPen(withAlpha(m_colors.data, 22), 18.0, Qt::SolidLine,
					Qt::RoundCap, Qt::RoundJoin));
				painter.drawRoundedRect(layout.rect.adjusted(-5, -5, 5, 5), 12, 12);
				painter.setPen(QPen(withAlpha(m_colors.data, 38), 10.0, Qt::SolidLine,
					Qt::RoundCap, Qt::RoundJoin));
				painter.drawRoundedRect(layout.rect.adjusted(-2.5, -2.5, 2.5, 2.5), 9, 9);
				painter.setPen(QPen(border, 2.2));
				painter.drawRoundedRect(layout.rect, 3, 3);
			}
		}
		painter.setOpacity(1.0);
	}

	int blockAt(const QPointF &point) const {
		for (int i = 0; i < m_hitBlocks.size(); ++i) {
			if (m_hitBlocks.at(i).rect.contains(point))
				return i;
		}
		return -1;
	}

	int bundleAt(const QPointF &point) const {
		for (int i = 0; i < m_bundles.size(); ++i) {
			if (m_bundles.at(i).hitPath.contains(point))
				return i;
		}
		return -1;
	}

	bool hitAt(const QPointF &point, bool emitSignal) {
		for (const HitBlock &block : m_hitBlocks) {
			if (!block.rect.contains(point))
				continue;
			if (emitSignal && locationActivated)
				locationActivated(block.file, block.line);
			return true;
		}
		return false;
	}

	void paintContent(QPainter &painter) const {
		painter.setRenderHint(QPainter::Antialiasing, true);
		painter.setRenderHint(QPainter::TextAntialiasing, true);
		QFont ui = diagramFont(QApplication::font());
		ui.setPointSize(std::max(8, ui.pointSize()));
		QFont mono = diagramFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
		mono.setPointSize(std::max(8, ui.pointSize() - 1));
		paintElkContent(painter, ui, mono);
	}

	const ModuleGraph &m_graph;
	AppSettings m_settings;
	DiagramViewState *m_state;
	Colors m_colors;
	QVector<BlockLayout> m_blocks;
	QVector<BundleLayout> m_bundles;
	int m_hoverBundle = -1;
	int m_focusBlock = -1;
	int m_focusStep = 0;
	QSet<QString> m_autoPortKeys;
	QVector<HitBlock> m_hitBlocks;
	bool m_elkMode = false;
	QVector<ElkStyleBar> m_elkBars;
	QVector<QPointF> m_elkSquares;
	/// 每个端口方块在 m_elkSquares 里的下标 → (束下标, 块下标)；用于右键「从此端口接线」。
	struct SquareOwner {
		int edge = -1;
		int block = -1;
	};
	QVector<SquareOwner> m_squareOwners;
	QSize m_canvasSize{760, 420};
	qreal m_zoom = 1.0;
	bool m_fitMode = true;
	bool m_panning = false;
	QPoint m_panStartGlobal;
	QPointF m_panOrigin;
	ElkLayoutEngine m_elkEngine;
};

class BundlePopup : public QWidget {
public:
	BundlePopup(const BundleInfo &bundle, const ModuleGraph &graph,
		const AppSettings &settings,
		std::function<void(const QString &, int)> activated, QWidget *parent = nullptr)
		: QWidget(parent, Qt::Popup | Qt::FramelessWindowHint),
		  m_bundle(bundle), m_graph(graph), m_activated(std::move(activated)) {
		setObjectName(QStringLiteral("bundlePopup"));
		setAttribute(Qt::WA_DeleteOnClose);
		const Theme &theme = themeById(settings.theme);
		const QColor panel = theme.palette.color(QPalette::Base);
		const QColor header = theme.palette.color(QPalette::AlternateBase);
		const QColor text = theme.palette.color(QPalette::WindowText);
		const QColor muted = theme.editor.comment;
		const QColor border = theme.palette.color(QPalette::Mid);
		setStyleSheet(QStringLiteral(
			"QWidget#bundlePopup { background: %1; border: 1px solid %2; border-radius: 6px; }"
			"QLabel { color: %3; }"
			"QLabel#bundleContext { color: %4; font-size: 10px; }"
			"QLabel#bundleNote { color: %4; font-size: 9px; }"
			"QLineEdit { background: %5; color: %3; border: 1px solid %2;"
			" border-radius: 4px; padding: 2px 6px; }"
			"QCheckBox { color: %3; }"
			"QToolButton { color: %3; border: 1px solid %2; border-radius: 4px;"
			" padding: 1px 6px; background: transparent; }"
			"QToolButton:hover { background: %5; }"
			"QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }")
			.arg(panel.name(), border.name(), text.name(), muted.name(), header.name()));

		auto *outer = new QVBoxLayout(this);
		outer->setContentsMargins(10, 8, 10, 8);
		outer->setSpacing(6);
		auto *title = new QLabel(bundleTitle(), this);
		QFont titleFont = title->font();
		titleFont.setBold(true);
		title->setFont(titleFont);
		outer->addWidget(title);
		auto *context = new QLabel(bundleContext(), this);
		context->setObjectName(QStringLiteral("bundleContext"));
		outer->addWidget(context);
		m_search = new SearchHistoryEdit(&g_bundleSearchHistory,
			QStringLiteral("bundleSearch"), this);
		m_search->setPlaceholderText(QStringLiteral("搜索信号（支持正则，* 通配）…"));
		outer->addWidget(m_search);

		auto *scroll = new QScrollArea(this);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setMaximumHeight(248);
		scroll->setMinimumHeight(std::min(248, 6 + int(bundle.nets.size()) * 24));
		auto *body = new QWidget(scroll);
		auto *bodyLayout = new QVBoxLayout(body);
		bodyLayout->setContentsMargins(0, 0, 0, 0);
		bodyLayout->setSpacing(1);
		for (const QString &net : bundle.nets) {
			auto *row = new QWidget(body);
			auto *rowLayout = new QHBoxLayout(row);
			rowLayout->setContentsMargins(0, 0, 0, 0);
			rowLayout->setSpacing(6);
			auto *label = new QLabel(net, row);
			label->setObjectName(QStringLiteral("bundleNet"));
			rowLayout->addWidget(label, 1);
			auto *jump = new QToolButton(row);
			jump->setText(QStringLiteral("↗"));
			jump->setToolTip(QStringLiteral("跳到声明行"));
			connect(jump, &QToolButton::clicked, this, [this, net] { jumpTo(net); });
			rowLayout->addWidget(jump);
			bodyLayout->addWidget(row);
			m_rows.append({row, net});
		}
		bodyLayout->addStretch(1);
		scroll->setWidget(body);
		outer->addWidget(scroll, 1);

		connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
			for (const Row &row : m_rows)
				row.widget->setVisible(textMatches(text, row.net));
		});
		setFixedWidth(352);
	}

	void showAt(const QPoint &globalPos) {
		adjustSize();
		const QScreen *screen = QGuiApplication::screenAt(globalPos);
		const QRect available = screen ? screen->availableGeometry()
			: QApplication::primaryScreen()->availableGeometry();
		QPoint pos = globalPos + QPoint(12, 10);
		pos.setX(std::min(pos.x(), available.right() - width() - 8));
		pos.setY(std::min(pos.y(), available.bottom() - height() - 8));
		pos.setX(std::max(pos.x(), available.left() + 8));
		pos.setY(std::max(pos.y(), available.top() + 8));
		move(pos);
		show();
		setFocus();
	}

private:
	struct Row {
		QWidget *widget = nullptr;
		QString net;
	};

	QString bundleTitle() const {
		if (m_bundle.kind == BundleKind::TopInputToBlock)
			return QStringLiteral("输入束 · %1 根信号").arg(m_bundle.nets.size());
		if (m_bundle.kind == BundleKind::TopInputBus)
			return QStringLiteral("顶层输入总线 · %1 根信号").arg(m_bundle.nets.size());
		if (m_bundle.kind == BundleKind::BlockToTopOutput)
			return QStringLiteral("输出束 · %1 根信号").arg(m_bundle.nets.size());
		if (m_bundle.kind == BundleKind::TopOutputBus)
			return QStringLiteral("顶层输出总线 · %1 根信号").arg(m_bundle.nets.size());
		return QStringLiteral("模块间 · %1 根信号").arg(m_bundle.nets.size());
	}

	QString bundleContext() const {
		const auto name = [this](int block) {
			return block >= 0 && block < m_graph.blocks.size()
				? m_graph.blocks.at(block).instanceName : QString();
		};
		if (m_bundle.kind == BundleKind::TopInputToBlock)
			return QStringLiteral("顶层输入 → %1").arg(name(m_bundle.toBlock));
		if (m_bundle.kind == BundleKind::TopInputBus)
			return QStringLiteral("顶层输入共享总线");
		if (m_bundle.kind == BundleKind::BlockToTopOutput)
			return QStringLiteral("%1 → 顶层输出").arg(name(m_bundle.fromBlock));
		if (m_bundle.kind == BundleKind::TopOutputBus)
			return QStringLiteral("顶层输出共享总线");
		return QStringLiteral("%1 → %2").arg(name(m_bundle.fromBlock), name(m_bundle.toBlock));
	}

	void jumpTo(const QString &net) {
		if (!m_activated)
			return;
		for (const SignalInfo &signal : m_graph.signalList) {
			if (signal.name != net)
				continue;
			m_activated(m_graph.file, signal.line);
			close();
			return;
		}
		m_activated(m_graph.file, std::max(0, m_graph.line));
		close();
	}

	BundleInfo m_bundle;
	const ModuleGraph &m_graph;
	std::function<void(const QString &, int)> m_activated;
	QVector<Row> m_rows;
	QLineEdit *m_search = nullptr;
};

class PortListPopup : public QWidget {
public:
	PortListPopup(const BlockInfo &block, const QSet<QString> &autoPorts,
		DiagramViewState *state, const AppSettings &settings,
		std::function<void()> changed, QWidget *parent = nullptr)
		: QWidget(parent, Qt::Popup | Qt::FramelessWindowHint),
		  m_block(block), m_autoPorts(autoPorts), m_state(state),
		  m_changed(std::move(changed)) {
		setObjectName(QStringLiteral("portListPopup"));
		setAttribute(Qt::WA_DeleteOnClose);
		const Theme &theme = themeById(settings.theme);
		const QColor panel = theme.palette.color(QPalette::Base);
		const QColor header = theme.palette.color(QPalette::AlternateBase);
		const QColor text = theme.palette.color(QPalette::WindowText);
		const QColor muted = theme.editor.comment;
		const QColor border = theme.palette.color(QPalette::Mid);
		setStyleSheet(QStringLiteral(
			"QWidget#portListPopup { background: %1; border: 1px solid %2;"
			" border-radius: 6px; }"
			"QLabel { color: %3; }"
			"QLabel#portContext { color: %4; font-size: 10px; }"
			"QLabel#portNote { color: %4; font-size: 9px; }"
			"QLineEdit { background: %5; color: %3; border: 1px solid %2;"
			" border-radius: 4px; padding: 2px 6px; }"
			"QCheckBox { color: %3; }"
			"QToolButton { color: %3; border: 1px solid %2; border-radius: 4px;"
			" padding: 1px 6px; background: transparent; }"
			"QToolButton:hover { background: %5; }"
			"QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }")
			.arg(panel.name(), border.name(), text.name(), muted.name(), header.name()));

		auto *outer = new QVBoxLayout(this);
		outer->setContentsMargins(10, 8, 10, 8);
		outer->setSpacing(6);
		auto *title = new QLabel(QStringLiteral("%1 的端口").arg(block.instanceName), this);
		QFont titleFont = title->font();
		titleFont.setBold(true);
		title->setFont(titleFont);
		outer->addWidget(title);
		int ins = 0;
		int outs = 0;
		for (const PortInfo &port : block.ports) {
			if (port.direction == QLatin1String("output"))
				++outs;
			else
				++ins;
		}
		auto *context = new QLabel(QStringLiteral("%1 · %2 入 · %3 出")
			.arg(block.moduleName).arg(ins).arg(outs), this);
		context->setObjectName(QStringLiteral("portContext"));
		outer->addWidget(context);
		m_search = new SearchHistoryEdit(&g_portSearchHistory,
			QStringLiteral("portSearch"), this);
		m_search->setPlaceholderText(QStringLiteral("搜索端口（支持正则，* 通配）…"));
		outer->addWidget(m_search);

		auto *scroll = new QScrollArea(this);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setMaximumHeight(248);
		scroll->setMinimumHeight(std::min(248, 6 + int(block.ports.size()) * 24));
		auto *body = new QWidget(scroll);
		auto *bodyLayout = new QVBoxLayout(body);
		bodyLayout->setContentsMargins(0, 0, 0, 0);
		bodyLayout->setSpacing(1);
		for (const PortInfo &port : block.ports) {
			const QString key = portStateKey(block.instanceName, port.name);
			const bool autoShown = autoPorts.contains(key);
			auto *row = new QWidget(body);
			auto *rowLayout = new QHBoxLayout(row);
			rowLayout->setContentsMargins(0, 0, 0, 0);
			rowLayout->setSpacing(6);
			auto *check = new QCheckBox(port.name, row);
			check->setChecked(autoShown || state->shownPorts.contains(key));
			check->setEnabled(!autoShown);
			check->setToolTip(autoShown
				? QStringLiteral("该端口所在的线已拆出，自动显示")
				: QStringLiteral("勾选后在模块块上显示该端口"));
			connect(check, &QCheckBox::toggled, this, [this, key, autoShown](bool on) {
				if (autoShown)
					return;
				if (on)
					m_state->shownPorts.insert(key);
				else
					m_state->shownPorts.remove(key);
				refreshNote(key);
				if (m_changed)
					m_changed();
			});
			rowLayout->addWidget(check, 1);
			auto *direction = new QLabel(port.direction == QLatin1String("output")
				? QStringLiteral("out") : QStringLiteral("in"), row);
			direction->setObjectName(QStringLiteral("portNote"));
			direction->setFixedWidth(24);
			direction->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
			rowLayout->addWidget(direction);
			auto *note = new QLabel(this);
			note->setObjectName(QStringLiteral("portNote"));
			note->setFixedWidth(44);
			note->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
			rowLayout->addWidget(note);
			bodyLayout->addWidget(row);
			m_rows.append({row, check, note, key, autoShown});
			refreshNote(key);
		}
		bodyLayout->addStretch(1);
		scroll->setWidget(body);
		outer->addWidget(scroll, 1);

		auto *footer = new QHBoxLayout;
		auto *showAll = new QToolButton(this);
		showAll->setText(QStringLiteral("全部显示"));
		auto *hideAll = new QToolButton(this);
		hideAll->setText(QStringLiteral("全部隐藏"));
		footer->addWidget(showAll);
		footer->addWidget(hideAll);
		footer->addStretch(1);
		auto *hint = new QLabel(QStringLiteral("默认隐藏"), this);
		hint->setObjectName(QStringLiteral("portNote"));
		footer->addWidget(hint);
		outer->addLayout(footer);
		connect(showAll, &QToolButton::clicked, this, [this] {
			for (const Row &row : m_rows) {
				if (!row.autoShown)
					m_state->shownPorts.insert(row.key);
			}
			refreshRows();
			if (m_changed)
				m_changed();
		});
		connect(hideAll, &QToolButton::clicked, this, [this] {
			for (const Row &row : m_rows) {
				if (!row.autoShown)
					m_state->shownPorts.remove(row.key);
			}
			refreshRows();
			if (m_changed)
				m_changed();
		});
		connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
			for (const Row &row : m_rows)
				row.widget->setVisible(textMatches(text, row.check->text()));
		});
		setFixedWidth(344);
	}

	void showAt(const QPoint &globalPos) {
		adjustSize();
		const QScreen *screen = QGuiApplication::screenAt(globalPos);
		const QRect available = screen ? screen->availableGeometry()
			: QApplication::primaryScreen()->availableGeometry();
		QPoint pos = globalPos + QPoint(12, 10);
		pos.setX(std::min(pos.x(), available.right() - width() - 8));
		pos.setY(std::min(pos.y(), available.bottom() - height() - 8));
		pos.setX(std::max(pos.x(), available.left() + 8));
		pos.setY(std::max(pos.y(), available.top() + 8));
		move(pos);
		show();
		setFocus();
	}

private:
	struct Row {
		QWidget *widget = nullptr;
		QCheckBox *check = nullptr;
		QLabel *note = nullptr;
		QString key;
		bool autoShown = false;
	};

	void refreshNote(const QString &key) {
		for (const Row &row : m_rows) {
			if (row.key != key)
				continue;
			if (row.autoShown)
				row.note->setText(QStringLiteral("随连线"));
			else if (m_state->shownPorts.contains(key))
				row.note->setText(QStringLiteral("已显示"));
			else
				row.note->setText(QStringLiteral("隐藏"));
		}
	}

	void refreshRows() {
		for (const Row &row : m_rows) {
			QSignalBlocker blocker(row.check);
			row.check->setChecked(row.autoShown
				|| m_state->shownPorts.contains(row.key));
			refreshNote(row.key);
		}
	}

	BlockInfo m_block;
	QSet<QString> m_autoPorts;
	DiagramViewState *m_state;
	std::function<void()> m_changed;
	QVector<Row> m_rows;
	QLineEdit *m_search = nullptr;
};

class DiagramColorPopup : public QWidget {
public:
	DiagramColorPopup(const AppSettings &settings, const Theme &theme,
		std::function<void(const AppSettings &)> changed, QWidget *parent = nullptr)
		: QWidget(parent, Qt::Popup | Qt::FramelessWindowHint), m_settings(settings),
		  m_theme(theme), m_changed(std::move(changed)) {
		setObjectName(QStringLiteral("diagramColorPopup"));
		setAttribute(Qt::WA_DeleteOnClose);
		const QColor panel = theme.palette.color(QPalette::Base);
		const QColor header = theme.palette.color(QPalette::AlternateBase);
		const QColor text = theme.palette.color(QPalette::WindowText);
		const QColor muted = theme.editor.comment;
		const QColor border = theme.palette.color(QPalette::Mid);
		setStyleSheet(QStringLiteral(
			"QWidget#diagramColorPopup { background: %1; border: 1px solid %2;"
			" border-radius: 6px; }"
			"QLabel { color: %3; }"
			"QLabel#diagramColorNote { color: %4; font-size: 10px; }"
			"QComboBox { background: %5; color: %3; border: 1px solid %2;"
			" border-radius: 4px; padding: 2px 6px; }"
			"QToolButton { color: %3; border: 1px solid %2; border-radius: 4px;"
			" padding: 2px 6px; background: transparent; }"
			"QToolButton:hover { background: %5; }"
			"QToolButton:disabled { color: %4; }")
			.arg(panel.name(), border.name(), text.name(), muted.name(), header.name()));

		auto *outer = new QVBoxLayout(this);
		outer->setContentsMargins(12, 10, 12, 10);
		outer->setSpacing(8);
		auto *title = new QLabel(QStringLiteral("模块图配色"), this);
		QFont titleFont = title->font();
		titleFont.setBold(true);
		title->setFont(titleFont);
		outer->addWidget(title);

		auto *fillRow = new QHBoxLayout;
		fillRow->setSpacing(6);
		fillRow->addWidget(new QLabel(QStringLiteral("块体填充"), this));
		m_fillMode = new QComboBox(this);
		m_fillMode->setObjectName(QStringLiteral("diagramFillMode"));
		m_fillMode->addItem(QStringLiteral("随主题（默认）"), QStringLiteral("theme"));
		m_fillMode->addItem(QStringLiteral("优雅紫"), QStringLiteral("elegant"));
		m_fillMode->addItem(QStringLiteral("自定义"), QStringLiteral("custom"));
		fillRow->addWidget(m_fillMode, 1);
		m_fillPreview = new QLabel(this);
		m_fillPreview->setObjectName(QStringLiteral("diagramFillPreview"));
		m_fillPreview->setFixedSize(20, 20);
		fillRow->addWidget(m_fillPreview);
		m_fillHex = new QLabel(this);
		m_fillHex->setObjectName(QStringLiteral("diagramFillHex"));
		fillRow->addWidget(m_fillHex);
		m_fillPick = new QToolButton(this);
		m_fillPick->setObjectName(QStringLiteral("diagramFillPick"));
		m_fillPick->setText(QStringLiteral("选择…"));
		m_fillPick->setToolTip(QStringLiteral("选择自定义模块填充色"));
		fillRow->addWidget(m_fillPick);
		outer->addLayout(fillRow);

		auto *ioTitle = new QLabel(QStringLiteral("顶层 IO 颜色"), this);
		QFont ioFont = ioTitle->font();
		ioFont.setBold(true);
		ioTitle->setFont(ioFont);
		outer->addWidget(ioTitle);
		auto *grid = new QGridLayout;
		grid->setHorizontalSpacing(6);
		grid->setVerticalSpacing(6);
		grid->addWidget(new QLabel(QStringLiteral("输入"), this), 1, 0);
		grid->addWidget(new QLabel(QStringLiteral("总线"), this), 0, 1, Qt::AlignCenter);
		grid->addWidget(new QLabel(QStringLiteral("线条"), this), 0, 2, Qt::AlignCenter);
		m_inBus = makeColorButton(QStringLiteral("diagramInputBusColor"));
		m_inLine = makeColorButton(QStringLiteral("diagramInputLineColor"));
		m_outBus = makeColorButton(QStringLiteral("diagramOutputBusColor"));
		m_outLine = makeColorButton(QStringLiteral("diagramOutputLineColor"));
		grid->addWidget(m_inBus, 1, 1);
		grid->addWidget(m_inLine, 1, 2);
		grid->addWidget(new QLabel(QStringLiteral("输出"), this), 2, 0);
		grid->addWidget(m_outBus, 2, 1);
		grid->addWidget(m_outLine, 2, 2);
		grid->setColumnStretch(1, 1);
		grid->setColumnStretch(2, 1);
		outer->addLayout(grid);

		auto *note = new QLabel(QStringLiteral("颜色即时生效；布局方案仍需点“重新生成”。"),
			this);
		note->setObjectName(QStringLiteral("diagramColorNote"));
		note->setWordWrap(true);
		outer->addWidget(note);
		auto *footer = new QHBoxLayout;
		m_reset = new QToolButton(this);
		m_reset->setObjectName(QStringLiteral("diagramColorsReset"));
		m_reset->setText(QStringLiteral("恢复默认"));
		footer->addWidget(m_reset);
		footer->addStretch(1);
		outer->addLayout(footer);

		connect(m_fillMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
			[this](int) {
				m_settings.diagramBlockFill = m_fillMode->currentData().toString();
				updateFillUi();
				notifyChanged();
			});
		connect(m_fillPick, &QToolButton::clicked, this, [this] {
			const QColor chosen = QColorDialog::getColor(resolvedFillColor(), this,
				QStringLiteral("选择模块填充色"));
			show();
			raise();
			if (!chosen.isValid())
				return;
			m_settings.diagramBlockFillCustom = chosen.name();
			m_settings.diagramBlockFill = QStringLiteral("custom");
			updateFillUi();
			notifyChanged();
		});
		connect(m_inBus, &QToolButton::clicked, this, [this] {
			pickIoColor(QStringLiteral("选择输入总线颜色"),
				&AppSettings::diagramInputBusColor, diagram::elkStyleInputColor());
		});
		connect(m_inLine, &QToolButton::clicked, this, [this] {
			pickIoColor(QStringLiteral("选择输入线条颜色"),
				&AppSettings::diagramInputLineColor, diagram::elkStyleInputColor());
		});
		connect(m_outBus, &QToolButton::clicked, this, [this] {
			pickIoColor(QStringLiteral("选择输出总线颜色"),
				&AppSettings::diagramOutputBusColor, diagram::elkStyleOutputColor());
		});
		connect(m_outLine, &QToolButton::clicked, this, [this] {
			pickIoColor(QStringLiteral("选择输出线条颜色"),
				&AppSettings::diagramOutputLineColor, diagram::elkStyleOutputColor());
		});
		connect(m_reset, &QToolButton::clicked, this, [this] {
			m_settings.diagramBlockFill = QStringLiteral("theme");
			m_settings.diagramBlockFillCustom = QStringLiteral("#d9d6f6");
			m_settings.diagramInputBusColor.clear();
			m_settings.diagramInputLineColor.clear();
			m_settings.diagramOutputBusColor.clear();
			m_settings.diagramOutputLineColor.clear();
			updateFillUi();
			updateIoUi();
			notifyChanged();
		});

		updateFillUi();
		updateIoUi();
		setFixedWidth(392);
	}

	void showAt(const QPoint &globalPos) {
		adjustSize();
		const QScreen *screen = QGuiApplication::screenAt(globalPos);
		const QRect available = screen ? screen->availableGeometry()
			: QApplication::primaryScreen()->availableGeometry();
		QPoint pos = globalPos + QPoint(12, 8);
		pos.setX(std::min(pos.x(), available.right() - width() - 8));
		pos.setY(std::min(pos.y(), available.bottom() - height() - 8));
		pos.setX(std::max(pos.x(), available.left() + 8));
		pos.setY(std::max(pos.y(), available.top() + 8));
		move(pos);
		show();
		setFocus();
	}

private:
	static QIcon swatch(const QColor &color, const QColor &border) {
		QPixmap pixmap(14, 14);
		pixmap.fill(color);
		QPainter painter(&pixmap);
		painter.setPen(border);
		painter.drawRect(0, 0, 13, 13);
		return QIcon(pixmap);
	}

	QToolButton *makeColorButton(const QString &objectName) {
		auto *button = new QToolButton(this);
		button->setObjectName(objectName);
		button->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
		button->setToolTip(QStringLiteral("点击选择颜色"));
		return button;
	}

	QColor resolvedFillColor() const {
		const bool dark = m_theme.palette.color(QPalette::Base).lightness() < 128;
		if (m_settings.diagramBlockFill == QLatin1String("elegant"))
			return dark ? QColor(0x3a, 0x35, 0x60) : QColor(0xd9, 0xd6, 0xf6);
		if (m_settings.diagramBlockFill == QLatin1String("custom")) {
			const QColor custom(m_settings.diagramBlockFillCustom);
			if (custom.isValid())
				return custom;
		}
		return m_theme.palette.color(QPalette::Base);
	}

	void updateFillUi() {
		const QSignalBlocker blocker(m_fillMode);
		int index = m_fillMode->findData(m_settings.diagramBlockFill);
		if (index < 0)
			index = 0;
		m_fillMode->setCurrentIndex(index);
		const QColor fill = resolvedFillColor();
		const QColor border = m_theme.palette.color(QPalette::Mid);
		m_fillPreview->setStyleSheet(QStringLiteral(
			"background: %1; border: 1px solid %2; border-radius: 3px;")
			.arg(fill.name(), border.name()));
		m_fillPreview->setToolTip(fill.name());
		m_fillHex->setText(fill.name());
		m_fillPick->setEnabled(m_settings.diagramBlockFill == QLatin1String("custom"));
	}

	void updateIoUi() {
		const auto apply = [this](QToolButton *button, const QString &value,
			const QColor &fallback, const QString &defaultLabel) {
			QColor color(value);
			const bool isDefault = !color.isValid();
			if (isDefault)
				color = fallback;
			button->setIcon(swatch(color, m_theme.palette.color(QPalette::Mid)));
			button->setText(isDefault ? defaultLabel : color.name());
			button->setToolTip(isDefault
				? QStringLiteral("%1（%2，点击修改）").arg(defaultLabel, color.name())
				: QStringLiteral("自定义 %1（点击修改）").arg(color.name()));
		};
		apply(m_inBus, m_settings.diagramInputBusColor, diagram::elkStyleInputColor(),
			QStringLiteral("默认蓝"));
		apply(m_inLine, m_settings.diagramInputLineColor, diagram::elkStyleInputColor(),
			QStringLiteral("默认蓝"));
		apply(m_outBus, m_settings.diagramOutputBusColor, diagram::elkStyleOutputColor(),
			QStringLiteral("默认绿"));
		apply(m_outLine, m_settings.diagramOutputLineColor, diagram::elkStyleOutputColor(),
			QStringLiteral("默认绿"));
	}

	void pickIoColor(const QString &title, QString AppSettings::*field,
		const QColor &fallback) {
		QColor initial(m_settings.*field);
		if (!initial.isValid())
			initial = fallback;
		const QColor chosen = QColorDialog::getColor(initial, this, title);
		show();
		raise();
		if (!chosen.isValid())
			return;
		m_settings.*field = chosen.name();
		updateIoUi();
		notifyChanged();
	}

	void notifyChanged() {
		if (m_changed)
			m_changed(m_settings);
	}

	AppSettings m_settings;
	Theme m_theme;
	std::function<void(const AppSettings &)> m_changed;
	QComboBox *m_fillMode = nullptr;
	QLabel *m_fillPreview = nullptr;
	QLabel *m_fillHex = nullptr;
	QToolButton *m_fillPick = nullptr;
	QToolButton *m_inBus = nullptr;
	QToolButton *m_inLine = nullptr;
	QToolButton *m_outBus = nullptr;
	QToolButton *m_outLine = nullptr;
	QToolButton *m_reset = nullptr;
};

class ModuleSignalFilter : public QWidget {
public:
	ModuleSignalFilter(const ModuleGraph &graph, DiagramViewState *state,
		const AppSettings &settings, const QColor &muted,
		std::function<void()> changed,
		std::function<void(const QString &, bool, bool, bool)> optionsChanged,
		std::function<void(const AppSettings &)> colorsChanged,
		std::function<void()> regenerate, QWidget *parent = nullptr)
		: QWidget(parent), m_settings(settings), m_graph(graph), m_state(state),
		  m_muted(muted), m_changed(std::move(changed)),
		  m_optionsChanged(std::move(optionsChanged)),
		  m_colorsChanged(std::move(colorsChanged)),
		  m_regenerate(std::move(regenerate)) {
		setObjectName(QStringLiteral("diagramSidebar"));
		setAttribute(Qt::WA_StyledBackground, true);
		setStyleSheet(diagramSidebarStyle(themeById(settings.theme)));
		auto *root = new QVBoxLayout(this);
		root->setContentsMargins(0, 0, 0, 0);
		root->setSpacing(0);

		auto *layout = new QVBoxLayout;
		layout->setContentsMargins(10, 8, 10, 8);
		layout->setSpacing(6);
		root->addLayout(layout, 1);

		// ---- 布局：标题行 + 方案/开关 ----
		auto *layoutTitle = new QLabel(QStringLiteral("布局"), this);
		QFont layoutTitleFont = layoutTitle->font();
		layoutTitleFont.setBold(true);
		layoutTitle->setFont(layoutTitleFont);
		m_remember = new QCheckBox(QStringLiteral("记住选项"), this);
		m_remember->setChecked(settings.diagramRememberOptions);
		m_remember->setToolTip(QStringLiteral(
			"勾选后把当前方案/开关写入默认，新打开的模块图沿用"));
		m_colorButton = new CompactToolButton(this);
		m_colorButton->setObjectName(QStringLiteral("diagramColorButton"));
		m_colorButton->setText(QStringLiteral("配色"));
		m_colorButton->setToolTip(QStringLiteral(
			"模块填充、顶层输入/输出总线与线条颜色；修改即时生效"));
		stylePanelHeaderButton(m_colorButton);
		m_regenerateButton = new CompactToolButton(this);
		m_regenerateButton->setText(QStringLiteral("重新生成"));
		m_regenerateButton->setToolTip(QStringLiteral(
			"按当前方案与开关重新排版；选项修改后需点击此处才更新"));
		stylePanelHeaderButton(m_regenerateButton);
		auto *layoutHead = new QHBoxLayout;
		layoutHead->setSpacing(6);
		layoutHead->addWidget(layoutTitle);
		layoutHead->addStretch(1);
		layoutHead->addWidget(m_remember);
		layoutHead->addWidget(m_colorButton);
		layoutHead->addWidget(m_regenerateButton);
		layout->addLayout(layoutHead);
		connect(m_colorButton, &QToolButton::clicked, this, [this] {
			auto *popup = new DiagramColorPopup(m_settings, themeById(m_settings.theme),
				[this](const AppSettings &settings) {
					m_settings = settings;
					if (m_colorsChanged)
						m_colorsChanged(settings);
				}, this);
			popup->showAt(m_colorButton->mapToGlobal(
				QPoint(0, m_colorButton->height() + 4)));
		});

		auto *schemeRow = new QHBoxLayout;
		schemeRow->setSpacing(6);
		auto *schemeLabel = new QLabel(QStringLiteral("方案"), this);
		schemeLabel->setMinimumWidth(32);
		schemeRow->addWidget(schemeLabel);
		m_scheme = new CompactToolButton(this);
		m_scheme->setObjectName(QStringLiteral("diagramSchemeButton"));
		styleMenuButton(m_scheme);
		m_scheme->setToolTip(QStringLiteral(
			"快速=ELK 基线；简修=引出段 6/13px + 线中心距 ≥6px；"
			"深修=ELK 端口/车道后处理；网格=4×3 通道路由"));
		schemeRow->addWidget(m_scheme);
		schemeRow->addSpacing(2);
		m_titleInside = new QCheckBox(QStringLiteral("标题内置"), this);
		m_titleInside->setChecked(settings.diagramTitleInside);
		m_titleInside->setToolTip(QStringLiteral(
			"标题画在模块内部；从上方下来再拐侧面的入口改接顶边"));
		m_adaptive = new QCheckBox(QStringLiteral("自适应高"), this);
		m_adaptive->setChecked(settings.diagramAdaptiveHeight);
		schemeRow->addWidget(m_titleInside);
		schemeRow->addWidget(m_adaptive);
		schemeRow->addStretch(1);
		layout->addLayout(schemeRow);

		const auto emitOptions = [this] {
			if (m_optionsChanged)
				m_optionsChanged(m_schemeId,
					m_titleInside->isChecked(), m_adaptive->isChecked(),
					m_remember->isChecked());
		};
		const auto syncAdaptive = [this] {
			const bool grid = m_schemeId == QLatin1String("grid");
			m_adaptive->setEnabled(!grid);
			m_adaptive->setToolTip(grid
				? QStringLiteral("网格方案固定 4×3 高度，不使用自适应高")
				: QStringLiteral("按面端口数加高/缩矮，并收口 14px 方块中心距"));
		};
		// 方案改成扁平菜单按钮：与同一行的“配色/重新生成”同款，点开列四项。
		// 箭头画进文字（menu-indicator 已隐藏），宽度才归 CompactToolButton 管。
		struct SchemeItem { const char *name; const char *id; };
		static const SchemeItem kSchemes[] = {
			{"快速", "fast"}, {"简修", "simple"}, {"深修", "refine"}, {"网格", "grid"} };
		const auto showScheme = [this](const SchemeItem &item) {
			m_schemeId = QString::fromLatin1(item.id);
			m_scheme->setText(QString::fromUtf8(item.name) + QStringLiteral(" ▾"));
		};
		auto *schemeMenu = new QMenu(m_scheme);
		auto *schemeGroup = new QActionGroup(schemeMenu);
		schemeGroup->setExclusive(true);
		const SchemeItem *initial = &kSchemes[0];
		for (const SchemeItem &item : kSchemes) {
			if (settings.diagramScheme == QLatin1String(item.id))
				initial = &item;
		}
		showScheme(*initial);
		syncAdaptive();
		for (const SchemeItem &item : kSchemes) {
			QAction *action = schemeMenu->addAction(QString::fromUtf8(item.name));
			action->setCheckable(true);
			action->setChecked(&item == initial);
			schemeGroup->addAction(action);
			connect(action, &QAction::triggered, this,
				[this, item, emitOptions, syncAdaptive, showScheme] {
					showScheme(item);
					syncAdaptive();
					emitOptions();
				});
		}
		m_scheme->setMenu(schemeMenu);
		connect(m_titleInside, &QCheckBox::toggled, this,
			[emitOptions](bool) { emitOptions(); });
		connect(m_adaptive, &QCheckBox::toggled, this,
			[emitOptions](bool) { emitOptions(); });
		connect(m_remember, &QCheckBox::toggled, this,
			[emitOptions](bool) { emitOptions(); });
		connect(m_regenerateButton, &QToolButton::clicked, this, [this] {
			if (!m_regenerateButton->isEnabled())
				return;
			m_regenerateButton->setEnabled(false);
			m_regenerateButton->setText(QStringLiteral("生成中（50%）"));
			QApplication::processEvents();
			if (m_regenerate)
				m_regenerate();
			// 画布已在 applySettings 末尾 repaint；显示 100% 后再复位。
			m_regenerateButton->setText(QStringLiteral("生成中（100%）"));
			QApplication::processEvents();
			QTimer::singleShot(400, this, [this] {
				m_regenerateButton->setText(QStringLiteral("重新生成"));
				m_regenerateButton->setEnabled(true);
			});
		});

		auto *separator = new QFrame(this);
		separator->setFrameShape(QFrame::HLine);
		separator->setStyleSheet(QStringLiteral("color: palette(midlight);"));
		layout->addWidget(separator);

		auto *moduleTitle = new QLabel(QStringLiteral("子模块"), this);
		QFont moduleTitleFont = moduleTitle->font();
		moduleTitleFont.setBold(true);
		moduleTitle->setFont(moduleTitleFont);
		m_moduleCount = new QLabel(this);
		m_moduleCount->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		auto *moduleAll = new CompactToolButton(this);
		moduleAll->setText(QStringLiteral("全选"));
		stylePanelHeaderButton(moduleAll);
		auto *moduleNone = new CompactToolButton(this);
		moduleNone->setText(QStringLiteral("全不选"));
		stylePanelHeaderButton(moduleNone);
		auto *moduleHead = new QHBoxLayout;
		moduleHead->setSpacing(6);
		moduleHead->addWidget(moduleTitle);
		moduleHead->addWidget(m_moduleCount);
		moduleHead->addStretch(1);
		moduleHead->addWidget(moduleAll);
		moduleHead->addWidget(moduleNone);
		layout->addLayout(moduleHead);
		m_moduleSearch = new SearchHistoryEdit(&g_moduleSearchHistory,
			QStringLiteral("moduleSearch"), this);
		m_moduleSearch->setPlaceholderText(QStringLiteral("搜索子模块（支持正则，* 通配）…"));
		layout->addWidget(m_moduleSearch);
		connect(m_moduleSearch, &QLineEdit::textChanged, this,
			[this] { filterModuleRows(); });

		m_moduleScroll = new QScrollArea(this);
		m_moduleScroll->setWidgetResizable(true);
		m_moduleScroll->setFrameShape(QFrame::NoFrame);
		m_moduleScroll->setMaximumHeight(168);
		auto *moduleBody = new QWidget(m_moduleScroll);
		auto *moduleLayout = new QVBoxLayout(moduleBody);
		moduleLayout->setContentsMargins(0, 0, 0, 0);
		moduleLayout->setSpacing(1);
		for (const BlockInfo &block : graph.blocks) {
			const QString instance = block.instanceName;
			const QString moduleName = block.moduleName;
			auto *row = new QWidget(moduleBody);
			auto *rowLayout = new QHBoxLayout(row);
			rowLayout->setContentsMargins(0, 0, 0, 0);
			rowLayout->setSpacing(6);
			auto *check = new QCheckBox(instance, row);
			check->setChecked(!state->hiddenBlocks.contains(instance));
			check->setToolTip(QStringLiteral("取消勾选隐藏该子模块及其连线"));
			connect(check, &QCheckBox::toggled, this, [this, instance](bool on) {
				if (on)
					m_state->hiddenBlocks.remove(instance);
				else
					m_state->hiddenBlocks.insert(instance);
				updateModuleCount();
				if (m_changed)
					m_changed();
			});
			rowLayout->addWidget(check, 1);
			auto *moduleLabel = new QLabel(moduleName, row);
			moduleLabel->setObjectName(QStringLiteral("moduleNote"));
			moduleLabel->setStyleSheet(QStringLiteral("color: %1; font-size: 10px;")
				.arg(m_muted.name()));
			rowLayout->addWidget(moduleLabel);
			moduleLayout->addWidget(row);
			m_moduleRows.append({row, check, instance, moduleName});
		}
		moduleLayout->addStretch(1);
		m_moduleScroll->setWidget(moduleBody);
		m_moduleScroll->setMinimumHeight(std::min(168, 6 + int(graph.blocks.size()) * 24));
		layout->addWidget(m_moduleScroll);
		connect(moduleAll, &QToolButton::clicked, this, [this] {
			m_state->hiddenBlocks.clear();
			syncModuleRows();
			if (m_changed)
				m_changed();
		});
		connect(moduleNone, &QToolButton::clicked, this, [this] {
			for (const ModuleRow &row : m_moduleRows)
				m_state->hiddenBlocks.insert(row.instance);
			syncModuleRows();
			if (m_changed)
				m_changed();
		});
		updateModuleCount();
		layout->addSpacing(4);

		auto *title = new QLabel(QStringLiteral("信号筛选"), this);
		QFont titleFont = title->font();
		titleFont.setBold(true);
		title->setFont(titleFont);
		m_count = new QLabel(this);
		m_count->setObjectName(QStringLiteral("signalCountLabel"));
		m_count->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		auto *all = new CompactToolButton(this);
		all->setText(QStringLiteral("全选"));
		stylePanelHeaderButton(all);
		auto *none = new CompactToolButton(this);
		none->setText(QStringLiteral("全不选"));
		stylePanelHeaderButton(none);
		auto *head = new QHBoxLayout;
		head->setSpacing(6);
		head->addWidget(title);
		head->addWidget(m_count);
		head->addStretch(1);
		m_signalFold = new CompactToolButton(this);
		m_signalFold->setObjectName(QStringLiteral("signalFoldButton"));
		m_signalFold->setText(QStringLiteral("折叠"));
		m_signalFold->setToolTip(QStringLiteral(
			"有分类展开时显示折叠，点击全部折叠；全部折叠时显示展开，点击全部展开"));
		stylePanelHeaderButton(m_signalFold);
		head->addWidget(m_signalFold);
		head->addWidget(all);
		head->addWidget(none);
		layout->addLayout(head);
		m_search = new SearchHistoryEdit(&g_signalSearchHistory,
			QStringLiteral("signalSearch"), this);
		m_search->setPlaceholderText(QStringLiteral("搜索信号或网络（支持正则，* 通配）…"));
		layout->addWidget(m_search);
		connect(m_search, &QLineEdit::textChanged, this, [this] { rebuild(); });

		m_scroll = new QScrollArea(this);
		m_scroll->setWidgetResizable(true);
		m_scroll->setFrameShape(QFrame::NoFrame);
		m_body = new QWidget(m_scroll);
		m_bodyLayout = new QVBoxLayout(m_body);
		m_bodyLayout->setContentsMargins(0, 0, 0, 0);
		m_bodyLayout->setSpacing(2);
		m_scroll->setWidget(m_body);
		layout->addWidget(m_scroll, 1);

		m_signalNote = new QLabel(QStringLiteral(
			"信号会聚合显示，而非显示单个信号"), this);
		m_signalNote->setObjectName(QStringLiteral("diagramSignalNote"));
		m_signalNote->setWordWrap(true);
		m_signalNote->setStyleSheet(QStringLiteral("color: %1;").arg(m_muted.name()));
		layout->addWidget(m_signalNote);
		connect(all, &QToolButton::clicked, this, [this] { setStructuralVisible(true); });
		connect(none, &QToolButton::clicked, this, [this] { setStructuralVisible(false); });
		connect(m_signalFold, &QToolButton::clicked, this, [this] { toggleAllGroups(); });
		rebuild();
	}

	void refresh() {
		syncModuleRows();
		rebuild();
	}

	/// 运行时切主题：侧栏背景/文字与分组标题都显式改色，保持筛选状态。
	void applyTheme(const QString &themeId, const QColor &muted) {
		m_settings.theme = themeId;
		m_muted = muted;
		setStyleSheet(diagramSidebarStyle(themeById(themeId)));
		for (QLabel *label : findChildren<QLabel *>(QStringLiteral("moduleNote"))) {
			label->setStyleSheet(QStringLiteral("color: %1; font-size: 10px;")
				.arg(m_muted.name()));
		}
		if (m_signalNote) {
			m_signalNote->setStyleSheet(QStringLiteral("color: %1;")
				.arg(m_muted.name()));
		}
		rebuild();
	}

private:
	struct ModuleRow {
		QWidget *widget = nullptr;
		QCheckBox *check = nullptr;
		QString instance;
		QString moduleName;
	};

	void syncModuleRows() {
		for (const ModuleRow &row : m_moduleRows) {
			QSignalBlocker blocker(row.check);
			row.check->setChecked(!m_state->hiddenBlocks.contains(row.instance));
		}
		updateModuleCount();
	}

	void updateModuleCount() {
		if (!m_moduleCount)
			return;
		int visible = 0;
		for (const ModuleRow &row : m_moduleRows) {
			if (!m_state->hiddenBlocks.contains(row.instance))
				++visible;
		}
		m_moduleCount->setText(QStringLiteral("%1 / %2").arg(visible)
			.arg(m_moduleRows.size()));
	}

	void filterModuleRows() {
		const QString text = m_moduleSearch->text().trimmed();
		for (const ModuleRow &row : m_moduleRows) {
			row.widget->setVisible(textMatches(text, row.instance)
				|| textMatches(text, row.moduleName));
		}
	}

	void clearLayout() {
		while (QLayoutItem *item = m_bodyLayout->takeAt(0)) {
			if (QWidget *widget = item->widget()) {
				// 重建前先隐藏，避免旧行在 deleteLater 生效前与新分组重叠。
				widget->hide();
				widget->deleteLater();
			}
			delete item;
		}
	}
	void addGroup(const QString &key, const QString &title,
		const QVector<const SignalInfo *> &signalInfos, const QColor &titleColor = QColor()) {
		QVector<const SignalInfo *> matched;
		for (const SignalInfo *signal : signalInfos) {
			if (textMatches(m_search->text(), signal->name))
				matched.append(signal);
		}
		if (matched.isEmpty())
			return;
		m_visibleGroups.append(key);
		const bool collapsed = m_collapsedGroups.contains(key);
		auto *header = new QToolButton(m_body);
		header->setObjectName(QStringLiteral("signalGroup_%1_header").arg(key));
		header->setAutoRaise(true);
		header->setToolButtonStyle(Qt::ToolButtonTextOnly);
		header->setCursor(Qt::PointingHandCursor);
		QFont font = header->font();
		font.setPointSize(std::max(8, font.pointSize() - 1));
		font.setBold(true);
		header->setFont(font);
		header->setStyleSheet(QStringLiteral(
			"QToolButton { border: none; padding: 0; color: %1; text-align: left; }")
			.arg(titleColor.isValid() ? titleColor.name() : m_muted.name()));
		header->setText(QStringLiteral("%1 %2 (%3)")
			.arg(collapsed ? QStringLiteral("▸") : QStringLiteral("▾"))
			.arg(title).arg(matched.size()));
		header->setToolTip(collapsed ? QStringLiteral("展开本分类")
			: QStringLiteral("折叠本分类"));
		connect(header, &QToolButton::clicked, this, [this, key] {
			if (m_collapsedGroups.contains(key))
				m_collapsedGroups.remove(key);
			else
				m_collapsedGroups.insert(key);
			rebuild();
		});
		m_bodyLayout->addWidget(header);

		auto *body = new QWidget(m_body);
		body->setObjectName(QStringLiteral("signalGroup_%1_body").arg(key));
		auto *bodyLayout = new QVBoxLayout(body);
		bodyLayout->setContentsMargins(0, 0, 0, 0);
		bodyLayout->setSpacing(2);
		for (const SignalInfo *signal : matched) {
			auto *row = new QWidget(body);
			auto *rowLayout = new QHBoxLayout(row);
			rowLayout->setContentsMargins(0, 0, 0, 0);
			auto *check = new QCheckBox(row);
			check->setText(signal->name);
			check->setChecked(!m_state->hidden.contains(signal->name));
			rowLayout->addWidget(check, 1);
			connect(check, &QCheckBox::toggled, this, [this, name = signal->name](bool on) {
				if (on)
					m_state->hidden.remove(name);
				else
					m_state->hidden.insert(name);
				updateCount();
				if (m_changed)
					m_changed();
			});
			bodyLayout->addWidget(row);
		}
		body->setVisible(!collapsed);
		m_bodyLayout->addWidget(body);
	}

	void updateFoldButton() {
		if (!m_signalFold)
			return;
		if (m_visibleGroups.isEmpty()) {
			m_signalFold->setText(QStringLiteral("展开"));
			m_signalFold->setEnabled(false);
			return;
		}
		bool allCollapsed = true;
		for (const QString &key : m_visibleGroups) {
			if (!m_collapsedGroups.contains(key)) {
				allCollapsed = false;
				break;
			}
		}
		m_signalFold->setText(allCollapsed ? QStringLiteral("展开")
			: QStringLiteral("折叠"));
		m_signalFold->setEnabled(true);
	}

	void toggleAllGroups() {
		bool allCollapsed = !m_visibleGroups.isEmpty();
		for (const QString &key : m_visibleGroups) {
			if (!m_collapsedGroups.contains(key)) {
				allCollapsed = false;
				break;
			}
		}
		for (const QString &key : m_visibleGroups) {
			if (allCollapsed)
				m_collapsedGroups.remove(key);
			else
				m_collapsedGroups.insert(key);
		}
		rebuild();
	}

	void rebuild() {
		clearLayout();
		m_visibleGroups.clear();
		QVector<const SignalInfo *> inputs;
		QVector<const SignalInfo *> outputs;
		QVector<const SignalInfo *> internal;
		QVector<const SignalInfo *> implicitNets;
		for (const SignalInfo &signal : m_graph.signalList) {
			if (signal.assignOnly)
				continue;
			if (signal.topPort) {
				if (signal.direction == QLatin1String("output"))
					outputs.append(&signal);
				else
					inputs.append(&signal);
			} else if (signal.implicitNet) {
				implicitNets.append(&signal);
			} else if (signal.structural) {
				internal.append(&signal);
			}
		}
		addGroup(QStringLiteral("input"), QStringLiteral("输入"), inputs);
		addGroup(QStringLiteral("output"), QStringLiteral("输出"), outputs);
		// 隐式排在内部信号之前：和大纲同一理由——「看起来有、其实没声明」更值得先看一眼。
		// 组名用提示档的文字色（不是黑色也不是红），见 docs/语义色档位.md。
		addGroup(QStringLiteral("implicit"), QStringLiteral("隐式"), implicitNets,
			semanticColor(themeById(m_settings.theme), SemanticTier::Notice));
		addGroup(QStringLiteral("internal"), QStringLiteral("内部信号"), internal);
		m_bodyLayout->addStretch(1);
		updateFoldButton();
		updateCount();
	}
	void updateCount() {
		int visible = 0;
		for (const SignalInfo &signal : m_graph.signalList) {
			if (signal.structural && !m_state->hidden.contains(signal.name))
				++visible;
		}
		m_count->setText(QStringLiteral("%1 / %2").arg(visible).arg(m_graph.signalList.size()));
	}
	void setStructuralVisible(bool visible) {
		for (const SignalInfo &signal : m_graph.signalList) {
			if (!signal.structural)
				continue;
			if (visible)
				m_state->hidden.remove(signal.name);
			else
				m_state->hidden.insert(signal.name);
		}
		if (m_changed)
			m_changed();
		rebuild();
	}

	AppSettings m_settings;
	const ModuleGraph &m_graph;
	DiagramViewState *m_state;
	std::function<void()> m_changed;
	QLineEdit *m_search = nullptr;
	QToolButton *m_scheme = nullptr;
	QString m_schemeId;
	QCheckBox *m_titleInside = nullptr;
	QCheckBox *m_adaptive = nullptr;
	QCheckBox *m_remember = nullptr;
	QToolButton *m_colorButton = nullptr;
	QToolButton *m_regenerateButton = nullptr;
	QToolButton *m_signalFold = nullptr;
	QSet<QString> m_collapsedGroups;
	QStringList m_visibleGroups;
	std::function<void(const QString &, bool, bool, bool)> m_optionsChanged;
	std::function<void(const AppSettings &)> m_colorsChanged;
	std::function<void()> m_regenerate;
	QScrollArea *m_scroll = nullptr;
	QLineEdit *m_moduleSearch = nullptr;
	QScrollArea *m_moduleScroll = nullptr;
	QLabel *m_moduleCount = nullptr;
	QVector<ModuleRow> m_moduleRows;
	QColor m_muted;
	QWidget *m_body = nullptr;
	QVBoxLayout *m_bodyLayout = nullptr;
	QLabel *m_count = nullptr;
	QLabel *m_signalNote = nullptr;
};

ModuleDiagramWindow::ModuleDiagramWindow(const ModuleGraph &graph, const AppSettings &settings,
	const QString &contextPath, QWidget *parent)
	: QWidget(parent), m_graph(graph), m_settings(settings), m_contextPath(contextPath) {
	setWindowTitle(QStringLiteral("模块图 — %1").arg(graph.moduleName));
	DiagramViewState *state = &m_state;
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(8, 8, 8, 8);
	layout->setSpacing(6);

	auto *header = new QHBoxLayout;
	const Theme &uiTheme = themeById(m_settings.theme);
	const QColor uiText = uiTheme.editor.foreground;
	const QColor uiMuted = blendMuted(uiText,
		uiTheme.palette.color(QPalette::Base));
	m_title = new QLabel(QStringLiteral("模块图 · %1").arg(graph.moduleName), this);
	m_title->setObjectName(QStringLiteral("diagramTitleLabel"));
	m_title->setStyleSheet(QStringLiteral("color: %1;").arg(uiText.name()));
	QFont titleFont = m_title->font();
	titleFont.setBold(true);
	m_title->setFont(titleFont);
	header->addWidget(m_title);
	m_path = new QLabel(m_contextPath.isEmpty() ? graph.file : m_contextPath, this);
	m_path->setObjectName(QStringLiteral("diagramPathLabel"));
	m_path->setStyleSheet(QStringLiteral("color: %1;").arg(uiMuted.name()));
	header->addWidget(m_path);
	header->addStretch(1);
	auto *fitButton = new CompactToolButton(this);
	fitButton->setObjectName(QStringLiteral("diagramFitButton"));
	fitButton->setText(QStringLiteral("适应窗口"));
	fitButton->setToolTip(QStringLiteral("缩放整张图到当前视口"));
	stylePanelHeaderButton(fitButton);
	auto *actualSizeButton = new CompactToolButton(this);
	actualSizeButton->setObjectName(QStringLiteral("diagramActualSizeButton"));
	actualSizeButton->setText(QStringLiteral("100%"));
	actualSizeButton->setToolTip(QStringLiteral("恢复 100% 并回到左上角"));
	stylePanelHeaderButton(actualSizeButton);
	auto *exportButton = new CompactToolButton(this);
	exportButton->setText(QStringLiteral("导出 PNG"));
	stylePanelHeaderButton(exportButton);
	header->addWidget(fitButton);
	header->addWidget(actualSizeButton);
	header->addWidget(exportButton);
	layout->addLayout(header);

	QElapsedTimer initialRenderTimer;
	initialRenderTimer.start();
	m_canvas = new ModuleDiagramCanvas(m_graph, m_settings, state, this);
	auto *canvasScroll = new QScrollArea(this);
	canvasScroll->setObjectName(QStringLiteral("moduleDiagramScroll"));
	canvasScroll->setFrameShape(QFrame::NoFrame);
	canvasScroll->setWidgetResizable(false);
	canvasScroll->setWidget(m_canvas);
	canvasScroll->viewport()->installEventFilter(m_canvas);
	// 筛选/布局面板由主窗口的“模块图筛选”侧栏托管（可拖动/浮动/放左栏）；
	// 窗口本身只保留画布，面板先挂在窗口下作为未托管兜底。
	m_pendingSettings = m_settings;
	m_filter = new ModuleSignalFilter(m_graph, state, m_settings, uiMuted, [this] {
			m_canvas->refresh();
			updateSummary();
		}, [this](const QString &scheme, bool titleInside, bool adaptiveHeight,
			bool remember) {
			m_pendingSettings.diagramScheme = scheme;
			m_pendingSettings.diagramTitleInside = titleInside;
			m_pendingSettings.diagramAdaptiveHeight = adaptiveHeight;
			m_pendingSettings.diagramRememberOptions = remember;
			emit layoutSettingsRequested(scheme, titleInside, adaptiveHeight, remember);
		}, [this](const AppSettings &settings) {
			m_settings.diagramBlockFill = settings.diagramBlockFill;
			m_settings.diagramBlockFillCustom = settings.diagramBlockFillCustom;
			m_settings.diagramInputBusColor = settings.diagramInputBusColor;
			m_settings.diagramInputLineColor = settings.diagramInputLineColor;
			m_settings.diagramOutputBusColor = settings.diagramOutputBusColor;
			m_settings.diagramOutputLineColor = settings.diagramOutputLineColor;
			m_canvas->applyColorSettings(m_settings);
			emit colorSettingsRequested(m_settings);
		}, [this] {
			QElapsedTimer timer;
			timer.start();
			m_settings.diagramScheme = m_pendingSettings.diagramScheme;
			m_settings.diagramTitleInside = m_pendingSettings.diagramTitleInside;
			m_settings.diagramAdaptiveHeight = m_pendingSettings.diagramAdaptiveHeight;
			m_canvas->applySettings(m_settings);
			updateSummary();
			// 同步刷新一次，保证按钮显示 100% 时画布已经是新图。
			m_canvas->repaint();
			const QString schemeLabel =
				m_settings.diagramScheme == QLatin1String("simple") ? QStringLiteral("简修")
				: m_settings.diagramScheme == QLatin1String("refine") ? QStringLiteral("深修")
				: m_settings.diagramScheme == QLatin1String("grid") ? QStringLiteral("网格")
				: QStringLiteral("快速");
			emit noticeRequested(QStringLiteral("模块图 %1 · %2 · %3 · %4 · %5s")
				.arg(m_graph.moduleName).arg(schemeLabel)
				.arg(m_settings.diagramTitleInside ? QStringLiteral("标题内置")
					: QStringLiteral("标题外置"))
				.arg(m_settings.diagramAdaptiveHeight ? QStringLiteral("自适应高开")
					: QStringLiteral("自适应高关"))
				.arg(QString::number(timer.elapsed() / 1000.0, 'f', 1)));
		}, this);
	m_filter->hide();
	layout->addWidget(canvasScroll, 1);

	m_canvas->statusNote = [this](const QString &note) {
		m_layoutNote = note;
		updateSummary();
	};
	m_canvas->locationActivated = [this](const QString &file, int line) {
		emit locationActivated(file, line);
	};
	m_canvas->blockActivated = [this](const QString &module, const QString &file, int line) {
		emit moduleActivated(module, file, line);
	};
	m_canvas->moduleWireRequested = [this](int block, const QPoint &) {
		emit moduleWireRequested(block);
	};
	m_canvas->portWireRequested = [this](int block, const QString &port, const QPoint &) {
		emit portWireRequested(block, port);
	};
	m_canvas->portsActivated = [this](int block, const QSet<QString> &autoPorts,
		const QPoint &pos) {
		if (block < 0 || block >= m_graph.blocks.size())
			return;
		auto *popup = new PortListPopup(m_graph.blocks.at(block), autoPorts, &m_state,
			m_settings, [this] {
				m_canvas->refresh();
				updateSummary();
			}, this);
		popup->showAt(pos);
	};
	m_canvas->bundleActivated = [this](const BundleInfo &bundle, const QPoint &pos) {
		auto *popup = new BundlePopup(bundle, m_graph, m_settings,
			[this](const QString &file, int line) { emit locationActivated(file, line); },
			this);
		popup->showAt(pos);
	};
	connect(exportButton, &QToolButton::clicked, this, [this] {
		const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出模块图"),
			QStringLiteral("%1.png").arg(m_graph.moduleName), QStringLiteral("PNG 图片 (*.png)"));
		if (path.isEmpty())
			return;
		if (!m_canvas->renderImage(2.0).save(path))
			QMessageBox::warning(this, QStringLiteral("导出失败"), path);
	});
	connect(fitButton, &QToolButton::clicked, this, [this, canvasScroll] {
		canvasScroll->horizontalScrollBar()->setValue(0);
		canvasScroll->verticalScrollBar()->setValue(0);
		m_canvas->fitToViewport(canvasScroll->viewport()->size());
	});
	connect(actualSizeButton, &QToolButton::clicked, this, [this, canvasScroll] {
		canvasScroll->horizontalScrollBar()->setValue(0);
		canvasScroll->verticalScrollBar()->setValue(0);
		m_canvas->resetZoom();
	});

	const qint64 initialMs = initialRenderTimer.elapsed();
	QTimer::singleShot(0, this, [this, initialMs] {
		const QString schemeLabel =
			m_settings.diagramScheme == QLatin1String("simple") ? QStringLiteral("简修")
			: m_settings.diagramScheme == QLatin1String("refine") ? QStringLiteral("深修")
			: m_settings.diagramScheme == QLatin1String("grid") ? QStringLiteral("网格")
			: QStringLiteral("快速");
		emit noticeRequested(QStringLiteral("模块图 %1 · %2 · %3 · %4 · %5s")
			.arg(m_graph.moduleName).arg(schemeLabel)
			.arg(m_settings.diagramTitleInside ? QStringLiteral("标题内置")
				: QStringLiteral("标题外置"))
			.arg(m_settings.diagramAdaptiveHeight ? QStringLiteral("自适应高开")
				: QStringLiteral("自适应高关"))
			.arg(QString::number(initialMs / 1000.0, 'f', 1)));
	});
	updateSummary();
}

void ModuleDiagramWindow::refreshFonts() {
	if (m_canvas)
		m_canvas->refresh();
}

void ModuleDiagramWindow::applyTheme(const QString &themeId) {
	if (themeId.isEmpty())
		return;
	m_settings.theme = themeId;
	m_pendingSettings.theme = themeId;
	const Theme &theme = themeById(themeId);
	const QColor text = theme.editor.foreground;
	const QColor muted = blendMuted(text, theme.editor.background);
	if (m_title)
		m_title->setStyleSheet(QStringLiteral("color: %1;").arg(text.name()));
	if (m_path)
		m_path->setStyleSheet(QStringLiteral("color: %1;").arg(muted.name()));
	if (m_canvas)
		m_canvas->applyTheme(theme);
	if (m_filter)
		m_filter->applyTheme(themeId, muted);
	update();
}

ModuleDiagramWindow::~ModuleDiagramWindow() = default;



QWidget *ModuleDiagramWindow::filterWidget() const {
	return m_filter;
}

void ModuleDiagramWindow::detachFilter() {
	m_filter = nullptr;
}

QSet<QString> ModuleDiagramWindow::hiddenSignals() const {
	return m_canvas ? m_canvas->hiddenSignals() : QSet<QString>();
}

void ModuleDiagramWindow::restoreSignals(const QSet<QString> &hidden,
	const QSet<QString> &shownPorts, const QSet<QString> &hiddenBlocks) {
	if (m_canvas)
		m_canvas->restoreSignals(hidden, shownPorts, hiddenBlocks);
	refreshFilter();
}

void ModuleDiagramWindow::requestRegenerate() {
	emit regenerateRequested();
}

QSet<QString> ModuleDiagramWindow::shownPorts() const {
	return m_canvas ? m_canvas->shownPorts() : QSet<QString>();
}

QSet<QString> ModuleDiagramWindow::hiddenBlocks() const {
	return m_canvas ? m_canvas->hiddenBlocks() : QSet<QString>();
}

void ModuleDiagramWindow::refreshFilter() {
	if (m_filter)
		m_filter->refresh();
	if (m_canvas)
		m_canvas->refresh();
	updateSummary();
}

void ModuleDiagramWindow::updateSummary() {
	int hidden = 0;
	for (const SignalInfo &signal : m_graph.signalList) {
		if (signal.structural && m_canvas && m_canvas->hiddenSignals().contains(signal.name))
			++hidden;
	}
	int hiddenModules = 0;
	if (m_canvas) {
		for (const BlockInfo &block : m_graph.blocks) {
			if (m_canvas->hiddenBlocks().contains(block.instanceName))
				++hiddenModules;
		}
	}
	const QString modules = hiddenModules > 0
		? QStringLiteral("显示 %1/%2 个子模块").arg(m_graph.blocks.size() - hiddenModules)
			.arg(m_graph.blocks.size())
		: QStringLiteral("%1 个子模块").arg(m_graph.blocks.size());
	const QString schemeLabel =
		m_settings.diagramScheme == QLatin1String("simple") ? QStringLiteral("简修")
		: m_settings.diagramScheme == QLatin1String("refine") ? QStringLiteral("深修")
		: m_settings.diagramScheme == QLatin1String("grid") ? QStringLiteral("网格")
		: QStringLiteral("快速");
	const QString options = QStringLiteral("%1 · %2%3").arg(schemeLabel)
		.arg(m_settings.diagramTitleInside ? QStringLiteral("标题内置")
			: QStringLiteral("标题外置"))
		.arg(m_settings.diagramAdaptiveHeight ? QStringLiteral(" · 自适应高")
			: QString());
	QStringList lines;
	lines << QStringLiteral("%1 · %2 · %3 个信号%4").arg(modules, options)
		.arg(m_graph.signalList.size())
		.arg(hidden > 0 ? QStringLiteral(" · 已隐藏 %1").arg(hidden) : QString());
	lines << QStringLiteral("单击方块：输入 → 输出 → 双向 → 复位");
	lines << QStringLiteral("Esc 或点击画布空白处退出");
	if (!m_layoutNote.isEmpty())
		lines << m_layoutNote;
	if (lines == m_summaryLines)
		return;
	m_summaryLines = lines;
	emit summaryChanged();
}

bool ModuleDiagramWindow::addSignal(const QString &name, QString *message) {
	if (name.isEmpty()) {
		if (message)
			*message = QStringLiteral("没有选中信号");
		return false;
	}
	const SignalInfo *found = nullptr;
	for (const SignalInfo &signal : m_graph.signalList) {
		if (signal.name == name) {
			found = &signal;
			break;
		}
	}
	if (!found) {
		if (message)
			*message = QStringLiteral("当前模块没有信号：%1").arg(name);
		return false;
	}
	if (!found->structural) {
		if (message)
			*message = QStringLiteral("信号 %1 不参与模块图（assign 不再展开）").arg(name);
		return false;
	}
	m_canvas->setHiddenSignal(name, false);
	if (message)
		*message = QStringLiteral("已显示模块图信号：%1").arg(name);
	refreshFilter();
	return true;
}

} // namespace svedit::diagram
