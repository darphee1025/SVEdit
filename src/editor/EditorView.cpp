#include <QApplication>
#include <QClipboard>
#include "editor/EditorView.h"
#include "editor/NumberLiteral.h"
#include "editor/SnippetHighlight.h"
#include "format/VerilogFormatter.h"
#include "format/YamlFormatter.h"
#include "editor/TextTransform.h"

#include "auto/EmacsAuto.h"
#include "compat/QtCompat.h"
#include "dump/DumpStructure.h"
#include "editor/DumpColumnRuler.h"
#include "editor/CompletionPopup.h"
#include "editor/ConfigSyntax.h"
#include "editor/Language.h"
#include "hdl/CaseGraph.h"
#include "hdl/HdlStructure.h"
#include "hdl/SystemRoutines.h"
#include "log/LogSyntax.h"
#include "tasks/TaskScanner.h"
#include "python/PythonKeywordSets.h"
#include "yaml/YamlChecker.h"

#include <QByteArray>
#include <QSet>
#include <QTimer>
#include "hdl/HdlKeywordSets.h"
#include "input/CandidatePopup.h"
#include "input/ImeRouting.h"
#include "lint/BuiltinLint.h"
#include "resources/BundledFont.h"
#include "resources/SystemFonts.h"

#include <QAction>
#include <QByteArray>
#include <QColor>
#include <QContextMenuEvent>
#include <QDir>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QFile>
#include <QFileInfo>
#include <QFocusEvent>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHash>
#include <QInputMethod>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QFontMetrics>
#include <QPoint>
#include <QPointer>
#include <QProgressDialog>
#include <QPaintEvent>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QTimer>
#include <QRect>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollBar>
#include <QToolTip>
#include <QWheelEvent>
#include <QWidget>
#include <QWidgetAction>

#include <Scintilla.h>
#include <SciLexer.h>
#include <ILexer.h>
#include <Lexilla.h>

#include <QScopedValueRollback>

#include <algorithm>
#include <climits>
#include <cctype>
#include <functional>
#include <cstdio>
#include <cmath>
#include <vector>

namespace svedit {

namespace {

bool issueListsEqual(const QVector<issues::Issue> &a, const QVector<issues::Issue> &b) {
	if (a.size() != b.size())
		return false;
	for (int i = 0; i < a.size(); ++i) {
		const issues::Issue &left = a.at(i);
		const issues::Issue &right = b.at(i);
		if (left.file != right.file || left.line != right.line || left.column != right.column
			|| left.severity != right.severity || left.origin != right.origin
			|| left.message != right.message || left.code != right.code)
			return false;
	}
	return true;
}

class ConditionalOverlayWidget : public QWidget {
public:
	explicit ConditionalOverlayWidget(QWidget *parent) : QWidget(parent) {
		setAttribute(Qt::WA_TransparentForMouseEvents);
		setAttribute(Qt::WA_NoSystemBackground);
		setAutoFillBackground(false);
		setFocusPolicy(Qt::NoFocus);
	}
	std::function<void(QPainter &)> paintCallback;

protected:
	void paintEvent(QPaintEvent *) override {
		if (!paintCallback)
			return;
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		paintCallback(painter);
	}
};

// 页边列布局（显示顺序 = 编号顺序，最左为 0）：0=改动脉条、1=行号、2=隐式线网、3=折叠。
// 改动脉条（Change History）放最左是用户要求：行号右侧已有隐式线网等标记，混排凌乱。
constexpr int kMarginChangeHistory = 0;
constexpr int kChangeHistoryMarginWidth = 8;
constexpr int kMarginLineNumbers = 1;
constexpr int kMarginFold = 3;
constexpr int kFoldMarginWidth = 11;
constexpr int kPortInputIndicator = 20;
constexpr int kPortOutputIndicator = 21;
constexpr int kPortInoutIndicator = 22;
constexpr int kParamIndicator = 23;
// 1–5 are independent from the temporary selection and search indicators.
constexpr int kPinBase = 1;
constexpr int kPinCount = 5;
constexpr int kOccurrenceIndicator = 24;
// 隐式线网标记：竖条画在页边距 2（默认宽度 0，出现隐式线网时才展开，不常驻空列），
// 点线下划线用空闲 indicator 7。编号依据：0–9 与 37 之外基本空闲，但 8 是 Scintilla 的
// Container、32–35 是 IME、36–43 已被历史/括号占用（IndicatorMax = 43），10–24 与 25–31
// 分别是语义名称/其他标注与 begin-end 配色；对比视图另占 indicator 14（token 差异）与页边距 2，
// 所以对比面板显式关掉隐式标记。marker 号 3 空闲（25–31 是折叠专用，用它们会在折叠列重复画符号）。
constexpr int kMarginImplicit = 2;
constexpr int kImplicitMarker = 3;
constexpr int kImplicitIndicator = 7;
constexpr int kImplicitMarginWidth = 14;
// 问题面板驱动的严重度竖条：4 错误 / 5 警告 / 6 提示 / 7 信息（21–24 改动脉条、
// 25–31 折叠专用，3 是隐式线网；4–7 未被占用）。同一行只加最高档的一个 marker。
constexpr int kProblemMarkerError = 4;
constexpr int kProblemMarkerWarning = 5;
constexpr int kProblemMarkerNotice = 6;
constexpr int kProblemMarkerInfo = 7;
// 语义名称配色（B 方案）：用户类名 / UVM 基类 / 类实例 / UVM 常量。
// 每个颜色必须独立 indicator id（INDIC_TEXTFORE 的颜色是按 id 全局生效的）。
constexpr int kClassInstanceIndicator = 10;
constexpr int kUvmBaseIndicator = 11;
constexpr int kClassNameIndicator = 12;
constexpr int kUvmConstantIndicator = 13;
// function/task 名：与上四种名称色并列，使用空闲的 9。
constexpr int kRoutineIndicator = 9;
// 查找窗口“标记”页：命中区间使用独立指示器，和光标词高亮互不覆盖。
// 32-35 被 Scintilla 的 IME 指示器占用，这里使用 16。
constexpr int kSearchMarkIndicator = 16;
// GV 模式搜索命中：独立于查找窗口的 16，避免两边互相清除（36 未被占用）。
constexpr int kGvimSearchIndicator = 36;

constexpr int kBeginEndIndicatorBase = 25;
constexpr int kBeginEndColorCount = 7;
// 成对括号：4 个层深颜色 + 未配对的红色文字/波浪线（独立 indicator）。
constexpr int kBracketIndicatorBase = 38;
constexpr int kBracketColorCount = 4;
constexpr int kBracketErrorTextIndicator = 42;
constexpr int kBracketErrorSquiggleIndicator = 43;

// YAML 编辑期诊断：错误红色波浪线、警告琥珀色下划线（18/19 此前未占用）。
constexpr int kYamlErrorIndicator = 18;
constexpr int kYamlWarningIndicator = 19;
// 项目配置/文件列表里未定义的环境变量：17 此前未占用（16 是查找标记，18/19 是 YAML）。
constexpr int kConfigVariableIndicator = 17;
// 配置文件行级提示（引用路径不存在等）：琥珀色，与 YAML 警告同色系。
constexpr int kConfigNoteIndicator = 15;
// 任务标签（FIXME/TODO/自定义）三个优先级各占一个样式：颜色按 id 全局生效，
// 还要分别设 bold=1 / italic=0。99–110 之间空闲（config 91–98、log 111+、
// dump 60–69；自绘样式 id 必须 <128）。
constexpr int kTaskTagHighStyle = 101;
constexpr int kTaskTagMediumStyle = 102;
constexpr int kTaskTagLowStyle = 103;
// 方向关键字单独用一个加粗样式：LexVerilog 的 portstyling 会把 input 之后的整段声明
// 都标成 SCE_V_INPUT，直接加粗会连 wire/位宽/端口名一起变粗。
constexpr int kPortKeywordStyle = 90;
// 项目配置 / 文件列表没有 Lexilla 词法器，样式由 config::highlight 分段后自行写入。
constexpr int kConfigStyleBase = 91;
// 仿真/工具日志：样式由 log::highlight 分段后自行写入（111 起，避开 Lexilla 与配置样式）。
constexpr int kLogStyleBase = 111;
// 结构体转储：头部注释与数据列由 dump::highlight 分段后自行写入。
// 60 起：Lexilla 各词法器实际用到的样式都 < 25，预留样式区在 127 以下——
// vendored Scintilla 的 CellBuffer::StyleAt 返回 char，≥128 的编号读回会变成负数。
constexpr int kDumpStyleBase = 60;

namespace {

QColor blendColour(const QColor &base, const QColor &accent, qreal alpha)
{
	auto mix = [alpha](int from, int to) {
		return qBound(0, qRound(from + (to - from) * alpha), 255);
	};
	return QColor(mix(base.red(), accent.red()), mix(base.green(), accent.green()),
		mix(base.blue(), accent.blue()));
}

/// 数据列的列对外观：蓝紫双色（B 方案）。偶数列铺淡蓝、奇数列铺淡紫，
/// 两档都由主题底色与固定锚点混合，深色主题自动加深；不用下划线。
struct DumpPalette {
	QColor evenBack;
	QColor oddBack;
};

DumpPalette dumpPalette(const EditorThemeColors &colors)
{
	const bool dark = colors.background.lightness() < 128;
	DumpPalette palette;
	palette.evenBack = blendColour(colors.background, QColor(0x3b, 0x82, 0xf6),
		dark ? 0.20 : 0.07);
	palette.oddBack = blendColour(colors.background, QColor(0x8b, 0x5c, 0xf6),
		dark ? 0.24 : 0.09);
	return palette;
}

/// UTF-8 首字节对应的序列长度；续字节或非法首字节按 1 算，保证不会越界。
int utf8SequenceLength(char lead)
{
	const unsigned char byte = static_cast<unsigned char>(lead);
	if (byte < 0x80)
		return 1;
	if ((byte & 0xE0) == 0xC0)
		return 2;
	if ((byte & 0xF0) == 0xE0)
		return 3;
	if ((byte & 0xF8) == 0xF0)
		return 4;
	return 1;
}

} // namespace

bool isUvmConstantName(const QByteArray &token) {
	if (token.size() <= 4 || !token.startsWith("UVM_"))
		return false;
	for (const char ch : token) {
		if (ch == '_' || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9'))
			continue;
		return false;
	}
	return true;
}

bool isIdentStart(char ch) {
	return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z')
		|| ch == '_' || ch == '$';
}

bool isIdentChar(char ch) {
	return isIdentStart(ch) || (ch >= '0' && ch <= '9');
}

/// Double-click 选中的关键字不做“全文出现处”高亮，避免整篇 if/else 都被染色。
/// 按字节保留长度的注释/字符串抹空，供 begin/end 配对使用。
/// 不能直接用 QString 版 sanitize：中文注释被抹掉后 UTF-8 字节长度会变化。
QByteArray sanitizeForPairing(const QByteArray &raw) {
	QByteArray out = raw;
	bool lineComment = false;
	bool blockComment = false;
	bool inString = false;
	for (int i = 0; i < out.size(); ++i) {
		const char ch = out.at(i);
		const char next = i + 1 < out.size() ? out.at(i + 1) : '\0';
		if (ch == '\n') {
			lineComment = false;
			if (inString)
				inString = false;
			continue;
		}
		if (lineComment) {
			out[i] = ' ';
			continue;
		}
		if (blockComment) {
			if (ch == '*' && next == '/') {
				out[i] = ' ';
				out[i + 1] = ' ';
				++i;
				blockComment = false;
			} else {
				out[i] = ' ';
			}
			continue;
		}
		if (inString) {
			out[i] = ' ';
			if (ch == '\\') {
				if (i + 1 < out.size())
					out[++i] = ' ';
			} else if (ch == '"') {
				inString = false;
			}
			continue;
		}
		if (ch == '/' && next == '/') {
			out[i] = ' ';
			out[i + 1] = ' ';
			++i;
			lineComment = true;
		} else if (ch == '/' && next == '*') {
			out[i] = ' ';
			out[i + 1] = ' ';
			++i;
			blockComment = true;
		} else if (ch == '"') {
			out[i] = ' ';
			inString = true;
		}
	}
	return out;
}

bool isHdlKeyword(const QByteArray &token) {
	static const QSet<QByteArray> keywords = [] {
		QSet<QByteArray> set;
		auto add = [&set](const char *table) {
			for (const QString &word : QString::fromLatin1(table).split(QLatin1Char(' '),
				Qt::SkipEmptyParts)) {
				set.insert(word.toLatin1());
			}
		};
		add(hdl::kVerilogKeywords);
		add(hdl::kSystemVerilogKeywords);
		add(hdl::kSystemTasks);
		add(hdl::kUvmFunctions);
		return set;
	}();
	return keywords.contains(token);
}

QColor beginEndColor(int index, bool darkBackground) {
	static const QColor light[] = {
		QColor(QStringLiteral("#1565c0")), QColor(QStringLiteral("#ad1457")),
		QColor(QStringLiteral("#2e7d32")), QColor(QStringLiteral("#e65100")),
		QColor(QStringLiteral("#6a1b9a")), QColor(QStringLiteral("#00695c")),
		QColor(QStringLiteral("#c62828")),
	};
	static const QColor dark[] = {
		QColor(QStringLiteral("#64b5f6")), QColor(QStringLiteral("#f06292")),
		QColor(QStringLiteral("#81c784")), QColor(QStringLiteral("#ffb74d")),
		QColor(QStringLiteral("#ba68c8")), QColor(QStringLiteral("#4dd0e1")),
		QColor(QStringLiteral("#e57373")),
	};
	const int slot = ((index % kBeginEndColorCount) + kBeginEndColorCount) % kBeginEndColorCount;
	return darkBackground ? dark[slot] : light[slot];
}

/// Scintilla 颜色格式为 0xBBGGRR。
long colour(int r, int g, int b) {
	return (static_cast<long>(b) << 16) | (static_cast<long>(g) << 8) | static_cast<long>(r);
}

/// 样式→主题色条目与悬停片段共用同一类型（见 editor/SnippetHighlight.h）。
using StyleEntry = LexerStyleEntry;

/// 结束关键字 → 对应的起始关键字；空表表示不是结束关键字。
QStringList closerOpenerFamily(const QString &closer) {
	if (closer == QLatin1String("end"))
		return { QStringLiteral("begin") };
	if (closer == QLatin1String("endcase"))
		return { QStringLiteral("case"), QStringLiteral("casex"),
			QStringLiteral("casez"), QStringLiteral("randcase") };
	if (closer == QLatin1String("endgenerate"))
		return { QStringLiteral("generate") };
	if (closer == QLatin1String("endmodule"))
		return { QStringLiteral("module"), QStringLiteral("macromodule") };
	if (closer == QLatin1String("endinterface"))
		return { QStringLiteral("interface") };
	if (closer == QLatin1String("endprogram"))
		return { QStringLiteral("program") };
	if (closer == QLatin1String("endpackage"))
		return { QStringLiteral("package") };
	if (closer == QLatin1String("endclass"))
		return { QStringLiteral("class") };
	if (closer == QLatin1String("endfunction"))
		return { QStringLiteral("function") };
	if (closer == QLatin1String("endtask"))
		return { QStringLiteral("task") };
	if (closer == QLatin1String("endgroup"))
		return { QStringLiteral("covergroup") };
	if (closer == QLatin1String("endproperty"))
		return { QStringLiteral("property") };
	if (closer == QLatin1String("endsequence"))
		return { QStringLiteral("sequence") };
	if (closer == QLatin1String("endclocking"))
		return { QStringLiteral("clocking") };
	if (closer == QLatin1String("endchecker"))
		return { QStringLiteral("checker") };
	if (closer == QLatin1String("endconfig"))
		return { QStringLiteral("config") };
	if (closer == QLatin1String("endprimitive"))
		return { QStringLiteral("primitive") };
	if (closer == QLatin1String("endtable"))
		return { QStringLiteral("table") };
	if (closer == QLatin1String("join") || closer == QLatin1String("join_any")
		|| closer == QLatin1String("join_none"))
		return { QStringLiteral("fork") };
	return {};
}

bool isBlockCloserToken(const QString &token) {
	return !closerOpenerFamily(token).isEmpty();
}

/// 回退用：去掉最后一级缩进；不足一级时回到零。
QString indentWithoutLastUnit(const QString &indent, const QString &unit) {
	if (indent.endsWith(unit))
		return indent.left(indent.size() - unit.size());
	int remove = 0;
	while (remove < indent.size() && remove < unit.size()
		&& (indent.at(indent.size() - 1 - remove) == QLatin1Char(' ')
			|| indent.at(indent.size() - 1 - remove) == QLatin1Char('\t')))
		++remove;
	return indent.left(indent.size() - remove);
}

/// 字符下标（UTF-16）→ UTF-8 字节偏移：Scintilla 的样式位置按字节计。
/// 配置类语言与日志共用；中文/emoji 必须换算，否则样式会落在多字节字符中间。
QVector<int> utf8ByteOffsets(const QString &text) {
	QVector<int> byteOffsets(text.size() + 1);
	int byte = 0;
	for (int i = 0; i < text.size(); ++i) {
		byteOffsets[i] = byte;
		const QChar ch = text.at(i);
		if (ch.isHighSurrogate() && i + 1 < text.size() && text.at(i + 1).isLowSurrogate()) {
			byteOffsets[i + 1] = byte + 2;
			byte += 4;
			++i;
			continue;
		}
		const ushort code = ch.unicode();
		byte += code < 0x80 ? 1 : (code < 0x800 ? 2 : 3);
	}
	byteOffsets[text.size()] = byte;
	return byteOffsets;
}

} // namespace

EditorView::EditorView(QWidget *parent)
	: ScintillaEditBase(parent) {
	m_popup = new CandidatePopup(this);
	connect(m_popup, &CandidatePopup::candidateActivated, this, [this](int index) {
		if (hasFocus() && m_input && m_input->isTarget(this)) {
			if (!preeditPositionIsCurrent()) {
				cancelPreeditForEdit();
				return;
			}
			m_input->selectCandidate(index, this);
		}
	});
	connect(m_popup, &CandidatePopup::previousSegmentRequested, this, [this] {
		if (hasFocus() && m_input && m_input->isTarget(this)) {
			if (!preeditPositionIsCurrent()) {
				cancelPreeditForEdit();
				return;
			}
			m_input->reselectPreviousSegment();
		}
	});
	m_completion = new CompletionPopup(this);
	connect(m_completion, &CompletionPopup::entryActivated, this,
		[this](int index) { commitCompletion(index); });
	m_timingEnabled = qEnvironmentVariableIsSet("SVEDIT_TIMING");
	if (m_timingEnabled) {
		// 定时输出：绘制可能被合并，样本数不一定刚好是 50 的倍数
		auto *timer = new QTimer(this);
		timer->setInterval(800);
		connect(timer, &QTimer::timeout, this, [this] { dumpKeyLatency("tick"); });
		timer->start();
	}
	m_theme = currentTheme().editor;
	configureBase();
	m_portTimer = new QTimer(this);
	m_portTimer->setSingleShot(true);
	m_portTimer->setInterval(120);
	connect(m_portTimer, &QTimer::timeout, this,
		[this] { highlightDeclaredNames(); });
	// 未闭合结构在连续输入时只闪烁一下没有意义：解析仍按 120ms 更新，
	// 结构问题从最后一次文本变化起停笔 500ms 后发布；括号等即时诊断不受影响。
	m_structureIssueTimer = new QTimer(this);
	m_structureIssueTimer->setSingleShot(true);
	m_structureIssueTimer->setInterval(500);
	connect(m_structureIssueTimer, &QTimer::timeout, this, [this] {
		if (m_pendingHdlRevision != m_textRevision) {
			// 分析文本尚未推送时留一点余量；已推送但影子文本未变时无需重跑，
			// 必须停止，不能因未启用分支的编辑永久轮询。后续语义分析完成会重新启动。
			if (m_analysisRevision != m_textRevision)
				m_structureIssueTimer->start(120);
			return;
		}
		if (issueListsEqual(m_hdlIssues, m_pendingHdlIssues))
			return;
		m_hdlIssues = m_pendingHdlIssues;
		emit diagnosticsChanged();
	});
	connect(this, &EditorView::textModified, this, [this] {
		++m_textRevision;
		clearAnalysisDocumentCache();
		clearHdlDiagnostics();
		clearPreprocessDiagnostics();
		if (lang::isHdl(m_languageKey) && m_structureIssueTimer)
			m_structureIssueTimer->start();
	});
	connect(this, &EditorView::textModified, this, &EditorView::schedulePortHighlight);
	connect(this, &EditorView::textModified, this, &EditorView::cancelPreeditForEdit);

	m_occurrenceTimer = new QTimer(this);
	m_occurrenceTimer->setSingleShot(true);
	m_occurrenceTimer->setInterval(30);
	connect(m_occurrenceTimer, &QTimer::timeout, this, &EditorView::highlightSelectedOccurrences);
	connect(this, &EditorView::textModified, this, [this] {
		m_pinsDirty = !m_pinnedSignals.isEmpty();
		scheduleOccurrenceHighlight();
	});

	// YAML 编辑期诊断：防抖后跑结构检查，错误/警告画指示器并上报主窗口。
	m_yamlTimer = new QTimer(this);
	m_yamlTimer->setSingleShot(true);
	m_yamlTimer->setInterval(400);
	connect(m_yamlTimer, &QTimer::timeout, this, &EditorView::runYamlDiagnostics);
	connect(this, &EditorView::textModified, this, &EditorView::scheduleYamlDiagnostics);
	m_configTimer = new QTimer(this);
	m_configTimer->setSingleShot(true);
	m_configTimer->setInterval(120);
	connect(m_configTimer, &QTimer::timeout, this, [this] {
		if (m_logStyled)
			restyleLog();
		else if (m_dumpStyled)
			restyleDump();
		else
			restyleConfig();
	});
	connect(this, &EditorView::textModified, this, &EditorView::scheduleConfigRestyle);
	m_configTipTimer = new QTimer(this);
	m_configTipTimer->setSingleShot(true);
	m_configTipTimer->setInterval(500);
	connect(m_configTipTimer, &QTimer::timeout, this, [this] {
		if (m_configTipText.isEmpty())
			return;
		QToolTip::showText(m_configTipGlobal, m_configTipText, viewport());
		m_configTipShown = true;
	});
	// 标记区间是临时高亮；文本一旦变化就清掉，避免复制到挪位后的旧范围。
	connect(this, &EditorView::textModified, this, [this] {
		if (!m_searchMarks.isEmpty())
			clearSearchMarks();
	});

	m_hoverTimer = new QTimer(this);
	m_hoverTimer->setSingleShot(true);
	m_hoverTimer->setInterval(1000);
	connect(m_hoverTimer, &QTimer::timeout, this, [this] {
		if (m_hoverDumpPosition >= 0)
			emit dumpFieldHoverRequested(m_hoverDumpPosition, m_hoverGlobalPos);
		else if (!m_hoverNumber.isEmpty())
			emit numberHoverRequested(m_hoverNumber, m_hoverGlobalPos);
		else if (!m_hoverSymbol.isEmpty())
			emit symbolHoverRequested(m_hoverSymbol, m_hoverPosition, m_hoverGlobalPos, m_hoverMacro);
	});
	setMouseTracking(true);
	auto *conditional = new ConditionalOverlayWidget(viewport());
	conditional->setObjectName(QStringLiteral("conditionalOverlay"));
	conditional->paintCallback = [this](QPainter &painter) {
		paintConditionalOverlay(painter);
	};
	conditional->hide();
	m_conditionalOverlay = conditional;
	// 挂在滚动区本身而不是 viewport()：Scintilla 滚动优化会调用
	// viewport()->scroll()，viewport 的子控件（代码地图）会跟着内容一起被卷走。
	// 作为滚动区的兄弟控件，它只覆盖视口区域，不参与内容滚动。
	m_minimap = new MinimapWidget(this);
	m_minimap->setObjectName(QStringLiteral("editorMinimap"));
	m_minimap->setTheme(m_theme.background, m_theme.foreground, m_theme.selection);
	m_minimap->hide();
	connect(m_minimap, &MinimapWidget::scrollRequested,
		this, &EditorView::scrollToMinimapLine);
	connect(m_minimap, &MinimapWidget::themeModeChanged, this,
		[this](const QString &key) {
			m_minimapTheme = key;
			emit minimapThemeChanged(key);
		});
	m_minimapTimer = new QTimer(this);
	m_minimapTimer->setSingleShot(true);
	m_minimapTimer->setInterval(180);
	connect(m_minimapTimer, &QTimer::timeout, this, &EditorView::rebuildMinimapData);
	connect(this, &EditorView::textModified, this, [this] {
		// 文本变化后行号/行首缩进都可能挪位：视口立即更新，全文采样防抖重建。
		if (m_minimapMode != MinimapMode::Off) {
			refreshMinimapMarks();
			// 标尺不重建正文纹理，但总行数/可见行必须跟着换文档一起更新；
			// 否则打开文件后 m_totalLines 仍停在空白文档的 1，点击无法定位。
			updateMinimapViewport();
			scheduleMinimapRebuild();
		}
	});
	// 转储列号标尺同样是滚动区的兄弟控件（不进 viewport，避免跟着内容滚动），
	// 固定在视口上缘的预留带里；只有结构体转储语言才占这条带子。
	m_dumpRuler = new DumpColumnRuler(this);
	m_dumpRuler->setNumberBase(m_dumpColumnBase);
	m_dumpRuler->hide();
	connect(m_dumpRuler, &DumpColumnRuler::numberBaseRequested, this, [this](int base) {
		// 先就地生效，保证没有主窗口时也能看到切换；主窗口随后持久化并回灌。
		setDumpColumnBase(base);
		emit dumpColumnBaseChangeRequested(base);
	});
	viewport()->installEventFilter(this);
	applyBundledFont();
	// 默认不启用内置拼音：键盘完全交回系统输入法/基础键盘，敲英文代码不受任何干预。
	// 需要写中文时由用户显式开启（菜单“内置拼音输入”或 Ctrl+Shift+Space）。
	setBuiltinInputEnabled(false);
}

EditorView::~EditorView() {
	cancelPreeditForEdit();
	dumpKeyLatency("exit");
}

void EditorView::configureBase() {
	send(SCI_SETCODEPAGE, SC_CP_UTF8);
	send(SCI_SETEOLMODE, SC_EOL_LF);
	send(SCI_SETWRAPMODE, SC_WRAP_NONE);

	send(SCI_SETTABWIDTH, m_tabWidth);
	send(SCI_SETUSETABS, m_useTabs ? 1 : 0);
	send(SCI_SETINDENT, m_indentWidth);
	send(SCI_SETINDENTATIONGUIDES, SC_IV_REAL);
	send(SCI_SETTABINDENTS, 1);
	send(SCI_SETBACKSPACEUNINDENTS, 1);

	// HDL 标识符允许 $（如 $root 之外的生成名），按词取符号时一并纳入。
	sends(SCI_SETWORDCHARS, 0, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_$");

	send(SCI_SETCARETWIDTH, 2);
	send(SCI_SETCARETLINEVISIBLE, 1);
	send(SCI_SETCARETLINEFRAME, 0);
	send(SCI_USEPOPUP, 1);
	// 关键：默认关闭时，多光标下敲一个字符会先折叠成单光标（丢失副光标），
	// 进而让"多光标暂停中文"的判断在同一个词中间翻转。开启后按键写入所有选区。
	send(SCI_SETADDITIONALSELECTIONTYPING, 1);

	send(SCI_SETMARGINS, 4);
	// 改动脉条专用列（最左）：宽度由 applyChangeHistory 按设置与启用状态管理。
	// 四态 marker 21–24 的符号在此固定，颜色随主题在 applyTheme 刷新；
	// 三色口径：23 改未存=橙、22 已存=绿、24 改回旧版并入橙（该行确实与磁盘不同）、
	// 21 退回载入时内容=回退蓝，但只在文件脏时显示（干净时该行与磁盘一致，不显示）。
	send(SCI_SETMARGINTYPEN, kMarginChangeHistory, SC_MARGIN_SYMBOL);
	send(SCI_SETMARGINMASKN, kMarginChangeHistory, SC_MASK_HISTORY);
	send(SCI_SETMARGINWIDTHN, kMarginChangeHistory, 0);
	send(SCI_MARKERDEFINE, SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN, SC_MARK_EMPTY);
	send(SCI_MARKERDEFINE, SC_MARKNUM_HISTORY_SAVED, SC_MARK_BAR);
	send(SCI_MARKERDEFINE, SC_MARKNUM_HISTORY_MODIFIED, SC_MARK_BAR);
	send(SCI_MARKERDEFINE, SC_MARKNUM_HISTORY_REVERTED_TO_MODIFIED, SC_MARK_BAR);

	send(SCI_SETMARGINTYPEN, kMarginLineNumbers, SC_MARGIN_NUMBER);
	// 行号列必须显式清空掩码：Scintilla 的 margin 1 默认是 ~MaskFolders（全部标记位），
	// 改类型不清掩码。行号从 0 挪到 1 后若不清，改动脉条等 marker 会在行号列再画一遍
	// （Bar 宽度按 22px 列宽算出 8px 色块，压住数字）。
	send(SCI_SETMARGINMASKN, kMarginLineNumbers, 0);
	send(SCI_SETMARGINWIDTHN, kMarginLineNumbers, 40);

	send(SCI_SETMARGINTYPEN, kMarginFold, SC_MARGIN_SYMBOL);
	send(SCI_SETMARGINMASKN, kMarginFold, SC_MASK_FOLDERS);
	send(SCI_SETMARGINSENSITIVEN, kMarginFold, 1);
	send(SCI_SETMARGINCURSORN, kMarginFold, SC_CURSORREVERSEARROW);
	send(SCI_SETMARGINWIDTHN, kMarginFold, kFoldMarginWidth);

	// 隐式线网 / 问题面板严重度共用行号右侧列；默认宽度 0，有标记才展开 14px。
	send(SCI_SETMARGINTYPEN, kMarginImplicit, SC_MARGIN_SYMBOL);
	send(SCI_SETMARGINMASKN, kMarginImplicit,
		(1u << kImplicitMarker) | (1u << kProblemMarkerError)
			| (1u << kProblemMarkerWarning) | (1u << kProblemMarkerNotice)
			| (1u << kProblemMarkerInfo));
	send(SCI_SETMARGINWIDTHN, kMarginImplicit, 0);
	send(SCI_SETMARGINCURSORN, kMarginImplicit, SC_CURSORARROW);
	send(SCI_MARKERDEFINE, kImplicitMarker, SC_MARK_BAR);
	for (int marker = kProblemMarkerError; marker <= kProblemMarkerInfo; ++marker)
		send(SCI_MARKERDEFINE, marker, SC_MARK_BAR);

	send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDEROPEN, SC_MARK_CIRCLEMINUS);
	send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDER, SC_MARK_CIRCLEPLUS);
	send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDERSUB, SC_MARK_VLINE);
	send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDERTAIL, SC_MARK_LCORNER);
	send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDEREND, SC_MARK_CIRCLEPLUSCONNECTED);
	send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDEROPENMID, SC_MARK_CIRCLEMINUSCONNECTED);
	send(SCI_MARKERDEFINE, SC_MARKNUM_FOLDERMIDTAIL, SC_MARK_TCORNER);
	// 25–31 必须全部着色，否则顶层折叠会退回 Scintilla 默认的黑底白字。
	for (int marker = SC_MARKNUM_FOLDEREND; marker <= SC_MARKNUM_FOLDEROPEN; ++marker) {
		const bool guide = marker == SC_MARKNUM_FOLDERMIDTAIL
			|| marker == SC_MARKNUM_FOLDERTAIL || marker == SC_MARKNUM_FOLDERSUB;
		if (guide) {
			send(SCI_MARKERSETFORE, marker, colour(0xcd, 0xcf, 0xd3));
			send(SCI_MARKERSETBACK, marker, colour(0xcd, 0xcf, 0xd3));
		} else {
			send(SCI_MARKERSETFORE, marker, colour(0xd5, 0xd7, 0xdb));
			send(SCI_MARKERSETBACK, marker, colour(0x73, 0x78, 0x7f));
		}
	}

	send(SCI_SETFOLDFLAGS, SC_FOLDFLAG_LINEAFTER_CONTRACTED);
	send(SCI_SETAUTOMATICFOLD, SC_AUTOMATICFOLD_SHOW | SC_AUTOMATICFOLD_CLICK | SC_AUTOMATICFOLD_CHANGE);
	send(SCI_SETFOLDMARGINCOLOUR, 1, colour(0xf3, 0xf4, 0xf6));
	// 两色相同即纯色；Scintilla 用两色交替绘制折叠栏背景。
	send(SCI_SETFOLDMARGINHICOLOUR, 1, colour(0xf3, 0xf4, 0xf6));

	send(SCI_SETMODEVENTMASK, SC_MODEVENTMASKALL);

	// 上游已把 Scintilla 通知转成 Qt 信号，直接连接即可，不需要改写 ScintillaEditBase。
	connect(this, &ScintillaEditBase::updateUi, this, &EditorView::handleUpdateUi);
	connect(this, &ScintillaEditBase::linesAdded, this, [this](Scintilla::Position) {
		if (m_lineNumbersVisible)
			updateLineNumberMargin();
	});
	// 保存或撤销/重做跨过保存点会改变脏状态：21 号回退蓝条是否可见随之切换。
	connect(this, &ScintillaEditBase::savePointChanged, this,
		[this](bool) { updateRevertedOriginMarker(); });
	// 只把真正的文本增删当作“内容变化”。指示器着色也会产生 Update::Content，
	// 若从 updateUi 派生，端口高亮会反过来触发自身形成循环，饿死大纲防抖计时器。
	connect(this, &ScintillaEditBase::modified, this,
		[this](Scintilla::ModificationFlags type, Scintilla::Position, Scintilla::Position,
			Scintilla::Position, const QByteArray &, Scintilla::Position,
			Scintilla::FoldLevel, Scintilla::FoldLevel) {
			const auto flags = type
				& (Scintilla::ModificationFlags::InsertText
					| Scintilla::ModificationFlags::DeleteText);
			if (flags == Scintilla::ModificationFlags::None)
				return;
			const auto before = type
				& (Scintilla::ModificationFlags::BeforeInsert
					| Scintilla::ModificationFlags::BeforeDelete);
			if (before != Scintilla::ModificationFlags::None)
				return;
			emit textModified();
		});
	// 片段联动：同一名字的多处占位符由多选区同步输入，这里只负责平移后续停靠点。
	connect(this, &ScintillaEditBase::modified, this,
		[this](Scintilla::ModificationFlags type, Scintilla::Position position,
			Scintilla::Position length, Scintilla::Position, const QByteArray &,
			Scintilla::Position, Scintilla::FoldLevel, Scintilla::FoldLevel) {
			handleSnippetModification(type, static_cast<int>(position),
				static_cast<int>(length));
		});
}

bool EditorView::installHdlLexer(QString *failure) {
	if (m_lexerInstalled && m_languageKey == QLatin1String("systemverilog"))
		return true;
	return setLanguage(QStringLiteral("systemverilog"), failure);
}

bool EditorView::setLanguage(const QString &key, QString *failure) {
	const QString requested = key.trimmed();
	bool known = false;
	for (const lang::Language &candidate : lang::languages()) {
		if (candidate.key == requested) {
			known = true;
			break;
		}
	}
	if (!known) {
		if (failure)
			*failure = QStringLiteral("未知语言键：%1").arg(key);
		return false;
	}
	const lang::Language &language = lang::languageByKey(requested);
	const QString resolvedKey = language.key;
	if (m_lexerInstalled && m_languageKey == resolvedKey)
		return true;
	if (!lang::isHdl(resolvedKey)) {
		if (!m_pinnedSignals.isEmpty())
			pinSignal({}, -1);
		clearHdlDiagnostics();
		clearPreprocessDiagnostics();
	}

	if (m_configStyled) {
		m_configTimer->stop();
		applyConfigConditionals(QString(), false);
		applyConfigLineNotes();
		m_variableMarks.clear();
		m_configTipText.clear();
		hideConfigTip();
		send(SCI_SETINDICATORCURRENT, kConfigVariableIndicator);
		send(SCI_INDICATORCLEARRANGE, 0, send(SCI_GETTEXTLENGTH));
	}
	if (m_logStyled)
		m_configTimer->stop();
	if (m_dumpStyled && !lang::isDumpStyled(resolvedKey)) {
		// 切走结构体转储时清掉自绘样式，避免残留到新词法器的首次全量着色之前。
		m_configTimer->stop();
		const int byteLength = static_cast<int>(send(SCI_GETTEXTLENGTH));
		send(SCI_STARTSTYLING, 0, 31);
		send(SCI_SETSTYLING, byteLength, 0);
	}
	m_languageKey = resolvedKey;
	m_lexerInstalled = false;
	m_configStyled = lang::isConfigStyled(resolvedKey);
	m_logStyled = lang::isLogStyled(resolvedKey);
	m_dumpStyled = lang::isDumpStyled(resolvedKey);
	setDumpRulerActive(m_dumpStyled);
	hideCompletion();

	if (language.lexer.isEmpty()) {
		send(SCI_SETILEXER, 0, 0);
		applyFontToStyles();
		m_lexerInstalled = true;
		// 纯文本没有底部公共清理路径，这里同样要清掉 YAML 诊断状态。
		clearYamlDiagnostics();
		if (m_dumpStyled)
			restyleDump();
		else if (m_logStyled)
			restyleLog();
		else
			restyleConfig();
		const QString description = m_dumpStyled
			? QStringLiteral("内置（结构体转储着色）")
			: (m_logStyled ? QStringLiteral("内置（日志分段着色）")
				: QStringLiteral("纯文本（无词法器）"));
		emit lexerInstalled(description, true);
		return true;
	}

	ILexer5 *lexer = CreateLexer(language.lexer.toLatin1().constData());
	if (!lexer) {
		if (failure)
			*failure = QStringLiteral("Lexilla 未提供名为 %1 的词法器，已回退为无着色")
				.arg(language.lexer);
		send(SCI_SETILEXER, 0, 0);
		applyFontToStyles();
		emit lexerInstalled(QStringLiteral("失败"), false);
		return false;
	}

	// 所有权移交：Scintilla 以 unique_ptr<ILexer5, LexerReleaser> 持有，销毁时调用 Release()。
	send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lexer));

	if (lang::isHdl(resolvedKey)) {
		// 注意：SCI_SETPROPERTY 的 wParam 与 lParam 都是字符串指针，
		// 基类的 sends() 只能传一个字符串参数，这里必须用 send() 自行转换，
		// 否则 key 为空会在词法器 OptionSet::PropertySet 内解引用崩溃。
		auto setProperty = [this](const char *key, const char *value) {
			send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(key), reinterpret_cast<sptr_t>(value));
		};
		setProperty("fold", "1");
		setProperty("fold.comment", "1");
		setProperty("fold.preprocessor", "1");
		setProperty("fold.verilog.flags", "1");
		setProperty("fold.at.else", "1");
		setProperty("lexer.verilog.portstyling", "1");

		sends(SCI_SETKEYWORDS, 0, hdl::kVerilogKeywords);
		sends(SCI_SETKEYWORDS, 1, hdl::kSystemVerilogKeywords);
		sends(SCI_SETKEYWORDS, 2, hdl::kSystemTasks);
		// UVM 宏与全局任务共用表 3（SCE_V_USER）：宏本身通常带反引号走预处理样式，
		// 这里的普通标识符让 uvm_hdl_read 等函数有独立颜色。
		static const QByteArray uvmWords = QByteArray(hdl::kUvmMacros) + ' '
			+ QByteArray(hdl::kUvmFunctions);
		sends(SCI_SETKEYWORDS, 3, uvmWords.constData());
		sends(SCI_SETKEYWORDS, 4, hdl::kDocKeywords);
	} else if (resolvedKey == QLatin1String("yaml")) {
		auto setProperty = [this](const char *key, const char *value) {
			send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(key), reinterpret_cast<sptr_t>(value));
		};
		setProperty("fold", "1");
		setProperty("fold.comment.yaml", "1");
		// LexYAML 用关键字表给 true/false/null 等可转换标量上色。
		sends(SCI_SETKEYWORDS, 0, "true false null yes no on off");
	} else if (resolvedKey == QLatin1String("python")) {
		auto setProperty = [this](const char *key, const char *value) {
			send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>(key), reinterpret_cast<sptr_t>(value));
		};
		// LexPython 的 Fold() 按缩进层级生成折叠点；三引号文档字符串也折。
		setProperty("fold", "1");
		setProperty("fold.quotes.python", "1");
		// 内置名作为属性出现（foo.open）时不按 WORD2 着色，减少误染。
		setProperty("lexer.python.keywords2.no.sub.identifiers", "1");
		// @app.route 这类装饰器属性跟随装饰器色；普通 obj.attr 保持标识符色。
		setProperty("lexer.python.decorator.attributes", "1");
		// 表 0 = Python 关键字（也是 class/def 名字着色的前提），表 1 = 内置函数/异常/常量。
		sends(SCI_SETKEYWORDS, 0, python::kPythonKeywords);
		sends(SCI_SETKEYWORDS, 1, python::kPythonBuiltins);
	}

	// 换 lexer 会重建样式表；主题必须在用户看到首帧前重新应用。
	applyFontToStyles();
	m_lexerInstalled = true;
	// 部分文件在载入时从错误的起始行状态着色，后续行会一直用默认色；
	// 这里强制从头完整跑一遍词法器。
	send(SCI_COLOURISE, 0, -1);

	if (lang::isHdl(resolvedKey)) {
		highlightDeclaredNames();
		scheduleOccurrenceHighlight();
	} else {
		const int indicators[] = {kPortInputIndicator, kPortOutputIndicator,
			kPortInoutIndicator, kParamIndicator, kOccurrenceIndicator,
			kClassNameIndicator, kUvmBaseIndicator, kClassInstanceIndicator,
			kUvmConstantIndicator, kRoutineIndicator};
		const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
		for (int indicator : indicators) {
			send(SCI_SETINDICATORCURRENT, indicator, 0);
			send(SCI_INDICATORCLEARRANGE, 0, length);
		}
		for (int offset = 0; offset < kBeginEndColorCount; ++offset) {
			send(SCI_SETINDICATORCURRENT, kBeginEndIndicatorBase + offset, 0);
			send(SCI_INDICATORCLEARRANGE, 0, length);
		}
		if (resolvedKey == QLatin1String("yaml")) {
			scheduleYamlDiagnostics();
		} else {
			clearYamlDiagnostics();
		}
	}

	emit lexerInstalled(QStringLiteral("lexilla:%1（%2）").arg(language.lexer, language.title), true);
	return true;
}

void EditorView::setInputController(TextInputController *controller) {
	if (m_input == controller)
		return;
	cancelPreeditForEdit();
	if (m_input)
		disconnect(m_input, nullptr, this, nullptr);
	m_input = controller;
	m_preeditPositionValid = false;
	if (m_popup)
		m_popup->clear();
	if (!m_input)
		return;

	connect(m_input, &TextInputController::preeditChanged, this, &EditorView::syncPopup);
	connect(m_input, &TextInputController::candidatesChanged, this, &EditorView::syncPopup);
	connect(m_input, &QObject::destroyed, this, [this] {
		m_input = nullptr;
		m_preeditPositionValid = false;
		m_popup->clear();
	});
}

void EditorView::setBuiltinInputEnabled(bool enabled) {
	m_builtinInputEnabled = enabled;
	// 内置模式自行处理输入，需要系统输入法让路；透传模式再交还给系统输入法。
	setSystemImeBlocked(this, enabled);
	if (enabled) {
		// 内置拼音接管字母键后补全列表无法继续过滤，直接收起，避免两套输入互相抢键。
		hideCompletion();
		return;
	}
	// 切走时预编辑缓冲还活着，必须显式取消，否则中间拼音会在下一次进入内置模式时冒出来。
	if (m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("已切换到系统输入法，未确认拼音已取消"));
	if (m_popup)
		m_popup->clear();
}

void EditorView::setWriteProtected(bool protect) {
	if (m_writeProtected == protect)
		return;
	m_writeProtected = protect;
	send(SCI_SETREADONLY, protect ? 1 : 0);
}

void EditorView::setWriteUnlockHandler(std::function<bool()> handler) {
	m_writeUnlock = std::move(handler);
}

bool EditorView::ensureWritable() {
	if (!m_writeProtected)
		return true;
	if (!m_writeUnlock)
		return false;
	if (!m_writeUnlock())
		return false;
	// 主窗口完成 p4 edit/强制可写后应已解除保护；这里兜底，避免回调结果与状态不一致。
	setWriteProtected(false);
	return true;
}

bool EditorView::keyMayModify(const QKeyEvent *event) const {
	if (!event)
		return false;
	if (event->matches(QKeySequence::Paste) || event->matches(QKeySequence::Cut)
		|| event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo))
		return true;
	const int key = event->key();
	if (key == Qt::Key_Backspace || key == Qt::Key_Delete)
		return true;
	if (key == Qt::Key_Y && event->modifiers() == Qt::ControlModifier)
		return true; // Scintilla 的 Ctrl+Y 重做
	const bool commandModifier = (event->modifiers()
		& (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) != 0;
	if (commandModifier)
		return false;
	if (key == Qt::Key_Return || key == Qt::Key_Enter
		|| key == Qt::Key_Tab || key == Qt::Key_Backtab)
		return true;
	if (key == Qt::Key_Insert && (event->modifiers() & Qt::ShiftModifier))
		return true;
	const QString text = event->text();
	if (text.isEmpty())
		return false;
	for (const QChar ch : text) {
		if (!ch.isPrint() && ch != QLatin1Char('\t'))
			return false;
	}
	return true;
}

int EditorView::lineNumberMarginWidth() const {
	const int digitWidth = std::max(1, static_cast<int>(send(SCI_TEXTWIDTH, STYLE_DEFAULT,
		reinterpret_cast<sptr_t>("0"))));
	const int lines = std::max(1, static_cast<int>(send(SCI_GETLINECOUNT)));
	int digits = 1;
	for (int value = lines; value >= 10; value /= 10)
		++digits;
	return digitWidth * digits + 6;
}

void EditorView::updateLineNumberMargin() {
	send(SCI_SETMARGINWIDTHN, kMarginLineNumbers,
		m_lineNumbersVisible ? lineNumberMarginWidth() : 0);
}

int EditorView::lineCount() const {
	return std::max(1, static_cast<int>(send(SCI_GETLINECOUNT)));
}

QString EditorView::indentationUnit() const {
	if (m_useTabs)
		return QStringLiteral("\t");
	return QString(m_indentWidth, QLatin1Char(' '));
}

/// 结束关键字（行首整词）向回配对同族起始关键字，返回起始行的行首缩进；
/// 配对失败（块未写完/超大文件）返回 false，调用方回退为“减一级缩进”。
/// 注释与字符串已按字节抹空，token 字节偏移可直接映射回文档行号。
bool EditorView::matchingOpenerIndent(int caretLine, const QString &closerToken,
	QString *indent) {
	const QStringList family = closerOpenerFamily(closerToken);
	if (family.isEmpty())
		return false;
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(caretLine)));
	const int lineEnd = static_cast<int>(send(SCI_GETLINEENDPOSITION,
		static_cast<uptr_t>(caretLine)));
	const QByteArray bytes = documentText().toUtf8();
	if (bytes.size() > 8 * 1024 * 1024 || lineEnd > bytes.size() || lineStart > lineEnd)
		return false;
	const QByteArray clean = sanitizeForPairing(bytes.left(lineEnd));

	struct Token {
		QByteArray text;
		int offset;
	};
	QVector<Token> tokens;
	tokens.reserve(clean.size() / 4 + 1);
	for (int i = 0; i < clean.size();) {
		if (isIdentStart(clean.at(i))) {
			const int start = i;
			while (i < clean.size() && isIdentChar(clean.at(i)))
				++i;
			tokens.append({clean.mid(start, i - start), start});
			continue;
		}
		++i;
	}
	const QByteArray closerBytes = closerToken.toUtf8();
	int closerIndex = -1;
	for (int k = 0; k < tokens.size(); ++k) {
		if (tokens.at(k).offset < lineStart)
			continue;
		if (tokens.at(k).text == closerBytes)
			closerIndex = k;
		break;
	}
	if (closerIndex < 0)
		return false;
	int depth = 1;
	for (int k = closerIndex - 1; k >= 0; --k) {
		const Token &token = tokens.at(k);
		if (token.text == closerBytes) {
			++depth;
			continue;
		}
		if (!family.contains(QString::fromLatin1(token.text)))
			continue;
		if (--depth != 0)
			continue;
		const int openerLine = static_cast<int>(send(SCI_LINEFROMPOSITION,
			static_cast<uptr_t>(token.offset)));
		const int openerStart = static_cast<int>(send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(openerLine)));
		const int openerEnd = static_cast<int>(send(SCI_GETLINEENDPOSITION,
			static_cast<uptr_t>(openerLine)));
		QByteArray openerBuf(std::max(0, openerEnd - openerStart) + 1, '\0');
		Sci_TextRange range;
		range.chrg.cpMin = openerStart;
		range.chrg.cpMax = openerEnd;
		range.lpstrText = openerBuf.data();
		send(SCI_GETTEXTRANGE, 0, reinterpret_cast<sptr_t>(&range));
		int ws = 0;
		while (ws < openerBuf.size() && (openerBuf.at(ws) == ' ' || openerBuf.at(ws) == '\t'))
			++ws;
		if (indent)
			*indent = QString::fromLatin1(openerBuf.constData(), ws);
		return true;
	}
	return false;
}

bool EditorView::alignClosingLineOnTab() {
	if (!lang::isHdl(m_languageKey) || m_columnSelectionMode)
		return false;
	if (static_cast<int>(send(SCI_GETSELECTIONS)) != 1
		|| static_cast<int>(send(SCI_GETSELECTIONMODE)) != static_cast<int>(SC_SEL_STREAM)
		|| send(SCI_GETANCHOR) != send(SCI_GETCURRENTPOS)) {
		return false;
	}

	const int caret = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int line = static_cast<int>(send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret)));
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)));
	const int lineEnd = static_cast<int>(send(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line)));
	const int lineLength = std::max(0, lineEnd - lineStart);
	QByteArray buffer(lineLength + 1, '\0');
	Sci_TextRange range;
	range.chrg.cpMin = lineStart;
	range.chrg.cpMax = lineEnd;
	range.lpstrText = buffer.data();
	send(SCI_GETTEXTRANGE, 0, reinterpret_cast<sptr_t>(&range));
	const QString lineText = QString::fromUtf8(buffer.constData());

	int indentChars = 0;
	while (indentChars < lineText.size()
		&& (lineText.at(indentChars) == QLatin1Char(' ')
			|| lineText.at(indentChars) == QLatin1Char('\t'))) {
		++indentChars;
	}
	const QString indent = lineText.left(indentChars);
	const QString code = hdl::sanitizeHdl(lineText.mid(indentChars)).trimmed();

	QString firstToken;
	for (const QChar ch : code) {
		if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$'))
			firstToken += ch;
		else
			break;
	}
	if (!isBlockCloserToken(firstToken))
		return false;
	const int indentBytes = indent.toUtf8().size();
	// 只在光标已越过结束关键字时接管 Tab；在关键字中间/行首编辑时仍走普通 Tab。
	if (caret < lineStart + indentBytes + firstToken.toUtf8().size())
		return false;

	QString base;
	if (!matchingOpenerIndent(line, firstToken, &base))
		base = indentWithoutLastUnit(indent, indentationUnit());
	if (base == indent)
		return true;

	const QByteArray baseUtf8 = base.toUtf8();
	send(SCI_BEGINUNDOACTION);
	send(SCI_SETTARGETRANGE, static_cast<uptr_t>(lineStart),
		static_cast<sptr_t>(lineStart + indentBytes));
	send(SCI_REPLACETARGET, static_cast<uptr_t>(baseUtf8.size()),
		reinterpret_cast<sptr_t>(baseUtf8.constData()));
	const int newCaret = caret >= lineStart + indentBytes
		? caret + baseUtf8.size() - indentBytes : lineStart + baseUtf8.size();
	send(SCI_GOTOPOS, static_cast<uptr_t>(newCaret));
	send(SCI_SCROLLCARET);
	send(SCI_ENDUNDOACTION);
	return true;
}

bool EditorView::insertAutoIndentedNewline() {
	if (!ensureWritable())
		return false;
	if (static_cast<int>(send(SCI_GETSELECTIONS)) != 1)
		return false;
	if (static_cast<int>(send(SCI_GETSELECTIONMODE)) != static_cast<int>(SC_SEL_STREAM))
		return false;

	const int caret = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int line = static_cast<int>(send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(caret)));
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)));
	const int lineEnd = static_cast<int>(send(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(line)));
	const int lineLength = std::max(0, lineEnd - lineStart);
	QByteArray buffer(lineLength + 1, '\0');
	Sci_TextRange range;
	range.chrg.cpMin = lineStart;
	range.chrg.cpMax = lineEnd;
	range.lpstrText = buffer.data();
	send(SCI_GETTEXTRANGE, 0, reinterpret_cast<sptr_t>(&range));
	const QString lineText = QString::fromUtf8(buffer.constData());
	const int caretByte = std::clamp(caret - lineStart, 0, lineLength);
	const int caretInLine = QString::fromUtf8(buffer.constData(), caretByte).size();

	int indentChars = 0;
	while (indentChars < lineText.size()
		&& (lineText.at(indentChars) == QLatin1Char(' ')
			|| lineText.at(indentChars) == QLatin1Char('\t'))) {
		++indentChars;
	}
	QString indent = lineText.left(indentChars);

	const QString code = hdl::sanitizeHdl(lineText.left(caretInLine)).trimmed();

	// 行首整词关键字。
	QString firstToken;
	for (const QChar ch : code) {
		if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$'))
			firstToken += ch;
		else
			break;
	}
	const bool caretAtLineEnd = lineLength > 0 && caretByte >= lineLength;

	// ---- end/endcase/endmodule/join 等结束行：end 行本身回到起始层级，
	// 新行从该层级继续（`end else` 的分支体再进一层）。----
	if (caretAtLineEnd && isBlockCloserToken(firstToken)) {
		QString base;
		if (!matchingOpenerIndent(line, firstToken, &base))
			base = indentWithoutLastUnit(indent, indentationUnit());
		QString remainder = code.mid(firstToken.size()).trimmed();
		if (remainder.endsWith(QLatin1Char(';'))) {
			remainder.chop(1);
			remainder = remainder.trimmed();
		}
		const bool elseFollows = remainder == QLatin1String("else")
			|| remainder.startsWith(QStringLiteral("else "));
		const QString nextIndent = elseFollows ? base + indentationUnit() : base;
		const bool reindented = base != indent;
		if (reindented) {
			// end 行重排与新行插入合并为一次撤销。
			send(SCI_BEGINUNDOACTION);
			send(SCI_SETTARGETRANGE, static_cast<uptr_t>(lineStart),
				static_cast<sptr_t>(lineStart + indentChars));
			const QByteArray baseUtf8 = base.toUtf8();
			send(SCI_REPLACETARGET, static_cast<uptr_t>(baseUtf8.size()),
				reinterpret_cast<sptr_t>(baseUtf8.constData()));
			// 行首只可能是空格/制表符，字符数即字节数。
			send(SCI_GOTOPOS, static_cast<uptr_t>(caret
				+ static_cast<int>(baseUtf8.size()) - indentChars));
		}
		const QString insertion = QStringLiteral("\n") + nextIndent;
		const QByteArray utf8 = insertion.toUtf8();
		send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
		send(SCI_SCROLLCARET);
		if (reindented)
			send(SCI_ENDUNDOACTION);
		return true;
	}

	// ---- 起始行：整词匹配，避免标识符结尾撞关键字（如 foo_begin）误加缩进。----
	QString lastToken;
	for (int i = code.size() - 1; i >= 0; --i) {
		const QChar ch = code.at(i);
		if (ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$'))
			lastToken.prepend(ch);
		else
			break;
	}
	static const QStringList blockOpeners{
		QStringLiteral("begin"), QStringLiteral("fork"), QStringLiteral("case"),
		QStringLiteral("casex"), QStringLiteral("casez"), QStringLiteral("generate"),
		QStringLiteral("else"), QStringLiteral("do")
	};
	bool addIndent = blockOpeners.contains(lastToken);
	if (!addIndent && !code.isEmpty() && !isBlockCloserToken(firstToken)) {
		const bool header = (firstToken == QLatin1String("module")
			|| firstToken == QLatin1String("macromodule")
			|| firstToken == QLatin1String("interface")
			|| firstToken == QLatin1String("class")
			|| firstToken == QLatin1String("function")
			|| firstToken == QLatin1String("task"))
			&& !code.endsWith(QLatin1Char(';'));
		bool control = false;
		if (code.endsWith(QLatin1Char(')'))) {
			// 取最后一个 '(' 之前的标识符（或 @）判断控制流：含 always/if 字样的
			// 普通语句（如 assign y = f(always_cnt);）不再误触发。
			int q = code.size() - 2;
			while (q >= 0 && code.at(q).isSpace())
				--q;
			if (q >= 0 && code.at(q) == QLatin1Char('@')) {
				control = true;
			} else {
				int start = q;
				while (start >= 0 && (code.at(start).isLetterOrNumber()
					|| code.at(start) == QLatin1Char('_')
					|| code.at(start) == QLatin1Char('$')))
					--start;
				const QString ctrl = code.mid(start + 1, q - start).toLower();
				static const QStringList controlWords{
					QStringLiteral("if"), QStringLiteral("for"),
					QStringLiteral("foreach"), QStringLiteral("while"),
					QStringLiteral("repeat"), QStringLiteral("case"),
					QStringLiteral("casex"), QStringLiteral("casez"),
					QStringLiteral("randcase")
				};
				control = controlWords.contains(ctrl);
			}
		}
		addIndent = header || control || code.endsWith(QLatin1Char(':'));
	}
	if (addIndent)
		indent += indentationUnit();

	const QString insertion = QStringLiteral("\n") + indent;
	const QByteArray utf8 = insertion.toUtf8();
	send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
	send(SCI_SCROLLCARET);
	return true;
}

bool EditorView::selectBeginEndBlockAt(int position) {
	const QByteArray raw = documentText().toUtf8();
	const QByteArray bytes = sanitizeForPairing(raw);
	if (position < 0 || position > bytes.size())
		return false;

	int tokenStart = position;
	if (tokenStart < bytes.size() && isIdentChar(bytes.at(tokenStart)))
		++tokenStart;
	while (tokenStart > 0 && isIdentChar(bytes.at(tokenStart - 1)))
		--tokenStart;
	int tokenEnd = tokenStart;
	while (tokenEnd < bytes.size() && isIdentChar(bytes.at(tokenEnd)))
		++tokenEnd;
	const QByteArray token = bytes.mid(tokenStart, tokenEnd - tokenStart);
	if (token != QByteArrayLiteral("begin") && token != QByteArrayLiteral("end"))
		return false;

	int matchStart = -1;
	int matchEnd = -1;
	if (token == QByteArrayLiteral("begin")) {
		int depth = 1;
		int i = tokenEnd;
		while (i < bytes.size()) {
			if (!isIdentStart(bytes.at(i))) {
				++i;
				continue;
			}
			const int start = i;
			while (i < bytes.size() && isIdentChar(bytes.at(i)))
				++i;
			const QByteArray word = bytes.mid(start, i - start);
			if (word == QByteArrayLiteral("begin")) {
				++depth;
			} else if (word == QByteArrayLiteral("end")) {
				--depth;
				if (depth == 0) {
					matchStart = tokenStart;
					matchEnd = i;
					break;
				}
			}
		}
	} else {
		int depth = 1;
		int i = tokenStart;
		while (i > 0) {
			--i;
			if (!isIdentChar(bytes.at(i)))
				continue;
			int start = i;
			while (start > 0 && isIdentChar(bytes.at(start - 1)))
				--start;
			const QByteArray word = bytes.mid(start, i - start + 1);
			if (word == QByteArrayLiteral("end")) {
				++depth;
			} else if (word == QByteArrayLiteral("begin")) {
				--depth;
				if (depth == 0) {
					matchStart = start;
					matchEnd = tokenEnd;
					break;
				}
			}
			i = start;
		}
	}
	if (matchStart < 0 || matchEnd <= matchStart)
		return false;
	send(SCI_SETSEL, static_cast<uptr_t>(matchStart), static_cast<sptr_t>(matchEnd));
	send(SCI_SCROLLCARET);
	return true;
}

void EditorView::applyFontToStyles() {
	const QString family = resolvedFontFamily();
	const QByteArray familyUtf8 = family.toUtf8();

	sends(SCI_STYLESETFONT, STYLE_DEFAULT, familyUtf8.constData());
	send(SCI_STYLESETSIZE, STYLE_DEFAULT, m_pointSize);
	send(SCI_STYLESETCHARACTERSET, STYLE_DEFAULT, SC_CHARSET_DEFAULT);
	send(SCI_STYLECLEARALL);

	applyTheme();
	updateLineNumberMargin();
	updateConditionalOverlay();
}

void EditorView::scheduleConfigRestyle() {
	if ((m_configStyled || m_logStyled || m_dumpStyled) && m_configTimer)
		m_configTimer->start();
}

void EditorView::restyleConfig() {
	const int byteLength = static_cast<int>(send(SCI_GETTEXTLENGTH));
	// 先整体清回默认样式：换语言或删掉内容后不能残留旧着色。
	send(SCI_STARTSTYLING, 0, 31);
	send(SCI_SETSTYLING, byteLength, 0);
	send(SCI_SETINDICATORCURRENT, kConfigVariableIndicator, 0);
	send(SCI_INDICATORCLEARRANGE, 0, byteLength);
	m_variableMarks.clear();
	hideConfigTip();
	m_configTipText.clear();
	if (!m_configStyled || byteLength <= 0) {
		applyConfigConditionals(QString(), false);
		applyConfigLineNotes();
		emit diagnosticsChanged();
		return;
	}
	const QString text = documentText();
	const QVector<int> byteOffsets = utf8ByteOffsets(text);

	const bool fileList = m_languageKey == QLatin1String("filelist");
	const QSet<QString> known = knownEnvironmentNames();
	QVector<config::UnknownVariable> unknown;
	const QVector<config::Span> spans = config::highlight(text, fileList, &known, &unknown);
	for (const config::Span &span : spans) {
		if (span.start < 0 || span.length <= 0 || span.start + span.length > text.size())
			continue;
		const int from = byteOffsets.at(span.start);
		const int to = byteOffsets.at(span.start + span.length);
		if (to <= from || to > byteLength)
			continue;
		send(SCI_STARTSTYLING, from, 31);
		send(SCI_SETSTYLING, to - from, kConfigStyleBase + span.style);
	}
	for (const config::UnknownVariable &reference : unknown) {
		if (reference.start < 0 || reference.length <= 0
			|| reference.start + reference.length > text.size())
			continue;
		const int from = byteOffsets.at(reference.start);
		const int to = byteOffsets.at(reference.start + reference.length);
		if (to <= from || to > byteLength)
			continue;
		VariableMark mark;
		mark.start = from;
		mark.length = to - from;
		mark.name = reference.name;
		m_variableMarks.append(mark);
		send(SCI_SETINDICATORCURRENT, kConfigVariableIndicator, 0);
		send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(from),
			static_cast<sptr_t>(to - from));
	}
	applyConfigConditionals(text, fileList);
	applyConfigLineNotes();
	emit diagnosticsChanged();
}

void EditorView::restyleLog() {
	const int byteLength = static_cast<int>(send(SCI_GETTEXTLENGTH));
	// 与配置类语言一致：先整体清回默认样式，换语言或删内容后不能残留旧着色。
	send(SCI_STARTSTYLING, 0, 31);
	send(SCI_SETSTYLING, byteLength, 0);
	if (!m_logStyled || byteLength <= 0)
		return;
	const QString text = documentText();
	const QVector<int> byteOffsets = utf8ByteOffsets(text);
	const QVector<log::Span> spans = log::highlight(text);
	for (const log::Span &span : spans) {
		if (span.start < 0 || span.length <= 0 || span.start + span.length > text.size())
			continue;
		const int from = byteOffsets.at(span.start);
		const int to = byteOffsets.at(span.start + span.length);
		if (to <= from || to > byteLength)
			continue;
		send(SCI_STARTSTYLING, from, 31);
		send(SCI_SETSTYLING, to - from, kLogStyleBase + span.style);
	}
}

void EditorView::restyleDump() {
	const int byteLength = static_cast<int>(send(SCI_GETTEXTLENGTH));
	// 与配置/日志一致：先整体清回默认样式，换语言或删内容后不能残留旧着色。
	send(SCI_STARTSTYLING, 0, 31);
	send(SCI_SETSTYLING, byteLength, 0);
	m_dumpStructure = dump::Structure();
	if (!m_dumpStyled || byteLength <= 0) {
		refreshDumpRuler();
		return;
	}
	const QString text = documentText();
	m_dumpStructure = dump::parseStructure(text);
	if (!m_dumpStructure.valid()) {
		refreshDumpRuler();
		return;
	}
	const QVector<int> byteOffsets = utf8ByteOffsets(text);
	const QVector<dump::Span> spans = dump::highlight(text, m_dumpStructure);
	for (const dump::Span &span : spans) {
		if (span.start < 0 || span.length <= 0 || span.start + span.length > text.size())
			continue;
		const int from = byteOffsets.at(span.start);
		const int to = byteOffsets.at(span.start + span.length);
		if (to <= from || to > byteLength)
			continue;
		send(SCI_STARTSTYLING, from, 31);
		send(SCI_SETSTYLING, to - from, kDumpStyleBase + span.style);
	}
	refreshDumpRuler();
}

void EditorView::setDumpRulerActive(bool active) {
	if (!m_dumpRuler)
		return;
	if (m_dumpRulerActive == active) {
		updateDumpRulerGeometry();
		return;
	}
	m_dumpRulerActive = active;
	// 语言切换后头部的结束行、可见数据行都可能不是旧值；等 restyleDump 重新解析。
	m_dumpStructure = dump::Structure();
	if (!active)
		m_dumpRuler->setColumns({}, 0);
	applyDumpRulerMargin();
}

void EditorView::setDumpColumnBase(int base) {
	const int normalized = base == 0 ? 0 : 1;
	if (m_dumpColumnBase == normalized)
		return;
	m_dumpColumnBase = normalized;
	if (m_dumpRuler)
		m_dumpRuler->setNumberBase(normalized);
}

void EditorView::applyDumpRulerMargin() {
	if (!m_dumpRuler)
		return;
	const int top = m_dumpRulerActive ? m_dumpRulerHeight : 0;
	if (viewportMargins().top() != top) {
		setViewportMargins(0, top, 0, 0);
		// Scintilla 只在 ScintillaEditBase::resizeEvent 里重算客户区（Editor::ChangeSize）；
		// 改 viewport 边距不会触发控件 resize，这里补一次同尺寸 resize 事件，否则
		// 滚动范围仍按旧视口高度计算，最后一行可能被切掉。
		QResizeEvent resized(size(), size());
		ScintillaEditBase::resizeEvent(&resized);
	}
	updateDumpRulerGeometry();
	refreshDumpRuler();
}

void EditorView::updateDumpRulerGeometry() {
	if (!m_dumpRuler)
		return;
	if (!m_dumpRulerActive) {
		m_dumpRuler->hide();
		return;
	}
	const QRect area = viewport()->geometry();
	m_dumpRuler->setGeometry(area.left(), area.top() - m_dumpRulerHeight,
		area.width(), m_dumpRulerHeight);
	m_dumpRuler->show();
	m_dumpRuler->raise();
}

void EditorView::updateDumpRulerAppearance() {
	if (!m_dumpRuler)
		return;
	const QFont rulerFont(resolvedFontFamily(), std::max(7, m_pointSize - 3));
	m_dumpRuler->setFont(rulerFont);
	m_dumpRulerHeight = std::max(16, QFontMetrics(rulerFont).height() + 5);
	m_dumpRuler->setFixedHeight(m_dumpRulerHeight);
	const DumpPalette palette = dumpPalette(m_theme);
	m_dumpRuler->setColors(m_theme.background, palette.evenBack, palette.oddBack,
		m_theme.lineNumberFore, m_theme.keyword);
	applyDumpRulerMargin();
}

void EditorView::refreshDumpRuler() {
	if (!m_dumpRuler || !m_dumpRulerActive)
		return;
	if (!m_dumpStructure.valid()) {
		m_dumpRuler->setColumns({}, 0);
		return;
	}
	const int firstVisible = static_cast<int>(send(SCI_GETFIRSTVISIBLELINE));
	const int screenLines = std::max(1, static_cast<int>(send(SCI_LINESONSCREEN)));
	const int firstDoc = static_cast<int>(send(SCI_DOCLINEFROMVISIBLE, firstVisible));
	// firstVisible + screenLines 是视口下缘（可能只露半行）；参考行取完整可见范围。
	const int lastDoc = static_cast<int>(
		send(SCI_DOCLINEFROMVISIBLE, firstVisible + screenLines - 1));
	const int caretPos = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int caretLine = static_cast<int>(send(SCI_LINEFROMPOSITION, caretPos));

	auto dataRow = [this](int line) {
		const QString text = lineTextAt(line);
		if (text.isEmpty() || text.trimmed().startsWith(QLatin1String("//")))
			return dump::Row();
		const dump::Row row = dump::parseRow(text);
		// 只有一个 token 的占位行（全 0/全 x 的压缩行）没有列结构，不拿来当标尺。
		if (!row.valid || row.values.size() < 2)
			return dump::Row();
		return row;
	};

	// 优先用光标所在的数据行：列号与用户正在看的这一行严格对应；
	// 光标不在数据行（头部注释、注解、地址）时退回视口里第一条数据行。
	dump::Row row;
	int referenceLine = -1;
	if (caretLine >= firstDoc && caretLine <= lastDoc
		&& caretLine > m_dumpStructure.headerEndLine) {
		row = dataRow(caretLine);
		if (row.valid)
			referenceLine = caretLine;
	}
	if (referenceLine < 0) {
		const int begin = std::max(firstDoc, m_dumpStructure.headerEndLine + 1);
		for (int line = begin; line <= lastDoc; ++line) {
			row = dataRow(line);
			if (row.valid) {
				referenceLine = line;
				break;
			}
		}
	}
	if (referenceLine < 0) {
		m_dumpRuler->setColumns({}, 0);
		return;
	}

	const QString lineText = lineTextAt(referenceLine);
	const QVector<int> offsets = utf8ByteOffsets(lineText);
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, referenceLine));
	const int caretInLine = referenceLine == caretLine ? caretPos - lineStart : -1;
	QVector<DumpColumnRuler::Column> columns;
	columns.reserve(row.values.size());
	int highlighted = 0;
	for (int k = 0; k < row.values.size(); ++k) {
		const dump::RowToken &token = row.values.at(k);
		if (token.start < 0 || token.start + token.length >= offsets.size())
			continue;
		const int byteStart = lineStart + offsets.at(token.start);
		const int byteEnd = lineStart + offsets.at(token.start + token.length);
		DumpColumnRuler::Column column;
		column.start = static_cast<int>(send(SCI_POINTXFROMPOSITION, 0, byteStart));
		column.end = static_cast<int>(send(SCI_POINTXFROMPOSITION, 0, byteEnd));
		column.number = k + 1;
		column.even = (k % 2 == 0);
		if (column.end <= column.start)
			column.end = column.start + 1;
		columns.append(column);
		if (caretInLine >= byteStart - lineStart && caretInLine < byteEnd - lineStart)
			highlighted = k + 1;
	}
	m_dumpRuler->setColumns(columns, highlighted);
}

void EditorView::applyConfigConditionals(const QString &text, bool fileList) {
	QVector<project::FileListLineState> states;
	if (fileList) {
		const QString documentDir = m_filePath.isEmpty() ? QDir::currentPath()
			: QFileInfo(m_filePath).absolutePath();
		project::EnvExpander env(m_fileListProject.projectDir.isEmpty()
			? documentDir : m_fileListProject.projectDir, m_fileListProject.env);
		project::FileListOptions options;
		options.evaluateConditionals = m_fileListEvaluate;
		options.predefined = m_fileListProject.defines;
		states = project::analyzeFileList(text, m_filePath,
			m_fileListProject.baseDir.isEmpty() ? documentDir : m_fileListProject.baseDir,
			m_fileListProject.filelistRelativeToFile, env, options).lines;
	}
	QVector<hdl::ConditionalLine> lines(states.size());
	m_lineNotes.clear();
	for (int i = 0; i < states.size(); ++i) {
		const auto &state = states.at(i);
		hdl::ConditionalLine &line = lines[i];
		line.directive = state.directive;
		line.hint = state.hint;
		line.kind = state.active ? hdl::ConditionalLineKind::Active
			: hdl::ConditionalLineKind::Inactive;
		if (!state.warnings.isEmpty())
			m_lineNotes.append({i, state.warnings.join(QLatin1Char('\n'))});
	}
	setConditionalLines(lines, m_fileListEvaluate && m_fileListDim,
		m_fileListEvaluate && m_fileListDim);

	const int lineCount = static_cast<int>(send(SCI_GETLINECOUNT));
	for (int line = 0; line < lineCount; ++line) {
		const bool known = line < states.size();
		const int level = known ? states.at(line).foldLevel : 0;
		const bool header = known && states.at(line).header;
		const int oldLevel = static_cast<int>(send(SCI_GETFOLDLEVEL, line));
		if (!header && (oldLevel & SC_FOLDLEVELHEADERFLAG)
			&& !send(SCI_GETFOLDEXPANDED, line))
			send(SCI_FOLDLINE, line, SC_FOLDACTION_EXPAND);
		send(SCI_SETFOLDLEVEL, static_cast<uptr_t>(line),
			static_cast<uptr_t>((SC_FOLDLEVELBASE + level)
				| (header ? SC_FOLDLEVELHEADERFLAG : 0)));
	}
}

void EditorView::applyConfigLineNotes() {
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	send(SCI_SETINDICATORCURRENT, kConfigNoteIndicator, 0);
	send(SCI_INDICATORCLEARRANGE, 0, length);
	const int lineCount = static_cast<int>(send(SCI_GETLINECOUNT));
	for (const LineNote &note : m_lineNotes) {
		if (note.line < 0 || note.line >= lineCount || note.text.isEmpty())
			continue;
		const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(note.line)));
		const int lineEnd = static_cast<int>(send(SCI_GETLINEENDPOSITION,
			static_cast<uptr_t>(note.line)));
		int start = lineStart;
		while (start < lineEnd) {
			const char ch = static_cast<char>(send(SCI_GETCHARAT, static_cast<uptr_t>(start)));
			if (ch != ' ' && ch != '\t')
				break;
			++start;
		}
		if (lineEnd <= start)
			continue;
		send(SCI_SETINDICATORCURRENT, kConfigNoteIndicator, 0);
		send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(start),
			static_cast<sptr_t>(lineEnd - start));
	}
}

void EditorView::setFileListContext(const project::ProjectConfig &project, bool evaluate, bool dim) {
	m_fileListProject = project;
	m_fileListEvaluate = evaluate;
	m_fileListDim = dim;
	scheduleConfigRestyle();
}

QSet<QString> EditorView::knownEnvironmentNames() const {
	// 与 EnvExpander::lookup 同源：项目 -env、本文件内定义、进程环境，外加内置 PROJECT_DIR。
	QSet<QString> known = m_projectEnvNames;
	known.insert(QStringLiteral("PROJECT_DIR"));
	for (const QString &name : config::declaredVariableNames(documentText(),
		m_languageKey == QLatin1String("filelist")))
		known.insert(name);
	for (const QString &entry : QProcessEnvironment::systemEnvironment().toStringList()) {
		const int equal = entry.indexOf(QLatin1Char('='));
		if (equal > 0)
			known.insert(entry.left(equal));
	}
	return known;
}

int EditorView::configMarkAt(int position) const {
	for (int i = 0; i < m_variableMarks.size(); ++i) {
		const VariableMark &mark = m_variableMarks.at(i);
		if (position >= mark.start && position < mark.start + mark.length)
			return i;
	}
	return -1;
}

void EditorView::updateConfigTip(const QPoint &viewPos) {
	if (!m_configStyled)
		return;
	const int position = positionFromPoint(viewPos);
	QString text;
	if (position >= 0) {
		const int mark = configMarkAt(position);
		if (mark >= 0) {
			const QString name = m_variableMarks.at(mark).name;
			text = QStringLiteral("未定义环境变量 $%1\n"
				"进程环境、项目 -env 与本文件定义里都没有 %1").arg(name);
		} else {
			const int line = lineAtPosition(position);
			for (const LineNote &note : m_lineNotes) {
				if (note.line == line && !note.text.isEmpty()) {
					text = note.text;
					break;
				}
			}
		}
	}
	if (text.isEmpty()) {
		m_configTipTimer->stop();
		m_configTipText.clear();
		hideConfigTip();
		return;
	}
	if (text == m_configTipText)
		return;
	m_configTipText = text;
	m_configTipGlobal = viewport()->mapToGlobal(viewPos);
	hideConfigTip();
	m_configTipTimer->start();
}

void EditorView::hideConfigTip() {
	if (m_configTipShown) {
		QToolTip::hideText();
		m_configTipShown = false;
	}
}

void EditorView::insertEnvDefinition(const QString &name) {
	const int position = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int line = static_cast<int>(send(SCI_LINEFROMPOSITION,
		static_cast<uptr_t>(position), 0));
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(line), 0));
	const QByteArray utf8 = QStringLiteral("-env %1=\n").arg(name).toUtf8();
	send(SCI_BEGINUNDOACTION, 0, 0);
	send(SCI_INSERTTEXT, static_cast<uptr_t>(lineStart),
		reinterpret_cast<sptr_t>(utf8.constData()));
	const int caret = lineStart + static_cast<int>(utf8.size()) - 1;
	send(SCI_SETSEL, static_cast<uptr_t>(caret), static_cast<sptr_t>(caret));
	send(SCI_ENDUNDOACTION, 0, 0);
}

void EditorView::setProjectEnvironmentNames(const QStringList &names) {
	QSet<QString> resolved;
	for (const QString &name : names)
		resolved.insert(name);
	if (resolved == m_projectEnvNames)
		return;
	m_projectEnvNames = resolved;
	scheduleConfigRestyle();
}

void EditorView::applyTheme() {
	static const auto styleColour = [](const QColor &color) {
		return colour(color.red(), color.green(), color.blue());
	};
	const EditorThemeColors &c = m_theme;
	send(SCI_STYLESETFORE, STYLE_DEFAULT, styleColour(c.foreground));
	send(SCI_STYLESETBACK, STYLE_DEFAULT, styleColour(c.background));
	auto applyStyles = [&](const QVector<StyleEntry> &entries) {
		for (const StyleEntry &entry : entries) {
			send(SCI_STYLESETFORE, entry.style, styleColour(entry.color));
			send(SCI_STYLESETBACK, entry.style, styleColour(c.background));
			send(SCI_STYLESETBOLD, entry.style, entry.bold ? 1 : 0);
			send(SCI_STYLESETITALIC, entry.style, entry.italic ? 1 : 0);
		}
	};

	if (lang::isHdl(m_languageKey) || m_languageKey.isEmpty()) {
		// HDL 取色表与悬停片段同源，见 editor/SnippetHighlight.cpp 的 hdlLexerStyleEntries。
		applyStyles(hdlLexerStyleEntries(c));
		send(SCI_STYLESETFORE, kPortKeywordStyle, styleColour(c.keyword));
		send(SCI_STYLESETBACK, kPortKeywordStyle, styleColour(c.background));
		send(SCI_STYLESETBOLD, kPortKeywordStyle, 1);
		send(SCI_STYLESETITALIC, kPortKeywordStyle, 0);
	} else if (m_languageKey == QLatin1String("markdown")) {
		for (int i = SCE_MARKDOWN_HEADER1; i <= SCE_MARKDOWN_HEADER6; ++i) {
			send(SCI_STYLESETFORE, i, styleColour(c.keyword));
			send(SCI_STYLESETBOLD, i, 1);
		}
		applyStyles({
			{ SCE_MARKDOWN_STRONG1, c.foreground, true, false },
			{ SCE_MARKDOWN_STRONG2, c.foreground, true, false },
			{ SCE_MARKDOWN_EM1, c.foreground, false, true },
			{ SCE_MARKDOWN_EM2, c.foreground, false, true },
			{ SCE_MARKDOWN_LINK, c.keyword2, false, false },
			{ SCE_MARKDOWN_BLOCKQUOTE, c.comment, false, true },
			{ SCE_MARKDOWN_CODE, c.string, false, false },
			{ SCE_MARKDOWN_CODE2, c.string, false, false },
			{ SCE_MARKDOWN_CODEBK, c.string, false, false },
		});
	} else if (m_languageKey == QLatin1String("python")) {
		applyStyles({
			{ SCE_P_DEFAULT, c.foreground, false, false },
			{ SCE_P_COMMENTLINE, c.comment, false, true },
			{ SCE_P_COMMENTBLOCK, c.comment, false, true },
			{ SCE_P_NUMBER, c.number, false, false },
			{ SCE_P_STRING, c.string, false, false },
			{ SCE_P_CHARACTER, c.string, false, false },
			{ SCE_P_TRIPLE, c.string, false, false },
			{ SCE_P_TRIPLEDOUBLE, c.string, false, false },
			{ SCE_P_FSTRING, c.string, false, false },
			{ SCE_P_FCHARACTER, c.string, false, false },
			{ SCE_P_FTRIPLE, c.string, false, false },
			{ SCE_P_FTRIPLEDOUBLE, c.string, false, false },
			{ SCE_P_WORD, c.keyword, true, false },
			{ SCE_P_WORD2, c.keyword2, false, false },
			{ SCE_P_CLASSNAME, c.keyword2, true, false },
			{ SCE_P_DEFNAME, c.keyword3, true, false },
			{ SCE_P_OPERATOR, c.operatorColor, false, false },
			{ SCE_P_IDENTIFIER, c.identifier, false, false },
			{ SCE_P_DECORATOR, c.preprocessor, false, false },
			{ SCE_P_ATTRIBUTE, c.user, false, false },
			{ SCE_P_STRINGEOL, c.stringEol, false, false },
		});
	} else if (m_languageKey == QLatin1String("tcl")) {
		applyStyles({
			{ SCE_TCL_DEFAULT, c.foreground, false, false },
			{ SCE_TCL_COMMENT, c.comment, false, true },
			{ SCE_TCL_COMMENTLINE, c.comment, false, true },
			{ SCE_TCL_COMMENT_BOX, c.commentDoc, false, true },
			{ SCE_TCL_BLOCK_COMMENT, c.comment, false, true },
			{ SCE_TCL_NUMBER, c.number, false, false },
			{ SCE_TCL_WORD, c.keyword, true, false },
			{ SCE_TCL_WORD2, c.keyword2, false, false },
			{ SCE_TCL_WORD3, c.keyword3, false, false },
			{ SCE_TCL_WORD4, c.keyword3, false, false },
			{ SCE_TCL_WORD5, c.keyword3, false, false },
			{ SCE_TCL_WORD6, c.keyword3, false, false },
			{ SCE_TCL_WORD7, c.keyword3, false, false },
			{ SCE_TCL_WORD8, c.keyword3, false, false },
			{ SCE_TCL_IN_QUOTE, c.string, false, false },
			{ SCE_TCL_WORD_IN_QUOTE, c.keyword2, false, false },
			{ SCE_TCL_OPERATOR, c.operatorColor, false, false },
			{ SCE_TCL_IDENTIFIER, c.identifier, false, false },
			{ SCE_TCL_SUBSTITUTION, c.user, false, false },
			{ SCE_TCL_MODIFIER, c.preprocessor, false, false },
			{ SCE_TCL_EXPAND, c.user, false, false },
		});
	} else if (m_languageKey == QLatin1String("shell")) {
		applyStyles({
			{ SCE_SH_DEFAULT, c.foreground, false, false },
			{ SCE_SH_ERROR, c.braceBadFore, false, false },
			{ SCE_SH_COMMENTLINE, c.comment, false, true },
			{ SCE_SH_NUMBER, c.number, false, false },
			{ SCE_SH_WORD, c.keyword, true, false },
			{ SCE_SH_STRING, c.string, false, false },
			{ SCE_SH_CHARACTER, c.string, false, false },
			{ SCE_SH_OPERATOR, c.operatorColor, false, false },
			{ SCE_SH_IDENTIFIER, c.identifier, false, false },
			{ SCE_SH_SCALAR, c.user, false, false },
			{ SCE_SH_PARAM, c.user, false, false },
			{ SCE_SH_BACKTICKS, c.string, false, false },
			{ SCE_SH_HERE_DELIM, c.commentDoc, false, false },
			{ SCE_SH_HERE_Q, c.string, false, false },
		});
	} else if (m_languageKey == QLatin1String("yaml")) {
		applyStyles({
			{ SCE_YAML_DEFAULT, c.foreground, false, false },
			{ SCE_YAML_COMMENT, c.comment, false, true },
			{ SCE_YAML_IDENTIFIER, c.identifier, false, false },
			{ SCE_YAML_KEYWORD, c.keyword, true, false },
			{ SCE_YAML_NUMBER, c.number, false, false },
			{ SCE_YAML_REFERENCE, c.user, false, false },
			{ SCE_YAML_DOCUMENT, c.preprocessor, true, false },
			{ SCE_YAML_TEXT, c.string, false, false },
			{ SCE_YAML_ERROR, c.braceBadFore, false, false },
			{ SCE_YAML_OPERATOR, c.operatorColor, false, false },
		});
	}

	if (m_configStyled) {
		// 项目配置/文件列表：选项名像关键字，未知选项用错误色，$变量沿用预处理色。
		applyStyles({
			{ kConfigStyleBase + config::CommentStyle, c.comment, false, true },
			{ kConfigStyleBase + config::OptionStyle, c.keyword, true, false },
			{ kConfigStyleBase + config::UnknownOptionStyle, c.braceBadFore, true, false },
			{ kConfigStyleBase + config::VariableStyle, c.preprocessor, false, false },
			{ kConfigStyleBase + config::UnknownVariableStyle, c.braceBadFore, false, false },
			{ kConfigStyleBase + config::StringStyle, c.string, false, false },
			{ kConfigStyleBase + config::ValueStyle, c.identifier, false, false },
		});
	}

	if (m_logStyled) {
		// 日志：严重度沿用语义档位文字色；时间/标签/提示符取现有语法色，不新增锚点。
		applyStyles({
			{ kLogStyleBase + log::InfoPrefixStyle, c.semanticInfo, false, false },
			{ kLogStyleBase + log::TimeStyle, c.number, false, false },
			{ kLogStyleBase + log::IdStyle, c.keyword3, false, false },
			{ kLogStyleBase + log::PromptStyle, c.keyword2, false, false },
			{ kLogStyleBase + log::RuleStyle, c.comment, false, false },
			{ kLogStyleBase + log::PathStyle, c.input, false, false },
			{ kLogStyleBase + log::KeywordStyle, c.keyword, false, false },
			{ kLogStyleBase + log::OptionStyle, c.keyword2, false, false },
			{ kLogStyleBase + log::ArgPathStyle, c.comment, false, false },
			{ kLogStyleBase + log::SuccessStyle, c.string, false, false },
			{ kLogStyleBase + log::SuccessBoldStyle, c.semanticSuccess, true, false },
			{ kLogStyleBase + log::WarningStyle, c.semanticWarning, false, false },
			{ kLogStyleBase + log::WarningBoldStyle, c.semanticWarning, true, false },
			{ kLogStyleBase + log::ErrorStyle, c.semanticError, false, false },
			{ kLogStyleBase + log::ErrorBoldStyle, c.semanticError, true, false },
		});
	}

	if (m_dumpStyled) {
		// 结构体转储：头部沿用注释/类型语法色；数据列用蓝紫双色分列，
		// X 占位沿用同列底色以保证列对齐可读（见 dumpPalette）。
		applyStyles({
			{ kDumpStyleBase + dump::StyleComment, c.comment, false, true },
			{ kDumpStyleBase + dump::StyleStructName, c.className, true, false },
			{ kDumpStyleBase + dump::StyleFieldKeyword, c.keyword, true, false },
			{ kDumpStyleBase + dump::StyleFieldIndex, c.number, false, false },
			{ kDumpStyleBase + dump::StyleFieldName, c.identifier, false, false },
			{ kDumpStyleBase + dump::StyleTypeHint, c.className, false, true },
			{ kDumpStyleBase + dump::StyleBitToken, c.user, false, false },
			{ kDumpStyleBase + dump::StyleBitWidth, c.number, false, false },
			{ kDumpStyleBase + dump::StyleTokenEven, c.foreground, false, false },
			{ kDumpStyleBase + dump::StyleTokenOdd, c.foreground, false, false },
			{ kDumpStyleBase + dump::StyleUnknownEven, c.comment, false, false },
			{ kDumpStyleBase + dump::StyleUnknownOdd, c.comment, false, false },
			{ kDumpStyleBase + dump::StyleAddr, c.preprocessor, false, false },
			{ kDumpStyleBase + dump::StyleAnnoKey, c.keyword3, false, false },
			{ kDumpStyleBase + dump::StyleAnnoValue, c.string, false, false },
		});
		const DumpPalette palette = dumpPalette(c);
		const int evenStyles[] = {dump::StyleTokenEven, dump::StyleUnknownEven};
		const int oddStyles[] = {dump::StyleTokenOdd, dump::StyleUnknownOdd};
		for (const int style : evenStyles)
			send(SCI_STYLESETBACK, kDumpStyleBase + style, styleColour(palette.evenBack));
		for (const int style : oddStyles)
			send(SCI_STYLESETBACK, kDumpStyleBase + style, styleColour(palette.oddBack));
		send(SCI_STYLESETUNDERLINE, kDumpStyleBase + dump::StyleTokenOdd, 0);
		send(SCI_STYLESETUNDERLINE, kDumpStyleBase + dump::StyleUnknownOdd, 0);
	}

	send(SCI_STYLESETFORE, STYLE_LINENUMBER, styleColour(c.lineNumberFore));
	send(SCI_STYLESETBACK, STYLE_LINENUMBER, styleColour(c.lineNumberBack));
	send(SCI_STYLESETFORE, STYLE_BRACELIGHT, styleColour(c.braceLightFore));
	send(SCI_STYLESETBACK, STYLE_BRACELIGHT, styleColour(c.braceLightBack));
	send(SCI_STYLESETFORE, STYLE_BRACEBAD, styleColour(c.braceBadFore));
	send(SCI_STYLESETBACK, STYLE_BRACEBAD, styleColour(c.braceBadBack));
	send(SCI_SETCARETLINEBACK, styleColour(c.caretLine));
	send(SCI_SETSELBACK, 1, styleColour(c.selection));
	// 失焦时 Scintilla 默认用不透明灰 (#808080) 画选区，查找时正则命中整行会把文字压灰。
	// 取选区色与底色的中间值：保持可读，又不与命中段本身的选区色撞成一片。
	const QColor inactiveSelection(
		(c.selection.red() + c.background.red()) / 2,
		(c.selection.green() + c.background.green()) / 2,
		(c.selection.blue() + c.background.blue()) / 2);
	const long inactiveSelectionRgba = inactiveSelection.red()
		| (inactiveSelection.green() << 8) | (inactiveSelection.blue() << 16)
		| (0xffL << 24);
	send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_BACK, inactiveSelectionRgba);
	send(SCI_SETELEMENTCOLOUR, SC_ELEMENT_SELECTION_INACTIVE_ADDITIONAL_BACK,
		inactiveSelectionRgba);
	send(SCI_SETCARETFORE, styleColour(c.foreground));
	// 端口/方向信号：输入/输出/inout 使用不同 TEXTFORE 指示器，头文件与正文同名同色；
	// 参数名单独用一个指示器，避免和信号名混色。
	const int portIndicators[] = {kPortInputIndicator, kPortOutputIndicator, kPortInoutIndicator};
	const QColor portColors[] = {c.input, c.output, c.inout};
	for (int i = 0; i < 3; ++i) {
		send(SCI_INDICSETSTYLE, portIndicators[i], INDIC_TEXTFORE);
		send(SCI_INDICSETFORE, portIndicators[i], styleColour(portColors[i]));
	}
	send(SCI_INDICSETSTYLE, kParamIndicator, INDIC_TEXTFORE);
	send(SCI_INDICSETFORE, kParamIndicator, styleColour(c.parameter));
	// 隐式线网：页边竖条 + 点线下划线属于「标记」，取全主题一致的鲜艳锚点，
	// 不是文字口径的推导色（双标规则见 docs/语义色档位.md）。
	const QColor implicitMark = semanticMarkColor(SemanticTier::Notice);
	const long implicitMarkColour = colour(implicitMark.red(), implicitMark.green(),
		implicitMark.blue());
	send(SCI_MARKERSETFORE, kImplicitMarker, implicitMarkColour);
	send(SCI_MARKERSETBACK, kImplicitMarker, implicitMarkColour);
	// 问题面板四档：取标记口径的鲜艳锚点（与文字口径分开），一行只显示最高档。
	const SemanticTier problemTiers[] = {SemanticTier::Error, SemanticTier::Warning,
		SemanticTier::Notice, SemanticTier::Info};
	for (int i = 0; i < 4; ++i) {
		const QColor tierColour = semanticMarkColor(problemTiers[i]);
		const long markerColour = colour(tierColour.red(), tierColour.green(),
			tierColour.blue());
		send(SCI_MARKERSETFORE, kProblemMarkerError + i, markerColour);
		send(SCI_MARKERSETBACK, kProblemMarkerError + i, markerColour);
	}
	send(SCI_INDICSETSTYLE, kImplicitIndicator, INDIC_DOTS);
	send(SCI_INDICSETUNDER, kImplicitIndicator, 1);
	send(SCI_INDICSETFORE, kImplicitIndicator, implicitMarkColour);
	// 改动脉条三色（标记口径，light/dark 双表，不进 EditorThemeColors）：
	// 橙=与磁盘不同（含改回旧版），绿=改过且已保存，蓝=退回载入时内容（仅文件脏时可见）。
	// 初值取上游 ViewStyle.cxx 默认（21 号上游即青蓝），深色底适当提亮；
	// 与语义四档（红/玫紫/青蓝/灰蓝）的分工见 docs/语义色档位.md。
	const bool darkHistory = c.background.lightness() < 128;
	const QColor historyModified = darkHistory
		? QColor(0xff, 0x9a, 0x40) : QColor(0xff, 0x80, 0x00);
	const QColor historySaved = darkHistory
		? QColor(0x00, 0xc0, 0x60) : QColor(0x00, 0xa0, 0x00);
	const QColor historyReverted = darkHistory
		? QColor(0x6c, 0xc3, 0xe0) : QColor(0x3d, 0x9c, 0xc2);
	// SC_MARK_BAR 是「back 填充 + fore 描边」：只设 back 会在深色主题留下默认浅色边框。
	const int modifiedMarkers[] = {SC_MARKNUM_HISTORY_MODIFIED,
		SC_MARKNUM_HISTORY_REVERTED_TO_MODIFIED};
	for (int marker : modifiedMarkers) {
		send(SCI_MARKERSETBACK, marker, styleColour(historyModified));
		send(SCI_MARKERSETFORE, marker, styleColour(historyModified));
	}
	send(SCI_MARKERSETBACK, SC_MARKNUM_HISTORY_SAVED, styleColour(historySaved));
	send(SCI_MARKERSETFORE, SC_MARKNUM_HISTORY_SAVED, styleColour(historySaved));
	send(SCI_MARKERSETBACK, SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN,
		styleColour(historyReverted));
	send(SCI_MARKERSETFORE, SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN,
		styleColour(historyReverted));
	// 语义名称：类名/UVM 基类/类实例/UVM 常量/函数任务名（只新增，不改现有语法色）。
	const int semanticIndicators[] = {kClassNameIndicator, kUvmBaseIndicator,
		kClassInstanceIndicator, kUvmConstantIndicator, kRoutineIndicator};
	const QColor semanticColors[] = {c.className, c.uvmBaseClass, c.classInstance,
		c.uvmConstant, c.routineName};
	for (int i = 0; i < 5; ++i) {
		if (!semanticColors[i].isValid())
			continue;
		send(SCI_INDICSETSTYLE, semanticIndicators[i], INDIC_TEXTFORE);
		send(SCI_INDICSETFORE, semanticIndicators[i], styleColour(semanticColors[i]));
	}
	// 选中标识符的其他出现处：半透明底色，与当前选区颜色区分。
	send(SCI_INDICSETSTYLE, kOccurrenceIndicator, INDIC_STRAIGHTBOX);
	send(SCI_INDICSETFORE, kOccurrenceIndicator, styleColour(c.occurrence));
	send(SCI_INDICSETALPHA, kOccurrenceIndicator, 96);
	send(SCI_INDICSETOUTLINEALPHA, kOccurrenceIndicator, 0);
	// begin/end 按配对轮换颜色；同一对同色，嵌套对换色。
	const bool darkBackground = c.background.lightness() < 128;
	for (int i = 0; i < kPinCount; ++i) {
		send(SCI_INDICSETSTYLE, kPinBase + i, INDIC_STRAIGHTBOX);
		send(SCI_INDICSETUNDER, kPinBase + i, 1);
		send(SCI_INDICSETFORE, kPinBase + i, styleColour(beginEndColor(i, darkBackground)));
		send(SCI_INDICSETALPHA, kPinBase + i, 76);
		send(SCI_INDICSETOUTLINEALPHA, kPinBase + i, 160);
	}
	// YAML 编辑期诊断：错误红色波浪线，警告琥珀色下划线。
	send(SCI_INDICSETSTYLE, kYamlErrorIndicator, INDIC_SQUIGGLE);
	send(SCI_INDICSETFORE, kYamlErrorIndicator, styleColour(c.braceBadFore));
	send(SCI_INDICSETSTYLE, kYamlWarningIndicator, INDIC_PLAIN);
	send(SCI_INDICSETFORE, kYamlWarningIndicator,
		styleColour(darkBackground ? QColor(0xe0, 0xb0, 0x40) : QColor(0xb0, 0x70, 0x00)));
	// 未定义环境变量：红色波浪线，和 YAML 错误同形但用独立指示器，避免互相清除。
	send(SCI_INDICSETSTYLE, kConfigVariableIndicator, INDIC_SQUIGGLE);
	send(SCI_INDICSETFORE, kConfigVariableIndicator, styleColour(c.braceBadFore));
	// 配置文件行级提示（引用路径不存在）：琥珀色波浪线，与 YAML 警告同色系。
	send(SCI_INDICSETSTYLE, kConfigNoteIndicator, INDIC_SQUIGGLE);
	send(SCI_INDICSETFORE, kConfigNoteIndicator,
		styleColour(darkBackground ? QColor(0xe0, 0xb0, 0x40) : QColor(0xb0, 0x70, 0x00)));
	for (int offset = 0; offset < kBeginEndColorCount; ++offset) {
		const int indicator = kBeginEndIndicatorBase + offset;
		send(SCI_INDICSETSTYLE, indicator, INDIC_TEXTFORE);
		send(SCI_INDICSETFORE, indicator,
			styleColour(beginEndColor(offset, darkBackground)));
	}
	for (int offset = 0; offset < kBracketColorCount; ++offset) {
		const int indicator = kBracketIndicatorBase + offset;
		send(SCI_INDICSETSTYLE, indicator, INDIC_TEXTFORE);
		send(SCI_INDICSETFORE, indicator,
			styleColour(beginEndColor(offset, darkBackground)));
	}
	send(SCI_INDICSETSTYLE, kBracketErrorTextIndicator, INDIC_TEXTFORE);
	send(SCI_INDICSETFORE, kBracketErrorTextIndicator, styleColour(c.braceBadFore));
	send(SCI_INDICSETSTYLE, kBracketErrorSquiggleIndicator, INDIC_SQUIGGLE);
	send(SCI_INDICSETFORE, kBracketErrorSquiggleIndicator, styleColour(c.braceBadFore));
	const QColor foldFill = c.foldHi.darker(108);
	const QColor foldGlyph = c.lineNumberFore.darker(120);
	const QColor foldGuide = c.foldHi.darker(112);
	for (int marker = SC_MARKNUM_FOLDEREND; marker <= SC_MARKNUM_FOLDEROPEN; ++marker) {
		const bool guide = marker == SC_MARKNUM_FOLDERMIDTAIL
			|| marker == SC_MARKNUM_FOLDERTAIL || marker == SC_MARKNUM_FOLDERSUB;
		send(SCI_MARKERSETFORE, marker, styleColour(guide ? foldGuide : foldFill));
		send(SCI_MARKERSETBACK, marker, styleColour(guide ? foldGuide : foldGlyph));
	}
	send(SCI_SETFOLDMARGINCOLOUR, 1, styleColour(c.foldBack));
	// 折叠栏背景取同一个颜色，避免 Scintilla 的双色点阵纹理。
	send(SCI_SETFOLDMARGINHICOLOUR, 1, styleColour(c.foldBack));
	// 任务标签：加粗、正体（注释本身可能斜体），颜色按优先级取语义档位；
	// 低优先级用提示蓝，避免与注释文字同色。
	const struct TaskTagStyle {
		int style;
		QColor color;
	} taskTagStyles[] = {
		{kTaskTagHighStyle, c.semanticError},
		{kTaskTagMediumStyle, c.semanticWarning},
		{kTaskTagLowStyle, c.semanticNotice},
	};
	for (const TaskTagStyle &entry : taskTagStyles) {
		send(SCI_STYLESETFORE, entry.style, styleColour(entry.color));
		send(SCI_STYLESETBACK, entry.style, styleColour(c.background));
		send(SCI_STYLESETBOLD, entry.style, 1);
		send(SCI_STYLESETITALIC, entry.style, 0);
	}
	updateDumpRulerAppearance();
}

void EditorView::setTheme(const EditorThemeColors &colors) {
	m_theme = colors;
	applyTheme();
	if (m_minimap) {
		m_minimap->setTheme(m_theme.background, m_theme.foreground, m_theme.selection);
		refreshMinimapMarks();
		if (m_minimapMode == MinimapMode::Map)
			scheduleMinimapRebuild(0);
	}
	m_portTimer->start(0);
}

void EditorView::setCandidateTheme(const CandidateThemeColors &colors) {
	if (m_popup)
		m_popup->setThemeColors(colors);
}

QString EditorView::applyBundledFont() {
	BundledFont::install();
	m_resolvedFamily = resolveFamily(m_fontFamily);
	applyFontToStyles();
	return m_resolvedFamily;
}

void EditorView::setFontFamily(const QString &family) {
	m_fontFamily = family.trimmed();
	// 启动时恢复的系统字体在 Qt5/basic font DB 下可能还没注册，先触发目录回退扫描。
	if (!m_fontFamily.isEmpty())
		SystemFonts::ensureFamilyRegistered(m_fontFamily);
	const QString resolved = resolveFamily(m_fontFamily);
	if (!m_fontFamily.isEmpty() && resolved.compare(m_fontFamily, Qt::CaseInsensitive) != 0)
		emit noticeText(QStringLiteral("字体“%1”不可用，已回退到随包字体").arg(m_fontFamily));
	m_resolvedFamily = resolved;
	applyFontToStyles();
}

QString EditorView::resolveFamily(const QString &preferred) const {
	const QString wanted = preferred.trimmed();
	if (!wanted.isEmpty()) {
		QFontDatabase database;
		const QStringList families = database.families();
		if (families.contains(wanted))
			return wanted;
		for (const QString &family : families) {
			if (family.compare(wanted, Qt::CaseInsensitive) == 0)
				return family;
		}
	}
	const QString bundled = BundledFont::resolvedFamily(m_pointSize);
	return bundled.isEmpty() ? QStringLiteral("Monospace") : bundled;
}

QString EditorView::resolvedFontFamily() const {
	if (!m_resolvedFamily.isEmpty())
		return m_resolvedFamily;
	return resolveFamily(m_fontFamily);
}

void EditorView::setLineNumbersVisible(bool visible) {
	m_lineNumbersVisible = visible;
	updateLineNumberMargin();
}

void EditorView::setHighlightCurrentLine(bool enabled) {
	m_highlightCurrentLine = enabled;
	send(SCI_SETCARETLINEVISIBLE, enabled ? 1 : 0);
}

void EditorView::setShowWhitespace(bool enabled) {
	m_showWhitespace = enabled;
	send(SCI_SETVIEWWS, enabled ? SCWS_VISIBLEALWAYS : SCWS_INVISIBLE);
}

void EditorView::setShowIndentGuides(bool enabled) {
	m_showIndentGuides = enabled;
	send(SCI_SETINDENTATIONGUIDES, enabled ? SC_IV_REAL : SC_IV_NONE);
}

void EditorView::setPointSize(int points) {
	m_pointSize = std::clamp(points, 8, 36);
	m_resolvedFamily = resolveFamily(m_fontFamily);
	applyFontToStyles();
	updateMinimapViewport();
	update();
}

void EditorView::setLineSpacingFactor(qreal factor) {
	m_lineSpacing = std::clamp<double>(factor, 1.0, 2.0);

	// 以无额外间距的行高为基准分配上/下延伸，避免字符与候选栏裁切。
	send(SCI_SETEXTRAASCENT, 0);
	send(SCI_SETEXTRADESCENT, 0);
	const int baseHeight = static_cast<int>(send(SCI_TEXTHEIGHT, 0));

	const int extra = std::max(0, static_cast<int>(std::lround(baseHeight * (m_lineSpacing - 1.0))));
	const int ascentShare = extra * 4 / 10;
	send(SCI_SETEXTRAASCENT, ascentShare);
	send(SCI_SETEXTRADESCENT, extra - ascentShare);

	updateMinimapViewport();
	update();
}

void EditorView::setUseTabs(bool useTabs) {
	m_useTabs = useTabs;
	send(SCI_SETUSETABS, m_useTabs ? 1 : 0);
}

void EditorView::setTabWidth(int width) {
	m_tabWidth = std::clamp(width, 2, 16);
	send(SCI_SETTABWIDTH, m_tabWidth);
}

void EditorView::setIndentWidth(int width) {
	m_indentWidth = std::clamp(width, 2, 16);
	send(SCI_SETINDENT, m_indentWidth);
}

void EditorView::setDocumentText(const QString &text) {
	m_pinnedSignals.clear();
	endSnippet();
	// 整体换文本会清掉 Scintilla 的 marker；不能让下面按旧缓存判断“无需重画”。
	// 显式清条并把列宽收回，后续由问题刷新/隐式重算按新内容重新添加。
	for (int marker = kImplicitMarker; marker <= kProblemMarkerInfo; ++marker)
		send(SCI_MARKERDELETEALL, marker);
	send(SCI_SETMARGINWIDTHN, kMarginImplicit, 0);
	m_marginBarMarkers.clear();
	m_problemSeverityByLine.clear();
	const bool wasProtected = m_writeProtected;
	if (wasProtected)
		send(SCI_SETREADONLY, 0);
	const QByteArray utf8 = text.toUtf8();
	// 换文档前先停用改动脉条，避免 SETTEXT 整体替换被记成一次大改动；
	// SETSAVEPOINT 之后由 applyChangeHistory 按设置与撤销栈状态重新启用。
	send(SCI_SETCHANGEHISTORY, SC_CHANGE_HISTORY_DISABLED);
	send(SCI_SETTEXT, static_cast<uptr_t>(utf8.size()), reinterpret_cast<sptr_t>(utf8.constData()));
	send(SCI_EMPTYUNDOBUFFER);
	send(SCI_SETSAVEPOINT);
	applyChangeHistory();
	send(SCI_GOTOPOS, 0);
	if (m_lexerInstalled) {
		// 文本是在词法器之后载入的：从头完整着色一次，避免后续行沿用错误行状态。
		send(SCI_COLOURISE, 0, -1);
	}
	updateLineNumberMargin();
	highlightDeclaredNames(&utf8);
	if (wasProtected)
		send(SCI_SETREADONLY, 1);
	// 首次装载时也广播一次，保证启动时直接打开的文件立即生成大纲。
	// 保证启动时直接打开的文件也会生成大纲。
	emit textModified();
}

void EditorView::setChangeHistoryEnabled(bool enabled) {
	if (m_changeHistoryEnabled == enabled)
		return;
	m_changeHistoryEnabled = enabled;
	applyChangeHistory();
}

// 改动脉条（Change History）：内核按「行 vs 磁盘」维护四态 marker（21–24），随滚动/折叠
// 自动布局。启用前提是撤销历史为空（Scintilla 约束）：载入路径 SETSAVEPOINT 之后满足；
// 会话中途改设置的文档保持原状（重开后生效），只有撤销/重做都为空的文档会即时启用/停用。
// 停用没有前置条件，但已画出的 marker 要显式清掉，否则残留在页边。
void EditorView::applyChangeHistory() {
	if (!m_changeHistoryEnabled) {
		// 历史 marker 是内核按 EditionAt 计算出来的，停用后即不再参与绘制，
		// 不需要（也不能）用 MARKERDELETEALL 清 21–24：22/23 在对比视图里另有用途。
		if (send(SCI_GETCHANGEHISTORY) != 0)
			send(SCI_SETCHANGEHISTORY, SC_CHANGE_HISTORY_DISABLED);
		send(SCI_SETMARGINWIDTHN, kMarginChangeHistory, 0);
		return;
	}
	if (send(SCI_GETCHANGEHISTORY) == 0) {
		if (send(SCI_CANUNDO) || send(SCI_CANREDO)) {
			send(SCI_SETMARGINWIDTHN, kMarginChangeHistory, 0);
			return;
		}
		send(SCI_SETCHANGEHISTORY,
			SC_CHANGE_HISTORY_ENABLED | SC_CHANGE_HISTORY_MARKERS);
	}
	send(SCI_SETMARGINWIDTHN, kMarginChangeHistory, kChangeHistoryMarginWidth);
	updateRevertedOriginMarker();
}

// 21 号「退回载入时内容」：文件干净时与磁盘一致，不显示；文件脏（典型是保存后又撤销
// 跨过保存点）时该行与磁盘不同，用回退蓝单独表示。保存/撤销跨保存点会触发
// SCN_SAVEPOINTREACHED/LEFT，由 ScintillaEditBase 转成 savePointChanged 信号。
void EditorView::updateRevertedOriginMarker() {
	if (!m_changeHistoryEnabled || send(SCI_GETCHANGEHISTORY) == 0)
		return;
	const bool dirty = send(SCI_GETMODIFY) != 0;
	send(SCI_MARKERDEFINE, SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN,
		dirty ? SC_MARK_BAR : SC_MARK_EMPTY);
}

void EditorView::replaceDocumentTextWithUndo(const QString &text) {
	if (!ensureWritable())
		return;
	const int anchor = static_cast<int>(send(SCI_GETANCHOR));
	const int caret = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int firstVisible = static_cast<int>(send(SCI_GETFIRSTVISIBLELINE));
	const QByteArray utf8 = text.toUtf8();
	send(SCI_BEGINUNDOACTION);
	const int oldLength = static_cast<int>(send(SCI_GETTEXTLENGTH));
	send(SCI_SETSEL, 0, oldLength);
	send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
	send(SCI_ENDUNDOACTION);
	// 整篇替换把“已着色到”清零，必须立即从头跑完词法器；否则随后
	// highlightDeclaredNames() 的关键字加粗会移动该位置，未重扫的行（典型是注释）
	// 会被增量词法扫描按旧行状态重新上色。
	if (m_lexerInstalled)
		send(SCI_COLOURISE, 0, -1);
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	send(SCI_SETSEL, std::min(anchor, length), std::min(caret, length));
	const int lineCount = std::max(1, static_cast<int>(send(SCI_GETLINECOUNT)));
	send(SCI_SETFIRSTVISIBLELINE, std::min(firstVisible, lineCount - 1));
}

void EditorView::expandVerilogAuto() {
	if (!ensureWritable())
		return;
	if (!lang::isHdl(m_languageKey)) {
		emit noticeText(QStringLiteral("Verilog AUTO 只适用于 Verilog/SystemVerilog 文件"));
		return;
	}
	const QString before = documentText();
	QGuiApplication::setOverrideCursor(Qt::WaitCursor);
	const auto_::AutoResult result = auto_::expandAuto(before, m_filePath, m_autoResolver,
		m_autoProject);
	QGuiApplication::restoreOverrideCursor();
	if (!result.markersFound) {
		emit noticeText(QStringLiteral("Verilog AUTO：当前文件没有 AUTO 注释"));
		return;
	}
	QString summary;
	if (result.text == before) {
		summary = result.expanded == 0
			? QStringLiteral("Verilog AUTO：没有需要生成的内容")
			: QStringLiteral("Verilog AUTO：内容已是最新");
	} else {
		replaceDocumentTextWithUndo(result.text);
		summary = QStringLiteral("Verilog AUTO：刷新 %1 处，声明 %2 条，连接 %3 条")
			.arg(result.expanded).arg(result.declarations).arg(result.connections);
	}
	if (!result.warnings.isEmpty()) {
		summary += QStringLiteral("；%1 条警告").arg(result.warnings.size());
		for (const QString &warning : result.warnings)
			summary += QLatin1Char('\n') + warning;
	}
	emit noticeText(summary);
}

void EditorView::deleteVerilogAuto() {
	if (!ensureWritable())
		return;
	if (!lang::isHdl(m_languageKey)) {
		emit noticeText(QStringLiteral("Verilog AUTO 只适用于 Verilog/SystemVerilog 文件"));
		return;
	}
	const auto_::AutoResult result = auto_::deleteAuto(documentText());
	if (!result.markersFound) {
		emit noticeText(QStringLiteral("Verilog AUTO：当前文件没有 AUTO 注释"));
		return;
	}
	if (result.removed == 0) {
		emit noticeText(QStringLiteral("Verilog AUTO：没有生成内容可删除"));
		return;
	}
	replaceDocumentTextWithUndo(result.text);
	emit noticeText(QStringLiteral("Verilog AUTO：已删除 %1 处生成内容（保留 AUTO 标记）")
		.arg(result.removed));
}

void EditorView::injectVerilogAuto() {
	if (!ensureWritable())
		return;
	if (!lang::isHdl(m_languageKey)) {
		emit noticeText(QStringLiteral("Verilog AUTO 只适用于 Verilog/SystemVerilog 文件"));
		return;
	}
	const QString before = documentText();
	QGuiApplication::setOverrideCursor(Qt::WaitCursor);
	const auto_::InjectResult injected = auto_::injectAuto(before, m_filePath, m_autoResolver);
	const auto_::AutoResult expanded = auto_::expandAuto(injected.text, m_filePath,
		m_autoResolver, m_autoProject);
	QGuiApplication::restoreOverrideCursor();
	if (!injected.changed) {
		emit noticeText(QStringLiteral("Verilog AUTO：没有可注入的标记（AUTOARG/AS/AUTOINST）"));
		return;
	}
	QString finalText = expanded.text.isEmpty() ? injected.text : expanded.text;
	if (finalText != before)
		replaceDocumentTextWithUndo(finalText);
	QString summary = QStringLiteral(
		"Verilog AUTO 注入：AUTOARG %1 处，AS %2 处，AUTOINST %3 处")
		.arg(injected.argMarkers).arg(injected.senseMarkers).arg(injected.instMarkers);
	if (expanded.markersFound)
		summary += QStringLiteral("；随后刷新 %1 处").arg(expanded.expanded);
	if (!expanded.warnings.isEmpty())
		summary += QStringLiteral("；%1 条警告").arg(expanded.warnings.size());
	emit noticeText(summary);
}

void EditorView::expandVerilogAutoWithEmacs() {
	if (!ensureWritable())
		return;
	if (!lang::isHdl(m_languageKey)) {
		emit noticeText(QStringLiteral("Verilog AUTO 只适用于 Verilog/SystemVerilog 文件"));
		return;
	}
	const QString program = auto_::findEmacsProgram();
	if (program.isEmpty()) {
		emit noticeText(QStringLiteral("Verilog AUTO（Emacs）：未找到 emacs。请安装 Emacs"
			"（自带 verilog-mode），或设置 SVEDIT_EMACS 指向可执行文件；"
			"也可以直接用「生成/刷新」，那是内置实现、不依赖 Emacs。"));
		return;
	}
	const QString before = documentText();
	auto *runner = new auto_::EmacsAutoRunner(this);
	if (!runner->start(before, m_filePath, program, m_emacsEnvironment)) {
		emit noticeText(QStringLiteral("Verilog AUTO（Emacs）：%1").arg(runner->result().error));
		runner->deleteLater();
		return;
	}

	// 与 p4 sync 同一手感：400ms 内返回不闪进度框，超过才显示且可取消。
	auto *progress = new QProgressDialog(QStringLiteral("正在用 Emacs 展开 AUTO…"),
		QStringLiteral("取消"), 0, 0, this);
	progress->setWindowTitle(QStringLiteral("Verilog AUTO（Emacs）"));
	progress->setWindowModality(Qt::WindowModal);
	progress->setAutoClose(false);
	progress->setAutoReset(false);
	QPointer<auto_::EmacsAutoRunner> guard(runner);
	QPointer<QProgressDialog> progressGuard(progress);
	connect(progress, &QProgressDialog::canceled, runner, &auto_::EmacsAutoRunner::cancel);
	QTimer::singleShot(400, this, [guard, progressGuard] {
		if (guard && progressGuard && guard->isRunning())
			progressGuard->show();
	});
	connect(runner, &auto_::EmacsAutoRunner::finished, this,
		[this, guard, progressGuard, before] {
			if (progressGuard) {
				progressGuard->close();
				progressGuard->deleteLater();
			}
			if (!guard)
				return;
			const auto_::EmacsAutoResult result = guard->result();
			guard->deleteLater();
			QString summary;
			if (result.ok && documentText() != before) {
				// 进度框出现前的 400ms 里仍可编辑，此时结果已过期。
				summary = QStringLiteral("Verilog AUTO（Emacs）：展开期间文档被修改，结果未应用");
			} else if (result.ok) {
				if (result.text == before) {
					summary = QStringLiteral("Verilog AUTO（Emacs）：内容已是最新");
				} else {
					replaceDocumentTextWithUndo(result.text);
					summary = QStringLiteral("Verilog AUTO（Emacs）：已按 verilog-mode 刷新");
				}
			} else {
				summary = QStringLiteral("Verilog AUTO（Emacs）：%1").arg(result.error);
			}
			summary += QStringLiteral("（%1，%2 ms）").arg(result.program).arg(result.elapsedMs);
			if (!result.output.isEmpty())
				summary += QLatin1Char('\n') + result.output;
			emit noticeText(summary);
		});
}

void EditorView::formatDocument() {
	if (!ensureWritable())
		return;
	if (m_languageKey == QLatin1String("yaml")) {
		const QString before = documentText();
		const format::YamlFormatResult result = format::formatYaml(before, 2);
		if (result.text == before) {
			emit noticeText(QStringLiteral("格式化：YAML 已符合规范"));
			return;
		}
		replaceDocumentTextWithUndo(result.text);
		emit noticeText(QStringLiteral("格式化：调整了 %1 行").arg(result.changedLines));
		return;
	}
	if (!lang::isHdl(m_languageKey)) {
		emit noticeText(QStringLiteral("格式化只适用于 Verilog/SystemVerilog/YAML 文件"));
		return;
	}
	const QString before = documentText();
	const format::FormatResult result = format::formatVerilog(before, m_indentWidth, m_useTabs);
	if (result.text == before) {
		emit noticeText(QStringLiteral("格式化：缩进已符合当前设置"));
		return;
	}
	replaceDocumentTextWithUndo(result.text);
	emit noticeText(QStringLiteral("格式化：调整了 %1 行").arg(result.changedLines));
}

void EditorView::expandTabsToSpaces() {
	if (!ensureWritable())
		return;
	const QString before = documentText();
	const int tabs = static_cast<int>(before.count(QLatin1Char('\t')));
	if (tabs == 0) {
		emit noticeText(QStringLiteral("Tab 转空格：文档中没有制表符"));
		return;
	}
	replaceDocumentTextWithUndo(tabsToSpaces(before, m_tabWidth));
	emit noticeText(QStringLiteral("Tab 转空格：已把 %1 个制表符按宽度 %2 展开为空格")
		.arg(tabs).arg(m_tabWidth));
}

void EditorView::scheduleYamlDiagnostics() {
	if (m_yamlTimer)
		m_yamlTimer->start();
}

void EditorView::runYamlDiagnostics() {
	if (m_languageKey != QLatin1String("yaml")) {
		clearYamlDiagnostics();
		return;
	}
	const QString text = documentText();
	const QVector<yaml::Issue> issues = yaml::checkYaml(text);

	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	for (int indicator : {kYamlErrorIndicator, kYamlWarningIndicator}) {
		send(SCI_SETINDICATORCURRENT, indicator, 0);
		send(SCI_INDICATORCLEARRANGE, 0, length);
	}
	// 行号/字符列 -> UTF-8 字节区间；给问题处到行内下一个空白（或行尾）画指示器。
	const QStringList lines = text.split(QLatin1Char('\n'));
	qsizetype lineStart = 0;
	int issueIndex = 0;
	for (int i = 0; i < lines.size() && issueIndex < issues.size(); ++i) {
		const QString &line = lines.at(i);
		const QByteArray lineUtf8 = line.toUtf8();
		while (issueIndex < issues.size() && issues.at(issueIndex).line == i) {
			const yaml::Issue &issue = issues.at(issueIndex);
			if (issue.column <= line.size()) {
				const qsizetype start = lineStart
					+ QStringView(line).left(issue.column).toUtf8().size();
				qsizetype end = start;
				for (int k = issue.column; k < line.size()
					&& !line.at(k).isSpace(); ++k)
					end = start + QStringView(line).mid(issue.column, k - issue.column + 1)
						.toUtf8().size();
				if (end <= start)
					end = start + 1;
				const int indicator = issue.severity == yaml::Severity::Error
					? kYamlErrorIndicator : kYamlWarningIndicator;
				send(SCI_SETINDICATORCURRENT, indicator, 0);
				send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(start),
					static_cast<sptr_t>(end - start));
			}
			++issueIndex;
		}
		lineStart += lineUtf8.size() + 1;
	}

	m_yamlIssues = issues;
	emit yamlDiagnosticsChanged(issues);
	emit diagnosticsChanged();
}

void EditorView::clearYamlDiagnostics() {
	if (m_yamlTimer)
		m_yamlTimer->stop();
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	for (int indicator : {kYamlErrorIndicator, kYamlWarningIndicator}) {
		send(SCI_SETINDICATORCURRENT, indicator, 0);
		send(SCI_INDICATORCLEARRANGE, 0, length);
	}
	if (!m_yamlIssues.isEmpty()) {
		m_yamlIssues.clear();
		emit yamlDiagnosticsChanged({});
		emit diagnosticsChanged();
	}
}

QVector<issues::Issue> EditorView::diagnosticIssues() {
	QVector<issues::Issue> found;
	const QString file = filePath();
	if (file.isEmpty())
		return found;
	for (const yaml::Issue &issue : m_yamlIssues) {
		issues::Issue item;
		item.file = file;
		item.line = issue.line;
		item.column = issue.column;
		item.severity = issue.severity == yaml::Severity::Error
			? issues::Severity::Error : issues::Severity::Warning;
		item.origin = QStringLiteral("yaml");
		item.message = issue.message;
		found.append(item);
	}
	for (const VariableMark &mark : m_variableMarks) {
		issues::Issue item;
		item.file = file;
		const int line = static_cast<int>(send(SCI_LINEFROMPOSITION,
			static_cast<uptr_t>(mark.start)));
		const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(line)));
		item.line = line;
		item.column = std::max(0, mark.start - lineStart);
		item.severity = issues::Severity::Warning;
		item.origin = QStringLiteral("env");
		item.message = QStringLiteral("未定义环境变量 $%1").arg(mark.name);
		found.append(item);
	}
	found += m_syntaxIssues;
	found += m_charsetIssues;
	found += m_hdlIssues;
	found += m_preprocessIssues;
	if (m_markImplicitNets) {
		for (const hdl::HdlImplicitNet &net : m_implicitNets) {
			issues::Issue item;
			item.file = file;
			item.line = net.line;
			item.column = net.column;
			item.severity = issues::Severity::Notice;
			item.origin = QStringLiteral("implicit");
			item.message = issues::implicitNetMessage(net.name, net.instance, net.port);
			found.append(item);
		}
	}
	return found;
}

QSet<QString> EditorView::diagnosticOrigins() const {
	QSet<QString> origins{QStringLiteral("yaml"), QStringLiteral("env"),
		QStringLiteral("syntax")};
	if (lang::isHdl(m_languageKey) && m_semanticAnalyzed) {
		origins.insert(QStringLiteral("hdl"));
		origins.insert(QStringLiteral("preprocess"));
		origins.insert(QStringLiteral("charset"));
	}
	if (lang::isHdl(m_languageKey) && m_semanticAnalyzed && m_markImplicitNets)
		origins.insert(QStringLiteral("implicit"));
	return origins;
}

void EditorView::setPreprocessDiagnostics(
	const QVector<hdl::PreprocessDiagnostic> &diagnostics) {
	m_preprocessIssues.clear();
	QSet<QString> seen;
	for (const hdl::PreprocessDiagnostic &diagnostic : diagnostics) {
		issues::Issue item;
		item.file = diagnostic.file.isEmpty() ? filePath() : diagnostic.file;
		item.line = diagnostic.line;
		item.column = diagnostic.column;
		item.severity = issues::Severity::Warning;
		item.origin = QStringLiteral("preprocess");
		item.message = diagnostic.message;
		item.code = diagnostic.code;
		const QString identity = QStringLiteral("%1:%2:%3:%4")
			.arg(item.file).arg(item.line).arg(item.column).arg(item.code);
		if (seen.contains(identity))
			continue;
		seen.insert(identity);
		m_preprocessIssues.append(item);
	}
	emit diagnosticsChanged();
}

void EditorView::clearPreprocessDiagnostics() {
	if (m_preprocessIssues.isEmpty())
		return;
	m_preprocessIssues.clear();
	emit diagnosticsChanged();
}

void EditorView::setProblemIssues(const QVector<issues::Issue> &issues) {
	const int lineCount = static_cast<int>(send(SCI_GETLINECOUNT));
	QHash<int, issues::Severity> lines;
	for (const issues::Issue &issue : issues) {
		if (issue.line < 0 || issue.line >= lineCount)
			continue;
		// 隐式线网继续由 marker 3 + 点线负责；否则同一行会出现两条叠画的竖条。
		if (issue.origin == QLatin1String("implicit"))
			continue;
		const auto it = lines.constFind(issue.line);
		if (it == lines.constEnd()
			|| static_cast<int>(issue.severity) < static_cast<int>(it.value())) {
			lines.insert(issue.line, issue.severity);
		}
	}
	if (lines == m_problemSeverityByLine)
		return;
	m_problemSeverityByLine = lines;
	refreshMarginBars();
}

void EditorView::refreshMarginBars() {
	QHash<int, issues::Severity> highest;
	QSet<int> implicitLines;
	if (m_markImplicitNets) {
		for (const hdl::HdlImplicitNet &net : m_implicitNets) {
			if (net.line < 0)
				continue;
			implicitLines.insert(net.line);
			const auto it = highest.constFind(net.line);
			if (it == highest.constEnd()
				|| static_cast<int>(issues::Severity::Notice)
					< static_cast<int>(it.value())) {
				highest.insert(net.line, issues::Severity::Notice);
			}
		}
	}
	for (auto it = m_problemSeverityByLine.constBegin();
		it != m_problemSeverityByLine.constEnd(); ++it) {
		const auto existing = highest.constFind(it.key());
		if (existing == highest.constEnd()
			|| static_cast<int>(it.value()) < static_cast<int>(existing.value())) {
			highest.insert(it.key(), it.value());
		}
	}

	const int lineCount = static_cast<int>(send(SCI_GETLINECOUNT));
	QHash<int, int> desired;
	for (auto it = highest.constBegin(); it != highest.constEnd(); ++it) {
		if (it.key() < 0 || it.key() >= lineCount)
			continue;
		int marker = kProblemMarkerError + static_cast<int>(it.value());
		// 隐式线网本身就是提示档：有隐式来源且最高档仍是提示时沿用 marker 3，
		// 保持现有隐式竖条的行为与测试口径。
		if (implicitLines.contains(it.key()) && it.value() == issues::Severity::Notice)
			marker = kImplicitMarker;
		desired.insert(it.key(), marker);
	}
	if (desired == m_marginBarMarkers)
		return;
	for (int marker = kImplicitMarker; marker <= kProblemMarkerInfo; ++marker)
		send(SCI_MARKERDELETEALL, marker);
	for (auto it = desired.constBegin(); it != desired.constEnd(); ++it)
		send(SCI_MARKERADD, it.key(), it.value());
	m_marginBarMarkers = desired;
	send(SCI_SETMARGINWIDTHN, kMarginImplicit,
		desired.isEmpty() ? 0 : kImplicitMarginWidth);
	refreshMinimapMarks();
}

void EditorView::schedulePortHighlight() {
	if (m_portTimer)
		m_portTimer->start();
}

QString EditorView::effectiveAnalysisText(const QString &raw) const {
	// 影子文本与原文等长、行号一致，偏移可以直接复用；但只有它确实由当前这一版文本
	// 预处理得到（版本号相同）时才能用，否则宁可退回原文自解析。
	if (m_hasAnalysisText && m_analysisRevision == m_textRevision)
		return m_analysisText;
	return raw;
}

void EditorView::invalidateAnalysis() {
	clearAnalysisDocumentCache();
	m_analysisText.clear();
	m_hasAnalysisText = false;
	m_analysisRevision = 0;
	m_hdlIssues.clear();
	m_pendingHdlIssues.clear();
	m_preprocessIssues.clear();
	m_pendingHdlRevision = 0;
	if (m_structureIssueTimer)
		m_structureIssueTimer->stop();
}

void EditorView::clearHdlDiagnostics() {
	const bool hadIssues = !m_hdlIssues.isEmpty() || !m_pendingHdlIssues.isEmpty();
	m_hdlIssues.clear();
	m_pendingHdlIssues.clear();
	m_pendingHdlRevision = 0;
	if (m_structureIssueTimer)
		m_structureIssueTimer->stop();
	if (hadIssues)
		emit diagnosticsChanged();
}

void EditorView::setAnalysisText(const QString &text, const QByteArray *rawBytes) {
	// 由 MainWindow 在 refreshOutline 里推送。内容没变时只更新版本号，避免每次
	// 光标移动都拷贝整份文本、重跑一遍语义分析；内容变了才重新解析一次。
	if (m_hasAnalysisText && text == m_analysisText) {
		m_analysisRevision = m_textRevision;
		return;
	}
	clearAnalysisDocumentCache();
	m_analysisText = text;
	m_hasAnalysisText = true;
	m_analysisRevision = m_textRevision;
	highlightDeclaredNames(rawBytes);
}

std::shared_ptr<const hdl::HdlDocument> EditorView::analysisDocument(const QString &raw) {
	if (m_sharedAnalysisEnabled && m_analysisDocument
		&& m_analysisDocumentRevision == m_textRevision) {
		return m_analysisDocument;
	}
	auto document = std::make_shared<const hdl::HdlDocument>(
		hdl::parseHdl(effectiveAnalysisText(raw)));
	if (m_sharedAnalysisEnabled && isVisible()) {
		m_analysisDocument = document;
		m_analysisDocumentRevision = m_textRevision;
		return m_analysisDocument;
	}
	return document;
}

std::shared_ptr<const hdl::HdlDocument> EditorView::analysisDocument(const QByteArray &rawBytes) {
	if (m_sharedAnalysisEnabled && m_analysisDocument
		&& m_analysisDocumentRevision == m_textRevision) {
		return m_analysisDocument;
	}
	return analysisDocument(QString::fromUtf8(rawBytes));
}

std::shared_ptr<const hdl::HdlDocument> EditorView::analysisDocument() {
	if (m_sharedAnalysisEnabled && m_analysisDocument
		&& m_analysisDocumentRevision == m_textRevision) {
		return m_analysisDocument;
	}
	return analysisDocument(documentBytes());
}

void EditorView::setFormalPortDirectionResolver(FormalPortDirectionResolver resolver) {
	m_formalPortDirectionResolver = std::move(resolver);
	highlightDeclaredNames();
}

void EditorView::refreshPortHighlight() {
	highlightDeclaredNames();
}

void EditorView::setTaskTags(const QVector<TaskTag> &tags) {
	if (m_taskTags == tags)
		return;
	m_taskTags = tags;
	// 设置页改标签后立即重扫一次，不必等下一次编辑。
	highlightDeclaredNames();
}

void EditorView::setImplicitMarksEnabled(bool enabled) {
	if (m_markImplicitNets == enabled)
		return;
	m_markImplicitNets = enabled;
	if (!enabled) {
		// 隐式线网关闭只清隐式那一套；问题面板的严重度竖条仍保留，
		// 列宽由 refreshMarginBars() 按剩余标记重新决定。
		if (!m_implicitNets.isEmpty()) {
			send(SCI_SETINDICATORCURRENT, kImplicitIndicator, 0);
			send(SCI_SETINDICATORVALUE, 1, 0);
			send(SCI_INDICATORCLEARRANGE, 0, static_cast<uptr_t>(documentText().toUtf8().size()));
			m_implicitNets.clear();
		}
		refreshMarginBars();
		updateConditionalOverlay();
		emit diagnosticsChanged();
		return;
	}
	highlightDeclaredNames();
}

const hdl::HdlImplicitNet *EditorView::implicitNetAtPosition(int position) const {
	if (!m_markImplicitNets || position < 0)
		return nullptr;
	const QByteArray bytes = documentText().toUtf8();
	QVector<int> lineStarts{0};
	for (int offset = 0; offset < bytes.size(); ++offset) {
		if (bytes.at(offset) == '\n')
			lineStarts.append(offset + 1);
	}
	for (const hdl::HdlImplicitNet &net : m_implicitNets) {
		if (net.line < 0 || net.line >= lineStarts.size())
			continue;
		const int start = lineStarts.at(net.line) + net.column;
		if (position >= start && position < start + net.name.toUtf8().size())
			return &net;
	}
	return nullptr;
}

int EditorView::declareImplicitNets(const QStringList &names) {
	if (!ensureWritable() || send(SCI_GETREADONLY))
		return 0;
	const QString text = documentText();
	const QByteArray bytes = text.toUtf8();
	// 与标记同口径：项目影子新鲜时按影子找引用位置（行号一致），
	// 否则原文自解析；插入仍写回真实文本。
	const auto analyzedDocument = analysisDocument(text);
	const hdl::HdlDocument &document = *analyzedDocument;
	QVector<int> lineStarts{0};
	for (int offset = 0; offset < bytes.size(); ++offset) {
		if (bytes.at(offset) == '\n')
			lineStarts.append(offset + 1);
	}
	struct Plan {
		int line;
		QStringList list;
	};
	// 每个单元插一个声明块：位置取**引用它的那条例化语句之前**（不是连接行——连接行在
	// `( ... )` 里面，往里插 wire 会得到非法 Verilog），多处以最早的一条为准。
	QVector<Plan> plans;
	for (const hdl::HdlUnit &unit : document.units) {
		int targetLine = -1;
		QStringList pending;
		for (const hdl::HdlImplicitNet &net : hdl::findImplicitNets(unit, document)) {
			if (!names.isEmpty() && !names.contains(net.name))
				continue;
			const int anchor = net.instanceLine >= 0 ? net.instanceLine : net.line;
			if (!pending.contains(net.name))
				pending.append(net.name);
			targetLine = targetLine < 0 ? anchor : qMin(targetLine, anchor);
		}
		if (pending.isEmpty() || targetLine < 0 || targetLine >= lineStarts.size())
			continue;
		Plan plan;
		plan.line = targetLine;
		plan.list = pending;
		plans.append(plan);
	}
	if (plans.isEmpty())
		return 0;
	int inserted = 0;
	int firstInsert = -1;
	send(SCI_BEGINUNDOACTION);
	// 从后往前插，前面的行号才不会被顶掉
	for (int index = plans.size() - 1; index >= 0; --index) {
		const Plan &plan = plans.at(index);
		const int start = lineStarts.at(plan.line);
		int end = bytes.indexOf('\n', start);
		if (end < 0)
			end = bytes.size();
		const QString lineText = QString::fromUtf8(bytes.mid(start, end - start));
		QString indent;
		for (const QChar ch : lineText) {
			if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t'))
				indent.append(ch);
			else
				break;
		}
		if (indent.isEmpty())
			indent = QStringLiteral("    ");
		QString block;
		for (const QString &name : plan.list) {
			block += QStringLiteral("%1wire %2;\n").arg(indent, name);
			++inserted;
		}
		const QByteArray utf8 = block.toUtf8();
		send(SCI_INSERTTEXT, static_cast<uptr_t>(start),
			reinterpret_cast<uptr_t>(utf8.constData()));
		if (firstInsert < 0 || start < firstInsert)
			firstInsert = start;
	}
	send(SCI_ENDUNDOACTION);
	// 新插入的行不会自动着色；必须在 highlightDeclaredNames() 之前显式跑词法器。
	// 后者的关键字加粗会移动 Scintilla 的「已着色到」位置，新行若还没扫过，
	// 之后的增量扫描会按词法样式重扫它们，wire/宏等一直保持默认色。
	if (firstInsert >= 0 && m_lexerInstalled)
		send(SCI_COLOURISE, static_cast<uptr_t>(firstInsert), -1);
	highlightDeclaredNames();
	return inserted;
}

void EditorView::highlightDeclaredNames(const QByteArray *rawBytes) {
	if (!m_portTimer)
		return;
	QByteArray ownedBytes;
	if (!rawBytes) {
		ownedBytes = documentBytes();
		rawBytes = &ownedBytes;
	}
	const QByteArray &bytes = *rawBytes;
	// 方向关键字加粗走 SCI_STARTSTYLING/SCI_SETSTYLING，会顺带把 Scintilla 的
	// 「已着色到」位置倒回最后一个方向关键字；增量词法扫描随后从该行行首重扫，
	// 把这行的加粗覆盖成普通词法样式（端口表最后一行的 input/output 最明显）。
	// 记下进入时的位置，收尾再推回去，保持词法器的扫描进度不倒退。
	const int lexerStyledTo = static_cast<int>(send(SCI_GETENDSTYLED));
	const int allIndicators[] = {kPortInputIndicator, kPortOutputIndicator,
		kPortInoutIndicator, kParamIndicator, kClassNameIndicator, kUvmBaseIndicator,
		kClassInstanceIndicator, kUvmConstantIndicator, kRoutineIndicator};
	for (int indicator : allIndicators) {
		send(SCI_SETINDICATORCURRENT, indicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORCLEARRANGE, 0, bytes.size());
	}
	// 隐式线网：关掉时完全不碰页边距 1 / indicator / marker，避免和对比视图的同名占用打架
	// （对比面板自己占页边距 1 画差异色条、indicator 14 画 token 差异）。
	if (m_markImplicitNets) {
		send(SCI_SETINDICATORCURRENT, kImplicitIndicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORCLEARRANGE, 0, bytes.size());
	}
	m_implicitNets.clear();
	m_syntaxIssues.clear();
	m_charsetIssues.clear();
	m_semanticAnalyzed = false;
	for (int offset = 0; offset < kBeginEndColorCount; ++offset) {
		const int indicator = kBeginEndIndicatorBase + offset;
		send(SCI_SETINDICATORCURRENT, indicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORCLEARRANGE, 0, bytes.size());
	}
	for (int offset = 0; offset < kBracketColorCount; ++offset) {
		const int indicator = kBracketIndicatorBase + offset;
		send(SCI_SETINDICATORCURRENT, indicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORCLEARRANGE, 0, bytes.size());
	}
	for (int indicator : {kBracketErrorTextIndicator, kBracketErrorSquiggleIndicator}) {
		send(SCI_SETINDICATORCURRENT, indicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORCLEARRANGE, 0, bytes.size());
	}
	if (!lang::isHdl(m_languageKey)) {
		clearHdlDiagnostics();
		clearPreprocessDiagnostics();
		emit diagnosticsChanged();
		return;
	}

	// 语义分析统一用项目预处理后的影子文本（MainWindow 推送）；没有项目/影子过期时退回原文。
	// rawText 另外供非英文字符扫描的抑制指令定位用（按原文，不受影子替换影响）。
	const QString rawText = QString::fromUtf8(bytes);
	const QString text = effectiveAnalysisText(rawText);
	const auto analyzedDocument = analysisDocument(text);
	const hdl::HdlDocument &document = *analyzedDocument;
	m_pendingHdlIssues.clear();
	for (const hdl::HdlDiagnostic &diagnostic : document.diagnostics) {
		issues::Issue item;
		item.file = filePath();
		item.line = diagnostic.line;
		item.column = diagnostic.column;
		item.severity = issues::Severity::Error;
		item.origin = QStringLiteral("hdl");
		item.message = diagnostic.message;
		item.code = diagnostic.code;
		m_pendingHdlIssues.append(item);
	}
	m_pendingHdlRevision = m_textRevision;
	if (m_structureIssueTimer && !m_structureIssueTimer->isActive())
		m_structureIssueTimer->start();
	QHash<QByteArray, int> portDirections;
	QHash<QString, QHash<QByteArray, int>> localModulePorts;
	QSet<QByteArray> parameterNames;
	QSet<QByteArray> routineNames;
	for (const hdl::HdlUnit &unit : document.units) {
		for (const hdl::HdlRoutine &routine : unit.routines)
			routineNames.insert(routine.name.toUtf8());
		QHash<QByteArray, int> modulePorts;
		for (const hdl::HdlPort &port : unit.ports) {
			if (port.name.isEmpty())
				continue;
			int indicator = kPortInoutIndicator;
			if (port.direction == QLatin1String("input"))
				indicator = kPortInputIndicator;
			else if (port.direction == QLatin1String("output"))
				indicator = kPortOutputIndicator;
			portDirections.insert(port.name.toUtf8(), indicator);
			modulePorts.insert(port.name.toUtf8(), indicator);
		}
		localModulePorts.insert(unit.name, modulePorts);
		for (const hdl::HdlNamed &param : unit.params) {
			if (!param.name.isEmpty())
				parameterNames.insert(param.name.toUtf8());
		}
	}
	for (const hdl::HdlRoutine &routine : document.externalRoutines)
		routineNames.insert(routine.name.toUtf8());
	// 系统任务/函数与用户例程同色：它们也是“可调用名字”，颜色语义一致。
	for (const hdl::SystemRoutine &routine : hdl::systemRoutines())
		routineNames.insert(routine.name.toUtf8());
	// 语义名称集合：用户类名 / 类实例 / UVM 基类。
	QSet<QByteArray> semanticClassNames;
	QSet<QByteArray> semanticInstances;
	QSet<QByteArray> uvmBaseClasses;
	{
		const QList<QByteArray> names = QByteArray(hdl::kUvmBaseClasses).split(' ');
		for (const QByteArray &name : names) {
			if (!name.isEmpty())
				uvmBaseClasses.insert(name);
		}
	}
	for (const hdl::HdlUnit &unit : document.units) {
		if (unit.kind == QLatin1String("class"))
			semanticClassNames.insert(unit.name.toUtf8());
	}
	{
		const QString clean = hdl::sanitizeHdl(text);
		static const QRegularExpression extendsRe(
			QStringLiteral("\\bextends\\s+([A-Za-z_]\\w*)"));
		auto match = extendsRe.globalMatch(clean);
		while (match.hasNext())
			semanticClassNames.insert(match.next().captured(1).toUtf8());
		static const QSet<QString> builtinTypes{QStringLiteral("bit"), QStringLiteral("byte"),
			QStringLiteral("chandle"), QStringLiteral("int"), QStringLiteral("integer"),
			QStringLiteral("logic"), QStringLiteral("longint"), QStringLiteral("real"),
			QStringLiteral("realtime"), QStringLiteral("reg"), QStringLiteral("shortint"),
			QStringLiteral("shortreal"), QStringLiteral("signed"), QStringLiteral("string"),
			QStringLiteral("time"), QStringLiteral("unsigned"), QStringLiteral("var"),
			QStringLiteral("wire"), QStringLiteral("tri"), QStringLiteral("tri0"),
			QStringLiteral("tri1"), QStringLiteral("triand"), QStringLiteral("trior"),
			QStringLiteral("trireg"), QStringLiteral("wand"), QStringLiteral("wor"),
			QStringLiteral("uwire"), QStringLiteral("supply0"), QStringLiteral("supply1"),
			QStringLiteral("event"), QStringLiteral("genvar"), QStringLiteral("parameter"),
			QStringLiteral("localparam"), QStringLiteral("input"), QStringLiteral("output"),
			QStringLiteral("inout"), QStringLiteral("ref"), QStringLiteral("const"),
			QStringLiteral("static"), QStringLiteral("automatic"), QStringLiteral("virtual"),
			QStringLiteral("protected"), QStringLiteral("local"), QStringLiteral("class"),
			QStringLiteral("struct"), QStringLiteral("union"), QStringLiteral("enum"),
			QStringLiteral("interface"), QStringLiteral("modport"), QStringLiteral("typedef"),
			QStringLiteral("function"), QStringLiteral("task"), QStringLiteral("void")};
		static const QRegularExpression memberRe(QStringLiteral(
			"(?m)^\\s*(?:(?:protected|local|static|rand|randc|const|var|automatic)\\s+)*"
			"([A-Za-z_]\\w*)\\s+([A-Za-z_]\\w*)\\s*"
			"(?:\\[[^\\]]*\\]\\s*)*(?:;|,)"));
		auto decl = memberRe.globalMatch(clean);
		while (decl.hasNext()) {
			const auto captured = decl.next();
			const QString type = captured.captured(1);
			const QString name = captured.captured(2);
			if (uvmBaseClasses.contains(type.toUtf8())) {
				semanticInstances.insert(name.toUtf8());
				continue;
			}
			if (builtinTypes.contains(type))
				continue;
			// 成员声明里的非内建类型按用户类处理（类型可能定义在别的文件）。
			semanticClassNames.insert(type.toUtf8());
			semanticInstances.insert(name.toUtf8());
		}
		static const QRegularExpression macroMemberRe(QStringLiteral(
			"(?m)^\\s*(?:(?:protected|local|static)\\s+)*`([A-Za-z_]\\w*)\\s+"
			"([A-Za-z_]\\w*)\\s*(?:\\[[^\\]]*\\]\\s*)*(?:;|,)"));
		auto macroDecl = macroMemberRe.globalMatch(clean);
		while (macroDecl.hasNext())
			semanticInstances.insert(macroDecl.next().captured(2).toUtf8());
	}

	QVector<int> rawLineStarts{0};
	for (int offset = 0; offset < bytes.size(); ++offset) {
		if (bytes.at(offset) == '\n')
			rawLineStarts.append(offset + 1);
	}
	auto lineIndexAt = [&rawLineStarts](int position) {
		const auto it = std::upper_bound(rawLineStarts.cbegin(), rawLineStarts.cend(),
			std::max(0, position));
		return std::max(0, static_cast<int>(it - rawLineStarts.cbegin()) - 1);
	};
	// 语法错误（未闭合字符串/块注释、括号错配）与括号配色同一次扫描，位置按原文行号报出。
	auto syntaxIssueAt = [this, &rawLineStarts, &lineIndexAt](int position,
		const QString &message) {
		const int line = lineIndexAt(position);
		issues::Issue issue;
		issue.file = filePath();
		issue.line = line;
		issue.column = std::max(0, position - rawLineStarts.at(line));
		issue.severity = issues::Severity::Error;
		issue.origin = QStringLiteral("syntax");
		issue.message = message;
		m_syntaxIssues.append(issue);
	};
	// 隐式线网标记：竖条（页边距 1）+ 点线下划线。数据只来自 hdl::findImplicitNets()，
	// 与大纲「隐式」分组、模块图筛选分类同一口径。行内偏移与原文对不上时跳过这一处，
	// 宁缺勿错（注释/全角字符可能让字节列偏移）。
	if (m_markImplicitNets) {
		for (const hdl::HdlUnit &unit : document.units) {
			for (const hdl::HdlImplicitNet &net : hdl::findImplicitNets(unit, document)) {
				if (net.line < 0 || net.line >= rawLineStarts.size())
					continue;
				const int start = rawLineStarts.at(net.line) + net.column;
				const QByteArray name = net.name.toUtf8();
				if (start < 0 || start + name.size() > bytes.size()
					|| bytes.mid(start, name.size()) != name)
					continue;
				m_implicitNets.append(net);
				send(SCI_SETINDICATORCURRENT, kImplicitIndicator, 0);
				send(SCI_SETINDICATORVALUE, 1, 0);
				send(SCI_INDICATORFILLRANGE, start, name.size());
			}
		}
		refreshMarginBars();
	}
	auto directionIndicator = [](const QString &direction) {
		if (direction == QLatin1String("input"))
			return kPortInputIndicator;
		if (direction == QLatin1String("output"))
			return kPortOutputIndicator;
		if (direction == QLatin1String("inout"))
			return kPortInoutIndicator;
		return -1;
	};
	QHash<int, int> formalPortIndicators;
	for (const hdl::HdlUnit &unit : document.units) {
		for (const hdl::HdlInstance &instance : unit.instances) {
			for (const hdl::HdlConnection &connection : instance.connections) {
				if (connection.port.isEmpty() || connection.portLine < 0)
					continue;
				int indicator = -1;
				const auto moduleIt = localModulePorts.constFind(instance.moduleName);
				if (moduleIt != localModulePorts.constEnd()) {
					const auto portIt = moduleIt.value().constFind(connection.port.toUtf8());
					if (portIt != moduleIt.value().constEnd())
						indicator = portIt.value();
				}
				if (indicator < 0 && m_formalPortDirectionResolver) {
					indicator = directionIndicator(
						m_formalPortDirectionResolver(instance.moduleName, connection.port));
				}
				if (indicator < 0 || connection.portLine >= rawLineStarts.size())
					continue;
				const int lineStart = rawLineStarts.at(connection.portLine);
				int lineEnd = bytes.indexOf('\n', lineStart);
				if (lineEnd < 0)
					lineEnd = bytes.size();
				const QByteArray portBytes = connection.port.toUtf8();
				int offset = lineStart + connection.portColumn;
				if (offset < lineStart || offset + portBytes.size() > lineEnd
					|| bytes.mid(offset, portBytes.size()) != portBytes) {
					// 注释/非 ASCII 字符可能让字节列偏移；按行内最近的 .port 修正。
					const QByteArray needle = QByteArrayLiteral(".") + portBytes;
					int best = -1;
					int bestDistance = INT_MAX;
					int from = lineStart;
					while (true) {
						const int found = bytes.indexOf(needle, from);
						if (found < 0 || found >= lineEnd)
							break;
						const int candidate = found + 1;
						const int distance = qAbs(candidate - offset);
						if (distance < bestDistance) {
							best = candidate;
							bestDistance = distance;
						}
						from = found + 1;
					}
					if (best < 0)
						continue;
					offset = best;
				}
				formalPortIndicators.insert(offset, indicator);
			}
		}
	}
	QVector<int> beginColors;
	struct BracketEntry {
		char ch = 0;
		int position = 0;
		int indicator = 0;
	};
	QVector<BracketEntry> brackets;
	auto fillBracket = [this](int indicator, int position) {
		send(SCI_SETINDICATORCURRENT, indicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORFILLRANGE, position, 1);
	};
	int nextBeginColor = 0;
	// 非英文字符：只记代码区（注释/字符串提前 continue 掉），按行聚合成一条告警。
	struct CharsetHit {
		int line = -1;
		int position = -1;
		int count = 0;
	};
	QVector<CharsetHit> charsetHits;
	bool lineComment = false;
	bool blockComment = false;
	bool inString = false;
	int blockStart = -1;
	int stringStart = -1;
	int i = 0;
	while (i < bytes.size()) {
		const char ch = bytes.at(i);
		const char next = (i + 1 < bytes.size()) ? bytes.at(i + 1) : '\0';
		if (lineComment) {
			if (ch == '\n')
				lineComment = false;
			++i;
			continue;
		}
		if (blockComment) {
			if (ch == '*' && next == '/') {
				blockComment = false;
				i += 2;
			} else {
				++i;
			}
			continue;
		}
		if (inString) {
			if (ch == '\\') {
				i += 2;
			} else {
				if (ch == '"')
					inString = false;
				++i;
			}
			continue;
		}
		if (ch == '/' && next == '/') {
			lineComment = true;
			i += 2;
			continue;
		}
		if (ch == '/' && next == '*') {
			blockComment = true;
			blockStart = i;
			i += 2;
			continue;
		}
		if (ch == '"') {
			inString = true;
			stringStart = i;
			++i;
			continue;
		}
		if (ch == '{' || ch == '[' || ch == '(') {
			const int indicator = kBracketIndicatorBase
				+ (brackets.size() % kBracketColorCount);
			fillBracket(indicator, i);
			brackets.append({ch, i, indicator});
			++i;
			continue;
		}
		if (ch == '}' || ch == ']' || ch == ')') {
			const char expected = ch == '}' ? '{' : (ch == ']' ? '[' : '(');
			if (!brackets.isEmpty() && brackets.last().ch == expected) {
				const BracketEntry entry = brackets.takeLast();
				fillBracket(entry.indicator, i);
			} else {
				fillBracket(kBracketErrorTextIndicator, i);
				fillBracket(kBracketErrorSquiggleIndicator, i);
				syntaxIssueAt(i, QStringLiteral("括号不匹配：多余的 %1")
					.arg(QString(QChar::fromLatin1(ch))));
			}
			++i;
			continue;
		}
		if (static_cast<unsigned char>(ch) >= 0x80) {
			// 代码区里的非 ASCII 字符（注释与字符串已在上面跳过）。
			// 一个字符算一处；按行聚合，位置记首个字符的字节偏移。
			const int length = std::max(1, std::min(utf8SequenceLength(ch),
				int(bytes.size()) - i));
			const int line = lineIndexAt(i);
			if (charsetHits.isEmpty() || charsetHits.last().line != line)
				charsetHits.append(CharsetHit{line, i, 1});
			else
				++charsetHits.last().count;
			i += length;
			continue;
		}
		if (isIdentStart(ch)) {
			const int start = i;
			while (i < bytes.size() && isIdentChar(bytes.at(i)))
				++i;
			const QByteArray token = bytes.mid(start, i - start);
			if (token == QByteArrayLiteral("begin")) {
				const int indicator = kBeginEndIndicatorBase
					+ (nextBeginColor % kBeginEndColorCount);
				++nextBeginColor;
				beginColors.append(indicator);
				send(SCI_SETINDICATORCURRENT, indicator, 0);
				send(SCI_SETINDICATORVALUE, 1, 0);
				send(SCI_INDICATORFILLRANGE, start, i - start);
				continue;
			}
			if (token == QByteArrayLiteral("end")) {
				const int indicator = beginColors.isEmpty()
					? kBeginEndIndicatorBase : beginColors.takeLast();
				send(SCI_SETINDICATORCURRENT, indicator, 0);
				send(SCI_SETINDICATORVALUE, 1, 0);
				send(SCI_INDICATORFILLRANGE, start, i - start);
				continue;
			}
			const auto formal = formalPortIndicators.constFind(start);
			if (formal != formalPortIndicators.constEnd()) {
				send(SCI_SETINDICATORCURRENT, formal.value(), 0);
				send(SCI_SETINDICATORVALUE, 1, 0);
				send(SCI_INDICATORFILLRANGE, start, i - start);
				continue;
			}
			// 参数名优先于端口方向：参数是常量，不与信号共用颜色。
			int indicator = parameterNames.contains(token) ? kParamIndicator : -1;
			if (indicator < 0 && (token == QByteArrayLiteral("input")
				|| token == QByteArrayLiteral("output")
				|| token == QByteArrayLiteral("inout"))) {
				// 只给方向关键字本身加粗；后续 wire/位宽/端口名继续用词汇器样式。
				send(SCI_STARTSTYLING, start, 31);
				send(SCI_SETSTYLING, i - start, kPortKeywordStyle);
				continue;
			}
			if (indicator < 0) {
				const auto direction = portDirections.constFind(token);
				if (direction != portDirections.constEnd())
					indicator = direction.value();
			}
			if (indicator < 0 && routineNames.contains(token))
				indicator = kRoutineIndicator;
			if (indicator < 0) {
				if (semanticInstances.contains(token))
					indicator = kClassInstanceIndicator;
				else if (uvmBaseClasses.contains(token))
					indicator = kUvmBaseIndicator;
				else if (semanticClassNames.contains(token))
					indicator = kClassNameIndicator;
				else if (!(start > 0 && bytes.at(start - 1) == '`')
					&& isUvmConstantName(token))
					indicator = kUvmConstantIndicator;
			}
			if (indicator >= 0) {
				send(SCI_SETINDICATORCURRENT, indicator, 0);
				send(SCI_SETINDICATORVALUE, 1, 0);
				send(SCI_INDICATORFILLRANGE, start, i - start);
			}
			continue;
		}
		++i;
	}
	// 任务标签（与任务面板同一识别规则）：只给注释开头的标签词上专用样式——
	// 加粗、正体、按优先级取语义色。必须在下面恢复 lexerStyledTo 之前写入：
	// 上色会倒退 Scintilla 的「已着色到」，不恢复的话末行重扫会把标签样式盖回注释色。
	if (!m_taskTags.isEmpty()) {
		const QVector<tasks::TaskItem> tagItems =
			tasks::scanTasks(QString::fromUtf8(bytes), filePath(), m_taskTags);
		for (const tasks::TaskItem &item : tagItems) {
			if (item.line < 0 || item.line >= rawLineStarts.size())
				continue;
			const int lineStart = rawLineStarts.at(item.line);
			int lineEnd = bytes.indexOf('\n', lineStart);
			if (lineEnd < 0)
				lineEnd = bytes.size();
			const QString lineText = QString::fromUtf8(bytes.mid(lineStart, lineEnd - lineStart));
			if (item.column < 0 || item.column >= lineText.size())
				continue;
			const int byteStart = lineStart + lineText.left(item.column).toUtf8().size();
			const QByteArray tag = item.tag.toUtf8();
			// 列口径漂移时宁缺勿错：确认那里的字节确实还是这个标签。
			if (byteStart + tag.size() > bytes.size()
				|| bytes.mid(byteStart, tag.size()).compare(tag, Qt::CaseInsensitive) != 0)
				continue;
			int style = kTaskTagLowStyle;
			if (item.priority == TaskPriority::High)
				style = kTaskTagHighStyle;
			else if (item.priority == TaskPriority::Medium)
				style = kTaskTagMediumStyle;
			send(SCI_STARTSTYLING, byteStart, style);
			send(SCI_SETSTYLING, tag.size(), style);
		}
	}
	// 恢复进入时的词法扫描进度（只改位置，不写样式）。
	send(SCI_STARTSTYLING, std::clamp(lexerStyledTo, 0, static_cast<int>(bytes.size())), 0);
	// 没有闭合的开括号：撤掉层深颜色，改成红色文字 + 红色波浪线。
	for (const BracketEntry &entry : brackets) {
		send(SCI_SETINDICATORCURRENT, entry.indicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORCLEARRANGE, entry.position, 1);
		fillBracket(kBracketErrorTextIndicator, entry.position);
		fillBracket(kBracketErrorSquiggleIndicator, entry.position);
		syntaxIssueAt(entry.position, QStringLiteral("括号未闭合：%1")
			.arg(QString(QChar::fromLatin1(entry.ch))));
	}
	if (inString && stringStart >= 0)
		syntaxIssueAt(stringStart, QStringLiteral("字符串字面量未闭合"));
	if (blockComment && blockStart >= 0)
		syntaxIssueAt(blockStart, QStringLiteral("块注释未闭合"));
	// 非英文字符告警：抑制口径与内置 Lint 一致（逐行 `// svedit lint_off non-ascii`），
	// 消息与 Lint 的同名规则逐字相同，Lint 结果合并时才能按「位置 + 消息」去重。
	if (!charsetHits.isEmpty()) {
		struct CharsetDirective {
			int line = 0;
			QString text;
		};
		QVector<CharsetDirective> charsetDirectives;
		int scanned = 0;
		int directiveLine = 0;
		int from = 0;
		while (true) {
			const int at = rawText.indexOf(QStringLiteral("svedit lint"), from,
				Qt::CaseInsensitive);
			if (at < 0)
				break;
			from = at + 1;
			for (int index = scanned; index < at; ++index) {
				if (rawText.at(index) == QLatin1Char('\n'))
					++directiveLine;
			}
			scanned = at;
			const int lineStart = rawText.lastIndexOf(QLatin1Char('\n'), at) + 1;
			int lineEnd = rawText.indexOf(QLatin1Char('\n'), at);
			if (lineEnd < 0)
				lineEnd = rawText.size();
			const QString lineText = rawText.mid(lineStart, lineEnd - lineStart);
			// 与内置 Lint 一致：指令只在行内第一个 // 之后的注释里生效。
			const int slash = lineText.indexOf(QStringLiteral("//"));
			if (slash < 0 || lineStart + slash >= at)
				continue;
			charsetDirectives.append(CharsetDirective{directiveLine, lineText});
		}
		lint::Suppression suppression;
		int directiveIndex = 0;
		for (const CharsetHit &hit : charsetHits) {
			while (directiveIndex < charsetDirectives.size()
				&& charsetDirectives.at(directiveIndex).line <= hit.line) {
				suppression.applyLine(charsetDirectives.at(directiveIndex).text);
				++directiveIndex;
			}
			if (suppression.suppressed(lint::nonAsciiRuleId()))
				continue;
			const int length = std::max(1, std::min(utf8SequenceLength(bytes.at(hit.position)),
				int(bytes.size()) - hit.position));
			issues::Issue issue;
			issue.file = filePath();
			issue.line = hit.line;
			issue.column = std::max(0, hit.position - rawLineStarts.at(hit.line));
			issue.severity = issues::Severity::Warning;
			issue.origin = QStringLiteral("charset");
			issue.message = lint::nonAsciiMessage(
				QString::fromUtf8(bytes.constData() + hit.position, length), hit.count)
				+ lint::ruleSuffix(lint::nonAsciiRuleId());
			issue.code = QStringLiteral("charset.non-ascii");
			m_charsetIssues.append(issue);
		}
	}
	m_semanticAnalyzed = true;
	emit diagnosticsChanged();
	// 行内提示与竖条同步刷新（overlay 只在有内容时才创建显示）。
	updateConditionalOverlay();
}

void EditorView::scheduleOccurrenceHighlight() {
	if (m_occurrenceTimer)
		m_occurrenceTimer->start();
}

void EditorView::clearOccurrenceHighlight() {
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	send(SCI_SETINDICATORCURRENT, kOccurrenceIndicator, 0);
	send(SCI_SETINDICATORVALUE, 1, 0);
	send(SCI_INDICATORCLEARRANGE, 0, length);
}

bool EditorView::isSignalToken(int position) const {
	if (position < 0 || !lang::isHdl(m_languageKey))
		return false;
	const int style = static_cast<int>(send(SCI_GETSTYLEAT, position)) & ~0x40;
	return style == SCE_V_IDENTIFIER || style == SCE_V_INPUT || style == SCE_V_OUTPUT
		|| style == SCE_V_INOUT || style == SCE_V_PORT_CONNECT;
}

void EditorView::pinSignal(const QByteArray &word, int shade) {
	if (word.isEmpty())
		m_pinnedSignals.clear();
	else if (shade < 0)
		m_pinnedSignals.remove(word);
	else
		m_pinnedSignals.insert(word, shade);
	refreshPinnedSignals();
}

void EditorView::refreshPinnedSignals() {
	m_pinsDirty = false;
	for (int i = 0; i < kPinCount; ++i) {
		send(SCI_SETINDICATORCURRENT, kPinBase + i);
		send(SCI_INDICATORCLEARRANGE, 0, send(SCI_GETTEXTLENGTH));
	}
	if (m_pinnedSignals.isEmpty() || !lang::isHdl(m_languageKey))
		return;
	const QByteArray bytes = documentBytes();
	send(SCI_COLOURISE, 0, -1);
	for (int i = 0; i < bytes.size();) {
		if (!isIdentChar(bytes.at(i))) {
			++i;
			continue;
		}
		const int start = i;
		while (i < bytes.size() && isIdentChar(bytes.at(i)))
			++i;
		const int shade = m_pinnedSignals.value(bytes.mid(start, i - start), -1);
		if (shade >= 0 && isSignalToken(start) && (!start || bytes.at(start - 1) != '`')) {
			send(SCI_SETINDICATORCURRENT, kPinBase + shade);
			send(SCI_SETINDICATORVALUE, 1);
			send(SCI_INDICATORFILLRANGE, start, i - start);
		}
	}
}

void EditorView::highlightSelectedOccurrences() {
	if (m_pinsDirty)
		refreshPinnedSignals();
	if (!m_occurrenceTimer)
		return;
	clearOccurrenceHighlight();
	if (!lang::isHdl(m_languageKey))
		return;
	if (static_cast<int>(send(SCI_GETSELECTIONS)) != 1)
		return;

	const int start = static_cast<int>(send(SCI_GETSELECTIONSTART));
	const int end = static_cast<int>(send(SCI_GETSELECTIONEND));
	if (end <= start)
		return;
	const QByteArray bytes = documentText().toUtf8();
	if (start < 0 || end > bytes.size())
		return;
	const QByteArray word = bytes.mid(start, end - start);
	if (word.size() < 1 || word.size() > 128)
		return;
	if (!isIdentStart(word.at(0)))
		return;
	for (char ch : word) {
		if (!isIdentChar(ch))
			return;
	}
	if (isHdlKeyword(word))
		return;

	bool lineComment = false;
	bool blockComment = false;
	bool inString = false;
	// 命中即画框；当前选区本身保持系统选中色。
	auto markAt = [&](int &index) {
		const int tokenStart = index;
		while (index < bytes.size() && isIdentChar(bytes.at(index)))
			++index;
		if (bytes.mid(tokenStart, index - tokenStart) != word)
			return;
		if (tokenStart == start && index == end)
			return;
		send(SCI_SETINDICATORCURRENT, kOccurrenceIndicator, 0);
		send(SCI_SETINDICATORVALUE, 1, 0);
		send(SCI_INDICATORFILLRANGE, tokenStart, index - tokenStart);
	};
	int i = 0;
	while (i < bytes.size()) {
		const char ch = bytes.at(i);
		const char next = (i + 1 < bytes.size()) ? bytes.at(i + 1) : '\0';
		if (lineComment) {
			if (ch == '\n')
				lineComment = false;
			++i;
			continue;
		}
		if (blockComment) {
			if (ch == '*' && next == '/') {
				blockComment = false;
				i += 2;
			} else {
				++i;
			}
			continue;
		}
		if (inString) {
			if (ch == '\\') {
				i += 2;
			} else if (ch == '"') {
				inString = false;
				++i;
			} else {
				// 字符串里的同名标识符也参与高亮：create("vda_cfg") 与 vda_cfg 一起标出。
				if (isIdentStart(ch))
					markAt(i);
				else
					++i;
			}
			continue;
		}
		if (ch == '/' && next == '/') {
			lineComment = true;
			i += 2;
			continue;
		}
		if (ch == '/' && next == '*') {
			blockComment = true;
			i += 2;
			continue;
		}
		if (ch == '"') {
			inString = true;
			++i;
			continue;
		}
		if (isIdentStart(ch)) {
			markAt(i);
			continue;
		}
		++i;
	}
}

QByteArray EditorView::documentBytes() const {
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	QByteArray buffer(length + 1, '\0');
	send(SCI_GETTEXT, static_cast<uptr_t>(length + 1), reinterpret_cast<sptr_t>(buffer.data()));
	buffer.resize(length);
	return buffer;
}

QString EditorView::documentText() const {
	return QString::fromUtf8(documentBytes());
}

bool EditorView::insertCommittedText(const QString &text) {
	if (!preeditPositionIsCurrent()) {
		cancelPreeditForEdit();
		return false;
	}
	if (!ensureWritable() || send(SCI_GETREADONLY))
		return false;
	if (text.isEmpty())
		return true;
	// SCI_REPLACESEL 接受零结尾字符串，不能把截断误报为完整提交。
	if (text.contains(QChar::Null))
		return false;
	QScopedValueRollback<bool> committing(m_insertingCommitted, true);
	const QByteArray utf8 = text.toUtf8();
	const int count = static_cast<int>(send(SCI_GETSELECTIONS));

	// 一次提交 = 一个撤销单元
	send(SCI_BEGINUNDOACTION);

	if (count <= 1) {
		if (static_cast<int>(send(SCI_GETSELECTIONMODE)) == int(SC_SEL_RECTANGLE))
			sends(SCI_REPLACERECTANGULAR, utf8.size(), utf8.constData());
		else
			sends(SCI_REPLACESEL, 0, utf8.constData());
	} else {
		// SCI_REPLACESEL 只写主光标并清空其余选区；多光标时逐个替换后按偏移重建光标，
		// 保证"不悄悄丢掉副光标"。
		struct Range { int start; int end; };
		QVector<Range> ranges;
		ranges.reserve(count);
		for (int i = 0; i < count; ++i) {
			ranges.append({static_cast<int>(send(SCI_GETSELECTIONNSTART, i)),
				static_cast<int>(send(SCI_GETSELECTIONNEND, i))});
		}

		const int inserted = static_cast<int>(utf8.size());
		for (int i = ranges.size() - 1; i >= 0; --i) {
			// 从后往前，先删除再插入，早期位置不受后续编辑影响
			if (ranges[i].end > ranges[i].start)
				send(SCI_DELETERANGE, ranges[i].start, ranges[i].end - ranges[i].start);
			send(SCI_INSERTTEXT, ranges[i].start, reinterpret_cast<sptr_t>(utf8.constData()));
		}

		send(SCI_CLEARSELECTIONS);
		qint64 deletedBefore = 0;
		for (int i = 0; i < ranges.size(); ++i) {
			// 新位置 = 原位置 + 前面 i 次插入的字节数 - 前面各选区被删除的字节数
			const int position = ranges[i].start + static_cast<int>(i) * inserted
				- static_cast<int>(deletedBefore) + inserted;
			deletedBefore += ranges[i].end - ranges[i].start;
			if (i == 0) {
				send(SCI_SETSELECTIONNCARET, 0, position);
				send(SCI_SETSELECTIONNANCHOR, 0, position);
			} else {
				send(SCI_ADDSELECTION, position, position);
			}
		}
		send(SCI_SCROLLCARET);
	}

	send(SCI_ENDUNDOACTION);
	return true;
}

bool EditorView::replaceRangeWithText(int start, int end, const QString &text) {
	if (!ensureWritable() || send(SCI_GETREADONLY))
		return false;
	if (text.contains(QChar::Null))
		return false;
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	const int first = std::clamp(start, 0, length);
	const int last = std::clamp(end, first, length);
	send(SCI_SETSEL, static_cast<uptr_t>(first), static_cast<sptr_t>(last));
	if (text.isEmpty())
		return replaceSelectionWithText(text);
	return insertCommittedText(text);
}

bool EditorView::insertFileHeader(const QString &text) {
	if (text.trimmed().isEmpty())
		return false;
	if (!ensureWritable() || send(SCI_GETREADONLY))
		return false;
	QString header = text;
	if (!header.endsWith(QLatin1Char('\n')))
		header += QLatin1Char('\n');
	const QString current = documentText();
	int insertPosition = 0;
	if (current.startsWith(QLatin1String("#!"))) {
		const int newline = current.indexOf(QLatin1Char('\n'));
		if (newline >= 0)
			insertPosition = newline + 1;
	}
	const int caret = static_cast<int>(send(SCI_GETCURRENTPOS));
	const QByteArray utf8 = header.toUtf8();
	send(SCI_BEGINUNDOACTION);
	send(SCI_INSERTTEXT, static_cast<uptr_t>(insertPosition),
		reinterpret_cast<sptr_t>(utf8.constData()));
	const int shiftedCaret = caret >= insertPosition ? caret + utf8.size() : caret;
	send(SCI_GOTOPOS, static_cast<uptr_t>(shiftedCaret));
	send(SCI_ENDUNDOACTION);
	return true;
}

bool EditorView::allowsLearning() const {
	return !inputMethodHints().testFlag(Qt::ImhSensitiveData);
}

bool EditorView::hasMultipleCarets() const {
	return send(SCI_GETSELECTIONS) > 1 || send(SCI_SELECTIONISRECTANGLE);
}

int EditorView::selectionCount() const {
	return static_cast<int>(send(SCI_GETSELECTIONS));
}

void EditorView::showNotice(const QString &message) {
	emit noticeText(message);
}

bool EditorView::addCaretAtNextOccurrence() {
	const int mainIndex = static_cast<int>(send(SCI_GETMAINSELECTION));
	int anchor = static_cast<int>(send(SCI_GETSELECTIONNANCHOR, mainIndex));
	int caret = static_cast<int>(send(SCI_GETSELECTIONNCARET, mainIndex));
	if (anchor == caret) {
		const int start = static_cast<int>(send(SCI_WORDSTARTPOSITION, caret, 1));
		const int end = static_cast<int>(send(SCI_WORDENDPOSITION, caret, 1));
		if (start == end)
			return false;
		send(SCI_SETSELECTIONNSTART, mainIndex, start);
		send(SCI_SETSELECTIONNEND, mainIndex, end);
		anchor = start;
		caret = end;
	}

	const int from = std::min(anchor, caret);
	const int to = std::max(anchor, caret);
	const int length = to - from;
	if (length <= 0)
		return false;

	QByteArray needle(length + 1, '\0');
	send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(needle.data()));
	needle.resize(length);
	if (needle.isEmpty())
		return false;

	const int documentLength = static_cast<int>(send(SCI_GETTEXTLENGTH));
	send(SCI_SETSEARCHFLAGS, SCFIND_MATCHCASE);

	auto searchIn = [this, &needle](int start, int end) {
		send(SCI_SETTARGETSTART, start);
		send(SCI_SETTARGETEND, end);
		return static_cast<int>(send(SCI_SEARCHINTARGET, static_cast<uptr_t>(needle.size()),
			reinterpret_cast<sptr_t>(needle.constData())));
	};

	int found = searchIn(to, documentLength);
	if (found < 0)
		found = searchIn(0, to); // 环绕继续查找
	if (found < 0)
		return false;

	// SCI_ADDSELECTION 的位置由参数给出（caret=wParam, anchor=lParam），
	// 不会自动沿用当前选区，必须显式传入命中位置。
	send(SCI_ADDSELECTION, found + length, found);
	send(SCI_SETMAINSELECTION, static_cast<uptr_t>(send(SCI_GETSELECTIONS) - 1));
	return true;
}

void EditorView::reduceToSingleCaret() {
	const int caret = static_cast<int>(send(SCI_GETSELECTIONNCARET, 0));
	send(SCI_SETMAINSELECTION, 0);
	send(SCI_CLEARSELECTIONS);
	send(SCI_SETSEL, caret, caret);
}

void EditorView::setColumnSelectionMode(bool enabled) {
	m_columnSelectionMode = enabled;
	if (!enabled) {
		send(SCI_SETSELECTIONMODE, SC_SEL_STREAM, 0);
		return;
	}
	const int anchor = static_cast<int>(send(SCI_GETSELECTIONNANCHOR, 0));
	const int caret = static_cast<int>(send(SCI_GETSELECTIONNCARET, 0));
	send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE, 0);
	send(SCI_SETRECTANGULARSELECTIONANCHOR, anchor, 0);
	send(SCI_SETRECTANGULARSELECTIONCARET, caret, 0);
}

void EditorView::applyColumnSelectionMode() {
	if (m_columnSelectionMode
		&& static_cast<int>(send(SCI_GETSELECTIONMODE)) != int(SC_SEL_RECTANGLE))
		send(SCI_SETSELECTIONMODE, SC_SEL_RECTANGLE, 0);
}

// ---- GV模式：Normal / Insert / Command-line ---------------------------------

namespace {

/// vim 风格替换串：\1..\9 为捕获组，& 为整段命中，\n/\t/\r 为控制字符。
QString expandGvimReplacement(const QString &replacement,
	const QRegularExpressionMatch &match) {
	QString out;
	out.reserve(replacement.size());
	for (int i = 0; i < replacement.size(); ++i) {
		const QChar ch = replacement.at(i);
		if (ch == QLatin1Char('\\') && i + 1 < replacement.size()) {
			const QChar next = replacement.at(++i);
			if (next.isDigit())
				out += match.captured(next.digitValue());
			else if (next == QLatin1Char('n'))
				out += QLatin1Char('\n');
			else if (next == QLatin1Char('t'))
				out += QLatin1Char('\t');
			else if (next == QLatin1Char('r'))
				out += QLatin1Char('\r');
			else
				out += next;
		} else if (ch == QLatin1Char('&')) {
			out += match.captured(0);
		} else {
			out += ch;
		}
	}
	return out;
}

/// 单行正则替换；global 为 false 时只替换第一处。返回替换次数。
int replaceInLine(const QRegularExpression &re, QString *text,
	const QString &replacement, bool global) {
	QVector<QRegularExpressionMatch> matches;
	auto it = re.globalMatch(*text);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		if (match.capturedLength() <= 0)
			continue;
		matches.append(match);
		if (!global)
			break;
	}
	for (int i = matches.size() - 1; i >= 0; --i) {
		const QRegularExpressionMatch &match = matches.at(i);
		text->replace(match.capturedStart(), match.capturedLength(),
			expandGvimReplacement(replacement, match));
	}
	return matches.size();
}

/// 找到下一个未被反斜杠转义的分隔符（:s 的 /）。
int nextUnescapedSlash(const QString &text, int from) {
	for (int i = from; i < text.size(); ++i) {
		if (text.at(i) == QLatin1Char('\\')) {
			++i;
			continue;
		}
		if (text.at(i) == QLatin1Char('/'))
			return i;
	}
	return -1;
}

QString unescapeSlash(const QString &text) {
	QString out = text;
	out.replace(QStringLiteral("\\/"), QStringLiteral("/"));
	return out;
}

} // namespace

void EditorView::setGvimMode(GvimMode mode) {
	m_gvimMode = mode;
	updateGvimCaret();
}

void EditorView::updateGvimCaret() {
	// 普通模式用块光标（gvim 的反色块），插入/命令行/关闭 GV 时回到插入竖线。
	const bool block = m_gvimEnabled && m_gvimMode == GvimMode::Normal;
	send(SCI_SETCARETSTYLE, block ? CARETSTYLE_BLOCK : CARETSTYLE_LINE);
}

void EditorView::setGvimEnabled(bool enabled) {
	if (m_gvimEnabled == enabled)
		return;
	m_gvimEnabled = enabled;
	setGvimMode(GvimMode::Normal);
	m_gvimPending.clear();
	m_gvimCountText.clear();
	m_gvimCommand.clear();
	m_gvimMessage.clear();
	updateGvimInputMethod();
	if (!enabled)
		gvimClearSearchHighlight();
	if (enabled) {
		hideCompletion();
		if (m_columnSelectionMode) {
			setColumnSelectionMode(false);
			emit columnSelectionModeExited();
		}
		send(SCI_SETSELECTIONMODE, SC_SEL_STREAM, 0);
	}
	emit gvimStateChanged();
}

QString EditorView::gvimModeLabel() const {
	switch (m_gvimMode) {
	case GvimMode::Insert:
		return QStringLiteral("-- INSERT --");
	case GvimMode::CommandLine:
		return QStringLiteral("COMMAND");
	case GvimMode::Normal:
		break;
	}
	return QStringLiteral("-- NORMAL --");
}

QString EditorView::gvimInfoText() const {
	QString file = filePath().isEmpty() ? QStringLiteral("[No Name]")
		: QFileInfo(filePath()).fileName();
	return QStringLiteral("%1  %2,%3").arg(file).arg(currentLine() + 1)
		.arg(currentColumn() + 1);
}

QString EditorView::gvimDetailText() const {
	if (m_gvimMode == GvimMode::CommandLine)
		return QString(m_gvimCommandPrefix) + m_gvimCommand;
	QString detail;
	if (!m_gvimCountText.isEmpty())
		detail += m_gvimCountText;
	if (!m_gvimPending.isEmpty())
		detail += m_gvimPending;
	if (!m_gvimMessage.isEmpty()) {
		if (!detail.isEmpty())
			detail += QStringLiteral("  ");
		detail += m_gvimMessage;
	}
	return detail;
}

void EditorView::gvimSetMessage(const QString &message) {
	m_gvimMessage = message;
	emit gvimStateChanged();
}

bool EditorView::handleGvimKey(QKeyEvent *event) {
	if (!m_gvimEnabled)
		return false;
	if (m_gvimMode == GvimMode::Insert) {
		if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
			setGvimMode(GvimMode::Normal);
			m_gvimMessage.clear();
			updateGvimInputMethod();
			emit gvimStateChanged();
			return true;
		}
		return false;
	}
	if (m_gvimMode == GvimMode::CommandLine)
		return handleGvimCommandKey(event);
	return handleGvimNormalKey(event);
}

bool EditorView::handleGvimNormalKey(QKeyEvent *event) {
	const int key = event->key();
	const QString typed = event->text();
	QChar ch = typed.size() == 1 ? typed.at(0) : QChar();
	m_gvimMessage.clear();

	if (key == Qt::Key_Escape) {
		gvimResetPending();
		m_gvimMessage.clear();
		emit gvimStateChanged();
		return true;
	}
	// Qt may mark arrow and page keys as keypad keys, even on laptops.
	const auto mods = event->modifiers() & ~Qt::KeypadModifier;
	bool control = mods == Qt::ControlModifier;
#ifdef Q_OS_MACOS
	// The physical Control key is Meta in Qt on macOS.
	control = control || mods == Qt::MetaModifier;
#endif
	if (mods == Qt::NoModifier) {
		switch (key) {
		case Qt::Key_Left: ch = 'h'; break;
		case Qt::Key_Down: ch = 'j'; break;
		case Qt::Key_Up: ch = 'k'; break;
		case Qt::Key_Right: ch = 'l'; break;
		default: break;
		}
	}
	const bool pageKey = mods == Qt::NoModifier && (key == Qt::Key_PageDown || key == Qt::Key_PageUp);
	const bool full = pageKey || (control && (key == Qt::Key_F || key == Qt::Key_B));
	const bool half = control && (key == Qt::Key_D || key == Qt::Key_U);
	if (full || half) {
		const int direction = (key == Qt::Key_PageUp || key == Qt::Key_B || key == Qt::Key_U) ? -1 : 1;
		const int first = static_cast<int>(send(SCI_GETFIRSTVISIBLELINE));
		const int distance = full ? gvimTakeCount() : (m_gvimCountText.isEmpty()
			? std::max(1, static_cast<int>(send(SCI_LINESONSCREEN)) / 2) : gvimTakeCount());
		for (int i = 0; i < distance; ++i) {
			const auto before = send(SCI_GETCURRENTPOS);
			if (full)
				send(direction > 0 ? SCI_PAGEDOWN : SCI_PAGEUP);
			else
				send(direction > 0 ? SCI_LINEDOWN : SCI_LINEUP);
			if (send(SCI_GETCURRENTPOS) == before) break;
		}
		if (half) {
			const auto top = std::max<qint64>(0, first + qint64(direction) * distance);
			send(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(top));
			send(SCI_SCROLLCARET);
		}
		gvimFinishNormal();
		return true;
	}
	if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
		if (event->modifiers() == Qt::ControlModifier && key == Qt::Key_R) {
			send(SCI_REDO);
			m_gvimMessage = QStringLiteral("重做");
			gvimFinishNormal();
			return true;
		}
		// Normal/Command 模式下不再把 Ctrl/Alt 组合交给普通编辑快捷键。
		return true;
	}

	if (m_gvimPending == QLatin1String("g")) {
		const int count = gvimTakeCount();
		if (ch == QLatin1Char('g')) {
			gotoLine(std::clamp(count - 1, 0, std::max(0, lineCount() - 1)));
			m_gvimMessage = QStringLiteral("首行");
		} else if (ch == QLatin1Char('e') || ch == QLatin1Char('E')) {
			gvimBackwardWord(count, ch == QLatin1Char('E'));
		} else if (ch == QLatin1Char('_')) {
			gvimLineLastNonBlank();
		} else if (ch == QLatin1Char('j')) {
			gvimMoveScreenLine(1, count);
		} else if (ch == QLatin1Char('k')) {
			gvimMoveScreenLine(-1, count);
		} else {
			m_gvimMessage = QStringLiteral("未支持 g%1").arg(ch);
		}
		gvimFinishNormal();
		return true;
	}
	if (m_gvimPending == QLatin1String("d")) {
		if (ch == QLatin1Char('d')) {
			const int count = gvimTakeCount();
			const int line = currentLine();
			gvimDeleteLines(line, count, true, true);
			m_gvimMessage = QStringLiteral("删除 %1 行").arg(count);
		} else {
			m_gvimMessage = QStringLiteral("当前仅支持 dd");
		}
		m_gvimPending.clear();
		gvimFinishNormal();
		return true;
	}
	if (m_gvimPending == QLatin1String("y")) {
		if (ch == QLatin1Char('y')) {
			const int count = gvimTakeCount();
			gvimYankLines(currentLine(), count);
			m_gvimMessage = QStringLiteral("复制 %1 行").arg(count);
		} else {
			m_gvimMessage = QStringLiteral("当前仅支持 yy");
		}
		m_gvimPending.clear();
		gvimFinishNormal();
		return true;
	}

	if (ch.isDigit()) {
		if (ch == QLatin1Char('0') && m_gvimCountText.isEmpty()) {
			gvimSetCaret(gvimLineStart(currentLine()));
			gvimFinishNormal();
			return true;
		}
		m_gvimCountText += ch;
		emit gvimStateChanged();
		return true;
	}

	switch (ch.unicode()) {
	case 'g':
		m_gvimPending = QStringLiteral("g");
		emit gvimStateChanged();
		return true;
	case 'd':
		m_gvimPending = QStringLiteral("d");
		emit gvimStateChanged();
		return true;
	case 'y':
		m_gvimPending = QStringLiteral("y");
		emit gvimStateChanged();
		return true;
	case 'G': {
		const int count = m_gvimCountText.isEmpty() ? 0 : gvimTakeCount();
		const int line = count > 0 ? count - 1 : lineCount() - 1;
		gotoLine(std::clamp(line, 0, std::max(0, lineCount() - 1)));
		m_gvimMessage = QStringLiteral("末行");
		break;
	}
	case 'h':
		for (int i = 0, count = gvimTakeCount(); i < count; ++i)
			send(SCI_CHARLEFT);
		break;
	case 'j':
		for (int i = 0, count = gvimTakeCount(); i < count; ++i)
			send(SCI_LINEDOWN);
		break;
	case 'k':
		for (int i = 0, count = gvimTakeCount(); i < count; ++i)
			send(SCI_LINEUP);
		break;
	case 'l':
		for (int i = 0, count = gvimTakeCount(); i < count; ++i)
			send(SCI_CHARRIGHT);
		break;
	case '0':
		gvimSetCaret(gvimLineStart(currentLine()));
		break;
	case '^': {
		const int start = gvimLineStart(currentLine());
		const int end = gvimLineEnd(currentLine());
		int position = start;
		while (position < end && (send(SCI_GETCHARAT, position) == ' '
			|| send(SCI_GETCHARAT, position) == '\t'))
			++position;
		gvimSetCaret(position);
		break;
	}
	case '$':
		gvimSetCaret(gvimLineEnd(currentLine()));
		break;
	case 'i':
		gvimEnterInsert();
		break;
	case 'a':
		gvimEnterInsert(true);
		break;
	case 'o':
		gvimEnterInsert(false, true);
		break;
	case 'O':
		gvimEnterInsert(false, false, true);
		break;
	case ':':
		gvimEnterCommandLine(QLatin1Char(':'));
		break;
	case '*': {
		const int line = currentLine();
		const auto text = gvimLineText(line);
		const int offset = send(SCI_GETCURRENTPOS) - gvimLineStart(line);
		const int column = QString::fromUtf8(text.toUtf8().left(offset)).size();
		static const QRegularExpression word(QStringLiteral("[A-Za-z0-9_$]+"));
		auto matches = word.globalMatch(text);
		m_gvimMessage = QStringLiteral("光标处没有单词");
		while (matches.hasNext()) {
			const auto match = matches.next();
			if (match.capturedEnd() < column)
				continue;
			if (match.capturedStart() <= column)
				gvimExecuteSearch(QStringLiteral("(?<![A-Za-z0-9_$])") +
					QRegularExpression::escape(match.captured()) + QStringLiteral("(?![A-Za-z0-9_$])"), '/');
			break;
		}
		break;
	}
	case '/':
		gvimEnterCommandLine(QLatin1Char('/'));
		break;
	case '?':
		gvimEnterCommandLine(QLatin1Char('?'));
		break;
	case 'p':
		gvimPasteLines(gvimTakeCount(), false);
		break;
	case 'P':
		gvimPasteLines(gvimTakeCount(), true);
		break;
	case 'n':
		gvimRepeatSearch(false);
		break;
	case 'N':
		gvimRepeatSearch(true);
		break;
	case 'u':
		send(SCI_UNDO);
		m_gvimMessage = QStringLiteral("撤销");
		break;
	case 'x': {
		if (!gvimEnsureWritable())
			break;
		const int count = gvimTakeCount();
		const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
		int position = static_cast<int>(send(SCI_GETCURRENTPOS));
		send(SCI_BEGINUNDOACTION);
		for (int i = 0; i < count && position < length; ++i)
			send(SCI_DELETERANGE, static_cast<uptr_t>(position), 1);
		send(SCI_ENDUNDOACTION);
		break;
	}
	default:
		if (!ch.isNull())
			m_gvimMessage = QStringLiteral("未支持：%1").arg(ch);
		break;
	}
	gvimFinishNormal();
	return true;
}

bool EditorView::handleGvimCommandKey(QKeyEvent *event) {
	const int key = event->key();
	if (key == Qt::Key_Escape) {
		m_gvimCommand.clear();
		setGvimMode(GvimMode::Normal);
		m_gvimMessage.clear();
		updateGvimInputMethod();
		emit gvimStateChanged();
		return true;
	}
	if (key == Qt::Key_Backspace) {
		if (!m_gvimCommand.isEmpty())
			m_gvimCommand.chop(1);
		emit gvimStateChanged();
		return true;
	}
	if (key == Qt::Key_Up || key == Qt::Key_Down) {
		if (!m_gvimHistory.isEmpty()) {
			if (m_gvimHistoryIndex < 0)
				m_gvimHistoryIndex = static_cast<int>(m_gvimHistory.size());
			m_gvimHistoryIndex += key == Qt::Key_Up ? -1 : 1;
			m_gvimHistoryIndex = std::clamp(m_gvimHistoryIndex,
				0, static_cast<int>(m_gvimHistory.size()) - 1);
			m_gvimCommand = m_gvimHistory.at(m_gvimHistoryIndex);
			emit gvimStateChanged();
		}
		return true;
	}
	if (key == Qt::Key_Return || key == Qt::Key_Enter) {
		const QString command = m_gvimCommand.trimmed();
		if (!command.isEmpty()) {
			m_gvimHistory.removeAll(command);
			m_gvimHistory.append(command);
			if (m_gvimHistory.size() > 100)
				m_gvimHistory.removeFirst();
		}
		gvimExecuteCommandLine();
		return true;
	}
	if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
		return true;
	const QString typed = event->text();
	if (!typed.isEmpty() && typed.at(0).isPrint()) {
		m_gvimCommand += typed;
		emit gvimStateChanged();
	}
	return true;
}

void EditorView::gvimEnterInsert(bool afterCaret, bool openBelow, bool openAbove) {
	if (openBelow || openAbove) {
		gvimOpenLine(openBelow);
		if (!m_gvimEnabled || m_gvimMode != GvimMode::Insert)
			return;
	}
	if (afterCaret) {
		const int line = currentLine();
		if (static_cast<int>(send(SCI_GETCURRENTPOS)) < gvimLineEnd(line))
			send(SCI_CHARRIGHT);
	}
	setGvimMode(GvimMode::Insert);
	m_gvimPending.clear();
	m_gvimCountText.clear();
	m_gvimMessage.clear();
	updateGvimInputMethod();
	emit gvimStateChanged();
}

void EditorView::gvimEnterCommandLine(QChar prefix) {
	setGvimMode(GvimMode::CommandLine);
	m_gvimCommandPrefix = prefix;
	m_gvimCommand.clear();
	m_gvimPending.clear();
	m_gvimCountText.clear();
	m_gvimMessage.clear();
	m_gvimHistoryIndex = -1;
	updateGvimInputMethod();
	emit gvimStateChanged();
}

void EditorView::gvimFinishNormal() {
	m_gvimPending.clear();
	m_gvimCountText.clear();
	emit gvimStateChanged();
}

void EditorView::gvimResetPending() {
	m_gvimPending.clear();
	m_gvimCountText.clear();
}

int EditorView::gvimCount() const {
	bool ok = false;
	const int count = m_gvimCountText.toInt(&ok);
	return ok && count > 0 ? count : 1;
}

int EditorView::gvimTakeCount() {
	const int count = gvimCount();
	m_gvimCountText.clear();
	return count;
}

int EditorView::gvimLineStart(int line) const {
	return static_cast<int>(send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(std::max(0, line))));
}

int EditorView::gvimLineEnd(int line) const {
	return static_cast<int>(send(SCI_GETLINEENDPOSITION,
		static_cast<uptr_t>(std::max(0, line))));
}

QString EditorView::lineTextAt(int line) const {
	if (line < 0 || line >= lineCount())
		return QString();
	const int start = static_cast<int>(send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(line)));
	const int end = static_cast<int>(send(SCI_GETLINEENDPOSITION,
		static_cast<uptr_t>(line)));
	if (end <= start)
		return QString();
	QByteArray buffer(end - start + 1, '\0');
	Sci_TextRange range;
	range.chrg.cpMin = start;
	range.chrg.cpMax = end;
	range.lpstrText = buffer.data();
	send(SCI_GETTEXTRANGE, 0, reinterpret_cast<sptr_t>(&range));
	return QString::fromUtf8(buffer.constData(), end - start);
}

namespace {

/// 收集 line 中 fromChar 之后的注释段：// 与 /* */ 都算，字符串里的不算。
QStringList scanCommentSegments(const QString &line, int fromChar, bool *openBlock) {
	QStringList segments;
	bool inString = false;
	int i = 0;
	while (i < line.size()) {
		const QChar ch = line.at(i);
		const QChar next = i + 1 < line.size() ? line.at(i + 1) : QChar();
		if (inString) {
			if (ch == QLatin1Char('\\')) {
				i += 2;
				continue;
			}
			if (ch == QLatin1Char('"'))
				inString = false;
			++i;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			inString = true;
			++i;
			continue;
		}
		if (ch == QLatin1Char('/') && next == QLatin1Char('/')) {
			if (i >= fromChar)
				segments.append(line.mid(i).trimmed());
			break;
		}
		if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
			const int end = line.indexOf(QStringLiteral("*/"), i + 2);
			if (end < 0) {
				if (i >= fromChar)
					segments.append(line.mid(i).trimmed());
				if (openBlock)
					*openBlock = true;
				break;
			}
			if (i >= fromChar)
				segments.append(line.mid(i, end + 2 - i).trimmed());
			i = end + 2;
			continue;
		}
		++i;
	}
	return segments;
}

} // namespace

QString EditorView::commentLineAbove(int line) const {
	if (line <= 0 || line > lineCount())
		return QString();
	const QString prev = lineTextAt(line - 1).trimmed();
	if (prev.isEmpty())
		return QString();
	if (prev.startsWith(QLatin1String("//")))
		return prev;
	if (prev.startsWith(QLatin1String("/*"))) {
		const int end = prev.indexOf(QStringLiteral("*/"));
		// 单行块注释必须是纯注释行；后面还有代码时不算“属于本信号”。
		if (end >= 0 && prev.mid(end + 2).trimmed().isEmpty())
			return prev;
	}
	if (!prev.endsWith(QLatin1String("*/")) && !prev.startsWith(QLatin1Char('*')))
		return QString();
	// 多行块注释：从上一行向上找 /* 起点，最多回看 40 行。
	QStringList parts{prev};
	for (int probe = line - 2; probe >= 0 && probe >= line - 40; --probe) {
		const QString text = lineTextAt(probe).trimmed();
		if (text.isEmpty())
			break;
		parts.prepend(text);
		if (text.contains(QLatin1String("/*")))
			return parts.join(QLatin1Char('\n'));
		if (text.startsWith(QLatin1String("//"))
			|| (!text.startsWith(QLatin1Char('*')) && !text.endsWith(QLatin1String("*/")))) {
			break;
		}
	}
	return QString();
}

QStringList EditorView::trailingComments(int line, int bytePosition) const {
	if (line < 0 || line >= lineCount())
		return QStringList();
	const QString text = lineTextAt(line);
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(line)));
	const int byteColumn = std::clamp(bytePosition - lineStart, 0,
		static_cast<int>(text.toUtf8().size()));
	const int charColumn = QString::fromUtf8(text.toUtf8().left(byteColumn)).size();
	bool openBlock = false;
	QStringList segments = scanCommentSegments(text, charColumn, &openBlock);
	if (!segments.isEmpty() && openBlock) {
		QString &last = segments.last();
		for (int next = line + 1; next < lineCount() && next <= line + 40; ++next) {
			const QString nextText = lineTextAt(next).trimmed();
			last += QLatin1Char('\n') + nextText;
			if (nextText.contains(QStringLiteral("*/")))
				break;
		}
	}
	return segments;
}

QString EditorView::gvimLineText(int line) const {
	return lineTextAt(line);
}

QString EditorView::gvimLinesText(int firstLine, int count) const {
	const int total = lineCount();
	if (total <= 0)
		return QString();
	firstLine = std::clamp(firstLine, 0, total - 1);
	count = std::clamp(count, 1, total - firstLine);
	QString text;
	for (int line = firstLine; line < firstLine + count; ++line)
		text += gvimLineText(line) + QLatin1Char('\n');
	return text;
}

void EditorView::gvimSetCaret(int position) {
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	position = std::clamp(position, 0, length);
	send(SCI_GOTOPOS, static_cast<uptr_t>(position));
	send(SCI_SCROLLCARET);
}

bool EditorView::gvimEnsureWritable() {
	if (!ensureWritable() || send(SCI_GETREADONLY)) {
		m_gvimMessage = QStringLiteral("E45: 文件只读（请先用 p4 edit 或解除只读）");
		emit gvimStateChanged();
		return false;
	}
	return true;
}

void EditorView::updateGvimInputMethod() {
	// Normal/Command 的字母必须作为 vi 命令进入，不能被系统输入法截走；
	// Insert 恢复正常输入法（含内置拼音或系统 IME）。
	const bool enableInputMethod = !m_gvimEnabled || m_gvimMode == GvimMode::Insert;
	setAttribute(Qt::WA_InputMethodEnabled, enableInputMethod);
	if (QGuiApplication::inputMethod()) {
		QGuiApplication::inputMethod()->update(Qt::ImEnabled);
		if (!enableInputMethod)
			QGuiApplication::inputMethod()->reset();
	}
}

void EditorView::gvimDeleteLines(int firstLine, int count, bool useRegister, bool grouped) {
	if (!gvimEnsureWritable())
		return;
	const int total = lineCount();
	if (total <= 0)
		return;
	firstLine = std::clamp(firstLine, 0, total - 1);
	count = std::clamp(count, 1, total - firstLine);
	if (useRegister)
		m_gvimRegister = gvimLinesText(firstLine, count);
	int start = gvimLineStart(firstLine);
	int end = gvimLineEnd(firstLine + count - 1);
	if (firstLine + count < total)
		end = gvimLineStart(firstLine + count);
	else if (firstLine > 0)
		start = gvimLineStart(firstLine) - 1;
	if (end <= start)
		return;
	if (grouped)
		send(SCI_BEGINUNDOACTION);
	send(SCI_DELETERANGE, static_cast<uptr_t>(start), end - start);
	if (grouped)
		send(SCI_ENDUNDOACTION);
	const int remaining = lineCount();
	if (remaining > 0)
		gvimSetCaret(gvimLineStart(std::clamp(firstLine, 0, remaining - 1)));
}

void EditorView::gvimYankLines(int firstLine, int count) {
	m_gvimRegister = gvimLinesText(firstLine, count);
}

void EditorView::gvimPasteLines(int count, bool before) {
	if (m_gvimRegister.isEmpty()) {
		m_gvimMessage = QStringLiteral("E353: 寄存器为空");
		emit gvimStateChanged();
		return;
	}
	if (!gvimEnsureWritable())
		return;
	const int line = currentLine();
	const bool hasNewline = gvimLineEnd(line) < static_cast<int>(send(SCI_GETTEXTLENGTH))
		&& send(SCI_GETCHARAT, gvimLineEnd(line)) == '\n';
	int position = before ? gvimLineStart(line) : gvimLineEnd(line);
	QString text = m_gvimRegister.repeated(count);
	if (!before) {
		if (hasNewline)
			++position;
		else
			text.prepend(QLatin1Char('\n'));
	}
	send(SCI_BEGINUNDOACTION);
	send(SCI_INSERTTEXT, static_cast<uptr_t>(position),
		reinterpret_cast<sptr_t>(text.toUtf8().constData()));
	send(SCI_ENDUNDOACTION);
	const int targetLine = before ? line : line + 1;
	gvimSetCaret(gvimLineStart(std::clamp(targetLine, 0, lineCount() - 1)));
	m_gvimMessage = QStringLiteral("粘贴 %1 行").arg(count);
}

void EditorView::gvimOpenLine(bool below) {
	if (!gvimEnsureWritable())
		return;
	const int line = currentLine();
	const int position = below ? gvimLineEnd(line) : gvimLineStart(line);
	send(SCI_BEGINUNDOACTION);
	send(SCI_INSERTTEXT, static_cast<uptr_t>(position),
		reinterpret_cast<sptr_t>("\n"));
	send(SCI_ENDUNDOACTION);
	const int targetLine = below ? line + 1 : line;
	gvimSetCaret(gvimLineStart(std::clamp(targetLine, 0, lineCount() - 1)));
	setGvimMode(GvimMode::Insert);
	m_gvimPending.clear();
	m_gvimCountText.clear();
	m_gvimMessage.clear();
	updateGvimInputMethod();
	emit gvimStateChanged();
}

bool EditorView::gvimMoveScreenLine(int delta, int count) {
	const int line = std::clamp(currentLine() + delta * count, 0,
		std::max(0, lineCount() - 1));
	const int column = currentColumn();
	gotoLine(line);
	setCaretPosition(line, column);
	return true;
}

bool EditorView::gvimBackwardWord(int count, bool bigWord) {
	const QByteArray text = documentText().toUtf8();
	if (text.isEmpty())
		return false;
	auto isWord = [bigWord](char c) {
		if (bigWord)
			return c != ' ' && c != '\t' && c != '\n' && c != '\r';
		return isIdentChar(c) || static_cast<unsigned char>(c) >= 0x80;
	};
	int position = static_cast<int>(send(SCI_GETCURRENTPOS));
	position = std::clamp(position, 0, static_cast<int>(text.size()) - 1);
	for (int i = 0; i < count; ++i) {
		if (position > 0)
			--position;
		while (position > 0 && !isWord(text.at(position)))
			--position;
		while (position > 0 && isWord(text.at(position - 1)))
			--position;
		while (position + 1 < text.size() && isWord(text.at(position + 1)))
			++position;
	}
	gvimSetCaret(position);
	return true;
}

void EditorView::gvimLineLastNonBlank() {
	const int start = gvimLineStart(currentLine());
	int position = gvimLineEnd(currentLine());
	if (position > start)
		--position;
	while (position > start) {
		const char ch = static_cast<char>(send(SCI_GETCHARAT, position));
		if (ch != ' ' && ch != '\t')
			break;
		--position;
	}
	gvimSetCaret(position);
}

void EditorView::gvimExecuteCommandLine() {
	const QString command = m_gvimCommand.trimmed();
	const QChar prefix = m_gvimCommandPrefix;
	m_gvimCommand.clear();
	setGvimMode(GvimMode::Normal);
	updateGvimInputMethod();
	if (command.isEmpty()) {
		emit gvimStateChanged();
		return;
	}
	if (prefix == QLatin1Char('/') || prefix == QLatin1Char('?')) {
		gvimExecuteSearch(command, prefix);
		emit gvimStateChanged();
		return;
	}
	gvimExecuteExCommand(command);
	emit gvimStateChanged();
}

void EditorView::gvimExecuteExCommand(const QString &body) {
	const QString command = body.trimmed();
	if (command == QLatin1String("w") || command == QLatin1String("write")
		|| command == QLatin1String("q") || command == QLatin1String("q!")
		|| command == QLatin1String("quit") || command == QLatin1String("quit!")
		|| command == QLatin1String("wq") || command == QLatin1String("x")
		|| command == QLatin1String("xit") || command == QLatin1String("e")
		|| command == QLatin1String("e!") || command == QLatin1String("edit")
		|| command == QLatin1String("edit!")) {
		QString normalized = command;
		if (normalized == QLatin1String("write")) normalized = QStringLiteral("w");
		if (normalized == QLatin1String("quit")) normalized = QStringLiteral("q");
		if (normalized == QLatin1String("quit!")) normalized = QStringLiteral("q!");
		if (normalized == QLatin1String("xit")) normalized = QStringLiteral("x");
		if (normalized == QLatin1String("edit")) normalized = QStringLiteral("e");
		if (normalized == QLatin1String("edit!")) normalized = QStringLiteral("e!");
		emit gvimFileCommandRequested(normalized);
		return;
	}
	if (command == QLatin1String("gvoff")) {
		setGvimEnabled(false);
		return;
	}
	if (command == QLatin1String("a") || command == QLatin1String("i")
		|| command == QLatin1String("o")) {
		const bool below = command != QLatin1String("i");
		gvimOpenLine(below);
		return;
	}
	if (command == QLatin1String("d")) {
		gvimDeleteLines(currentLine(), 1, true, true);
		m_gvimMessage = QStringLiteral("删除当前行");
		return;
	}
	if (command == QLatin1String("%d")) {
		if (!gvimEnsureWritable())
			return;
		m_gvimRegister = documentText() + (documentText().endsWith(QLatin1Char('\n'))
			? QString() : QStringLiteral("\n"));
		send(SCI_BEGINUNDOACTION);
		send(SCI_DELETERANGE, 0, static_cast<int>(send(SCI_GETTEXTLENGTH)));
		send(SCI_ENDUNDOACTION);
		m_gvimMessage = QStringLiteral("删除全部行");
		return;
	}
	if (command == QLatin1String("noh") || command == QLatin1String("nohlsearch")) {
		gvimClearSearchHighlight();
		m_gvimMessage = QStringLiteral("搜索高亮已清除");
		return;
	}
	bool allDigits = !command.isEmpty();
	for (const QChar ch : command)
		allDigits = allDigits && ch.isDigit();
	if (allDigits) {
		const int line = command.toInt();
		gotoLine(std::clamp(line - 1, 0, std::max(0, lineCount() - 1)));
		m_gvimMessage = QStringLiteral("第 %1 行").arg(line);
		return;
	}
	if (command.startsWith(QLatin1String("s/")) || command.startsWith(QLatin1String("%s/"))) {
		const bool wholeDocument = command.startsWith(QLatin1String("%s/"));
		const QString spec = wholeDocument ? command.mid(1) : command;
		// 识别转义的分隔符（:s/a\/b/c/），否则正则里的 / 会把命令截断。
		const int firstSlash = nextUnescapedSlash(spec, 1);
		const int secondSlash = firstSlash < 0 ? -1 : nextUnescapedSlash(spec, firstSlash + 1);
		const int thirdSlash = secondSlash < 0 ? -1 : nextUnescapedSlash(spec, secondSlash + 1);
		if (firstSlash < 0 || secondSlash < 0) {
			m_gvimMessage = QStringLiteral("E: 替换格式为 s/旧/新/[g]");
			return;
		}
		const QString pattern = unescapeSlash(
			spec.mid(firstSlash + 1, secondSlash - firstSlash - 1));
		const QString replacement = unescapeSlash(spec.mid(secondSlash + 1,
			thirdSlash < 0 ? -1 : thirdSlash - secondSlash - 1));
		const QString flags = thirdSlash < 0 ? QString() : spec.mid(thirdSlash + 1);
		gvimReplaceInLines(pattern, replacement, flags.contains(QLatin1Char('g')),
			wholeDocument, flags.contains(QLatin1Char('i')));
		return;
	}
	if (command.startsWith(QLatin1String("g/")) && command.endsWith(QLatin1String("/d"))) {
		const QString pattern = command.mid(2, command.size() - 4);
		gvimDeleteMatchingLines(pattern);
		return;
	}
	if (command.startsWith(QLatin1String("r "))) {
		gvimReadFileAfterLine(command.mid(2).trimmed());
		return;
	}
	m_gvimMessage = QStringLiteral("E492: 未支持命令：%1").arg(command);
}

void EditorView::gvimExecuteSearch(const QString &pattern, QChar direction) {
	if (pattern.isEmpty())
		return;
	const QRegularExpression re(pattern);
	if (!re.isValid()) {
		m_gvimMessage = QStringLiteral("E: 正则无效：%1").arg(re.errorString());
		return;
	}
	m_gvimSearchPattern = pattern;
	m_gvimSearchBackward = direction == QLatin1Char('?');
	const bool found = gvimSearchSelect(pattern, m_gvimSearchBackward);
	const int marks = gvimHighlightSearch(pattern);
	if (!found)
		m_gvimMessage = QStringLiteral("E486: 未找到：%1").arg(pattern);
	else if (marks > 0)
		m_gvimMessage = QStringLiteral("匹配 %1 处").arg(marks);
}

bool EditorView::gvimSearchSelect(const QString &pattern, bool backward, bool wrap) {
	if (pattern.isEmpty())
		return false;
	const QRegularExpression re(pattern);
	if (!re.isValid()) {
		m_gvimMessage = QStringLiteral("E: 正则无效：%1").arg(re.errorString());
		return false;
	}
	const QString text = documentText();
	if (text.isEmpty())
		return false;
	const QByteArray utf8 = text.toUtf8();
	const int bytePosition = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int charPosition = QString::fromUtf8(
		utf8.left(std::clamp(bytePosition, 0, static_cast<int>(utf8.size())))).size();
	const int backwardLimit = backward
		? QString::fromUtf8(utf8.left(send(SCI_GETSELECTIONSTART))).size() : charPosition;
	int firstStart = -1;
	int firstLength = 0;
	int lastStart = -1;
	int lastLength = 0;
	int start = -1;
	int length = 0;
	auto it = re.globalMatch(text);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		if (match.capturedLength() <= 0)
			continue;
		if (firstStart < 0) {
			firstStart = match.capturedStart();
			firstLength = match.capturedLength();
		}
		lastStart = match.capturedStart();
		lastLength = match.capturedLength();
		if (!backward && start < 0 && match.capturedStart() > charPosition) {
			start = match.capturedStart();
			length = match.capturedLength();
		}
		if (backward && match.capturedStart() < backwardLimit) {
			start = match.capturedStart();
			length = match.capturedLength();
		}
	}
	if (start < 0 && wrap) {
		start = backward ? lastStart : firstStart;
		length = backward ? lastLength : firstLength;
	}
	if (start < 0)
		return false;
	const int startByte = text.left(start).toUtf8().size();
	const int lengthByte = text.mid(start, length).toUtf8().size();
	if (lengthByte <= 0)
		return false;
	send(SCI_SETSEL, static_cast<uptr_t>(startByte),
		static_cast<sptr_t>(startByte + lengthByte));
	send(SCI_SCROLLCARET);
	return true;
}

int EditorView::gvimHighlightSearch(const QString &pattern) {
	gvimClearSearchHighlight();
	const QRegularExpression re(pattern);
	if (pattern.isEmpty() || !re.isValid())
		return 0;
	const QString text = documentText();
	if (text.isEmpty())
		return 0;
	send(SCI_INDICSETSTYLE, kGvimSearchIndicator, INDIC_STRAIGHTBOX);
	send(SCI_INDICSETFORE, kGvimSearchIndicator,
		colour(m_theme.occurrence.red(), m_theme.occurrence.green(), m_theme.occurrence.blue()));
	send(SCI_INDICSETALPHA, kGvimSearchIndicator, 70);
	send(SCI_INDICSETOUTLINEALPHA, kGvimSearchIndicator, 170);
	send(SCI_SETINDICATORCURRENT, kGvimSearchIndicator, 0);
	int charCursor = 0;
	int byteCursor = 0;
	auto it = re.globalMatch(text);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		if (match.capturedLength() <= 0)
			continue;
		byteCursor += text.mid(charCursor, match.capturedStart() - charCursor).toUtf8().size();
		charCursor = match.capturedStart();
		const int byteLength = match.captured().toUtf8().size();
		if (byteLength <= 0)
			continue;
		send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(byteCursor), byteLength);
		m_gvimSearchMarks.append(qMakePair(byteCursor, byteLength));
	}
	refreshMinimapMarks();
	return m_gvimSearchMarks.size();
}

void EditorView::gvimClearSearchHighlight() {
	if (m_gvimSearchMarks.isEmpty())
		return;
	send(SCI_SETINDICATORCURRENT, kGvimSearchIndicator, 0);
	send(SCI_INDICATORCLEARRANGE, 0, static_cast<int>(send(SCI_GETTEXTLENGTH)));
	m_gvimSearchMarks.clear();
	refreshMinimapMarks();
}

void EditorView::gvimRepeatSearch(bool opposite) {
	if (m_gvimSearchPattern.isEmpty()) {
		m_gvimMessage = QStringLiteral("E35: 没有上一次搜索");
		emit gvimStateChanged();
		return;
	}
	const bool backward = opposite ? !m_gvimSearchBackward : m_gvimSearchBackward;
	if (!gvimSearchSelect(m_gvimSearchPattern, backward))
		m_gvimMessage = QStringLiteral("E486: 未找到：%1").arg(m_gvimSearchPattern);
	emit gvimStateChanged();
}

bool EditorView::gvimReplaceInLines(const QString &pattern, const QString &replacement,
	bool global, bool wholeDocument, bool ignoreCase) {
	// vim 行为：空模式复用上一次搜索模式。
	const QString effective = pattern.isEmpty() ? m_gvimSearchPattern : pattern;
	if (effective.isEmpty()) {
		m_gvimMessage = QStringLiteral("E: 替换模式不能为空");
		return false;
	}
	QRegularExpression re(effective);
	if (ignoreCase)
		re.setPatternOptions(QRegularExpression::CaseInsensitiveOption);
	if (!re.isValid()) {
		m_gvimMessage = QStringLiteral("E: 正则无效：%1").arg(re.errorString());
		return false;
	}
	if (!gvimEnsureWritable())
		return false;
	const int total = lineCount();
	if (total <= 0)
		return false;
	const int firstLine = wholeDocument ? 0 : currentLine();
	const int lastLine = wholeDocument ? total - 1 : currentLine();
	const int caretLine = currentLine();
	int changes = 0;
	send(SCI_BEGINUNDOACTION);
	for (int line = lastLine; line >= firstLine; --line) {
		const QString text = gvimLineText(line);
		QString updated = text;
		const int count = replaceInLine(re, &updated, replacement, global);
		if (count <= 0 || updated == text)
			continue;
		const int start = gvimLineStart(line);
		send(SCI_DELETERANGE, static_cast<uptr_t>(start), text.toUtf8().size());
		send(SCI_INSERTTEXT, static_cast<uptr_t>(start),
			reinterpret_cast<sptr_t>(updated.toUtf8().constData()));
		changes += count;
	}
	send(SCI_ENDUNDOACTION);
	gotoLine(std::clamp(caretLine, 0, std::max(0, lineCount() - 1)));
	m_gvimMessage = QStringLiteral("替换 %1 处").arg(changes);
	return changes > 0;
}

void EditorView::gvimDeleteMatchingLines(const QString &pattern) {
	if (pattern.isEmpty()) {
		m_gvimMessage = QStringLiteral("E: 匹配模式不能为空");
		return;
	}
	const QRegularExpression re(pattern);
	if (!re.isValid()) {
		m_gvimMessage = QStringLiteral("E: 正则无效：%1").arg(re.errorString());
		return;
	}
	if (!gvimEnsureWritable())
		return;
	QVector<int> matches;
	for (int line = 0; line < lineCount(); ++line) {
		if (re.match(gvimLineText(line)).hasMatch())
			matches.append(line);
	}
	send(SCI_BEGINUNDOACTION);
	for (int i = matches.size() - 1; i >= 0; --i)
		gvimDeleteLines(matches.at(i), 1, false, false);
	send(SCI_ENDUNDOACTION);
	m_gvimMessage = QStringLiteral("删除 %1 行").arg(matches.size());
}

void EditorView::gvimReadFileAfterLine(const QString &path) {
	QString target = path;
	QFileInfo info(target);
	if (!info.isAbsolute() && !filePath().isEmpty())
		target = QFileInfo(filePath()).dir().filePath(path);
	QFile file(target);
	if (!file.open(QIODevice::ReadOnly)) {
		m_gvimMessage = QStringLiteral("E484: 无法读取 %1").arg(path);
		return;
	}
	QString text = QString::fromUtf8(file.readAll());
	if (text.isEmpty())
		return;
	if (!gvimEnsureWritable())
		return;
	if (!text.endsWith(QLatin1Char('\n')))
		text += QLatin1Char('\n');
	const int line = currentLine();
	const bool hasNewline = gvimLineEnd(line) < static_cast<int>(send(SCI_GETTEXTLENGTH))
		&& send(SCI_GETCHARAT, gvimLineEnd(line)) == '\n';
	int position = gvimLineEnd(line);
	QString insert = text;
	if (hasNewline)
		++position;
	else
		insert.prepend(QLatin1Char('\n'));
	send(SCI_BEGINUNDOACTION);
	send(SCI_INSERTTEXT, static_cast<uptr_t>(position),
		reinterpret_cast<sptr_t>(insert.toUtf8().constData()));
	send(SCI_ENDUNDOACTION);
	m_gvimMessage = QStringLiteral("读入 %1").arg(path);
}

QRect EditorView::caretRectOnScreen() const {
	const int position = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int x = static_cast<int>(send(SCI_POINTXFROMPOSITION, 0, position));
	const int y = static_cast<int>(send(SCI_POINTYFROMPOSITION, 0, position));
	const int line = static_cast<int>(send(SCI_LINEFROMPOSITION, position));
	const int height = std::max(1, static_cast<int>(send(SCI_TEXTHEIGHT, line)));
	const int width = std::max(1, static_cast<int>(send(SCI_GETCARETWIDTH)));

	QPoint point(x, y);
	point.rx() -= horizontalScrollBar()->value();
	point.ry() -= verticalScrollBar()->value();

	return QRect(viewport()->mapToGlobal(point), QSize(width, height));
}

QString EditorView::caretLineColumnText() const {
	const int position = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int line = static_cast<int>(send(SCI_LINEFROMPOSITION, position));
	const int column = static_cast<int>(send(SCI_GETCOLUMN, position));
	return QStringLiteral("行 %1, 列 %2").arg(line + 1).arg(column + 1);
}

void EditorView::toggleLineComment() {
	if (!ensureWritable())
		return;
	const int firstLine = static_cast<int>(send(SCI_LINEFROMPOSITION, send(SCI_GETSELECTIONSTART)));
	const int lastLine = static_cast<int>(send(SCI_LINEFROMPOSITION, send(SCI_GETSELECTIONEND)));

	auto lineText = [this](int line) {
		const int length = static_cast<int>(send(SCI_LINELENGTH, line));
		QByteArray buffer(length + 1, '\0');
		send(SCI_GETLINE, static_cast<uptr_t>(line), reinterpret_cast<sptr_t>(buffer.data()));
		return QString::fromUtf8(buffer.constData());
	};

	bool commentAll = true;
	for (int line = firstLine; line <= lastLine; ++line) {
		const QString text = lineText(line);
		if (text.trimmed().isEmpty())
			continue;
		if (!text.trimmed().startsWith(QStringLiteral("//"))) {
			commentAll = false;
			break;
		}
	}

	send(SCI_BEGINUNDOACTION);
	for (int line = lastLine; line >= firstLine; --line) {
		const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, line));
		const int indent = static_cast<int>(send(SCI_GETLINEINDENTPOSITION, line));
		const QString text = lineText(line);

		if (commentAll) {
			const int slash = text.indexOf(QStringLiteral("//"));
			if (slash < 0)
				continue;
			// 与添加时对称：优先去掉 "// "，没有跟随空格时去掉 "//"
			const int removeLength = text.mid(slash, 3) == QStringLiteral("// ") ? 3 : 2;
			send(SCI_SETSEL, lineStart + slash + removeLength, lineStart + slash);
			sends(SCI_REPLACESEL, 0, "");
		} else {
			if (text.trimmed().isEmpty())
				continue;
			send(SCI_SETSEL, indent, indent);
			sends(SCI_REPLACESEL, 0, "// ");
		}
	}
	send(SCI_ENDUNDOACTION);
}

void EditorView::gotoLine(int line) {
	const int clamped = std::max(0, line);
	send(SCI_GOTOLINE, static_cast<uptr_t>(clamped));
}

void EditorView::gotoLineColumn(int line, int column) {
	if (line <= 0) {
		gotoLine(0);
		centerLine(0);
		return;
	}
	const int lastLine = std::max(0, lineCount() - 1);
	const int target = std::clamp(line - 1, 0, lastLine);
	sptr_t position = send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(target));
	if (column > 0) {
		// SCI_FINDCOLUMN 按字符（含宽字符/制表符展开）换算，避免把终端列当字节列。
		position = send(SCI_FINDCOLUMN, static_cast<uptr_t>(target),
			static_cast<sptr_t>(column - 1));
		const sptr_t lineEnd = send(SCI_GETLINEENDPOSITION,
			static_cast<uptr_t>(target));
		position = std::min(position, lineEnd);
	}
	send(SCI_GOTOPOS, static_cast<uptr_t>(position));
	centerLine(target);
	send(SCI_ENSUREVISIBLE, static_cast<uptr_t>(target));
}

void EditorView::centerLine(int line) {
	const int lastLine = std::max(0, static_cast<int>(send(SCI_GETLINECOUNT)) - 1);
	const int clamped = std::clamp(line, 0, lastLine);
	send(SCI_ENSUREVISIBLE, static_cast<uptr_t>(clamped));
	const int first = static_cast<int>(send(SCI_GETFIRSTVISIBLELINE));
	const int visible = std::max(1, static_cast<int>(send(SCI_LINESONSCREEN)));
	send(SCI_LINESCROLL, 0, clamped - (first + visible / 2));
}

int EditorView::currentLine() const {
	const int pos = static_cast<int>(send(SCI_GETCURRENTPOS));
	return static_cast<int>(send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(pos)));
}

int EditorView::currentColumn() const {
	const int pos = static_cast<int>(send(SCI_GETCURRENTPOS));
	return static_cast<int>(send(SCI_GETCOLUMN, static_cast<uptr_t>(pos)));
}

void EditorView::setCaretPosition(int line, int byteColumn) {
	const int clampedLine = std::max(0, line);
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(clampedLine)));
	const int lineEnd = static_cast<int>(send(SCI_GETLINEENDPOSITION, static_cast<uptr_t>(clampedLine)));
	const int position = std::clamp(lineStart + std::max(0, byteColumn), lineStart, lineEnd);
	send(SCI_SETSEL, static_cast<uptr_t>(position), static_cast<sptr_t>(position));
	send(SCI_ENSUREVISIBLE, static_cast<uptr_t>(clampedLine));
}

void EditorView::selectionByteRange(int *start, int *end) const {
	const int from = static_cast<int>(send(SCI_GETSELECTIONSTART));
	const int to = static_cast<int>(send(SCI_GETSELECTIONEND));
	if (start)
		*start = std::min(from, to);
	if (end)
		*end = std::max(from, to);
}

QString EditorView::selectedText() const {
	int start = 0;
	int end = 0;
	selectionByteRange(&start, &end);
	if (end <= start)
		return QString();
	const QByteArray bytes = documentText().toUtf8();
	if (start < 0 || end > bytes.size())
		return QString();
	return QString::fromUtf8(bytes.constData() + start, end - start);
}

bool EditorView::insertTextAtSelection(const QString &text) {
	if (text.isEmpty())
		return true;
	if (!ensureWritable())
		return false;
	// 换行跟随当前文档（CRLF 文件里插入的多行片段不能混进裸 LF）。
	QString normalized = text;
	normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
	const int eolMode = static_cast<int>(send(SCI_GETEOLMODE));
	if (eolMode == SC_EOL_CRLF)
		normalized.replace(QStringLiteral("\n"), QStringLiteral("\r\n"));
	else if (eolMode == SC_EOL_CR)
		normalized.replace(QStringLiteral("\n"), QStringLiteral("\r"));
	const QByteArray utf8 = normalized.toUtf8();
	send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
	setFocus();
	return true;
}

QString EditorView::symbolAt(int position, int *startPosition, bool *macro) const {
	if (macro)
		*macro = false;
	if (startPosition)
		*startPosition = -1;
	const int length = static_cast<int>(send(SCI_GETTEXTLENGTH));
	if (position < 0 || position > length)
		return QString();

	auto charAt = [this](int pos) -> char {
		if (pos < 0)
			return '\0';
		return static_cast<char>(send(SCI_GETCHARAT, static_cast<uptr_t>(pos)));
	};

	int probe = position;
	if (charAt(probe) == '`') {
		if (!isIdentStart(charAt(probe + 1)))
			return QString();
		++probe;
	} else if (!isIdentChar(charAt(probe))) {
		if (probe > 0 && isIdentChar(charAt(probe - 1)))
			--probe;
		else
			return QString();
	}

	const int start = static_cast<int>(send(SCI_WORDSTARTPOSITION, static_cast<uptr_t>(probe), 1));
	const int end = static_cast<int>(send(SCI_WORDENDPOSITION, static_cast<uptr_t>(probe), 1));
	if (end <= start || !isIdentStart(charAt(start)))
		return QString();

	QByteArray buffer(end - start + 1, '\0');
	Sci_TextRange range;
	range.chrg.cpMin = start;
	range.chrg.cpMax = end;
	range.lpstrText = buffer.data();
	send(SCI_GETTEXTRANGE, 0, reinterpret_cast<sptr_t>(&range));

	if (startPosition)
		*startPosition = start;
	if (macro)
		*macro = start > 0 && charAt(start - 1) == '`';
	return QString::fromUtf8(buffer.constData());
}

int EditorView::positionFromPoint(const QPoint &point, bool character) const {
	// Scintilla 内部坐标为像素；PixelAligned 缩放下需要用物理像素换算。
	const qreal stored = viewport()->property("ScintillaScale").toDouble();
	const qreal scale = stored > 0.0 ? stored : 1.0;
	const int x = qRound(point.x() * scale);
	const int y = qRound(point.y() * scale);
	return static_cast<int>(send(character ? SCI_CHARPOSITIONFROMPOINTCLOSE : SCI_POSITIONFROMPOINTCLOSE, static_cast<uptr_t>(x),
		static_cast<sptr_t>(y)));
}

int EditorView::lineAtPosition(int position) const {
	return static_cast<int>(send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(std::max(0, position))));
}

QString EditorView::symbolAtCaretOrSelection(int *position, bool *macro) const {
	int selStart = 0;
	int selEnd = 0;
	selectionByteRange(&selStart, &selEnd);
	if (selEnd > selStart) {
		const QByteArray bytes = documentText().toUtf8();
		const QString selected = QString::fromUtf8(bytes.constData() + selStart, selEnd - selStart).trimmed();
		bool identifier = !selected.isEmpty();
		for (int i = 0; identifier && i < selected.size(); ++i) {
			const QChar ch = selected.at(i);
			identifier = ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
		}
		identifier = identifier && (selected.at(0).isLetter() || selected.at(0) == QLatin1Char('_')
			|| selected.at(0) == QLatin1Char('$'));
		if (identifier) {
			if (position)
				*position = selStart;
			if (macro)
				*macro = selStart > 0 && send(SCI_GETCHARAT, static_cast<uptr_t>(selStart - 1)) == '`';
			return selected;
		}
	}
	const int caret = static_cast<int>(send(SCI_GETCURRENTPOS));
	return symbolAt(caret, position, macro);
}

void EditorView::requestDefinitionAtCaret() {
	int position = -1;
	bool macro = false;
	const QString symbol = symbolAtCaretOrSelection(&position, &macro);
	if (symbol.isEmpty() || position < 0) {
		emit noticeText(QStringLiteral("光标处没有可跳转的标识符"));
		return;
	}
	emit symbolDefinitionRequested(symbol, position, macro);
}

void EditorView::requestSignalTrace(bool drivers) {
	int position = -1;
	bool macro = false;
	const QString symbol = symbolAtCaretOrSelection(&position, &macro);
	if (symbol.isEmpty() || position < 0) {
		emit noticeText(QStringLiteral("光标处没有可追踪的标识符"));
		return;
	}
	emit signalTraceRequested(symbol, position, drivers);
}

void EditorView::startCompletion(const QVector<hdl::CompletionEntry> &entries) {
	if (!lang::isHdl(m_languageKey)) {
		emit noticeText(QStringLiteral("当前语言不支持 HDL 代码补全"));
		return;
	}
	if (m_builtinInputEnabled) {
		emit noticeText(QStringLiteral("内置拼音开启时不能使用代码补全；请先按 Ctrl+Shift+Space 关闭"));
		return;
	}
	if (entries.isEmpty()) {
		emit noticeText(QStringLiteral("当前上下文没有可补全的内容"));
		return;
	}
	m_completionEntries = entries;
	m_completionPrefixStart = -1;
	endSnippet();
	refreshCompletionFilter();
	if (!m_completion->isActive())
		emit noticeText(QStringLiteral("没有匹配当前前缀的补全项"));
}

void EditorView::refreshCompletionFilter() {
	if (!m_completion || m_completionEntries.isEmpty())
		return;
	const int position = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int line = static_cast<int>(send(SCI_LINEFROMPOSITION, static_cast<uptr_t>(position)));
	const int column = static_cast<int>(send(SCI_GETCOLUMN, static_cast<uptr_t>(position)));
	const int length = static_cast<int>(send(SCI_LINELENGTH, static_cast<uptr_t>(line)));
	if (column > length) {
		hideCompletion();
		return;
	}
	QByteArray buffer(length + 1, '\0');
	send(SCI_GETLINE, static_cast<uptr_t>(line), reinterpret_cast<sptr_t>(buffer.data()));
	int start = column;
	while (start > 0 && isIdentChar(buffer.at(start - 1)))
		--start;
	const QString prefix = QString::fromUtf8(buffer.constData() + start, column - start);
	m_completionPrefixStart = position - (column - start);
	m_completion->setEntries(m_completionEntries, prefix);
	if (m_completion->count() == 0) {
		hideCompletion();
		return;
	}
	placeCompletion();
	m_completion->show();
	m_completion->raise();
}

void EditorView::placeCompletion() {
	if (!m_completion)
		return;
	const QRect caret = caretRectOnScreen();
	QScreen *screen = QGuiApplication::screenAt(caret.center());
	if (!screen)
		screen = QGuiApplication::primaryScreen();
	if (!screen)
		return;
	m_completion->placeNear(caret, screen->availableGeometry());
}

void EditorView::commitCompletion(int index) {
	if (!m_completion || !m_completion->isActive())
		return;
	if (!ensureWritable())
		return;
	const hdl::CompletionEntry entry = m_completion->selectedEntry();
	const int position = static_cast<int>(send(SCI_GETCURRENTPOS));
	const int start = std::clamp(m_completionPrefixStart, 0, position);
	hideCompletion();
	if (!entry.templateId.isEmpty()) {
		emit templateCompletionRequested(entry.templateId, start, position);
		return;
	}
	if (!entry.snippet.isEmpty()) {
		applySnippet(entry.snippet, start, position);
		return;
	}
	if (entry.text.isEmpty())
		return;
	send(SCI_SETSEL, static_cast<uptr_t>(start), static_cast<sptr_t>(position));
	const QByteArray utf8 = entry.text.toUtf8();
	send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));
	(void)index;
}

bool EditorView::insertSnippetAtCaret(const QString &snippetTemplate) {
	if (snippetTemplate.isEmpty() || !ensureWritable())
		return false;
	const int position = static_cast<int>(send(SCI_GETCURRENTPOS));
	applySnippet(snippetTemplate, position, position);
	return true;
}

void EditorView::applySnippet(const QString &snippetTemplate, int prefixStart, int caretPos) {
	if (!ensureWritable())
		return;
	const QString unit = indentationUnit();
	const int line = static_cast<int>(send(SCI_LINEFROMPOSITION,
		static_cast<uptr_t>(prefixStart)));
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)));
	QString baseIndent;
	for (int p = lineStart; p < prefixStart; ++p) {
		const char ch = static_cast<char>(send(SCI_GETCHARAT, static_cast<uptr_t>(p)));
		if (ch != ' ' && ch != '\t')
			break;
		baseIndent += QChar(ch);
	}
	const QStringList lines = snippetTemplate.split(QLatin1Char('\n'));
	QString expanded;
	struct Placeholder {
		int charStart = 0;
		QString name;
	};
	QVector<Placeholder> placeholders;
	for (int li = 0; li < lines.size(); ++li) {
		QString raw = lines.at(li);
		int level = 0;
		while (raw.startsWith(QLatin1Char('>'))) {
			raw.remove(0, 1);
			++level;
		}
		if (li > 0) {
			expanded += QLatin1Char('\n') + baseIndent;
			for (int k = 0; k < level; ++k)
				expanded += unit;
		}
		for (int i = 0; i < raw.size();) {
			if (raw.at(i) == QLatin1Char('$') && i + 1 < raw.size()
				&& raw.at(i + 1) == QLatin1Char('{')) {
				const int close = raw.indexOf(QLatin1Char('}'), i + 2);
				if (close < 0) {
					expanded += raw.at(i);
					++i;
					continue;
				}
				const QString name = raw.mid(i + 2, close - i - 2);
				if (!name.isEmpty())
					placeholders.append({int(expanded.size()), name});
				expanded += name;
				i = close + 1;
			} else {
				expanded += raw.at(i);
				++i;
			}
		}
	}
	// Scintilla 位置按 UTF-8 字节计，占位符名字可能含中文，不能直接用 QString 下标。
	QVector<SnippetStop> stops;
	QVector<int> order;
	QSet<QString> seenNames;
	int charCursor = 0;
	int byteCursor = 0;
	for (const Placeholder &placeholder : placeholders) {
		byteCursor += expanded.mid(charCursor,
			placeholder.charStart - charCursor).toUtf8().size();
		const int stopLength = placeholder.name.toUtf8().size();
		const int index = stops.size();
		stops.append({prefixStart + byteCursor, stopLength, placeholder.name});
		if (!seenNames.contains(placeholder.name)) {
			seenNames.insert(placeholder.name);
			order.append(index);
		}
		byteCursor += stopLength;
		charCursor = placeholder.charStart + placeholder.name.size();
	}

	endSnippet();
	// 已有副光标时补全只替换主光标处的触发词，不能把展开文本写到别处。
	if (selectionCount() > 1) {
		const int main = static_cast<int>(send(SCI_GETMAINSELECTION));
		const int start = static_cast<int>(send(SCI_GETSELECTIONNSTART, main));
		const int end = static_cast<int>(send(SCI_GETSELECTIONNEND, main));
		send(SCI_CLEARSELECTIONS);
		send(SCI_SETSEL, static_cast<uptr_t>(start), static_cast<sptr_t>(end));
	}
	send(SCI_SETSEL, static_cast<uptr_t>(prefixStart), static_cast<sptr_t>(caretPos));
	const QByteArray utf8 = expanded.toUtf8();
	send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(utf8.constData()));

	m_snippetStops = stops;
	m_snippetStopOrder = order;
	m_snippetMultiSelection = false;
	m_snippetStop = order.isEmpty() ? -1 : 0;
	if (m_snippetStop >= 0)
		selectSnippetStop(0);
}

void EditorView::selectSnippetStop(int orderIndex) {
	if (orderIndex < 0 || orderIndex >= m_snippetStopOrder.size())
		return;
	const int firstIndex = m_snippetStopOrder.at(orderIndex);
	if (firstIndex < 0 || firstIndex >= m_snippetStops.size())
		return;
	const QString name = m_snippetStops.at(firstIndex).name;
	QVector<int> group;
	for (int i = 0; i < m_snippetStops.size(); ++i) {
		if (m_snippetStops.at(i).name == name)
			group.append(i);
	}
	if (group.isEmpty())
		return;
	const SnippetStop &first = m_snippetStops.at(group.first());
	send(SCI_SETMAINSELECTION, 0);
	send(SCI_CLEARSELECTIONS);
	send(SCI_SETSEL, static_cast<uptr_t>(first.start),
		static_cast<sptr_t>(first.start + first.length));
	m_snippetMultiSelection = group.size() > 1;
	for (int k = 1; k < group.size(); ++k) {
		const SnippetStop &stop = m_snippetStops.at(group.at(k));
		send(SCI_ADDSELECTION, static_cast<uptr_t>(stop.start + stop.length),
			static_cast<sptr_t>(stop.start));
	}
	if (m_snippetMultiSelection)
		send(SCI_SETMAINSELECTION, 0);
	// 联动组内粘贴也要落到每一处；退出片段时恢复 Scintilla 默认的只粘贴主选区。
	send(SCI_SETMULTIPASTE, m_snippetMultiSelection ? SC_MULTIPASTE_EACH
		: SC_MULTIPASTE_ONCE);
	send(SCI_SCROLLRANGE, static_cast<uptr_t>(first.start),
		static_cast<sptr_t>(first.start + first.length));
}

void EditorView::gotoSnippetStop(int delta) {
	if (!snippetActive()) {
		endSnippet();
		return;
	}
	const int next = m_snippetStop + delta;
	if (next < 0 || next >= m_snippetStopOrder.size()) {
		endSnippet();
		return;
	}
	m_snippetStop = next;
	selectSnippetStop(next);
}

void EditorView::endSnippet() {
	if (m_snippetMultiSelection) {
		const int main = static_cast<int>(send(SCI_GETMAINSELECTION));
		const int start = static_cast<int>(send(SCI_GETSELECTIONNSTART, main));
		const int end = static_cast<int>(send(SCI_GETSELECTIONNEND, main));
		send(SCI_CLEARSELECTIONS);
		send(SCI_SETSEL, static_cast<uptr_t>(start), static_cast<sptr_t>(end));
		send(SCI_SETMULTIPASTE, SC_MULTIPASTE_ONCE);
	}
	m_snippetStops.clear();
	m_snippetStopOrder.clear();
	m_snippetStop = -1;
	m_snippetMultiSelection = false;
}

void EditorView::handleSnippetModification(Scintilla::ModificationFlags type,
	int position, int length) {
	if (!snippetActive())
		return;
	const auto textFlags = type
		& (Scintilla::ModificationFlags::InsertText
			| Scintilla::ModificationFlags::DeleteText);
	if (textFlags == Scintilla::ModificationFlags::None)
		return;
	const auto before = type
		& (Scintilla::ModificationFlags::BeforeInsert
			| Scintilla::ModificationFlags::BeforeDelete);
	if (before != Scintilla::ModificationFlags::None)
		return;
	if ((type & (Scintilla::ModificationFlags::Undo
			| Scintilla::ModificationFlags::Redo))
		!= Scintilla::ModificationFlags::None) {
		endSnippet();
		return;
	}
	const bool inserting = (type & Scintilla::ModificationFlags::InsertText)
		!= Scintilla::ModificationFlags::None;
	const bool deleting = (type & Scintilla::ModificationFlags::DeleteText)
		!= Scintilla::ModificationFlags::None;
	if (inserting && deleting) {
		// 同时增删的通知无法可靠换算位置；已发生的文本变化保持，退出联动即可。
		endSnippet();
		return;
	}
	if (m_snippetStop < 0 || m_snippetStop >= m_snippetStopOrder.size())
		return;
	const QString name = m_snippetStops.at(m_snippetStopOrder.at(m_snippetStop)).name;
	bool touches = false;
	for (const SnippetStop &stop : m_snippetStops) {
		if (stop.name != name)
			continue;
		const int end = stop.start + stop.length;
		if (deleting) {
			if (position < end && position + length > stop.start) {
				touches = true;
				break;
			}
		} else if (position >= stop.start && position <= end) {
			touches = true;
			break;
		}
	}
	if (!touches) {
		endSnippet();
		return;
	}

	for (SnippetStop &stop : m_snippetStops) {
		const int end = stop.start + stop.length;
		if (inserting) {
			if (position < stop.start)
				stop.start += length;
			else if (position <= end)
				stop.length += length;
			continue;
		}
		if (length <= 0)
			continue;
		auto mapDeleted = [&](int x) {
			if (x <= position)
				return x;
			if (x >= position + length)
				return x - length;
			return position;
		};
		const int nextStart = mapDeleted(stop.start);
		stop.start = nextStart;
		stop.length = std::max(0, mapDeleted(end) - nextStart);
	}
}

void EditorView::hideCompletion() {
	if (m_completion)
		m_completion->clear();
	m_completionEntries.clear();
	m_completionPrefixStart = -1;
}

bool EditorView::completionActive() const {
	return m_completion && m_completion->isActive();
}

QString EditorView::symbolAtPoint(const QPoint &point, int *startPosition, bool *macro) const {
	const int position = positionFromPoint(point);
	if (position < 0) {
		if (startPosition)
			*startPosition = -1;
		if (macro)
			*macro = false;
		return QString();
	}
	return symbolAt(position, startPosition, macro);
}

QString EditorView::numberAtPoint(const QPoint &point) const {
	int position = positionFromPoint(point);
	if (position < 0)
		return QString();
	const QByteArray bytes = documentText().toUtf8();
	auto isTokenChar = [](char ch) {
		const unsigned char uch = static_cast<unsigned char>(ch);
		return std::isalnum(uch) || ch == '_' || ch == '\'';
	};
	if (position >= bytes.size() || !isTokenChar(bytes.at(position))) {
		if (position <= 0 || !isTokenChar(bytes.at(position - 1)))
			return QString();
		--position;
	}
	int start = position;
	while (start > 0 && isTokenChar(bytes.at(start - 1)))
		--start;
	int end = position;
	while (end < bytes.size() && isTokenChar(bytes.at(end)))
		++end;
	if (end - start <= 0 || end - start > 256)
		return QString();
	const QString token = QString::fromUtf8(bytes.mid(start, end - start));
	return num::parseVerilogNumber(token).valid ? token : QString();
}

void EditorView::clearHover() {
	if (m_hoverTimer)
		m_hoverTimer->stop();
	if (m_configTipTimer)
		m_configTipTimer->stop();
	m_configTipText.clear();
	hideConfigTip();
	const bool hadHover = !m_hoverSymbol.isEmpty() || !m_hoverNumber.isEmpty()
		|| m_hoverDumpPosition >= 0;
	m_hoverSymbol.clear();
	m_hoverNumber.clear();
	m_hoverDumpPosition = -1;
	m_hoverPosition = -1;
	m_hoverMacro = false;
	if (hadHover)
		emit symbolHoverCleared();
}

void EditorView::selectRange(int line, int byteColumn, int byteLength) {
	const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, line));
	const int start = lineStart + byteColumn;
	const int documentLength = static_cast<int>(send(SCI_GETTEXTLENGTH));
	const int end = std::min(start + std::max(byteLength, 0), documentLength);
	send(SCI_SETSEL, end, start);
	send(SCI_SCROLLCARET);
}

int EditorView::applyEdits(const QVector<SearchEdit> &edits) {
	if (edits.isEmpty())
		return 0;
	if (!ensureWritable())
		return 0;

	// 从后往前应用，前面的位置不受后面编辑的影响
	QVector<SearchEdit> ordered = edits;
	std::sort(ordered.begin(), ordered.end(), [](const SearchEdit &a, const SearchEdit &b) {
		if (a.line != b.line)
			return a.line > b.line;
		return a.column > b.column;
	});

	int applied = 0;
	send(SCI_BEGINUNDOACTION);
	for (const SearchEdit &edit : ordered) {
		const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE, edit.line));
		const int position = lineStart + edit.column;
		if (edit.length > 0)
			send(SCI_DELETERANGE, position, edit.length);
		const QByteArray utf8 = edit.text.toUtf8();
		send(SCI_INSERTTEXT, position, reinterpret_cast<sptr_t>(utf8.constData()));
		++applied;
	}
	send(SCI_ENDUNDOACTION);
	return applied;
}

int EditorView::markSearchMatches(const QVector<SearchMatch> &matches, const QColor &color,
	bool wholeLine, bool clearPrevious) {
	if (clearPrevious)
		clearSearchMarks();
	m_searchMarkColor = color;
	send(SCI_INDICSETSTYLE, kSearchMarkIndicator, INDIC_STRAIGHTBOX);
	send(SCI_INDICSETFORE, kSearchMarkIndicator, colour(color.red(), color.green(), color.blue()));
	send(SCI_INDICSETALPHA, kSearchMarkIndicator, 70);
	send(SCI_INDICSETOUTLINEALPHA, kSearchMarkIndicator, 180);
	send(SCI_SETINDICATORCURRENT, kSearchMarkIndicator, 0);

	QSet<quint64> knownRanges;
	for (const auto &range : m_searchMarks) {
		knownRanges.insert((static_cast<quint64>(static_cast<quint32>(range.first)) << 32)
			| static_cast<quint32>(range.second));
	}
	QSet<int> markedLines;
	for (const SearchMatch &match : matches) {
		int start = 0;
		int length = 0;
		if (wholeLine) {
			if (markedLines.contains(match.line))
				continue;
			markedLines.insert(match.line);
			start = static_cast<int>(send(SCI_POSITIONFROMLINE, match.line));
			const int end = static_cast<int>(send(SCI_GETLINEENDPOSITION, match.line));
			length = end - start;
		} else {
			start = static_cast<int>(send(SCI_POSITIONFROMLINE, match.line)) + match.column;
			length = match.length;
		}
		if (length <= 0)
			continue;
		const quint64 key = (static_cast<quint64>(static_cast<quint32>(start)) << 32)
			| static_cast<quint32>(length);
		if (knownRanges.contains(key))
			continue;
		knownRanges.insert(key);
		send(SCI_INDICATORFILLRANGE, start, length);
		m_searchMarks.append(qMakePair(start, length));
	}
	refreshMinimapMarks();
	return m_searchMarks.size();
}

bool EditorView::replaceSelectionWithText(const QString &text) {
	if (!ensureWritable())
		return false;
	const QByteArray utf8 = text.toUtf8();
	sends(SCI_REPLACESEL, utf8.size(), utf8.constData());
	return true;
}

void EditorView::clearSearchMarks() {
	if (m_searchMarks.isEmpty())
		return;
	send(SCI_SETINDICATORCURRENT, kSearchMarkIndicator, 0);
	send(SCI_INDICATORCLEARRANGE, 0, static_cast<int>(send(SCI_GETTEXTLENGTH)));
	m_searchMarks.clear();
	m_searchMarkColor = QColor();
	refreshMinimapMarks();
}

QString EditorView::markedText() const {
	if (m_searchMarks.isEmpty())
		return QString();
	const QByteArray bytes = documentText().toUtf8();
	QStringList parts;
	parts.reserve(m_searchMarks.size());
	for (const auto &range : m_searchMarks) {
		const int start = qBound(0, range.first, bytes.size());
		const int length = qBound(0, range.second, bytes.size() - start);
		if (length > 0)
			parts.append(QString::fromUtf8(bytes.mid(start, length)));
	}
	return parts.join(QLatin1Char('\n'));
}

void EditorView::cancelPreeditForEdit() {
	if (!m_insertingCommitted && m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("输入位置已改变，已取消未确认拼音"));
}

bool EditorView::preeditPositionIsCurrent() const {
	return !m_input || !m_input->isTarget(this) || !m_input->isPreeditActive()
		|| (!hasMultipleCarets() && (!m_preeditPositionValid
			|| (send(SCI_GETCURRENTPOS) == m_preeditCaret && send(SCI_GETANCHOR) == m_preeditAnchor)));
}

void EditorView::syncPopup() {
	if (!m_popup || !m_input || m_insertingCommitted)
		return;
	if (!m_input->isTarget(this) || !m_input->isPreeditActive()) {
		m_preeditPositionValid = false;
	} else {
		if (!preeditPositionIsCurrent()) {
			cancelPreeditForEdit();
			return;
		}
		if (!m_preeditPositionValid) {
			m_preeditCaret = send(SCI_GETCURRENTPOS);
			m_preeditAnchor = send(SCI_GETANCHOR);
			m_preeditPositionValid = true;
		}
	}

	const bool showPopup = m_builtinInputEnabled
		&& m_input->isPreeditActive()
		&& m_input->isTarget(this)
		&& hasFocus(); // 多标签下共享一个输入控制器，只有获得焦点的编辑器显示候选窗

	if (!showPopup) {
		m_popup->clear();
		return;
	}

	m_popup->setContent(m_input->preeditDisplay(), m_input->candidates(), m_input->currentPage());
	if (m_timingEnabled && m_candPending) {
		m_candPending = false;
		m_candLatencyUs.append(m_candTimer.nsecsElapsed() / 1000);
	}
	if (!m_popup->isVisible())
		return;

	QFont popupFont(resolvedFontFamily(), m_pointSize);
	popupFont.setFixedPitch(false); // 候选是词组，不需要等宽
	m_popup->setFont(popupFont);
	const QRect caret = caretRectOnScreen();
	QScreen *screen = compat::screenAtOrPrimary(caret.topLeft());
	const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 720);
	m_popup->placeNear(caret, available);
	m_popup->raise();
}

void EditorView::setConditionalLines(const QVector<hdl::ConditionalLine> &lines,
	bool dim, bool hints) {
	m_conditionalLines = lines;
	m_dimConditional = dim;
	m_showConditionalHints = hints;
	updateConditionalOverlay();
}

void EditorView::setMinimapTheme(const QString &key) {
	m_minimapTheme = minimapThemeKey(minimapThemeFromKey(key));
	if (m_minimap) {
		m_minimap->setThemeMode(minimapThemeFromKey(key));
		if (m_minimapMode == MinimapMode::Map)
			rebuildMinimapData();
	}
}

void EditorView::setMinimapMode(MinimapMode mode) {
	if (m_minimapMode == mode)
		return;
	m_minimapMode = mode;
	if (!m_minimap) {
		return;
	}
	if (m_minimapTimer)
		m_minimapTimer->stop();
	applyMinimapMode();
	if (mode == MinimapMode::Off) {
		m_minimap->setDocument({}, 0, 1);
		m_minimap->setMarks({});
		return;
	}
	refreshMinimapMarks();
	updateMinimapViewport();
	if (mode == MinimapMode::Map) {
		// 用户刚打开代码地图：同步采一次，避免先显示上一份文档的残影。
		rebuildMinimapData();
	} else {
		// 标尺不需要正文结构；清空可让以后切回色带时重新采样。
		m_minimap->setDocument({}, std::max(1, static_cast<int>(send(SCI_GETLINECOUNT))), 1);
	}
}

void EditorView::applyMinimapMode() {
	if (!m_minimap)
		return;
	const int width = minimapWidthForMode(m_minimapMode);
	// 右侧留白由 Scintilla 自己扣掉，正文与光标不会跑到代码地图底下。
	send(SCI_SETMARGINRIGHT, 0, width > 0 ? width : 1);
	m_minimap->setMode(m_minimapMode);
	m_minimap->setThemeMode(minimapThemeFromKey(m_minimapTheme));
	if (width <= 0) {
		m_minimap->hide();
		return;
	}
	updateMinimapGeometry();
	m_minimap->show();
	m_minimap->raise();
	updateMinimapViewport();
}

void EditorView::updateMinimapGeometry() {
	if (!m_minimap || m_minimapMode == MinimapMode::Off)
		return;
	const int width = minimapWidthForMode(m_minimapMode);
	if (width <= 0 || !viewport()) {
		m_minimap->hide();
		return;
	}
	const QRect area = viewport()->geometry();
	// 只覆盖编辑视口（自动落在竖向滚动条左侧），路径栏/状态行在父布局里，不会被压住。
	m_minimap->setGeometry(area.right() - width + 1, area.top(), width, area.height());
	m_minimap->raise();
}

void EditorView::updateMinimapViewport() {
	if (!m_minimap || m_minimapMode == MinimapMode::Off)
		return;
	const int total = std::max(1, static_cast<int>(send(SCI_GETLINECOUNT)));
	const int first = std::max(0, static_cast<int>(send(SCI_GETFIRSTVISIBLELINE)));
	const int visible = std::max(1, static_cast<int>(send(SCI_LINESONSCREEN)));
	m_minimap->setViewport(first, visible, total);
}

void EditorView::scheduleMinimapRebuild(int delayMs) {
	if (!m_minimapTimer || m_minimapMode != MinimapMode::Map)
		return;
	m_minimapTimer->start(std::max(0, delayMs));
}

void EditorView::rebuildMinimapData() {
	if (!m_minimap || m_minimapMode != MinimapMode::Map)
		return;
	const int lineCount = std::max(1, static_cast<int>(send(SCI_GETLINECOUNT)));
	// 色带每个聚合行只占不到一个像素；限制采样数量，超长文件按等距行聚合。
	constexpr int kMaxBuckets = 20000;
	const int step = std::max(1, (lineCount + kMaxBuckets - 1) / kMaxBuckets);
	QVector<MinimapLine> lines;
	lines.reserve(std::min(lineCount, kMaxBuckets));
	QHash<int, QRgb> styleColors;

	// 语义分类：当前文件不太大时用 HdlUnit 元数据 + 轻量词法扫描；
	// 超过 8 MiB 的文件退回按首个 token 着色，避免代码地图拖慢编辑。
	constexpr qint64 kMaxSemanticBytes = 8LL * 1024 * 1024;
	QVector<MinimapCategory> categories(lineCount, MinimapCategory::Default);
	QVector<MinimapBlock> blocks;
	QVector<MinimapBlock> unitSpans;
	QHash<int, quint8> controlKinds;
	bool semanticReady = false;
	const QString rawForSemantics = documentText();
	if (rawForSemantics.size() <= kMaxSemanticBytes && lineCount <= 50000) {
		semanticReady = true;
		const QStringList sourceLines = rawForSemantics.split(QLatin1Char('\n'),
			Qt::KeepEmptyParts);
		const auto analyzedDocument = analysisDocument(rawForSemantics);
		const hdl::HdlDocument &document = *analyzedDocument;
		auto setCategory = [&categories, lineCount](int line, MinimapCategory category) {
			if (line >= 0 && line < lineCount)
				categories[line] = category;
		};
		for (const hdl::HdlUnit &unit : document.units) {
			setCategory(unit.line, MinimapCategory::Definition);
			if (unit.endLine >= 0)
				setCategory(unit.endLine, MinimapCategory::Definition);
			for (const hdl::HdlPort &port : unit.ports) {
				MinimapCategory category = MinimapCategory::Declaration;
				if (port.direction == QLatin1String("input"))
					category = MinimapCategory::Input;
				else if (port.direction == QLatin1String("output"))
					category = MinimapCategory::Output;
				else if (port.direction == QLatin1String("inout"))
					category = MinimapCategory::Inout;
				setCategory(port.line, category);
			}
			for (const hdl::HdlNamed &named : unit.params)
				setCategory(named.line, MinimapCategory::Declaration);
			for (const hdl::HdlNamed &named : unit.declarations)
				setCategory(named.line, MinimapCategory::Declaration);
			for (const hdl::HdlRoutine &routine : unit.routines)
				setCategory(routine.line, MinimapCategory::Routine);
			for (const hdl::HdlInstance &instance : unit.instances) {
				setCategory(instance.line, MinimapCategory::Instance);
				// 例化的纵向范围：从实例行扫描到括号深度归零后的分号，
				// 供“每个构造最多 N 行方块”的压缩预览使用。
				int end = instance.line;
				int depth = 0;
				for (int line = instance.line; line <= unit.endLine && line < lineCount;
					++line) {
					QString code = sourceLines.value(line);
					const int comment = code.indexOf(QLatin1String("//"));
					if (comment >= 0)
						code.truncate(comment);
					for (QChar ch : code) {
						if (ch == QLatin1Char('('))
							++depth;
						else if (ch == QLatin1Char(')') && depth > 0)
							--depth;
					}
					end = line;
					if (depth == 0 && code.contains(QLatin1Char(';')))
						break;
				}
				if (end > instance.line) {
					// 续行继承：例化端口连接等跨行内容属于该例化，不再算普通语句。
					for (int line = instance.line; line <= end; ++line) {
						if (line < lineCount && categories.at(line) != MinimapCategory::Comment
							&& categories.at(line) != MinimapCategory::Preprocessor)
							categories[line] = MinimapCategory::Instance;
					}
					unitSpans.append(MinimapBlock{instance.line, end, 0,
						MinimapCategory::Instance});
				}
			}
		}

		bool blockComment = false;
		for (int i = 0; i < lineCount; ++i) {
			const QString trimmed = sourceLines.value(i).trimmed();
			if (blockComment) {
				setCategory(i, MinimapCategory::Comment);
				if (trimmed.contains(QLatin1String("*/")))
					blockComment = false;
				continue;
			}
			if (trimmed.startsWith(QLatin1String("/*"))) {
				setCategory(i, MinimapCategory::Comment);
				if (!trimmed.contains(QLatin1String("*/")))
					blockComment = true;
				continue;
			}
			if (trimmed.startsWith(QLatin1String("//"))) {
				setCategory(i, MinimapCategory::Comment);
				continue;
			}
			if (trimmed.startsWith(QLatin1Char('`'))) {
				setCategory(i, MinimapCategory::Preprocessor);
				continue;
			}
			if (categories.at(i) == MinimapCategory::Default) {
				if (trimmed.startsWith(QLatin1String("assign "))
					|| trimmed == QLatin1String("assign")) {
					setCategory(i, MinimapCategory::Assign);
				} else if (trimmed.startsWith(QLatin1String("if "))
					|| trimmed.startsWith(QLatin1String("else"))
					|| trimmed.startsWith(QLatin1String("case"))
					|| trimmed.startsWith(QLatin1String("for "))
					|| trimmed.startsWith(QLatin1String("while "))
					|| trimmed.startsWith(QLatin1String("repeat"))
					|| trimmed.startsWith(QLatin1String("generate"))
					|| trimmed.startsWith(QLatin1String("endgenerate"))
					|| trimmed.startsWith(QLatin1String("begin"))
					|| trimmed.startsWith(QLatin1String("end"))) {
					setCategory(i, MinimapCategory::Control);
				}
			}
		}

		// 语句续行继承：首行的分类沿未闭合语句传播，避免续行落成“普通语句”。
		{
			auto stripped = [](QString line) {
				const int comment = line.indexOf(QLatin1String("//"));
				if (comment >= 0)
					line.truncate(comment);
				return line;
			};
			for (int i = 0; i < lineCount; ++i) {
				const MinimapCategory head = categories.at(i);
				if (head != MinimapCategory::Assign && head != MinimapCategory::Control
					&& head != MinimapCategory::Declaration)
					continue;
				QString code = stripped(sourceLines.value(i));
				int depth = code.count(QLatin1Char('(')) - code.count(QLatin1Char(')'));
				bool done = depth <= 0 && code.contains(QLatin1Char(';'));
				for (int j = i + 1; j < lineCount && !done; ++j) {
					const QString next = stripped(sourceLines.value(j));
					if (categories.at(j) == MinimapCategory::Comment
						|| categories.at(j) == MinimapCategory::Preprocessor)
						continue;
					if (categories.at(j) == MinimapCategory::Default)
						categories[j] = head;
					depth += next.count(QLatin1Char('(')) - next.count(QLatin1Char(')'));
					if (head == MinimapCategory::Control) {
						if (depth <= 0)
							done = true;
					} else if (depth <= 0 && next.contains(QLatin1Char(';'))) {
						done = true;
					}
				}
			}
		}

		static const QRegularExpression beginRe(QStringLiteral("\\bbegin\\b"));
		static const QRegularExpression endRe(QStringLiteral("\\bend\\b"));
		auto codeText = [](QString line) {
			const int comment = line.indexOf(QLatin1String("//"));
			if (comment >= 0)
				line.truncate(comment);
			return line;
		};
		auto tokenCount = [](const QString &text, const QRegularExpression &re) {
			int count = 0;
			auto it = re.globalMatch(text);
			while (it.hasNext()) {
				it.next();
				++count;
			}
			return count;
		};
		for (int i = 0; i < lineCount; ++i) {
			if (categories.at(i) == MinimapCategory::Comment
				|| categories.at(i) == MinimapCategory::Preprocessor)
				continue;
			const QString header = sourceLines.value(i).trimmed();
			QRegularExpressionMatch start = QRegularExpression(
				QStringLiteral("^(always_ff|always_comb|always_latch|always|initial|final)\\b"))
				.match(header);
			if (!start.hasMatch())
				continue;
			const QString keyword = start.captured(1);
			MinimapCategory kind = MinimapCategory::AlwaysComb;
			if (keyword == QLatin1String("always_ff")) {
				kind = MinimapCategory::AlwaysFf;
			} else if (keyword == QLatin1String("initial")
				|| keyword == QLatin1String("final")) {
				kind = MinimapCategory::Initial;
			} else if (keyword == QLatin1String("always")) {
				QString sensitivity = codeText(header);
				for (int j = i + 1; j < std::min(lineCount, i + 8); ++j) {
					const QString next = codeText(sourceLines.value(j));
					sensitivity += QLatin1Char(' ') + next;
					if (next.contains(QLatin1String("begin")) || next.contains(QLatin1Char(';')))
						break;
				}
				kind = (sensitivity.contains(QLatin1String("posedge"))
					|| sensitivity.contains(QLatin1String("negedge")))
					? MinimapCategory::AlwaysFf : MinimapCategory::AlwaysComb;
			}
			const QString startCode = codeText(header);
			int depth = tokenCount(startCode, beginRe) - tokenCount(startCode, endRe);
			bool seenBegin = tokenCount(startCode, beginRe) > 0;
			int end = i;
			if (seenBegin && depth > 0) {
				for (int j = i + 1; j < lineCount; ++j) {
					const QString line = codeText(sourceLines.value(j));
					depth += tokenCount(line, beginRe) - tokenCount(line, endRe);
					if (depth <= 0) {
						end = j;
						break;
					}
				}
			}
			for (int j = i; j <= end; ++j) {
				if (categories.at(j) != MinimapCategory::Comment
					&& categories.at(j) != MinimapCategory::Preprocessor)
					categories[j] = kind;
			}
			blocks.append(MinimapBlock{i, end, 0, kind});
		}

		// 块内控制语句分类：if / case / 分支（else、case 项）/ 循环。
		for (const MinimapBlock &block : blocks) {
			int caseDepth = 0;
			for (int line = block.startLine; line <= block.endLine && line < lineCount;
				++line) {
				QString code = sourceLines.value(line);
				const int comment = code.indexOf(QLatin1String("//"));
				if (comment >= 0)
					code.truncate(comment);
				code = code.trimmed();
				if (code.isEmpty())
					continue;
				quint8 kind = 0;
				if (code.startsWith(QLatin1String("endcase"))) {
					caseDepth = std::max(0, caseDepth - 1);
				} else if (code.startsWith(QLatin1String("case"))
					|| code.startsWith(QLatin1String("casex"))
					|| code.startsWith(QLatin1String("casez"))) {
					kind = 2;
					++caseDepth;
				} else if (code.startsWith(QLatin1String("else if"))) {
					kind = 1;
				} else if (code.startsWith(QLatin1String("else"))
					|| code.startsWith(QLatin1String("end else"))
					|| code.contains(QLatin1String(" else "))) {
					kind = 3;
				} else if (code.startsWith(QLatin1String("if"))) {
					kind = 1;
				} else if (code.startsWith(QLatin1String("for"))
					|| code.startsWith(QLatin1String("while"))
					|| code.startsWith(QLatin1String("repeat"))) {
					kind = 4;
				} else if (caseDepth > 0 && (code.startsWith(QLatin1String("default"))
					|| code.contains(QLatin1Char(':')))) {
					kind = 3;
				}
				if (kind != 0)
					controlKinds.insert(line, kind);
			}
		}
	}

	auto categoryColor = [this](MinimapCategory category) -> QRgb {
		switch (category) {
		case MinimapCategory::Comment: return m_theme.comment.rgb();
		case MinimapCategory::Preprocessor: return m_theme.preprocessor.rgb();
		// 中性分类共用比正文淡的石板色，避免整条带发黑（2026-11-19 用户选定）。
		case MinimapCategory::Definition: return m_theme.minimapNeutral.rgb();
		case MinimapCategory::Input: return m_theme.input.rgb();
		case MinimapCategory::Output: return m_theme.output.rgb();
		case MinimapCategory::Inout: return m_theme.inout.rgb();
		case MinimapCategory::Declaration: return m_theme.minimapNeutral.rgb();
		case MinimapCategory::Instance: return m_theme.classInstance.rgb();
		case MinimapCategory::AlwaysFf: return m_theme.keyword.rgb();
		case MinimapCategory::AlwaysComb: return m_theme.className.rgb();
		case MinimapCategory::Initial: return m_theme.keyword3.rgb();
		case MinimapCategory::Assign: return m_theme.string.rgb();
		case MinimapCategory::Routine: return m_theme.routineName.rgb();
		case MinimapCategory::Control: return m_theme.operatorColor.rgb();
		case MinimapCategory::Default: return m_theme.minimapNeutral.rgb();
		case MinimapCategory::Blank:
			break;
		}
		return m_theme.foreground.rgb();
	};

	auto styleColor = [this, &styleColors](int rawStyle) -> QRgb {
		const int style = rawStyle & ~0x40;
		const auto cached = styleColors.constFind(style);
		if (cached != styleColors.constEnd())
			return cached.value();
		QRgb rgb = m_theme.foreground.rgb();
		if (style != 0) {
			const long foreground = send(SCI_STYLEGETFORE, static_cast<uptr_t>(style));
			// Scintilla 颜色格式为 0xBBGGRR。
			rgb = qRgb(static_cast<int>(foreground & 0xff),
				static_cast<int>((foreground >> 8) & 0xff),
				static_cast<int>((foreground >> 16) & 0xff));
		}
		styleColors.insert(style, rgb);
		return rgb;
	};

	auto sampleLine = [this, &styleColor, &categories, &categoryColor, &controlKinds,
		semanticReady](int line) -> MinimapLine {
		MinimapLine result;
		const int start = static_cast<int>(send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(line)));
		const int end = static_cast<int>(send(SCI_GETLINEENDPOSITION,
			static_cast<uptr_t>(line)));
		const int bytes = std::max(0, end - start);
		if (bytes <= 0)
			return result;
		const int sampled = std::min(bytes, 256);
		QByteArray buffer(sampled * 2 + 2, '\0');
		Sci_TextRangeFull range;
		range.chrg.cpMin = start;
		range.chrg.cpMax = start + sampled;
		range.lpstrText = buffer.data();
		send(SCI_GETSTYLEDTEXTFULL, 0, reinterpret_cast<sptr_t>(&range));

		int columns = 0;
		int indentColumns = 0;
		bool inIndent = true;
		int firstStyle = -1;
		bool inactive = false;
		for (int i = 0; i < sampled; ++i) {
			const unsigned char ch = static_cast<unsigned char>(buffer.at(i * 2));
			const unsigned char rawStyle = static_cast<unsigned char>(buffer.at(i * 2 + 1));
			if (ch == '\r' || ch == '\n')
				break;
			if (inIndent) {
				if (ch == ' ') {
					++indentColumns;
				} else if (ch == '\t') {
					indentColumns += m_tabWidth - (indentColumns % m_tabWidth);
				} else {
					inIndent = false;
				}
			}
			if (ch == ' ') {
				++columns;
				continue;
			}
			if (ch == '\t') {
				columns += m_tabWidth - (columns % m_tabWidth);
				continue;
			}
			// 只数 UTF-8 首字节，避免中文注释把色带长度撑成字节数。
			if ((ch & 0xC0) != 0x80) {
				++columns;
				if (firstStyle < 0) {
					firstStyle = rawStyle;
					inactive = (rawStyle & 0x40) != 0;
				}
			}
		}
		result.indent = static_cast<quint16>(std::min(indentColumns, 64));
		// 长度只算行首空白之后的内容；否则缩进会同时体现在起点和长度里，条形被拉长。
		result.length = static_cast<quint16>(std::min(std::max(0, columns - indentColumns), 400));
		if (firstStyle < 0) {
			result.length = 0;
			return result;
		}
		if (semanticReady) {
			result.category = categories.at(line);
			if (result.category == MinimapCategory::Blank)
				result.category = MinimapCategory::Default;
			result.controlKind = controlKinds.value(line, 0);
		}
		QColor color = semanticReady
			? QColor::fromRgb(categoryColor(result.category))
			: QColor::fromRgb(styleColor(firstStyle));
		if (inactive) {
			// 条件编译未启用分支：与编辑器里的淡显保持一致的弱化观感。
			const QColor background = m_theme.background;
			color = QColor((color.red() * 45 + background.red() * 55) / 100,
				(color.green() * 45 + background.green() * 55) / 100,
				(color.blue() * 45 + background.blue() * 55) / 100);
		}
		result.color = color.rgb();
		return result;
	};

	for (MinimapBlock &block : blocks)
		block.color = categoryColor(block.category);

	for (int bucket = 0; bucket * step < lineCount; ++bucket) {
		const int firstLine = bucket * step;
		MinimapLine best;
		const int offsets[3] = {0, step / 2, step - 1};
		int previous = -1;
		for (int slot = 0; slot < 3; ++slot) {
			const int relative = std::clamp(offsets[slot], 0, step - 1);
			if (relative == previous)
				continue;
			previous = relative;
			const int line = std::min(lineCount - 1, firstLine + relative);
			const MinimapLine candidate = sampleLine(line);
			if (candidate.length > best.length)
				best = candidate;
		}
		lines.append(best);
	}
	m_minimap->setDocument(std::move(lines), lineCount, step, std::move(blocks),
		std::move(unitSpans));
	updateMinimapViewport();
}

void EditorView::refreshMinimapMarks() {
	if (!m_minimap || m_minimapMode == MinimapMode::Off)
		return;
	QVector<MinimapMark> marks;
	auto add = [&marks](int line, const QColor &color, int priority) {
		if (line < 0)
			return;
		marks.append(MinimapMark{line, color.rgb(), priority});
	};
	for (auto it = m_problemSeverityByLine.constBegin();
		it != m_problemSeverityByLine.constEnd(); ++it) {
		switch (it.value()) {
		case issues::Severity::Error:
			add(it.key(), m_theme.semanticError, 100);
			break;
		case issues::Severity::Warning:
			add(it.key(), m_theme.semanticWarning, 90);
			break;
		case issues::Severity::Notice:
			add(it.key(), m_theme.semanticNotice, 70);
			break;
		case issues::Severity::Info:
			add(it.key(), m_theme.semanticInfo, 60);
			break;
		}
	}
	if (m_markImplicitNets) {
		for (const hdl::HdlImplicitNet &net : m_implicitNets)
			add(net.line, m_theme.semanticNotice, 50);
	}
	if (m_searchMarkColor.isValid()) {
		for (const auto &range : m_searchMarks) {
			add(static_cast<int>(send(SCI_LINEFROMPOSITION,
				static_cast<uptr_t>(range.first))), m_searchMarkColor, 80);
		}
	}
	for (const auto &range : m_gvimSearchMarks) {
		add(static_cast<int>(send(SCI_LINEFROMPOSITION,
			static_cast<uptr_t>(range.first))), m_theme.occurrence, 80);
	}
	m_minimap->setMarks(std::move(marks));
}

void EditorView::scrollToMinimapLine(int line) {
	const int total = std::max(1, static_cast<int>(send(SCI_GETLINECOUNT)));
	const int visible = std::max(1, static_cast<int>(send(SCI_LINESONSCREEN)));
	const int maximum = std::max(0, total - visible);
	const int target = std::clamp(line, 0, maximum);
	send(SCI_SETFIRSTVISIBLELINE, static_cast<uptr_t>(target));
	updateMinimapViewport();
}

void EditorView::updateConditionalOverlay() {
	auto *overlay = static_cast<ConditionalOverlayWidget *>(m_conditionalOverlay);
	if (!overlay)
		return;
	const bool visible = !m_conditionalLines.isEmpty()
		&& (m_dimConditional || m_showConditionalHints);
	const bool implicitVisible = m_markImplicitNets && !m_implicitNets.isEmpty();
	if (!visible && !implicitVisible) {
		overlay->hide();
		return;
	}
	overlay->setGeometry(viewport()->rect());
	overlay->show();
	overlay->raise();
	overlay->update();
	if (m_minimap && m_minimap->isVisible())
		m_minimap->raise();
}

void EditorView::paintConditionalOverlay(QPainter &painter) {
	if (m_conditionalLines.isEmpty() && m_implicitNets.isEmpty())
		return;
	// 隐式线网按行归并：一行只出一条行内提示（多处出现由点线逐个标出，计数写在文案里）。
	QHash<int, QStringList> implicitByLine;
	if (m_markImplicitNets) {
		for (const hdl::HdlImplicitNet &net : m_implicitNets) {
			QStringList &names = implicitByLine[net.line];
			if (!names.contains(net.name))
				names.append(net.name);
		}
	}
	const int firstVisible = static_cast<int>(send(SCI_GETFIRSTVISIBLELINE));
	const int visibleLines = static_cast<int>(send(SCI_LINESONSCREEN));
	const int hscroll = horizontalScrollBar()->value();
	const int vscroll = verticalScrollBar()->value();
	const QColor dimColor(0, 0, 0, m_theme.background.lightness() < 128 ? 95 : 55);
	QFont hintFont = font();
	hintFont.setPointSize(std::max(7, m_pointSize - 1));
	const QFontMetrics metrics(hintFont);
	painter.setFont(hintFont);

	for (int visible = firstVisible; visible < firstVisible + visibleLines; ++visible) {
		const int line = static_cast<int>(send(SCI_DOCLINEFROMVISIBLE,
			static_cast<uptr_t>(visible)));
		if (line < 0)
			continue;
		const bool hasConditional = line < m_conditionalLines.size();
		const hdl::ConditionalLine state = hasConditional
			? m_conditionalLines.at(line) : hdl::ConditionalLine();
		const int y = static_cast<int>(send(SCI_POINTYFROMPOSITION, 0,
			send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line))));
		const int height = std::max(1, static_cast<int>(send(SCI_TEXTHEIGHT,
			static_cast<uptr_t>(line))));
		if (y + height < 0 || y > this->height())
			continue;
		if (m_dimConditional && state.kind == hdl::ConditionalLineKind::Inactive)
			painter.fillRect(QRect(0, y, width(), height), dimColor);
		const int lineEnd = static_cast<int>(send(SCI_GETLINEENDPOSITION,
			static_cast<uptr_t>(line)));
		const int textX = static_cast<int>(send(SCI_POINTXFROMPOSITION, 0,
			static_cast<uptr_t>(lineEnd))) + 10;
		const int minimapWidth = (m_minimap && m_minimap->isVisible())
			? m_minimap->width() : 0;
		const int available = width() - textX - 8 - minimapWidth;
		if (available < 24)
			continue;
		// 条件编译提示优先占位，同一行不再叠第二条提示。
		const bool drawConditional = m_showConditionalHints && state.directive
			&& !state.hint.isEmpty();
		if (drawConditional) {
			const QString text = metrics.elidedText(state.hint, Qt::ElideRight, available - 12);
			const int textWidth = metrics.horizontalAdvance(text);
			const QRect box(textX, y + 2, textWidth + 12, std::max(12, height - 4));
			QColor background = m_theme.background;
			background.setAlpha(225);
			painter.fillRect(box, background);
			painter.setPen(m_theme.comment);
			painter.drawText(box.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, text);
			continue;
		}
		if (!implicitByLine.contains(line))
			continue;
		// 行内提示：首词是档位名（文字口径的提示色、加粗），其余走注释色；底 α=225。
		const QStringList names = implicitByLine.value(line);
		const QString lead = QStringLiteral("提示");
		const QString tail = names.size() > 1
			? QStringLiteral(" 隐式，未声明 ×%1").arg(names.size())
			: QStringLiteral(" 隐式，未声明");
		const int leadWidth = metrics.horizontalAdvance(lead);
		const int tailWidth = metrics.horizontalAdvance(tail);
		if (leadWidth + tailWidth + 12 > available)
			continue;
		const QRect box(textX, y + 2, leadWidth + tailWidth + 12, std::max(12, height - 4));
		QColor background = m_theme.background;
		background.setAlpha(225);
		painter.fillRect(box, background);
		QFont boldFont = hintFont;
		boldFont.setBold(true);
		painter.setFont(boldFont);
		painter.setPen(m_theme.semanticNotice);
		painter.drawText(box.adjusted(6, 0, -6, 0), Qt::AlignVCenter | Qt::AlignLeft, lead);
		boldFont.setBold(false);
		painter.setFont(boldFont);
		painter.setPen(m_theme.comment);
		painter.drawText(QRect(box.left() + 6 + leadWidth, box.top(),
			box.width() - 6 - leadWidth, box.height()),
			Qt::AlignVCenter | Qt::AlignLeft, tail);
	}
}

bool EditorView::event(QEvent *event) {
	// QAbstractScrollArea 只把落在 viewport 上的拖放转发给 dragEnterEvent/dropEvent；
	// 落在滚动条或代码地图（滚动区的兄弟子控件）上时，事件直接送到滚动区，基类会忽略。
	// 把带 URL 的拖放接回同一条处理路径，保证整块编辑区（含右侧地图）都能拖文件打开。
	switch (event->type()) {
	case QEvent::DragEnter: {
		auto *drag = static_cast<QDragEnterEvent *>(event);
		if (drag->mimeData() && drag->mimeData()->hasUrls()) {
			dragEnterEvent(drag);
			return true;
		}
		break;
	}
	case QEvent::DragMove: {
		auto *drag = static_cast<QDragMoveEvent *>(event);
		if (drag->mimeData() && drag->mimeData()->hasUrls()) {
			dragMoveEvent(drag);
			return true;
		}
		break;
	}
	case QEvent::Drop: {
		auto *drop = static_cast<QDropEvent *>(event);
		if (drop->mimeData() && drop->mimeData()->hasUrls()) {
			dropEvent(drop);
			return true;
		}
		break;
	}
	default:
		break;
	}
	return ScintillaEditBase::event(event);
}

bool EditorView::eventFilter(QObject *watched, QEvent *event) {
	if (watched == viewport() && (event->type() == QEvent::Resize
		|| event->type() == QEvent::Show)) {
		updateConditionalOverlay();
		updateMinimapGeometry();
		updateMinimapViewport();
		if (m_minimap && m_minimap->isVisible())
			m_minimap->raise();
		updateDumpRulerGeometry();
		refreshDumpRuler();
	}
	return ScintillaEditBase::eventFilter(watched, event);
}

void EditorView::paintEvent(QPaintEvent *event) {
	ScintillaEditBase::paintEvent(event);
	if (m_timingEnabled && m_keyPending) {
		m_keyPending = false;
		m_keyLatencyUs.append(m_keyTimer.nsecsElapsed() / 1000);
		// 周期性输出：测量脚本不需要让应用"干净退出"（输入后有未保存修改，
		// 退出会弹保存对话框而阻塞），打完样本直接终止进程也能拿到数据。
	}
}

void EditorView::dumpKeyLatency(const char *reason) {
	if (!m_timingEnabled || m_keyLatencyUs.isEmpty())
		return;
	QVector<qint64> sorted = m_keyLatencyUs;
	std::sort(sorted.begin(), sorted.end());
	const int n = sorted.size();
	const qint64 p50 = sorted.at(n / 2);
	const qint64 p95 = sorted.at(std::min(n - 1, static_cast<int>(n * 0.95)));
	fprintf(stderr, "TIMING keys(%s) n=%d p50=%lldus p95=%lldus max=%lldus\n",
		reason, n, static_cast<long long>(p50), static_cast<long long>(p95),
		static_cast<long long>(sorted.last()));
	fflush(stderr);

	if (!m_candLatencyUs.isEmpty()) {
		QVector<qint64> cand = m_candLatencyUs;
		std::sort(cand.begin(), cand.end());
		const int cn = cand.size();
		fprintf(stderr, "TIMING cand(%s) n=%d p50=%lldus p95=%lldus max=%lldus\n",
			reason, cn, static_cast<long long>(cand.at(cn / 2)),
			static_cast<long long>(cand.at(std::min(cn - 1, static_cast<int>(cn * 0.95)))),
			static_cast<long long>(cand.last()));
		fflush(stderr);
	}
}

void EditorView::cancelWaveDrag() {
	m_wavePosition = -1;
	if (m_waveDragging)
		viewport()->unsetCursor();
	m_waveDragging = false;
}

void EditorView::mouseMoveEvent(QMouseEvent *event) {
	if (m_wavePosition >= 0 && (event->buttons() & Qt::MiddleButton)) {
		if (!m_waveDragging && (event->pos() - m_wavePress).manhattanLength() >= QApplication::startDragDistance()) {
			m_waveDragging = true;
			viewport()->setCursor(Qt::DragCopyCursor);
		}
		event->accept();
		return;
	}
	ScintillaEditBase::mouseMoveEvent(event);
	if (m_columnSelectionMode && (event->buttons() & Qt::LeftButton))
		applyColumnSelectionMode();
	if (m_dumpStyled) {
		// 结构体转储：没有 HDL 符号，悬停按字符位置整行释义（数据 token/地址/注解/头部声明）。
		const int position = positionFromPoint(event->pos());
		if (position == m_hoverDumpPosition)
			return;
		m_hoverTimer->stop();
		const bool hadHover = m_hoverDumpPosition >= 0;
		m_hoverDumpPosition = position;
		m_hoverGlobalPos = viewport()->mapToGlobal(event->pos());
		if (hadHover)
			emit symbolHoverCleared();
		if (position >= 0)
			m_hoverTimer->start();
		return;
	}
	if (m_configStyled) {
		// 配置文件没有 HDL 符号可悬停，只负责未定义变量的提示。
		updateConfigTip(event->pos());
		return;
	}

	const QString number = numberAtPoint(event->pos());
	int start = -1;
	bool macro = false;
	const QString symbol = number.isEmpty()
		? symbolAtPoint(event->pos(), &start, &macro) : QString();
	if (number == m_hoverNumber && symbol == m_hoverSymbol)
		return;

	m_hoverTimer->stop();
	const bool hadHover = !m_hoverSymbol.isEmpty() || !m_hoverNumber.isEmpty();
	m_hoverNumber = number;
	m_hoverSymbol = symbol;
	m_hoverPosition = start;
	m_hoverMacro = macro;
	m_hoverGlobalPos = viewport()->mapToGlobal(event->pos());
	if (number.isEmpty() && symbol.isEmpty()) {
		m_hoverPosition = -1;
		m_hoverMacro = false;
		if (hadHover)
			emit symbolHoverCleared();
		return;
	}
	if (hadHover)
		emit symbolHoverCleared();
	m_hoverTimer->start();
}

void EditorView::leaveEvent(QEvent *event) {
	clearHover();
	ScintillaEditBase::leaveEvent(event);
}

void EditorView::wheelEvent(QWheelEvent *event) {
	clearHover();
	hideCompletion();
	ScintillaEditBase::wheelEvent(event);
}

namespace {

/// 「跳转到分支」子菜单的一行：名字左、行号右；当前分支用选中底色 + 圆点 + 加粗。
QWidget *caseBranchRow(const QString &label, int lineNumber, bool current,
	const QPalette &palette, const QColor &muted, QWidget *parent)
{
	auto *row = new QWidget(parent);
	row->setAttribute(Qt::WA_TransparentForMouseEvents);
	if (current) {
		row->setAutoFillBackground(true);
		QPalette rowPalette = palette;
		rowPalette.setColor(QPalette::Window, palette.color(QPalette::Highlight));
		rowPalette.setColor(QPalette::WindowText, palette.color(QPalette::HighlightedText));
		row->setPalette(rowPalette);
	}
	auto *layout = new QHBoxLayout(row);
	layout->setContentsMargins(8, 4, 10, 4);
	layout->setSpacing(8);
	auto *mark = new QLabel(current ? QStringLiteral("●") : QString(), row);
	mark->setFixedWidth(12);
	mark->setAttribute(Qt::WA_TransparentForMouseEvents);
	bool elided = false;
	QString text = label;
	const QFontMetrics metrics(row->font());
	if (metrics.horizontalAdvance(text) > 250) {
		text = metrics.elidedText(text, Qt::ElideRight, 250);
		elided = true;
	}
	auto *name = new QLabel(text, row);
	name->setAttribute(Qt::WA_TransparentForMouseEvents);
	name->setToolTip(elided ? label : QString());
	QFont nameFont = name->font();
	nameFont.setBold(current);
	name->setFont(nameFont);
	auto *number = new QLabel(QString::number(lineNumber), row);
	number->setAttribute(Qt::WA_TransparentForMouseEvents);
	QPalette numberPalette = palette;
	numberPalette.setColor(QPalette::WindowText, current
		? palette.color(QPalette::HighlightedText) : muted);
	number->setPalette(numberPalette);
	layout->addWidget(mark);
	layout->addWidget(name);
	layout->addStretch(1);
	layout->addWidget(number);
	return row;
}

} // namespace

void EditorView::contextMenuEvent(QContextMenuEvent *event) {
	clearHover();
	hideCompletion();
	const int position = positionFromPoint(event->pos());
	if (position >= 0) {
		const int selStart = static_cast<int>(send(SCI_GETSELECTIONSTART));
		const int selEnd = static_cast<int>(send(SCI_GETSELECTIONEND));
		const bool insideSelection = selEnd > selStart && position >= selStart && position <= selEnd;
		if (!insideSelection)
			send(SCI_SETSEL, static_cast<uptr_t>(position), static_cast<sptr_t>(position));
	}

	int start = -1;
	bool macro = false;
	const QString symbol = position >= 0 ? symbolAt(position, &start, &macro) : QString();
	const bool hdl = lang::isHdl(m_languageKey);
	const int contextLine = position >= 0 ? lineAtPosition(position) : -1;

	QMenu menu(this);
	if (m_configStyled && position >= 0
		&& m_languageKey == QLatin1String("svedit-project")) {
		const int mark = configMarkAt(position);
		if (mark >= 0) {
			const QString name = m_variableMarks.at(mark).name;
			QAction *defineEnv = menu.addAction(QStringLiteral("插入 -env %1= 定义").arg(name));
			connect(defineEnv, &QAction::triggered, this,
				[this, name] { insertEnvDefinition(name); });
			menu.addSeparator();
		}
	}
	QAction *definition = menu.addAction(QStringLiteral("跳转到定义"));
	definition->setEnabled(!symbol.isEmpty());
	QAction *assignment = menu.addAction(QStringLiteral("跳转到赋值"));
	assignment->setEnabled(!symbol.isEmpty());
	assignment->setToolTip(QStringLiteral("跳到光标处信号被赋值的位置；跨模块时先停在模块边界，再点一次继续"));
	QAction *hierarchyUp = menu.addAction(QStringLiteral("向上一级"));
	hierarchyUp->setToolTip(QStringLiteral("端口：回父模块里信号被连接的位置；内部信号：回父模块例化行"));
	QAction *hierarchyEnter = menu.addAction(QStringLiteral("进入子模块"));
	hierarchyEnter->setToolTip(QStringLiteral("例化行：进入子模块定义；连接处：进入并落到被连接端口的声明"));
	if (hdl && contextLine >= 0) {
		const QString document = documentText();
		hdl::CaseBlock caseBlock;
		if (hdl::findCaseAt(document, contextLine, &caseBlock)
			&& !caseBlock.items.isEmpty()) {
			QMenu *caseMenu = menu.addMenu(QStringLiteral("跳转到分支"));
			QString selector = caseBlock.selector.simplified();
			if (selector.size() > 40)
				selector = selector.left(39) + QChar(0x2026);
			QAction *caseHeader = caseMenu->addAction(QStringLiteral("case (%1)").arg(selector));
			caseHeader->setEnabled(false);
			caseMenu->addSeparator();
			for (int i = 0; i < caseBlock.items.size(); ++i) {
				const hdl::CaseItem &item = caseBlock.items.at(i);
				const bool current = contextLine >= item.line && contextLine <= item.endLine;
				auto *rowAction = new QWidgetAction(caseMenu);
				rowAction->setDefaultWidget(caseBranchRow(item.label, item.line + 1,
					current, menu.palette(), m_theme.comment, nullptr));
				caseMenu->addAction(rowAction);
				connect(rowAction, &QAction::triggered, this,
					[this, line = item.line, column = item.column] {
						emit caseBranchJumpRequested(line, column);
					});
			}
			hdl::StateGraph graph;
			const bool hasGraph = hdl::buildStateGraph(document, contextLine, &graph);
			QAction *stateGraphAction = menu.addAction(QStringLiteral("状态跳转图…"));
			stateGraphAction->setEnabled(hasGraph);
			stateGraphAction->setToolTip(hasGraph
				? QStringLiteral("按本 case 里的 state_n 赋值推导状态转移；"
					"弹窗可 F2 固定、放大成标签页")
				: QStringLiteral("本 case 未找到状态寄存器赋值，无法推导状态跳转图"));
			connect(stateGraphAction, &QAction::triggered, this,
				[this, contextLine, globalPos = event->globalPos()] {
					emit stateGraphRequested(contextLine, globalPos);
				});
		}
	}
	if (hdl && (!m_pinnedSignals.isEmpty() || (!macro && isSignalToken(start)))) {
		auto *pins = menu.addMenu(QStringLiteral("固定高亮"));
		const QByteArray word = symbol.toUtf8();
		if (!macro && isSignalToken(start) && !word.isEmpty() && !isHdlKeyword(word)) {
			const QStringList shades{QStringLiteral("蓝色"), QStringLiteral("粉色"), QStringLiteral("绿色"),
				QStringLiteral("橙色"), QStringLiteral("紫色")};
			for (int i = 0; i < kPinCount; ++i) {
				QPixmap swatch(14, 14);
				swatch.fill(beginEndColor(i, m_theme.background.lightness() < 128));
				auto *action = pins->addAction(QIcon(swatch), shades.at(i));
				action->setCheckable(true);
				action->setChecked(m_pinnedSignals.value(word, -1) == i);
				connect(action, &QAction::triggered, this, [this, word, i] { pinSignal(word, i); });
			}
			if (m_pinnedSignals.contains(word))
				pins->addAction(QStringLiteral("取消当前高亮"), this, [this, word] { pinSignal(word, -1); });
		}
		if (!m_pinnedSignals.isEmpty())
			pins->addAction(QStringLiteral("全部清除"), this, [this] { pinSignal({}, -1); });
	}
	QAction *traceDriver = menu.addAction(QStringLiteral("追踪信号驱动"));
	traceDriver->setEnabled(!symbol.isEmpty());
	QAction *traceLoad = menu.addAction(QStringLiteral("追踪信号负载"));
	traceLoad->setEnabled(!symbol.isEmpty());
	QAction *diagramAction = menu.addAction(QStringLiteral("加入模块图"));
	diagramAction->setEnabled(!symbol.isEmpty());
	diagramAction->setToolTip(QStringLiteral("把当前信号加入模块图（Ctrl+Shift+W）"));
	QAction *drawDiagram = menu.addAction(QStringLiteral("绘制模块图"));
	drawDiagram->setEnabled(!symbol.isEmpty());
	drawDiagram->setToolTip(QStringLiteral("绘制光标处模块/实例对应的模块图"));
	QAction *wireUp = menu.addAction(QStringLiteral("接线到其他模块…"));
	wireUp->setEnabled(!symbol.isEmpty());
	wireUp->setToolTip(QStringLiteral("把光标处的端口/实例接到另一个模块"));
	if (!symbol.isEmpty() && position >= 0 && !macro)
		emit signalPathContextMenuRequested(&menu, symbol, position);
	if (!symbol.isEmpty() && position >= 0)
		emit uvmMethodContextMenuRequested(&menu, symbol, position);
	if (position >= 0)
		emit uvmFieldEditorContextMenuRequested(&menu, position);
	menu.addSeparator();
	QMenu *autoMenu = menu.addMenu(QStringLiteral("Verilog AUTO"));
	QAction *autoEmacs = autoMenu->addAction(QStringLiteral("用 Emacs 生成/刷新"));
	autoEmacs->setToolTip(QStringLiteral("调用系统 emacs 的 verilog-mode 展开 AUTO"
		"（支持 AUTO_TEMPLATE 的 Lisp 表达式）；命令行输出进通知中心"));
	QAction *autoDelete = autoMenu->addAction(QStringLiteral("删除生成内容"));
	QAction *autoInject = autoMenu->addAction(QStringLiteral("注入 AUTO 标记"));
	QAction *autoExpand = autoMenu->addAction(QStringLiteral("生成/刷新"));
	autoMenu->setEnabled(hdl);
	autoExpand->setEnabled(hdl);
	autoDelete->setEnabled(hdl);
	autoInject->setEnabled(hdl);
	autoEmacs->setEnabled(hdl);
	QAction *formatDocumentAction = menu.addAction(QStringLiteral("格式化文档"));
	formatDocumentAction->setEnabled(hdl);
	QAction *tabsToSpacesAction = menu.addAction(QStringLiteral("Tab 转空格"));
	tabsToSpacesAction->setToolTip(QStringLiteral(
		"按当前 Tab 宽度把整篇文档的制表符展开为空格；一次撤销可还原"));
	menu.addSeparator();
	QAction *undo = menu.addAction(QStringLiteral("撤销"));
	undo->setEnabled(send(SCI_CANUNDO) != 0);
	QAction *redo = menu.addAction(QStringLiteral("重做"));
	redo->setEnabled(send(SCI_CANREDO) != 0);
	menu.addSeparator();
	const int selStart = static_cast<int>(send(SCI_GETSELECTIONSTART));
	const int selEnd = static_cast<int>(send(SCI_GETSELECTIONEND));
	const bool hasSelection = selEnd > selStart;
	QAction *cut = menu.addAction(QStringLiteral("剪切"));
	cut->setEnabled(hasSelection);
	QAction *copy = menu.addAction(QStringLiteral("复制"));
	copy->setEnabled(hasSelection);
	QAction *paste = menu.addAction(QStringLiteral("粘贴"));
	paste->setEnabled(send(SCI_CANPASTE) != 0);
	QAction *clipboardHistory = menu.addAction(QStringLiteral("剪切板历史…"));
	clipboardHistory->setToolTip(QStringLiteral("从剪贴板历史里选一条插入（Ctrl+Shift+V）"));
	menu.addSeparator();
	QAction *selectAll = menu.addAction(QStringLiteral("全选"));
	(void)selectAll;

	if (!m_filePath.isEmpty() && position >= 0) {
		const int contextLine = lineAtPosition(position);
		const int lineStart = static_cast<int>(send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(contextLine)));
		const int lineLength = static_cast<int>(send(SCI_LINELENGTH,
			static_cast<uptr_t>(contextLine)));
		QByteArray lineBytes(lineLength + 1, '\0');
		send(SCI_GETLINE, static_cast<uptr_t>(contextLine),
			reinterpret_cast<sptr_t>(lineBytes.data()));
		lineBytes.resize(lineLength);
		const int byteColumn = std::max(0, std::min(lineLength, position - lineStart));
		const int charColumn = QString::fromUtf8(lineBytes.left(byteColumn)).size();
		bool commentInclude = false;
		const int includeOffset = lineBytes.indexOf("`include");
		if (hdl && includeOffset >= 0) {
			send(SCI_COLOURISE, lineStart, lineStart + lineLength);
			// Verilog 未启用分支的样式会附加 0x40。
			const int style = static_cast<int>(send(SCI_GETSTYLEAT, lineStart + includeOffset)) & ~0x40;
			commentInclude = style == SCE_V_COMMENT || style == SCE_V_COMMENTLINE
				|| style == SCE_V_COMMENTLINEBANG || style == SCE_V_COMMENT_WORD;
		}
		if (!commentInclude)
			emit projectLineContextMenuRequested(&menu, m_filePath,
				QString::fromUtf8(lineBytes), charColumn);
	}

	QAction *chosen = menu.exec(event->globalPos());
	if (chosen == undo || chosen == redo || chosen == cut || chosen == paste) {
		if (!ensureWritable()) {
			event->accept();
			return;
		}
	}
	if (chosen == definition)
		emit symbolDefinitionRequested(symbol, start, macro);
	else if (chosen == assignment)
		emit signalAssignmentRequested(symbol, start);
	else if (chosen == hierarchyUp)
		emit hierarchyUpRequested(symbol, start);
	else if (chosen == hierarchyEnter)
		emit hierarchyEnterRequested(symbol, start);
	else if (chosen == traceDriver)
		emit signalTraceContextMenuRequested(symbol, start, true);
	else if (chosen == traceLoad)
		emit signalTraceContextMenuRequested(symbol, start, false);
	else if (chosen == diagramAction)
		emit moduleDiagramRequested(symbol, start);
	else if (chosen == drawDiagram)
		emit drawModuleDiagramRequested(symbol, start);
	else if (chosen == wireUp)
		emit wireUpRequested(symbol, start);
	else if (chosen == undo)
		send(SCI_UNDO);
	else if (chosen == redo)
		send(SCI_REDO);
	else if (chosen == cut) {
		if (hasSelection)
			emit textCopied(filePath(), lineAtPosition(std::min(selStart, selEnd)),
				selectedText());
		send(SCI_CUT);
	} else if (chosen == copy) {
		if (hasSelection)
			emit textCopied(filePath(), lineAtPosition(std::min(selStart, selEnd)),
				selectedText());
		send(SCI_COPY);
	} else if (chosen == paste)
		send(SCI_PASTE);
	else if (chosen == clipboardHistory)
		emit clipboardHistoryRequested(event->globalPos());
	else if (chosen == selectAll)
		send(SCI_SELECTALL);
	else if (chosen == autoExpand)
		expandVerilogAuto();
	else if (chosen == autoDelete)
		deleteVerilogAuto();
	else if (chosen == autoInject)
		injectVerilogAuto();
	else if (chosen == autoEmacs)
		expandVerilogAutoWithEmacs();
	else if (chosen == formatDocumentAction)
		formatDocument();
	else if (chosen == tabsToSpacesAction)
		expandTabsToSpaces();
	event->accept();
}

void EditorView::keyPressEvent(QKeyEvent *event) {
	if (event->key() == Qt::Key_Escape && m_wavePosition >= 0) {
		cancelWaveDrag();
		event->accept();
		return;
	}
	// Scintilla 的程序化选区更新可能延迟到下一帧，提交前也必须验证位置。
	if (!preeditPositionIsCurrent())
		cancelPreeditForEdit();
	clearHover();
	if (m_gvimEnabled && handleGvimKey(event)) {
		event->accept();
		return;
	}
	if (m_writeProtected && keyMayModify(event) && !ensureWritable()) {
		event->accept();
		return;
	}
	if (m_timingEnabled) {
		// 每次按键刷新起点：同一帧内合并的多个按键按"最近一次按键到绘制"计
		m_keyTimer.start();
		m_keyPending = true;
		m_candTimer.start();
		m_candPending = true;
	}

	if (snippetActive() && !(m_completion && m_completion->isActive())) {
		const int key = event->key();
		if (key == Qt::Key_Escape) {
			endSnippet();
			event->accept();
			return;
		}
		if (key == Qt::Key_Tab && event->modifiers() == Qt::NoModifier) {
			gotoSnippetStop(1);
			event->accept();
			return;
		}
		if ((key == Qt::Key_Backtab
			|| (key == Qt::Key_Tab && event->modifiers() == Qt::ShiftModifier))) {
			gotoSnippetStop(-1);
			event->accept();
			return;
		}
		// 方向/翻页/撤销会离开当前联动组：先收拢多选区，再把事件交给编辑内核。
		if (event->matches(QKeySequence::Undo) || event->matches(QKeySequence::Redo)
			|| key == Qt::Key_Left || key == Qt::Key_Right || key == Qt::Key_Up
			|| key == Qt::Key_Down || key == Qt::Key_Home || key == Qt::Key_End
			|| key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
			endSnippet();
		}
	}

	if (m_completion && m_completion->isActive()) {
		const int key = event->key();
		if (key == Qt::Key_Escape) {
			hideCompletion();
			event->accept();
			return;
		}
		if ((key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Tab)
			&& event->modifiers() == Qt::NoModifier) {
			commitCompletion(m_completion->selectedIndex());
			// Tab 确认补全后如果落在 end/endcase 等结束行上，顺手对齐当前行；
			// 片段补全有自己的 Tab 停靠点，不能在这里重排。
			if (key == Qt::Key_Tab && !snippetActive())
				alignClosingLineOnTab();
			event->accept();
			return;
		}
		if (key == Qt::Key_Up || key == Qt::Key_Down) {
			m_completion->moveSelection(key == Qt::Key_Up ? -1 : 1);
			event->accept();
			return;
		}
		if (key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
			m_completion->movePage(key == Qt::Key_PageUp ? -1 : 1);
			event->accept();
			return;
		}

		const QString typed = event->text();
		const bool wordChar = typed.size() == 1
			&& (typed.at(0).isLetterOrNumber() || typed.at(0) == QLatin1Char('_')
				|| typed.at(0) == QLatin1Char('$'));
		if (key == Qt::Key_Backspace || wordChar) {
			ScintillaEditBase::keyPressEvent(event);
			refreshCompletionFilter();
			return;
		}
		hideCompletion();
	}

	if (m_builtinInputEnabled && m_input && m_input->filterKeyPress(event, this)) {
		event->accept();
		return;
	}
	if (m_columnSelectionMode && event->key() == Qt::Key_Escape
		&& event->modifiers() == Qt::NoModifier) {
		setColumnSelectionMode(false);
		emit columnSelectionModeExited();
		event->accept();
		return;
	}
	if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
		&& event->modifiers() == Qt::NoModifier && insertAutoIndentedNewline()) {
		event->accept();
		return;
	}
	if (event->key() == Qt::Key_Tab && event->modifiers() == Qt::NoModifier
		&& !m_columnSelectionMode && alignClosingLineOnTab()) {
		event->accept();
		return;
	}
	// 编辑器内复制/剪切：把来源（文件:行）记给剪贴板历史；无选区时不记
	// （Scintilla 会把当前行复制走，由剪贴板监听按「系统」收录）。
	if (event->modifiers() == Qt::ControlModifier
		&& (event->key() == Qt::Key_C || event->key() == Qt::Key_X)) {
		const QString text = selectedText();
		if (!text.isEmpty()) {
			const int start = static_cast<int>(send(SCI_GETSELECTIONSTART));
			emit textCopied(filePath(), lineAtPosition(start), text);
		}
	}
	ScintillaEditBase::keyPressEvent(event);
	if (m_columnSelectionMode) {
		switch (event->key()) {
		case Qt::Key_Left:
		case Qt::Key_Right:
		case Qt::Key_Up:
		case Qt::Key_Down:
		case Qt::Key_Home:
		case Qt::Key_End:
		case Qt::Key_PageUp:
		case Qt::Key_PageDown:
			applyColumnSelectionMode();
			break;
		default:
			break;
		}
	}
}

void EditorView::mousePressEvent(QMouseEvent *event) {
	cancelPreeditForEdit();
	if (snippetActive())
		endSnippet();
	hideCompletion();
	cancelWaveDrag();
	// X11 上 Scintilla 在按下中键时立即粘贴，必须先区分单击和拖动。
	if (event->button() == Qt::MiddleButton && event->modifiers() == Qt::NoModifier
		&& lang::isHdl(m_languageKey)) {
		m_wavePress = event->pos();
		m_wavePosition = positionFromPoint(m_wavePress, true);
		if (m_wavePosition >= 0) {
			event->accept();
			return;
		}
	}
	if (m_writeProtected && event->button() == Qt::MiddleButton && !ensureWritable()) {
		event->accept();
		return;
	}
	// 新的按下动作取消上一次双击遗留的整块选择补回，避免异常平台序列把它带到下一次单击。
	if (event->button() == Qt::LeftButton) {
		m_blockSelectStart = -1;
		m_blockSelectEnd = -1;
	}
	m_drivePosition = -1;
	m_dumpPressPending = m_dumpStyled && event->button() == Qt::LeftButton;
	if (m_dumpPressPending)
		m_dumpPressPos = event->pos();
	ScintillaEditBase::mousePressEvent(event);
	if (m_columnSelectionMode && event->button() == Qt::LeftButton) {
		const int margins = static_cast<int>(send(SCI_GETMARGINWIDTHN, 0))
			+ static_cast<int>(send(SCI_GETMARGINWIDTHN, 1))
			+ static_cast<int>(send(SCI_GETMARGINWIDTHN, 2));
		if (event->pos().x() >= margins)
			applyColumnSelectionMode();
	}
}

void EditorView::mouseReleaseEvent(QMouseEvent *event) {
	if (event->button() == Qt::MiddleButton && m_wavePosition >= 0) {
		const int pos = m_wavePosition;
		const bool dragged = m_waveDragging
			|| (event->pos() - m_wavePress).manhattanLength() >= QApplication::startDragDistance();
		cancelWaveDrag();
		event->accept();
		if (dragged) {
			int start = -1;
			bool macro = false;
			const QString symbol = symbolAt(pos, &start, &macro);
			if (isSignalToken(pos) && !macro && !symbol.isEmpty() && !isHdlKeyword(symbol.toUtf8())
				&& pos < start + symbol.toUtf8().size())
				emit waveSignalDropped(symbol, lineAtPosition(pos), viewport()->mapToGlobal(event->pos()));
		} else if (QApplication::clipboard()->supportsSelection() && (!m_writeProtected || ensureWritable())) {
			QMouseEvent press(QEvent::MouseButtonPress, m_wavePress, viewport()->mapToGlobal(m_wavePress),
				Qt::MiddleButton, Qt::MiddleButton, Qt::NoModifier);
			ScintillaEditBase::mousePressEvent(&press);
			ScintillaEditBase::mouseReleaseEvent(event);
		}
		return;
	}
	ScintillaEditBase::mouseReleaseEvent(event);
	if (m_dumpStyled && event->button() == Qt::LeftButton && m_dumpPressPending
		&& (event->pos() - m_dumpPressPos).manhattanLength() <= 4) {
		// 只有原地单击才弹读数；拖拽选择文本的释放不打扰。
		const int position = positionFromPoint(event->pos());
		if (position >= 0)
			emit dumpFieldClicked(position, viewport()->mapToGlobal(event->pos()));
	}
	if (event->button() == Qt::LeftButton)
		m_dumpPressPending = false;
	if (m_columnSelectionMode && event->button() == Qt::LeftButton)
		applyColumnSelectionMode();
	// 某些平台在双击后的最终 release 会把选择缩回单词；这里补回整块范围。
	if (event->button() == Qt::LeftButton
		&& m_blockSelectStart >= 0 && m_blockSelectEnd > m_blockSelectStart) {
		send(SCI_SETSEL, static_cast<uptr_t>(m_blockSelectStart),
			static_cast<sptr_t>(m_blockSelectEnd));
		m_blockSelectStart = -1;
		m_blockSelectEnd = -1;
	}
	// 等 Scintilla 完成选词和释放鼠标后再跳转，避免新落点被 release 覆盖。
	if (event->button() == Qt::LeftButton && m_drivePosition >= 0) {
		const int pos = m_drivePosition;
		m_drivePosition = -1;
		if ((event->pos() - m_drivePoint).manhattanLength() >= QApplication::startDragDistance())
			return;
		int start = -1;
		bool macro = false;
		const QString symbol = symbolAt(pos, &start, &macro);
		if (symbol.isEmpty() || macro || pos >= start + symbol.toUtf8().size()
			|| isHdlKeyword(symbol.toUtf8()))
			return;
		if (!isSignalToken(pos))
			return;
		send(SCI_SETSEL, start, start + symbol.toUtf8().size());
		emit signalDoubleClicked(symbol, start, m_driveLoad);
	}
}

void EditorView::mouseDoubleClickEvent(QMouseEvent *event) {
	cancelPreeditForEdit();
	ScintillaEditBase::mouseDoubleClickEvent(event);
	m_drivePosition = -1;
	if (event->button() != Qt::LeftButton)
		return;
	const int position = positionFromPoint(event->pos());
	if (position >= 0 && selectBeginEndBlockAt(position)) {
		m_blockSelectStart = static_cast<int>(send(SCI_GETSELECTIONSTART));
		m_blockSelectEnd = static_cast<int>(send(SCI_GETSELECTIONEND));
	} else {
		m_blockSelectStart = -1;
		m_blockSelectEnd = -1;
		if (m_doubleClickDrive && lang::isHdl(m_languageKey) && !m_columnSelectionMode
			&& (event->modifiers() == Qt::NoModifier || event->modifiers() == Qt::ShiftModifier)) {
			m_drivePoint = event->pos();
			m_drivePosition = positionFromPoint(m_drivePoint, true);
			m_driveLoad = event->modifiers() == Qt::ShiftModifier;
		}
	}
}

void EditorView::focusInEvent(QFocusEvent *event) {
	// 输入法能力是按“当前焦点对象”推送的：构造期或切换开关时本控件可能还不是焦点对象，
	// 那一次 update() 就落空了。每次拿到焦点重新断言一次路由，
	// 避免同一个开关在代码区与输入框上表现不一致。
	setSystemImeBlocked(this, m_builtinInputEnabled);
	ScintillaEditBase::focusInEvent(event);
	syncPopup();
}

void EditorView::focusOutEvent(QFocusEvent *event) {
	cancelWaveDrag();
	clearHover();
	// 规则：失去焦点时取消预编辑，不写入文件。
	if (m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("焦点离开编辑区，已取消未确认拼音"));
	if (m_popup)
		m_popup->clear();
	hideCompletion();
	ScintillaEditBase::focusOutEvent(event);
}

void EditorView::inputMethodEvent(QInputMethodEvent *event) {
	if (m_writeProtected && !event->commitString().isEmpty() && !ensureWritable()) {
		event->ignore();
		return;
	}
	if (m_builtinInputEnabled) {
		// 内置模式下不接受系统输入法的组合文本，避免双重转换或重复提交。
		event->ignore();
		return;
	}
	ScintillaEditBase::inputMethodEvent(event);
}

QVariant EditorView::inputMethodQuery(Qt::InputMethodQuery query) const {
	const QVariant value = ScintillaEditBase::inputMethodQuery(query);
	if (value.isValid())
		return value;
	// Scintilla 的 Qt 端口把未覆盖的查询（含 Qt::ImHints、Qt::ImEnabled）返回空值，
	// 输入法语义只能由 QWidget 默认实现补齐，否则内置输入的路由开关读不到。
	return QWidget::inputMethodQuery(query);
}

void EditorView::handleUpdateUi(Scintilla::Update updated) {
	const unsigned int mask = static_cast<unsigned int>(updated);
	const unsigned int interesting = static_cast<unsigned int>(Scintilla::Update::Selection)
		| static_cast<unsigned int>(Scintilla::Update::Content)
		| static_cast<unsigned int>(Scintilla::Update::Text)
		| static_cast<unsigned int>(Scintilla::Update::VScroll)
		| static_cast<unsigned int>(Scintilla::Update::HScroll);

	if (mask & interesting) {
		emit caretPositionChanged();
		syncPopup();
	}
	if (mask & static_cast<unsigned int>(Scintilla::Update::Selection))
		scheduleOccurrenceHighlight();
	if (m_conditionalOverlay) {
		if (mask & (static_cast<unsigned int>(Scintilla::Update::VScroll)
			| static_cast<unsigned int>(Scintilla::Update::HScroll))) {
			updateConditionalOverlay();
		} else {
			// 文本/选区变化时 Scintilla 会重绘底下的 viewport，覆盖层需要重新置顶。
			m_conditionalOverlay->raise();
			m_conditionalOverlay->update();
		}
	}
	if (m_minimapMode != MinimapMode::Off && m_minimap) {
		updateMinimapViewport();
		// conditionalOverlay 覆盖整个视口；代码地图必须最后置顶才不会被淡显层压住。
		m_minimap->raise();
	}
	if (m_dumpRulerActive && (mask & interesting)) {
		// 光标跨行、纵向滚动换参考行、横向滚动改 token 像素位置，都只重画窄条。
		refreshDumpRuler();
	}
}

} // namespace svedit
