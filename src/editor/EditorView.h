// 编辑器视图：EditorAdapter 的第一版实现，封装 Scintilla 的 Qt 端口。
// 对外只暴露 UTF-8/字符位置语义与文本提交接口，不把控件私有接口扩散到其他模块。
#pragma once

#include "ScintillaEditBase.h"
#include "app/Theme.h"
#include "auto/VerilogAuto.h"
#include "editor/ConfigSyntax.h"
#include "editor/Minimap.h"
#include "dump/DumpStructure.h"
#include "hdl/CodeCompletion.h"
#include "hdl/HdlStructure.h"
#include "hdl/Preprocessor.h"
#include "input/TextInputController.h"
#include "issues/Issues.h"
#include "settings/AppSettings.h"
#include "project/FileList.h"
#include "search/SearchModel.h"
#include "yaml/YamlChecker.h"

#include <QColor>
#include <QElapsedTimer>
#include <functional>
#include <QHash>
#include <QPair>
#include <QPoint>
#include <QRect>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <memory>

class QContextMenuEvent;
class QFocusEvent;
class QInputMethodEvent;
class QKeyEvent;
class QMenu;
class QMouseEvent;
class QPainter;
class QTimer;
class QWheelEvent;

namespace svedit {

class CandidatePopup;
class CompletionPopup;
class DumpColumnRuler;

class EditorView : public ScintillaEditBase, public TextTarget {
	Q_OBJECT

public:
	explicit EditorView(QWidget *parent = nullptr);
	~EditorView() override;

	/** 安装 Lexilla 的 Verilog 词法器并注入关键字表；失败时回退为无着色并报告原因。 */
	bool installHdlLexer(QString *failure);

	/// 切换语言（键见 editor/Language.h）；同一语言重复调用无副作用。
	bool setLanguage(const QString &key, QString *failure = nullptr);
	QString languageKey() const { return m_languageKey; }

	void setInputController(TextInputController *controller);
	TextInputController *inputController() const { return m_input; }

	/// 内置拼音开/关：开=系统输入法让路、字母进拼音；关=键盘完全交回系统输入法。
	void setBuiltinInputEnabled(bool enabled);
	bool builtinInputEnabled() const { return m_builtinInputEnabled; }

	/// 写保护：文件只读时在第一次改动前回调解锁（p4 edit/强制可写），未解锁则不写入文档。
	void setWriteProtected(bool protect);
	bool writeProtected() const { return m_writeProtected; }
	void setWriteUnlockHandler(std::function<bool()> handler);

	void setPointSize(int points);
	int pointSize() const { return m_pointSize; }
	void setLineSpacingFactor(qreal factor);
	qreal lineSpacingFactor() const { return m_lineSpacing; }
	void setLineNumbersVisible(bool visible);
	void setHighlightCurrentLine(bool enabled);
	void setShowWhitespace(bool enabled);
	void setShowIndentGuides(bool enabled);
	/// 右侧代码地图（默认关闭）：Off / 概览标尺(C,16px) / 结构色带(B,84px)。
	/// 打开时同时扩大 Scintilla 右边距，正文不会被覆盖；控件只占视口，不压路径栏。
	void setMinimapMode(MinimapMode mode);
	MinimapMode minimapMode() const { return m_minimapMode; }
	void setMinimapTheme(const QString &key);
	QString minimapTheme() const { return m_minimapTheme; }
	/// 结构体转储列号标尺的编号起点：1（默认）或 0；右击标尺可切换。
	void setDumpColumnBase(int base);
	int dumpColumnBase() const { return m_dumpColumnBase; }
	/// 通过子模块名/端口名查询形式端口方向（input/output/inout），用于实例连接着色。
	using FormalPortDirectionResolver = std::function<QString(const QString &, const QString &)>;
	void setFormalPortDirectionResolver(FormalPortDirectionResolver resolver);
	/// 项目索引更新后重新套用端口方向颜色。
	void refreshPortHighlight();
	/// 隐式线网标记（页边竖条 + 点线下划线 + 行内提示）：数据只来自 hdl::findImplicitNets()，
	/// 与大纲「隐式」分组、模块图筛选分类同一口径。
	const QVector<hdl::HdlImplicitNet> &implicitNets() const { return m_implicitNets; }
	/// 「本文件不标记」出口：关掉后不再画竖条与点线，也不出行内提示。
	void setImplicitMarksEnabled(bool enabled);
	/// 任务标签（FIXME/TODO/自定义）的加粗高亮：设置里的标签表变化后推送。
	void setTaskTags(const QVector<TaskTag> &tags);
	bool implicitMarksEnabled() const { return m_markImplicitNets; }
	/// 改动脉条（Change History）：行号左侧细竖条标记本会话各行相对磁盘的状态。
	/// 双色口径：橙=与磁盘不同（含保存后回退旧版），绿=改过且已保存；恢复原样/未改动不显示。
	/// 基于撤销历史，重开文件即清空；启用只能在撤销历史为空时进行（Scintilla 约束），
	/// 会话中途切换设置只对当前无撤销/重做记录的文档立即生效。
	void setChangeHistoryEnabled(bool enabled);
	bool changeHistoryEnabled() const { return m_changeHistoryEnabled; }
	/// 命中某个位置（UTF-8 字节位置）上的隐式线网；未命中返回 nullptr。
	const hdl::HdlImplicitNet *implicitNetAtPosition(int position) const;
	/// 为隐式线网补 `wire <name>;` 声明：names 为空表示本文件全部修；
	/// 声明插到**引用它的那条例化语句之前**（不是连接行——连接行在端口表括号里），
	/// 缩进沿用那一行。返回实际插入的条数。
	/// 默认 1-bit（与 Verilog 隐式线网同宽）；子模块端口更宽时仍需人工补位宽。
	int declareImplicitNets(const QStringList &names = QStringList());
	/// AUTO 生成子模块时使用的项目模块解析回调。
	using AutoModuleResolver = std::function<bool(const QString &, auto_::ModuleInfo *)>;
	void setAutoModuleResolver(AutoModuleResolver resolver) { m_autoResolver = std::move(resolver); }
	/// AUTO 的项目条件编译上下文（项目 -define/-incdir）：子模块端口与被展开文件按它选分支。
	void setAutoProjectContext(const auto_::AutoProjectContext &context) { m_autoProject = context; }
	/// 当前文件路径：AUTO 读取 Local Variables 的相对库路径时需要。
	void setFilePath(const QString &path) { m_filePath = path; scheduleConfigRestyle(); }
	QString filePath() const { return m_filePath; }
	/// 右键“Verilog AUTO”：生成/刷新、删除生成内容。
	void expandVerilogAuto();
	void deleteVerilogAuto();
	void injectVerilogAuto();
	/// 右键“Verilog AUTO → 用 Emacs 生成/刷新”：用户显式选择的外部后端，不自动优先。
	void expandVerilogAutoWithEmacs();
	/// 右键/菜单“格式化文档”：按当前 Tab/缩进设置调整行首缩进。
	void formatDocument();
	/// 右键/菜单“Tab 转空格”：按当前 Tab 宽度把整篇文档的制表符展开为空格。
	void expandTabsToSpaces();
	/// 条件编译逐行状态：淡显未启用分支，并在指令行显示条件结果。
	void setConditionalLines(const QVector<hdl::ConditionalLine> &lines, bool dim, bool hints);
	/// 项目条件编译后的影子文本（与原文等长、行号一致）。MainWindow 在大纲刷新时推送；
	/// 未推送、或推送后文本又被改动时，语义分析（隐式线网、端口/类指示）退回原文。
	void setAnalysisText(const QString &text, const QByteArray *rawBytes = nullptr);
	/// 共享当前文本版本的分析结果；关闭时保持原来的逐次解析。
	void setSharedAnalysisEnabled(bool enabled) {
		if (m_sharedAnalysisEnabled == enabled)
			return;
		m_sharedAnalysisEnabled = enabled;
		clearAnalysisDocumentCache();
	}
	std::shared_ptr<const hdl::HdlDocument> analysisDocument();
	std::shared_ptr<const hdl::HdlDocument> analysisDocument(const QString &raw);
	std::shared_ptr<const hdl::HdlDocument> analysisDocument(const QByteArray &rawBytes);
	void clearAnalysisDocumentCache() {
		m_analysisDocument.reset();
		m_analysisDocumentRevision = 0;
	}
	void invalidateAnalysis();
	quint64 textRevision() const { return m_textRevision; }
	/// 项目配置里 -env 定义的变量名：用于判定 $VAR 是否未定义。
	void setProjectEnvironmentNames(const QStringList &names);
	/// Emacs AUTO 子进程继承的项目环境（已展开）；空表示不额外注入。
	void setEmacsEnvironment(const QMap<QString, QString> &env) { m_emacsEnvironment = env; }
	void setFileListContext(const project::ProjectConfig &project, bool evaluate, bool dim);
	/// 应用语法/编辑区主题；UI 调色板由主窗口统一设置。
	void setTheme(const EditorThemeColors &colors);
	void setCandidateTheme(const CandidateThemeColors &colors);

	void setUseTabs(bool useTabs);
	void setTabWidth(int width);
	void setIndentWidth(int width);

	/// 应用当前选择的字体；空家族表示随包字体，返回实际使用的家族名。
	QString applyBundledFont();
	/// 设置代码字体家族；空字符串回到随包字体，字体缺失时回退并提示。
	void setFontFamily(const QString &family, const QStringList &fallback = {});
	QString resolvedFontFamily() const;

	void setDocumentText(const QString &text);
	QByteArray documentBytes() const;
	QString documentText() const;

	// TextTarget 接口
	bool insertCommittedText(const QString &text) override;
	/// 替换 UTF-8 字节区间；用于补全里选中模板后把触发前缀一并换掉。
	bool replaceRangeWithText(int start, int end, const QString &text);
	/// 在光标处插入代码块片段并建立 Tab 停靠点；只读/编码只读时先走写保护流程。
	bool insertSnippetAtCaret(const QString &snippetTemplate);
	/// 在文件开头（脚本跳过 shebang）插入文件头，一次撤销并保留光标偏移。
	bool insertFileHeader(const QString &text);
	bool allowsLearning() const override;
	bool hasMultipleCarets() const override;
	void showNotice(const QString &message) override;

	// 供 M0 验证使用的编辑能力
	int selectionCount() const;
	bool addCaretAtNextOccurrence();
	void reduceToSingleCaret();
	/// 列编辑模式：鼠标拖拽/Shift 扩展使用 Scintilla 矩形选择；关闭后恢复流的选区。
	void setColumnSelectionMode(bool enabled);
	bool columnSelectionMode() const { return m_columnSelectionMode; }
	QRect caretRectOnScreen() const;
	QString caretLineColumnText() const;

	void toggleLineComment();
	/// 最近一次 YAML 诊断结果（供主窗口在切换标签时恢复状态栏提醒）。
	const QVector<yaml::Issue> &yamlIssues() const { return m_yamlIssues; }
	/// 本文档当前的档位问题（YAML / 未定义环境变量 / 语法 / HDL 结构 / 预处理 / 隐式线网），供汇总面板读取。
	QVector<issues::Issue> diagnosticIssues();
	/// 当前文档已接管的实时来源；空结果也要用该集合覆盖同来源的旧项目结果。
	QSet<QString> diagnosticOrigins() const;
	/// MainWindow 推送当前预处理结果；include 子文件诊断保留其真实归属文件。
	void setPreprocessDiagnostics(const QVector<hdl::PreprocessDiagnostic> &diagnostics);
	void clearPreprocessDiagnostics();
	/// 把问题面板里属于本文件的条目画成行号右侧的严重度竖条：每行一条、取最高档。
	/// implicit 来源仍由编辑器自己的隐式线网标记负责，这里会跳过；line<0 或越过文档行数也跳过。
	void setProblemIssues(const QVector<issues::Issue> &issues);
	/// 语义分析是否已按当前文本跑过；未跑过时不要用空结果覆盖项目级隐式线网。
	bool diagnosticsReady() const { return m_semanticAnalyzed; }
	/// 当前条件分支逐行状态（HDL 由预处理结果喂入，文件列表按文本自行计算）。
	QVector<hdl::ConditionalLine> conditionalLines() const { return m_conditionalLines; }

	/// 双击 begin/end 时选中配对块；position 为 UTF-8 字节位置。
	bool selectBeginEndBlockAt(int position);
	/// 当前文档行数。
	int lineCount() const;
	/// 取整行文本（不含换行符）；行号越界返回空。
	QString lineTextAt(int line) const;

	/// 悬停提示用注释：
	/// 上一行是纯注释（含紧邻的多行块注释）时返回原样文本，否则空。
	QString commentLineAbove(int line) const;
	/// 当前行 bytePosition 之后的注释段：// 与 /* */ 都收集，字符串里的不算；
	/// 未闭合的块注释会继续读后续行直到 */（最多 40 行）。
	QStringList trailingComments(int line, int bytePosition) const;

	/// 跳到 0 基行并把光标放到行首。
	void gotoLine(int line);
	/// 跳到 1 基行/列（终端路径跳转用）；越界 clamp，列按字符计。
	void gotoLineColumn(int line, int column);
	/// 将指定行滚动到编辑区垂直居中。
	void centerLine(int line);
	/// 当前光标所在的 0 基行与字节列。
	int currentLine() const;
	int currentColumn() const;
	/// 把光标放到指定 0 基行 + UTF-8 字节列（不选中）。
	void setCaretPosition(int line, int byteColumn);

	/// 主选区的 UTF-8 字节范围（Scintilla 位置语义）；无选区时 start == end。
	bool isSignalToken(int position) const;
	void selectionByteRange(int *start, int *end) const;
	/// 主选区文本；无选区时为空。
	QString selectedText() const;
	/// 在光标/选区处插入一段文本（替代选区，一步撤销）。只读文档返回 false。
	bool insertTextAtSelection(const QString &text);

	enum class GvimMode {
		Normal,
		Visual,
		VisualLine,
		VisualBlock,
		Insert,
		CommandLine,
	};
	Q_ENUM(GvimMode)

	/// GV模式：Normal/Visual/Insert/Command-line，按键由内置 vi 层解释。
	void setGvimEnabled(bool enabled);
	bool gvimEnabled() const { return m_gvimEnabled; }
	GvimMode gvimMode() const { return m_gvimMode; }
	QString gvimModeLabel() const;
	QString gvimInfoText() const;
	QString gvimDetailText() const;
	void gvimSetMessage(const QString &message);

	/// 按 UTF-8 字节位置取标识符；macro 返回前面是否紧跟反引号。
	QString symbolAt(int position, int *startPosition = nullptr, bool *macro = nullptr) const;
	/// 控件坐标转文本位置；点在文本外返回 -1。
	int positionFromPoint(const QPoint &point, bool character = false) const;
	void setDoubleClickDrive(bool enabled) { m_doubleClickDrive = enabled; m_drivePosition = -1; }
	int lineAtPosition(int position) const;

	/// F3：对光标处（或单行选区）的标识符发出跳转定义请求。
	void requestDefinitionAtCaret();
	/// 右键盘/工具栏：对光标处（或单行选区）的标识符发出驱动/负载追踪请求。
	void requestSignalTrace(bool drivers);
	/// 光标处的标识符；单行选区恰好是一个标识符时优先使用选区。
	QString symbolAtCaretOrSelection(int *position = nullptr, bool *macro = nullptr) const;

	/// Ctrl+Space：显示代码补全；entries 为当前上下文的全部候选。
	void startCompletion(const QVector<hdl::CompletionEntry> &entries);
	void hideCompletion();
	bool completionActive() const;

	/// 定位到 0 基行号 + UTF-8 字节列，并选中 length 字节。
	void selectRange(int line, int byteColumn, int byteLength);
	/// 按“从后往前”应用替换编辑（保留撤销历史，一次撤销全部还原）；返回实际应用条数。
	int applyEdits(const QVector<SearchEdit> &edits);
	/// 替换当前选区（允许空文本，用于“替换为空”）；写保护时先询问。
	bool replaceSelectionWithText(const QString &text);
	/// 标记当前文档中的命中（当前文件标记页）；返回实际标记的区间数。
	int markSearchMatches(const QVector<SearchMatch> &matches, const QColor &color,
		bool wholeLine, bool clearPrevious);
	void clearSearchMarks();
	/// 按当前标记区间拼接文本；多段之间用换行分隔。
	QString markedText() const;
	/// 以一步撤销替换全文（格式化/AUTO/生成器使用）；写保护时先询问。
	void replaceDocumentTextWithUndo(const QString &text);

signals:
	void caretPositionChanged();
	void noticeText(const QString &message);
	/// 代码地图右上角主题按钮切换（semantic / g3 / blocks），主窗口据此持久化。
	void minimapThemeChanged(const QString &key);
	void lexerInstalled(const QString &description, bool ok);
	/// 文本内容变化（供大纲等面板做防抖刷新；不携带任何内容）
	void textModified();
	/// 列编辑模式下按 ESC 退出，主窗口据此同步工具栏开关。
	void columnSelectionModeExited();
	/// GV模式状态（模式/命令/提示）变化，供主窗口状态行刷新。
	void gvimStateChanged();
	/// GV命令行请求主窗口执行文件/缓冲区命令：w、q、q!、wq、x、e、e!。
	void gvimFileCommandRequested(const QString &command);
	/// 补全里选中了模板项：主窗口按 templateId 走现有命名/展开流程，
	/// prefixStart/prefixEnd 是应被替换掉的触发前缀字节区间。
	void templateCompletionRequested(const QString &templateId, int prefixStart, int prefixEnd);
	/// YAML 编辑期诊断结果（防抖后上报；列表可能为空表示当前无问题）。
	void yamlDiagnosticsChanged(const QVector<svedit::yaml::Issue> &issues);
	/// 文档级检查结果有更新（YAML / 环境变量 / 语法 / 隐式线网），供问题面板防抖汇总。
	void diagnosticsChanged();
	/// 编辑器内完成复制/剪切（Ctrl+C/X 或右键菜单）：file/line 是选区首行（0 基）。
	void textCopied(const QString &file, int line, const QString &text);
	/// 右键菜单「剪切板历史…」：globalPos 用于把弹层放在鼠标处。
	void clipboardHistoryRequested(const QPoint &globalPos);
	/// 右键“跳转到定义”：symbol 为标识符，position 为其起始字节位置。
	void symbolDefinitionRequested(const QString &symbol, int position, bool macro);
	/// 右键“跳转到赋值”：跳到光标处信号被赋值的位置（跨模块时在边界停一次）。
	void waveSignalDropped(const QString &symbol, int line, const QPoint &globalPos);
	void signalDoubleClicked(const QString &symbol, int position, bool load);
	void signalAssignmentRequested(const QString &symbol, int position);
	/// 右键“向上一级”：端口回父模块连接，内部信号回父模块例化行。
	void hierarchyUpRequested(const QString &symbol, int position);
	/// 右键“进入子模块”：例化行进入定义，连接处进入并落到被连接端口的声明。
	void hierarchyEnterRequested(const QString &symbol, int position);
	/// 右键「跳转到分支」：跳到某个 case 分支标签（0 基行 / 字符列）。
	void caseBranchJumpRequested(int line, int column);
	/// 右键「状态跳转图…」：line 为光标所在行（0 基），globalPos 用于弹窗定位。
	void stateGraphRequested(int line, const QPoint &globalPos);
	/// 工具栏/快捷键“追踪驱动/负载”：position 为符号起始字节位置。
	void signalTraceRequested(const QString &symbol, int position, bool drivers);
	/// 右键“加入模块图”：symbol 为光标处/选中的标识符。
	void moduleDiagramRequested(const QString &symbol, int position);
	/// 右键“绘制模块图”：symbol 为光标处标识符（实例优先，回退模块定义）。
	void drawModuleDiagramRequested(const QString &symbol, int position);
	/// 右键「接线到其他模块…」：symbol 是光标处标识符（实例名 / 端口名 / 模块名）。
	void wireUpRequested(const QString &symbol, int position);
	/// 源码右键“追踪驱动/负载”：主窗口按当前工具栏模式选择弹窗或追踪面板。
	void signalTraceContextMenuRequested(const QString &symbol, int position, bool drivers);
	/// 源码右键信号/端口：主窗口按项目实例层次补充“复制信号路径”。
	void signalPathContextMenuRequested(QMenu *menu, const QString &symbol, int position);
	/// 源码右键方法名：主窗口补充父类方法跳转与重写子类列表（UVM/SV 词法索引）。
	void uvmMethodContextMenuRequested(QMenu *menu, const QString &symbol, int position);
	/// 源码右键任意位置：主窗口在 class 内补充“编辑 UVM 字段…”入口。
	void uvmFieldEditorContextMenuRequested(QMenu *menu, int position);
	/// 项目配置/.f 右键：主窗口按行内路径添加“打开引用”子菜单。
	void projectLineContextMenuRequested(QMenu *menu, const QString &filePath,
		const QString &lineText, int cursorColumn);
	/// 悬停满 1 秒：globalPos 是鼠标位置，由主窗口在主窗口下方弹提示。
	void symbolHoverRequested(const QString &symbol, int position, const QPoint &globalPos, bool macro);
	void numberHoverRequested(const QString &token, const QPoint &globalPos);
	void symbolHoverCleared();
	/// 结构体转储：悬停满 1 秒请求释义；position 为 UTF-8 字节位置。
	void dumpFieldHoverRequested(int position, const QPoint &globalPos);
	/// 结构体转储：左键单击数据单元（主窗口据此弹出可固定的释义，点同一/其它单元会替换内容）。
	void dumpFieldClicked(int position, const QPoint &globalPos);
	/// 标尺右键选定了新的列号起点（0/1），主窗口据此持久化并回灌所有编辑器。
	void dumpColumnBaseChangeRequested(int base);

protected:
	bool event(QEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;
	void paintEvent(QPaintEvent *event) override;
	void focusInEvent(QFocusEvent *event) override;
	void focusOutEvent(QFocusEvent *event) override;
	void inputMethodEvent(QInputMethodEvent *event) override;
	QVariant inputMethodQuery(Qt::InputMethodQuery query) const override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void leaveEvent(QEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;

private:
	void configureBase();
	bool ensureWritable();
	bool keyMayModify(const QKeyEvent *event) const;
	bool handleGvimKey(QKeyEvent *event);
	bool handleGvimNormalKey(QKeyEvent *event);
	bool gvVisual() const;
	void gvKey(QChar ch);
	void gvReplay(QString keys, int count);
	void gvCancel();
	void gvShowSelection();
	void gvApply(QChar op, int from, int to, GvimMode shape);
	void gvPut(int count, bool before);
	void gvSave(const QString &text, GvimMode shape);
	void gvBeginInsert(int pos);
	void gvEndInsert();
	void gvChanged();
	void gvMove(const QString &motion, int count);
	int gvWord(int pos, QChar motion, int count) const;
	int gvClass(int pos, bool big) const;
	int gvNext(int pos) const;
	int gvPrev(int pos) const;
	int gvColumn(int pos) const;
	int gvAt(int line, int column, bool materialize = false);
	int gvFirst(int line) const;
	QString gvText(int start, int end) const;
	void gvReplace(int start, int end, const QString &text);
	void gvBlock(QChar op, int first, int last, int left, int right);
	void gvIndent(int first, int last, bool right);
	void gvFold(QChar command);
	void gvAdjustPositions(int position, int length, bool inserted);
	bool handleGvimCommandKey(QKeyEvent *event);
	/// 统一切换 GV 模式：普通模式块光标，插入/命令行竖线。
	void setGvimMode(GvimMode mode);
	void updateGvimCaret();
	void gvimEnterInsert();
	void gvimEnterCommandLine(QChar prefix);
	void gvimResetPending();
	int gvimCount() const;
	void gvimDeleteLines(int firstLine, int count, bool useRegister, bool grouped);
	void gvimOpenLine(bool below);
	bool gvimMoveScreenLine(int delta, int count);
	void gvimExecuteCommandLine();
	void gvimExecuteExCommand(const QString &body);
	void gvimExecuteSearch(const QString &pattern, QChar direction);
	void gvimRepeatSearch(bool opposite);
	bool gvimReplaceInLines(const QString &pattern, const QString &replacement,
		bool global, int firstLine, int lastLine, bool ignoreCase);
	void gvimDeleteMatchingLines(const QString &pattern);
	void gvimReadFileAfterLine(const QString &path);
	bool gvimSearchSelect(const QString &pattern, bool backward, bool wrap = true);
	/// 用独立指示器高亮所有正则命中，返回命中数；:noh 或退出 GV 模式时清除。
	int gvimHighlightSearch(const QString &pattern);
	void gvimClearSearchHighlight();
	QString gvimLineText(int line) const;
	QString gvimLinesText(int firstLine, int count) const;
	int gvimLineStart(int line) const;
	int gvimLineEnd(int line) const;
	void gvimSetCaret(int position);
	bool gvimEnsureWritable();
	void updateGvimInputMethod();
	void updateLineNumberMargin();
	bool insertAutoIndentedNewline();
	/// 行首是 end 系关键字时，Tab 把当前行对齐到匹配起始行的缩进，不插入新行。
	bool alignClosingLineOnTab();
	/// 结束关键字行向回配对同族起始关键字，返回起始行缩进；失败返回 false。
	bool matchingOpenerIndent(int caretLine, const QString &closerToken, QString *indent);
	QString indentationUnit() const;
	void applyFontToStyles();
	void applyTheme();
	/// 按设置与撤销栈状态启用/停用改动脉条并管理其页边列宽度。
	void applyChangeHistory();
	/// 21 号（退回载入时内容）只在文件脏时显示为回退蓝条；干净时不可见。
	void updateRevertedOriginMarker();
	void syncPopup();
	void cancelPreeditForEdit();
	bool preeditPositionIsCurrent() const;
	int lineNumberMarginWidth() const;
	/// 来自 ScintillaEditBase::updateUi 信号（无需修改上游即可拿到 UI 更新通知）。
	void handleUpdateUi(Scintilla::Update updated);
	void schedulePortHighlight();
	void applyMinimapMode();
	void updateMinimapGeometry();
	void updateMinimapViewport();
	void scheduleMinimapRebuild(int delayMs = 180);
	void rebuildMinimapData();
	void refreshMinimapMarks();
	void scrollToMinimapLine(int line);
	void updateConditionalOverlay();
	void paintConditionalOverlay(QPainter &painter);
	void highlightDeclaredNames(const QByteArray *rawBytes = nullptr);
	void clearHover();
	QString resolveFamily(const QString &preferred) const;
	QString symbolAtPoint(const QPoint &point, int *startPosition = nullptr, bool *macro = nullptr) const;
	QString numberAtPoint(const QPoint &point) const;
	void refreshCompletionFilter();
	void commitCompletion(int index);
	void placeCompletion();
	/// 代码块片段：展开模板建立 Tab 停靠点；同名占位符联动编辑，Tab/Shift+Tab
	/// 按唯一名字跳转，Esc 退出。
	void applySnippet(const QString &snippetTemplate, int prefixStart, int caretPos);
	void gotoSnippetStop(int delta);
	void endSnippet();
	bool snippetActive() const { return m_snippetStop >= 0; }
	/// 选中当前停靠点的全部同名占位符；只有一处时不进入多选区。
	void selectSnippetStop(int orderIndex);
	/// 用户编辑后平移/伸缩所有停靠点；编辑落在当前联动组之外时退出片段模式。
	void handleSnippetModification(Scintilla::ModificationFlags type, int position, int length);
	void scheduleOccurrenceHighlight();
	void applyColumnSelectionMode();
	void highlightSelectedOccurrences();
	void clearOccurrenceHighlight();
	void refreshPinnedSignals();
	void pinSignal(const QByteArray &word, int shade);
	QHash<QByteArray, int> m_pinnedSignals;
	bool m_pinsDirty = false;
	/// YAML 编辑期诊断：防抖触发与执行；切换语言时清理指示器与上报状态。
	void scheduleYamlDiagnostics();
	void runYamlDiagnostics();
	void clearYamlDiagnostics();
	/// 项目配置 / 文件列表由 SVEdit 自行着色：防抖触发与全量重绘样式。
	void scheduleConfigRestyle();
	void restyleConfig();
	/// 仿真/工具日志同样由 SVEdit 分段上色（log::highlight）。
	void restyleLog();
	/// 结构体转储：头部注释 + 数据列分段上色（dump::highlight）。
	void restyleDump();
	/// 转储列号标尺：语言开关、主题/字体、滚动/光标变化时刷新顶部窄条。
	void setDumpRulerActive(bool active);
	void applyDumpRulerMargin();
	void updateDumpRulerGeometry();
	void updateDumpRulerAppearance();
	void refreshDumpRuler();
	/// 未定义环境变量：已知集合、命中区间索引、悬停提示与右键插入 -env 定义。
	QSet<QString> knownEnvironmentNames() const;
	int configMarkAt(int position) const;
	void updateConfigTip(const QPoint &viewPos);
	void hideConfigTip();
	void insertEnvDefinition(const QString &name);
	void applyConfigConditionals(const QString &text, bool fileList);
	void applyConfigLineNotes();

	TextInputController *m_input = nullptr;
	CandidatePopup *m_popup = nullptr;
	bool m_insertingCommitted = false;
	bool m_preeditPositionValid = false;
	sptr_t m_preeditCaret = 0;
	sptr_t m_preeditAnchor = 0;
	CompletionPopup *m_completion = nullptr;
	QVector<hdl::CompletionEntry> m_completionEntries;
	int m_completionPrefixStart = -1;
	/// 片段占位符：start/length 是展开后文档里的 UTF-8 字节范围，name 是 ${name} 的联动键。
	struct SnippetStop {
		int start = 0;
		int length = 0;
		QString name;
	};
	/// 所有占位符，按文档顺序；同名项共享一次 Tab 访问与编辑。
	QVector<SnippetStop> m_snippetStops;
	/// 当前片段里每个唯一名字首次出现的位置，m_snippetStop 是它的下标。
	QVector<int> m_snippetStopOrder;
	int m_snippetStop = -1;
	/// 当前停靠点是否建立了多选区；退出时只收拢到主选区，保留原有单选区行为。
	bool m_snippetMultiSelection = false;
	bool m_builtinInputEnabled = false;
	bool m_writeProtected = false;
	std::function<bool()> m_writeUnlock;
	bool m_lexerInstalled = false;
	QString m_languageKey = QStringLiteral("systemverilog");
	bool m_useTabs = false;
	QString m_filePath;
	AutoModuleResolver m_autoResolver;
	auto_::AutoProjectContext m_autoProject;
	QMap<QString, QString> m_emacsEnvironment;
	bool m_lineNumbersVisible = true;
	bool m_highlightCurrentLine = true;
	QVector<QPair<int, int>> m_searchMarks;

	bool m_showWhitespace = false;
	bool m_showIndentGuides = true;
	int m_pointSize = 12;
	int m_indentWidth = 4;
	int m_tabWidth = 4;
	/// AT-18 编辑响应测量（SVEDIT_TIMING=1）：按键到下一次绘制的耗时
	bool m_timingEnabled = false;
	QElapsedTimer m_keyTimer;
	bool m_keyPending = false;
	QVector<qint64> m_keyLatencyUs;
	QVector<qint64> m_candLatencyUs;
	bool m_candPending = false;
	QElapsedTimer m_candTimer;
	void dumpKeyLatency(const char *reason);
	qreal m_lineSpacing = 1.25;
	QString m_resolvedFamily;
	QString m_fontFamily;
	QStringList m_fontFallback;
	bool m_columnSelectionMode = false;
	bool m_gvimEnabled = false;
	GvimMode m_gvimMode = GvimMode::Normal;
	QString m_gvimPending;
	QString m_gvimCountText;
	struct GvRegister {
		QString text;
		GvimMode shape = GvimMode::Visual;
	};
	struct GvState {
		int anchor = 0, cursor = 0, desiredColumn = -1;
		bool toEnd = false;
		QChar op, reg, recording, lastMacro, find, target;
		int multiplier = 1;
		QHash<QChar, GvRegister> registers;
		QHash<QChar, int> marks;
		QHash<QChar, QString> macros;
		QString keys, repeat;
		bool replaying = false, inserting = false;
		int insertAt = 0, insertLength = 0;
		int blockLast = -1, blockColumn = 0;
		bool blockAppend = false;
		int rangeFirst = -1, rangeLast = -1;
	} m_gv;
	QString m_gvimCommand;
	QChar m_gvimCommandPrefix = QLatin1Char(':');
	QString m_gvimMessage;
	QString m_gvimSearchPattern;
	bool m_gvimSearchBackward = false;
	QVector<QPair<int, int>> m_gvimSearchMarks;
	QStringList m_gvimHistory;
	int m_gvimHistoryIndex = -1;
	EditorThemeColors m_theme;
	FormalPortDirectionResolver m_formalPortDirectionResolver;
	QVector<hdl::ConditionalLine> m_conditionalLines;
	bool m_dimConditional = false;
	bool m_showConditionalHints = false;
	QWidget *m_conditionalOverlay = nullptr;
	MinimapWidget *m_minimap = nullptr;
	MinimapMode m_minimapMode = MinimapMode::Off;
	QString m_minimapTheme = QStringLiteral("semantic");
	QTimer *m_minimapTimer = nullptr;
	QColor m_searchMarkColor;
	QVector<hdl::HdlImplicitNet> m_implicitNets;
	bool m_markImplicitNets = true;
	QVector<issues::Issue> m_syntaxIssues;
	QVector<issues::Issue> m_charsetIssues;
	QVector<issues::Issue> m_hdlIssues;
	QVector<issues::Issue> m_pendingHdlIssues;
	QVector<issues::Issue> m_preprocessIssues;
	quint64 m_pendingHdlRevision = 0;
	bool m_semanticAnalyzed = false;
	bool m_changeHistoryEnabled = true;
	/// 分析用影子文本与文本版本号：只有与当前文本同版本时才能拿来算行列偏移。
	QString m_analysisText;
	bool m_hasAnalysisText = false;
	quint64 m_textRevision = 0;
	quint64 m_analysisRevision = 0;
	bool m_sharedAnalysisEnabled = false;
	std::shared_ptr<const hdl::HdlDocument> m_analysisDocument;
	quint64 m_analysisDocumentRevision = 0;
	/// 语义分析（隐式线网、端口/类指示）实际使用的文本：影子新鲜时用影子，否则退回原文。
	QString effectiveAnalysisText(const QString &raw) const;
	void clearHdlDiagnostics();
	QVector<TaskTag> m_taskTags;
	QTimer *m_portTimer = nullptr;
	QTimer *m_structureIssueTimer = nullptr;
	QTimer *m_occurrenceTimer = nullptr;
	QTimer *m_yamlTimer = nullptr;
	QTimer *m_configTimer = nullptr;
	bool m_configStyled = false;
	bool m_logStyled = false;
	bool m_dumpStyled = false;
	dump::Structure m_dumpStructure;
	DumpColumnRuler *m_dumpRuler = nullptr;
	int m_dumpRulerHeight = 0;
	bool m_dumpRulerActive = false;
	int m_dumpColumnBase = 1;
	QSet<QString> m_projectEnvNames;
	project::ProjectConfig m_fileListProject;
	bool m_fileListEvaluate = true;
	bool m_fileListDim = true;
	struct LineNote {
		int line = 0;
		QString text;
	};
	QVector<LineNote> m_lineNotes;
	/// 当前文档里未定义的环境变量引用（UTF-8 字节区间），供波浪线、悬停与右键修复使用。
	struct VariableMark {
		int start = 0;
		int length = 0;
		QString name;
	};
	QVector<VariableMark> m_variableMarks;
	QTimer *m_configTipTimer = nullptr;
	QString m_configTipText;
	QPoint m_configTipGlobal;
	bool m_configTipShown = false;
	QVector<yaml::Issue> m_yamlIssues;
	/// 问题面板驱动的页边竖条：行号 -> 该行最高严重度。
	QHash<int, issues::Severity> m_problemSeverityByLine;
	/// 已实际画出的 marker：行号 -> marker 号；内容不变时不重复删加，避免每次高亮闪烁。
	QHash<int, int> m_marginBarMarkers;
	void refreshMarginBars();
	QTimer *m_hoverTimer = nullptr;
	QString m_hoverSymbol;
	QString m_hoverNumber;
	int m_hoverPosition = -1;
	int m_hoverDumpPosition = -1;
	/// 结构体转储的按下位置：拖拽选择后的释放不应弹“固定释义”。
	QPoint m_dumpPressPos;
	bool m_dumpPressPending = false;
	QPoint m_hoverGlobalPos;
	bool m_hoverMacro = false;
	bool m_doubleClickDrive = false;
	int m_drivePosition = -1;
	QPoint m_drivePoint;
	QPoint m_wavePress;
	int m_wavePosition = -1;
	bool m_waveDragging = false;
	void cancelWaveDrag();
	bool m_driveLoad = false;
	int m_blockSelectStart = -1;
	int m_blockSelectEnd = -1;
};

} // namespace svedit
