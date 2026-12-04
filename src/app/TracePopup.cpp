#include "app/TracePopup.h"

#include <QApplication>
#include <QCursor>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHideEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit {

namespace {
constexpr int kPopupWidth = 640;
constexpr int kMinPopupWidth = 360;
constexpr int kMaxBodyHeight = 380;
constexpr int kResizeHandleWidth = 7;
}

TracePopup::TracePopup(QWidget *parent)
	: QFrame(parent) {
	setObjectName(QStringLiteral("tracePopup"));
	setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
	setAttribute(Qt::WA_ShowWithoutActivating, true);
	setFocusPolicy(Qt::NoFocus);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);

	auto *header = new QWidget(this);
	m_header = header;
	header->setObjectName(QStringLiteral("tracePopupHeader"));
	auto *headerLayout = new QHBoxLayout(header);
	headerLayout->setContentsMargins(10, 8, 10, 6);
	headerLayout->setSpacing(8);
	m_title = new QLabel(header);
	m_title->setObjectName(QStringLiteral("tracePopupTitle"));
	QFont titleFont = QApplication::font();
	titleFont.setBold(true);
	m_title->setFont(titleFont);
	m_hint = new QLabel(QStringLiteral("F2 固定 · Esc 关闭"), header);
	m_hint->setObjectName(QStringLiteral("tracePopupHint"));
	QFont hintFont = QApplication::font();
	hintFont.setPointSize(std::max(7, hintFont.pointSize() - 1));
	m_hint->setFont(hintFont);
	headerLayout->addWidget(m_title, 1);

	m_expandCollapse = new QToolButton(header);
	m_expandCollapse->setObjectName(QStringLiteral("traceExpandCollapseButton"));
	m_expandCollapse->setAutoRaise(true);
	m_expandCollapse->setFocusPolicy(Qt::NoFocus);
	m_expandCollapse->setCursor(Qt::PointingHandCursor);
	m_expandCollapse->setText(QStringLiteral("折叠"));
	m_expandCollapse->setToolTip(QStringLiteral("全部折叠追踪树"));
	QFont expandFont = hintFont;
	m_expandCollapse->setFont(expandFont);
	connect(m_expandCollapse, &QToolButton::clicked, this, [this] {
		bool anyExpanded = false;
		for (int i = 0; i < m_rowExpanded.size(); ++i) {
			if (m_rowHasChildren.at(i) && m_rowExpanded.at(i)) {
				anyExpanded = true;
				break;
			}
		}
		setAllExpanded(!anyExpanded);
	});
	m_graphButton = new QToolButton(header);
	m_graphButton->setObjectName(QStringLiteral("tracePopupGraphButton"));
	m_graphButton->setAutoRaise(true);
	m_graphButton->setFocusPolicy(Qt::NoFocus);
	m_graphButton->setCursor(Qt::PointingHandCursor);
	m_graphButton->setText(QStringLiteral("路径图"));
	m_graphButton->setToolTip(QStringLiteral("把驱动与负载画成路径图；精简时先展开当前方向的一侧"));
	m_graphButton->setFont(hintFont);
	headerLayout->addWidget(m_graphButton);
	connect(m_graphButton, &QToolButton::clicked, this, [this] {
		emit graphRequested();
	});
	m_graphButton->hide();

	headerLayout->addWidget(m_expandCollapse);
	m_expandCollapse->hide();

	headerLayout->addWidget(m_hint);
	layout->addWidget(header);

	m_scroll = new QScrollArea(this);
	m_scroll->setObjectName(QStringLiteral("tracePopupScroll"));
	m_scroll->setWidgetResizable(true);
	m_scroll->setFrameShape(QFrame::NoFrame);
	m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	layout->addWidget(m_scroll, 1);
	// 滚动条出现/消失会改变右下角可用空间：缩放手柄要跟着让位，不能被滚动条盖住。
	connect(m_scroll->verticalScrollBar(), &QScrollBar::rangeChanged, this,
		[this](int, int) { updateGripPosition(); });

	m_rowTip = new QLabel(this);
	m_rowTip->setObjectName(QStringLiteral("tracePopupRowTip"));
	m_rowTip->setTextFormat(Qt::PlainText);
	m_rowTip->setWordWrap(true);
	m_rowTip->setMargin(4);
	m_rowTip->hide();
	m_rowTipTimer = new QTimer(this);
	m_rowTipTimer->setSingleShot(true);
	m_rowTipTimer->setInterval(350);
	connect(m_rowTipTimer, &QTimer::timeout, this, [this] {
		if (m_rowTipText.isEmpty() || !m_rowTip)
			return;
		const QFontMetrics metrics(m_rowTip->font());
		const QRect bounds = metrics.boundingRect(QRect(0, 0, 420, 1200),
			Qt::TextWordWrap, m_rowTipText);
		m_rowTip->setFixedWidth(std::clamp(bounds.width() + 16, 160, 420));
		m_rowTip->setText(m_rowTipText);
		m_rowTip->adjustSize();
		QPoint position = mapFromGlobal(QCursor::pos()) + QPoint(12, 18);
		position.setX(std::clamp(position.x(), 2,
			std::max(2, width() - m_rowTip->width() - 2)));
		position.setY(std::clamp(position.y(), 2,
			std::max(2, height() - m_rowTip->height() - 2)));
		m_rowTip->move(position);
		m_rowTip->raise();
		m_rowTip->show();
	});

	// 固定后右下角显示缩放手柄；标题栏可拖动移动窗口。
	m_sizeGrip = new QLabel(QStringLiteral("◢"), this);
	m_sizeGrip->setObjectName(QStringLiteral("tracePopupSizeGrip"));
	m_sizeGrip->setAlignment(Qt::AlignCenter);
	m_sizeGrip->setCursor(Qt::SizeFDiagCursor);
	m_sizeGrip->setFixedSize(18, 18);
	m_sizeGrip->setToolTip(QStringLiteral("拖动调整窗口大小"));
	m_sizeGrip->hide();
}

void TracePopup::applyColors(const QColor &background, const QColor &border,
	const QColor &text, const QColor &muted) {
	m_backgroundColor = background;
	setStyleSheet(QStringLiteral(
		"QFrame#tracePopup { background: %1; border: 1px solid %2; border-radius: 6px; }"
		"QScrollArea#tracePopupScroll { background: transparent; border: none; }"
		"QLabel#tracePopupTitle { color: %3; }"
		"QLabel#tracePopupHint { color: %4; }"
		"QToolButton#traceExpandCollapseButton { color: %4; background: transparent;"
		" border: none; padding: 0 4px; }"
		"QToolButton#tracePopupGraphButton { color: %4; background: transparent;"
		" border: none; padding: 0 4px; }"
		"QToolButton#tracePopupGraphButton:hover { color: %3; }"
		"QLabel#tracePopupSizeGrip { color: %4; }"
		"QLabel#tracePopupRowTip { background: %1; color: %3;"
		" border: 1px solid %2; border-radius: 4px; }")
		.arg(background.name(), border.name(), text.name(), muted.name()));
	// 正文在 QScrollArea 的 viewport 里，默认按调色板 Base 填底；显式跟随传入背景，
	// 避免面板色与 viewport 色不一致时出现「浅色标题 + 深色正文」的拼色。
	if (m_scroll) {
		QWidget *viewport = m_scroll->viewport();
		QPalette viewportPalette = viewport->palette();
		viewportPalette.setColor(QPalette::Base, background);
		viewportPalette.setColor(QPalette::Window, background);
		viewport->setPalette(viewportPalette);
		viewport->setAutoFillBackground(true);
		if (m_content)
			m_content->setAutoFillBackground(false);
	}
}

void TracePopup::rebuildContent(const QVector<TracePopupRow> &rows, const QColor &text,
	const QColor &muted) {
	if (m_graphButton)
		m_graphButton->setVisible(!rows.isEmpty());
	m_rowIndex.clear();
	m_rowEnabled.clear();
	m_rowHeader.clear();
	m_rowMore.clear();
	m_rowWidgets.clear();
	m_rowExpanders.clear();
	m_rowExpanded.clear();
	m_rowHasChildren.clear();
	m_rowDepths.clear();
	m_content = new QWidget;
	m_content->setObjectName(QStringLiteral("tracePopupContent"));
	// 行容器自己铺底：viewport/内容两边都不依赖平台调色板的 Base，避免拼色。
	m_content->setAutoFillBackground(true);
	{
		QPalette contentPalette = m_content->palette();
		contentPalette.setColor(QPalette::Window, m_backgroundColor);
		contentPalette.setColor(QPalette::Base, m_backgroundColor);
		m_content->setPalette(contentPalette);
	}
	auto *layout = new QVBoxLayout(m_content);
	layout->setContentsMargins(10, 2, 10, 8);
	layout->setSpacing(1);
	m_rowsLayout = layout;

	const QFont ui = QApplication::font();
	const QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	QFont signalFont = mono;
	signalFont.setBold(true);
	for (int i = 0; i < rows.size(); ++i) {
		const TracePopupRow &row = rows.at(i);
		auto *rowWidget = new QWidget(m_content);
		rowWidget->setObjectName(QStringLiteral("tracePopupRow"));
		if (row.enabled && !row.header)
			rowWidget->setCursor(Qt::PointingHandCursor);
		auto *rowLayout = new QHBoxLayout(rowWidget);
		rowLayout->setContentsMargins(0, 2, 0, 2);
		rowLayout->setSpacing(7);

		auto addLabel = [&](const QString &text, const QFont &font, const QColor &color,
			int stretch) {
			auto *label = new QLabel(text, rowWidget);
			label->setFont(font);
			label->setTextFormat(Qt::PlainText);
			label->setProperty("traceTipText", text);
			label->setStyleSheet(QStringLiteral("color: %1; background: transparent;")
				.arg(color.name()));
			if (stretch > 0) {
				label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
				rowLayout->addWidget(label, stretch);
			} else {
				rowLayout->addWidget(label);
			}
			m_rowIndex.insert(label, i);
			return label;
		};

		// 折叠按钮放在序号前；没有子项的行走同宽空位，保持层级对齐。
		auto *expander = new QToolButton(rowWidget);
		expander->setObjectName(QStringLiteral("tracePopupExpander"));
		expander->setAutoRaise(true);
		expander->setFixedSize(18, 18);
		expander->setFocusPolicy(Qt::NoFocus);
		// 模块分组标题默认展开一层，先看到各条跨模块连接；其余行按设置展开。
		const bool expanded = row.header || m_initialExpanded;
		expander->setText(row.hasChildren
			? (expanded ? QStringLiteral("－") : QStringLiteral("＋")) : QString());
		expander->setEnabled(row.hasChildren);
		if (row.hasChildren)
			expander->setCursor(Qt::PointingHandCursor);
		QFont expanderFont = ui;
		expanderFont.setPointSize(std::max(8, ui.pointSize()));
		expanderFont.setBold(true);
		expander->setFont(expanderFont);
		// 折叠控件是左侧唯一的交互入口，用正文色而不是灰色，避免在浅底上看不见。
		expander->setStyleSheet(QStringLiteral(
			"QToolButton { color: %1; background: transparent; border: none; padding: 0; }"
			"QToolButton:hover { color: %2; }")
			.arg(text.name(), m_signalColor.name()));
		connect(expander, &QToolButton::clicked, this, [this, i] { toggleRow(i); });
		rowLayout->addWidget(expander);
		m_rowExpanders.append(expander);
		m_rowExpanded.append(expanded);
		m_rowHasChildren.append(row.hasChildren);
		m_rowDepths.append(row.depth);

		if (!row.connector.isEmpty())
			addLabel(row.connector, mono, muted, 0);
		auto *dot = new QLabel(row.stepText, rowWidget);
		dot->setAlignment(Qt::AlignCenter);
		QFont dotFont = ui;
		dotFont.setPointSize(std::max(7, ui.pointSize() - 2));
		dotFont.setBold(true);
		dot->setFont(dotFont);
		// 层级编号 1.1 / 1.1.1 比单个数字宽，固定圆形会裁字；按文本自适应圆角矩形。
		const QFontMetrics dotMetrics(dotFont);
		const int dotWidth = std::max(20, dotMetrics.horizontalAdvance(row.stepText) + 16);
		dot->setFixedSize(dotWidth, 18);
		dot->setStyleSheet(QStringLiteral(
			"background: %1; color: #ffffff; border-radius: 5px;")
			.arg(row.dotColor.name()));
		m_rowIndex.insert(dot, i);
		rowLayout->addWidget(dot);

		QFont whereFont = ui;
		whereFont.setBold(true);
		const bool hasSignal = !row.header && !row.signal.isEmpty();
		auto *locationBox = new QWidget(rowWidget);
		locationBox->setObjectName(QStringLiteral("tracePopupLocation"));
		auto *locationLayout = new QHBoxLayout(locationBox);
		locationLayout->setContentsMargins(0, 0, 0, 0);
		locationLayout->setSpacing(0);
		auto *whereLabel = new QLabel(hasSignal
			? row.where + QStringLiteral("::") : row.where, locationBox);
		whereLabel->setFont(whereFont);
		whereLabel->setTextFormat(Qt::PlainText);
		whereLabel->setProperty("traceTipText", row.where);
		// 位置是次要信息：压成灰色，让信号和代码先被看到。
		whereLabel->setStyleSheet(QStringLiteral(
			"color: %1; background: transparent;").arg(muted.name()));
		locationLayout->addWidget(whereLabel);
		m_rowIndex.insert(whereLabel, i);
		if (hasSignal) {
			auto *signalLabel = new QLabel(QFontMetrics(signalFont).elidedText(
				row.signal, Qt::ElideRight, 160), locationBox);
			signalLabel->setFont(signalFont);
			signalLabel->setTextFormat(Qt::PlainText);
			signalLabel->setToolTip(row.signal);
			signalLabel->setProperty("traceTipText", row.signal);
			signalLabel->setStyleSheet(QStringLiteral(
				"color: %1; background: transparent;")
				.arg(row.enabled ? m_signalColor.name() : muted.name()));
			locationLayout->addWidget(signalLabel);
			m_rowIndex.insert(signalLabel, i);
		}
		rowLayout->addWidget(locationBox);
		m_rowIndex.insert(locationBox, i);
		addLabel(row.detail, mono, row.enabled ? text : muted, 1);
		if (!row.tag.isEmpty())
			addLabel(row.tag, ui, muted, 0);

		m_rowEnabled.append(row.enabled);
		m_rowHeader.append(row.header);
		m_rowMore.append(row.more);
		m_rowWidgets.append(rowWidget);
		m_rowIndex.insert(rowWidget, i);
		rowWidget->installEventFilter(this);
		for (QWidget *child : rowWidget->findChildren<QWidget *>())
			child->installEventFilter(this);
		layout->addWidget(rowWidget);
	}
	layout->addStretch(1);
	m_scroll->setWidget(m_content);
	updateRowVisibility();
	updateExpandCollapseButton();
}

void TracePopup::setAllExpanded(bool expanded) {
	bool changed = false;
	for (int i = 0; i < m_rowExpanded.size(); ++i) {
		if (!m_rowHasChildren.at(i))
			continue;
		m_rowExpanded[i] = expanded;
		if (i < m_rowExpanders.size())
			m_rowExpanders[i]->setText(expanded ? QStringLiteral("－") : QStringLiteral("＋"));
		changed = true;
	}
	if (!changed)
		return;
	updateRowVisibility();
	updateExpandCollapseButton();
	applyPopupWidth(m_userWidth);
}

void TracePopup::updateExpandCollapseButton() {
	if (!m_expandCollapse)
		return;
	bool hasTree = false;
	bool anyExpanded = false;
	for (int i = 0; i < m_rowHasChildren.size(); ++i) {
		if (!m_rowHasChildren.at(i))
			continue;
		hasTree = true;
		if (m_rowExpanded.at(i)) {
			anyExpanded = true;
			break;
		}
	}
	m_expandCollapse->setVisible(hasTree);
	m_expandCollapse->setEnabled(hasTree);
	m_expandCollapse->setText(anyExpanded ? QStringLiteral("折叠") : QStringLiteral("展开"));
	m_expandCollapse->setToolTip(anyExpanded
		? QStringLiteral("全部折叠追踪树") : QStringLiteral("全部展开追踪树"));
}

void TracePopup::toggleRow(int index) {
	if (index < 0 || index >= m_rowExpanded.size() || !m_rowHasChildren.at(index))
		return;
	m_rowExpanded[index] = !m_rowExpanded[index];
	if (index < m_rowExpanders.size()) {
		m_rowExpanders[index]->setText(m_rowExpanded.at(index)
			? QStringLiteral("－") : QStringLiteral("＋"));
	}
	updateRowVisibility();
	updateExpandCollapseButton();
	applyPopupWidth(m_userWidth);
}

void TracePopup::updateRowVisibility() {
	QVector<int> ancestors;
	for (int i = 0; i < m_rowWidgets.size(); ++i) {
		while (!ancestors.isEmpty() && m_rowDepths.at(i) <= m_rowDepths.at(ancestors.last()))
			ancestors.removeLast();
		bool visible = true;
		for (int ancestor : ancestors) {
			if (!m_rowExpanded.at(ancestor)) {
				visible = false;
				break;
			}
		}
		m_rowWidgets.at(i)->setVisible(visible);
		if (visible && m_rowHasChildren.at(i))
			ancestors.append(i);
	}
}

QString TracePopup::nextStepText(bool hierarchical, int depth, QVector<int> *counters,
	int *globalStep) {
	if (!hierarchical)
		return QString::number(++(*globalStep));
	if (counters->size() <= depth)
		counters->resize(depth + 1);
	++(*counters)[depth];
	counters->resize(depth + 1);
	QStringList parts;
	for (int d = 0; d <= depth; ++d)
		parts << QString::number(counters->at(d));
	return parts.join(QLatin1Char('.'));
}

void TracePopup::showRows(const QVector<TracePopupRow> &rows, const QString &title,
	const QColor &background, const QColor &border, const QColor &text,
	const QColor &muted, const QPoint &globalPos, bool expandAllRows,
	const QColor &signalColor) {
	if (m_pinned)
		return;
	m_signalColor = signalColor.isValid() ? signalColor : text;
	applyColors(background, border, text, muted);
	m_title->setText(title);
	m_initialExpanded = expandAllRows;
	rebuildContent(rows, text, muted);

	m_userWidth = m_defaultWidth;
	m_resizing = false;
	m_moving = false;
	if (m_sizeGrip)
		m_sizeGrip->hide();
	applyPopupWidth(m_defaultWidth);

	const QScreen *screen = QGuiApplication::screenAt(globalPos);
	if (!screen)
		screen = QGuiApplication::primaryScreen();
	const QRect available = screen ? screen->availableGeometry() : QRect(globalPos, size());
	QPoint position = globalPos;
	position.setX(std::clamp(position.x(), available.left(),
		std::max(available.left(), available.right() - width() + 1)));
	position.setY(std::clamp(position.y(), available.top(),
		std::max(available.top(), available.bottom() - height() + 1)));
	move(position);
	show();
	raise();
	if (!m_filterInstalled) {
		qApp->installEventFilter(this);
		m_filterInstalled = true;
	}
}

void TracePopup::updateRows(const QVector<TracePopupRow> &rows, const QColor &text,
	const QColor &muted, const QColor &signalColor) {
	if (signalColor.isValid())
		m_signalColor = signalColor;
	const int scroll = m_scroll ? m_scroll->verticalScrollBar()->value() : 0;
	rebuildContent(rows, text, muted);
	applyPopupWidth(m_userWidth);
	if (m_scroll)
		m_scroll->verticalScrollBar()->setValue(scroll);
}

void TracePopup::setDefaultWidth(int width) {
	m_defaultWidth = std::clamp(width, kMinPopupWidth, 4000);
}

void TracePopup::updateGripPosition() {
	if (!m_sizeGrip || !m_sizeGrip->isVisible())
		return;
	int scrollbarWidth = 0;
	if (m_scroll) {
		QScrollBar *bar = m_scroll->verticalScrollBar();
		if (bar && bar->isVisible())
			scrollbarWidth = bar->width();
	}
	// 让出手柄宽度给竖直滚动条：手柄完全落在滚动条左侧，右键/拖动不会被它截走。
	const int x = std::max(2, width() - scrollbarWidth - m_sizeGrip->width() - 2);
	const int y = std::max(2, height() - m_sizeGrip->height() - 2);
	m_sizeGrip->move(x, y);
	m_sizeGrip->raise();
}

void TracePopup::applyPopupWidth(int width) {
	const QScreen *screen = QGuiApplication::screenAt(mapToGlobal(QPoint(0, 0)));
	if (!screen)
		screen = QGuiApplication::primaryScreen();
	const int maxWidth = screen
		? std::max(kMinPopupWidth, screen->availableGeometry().width()) : 1600;
	width = std::clamp(width, kMinPopupWidth, maxWidth);
	m_userWidth = width;
	if (m_pinned) {
		// 固定后由用户拖右下角决定大小：解除固定尺寸，只保留最小值。
		setMinimumSize(kMinPopupWidth, 220);
		setMaximumSize(maxWidth, QWIDGETSIZE_MAX);
		m_scroll->setMinimumSize(220, 120);
		m_scroll->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
		if (QWidget *content = m_scroll->widget())
			content->adjustSize();
		updateGripPosition();
		QTimer::singleShot(0, this, [this] { updateGripPosition(); });
		return;
	}
	setMinimumSize(0, 0);
	setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
	m_scroll->setMinimumSize(0, 0);
	m_scroll->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
	m_scroll->setFixedWidth(std::max(240, width - 2));
	if (QWidget *content = m_scroll->widget()) {
		content->adjustSize();
		const int contentHeight = std::max(24, content->sizeHint().height());
		m_scroll->setFixedHeight(std::min(contentHeight, kMaxBodyHeight));
	}
	setFixedWidth(width);
	adjustSize();
}

void TracePopup::resizeEvent(QResizeEvent *event) {
	QFrame::resizeEvent(event);
	updateGripPosition();
}

void TracePopup::setPinned(bool pinned) {
	if (m_pinned == pinned)
		return;
	m_pinned = pinned;
	const QPoint position = pos();
	m_switchingFlags = true;
	setWindowFlags(pinned ? (Qt::Tool | Qt::FramelessWindowHint)
		: (Qt::ToolTip | Qt::FramelessWindowHint));
	setAttribute(Qt::WA_ShowWithoutActivating, !pinned);
	setFocusPolicy(pinned ? Qt::StrongFocus : Qt::NoFocus);
	m_hint->setText(pinned
		? QStringLiteral("已固定 · 拖标题移动 · 右下角缩放 · Esc 关闭")
		: QStringLiteral("F2 固定 · Esc 关闭"));
	if (m_sizeGrip) {
		if (pinned) {
			m_sizeGrip->show();
			m_sizeGrip->raise();
			updateGripPosition();
			QTimer::singleShot(0, this, [this] { updateGripPosition(); });
		} else {
			m_sizeGrip->hide();
			m_resizing = false;
			m_moving = false;
		}
	}
	if (m_header)
		m_header->setCursor(pinned ? Qt::SizeAllCursor : Qt::ArrowCursor);
	if (m_title)
		m_title->setCursor(pinned ? Qt::SizeAllCursor : Qt::ArrowCursor);
	if (m_hint)
		m_hint->setCursor(pinned ? Qt::SizeAllCursor : Qt::ArrowCursor);
	show();
	move(position);
	if (pinned) {
		applyPopupWidth(std::max(m_userWidth, m_defaultWidth));
		resize(std::max(width(), kPopupWidth), std::max(height(), 300));
	} else {
		applyPopupWidth(kPopupWidth);
	}
	if (pinned) {
		m_previousFocus = QApplication::focusWidget();
		QTimer::singleShot(0, this, [this] {
			if (!m_pinned)
				return;
			if (!isVisible())
				show();
			activateWindow();
		});
	}
	emit pinnedChanged(pinned);
}

void TracePopup::dismiss() {
	hide();
}

void TracePopup::hideEvent(QHideEvent *event) {
	if (m_rowTip) {
		m_rowTip->hide();
		if (m_rowTipTimer)
			m_rowTipTimer->stop();
	}
	if (m_switchingFlags) {
		m_switchingFlags = false;
		QFrame::hideEvent(event);
		return;
	}
	if (m_filterInstalled) {
		qApp->removeEventFilter(this);
		m_filterInstalled = false;
	}
	if (m_pinned) {
		m_pinned = false;
		emit pinnedChanged(false);
	}
	if (m_previousFocus) {
		m_previousFocus->setFocus();
		m_previousFocus.clear();
	}
	m_resizing = false;
	m_moving = false;
	m_userWidth = kPopupWidth;
	if (m_sizeGrip)
		m_sizeGrip->hide();
	setWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint);
	setAttribute(Qt::WA_ShowWithoutActivating, true);
	setFocusPolicy(Qt::NoFocus);
	m_hint->setText(QStringLiteral("F2 固定 · Esc 关闭"));
	QFrame::hideEvent(event);
}

bool TracePopup::eventFilter(QObject *watched, QEvent *event) {
	if (event->type() == QEvent::Enter) {
		if (auto *label = qobject_cast<QLabel *>(watched)) {
			const QString text = label->property("traceTipText").toString();
			if (!text.isEmpty() && m_rowTipTimer) {
				m_rowTipText = text;
				m_rowTipTimer->start();
			}
		}
	} else if (event->type() == QEvent::Leave) {
		if (m_rowTipTimer)
			m_rowTipTimer->stop();
		if (m_rowTip)
			m_rowTip->hide();
	}
	if (isVisible() && m_pinned && watched == m_sizeGrip) {
		if (event->type() == QEvent::MouseButtonPress) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() == Qt::LeftButton) {
				m_resizing = true;
				m_resizeStartX = mouse->globalPos().x();
				m_resizeStartY = mouse->globalPos().y();
				m_resizeStartWidth = width();
				m_resizeStartHeight = height();
				return true;
			}
		} else if (event->type() == QEvent::MouseMove && m_resizing) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			const QScreen *targetScreen = QGuiApplication::screenAt(mouse->globalPos());
			const QRect available = targetScreen ? targetScreen->availableGeometry() : QRect();
			int newWidth = m_resizeStartWidth + mouse->globalPos().x() - m_resizeStartX;
			int newHeight = m_resizeStartHeight + mouse->globalPos().y() - m_resizeStartY;
			newWidth = std::clamp(newWidth, kMinPopupWidth,
				available.isEmpty() ? 1600 : available.width());
			newHeight = std::clamp(newHeight, 220,
				available.isEmpty() ? 1200 : available.height());
			resize(newWidth, newHeight);
			m_userWidth = newWidth;
			return true;
		} else if (event->type() == QEvent::MouseButtonRelease && m_resizing) {
			m_resizing = false;
			return true;
		}
	}
	if (isVisible() && m_pinned
		&& (watched == m_header || watched == m_title || watched == m_hint)) {
		if (event->type() == QEvent::MouseButtonPress) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() == Qt::LeftButton) {
				m_moving = true;
				m_moveStart = mouse->globalPos();
				m_moveOrigin = pos();
				return true;
			}
		} else if (event->type() == QEvent::MouseMove && m_moving) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			move(m_moveOrigin + (mouse->globalPos() - m_moveStart));
			return true;
		} else if (event->type() == QEvent::MouseButtonRelease && m_moving) {
			m_moving = false;
			return true;
		}
	}
	if (isVisible()) {
		if (event->type() == QEvent::KeyPress) {
			auto *key = static_cast<QKeyEvent *>(event);
			if (key->key() == Qt::Key_F2 && key->modifiers() == Qt::NoModifier) {
				setPinned(true);
				return true;
			}
			if (key->key() == Qt::Key_Escape) {
				dismiss();
				return true;
			}
		} else if (event->type() == QEvent::MouseButtonRelease) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			const int index = m_rowIndex.value(watched, -1);
			if (index >= 0 && index < m_rowEnabled.size() && m_rowEnabled.at(index)
				&& mouse->button() == Qt::LeftButton
				&& frameGeometry().contains(mouse->globalPos())) {
				if (m_rowMore.value(index, false))
					emit moreRequested();
				else if (m_rowHeader.value(index, false))
					toggleRow(index);
				else
					emit rowActivated(index);
				return true;
			}
		} else if (event->type() == QEvent::MouseButtonPress) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (!frameGeometry().contains(mouse->globalPos())) {
				dismiss();
				return false;
			}
		}
	}
	return QFrame::eventFilter(watched, event);
}

} // namespace svedit
