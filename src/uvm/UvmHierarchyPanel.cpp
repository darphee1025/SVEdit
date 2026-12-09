#include "uvm/UvmHierarchyPanel.h"
#include "app/FilterHighlightDelegate.h"
#include "app/PanelMenuButton.h"
#include <QDockWidget>
#include "input/TextInputEdit.h"

#include "app/Theme.h"

#include <QApplication>
#include <QAction>
#include <QTimer>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QDialog>
#include <QClipboard>
#include <QBrush>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QSplitter>
#include <QStackedWidget>
#include <QToolButton>
#include <QToolTip>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit {

namespace {

enum ItemRole {
	DefinitionFileRole = Qt::UserRole,
	DefinitionLineRole,
	CreateFileRole,
	CreateLineRole,
	CreateColumnRole,
	ClassNameRole,
	InstanceNameRole,
	NodeRole,
	MemberFileRole,
	MemberLineRole,
	MemberColumnRole,
	IsMemberRole,
	FileNamesRole  ///< 文件模式：该文件里的类名 + 包名（过滤按名字命中用，不含路径）
};

QString locationText(const QString &path, int line) {
	if (path.isEmpty())
		return QStringLiteral("（无）");
	QString text = QFileInfo(path).fileName();
	if (line >= 0)
		text += QStringLiteral(":%1").arg(line + 1);
	return text;
}

QString nodeTitle(const uvm::Node &node, bool isRoot) {
	QString text;
	if (isRoot || node.instanceName.isEmpty() || node.instanceName == node.className)
		text = node.className;
	else
		text = QStringLiteral("%1 : %2").arg(node.instanceName, node.className);
	if (isRoot)
		text += QStringLiteral("  [测试根]");
	if (node.unresolved)
		text += QStringLiteral("  [未解析]");
	if (node.cycle)
		text += QStringLiteral("  [环]");
	if (node.truncated)
		text += QStringLiteral("  [截断]");
	return text;
}

QStringList hierarchyPath(QTreeWidgetItem *item) {
	QStringList parts;
	while (item) {
		const QString name = item->data(0, InstanceNameRole).toString();
		if (!name.isEmpty())
			parts.prepend(name);
		item = item->parent();
	}
	return parts;
}

/// 组件树展开记忆用的行标签：实例名（根节点没有实例名时用类名）。
QString componentTreeLabel(QTreeWidgetItem *item) {
	if (!item)
		return QString();
	QString name = item->data(0, InstanceNameRole).toString();
	if (name.isEmpty())
		name = item->data(0, ClassNameRole).toString();
	return name;
}

/// 类文件列表展开记忆用的行标签：规范路径（列表是平的，键仅用于当前项/滚动还原）。
QString classFileLabel(QTreeWidgetItem *item) {
	return item ? item->data(0, Qt::UserRole).toString() : QString();
}

} // namespace

UvmHierarchyPanel::UvmHierarchyPanel(QWidget *parent)
	: QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);

	auto *header = new QHBoxLayout();
	header->setSpacing(4);
	header->addStretch(1);
	m_modeButton = new QToolButton(this);
	m_modeButton->setObjectName(QStringLiteral("uvmModeButton"));
	m_modeButton->setText(QStringLiteral("组件"));
	m_modeButton->setToolTip(QStringLiteral("切换组件层次 / UVM 类文件"));
	stylePanelHeaderButton(m_modeButton);
	m_modeButton->setEnabled(false);
	connect(m_modeButton, &QToolButton::clicked, this, [this] {
		m_filesMode = !m_filesMode;
		if (m_viewStack)
			m_viewStack->setCurrentWidget(m_filesMode ? static_cast<QWidget *>(m_files)
				: static_cast<QWidget *>(m_tree));
		if (m_membersBox)
			m_membersBox->setVisible(!m_filesMode);
		updateModeButton();
		updateExpandCollapseButton();
		if (m_filter)
			applyFilter();
		if (!m_filesMode && m_tree->topLevelItemCount() > 0)
			m_tree->setCurrentItem(m_tree->topLevelItem(0));
	});
	header->addWidget(m_modeButton);
	m_expandCollapse = new QToolButton(this);
	m_expandCollapse->setObjectName(QStringLiteral("uvmExpandCollapseButton"));
	stylePanelHeaderButton(m_expandCollapse);
	connect(m_expandCollapse, &QToolButton::clicked, this, [this] {
		if (hasExpandedItems())
			m_tree->collapseAll();
		else
			m_tree->expandAll();
		updateExpandCollapseButton();
	});
	header->addWidget(m_expandCollapse);
	m_refresh = new QToolButton(this);
	m_refresh->setText(QStringLiteral("刷新"));
	m_refresh->setToolTip(QStringLiteral("重新读取项目源文件并重建 UVM 层次"));
	stylePanelHeaderButton(m_refresh);
	m_refresh->setEnabled(false);
	connect(m_refresh, &QToolButton::clicked, this, &UvmHierarchyPanel::refreshRequested);
	header->addWidget(m_refresh);
	// 面板菜单：替代 dock 标题栏的浮动/关闭两颗按钮（绑定 dock 后才出现）
	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	layout->addLayout(header);

	m_filter = new TextInputEdit(this);
	m_filter->setObjectName(QStringLiteral("uvmFilter"));
	m_filter->setPlaceholderText(QStringLiteral("过滤组件/类名…"));
	m_filter->setClearButtonEnabled(true);
	connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &) { applyFilter(); });
	layout->addWidget(m_filter);

	auto *splitter = new QSplitter(Qt::Vertical, this);
	splitter->setChildrenCollapsible(false);

	m_viewStack = new QStackedWidget(splitter);
	m_tree = new QTreeWidget(m_viewStack);
	m_tree->setObjectName(QStringLiteral("uvmTree"));
	m_tree->setHeaderHidden(true);
	m_tree->setUniformRowHeights(true);
	m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_tree->header()->setStretchLastSection(true);
	connect(m_tree, &QTreeWidget::currentItemChanged, this,
		[this](QTreeWidgetItem *current, QTreeWidgetItem *) { populateMembers(current); });
	connect(m_tree, &QTreeWidget::itemActivated, this,
		[this](QTreeWidgetItem *item, int) { activateNode(item); });
	connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
		[this](QTreeWidgetItem *item, int) { activateNode(item); });
	connect(m_tree, &QWidget::customContextMenuRequested, this,
		&UvmHierarchyPanel::showTreeContextMenu);
	connect(m_tree, &QTreeWidget::itemExpanded, this,
		[this](QTreeWidgetItem *) { updateExpandCollapseButton(); });
	connect(m_tree, &QTreeWidget::itemCollapsed, this,
		[this](QTreeWidgetItem *) { updateExpandCollapseButton(); });
	m_viewStack->addWidget(m_tree);
	m_files = new QTreeWidget(m_viewStack);
	m_files->setObjectName(QStringLiteral("uvmFiles"));
	m_files->setHeaderHidden(true);
	m_files->setUniformRowHeights(true);
	m_files->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_files->setSelectionMode(QAbstractItemView::SingleSelection);
	m_files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_files->header()->setStretchLastSection(true);
	connect(m_files, &QTreeWidget::itemActivated, this,
		[this](QTreeWidgetItem *item, int) { activateFileItem(item); });
	connect(m_files, &QTreeWidget::itemDoubleClicked, this,
		[this](QTreeWidgetItem *item, int) { activateFileItem(item); });
	m_viewStack->addWidget(m_files);
	m_viewStack->setCurrentWidget(m_tree);
	splitter->addWidget(m_viewStack);

	// 展开记忆：刷新项目 / 条件编译设置变更都会重建组件树与文件列表，
	// 重建后按用户留下的展开形状铺开，而不是一律回到一层。
	m_treeMemory.attach(m_tree, componentTreeLabel);
	m_filesMemory.attach(m_files, classFileLabel);
	// 筛选命中：组件树与类文件列表同一套高亮口径。
	m_treeDelegate = new FilterHighlightDelegate(m_tree);
	m_tree->setItemDelegate(m_treeDelegate);
	m_filesDelegate = new FilterHighlightDelegate(m_files);
	m_files->setItemDelegate(m_filesDelegate);

	m_membersBox = new QWidget(splitter);
	auto *membersBox = m_membersBox;
	auto *membersLayout = new QVBoxLayout(membersBox);
	membersLayout->setContentsMargins(0, 2, 0, 0);
	membersLayout->setSpacing(2);
	m_selection = new QLabel(membersBox);
	m_selection->setObjectName(QStringLiteral("uvmSelection"));
	m_selection->setWordWrap(true);
	m_selection->setText(QStringLiteral("单击组件查看子元素；双击 / Enter / F3 跳转"));
	QFont selectionFont = m_selection->font();
	selectionFont.setBold(true);
	m_selection->setFont(selectionFont);
	membersLayout->addWidget(m_selection);

	m_members = new QTreeWidget(membersBox);
	m_members->setObjectName(QStringLiteral("uvmMembers"));
	m_members->setColumnCount(3);
	m_members->setHeaderLabels({QStringLiteral("名称"), QStringLiteral("类别"),
		QStringLiteral("类型")});
	m_members->setRootIsDecorated(true);
	m_members->setUniformRowHeights(true);
	m_members->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_members->setSelectionMode(QAbstractItemView::SingleSelection);
	m_members->setContextMenuPolicy(Qt::CustomContextMenu);
	m_members->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_members->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	m_members->header()->setSectionResizeMode(2, QHeaderView::Stretch);
	connect(m_members, &QTreeWidget::itemActivated, this,
		[this](QTreeWidgetItem *item, int) { activateMember(item); });
	connect(m_members, &QTreeWidget::itemDoubleClicked, this,
		[this](QTreeWidgetItem *item, int) { activateMember(item); });
	connect(m_members, &QWidget::customContextMenuRequested, this,
		&UvmHierarchyPanel::showMemberContextMenu);
	membersLayout->addWidget(m_members, 1);
	splitter->addWidget(membersBox);
	splitter->setStretchFactor(0, 3);
	splitter->setStretchFactor(1, 2);
	splitter->setSizes({240, 150});
	layout->addWidget(splitter, 1);

	m_status = new QLabel(this);
	m_status->setObjectName(QStringLiteral("uvmStatus"));
	m_status->setWordWrap(false);
	m_status->setTextFormat(Qt::RichText);
	m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_status->installEventFilter(this);
	layout->addWidget(m_status);

	m_diagMenu = new QMenu(this);
	m_diagMenu->setObjectName(QStringLiteral("uvmDiagnosticMenu"));
	m_diagTimer = new QTimer(this);
	m_diagTimer->setSingleShot(true);
	m_diagTimer->setInterval(250);
	connect(m_diagTimer, &QTimer::timeout, this, &UvmHierarchyPanel::showDiagnosticMenu);

	clear();
}

void UvmHierarchyPanel::setInputController(TextInputController *controller) {
	if (m_filter)
		m_filter->setInputController(controller);
}

void UvmHierarchyPanel::setBuiltinInputEnabled(bool enabled) {
	if (m_filter)
		m_filter->setBuiltinInputEnabled(enabled);
}

void UvmHierarchyPanel::clear() {
	// 先清树（currentItemChanged 可能回调 populateMembers），再释放节点数据，
	// 避免信号里拿到已失效的 Node 指针。
	m_treeMemory.reset();
	m_filesMemory.reset();
	m_tree->clear();
	if (m_files)
		m_files->clear();
	m_members->clear();
	m_roots.clear();
	m_warnings.clear();
	m_diagnostics.clear();
	m_classCount = 0;
	m_componentClassCount = 0;
	m_testClassCount = 0;
	m_instanceCount = 0;
	m_unresolvedCount = 0;
	m_selection->setText(QStringLiteral("单击组件查看子元素；双击 / Enter / F3 跳转"));
	if (m_diagTimer)
		m_diagTimer->stop();
	if (m_diagMenu)
		m_diagMenu->hide();
	setStatusLine(SemanticTier::Success, QStringLiteral("未加载项目"),
		QStringLiteral("当前没有 UVM 项目索引。"));
	m_refresh->setEnabled(false);
	m_filesMode = false;
	if (m_viewStack && m_tree)
		m_viewStack->setCurrentWidget(m_tree);
	if (m_membersBox)
		m_membersBox->setVisible(true);
	updateModeButton();
	if (m_filter)
		m_filter->clear();
	updateExpandCollapseButton();
}

void UvmHierarchyPanel::setStatusLine(SemanticTier tier, const QString &summary,
	const QString &tooltip) {
	m_statusTier = tier;
	m_statusSummary = summary;
	m_statusTooltip = tooltip;
	emitStatusLine();
}

void UvmHierarchyPanel::emitStatusLine() {
	if (!m_status)
		return;
	const QString icon = statusIconHtml(m_statusTier);
	const QString summary = m_statusSummary.toHtmlEscaped();
	m_status->setText(icon.isEmpty() ? summary
		: QStringLiteral("%1 %2").arg(icon, summary));
	m_status->setToolTip(m_statusTooltip);
}

void UvmHierarchyPanel::refreshStatusColor() {
	emitStatusLine();
}

void UvmHierarchyPanel::setIndex(const uvm::UvmIndex &index) {
	m_treeMemory.captureBeforeRebuild(m_tree);
	m_treeMemory.beginProgrammatic();
	m_tree->clear();
	m_members->clear();
	m_index = &index;
	m_roots = index.roots();
	m_warnings = index.warnings();
	m_diagnostics = index.diagnostics();
	m_classCount = index.classCount();
	m_componentClassCount = index.componentClassCount();
	m_testClassCount = index.testClassCount();
	m_instanceCount = index.instanceCount();
	m_unresolvedCount = index.unresolvedCount();

	for (const uvm::Node &root : m_roots)
		addNode(nullptr, root, true);

	// 默认只展开一层（与项目层次同一口径）：expandToDepth(0) 展开顶层组件，
	// 其直接子组件可见但仍折叠；不再按节点数全展开，深看靠三角或头部“展开”按钮。
	// 用户留下的展开形状在 restore() 里覆盖回去。
	m_tree->expandToDepth(0);
	m_treeMemory.snapshotDefaults(m_tree);
	m_treeMemory.endProgrammatic();
	m_treeMemory.restore(m_tree);
	m_refresh->setEnabled(true);
	populateFileList(index);

	int errorCount = 0;
	int warningCount = 0;
	for (const uvm::UvmDiagnostic &diagnostic : m_diagnostics) {
		if (diagnostic.severity == uvm::UvmDiagnostic::Severity::Error)
			++errorCount;
		else
			++warningCount;
	}
	QString summary;
	if (m_roots.isEmpty()) {
		if (m_classCount == 0) {
			summary = QStringLiteral("未发现 UVM 类：需要 class … extends uvm_test / uvm_component");
		} else {
			summary = QStringLiteral("发现 %1 个类，但没有识别到 UVM 组件根")
				.arg(m_classCount);
		}
	} else {
		summary = QStringLiteral("%1 个 UVM 类 · %2 个组件类 · %3 个测试根 · %4 个层次节点")
			.arg(m_classCount).arg(m_componentClassCount).arg(m_testClassCount)
			.arg(m_instanceCount);
	}
	if (m_unresolvedCount > 0)
		summary += QStringLiteral(" · 未解析 %1").arg(m_unresolvedCount);
	const bool hasErrors = errorCount > 0;
	const bool hasDiagnostics = hasErrors || warningCount > 0;
	const SemanticTier tier = hasErrors ? SemanticTier::Error
		: (warningCount > 0 ? SemanticTier::Warning : SemanticTier::Success);
	if (hasDiagnostics)
		summary += QStringLiteral(" · %1 错误 / %2 警告").arg(errorCount).arg(warningCount);
	setStatusLine(tier, summary, hasDiagnostics
		? QStringLiteral("%1 条诊断：悬停显示前 10 条并可跳转，点击打开完整列表")
			.arg(m_diagnostics.size())
		: summary);

	// 当前组件：按记忆还原；没有记忆（或记忆里的组件已不存在）才回到首行。
	if (!m_treeMemory.restoredCurrentItem() && m_tree->topLevelItemCount() > 0)
		m_tree->setCurrentItem(m_tree->topLevelItem(0));
	else if (m_tree->topLevelItemCount() == 0)
		populateMembers(nullptr);
	applyFilter();
	updateExpandCollapseButton();
}

void UvmHierarchyPanel::rebuildDiagnosticMenu() {
	if (!m_diagMenu)
		return;
	m_diagMenu->clear();
	int errors = 0;
	int warnings = 0;
	for (const uvm::UvmDiagnostic &diagnostic : m_diagnostics) {
		if (diagnostic.severity == uvm::UvmDiagnostic::Severity::Error)
			++errors;
		else
			++warnings;
	}
	QAction *title = m_diagMenu->addAction(
		QStringLiteral("UVM 诊断：%1 错误 / %2 警告").arg(errors).arg(warnings));
	title->setEnabled(false);
	m_diagMenu->addSeparator();

	constexpr int kMenuLimit = 10;
	const int shown = std::min(kMenuLimit, static_cast<int>(m_diagnostics.size()));
	for (int i = 0; i < shown; ++i) {
		const uvm::UvmDiagnostic &diagnostic = m_diagnostics.at(i);
		QString message = diagnostic.message.simplified();
		if (message.size() > 96)
			message = message.left(95) + QChar(0x2026);
		QString label = diagnostic.severity == uvm::UvmDiagnostic::Severity::Error
			? QStringLiteral("错误 · ") : QStringLiteral("警告 · ");
		label += message;
		if (!diagnostic.file.isEmpty()) {
			label += QStringLiteral("  —  %1:%2")
				.arg(QFileInfo(diagnostic.file).fileName())
				.arg(std::max(0, diagnostic.line) + 1);
		}
		QAction *action = m_diagMenu->addAction(label);
		QString tooltip = diagnostic.message;
		if (!diagnostic.file.isEmpty())
			tooltip += QStringLiteral("\n%1:%2").arg(diagnostic.file)
				.arg(std::max(0, diagnostic.line) + 1);
		action->setToolTip(tooltip);
		connect(action, &QAction::triggered, this, [this, i] { activateDiagnostic(i); });
	}
	if (m_diagnostics.size() > shown) {
		m_diagMenu->addSeparator();
		QAction *more = m_diagMenu->addAction(
			QStringLiteral("查看全部 %1 条诊断…").arg(m_diagnostics.size()));
		connect(more, &QAction::triggered, this, &UvmHierarchyPanel::showDiagnosticsDialog);
	} else {
		m_diagMenu->addSeparator();
		QAction *all = m_diagMenu->addAction(QStringLiteral("打开完整诊断列表…"));
		connect(all, &QAction::triggered, this, &UvmHierarchyPanel::showDiagnosticsDialog);
	}
}

void UvmHierarchyPanel::showDiagnosticMenu() {
	if (!m_diagMenu || !m_status || m_diagnostics.isEmpty())
		return;
	rebuildDiagnosticMenu();
	m_diagMenu->popup(m_status->mapToGlobal(QPoint(0, m_status->height())));
}

void UvmHierarchyPanel::activateDiagnostic(int index) {
	if (index < 0 || index >= m_diagnostics.size())
		return;
	const uvm::UvmDiagnostic &diagnostic = m_diagnostics.at(index);
	if (diagnostic.file.isEmpty()) {
		showDiagnosticsDialog();
		return;
	}
	emit locationActivated(diagnostic.file, std::max(0, diagnostic.line));
}

void UvmHierarchyPanel::showDiagnosticsDialog() {
	if (m_diagTimer)
		m_diagTimer->stop();
	if (m_diagMenu)
		m_diagMenu->hide();
	if (m_diagnostics.isEmpty())
		return;

	QDialog dialog(this);
	dialog.setObjectName(QStringLiteral("uvmDiagnosticsDialog"));
	dialog.setWindowTitle(QStringLiteral("UVM 诊断（%1 条）").arg(m_diagnostics.size()));
	dialog.resize(900, 420);
	auto *layout = new QVBoxLayout(&dialog);
	auto *tree = new QTreeWidget(&dialog);
	tree->setObjectName(QStringLiteral("uvmDiagnosticsTree"));
	tree->setColumnCount(3);
	tree->setHeaderLabels({QStringLiteral("级别"), QStringLiteral("信息"),
		QStringLiteral("位置")});
	tree->setRootIsDecorated(false);
	tree->setUniformRowHeights(true);
	tree->setSelectionBehavior(QAbstractItemView::SelectRows);
	tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
	tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	for (const uvm::UvmDiagnostic &diagnostic : m_diagnostics) {
		auto *item = new QTreeWidgetItem(tree);
		item->setText(0, diagnostic.severity == uvm::UvmDiagnostic::Severity::Error
			? QStringLiteral("错误") : QStringLiteral("警告"));
		item->setText(1, diagnostic.message);
		item->setText(2, diagnostic.file.isEmpty() ? QStringLiteral("—")
			: QStringLiteral("%1:%2").arg(diagnostic.file)
				.arg(std::max(0, diagnostic.line) + 1));
		item->setToolTip(1, diagnostic.message);
		item->setToolTip(2, diagnostic.file);
		item->setData(0, Qt::UserRole, diagnostic.file);
		item->setData(0, Qt::UserRole + 1, std::max(0, diagnostic.line));
	}
	if (tree->topLevelItemCount() > 0)
		tree->setCurrentItem(tree->topLevelItem(0));
	layout->addWidget(tree, 1);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Close,
		&dialog);
	buttons->button(QDialogButtonBox::Open)->setText(QStringLiteral("跳转到文件"));
	buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
	auto jump = [this, &dialog, tree] {
		QTreeWidgetItem *item = tree->currentItem();
		if (!item)
			return;
		const QString file = item->data(0, Qt::UserRole).toString();
		if (file.isEmpty())
			return;
		emit locationActivated(file, item->data(0, Qt::UserRole + 1).toInt());
		dialog.accept();
	};
	connect(buttons, &QDialogButtonBox::accepted, &dialog, jump);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	connect(tree, &QTreeWidget::itemDoubleClicked, &dialog,
		[this, &dialog](QTreeWidgetItem *item, int) {
			if (!item)
				return;
			const QString file = item->data(0, Qt::UserRole).toString();
			if (!file.isEmpty()) {
				emit locationActivated(file, item->data(0, Qt::UserRole + 1).toInt());
				dialog.accept();
			}
		});
	layout->addWidget(buttons);
	dialog.exec();
}

bool UvmHierarchyPanel::eventFilter(QObject *watched, QEvent *event) {
	if (watched == m_status) {
		if (event->type() == QEvent::Enter) {
			if (!m_diagnostics.isEmpty() && m_diagTimer)
				m_diagTimer->start();
		} else if (event->type() == QEvent::Leave) {
			if (m_diagTimer)
				m_diagTimer->stop();
		} else if (event->type() == QEvent::MouseButtonRelease) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() == Qt::LeftButton && !m_diagnostics.isEmpty()) {
				if (m_diagTimer)
					m_diagTimer->stop();
				showDiagnosticsDialog();
				return true;
			}
		} else if (event->type() == QEvent::ToolTip) {
			if (!m_diagnostics.isEmpty())
				return true; // 用可交互诊断菜单代替静态 tooltip
		}
	}
	return QWidget::eventFilter(watched, event);
}

void UvmHierarchyPanel::addNode(QTreeWidgetItem *parent, const uvm::Node &node, bool isRoot) {
	auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
	item->setText(0, nodeTitle(node, isRoot));
	item->setData(0, DefinitionFileRole, node.definitionFile);
	item->setData(0, DefinitionLineRole, node.definitionLine);
	item->setData(0, CreateFileRole, node.createFile);
	item->setData(0, CreateLineRole, node.createLine);
	item->setData(0, CreateColumnRole, node.createColumn);
	item->setData(0, ClassNameRole, node.className);
	item->setData(0, InstanceNameRole, node.instanceName);
	item->setData(0, NodeRole, QVariant::fromValue<qulonglong>(
		reinterpret_cast<qulonglong>(&node)));

	QStringList tooltip;
	tooltip << QStringLiteral("类：%1").arg(node.className);
	if (!node.baseName.isEmpty())
		tooltip << QStringLiteral("基类：%1").arg(node.baseName);
	if (!node.instanceName.isEmpty() && node.instanceName != node.className)
		tooltip << QStringLiteral("实例：%1").arg(node.instanceName);
	if (!node.createFile.isEmpty())
		tooltip << QStringLiteral("创建：%1").arg(locationText(node.createFile, node.createLine));
	if (!node.definitionFile.isEmpty())
		tooltip << QStringLiteral("定义：%1").arg(locationText(node.definitionFile,
			node.definitionLine));
	tooltip << QStringLiteral("成员 %1 个 · 子组件 %2 个")
		.arg(node.members.size()).arg(node.children.size());
	if (!node.note.isEmpty())
		tooltip << QStringLiteral("说明：%1").arg(node.note);
	item->setToolTip(0, tooltip.join(QLatin1Char('\n')));

	if (node.unresolved || node.cycle)
		item->setForeground(0, QBrush(QColor(180, 60, 60)));
	else if (!node.note.isEmpty())
		item->setForeground(0, QBrush(QColor(160, 100, 20)));
	if (isRoot) {
		QFont font = item->font(0);
		font.setBold(true);
		item->setFont(0, font);
	}

	for (const uvm::Node &child : node.children)
		addNode(item, child, false);
}

const uvm::Node *UvmHierarchyPanel::nodeForItem(QTreeWidgetItem *item) const {
	if (!item)
		return nullptr;
	const qulonglong pointer = item->data(0, NodeRole).toULongLong();
	return reinterpret_cast<const uvm::Node *>(pointer);
}

void UvmHierarchyPanel::populateMembers(QTreeWidgetItem *item) {
	m_members->clear();
	const uvm::Node *node = nodeForItem(item);
	if (!node) {
		m_selection->setText(QStringLiteral("单击组件查看子元素；双击 / Enter / F3 跳转"));
		return;
	}
	QStringList path = hierarchyPath(item);
	QString selection = QStringLiteral("%1  ·  %2").arg(path.join(QLatin1Char('.')), node->className);
	if (!node->baseName.isEmpty())
		selection += QStringLiteral("  :  %1").arg(node->baseName);
	m_selection->setText(selection);
	m_selection->setToolTip(node->definitionFile.isEmpty()
		? QStringLiteral("未找到类定义")
		: QStringLiteral("%1:%2").arg(node->definitionFile).arg(node->definitionLine + 1));

	if (node->unresolved) {
		auto *placeholder = new QTreeWidgetItem(m_members);
		placeholder->setText(0, QStringLiteral("未找到类 %1 的定义").arg(node->className));
		placeholder->setForeground(0, QBrush(QColor(180, 60, 60)));
		placeholder->setFlags(placeholder->flags() & ~Qt::ItemIsSelectable);
		m_selection->setText(QStringLiteral("%1  ·  未解析").arg(path.join(QLatin1Char('.'))));
		return;
	}

	static const QVector<QPair<uvm::MemberKind, QString>> groups{
		{uvm::MemberKind::Port, QStringLiteral("端口 / 导出")},
		{uvm::MemberKind::Fifo, QStringLiteral("FIFO")},
		{uvm::MemberKind::Component, QStringLiteral("子组件句柄")},
		{uvm::MemberKind::Object, QStringLiteral("对象 / 句柄")},
		{uvm::MemberKind::Data, QStringLiteral("数据成员")},
		{uvm::MemberKind::Other, QStringLiteral("其他成员")}};

	// 自身成员在前，基类成员按继承顺序追加；类别列用“← 类名”标出来自哪个父类。
	struct Row {
		const uvm::Member *member;
		QString fromClass;
		bool inherited = false;
	};
	QVector<Row> rows;
	for (const uvm::Member &member : node->members)
		rows.append({&member, node->className, false});
	if (m_showInheritedMembers && m_index) {
		const uvm::UvmClass *cls = m_index->findClass(node->className, node->definitionFile);
		if (!cls)
			cls = m_index->findClass(node->className);
		if (cls) {
			const QVector<const uvm::UvmClass *> chain = m_index->classChain(cls);
			for (int i = 1; i < chain.size(); ++i) {
				for (const uvm::Member &member : chain.at(i)->members)
					rows.append({&member, chain.at(i)->name, true});
			}
		}
	}

	for (const auto &group : groups) {
		QVector<Row> members;
		int inheritedCount = 0;
		for (const Row &row : rows) {
			if (row.member->kind != group.first)
				continue;
			members.append(row);
			if (row.inherited)
				++inheritedCount;
		}
		if (members.isEmpty())
			continue;
		auto *groupItem = new QTreeWidgetItem(m_members);
		groupItem->setText(0, inheritedCount > 0
			? QStringLiteral("%1 (%2 · 含继承 %3)").arg(group.second)
				.arg(members.size()).arg(inheritedCount)
			: QStringLiteral("%1 (%2)").arg(group.second).arg(members.size()));
		groupItem->setFirstColumnSpanned(false);
		groupItem->setFlags(groupItem->flags() & ~Qt::ItemIsSelectable);
		QFont font = groupItem->font(0);
		font.setBold(true);
		groupItem->setFont(0, font);
		for (const Row &entry : members) {
			const uvm::Member &member = *entry.member;
			auto *item = new QTreeWidgetItem(groupItem);
			item->setText(0, member.name);
			item->setText(1, entry.inherited
				? QStringLiteral("%1 ← %2").arg(uvm::memberKindLabel(member.kind),
					entry.fromClass)
				: uvm::memberKindLabel(member.kind));
			item->setText(2, member.type);
			item->setData(0, IsMemberRole, true);
			item->setData(0, MemberFileRole, member.file);
			item->setData(0, MemberLineRole, member.line);
			item->setData(0, MemberColumnRole, member.column);
			item->setToolTip(0, QStringLiteral("%1%2\n%3:%4\n%5")
				.arg(member.name,
					entry.inherited
						? QStringLiteral("（继承自 %1）").arg(entry.fromClass)
						: QString(),
					member.file).arg(member.line + 1).arg(member.type));
			if (entry.inherited) {
				item->setForeground(0, QBrush(QColor(125, 125, 125)));
				item->setForeground(1, QBrush(QColor(125, 125, 125)));
			}
		}
		groupItem->setExpanded(true);
	}
	if (rows.isEmpty()) {
		auto *placeholder = new QTreeWidgetItem(m_members);
		placeholder->setText(0, QStringLiteral("（该类没有可列出的成员）"));
		placeholder->setFlags(placeholder->flags() & ~Qt::ItemIsSelectable);
	}
}

bool UvmHierarchyPanel::activateNode(QTreeWidgetItem *item) {
	if (!item)
		return false;
	QString path = item->data(0, CreateFileRole).toString();
	int line = item->data(0, CreateLineRole).toInt();
	if (path.isEmpty()) {
		path = item->data(0, DefinitionFileRole).toString();
		line = item->data(0, DefinitionLineRole).toInt();
	}
	if (path.isEmpty())
		return false;
	emit locationActivated(path, line >= 0 ? line : 0);
	return true;
}

bool UvmHierarchyPanel::activateMember(QTreeWidgetItem *item) {
	if (!item || !item->data(0, IsMemberRole).toBool())
		return false;
	const QString path = item->data(0, MemberFileRole).toString();
	if (path.isEmpty())
		return false;
	const int line = item->data(0, MemberLineRole).toInt();
	emit locationActivated(path, line >= 0 ? line : 0);
	return true;
}

int UvmHierarchyPanel::fileItemCount() const {
	return m_files ? m_files->topLevelItemCount() : 0;
}

bool UvmHierarchyPanel::hasExpandedItems() const {
	if (!m_tree)
		return false;
	for (QTreeWidgetItemIterator it(m_tree); *it; ++it) {
		if ((*it)->childCount() > 0 && (*it)->isExpanded())
			return true;
	}
	return false;
}

void UvmHierarchyPanel::updateExpandCollapseButton() {
	if (!m_expandCollapse)
		return;
	// 文件模式没有树可展开，按钮隐藏避免误操作。
	m_expandCollapse->setVisible(!m_filesMode);
	const bool hasTree = m_tree && m_tree->topLevelItemCount() > 0;
	const bool expanded = hasTree && hasExpandedItems();
	m_expandCollapse->setEnabled(hasTree);
	m_expandCollapse->setText(expanded ? QStringLiteral("折叠") : QStringLiteral("展开"));
	m_expandCollapse->setToolTip(expanded
		? QStringLiteral("全部折叠 UVM 组件树")
		: QStringLiteral("全部展开 UVM 组件树"));
}

void UvmHierarchyPanel::updateModeButton() {
	if (!m_modeButton)
		return;
	const int files = m_files ? m_files->topLevelItemCount() : 0;
	m_modeButton->setText(m_filesMode
		? QStringLiteral("文件 (%1)").arg(files) : QStringLiteral("组件"));
	m_modeButton->setEnabled(files > 0 || m_filesMode);
	m_modeButton->setToolTip(m_filesMode
		? QStringLiteral("切回 UVM 组件层次") : QStringLiteral("查看所有用户 UVM 类文件与包文件（不含 UVM 库源码）"));
	if (m_filter)
		m_filter->setPlaceholderText(m_filesMode
			? QStringLiteral("过滤 UVM 类/包文件…") : QStringLiteral("过滤组件/类名…"));
}

void UvmHierarchyPanel::populateFileList(const uvm::UvmIndex &index) {
	if (!m_files)
		return;
	m_filesMemory.captureBeforeRebuild(m_files);
	m_filesMemory.beginProgrammatic();
	m_files->clear();
	QHash<QString, QStringList> classesByFile;
	QHash<QString, int> firstLine;
	for (const uvm::UvmClass &cls : index.classes()) {
		if (cls.library || cls.file.isEmpty())
			continue;
		const QString canonical = QFileInfo(cls.file).canonicalFilePath().isEmpty()
			? QFileInfo(cls.file).absoluteFilePath() : QFileInfo(cls.file).canonicalFilePath();
		classesByFile[canonical].append(cls.name);
		if (!firstLine.contains(canonical))
			firstLine.insert(canonical, cls.line);
	}
	// 包装包通常只 `include/import、不声明类：也要列为文件行（标「包」并跳到 package 行）。
	QHash<QString, QStringList> packagesByFile;
	QHash<QString, int> firstPackageLine;
	for (const uvm::UvmPackage &pkg : index.packages()) {
		if (pkg.library || pkg.file.isEmpty())
			continue;
		const QString canonical = QFileInfo(pkg.file).canonicalFilePath().isEmpty()
			? QFileInfo(pkg.file).absoluteFilePath() : QFileInfo(pkg.file).canonicalFilePath();
		packagesByFile[canonical].append(pkg.name);
		if (!firstPackageLine.contains(canonical))
			firstPackageLine.insert(canonical, pkg.line);
	}
	QStringList files = classesByFile.keys();
	for (const QString &file : packagesByFile.keys()) {
		if (!classesByFile.contains(file))
			files << file;
	}
	std::sort(files.begin(), files.end(), [](const QString &a, const QString &b) {
		return a.compare(b, Qt::CaseInsensitive) < 0;
	});
	for (const QString &file : files) {
		const bool hasClasses = classesByFile.contains(file);
		QString text = QFileInfo(file).fileName();
		if (!hasClasses)
			text += QStringLiteral("  · 包");
		auto *item = new QTreeWidgetItem(m_files);
		item->setText(0, text);
		QStringList tip{file};
		QStringList classes = classesByFile.value(file);
		classes.sort(Qt::CaseInsensitive);
		if (!classes.isEmpty())
			tip << QStringLiteral("类：%1").arg(classes.join(QStringLiteral(", ")));
		QStringList packages = packagesByFile.value(file);
		packages.sort(Qt::CaseInsensitive);
		if (!packages.isEmpty())
			tip << QStringLiteral("包：%1").arg(packages.join(QStringLiteral(", ")));
		item->setToolTip(0, tip.join(QLatin1Char('\n')));
		item->setData(0, Qt::UserRole, file);
		item->setData(0, FileNamesRole, (classes + packages).join(QLatin1Char(' ')));
		item->setData(0, Qt::UserRole + 1,
			hasClasses ? firstLine.value(file) : firstPackageLine.value(file));
	}
	m_filesMemory.snapshotDefaults(m_files);
	m_filesMemory.endProgrammatic();
	m_filesMemory.restore(m_files);
	updateModeButton();
}

void UvmHierarchyPanel::activateFileItem(QTreeWidgetItem *item) {
	if (!item)
		return;
	const QString file = item->data(0, Qt::UserRole).toString();
	if (!file.isEmpty())
		emit locationActivated(file, std::max(0, item->data(0, Qt::UserRole + 1).toInt()));
}

void UvmHierarchyPanel::activateCurrent() {
	if (m_filesMode) {
		activateFileItem(m_files ? m_files->currentItem() : nullptr);
		return;
	}
	QWidget *focus = QApplication::focusWidget();
	if (m_members && focus && (focus == m_members || m_members->isAncestorOf(focus))) {
		if (activateMember(m_members->currentItem()))
			return;
	}
	if (!activateNode(m_tree->currentItem()))
		activateMember(m_members->currentItem());
}

void UvmHierarchyPanel::setShowsInheritedMembers(bool show) {
	if (m_showInheritedMembers == show)
		return;
	m_showInheritedMembers = show;
	populateMembers(m_tree ? m_tree->currentItem() : nullptr);
}

void UvmHierarchyPanel::addInheritedMembersToggle(QMenu *menu) {
	QAction *toggle = menu->addAction(QStringLiteral("显示父类成员"));
	toggle->setCheckable(true);
	toggle->setChecked(m_showInheritedMembers);
	toggle->setToolTip(QStringLiteral("列出基类继承来的端口 / 句柄 / 数据成员（默认开）"));
	connect(toggle, &QAction::toggled, this, &UvmHierarchyPanel::setShowsInheritedMembers);
}

void UvmHierarchyPanel::showTreeContextMenu(const QPoint &pos) {
	QTreeWidgetItem *item = m_tree->itemAt(pos);
	if (!item)
		return;
	const QString createFile = item->data(0, CreateFileRole).toString();
	const QString definitionFile = item->data(0, DefinitionFileRole).toString();

	QMenu menu(this);
	QAction *createAction = menu.addAction(QStringLiteral("跳转到创建位置"));
	createAction->setEnabled(!createFile.isEmpty());
	QAction *definitionAction = menu.addAction(QStringLiteral("打开类定义"));
	definitionAction->setEnabled(!definitionFile.isEmpty());
	menu.addSeparator();
	QAction *copyAction = menu.addAction(QStringLiteral("复制层次路径"));
	menu.addSeparator();
	addInheritedMembersToggle(&menu);
	menu.addSeparator();
	QAction *refreshAction = menu.addAction(QStringLiteral("刷新项目"));
	const QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
	if (chosen == createAction) {
		const int line = item->data(0, CreateLineRole).toInt();
		emit locationActivated(createFile, line >= 0 ? line : 0);
	} else if (chosen == definitionAction) {
		const int line = item->data(0, DefinitionLineRole).toInt();
		emit locationActivated(definitionFile, line >= 0 ? line : 0);
	} else if (chosen == copyAction) {
		copyHierarchyPath(item, m_tree->viewport()->mapToGlobal(pos));
	} else if (chosen == refreshAction) {
		emit refreshRequested();
	}
}

void UvmHierarchyPanel::showMemberContextMenu(const QPoint &pos) {
	QTreeWidgetItem *item = m_members->itemAt(pos);
	if (!item || !item->data(0, IsMemberRole).toBool())
		return;
	const QString file = item->data(0, MemberFileRole).toString();
	QMenu menu(this);
	QAction *jumpAction = menu.addAction(QStringLiteral("跳转到声明"));
	jumpAction->setEnabled(!file.isEmpty());
	QAction *copyAction = menu.addAction(QStringLiteral("复制名称"));
	menu.addSeparator();
	addInheritedMembersToggle(&menu);
	const QAction *chosen = menu.exec(m_members->viewport()->mapToGlobal(pos));
	if (chosen == jumpAction) {
		const int line = item->data(0, MemberLineRole).toInt();
		emit locationActivated(file, line >= 0 ? line : 0);
	} else if (chosen == copyAction) {
		QApplication::clipboard()->setText(item->text(0));
		QToolTip::showText(m_members->viewport()->mapToGlobal(pos),
			QStringLiteral("已复制：%1").arg(item->text(0)), m_members);
	}
}

void UvmHierarchyPanel::copyHierarchyPath(QTreeWidgetItem *item, const QPoint &globalPos) {
	const QString path = hierarchyPath(item).join(QLatin1Char('.'));
	if (path.isEmpty())
		return;
	QApplication::clipboard()->setText(path);
	QToolTip::showText(globalPos, QStringLiteral("已复制层次路径：%1").arg(path), m_tree);
}

void UvmHierarchyPanel::applyFilter() {
	if (!m_filter || !m_tree)
		return;
	const QString needle = m_filter->text().trimmed();
	if (m_treeDelegate)
		m_treeDelegate->setNeedle(needle);
	if (m_filesDelegate)
		m_filesDelegate->setNeedle(needle);
	if (m_filesMode) {
		for (int i = 0; m_files && i < m_files->topLevelItemCount(); ++i) {
			QTreeWidgetItem *item = m_files->topLevelItem(i);
			bool match = needle.isEmpty();
			if (!match) {
				// 默认只按文件名（含后缀）匹配；关键字带路径分隔符才按整条路径命中。
				match = filterMatchesFileRow(item->text(0),
					item->data(0, Qt::UserRole).toString(), needle);
				// 类名 / 包名不是路径：关键字不带分隔符时仍可按类名、包名过滤。
				if (!match && !filterNeedleHasPath(needle))
					match = item->data(0, FileNamesRole).toString()
						.contains(needle, Qt::CaseInsensitive);
			}
			item->setHidden(!match);
		}
		if (m_files)
			m_files->viewport()->update();
		return;
	}
	if (needle.isEmpty()) {
		for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
			(*it)->setHidden(false);
		// 清空过滤：过滤期间被强制展开的组件回到用户留下的形状（没动过的回默认一层）。
		m_treeMemory.restore(m_tree, false, false);
		updateExpandCollapseButton();
		m_tree->viewport()->update();
		return;
	}
	// 命中处必须展开才看得见；程序化展开不记进用户展开记忆。
	m_treeMemory.beginProgrammatic();
	for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
		filterItem(m_tree->topLevelItem(i), needle);
	m_treeMemory.endProgrammatic();
	updateExpandCollapseButton();
	m_tree->viewport()->update();
}

bool UvmHierarchyPanel::filterItem(QTreeWidgetItem *item, const QString &needle) {
	if (!item)
		return false;
	bool childMatch = false;
	for (int i = 0; i < item->childCount(); ++i)
		childMatch = filterItem(item->child(i), needle) || childMatch;
	const bool selfMatch = item->text(0).contains(needle, Qt::CaseInsensitive)
		|| item->data(0, ClassNameRole).toString().contains(needle, Qt::CaseInsensitive);
	const bool visible = selfMatch || childMatch;
	item->setHidden(!visible);
	if (visible)
		item->setExpanded(true);
	return visible;
}

int UvmHierarchyPanel::rootItemCount() const {
	return m_tree->topLevelItemCount();
}

int UvmHierarchyPanel::memberItemCount() const {
	int count = 0;
	for (int i = 0; i < m_members->topLevelItemCount(); ++i)
		count += m_members->topLevelItem(i)->childCount();
	return count;
}

QString UvmHierarchyPanel::selectedClassName() const {
	const uvm::Node *node = nodeForItem(m_tree->currentItem());
	return node ? node->className : QString();
}

void UvmHierarchyPanel::setPanelDock(QDockWidget *dock) {
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
}

} // namespace svedit
