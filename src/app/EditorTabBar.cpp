#include "app/EditorTabBar.h"

#include <QAbstractButton>
#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QProxyStyle>
#include <QResizeEvent>
#include <QScreen>
#include <QShortcut>
#include <QSizePolicy>
#include <QStyle>
#include <QStyleOptionTab>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace svedit {
namespace {

/// 只缩小编辑标签栏的水平内边距；Qt 默认 24px（左右各 12px），文件名很短时也显得空。
class TabBarStyle : public QProxyStyle {
public:
	TabBarStyle() = default;

	int pixelMetric(PixelMetric metric, const QStyleOption *option = nullptr,
		const QWidget *widget = nullptr) const override {
		if (metric == PM_TabBarTabHSpace)
			return 12;
		return QProxyStyle::pixelMetric(metric, option, widget);
	}
};

/// 标签关闭按钮：始终保留 16px 空间但不绘制；只有鼠标悬停该标签时才显示 X，
/// 避免普通状态下每个标签都露出关闭按钮，同时悬停时不发生标签宽度跳动。
class TabCloseButton : public QAbstractButton {
public:
	explicit TabCloseButton(QWidget *parent = nullptr) : QAbstractButton(parent) {
		setObjectName(QStringLiteral("editorTabCloseButton"));
		setFixedSize(16, 16);
		setFocusPolicy(Qt::NoFocus);
		setAttribute(Qt::WA_Hover, true);
		setAttribute(Qt::WA_TransparentForMouseEvents, true);
		setCursor(Qt::ArrowCursor);
		setToolTip(QStringLiteral("关闭标签"));
	}

	void setActive(bool active) {
		if (m_active == active)
			return;
		m_active = active;
		setAttribute(Qt::WA_TransparentForMouseEvents, !active);
		setCursor(active ? Qt::PointingHandCursor : Qt::ArrowCursor);
		setProperty("active", active);
		update();
	}

	QSize sizeHint() const override { return QSize(16, 16); }
	QSize minimumSizeHint() const override { return QSize(16, 16); }

protected:
	bool event(QEvent *event) override {
		if (event->type() == QEvent::Enter || event->type() == QEvent::Leave)
			update();
		return QAbstractButton::event(event);
	}

	void paintEvent(QPaintEvent *) override {
		if (!m_active)
			return;
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		if (underMouse()) {
			QColor background = palette().color(QPalette::Midlight);
			background.setAlpha(170);
			painter.setPen(Qt::NoPen);
			painter.setBrush(background);
			painter.drawRoundedRect(rect().adjusted(1, 1, -1, -1), 3, 3);
		}
		painter.setPen(QPen(palette().color(QPalette::WindowText), 1.3));
		painter.drawLine(QPointF(4.5, 4.5), QPointF(11.5, 11.5));
		painter.drawLine(QPointF(11.5, 4.5), QPointF(4.5, 11.5));
	}

private:
	bool m_active = false;
};

} // namespace

EditorTabWidget::EditorTabWidget(QWidget *parent)
	: QTabWidget(parent) {
}

void EditorTabWidget::installTabBar(EditorTabBar *bar) {
	setTabBar(bar);
}

EditorTabBar::EditorTabBar(QTabWidget *group, QWidget *parent)
	: QTabBar(parent), m_group(group) {
	auto *tabStyle = new TabBarStyle;
	tabStyle->setParent(this);
	setStyle(tabStyle);
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	setAcceptDrops(true);
	setMovable(false);
	// 标签按内容自然宽度排布；空间不足时改为末尾溢出按钮，不压缩文件名。
	setExpanding(false);
	setElideMode(Qt::ElideRight);
	setMouseTracking(true);
	setTabsClosable(false);
	setUsesScrollButtons(false);
	m_overflowButton = new QToolButton(this);
	m_overflowButton->setObjectName(QStringLiteral("editorTabOverflowButton"));
	m_overflowButton->setAutoRaise(true);
	m_overflowButton->setFocusPolicy(Qt::NoFocus);
	m_overflowButton->setCursor(Qt::PointingHandCursor);
	m_overflowButton->setToolTip(QStringLiteral("显示折叠的标签页"));
	m_overflowButton->hide();
	connect(m_overflowButton, &QToolButton::clicked, this, [this] { showOverflowPopup(); });
	connect(this, &QTabBar::currentChanged, this, [this](int) { updateOverflow(); });
	connect(this, &QTabBar::tabMoved, this, [this](int, int) {
		updateCloseButtons();
		updateOverflow();
	});
}

void EditorTabBar::tabInserted(int index) {
	QTabBar::tabInserted(index);
	ensureCloseButton(index);
	updateCloseButtons();
	updateOverflow();
	scheduleOverflowUpdate();
}

void EditorTabBar::tabRemoved(int index) {
	QTabBar::tabRemoved(index);
	m_hoveredTab = -1;
	// QTabBar 只在“相邻页可见”时自动补选当前页；溢出折叠后相邻页可能不可见，
	// 因而会留下 count>0 / currentIndex==-1。这里显式选一个仍可见的页面。
	if (currentIndex() < 0 && count() > 0) {
		int candidate = -1;
		for (int i = qBound(0, index, count() - 1); i < count(); ++i) {
			if (isTabVisible(i)) {
				candidate = i;
				break;
			}
		}
		if (candidate < 0) {
			for (int i = qMin(index - 1, count() - 1); i >= 0; --i) {
				if (isTabVisible(i)) {
					candidate = i;
					break;
				}
			}
		}
		if (candidate < 0)
			candidate = qBound(0, index, count() - 1);
		if (!isTabVisible(candidate))
			setTabVisible(candidate, true);
		setCurrentIndex(candidate);
	}
	updateCloseButtons();
	updateOverflow();
	scheduleOverflowUpdate();
}

void EditorTabBar::ensureCloseButton(int index) {
	if (index < 0 || index >= count() || tabButton(index, QTabBar::RightSide))
		return;
	auto *button = new TabCloseButton(this);
	setTabButton(index, QTabBar::RightSide, button);
	connect(button, &QAbstractButton::clicked, this, [this, button] {
		for (int i = 0; i < count(); ++i) {
			if (tabButton(i, QTabBar::RightSide) == button) {
				emit closeRequested(i);
				return;
			}
		}
	});
}

void EditorTabBar::updateCloseButtons() {
	for (int i = 0; i < count(); ++i) {
		QWidget *widget = tabButton(i, QTabBar::RightSide);
		if (widget && widget->objectName() == QLatin1String("editorTabCloseButton"))
			static_cast<TabCloseButton *>(widget)->setActive(i == m_hoveredTab);
	}
}

void EditorTabBar::refreshOverflow() {
	updateOverflow();
}

void EditorTabBar::scheduleOverflowUpdate() {
	if (m_overflowUpdateScheduled)
		return;
	m_overflowUpdateScheduled = true;
	QTimer::singleShot(0, this, [this] {
		m_overflowUpdateScheduled = false;
		updateOverflow();
	});
}

QSize EditorTabBar::tabSizeHint(int index) const {
	const QSize natural = QTabBar::tabSizeHint(index);
	if (index != currentIndex() || !m_overflowButton || width() <= 0)
		return natural;

	// 单个超长当前标签必须真正缩短布局宽度，不能只把最小宽度传小：
	// QTabBar 仍会按自然最大宽把 rect 画到栏外。普通标签始终返回自然宽度，
	// 只有当前标签在自身放不下时收到栏宽（需要时再扣除 »N）约束。
	int reserved = 0;
	if (count() > 1) {
		int totalWidth = 0;
		for (int i = 0; i < count(); ++i)
			totalWidth += qMax(1, naturalTabSizeHint(i).width());
		if (totalWidth > width())
			reserved = overflowButtonWidth() + 2;
	}
	const int available = qMax(1, width() - reserved);
	if (natural.width() <= available)
		return natural;
	QSize fitted = natural;
	fitted.setWidth(available);
	return fitted;
}

QSize EditorTabBar::minimumTabSizeHint(int index) const {
	// 普通标签仍锁自然宽度；当前超长标签由 tabSizeHint() 给出可省略的布局宽度。
	return tabSizeHint(index);
}

QSize EditorTabBar::minimumSizeHint() const {
	QSize hint = QTabBar::minimumSizeHint();
	// 不用所有可见标签的自然宽度决定主窗口最小尺寸，否则一个超长文件名会把
	// QTabWidget/QSplitter/QMainWindow 一路撑到屏幕外。给标签栏保留一个能显示
	// 当前标签（必要时含 »N）的紧凑下界，其余空间交给溢出逻辑。
	int minimumWidth = qMax(72,
		fontMetrics().horizontalAdvance(QStringLiteral("…")) + 36);
	if (count() > 1)
		minimumWidth += overflowButtonWidth() + 2;
	hint.setWidth(qMin(hint.width(), minimumWidth));
	return hint;
}

int EditorTabBar::overflowButtonWidth() const {
	// 固定按最多五位折叠数预留宽度，避免 »9 → »10 时可用宽度反复变化。
	return qMax(30, fontMetrics().horizontalAdvance(QStringLiteral("»99999")) + 12);
}

void EditorTabBar::updateOverflow() {
	if (m_updatingVisibility || !m_overflowButton)
		return;
	const int total = count();
	// 移除当前页时 QTabBar 会短暂进入“无当前页”状态；此时重排会把即将移除的
	// 当前页也隐藏，导致删除完成后整组没有当前页。等 tabRemoved/currentChanged
	// 给出稳定状态后再算。
	if (total > 0 && currentIndex() < 0)
		return;
	m_updatingVisibility = true;
	QVector<int> widths;
	widths.reserve(total);
	int naturalWidth = 0;
	for (int i = 0; i < total; ++i) {
		const int width = qMax(1, naturalTabSizeHint(i).width());
		widths.append(width);
		naturalWidth += width;
	}

	const int barWidth = qMax(0, width());
	int capacity = total;
	int hidden = 0;
	int available = barWidth;
	if (total > 0 && naturalWidth > barWidth) {
		m_overflowButton->setFixedWidth(overflowButtonWidth());
		// 只有一个超长当前标签时没有折叠列表，按钮宽度不应白占；
		// 多标签才为末尾的 »N 预留位置。
		if (total > 1)
			available = qMax(0, barWidth - overflowButtonWidth() - 2);
		capacity = 0;
		int used = 0;
		while (capacity < total && used + widths.at(capacity) <= available) {
			used += widths.at(capacity);
			++capacity;
		}
		// 极窄分栏也至少保留当前标签，避免当前文件突然从标签栏消失。
		if (capacity == 0 && currentIndex() >= 0)
			capacity = 1;
		hidden = qMax(0, total - capacity);
	}

	int first = 0;
	const int current = currentIndex();
	if (capacity > 0 && current >= capacity)
		first = qMin(current - capacity + 1, qMax(0, total - capacity));
	// currentChanged 后可见窗口会整体后移；后续标签可能比前缀更宽。
	// 按实际可见窗口再收一档，避免“前面的标签放得下”误判当前窗口也放得下。
	while (capacity > 1) {
		int used = 0;
		for (int i = first; i < first + capacity; ++i)
			used += widths.at(i);
		if (used <= available)
			break;
		--capacity;
		if (current >= capacity)
			first = qMin(current - capacity + 1, qMax(0, total - capacity));
	}
	bool visibilityChanged = false;
	for (int i = 0; i < total; ++i) {
		const bool visible = i >= first && i < first + capacity;
		if (isTabVisible(i) == visible)
			continue;
		setTabVisible(i, visible);
		visibilityChanged = true;
	}
	if (visibilityChanged) {
		// Qt 6 的 setTabVisible() 会把 layoutDirty 直接赋成“本次是否变化”；
		// 循环末尾若碰到状态未变的标签，就会把前面累积的脏标记清掉，
		// 新显示的标签因而保留空 rect。用同值 iconSize 重新标脏，保证下一次
		// paint/tabRect 会执行完整布局。
		setIconSize(iconSize());
	}

	m_overflowButton->setVisible(hidden > 0);
	if (hidden > 0) {
		m_overflowButton->setText(QStringLiteral("»%1").arg(hidden));
		const int buttonHeight = qMax(22, height() - 8);
		m_overflowButton->setFixedHeight(buttonHeight);
		m_overflowButton->move(width() - m_overflowButton->width() - 2,
			qMax(0, (height() - buttonHeight) / 2));
		m_overflowButton->raise();
	}
	m_updatingVisibility = false;
	update();
}

void EditorTabBar::showOverflowPopup() {
	if (!m_overflowButton || m_overflowButton->isHidden())
		return;
	auto *popup = new QWidget(this, Qt::Popup);
	popup->setObjectName(QStringLiteral("editorTabOverflowPopup"));
	popup->setAttribute(Qt::WA_DeleteOnClose);
	auto *layout = new QVBoxLayout(popup);
	layout->setContentsMargins(6, 6, 6, 6);
	layout->setSpacing(4);

	auto *search = new QLineEdit(popup);
	search->setObjectName(QStringLiteral("editorTabOverflowSearch"));
	search->setPlaceholderText(QStringLiteral("搜索折叠的标签…"));
	search->setClearButtonEnabled(true);
	search->setMinimumWidth(320);
	search->setAccessibleName(QStringLiteral("搜索折叠的标签"));
	layout->addWidget(search);

	auto *list = new QListWidget(popup);
	list->setObjectName(QStringLiteral("editorTabOverflowList"));
	list->setFrameShape(QFrame::NoFrame);
	list->setSelectionMode(QAbstractItemView::SingleSelection);
	list->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	list->setTextElideMode(Qt::ElideRight);
	list->setIconSize(QSize(16, 16));
	list->setAccessibleName(QStringLiteral("折叠的标签页"));
	layout->addWidget(list, 1);

	for (int i = 0; i < count(); ++i) {
		if (isTabVisible(i))
			continue;
		auto *item = new QListWidgetItem(tabIcon(i), tabText(i), list);
		item->setToolTip(tabToolTip(i));
		item->setData(Qt::UserRole, i);
		item->setData(Qt::UserRole + 1, tabText(i) + QLatin1Char('\n') + tabToolTip(i));
	}

	auto activate = [this, popup](QListWidgetItem *item) {
		if (!item)
			return;
		const int index = item->data(Qt::UserRole).toInt();
		popup->close();
		if (index >= 0 && index < count())
			emit overflowTabActivated(index);
	};
	connect(list, &QListWidget::itemClicked, this, activate);
	connect(list, &QListWidget::itemActivated, this, activate);
	connect(search, &QLineEdit::returnPressed, this, [list, activate] {
		activate(list->currentItem());
	});
	connect(search, &QLineEdit::textChanged, this, [list](const QString &text) {
		const QString needle = text.trimmed();
		QListWidgetItem *firstVisible = nullptr;
		for (int i = 0; i < list->count(); ++i) {
			QListWidgetItem *item = list->item(i);
			const bool visible = needle.isEmpty()
				|| item->data(Qt::UserRole + 1).toString().contains(needle, Qt::CaseInsensitive);
			item->setHidden(!visible);
			if (visible && !firstVisible)
				firstVisible = item;
		}
		list->setCurrentItem(firstVisible);
	});
	auto *escape = new QShortcut(QKeySequence::Cancel, popup);
	connect(escape, &QShortcut::activated, popup, &QWidget::close);

	const int rowHeight = list->count() > 0 ? qMax(22, list->sizeHintForRow(0)) : 24;
	const int contentHeight = search->sizeHint().height()
		+ rowHeight * qMin(list->count(), 12) + 24;
	popup->resize(380, qBound(96, contentHeight, 360));
	const QPoint below = mapToGlobal(QPoint(width() - m_overflowButton->width(), height()));
	QScreen *screen = QGuiApplication::screenAt(below);
	const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 800, 600);
	QPoint pos = below;
	if (pos.y() + popup->height() > available.bottom())
		pos.setY(mapToGlobal(QPoint()).y() - popup->height());
	pos.setX(qBound(available.left(), pos.x(), qMax(available.left(),
		available.right() - popup->width() + 1)));
	popup->move(pos);
	search->setFocus();
	popup->show();
}

QRect EditorTabBar::closeButtonRect(int index) const {
	if (index < 0 || index >= count())
		return QRect();
	if (QWidget *button = tabButton(index, QTabBar::RightSide))
		return button->geometry();
	return QRect();
}

void EditorTabBar::resizeEvent(QResizeEvent *event) {
	QTabBar::resizeEvent(event);
	scheduleOverflowUpdate();
}

void EditorTabBar::showEvent(QShowEvent *event) {
	QTabBar::showEvent(event);
	scheduleOverflowUpdate();
}

void EditorTabBar::tabLayoutChange() {
	QTabBar::tabLayoutChange();
	scheduleOverflowUpdate();
}

void EditorTabBar::changeEvent(QEvent *event) {
	QTabBar::changeEvent(event);
	if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange)
		scheduleOverflowUpdate();
}

void EditorTabBar::mousePressEvent(QMouseEvent *event) {
	m_pressIndex = -1;
	if (event->button() == Qt::LeftButton) {
		const int index = tabAt(event->pos());
		if (index >= 0 && tabRect(index).contains(event->pos())) {
			m_pressIndex = index;
			m_pressPos = event->pos();
		}
	}
	QTabBar::mousePressEvent(event);
}

void EditorTabBar::mouseReleaseEvent(QMouseEvent *event) {
	QTabBar::mouseReleaseEvent(event);
}

void EditorTabBar::mouseMoveEvent(QMouseEvent *event) {
	const int hovered = tabAt(event->pos());
	if (hovered != m_hoveredTab) {
		m_hoveredTab = hovered;
		updateCloseButtons();
	}
	if (m_pressIndex < 0 || !(event->buttons() & Qt::LeftButton)
		|| (event->pos() - m_pressPos).manhattanLength() < QApplication::startDragDistance()) {
		QTabBar::mouseMoveEvent(event);
		return;
	}
	if (m_pressIndex >= count()) {
		m_pressIndex = -1;
		return;
	}
	const int draggedIndex = m_pressIndex;
	auto *drag = new QDrag(this);
	auto *mime = new QMimeData;
	mime->setData(QLatin1String(editorTabMimeType()), QByteArray::number(draggedIndex));
	drag->setMimeData(mime);
	const QRect rect = tabRect(draggedIndex);
	drag->setPixmap(grab(rect));
	drag->setHotSpot(m_pressPos - rect.topLeft());
	m_pressIndex = -1;
	const Qt::DropAction performed = drag->exec(Qt::MoveAction);
	event->accept();
	// 没落在任何标签栏上、并且已经拖出本窗口：请求独立成窗口。
	if (performed == Qt::IgnoreAction && draggedIndex >= 0 && draggedIndex < count()
		&& window() && !window()->frameGeometry().contains(QCursor::pos()))
		emit detachRequested(draggedIndex);
}

void EditorTabBar::dragEnterEvent(QDragEnterEvent *event) {
	if (event->mimeData()->hasUrls()
		|| event->mimeData()->hasFormat(QLatin1String(editorTabMimeType())))
		event->acceptProposedAction();
	else
		event->ignore();
}

void EditorTabBar::dragMoveEvent(QDragMoveEvent *event) {
	if (event->mimeData()->hasUrls()
		|| event->mimeData()->hasFormat(QLatin1String(editorTabMimeType())))
		event->acceptProposedAction();
	else
		event->ignore();
}

void EditorTabBar::dropEvent(QDropEvent *event) {
	// 外部文件：标签栏是最自然的投放点，转交主窗口打开（内部标签拖动没有 URL）。
	if (event->mimeData()->hasUrls()) {
		event->acceptProposedAction();
		emit externalUrlsDropped(event->mimeData()->urls());
		return;
	}
	auto *source = qobject_cast<EditorTabBar *>(event->source());
	if (!source || !event->mimeData()->hasFormat(QLatin1String(editorTabMimeType()))) {
		event->ignore();
		return;
	}
	bool ok = false;
	const int sourceIndex = event->mimeData()->data(QLatin1String(editorTabMimeType())).toInt(&ok);
	if (!ok) {
		event->ignore();
		return;
	}
	emit transferRequested(source, sourceIndex, this, tabAt(event->pos()), edgeAt(event->pos()));
	event->acceptProposedAction();
}

void EditorTabBar::leaveEvent(QEvent *event) {
	m_hoveredTab = -1;
	updateCloseButtons();
	QTabBar::leaveEvent(event);
}

void EditorTabBar::contextMenuEvent(QContextMenuEvent *event) {
	const int index = tabAt(event->pos());
	if (index >= 0)
		emit contextMenuRequested(index, mapToGlobal(event->pos()));
	event->accept();
}

int EditorTabBar::edgeAt(const QPoint &pos) const {
	const int xMargin = qMin(28, qMax(10, width() / 6));
	const int yMargin = qMax(8, height() / 4);
	if (pos.y() < yMargin)
		return Qt::TopEdge;
	if (pos.y() > height() - yMargin)
		return Qt::BottomEdge;
	if (pos.x() < xMargin)
		return Qt::LeftEdge;
	if (pos.x() > width() - xMargin)
		return Qt::RightEdge;
	return 0;
}

} // namespace svedit
