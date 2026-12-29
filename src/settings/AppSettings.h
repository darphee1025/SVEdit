// 应用设置（R16）：字体/字号/行距、缩进、显示选项、输入模式偏好与常用快捷键。
// 持久化为 JSON；读取时做范围校验，损坏或越界一律回落到安全默认值，不静默接受。
#pragma once

#include "lint/LintTool.h"
#include "project/ProjectHistory.h"
#include "settings/RecentFiles.h"

#include <QMap>
#include <QString>
#include <QVector>

namespace svedit {

/// 一个 Perforce 工作区映射：路径前缀（最长匹配）对应一个 client。
struct P4Client {
	QString pathPrefix; ///< 绝对路径或 ~ 开头；空 = 兜底匹配所有路径
	QString client;     ///< P4CLIENT
	QString port;       ///< P4PORT，可空=沿用环境
	QString user;       ///< P4USER，可空=沿用环境

	bool operator==(const P4Client &other) const {
		return pathPrefix == other.pathPrefix && client == other.client
			&& port == other.port && user == other.user;
	}
};

enum class TaskPriority {
	High = 0,
	Medium = 1,
	Low = 2,
};

struct TaskTag {
	QString name;
	TaskPriority priority = TaskPriority::Medium;

	bool operator==(const TaskTag &other) const {
		return name == other.name && priority == other.priority;
	}
};

/// 默认任务标签：FIXME 高、TODO 中、INFO/MARK 低。
QVector<TaskTag> defaultTaskTags();
QString taskPriorityKey(TaskPriority priority);
QString taskPriorityTitle(TaskPriority priority);

/// 目录书签：文件树的书签芯片条与「书签 ▾」菜单共用这一份数据，顺序即显示顺序。
/// path 存 canonical 绝对路径（保存时展开 `~`、去掉相对成分），
/// name 默认取文件夹名，重名时由界面层加限定（如 `rtl (chipA)`）。
struct DirectoryBookmark {
	QString name;
	QString path;

	bool operator==(const DirectoryBookmark &other) const {
		return name == other.name && path == other.path;
	}
};

/// 关闭项目时保存的“最近查看文件”与激活文件的显示位置。
struct ProjectFilesState {
	QString projectPath;            ///< 项目文件（.svedit-project 或 .f）的规范路径
	QVector<RecentFileEntry> files; ///< 最近查看，最新在前，最多 8 条
	QString activeFile;             ///< 关闭时激活的文件
	int activeCaret = 0;            ///< 激活文件的光标字节位置
	int activeScrollLine = 0;       ///< 激活文件的顶行，用于恢复滚动位置
	qint64 savedMs = 0;
	/// 关闭项目时层次面板聚焦的模块名；空表示未聚焦（显示完整层次）。
	QString hierarchyFocusModule;
	/// 关闭项目时层次面板是否在「文件」视图。
	bool hierarchyFilesMode = false;
	/// 问题面板的筛选条件：按项目记忆，切换项目不串状态。
	bool issueProjectScope = true;
	QString issueSource; ///< 空 = 全部内置来源
	int issueSeverity = 0; ///< 0 全部 / 1 仅错误 / 2 警告及以上 / 3 提示及以上
	int issueGroup = 0; ///< 0 按文件 / 1 按来源
	QString issueText;

	bool operator==(const ProjectFilesState &other) const {
		return projectPath == other.projectPath && files == other.files
			&& activeFile == other.activeFile && activeCaret == other.activeCaret
			&& activeScrollLine == other.activeScrollLine && savedMs == other.savedMs
			&& hierarchyFocusModule == other.hierarchyFocusModule
			&& hierarchyFilesMode == other.hierarchyFilesMode
			&& issueProjectScope == other.issueProjectScope
			&& issueSource == other.issueSource && issueSeverity == other.issueSeverity
			&& issueGroup == other.issueGroup && issueText == other.issueText;
	}
};

// 未指定的语言和字号沿用该区域原有设置，避免升级时固化机器上的字体。
struct FontChoice {
	QString latin;
	QString chinese;
	int size = 0;
	bool operator==(const FontChoice &other) const {
		return latin == other.latin && chinese == other.chinese && size == other.size;
	}
	bool empty() const { return latin.isEmpty() && chinese.isEmpty() && !size; }
};

struct AppSettings {
	QMap<QString, FontChoice> fonts;
	bool useWorkbookFonts = false;
	QString fontFamily; ///< 空 = 随包霞鹜文楷等宽
	QString workspaceRoot; ///< 上次打开的工作目录（不存在时忽略）
	QMap<QString, bool> doubleClickDriveOverrides; ///< 项目规范路径 → 本机双击追踪偏好
	QString projectFile; ///< 上次打开的 .svedit-project 或 .f（不存在时忽略）
	/// 文件树工作区前进/后退历史保留条数（默认 50）。
	int fileTreeHistoryLimit = 50;
	/// 文件树使用图标网格视图（false=列表/树视图）。
	bool fileTreeIconMode = false;
	/// 目录书签，按显示顺序保存，最多 24 条（超出由界面层截断）。
	QVector<DirectoryBookmark> directoryBookmarks;
	/// 书签芯片条的用户偏好：true = 想显示。没有书签时界面仍会强制隐藏，
	/// 所以「偏好」与「当前可见」是两回事，这里只持久化偏好。
	bool fileTreeBookmarkStripPreferred = true;
	/// 芯片条行数上限；实际行数 = min(该值, 装完所有书签所需行数)，取值 1–5。
	int fileTreeBookmarkStripRows = 1;
	/// 文件树列表视图隐藏的列（`size` / `modified`；名称列不可隐藏）。
	QStringList fileTreeHiddenColumns;
	/// 问题面板表头隐藏的列（`source` / `location`；问题列不可隐藏）。
	QStringList issueHiddenColumns;
	/// UVM 成员表三列宽度（名称/类别/类型）；空 = 用默认宽度。
	QList<int> uvmMemberColumnWidths;
	/// UVM 成员表隐藏的列（`kind` / `type`；名称列不可隐藏）。
	QStringList uvmMemberHiddenColumns;
	/// 最近成功打开的项目；按 lastOpenedMs 降序，最多 50 条。
	QVector<ProjectHistoryEntry> recentProjects;
	/// 最近打开的文件；供启动选择窗口与文件菜单使用，最多 20 条。
	QVector<RecentFileEntry> recentFiles;
	/// 关闭项目时保存的“最近查看文件”；重新打开该项目时询问是否恢复，最多保留 20 个项目。
	QVector<ProjectFilesState> projectFiles;
	bool autoCheckUpdates = false;
	QString theme = QStringLiteral("sepia"); ///< light/system/dark/sepia/green/one-dark/...
	QString candidateTheme = QStringLiteral("glass"); ///< glass/paper/bean/sand/mist/qingfeng
	/// base64(QMainWindow::saveState())：停靠面板位置/大小/显隐与工具栏状态。
	QString windowState;
	bool layoutHasFlowBar = false; ///< 旧版窗口布局没有设计工具栏，恢复后再安装。
	/// base64(QMainWindow::saveGeometry())：主窗口几何；空表示使用默认。
	QString windowGeometry;
	/// base64(QWidget::saveGeometry())：浮动搜索窗几何；空表示按屏幕自适应。
	QString searchWindowGeometry;
	/// 查找框 / 替换框的历史记录（最新在前，最多 20 条）。
	QStringList searchHistory;
	QStringList replaceHistory;
	int pointSize = 12; ///< 代码区字号
	int uiPointSize = 12; ///< 菜单/对话框/导航等 UI 字号；默认 12pt，0 = 跟随系统
	int panelPointSize = 12; ///< 文件树/项目层次等停靠面板内容字号
	/// 大纲信号循环导航的超时秒数；0 = 不自动重置。
	int signalCycleTimeoutSeconds = 8;
	/// 通知历史最多保留条数与天数（默认 36 条 / 3 天）。
	int notificationMaxCount = 36;
	int notificationMaxAgeDays = 3;
	qreal lineSpacing = 1.25;
	bool useTabs = false;
	/// none / save / realtime：Tab 转空格策略。
	QString tabConversion = QStringLiteral("none");
	int tabWidth = 4;
	int indentWidth = 4;
	/// 关闭独立编辑窗口时：ask=每次询问 / dock=归位到主窗口 / close=关闭其中的标签。
	QString detachedCloseBehavior = QStringLiteral("ask");
	bool showLineNumbers = true;
	bool highlightCurrentLine = true;
	bool showWhitespace = false;
	bool showIndentGuides = true;
	/// 右侧代码地图：off（默认）/ ruler（C 概览标尺）/ map（B 结构色带）。
	QString minimapMode = QStringLiteral("off");
	/// 代码地图 B 档的主题：semantic（现有语义横条，默认）/ g3（保比例方块）/ blocks（折叠方块）。
	QString minimapTheme = QStringLiteral("semantic");
	bool builtinPinyin = false;
	bool pinyinLearning = true; ///< 仅本地学习；关闭后保留已有用户词
	bool pinyinFuzzy = false; ///< 可选模糊音（z/zh、c/ch、s/sh、n/l），默认关闭
	/// 位置弹窗布局：submenu=横向子菜单；tree=纵向追踪树（默认）。
	QString tracePopupLayout = QStringLiteral("tree");
	/// 模块图布局方案：fast（快速，默认）/ simple（简修）/ refine（深修）/ grid（网格）。
	QString diagramScheme = QStringLiteral("fast");
	/// 模块图标题画在块内（true）或块外（false，沿用 diagramTitlePosition）。
	bool diagramTitleInside = false;
	/// 模块图自适应高度：按面端口数加高/缩矮并收口 14px 方块中心距（仅 ELK 方案）。
	bool diagramAdaptiveHeight = false;
	/// 布局选项是否记忆为默认（新打开的模块图沿用）。
	bool diagramRememberOptions = true;
	/// 模块块体填充：theme=随主题（默认）/ elegant=优雅紫 / custom=自定义。
	QString diagramBlockFill = QStringLiteral("theme");
	QString diagramBlockFillCustom = QStringLiteral("#d9d6f6");
	/// 顶层 IO 总线/线条颜色；空字符串表示沿用当前默认（输入 #3b82d0 / 输出 #3fa455）。
	QString diagramInputBusColor;
	QString diagramInputLineColor;
	QString diagramOutputBusColor;
	QString diagramOutputLineColor;
	/// ELK 目标风格标题位置：top（默认，块上方）/ bottom（块下方）。
	QString diagramTitlePosition = QStringLiteral("top");
	/// 纵向追踪树的步骤编号：global=全局 1,2,3；hierarchical=层级 1,1.1,2。
	QString traceNumbering = QStringLiteral("global");
	/// 纵向追踪树初始展开：false=只展开根层（默认），true=展开全部。
	bool traceTreeExpandAll = false;
	/// 纵向追踪树未固定时的默认宽度（像素）；旧版固定 640，默认加宽 35%。
	int tracePopupWidth = 864;
	/// 文件列表按项目/文件列表宏选择 #ifdef 等条件分支，独立于 HDL 条件编译。
	bool fileListConditionals = true;
	/// 只读分析按项目/源码宏评估 `ifdef 等条件编译。
	bool conditionalCompilation = true;
	/// 解析加速：项目索引的文档结构按文件并行（预处理按 .f 顺序串行以传播跨文件宏）、UVM 索引后台构建；
	/// 关闭则逐文件串行且阻塞。
	bool fastProjectAnalysis = true;
	/// UVM 复用项目索引的预处理影子（省一遍预处理；UVM 诊断不再重复预处理告警）。
	bool reusePreprocessShadow = true;
	/// 实验：共享当前文本的分析结果、缓存近期查看文件并让项目任务按需扫描。
	bool sharedAnalysisCache = false;
	/// 在编辑器中淡显未启用分支并标注条件结果。
	bool dimInactiveBranches = true;
	/// 改动脉条：行号左侧细竖条标记各行相对磁盘的修改状态（橙=未存/回退，绿=已存）。
	bool changeHistoryMargin = true;
	/// 大纲嵌入项目层次下半部分（单窗口上下分栏）；默认关闭，保持独立大纲标签页。
	bool outlineEmbeddedInHierarchy = false;
	QVector<P4Client> p4Clients;
	bool p4ShowBadges = true;

	/// 外部工具路径；空 = 自动查找。对应环境变量优先于这里的值。
	QString externalGvim;
	QString externalTerminal;
	/// 内嵌终端用的 shell；空 = 登录 shell（$SHELL）。
	QString terminalShell;
	/// 终端打开方式："embedded"（输出坞终端页，默认）或 "external"（独立终端窗口）。
	QString terminalOpenMode = QStringLiteral("embedded");
	/// 内嵌终端后端："ghostty"（libghostty-vt 完整终端，默认）或 "line"（行式）。
	QString terminalBackend = QStringLiteral("ghostty");
	/// 终端多会话在输出坞工具栏的显示方式：dropdown（单个“当前会话”下拉）/ capsules（会话胶囊）。
	QString terminalTabsMode = QStringLiteral("dropdown");
	/// 打开项目时询问恢复的最近文件数（0–20；0 = 不恢复）。
	int projectRestoreFileLimit = 8;
	/// 会话标签是否跟随程序设置的标题（OSC 0/2）；关闭后只显示“目录 · shell”。默认开。
	/// 内嵌终端字体家族：空 = 跟随系统等宽；"svedit-bundled-mono" = 随包霞鹜文楷等宽（默认）。
	QString terminalFontFamily = QStringLiteral("svedit-bundled-mono");
	/// 内嵌终端字号（磅）：0 = 跟随界面默认；否则 8..32。默认 13。
	int terminalFontSize = 13;
	/// 日志页 ⚙ 偏好：自动滚动 / 同源追加 / 问题高亮底色（mint/lime/amber/magenta/violet）。
	bool logAutoScroll = true;
	bool logAppendSameSource = false;
	QString logHighlightColor = QStringLiteral("mint");
	QString p4Program;
	/// 找不到 gvim 时是否用终端 nvim/vim 打开。
	bool fallbackToTerminalVim = true;

	/// Lint 外部工具配置（内置 Lint 不在此列表）；顺序即菜单顺序。
	QVector<lint::ToolConfig> lintTools;
	/// 当前选中的 Lint 工具 id；"builtin" 表示内置 Lint。
	QString lintSelectedTool = QStringLiteral("builtin");
	/// 已经做过一次自动发现（无论是否找到工具）；用户删掉预设后不会每次启动重新加回。
	bool lintAutoDiscoveryDone = false;

	/// Ctrl+Space 中用户模板/片段与内置项同名时，隐藏内置项（用户项始终排在前面）。
	bool hideBuiltinTemplatesOnDuplicate = false;

	QVector<TaskTag> taskTags = defaultTaskTags();

	/// 后缀（含点，小写）-> 语言键；空表示使用内置映射。
	QMap<QString, QString> languageSuffixes;

	/// 结构体转储的 union 分支映射：键 "结构体名|Cmd 值" → 分支名。
	/// 由用户在撞数提示里显式指定，优先于按叶子数/位宽的自动判定。
	QMap<QString, QString> dumpCmdBranchMap;

	/// 结构体转储列号标尺的起始编号：1（默认）或 0；在标尺上右键切换。
	int dumpColumnBase = 1;

	/// 动作 id -> 快捷键（空字符串表示使用默认）
	QMap<QString, QString> shortcuts;

	bool operator==(const AppSettings &other) const;
	bool operator!=(const AppSettings &other) const { return !(*this == other); }
};

class SettingsStore {
public:
	explicit SettingsStore(QString path = QString());

	QString path() const { return m_path; }

	/// 文件不存在或损坏时返回默认值，并通过 error 说明（损坏不会被当成"用户选了默认"）。
	AppSettings load(QString *error = nullptr) const;
	bool save(const AppSettings &settings, QString *error = nullptr) const;

	/// 范围校验：字号 6–48、行距 0.8–3.0、缩进/Tab 宽度 1–16。
	static AppSettings sanitized(AppSettings settings);

	/// $SVEDIT_STATE_DIR/settings.json；未设置时为 ~/.config/svedit/settings.json。
	static QString defaultPath();

private:
	QString m_path;
};

} // namespace svedit
