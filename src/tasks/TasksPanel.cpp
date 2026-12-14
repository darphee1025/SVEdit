#include "app/ActivationTree.h"
#include "tasks/TasksPanel.h"
#include "app/PanelMenuButton.h"
#include <QDockWidget>

#include "app/Theme.h"

#include <QAction>
#include <QActionGroup>
#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QSet>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit {

namespace {

int priorityRank(TaskPriority priority) {
	return static_cast<int>(priority);
}

/// 任务面板与源码里的标签共用一套语义色：高=错误、中=警告、低=提示蓝
/// （低不用信息档灰，避免与注释文字同色）。随主题推导，切换主题时由
/// MainWindow 调 refreshColors() 重建。
QColor priorityColor(TaskPriority priority) {
	switch (priority) {
	case TaskPriority::High:
		return semanticColor(currentTheme(), SemanticTier::Error);
	case TaskPriority::Medium:
		return semanticColor(currentTheme(), SemanticTier::Warning);
	case TaskPriority::Low:
		return semanticColor(currentTheme(), SemanticTier::Notice);
	}
	return semanticColor(currentTheme(), SemanticTier::Notice);
}

} // namespace

TasksPanel::TasksPanel(QWidget *parent)
	: QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);

	auto *header = new QHBoxLayout;
	header->setSpacing(3);
	m_scopeButton = new CompactToolButton(this);
	m_scopeButton->setObjectName(QStringLiteral("taskScope"));
	m_scopeButton->setText(QStringLiteral("项目"));
	m_scopeButton->setToolTip(QStringLiteral("任务扫描范围（点击选择）"));
	styleMenuButton(m_scopeButton);
	m_scopeMenu = new QMenu(m_scopeButton);
	auto *scopeGroup = new QActionGroup(m_scopeMenu);
	scopeGroup->setExclusive(true);
	for (const QString &title : {QStringLiteral("当前"), QStringLiteral("项目")}) {
		QAction *action = m_scopeMenu->addAction(title);
		action->setCheckable(true);
		action->setChecked(title == QStringLiteral("项目"));
		scopeGroup->addAction(action);
		if (title == QStringLiteral("项目"))
			m_projectAction = action;
		connect(action, &QAction::triggered, this, [this, action] {
			m_scopeUserSelected = true;
			m_scopeIndex = action->text() == QStringLiteral("项目") ? 1 : 0;
			updateScopeButton();
			emit scopeChanged(m_scopeIndex == 1);
		});
	}
	m_scopeButton->setMenu(m_scopeMenu);
	header->addWidget(m_scopeButton);

	m_sortButton = new CompactToolButton(this);
	m_sortButton->setObjectName(QStringLiteral("taskSort"));
	m_sortButton->setText(QStringLiteral("按优先级"));
	m_sortButton->setToolTip(QStringLiteral("任务排序方式（点击选择）"));
	styleMenuButton(m_sortButton);
	m_sortMenu = new QMenu(m_sortButton);
	auto *sortGroup = new QActionGroup(m_sortMenu);
	sortGroup->setExclusive(true);
	for (const QString &title : {QStringLiteral("按优先级"), QStringLiteral("按文件")}) {
		QAction *action = m_sortMenu->addAction(title);
		action->setCheckable(true);
		action->setChecked(title == QStringLiteral("按优先级"));
		sortGroup->addAction(action);
		connect(action, &QAction::triggered, this, [this, action] {
			m_sortIndex = action->text() == QStringLiteral("按文件") ? 1 : 0;
			updateSortButton();
			rebuild();
		});
	}
	m_sortButton->setMenu(m_sortMenu);
	header->addWidget(m_sortButton);

	m_tagFilterButton = new CompactToolButton(this);
	m_tagFilterButton->setObjectName(QStringLiteral("taskTagFilter"));
	m_tagFilterButton->setText(QStringLiteral("标签"));
	m_tagFilterButton->setToolTip(QStringLiteral("只显示指定标签的任务（点击选择）"));
	styleMenuButton(m_tagFilterButton);
	m_tagMenu = new QMenu(m_tagFilterButton);
	m_tagFilterButton->setMenu(m_tagMenu);
	header->addWidget(m_tagFilterButton);

	auto *refresh = new CompactToolButton(this);
	refresh->setText(QStringLiteral("刷新"));
	refresh->setToolTip(QStringLiteral("重新扫描任务注释"));
	stylePanelHeaderButton(refresh);
	connect(refresh, &QToolButton::clicked, this, &TasksPanel::refreshRequested);
	header->addWidget(refresh);
	header->addStretch(1);
	// 面板菜单：替代 dock 标题栏的浮动/关闭两颗按钮（绑定 dock 后才出现）
	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	layout->addLayout(header);

	m_tree = new ActivationTree(this);
	m_tree->setObjectName(QStringLiteral("taskTree"));
	m_tree->setColumnCount(4);
	m_tree->setHeaderLabels({ QString(), QStringLiteral("标签"), QStringLiteral("位置"),
		QStringLiteral("内容") });
	m_tree->setRootIsDecorated(false);
	m_tree->setUniformRowHeights(true);
	m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::Fixed);
	m_tree->header()->setMinimumSectionSize(8);
	m_tree->setColumnWidth(0, 14);
	m_tree->setIndentation(0);
	m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(3, QHeaderView::Stretch);
	connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int) {
		if (!item)
			return;
		emit taskActivated(item->data(0, Qt::UserRole).toString(),
			item->data(0, Qt::UserRole + 1).toInt());
	});
	connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
		if (!item)
			return;
		emit taskActivated(item->data(0, Qt::UserRole).toString(),
			item->data(0, Qt::UserRole + 1).toInt());
	});
	layout->addWidget(m_tree, 1);

	m_status = new QLabel(this);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(m_status);

	rebuildTagFilter();
	rebuild();
}

void TasksPanel::setTasks(const QVector<tasks::TaskItem> &tasks) {
	m_tasks = tasks;
	rebuildTagFilter();
	rebuild();
}

void TasksPanel::setTags(const QVector<TaskTag> &tags) {
	m_tags = tags;
	rebuildTagFilter();
}

void TasksPanel::refreshColors() {
	rebuild();
}

void TasksPanel::setProjectAvailable(bool available) {
	if (!m_scopeButton)
		return;
	const bool becameAvailable = available && !m_projectAvailable;
	m_projectAvailable = available;
	if (m_projectAction)
		m_projectAction->setEnabled(available);
	if (!available && m_scopeIndex != 0) {
		m_scopeIndex = 0;
		updateScopeButton();
		emit scopeChanged(false);
	} else if (becameAvailable && !m_scopeUserSelected && m_scopeIndex == 0) {
		// 用户在打开项目前没有手动选过范围：默认回到“项目”。
		m_scopeIndex = 1;
		updateScopeButton();
		emit scopeChanged(true);
	}
}

bool TasksPanel::projectScope() const {
	return m_scopeIndex == 1;
}

void TasksPanel::updateScopeButton() {
	if (!m_scopeButton || !m_scopeMenu)
		return;
	m_scopeButton->setText(m_scopeIndex == 1 ? QStringLiteral("项目")
		: QStringLiteral("当前"));
	for (QAction *action : m_scopeMenu->actions())
		action->setChecked((action->text() == QStringLiteral("项目")) == (m_scopeIndex == 1));
}

void TasksPanel::updateSortButton() {
	if (!m_sortButton || !m_sortMenu)
		return;
	m_sortButton->setText(m_sortIndex == 1 ? QStringLiteral("按文件")
		: QStringLiteral("按优先级"));
	for (QAction *action : m_sortMenu->actions())
		action->setChecked((action->text() == QStringLiteral("按文件")) == (m_sortIndex == 1));
}

void TasksPanel::updateTagButton() {
	if (!m_tagFilterButton || !m_tagMenu)
		return;
	QString label = QStringLiteral("标签");
	for (QAction *action : m_tagMenu->actions()) {
		if (action->data().toString() == m_tagFilterKey) {
			label = action->text();
			break;
		}
	}
	m_tagFilterButton->setText(label);
}

void TasksPanel::rebuildTagFilter() {
	if (!m_tagFilterButton || !m_tagMenu)
		return;
	QVector<QPair<QString, QString>> items;
	items.append({QStringLiteral("标签"), QString()});
	QSet<QString> added;
	for (const TaskTag &tag : m_tags) {
		const QString lower = tag.name.toLower();
		if (added.contains(lower))
			continue;
		added.insert(lower);
		items.append({tag.name, lower});
	}
	for (const tasks::TaskItem &task : m_tasks) {
		const QString lower = task.tag.toLower();
		if (added.contains(lower))
			continue;
		added.insert(lower);
		items.append({task.tag, lower});
	}
	bool found = m_tagFilterKey.isEmpty();
	for (const auto &item : items) {
		if (item.second == m_tagFilterKey) {
			found = true;
			break;
		}
	}
	if (!found)
		m_tagFilterKey.clear();

	m_tagMenu->clear();
	auto *group = new QActionGroup(m_tagMenu);
	group->setExclusive(true);
	for (const auto &item : items) {
		QAction *action = m_tagMenu->addAction(item.first);
		action->setCheckable(true);
		action->setData(item.second);
		action->setChecked(item.second == m_tagFilterKey);
		group->addAction(action);
		const QString key = item.second;
		connect(action, &QAction::triggered, this, [this, key] {
			m_tagFilterKey = key;
			updateTagButton();
			rebuild();
		});
	}
	updateTagButton();
}

void TasksPanel::rebuild() {
	if (!m_tree)
		return;
	m_tree->clear();
	const QString filter = m_tagFilterKey;
	QVector<tasks::TaskItem> visible;
	visible.reserve(m_tasks.size());
	for (const tasks::TaskItem &task : m_tasks) {
		if (!filter.isEmpty() && task.tag.toLower() != filter)
			continue;
		visible.append(task);
	}

	const bool byPriority = m_sortIndex == 0;
	std::sort(visible.begin(), visible.end(), [byPriority](const tasks::TaskItem &a,
		const tasks::TaskItem &b) {
		if (byPriority && a.priority != b.priority)
			return priorityRank(a.priority) < priorityRank(b.priority);
		if (a.file != b.file)
			return a.file < b.file;
		if (a.line != b.line)
			return a.line < b.line;
		return priorityRank(a.priority) < priorityRank(b.priority);
	});

	for (const tasks::TaskItem &task : visible) {
		auto *item = new QTreeWidgetItem(m_tree);
		if (task.priority == TaskPriority::High) {
			item->setText(0, QStringLiteral("!"));
			QFont bold = item->font(0);
			bold.setBold(true);
			item->setFont(0, bold);
			item->setForeground(0, priorityColor(task.priority));
		}
		item->setText(1, task.tag);
		item->setForeground(1, priorityColor(task.priority));
		const QString location = task.file.isEmpty()
			? QStringLiteral("未保存:%1").arg(task.line + 1)
			: QStringLiteral("%1:%2").arg(QFileInfo(task.file).fileName()).arg(task.line + 1);
		item->setText(2, location);
		item->setText(3, task.text);
		item->setData(0, Qt::UserRole, task.file);
		item->setData(0, Qt::UserRole + 1, task.line);
		item->setToolTip(3, task.file.isEmpty() ? task.text
			: QStringLiteral("%1:%2\n%3").arg(task.file).arg(task.line + 1).arg(task.text));
		item->setToolTip(0, QStringLiteral("优先级：%1").arg(taskPriorityTitle(task.priority)));
	}
	m_status->setText(filter.isEmpty()
		? QStringLiteral("%1 个任务").arg(visible.size())
		: QStringLiteral("%1 个任务（已过滤）").arg(visible.size()));
}

void TasksPanel::setPanelDock(QDockWidget *dock) {
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
}

} // namespace svedit
