#include "app/PathBar.h"

#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGridLayout>
#include <algorithm>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QResizeEvent>
#include <QScrollBar>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QToolButton>
#include <QWheelEvent>

namespace svedit {

namespace {

/// 面包屑按钮：QToolButton 默认会按样式按钮边距留出大片空白，
/// 路径段需要像普通文本一样紧贴，因此只保留文字宽度和极小内边距。
class CrumbButton : public QToolButton {
public:
	explicit CrumbButton(QWidget *parent = nullptr)
		: QToolButton(parent) {
		setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
	}

	QSize sizeHint() const override {
		const QFontMetrics metrics = fontMetrics();
		// 只按「文字宽度 + 1」给尺寸会让样式算出的标签区比文字还窄，
		// QStyleSheetStyle 于是把每一段都省略成「d…a」这种形态（高 DPI/大字号下更明显）。
		// 正确做法是把内容尺寸交给样式补上它自己的内边距与边框，再留 2px 余量。
		QStyleOptionToolButton option;
		option.initFrom(this);
		option.text = text();
		option.font = font();
		const QSize content(metrics.horizontalAdvance(text()) + 3,
			qMax(18, metrics.height() + 2));
		QSize sized = style()->sizeFromContents(QStyle::CT_ToolButton, &option, content, this);
		sized.setWidth(sized.width() + 2);
		sized.setHeight(qMax(18, sized.height()));
		return sized;
	}
	QSize minimumSizeHint() const override { return sizeHint(); }
};

} // namespace

PathBar::PathBar(QWidget *parent)
	: QWidget(parent) {
	qRegisterMetaType<PathBar::Mode>("svedit::PathBar::Mode");
	setStyleSheet(QStringLiteral(
		"QToolButton { padding: 0px 1px; } QLabel { color: palette(mid); }"));
	auto *layout = new QGridLayout(this);
	layout->setContentsMargins(1, 0, 1, 0);
	layout->setSpacing(1);
	layout->setColumnStretch(2, 1);

	m_up = new QToolButton(this);
	m_up->setText(QStringLiteral("向上"));
	m_up->setAutoRaise(true);
	connect(m_up, &QToolButton::clicked, this, &PathBar::upRequested);
	layout->addWidget(m_up, 0, 0);

	m_enter = new QToolButton(this);
	m_enter->setText(QStringLiteral("进入"));
	m_enter->setAutoRaise(true);
	connect(m_enter, &QToolButton::clicked, this, &PathBar::enterRequested);
	layout->addWidget(m_enter, 0, 1);

	// 单行面包屑：滚动范围仍在，但不额外占一行；用滚轮横向浏览长路径。
	m_crumbView = new QWidget(this);
	m_crumbView->setObjectName(QStringLiteral("crumbView"));
	m_crumbView->setFixedHeight(22);
	m_crumbView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	m_crumbView->installEventFilter(this);
	m_crumbHost = new QWidget(m_crumbView);
	m_crumbHost->setObjectName(QStringLiteral("crumbHost"));
	m_crumbLayout = new QHBoxLayout(m_crumbHost);
	m_crumbLayout->setContentsMargins(0, 0, 0, 0);
	m_crumbLayout->setSpacing(0);
	layout->addWidget(m_crumbView, 0, 2);

	m_crumbBar = new QScrollBar(Qt::Horizontal, this);
	m_crumbBar->setObjectName(QStringLiteral("crumbScrollBar"));
	m_crumbBar->setSingleStep(24);
	m_crumbBar->setFixedHeight(12);
	// 滚动条控件只用于保存范围/位置，不显示，避免占第二行高度。
	m_crumbBar->setStyleSheet(QStringLiteral(
		"QScrollBar:horizontal { height: 12px; background: palette(midlight); }"
		"QScrollBar::handle:horizontal { background: palette(mid); min-width: 24px;"
		" border-radius: 3px; }"
		"QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0px; }"
		"QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal"
		" { background: palette(midlight); }"));
	m_crumbBar->hide();
	connect(m_crumbBar, &QScrollBar::valueChanged, this, [this](int value) {
		m_crumbHost->move(-value, 0);
	});

	m_choice = new QToolButton(this);
	m_choice->setObjectName(QStringLiteral("hierarchyChoice"));
	m_choice->setAutoRaise(true);
	m_choice->hide();
	connect(m_choice, &QToolButton::clicked, this, &PathBar::hierarchyChooserRequested);
	layout->addWidget(m_choice, 0, 3);

	m_copy = new QToolButton(this);
	m_copy->setText(QStringLiteral("复制"));
	m_copy->setAutoRaise(true);
	connect(m_copy, &QToolButton::clicked, this, &PathBar::copyRequested);
	layout->addWidget(m_copy, 0, 4);

	m_modeButton = new QToolButton(this);
	m_modeButton->setAutoRaise(true);
	connect(m_modeButton, &QToolButton::clicked, this, [this] {
		setMode(m_mode == Mode::File ? Mode::Hierarchy : Mode::File);
		emit modeChanged(m_mode);
	});
	layout->addWidget(m_modeButton, 0, 5);

	m_previousStep = new QToolButton(this);
	m_previousStep->setObjectName("driverPrevious");
	m_previousStep->setText("「");
	m_previousStep->setToolTip("返回上一处追踪连接");
	m_steps = new QToolButton(this);
	m_steps->setObjectName("driverSteps");
	m_steps->setPopupMode(QToolButton::InstantPopup);
	m_steps->setMenu(new QMenu(m_steps));
	m_steps->setStyleSheet("QToolButton { padding-right: 16px; }");
	m_nextStep = new QToolButton(this);
	m_nextStep->setObjectName("driverNext");
	m_nextStep->setText("」");
	m_nextStep->setToolTip("前往下一处追踪连接");
	layout->addWidget(m_previousStep, 0, 6);
	layout->addWidget(m_steps, 0, 7);
	layout->addWidget(m_nextStep, 0, 8);
	connect(m_previousStep, &QToolButton::clicked, this, [this] { emit driverStepRequested(m_step - 1); });
	connect(m_nextStep, &QToolButton::clicked, this, [this] { emit driverStepRequested(m_step + 1); });
	setDriverSteps({}, -1);
	setMode(Mode::File);
	setNavigationEnabled(false, false);
}

void PathBar::setDriverSteps(const QStringList &labels, int index) {
	m_step = index;
	for (auto *button : {m_previousStep, m_steps, m_nextStep})
		button->setVisible(labels.size() > 1);
	m_previousStep->setEnabled(index > 0);
	m_nextStep->setEnabled(index + 1 < labels.size());
	m_steps->setText(QStringLiteral("追踪 %1/%2").arg(index + 1).arg(labels.size()));
	m_steps->setToolTip(labels.value(index));
	auto *menu = m_steps->menu();
	menu->clear();
	for (int i = 0; i < labels.size(); ++i) {
		auto *item = menu->addAction(labels.at(i));
		item->setCheckable(true);
		item->setChecked(i == index);
		connect(item, &QAction::triggered, this, [this, i] { emit driverStepRequested(i); }, Qt::QueuedConnection);
	}
}

void PathBar::clearCrumbs() {
	while (QLayoutItem *item = m_crumbLayout->takeAt(0)) {
		QWidget *widget = item->widget();
		delete item;
		delete widget;
	}
}

QToolButton *PathBar::addCrumb(const QString &text, const QString &tooltip, bool clickable,
	const std::function<void()> &onClick, bool current) {
	auto *button = new CrumbButton(m_crumbHost);
	button->setText(text);
	button->setToolTip(tooltip);
	button->setAutoRaise(true);
	button->setCursor(clickable ? Qt::PointingHandCursor : Qt::ArrowCursor);
	QFont font = button->font();
	font.setBold(current);
	button->setFont(font);
	if (clickable && onClick)
		connect(button, &QToolButton::clicked, this, onClick);
	m_crumbLayout->addWidget(button);
	return button;
}

void PathBar::rebuildFileCrumbs() {
	clearCrumbs();
	if (m_filePath.isEmpty()) {
		addCrumb(QStringLiteral("（未打开文件）"), QString(), false, {}, false);
		finishCrumbRebuild();
		return;
	}
	const QString normalized = QDir::fromNativeSeparators(QDir::cleanPath(m_filePath));
	const bool absolute = normalized.startsWith(QLatin1Char('/'));
	QString prefix;
	QStringList parts = normalized.split(QLatin1Char('/'), Qt::SkipEmptyParts);
	if (absolute) {
		prefix = QStringLiteral("/");
		addCrumb(QStringLiteral("/"), QStringLiteral("切换到根目录"),
			true, [this] { emit directoryActivated(QStringLiteral("/")); }, false);
	}
	for (int i = 0; i < parts.size(); ++i) {
		// 根段本身已是 "/"，第一级目录前不再重复插入分隔符。
		if (i > 0) {
			auto *separator = new QLabel(QStringLiteral("/"), m_crumbHost);
			separator->setStyleSheet(QStringLiteral("color: palette(text);"));
			m_crumbLayout->addWidget(separator);
		}		if (prefix.isEmpty())
			prefix = parts.at(i);
		else if (prefix == QLatin1String("/"))
			prefix += parts.at(i);
		else
			prefix += QLatin1Char('/') + parts.at(i);
		const QString segmentPath = prefix;
		const bool last = i == parts.size() - 1;
		addCrumb(parts.at(i), segmentPath, true,
			[this, segmentPath, last] {
				if (last)
					emit fileActivated(segmentPath);
				else
					emit directoryActivated(segmentPath);
			}, last);
	}
	finishCrumbRebuild();
}

void PathBar::setFilePath(const QString &path) {
	m_filePath = path;
	if (m_mode == Mode::File)
		rebuildFileCrumbs();
}

void PathBar::setHierarchy(const QStringList &labels, const QStringList &tooltips, int activeIndex) {
	m_hierarchyLabels = labels;
	m_hierarchyTooltips = tooltips;
	m_activeIndex = activeIndex;
	if (m_mode != Mode::Hierarchy)
		return;
	clearCrumbs();
	if (labels.isEmpty()) {
		addCrumb(QStringLiteral("（当前文件未在项目层次中找到）"), QString(), false, {}, false);
		finishCrumbRebuild();
		return;
	}
	const int highlighted = activeIndex >= 0 && activeIndex < labels.size()
		? activeIndex : labels.size() - 1;
	for (int i = 0; i < labels.size(); ++i) {
		if (i > 0) {
			auto *separator = new QLabel(QStringLiteral("."), m_crumbHost);
			separator->setStyleSheet(QStringLiteral("color: palette(text);"));
			m_crumbLayout->addWidget(separator);
		}
		addCrumb(labels.at(i), tooltips.value(i), true,
			[this, i] { emit hierarchySegmentActivated(i); }, i == highlighted);
	}
	if (!m_submoduleLabels.isEmpty()) {
		auto *arrow = new QToolButton(m_crumbHost);
		arrow->setObjectName(QStringLiteral("submoduleArrow"));
		arrow->setText(QStringLiteral("›"));
		arrow->setAutoRaise(true);
		arrow->setCursor(Qt::PointingHandCursor);
		arrow->setPopupMode(QToolButton::InstantPopup);
		arrow->setToolTip(QStringLiteral("进入子模块（%1）").arg(m_submoduleLabels.size()));
		auto *menu = new QMenu(arrow);
		for (int i = 0; i < m_submoduleLabels.size(); ++i) {
			QAction *action = menu->addAction(m_submoduleLabels.at(i));
			action->setToolTip(m_submoduleTooltips.value(i));
			connect(action, &QAction::triggered, this,
				[this, i] { emit submoduleActivated(i); });
		}
		arrow->setMenu(menu);
		arrow->setStyleSheet(QStringLiteral(
			"QToolButton { padding: 0px 2px; border: none; }"
			"QToolButton::menu-indicator { image: none; width: 0px; }"));
		m_crumbLayout->addWidget(arrow);
	}
	finishCrumbRebuild();
}

void PathBar::setHierarchyChoices(int count, int currentIndex) {
	m_choiceCount = count;
	m_choiceIndex = currentIndex;
	const bool visible = m_mode == Mode::Hierarchy && count > 1;
	if (visible) {
		m_choice->setText(QStringLiteral("%1 处 ▾").arg(count));
		m_choice->setToolTip(QStringLiteral("当前第 %1/%2 条例化路径；点击选择")
			.arg(currentIndex + 1).arg(count));
	}
	m_choice->setVisible(visible);
}

void PathBar::setSubmodules(const QStringList &labels, const QStringList &tooltips) {
	m_submoduleLabels = labels;
	m_submoduleTooltips = tooltips;
	// 箭头挂在层次路径末尾，重绘当前层次路径即可同步出现/消失。
	if (m_mode == Mode::Hierarchy)
		setHierarchy(m_hierarchyLabels, m_hierarchyTooltips, m_activeIndex);
}

void PathBar::wheelEvent(QWheelEvent *event) {
	if (!m_crumbBar || m_crumbBar->maximum() <= m_crumbBar->minimum()) {
		QWidget::wheelEvent(event);
		return;
	}
	const int delta = event->angleDelta().y() != 0 ? event->angleDelta().y()
		: event->angleDelta().x();
	m_crumbBar->setValue(m_crumbBar->value() - delta / 120 * 24);
	event->accept();
}

void PathBar::setMode(Mode mode) {
	m_mode = mode;
	m_modeButton->setText(mode == Mode::File ? QStringLiteral("路径") : QStringLiteral("层次"));
	m_choice->setVisible(mode == Mode::Hierarchy && m_choiceCount > 1);
	// 向上/进入固定表示层次导航；文件模式的目录浏览按钮在文件树顶部。
	const bool hierarchy = mode == Mode::Hierarchy;
	m_up->setVisible(hierarchy);
	m_enter->setVisible(hierarchy);
	updateNavigationTooltips();
	if (mode == Mode::File)
		rebuildFileCrumbs();
	else
		setHierarchy(m_hierarchyLabels, m_hierarchyTooltips, m_activeIndex);
}

void PathBar::setNavigationEnabled(bool up, bool enter) {
	m_up->setEnabled(up);
	m_enter->setEnabled(enter);
}

void PathBar::updateNavigationTooltips() {
	// 层次模式的落点由光标处信号决定（与右键「向上一级 / 进入子模块」同一套语义）。
	m_up->setToolTip(QStringLiteral(
		"向上：光标在端口上回到父模块里信号被连接的位置（没有父模块时回到端口声明行）；"
		"光标在内部信号上回到父模块例化本模块的那一行"));
	m_enter->setToolTip(QStringLiteral(
		"进入：光标在例化行进入子模块定义；光标在例化连接里进入子模块并落到被连接端口的声明；"
		"都不在时列出子模块供选择（只有一个直接进入）"));
	if (m_mode == Mode::File) {
		m_modeButton->setToolTip(QStringLiteral("切换到项目层次路径"));
		m_copy->setToolTip(QStringLiteral("复制当前文件的完整路径"));
	} else {
		m_modeButton->setToolTip(QStringLiteral("切换到文件路径"));
		m_copy->setToolTip(QStringLiteral("复制项目层次路径"));
	}
}

void PathBar::finishCrumbRebuild() {
	// 末尾加弹性空白，短路径不会被 QHBoxLayout 分散到整行。
	m_crumbLayout->addStretch(1);
	updateCrumbLayout(true);
}

void PathBar::updateCrumbLayout(bool scrollToEnd) {
	if (!m_crumbView || !m_crumbHost || !m_crumbBar)
		return;
	const bool wasAtEnd = m_crumbBar->value() >= m_crumbBar->maximum();
	m_crumbLayout->activate();
	const int viewWidth = m_crumbView->width();
	const int contentWidth = std::max(m_crumbHost->sizeHint().width(), viewWidth);
	m_crumbHost->resize(contentWidth, m_crumbView->height());
	const int overflow = std::max(0, contentWidth - viewWidth);
	m_crumbBar->setRange(0, overflow);
	m_crumbBar->setPageStep(std::max(1, viewWidth));
	// 滚动条只保留范围，用于滚轮横向浏览，不占用第二行高度。
	m_crumbBar->hide();
	const int value = (scrollToEnd || wasAtEnd) ? overflow
		: std::min(m_crumbBar->value(), overflow);
	m_crumbBar->setValue(value);
	m_crumbHost->move(-value, 0);
}

void PathBar::resizeEvent(QResizeEvent *event) {
	QWidget::resizeEvent(event);
	finishCrumbRebuild();
}

bool PathBar::eventFilter(QObject *watched, QEvent *event) {
	// 只读标记或模式按钮宽度变化会改变面包屑视口宽度，但 PathBar 自身尺寸不变。
	if (watched == m_crumbView && event->type() == QEvent::Resize)
		updateCrumbLayout(true);
	if (watched == m_crumbView && event->type() == QEvent::Wheel) {
		wheelEvent(static_cast<QWheelEvent *>(event));
		return true;
	}
	return QWidget::eventFilter(watched, event);
}

} // namespace svedit
