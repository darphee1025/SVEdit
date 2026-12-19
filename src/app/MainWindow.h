// 主窗口（AppShell）：M1 起支持多标签、会话恢复与崩溃快照。
// 每个标签持有自己的 EditorView 与 DocumentService；输入控制器全局唯一，
// 通过“当前焦点编辑器”作为提交目标，保证所有输入路径最终走同一接口。
#pragma once

#include <QElapsedTimer>
#include "app/CompareRules.h"
#include "diagram/WireUpPlan.h"
#include "diagram/WireUpScope.h"
#include "analysis/SignalJump.h"
#include "analysis/SignalNavigation.h"
#include "analysis/SignalTrace.h"
#include "analysis/TraceGraph.h"
#include "app/NavigationHistory.h"
#include "app/NotificationStore.h"
#include "app/PathBar.h"
#include "app/TracePopup.h"
#include "app/SettingsDialog.h"
#include "hdl/HdlSymbols.h"
#include "hdl/HdlTemplates.h"
#include "hdl/Preprocessor.h"
#include "issues/IssueStore.h"
#include "lint/LintTool.h"
#include "project/ProjectIndex.h"
#include "settings/AppSettings.h"
#include "uvm/UvmIndex.h"

#include <QColor>
#include <QFont>
#include <QIcon>
#include <QList>
#include <QHash>
#include <QMainWindow>
#include <QPalette>
#include <QPointer>
#include <QSet>
#include <QUrl>
#include <QVector>

#include <memory>

#include "doc/DocumentService.h"
#include "doc/RecoveryStore.h"
#include "dump/DumpStructure.h"
#include "input/PinyinEngine.h"
#include "input/PinyinUserStore.h"
#include "input/TextInputController.h"
#include "search/SearchModel.h"
#include "search/SearchRunner.h"
#include "tasks/TaskScanner.h"
#include "yaml/YamlChecker.h"

class QAction;
class QActionGroup;
class QDockWidget;
class QFileSystemWatcher;
class QStackedWidget;
class QEvent;
class QMoveEvent;
class QResizeEvent;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QToolBar;
class QTimer;
class QLabel;
class QMenu;
class QProcess;
class QProgressDialog;
class QSplitter;
class QTabWidget;
class QToolButton;

namespace svedit {
class MarkdownEditor;

namespace clipboard {
class ClipboardHistory;
class ClipboardPopup;
}

namespace diagram {
class ModuleDiagramWindow;
class StateGraphView;
}

namespace uvm {
struct ReceiverExpression;
}

namespace lint {
class LintRunner;
class LintCleanup;
}

class LogPanel;
class TerminalPanel;
class EditorView;
class FileTreePanel;
class ProjectWaves;
class DetachedEditorWindow;
class HierarchyPanel;
class HoverTooltip;
class TracePopup;
class OutlinePanel;
class SearchPanel;
class SearchWindow;
class FolderCompare;
class SignalPathWindow;
class TasksPanel;
class IssuesPanel;
class UvmHierarchyPanel;

class MainWindow : public QMainWindow {
	Q_OBJECT

public:
	explicit MainWindow(QWidget *parent = nullptr);
	~MainWindow() override;

	bool openPath(const QString &path);
	/// 激活已打开的同路径标签；没有则返回 false。
	bool activateIfOpen(const QString &target);
	/// 用已并行读好的结果开标签（批量恢复用），不重复读盘。
	bool openPathPrepared(const QString &target, const PreparedLoad &prepared);
	/// 直接打开两个文件的对比窗口（菜单与 --compare 共用）。rules 由文件夹对比带过来；
	/// 不传则用窗口默认值（忽略空白开、不忽略注释）。
	void openCompare(const QString &leftPath, const QString &rightPath,
		const CompareRules &rules = CompareRules());
	/// 打开文件夹对比窗口；任一侧为空时留待用户选择（菜单入口），两侧都有则立即比较。
	void openFolderCompare(const QString &leftPath, const QString &rightPath);
	/// 1 基行号跳转（菜单/测试与对话框共用）。
	void gotoLineNumber(int oneBasedLine);
	/// 命令行参数入口：目录设为工作区，文件打开为标签。
	bool openPathOrWorkspace(const QString &path);

	/// 切换工作目录（文件树与工程搜索共用）；不是目录时报错并保持原状。
	void setWorkspaceRoot(const QString &path);
	QString workspaceRoot() const { return m_settings.workspaceRoot; }

	/// 打开 .svedit-project / .f 并构建静态模块层次；失败时不改变当前项目。
	bool openProject(const QString &path, QString *error = nullptr);
	bool openFileList(const QString &path, QString *error = nullptr);
	/// 把源文件、.f/.lst 或目录追加到当前项目配置：目录写 include 搜索路径，自动去重并刷新项目。
	bool addPathToProject(const QString &path, QString *error = nullptr);
	bool hasProject() const { return m_hasProject; }
	HierarchyPanel *hierarchyPanel() const { return m_hierarchy; }

	/// 供命令行/自动化确定性选择拼音模式（等价于点击“输入 → 拼音模式”）。
	void enableBuiltinPinyin();
	void updateBuiltinPinyinAction();

	SessionState currentSessionState() const;
	/// 恢复上次会话（启动面板与测试共用）；会先恢复会话所属项目。
	void restoreSession();

	/// 访问当前标签的编辑器与文档（供状态栏、测试与后续面板使用）。
	EditorView *currentEditor();
	DocumentService *currentDocument();
	int tabCount() const { return m_tabList.size(); }
	int analysisCacheSize() const { return m_analysisCache.size(); }
	/// 供测试与追踪诊断：返回当前项目/打开文件的最新结构。
	QVector<analysis::TraceUnit> traceUnits(const QString &currentFile);
	/// 供测试/自动化：当前有几个编辑器分栏，以及当前活动标签栏。
	int editorGroupCount() const;
	/// 把第 globalIndex 个标签独立成窗口（拖出标签栏 / 标签右键菜单 / 测试入口）。
	bool detachTabAt(int globalIndex, const QPoint &globalPos = QPoint());
	/// 当前独立编辑窗口数量（测试与通知用）。
	int detachedWindowCount() const { return m_detachedWindows.size(); }
	QTabWidget *primaryTabWidget() const { return m_tabs; }
	QTabWidget *activeTabWidget() const;

	/// 供测试与状态查询：左侧文件树面板与信号追踪信息窗口。
	FileTreePanel *fileTreePanel() const { return m_fileTree; }
	UvmHierarchyPanel *uvmPanel() const { return m_uvmPanel; }
	QToolBar *mainToolBar() const { return m_toolBar; }

	/// 立即为脏文档写一次恢复快照（定时器与测试共用同一条路径）。
	void snapshotNow();

	/// 关闭当前活动标签组内除当前页外的所有标签（标签右键菜单同款）。
	void closeOtherTabs();

	/// 供测试/自动化：按指定路径另存该文档，跳过文件选择对话框。
	bool saveDocumentAsPath(DocumentService &document, const QString &path);

	/// 执行一轮打开文档的外部修改检查（手动/测试入口，按批次上限轮转）。
	/// immediate 跳过防止读到半截文件的“连续两轮一致”等待；
	/// prompt=false 时不对脏文档弹窗。
	void checkExternalChanges(bool immediate = false, bool prompt = true);

	/// 源码右键“驱动/负载”：跟随工具栏当前模式；弹窗模式选择位置，窗口模式打开面板。
	void handleTraceContextMenuRequest(const QString &symbol, int position, bool drivers);
	/// 从追踪树某一行重新扎根展开（同模块去重行的“点击切换到此处追踪”）。
	void showTraceFromNode(const QString &signal, const QString &module,
		const QString &file, int line, bool drivers);

	/// 项目菜单中的最近项目子菜单（供动态填充和自动化测试）。
	QMenu *recentProjectsMenu() const { return m_recentProjectsMenu; }
	void populateRecentProjectsMenu();
	/// 文件菜单中的最近打开子菜单（上限 20 条，动态填充）。
	QMenu *recentFilesMenu() const { return m_recentFilesMenu; }
	void populateRecentFilesMenu();
	void openRecentFile();
	void recordProjectHistory(const QString &path, const QString &kind = QString());

	/// 项目配置、文件列表和 HDL include 行的引用操作。
	void addProjectLineReferenceMenu(QMenu *menu, const QString &filePath,
		const QString &lineText, int cursorColumn);

	/// SV/UVM 方法名右键：父类同名方法跳转与重写子类列表；无结果时不改动菜单。
	void addUvmMethodOverrideMenu(QMenu *menu, EditorView *editor,
		const QString &symbol, int position);

	/// 浮动搜索窗（供布局/测试获取对象；调用方不得删除）。
	SearchWindow *searchWindowWidget() const { return m_searchWindow; }
	void saveSearchWindowGeometry();

	/// 关闭启动选择窗口与快照提示（脚本化运行与自动化测试用；默认开启）。
	void setRestoreOnStartup(bool enabled) { m_restoreOnStartup = enabled; }
	/// 关闭启动选择窗口（命令行已指定项目/文件时由 main 调用）。
	void setStartupChooserEnabled(bool enabled) { m_startupChooserEnabled = enabled; }
	/// 在显式目录打开终端；目录无效时回退到主目录。
	/// forceExternal=true 时忽略默认的“内嵌终端”，直接打开独立终端窗口。
	void openTerminalAt(const QString &directory, bool forceExternal = false);
	/// 当前文件所在目录；没有文件时用文件树根目录。
	QString terminalDirectory();
	/// 当前编辑器内某个信号/端口的层次化路径（当前层次选择优先，否则取第一条候选）。
	/// 不是当前模块的端口/声明/隐式线网时返回空；candidateCount 返回该模块的路径总数。
	QString signalPathForSymbol(const QString &symbol, int line,
		int *candidateCount = nullptr);

protected:
	void closeEvent(QCloseEvent *event) override;
	void changeEvent(QEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void moveEvent(QMoveEvent *event) override;
	// 拖文件进窗口就打开。编辑区内的拖放由 Scintilla 自己接住（uriDropped），
	// 这三个只覆盖工具栏、停靠面板、状态栏等没有接收者的区域。
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragMoveEvent(QDragMoveEvent *event) override;
	void dropEvent(QDropEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private slots:
	void openFile();
	/// 编辑区里的一次 URL 拖放（Scintilla 的 uriDropped，每个 URL 一次）。
	void openDroppedUri(const QString &uri);
	void compareFiles();
	/// 文件夹对比：左侧预填当前文件所在目录（没有打开文件时取工作区），右侧留待选择。
	void compareFolders();
	/// 用文件树选中的文件夹与用户另选的文件夹对比。
	void compareFolderWithOther(const QString &path);
	/// 用文件树选中的文件与当前激活文档对比（激活文档可能是未保存内容）。
	void compareWithActiveFile(const QString &path);
	/// 把当前编辑器光标/选区处的信号加入模块图（Ctrl+Shift+W）。
	void addCurrentSignalToDiagram();
	void showP4Compare(const QString &path);
	void showP4History(const QString &path);
	/// 用外部 gvim 打开文件并定位到行；无 gvim 时回退终端 vim/nvim。
	void openInGvim(const QString &path, int line);
	/// 文件/目录同步到最新版；force 走强制同步确认。
	void syncP4Path(const QString &path, bool force);
	/// 指定版本/CL 同步对话框。
	void syncP4PathToRevision(const QString &path);
	void openP4Submit();
	void openP4SubmitWithPaths(const QStringList &preferredDepotPaths);
	void submitP4FromTree(const QStringList &depotPaths, const QString &change);
	void gotoLineDialog();
	/// 终端里 Ctrl+点击/右键的路径：文件进编辑器并定位，目录进文件树。
	void openTerminalPath(const QString &path, int line, int column,
		bool directory);
	void locateCurrentFile();
	/// 选中文件树中的文件；工作区切换/模型尚未加载时有限次重试。
	void revealFileInTree(const QString &path, int attemptsLeft = 5);
	/// 把编辑器中选中的信号（或端口）在大纲中高亮并居中。
	void anchorOutlineSignal();
	/// 从用户文件头模板在文件顶部插入一段头注释。
	void addFileHeader();
	void openFolderDialog();
	void saveFile();
	void openEncodingRepair();
	void openEncodingRepairForDocument(DocumentService *document);
	/// GV 命令行桥接：w/q/q!/wq/x/e/e!/gvoff。
	void handleGvimFileCommand(EditorView *editor, const QString &command);
	void updateGvimUi();
	void updateGvimBar(EditorView *editor);
	void showFontDiagnostics();
	void showEnvironmentDiagnostics();
	void showAboutDialog();
	void checkForUpdates(bool automatic = false);
	bool saveAllDirtyDocuments();
	void showUsageGuideDialog();
	void showChangelogDialog();
	void updateStatusBar();
	void updateSyntaxHintButton();
	/// 当前页签的提示场景：diagram / signalpath / template / project / hdl / yaml / text / empty。
	QString syntaxHintKind();
	/// 打开/复用模块定义图；fromInstance 只影响标题上下文。
	void openModuleDiagram(const QString &moduleName, const QString &definitionFile,
		int definitionLine, const QString &contextPath, bool fromInstance);
	/// 按模块名解析定义（优先当前文件）后打开模块图；contextPath 非空时用于标题/路径。
	void openModuleDiagramForModule(const QString &moduleName, const QString &contextPath,
		bool fromInstance);
	/// 源码右键“绘制模块图”：symbol 为光标处标识符，实例优先、否则回退模块定义。
	void drawModuleDiagramForSymbol(const QString &symbol, int position);
	void openModuleDiagramInGroup(const QString &moduleName, const QString &definitionFile,
		int definitionLine, const QString &contextPath, bool fromInstance, QTabWidget *group);
	/// 跨模块接线：按结构数据（项目索引 + HDL 解析）弹出接线对话框，
	/// 确认后走「预览并应用」。不依赖模块图窗口，也不为它开页签。
	/// sourcePort 为空表示模块级接线（先在源模块加端口）。
	void showWireUpDialog(const diagram::WireUpScope &scope, int block,
		const QString &sourcePort);
	/// 当前编辑器里的原文，供接线取文本（未保存的内容也要算数）。
	diagram::WireUpScope wireUpScopeFor(const QString &parentModule);
	/// 把接线计划应用到编辑器（每个文件一次撤销）；成功返回 true。
	bool applyWirePlan(const QVector<diagram::WireEdit> &edits);
	/// 在 parentModule 里把这个实例（以及可选端口）当起点接线。
	void showWireUpForInstance(const QString &parentModule, const QString &instanceName,
		const QString &portName = QString());
	/// 模块自身端口接线：找它的父层实例，转成「在父模块里接这个实例」。
	void showWireUpForModule(const QString &moduleName, const QString &portName);
	/// 把信号加入对应模块的图；未打开则先创建。
	void addSignalToModuleDiagram(const QString &symbol, int position);
	/// 模板变量 / 项目文件选项的智能提示菜单（按当前文件类型生成）。
	void showSyntaxHintMenu();
	/// 终端页可见时，在“提示”菜单末尾追加终端路径操作（悬停不再弹窗）。
	void appendTerminalHint(QMenu &menu);
	void onNotice(const QString &message);
	/// 只刷新状态栏提醒、不写入通知历史的即时状态（编辑期诊断等）。
	void showTransientNotice(const QString &text);
	/// YAML 诊断的状态栏摘要文字。
	static QString yamlDiagnosticsText(const QVector<yaml::Issue> &issues);
	void openTerminalHere();
	QString signalPathForSymbolInEditor(EditorView *editor, const QString &symbol, int line,
		int *candidateCount = nullptr);
	void copySignalPathForEditor(EditorView *editor, const QString &symbol, int line);
	void showNotificationCenter();
	void updateNotificationButton();
	void updateNoticeLabel();

private:
	struct LeftDockGroup {
		QList<QDockWidget *> docks;
		QDockWidget *active = nullptr;
	};

	struct Tab {
		EditorView *editor = nullptr;
		DocumentService *document = nullptr;
		QTabWidget *group = nullptr;
		bool pinned = false;
		/// 仅当前标签有效的临时语言覆盖；空=按后缀自动检测，不写入设置。
		QString languageOverride;
		/// 本标签在本实例内的恢复快照 id；命名与未命名标签都独立，
		/// 多实例编辑同一文件也不会再覆盖同一份快照。
		QString recoveryId;
	};

	struct AnalysisCacheEntry {
		QPointer<EditorView> editor;
		quint64 revision = 0;
		std::shared_ptr<const hdl::HdlDocument> document;
	};

	struct SignalCycle {
		bool active = false;
		QString symbol;
		QString category;
		QVector<analysis::SignalStep> steps;
		int nextIndex = 0;
	};

	struct PathHierarchyNode {
		QString label;
		QString moduleName;
		QString instanceFile;
		int instanceLine = -1;
		QString definitionFile;
		int definitionLine = -1;
	};
	struct PathUvmNode {
		QString label;
		QString instanceName;
		QString className;
		QString definitionFile;
		int definitionLine = -1;
		QString createFile;
		int createLine = -1;
	};
	void collectHierarchyPaths(const QVector<project::HierarchyNode> &nodes,
		const QString &target, QVector<QVector<PathHierarchyNode>> &out,
		QVector<PathHierarchyNode> &stack) const;
	QVector<QVector<PathHierarchyNode>> hierarchyPathsForFile(const QString &file) const;
	void collectUvmPaths(const QVector<uvm::Node> &nodes, const QString &target,
		QVector<QVector<PathUvmNode>> &out, QVector<PathUvmNode> &stack) const;
	QVector<QVector<PathUvmNode>> uvmHierarchyPathsForFile(const QString &file) const;
	static QString hierarchyPathKey(const QVector<PathHierarchyNode> &chain);
	static QString uvmHierarchyPathKey(const QVector<PathUvmNode> &chain);
	void rememberHierarchyChoice(const QString &file, const QVector<PathHierarchyNode> &chain);
	bool findInstanceHierarchyPath(const QString &targetFile, const QString &parentFile, int parentLine,
		const QString &moduleName, QVector<PathHierarchyNode> &chain) const;
	void showHierarchyChooser();
	Q_INVOKABLE void applyHierarchyChoice(int index);

	void createActions();
	void restoreWindowLayout();
	void saveWindowLayout();
	void scheduleWindowLayoutSave();
	void scheduleSearchWindowGeometrySave();
	void installDockLayoutTracking();
	/// 统一停靠面板标题栏按钮与溢出箭头的可点击尺寸（Qt5/Qt6 样式差异较大）。
	void tuneDockChrome();
	void createMenus();
	void createToolBar();
	/// 工具栏只显示文字，按文字宽度定宽以去掉样式自带的按钮留白。
	void compactToolBarButtons();
	void createStatusBar();
	void createSearchPanel();
	void createFileTreePanel();
	void createHierarchyPanel();
	void createUvmPanel();
	void createOutlinePanel();
	/// 模块图筛选/布局侧栏：跟随当前激活的模块图标签页，可拖动/浮动/放左栏。
	void createDiagramDock();
	void updateDiagramDock();
	/// 大纲嵌入项目层次：在同一个 dock 内用上下 splitter 摆放，并持久化模式。
	void applyOutlineEmbedding();
	void updateOutlineHostTitle();
	void createTasksPanel();
	/// 汇总内置检查：底部「问题/日志」dock。
	void createIssuesPanel();
	/// 左栏是多个 tabified dock 的集合；切换时必须整组隐藏/恢复。
	QList<QDockWidget *> leftDocks() const;
	void rememberLeftDockLayout();
	void setLeftDocksVisible(bool visible);
	void updateLeftDockState();
	void syncLeftDockAction();
	/// 只显示底部输出坞，不切换当前页，也不中断终端。
	void showOutputDock();
	void showIssuesView();
	void showLogView();
	/// 切到输出坞的终端页；shell 未运行时按当前文件/工程目录启动。
	void showTerminalView();
	/// 从问题面板右键「在日志中定位」：切日志页、按来源筛并定位原文。
	void locateIssueInLog(const QString &origin, const QString &message);
	void initializeLintTools();
	void rebuildLintMenu();
	void updateLintButton();
	void selectLintTool(const QString &id, bool runNow);
	void runLint();
	void runBuiltinLint();
	void runExternalLint(const lint::ToolConfig &tool);
	void finishLint(const QString &toolId, const QString &toolName,
		const QVector<issues::Issue> &issues, const QString &summary,
		bool canceled, bool failed);
	void runLintCleanup();
	void finishLintCleanup(int succeeded, int failed, int skipped,
		const QString &summary, const QString &details, bool canceled);
	void openLintSettings();
	void applyLintSettings();
	QStringList lintProjectFiles(bool includeUvm) const;
	QString currentLintProjectDir() const;
	lint::ToolConfig lintToolById(const QString &id) const;
	void scheduleIssuesRefresh();
	void refreshIssues();
	void collectProjectIssues(QVector<issues::Issue> &out);
	void refreshTasks(bool rescanProject = false, bool userRequested = false);
	bool tasksPanelVisible() const;
	void showTaskLocation(const QString &file, int line);
	/// 在 globalAnchor 处弹出剪贴板历史（记录当前编辑器作为插入目标）。
	void openClipboardPopupAt(const QPoint &globalAnchor);
	/// 剪贴板弹层的锚点：当前编辑器光标下方；没有编辑器时退回工具栏按钮。
	QPoint clipboardAnchorPoint();
	void offerStartupChooser();
	void openProjectDialog();
	void newProject();
	/// 把当前临时打开的文件列表保存为 .svedit-project（预填向导）。
	void saveProjectAs();
	void recordRecentFile(const QString &path);
	/// 项目内查看过的文件（最多 8 个）与激活位置：关闭项目时保存，重开时询问恢复。
	void noteProjectFileViewed(const QString &path);
	void captureProjectFilesState();
	bool offerRestoreProjectFiles();
	void openFileListDialog();
	void openRecentProject();
	void openRecentProjectWithPath(const QString &path);
	void showAllProjectsDialog();
	void refreshProject();
	void closeProject();
	/// 关闭项目主体；切换项目时已提前保存旧项目状态，不再重复捕获。
	void closeProjectInternal(bool captureState, bool notify);
	void jumpToLocation(const QString &path, int line);
	void jumpToUvmMethod(const uvm::MethodRef &method);
	void openUvmFieldEditor(EditorView *editor, const QString &className);
	bool navigateTo(const QString &file, int line, int column, bool recordHistory);
	NavigationPoint navigationPointFor(EditorView *editor) const;
	NavigationPoint currentNavigationPoint();
	void recordCurrentLocation();
	void goBackInHistory();
	void goForwardInHistory();
	void updateHistoryActions();
	void requestDefinition();
	void requestCompletion();
	void requestSignalTrace(bool drivers);
	/// 点击驱动/负载按钮时，按当前光标位置计算追踪结果但不打开信息窗口。
	analysis::TraceResult traceAtCursor(bool drivers, bool *ok);
	/// 右键菜单按点击处符号计算，不要求主光标先移动；position <0 或 symbol 空时失败。
	analysis::TraceResult traceAtPosition(const QString &symbol, int position, bool drivers,
		bool *ok);
	/// 条件编译只读分析：项目预置宏 + 源码 `define/`undef + include 宏传播。
	hdl::PreprocessOptions conditionalOptions(const QString &file) const;
	/// 返回指定文件用于只读分析的影子文本；out 可选返回逐行状态。
	QString analysisTextForFile(const QString &text, const QString &file,
		hdl::PreprocessResult *out = nullptr) const;
	/// 当前文件的便捷入口。
	QString analysisText(const QString &text, hdl::PreprocessResult *out = nullptr);
	/// 条件编译设置变化后重建项目层次/UVM 索引。
	void rebuildProjectAnalysis();
	void populateTraceMenu(bool drivers);
	/// 显示工具栏同款位置菜单；symbol/position 为空时沿用当前光标。
	void showTracePositionMenu(bool drivers, const QString &symbol = QString(),
		int position = -1);
	/// 打开（或更新）信号路径图标签页：同时展开驱动与负载。
	/// tracedMode 有效时（focusTracedSide=true），另一侧在精简模式下默认整侧折起。
	void openSignalPathView(const QString &signal, const QString &module, const QString &file,
		int line, analysis::TraceMode tracedMode = analysis::TraceMode::Loads,
		bool focusTracedSide = false);
	std::shared_ptr<const hdl::HdlDocument> traceAnalysisDocument(const Tab &tab);
	void rememberAnalysis(EditorView *editor,
		const std::shared_ptr<const hdl::HdlDocument> &document);
	bool trimAnalysisCache();
	void clearAnalysisCache();
	QString rawFileText(const QString &file) const;
	QString traceFileText(const QString &file) const;
	void showTraceLocation(const QString &file, int line, int column);
	void requestSignalPathAtCursor();
	analysis::TraceGraph buildSignalPathGraph(const QString &signal, const QString &module,
		const QString &file, int line);
	void updateEditActions();
	QTabWidget *createEditorGroup(QWidget *host = nullptr);
	/// 创建独立窗口并搬入标签；主窗口至少保留一个标签页。
	bool detachTab(Tab *tab, const QPoint &globalPos);
	DetachedEditorWindow *windowForGroup(QTabWidget *group) const;
	PathBar *pathBarForGroup(QTabWidget *group) const;
	bool isDetachedGroup(QTabWidget *group) const;
	int mainEditorTabCount() const;
	/// 把独立窗口里的标签按原页序搬回主标签栏（窗口随后由 collapseEmptyGroups 关闭）。
	void dockTabsBack(DetachedEditorWindow *win);
	/// 独立窗口的关闭请求：按设置归位 / 关闭标签；首次询问并允许记住。
	void requestCloseDetached(DetachedEditorWindow *win);
	/// 刷新独立窗口的标题与状态行（行/列、编码、语言）。
	void refreshDetachedChrome(DetachedEditorWindow *win);
	/// 状态行/独立窗口共用的编码摘要与语言摘要。
	QString encodingSummary(DocumentService *document) const;
	QString languageSummaryForEditor(EditorView *editor) const;
	/// 独立窗口的路径栏接到主窗口同一套处理（先把它设为当前上下文）。
	void wireDetachedPathBar(DetachedEditorWindow *win);
	/// 独立窗口可用的快捷键（按窗口生效，触发主窗口同一批 QAction）。
	void installDetachedShortcuts(DetachedEditorWindow *win);
	/// 主窗口重新激活时按焦点把当前上下文切回主窗口的标签组。
	void activateMainGroupContext();
	QTabWidget *activeTabs() const;
	Tab *tabForEditor(EditorView *editor);
	Tab *tabAt(QTabWidget *group, int pageIndex);
	QVector<Tab *> tabsInGroup(QTabWidget *group) const;
	int currentGlobalIndex() const;
	void setActiveGroup(QTabWidget *group);
	void onTabChanged(QTabWidget *group, int index);
	void activateTab(int globalIndex);
	void activateTab(Tab *tab);
	void updateTabPresentation(int globalIndex);
	void updateTabPresentation(Tab &tab);
	void addTabToGroup(Tab &tab, QTabWidget *group, int position = -1);
	void removeTabFromGroup(Tab &tab);
	void moveTabToGroup(Tab *tab, QTabWidget *group, int position = -1);
	void splitTab(Tab *tab, Qt::Edge edge);
	void collapseEmptyGroups();
	void showTabContextMenu(QTabWidget *group, int pageIndex, const QPoint &globalPos);
	void closeTabsInGroup(QTabWidget *group, const QVector<int> &pageIndexes);
	void closeAllTabs();
	/// 关闭当前活动标签组内除当前页外的所有标签。
	void toggleTabPinned(Tab *tab);
	int insertionPosition(QTabWidget *group, int requested) const;
	QIcon pinnedTabIcon() const;
	void onOutlinePortActivated(const QString &name, int hintLine);
	void onOutlineSignalActivated(const QString &name, int hintLine);
	void onOutlineParameterActivated(const QString &name, int hintLine);
	void startOutlineSymbolCycle(const QString &name, int hintLine, const QString &category);
	void advanceSignalCycle();
	void resetSignalCycle(bool notify);
	void applyLanguageForTab(int index);
	/// 文本晚于标签创建落地时补一次自动识别：新标签先 applyLanguageForTab、后 setDocumentText，
	/// 首行魔数（结构体转储）必须等正文到位后才能判定；用户临时覆盖不动。
	void refreshAutoLanguage(int index);
	QString effectiveLanguageKey(int index) const;
	QString autoLanguageKey(int index) const;
	/// 按设置里的后缀映射判定某路径的语言键（悬停片段着色用，未打开的文件也能判定）。
	QString languageKeyForPath(const QString &path) const;
	/// 悬停弹窗里的代码行：与编辑器同一词法器着色；editor 为空时按 SystemVerilog 判定。
	QString highlightedHoverFragment(const QString &code, const EditorView *editor) const;
	void setTemporaryLanguage(const QString &key);
	void rebuildLanguageMenu();
	void showSearchPanel();
	void openP4Settings();
	void openUvmFieldEditorForCurrentClass();
	bool promptReadOnlyForDocument(EditorView *editor, DocumentService *document);
	void refreshReadOnlyState(DocumentService *document);
	void updatePathBar();
	void recordWorkspaceLocation(const QString &path);
	void updateWorkspaceHistoryButtons();
	/// 回收站模式下返回箭头优先回到进入回收站前的工作区。
	bool returnFromTrash();
	void navigateWorkspace(const QString &path, bool remember = true);
	void workspaceUp();
	void workspaceBack();
	void workspaceForward();
	void showFileSwitcher(const QString &path);
	void activateHierarchySegment(int index);
	void enterPathSubmodule(int index);
	void pathBarUp();
	void pathBarEnter();
	/// 路径栏「向上/进入」的旧语义（按面包屑节点跳例化行/定义行），供无信号时回退。
	void pathBarUpByNode();
	void pathBarEnterByNode();
	/// 当前文件该用哪条 HDL 层次链：先沿用已锁定且与当前文件一致的链（keepCurrent=true，
	/// 调用方保留现有 m_pathActiveIndex），其次记住的选择，最后第 0 条；
	/// candidates 为空时返回 -1。路径栏层次模式与右键「向上一级」回退共用这套选法。
	int chooseHierarchyChainIndex(const QString &path,
		const QVector<QVector<PathHierarchyNode>> &candidates, bool *keepCurrent) const;
	/// 保证 m_pathNodes 是当前文件的层次链（路径栏在「路径」模式时不维护它，
	/// 右键「向上一级」的面包屑回退据此现算一次，选法与路径栏层次模式相同）；
	/// 没有可用链时返回 false。
	bool ensurePathNodesForCurrentFile();
	void gotoDefinition(EditorView *editor, const QString &symbol, int position, bool macro);
	/// 工具栏/右键「跳转到赋值」：光标信号被赋值的位置；跨模块时先停在模块边界。
	void requestAssignment();
	void gotoAssignment(EditorView *editor, const QString &symbol, int position, bool listSites = false);
	/// 右键/路径栏「向上一级」：端口回父模块连接，内部信号回父模块例化行。
	void gotoHierarchyUp(EditorView *editor, const QString &symbol, int position);
	/// 右键/路径栏「进入子模块」：例化行进入定义，连接处进入并落到被连接端口的声明。
	void gotoHierarchyEnter(EditorView *editor, const QString &symbol, int position);
	/// 当前光标所在的跳转作用域（单元 + 原文）；没有单元时 unit 为空。
	bool jumpScopeAt(EditorView *editor, int position, analysis::JumpScope *scope) const;
	/// 跳转可见的全部单元：与追踪面板同一份 traceUnits/traceFileText/宏名展开。
	analysis::JumpWorld jumpWorld(const QString &file);
	/// 多条例化路径时按锚定路径挑选落点；未锚定且多于一处时弹选择器。
	bool chooseJumpSite(const QVector<analysis::JumpSite> &sites, const QString &file,
		analysis::JumpSite *out);
	/// 跳到落点并选中标识符；跨文件时先打开目标文件。
	QVector<analysis::JumpSite> m_driverSteps;
	QStringList m_driverLabels;
	void visitDriverStep(int index);
	void followDriver(EditorView *editor, const analysis::JumpWorld &world, const analysis::JumpScope &scope,
		const QString &symbol, int line, int column, const analysis::ConnectionContext &context);
	void jumpToSite(const analysis::JumpSite &site, EditorView *editor);
	void showSymbolTooltip(EditorView *editor, const QString &symbol, int position,
		const QPoint &globalPos, bool macro);
	/// 隐式线网的悬停详情（提示档）：说明 + 出现位置 + 修复入口（修一个 / 本文件全修 / 本文件不标记）。
	void showImplicitNetHover(EditorView *editor, const QString &name, const QPoint &globalPos);
	/// 悬停窗单例：链接处理也在这里挂一次。
	void ensureHoverTooltip();
	/// 驱动/负载纵向追踪树：按源码顺序收集并分组；rowLimit 截断时置 truncated。
	QVector<TracePopupRow> buildTracePopupRows(bool drivers, const QString &symbol,
		int position, QString *title, int rowLimit, bool *truncated);
	/// “还有更多”后按页扩量重建当前追踪树。
	void refreshTracePopupRows();
	void showNumberTooltip(EditorView *editor, const QString &token, const QPoint &globalPos);
	/// 结构体转储：悬停（pinned=false）或单击（pinned=true）数据单元/头部声明时弹释义。
	/// 解析结果按编辑器缓存，正文变化后重建；Cmd 撞数时给“指定分支映射”入口。
	struct DumpCacheEntry;
	void showDumpFieldTooltip(EditorView *editor, int bytePosition, const QPoint &globalPos,
		bool pinned);
	const DumpCacheEntry *dumpCacheFor(EditorView *editor);
	/// svedit-dump-map 链接：为当前结构体/Cmd 值选择 union 分支并持久化。
	void handleDumpMapLink(const QUrl &url);
	void promptDumpCmdBranch(const QString &structName, const QString &cmdName,
		const QString &cmdValue, const QStringList &candidates);
	hdl::SymbolLocation resolveSymbol(EditorView *editor, const QString &symbol, int position,
		bool macro);
	/// 虚拟接口句柄的类型名（可能是宏 `MY_IF）→ interface 单元副本与来源文件。
	/// 先按工程索引（含宏别名）解析，再查工程 -define，最后在当前文件里找同名 interface。
	bool interfaceUnitForType(const QString &typeText, const QString &analyzed,
		const QString &currentFile, hdl::HdlUnit *unit, QString *file) const;
	/// `dut_if.member` 的成员声明（接口端口/体内信号/例程）；解析不到返回空位置。
	hdl::SymbolLocation resolveInterfaceMember(const QString &symbol, const QString &analyzed,
		const QString &text, int line, const QString &file,
		const uvm::ReceiverExpression &receiver) const;
	/// 解析结果涉及的模块若有同名重复定义，返回披露文案；否则空。悬停与跳转共用。
	QString duplicateModuleNoteFor(const hdl::SymbolLocation &location) const;
	bool applyProject(const project::ResolvedProject &loaded, QString *error);
	void refreshOutline();
	/// Python 大纲：按行首 def/class 与缩进层级生成，不走 HDL 预处理/语义管线。
	void refreshPythonOutline(EditorView *editor, const QString &sourceKey);
	void initializeTemplateLibrary();
	void reloadTemplateLibrary(bool notify);
	void refreshTemplateWatchPaths();
	void insertTemplate(const hdl::HdlTemplate &entry);
	void insertTemplateAt(const hdl::HdlTemplate &entry, int replaceStart, int replaceEnd);
	void insertTemplateFromCompletion(const QString &templateId, int prefixStart, int prefixEnd);
	void insertCodeBlock(const QString &label, const QString &snippet);
	void generateInstantiation();
	void openSettings();
	QVector<ShortcutEntry> shortcutSpecs();
	void applySettings(const AppSettings &settings);
	void openTemplateSettings();
	void applyUiFont();
	void applyPanelFonts();
	void applySettingsToEditor(EditorView *editor);
	/// 视图菜单的代码地图切换：更新设置、所有编辑器与持久化，不重建项目。
	void applyMinimapMode(const QString &mode);
	void applyMinimapTheme(const QString &theme);
	/// 转储列号标尺起点（0/1）：写设置并同步到所有编辑器。
	void applyDumpColumnBase(int base);
	void saveSettings();
	QString textForSaving(EditorView *editor) const;
	void insertBlockAtCursor(const QString &code);
	bool confirmInsertion(const QString &title, const QString &code);
	/// 首次启用内置拼音时才加载词库（默认关闭，避免空转占几十 MB）。
	bool ensurePinyinEngineLoaded();
	void updateFileTreeOpenFiles();
	void wireInput();
	void wireSearch();
	void wireEditor(EditorView *editor, DocumentService *document);
	/// 打开拖入的本地条目：文件建标签（已打开则切换），目录设为工作目录；
	/// 非本地 URI 提示后跳过。返回是否处理了至少一项。
	bool openDroppedUrls(const QList<QUrl> &urls);

	void onFindRequested(bool backwards, bool preferSelection = false);
	void findInCurrentDocument(bool backwards, bool preferSelection);
	void findInOpenDocuments(bool backwards, bool preferSelection);
	void updateSearchSelectionAvailability();
	void onCountRequested(const SearchOptions &options);
	void onFindAllInFile(const SearchOptions &options);
	void onOpenDocumentsSearch(const SearchOptions &options);
	void onReplaceAllInFile(const SearchOptions &options, const QString &replacement);
	void onReplaceRequested(const SearchOptions &options, const QString &replacement);
	void onReplaceOpenDocuments(const SearchOptions &options, const QString &replacement);
	void onMarkAll(const SearchOptions &options, const QColor &color, bool wholeLine,
		bool clearPrevious);
	void onClearMarks();
	void onCopyMarkedText();
	void onProjectSearch(const SearchOptions &options, const QString &root);
	void onWholeProjectSearch(const SearchOptions &options, bool includeUvmLibrary);
	void onProjectReplace(const SearchOptions &options, const QString &replacement, const QString &root);
	void updateSearchProjectContext();
	QStringList projectSearchFiles(bool includeUvmLibrary) const;
	void onSearchReport(const ScanReport &report);
	/// 跨文件替换的后台扫描回报：确认后应用替换（扫描本体在 m_replaceRunner 里跑）。
	void onReplaceScanReport(const ScanReport &report);
	void onOpenMatch(const SearchMatch &match);
	QHash<QString, QString> openDocumentContents() const;

	Tab *currentTab();
	int indexOfEditor(const EditorView *editor) const;
	int indexOfDocument(const DocumentService *document) const;
	int addDocumentTab(const QString &path);
	bool closeTab(int index, bool *cancelled);
	bool saveDocumentAs(DocumentService &document, EditorView *editor);
	bool saveDocumentToPath(DocumentService &document, EditorView *editor, const QString &path);
	/// 从磁盘重新载入标签并尽量保留光标/滚动位置；refreshProjectContext 时
	/// 若该文件属于当前项目则重载项目。
	bool reloadDocumentFromDisk(int index, bool refreshProjectContext);
	/// 路径是否是当前项目的配置文件或文件列表。
	bool pathBelongsToProject(const QString &path) const;
	/// 已打开标签中与 path 指向同一文件的索引；找不到返回 -1。
	int indexOfPath(const QString &path) const;
	/// 目标路径（文件或目录子树）下存在未保存修改的打开文档数量。
	int dirtyOpenDocumentCountUnder(const QString &path, bool directory) const;
	/// 异步执行 p4 sync；进行中不重复启动，完成后刷新 P4 状态并检查外部修改。
	void startP4Sync(const QString &path, const P4Client &client, const QStringList &arguments);
	/// 主窗口前后台/最小化状态变化时启停外部修改轮询；回到前台先全量补查一轮。
	void updateExternalPollingState();
	/// 实际执行检查；allDocuments=true 时忽略批次上限（激活/恢复后的补查）。
	void runExternalCheck(bool immediate, bool prompt, bool allDocuments);
	void removeTabAt(int index);
	void updateTitle();
	void saveSession();
	void offerRecovery();
	void snapshotDirtyDocuments();
	QString newRecoveryId(const QString &filePath) const;
	/// 删除本实例为该标签写过的恢复快照（按标签的 recoveryId）；
	/// 只清理 ownerToken 属于本实例的记录，不误删其他运行实例或未确认的旧快照。
	void discardSnapshotFor(int index);

	void syncMarkdownEditor();
	QPointer<MarkdownEditor> m_markdownEditor;
	void createTiming(EditorView *rtl);
	void locateDrawingLabel(const QString &label);
	void syncMediaPreview(EditorView *editor, const QByteArray &raw);
	QAction *m_svgAction = nullptr;
	QAction *m_markdownAction = nullptr;
	QSplitter *m_editorSplit = nullptr;
	QVector<DetachedEditorWindow *> m_detachedWindows; ///< 独立编辑窗口（标签已搬出主分栏）
	QTabWidget *m_tabs = nullptr;          ///< 主标签栏
	QTabWidget *m_secondaryTabs = nullptr; ///< 第一次分栏时创建；最多两个分栏
	QTabWidget *m_activeTabs = nullptr;    ///< 最近获得焦点的标签栏
	QVector<Tab> m_tabList;   ///< 所有标签；group 记录所属标签栏
	EditorView *m_editor = nullptr; ///< 当前活动编辑器（供取证与状态栏使用）
	SignalCycle m_signalCycle;
	QTimer *m_signalCycleTimer = nullptr;

	PinyinUserStore m_pinyinUserStore;
	PinyinEngine m_engine;
	TextInputController m_input;
	bool m_engineLoadAttempted = false;
	RecoveryStore m_recovery;
	/// 本进程身份，写进快照并用于区分/清理本实例的记录。
	QString m_instanceToken;
	SessionStore m_session;
	QTimer *m_snapshotTimer = nullptr;

	QAction *m_actBuiltinPinyin = nullptr;
	QAction *m_actAddCaret = nullptr;
	QAction *m_actSingleCaret = nullptr;
	QAction *m_actColumnMode = nullptr;
	QAction *m_actAnchorOutline = nullptr;
	QAction *m_actAddFileHeader = nullptr;
	QAction *m_actToggleComment = nullptr;
	QAction *m_actCloseTab = nullptr;

	QLabel *m_labelMode = nullptr;
	QLabel *m_labelPosition = nullptr;
	QLabel *m_labelCarets = nullptr;
	QLabel *m_labelFont = nullptr;
	QLabel *m_labelNotice = nullptr;
	QToolButton *m_syntaxHintButton = nullptr;
	QToolButton *m_noticeButton = nullptr;
	QString m_noticeText;
	NotificationStore m_notifications;

	SearchPanel *m_searchPanel = nullptr;
	SearchWindow *m_searchWindow = nullptr;
	QTimer *m_searchWindowSaveTimer = nullptr;
	QMenu *m_traceDriverMenu = nullptr;
	QMenu *m_traceLoadMenu = nullptr;
	/// 右键请求在共享菜单中携带显式符号/位置；populateTraceMenu 读取一次后清空。
	bool m_refreshingTrace = false;
	void showTraceHistory();
	QString m_pendingTraceSymbol;
	int m_pendingTracePosition = -1;
	FileTreePanel *m_fileTree = nullptr;
	QDockWidget *m_fileTreeDock = nullptr;
	void createFlowWorkspace();
	void syncFlowLayout();
	QToolBar *m_flowBar = nullptr;
	QToolBar *m_flowViews = nullptr;
	void updateFlowProject();
	void updateFlowContext();
	QMenu *m_flowViewMenu = nullptr;
	QDockWidget *m_flowDock = nullptr;
	QDockWidget *m_assistantDock = nullptr;
	QLabel *m_flowContext = nullptr;
	QAction *m_flowProject = nullptr;
	QAction *m_flowTop = nullptr;
	QDockWidget *m_waveDock = nullptr;
	ProjectWaves *m_waveFiles = nullptr;
	void showProjectWaves();
	void stackWave(EditorView *editor);
	void locateWaveSignal(EditorView *wave, QString file, int line, const QString &fullName);
	void openWaveLayout(const QString &path);
	QPointer<QTabWidget> m_waveBehindOutput;
	HierarchyPanel *m_hierarchy = nullptr;
	QDockWidget *m_hierarchyDock = nullptr;
	UvmHierarchyPanel *m_uvmPanel = nullptr;
	QDockWidget *m_uvmDock = nullptr;
	OutlinePanel *m_outline = nullptr;
	QDockWidget *m_outlineDock = nullptr;
	QDockWidget *m_diagramDock = nullptr;
	QStackedWidget *m_diagramFilterStack = nullptr;
	TasksPanel *m_tasksPanel = nullptr;
	QDockWidget *m_tasksDock = nullptr;
	QTimer *m_tasksTimer = nullptr;
	IssuesPanel *m_issuesPanel = nullptr;
	LogPanel *m_logPanel = nullptr;
	TerminalPanel *m_terminalPanel = nullptr;
	QStackedWidget *m_outputStack = nullptr;
	QDockWidget *m_issuesDock = nullptr;
	QAction *m_actLeftDock = nullptr;
	QAction *m_actOutputDock = nullptr;
	QList<LeftDockGroup> m_leftDockGroupsToRestore;
	bool m_leftDocksHidden = false;
	bool m_updatingLeftDocks = false;
	QToolButton *m_lintButton = nullptr;
	QMenu *m_lintMenu = nullptr;
	QActionGroup *m_lintGroup = nullptr;
	lint::LintRunner *m_lintRunner = nullptr;
	lint::LintCleanup *m_lintCleanup = nullptr;
	QVector<lint::ToolConfig> m_lintTools;
	QString m_lintSelectedTool = QStringLiteral("builtin");
	QVector<issues::Issue> m_lintIssues;
	QHash<QString, QString> m_lintSourceTitles;
	QTimer *m_issuesTimer = nullptr;
	QFileSystemWatcher *m_templateWatcher = nullptr;
	QTimer *m_templateReloadTimer = nullptr;
	QString m_templateDirectory;
#ifdef Q_OS_MACOS
	QHash<QString, QDateTime> m_templateStamps;
#endif
	issues::IssueStore m_issueStore;
	/// 项目索引/UVM 结果不变时复用这份转换结果，避免每次打字都重建全部项目条目。
	QVector<issues::Issue> m_projectIssues;
	bool m_projectIssuesDirty = true;
	bool m_issuesDockSized = false;
	QHash<QString, QVector<tasks::TaskItem>> m_projectTaskCache;
	bool m_projectTasksReady = false;
	tasks::TaskMatcher m_taskMatcher;
	QHash<EditorView *, AnalysisCacheEntry> m_analysisCache;
	QList<EditorView *> m_analysisLru;
	QSet<QString> m_analysisIndexStaleFiles;
	QTimer *m_outlineTimer = nullptr;
	QAction *m_actGenerateInstance = nullptr;
	QAction *m_actFormat = nullptr;
	QAction *m_actTabsToSpaces = nullptr;
	QAction *m_actOpenTerminal = nullptr;
	QAction *m_actSave = nullptr;
	QAction *m_actCompare = nullptr;
	QAction *m_actCompareFolders = nullptr;
	QAction *m_actGotoLine = nullptr;
	QAction *m_actLocateFile = nullptr;
	QAction *m_actOpenInGvim = nullptr;
	QAction *m_actGvimMode = nullptr;
	QAction *m_actP4Submit = nullptr;
	QAction *m_actUndo = nullptr;
	QAction *m_actRedo = nullptr;
	QAction *m_actFind = nullptr;
	QAction *m_actReplace = nullptr;
	QAction *m_actFindNext = nullptr;
	QAction *m_actSettings = nullptr;
	QAction *m_actNew = nullptr;
	QAction *m_actOpen = nullptr;
	QAction *m_actOpenFolder = nullptr;
	QAction *m_actNewProject = nullptr;
	QAction *m_actOpenProject = nullptr;
	QAction *m_actDoubleClickDrive = nullptr;
	QAction *m_actEditProject = nullptr;
	QAction *m_actOpenFileList = nullptr;
	QAction *m_actOpenUvm = nullptr;
	QAction *m_actRefreshProject = nullptr;
	QAction *m_actCloseProject = nullptr;
	QAction *m_actSaveProjectAs = nullptr;
	/// 文件列表临时项目时状态栏右侧的「保存为项目…」提示按钮。
	QToolButton *m_saveProjectHint = nullptr;
	QAction *m_actSaveAs = nullptr;
	QAction *m_actRepairEncoding = nullptr;
	QAction *m_actQuit = nullptr;
	QAction *m_actFindPrev = nullptr;
	QAction *m_actProjectSearch = nullptr;
	QAction *m_actDefinition = nullptr;
	QAction *m_actAssignment = nullptr;
	QAction *m_actComplete = nullptr;
	QAction *m_actTraceDriver = nullptr;
	void addSignalToWave(EditorView *editor, const QString &symbol, int line);
	QPointer<EditorView> m_waveTarget;
	QAction *m_actAddToWave = nullptr;
	QAction *m_actAddToDiagram = nullptr;
	QAction *m_actTraceLoad = nullptr;
	QAction *m_actSignalPath = nullptr;
	QAction *m_actHistoryBack = nullptr;
	QAction *m_actHistoryForward = nullptr;
	QAction *m_actClipboardHistory = nullptr;
	QToolButton *m_clipboardButton = nullptr;
	std::unique_ptr<clipboard::ClipboardHistory> m_clipboardHistory;
	clipboard::ClipboardPopup *m_clipboardPopup = nullptr;
	/// 打开弹层时锁定的插入目标；弹层期间切换标签不回改它。
	QPointer<EditorView> m_clipboardTargetEditor;
	/// UVM 成员表列宽拖动时的防抖保存（拖动每像素都会发一次状态）。
	QTimer *m_uvmColumnSaveTimer = nullptr;
	QToolBar *m_toolBar = nullptr;
	QMenu *m_languageMenu = nullptr;
	QLabel *m_labelLanguage = nullptr;
	QAction *m_actP4Settings = nullptr;
	QAction *m_actFileTreeIcons = nullptr;
	QLabel *m_labelReadOnly = nullptr;
	QWidget *m_gvimBar = nullptr;
	QLabel *m_gvimModeLabel = nullptr;
	QLabel *m_gvimInfoLabel = nullptr;
	QLabel *m_gvimDetailLabel = nullptr;
	PathBar *m_pathBar = nullptr;
	QStringList m_workspaceHistory;
	int m_workspaceHistoryIndex = -1;
	bool m_workspaceHistoryNavigating = false;
	QVector<PathHierarchyNode> m_pathNodes;
	QVector<hdl::HdlInstance> m_pathSubmodules;
	int m_pathActiveIndex = -1;
	bool m_pathLocked = false;
	QVector<QVector<PathHierarchyNode>> m_pathCandidates;
	QVector<QVector<PathUvmNode>> m_uvmPathCandidates;
	QVector<PathUvmNode> m_uvmPathNodes;
	bool m_pathIsUvm = false;
	QHash<QString, QString> m_hierarchyChoiceKeys;
	QHash<QString, QPointer<diagram::ModuleDiagramWindow>> m_moduleDiagrams;
	struct DiagramTab {
		QPointer<diagram::ModuleDiagramWindow> window;
		QTabWidget *group = nullptr;
	};
	QVector<DiagramTab> m_diagramTabs;
	struct StateGraphTab {
		QPointer<diagram::StateGraphView> view;
		QTabWidget *group = nullptr;
	};
	QVector<StateGraphTab> m_stateGraphTabs;
	QPointer<diagram::StateGraphView> m_stateGraphPopup;
	QPointer<SignalPathWindow> m_signalPathWindow;
	QPointer<FolderCompare> m_folderCompare;
	QTabWidget *m_signalPathGroup = nullptr;
	diagram::ModuleDiagramWindow *diagramAt(QTabWidget *group, int pageIndex) const;
	SignalPathWindow *signalPathAt(QTabWidget *group, int pageIndex) const;
	void addSignalPathTab(SignalPathWindow *window, QTabWidget *group);
	void activateSignalPathTab(SignalPathWindow *window);
	void closeSignalPathTab(SignalPathWindow *window);
	void addDiagramTab(diagram::ModuleDiagramWindow *window, QTabWidget *group);
	void activateDiagramTab(diagram::ModuleDiagramWindow *window);
	void closeDiagramTab(diagram::ModuleDiagramWindow *window);
	diagram::StateGraphView *stateGraphAt(QTabWidget *group, int pageIndex) const;
	void addStateGraphTab(diagram::StateGraphView *view);
	void closeStateGraphTab(diagram::StateGraphView *view);
	void showStateGraph(EditorView *editor, int line, const QPoint &globalPos);
	void closeCurrentTab();
	struct PendingDiagramState {
		QSet<QString> hidden;
		QSet<QString> shownPorts;
		QSet<QString> hiddenBlocks;
	};
	QHash<QString, PendingDiagramState> m_pendingDiagramState;
	bool m_pathNavigating = false;
	QAction *m_actFontBigger = nullptr;
	QAction *m_actFontSmaller = nullptr;
	QAction *m_actSpacingMore = nullptr;
	QAction *m_actSpacingLess = nullptr;
	QVector<ShortcutEntry> m_shortcutSpecs;
	QLabel *m_labelEncoding = nullptr;

	NavigationHistory m_history;
	NavigationPoint m_lastNavigationPoint;
	bool m_historyNavigating = false;
	bool m_programmaticOpen = false;
	QTimer *m_historyTimer = nullptr;
	QTimer *m_layoutTimer = nullptr;
	bool m_layoutRestored = false;
	bool m_layoutRestoring = false;

	AppSettings m_settings;
	SettingsStore m_settingsStore;
	QFont m_systemUiFont; ///< 启动时系统 UI 字体；“界面字号”为 0 时恢复它
	QPalette m_systemUiPalette; ///< “当前（跟随系统）”主题恢复用
	SearchRunner m_searchRunner;
	/// 跨文件替换的前置扫描也走后台线程，避免大工程确认框弹出前冻住界面。
	SearchRunner m_replaceRunner;
	SearchOptions m_pendingReplaceOptions;
	QString m_pendingReplaceReplacement;
	bool m_replaceScanPending = false;
	QVector<SearchMatch> m_fileMatches;
	/// 选区范围查找的命中序号；普通查找从当前选区/光标重新定起点，不用它。
	int m_fileMatchIndex = -1;
	/// 选区查找的范围与匹配签名：命中后编辑器选区会缩小成单个命中，
	/// 必须沿用第一次的范围，否则第二次查找会变成"在命中里找命中"。
	int m_selRangeStart = -1;
	int m_selRangeEnd = -1;
	QString m_lastFindSignature;

	/// 进行中的 Perforce 同步（异步，可取消）。
	QProcess *m_p4SyncProcess = nullptr;
	QProgressDialog *m_p4SyncProgress = nullptr;
	bool m_p4SyncCanceled = false;

	/// 打开文档的外部修改监控：仅前台轮询 stat，变化后读盘比对。
	QTimer *m_externalTimer = nullptr;
	bool m_externalPolling = false;
	/// 非可见标签的轮转游标：上一轮最后检查的文档。
	DocumentService *m_externalLastChecked = nullptr;
	bool m_externalCheckBusy = false;
	/// 磁盘内容哈希；同一内容连续两轮一致才处理，避免加载正在写入的文件。
	QHash<DocumentService *, QByteArray> m_externalPending;
	/// 用户选择“保留当前内容”或重载失败时记下磁盘哈希，内容再变才再次提示。
	QHash<DocumentService *, QByteArray> m_externalDismissed;
	QSet<DocumentService *> m_externalMissingNotified;
	/// AT-18：工程搜索与取消的耗时（SVEDIT_TIMING=1 时输出）
	QElapsedTimer m_searchTimer;
	QElapsedTimer m_cancelTimer;
	bool m_searchPending = false;
	bool m_cancelPending = false;

	QVector<QAction *> m_actionsFile;
	QVector<QAction *> m_actionsProject;
	QMenu *m_recentProjectsMenu = nullptr;
	QMenu *m_recentFilesMenu = nullptr;
	QAction *m_actOutlineEmbedded = nullptr;
	QAction *m_actMinimapOff = nullptr;
	QAction *m_actMinimapRuler = nullptr;
	QAction *m_actMinimapMap = nullptr;
	QActionGroup *m_minimapGroup = nullptr;
	QSplitter *m_hierarchySplitter = nullptr;
	QWidget *m_hierarchyHost = nullptr;
	QLabel *m_outlineHostTitle = nullptr;
	HoverTooltip *m_hoverTooltip = nullptr;
	QVector<uvm::MethodRef> m_hoverMethodLinks;
	QString m_hoverDefinitionFile;
	int m_hoverDefinitionLine = -1;
	/// 结构体转储解析缓存：编辑器 → 文本 + 结构 + 自动学习的 Cmd→分支。
	struct DumpCacheEntry {
		QString text;
		dump::Structure structure;
		QMap<QString, QString> learned;
	};
	QHash<EditorView *, DumpCacheEntry> m_dumpCaches;
	/// 最近一次释义的位置：选定 Cmd→分支映射后原地刷新同一条提示。
	EditorView *m_dumpTooltipEditor = nullptr;
	int m_dumpTooltipPosition = -1;
	QPoint m_dumpTooltipGlobal;
	struct TracePopupTarget {
		QString file;
		int line = -1;
		int column = -1;
		QString symbol;
		bool retrace = false; ///< 点击后在当前位置重新扎根展开（去重行）
		QString traceSignal;
		QString traceModule;
		QString traceFile;
		int traceLine = -1;
		bool traceDrivers = true;
		QString dedupeGroup;     ///< 同模块同端口去重组
		QString occurrenceKey;   ///< 这一行的位置键（切换展开归属用）
	};
	TracePopup *m_tracePopup = nullptr;
	QVector<TracePopupTarget> m_tracePopupTargets;
	/// 去重组 → 由哪一条同模块连接负责展开（点击“切换到此处追踪”时改这里）。
	QHash<QString, QString> m_traceExpansionPreference;
	bool m_tracePopupDrivers = true;
	QString m_tracePopupSymbol;
	int m_tracePopupPosition = -1;
	int m_tracePopupLimit = 40;
	QString m_hoverHtmlCompact;
	QString m_hoverHtmlExpanded;
	QVector<QAction *> m_actionsEdit;
	QVector<QAction *> m_actionsSearch;
	QVector<QAction *> m_actionsView;
	QVector<QAction *> m_actionsHelp;

	project::ResolvedProject m_project;
	project::ProjectIndex m_projectIndex;
	uvm::UvmIndex m_uvmIndex;
	/// 后台 UVM 索引的世代号：切换/关闭项目后，旧结果按世代丢弃。
	int m_uvmBuildGeneration = 0;
	bool m_hasProject = false;
	QVector<RecentFileEntry> m_projectViewedFiles;

	bool m_sessionRestoreDone = false;
	bool m_restoringSession = false; ///< 恢复会话期间：不开项目文件恢复提示、不自动开顶层
	bool m_batchOpening = false;     ///< 批量打开文件：抑制每个标签的整窗刷新与设置落盘
	bool m_restoreOnStartup = true;
	bool m_startupChooserEnabled = true;
};

} // namespace svedit
