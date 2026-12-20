#include "app/MainWindow.h"
#include "editor/EditorView.h"

#include <QAction>
#include <QDockWidget>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSysInfo>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace svedit {

namespace {
QAction *planned(QWidget *parent, const QString &name)
{
	auto *action = new QAction(name, parent);
	action->setEnabled(false);
	action->setToolTip(name + " · 规划中，尚未接入");
	return action;
}

QAction *menuButton(QToolBar *bar, const QString &name, QMenu *menu)
{
	auto *action = bar->addAction(name);
	action->setMenu(menu);
	if (auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(action)))
		button->setPopupMode(QToolButton::InstantPopup);
	return action;
}
}

void MainWindow::createFlowWorkspace()
{
	auto *bar = new QToolBar("设计工作区", centralWidget());
	m_flowBar = bar;
	bar->setObjectName("flowToolBar");
	bar->setMovable(false);
	bar->setFloatable(false);
	bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
	bar->setStyleSheet(
		"QToolBar#flowToolBar { padding: 3px; spacing: 5px; }"
		"QToolBar#flowToolBar QToolButton[flowControl=true] { padding: 4px 9px; border: 1px solid palette(mid);"
		" border-radius: 4px; background: palette(base); }"
		"QToolBar#flowToolBar QToolButton::menu-indicator { subcontrol-position: right center; }"
		"QToolBar#flowToolBar QToolButton[popupMode=\"2\"] { padding-right: 1.6em; }"
		"QToolBar#flowToolBar QToolButton:hover { background: palette(midlight); }"
		"QToolBar#flowToolBar QToolButton#flowPrimary, QToolBar#flowToolBar QToolButton:checked"
		" { background: palette(highlight); color: palette(highlighted-text); }");
	// 未包含流程栏的旧布局先恢复，避免 Qt 把新栏挤进原导航栏。
	if (m_settings.layoutHasFlowBar) {
		insertToolBar(m_toolBar, bar);
		insertToolBarBreak(m_toolBar);
	}
	auto *toggle = bar->toggleViewAction();
	toggle->setObjectName("actionFlowWorkspace");
	m_flowViewMenu->addSeparator();
	m_flowViewMenu->addAction(toggle);

	auto *project = new QMenu(bar);
	project->addActions({m_actNewProject, m_actOpenProject, m_actOpenFileList});
	project->addSeparator();
	project->addActions({m_actEditProject, m_actRefreshProject, m_actCloseProject});
	m_flowProject = menuButton(bar, "工程", project);
	m_flowProject->setObjectName("flowProject");
	m_flowTop = bar->addAction("顶层", this, [this] {
		m_hierarchyDock->show();
		m_hierarchyDock->raise();
	});
	m_flowTop->setObjectName("flowTop");
	updateFlowProject();
	auto *host = new QMenu(bar);
	host->addAction(QSysInfo::prettyProductName())->setEnabled(false);
	host->addAction(planned(host, "远程执行 · 规划中"));
#if defined(Q_OS_MACOS)
	menuButton(bar, "本机 · macOS", host);
#elif defined(Q_OS_WIN)
	menuButton(bar, "本机 · Windows", host);
#else
	menuButton(bar, "本机 · Linux", host);
#endif
	bar->addSeparator();
	auto *check = new QMenu(bar);
	check->addAction("运行当前 Lint", this, &MainWindow::runLint);
	check->addMenu(m_lintMenu)->setText("Lint 工具");
	check->addAction(planned(check, "CDC / RDC · 规划中"));
	menuButton(bar, "检查", check);
	auto *sim = new QMenu(bar);
	sim->addAction(planned(sim, "运行仿真 · 规划中"));
	sim->addAction(planned(sim, "回归与覆盖率 · 规划中"));
	sim->addSeparator();
	auto *waves = findChild<QAction *>("actionProjectWaves");
	sim->addAction(waves);
	sim->addAction(findChild<QAction *>("actionOpenWaveFile"));
	sim->addAction("打开终端", this, &MainWindow::showTerminalView);
	menuButton(bar, "仿真", sim);
	auto *waveButton = bar->addAction("波形", waves, &QAction::trigger);
	waveButton->setObjectName("flowWaves");
	bar->widgetForAction(waveButton)->setObjectName("flowPrimary");

	m_flowDock = new QDockWidget("流程", this);
	m_flowDock->setObjectName("flowDock");
	m_flowDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	auto *tree = new QTreeWidget(m_flowDock);
	tree->setObjectName("flowTree");
	tree->setColumnCount(2);
	tree->setHeaderHidden(true);
	tree->header()->setStretchLastSection(false);
	tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	tree->setIndentation(14);
	tree->setStyleSheet("QTreeWidget#flowTree::item { padding: 4px 2px; }"
		"QTreeWidget#flowTree::item:has-children { background: palette(alternate-base); }"
		"QTreeWidget#flowTree::item:disabled { color: palette(placeholder-text); }");
	tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	auto group = [tree](const QString &label) {
		auto *item = new QTreeWidgetItem(tree, {label});
		auto font = tree->font();
		font.setBold(true);
		item->setFont(0, font);
		item->setExpanded(true);
		return item;
	};
	auto entry = [tree](QTreeWidgetItem *parent, const QString &name, QAction *action = nullptr) {
		auto *item = new QTreeWidgetItem(parent, {name, action ? QString() : QString("规划中")});
		item->setToolTip(0, name + (action ? " · 双击打开" : " · 规划中"));
		if (!action) {
			item->setDisabled(true);
			return;
		}
		item->setDisabled(!action->isEnabled());
		QObject::connect(action, &QAction::changed, tree, [item, action] {
			item->setDisabled(!action->isEnabled());
		});
		item->setData(0, Qt::UserRole, QVariant::fromValue(action));
	};
	connect(tree, &QTreeWidget::itemActivated, this, [](QTreeWidgetItem *item) {
		if (auto *action = item->data(0, Qt::UserRole).value<QAction *>())
			if (action->isEnabled()) action->trigger();
	});
	auto *verify = group("工程与验证");
	entry(verify, "工程配置", m_actEditProject);
	entry(verify, "打开文件列表", m_actOpenFileList);
	auto *lint = new QAction("Lint 工具", tree);
	connect(lint, &QAction::triggered, this, [this, tree] {
		m_lintMenu->popup(tree->viewport()->mapToGlobal(tree->visualItemRect(tree->currentItem()).bottomLeft()));
	});
	entry(verify, "Lint 检查", lint);
	entry(verify, "CDC / RDC");
	entry(verify, "Simulation");
	entry(verify, "项目波形", waves);
	entry(verify, "回归与覆盖率");
	auto *open = group("开源 ASIC");
	entry(open, "Yosys 综合");
	entry(open, "RTL / 门级电路图");
	entry(open, "OpenROAD");
	entry(open, "布局布线报告");
	auto *yosys = new QMenu(bar);
	for (const auto &label : {"综合库路径", "运行 Yosys", "OpenROAD 布局布线"})
		yosys->addAction(planned(yosys, QString(label) + " · 规划中"));
	menuButton(bar, "Yosys", yosys);
	auto *diagram = new QMenu(bar);
	diagram->addActions({m_actSignalPath, m_actAddToDiagram});
	diagram->addSeparator();
	diagram->addAction(planned(diagram, "综合电路图 · 规划中"));
	menuButton(bar, "电路图", diagram);
	auto futureGroup = [&](const QString &name, const QString &button, const QStringList &entries) {
		auto *parent = group(name);
		auto *menu = new QMenu(bar);
		for (const auto &text : entries) {
			entry(parent, text);
			menu->addAction(planned(menu, text + " · 规划中"));
		}
		menuButton(bar, button, menu);
	};
	futureGroup("商业 ASIC", "商业 EDA", {"DC 综合", "DFT 插链", "FM 等价验证", "TMAX · ATPG"});
	futureGroup("FPGA", "FPGA", {"Wrapper / XDC", "FPGA 仿真", "Vivado 实现"});
	auto *panel = new QWidget(m_flowDock);
	auto *layout = new QVBoxLayout(panel);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->addWidget(tree);
	auto *templates = new QPushButton("project-setups · 规划中", panel);
	templates->setEnabled(false);
	layout->addWidget(templates);
	m_flowDock->setWidget(panel);
	addDockWidget(Qt::LeftDockWidgetArea, m_flowDock);
	tabifyDockWidget(m_fileTreeDock, m_flowDock);
	if (m_settings.windowState.isEmpty())
		m_flowDock->raise();
	else
		m_flowDock->hide();
	m_flowViewMenu->addAction(m_flowDock->toggleViewAction());
	project->addSeparator();
	project->addAction(m_flowDock->toggleViewAction());

	m_assistantDock = new QDockWidget("AI 助手", this);
	m_assistantDock->setObjectName("flowAssistant");
	m_assistantDock->setAllowedAreas(Qt::RightDockWidgetArea);
	auto *assistant = new QWidget(m_assistantDock);
	auto *side = new QVBoxLayout(assistant);
	side->addWidget(new QLabel("<b>当前上下文</b>", assistant));
	m_flowContext = new QLabel(assistant);
	m_flowContext->setObjectName("flowContext");
	m_flowContext->setTextFormat(Qt::PlainText);
	m_flowContext->setWordWrap(true);
	m_flowContext->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	side->addWidget(m_flowContext);
	side->addStretch();
	side->addWidget(new QLabel("模型接入规划中 · 仅本机显示", assistant));
	auto *send = new QPushButton("发送 · 规划中", assistant);
	send->setEnabled(false);
	side->addWidget(send);
	m_assistantDock->setWidget(assistant);
	addDockWidget(Qt::RightDockWidgetArea, m_assistantDock);
	m_assistantDock->hide();
	connect(m_assistantDock, &QDockWidget::visibilityChanged, this, &MainWindow::updateFlowContext);
	auto *spacer = new QWidget(bar);
	spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	bar->addWidget(spacer);
	bar->addAction(m_assistantDock->toggleViewAction());
	// 不给 Qt 的窄溢出按钮加文字内边距，避免原生图标的绘制区域变成负数。
	for (auto *action : bar->actions()) {
		if (auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(action)))
			button->setProperty("flowControl", true);
	}
	m_flowViewMenu->addAction(m_assistantDock->toggleViewAction());

	auto *bottom = new QToolBar(centralWidget());
	m_flowViews = bottom;
	bottom->setObjectName("flowViews");
	bottom->setToolButtonStyle(Qt::ToolButtonTextOnly);
	bottom->addAction("波形", this, [this] {
		if (m_waveBehindOutput) m_issuesDock->hide();
		else if (m_waveTarget && tabForEditor(m_waveTarget)) activateTab(tabForEditor(m_waveTarget));
		else showProjectWaves();
	})->setObjectName("flowReturnWave");
	menuButton(bottom, "电路图", diagram);
	bottom->addAction("运行日志", this, &MainWindow::showLogView)->setObjectName("flowLog");
	bottom->addAction("问题", this, &MainWindow::showIssuesView);
	bottom->addAction("终端", this, &MainWindow::showTerminalView);
	bottom->addAction(planned(bottom, "报告 · 规划中"));
	bottom->addSeparator();
	bottom->addActions({m_actTraceDriver, m_actTraceLoad, m_actAddToWave});
	centralWidget()->layout()->addWidget(bottom);
	connect(toggle, &QAction::triggered, this, [this](bool enabled) {
		syncFlowLayout();
		m_flowDock->setVisible(enabled);
		if (enabled) m_flowDock->raise();
		scheduleWindowLayoutSave();
	});
}

void MainWindow::syncFlowLayout()
{
	const bool enabled = !m_flowBar->isHidden();
	m_flowViews->setVisible(enabled);
	setTabPosition(Qt::LeftDockWidgetArea, enabled ? QTabWidget::North : QTabWidget::South);
	if (!enabled) {
		m_flowDock->hide();
		m_assistantDock->hide();
	}
}

void MainWindow::updateFlowProject()
{
	if (!m_flowProject) return;
	const auto &config = m_project.config;
	const auto name = m_hasProject && !config.name.isEmpty() ? config.name : QString("工程");
	auto tops = m_hasProject ? config.tops : QStringList();
	if (m_hasProject && tops.isEmpty()) {
		for (const auto &root : m_projectIndex.roots())
			tops.append(root.moduleName);
	}
	const QFontMetrics metrics(font());
	m_flowProject->setText(metrics.elidedText(name, Qt::ElideMiddle, 160));
	m_flowProject->setToolTip(name);
	m_flowTop->setText("顶层  " + (tops.isEmpty() ? QString("—") :
		metrics.elidedText(tops.join(", "), Qt::ElideMiddle, 140)));
	m_flowTop->setToolTip(tops.isEmpty() ? "项目层次" : tops.join("\n"));
	m_flowTop->setEnabled(m_hasProject);
}

void MainWindow::updateFlowContext()
{
	if (!m_flowContext || !m_assistantDock->isVisible()) return;
	auto *editor = currentEditor();
	if (!editor || editor->filePath().isEmpty()) {
		m_flowContext->setText("暂无文件");
		return;
	}
	int start = 0, end = 0;
	editor->selectionByteRange(&start, &end);
	const auto symbol = end - start <= 256 ? editor->symbolAtCaretOrSelection() : QString();
	m_flowContext->setText(QFileInfo(editor->filePath()).fileName()
		+ "\n第 " + QString::number(editor->currentLine() + 1) + " 行\n\n光标标识符\n"
		+ (symbol.isEmpty() ? QString("—") : symbol));
}
} // namespace svedit
