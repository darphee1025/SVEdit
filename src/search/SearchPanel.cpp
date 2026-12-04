#include "search/SearchPanel.h"

#include "app/Theme.h"

#include <QApplication>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QEvent>
#include <QFileDialog>
#include <QFontMetrics>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace svedit {

namespace {

void styleCompactButton(QToolButton *button) {
	stylePanelHeaderButton(button);
}

constexpr int kMaxHistoryEntryChars = 48;
constexpr int kHistoryLimit = 20;

QPushButton *makePageButton(const QString &text, const QString &objectName, QWidget *parent) {
	auto *button = new QPushButton(text, parent);
	button->setObjectName(objectName);
	button->setMinimumWidth(0);
	button->setMinimumHeight(30);
	button->setAutoDefault(false);
	return button;
}

/// 输入框右端的历史下拉小箭头：用当前文字色画一个三角形，主题切换后由 applyButtonPalette 重建。
QIcon historyArrowIcon() {
	const QColor color = QApplication::palette().color(QPalette::Text);
	QPixmap pixmap(14, 14);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(Qt::NoPen);
	painter.setBrush(color);
	QPolygonF triangle;
	triangle << QPointF(3.2, 5.2) << QPointF(10.8, 5.2) << QPointF(7.0, 10.0);
	painter.drawPolygon(triangle);
	return QIcon(pixmap);
}

QIcon markIcon(const QColor &color) {
	QPixmap pixmap(14, 14);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(color.darker(130));
	painter.setBrush(color);
	painter.drawRoundedRect(1, 1, 11, 11, 2, 2);
	return QIcon(pixmap);
}

QColor markColorAt(int index) {
	static const QColor colors[]{
		QColor(0xE5, 0x39, 0x35), QColor(0xF5, 0x9E, 0x0B),
		QColor(0x43, 0xA0, 0x47), QColor(0x1E, 0x88, 0xE5),
		QColor(0x8E, 0x24, 0xAA)
	};
	return colors[qBound(0, index, 4)];
}

struct RegexHelpRow {
	QString symbol;
	QString description;
	QString example;
};

const QVector<RegexHelpRow> &escapeHelpRows() {
	static const QVector<RegexHelpRow> rows{
		{QStringLiteral("\\n"), QStringLiteral("换行符"), QStringLiteral("foo\\nbar")},
		{QStringLiteral("\\r"), QStringLiteral("回车符"), QStringLiteral("foo\\rbar")},
		{QStringLiteral("\\t"), QStringLiteral("制表符（Tab）"), QStringLiteral("a\\tb")},
		{QStringLiteral("\\0"), QStringLiteral("NUL 字符（不可见）"), QStringLiteral("\\0")},
		{QStringLiteral("\\xNN"), QStringLiteral("两位十六进制字符；\\x41 即 A"), QStringLiteral("\\x41")},
		{QStringLiteral("\\\\"), QStringLiteral("字面反斜杠"), QStringLiteral("\\\\")}
	};
	return rows;
}

const QVector<RegexHelpRow> &regexHelpRows() {
	static const QVector<RegexHelpRow> rows{
		{QStringLiteral("."), QStringLiteral("任意一个字符（不含换行）"), QStringLiteral("a.c")},
		{QStringLiteral(".*"), QStringLiteral("任意长度的任意字符"), QStringLiteral("module.*endmodule")},
		{QStringLiteral("\\d"), QStringLiteral("一个数字"), QStringLiteral("\\d+")},
		{QStringLiteral("\\w"), QStringLiteral("字母、数字或下划线"), QStringLiteral("\\w+")},
		{QStringLiteral("\\s"), QStringLiteral("空白字符（空格/Tab）"), QStringLiteral("a\\s+b")},
		{QStringLiteral("^"), QStringLiteral("行首"), QStringLiteral("^module")},
		{QStringLiteral("$"), QStringLiteral("行尾"), QStringLiteral("endmodule$")},
		{QStringLiteral("\\b"), QStringLiteral("单词边界"), QStringLiteral("\\bclk\\b")},
		{QStringLiteral("[abc]"), QStringLiteral("方括号中的任一字符"), QStringLiteral("[abc]")},
		{QStringLiteral("[^abc]"), QStringLiteral("不在方括号中的字符"), QStringLiteral("[^abc]")},
		{QStringLiteral("[a-z]"), QStringLiteral("字符范围"), QStringLiteral("[a-zA-Z_]")},
		{QStringLiteral("(abc)"), QStringLiteral("捕获分组，可在替换中用 $1 引用"), QStringLiteral("(\\w+)")},
		{QStringLiteral("(?:abc)"), QStringLiteral("非捕获分组"), QStringLiteral("(?:foo|bar)")},
		{QStringLiteral("a|b"), QStringLiteral("匹配 a 或 b"), QStringLiteral("foo|bar")},
		{QStringLiteral("a?"), QStringLiteral("零次或一次"), QStringLiteral("colou?r")},
		{QStringLiteral("a*"), QStringLiteral("零次或多次"), QStringLiteral("a*")},
		{QStringLiteral("a+"), QStringLiteral("一次或多次"), QStringLiteral("a+")},
		{QStringLiteral("a{n,m}"), QStringLiteral("重复 n 到 m 次"), QStringLiteral("\\d{1,4}")},
		{QStringLiteral("\\."), QStringLiteral("转义特殊字符（匹配字面点号）"), QStringLiteral("\\.")},
		{QStringLiteral("(?i)"), QStringLiteral("忽略大小写"), QStringLiteral("(?i)module")},
		{QStringLiteral("$1"), QStringLiteral("替换内容中引用第 1 个捕获组"), QStringLiteral("$2 -> $1")}
	};
	return rows;
}

} // namespace

SearchPanel::SearchPanel(QWidget *parent)
	: QWidget(parent) {
	setObjectName(QStringLiteral("searchPanel"));
	buildUi();
}

void SearchPanel::buildUi() {
	m_tabs = new QTabWidget(this);
	m_tabs->setObjectName(QStringLiteral("searchTabs"));
	m_tabs->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Maximum);
	m_tabs->setStyleSheet(QStringLiteral(
		"QTabWidget::pane { background: transparent; border: none; }"));
	m_tabs->addTab(createFindPage(), QStringLiteral("查找"));
	m_tabs->addTab(createReplacePage(), QStringLiteral("替换"));
	m_tabs->addTab(createFilesPage(), QStringLiteral("目录中查找"));
	m_tabs->addTab(createProjectPage(), QStringLiteral("项目中查找"));
	m_tabs->addTab(createMarkPage(), QStringLiteral("标记"));
	m_tabs->setTabEnabled(static_cast<int>(ProjectPage), false);
	m_tabs->setTabToolTip(static_cast<int>(ProjectPage),
		QStringLiteral("需要先打开 .svedit-project 或 .f"));

	m_results = new QTreeWidget(this);
	m_results->setObjectName(QStringLiteral("searchResults"));
	m_results->setColumnCount(4);
	m_results->setHeaderLabels({ QStringLiteral("文件"), QStringLiteral("行"),
		QStringLiteral("列"), QStringLiteral("内容") });
	m_results->setRootIsDecorated(false);
	m_results->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_results->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	// 行/列/内容都可手动拖：拖某条分隔条只改它两侧相邻列，远端列宽保持不变。
	// 不用 Stretch（那会让拖行/列时间接挤动内容列）；窗口缩放的剩余宽度由
	// fillContentColumn() 只补进内容列。文件列仍按内容自适应。与问题面板同一口径。
	m_results->header()->setStretchLastSection(false);
	m_results->header()->setSectionResizeMode(1, QHeaderView::Interactive);
	m_results->header()->setSectionResizeMode(2, QHeaderView::Interactive);
	m_results->header()->setSectionResizeMode(3, QHeaderView::Interactive);
	m_results->header()->resizeSection(1, 56);
	m_results->header()->resizeSection(2, 56);
	m_results->header()->resizeSection(3, 420);
	m_results->installEventFilter(this);
	m_results->setMinimumHeight(80);
	m_results->hide();
	connect(m_results, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
		if (!item)
			return;
		SearchMatch match;
		match.filePath = item->data(0, Qt::UserRole).toString();
		match.line = item->data(1, Qt::UserRole).toInt();
		match.column = item->data(2, Qt::UserRole).toInt();
		match.length = item->data(3, Qt::UserRole).toInt();
		emit openMatchRequested(match);
	});

	m_status = new QLabel(QString(), this);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_cancel = new CompactToolButton(this);
	m_cancel->setObjectName(QStringLiteral("searchCancelButton"));
	m_cancel->setText(QStringLiteral("取消"));
	m_cancel->setToolTip(QStringLiteral("停止正在进行的搜索"));
	styleCompactButton(m_cancel);
	m_cancel->setEnabled(false);
	m_cancel->setVisible(false);
	connect(m_cancel, &QToolButton::clicked, this, &SearchPanel::cancelRequested);

	m_close = new QPushButton(QStringLiteral("关闭"), this);
	m_close->setObjectName(QStringLiteral("searchCloseButton"));
	m_close->setAutoDefault(false);
	connect(m_close, &QPushButton::clicked, this, &SearchPanel::closeRequested);

	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(6);
	bottom->addWidget(m_status, 1);
	bottom->addWidget(m_cancel);
	bottom->addWidget(m_close);

	// 三列：查找模式 / 规则 / 范围；动作按钮右对齐成一列。
	auto makeActionPage = [](const QVector<QPushButton *> &buttons) {
		auto *page = new QWidget;
		auto *layout = new QVBoxLayout(page);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(6);
		for (QPushButton *button : buttons)
			layout->addWidget(button, 0, Qt::AlignRight);
		layout->addStretch(1);
		return page;
	};
	m_actionStack = new QStackedWidget(this);
	m_actionStack->setObjectName(QStringLiteral("searchActionStack"));
	m_actionStack->addWidget(makeActionPage({ m_count, m_findAll }));
	m_actionStack->addWidget(makeActionPage({ m_replaceAll }));
	m_actionStack->addWidget(makeActionPage({ m_searchProject }));
	m_actionStack->addWidget(makeActionPage({ m_searchWholeProject }));
	m_actionStack->addWidget(makeActionPage({ m_markAll, m_markClear, m_markCopy }));
	m_actionStack->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Maximum);

	auto *optionsRow = new QWidget(this);
	optionsRow->setObjectName(QStringLiteral("searchOptionsRow"));
	m_optionsRow = optionsRow;
	auto *optionsRowLayout = new QHBoxLayout(optionsRow);
	optionsRowLayout->setContentsMargins(0, 0, 0, 0);
	optionsRowLayout->setSpacing(6);
	m_rulesArea = createRulesArea();
	m_scopeArea = createScopeArea();
	// 三列之间的余量均分，避免在范围列与动作列之间堆出一块死空白。
	optionsRowLayout->addWidget(createModeArea(), 0, Qt::AlignTop);
	optionsRowLayout->addStretch(1);
	optionsRowLayout->addWidget(m_rulesArea, 0, Qt::AlignTop);
	optionsRowLayout->addStretch(1);
	optionsRowLayout->addWidget(m_scopeArea, 0, Qt::AlignTop);
	optionsRowLayout->addSpacing(2);
	optionsRowLayout->addWidget(m_actionStack, 0, Qt::AlignTop);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(6);
	layout->addWidget(m_tabs);
	layout->addWidget(optionsRow);
	layout->addWidget(m_results, 1);
	layout->addLayout(bottom);

	connect(m_tabs, &QTabWidget::currentChanged, this, [this](int) {
		const int page = m_tabs->currentIndex();
		if (page == MarkPage) {
			// 标记只作用于当前编辑器；暂时收起“打开文档”，返回查找/替换时恢复。
			if (m_scopeOpenDocs->isChecked()) {
				m_restoreOpenDocsScope = true;
				m_scopeCurrent->setChecked(true);
			}
		} else if (page == FindPage || page == ReplacePage) {
			if (m_restoreOpenDocsScope && m_scopeCurrent->isChecked())
				m_scopeOpenDocs->setChecked(true);
			m_restoreOpenDocsScope = false;
		}
		updateTabUi();
	});

	applyButtonPalette();
	updateTabUi();
}

void SearchPanel::applyButtonPalette() {
	const QPalette current = palette();
	const QString style = QStringLiteral(
		"QPushButton { background-color: %1; color: %2;"
		" border: 1px solid %3; border-radius: 3px; padding: 4px 8px; }"
		"QPushButton:hover { background-color: %4; }"
		"QPushButton:pressed { background-color: %3; }"
		"QPushButton:disabled { color: %3; }")
		.arg(current.color(QPalette::Base).name(),
			current.color(QPalette::Text).name(),
			current.color(QPalette::Mid).name(),
			current.color(QPalette::Midlight).name());
	for (QPushButton *button : findChildren<QPushButton *>())
		button->setStyleSheet(style);
	updateActionColumnWidth();
}

void SearchPanel::changeEvent(QEvent *event) {
	QWidget::changeEvent(event);
	if (event->type() == QEvent::PaletteChange)
		applyButtonPalette();
}

QWidget *SearchPanel::createFindPage() {
	auto *page = new QWidget(this);
	auto *grid = new QGridLayout(page);
	grid->setContentsMargins(10, 12, 0, 12);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(8);
	m_find = addFindField(page, QStringLiteral("searchFindEdit"));
	grid->addWidget(new QLabel(QStringLiteral("查找内容:"), page), 0, 0);
	grid->addWidget(m_find, 0, 1);

	m_findButton = makePageButton(QStringLiteral("向下"), QStringLiteral("searchFindButton"), page);
	m_findButton->setMinimumWidth(0);
	m_findButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
	m_findButton->setToolTip(QStringLiteral("从光标位置向下查找（Enter / F5）"));
	m_findPrevButton = makePageButton(QStringLiteral("向上"),
		QStringLiteral("searchFindPrevButton"), page);
	m_findPrevButton->setMinimumWidth(0);
	m_findPrevButton->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
	m_findPrevButton->setToolTip(QStringLiteral("从光标位置向上查找（Shift+F5）"));
	grid->addWidget(m_findButton, 0, 2, Qt::AlignRight | Qt::AlignVCenter);
	grid->addWidget(m_findPrevButton, 0, 3, Qt::AlignRight | Qt::AlignVCenter);
	m_count = makePageButton(QStringLiteral("计数"), QStringLiteral("searchCountButton"), page);
	m_count->setMinimumWidth(0);
	m_count->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
	m_count->setToolTip(QStringLiteral("统计所选范围内的命中数"));
	m_findAll = makePageButton(QStringLiteral("全部"),
		QStringLiteral("searchFindAllButton"), page);
	m_findAll->setToolTip(QStringLiteral("按所选范围列出全部命中"));
	grid->setColumnStretch(1, 1);

	connect(m_findButton, &QPushButton::clicked, this, &SearchPanel::emitFindNext);
	connect(m_findPrevButton, &QPushButton::clicked, this, &SearchPanel::emitFindPrev);
	connect(m_count, &QPushButton::clicked, this, [this] {
		rememberHistory(searchText(), true);
		emit countRequested(options());
	});
	connect(m_findAll, &QPushButton::clicked, this, [this] {
		rememberHistory(searchText(), true);
		if (openDocumentsScope())
			emit openDocumentsSearchRequested(options());
		else
			emit findAllInFileRequested(options());
	});
	return page;
}

QWidget *SearchPanel::createReplacePage() {
	auto *page = new QWidget(this);
	auto *grid = new QGridLayout(page);
	grid->setContentsMargins(10, 12, 10, 12);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(8);
	m_findReplace = addFindField(page, QStringLiteral("searchFindReplaceEdit"));
	m_replace = new TextInputEdit(page);
	m_replace->setObjectName(QStringLiteral("searchReplaceEdit"));
	m_replace->setClearButtonEnabled(true);
	installHistoryPopup(m_replace, false);

	grid->addWidget(new QLabel(QStringLiteral("查找内容:"), page), 0, 0);
	grid->addWidget(m_findReplace, 0, 1);
	grid->addWidget(new QLabel(QStringLiteral("替换为:"), page), 1, 0);
	grid->addWidget(m_replace, 1, 1);

	auto *find = makePageButton(QStringLiteral("向下"), QStringLiteral("searchReplaceFindButton"), page);
	find->setToolTip(QStringLiteral("从光标位置向下查找（Enter / F5）"));
	m_replaceFindPrevButton = makePageButton(QStringLiteral("向上"),
		QStringLiteral("searchReplaceFindPrevButton"), page);
	m_replaceFindPrevButton->setToolTip(QStringLiteral("从光标位置向上查找（Shift+F5）"));
	auto *replace = makePageButton(QStringLiteral("替换"), QStringLiteral("searchReplaceButton"), page);
	m_replaceAll = makePageButton(QStringLiteral("替换所有"),
		QStringLiteral("searchReplaceAllButton"), page);
	m_replaceAll->setToolTip(QStringLiteral("替换所选范围内的全部命中（打开文档范围含全部打开文档）"));
	grid->addWidget(find, 0, 2);
	grid->addWidget(m_replaceFindPrevButton, 0, 3);
	grid->addWidget(replace, 1, 2);
	grid->setColumnStretch(1, 1);

	connect(find, &QPushButton::clicked, this, &SearchPanel::emitFindNext);
	connect(m_replaceFindPrevButton, &QPushButton::clicked, this, &SearchPanel::emitFindPrev);
	connect(replace, &QPushButton::clicked, this, [this] {
		rememberHistory(searchText(), true);
		rememberHistory(replacementText(), false);
		emit replaceRequested(options(), replacementText());
	});
	connect(m_replaceAll, &QPushButton::clicked, this, [this] {
		rememberHistory(searchText(), true);
		rememberHistory(replacementText(), false);
		if (openDocumentsScope())
			emit replaceOpenDocumentsRequested(options(), replacementText());
		else
			emit replaceAllInFileRequested(options(), replacementText());
	});
	return page;
}

QWidget *SearchPanel::createFilesPage() {
	auto *page = new QWidget(this);
	auto *grid = new QGridLayout(page);
	grid->setContentsMargins(10, 12, 10, 12);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(8);
	m_findFiles = addFindField(page, QStringLiteral("searchFindFilesEdit"));
	m_fileTypes = new TextInputEdit(page);
	m_fileTypes->setObjectName(QStringLiteral("searchFileTypesEdit"));
	m_fileTypes->setPlaceholderText(QStringLiteral("例如 *.v;*.sv（留空用默认 HDL 后缀）"));
	m_fileTypes->setClearButtonEnabled(true);
	m_root = new TextInputEdit(page);
	m_root->setObjectName(QStringLiteral("searchRootEdit"));
	m_root->setPlaceholderText(QStringLiteral("工作目录"));
	m_root->setClearButtonEnabled(true);

	m_browse = new CompactToolButton(page);
	m_browse->setObjectName(QStringLiteral("searchBrowseButton"));
	m_browse->setText(QStringLiteral("…"));
	m_browse->setToolTip(QStringLiteral("选择工作目录"));
	styleCompactButton(m_browse);
	m_searchProject = makePageButton(QStringLiteral("全部查找"),
		QStringLiteral("searchProjectButton"), page);
	connect(m_browse, &QToolButton::clicked, this, &SearchPanel::browseRoot);
	connect(m_searchProject, &QPushButton::clicked, this, &SearchPanel::searchFromFiles);
	connect(m_fileTypes, &QLineEdit::returnPressed, this, &SearchPanel::searchFromFiles);
	connect(m_root, &QLineEdit::returnPressed, this, &SearchPanel::searchFromFiles);

	grid->addWidget(new QLabel(QStringLiteral("查找内容:"), page), 0, 0);
	grid->addWidget(m_findFiles, 0, 1);
	grid->addWidget(new QLabel(QStringLiteral("文件类型:"), page), 1, 0);
	grid->addWidget(m_fileTypes, 1, 1);
	grid->addWidget(new QLabel(QStringLiteral("目录:"), page), 2, 0);
	grid->addWidget(m_root, 2, 1);
	grid->addWidget(m_browse, 2, 2);
	grid->setColumnStretch(1, 1);
	return page;
}

QWidget *SearchPanel::createProjectPage() {
	auto *page = new QWidget(this);
	auto *grid = new QGridLayout(page);
	grid->setContentsMargins(10, 12, 10, 12);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(8);
	m_findProject = addFindField(page, QStringLiteral("searchFindProjectEdit"));
	m_projectFileTypes = new TextInputEdit(page);
	m_projectFileTypes->setObjectName(QStringLiteral("searchProjectFileTypesEdit"));
	m_projectFileTypes->setPlaceholderText(
		QStringLiteral("例如 *.v;*.sv（留空用默认 HDL 后缀）"));
	m_projectFileTypes->setClearButtonEnabled(true);
	if (m_fileTypes) {
		connect(m_projectFileTypes, &QLineEdit::textChanged, this, [this](const QString &text) {
			if (m_fileTypes && m_fileTypes->text() != text) {
				const QSignalBlocker blocker(m_fileTypes);
				m_fileTypes->setText(text);
			}
		});
		connect(m_fileTypes, &QLineEdit::textChanged, this, [this](const QString &text) {
			if (m_projectFileTypes && m_projectFileTypes->text() != text) {
				const QSignalBlocker blocker(m_projectFileTypes);
				m_projectFileTypes->setText(text);
			}
		});
	}

	auto *scopeLabel = new QLabel(QStringLiteral("整个项目"), page);
	scopeLabel->setObjectName(QStringLiteral("searchProjectScopeLabel"));
	scopeLabel->setToolTip(QStringLiteral(
		"项目解析出的全部文件（显式文件 + include 递归发现 + UVM 用户源码）"));
	m_includeUvmLibrary = new QCheckBox(QStringLiteral("含 UVM 库"), page);
	m_includeUvmLibrary->setObjectName(QStringLiteral("searchIncludeUvmLibrary"));
	m_includeUvmLibrary->setToolTip(QStringLiteral(
		"同时搜索 -uvm_home 下的 UVM 库源码（默认只搜项目自身文件）"));
	m_includeUvmLibrary->setVisible(false);
	m_searchWholeProject = makePageButton(QStringLiteral("全部查找"),
		QStringLiteral("searchProjectAllButton"), page);
	connect(m_searchWholeProject, &QPushButton::clicked, this, &SearchPanel::searchFromProject);
	connect(m_projectFileTypes, &QLineEdit::returnPressed, this, &SearchPanel::searchFromProject);

	grid->addWidget(new QLabel(QStringLiteral("查找内容:"), page), 0, 0);
	grid->addWidget(m_findProject, 0, 1);
	grid->addWidget(new QLabel(QStringLiteral("文件类型:"), page), 1, 0);
	grid->addWidget(m_projectFileTypes, 1, 1);
	grid->addWidget(new QLabel(QStringLiteral("范围:"), page), 2, 0);
	grid->addWidget(scopeLabel, 2, 1);
	grid->addWidget(m_includeUvmLibrary, 2, 2);
	grid->setColumnStretch(1, 1);
	return page;
}

QWidget *SearchPanel::createMarkPage() {
	auto *page = new QWidget(this);
	auto *grid = new QGridLayout(page);
	grid->setContentsMargins(10, 12, 10, 12);
	grid->setHorizontalSpacing(8);
	grid->setVerticalSpacing(8);
	m_findMark = addFindField(page, QStringLiteral("searchFindMarkEdit"));
	m_markStyle = new QComboBox(page);
	m_markStyle->setObjectName(QStringLiteral("searchMarkStyle"));
	for (int i = 0; i < 5; ++i)
		m_markStyle->addItem(markIcon(markColorAt(i)), QStringLiteral("样式 %1").arg(i + 1));

	grid->addWidget(new QLabel(QStringLiteral("查找内容:"), page), 0, 0);
	grid->addWidget(m_findMark, 0, 1);
	grid->addWidget(new QLabel(QStringLiteral("标记样式:"), page), 1, 0);
	grid->addWidget(m_markStyle, 1, 1);

	m_markAll = makePageButton(QStringLiteral("全部标记"),
		QStringLiteral("searchMarkAllButton"), page);
	m_markClear = makePageButton(QStringLiteral("清除"),
		QStringLiteral("searchMarkClearButton"), page);
	m_markCopy = makePageButton(QStringLiteral("复制标记"),
		QStringLiteral("searchMarkCopyButton"), page);
	m_markCopy->setToolTip(QStringLiteral("复制全部标记命中的文本"));
	grid->setColumnStretch(1, 1);

	connect(m_markAll, &QPushButton::clicked, this, &SearchPanel::emitMarkAll);
	connect(m_markClear, &QPushButton::clicked, this, &SearchPanel::clearMarksRequested);
	connect(m_markCopy, &QPushButton::clicked, this, &SearchPanel::copyMarkedTextRequested);
	return page;
}

QWidget *SearchPanel::createRulesArea() {
	auto *group = new QGroupBox(QStringLiteral("规则"), this);
	group->setObjectName(QStringLiteral("searchRulesGroup"));
	m_optionsLayout = new QVBoxLayout(group);
	m_optionsLayout->setContentsMargins(8, 6, 8, 6);
	m_optionsLayout->setSpacing(2);

	m_case = new QCheckBox(QStringLiteral("匹配大小写"), group);
	m_case->setObjectName(QStringLiteral("searchCase"));
	m_word = new QCheckBox(QStringLiteral("全词匹配"), group);
	m_word->setObjectName(QStringLiteral("searchWord"));
	m_loop = new QCheckBox(QStringLiteral("循环查找"), group);
	m_loop->setObjectName(QStringLiteral("searchLoop"));
	m_loop->setChecked(true);
	m_recursive = new QCheckBox(QStringLiteral("包含子目录"), group);
	m_recursive->setObjectName(QStringLiteral("searchRecursive"));
	m_recursive->setChecked(true);
	m_hidden = new QCheckBox(QStringLiteral("包含隐藏目录"), group);
	m_hidden->setObjectName(QStringLiteral("searchHidden"));
	m_markLine = new QCheckBox(QStringLiteral("标记所在行"), group);
	m_markLine->setObjectName(QStringLiteral("searchMarkLine"));
	m_clearPrevious = new QCheckBox(QStringLiteral("清除上次标记"), group);
	m_clearPrevious->setObjectName(QStringLiteral("searchClearPrevious"));

	for (QCheckBox *box : { m_case, m_word, m_loop,
		m_recursive, m_hidden, m_markLine, m_clearPrevious })
		m_optionsLayout->addWidget(box);
	return group;
}

QWidget *SearchPanel::createModeArea() {
	auto *group = new QGroupBox(QStringLiteral("查找模式"), this);
	group->setObjectName(QStringLiteral("searchModeGroup"));
	auto *layout = new QVBoxLayout(group);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(2);
	m_modeNormal = new QRadioButton(QStringLiteral("普通"), group);
	m_modeNormal->setObjectName(QStringLiteral("searchModeNormal"));
	m_modeNormal->setChecked(true);
	m_modeEscaped = new QRadioButton(QStringLiteral("扩展"), group);
	m_modeEscaped->setObjectName(QStringLiteral("searchModeExpanded"));
	m_modeRegex = new QRadioButton(QStringLiteral("正则"), group);
	m_modeRegex->setObjectName(QStringLiteral("searchModeRegex"));
	m_escapeHelp = new CompactToolButton(group);
	m_escapeHelp->setObjectName(QStringLiteral("searchEscapeHelpButton"));
	m_escapeHelp->setText(QStringLiteral("?"));
	m_escapeHelp->setToolTip(QStringLiteral("扩展符号说明（点击可插入查找框）"));
	styleCompactButton(m_escapeHelp);
	connect(m_escapeHelp, &QToolButton::clicked, this, &SearchPanel::showEscapeHelp);
	m_regexHelp = new CompactToolButton(group);
	m_regexHelp->setObjectName(QStringLiteral("searchRegexHelpButton"));
	m_regexHelp->setText(QStringLiteral("?"));
	m_regexHelp->setToolTip(QStringLiteral("正则符号说明（点击可插入查找框）"));
	styleCompactButton(m_regexHelp);
	connect(m_regexHelp, &QToolButton::clicked, this, &SearchPanel::showRegexHelp);

	layout->addWidget(m_modeNormal);
	auto *escapeRow = new QHBoxLayout;
	escapeRow->setSpacing(4);
	escapeRow->addWidget(m_modeEscaped);
	escapeRow->addWidget(m_escapeHelp);
	escapeRow->addStretch(1);
	layout->addLayout(escapeRow);
	auto *regexRow = new QHBoxLayout;
	regexRow->setSpacing(4);
	regexRow->addWidget(m_modeRegex);
	regexRow->addWidget(m_regexHelp);
	regexRow->addStretch(1);
	layout->addLayout(regexRow);
	return group;
}

QWidget *SearchPanel::createScopeArea() {
	auto *group = new QGroupBox(QStringLiteral("范围"), this);
	group->setObjectName(QStringLiteral("searchScopeGroup"));
	auto *layout = new QVBoxLayout(group);
	layout->setContentsMargins(8, 6, 8, 6);
	layout->setSpacing(2);

	m_scopeButtons = new QButtonGroup(group);
	m_scopeCurrent = new QRadioButton(QStringLiteral("当前文档"), group);
	m_scopeCurrent->setObjectName(QStringLiteral("searchScopeCurrent"));
	m_scopeCurrent->setChecked(true);
	m_scopeCurrent->setToolTip(QStringLiteral("只在当前编辑器文档中查找"));
	m_scopeOpenDocs = new QRadioButton(QStringLiteral("打开文档"), group);
	m_scopeOpenDocs->setObjectName(QStringLiteral("searchScopeOpenDocuments"));
	m_scopeOpenDocs->setToolTip(QStringLiteral(
		"在所有已保存的打开文档中查找（未命名文档不计）"));
	m_scopeSelection = new QRadioButton(QStringLiteral("选取范围"), group);
	m_scopeSelection->setObjectName(QStringLiteral("searchScopeSelection"));
	m_scopeSelection->setToolTip(QStringLiteral("只在当前编辑器的选中范围内查找"));
	m_scopeSelection->setEnabled(false);
	for (QRadioButton *button : { m_scopeCurrent, m_scopeOpenDocs, m_scopeSelection })
		m_scopeButtons->addButton(button);
	for (QRadioButton *button : { m_scopeCurrent, m_scopeOpenDocs, m_scopeSelection })
		layout->addWidget(button);
	return group;
}

TextInputEdit *SearchPanel::addFindField(QWidget *parent, const QString &objectName) {
	auto *field = new TextInputEdit(parent);
	field->setObjectName(objectName);
	field->setClearButtonEnabled(true);
	installHistoryPopup(field, true);
	m_findFields.append(field);
	connect(field, &QLineEdit::textEdited, this, [this, field](const QString &text) {
		for (TextInputEdit *other : m_findFields) {
			if (other == field)
				continue;
			QSignalBlocker blocker(other);
			other->setText(text);
		}
	});
	connect(field, &QLineEdit::returnPressed, this, [this] {
		const int page = m_tabs->currentIndex();
		if (page == FilesPage) {
			searchFromFiles();
		} else if (page == ProjectPage) {
			searchFromProject();
		} else if (page == MarkPage) {
			emitMarkAll();
		} else {
			emitFindNext();
		}
	});
	return field;
}

void SearchPanel::installHistoryPopup(TextInputEdit *field, bool findField) {
	if (!field)
		return;
	field->setWatchesWheel(true);
	QAction *arrow = field->addAction(historyArrowIcon(), QLineEdit::TrailingPosition);
	arrow->setObjectName(findField ? QStringLiteral("searchFindHistoryButton")
		: QStringLiteral("searchReplaceHistoryButton"));
	arrow->setToolTip(QStringLiteral("显示历史记录（也可在输入框上滚动鼠标滚轮）"));
	connect(arrow, &QAction::triggered, this, [this, field, findField] {
		showHistoryPopup(field, findField);
	});
	connect(field, &TextInputEdit::wheelStepped, this, [this, field, findField] {
		showHistoryPopup(field, findField);
	});
}

void SearchPanel::showHistoryPopup(TextInputEdit *field, bool findField) {
	const QStringList history = findField ? m_findHistory : m_replaceHistory;
	if (history.isEmpty()) {
		setStatus(findField ? QStringLiteral("暂无查找历史") : QStringLiteral("暂无替换历史"));
		return;
	}
	if (!m_historyMenu) {
		m_historyMenu = new QMenu(this);
		m_historyMenu->setObjectName(QStringLiteral("searchHistoryMenu"));
	}
	m_historyMenu->clear();
	for (const QString &entry : history) {
		const QString label = entry.size() > kMaxHistoryEntryChars
			? entry.left(kMaxHistoryEntryChars - 1) + QChar(0x2026)
			: entry;
		QAction *action = m_historyMenu->addAction(label);
		action->setToolTip(entry);
		connect(action, &QAction::triggered, this, [this, field, entry, findField] {
			if (findField) {
				setSearchText(entry);
			} else if (m_replace) {
				m_replace->setText(entry);
			}
			field->setFocus();
			field->end(false);
		});
	}
	m_historyMenu->addSeparator();
	QAction *clear = m_historyMenu->addAction(QStringLiteral("清空历史"));
	connect(clear, &QAction::triggered, this, [this, findField] {
		if (findField)
			m_findHistory.clear();
		else
			m_replaceHistory.clear();
		emit historyChanged();
	});
	m_historyMenu->popup(field->mapToGlobal(QPoint(0, field->height())));
}

void SearchPanel::rememberHistory(const QString &text, bool findField) {
	const QString trimmed = text.trimmed();
	if (trimmed.isEmpty())
		return;
	QStringList &history = findField ? m_findHistory : m_replaceHistory;
	history.removeAll(trimmed);
	history.prepend(trimmed);
	while (history.size() > kHistoryLimit)
		history.removeLast();
	emit historyChanged();
}

void SearchPanel::setFindHistory(const QStringList &history) {
	m_findHistory = history;
	while (m_findHistory.size() > kHistoryLimit)
		m_findHistory.removeLast();
}

void SearchPanel::setReplaceHistory(const QStringList &history) {
	m_replaceHistory = history;
	while (m_replaceHistory.size() > kHistoryLimit)
		m_replaceHistory.removeLast();
}

QSize SearchPanel::sizeHint() const {
	int height = 12 + 6 + 6; // 上下边距与选项卡/选项区、选项区/底栏间距
	height += m_tabs ? m_tabs->height() : 0;
	height += m_optionsRow ? m_optionsRow->sizeHint().height() : 0;
	if (m_results && m_results->isVisible())
		height += 6 + m_results->minimumHeight();
	height += qMax(m_close ? m_close->sizeHint().height() : 24,
		m_status ? m_status->sizeHint().height() : 18);
	int width = 480;
	if (m_optionsRow)
		width = qMax(width, m_optionsRow->sizeHint().width() + 16);
	if (m_tabs) {
		int tabsWidth = m_tabs->sizeHint().width();
		// QTabWidget::sizeHint 只按当前页取宽，五个页签的完整宽度要问 tabBar；
		// 某些主题的 tabBar->sizeHint 会少算滚动余量，再以实际 tabRect 宽度兜底。
		if (QTabBar *bar = m_tabs->tabBar()) {
			tabsWidth = qMax(tabsWidth, bar->sizeHint().width());
			int rectsWidth = 0;
			for (int i = 0; i < bar->count(); ++i)
				rectsWidth += bar->tabRect(i).width();
			if (bar->count() > 0) {
				const QRect last = bar->tabRect(bar->count() - 1);
				rectsWidth = qMax(rectsWidth, last.right() + 1);
			}
			tabsWidth = qMax(tabsWidth, rectsWidth);
		}
		width = qMax(width, tabsWidth + 16);
	}
	return QSize(width, height);
}

void SearchPanel::setInputController(TextInputController *controller) {
	for (TextInputEdit *field : m_findFields)
		field->setInputController(controller);
	m_replace->setInputController(controller);
	m_fileTypes->setInputController(controller);
	m_projectFileTypes->setInputController(controller);
	m_root->setInputController(controller);
}

void SearchPanel::setBuiltinInputEnabled(bool enabled) {
	for (TextInputEdit *field : m_findFields)
		field->setBuiltinInputEnabled(enabled);
	m_replace->setBuiltinInputEnabled(enabled);
	m_fileTypes->setBuiltinInputEnabled(enabled);
	m_projectFileTypes->setBuiltinInputEnabled(enabled);
	m_root->setBuiltinInputEnabled(enabled);
}

SearchOptions SearchPanel::options() const {
	SearchOptions options;
	options.pattern = searchText();
	options.caseSensitive = m_case->isChecked();
	options.wholeWord = m_word->isChecked();
	options.wrapAround = m_loop->isChecked();
	options.recursive = m_recursive->isChecked();
	options.includeHidden = m_hidden->isChecked();
	options.useRegex = m_modeRegex->isChecked();
	options.useEscapes = m_modeEscaped->isChecked() && !options.useRegex;
	const bool useProjectTypes = currentTab() == ProjectPage;
	const TextInputEdit *typesField = useProjectTypes ? m_projectFileTypes : m_fileTypes;
	const QStringList types = parseFileTypes(typesField ? typesField->text() : QString());
	if (!types.isEmpty()) {
		options.includeGlobs = types;
		options.restrictToGlobs = true;
	}
	return options;
}

void SearchPanel::setOptions(const SearchOptions &options) {
	setSearchText(options.pattern);
	m_case->setChecked(options.caseSensitive);
	m_word->setChecked(options.wholeWord);
	m_loop->setChecked(options.wrapAround);
	m_recursive->setChecked(options.recursive);
	m_hidden->setChecked(options.includeHidden);
	m_modeRegex->setChecked(options.useRegex);
	m_modeEscaped->setChecked(options.useEscapes && !options.useRegex);
	m_modeNormal->setChecked(!options.useRegex && !options.useEscapes);
}

void SearchPanel::setSearchText(const QString &text) {
	for (TextInputEdit *field : m_findFields) {
		if (field->text() == text)
			continue;
		QSignalBlocker blocker(field);
		field->setText(text);
	}
}

QString SearchPanel::searchText() const {
	const TextInputEdit *field = activeFindField();
	return field ? field->text() : (m_find ? m_find->text() : QString());
}

QString SearchPanel::replacementText() const {
	return m_replace ? m_replace->text() : QString();
}

QString SearchPanel::rootPath() const {
	return m_root ? m_root->text() : QString();
}

void SearchPanel::setRootPath(const QString &path) {
	if (!m_root || m_root->text() == path)
		return;
	m_root->setText(path);
	emit rootPathChanged(path);
}

void SearchPanel::browseRoot() {
	const QString path = QFileDialog::getExistingDirectory(this,
		QStringLiteral("选择工作目录"), m_root->text());
	if (!path.isEmpty())
		setRootPath(path);
}

QColor SearchPanel::markColor() const {
	return markColorAt(markStyleIndex());
}

int SearchPanel::markStyleIndex() const {
	return m_markStyle ? m_markStyle->currentIndex() : 0;
}

int SearchPanel::currentTab() const {
	return m_tabs ? m_tabs->currentIndex() : FindPage;
}

void SearchPanel::setCurrentTab(int tab) {
	if (!m_tabs)
		return;
	m_tabs->setCurrentIndex(qBound(0, tab, static_cast<int>(MarkPage)));
}

void SearchPanel::updateTabUi() {
	const int page = currentTab();
	const bool files = page == FilesPage;
	const bool project = page == ProjectPage;
	const bool mark = page == MarkPage;
	QVector<QCheckBox *> order;
	if (files) {
		order = { m_recursive, m_hidden, m_case, m_word };
	} else if (project) {
		order = { m_case, m_word };
	} else if (mark) {
		order = { m_markLine, m_clearPrevious, m_case, m_word };
	} else {
		order = { m_case, m_word, m_loop };
	}
	const QVector<QCheckBox *> all{ m_case, m_word, m_loop,
		m_recursive, m_hidden, m_markLine, m_clearPrevious };
	for (QCheckBox *box : all) {
		m_optionsLayout->removeWidget(box);
		box->hide();
	}
	for (QCheckBox *box : order) {
		m_optionsLayout->addWidget(box);
		box->show();
	}
	if (m_scopeArea)
		m_scopeArea->setVisible(!files && !project);
	updateScopeAvailability();
	m_actionStack->setCurrentIndex(page);
	updateContextWidgets();
	// 动作列宽度依赖当前页签里真正可见的按钮，必须排在可见性更新之后。
	updateActionColumnWidth();
	updateCompactHeight();
}

void SearchPanel::updateCompactHeight() {
	if (!m_tabs)
		return;
	QWidget *page = m_tabs->currentWidget();
	if (!page)
		return;
	if (QLayout *pageLayout = page->layout())
		pageLayout->activate();
	const int height = page->sizeHint().height()
		+ m_tabs->tabBar()->sizeHint().height() + 2;
	if (m_tabs->height() == height)
		return;
	m_tabs->setFixedHeight(height);
	updateGeometry();
	emit preferredSizeChanged();
}

void SearchPanel::updateActionColumnWidth() {
	if (!m_actionStack || !m_tabs)
		return;
	int width = 0;
	auto consider = [&width](const QWidget *widget) {
		if (!widget || !widget->isVisibleTo(widget->parentWidget()))
			return;
		width = qMax(width, widget->sizeHint().width());
	};
	// 只按当前页签实际出现的按钮取宽：切到「标记」页才为「复制标记的文本」让位。
	if (QWidget *stackPage = m_actionStack->currentWidget()) {
		for (QPushButton *button : stackPage->findChildren<QPushButton *>())
			consider(button);
	}
	auto *currentGrid = m_tabs->currentWidget()
		? qobject_cast<QGridLayout *>(m_tabs->currentWidget()->layout()) : nullptr;
	if (currentGrid) {
		for (int row = 0; row < currentGrid->rowCount(); ++row)
			if (QLayoutItem *item = currentGrid->itemAtPosition(row, 2))
				consider(item->widget());
	}
	width += 8;
	if (width == m_actionColumnWidth)
		return;
	m_actionColumnWidth = width;
	m_actionStack->setFixedWidth(width);
	for (int i = 0; i < m_tabs->count(); ++i) {
		auto *grid = qobject_cast<QGridLayout *>(m_tabs->widget(i)->layout());
		if (!grid)
			continue;
		bool reservesActionColumn = false;
		for (int row = 0; row < grid->rowCount(); ++row)
			reservesActionColumn = reservesActionColumn || grid->itemAtPosition(row, 2);
		if (reservesActionColumn)
			grid->setColumnMinimumWidth(2, width);
	}
	updateGeometry();
}

void SearchPanel::updateContextWidgets() {
	const bool files = currentTab() == FilesPage;
	const bool project = currentTab() == ProjectPage;
	if (m_root)
		m_root->setEnabled(files);
	if (m_browse)
		m_browse->setEnabled(files);
	if (m_fileTypes)
		m_fileTypes->setEnabled(files);
	if (m_projectFileTypes)
		m_projectFileTypes->setEnabled(project);
	if (m_searchProject) {
		m_searchProject->setVisible(files);
		m_searchProject->setEnabled(files);
	}
	if (m_searchWholeProject) {
		m_searchWholeProject->setVisible(project);
		m_searchWholeProject->setEnabled(project);
	}
	if (m_recursive)
		m_recursive->setVisible(files);
	if (m_hidden)
		m_hidden->setVisible(files);
	if (m_includeUvmLibrary) {
		const bool show = project && m_uvmLoaded;
		m_includeUvmLibrary->setVisible(show);
		m_includeUvmLibrary->setEnabled(show);
	}
}

void SearchPanel::updateScopeAvailability() {
	if (!m_scopeCurrent)
		return;
	const bool files = currentTab() == FilesPage;
	const bool project = currentTab() == ProjectPage;
	const bool mark = currentTab() == MarkPage;
	if (m_scopeArea)
		m_scopeArea->setVisible(!files && !project);
	if (m_scopeOpenDocs)
		m_scopeOpenDocs->setEnabled(!files && !project && !mark);
	if (m_scopeSelection)
		m_scopeSelection->setEnabled(!files && !project && m_selectionAvailable);
	if (mark && m_scopeOpenDocs && m_scopeOpenDocs->isChecked())
		m_scopeCurrent->setChecked(true);
	if (!m_selectionAvailable && m_scopeSelection && m_scopeSelection->isChecked())
		m_scopeCurrent->setChecked(true);
}

SearchPanel::Scope SearchPanel::scope() const {
	if (currentTab() == FilesPage || currentTab() == ProjectPage)
		return Scope::CurrentDocument;
	if (m_scopeSelection && m_scopeSelection->isChecked())
		return Scope::Selection;
	if (m_scopeOpenDocs && m_scopeOpenDocs->isChecked())
		return Scope::OpenDocuments;
	return Scope::CurrentDocument;
}

bool SearchPanel::openDocumentsScope() const {
	return scope() == Scope::OpenDocuments;
}

bool SearchPanel::selectionScope() const {
	return scope() == Scope::Selection;
}

void SearchPanel::setSelectionAvailable(bool available) {
	if (m_selectionAvailable == available)
		return;
	m_selectionAvailable = available;
	updateScopeAvailability();
}

bool SearchPanel::wholeProjectScope() const {
	return currentTab() == ProjectPage;
}

void SearchPanel::setProjectScope(bool project) {
	if (!m_tabs)
		return;
	if (project) {
		m_tabs->setCurrentIndex(FilesPage);
	} else {
		m_tabs->setCurrentIndex(FindPage);
		m_scopeCurrent->setChecked(true);
	}
	updateTabUi();
}

void SearchPanel::setWholeProjectScope(bool project) {
	if (!m_tabs)
		return;
	if (project) {
		m_tabs->setCurrentIndex(ProjectPage);
	} else {
		m_tabs->setCurrentIndex(FindPage);
		m_scopeCurrent->setChecked(true);
	}
	updateTabUi();
}

void SearchPanel::setSelectionScope(bool selection) {
	if (!m_tabs)
		return;
	if (selection) {
		// 显式请求选区范围：调用方已确认编辑器有选区。
		m_selectionAvailable = true;
		m_tabs->setCurrentIndex(FindPage);
		m_scopeSelection->setChecked(true);
	} else {
		m_tabs->setCurrentIndex(FindPage);
		m_scopeCurrent->setChecked(true);
	}
	updateTabUi();
}

void SearchPanel::setProjectContext(bool projectAvailable, bool uvmLoaded) {
	m_uvmLoaded = uvmLoaded;
	if (m_tabs) {
		const int projectTab = static_cast<int>(ProjectPage);
		m_tabs->setTabEnabled(projectTab, projectAvailable);
		m_tabs->setTabToolTip(projectTab, projectAvailable
			? QStringLiteral("搜索项目解析出的全部文件")
			: QStringLiteral("需要先打开 .svedit-project 或 .f"));
		if (!projectAvailable && currentTab() == ProjectPage)
			m_tabs->setCurrentIndex(FilesPage);
	}
	updateTabUi();
}

bool SearchPanel::includeUvmLibrary() const {
	return m_includeUvmLibrary && m_includeUvmLibrary->isVisible()
		&& m_includeUvmLibrary->isChecked();
}

QStringList SearchPanel::splitFileTypes(const QString &text) const {
	return text.split(QRegularExpression(QStringLiteral("[;,\\s]+")), Qt::SkipEmptyParts);
}

QStringList SearchPanel::parseFileTypes(const QString &text) const {
	QStringList patterns;
	for (QString part : splitFileTypes(text)) {
		part = part.trimmed();
		if (part.isEmpty())
			continue;
		if (!part.contains(QLatin1Char('*')) && !part.contains(QLatin1Char('?'))) {
			if (part.startsWith(QLatin1Char('.')))
				part.prepend(QLatin1Char('*'));
			else
				part.prepend(QStringLiteral("*."));
		}
		patterns.append(part);
	}
	return patterns;
}

void SearchPanel::searchFromFiles() {
	rememberHistory(searchText(), true);
	emit projectSearchRequested(options(), rootPath());
}

void SearchPanel::searchFromProject() {
	rememberHistory(searchText(), true);
	emit wholeProjectSearchRequested(options(), includeUvmLibrary());
}

void SearchPanel::emitFindNext() {
	rememberHistory(searchText(), true);
	emit findRequested(false);
}

void SearchPanel::emitFindPrev() {
	rememberHistory(searchText(), true);
	emit findRequested(true);
}

void SearchPanel::emitMarkAll() {
	rememberHistory(searchText(), true);
	emit markAllRequested(options(), markColor(), m_markLine->isChecked(),
		m_clearPrevious->isChecked());
}

TextInputEdit *SearchPanel::activeFindField() const {
	switch (currentTab()) {
	case ReplacePage: return m_findReplace;
	case FilesPage: return m_findFiles;
	case ProjectPage: return m_findProject;
	case MarkPage: return m_findMark;
	default: return m_find;
	}
}

void SearchPanel::showRegexHelp() {
	if (auto *existing = findChild<QDialog *>(QStringLiteral("searchRegexHelpDialog"))) {
		existing->raise();
		existing->activateWindow();
		return;
	}
	auto *dialog = new QDialog(this);
	dialog->setObjectName(QStringLiteral("searchRegexHelpDialog"));
	dialog->setWindowTitle(QStringLiteral("常用正则表达式"));
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	auto *layout = new QVBoxLayout(dialog);

	auto *intro = new QLabel(QStringLiteral(
		"常用正则符号与说明。选中后点击“插入”，会把符号填入当前查找框并切到正则模式。"), dialog);
	intro->setWordWrap(true);
	layout->addWidget(intro);

	auto *table = new QTableWidget(static_cast<int>(regexHelpRows().size()), 3, dialog);
	table->setObjectName(QStringLiteral("searchRegexHelpTable"));
	table->setHorizontalHeaderLabels({ QStringLiteral("符号"), QStringLiteral("说明"),
		QStringLiteral("示例") });
	table->verticalHeader()->setVisible(false);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setSelectionBehavior(QAbstractItemView::SelectRows);
	table->setSelectionMode(QAbstractItemView::SingleSelection);
	table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	const QVector<RegexHelpRow> &rows = regexHelpRows();
	for (int i = 0; i < rows.size(); ++i) {
		table->setItem(i, 0, new QTableWidgetItem(rows.at(i).symbol));
		table->setItem(i, 1, new QTableWidgetItem(rows.at(i).description));
		table->setItem(i, 2, new QTableWidgetItem(rows.at(i).example));
	}
	layout->addWidget(table, 1);

	auto *buttons = new QDialogButtonBox(dialog);
	auto *insert = buttons->addButton(QStringLiteral("插入"),
		QDialogButtonBox::AcceptRole);
	auto *close = buttons->addButton(QStringLiteral("关闭"),
		QDialogButtonBox::RejectRole);
	layout->addWidget(buttons);
	auto insertCurrent = [this, dialog, table] {
		int row = table->currentRow();
		if (row < 0)
			row = 0;
		if (QTableWidgetItem *item = table->item(row, 0))
			insertRegexSymbol(item->text());
		dialog->close();
	};
	connect(insert, &QPushButton::clicked, dialog, insertCurrent);
	connect(table, &QTableWidget::cellDoubleClicked, dialog,
		[this, dialog, table](int row, int) {
			if (QTableWidgetItem *item = table->item(row, 0))
				insertRegexSymbol(item->text());
			dialog->close();
		});
	connect(close, &QPushButton::clicked, dialog, &QDialog::close);
	applyButtonPalette();
	dialog->resize(760, 560);
	dialog->setMinimumSize(680, 460);
	dialog->show();
}

void SearchPanel::showEscapeHelp() {
	if (auto *existing = findChild<QDialog *>(QStringLiteral("searchEscapeHelpDialog"))) {
		existing->raise();
		existing->activateWindow();
		return;
	}
	auto *dialog = new QDialog(this);
	dialog->setObjectName(QStringLiteral("searchEscapeHelpDialog"));
	dialog->setWindowTitle(QStringLiteral("扩展模式转义符号"));
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	auto *layout = new QVBoxLayout(dialog);

	auto *intro = new QLabel(QStringLiteral(
		"扩展模式支持的转义符号。选中后点击“插入”，会把符号填入当前查找框并切到扩展模式。"), dialog);
	intro->setWordWrap(true);
	layout->addWidget(intro);

	const QVector<RegexHelpRow> &rows = escapeHelpRows();
	auto *table = new QTableWidget(static_cast<int>(rows.size()), 3, dialog);
	table->setObjectName(QStringLiteral("searchEscapeHelpTable"));
	table->setHorizontalHeaderLabels({ QStringLiteral("符号"), QStringLiteral("说明"),
		QStringLiteral("示例") });
	table->verticalHeader()->setVisible(false);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setSelectionBehavior(QAbstractItemView::SelectRows);
	table->setSelectionMode(QAbstractItemView::SingleSelection);
	table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	for (int i = 0; i < rows.size(); ++i) {
		table->setItem(i, 0, new QTableWidgetItem(rows.at(i).symbol));
		table->setItem(i, 1, new QTableWidgetItem(rows.at(i).description));
		table->setItem(i, 2, new QTableWidgetItem(rows.at(i).example));
	}
	layout->addWidget(table, 1);

	auto *buttons = new QDialogButtonBox(dialog);
	auto *insert = buttons->addButton(QStringLiteral("插入"),
		QDialogButtonBox::AcceptRole);
	auto *close = buttons->addButton(QStringLiteral("关闭"),
		QDialogButtonBox::RejectRole);
	layout->addWidget(buttons);
	auto insertCurrent = [this, dialog, table] {
		int row = table->currentRow();
		if (row < 0)
			row = 0;
		if (QTableWidgetItem *item = table->item(row, 0))
			insertEscapeSymbol(item->text());
		dialog->close();
	};
	connect(insert, &QPushButton::clicked, dialog, insertCurrent);
	connect(table, &QTableWidget::cellDoubleClicked, dialog,
		[this, dialog, table](int row, int) {
			if (QTableWidgetItem *item = table->item(row, 0))
				insertEscapeSymbol(item->text());
			dialog->close();
		});
	connect(close, &QPushButton::clicked, dialog, &QDialog::close);
	applyButtonPalette();
	dialog->resize(640, 430);
	dialog->setMinimumSize(560, 360);
	dialog->show();
}

void SearchPanel::insertRegexSymbol(const QString &symbol) {
	insertSymbolAtCursor(symbol, true);
}

void SearchPanel::insertEscapeSymbol(const QString &symbol) {
	insertSymbolAtCursor(symbol, false);
}

void SearchPanel::insertSymbolAtCursor(const QString &symbol, bool regexMode) {
	TextInputEdit *field = activeFindField();
	if (!field)
		return;
	if (regexMode)
		m_modeRegex->setChecked(true);
	else
		m_modeEscaped->setChecked(true);
	field->insert(symbol);
	const QString text = field->text();
	for (TextInputEdit *other : m_findFields) {
		if (other == field)
			continue;
		QSignalBlocker blocker(other);
		other->setText(text);
	}
	field->setFocus();
}

void SearchPanel::fillContentColumn() {
	if (!m_results || m_fillingColumns)
		return;
	QHeaderView *header = m_results->header();
	const int used = header->sectionSize(0) + header->sectionSize(1) + header->sectionSize(2);
	const int width = qMax(120, m_results->viewport()->width() - used);
	if (header->sectionSize(3) == width)
		return;
	m_fillingColumns = true;
	header->resizeSection(3, width);
	m_fillingColumns = false;
}

bool SearchPanel::eventFilter(QObject *watched, QEvent *event) {
	if (m_results && watched == m_results && event->type() == QEvent::Resize)
		fillContentColumn();
	return QWidget::eventFilter(watched, event);
}

void SearchPanel::showResults(const ScanReport &report) {
	m_searchRunning = false;
	if (m_dropNextReport) {
		// 关窗时取消的那次扫描，其迟到报告不再填回刚清空的列表。
		m_dropNextReport = false;
		return;
	}
	m_results->clear();
	m_cancel->setEnabled(false);

	for (const SearchMatch &match : report.matches) {
		auto *item = new QTreeWidgetItem(m_results);
		const QString name = match.fromMemory
			? QStringLiteral("%1 ●").arg(match.filePath)
			: match.filePath;
		item->setText(0, name);
		item->setText(1, QString::number(match.line + 1));
		item->setText(2, QString::number(match.column + 1));
		item->setText(3, match.lineText.trimmed());
		item->setData(0, Qt::UserRole, match.filePath);
		item->setData(1, Qt::UserRole, match.line);
		item->setData(2, Qt::UserRole, match.column);
		item->setData(3, Qt::UserRole, match.length);
	}

	QStringList status;
	status << QStringLiteral("命中 %1 处，扫描 %2 个文件").arg(report.matches.size()).arg(report.filesScanned);
	if (report.truncated)
		status << QStringLiteral("已达上限，结果被截断");
	if (report.cancelled)
		status << QStringLiteral("已取消");
	if (!report.skipped.isEmpty())
		status << QStringLiteral("跳过 %1 项").arg(report.skipped.size());
	if (!report.error.isEmpty())
		status << report.error;
	m_status->setText(status.join(QStringLiteral("；")));

	if (!report.skipped.isEmpty())
		m_status->setToolTip(report.skipped.join(QLatin1Char('\n')));
	else
		m_status->setToolTip(QString());

	const bool showResults = !report.matches.isEmpty() || !report.error.isEmpty();
	if (m_results->isVisible() != showResults) {
		m_results->setVisible(showResults);
		updateCompactHeight();
		// 页签高度未变时 updateCompactHeight 会提前返回；结果显隐仍需让搜索窗
		// 重新按内容取高，否则窗口不增高，选项行会被压进页签区域。
		updateGeometry();
		emit preferredSizeChanged();
	}
}

void SearchPanel::clearResults() {
	if (m_searchRunning) {
		// 扫描仍在跑时直接关窗：取消它，并丢弃随后到达的那份报告，
		// 否则“已取消”的半截结果会在下次打开时又出现在这里。
		m_dropNextReport = true;
		emit cancelRequested();
	}
	m_results->clear();
	m_results->setVisible(false);
	m_status->setToolTip(QString());
	updateGeometry();
	emit preferredSizeChanged();
}

void SearchPanel::setSearchRunning(bool running) {
	m_searchRunning = running;
	if (running)
		m_dropNextReport = false; // 新的后台搜索一启动，之前那次作废不再牵连它的结果
	// 空闲时隐藏，避免浅灰的“取消”占位让人误以为按钮不可用。
	m_cancel->setVisible(running);
	m_cancel->setEnabled(running);
}

QString SearchPanel::statusText() const {
	return m_status->text();
}

void SearchPanel::setStatus(const QString &text) {
	m_status->setText(text);
}

void SearchPanel::focusSearchField() {
	TextInputEdit *field = activeFindField();
	if (!field)
		return;
	field->setFocus();
	field->selectAll();
}

} // namespace svedit
