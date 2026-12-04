#include "app/CompareView.h"

#include "analysis/LineDiff.h"
#include "app/Theme.h"
#include "doc/DocumentService.h"
#include "editor/EditorView.h"
#include "editor/Language.h"

#include <QCheckBox>
#include <QComboBox>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLinearGradient>
#include <QMessageBox>
#include <QPainter>
#include <QRegularExpression>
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
// 差异色条专用列：页边布局重排后行号占 margin 1，色条移到 margin 2
// （0=改动脉条[对比视图关闭、宽度 0]、1=行号、2=差异色条、3=折叠）。
constexpr int kDiffBarMargin = 2;
constexpr int kDiffTokenIndicator = 14;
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
	m_diffCount->setMinimumWidth(90);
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
	m_ignoreWhitespace = new QCheckBox(QStringLiteral("忽略空白"), this);
	m_ignoreWhitespace->setObjectName(QStringLiteral("compareIgnoreWhitespace"));
	m_ignoreWhitespace->setChecked(true);
	m_ignoreWhitespace->setToolTip(QStringLiteral(
		"比较时忽略空格、制表符等空白字符的差异（默认开）；关闭后缩进与行内空格的改动也计入行差异。"));
	topBar->addWidget(m_ignoreWhitespace);
	connect(m_ignoreWhitespace, &QCheckBox::toggled, this, [this](bool) { markDifferences(); });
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
	m_splitter->addWidget(leftPanel);
	m_splitter->addWidget(rightPanel);
	layout->addWidget(m_splitter, 1);

	m_summary = new QLabel(this);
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
}

void CompareView::applyEditorSettings(EditorView *editor, const QString &path) {
	if (!editor)
		return;
	editor->setTheme(themeById(m_settings.theme).editor);
	editor->setFontFamily(m_settings.fontFamily);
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
	markDifferences();
	m_left->send(SCI_SETFIRSTVISIBLELINE, 0);
	m_right->send(SCI_SETFIRSTVISIBLELINE, 0);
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
	markDifferences();
	m_left->send(SCI_SETFIRSTVISIBLELINE, 0);
	m_right->send(SCI_SETFIRSTVISIBLELINE, 0);
	m_left->setFocus();
}

void CompareView::markDifferences() {
	const int leftMarker = kDiffLeftMarker;
	const int rightMarker = kDiffRightMarker;
	for (EditorView *editor : {m_left, m_right}) {
		for (int marker : {leftMarker, rightMarker, kDiffLeftBarMarker, kDiffRightBarMarker})
			editor->send(SCI_MARKERDELETEALL, marker);
		editor->send(SCI_SETINDICATORCURRENT, kDiffTokenIndicator, 0);
		editor->send(SCI_INDICATORCLEARRANGE, 0,
			static_cast<int>(editor->send(SCI_GETTEXTLENGTH)));
	}

	const bool dark = themeById(m_settings.theme).editor.background.lightness() < 128;
	// B：整行只做很淡的底色，饱和度放到左侧边条和 token 上，避免压暗文字。
	const QColor leftColor = dark ? QColor(QStringLiteral("#8a3030"))
		: QColor(QStringLiteral("#ff9b9b"));
	const QColor rightColor = dark ? QColor(QStringLiteral("#2f6f3c"))
		: QColor(QStringLiteral("#95e6a1"));
	const QColor leftBar = dark ? QColor(QStringLiteral("#c05a4e"))
		: QColor(QStringLiteral("#b84435"));
	const QColor rightBar = dark ? QColor(QStringLiteral("#6f9f63"))
		: QColor(QStringLiteral("#4f8a50"));
	const int lineAlpha = dark ? 60 : 60;
	for (EditorView *editor : {m_left, m_right}) {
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
				| (1u << kDiffLeftBarMarker) | (1u << kDiffRightBarMarker));
		editor->send(SCI_SETMARGINSENSITIVEN, kDiffBarMargin, 0);
		for (int marker : {kDiffLeftBarMarker, kDiffRightBarMarker}) {
			editor->send(SCI_MARKERDEFINE, marker, SC_MARK_BAR);
			editor->send(SCI_MARKERSETFORE, marker,
				colour(marker == kDiffLeftBarMarker ? leftBar : rightBar));
			editor->send(SCI_MARKERSETBACK, marker,
				colour(marker == kDiffLeftBarMarker ? leftBar : rightBar));
		}
		// D：token 级指示器使用半透明直框，并强制绘制在文字下方。
		editor->send(SCI_INDICSETSTYLE, kDiffTokenIndicator, INDIC_STRAIGHTBOX);
		editor->send(SCI_INDICSETFORE, kDiffTokenIndicator,
			colour(editor == m_left ? leftBar : rightBar));
		editor->send(SCI_INDICSETALPHA, kDiffTokenIndicator, 71);
		editor->send(SCI_INDICSETOUTLINEALPHA, kDiffTokenIndicator, 0);
		editor->send(SCI_INDICSETUNDER, kDiffTokenIndicator, 1);
		editor->send(SCI_SETINDICATORCURRENT, kDiffTokenIndicator, 0);
	}

	analysis::DiffOptions diffOptions;
	diffOptions.ignoreWhitespace = m_ignoreWhitespace && m_ignoreWhitespace->isChecked();
	const analysis::LineDiffResult result = analysis::diffLines(
		m_left->documentText(), m_right->documentText(), diffOptions);
	for (int line = 0; line < result.left.size(); ++line) {
		if (result.left.at(line) != analysis::DiffLineKind::Unchanged) {
			m_left->send(SCI_MARKERADD, line, leftMarker);
			m_left->send(SCI_MARKERADD, line, kDiffLeftBarMarker);
		}
	}
	for (int line = 0; line < result.right.size(); ++line) {
		if (result.right.at(line) != analysis::DiffLineKind::Unchanged) {
			m_right->send(SCI_MARKERADD, line, rightMarker);
			m_right->send(SCI_MARKERADD, line, kDiffRightBarMarker);
		}
	}
	m_hunks.clear();
	m_hunkIndex = -1;
	int leftLine = 0;
	int rightLine = 0;
	while (leftLine < result.left.size() || rightLine < result.right.size()) {
		const bool leftDiff = leftLine < result.left.size()
			&& result.left.at(leftLine) != analysis::DiffLineKind::Unchanged;
		const bool rightDiff = rightLine < result.right.size()
			&& result.right.at(rightLine) != analysis::DiffLineKind::Unchanged;
		if (!leftDiff && !rightDiff) {
			++leftLine;
			++rightLine;
			continue;
		}
		DiffHunk hunk;
		hunk.leftStart = leftLine;
		hunk.rightStart = rightLine;
		while (leftLine < result.left.size() || rightLine < result.right.size()) {
			const bool leftChanged = leftLine < result.left.size()
				&& result.left.at(leftLine) != analysis::DiffLineKind::Unchanged;
			const bool rightChanged = rightLine < result.right.size()
				&& result.right.at(rightLine) != analysis::DiffLineKind::Unchanged;
			if (!leftChanged && !rightChanged)
				break;
			if (leftChanged) {
				++leftLine;
				++hunk.leftCount;
			}
			if (rightChanged) {
				++rightLine;
				++hunk.rightCount;
			}
		}
		m_hunks.append(hunk);
	}
	m_hunkIndex = -1;
	markChangedTokens(result);
	updateHunkNavigation();
	updateDiffGutter();

	const bool ignoreWhitespace = diffOptions.ignoreWhitespace;
	if (result.leftOnly == 0 && result.rightOnly == 0) {
		m_summary->setText(QStringLiteral("%1 未发现行级差异")
			.arg(statusIconHtml(SemanticTier::Success)));
		m_summary->setToolTip(ignoreWhitespace
			? QStringLiteral("两侧文本按行一致（已忽略空白字符；可在工具栏取消“忽略空白”）。")
			: QStringLiteral("两侧文本按行完全一致。"));
	} else {
		QString text = QStringLiteral("%1 差异：左侧 %2 行，右侧 %3 行")
			.arg(statusIconHtml(SemanticTier::Warning))
			.arg(result.leftOnly).arg(result.rightOnly);
		if (result.limited)
			text += QStringLiteral("（文件较大，仅按同位置比较）");
		m_summary->setText(text);
		m_summary->setToolTip(QStringLiteral(
			"红色标记：左侧独有的行；绿色标记：右侧独有的行。\n"
			"使用最长公共子序列做行级比较，不改变文件内容。")
			+ (ignoreWhitespace
				? QStringLiteral("\n已忽略空白字符差异（可在工具栏取消“忽略空白”）。")
				: QString()));
	}
}

void CompareView::markTokenRange(EditorView *editor, int byteStart, int byteLength) {
	if (!editor || byteLength <= 0)
		return;
	editor->send(SCI_SETINDICATORCURRENT, kDiffTokenIndicator, 0);
	editor->send(SCI_INDICATORFILLRANGE, static_cast<uptr_t>(byteStart), byteLength);
}

void CompareView::markChangedTokens(const analysis::LineDiffResult &result) {
	Q_UNUSED(result);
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

	for (const DiffHunk &hunk : m_hunks) {
		const int pairs = std::min(hunk.leftCount, hunk.rightCount);
		for (int i = 0; i < pairs; ++i)
			markPair(m_left, m_right, leftLines, rightLines,
				hunk.leftStart + i, hunk.rightStart + i);
		for (int i = pairs; i < hunk.leftCount; ++i)
			markLineTokens(m_left, leftLines, hunk.leftStart + i);
		for (int i = pairs; i < hunk.rightCount; ++i)
			markLineTokens(m_right, rightLines, hunk.rightStart + i);
	}
}

void CompareView::updateHunkNavigation() {
	if (m_diffCount) {
		if (m_hunks.isEmpty()) {
			m_diffCount->setText(QStringLiteral("共 0 处不同"));
		} else if (m_hunkIndex < 0) {
			m_diffCount->setText(QStringLiteral("共 %1 处不同").arg(m_hunks.size()));
		} else {
			m_diffCount->setText(QStringLiteral("共 %1 处不同 · %2/%1")
				.arg(m_hunks.size()).arg(m_hunkIndex + 1));
		}
	}
	if (m_prevDiff)
		m_prevDiff->setEnabled(!m_hunks.isEmpty());
	if (m_nextDiff)
		m_nextDiff->setEnabled(!m_hunks.isEmpty());
}

void CompareView::gotoHunk(int direction) {
	if (m_hunks.isEmpty())
		return;
	const int count = m_hunks.size();
	if (m_hunkIndex < 0)
		m_hunkIndex = direction < 0 ? count - 1 : 0;
	else
		m_hunkIndex = (m_hunkIndex + direction + count) % count;
	const DiffHunk &hunk = m_hunks.at(m_hunkIndex);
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
	for (const DiffHunk &hunk : m_hunks) {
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
	const DiffHunk &hunk = m_hunks.at(found);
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
	if (!m_syncScroll->isChecked() || m_syncing)
		return;
	m_syncing = true;
	const int line = static_cast<int>(from->send(SCI_GETFIRSTVISIBLELINE));
	to->send(SCI_SETFIRSTVISIBLELINE, mapLineToOtherSide(line, from == m_left));
	m_syncing = false;
}

void CompareView::syncHorizontal(EditorView *from, EditorView *to) {
	if (!m_syncHorizontal->isChecked() || m_syncing)
		return;
	m_syncing = true;
	const int offset = static_cast<int>(from->send(SCI_GETXOFFSET));
	to->send(SCI_SETXOFFSET, offset);
	m_syncing = false;
}

void CompareView::setOrientation(int index) {
	if (!m_splitter)
		return;
	m_splitter->setOrientation(index == 0 ? Qt::Horizontal : Qt::Vertical);
	const int extent = m_splitter->orientation() == Qt::Horizontal
		? m_splitter->width() : m_splitter->height();
	const int half = std::max(1, extent / 2);
	m_splitter->setSizes({half, half});
	updateDiffGutter();
}

} // namespace svedit
