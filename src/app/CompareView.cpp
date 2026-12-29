#include "resources/FontPolicy.h"
#include "app/CompareView.h"

#include "analysis/LineDiff.h"
#include "app/Theme.h"
#include "doc/DocumentService.h"
#include "editor/EditorView.h"
#include "editor/Language.h"

#include <QActionGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <QSplitterHandle>
#include <QToolButton>
#include <QPushButton>
#include <QSplitter>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

#include <Scintilla.h>

namespace svedit {
namespace {

/// 「共 N 处不同 · i/N」最长形态的实测宽度（三位数计数也放得下）。
/// 工具栏在窄窗口里会把标签压到它自己的最小宽度以下、把「不同」两个字静默裁掉
/// （Qt5 在高 DPI 的 Xft.dpi 下 12pt 界面字体的逻辑宽度比 Qt6 大得多），所以这里
/// 按当前字体把最小宽度钉住：放不下时整条工具栏顶宽窗口，而不是裁字。
int diffCountReservedWidth(const QFontMetrics &metrics) {
	return metrics.horizontalAdvance(QStringLiteral("共 888 处不同 · 888/888")) + 6;
}

class DiffGutterHandle : public QSplitterHandle {
public:
	DiffGutterHandle(Qt::Orientation orientation, QSplitter *parent,
		std::function<void(QPainter &, QWidget *)> paint)
		: QSplitterHandle(orientation, parent), m_paint(std::move(paint)) {
	}

protected:
	void paintEvent(QPaintEvent *) override {
		QPainter painter(this);
		if (m_paint)
			m_paint(painter, this);
	}

private:
	std::function<void(QPainter &, QWidget *)> m_paint;
};

class DiffSplitter : public QSplitter {
public:
	DiffSplitter(QWidget *parent, std::function<void(QPainter &, QWidget *)> paint)
		: QSplitter(Qt::Horizontal, parent), m_paint(std::move(paint)) {
	}

protected:
	QSplitterHandle *createHandle() override {
		return new DiffGutterHandle(orientation(), this, m_paint);
	}

private:
	std::function<void(QPainter &, QWidget *)> m_paint;
};

/// Scintilla 颜色格式为 0xBBGGRR。
long colour(int r, int g, int b) {
	return (static_cast<long>(b) << 16) | (static_cast<long>(g) << 8) | static_cast<long>(r);
}

long colour(const QColor &color) {
	return colour(color.red(), color.green(), color.blue());
}

constexpr int kDiffLeftMarker = 20;
constexpr int kDiffRightMarker = 21;
constexpr int kDiffLeftBarMarker = 22;
constexpr int kDiffRightBarMarker = 23;
// 「已忽略」灰色细条：这一行只是注释不同、已被「注释」选项放过。19 在书签区里且
// EditorView 自己不用；对比视图又关了改动脉条与隐式线网标记，所以这里可以取它。
constexpr int kIgnoredBarMarker = 19;
// 差异色条专用列：页边布局重排后行号占 margin 1，色条移到 margin 2
// （0=改动脉条[对比视图关闭、宽度 0]、1=行号、2=差异色条、3=折叠）。
constexpr int kDiffBarMargin = 2;
constexpr int kDiffTokenIndicator = 14;
// 单页（合并）视图：删除行（红）与新增行（绿）同屏，token 差异需要两种指示器。
// 6 此前未被任何语言/面板占用（0/1 是 Scintilla 的历史指示器、7 隐式线网、8 Container、
// 9 例程名、14 已被双栏对比的 token 差异占用）。
constexpr int kUnifiedAddedIndicator = 6;
// 单页视图的页边距（EditorView 只用 0–3）：4=旧/新行号（Scintilla 的文本页边距按行共用
// 同一段文字，两列数字只能拼在一格里），5=加减号（符号页边距，marker 8/9；25–31 是折叠）。
constexpr int kUnifiedNumberMargin = 4;
constexpr int kUnifiedSignMargin = 5;
constexpr int kUnifiedMinusMarker = 8;
constexpr int kUnifiedPlusMarker = 9;
// 对比视图必须保持「显示行 == 文档行」：同步滚动按文档行做差异映射，
// 一旦某侧折叠，SCI_GETFIRSTVISIBLELINE 会返回显示行，映射全错。只读快照
// 里的折叠本来也没有意义，直接把折叠栏宽度收成 0（margin 3，见 EditorView）。
constexpr int kFoldMargin = 3;

struct DiffToken {
	QString text;
	int start = 0;
	int length = 0;
};

QVector<DiffToken> tokenizeDiffLine(const QString &line) {
	static const QRegularExpression tokenPattern(QStringLiteral(
		"(?:\\d+'[sS]?[bBoOdDhH][0-9a-fA-FxXzZ?_]+)|(?:[A-Za-z_$][A-Za-z0-9_$]*)"
		"|(?:\\d+)|(?:==|!=|<=|>=|<<|>>|&&|\\|\\||::|\\+:|-:)|[^\\s]"));
	QVector<DiffToken> tokens;
	auto it = tokenPattern.globalMatch(line);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		DiffToken token;
		token.text = match.captured(0);
		token.start = match.capturedStart(0);
		token.length = match.capturedLength(0);
		tokens.append(token);
	}
	return tokens;
}

QPair<QVector<bool>, QVector<bool>> changedTokenFlags(const QVector<DiffToken> &left,
	const QVector<DiffToken> &right) {
	const int n = left.size();
	const int m = right.size();
	QVector<QVector<int>> dp(n + 1, QVector<int>(m + 1, 0));
	for (int i = n - 1; i >= 0; --i) {
		for (int j = m - 1; j >= 0; --j) {
			dp[i][j] = left.at(i).text == right.at(j).text
				? dp.at(i + 1).at(j + 1) + 1
				: std::max(dp.at(i + 1).at(j), dp.at(i).at(j + 1));
		}
	}
	QVector<bool> leftChanged(n, true);
	QVector<bool> rightChanged(m, true);
	int i = 0;
	int j = 0;
	while (i < n && j < m) {
		if (left.at(i).text == right.at(j).text) {
			leftChanged[i] = false;
			rightChanged[j] = false;
			++i;
			++j;
		} else if (dp.at(i + 1).at(j) >= dp.at(i).at(j + 1)) {
			++i;
		} else {
			++j;
		}
	}
	return {leftChanged, rightChanged};
}

} // namespace

CompareView::CompareView(QWidget *parent)
	: QDialog(parent) {
	setWindowTitle(QStringLiteral("文件对比"));
	setModal(false);
	setSizeGripEnabled(true);
	// QDialog 默认不带最大化按钮：补上窗口管理器要的这个提示，标题栏与窗口内的
	// 「最大化 / 还原」按钮才都能生效。
	setWindowFlags(windowFlags() | Qt::WindowMaximizeButtonHint);
	resize(1180, 780);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(6, 6, 6, 6);
	layout->setSpacing(4);

	auto *topBar = new QHBoxLayout;
	auto *title = new QLabel(QStringLiteral("文件对比"), this);
	QFont titleFont = title->font();
	titleFont.setBold(true);
	title->setFont(titleFont);
	topBar->addWidget(title);
	m_diffCount = new QLabel(QStringLiteral("共 0 处不同"), this);
	m_diffCount->setObjectName(QStringLiteral("compareDiffCount"));
	m_diffCount->setMinimumWidth(diffCountReservedWidth(m_diffCount->fontMetrics()));
	topBar->addWidget(m_diffCount);
	m_prevDiff = new QToolButton(this);
	m_prevDiff->setObjectName(QStringLiteral("comparePrevDiff"));
	m_prevDiff->setText(QStringLiteral("上一处"));
	m_prevDiff->setToolTip(QStringLiteral("跳到上一处差异"));
	m_prevDiff->setEnabled(false);
	topBar->addWidget(m_prevDiff);
	m_nextDiff = new QToolButton(this);
	m_nextDiff->setObjectName(QStringLiteral("compareNextDiff"));
	m_nextDiff->setText(QStringLiteral("下一处"));
	m_nextDiff->setToolTip(QStringLiteral("跳到下一处差异"));
	m_nextDiff->setEnabled(false);
	topBar->addWidget(m_nextDiff);
	topBar->addStretch();
	topBar->addWidget(new QLabel(QStringLiteral("布局："), this));
	m_orientation = new QComboBox(this);
	m_orientation->addItem(QStringLiteral("左右分栏"));
	m_orientation->addItem(QStringLiteral("上下分栏"));
	m_orientation->addItem(QStringLiteral("单页（合并）"));
	// 下拉按最长一项钉宽：Qt5 在高 DPI 的 Xft.dpi 下界面字体更宽，默认宽度会把
	// 「单页（合并）」裁成「单页（合…」（与「共 N 处不同」同一类裁字问题）。
	// 用 sizeHint（AdjustToContents 会算最长的项并按当前样式加上箭头与内边距），
	// 自己按文字宽加常数会在 Qt6/高 DPI 下少留箭头那一截。
	m_orientation->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	// sizeHint 只够「文字 + 箭头」的净宽，样式还留了一圈内边距：再加 16 才不裁字。
	m_orientation->setMinimumWidth(m_orientation->sizeHint().width() + 16);
	m_orientation->setToolTip(QStringLiteral(
		"左右/上下分栏：两侧各一页；单页（合并）：同一页里用 -/+ 行显示差异，"
		"旧/新行号各一列"));
	topBar->addWidget(m_orientation);
	m_syncScroll = new QCheckBox(QStringLiteral("同步滚动"), this);
	m_syncScroll->setObjectName(QStringLiteral("compareSyncVertical"));
	m_syncScroll->setChecked(true);
	m_syncScroll->setToolTip(QStringLiteral(
		"开启后按差异块对齐两侧的首个可见行：无插入/删除的区域始终显示同一段内容"
		"（不是把原始行号原样抄给另一侧）"));
	topBar->addWidget(m_syncScroll);
	m_syncHorizontal = new QCheckBox(QStringLiteral("横向同步"), this);
	m_syncHorizontal->setObjectName(QStringLiteral("compareSyncHorizontal"));
	m_syncHorizontal->setChecked(true);
	m_syncHorizontal->setToolTip(QStringLiteral(
		"开启后两侧保持相同的水平滚动位置，长行代码可以逐列对照；"
		"两侧行宽不同时以内容允许的最大偏移为准"));
	topBar->addWidget(m_syncHorizontal);
	// 「忽略空白」与「注释」收进「比较选项」菜单：单行工具栏在三档界面字体下都放得下
	// （2026-12-05 用户在三种排布里选定这一种；菜单项沿用原复选框的 objectName 方便测试）。
	m_optionsMenu = new QMenu(this);
	m_optionsMenu->setObjectName(QStringLiteral("compareOptionsMenu"));
	m_optionsMenu->setToolTipsVisible(true);
	m_ignoreWhitespace = m_optionsMenu->addAction(QStringLiteral("忽略空白"));
	m_ignoreWhitespace->setObjectName(QStringLiteral("compareIgnoreWhitespace"));
	m_ignoreWhitespace->setCheckable(true);
	m_ignoreWhitespace->setChecked(m_rules.ignoreWhitespace);
	m_ignoreWhitespace->setToolTip(QStringLiteral(
		"比较时忽略空格、制表符等空白字符的差异（默认开）；关闭后缩进与行内空格的改动也计入行差异。"));
	connect(m_ignoreWhitespace, &QAction::toggled, this, [this](bool checked) {
		m_rules.ignoreWhitespace = checked;
		markDifferences();
	});
	QMenu *commentMenu = m_optionsMenu->addMenu(QStringLiteral("注释"));
	commentMenu->menuAction()->setObjectName(QStringLiteral("compareCommentMenu"));
	commentMenu->menuAction()->setToolTip(commentModeToolTip());
	QActionGroup *commentGroup = new QActionGroup(m_optionsMenu);
	commentGroup->setObjectName(QStringLiteral("compareCommentGroup"));
	const QStringList commentLabels = commentModeLabels();
	for (int i = 0; i < commentLabels.size(); ++i) {
		QAction *action = commentMenu->addAction(commentLabels.at(i));
		action->setObjectName(QStringLiteral("compareCommentMode%1").arg(i));
		action->setCheckable(true);
		action->setChecked(i == static_cast<int>(m_rules.commentMode));
		action->setData(i);
		commentGroup->addAction(action);
		m_commentActions.append(action);
	}
	connect(commentGroup, &QActionGroup::triggered, this, [this](QAction *action) {
		m_rules.commentMode = static_cast<analysis::CommentMode>(action->data().toInt());
		markDifferences();
	});
	m_optionsButton = new CompactToolButton(this);
	m_optionsButton->setObjectName(QStringLiteral("compareOptionsButton"));
	m_optionsButton->setText(QStringLiteral("比较选项 ▾"));
	m_optionsButton->setToolTip(QStringLiteral("忽略空白、注释处理方式"));
	styleMenuButton(m_optionsButton);
	m_optionsButton->setMenu(m_optionsMenu);
	topBar->addWidget(m_optionsButton);
	m_maximize = new QPushButton(QStringLiteral("最大化"), this);
	m_maximize->setObjectName(QStringLiteral("compareMaximize"));
	topBar->addWidget(m_maximize);
	auto *close = new QPushButton(QStringLiteral("关闭"), this);
	topBar->addWidget(close);
	layout->addLayout(topBar);

	m_splitter = new DiffSplitter(this,
		[this](QPainter &painter, QWidget *gutter) {
			paintDiffConnectors(painter, gutter);
		});
	m_splitter->setObjectName(QStringLiteral("compareSplitter"));
	m_splitter->setChildrenCollapsible(false);
	m_splitter->setHandleWidth(20);

	auto makePanel = [this](QLabel **header, EditorView **editor) {
		auto *panel = new QWidget(m_splitter);
		auto *panelLayout = new QVBoxLayout(panel);
		panelLayout->setContentsMargins(0, 0, 0, 0);
		panelLayout->setSpacing(2);
		*header = new QLabel(panel);
		(*header)->setFrameShape(QFrame::StyledPanel);
		(*header)->setContentsMargins(6, 3, 6, 3);
		(*header)->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		(*header)->setTextInteractionFlags(Qt::TextSelectableByMouse);
		panelLayout->addWidget(*header);
		*editor = new EditorView(panel);
		panelLayout->addWidget(*editor, 1);
		return panel;
	};

	auto *leftPanel = makePanel(&m_leftHeader, &m_left);
	auto *rightPanel = makePanel(&m_rightHeader, &m_right);
	m_leftPanel = leftPanel;
	m_rightPanel = rightPanel;
	m_splitter->addWidget(leftPanel);
	m_splitter->addWidget(rightPanel);
	layout->addWidget(m_splitter, 1);

	m_summary = new QLabel(this);
	m_summary->setObjectName(QStringLiteral("compareSummary"));
	m_summary->setWordWrap(false);
	m_summary->setTextFormat(Qt::RichText);
	m_summary->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(m_summary);

	m_leftDocument = new DocumentService(this);
	m_rightDocument = new DocumentService(this);

	connect(m_orientation, qOverload<int>(&QComboBox::currentIndexChanged),
		this, &CompareView::setOrientation);
	connect(m_syncScroll, &QCheckBox::toggled, this, [this](bool enabled) {
		if (enabled)
			syncScroll(m_left, m_right);
	});
	connect(m_syncHorizontal, &QCheckBox::toggled, this, [this](bool enabled) {
		if (enabled)
			syncHorizontal(m_left, m_right);
	});
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	connect(m_maximize, &QPushButton::clicked, this, &CompareView::toggleMaximized);
	updateMaximizeButton();
	connect(m_prevDiff, &QToolButton::clicked, this, [this] { gotoHunk(-1); });
	connect(m_nextDiff, &QToolButton::clicked, this, [this] { gotoHunk(1); });
	connect(m_left, &ScintillaEditBase::verticalScrolled, this, [this](int) {
		syncScroll(m_left, m_right);
		updateDiffGutter();
	});
	connect(m_right, &ScintillaEditBase::verticalScrolled, this, [this](int) {
		syncScroll(m_right, m_left);
		updateDiffGutter();
	});
	connect(m_left, &ScintillaEditBase::horizontalScrolled, this,
		[this](int) { syncHorizontal(m_left, m_right); });
	connect(m_right, &ScintillaEditBase::horizontalScrolled, this,
		[this](int) { syncHorizontal(m_right, m_left); });

	applyEditorSettings(m_left, QString());
	applyEditorSettings(m_right, QString());
}

void CompareView::setSettings(const AppSettings &settings) {
	m_settings = settings;
	applyEditorSettings(m_left, m_leftPath);
	applyEditorSettings(m_right, m_rightPath);
	if (m_unified)
		applyEditorSettings(m_unified, m_leftPath);
}

void CompareView::applyEditorSettings(EditorView *editor, const QString &path) {
	if (!editor)
		return;
	editor->setTheme(themeById(m_settings.theme).editor);
	const auto families = codeFont(m_settings).families();
	if (m_settings.fonts.value("code").empty())
		editor->setFontFamily(m_settings.fontFamily);
	else
		editor->setFontFamily(families.value(0), families.mid(1));
	editor->setPointSize(m_settings.pointSize);
	editor->setLineSpacingFactor(m_settings.lineSpacing);
	editor->setLineNumbersVisible(m_settings.showLineNumbers);
	editor->setHighlightCurrentLine(false);
	editor->setShowWhitespace(m_settings.showWhitespace);
	editor->setShowIndentGuides(m_settings.showIndentGuides);
	editor->setBuiltinInputEnabled(false);
	// 对比面板自己占用页边距 2（差异色条）与 indicator 14（token 差异），
	// 隐式线网标记在这里是噪音：整块关掉，EditorView 就不会去碰这两个编号。
	// 改动脉条同样关闭：对比是两个磁盘版本的快照，「行 vs 磁盘」状态在这里没有意义。
	editor->setImplicitMarksEnabled(false);
	editor->setChangeHistoryEnabled(false);
	// 折叠会让显示行与文档行分叉，同步滚动的差异映射随之失效（见 kFoldMargin 注释）。
	editor->send(SCI_SETMARGINWIDTHN, kFoldMargin, 0);
	if (m_unified && editor == m_unified) {
		// 单页合并视图自带旧/新行号两列（页边距 4/5）与加减号列（6），
		// EditorView 的行号列（页边距 1）让位。
		editor->setLineNumbersVisible(false);
	}
	if (!path.isEmpty()) {
		const QMap<QString, QString> suffixes = m_settings.languageSuffixes.isEmpty()
			? lang::defaultSuffixMap() : m_settings.languageSuffixes;
		QString error;
		// 后缀优先；无后缀约定时用首行识别结构体转储（与主编辑器同一判定）。
		if (!editor->setLanguage(
				lang::detectLanguageKeyForText(path, editor->lineTextAt(0), suffixes), &error)
			&& !error.isEmpty()) {
			// 对比窗口不应因词法器问题阻挡内容查看。
		}
	}
}

bool CompareView::setFiles(const QString &leftPath, const QString &rightPath) {
	if (leftPath.isEmpty() || rightPath.isEmpty())
		return false;
	m_leftPath = QFileInfo(leftPath).absoluteFilePath();
	m_rightPath = QFileInfo(rightPath).absoluteFilePath();

	auto load = [this](DocumentService *document, EditorView *editor,
		const QString &path, QString *error) {
		QString text;
		const LoadReport report = document->load(path, &text);
		if (!report.ok) {
			*error = report.error;
			return false;
		}
		editor->send(SCI_SETREADONLY, 0);
		editor->setDocumentText(text);
		document->markClean();
		applyEditorSettings(editor, path);
		editor->send(SCI_SETREADONLY, 1);
		return true;
	};

	QString error;
	if (!load(m_leftDocument, m_left, m_leftPath, &error)) {
		QMessageBox::warning(this, QStringLiteral("无法打开左侧文件"), error);
		return false;
	}
	if (!load(m_rightDocument, m_right, m_rightPath, &error)) {
		QMessageBox::warning(this, QStringLiteral("无法打开右侧文件"), error);
		return false;
	}

	m_leftHeader->setText(QFileInfo(m_leftPath).fileName());
	m_leftHeader->setToolTip(m_leftPath);
	m_rightHeader->setText(QFileInfo(m_rightPath).fileName());
	m_rightHeader->setToolTip(m_rightPath);
	setWindowTitle(QStringLiteral("文件对比 — %1 ↔ %2")
		.arg(QFileInfo(m_leftPath).fileName(), QFileInfo(m_rightPath).fileName()));
	updateCommentStyle();
	updateUnifiedHeader();
	markDifferences();
	m_left->send(SCI_SETFIRSTVISIBLELINE, 0);
	m_right->send(SCI_SETFIRSTVISIBLELINE, 0);
	// 单页模式下左右两栏是隐藏的，焦点要落在合并视图上（否则键盘输入无去处）。
	if (unifiedActive() && m_unified)
		m_unified->setFocus();
	else
		m_left->setFocus();
	return true;
}

void CompareView::setContents(const QString &leftLabel, const QString &leftText,
	const QString &rightLabel, const QString &rightText, const QString &languagePath) {
	m_leftPath = languagePath;
	m_rightPath = languagePath;
	auto setText = [this](EditorView *editor, const QString &text, const QString &path) {
		editor->send(SCI_SETREADONLY, 0);
		editor->setDocumentText(text);
		applyEditorSettings(editor, path);
		editor->send(SCI_SETREADONLY, 1);
	};
	setText(m_left, leftText, m_leftPath);
	setText(m_right, rightText, m_rightPath);
	m_leftHeader->setText(leftLabel);
	m_leftHeader->setToolTip(leftLabel);
	m_rightHeader->setText(rightLabel);
	m_rightHeader->setToolTip(rightLabel);
	setWindowTitle(QStringLiteral("文件对比 — %1 ↔ %2").arg(leftLabel, rightLabel));
	updateCommentStyle();
	updateUnifiedHeader();
	markDifferences();
	m_left->send(SCI_SETFIRSTVISIBLELINE, 0);
	m_right->send(SCI_SETFIRSTVISIBLELINE, 0);
	// 单页模式下左右两栏是隐藏的，焦点要落在合并视图上（否则键盘输入无去处）。
	if (unifiedActive() && m_unified)
		m_unified->setFocus();
	else
		m_left->setFocus();
}

void CompareView::setRules(const CompareRules &rules) {
	if (m_rules == rules)
		return;
	m_rules = rules;
	{
		QSignalBlocker blocker(m_ignoreWhitespace);
		m_ignoreWhitespace->setChecked(rules.ignoreWhitespace);
	}
	// 注释三态是互斥组：setChecked 会经 changed() 让组内其它项自动取消勾选，所以这里不能屏蔽信号；
	// 组的 triggered 只在用户点选时发出，不会在这里重复触发重算。
	for (int i = 0; i < m_commentActions.size(); ++i)
		m_commentActions.at(i)->setChecked(i == static_cast<int>(rules.commentMode));
	markDifferences();
}

void CompareView::updateCommentStyle() {
	const QMap<QString, QString> suffixes = m_settings.languageSuffixes.isEmpty()
		? lang::defaultSuffixMap() : m_settings.languageSuffixes;
	const analysis::CommentStyle left = commentStyleForFile(
		m_leftPath, m_left->lineTextAt(0), suffixes);
	const analysis::CommentStyle right = commentStyleForFile(
		m_rightPath, m_right->lineTextAt(0), suffixes);
	// 两边语言的注释写法不同（例如 .sv 对 .sh）时没有统一的剥注释规则，按不识别处理。
	m_commentStyle = left == right ? left : analysis::CommentStyle::None;
}

void CompareView::markDifferences() {
	const int leftMarker = kDiffLeftMarker;
	const int rightMarker = kDiffRightMarker;
	QVector<EditorView *> panels{m_left, m_right};
	if (m_unified)
		panels.append(m_unified);
	for (EditorView *editor : panels) {
		if (!editor)
			continue;
		for (int marker : {kIgnoredBarMarker, leftMarker, rightMarker, kDiffLeftBarMarker,
				 kDiffRightBarMarker})
			editor->send(SCI_MARKERDELETEALL, marker);
		for (int indicator : {kDiffTokenIndicator, kUnifiedAddedIndicator}) {
			editor->send(SCI_SETINDICATORCURRENT, indicator, 0);
			editor->send(SCI_INDICATORCLEARRANGE, 0,
				static_cast<int>(editor->send(SCI_GETTEXTLENGTH)));
		}
	}

	const bool dark = themeById(m_settings.theme).editor.background.lightness() < 128;
	// B：整行只做很淡的底色，饱和度放到左侧边条和 token 上，避免压暗文字。
	const QColor leftColor = dark ? QColor(QStringLiteral("#8a3030"))
		: QColor(QStringLiteral("#ff9b9b"));
	const QColor rightColor = dark ? QColor(QStringLiteral("#2f6f3c"))
		: QColor(QStringLiteral("#95e6a1"));
	// 左红右绿是方向色，不是严重度档位；数值的唯一出处在 Theme.cpp（文件夹对比共用）。
	const QColor leftBar = compareSideColor(true, dark);
	const QColor rightBar = compareSideColor(false, dark);
	const int lineAlpha = dark ? 60 : 60;
	// 「已忽略」灰条：明显弱于红/绿实色条，只说明「这里有注释差异但没计入」。
	const QColor ignoredBar = dark ? QColor(QStringLiteral("#5f6672"))
		: QColor(QStringLiteral("#b9bdc6"));
	for (EditorView *editor : panels) {
		if (!editor)
			continue;
		for (int marker : {leftMarker, rightMarker}) {
			editor->send(SCI_MARKERDEFINE, marker, SC_MARK_BACKGROUND);
			editor->send(SCI_MARKERSETBACK, marker,
				colour(marker == leftMarker ? leftColor : rightColor));
			editor->send(SCI_MARKERSETALPHA, marker, lineAlpha);
		}
		// 左侧色条放在独立的 symbol margin，实色高饱和，不参与文字背景混合。
		// 注意 22/23 与改动脉条的 HISTORY_SAVED/MODIFIED 同号：对比视图显式关闭了
		// 改动脉条（见 applyEditorSettings），所以这里可以复用这两个编号。
		editor->send(SCI_SETMARGINTYPEN, kDiffBarMargin, SC_MARGIN_SYMBOL);
		editor->send(SCI_SETMARGINWIDTHN, kDiffBarMargin, 7);
		// 半透明整行底只画被某个 margin 掩码认领过的位（ViewStyle::CalculateMarginWidthAndMask
		// → maskDrawInText），底色 marker 虽不在边条里出符号也必须登记，漏掉时行底静默消失。
		editor->send(SCI_SETMARGINMASKN, kDiffBarMargin,
			(1u << kDiffLeftMarker) | (1u << kDiffRightMarker)
				| (1u << kDiffLeftBarMarker) | (1u << kDiffRightBarMarker)
				| (1u << kIgnoredBarMarker));
		editor->send(SCI_SETMARGINSENSITIVEN, kDiffBarMargin, 0);
		for (int marker : {kDiffLeftBarMarker, kDiffRightBarMarker}) {
			editor->send(SCI_MARKERDEFINE, marker, SC_MARK_BAR);
			editor->send(SCI_MARKERSETFORE, marker,
				colour(marker == kDiffLeftBarMarker ? leftBar : rightBar));
			editor->send(SCI_MARKERSETBACK, marker,
				colour(marker == kDiffLeftBarMarker ? leftBar : rightBar));
		}
		editor->send(SCI_MARKERDEFINE, kIgnoredBarMarker, SC_MARK_BAR);
		editor->send(SCI_MARKERSETFORE, kIgnoredBarMarker, colour(ignoredBar));
		editor->send(SCI_MARKERSETBACK, kIgnoredBarMarker, colour(ignoredBar));
		// D：token 级指示器使用半透明直框，并强制绘制在文字下方。
		// 单页合并视图里删除行与新增行同屏：14 画删除（红），6 画新增（绿）。
		const QColor tokenColour = (editor == m_right) ? rightBar : leftBar;
		editor->send(SCI_INDICSETSTYLE, kDiffTokenIndicator, INDIC_STRAIGHTBOX);
		editor->send(SCI_INDICSETFORE, kDiffTokenIndicator, colour(tokenColour));
		editor->send(SCI_INDICSETALPHA, kDiffTokenIndicator, 71);
		editor->send(SCI_INDICSETOUTLINEALPHA, kDiffTokenIndicator, 0);
		editor->send(SCI_INDICSETUNDER, kDiffTokenIndicator, 1);
		editor->send(SCI_SETINDICATORCURRENT, kDiffTokenIndicator, 0);
		if (editor == m_unified) {
			editor->send(SCI_INDICSETSTYLE, kUnifiedAddedIndicator, INDIC_STRAIGHTBOX);
			editor->send(SCI_INDICSETFORE, kUnifiedAddedIndicator, colour(rightBar));
			editor->send(SCI_INDICSETALPHA, kUnifiedAddedIndicator, 71);
			editor->send(SCI_INDICSETOUTLINEALPHA, kUnifiedAddedIndicator, 0);
			editor->send(SCI_INDICSETUNDER, kUnifiedAddedIndicator, 1);
		}
	}

	analysis::DiffOptions diffOptions;
	diffOptions.ignoreWhitespace = m_ignoreWhitespace->isChecked();
	diffOptions.commentMode = m_rules.commentMode;
	diffOptions.commentStyle = m_commentStyle;
	const analysis::LineDiffResult result = analysis::diffLines(
		m_left->documentText(), m_right->documentText(), diffOptions);
	for (int line = 0; line < result.left.size(); ++line) {
		if (!result.leftSkipped.at(line) && result.left.at(line) != analysis::DiffLineKind::Unchanged) {
			m_left->send(SCI_MARKERADD, line, leftMarker);
			m_left->send(SCI_MARKERADD, line, kDiffLeftBarMarker);
		} else if (result.leftIgnored.at(line)) {
			m_left->send(SCI_MARKERADD, line, kIgnoredBarMarker);
		}
	}
	for (int line = 0; line < result.right.size(); ++line) {
		if (!result.rightSkipped.at(line) && result.right.at(line) != analysis::DiffLineKind::Unchanged) {
			m_right->send(SCI_MARKERADD, line, rightMarker);
			m_right->send(SCI_MARKERADD, line, kDiffRightBarMarker);
		} else if (result.rightIgnored.at(line)) {
			m_right->send(SCI_MARKERADD, line, kIgnoredBarMarker);
		}
	}
	// 全部差异块留给滚动对齐（被注释选项放过的行也占位置）；跳转与连接带只认未忽略的块。
	m_hunks = result.hunks;
	m_leftSkipped = result.leftSkipped;
	m_rightSkipped = result.rightSkipped;
	m_ignoredLines = result.ignoredLines;
	m_navHunks.clear();
	for (int i = 0; i < m_hunks.size(); ++i) {
		if (!m_hunks.at(i).ignored)
			m_navHunks.append(i);
	}
	m_hunkIndex = -1;
	markChangedTokens();
	updateHunkNavigation();
	updateDiffGutter();
	if (unifiedActive())
		rebuildUnified(result);

	const bool ignoreWhitespace = diffOptions.ignoreWhitespace;
	// 被「注释」选项放过的差异不计入处数，只在汇总里报个数，免得以为漏掉了。
	const bool commentsIgnored = m_rules.commentMode != analysis::CommentMode::Keep;
	QString ignoredNote;
	QString commentTip;
	if (commentsIgnored && result.ignoredLines > 0) {
		ignoredNote = m_rules.commentMode == analysis::CommentMode::HeaderOnly
			? QStringLiteral(" · 另有 %1 行仅文件头注释或空行不同（已忽略）").arg(result.ignoredLines)
			: QStringLiteral(" · 另有 %1 行仅注释或空行不同（已忽略）").arg(result.ignoredLines);
		commentTip = QStringLiteral("\n灰色细条：这一行与对侧只是注释不同（或是与对侧注释行配对的空行），"
			"已按「注释」选项忽略——不计入处数，也不参与“上一处/下一处”跳转。");
	} else if (commentsIgnored && m_commentStyle == analysis::CommentStyle::None) {
		commentTip = QStringLiteral("\n当前文件的语言没有约定的注释写法，「注释」选项对它不起作用。");
	}
	if (result.leftOnly == 0 && result.rightOnly == 0) {
		m_summary->setText(QStringLiteral("%1 未发现行级差异%2")
			.arg(statusIconHtml(SemanticTier::Success), ignoredNote));
		m_summary->setToolTip((ignoreWhitespace
			? QStringLiteral("两侧文本按行一致（已忽略空白字符；可在「比较选项」菜单里取消“忽略空白”）。")
			: QStringLiteral("两侧文本按行完全一致。")) + commentTip);
	} else {
		QString text = QStringLiteral("%1 差异：左侧 %2 行，右侧 %3 行")
			.arg(statusIconHtml(SemanticTier::Warning))
			.arg(result.leftOnly).arg(result.rightOnly);
		if (result.limited)
			text += QStringLiteral("（文件较大，仅按同位置比较）");
		m_summary->setText(text + ignoredNote);
		m_summary->setToolTip(QStringLiteral(
			"红色标记：左侧独有的行；绿色标记：右侧独有的行。\n"
			"使用最长公共子序列做行级比较，不改变文件内容。")
			+ (ignoreWhitespace
				? QStringLiteral("\n已忽略空白字符差异（可在「比较选项」菜单里取消“忽略空白”）。")
				: QString())
			+ commentTip);
	}
}

void CompareView::markTokenRange(EditorView *editor, int byteStart, int byteLength) {
	if (!editor || byteLength <= 0)
		return;
	editor->send(SCI_SETINDICATORCURRENT, kDiffTokenIndicator, 0);
	editor->send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(byteStart), byteLength);
}

void CompareView::markChangedTokens() {
	if (!m_left || !m_right || m_hunks.isEmpty())
		return;
	const QStringList leftLines = m_left->documentText().split(QLatin1Char('\n'));
	const QStringList rightLines = m_right->documentText().split(QLatin1Char('\n'));

	auto markLineTokens = [this](EditorView *editor, const QStringList &lines, int line) {
		if (line < 0 || line >= lines.size())
			return;
		const QString text = lines.at(line);
		const int lineStart = static_cast<int>(editor->send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(line)));
		for (const DiffToken &token : tokenizeDiffLine(text)) {
			const int byteStart = lineStart + text.left(token.start).toUtf8().size();
			const int byteEnd = lineStart + text.left(token.start + token.length).toUtf8().size();
			markTokenRange(editor, byteStart, byteEnd - byteStart);
		}
	};
	auto markPair = [this, &markLineTokens](EditorView *leftEditor, EditorView *rightEditor,
		const QStringList &leftLines, const QStringList &rightLines,
		int leftLine, int rightLine) {
		if (leftLine < 0 || leftLine >= leftLines.size()
			|| rightLine < 0 || rightLine >= rightLines.size()) {
			markLineTokens(leftEditor, leftLines, leftLine);
			markLineTokens(rightEditor, rightLines, rightLine);
			return;
		}
		const QString leftText = leftLines.at(leftLine);
		const QString rightText = rightLines.at(rightLine);
		const QVector<DiffToken> leftTokens = tokenizeDiffLine(leftText);
		const QVector<DiffToken> rightTokens = tokenizeDiffLine(rightText);
		if (leftTokens.size() > 500 || rightTokens.size() > 500) {
			markLineTokens(leftEditor, leftLines, leftLine);
			markLineTokens(rightEditor, rightLines, rightLine);
			return;
		}
		const QPair<QVector<bool>, QVector<bool>> flags =
			changedTokenFlags(leftTokens, rightTokens);
		const int leftStart = static_cast<int>(leftEditor->send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(leftLine)));
		for (int i = 0; i < leftTokens.size(); ++i) {
			if (!flags.first.at(i))
				continue;
			const DiffToken &token = leftTokens.at(i);
			const int byteStart = leftStart + leftText.left(token.start).toUtf8().size();
			const int byteEnd = leftStart
				+ leftText.left(token.start + token.length).toUtf8().size();
			markTokenRange(leftEditor, byteStart, byteEnd - byteStart);
		}
		const int rightStart = static_cast<int>(rightEditor->send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(rightLine)));
		for (int i = 0; i < rightTokens.size(); ++i) {
			if (!flags.second.at(i))
				continue;
			const DiffToken &token = rightTokens.at(i);
			const int byteStart = rightStart + rightText.left(token.start).toUtf8().size();
			const int byteEnd = rightStart
				+ rightText.left(token.start + token.length).toUtf8().size();
			markTokenRange(rightEditor, byteStart, byteEnd - byteStart);
		}
	};

	for (int index : m_navHunks) {
		const analysis::DiffHunk &hunk = m_hunks.at(index);
		// 仅注释行已被「注释」选项放过：不参与逐行配对，也不加 token 框。
		QVector<int> leftReal;
		QVector<int> rightReal;
		for (int i = hunk.leftStart; i < hunk.leftStart + hunk.leftCount; ++i) {
			if (!m_leftSkipped.at(i))
				leftReal.append(i);
		}
		for (int j = hunk.rightStart; j < hunk.rightStart + hunk.rightCount; ++j) {
			if (!m_rightSkipped.at(j))
				rightReal.append(j);
		}
		const int pairs = std::min(leftReal.size(), rightReal.size());
		for (int i = 0; i < pairs; ++i)
			markPair(m_left, m_right, leftLines, rightLines, leftReal.at(i), rightReal.at(i));
		for (int i = pairs; i < leftReal.size(); ++i)
			markLineTokens(m_left, leftLines, leftReal.at(i));
		for (int i = pairs; i < rightReal.size(); ++i)
			markLineTokens(m_right, rightLines, rightReal.at(i));
	}
}

bool CompareView::unifiedActive() const {
	return m_orientation && m_orientation->currentIndex() == 2 && m_unified;
}

void CompareView::updateUnifiedHeader() {
	if (!m_unifiedHeader)
		return;
	const QString left = m_leftHeader ? m_leftHeader->text() : QString();
	const QString right = m_rightHeader ? m_rightHeader->text() : QString();
	m_unifiedHeader->setText(QStringLiteral("单页合并 — %1 ↔ %2").arg(left, right));
	m_unifiedHeader->setToolTip(QStringLiteral("%1\n%2")
		.arg(m_leftHeader ? m_leftHeader->toolTip() : QString(),
			m_rightHeader ? m_rightHeader->toolTip() : QString()));
}

void CompareView::ensureUnifiedPanel() {
	if (m_unifiedPanel)
		return;
	auto *panel = new QWidget(m_splitter);
	auto *panelLayout = new QVBoxLayout(panel);
	panelLayout->setContentsMargins(0, 0, 0, 0);
	panelLayout->setSpacing(2);
	m_unifiedHeader = new QLabel(panel);
	m_unifiedHeader->setObjectName(QStringLiteral("compareUnifiedHeader"));
	m_unifiedHeader->setFrameShape(QFrame::StyledPanel);
	m_unifiedHeader->setContentsMargins(6, 3, 6, 3);
	m_unifiedHeader->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	m_unifiedHeader->setTextInteractionFlags(Qt::TextSelectableByMouse);
	panelLayout->addWidget(m_unifiedHeader);
	m_unified = new EditorView(panel);
	m_unified->setObjectName(QStringLiteral("compareUnifiedEditor"));
	panelLayout->addWidget(m_unified, 1);
	m_splitter->addWidget(panel);
	m_unifiedPanel = panel;
	applyEditorSettings(m_unified, m_leftPath);
	m_unified->send(SCI_SETREADONLY, 1);
	connect(m_unified, &ScintillaEditBase::verticalScrolled, this,
		[this](int) { updateDiffGutter(); });
	updateUnifiedHeader();
	panel->hide();
}

void CompareView::configureUnifiedMargins(int oldDigits, int newDigits) {
	if (!m_unified)
		return;
	// 文本页边距按 STYLE_LINENUMBER 的字体绘制；宽度直接问内核（SCI_TEXTWIDTH），
	// 与字号、DPI 无关地精确（EditorView 的行号列也是这么算的）。
	auto widthFor = [this](const QByteArray &sample) {
		return static_cast<int>(m_unified->send(SCI_TEXTWIDTH, STYLE_LINENUMBER,
			reinterpret_cast<sptr_t>(sample.constData())));
	};
	const QByteArray digit = QByteArray(oldDigits, '9') + ' ' + QByteArray(newDigits, '9');
	const int numberWidth = widthFor(digit) + 10;
	const int signWidth = widthFor(QByteArrayLiteral("+")) + 9;
	m_unified->send(SCI_SETMARGINS, 6);
	m_unified->send(SCI_SETMARGINTYPEN, kUnifiedNumberMargin, SC_MARGIN_RTEXT);
	m_unified->send(SCI_SETMARGINMASKN, kUnifiedNumberMargin, 0);
	m_unified->send(SCI_SETMARGINSENSITIVEN, kUnifiedNumberMargin, 0);
	m_unified->send(SCI_SETMARGINCURSORN, kUnifiedNumberMargin, SC_CURSORARROW);
	m_unified->send(SCI_SETMARGINWIDTHN, kUnifiedNumberMargin, numberWidth);
	m_unified->send(SCI_SETMARGINTYPEN, kUnifiedSignMargin, SC_MARGIN_SYMBOL);
	m_unified->send(SCI_SETMARGINMASKN, kUnifiedSignMargin,
		(1u << kUnifiedMinusMarker) | (1u << kUnifiedPlusMarker));
	m_unified->send(SCI_SETMARGINSENSITIVEN, kUnifiedSignMargin, 0);
	m_unified->send(SCI_SETMARGINCURSORN, kUnifiedSignMargin, SC_CURSORARROW);
	m_unified->send(SCI_SETMARGINWIDTHN, kUnifiedSignMargin, signWidth);
}

void CompareView::rebuildUnified(const analysis::LineDiffResult &result) {
	if (!m_unified)
		return;
	const bool dark = themeById(m_settings.theme).editor.background.lightness() < 128;
	const QColor leftBar = compareSideColor(true, dark);
	const QColor rightBar = compareSideColor(false, dark);
	m_unified->send(SCI_MARKERDEFINE, kUnifiedMinusMarker, SC_MARK_MINUS);
	m_unified->send(SCI_MARKERSETFORE, kUnifiedMinusMarker, colour(leftBar));
	m_unified->send(SCI_MARKERSETBACK, kUnifiedMinusMarker, colour(leftBar));
	m_unified->send(SCI_MARKERDEFINE, kUnifiedPlusMarker, SC_MARK_PLUS);
	m_unified->send(SCI_MARKERSETFORE, kUnifiedPlusMarker, colour(rightBar));
	m_unified->send(SCI_MARKERSETBACK, kUnifiedPlusMarker, colour(rightBar));

	const QStringList leftLines = m_left->documentText().split(QLatin1Char('\n'));
	const QStringList rightLines = m_right->documentText().split(QLatin1Char('\n'));
	int oldDigits = 1;
	for (int value = std::max(1, int(leftLines.size())); value >= 10; value /= 10)
		++oldDigits;
	int newDigits = 1;
	for (int value = std::max(1, int(rightLines.size())); value >= 10; value /= 10)
		++newDigits;
	oldDigits = std::max(2, oldDigits);
	newDigits = std::max(2, newDigits);

	QStringList rows;
	QVector<QString> numberTexts;
	QVector<int> signs; // 0=上下文 1=删除 2=新增 3=@@ 头
	QVector<bool> ignoredRows;
	m_unifiedHunkRow = QVector<int>(result.hunks.size(), -1);
	auto pushRow = [&](const QString &text, const QString &oldText, const QString &newText,
		int sign, bool ignored) {
		rows.append(text);
		numberTexts.append(oldText.rightJustified(oldDigits) + QLatin1Char(' ')
			+ newText.rightJustified(newDigits));
		signs.append(sign);
		ignoredRows.append(ignored);
	};
	int i = 0;
	int j = 0;
	for (int h = 0; h < result.hunks.size(); ++h) {
		const analysis::DiffHunk &hunk = result.hunks.at(h);
		while (i < hunk.leftStart && j < hunk.rightStart) {
			pushRow(leftLines.value(i), QString::number(i + 1), QString::number(j + 1), 0, false);
			++i;
			++j;
		}
		m_unifiedHunkRow[h] = rows.size();
		if (!hunk.ignored) {
			pushRow(QStringLiteral("@@ -%1,%2 +%3,%4 @@").arg(hunk.leftStart + 1)
				.arg(hunk.leftCount).arg(hunk.rightStart + 1).arg(hunk.rightCount),
				QString(), QString(), 3, false);
		}
		for (int k = hunk.leftStart;
			k < hunk.leftStart + hunk.leftCount && k < leftLines.size(); ++k) {
			const bool skipped = k < result.leftSkipped.size() && result.leftSkipped.at(k);
			pushRow(leftLines.at(k), QString::number(k + 1), QString(), 1,
				hunk.ignored || skipped);
			++i;
		}
		for (int k = hunk.rightStart;
			k < hunk.rightStart + hunk.rightCount && k < rightLines.size(); ++k) {
			const bool skipped = k < result.rightSkipped.size() && result.rightSkipped.at(k);
			pushRow(rightLines.at(k), QString(), QString::number(k + 1), 2,
				hunk.ignored || skipped);
			++j;
		}
	}
	while (i < leftLines.size() && j < rightLines.size()) {
		pushRow(leftLines.at(i), QString::number(i + 1), QString::number(j + 1), 0, false);
		++i;
		++j;
	}
	for (; i < leftLines.size(); ++i)
		pushRow(leftLines.at(i), QString::number(i + 1), QString(), 0, false);
	for (; j < rightLines.size(); ++j)
		pushRow(rightLines.at(j), QString(), QString::number(j + 1), 0, false);

	m_unified->send(SCI_SETREADONLY, 0);
	m_unified->setDocumentText(rows.join(QLatin1Char('\n')));
	m_unified->send(SCI_SETREADONLY, 1);
	// EditorView::setDocumentText 会把「隐式线网」页边距（2，与差异色条同号）宽度收回 0；
	// 双栏是在 markDifferences 里最后配置它，单页这里换完文本要补回可见色条列。
	m_unified->send(SCI_SETMARGINWIDTHN, kDiffBarMargin, 7);
	configureUnifiedMargins(oldDigits, newDigits);
	const int rowCount = std::min({int(rows.size()),
		static_cast<int>(m_unified->send(SCI_GETLINECOUNT))});
	for (int row = 0; row < rowCount; ++row) {
		const QByteArray numberText = numberTexts.at(row).toUtf8();
		m_unified->send(SCI_MARGINSETTEXT, row,
			reinterpret_cast<sptr_t>(numberText.constData()));
		if (signs.at(row) == 1)
			m_unified->send(SCI_MARKERADD, row, kUnifiedMinusMarker);
		else if (signs.at(row) == 2)
			m_unified->send(SCI_MARKERADD, row, kUnifiedPlusMarker);
		if (ignoredRows.at(row)) {
			m_unified->send(SCI_MARKERADD, row, kIgnoredBarMarker);
		} else if (signs.at(row) == 1) {
			m_unified->send(SCI_MARKERADD, row, kDiffLeftMarker);
			m_unified->send(SCI_MARKERADD, row, kDiffLeftBarMarker);
		} else if (signs.at(row) == 2) {
			m_unified->send(SCI_MARKERADD, row, kDiffRightMarker);
			m_unified->send(SCI_MARKERADD, row, kDiffRightBarMarker);
		}
	}
	markUnifiedTokens(result);
}

void CompareView::markUnifiedTokens(const analysis::LineDiffResult &result) {
	if (!m_unified)
		return;
	const QStringList leftLines = m_left->documentText().split(QLatin1Char('\n'));
	const QStringList rightLines = m_right->documentText().split(QLatin1Char('\n'));
	auto lineStartRow = [this](int row) {
		return static_cast<int>(m_unified->send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(row)));
	};
	auto markTokens = [this, &lineStartRow](int row, const QString &text,
		const QVector<DiffToken> &tokens, const QVector<bool> *flags, int indicator) {
		if (row < 0 || text.isEmpty())
			return;
		const int lineStart = lineStartRow(row);
		m_unified->send(SCI_SETINDICATORCURRENT, indicator, 0);
		for (int i = 0; i < tokens.size(); ++i) {
			if (flags && !flags->at(i))
				continue;
			const DiffToken &token = tokens.at(i);
			const int byteStart = lineStart + text.left(token.start).toUtf8().size();
			const int byteEnd = lineStart + text.left(token.start + token.length).toUtf8().size();
			m_unified->send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(byteStart),
				byteEnd - byteStart);
		}
	};
	for (int index : m_navHunks) {
		const analysis::DiffHunk &hunk = m_hunks.at(index);
		const int base = m_unifiedHunkRow.value(index, -1);
		if (base < 0)
			continue;
		const int firstRow = base + 1; // 跳过 @@ 行
		QVector<int> leftReal;
		QVector<int> rightReal;
		for (int k = hunk.leftStart; k < hunk.leftStart + hunk.leftCount; ++k) {
			if (k < m_leftSkipped.size() && !m_leftSkipped.at(k))
				leftReal.append(k);
		}
		for (int k = hunk.rightStart; k < hunk.rightStart + hunk.rightCount; ++k) {
			if (k < m_rightSkipped.size() && !m_rightSkipped.at(k))
				rightReal.append(k);
		}
		const int pairs = std::min(leftReal.size(), rightReal.size());
		for (int p = 0; p < pairs; ++p) {
			const int leftLine = leftReal.at(p);
			const int rightLine = rightReal.at(p);
			const QString leftText = leftLines.value(leftLine);
			const QString rightText = rightLines.value(rightLine);
			const QVector<DiffToken> leftTokens = tokenizeDiffLine(leftText);
			const QVector<DiffToken> rightTokens = tokenizeDiffLine(rightText);
			const int leftRow = firstRow + (leftLine - hunk.leftStart);
			const int rightRow = firstRow + hunk.leftCount + (rightLine - hunk.rightStart);
			if (leftTokens.size() > 500 || rightTokens.size() > 500) {
				markTokens(leftRow, leftText, leftTokens, nullptr, kDiffTokenIndicator);
				markTokens(rightRow, rightText, rightTokens, nullptr, kUnifiedAddedIndicator);
				continue;
			}
			const QPair<QVector<bool>, QVector<bool>> flags =
				changedTokenFlags(leftTokens, rightTokens);
			markTokens(leftRow, leftText, leftTokens, &flags.first, kDiffTokenIndicator);
			markTokens(rightRow, rightText, rightTokens, &flags.second,
				kUnifiedAddedIndicator);
		}
		for (int p = pairs; p < leftReal.size(); ++p) {
			const int leftLine = leftReal.at(p);
			markTokens(firstRow + (leftLine - hunk.leftStart), leftLines.value(leftLine),
				tokenizeDiffLine(leftLines.value(leftLine)), nullptr, kDiffTokenIndicator);
		}
		for (int p = pairs; p < rightReal.size(); ++p) {
			const int rightLine = rightReal.at(p);
			markTokens(firstRow + hunk.leftCount + (rightLine - hunk.rightStart),
				rightLines.value(rightLine), tokenizeDiffLine(rightLines.value(rightLine)),
				nullptr, kUnifiedAddedIndicator);
		}
	}
}

void CompareView::updateHunkNavigation() {
	const int count = m_navHunks.size();
	if (m_diffCount) {
		// 界面字号可能在对话框打开后被改掉：每次刷新都按当前字体重新钉一次最小宽度。
		m_diffCount->setMinimumWidth(diffCountReservedWidth(m_diffCount->fontMetrics()));
		if (count == 0) {
			m_diffCount->setText(QStringLiteral("共 0 处不同"));
		} else if (m_hunkIndex < 0) {
			m_diffCount->setText(QStringLiteral("共 %1 处不同").arg(count));
		} else {
			m_diffCount->setText(QStringLiteral("共 %1 处不同 · %2/%1")
				.arg(count).arg(m_hunkIndex + 1));
		}
	}
	if (m_prevDiff)
		m_prevDiff->setEnabled(count > 0);
	if (m_nextDiff)
		m_nextDiff->setEnabled(count > 0);
}

void CompareView::toggleMaximized() {
	// 被嵌进别的容器时不是顶层窗口，没有「最大化」可言。
	if (!isWindow())
		return;
	if (isMaximized())
		showNormal();
	else
		showMaximized();
	updateMaximizeButton();
}

void CompareView::updateMaximizeButton() {
	if (!m_maximize)
		return;
	const bool maximized = isMaximized();
	m_maximize->setText(maximized ? QStringLiteral("还原") : QStringLiteral("最大化"));
	m_maximize->setToolTip(maximized
		? QStringLiteral("恢复窗口原来的大小")
		: QStringLiteral("窗口占满屏幕；再点一次还原"));
}

void CompareView::changeEvent(QEvent *event) {
	QDialog::changeEvent(event);
	if (event->type() == QEvent::WindowStateChange)
		updateMaximizeButton();
}

void CompareView::gotoHunk(int direction) {
	if (m_navHunks.isEmpty())
		return;
	const int count = m_navHunks.size();
	if (m_hunkIndex < 0)
		m_hunkIndex = direction < 0 ? count - 1 : 0;
	else
		m_hunkIndex = (m_hunkIndex + direction + count) % count;
	const analysis::DiffHunk &hunk = m_hunks.at(m_navHunks.at(m_hunkIndex));
	if (unifiedActive()) {
		// 单页合并视图只有一个编辑器：直接滚到该差异块在合并文档里的行。
		const int row = std::max(0, m_unifiedHunkRow.value(m_navHunks.at(m_hunkIndex), 0) - 2);
		m_unified->send(SCI_SETFIRSTVISIBLELINE, row);
		updateHunkNavigation();
		return;
	}
	m_syncing = true;
	const int leftTarget = std::max(0, hunk.leftStart - 2);
	const int rightTarget = std::max(0, hunk.rightStart - 2);
	m_left->send(SCI_SETFIRSTVISIBLELINE, leftTarget);
	m_right->send(SCI_SETFIRSTVISIBLELINE, rightTarget);
	m_syncing = false;
	updateHunkNavigation();
	updateDiffGutter();
}

int CompareView::lineHeight(EditorView *editor, int line) const {
	if (!editor)
		return 1;
	const int height = static_cast<int>(editor->send(SCI_TEXTHEIGHT,
		static_cast<uptr_t>(std::max(0, line))));
	return std::max(1, height);
}

int CompareView::lineTopInGutter(EditorView *editor, int line, QWidget *gutter) const {
	if (!editor || !gutter || !m_splitter)
		return 0;
	const int bounded = std::clamp(line, 0, std::max(0, editor->lineCount() - 1));
	const int position = static_cast<int>(editor->send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(bounded)));
	const int y = static_cast<int>(editor->send(SCI_POINTYFROMPOSITION, 0,
		static_cast<sptr_t>(position)));
	// 手柄不是编辑器的祖先，mapTo 会一路上溯到空指针；统一映射到两者的公共祖先分割器。
	const QPoint textTop = editor->viewport()->mapTo(m_splitter, QPoint(0, y));
	const QPoint gutterTop = gutter->mapTo(m_splitter, QPoint(0, 0));
	return textTop.y() - gutterTop.y();
}

void CompareView::paintDiffConnectors(QPainter &painter, QWidget *gutter) const {
	if (!gutter)
		return;
	painter.fillRect(gutter->rect(), themeById(m_settings.theme).editor.background);
	if (!m_splitter || m_hunks.isEmpty() || !m_left || !m_right)
		return;
	if (unifiedActive())
		return; // 单页合并视图没有第二个页面可连接
	if (m_splitter->orientation() != Qt::Horizontal)
		return; // 上下分栏时连接带会横穿文本，保留行底色与导航即可
	painter.save();
	painter.setRenderHint(QPainter::Antialiasing, true);
	const QRectF area = gutter->rect();
	// 行高全文档一致（对比视图不换行、折叠栏已收成 0）；取一次并做视口裁剪，
	// 避免每个 hunk 每次重画都发 4 次 Scintilla 查询。
	const int leftFirst = static_cast<int>(m_left->send(SCI_GETFIRSTVISIBLELINE));
	const int rightFirst = static_cast<int>(m_right->send(SCI_GETFIRSTVISIBLELINE));
	const int leftOnScreen = static_cast<int>(m_left->send(SCI_LINESONSCREEN));
	const int rightOnScreen = static_cast<int>(m_right->send(SCI_LINESONSCREEN));
	const qreal leftRowHeight = lineHeight(m_left, leftFirst);
	const qreal rightRowHeight = lineHeight(m_right, rightFirst);
	for (const analysis::DiffHunk &hunk : m_hunks) {
		if (hunk.ignored)
			continue; // 被「注释」选项放过的块不画连接带
		const int leftRows = std::max(1, hunk.leftCount);
		const int rightRows = std::max(1, hunk.rightCount);
		const bool leftVisible = hunk.leftStart + leftRows - 1 >= leftFirst
			&& hunk.leftStart <= leftFirst + leftOnScreen + 1;
		const bool rightVisible = hunk.rightStart + rightRows - 1 >= rightFirst
			&& hunk.rightStart <= rightFirst + rightOnScreen + 1;
		if (!leftVisible && !rightVisible)
			continue;
		const int leftLine = std::clamp(hunk.leftStart,
			0, std::max(0, m_left->lineCount() - 1));
		const int rightLine = std::clamp(hunk.rightStart,
			0, std::max(0, m_right->lineCount() - 1));
		const qreal leftTop = lineTopInGutter(m_left, leftLine, gutter);
		const qreal leftBottom = leftTop + leftRows * leftRowHeight;
		const qreal rightTop = lineTopInGutter(m_right, rightLine, gutter);
		const qreal rightBottom = rightTop + rightRows * rightRowHeight;
		QPolygonF polygon;
		polygon << QPointF(area.left(), leftTop)
			<< QPointF(area.right() + 1, rightTop)
			<< QPointF(area.right() + 1, rightBottom)
			<< QPointF(area.left(), leftBottom);
		QColor leftHunk(themeById(m_settings.theme).editor.background.lightness() < 128
			? QColor(0xd0, 0x72, 0x64) : QColor(0xb8, 0x44, 0x35));
		QColor rightHunk(themeById(m_settings.theme).editor.background.lightness() < 128
			? QColor(0x73, 0xa8, 0x70) : QColor(0x4f, 0x8a, 0x50));
		QLinearGradient fill(area.left(), 0, area.right(), 0);
		QColor leftFill = leftHunk;
		leftFill.setAlpha(62);
		QColor rightFill = rightHunk;
		rightFill.setAlpha(62);
		fill.setColorAt(0.0, leftFill);
		fill.setColorAt(1.0, rightFill);
		QColor border = leftHunk;
		border.setAlpha(185);
		painter.setBrush(fill);
		painter.setPen(QPen(border, 1.0));
		painter.drawPolygon(polygon);
		// E：连接带中央用实色红/绿双条，作为整段 hunk 的定位锚点。
		const qreal center = area.center().x();
		const qreal leftBar = std::max(area.left() + 2.0, center - 7.0);
		const qreal rightBar = std::min(area.right() - 7.0, center + 2.0);
		QColor leftSolid = leftHunk;
		QColor rightSolid = rightHunk;
		leftSolid.setAlpha(255);
		rightSolid.setAlpha(255);
		painter.fillRect(QRectF(leftBar, leftTop, 5.0, std::max(2.0, leftBottom - leftTop)),
			leftSolid);
		painter.fillRect(QRectF(rightBar, rightTop, 5.0, std::max(2.0, rightBottom - rightTop)),
			rightSolid);
	}
	painter.restore();
}

void CompareView::updateDiffGutter() {
	if (!m_splitter)
		return;
	// 只重画连接带手柄本身；分割器父部件没有可见背景，不必跟着整块重绘。
	for (QSplitterHandle *handle : m_splitter->findChildren<QSplitterHandle *>())
		handle->update();
}

int CompareView::mapLineToOtherSide(int line, bool fromLeft) const {
	// hunk 之外的未变更行严格 1:1，只用累计偏移平移；hunk 内部两侧行数
	// 可能不等，按相对位置取比例落点，保证滚动连续且单调。
	int low = 0;
	int high = m_hunks.size() - 1;
	int found = -1;
	while (low <= high) {
		const int middle = (low + high) / 2;
		const int start = fromLeft ? m_hunks.at(middle).leftStart
			: m_hunks.at(middle).rightStart;
		if (start <= line) {
			found = middle;
			low = middle + 1;
		} else {
			high = middle - 1;
		}
	}
	if (found < 0)
		return line;
	const analysis::DiffHunk &hunk = m_hunks.at(found);
	const int sourceStart = fromLeft ? hunk.leftStart : hunk.rightStart;
	const int sourceCount = fromLeft ? hunk.leftCount : hunk.rightCount;
	const int targetStart = fromLeft ? hunk.rightStart : hunk.leftStart;
	const int targetCount = fromLeft ? hunk.rightCount : hunk.leftCount;
	if (line < sourceStart + sourceCount) {
		// hunk 内：目标侧为空（纯插入/删除）时统一落到 hunk 起点。
		if (targetCount <= 0)
			return targetStart;
		const int offset = line - sourceStart;
		return targetStart
			+ std::min(targetCount - 1, offset * targetCount / sourceCount);
	}
	return line + (targetStart + targetCount) - (sourceStart + sourceCount);
}

void CompareView::syncScroll(EditorView *from, EditorView *to) {
	if (unifiedActive() || !m_syncScroll->isChecked() || m_syncing)
		return;
	m_syncing = true;
	const int line = static_cast<int>(from->send(SCI_GETFIRSTVISIBLELINE));
	to->send(SCI_SETFIRSTVISIBLELINE, mapLineToOtherSide(line, from == m_left));
	m_syncing = false;
}

void CompareView::syncHorizontal(EditorView *from, EditorView *to) {
	if (unifiedActive() || !m_syncHorizontal->isChecked() || m_syncing)
		return;
	m_syncing = true;
	const int offset = static_cast<int>(from->send(SCI_GETXOFFSET));
	to->send(SCI_SETXOFFSET, offset);
	m_syncing = false;
}

void CompareView::setOrientation(int index) {
	if (!m_splitter)
		return;
	// 单页（合并）：同一页里用 -/+ 行显示差异；双栏的同步滚动/横向同步不再有意义。
	const bool unified = index == 2;
	if (unified) {
		ensureUnifiedPanel();
		if (m_leftPanel)
			m_leftPanel->hide();
		if (m_rightPanel)
			m_rightPanel->hide();
		if (m_unifiedPanel)
			m_unifiedPanel->show();
		if (m_syncScroll) {
			m_syncScroll->setEnabled(false);
			m_syncScroll->setToolTip(QStringLiteral("单页模式下只有一个页面，无需同步滚动"));
		}
		if (m_syncHorizontal) {
			m_syncHorizontal->setEnabled(false);
			m_syncHorizontal->setToolTip(QStringLiteral("单页模式下只有一个页面，无需横向同步"));
		}
		if (m_unified)
			m_unified->setFocus();
		// 合并文本、页边距与标记都由 diff 结果派生，立即重建一次。
		markDifferences();
		// 子部件顺序是 左栏、右栏、单页；把全部空间明确给第三页（前两页隐藏，尺寸归 0）。
		const int extent = m_splitter->orientation() == Qt::Horizontal
			? m_splitter->width() : m_splitter->height();
		m_splitter->setSizes({0, 0, std::max(1, extent)});
		updateDiffGutter();
		return;
	}
	if (m_syncScroll) {
		m_syncScroll->setEnabled(true);
		m_syncScroll->setToolTip(QStringLiteral(
			"开启后按差异块对齐两侧的首个可见行：无插入/删除的区域始终显示同一段内容"
			"（不是把原始行号原样抄给另一侧）"));
	}
	if (m_syncHorizontal) {
		m_syncHorizontal->setEnabled(true);
		m_syncHorizontal->setToolTip(QStringLiteral(
			"开启后两侧保持相同的水平滚动位置，长行代码可以逐列对照；"
			"两侧行宽不同时以内容允许的最大偏移为准"));
	}
	if (m_unifiedPanel)
		m_unifiedPanel->hide();
	if (m_leftPanel)
		m_leftPanel->show();
	if (m_rightPanel)
		m_rightPanel->show();
	m_splitter->setOrientation(index == 0 ? Qt::Horizontal : Qt::Vertical);
	const int extent = m_splitter->orientation() == Qt::Horizontal
		? m_splitter->width() : m_splitter->height();
	const int half = std::max(1, extent / 2);
	m_splitter->setSizes({half, half, 0});
	updateDiffGutter();
}

} // namespace svedit
