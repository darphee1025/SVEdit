#include "issues/IssuesPanel.h"

#include "app/DockPageTabs.h"
#include "app/PanelMenuButton.h"
#include "app/Theme.h"

#include <QAction>
#include <QActionGroup>
#include <QContextMenuEvent>
#include <QDir>
#include <QDockWidget>
#include <QEvent>
#include <QFileInfo>
#include <QFont>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QSignalBlocker>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit {

namespace {

constexpr int kFirstPage = 800;

QString fileKey(const QString &path) {
	if (path.isEmpty())
		return QString();
	return QFileInfo(path).absoluteFilePath();
}

QString fileLabel(const QString &path) {
	if (path.isEmpty())
		return QStringLiteral("无位置");
	return QFileInfo(path).fileName();
}

int severityRank(issues::Severity severity) {
	return static_cast<int>(severity);
}

bool severityAllowed(issues::Severity severity, int filterIndex) {
	switch (filterIndex) {
	case 1:
		return severity == issues::Severity::Error;
	case 2:
		return severityRank(severity) <= severityRank(issues::Severity::Warning);
	case 3:
		return severityRank(severity) <= severityRank(issues::Severity::Notice);
	default:
		return true;
	}
}

QString locationText(const issues::Issue &issue, const QString &baseDir) {
	QString filePart;
	if (!issue.file.isEmpty()) {
		filePart = baseDir.isEmpty() ? QFileInfo(issue.file).fileName()
			: QDir(baseDir).relativeFilePath(issue.file);
	}
	if (issue.line < 0)
		return filePart.isEmpty() ? QStringLiteral("无位置") : filePart;
	QString text = QString::number(issue.line + 1);
	if (issue.column >= 0)
		text += QLatin1Char(':') + QString::number(issue.column + 1);
	return filePart.isEmpty() ? text : filePart + QLatin1Char(':') + text;
}

} // namespace

IssuesPanel::IssuesPanel(QWidget *parent)
	: QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);

	auto *header = new QHBoxLayout;
	header->setSpacing(3);

	// 输出坞设置固定在三页切换按钮之前，任何页都从同一位置打开。
	auto *settings = new CompactToolButton(this);
	settings->setObjectName(QStringLiteral("issueSettingsButton"));
	settings->setText(QStringLiteral("⚙"));
	settings->setToolTip(QStringLiteral(
		"输出坞设置：自动滚动、同源追加、问题高亮底色、默认 shell、终端后端"));
	stylePanelHeaderButton(settings);
	connect(settings, &QToolButton::clicked, this,
		[this, settings] { emit dockSettingsRequested(settings); });
	header->addWidget(settings);
	header->addSpacing(3);

	// 三个页面共用“日志 / 问题 / 终端”固定顺序；当前页用蓝字 + 下划线标识。
	m_tabs = new DockPageTabs(this);
	m_tabs->setActivePage(DockPageTabs::Page::Issues);
	connect(m_tabs, &DockPageTabs::logRequested, this, &IssuesPanel::logRequested);
	connect(m_tabs, &DockPageTabs::terminalRequested, this, &IssuesPanel::terminalRequested);
	header->addWidget(m_tabs);
	header->addSpacing(10);

	m_scopeButton = new CompactToolButton(this);
	m_scopeButton->setObjectName(QStringLiteral("issueScope"));
	m_scopeButton->setToolTip(QStringLiteral("问题汇总范围（点击选择）"));
	styleMenuButton(m_scopeButton);
	auto *scopeMenu = new QMenu(m_scopeButton);
	auto *scopeGroup = new QActionGroup(scopeMenu);
	scopeGroup->setExclusive(true);
	for (const QString &title : {QStringLiteral("当前"), QStringLiteral("项目")}) {
		QAction *action = scopeMenu->addAction(title);
		action->setCheckable(true);
		action->setChecked((title == QStringLiteral("项目")) == m_filter.projectScope);
		scopeGroup->addAction(action);
		if (title == QStringLiteral("项目"))
			m_projectScopeAction = action;
		connect(action, &QAction::triggered, this, [this, title] {
			m_scopeUserSelected = true;
			m_filter.projectScope = title == QStringLiteral("项目");
			updateButtons();
			rebuild();
			emit filterChanged();
		});
	}
	m_scopeButton->setMenu(scopeMenu);
	header->addWidget(m_scopeButton);

	m_sourceButton = new CompactToolButton(this);
	m_sourceButton->setObjectName(QStringLiteral("issueSource"));
	m_sourceButton->setToolTip(QStringLiteral("只显示指定来源的问题（点击选择）"));
	styleMenuButton(m_sourceButton);
	m_sourceButton->setMenu(new QMenu(m_sourceButton));
	header->addWidget(m_sourceButton);

	m_severityButton = new CompactToolButton(this);
	m_severityButton->setObjectName(QStringLiteral("issueSeverity"));
	m_severityButton->setToolTip(QStringLiteral("按严重度筛选（点击选择）"));
	styleMenuButton(m_severityButton);
	m_severityButton->setMenu(new QMenu(m_severityButton));
	header->addWidget(m_severityButton);

	m_groupButton = new CompactToolButton(this);
	m_groupButton->setObjectName(QStringLiteral("issueGroup"));
	m_groupButton->setToolTip(QStringLiteral("分组方式（点击选择）"));
	styleMenuButton(m_groupButton);
	m_groupButton->setMenu(new QMenu(m_groupButton));
	header->addWidget(m_groupButton);

	m_search = new QLineEdit(this);
	m_search->setObjectName(QStringLiteral("issueSearch"));
	m_search->setPlaceholderText(QStringLiteral("筛选消息、规则或文件…"));
	m_search->setClearButtonEnabled(true);
	m_search->setFixedHeight(22);
	m_search->setMaximumWidth(210);
	// 头行新增“日志”切换与固定 × 后，Qt5 默认宽度更紧。搜索框允许被压缩：
	// 优先保住右侧关闭 × 与切换按钮，不因 QLineEdit 的 sizeHint 把主窗口顶宽。
	m_search->setMinimumWidth(60);
	m_search->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	connect(m_search, &QLineEdit::textChanged, this, [this](const QString &text) {
		m_filter.text = text;
		m_visibleLimit = kFirstPage;
		rebuild();
		emit filterChanged();
	});
	header->addWidget(m_search);

	header->addStretch(1);
	auto *refresh = new CompactToolButton(this);
	refresh->setObjectName(QStringLiteral("issueRefresh"));
	refresh->setText(QStringLiteral("刷新"));
	refresh->setToolTip(QStringLiteral("重新汇总已打开文档与项目索引的内置检查"));
	stylePanelHeaderButton(refresh);
	connect(refresh, &QToolButton::clicked, this, &IssuesPanel::refreshRequested);
	header->addWidget(refresh);
	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	m_closeButton = new CompactToolButton(this);
	m_closeButton->setObjectName(QStringLiteral("issueClose"));
	m_closeButton->setText(QStringLiteral("×"));
	m_closeButton->setToolTip(QStringLiteral("关闭面板（可在「视图」菜单里再打开）"));
	m_closeButton->setFixedSize(22, 22);
	stylePanelHeaderButton(m_closeButton);
	m_closeButton->setVisible(false);
	connect(m_closeButton, &QToolButton::clicked, this, [this] {
		if (m_panelDock)
			m_panelDock->close();
	});
	header->addWidget(m_closeButton);
	layout->addLayout(header);

	m_tree = new QTreeWidget(this);
	m_tree->setObjectName(QStringLiteral("issueTree"));
	m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_tree, &QTreeWidget::customContextMenuRequested, this,
		&IssuesPanel::showItemContextMenu);
	m_tree->setColumnCount(4);
	m_tree->setHeaderLabels({QString(), QStringLiteral("问题"), QStringLiteral("来源"),
		QStringLiteral("位置")});
	m_tree->setRootIsDecorated(true);
	// 子项缩进只吃第一列；第一列留够「层深缩进 + 档位图标」，否则图标会被缩进挤成 0 宽。
	m_tree->setIndentation(10);
	m_tree->setUniformRowHeights(true);
	m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::Fixed);
	m_tree->header()->setMinimumSectionSize(8);
	m_tree->setColumnWidth(0, 38);
	// 三个内容列都可手动拖：拖某条分隔条只改它两侧相邻列，远端列宽保持不变。
	// 不用 Stretch（那会让拖来源/位置时间接挤动问题列）；窗口缩放的剩余宽度
	// 由 fillMessageColumn() 只补进问题列。右键表头可隐藏来源/位置。
	m_tree->header()->setStretchLastSection(false);
	m_tree->header()->setSectionResizeMode(1, QHeaderView::Interactive);
	m_tree->setColumnWidth(1, 420);
	m_tree->header()->setSectionResizeMode(2, QHeaderView::Interactive);
	m_tree->setColumnWidth(2, 78);
	m_tree->header()->setSectionResizeMode(3, QHeaderView::Interactive);
	m_tree->setColumnWidth(3, 260);
	m_tree->header()->installEventFilter(this);
	m_tree->installEventFilter(this);
	applyColumnVisibility();
	auto activate = [this](QTreeWidgetItem *item) {
		if (!item)
			return;
		if (item->data(0, Qt::UserRole + 3).toBool()) {
			m_visibleLimit += kFirstPage;
			rebuild();
			return;
		}
		// 无位置汇总行：点击行本身即展开/收起（只靠分支箭头太难发现）。
		if (item->data(0, Qt::UserRole + 4).toString()
			.startsWith(QStringLiteral("noloc:"))) {
			item->setExpanded(!item->isExpanded());
			return;
		}
		if (item->data(0, Qt::UserRole).toString().isEmpty()
			|| item->data(0, Qt::UserRole + 1).toInt() < 0)
			return;
		emit issueActivated(item->data(0, Qt::UserRole).toString(),
			item->data(0, Qt::UserRole + 1).toInt(),
			item->data(0, Qt::UserRole + 2).toInt());
	};
	connect(m_tree, &QTreeWidget::itemClicked, this,
		[activate](QTreeWidgetItem *item, int) { activate(item); });
	connect(m_tree, &QTreeWidget::itemActivated, this,
		[activate](QTreeWidgetItem *item, int) { activate(item); });
	connect(m_tree, &QTreeWidget::itemCollapsed, this, [this](QTreeWidgetItem *item) {
		if (!item)
			return;
		const QString key = item->data(0, Qt::UserRole + 4).toString();
		if (key.isEmpty())
			return;
		if (key.startsWith(QStringLiteral("noloc:")))
			m_expandedNoLoc.remove(key);
		else
			m_collapsedGroups.insert(key);
	});
	connect(m_tree, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
		if (!item)
			return;
		const QString key = item->data(0, Qt::UserRole + 4).toString();
		if (key.isEmpty())
			return;
		if (key.startsWith(QStringLiteral("noloc:")))
			m_expandedNoLoc.insert(key);
		else
			m_collapsedGroups.remove(key);
	});
	layout->addWidget(m_tree, 1);

	auto *statusRow = new QHBoxLayout;
	statusRow->setSpacing(6);
	m_status = new QLabel(this);
	m_status->setObjectName(QStringLiteral("issueStatus"));
	m_status->setTextFormat(Qt::RichText);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	statusRow->addWidget(m_status, 1);
	m_liveLabel = new QLabel(this);
	m_liveLabel->setObjectName(QStringLiteral("issueLive"));
	m_liveLabel->setText(QStringLiteral("内置检查 · 随编辑更新"));
	m_liveLabel->setStyleSheet(QStringLiteral("color: %1;")
		.arg(semanticColorHtml(SemanticTier::Info)));
	statusRow->addWidget(m_liveLabel);
	layout->addLayout(statusRow);

	rebuildSourceMenu();
	rebuildSeverityMenu();
	rebuildGroupMenu();
	updateButtons();
	rebuild();
}

void IssuesPanel::setPanelDock(QDockWidget *dock) {
	m_panelDock = dock;
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
	if (m_closeButton)
		m_closeButton->setVisible(dock != nullptr);
}

void IssuesPanel::setLogRunning(bool running) {
	if (m_tabs)
		m_tabs->setLogRunning(running);
}

void IssuesPanel::setIssues(const QVector<issues::Issue> &issues) {
	m_issues = issues;
	rebuildSourceMenu();
	rebuild();
}

void IssuesPanel::setSourceTitles(const QHash<QString, QString> &titles) {
	m_sourceTitles = titles;
	// 工具被删除后不再显示它的旧结果筛选，回到“全部来源”。
	bool clearedFilter = false;
	if (!m_filter.source.isEmpty()
		&& !issues::builtinOrigins().contains(m_filter.source)
		&& !m_sourceTitles.contains(m_filter.source)) {
		m_filter.source.clear();
		clearedFilter = true;
	}
	rebuildSourceMenu();
	updateButtons();
	if (clearedFilter || m_filter.group == 1)
		rebuild();
}

void IssuesPanel::setSourceFilter(const QString &source) {
	m_filter.source = source;
	m_visibleLimit = kFirstPage;
	rebuildSourceMenu();
	updateButtons();
	rebuild();
	emit filterChanged();
}

QString IssuesPanel::sourceTitle(const QString &origin) const {
	if (origin.isEmpty())
		return QStringLiteral("内置检查");
	const auto found = m_sourceTitles.constFind(origin);
	if (found != m_sourceTitles.constEnd() && !found.value().isEmpty())
		return found.value();
	return issues::originTitle(origin);
}

void IssuesPanel::setProjectAvailable(bool available) {
	const bool becameAvailable = available && !m_projectAvailable;
	m_projectAvailable = available;
	if (m_projectScopeAction)
		m_projectScopeAction->setEnabled(available);
	if (!available && m_filter.projectScope) {
		m_filter.projectScope = false;
		updateButtons();
		rebuild();
		emit filterChanged();
	} else if (becameAvailable && !m_scopeUserSelected && !m_filter.projectScope) {
		// 打开项目后默认回到「项目」，与任务面板同一口径；用户手动选过就不动。
		m_filter.projectScope = true;
		updateButtons();
		rebuild();
		emit filterChanged();
	}
}

void IssuesPanel::setCurrentFile(const QString &file) {
	const QString key = fileKey(file);
	if (key == fileKey(m_currentFile))
		return;
	m_currentFile = file;
	if (!m_filter.projectScope)
		rebuild();
}

void IssuesPanel::setLocationBaseDir(const QString &dir) {
	const QString cleaned = dir.isEmpty() ? QString() : QDir(dir).absolutePath();
	if (cleaned == m_locationBaseDir)
		return;
	m_locationBaseDir = cleaned;
	rebuild();
}

IssuesPanel::FilterState IssuesPanel::filterState() const {
	return m_filter;
}

void IssuesPanel::setFilterState(const FilterState &state) {
	m_filter = state;
	m_filter.severity = std::clamp(m_filter.severity, 0, 3);
	m_filter.group = m_filter.group == 1 ? 1 : 0;
	if (!m_filter.source.isEmpty()
		&& !issues::builtinOrigins().contains(m_filter.source)
		&& !m_sourceTitles.contains(m_filter.source)) {
		m_filter.source.clear();
	}
	if (m_search && m_search->text() != m_filter.text) {
		QSignalBlocker blocker(m_search);
		m_search->setText(m_filter.text);
	}
	m_visibleLimit = kFirstPage;
	updateButtons();
	rebuild();
}

bool IssuesPanel::projectScope() const {
	return m_filter.projectScope;
}

void IssuesPanel::refreshColors() {
	if (m_liveLabel) {
		m_liveLabel->setStyleSheet(QStringLiteral("color: %1;")
			.arg(semanticColorHtml(SemanticTier::Info)));
	}
	rebuild();
}

QStringList IssuesPanel::hiddenColumns() const {
	return m_hiddenColumns;
}

void IssuesPanel::setHiddenColumns(const QStringList &columns) {
	QStringList hidden;
	for (const QString &column : columns) {
		if ((column == QLatin1String("source") || column == QLatin1String("location"))
			&& !hidden.contains(column))
			hidden.append(column);
	}
	if (hidden == m_hiddenColumns)
		return;
	m_hiddenColumns = hidden;
	applyColumnVisibility();
}

void IssuesPanel::applyColumnVisibility() {
	if (!m_tree)
		return;
	m_tree->setColumnHidden(2, m_hiddenColumns.contains(QStringLiteral("source")));
	m_tree->setColumnHidden(3, m_hiddenColumns.contains(QStringLiteral("location")));
	fillMessageColumn();
}

void IssuesPanel::fillMessageColumn() {
	if (!m_tree || m_fillingColumns)
		return;
	QHeaderView *header = m_tree->header();
	int used = header->sectionSize(0);
	if (!m_tree->isColumnHidden(2))
		used += header->sectionSize(2);
	if (!m_tree->isColumnHidden(3))
		used += header->sectionSize(3);
	const int available = m_tree->viewport()->width() - used;
	const int width = std::max(120, available);
	if (header->sectionSize(1) == width)
		return;
	m_fillingColumns = true;
	header->resizeSection(1, width);
	m_fillingColumns = false;
}

/// 表头右键：问题列锁定，来源/位置可勾选。用事件过滤器而不是
/// CustomContextMenu，离屏测试里表头同样能收到右键事件。
void IssuesPanel::showColumnHeaderMenu(const QPoint &pos) {
	if (!m_tree)
		return;
	QMenu menu(this);
	QAction *message = menu.addAction(QStringLiteral("问题"));
	message->setCheckable(true);
	message->setChecked(true);
	message->setEnabled(false);
	message->setToolTip(QStringLiteral("问题列不能隐藏，否则消息没有地方显示"));
	QAction *source = menu.addAction(QStringLiteral("来源"));
	source->setCheckable(true);
	source->setChecked(!m_hiddenColumns.contains(QStringLiteral("source")));
	QAction *location = menu.addAction(QStringLiteral("位置"));
	location->setCheckable(true);
	location->setChecked(!m_hiddenColumns.contains(QStringLiteral("location")));
	QAction *chosen = menu.exec(m_tree->header()->mapToGlobal(pos));
	if (!chosen || chosen == message)
		return;
	const QString column = chosen == source ? QStringLiteral("source")
		: QStringLiteral("location");
	if (chosen->isChecked())
		m_hiddenColumns.removeAll(column);
	else if (!m_hiddenColumns.contains(column))
		m_hiddenColumns.append(column);
	applyColumnVisibility();
	emit columnVisibilityChanged(m_hiddenColumns);
}

bool IssuesPanel::eventFilter(QObject *watched, QEvent *event) {
	if (m_tree && watched == m_tree->header() && event->type() == QEvent::ContextMenu) {
		auto *context = static_cast<QContextMenuEvent *>(event);
		showColumnHeaderMenu(context->pos());
		return true;
	}
	if (m_tree && watched == m_tree && event->type() == QEvent::Resize)
		fillMessageColumn();
	return QWidget::eventFilter(watched, event);
}

void IssuesPanel::updateButtons() {
	if (!m_scopeButton)
		return;
	m_scopeButton->setText((m_filter.projectScope ? QStringLiteral("项目")
		: QStringLiteral("当前")) + QStringLiteral(" ▾"));
	QString sourceLabel = QStringLiteral("内置检查");
	if (!m_filter.source.isEmpty())
		sourceLabel = sourceTitle(m_filter.source);
	m_sourceButton->setText(sourceLabel + QStringLiteral(" ▾"));
	const QStringList severityLabels{QStringLiteral("全部严重度"), QStringLiteral("仅错误"),
		QStringLiteral("警告及以上"), QStringLiteral("提示及以上")};
	m_severityButton->setText(severityLabels.value(
		std::clamp(m_filter.severity, 0, 3)) + QStringLiteral(" ▾"));
	m_groupButton->setText((m_filter.group == 1 ? QStringLiteral("按来源")
		: QStringLiteral("按文件")) + QStringLiteral(" ▾"));
	if (QMenu *menu = m_scopeButton->menu()) {
		for (QAction *action : menu->actions())
			action->setChecked((action->text() == QStringLiteral("项目"))
				== m_filter.projectScope);
	}
	if (QMenu *menu = m_sourceButton->menu()) {
		for (QAction *action : menu->actions())
			action->setChecked(action->data().toString() == m_filter.source);
	}
	if (QMenu *menu = m_severityButton->menu()) {
		const QList<QAction *> actions = menu->actions();
		for (int i = 0; i < actions.size(); ++i)
			actions.at(i)->setChecked(i == m_filter.severity);
	}
	if (QMenu *menu = m_groupButton->menu()) {
		const QList<QAction *> actions = menu->actions();
		for (int i = 0; i < actions.size(); ++i)
			actions.at(i)->setChecked(i == m_filter.group);
	}
}

void IssuesPanel::rebuildSourceMenu() {
	QMenu *menu = m_sourceButton ? m_sourceButton->menu() : nullptr;
	if (!menu)
		return;
	menu->clear();
	auto *group = new QActionGroup(menu);
	group->setExclusive(true);
	auto add = [this, menu, group](const QString &title, const QString &key) {
		QAction *action = menu->addAction(title);
		action->setCheckable(true);
		action->setData(key);
		action->setChecked(key == m_filter.source);
		group->addAction(action);
		connect(action, &QAction::triggered, this, [this, key] {
			m_filter.source = key;
			m_visibleLimit = kFirstPage;
			updateButtons();
			rebuild();
			emit filterChanged();
		});
	};
	add(QStringLiteral("内置检查（全部）"), QString());
	for (const QString &origin : issues::builtinOrigins())
		add(sourceTitle(origin), origin);
	QStringList extraOrigins;
	for (const issues::Issue &issue : m_issues) {
		if (issue.origin.isEmpty() || issues::builtinOrigins().contains(issue.origin)
			|| extraOrigins.contains(issue.origin))
			continue;
		extraOrigins.append(issue.origin);
	}
	for (auto it = m_sourceTitles.constBegin(); it != m_sourceTitles.constEnd(); ++it) {
		if (!extraOrigins.contains(it.key()))
			extraOrigins.append(it.key());
	}
	if (!m_filter.source.isEmpty() && !extraOrigins.contains(m_filter.source)
		&& !issues::builtinOrigins().contains(m_filter.source))
		extraOrigins.append(m_filter.source);
	if (!extraOrigins.isEmpty())
		menu->addSeparator();
	for (const QString &origin : extraOrigins)
		add(sourceTitle(origin), origin);
}

void IssuesPanel::rebuildSeverityMenu() {
	QMenu *menu = m_severityButton ? m_severityButton->menu() : nullptr;
	if (!menu)
		return;
	menu->clear();
	auto *group = new QActionGroup(menu);
	group->setExclusive(true);
	const QStringList titles{QStringLiteral("全部严重度"), QStringLiteral("仅错误"),
		QStringLiteral("警告及以上"), QStringLiteral("提示及以上")};
	for (int i = 0; i < titles.size(); ++i) {
		QAction *action = menu->addAction(titles.at(i));
		action->setCheckable(true);
		action->setChecked(i == m_filter.severity);
		group->addAction(action);
		connect(action, &QAction::triggered, this, [this, i] {
			m_filter.severity = i;
			m_visibleLimit = kFirstPage;
			updateButtons();
			rebuild();
			emit filterChanged();
		});
	}
}

void IssuesPanel::rebuildGroupMenu() {
	QMenu *menu = m_groupButton ? m_groupButton->menu() : nullptr;
	if (!menu)
		return;
	menu->clear();
	auto *group = new QActionGroup(menu);
	group->setExclusive(true);
	const QStringList titles{QStringLiteral("按文件"), QStringLiteral("按来源")};
	for (int i = 0; i < titles.size(); ++i) {
		QAction *action = menu->addAction(titles.at(i));
		action->setCheckable(true);
		action->setChecked(i == m_filter.group);
		group->addAction(action);
		connect(action, &QAction::triggered, this, [this, i] {
			m_filter.group = i;
			updateButtons();
			rebuild();
			emit filterChanged();
		});
	}
}

void IssuesPanel::addIssueItem(QTreeWidgetItem *parent, const issues::Issue &issue) {
	auto *item = new QTreeWidgetItem(parent);
	const QChar glyph = issues::severityGlyph(issue.severity);
	item->setText(0, glyph.isNull() ? QString() : QString(glyph));
	switch (issue.severity) {
	case issues::Severity::Error:
		item->setForeground(0, semanticMarkColor(SemanticTier::Error));
		break;
	case issues::Severity::Warning:
		item->setForeground(0, semanticMarkColor(SemanticTier::Warning));
		break;
	case issues::Severity::Notice:
		item->setForeground(0, semanticMarkColor(SemanticTier::Notice));
		break;
	case issues::Severity::Info:
		item->setForeground(0, semanticMarkColor(SemanticTier::Info));
		break;
	}
	QFont bold = item->font(0);
	bold.setBold(issue.severity == issues::Severity::Error);
	item->setFont(0, bold);

	item->setText(1, issue.message);
	item->setText(2, sourceTitle(issue.origin));
	item->setForeground(2, QColor(semanticColor(SemanticTier::Info)));
	item->setText(3, locationText(issue, m_locationBaseDir));
	item->setTextAlignment(3, Qt::AlignLeft | Qt::AlignVCenter);
	if (issue.line < 0)
		item->setForeground(3, QColor(semanticColor(SemanticTier::Info)));
	item->setData(0, Qt::UserRole, issue.file);
	item->setData(0, Qt::UserRole + 1, issue.line);
	item->setData(0, Qt::UserRole + 2, issue.column);
	item->setData(0, Qt::UserRole + 5, issue.origin);
	item->setData(0, Qt::UserRole + 6, issue.message);

	QString tip = issue.message;
	if (!issue.file.isEmpty()) {
		tip += QLatin1Char('\n');
		tip += issue.file;
		if (issue.line >= 0) {
			tip += QLatin1Char(':') + QString::number(issue.line + 1);
			if (issue.column >= 0)
				tip += QLatin1Char(':') + QString::number(issue.column + 1);
		}
	}
	item->setToolTip(1, tip);
	item->setToolTip(3, tip);
}

void IssuesPanel::rebuild() {
	if (!m_tree)
		return;
	m_tree->clear();

	const QString currentKey = fileKey(m_currentFile);
	QVector<issues::Issue> scoped;
	scoped.reserve(m_issues.size());
	for (const issues::Issue &issue : m_issues) {
		if (!m_filter.projectScope) {
			// 无源码位置的问题不属于任何文件，「当前文件」范围也保留；
			// 否则无项目时（范围只能选“当前”）置顶汇总行永远不出现。
			if (!issue.file.isEmpty()
				&& (currentKey.isEmpty() || fileKey(issue.file) != currentKey))
				continue;
		}
		scoped.append(issue);
	}

	QVector<issues::Issue> filtered;
	filtered.reserve(scoped.size());
	const QString needle = m_filter.text.trimmed();
	for (const issues::Issue &issue : scoped) {
		if (!severityAllowed(issue.severity, m_filter.severity))
			continue;
		if (!m_filter.source.isEmpty() && issue.origin != m_filter.source)
			continue;
		if (!needle.isEmpty()) {
			const QString haystack = issue.message + QLatin1Char('\n')
				+ sourceTitle(issue.origin) + QLatin1Char('\n') + issue.file;
			if (!haystack.contains(needle, Qt::CaseInsensitive))
				continue;
		}
		filtered.append(issue);
	}
	std::sort(filtered.begin(), filtered.end(), issues::issueLessThan);
	emit issueCountChanged(filtered.size());

	struct Group {
		QString key;
		QString label;
		QString tooltip;
		QVector<issues::Issue> issues;
		bool band = false;
	};
	QVector<Group> groups;
	// 无源码位置的问题（工具异常退出汇总等）不进文件/来源分组，置顶成一行
	// 「来源：N 个错误，M 个警告」汇总，格式与日志页收尾汇总一致；默认收起，点击展开。
	QVector<issues::Issue> located;
	QVector<issues::Issue> unlocated;
	for (const issues::Issue &issue : filtered) {
		if (issue.file.isEmpty())
			unlocated.append(issue);
		else
			located.append(issue);
	}
	QStringList bandOrigins;
	for (const issues::Issue &issue : unlocated) {
		if (!bandOrigins.contains(issue.origin))
			bandOrigins.append(issue.origin);
	}
	for (const QString &origin : bandOrigins) {
		Group group;
		group.band = true;
		group.key = QStringLiteral("noloc:") + origin;
		group.tooltip = QStringLiteral("无源码位置的问题汇总，点击展开或收起");
		int errors = 0;
		int warnings = 0;
		for (const issues::Issue &issue : unlocated) {
			if (issue.origin != origin)
				continue;
			group.issues.append(issue);
			if (issue.severity == issues::Severity::Error)
				++errors;
			else if (issue.severity == issues::Severity::Warning)
				++warnings;
		}
		group.label = QStringLiteral("%1：%2 个错误，%3 个警告")
			.arg(sourceTitle(origin)).arg(errors).arg(warnings);
		groups.append(group);
	}
	if (m_filter.group == 1) {
		QStringList origins = issues::builtinOrigins();
		for (const issues::Issue &issue : located) {
			if (issue.origin.isEmpty() || origins.contains(issue.origin))
				continue;
			origins.append(issue.origin);
		}
		for (const QString &origin : origins) {
			Group group;
			group.key = origin;
			group.label = sourceTitle(origin);
			for (const issues::Issue &issue : located) {
				if (issue.origin == origin)
					group.issues.append(issue);
			}
			if (!group.issues.isEmpty())
				groups.append(group);
		}
	} else {
		QHash<QString, int> indexByKey;
		for (const issues::Issue &issue : located) {
			const QString key = fileKey(issue.file);
			auto found = indexByKey.constFind(key);
			int index = -1;
			if (found == indexByKey.constEnd()) {
				index = groups.size();
				indexByKey.insert(key, index);
				Group group;
				group.key = key;
				group.label = fileLabel(issue.file);
				group.tooltip = issue.file.isEmpty() ? QStringLiteral("没有源码位置")
					: issue.file;
				groups.append(group);
			} else {
				index = found.value();
			}
			groups[index].issues.append(issue);
		}
		std::sort(groups.begin(), groups.end(), [](const Group &a, const Group &b) {
			if (a.band != b.band)
				return a.band; // 无位置汇总行永远置顶
			const bool aNone = a.key.isEmpty();
			const bool bNone = b.key.isEmpty();
			if (aNone != bNone)
				return !aNone;
			const int aRank = a.issues.isEmpty() ? 99
				: severityRank(a.issues.first().severity);
			const int bRank = b.issues.isEmpty() ? 99
				: severityRank(b.issues.first().severity);
			if (aRank != bRank)
				return aRank < bRank;
			const int byLabel = a.label.compare(b.label, Qt::CaseInsensitive);
			if (byLabel != 0)
				return byLabel < 0;
			return a.key < b.key;
		});
	}

	int shown = 0;
	int remaining = 0;
	for (const Group &group : groups) {
		if (shown >= m_visibleLimit) {
			remaining += group.issues.size();
			continue;
		}
		auto *groupItem = new QTreeWidgetItem(m_tree);
		const QString groupKey = group.band ? group.key
			: QStringLiteral("%1:%2").arg(m_filter.group).arg(group.key);
		groupItem->setText(1, group.band ? group.label
			: QStringLiteral("%1   %2").arg(group.label).arg(group.issues.size()));
		QFont groupFont = groupItem->font(1);
		groupFont.setBold(true);
		groupItem->setFont(1, groupFont);
		groupItem->setToolTip(1, group.tooltip);
		groupItem->setData(0, Qt::UserRole + 4, groupKey);
		if (group.band) {
			// 汇总行整行按最高严重度着色（与日志收尾汇总的单色风格一致），
			// 第一列放档位图标，展开后子行才是具体内容。
			issues::Severity top = group.issues.first().severity;
			for (const issues::Issue &issue : group.issues) {
				if (severityRank(issue.severity) < severityRank(top))
					top = issue.severity;
			}
			SemanticTier tier = SemanticTier::Info;
			switch (top) {
			case issues::Severity::Error:
				tier = SemanticTier::Error;
				break;
			case issues::Severity::Warning:
				tier = SemanticTier::Warning;
				break;
			case issues::Severity::Notice:
				tier = SemanticTier::Notice;
				break;
			case issues::Severity::Info:
				tier = SemanticTier::Info;
				break;
			}
			const QChar glyph = issues::severityGlyph(top);
			groupItem->setText(0, glyph.isNull() ? QString() : QString(glyph));
			groupItem->setForeground(0, semanticMarkColor(tier));
			groupItem->setForeground(1, QColor(semanticColor(tier)));
			groupItem->setExpanded(m_expandedNoLoc.contains(groupKey));
		} else {
			groupItem->setExpanded(!m_collapsedGroups.contains(groupKey));
		}
		for (const issues::Issue &issue : group.issues) {
			if (shown >= m_visibleLimit) {
				++remaining;
				continue;
			}
			addIssueItem(groupItem, issue);
			++shown;
		}
	}
	if (remaining > 0) {
		auto *loadMore = new QTreeWidgetItem(m_tree);
		loadMore->setText(1, QStringLiteral("还有 %1 条未显示 · 点击加载更多")
			.arg(remaining));
		loadMore->setForeground(1, QColor(semanticColor(SemanticTier::Info)));
		QFont italic = loadMore->font(1);
		italic.setItalic(true);
		loadMore->setFont(1, italic);
		loadMore->setData(0, Qt::UserRole + 3, true);
	}

	if (m_tree->topLevelItemCount() == 0) {
		auto *empty = new QTreeWidgetItem(m_tree);
		const bool anyIssue = !scoped.isEmpty();
		empty->setText(1, anyIssue ? QStringLiteral("没有符合当前筛选条件的问题")
			: QStringLiteral("未发现内置检查问题"));
		empty->setForeground(1, QColor(semanticColor(SemanticTier::Info)));
		empty->setFirstColumnSpanned(true);
	}

	int errors = 0;
	int warnings = 0;
	int notices = 0;
	int infos = 0;
	for (const issues::Issue &issue : filtered) {
		switch (issue.severity) {
		case issues::Severity::Error:
			++errors;
			break;
		case issues::Severity::Warning:
			++warnings;
			break;
		case issues::Severity::Notice:
			++notices;
			break;
		case issues::Severity::Info:
			++infos;
			break;
		}
	}
	QString status;
	if (filtered.size() != scoped.size())
		status = QStringLiteral("显示 %1 / 共 %2").arg(filtered.size()).arg(scoped.size());
	else
		status = QStringLiteral("共 %1 个问题").arg(filtered.size());
	if (errors > 0) {
		status += QStringLiteral(" · <span style=\"color:%1\">错误 %2</span>")
			.arg(semanticColorHtml(SemanticTier::Error)).arg(errors);
	}
	if (warnings > 0) {
		status += QStringLiteral(" · <span style=\"color:%1\">警告 %2</span>")
			.arg(semanticColorHtml(SemanticTier::Warning)).arg(warnings);
	}
	if (notices > 0) {
		status += QStringLiteral(" · <span style=\"color:%1\">提示 %2</span>")
			.arg(semanticColorHtml(SemanticTier::Notice)).arg(notices);
	}
	if (infos > 0) {
		status += QStringLiteral(" · <span style=\"color:%1\">信息 %2</span>")
			.arg(semanticColorHtml(SemanticTier::Info)).arg(infos);
	}
	m_status->setText(status);
}

void IssuesPanel::showItemContextMenu(const QPoint &pos)
{
	if (!m_tree)
		return;
	QTreeWidgetItem *item = m_tree->itemAt(pos);
	if (!item)
		return;
	const QString origin = item->data(0, Qt::UserRole + 5).toString();
	const QString message = item->data(0, Qt::UserRole + 6).toString();
	if (origin.isEmpty())
		return; // 分组行/加载更多行没有来源
	QMenu menu(this);
	QAction *locate = menu.addAction(QStringLiteral("在日志中定位"));
	locate->setToolTip(QStringLiteral(
		"切换到日志页、按该工具来源筛选并定位到对应原文"));
	locate->setEnabled(origin.startsWith(QStringLiteral("lint:")));
	QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
	if (chosen == locate)
		emit logLocateRequested(origin, message);
}

} // namespace svedit
