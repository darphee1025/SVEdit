#include "log/LogPanel.h"

#include "app/DockPageTabs.h"
#include "app/PanelMenuButton.h"
#include "app/Theme.h"
#include "log/LogSyntax.h"
#include "resources/BundledFont.h"

#include <QCheckBox>
#include <QButtonGroup>
#include <QComboBox>
#include <QDir>
#include <QGuiApplication>
#include <QFileInfo>
#include <QDockWidget>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QFont>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QScreen>
#include <QScrollBar>
#include <QTimer>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTextOption>
#include <QToolButton>
#include <QVBoxLayout>
#include <QPalette>

#include <algorithm>

namespace svedit {

namespace {

constexpr int kMaxRecords = 20000;

struct LogHighlightPreset {
	const char *id;
	const char *name;
	int r, g, b, a;
};

const QVector<LogHighlightPreset> &logHighlightPresets()
{
	static const QVector<LogHighlightPreset> presets = {
		{"mint", "薄荷", 61, 220, 151, 153},
		{"lime", "青柠", 139, 195, 74, 204},
		{"amber", "琥珀", 201, 138, 0, 230},
		{"magenta", "洋红", 216, 27, 140, 153},
		{"violet", "紫罗兰", 111, 75, 216, 179},
	};
	return presets;
}

QString normalizeLogHighlightId(const QString &id)
{
	for (const LogHighlightPreset &preset : logHighlightPresets()) {
		if (id == QLatin1String(preset.id))
			return id;
	}
	return QStringLiteral("mint");
}

QColor logHighlightTint(const QString &id)
{
	for (const LogHighlightPreset &preset : logHighlightPresets()) {
		if (id == QLatin1String(preset.id))
			return QColor(preset.r, preset.g, preset.b, preset.a);
	}
	return QColor(61, 220, 151, 153); // mint
}


struct LogLineData : public QTextBlockUserData {
	QString file;
	int line = -1;
	int column = -1;
	int start = -1;
	int length = 0;
};

struct LinkSpan {
	QString file;
	int line = -1;
	int column = -1;
	int start = -1;
	int length = 0;
};

LinkSpan findLocationLink(const LogRecord &record, int stampLength)
{
	static const QRegularExpression located(QStringLiteral(
		"([A-Za-z0-9_./\\\\-]+\\.(?:sv|svh|v|vh|vlog|f))(?::|,|\\|)"
		"(\\d+)(?:(?:\\||:)(\\d+))?"),
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression traceLocation(QStringLiteral(" → (.+):([0-9]+)$"));
	const bool trace = record.category == QLatin1String("trace");
	const QRegularExpressionMatch match = (trace ? traceLocation : located).match(record.text);
	if (!match.hasMatch())
		return {};
	QString file = match.captured(1);
	const QString base = record.baseDir.isEmpty() ? QDir::currentPath() : record.baseDir;
	if (!QDir::isAbsolutePath(file))
		file = QDir(base).absoluteFilePath(file);
	file = QDir::cleanPath(file);
	if (!QFileInfo(file).isFile())
		return {};
	LinkSpan link;
	link.file = file;
	link.line = std::max(0, match.captured(2).toInt() - 1);
	if (!match.captured(3).isEmpty())
		link.column = std::max(0, match.captured(3).toInt() - 1);
	link.start = stampLength + match.capturedStart(trace ? 1 : 0);
	link.length = match.capturedEnd() - match.capturedStart(trace ? 1 : 0);
	return link;
}

} // namespace

LogPanel::LogPanel(QWidget *parent)
	: QWidget(parent)
{
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);

	auto *header = new QHBoxLayout;
	header->setSpacing(3);
	// 输出坞设置固定在三页切换按钮之前，任何页都从同一位置打开。
	m_settingsButton = new CompactToolButton(this);
	m_settingsButton->setObjectName(QStringLiteral("logSettingsButton"));
	m_settingsButton->setText(QStringLiteral("⚙"));
	m_settingsButton->setToolTip(QStringLiteral(
		"输出坞设置：自动滚动、同源追加、问题高亮底色、默认 shell、终端后端"));
	stylePanelHeaderButton(m_settingsButton);
	connect(m_settingsButton, &QToolButton::clicked, this,
		[this] { showSettingsPopup(m_settingsButton); });
	header->addWidget(m_settingsButton);
	header->addSpacing(3);

	m_tabs = new DockPageTabs(this);
	m_tabs->setActivePage(DockPageTabs::Page::Log);
	connect(m_tabs, &DockPageTabs::issuesRequested, this, &LogPanel::issuesRequested);
	connect(m_tabs, &DockPageTabs::terminalRequested, this, &LogPanel::terminalRequested);
	header->addWidget(m_tabs);
	header->addSpacing(10);

	m_sourceFilter = new QComboBox(this);
	m_sourceFilter->setObjectName(QStringLiteral("logSourceFilter"));
	m_sourceFilter->setMinimumHeight(26);
	m_sourceFilter->setMinimumWidth(m_sourceFilter->fontMetrics().horizontalAdvance(QStringLiteral("信号追踪")) + 54);
	m_sourceFilter->setSizeAdjustPolicy(QComboBox::AdjustToContents);
	connect(m_sourceFilter, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int) {
			m_filter = m_sourceFilter->currentData().toString();
			rebuild();
		});
	header->addWidget(m_sourceFilter);

	m_runningLabel = new QLabel(this);
	m_runningLabel->setObjectName(QStringLiteral("logRunning"));
	header->addWidget(m_runningLabel);

	m_prevProblem = new CompactToolButton(this);
	m_prevProblem->setObjectName(QStringLiteral("logPrevProblem"));
	m_prevProblem->setText(QStringLiteral("上一处"));
	m_prevProblem->setToolTip(QStringLiteral("跳到上一条问题（错误/警告）"));
	stylePanelHeaderButton(m_prevProblem);
	connect(m_prevProblem, &QToolButton::clicked, this, [this] { navigateProblem(-1); });
	header->addWidget(m_prevProblem);
	m_nextProblem = new CompactToolButton(this);
	m_nextProblem->setObjectName(QStringLiteral("logNextProblem"));
	m_nextProblem->setText(QStringLiteral("下一处"));
	m_nextProblem->setToolTip(QStringLiteral("跳到下一条问题（错误/警告）"));
	stylePanelHeaderButton(m_nextProblem);
	connect(m_nextProblem, &QToolButton::clicked, this, [this] { navigateProblem(1); });
	header->addWidget(m_nextProblem);
	header->addStretch(1);

	m_clear = new CompactToolButton(this);
	m_clear->setObjectName(QStringLiteral("logClear"));
	m_clear->setText(QStringLiteral("清空"));
	m_clear->setToolTip(QStringLiteral("清空本次会话的全部运行日志"));
	stylePanelHeaderButton(m_clear);
	connect(m_clear, &QToolButton::clicked, this, [] { RunLog::instance().clear(); });
	header->addWidget(m_clear);

	m_save = new CompactToolButton(this);
	m_save->setObjectName(QStringLiteral("logSave"));
	m_save->setText(QStringLiteral("保存"));
	m_save->setToolTip(QStringLiteral("保存当前筛选下的日志"));
	stylePanelHeaderButton(m_save);
	connect(m_save, &QToolButton::clicked, this, &LogPanel::saveLog);
	header->addWidget(m_save);

	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	m_close = new CompactToolButton(this);
	m_close->setObjectName(QStringLiteral("logClose"));
	m_close->setText(QStringLiteral("×"));
	m_close->setToolTip(QStringLiteral("关闭面板（可在「视图」菜单里再打开）"));
	m_close->setFixedSize(22, 22);
	stylePanelHeaderButton(m_close);
	m_close->setVisible(false);
	connect(m_close, &QToolButton::clicked, this, [this] {
		if (m_dock)
			m_dock->close();
	});
	header->addWidget(m_close);
	layout->addLayout(header);

	m_text = new QPlainTextEdit(this);
	m_text->setObjectName(QStringLiteral("logText"));
	m_text->setReadOnly(true);
	m_text->setUndoRedoEnabled(false);
	m_text->setMaximumBlockCount(kMaxRecords);
	m_text->setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
	QFont logFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	logFont.setPointSize(std::max(8, font().pointSize() - 1));
	m_text->setFont(logFont);
	layout->addWidget(m_text, 1);
	m_text->viewport()->setMouseTracking(true);
	m_text->viewport()->installEventFilter(this);

	m_status = new QLabel(this);
	m_status->setObjectName(QStringLiteral("logStatus"));
	m_status->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(m_status);

	RunLog &log = RunLog::instance();
	connect(&log, &RunLog::recordAdded, this, &LogPanel::appendRecord);
	connect(&log, &RunLog::cleared, this, [this] {
		m_records.clear();
		m_text->clear();
		m_problemBlocks.clear();
		m_metaBlocks.clear();
		rebuildSourceFilter();
		updateStatus();
	});
	connect(&log, &RunLog::runStarted, this,
		[this](const QString &source, const QString &, const QString &, bool autoShow) {
			if (!m_appendSameSourceEnabled)
				purgeSource(source);
			if (autoShow)
				m_activeSources.insert(source);
			updateRunning();
		});
	connect(&log, &RunLog::runFinished, this,
		[this](const QString &source, const QString &, const QString &, bool) {
			if (m_activeSources.remove(source) > 0)
				updateRunning();
		});

	m_records = log.records();
	refreshColors();
	rebuildSourceFilter();
	updateRunning();
	updateStatus();
}

void LogPanel::setPanelDock(QDockWidget *dock)
{
	m_dock = dock;
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
	if (m_close)
		m_close->setVisible(dock != nullptr);
}

void LogPanel::setIssueCount(int count)
{
	m_issueCount = std::max(0, count);
	if (m_tabs)
		m_tabs->setIssueCount(m_issueCount);
}

void LogPanel::refreshColors()
{
	if (!m_text)
		return;
	// 不在构造时把 palette 烤进 QSS：LogPanel 比主题应用早创建，烤进去会留下系统深色底。
	// 让 QPlainTextEdit 直接跟随应用调色板，主题切换后重建文本格式即可。
	if (m_status)
		m_status->setForegroundRole(QPalette::PlaceholderText);
	updateRunning();
	rebuild();
}

void LogPanel::appendRecord(const LogRecord &record)
{
	m_records.append(record);
	if (m_records.size() > kMaxRecords)
		m_records.remove(0, m_records.size() - kMaxRecords);
	if (matches(record))
		appendFormatted(record);
	if (m_sourceFilter && m_sourceFilter->findData(QStringLiteral("src:") + record.source) < 0)
		rebuildSourceFilter();
	updateStatus();
}

bool LogPanel::matches(const LogRecord &record) const
{
	if (m_filter == QLatin1String("all"))
		return true;
	if (m_filter.startsWith(QStringLiteral("src:")))
		return record.source == m_filter.mid(4);
	return record.category == m_filter;
}

void LogPanel::revealTraceHistory()
{
	if (m_filter != QLatin1String("all"))
		m_sourceFilter->setCurrentIndex(m_sourceFilter->findData(QStringLiteral("src:信号追踪")));
	auto *scroll = m_text->verticalScrollBar();
	scroll->setValue(scroll->maximum());
}

void LogPanel::rebuildSourceFilter()
{
	if (!m_sourceFilter)
		return;
	const QString current = m_sourceFilter->currentData().toString();
	QSignalBlocker blocker(m_sourceFilter);
	m_sourceFilter->clear();
	m_sourceFilter->addItem(QStringLiteral("全部"), QStringLiteral("all"));
	m_sourceFilter->insertSeparator(m_sourceFilter->count());
	m_sourceFilter->addItem(QStringLiteral("Lint"), QStringLiteral("lint"));
	m_sourceFilter->addItem(QStringLiteral("P4"), QStringLiteral("p4"));
	m_sourceFilter->addItem(QStringLiteral("清理"), QStringLiteral("cleanup"));
	QStringList sources;
	for (const LogRecord &record : m_records) {
		if (!sources.contains(record.source))
			sources.append(record.source);
	}
	if (!sources.isEmpty()) {
		m_sourceFilter->insertSeparator(m_sourceFilter->count());
		for (const QString &source : sources)
			m_sourceFilter->addItem(source, QStringLiteral("src:") + source);
	}
	int index = m_sourceFilter->findData(current);
	if (index < 0)
		index = 0;
	m_sourceFilter->setCurrentIndex(index);
}

QString LogPanel::shellOverride() const
{
	return m_shellOverrideValue;
}

void LogPanel::applyShellOverride(const QString &shell)
{
	m_shellOverrideValue = shell.trimmed();
	if (m_shellCombo) {
		const QSignalBlocker blocker(m_shellCombo);
		m_shellCombo->setMinimumWidth(250);
	m_shellCombo->setCurrentText(m_shellOverrideValue);
	}
}

void LogPanel::applyTerminalBackend(const QString &backend)
{
	m_terminalBackend = backend == QLatin1String("line")
		? QStringLiteral("line") : QStringLiteral("ghostty");
	if (m_backendCombo) {
		const QSignalBlocker blocker(m_backendCombo);
		const int index = m_backendCombo->findData(m_terminalBackend);
		if (index >= 0)
			m_backendCombo->setCurrentIndex(index);
	}
	if (m_openModeCombo) {
		const QSignalBlocker blocker(m_openModeCombo);
		const int index = m_openModeCombo->findData(m_terminalOpenMode);
		if (index >= 0)
			m_openModeCombo->setCurrentIndex(index);
	}
	if (m_fontSizeCombo) {
		const QSignalBlocker blocker(m_fontSizeCombo);
		const int index = m_fontSizeCombo->findData(m_terminalFontSize);
		if (index >= 0)
			m_fontSizeCombo->setCurrentIndex(index);
	}
}

void LogPanel::applyTerminalOpenMode(const QString &mode)
{
	m_terminalOpenMode = mode == QLatin1String("external")
		? QStringLiteral("external") : QStringLiteral("embedded");
	if (m_openModeCombo) {
		const QSignalBlocker blocker(m_openModeCombo);
		const int index = m_openModeCombo->findData(m_terminalOpenMode);
		if (index >= 0)
			m_openModeCombo->setCurrentIndex(index);
	}
	if (m_fontSizeCombo) {
		const QSignalBlocker blocker(m_fontSizeCombo);
		const int index = m_fontSizeCombo->findData(m_terminalFontSize);
		if (index >= 0)
			m_fontSizeCombo->setCurrentIndex(index);
	}
}

void LogPanel::applyTerminalTabsMode(const QString &mode)
{
	m_terminalTabsMode = mode == QLatin1String("capsules")
		? QStringLiteral("capsules") : QStringLiteral("dropdown");
	if (m_tabsModeCombo) {
		const QSignalBlocker blocker(m_tabsModeCombo);
		const int index = m_tabsModeCombo->findData(m_terminalTabsMode);
		if (index >= 0)
			m_tabsModeCombo->setCurrentIndex(index);
	}
}

void LogPanel::applyTerminalFontSize(int pointSize)
{
	m_terminalFontSize = (pointSize == 0 || (pointSize >= 8 && pointSize <= 32))
		? pointSize : 13;
	if (m_fontSizeCombo) {
		const QSignalBlocker blocker(m_fontSizeCombo);
		const int index = m_fontSizeCombo->findData(m_terminalFontSize);
		if (index >= 0)
			m_fontSizeCombo->setCurrentIndex(index);
	}
}

void LogPanel::applyTerminalFontFamily(const QString &family)
{
	QString normalized = family.trimmed();
	// 旧版本把随包字体保存成实际家族名；统一映射到稳定的哨兵值。
	const QString bundled = BundledFont::install().chosenFamily;
	if (!bundled.isEmpty() && normalized.compare(bundled, Qt::CaseInsensitive) == 0)
		normalized = QStringLiteral("svedit-bundled-mono");
	m_terminalFontFamily = normalized;
	if (!m_fontFamilyCombo)
		return;
	const QSignalBlocker blocker(m_fontFamilyCombo);
	int index = m_fontFamilyCombo->findData(m_terminalFontFamily);
	if (index < 0 && !m_terminalFontFamily.isEmpty()) {
		m_fontFamilyCombo->addItem(
			QStringLiteral("%1（当前）").arg(m_terminalFontFamily), m_terminalFontFamily);
		index = m_fontFamilyCombo->count() - 1;
	}
	m_fontFamilyCombo->setCurrentIndex(qMax(0, index));
}

void LogPanel::applyPreferences(bool autoScroll, bool appendSameSource,
	const QString &highlightColorId)
{
	const bool wasAppend = m_appendSameSourceEnabled;
	m_autoScrollEnabled = autoScroll;
	m_appendSameSourceEnabled = appendSameSource;
	m_highlightColorId = normalizeLogHighlightId(highlightColorId);
	if (m_settingsPopup) {
		m_popupUpdating = true;
		if (m_autoScroll)
			m_autoScroll->setChecked(autoScroll);
		if (m_appendSameSource)
			m_appendSameSource->setChecked(appendSameSource);
		m_popupUpdating = false;
		updateSwatchSelection();
	}
	// 由“追加”切回“只保留最新”：立刻折叠为每来源最后一次运行。
	if (wasAppend && !appendSameSource)
		keepLatestRuns();
	updateStatus();
}

void LogPanel::buildSettingsPopup()
{
	if (m_settingsPopup)
		return;
	auto *popup = new QWidget(window(), Qt::Popup);
	popup->setObjectName(QStringLiteral("logSettingsPopup"));
	auto *layout = new QVBoxLayout(popup);
	layout->setContentsMargins(12, 10, 12, 10);
	layout->setSpacing(6);
	popup->setMinimumWidth(440);
	auto *popupTitle = new QLabel(QStringLiteral("输出坞设置"), popup);
	popupTitle->setObjectName(QStringLiteral("logSettingsTitle"));
	QFont titleFont = popupTitle->font();
	titleFont.setBold(true);
	popupTitle->setFont(titleFont);
	layout->addWidget(popupTitle);
	auto *titleSep = new QFrame(popup);
	titleSep->setFrameShape(QFrame::HLine);
	titleSep->setFrameShadow(QFrame::Plain);
	titleSep->setForegroundRole(QPalette::Mid);
	layout->addWidget(titleSep);

	m_autoScroll = new QCheckBox(QStringLiteral("自动滚动"), popup);
	m_autoScroll->setObjectName(QStringLiteral("logAutoScroll"));
	m_autoScroll->setChecked(m_autoScrollEnabled);
	connect(m_autoScroll, &QCheckBox::toggled, this, [this](bool on) {
		if (m_popupUpdating)
			return;
		m_autoScrollEnabled = on;
		updateStatus();
		emit preferencesChanged();
	});
	layout->addWidget(m_autoScroll);

	m_appendSameSource = new QCheckBox(QStringLiteral("同源追加"), popup);
	m_appendSameSource->setObjectName(QStringLiteral("logAppendSameSource"));
	m_appendSameSource->setToolTip(QStringLiteral(
		"勾选：同一来源多次运行的日志累积保留；不勾选（默认）：只保留最新一次"));
	m_appendSameSource->setChecked(m_appendSameSourceEnabled);
	connect(m_appendSameSource, &QCheckBox::toggled, this, [this](bool on) {
		if (m_popupUpdating)
			return;
		m_appendSameSourceEnabled = on;
		if (!on)
			keepLatestRuns(); // 重新关闭追加：立刻折叠为每来源最后一次运行
		else
			rebuild();
		updateStatus();
		emit preferencesChanged();
	});
	layout->addWidget(m_appendSameSource);

	auto *colorRow = new QHBoxLayout;
	colorRow->setSpacing(8);
	auto *colorLabel = new QLabel(QStringLiteral("问题高亮底色："), popup);
	colorRow->addWidget(colorLabel);
	auto *colorGroup = new QButtonGroup(popup);
	colorGroup->setExclusive(true);
	for (const LogHighlightPreset &preset : logHighlightPresets()) {
		auto *swatch = new QToolButton(popup);
		const QString id = QString::fromLatin1(preset.id);
		swatch->setObjectName(QStringLiteral("logHighlight_") + id);
		swatch->setCheckable(true);
		swatch->setAutoRaise(true);
		swatch->setFixedSize(22, 22);
		swatch->setToolTip(QString::fromUtf8(preset.name));
		connect(swatch, &QToolButton::clicked, this, [this, id] {
			m_highlightColorId = id;
			updateSwatchSelection();
			emit preferencesChanged();
		});
		colorGroup->addButton(swatch);
		m_swatchButtons.append(swatch);
		colorRow->addWidget(swatch);
	}
	layout->addLayout(colorRow);

#ifdef Q_OS_WIN
	layout->addWidget(new QLabel(QStringLiteral("Windows 便携版使用独立终端窗口。"), popup));
#else
	auto *openModeRow = new QHBoxLayout;
	openModeRow->setSpacing(8);
	openModeRow->addWidget(new QLabel(QStringLiteral("终端打开方式："), popup));
	m_openModeCombo = new QComboBox(popup);
	m_openModeCombo->setObjectName(QStringLiteral("logTerminalOpenMode"));
	m_openModeCombo->setToolTip(QStringLiteral(
		"工具栏“终端”/文件树右键“在终端中打开”走独立窗口还是输出坞终端页"));
	m_openModeCombo->addItem(QStringLiteral("内嵌到输出坞（默认）"),
		QStringLiteral("embedded"));
	m_openModeCombo->addItem(QStringLiteral("独立终端窗口"),
		QStringLiteral("external"));
	m_openModeCombo->setMinimumWidth(250);
	m_openModeCombo->setCurrentIndex(qMax(0,
		m_openModeCombo->findData(m_terminalOpenMode)));
	connect(m_openModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int index) {
			if (m_popupUpdating || index < 0)
				return;
			m_terminalOpenMode = m_openModeCombo->itemData(index).toString();
			emit preferencesChanged();
		});
	openModeRow->addWidget(m_openModeCombo, 1);
	layout->addLayout(openModeRow);

	auto *backendRow = new QHBoxLayout;
	backendRow->setSpacing(8);
	backendRow->addWidget(new QLabel(QStringLiteral("终端后端："), popup));
	m_backendCombo = new QComboBox(popup);
	m_backendCombo->setObjectName(QStringLiteral("logTerminalBackend"));
#ifdef SVEDIT_HAVE_GHOSTTY_VT
	m_backendCombo->addItem(QStringLiteral("完整终端（libghostty-vt，默认）"),
		QStringLiteral("ghostty"));
#endif
	m_backendCombo->addItem(QStringLiteral("行式（轻量）"),
		QStringLiteral("line"));
	m_backendCombo->setMinimumWidth(250);
	m_backendCombo->setCurrentIndex(qMax(0,
		m_backendCombo->findData(m_terminalBackend)));
	connect(m_backendCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int index) {
			if (m_popupUpdating || index < 0)
				return;
			m_terminalBackend = m_backendCombo->itemData(index).toString();
			emit preferencesChanged();
		});
	backendRow->addWidget(m_backendCombo, 1);
	layout->addLayout(backendRow);

	auto *tabsModeRow = new QHBoxLayout;
	tabsModeRow->setSpacing(8);
	tabsModeRow->addWidget(new QLabel(QStringLiteral("终端多开显示："), popup));
	m_tabsModeCombo = new QComboBox(popup);
	m_tabsModeCombo->setObjectName(QStringLiteral("logTerminalTabsMode"));
	m_tabsModeCombo->setToolTip(QStringLiteral(
		"完整终端多会话时，输出坞工具栏显示“当前会话下拉”还是逐个会话胶囊"));
	m_tabsModeCombo->addItem(QStringLiteral("当前会话下拉（默认）"),
		QStringLiteral("dropdown"));
	m_tabsModeCombo->addItem(QStringLiteral("会话胶囊"), QStringLiteral("capsules"));
	m_tabsModeCombo->setMinimumWidth(250);
	m_tabsModeCombo->setCurrentIndex(qMax(0,
		m_tabsModeCombo->findData(m_terminalTabsMode)));
	connect(m_tabsModeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int index) {
			if (m_popupUpdating || index < 0)
				return;
			m_terminalTabsMode = m_tabsModeCombo->itemData(index).toString();
			emit preferencesChanged();
		});
	tabsModeRow->addWidget(m_tabsModeCombo, 1);
	layout->addLayout(tabsModeRow);


	auto *fontFamilyRow = new QHBoxLayout;
	fontFamilyRow->setSpacing(8);
	fontFamilyRow->addWidget(new QLabel(QStringLiteral("终端字体："), popup));
	m_fontFamilyCombo = new QComboBox(popup);
	m_fontFamilyCombo->setObjectName(QStringLiteral("logTerminalFontFamily"));
	m_fontFamilyCombo->setToolTip(QStringLiteral(
		"两种内嵌终端共用的等宽字体；默认跟随系统等宽字体"));
	m_fontFamilyCombo->addItem(QStringLiteral("随包：霞鹜文楷等宽"),
		QStringLiteral("svedit-bundled-mono"));
	m_fontFamilyCombo->addItem(QStringLiteral("跟随系统等宽"), QString());
	QSet<QString> listedFontFamilies;
	auto addTerminalFont = [this, &listedFontFamilies](const QString &label,
		const QString &family) {
		const QString trimmed = family.trimmed();
		if (trimmed.isEmpty() || listedFontFamilies.contains(trimmed.toCaseFolded()))
			return;
		listedFontFamilies.insert(trimmed.toCaseFolded());
		m_fontFamilyCombo->addItem(label, trimmed);
	};
	const BundledFontReport &bundledReport = BundledFont::install();
	// 随包默认字体用哨兵值表达；实际家族名由终端按平台解析。
	listedFontFamilies.insert(bundledReport.chosenFamily.toCaseFolded());
	for (const BundledFontEntry &entry : bundledReport.entries) {
		if (entry.family.isEmpty() || entry.defaultFont)
			continue;
		addTerminalFont(QStringLiteral("随包：%1").arg(entry.displayName), entry.family);
	}
	QFontDatabase database;
	// Qt5 的 families()/isFixedPitch() 是实例成员，Qt6 为静态；用实例调用两边都成立。
	for (const QString &family : database.families()) {
		if (database.isFixedPitch(family))
			addTerminalFont(family, family);
	}
	if (!m_terminalFontFamily.isEmpty()
		&& m_fontFamilyCombo->findData(m_terminalFontFamily) < 0) {
		m_fontFamilyCombo->addItem(
			QStringLiteral("%1（当前）").arg(m_terminalFontFamily), m_terminalFontFamily);
	}
	m_fontFamilyCombo->setMinimumWidth(250);
	m_fontFamilyCombo->setCurrentIndex(qMax(0,
		m_fontFamilyCombo->findData(m_terminalFontFamily)));
	connect(m_fontFamilyCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int index) {
			if (m_popupUpdating || index < 0)
				return;
			m_terminalFontFamily = m_fontFamilyCombo->itemData(index).toString();
			emit preferencesChanged();
		});
	fontFamilyRow->addWidget(m_fontFamilyCombo, 1);
	layout->addLayout(fontFamilyRow);

	auto *fontRow = new QHBoxLayout;
	fontRow->setSpacing(8);
	fontRow->addWidget(new QLabel(QStringLiteral("终端字号："), popup));
	m_fontSizeCombo = new QComboBox(popup);
	m_fontSizeCombo->setObjectName(QStringLiteral("logTerminalFontSize"));
	m_fontSizeCombo->addItem(QStringLiteral("13 磅"), 13);
	m_fontSizeCombo->addItem(QStringLiteral("跟随界面"), 0);
	for (int size = 8; size <= 24; ++size) {
		if (size != 13)
			m_fontSizeCombo->addItem(QStringLiteral("%1 磅").arg(size), size);
	}
	for (int size : {26, 28, 32})
		m_fontSizeCombo->addItem(QStringLiteral("%1 磅").arg(size), size);
	m_fontSizeCombo->setMinimumWidth(250);
	m_fontSizeCombo->setCurrentIndex(qMax(0,
		m_fontSizeCombo->findData(m_terminalFontSize)));
	connect(m_fontSizeCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, [this](int index) {
			if (m_popupUpdating || index < 0)
				return;
			m_terminalFontSize = m_fontSizeCombo->itemData(index).toInt();
			emit preferencesChanged();
		});
	fontRow->addWidget(m_fontSizeCombo, 1);
	layout->addLayout(fontRow);

	auto *shellRow = new QHBoxLayout;
	shellRow->setSpacing(8);
	shellRow->addWidget(new QLabel(QStringLiteral("默认 shell："), popup));
	m_shellCombo = new QComboBox(popup);
	m_shellCombo->setObjectName(QStringLiteral("logShellCombo"));
	m_shellCombo->setEditable(true);
	m_shellCombo->addItems({QString(), QStringLiteral("/bin/bash"),
		QStringLiteral("/bin/sh"), QStringLiteral("/bin/csh"),
		QStringLiteral("/bin/tcsh")});
	m_shellCombo->setMinimumWidth(250);
	m_shellCombo->setCurrentText(m_shellOverrideValue);
	if (m_shellCombo->lineEdit())
		m_shellCombo->lineEdit()->setPlaceholderText(
			QStringLiteral("留空 = 登录 shell（$SHELL）"));
	connect(m_shellCombo, &QComboBox::currentTextChanged, this,
		[this](const QString &text) {
			if (m_popupUpdating)
				return;
			m_shellOverrideValue = text.trimmed();
			emit preferencesChanged();
		});
	shellRow->addWidget(m_shellCombo, 1);
	layout->addLayout(shellRow);

	auto *hint = new QLabel(QStringLiteral(
		"设置立即生效并随设置持久化；“终端打开方式”下一次启动终端生效；"
		"终端字体与字号立即作用于两种内嵌终端；“终端后端”与“默认 shell”下一次打开/重启生效。"), popup);
	hint->setWordWrap(true);
	hint->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(hint);
#endif

	m_settingsPopup = popup;
	updateSwatchSelection();
}

void LogPanel::showSettingsPopup(QWidget *anchor)
{
	buildSettingsPopup();
	m_popupUpdating = true;
	if (m_autoScroll)
		m_autoScroll->setChecked(m_autoScrollEnabled);
	if (m_appendSameSource)
		m_appendSameSource->setChecked(m_appendSameSourceEnabled);
	if (m_shellCombo) {
		const QSignalBlocker blocker(m_shellCombo);
		m_shellCombo->setMinimumWidth(250);
	m_shellCombo->setCurrentText(m_shellOverrideValue);
	}
	if (m_backendCombo) {
		const QSignalBlocker blocker(m_backendCombo);
		const int index = m_backendCombo->findData(m_terminalBackend);
		if (index >= 0)
			m_backendCombo->setCurrentIndex(index);
	}
	if (m_openModeCombo) {
		const QSignalBlocker blocker(m_openModeCombo);
		const int index = m_openModeCombo->findData(m_terminalOpenMode);
		if (index >= 0)
			m_openModeCombo->setCurrentIndex(index);
	}
	if (m_tabsModeCombo) {
		const QSignalBlocker blocker(m_tabsModeCombo);
		const int index = m_tabsModeCombo->findData(m_terminalTabsMode);
		if (index >= 0)
			m_tabsModeCombo->setCurrentIndex(index);
	}
	if (m_fontFamilyCombo) {
		const QSignalBlocker blocker(m_fontFamilyCombo);
		int index = m_fontFamilyCombo->findData(m_terminalFontFamily);
		if (index < 0 && !m_terminalFontFamily.isEmpty()) {
			m_fontFamilyCombo->addItem(
				QStringLiteral("%1（当前）").arg(m_terminalFontFamily), m_terminalFontFamily);
			index = m_fontFamilyCombo->count() - 1;
		}
		m_fontFamilyCombo->setCurrentIndex(qMax(0, index));
	}
	if (m_fontSizeCombo) {
		const QSignalBlocker blocker(m_fontSizeCombo);
		const int index = m_fontSizeCombo->findData(m_terminalFontSize);
		if (index >= 0)
			m_fontSizeCombo->setCurrentIndex(index);
	}
	m_popupUpdating = false;
	updateSwatchSelection();
	m_settingsPopup->adjustSize();
	QWidget *target = anchor ? anchor : m_settingsButton;
	// 居中到当前屏幕：锚在输出坞底部时，弹层容易被坞本身或窗口边缘挡住。
	QScreen *screen = QGuiApplication::screenAt(
		target->mapToGlobal(target->rect().center()));
	if (!screen)
		screen = QGuiApplication::primaryScreen();
	if (screen) {
		const QRect available = screen->availableGeometry();
		QPoint pos = available.center() - m_settingsPopup->rect().center();
		pos.setX(qBound(available.left(), pos.x(),
			available.right() - m_settingsPopup->width() + 1));
		pos.setY(qBound(available.top(), pos.y(),
			available.bottom() - m_settingsPopup->height() + 1));
		m_settingsPopup->move(pos);
	} else {
		m_settingsPopup->move(target->mapToGlobal(
			QPoint(0, target->height() + 2)));
	}
	m_settingsPopup->show();
}

void LogPanel::updateSwatchSelection()
{
	const QColor highlight = palette().color(QPalette::Highlight);
	for (QToolButton *swatch : m_swatchButtons) {
		const QString id = swatch->objectName().section(QLatin1Char('_'), 1);
		const bool checked = id == m_highlightColorId;
		const QColor tint = logHighlightTint(id);
		QString style = QStringLiteral(
			"QToolButton { background: rgba(%1,%2,%3,%4); border: 1px solid rgba(0,0,0,0.15);"
			" border-radius: 4px; }")
			.arg(tint.red()).arg(tint.green()).arg(tint.blue())
			.arg(tint.alpha());
		if (checked)
			style += QStringLiteral(
				"QToolButton { border: 2px solid %1; }").arg(highlight.name());
		swatch->setStyleSheet(style);
		swatch->setChecked(checked);
	}
}

void LogPanel::purgeSource(const QString &source)
{
	const int before = m_records.size();
	m_records.erase(std::remove_if(m_records.begin(), m_records.end(),
		[&source](const LogRecord &record) { return record.source == source; }),
		m_records.end());
	if (m_records.size() != before)
		rebuild();
}

void LogPanel::keepLatestRuns()
{
	// 按 header 切分每个来源的多次运行，只保留最后一次。
	QHash<QString, int> runCounter;
	QHash<QString, int> lastRun;
	QVector<int> runIds(m_records.size(), 0);
	for (int i = 0; i < m_records.size(); ++i) {
		const LogRecord &record = m_records.at(i);
		if (record.header)
			++runCounter[record.source];
		const int id = runCounter.value(record.source);
		runIds[i] = id;
		lastRun[record.source] = id;
	}
	QVector<LogRecord> kept;
	kept.reserve(m_records.size());
	for (int i = 0; i < m_records.size(); ++i) {
		if (runIds.at(i) == lastRun.value(m_records.at(i).source))
			kept.append(m_records.at(i));
	}
	m_records = kept;
	rebuild();
	rebuildSourceFilter();
}

QColor LogPanel::severityColor(const QString &text) const
{
	// 判定与编辑器日志高亮同源（log::severityTier），避免两处口径漂移。
	switch (log::severityTier(text)) {
	case 2:
		return QColor(semanticColorHtml(SemanticTier::Error));
	case 1:
		return QColor(semanticColorHtml(SemanticTier::Warning));
	default:
		return palette().color(QPalette::Text);
	}
}

void LogPanel::appendFormatted(const LogRecord &record)
{
	QTextCursor cursor(m_text->document());
	cursor.movePosition(QTextCursor::End);
	const int scroll = m_text->verticalScrollBar()->value();

	QTextCharFormat stamp;
	stamp.setForeground(QColor(palette().color(QPalette::PlaceholderText)));
	QTextCharFormat format;
	if (record.header) {
		format.setFontWeight(QFont::Bold);
		format.setForeground(QColor(semanticColorHtml(SemanticTier::Info)));
	} else if (record.footer) {
		format.setFontWeight(QFont::Bold);
		format.setForeground(QColor(semanticColorHtml(record.failed
			? SemanticTier::Error : SemanticTier::Success)));
	} else {
		format.setForeground(record.meta ? palette().color(QPalette::Text)
			: severityColor(record.text));
	}

	if (record.header && !m_text->document()->isEmpty())
		cursor.insertText(QStringLiteral("\n"), format);
	if (record.text.isEmpty() && !record.header && !record.footer) {
		cursor.insertText(QStringLiteral("\n"), format);
	} else {
		const QString stampText = QStringLiteral("[%1] ")
			.arg(record.time.toString(QStringLiteral("HH:mm:ss")));
		cursor.insertText(stampText, stamp);
		if (record.header) {
			QString head = record.source;
			if (!record.text.isEmpty() && record.text != record.source)
				head += QStringLiteral(" · ") + record.text;
			cursor.insertText(head, format);
			cursor.insertText(QStringLiteral("\n"), format);
		} else {
			const LinkSpan link = record.footer
				? LinkSpan() : findLocationLink(record, stampText.length());
			if (link.length > 0) {
				const int bodyStart = stampText.length();
				const int matchStart = link.start - bodyStart;
				cursor.insertText(record.text.left(matchStart), format);
				QTextCharFormat linkFormat = format;
				linkFormat.setForeground(palette().color(QPalette::Link));
				linkFormat.setFontUnderline(true);
				cursor.insertText(record.text.mid(matchStart, link.length), linkFormat);
				cursor.insertText(record.text.mid(matchStart + link.length), format);
			} else {
				cursor.insertText(record.text, format);
			}
			QTextBlock lineBlock = cursor.block();
			cursor.insertText(QStringLiteral("\n"), format);
			if (link.length > 0) {
				auto *data = new LogLineData;
				data->file = link.file;
				data->line = link.line;
				data->column = link.column;
				data->start = link.start;
				data->length = link.length;
				lineBlock.setUserData(data);
			}
		}
	}

	if (m_autoScrollEnabled) {
		m_text->moveCursor(QTextCursor::End);
		m_text->ensureCursorVisible();
	} else {
		m_text->verticalScrollBar()->setValue(scroll);
	}
	if (!record.header && !record.footer && record.meta)
		m_metaBlocks.insert(m_text->blockCount() - 2);
	// 命令/目录回显行（meta）不算“问题”，即使命令参数里含 error:/fatal: 字样。
	if (!record.header && !record.footer && !record.meta
		&& log::severityTier(record.text) > 0)
		m_problemBlocks.append(m_text->blockCount() - 2); // 行尾 \n 之后还有一个空块
}

void LogPanel::rebuild()
{
	if (!m_text)
		return;
	m_text->clear();
	m_problemBlocks.clear();
	m_metaBlocks.clear();
	for (const LogRecord &record : m_records) {
		if (matches(record))
			appendFormatted(record);
	}
	updateStatus();
}

void LogPanel::navigateProblem(int direction)
{
	if (m_problemBlocks.isEmpty()) {
		emit notice(QStringLiteral("当前日志里没有错误/警告行"));
		return;
	}
	const int current = m_text->textCursor().blockNumber();
	int target = -1;
	if (direction > 0) {
		for (const int block : m_problemBlocks) {
			if (block > current) {
				target = block;
				break;
			}
		}
		if (target < 0)
			target = m_problemBlocks.first();
	} else {
		for (int i = m_problemBlocks.size() - 1; i >= 0; --i) {
			if (m_problemBlocks.at(i) < current) {
				target = m_problemBlocks.at(i);
				break;
			}
		}
		if (target < 0)
			target = m_problemBlocks.last();
	}
	QTextBlock block = m_text->document()->findBlockByNumber(target);
	if (!block.isValid())
		return;
	QTextCursor cursor(block);
	m_text->setTextCursor(cursor);
	m_text->ensureCursorVisible();
	showProblemHighlight(block);
}

void LogPanel::showProblemHighlight(const QTextBlock &block)
{
	// 高亮底色来自 ⚙ 面板的预置色（默认薄荷），浅色底保留红/粉字对比度。
	QTextEdit::ExtraSelection selection;
	selection.cursor = QTextCursor(block);
	selection.cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
	selection.format.setBackground(logHighlightTint(m_highlightColorId));
	m_text->setExtraSelections({selection});
	QTimer::singleShot(1400, this, &LogPanel::clearProblemHighlight);
}

void LogPanel::clearProblemHighlight()
{
	if (m_text)
		m_text->setExtraSelections({});
}

LogPanel::LocateResult LogPanel::locate(const QString &source, const QString &needle)
{
	if (!m_sourceFilter)
		return LocateResult::SourceMissing;
	const int index = m_sourceFilter->findData(QStringLiteral("src:") + source);
	if (index < 0)
		return LocateResult::SourceMissing;
	m_sourceFilter->setCurrentIndex(index); // 触发按来源精确筛选
	// 问题消息可能是多行原始输出：只用第一行做匹配（日志按行存）。
	const QString key = needle.section(QLatin1Char('\n'), 0, 0).simplified().left(40);
	auto showBlock = [this](QTextBlock block) {
		QTextCursor cursor(block);
		m_text->setTextCursor(cursor);
		m_text->ensureCursorVisible();
		showProblemHighlight(block);
	};
	if (!key.isEmpty()) {
		// 命令回显行里通常也含同样的原文：优先定位到输出行（非 meta）。
		QTextBlock metaMatch;
		for (QTextBlock block = m_text->document()->begin(); block.isValid();
			block = block.next()) {
			if (!block.text().contains(key, Qt::CaseInsensitive))
				continue;
			if (!m_metaBlocks.contains(block.blockNumber())) {
				showBlock(block);
				return LocateResult::Located;
			}
			if (!metaMatch.isValid())
				metaMatch = block;
		}
		if (metaMatch.isValid()) {
			showBlock(metaMatch);
			return LocateResult::Located;
		}
	}
	// 没找到原文：滚到该来源最近一次运行的头行。
	const QTextBlock first = m_text->document()->firstBlock();
	if (first.isValid())
		showBlock(first);
	return LocateResult::TextMissing;
}

void LogPanel::updateStatus()
{
	if (!m_status)
		return;
	QString text = QStringLiteral("共 %1 行 · 上限 20k 行 · 自动滚动%2")
		.arg(m_records.size())
		.arg(m_autoScrollEnabled ? QStringLiteral("开") : QStringLiteral("关"));
	if (m_appendSameSourceEnabled)
		text += QStringLiteral(" · 同源追加");
	m_status->setText(text);
}

void LogPanel::updateRunning()
{
	if (!m_runningLabel)
		return;
	const bool running = !m_activeSources.isEmpty();
	m_runningLabel->setText(running ? QStringLiteral("● 运行中") : QStringLiteral("空闲"));
	m_runningLabel->setStyleSheet(QStringLiteral("color: %1;").arg(
		running ? palette().color(QPalette::Highlight).name()
			: palette().color(QPalette::PlaceholderText).name()));
	if (running != m_runningState) {
		m_runningState = running;
		emit runningChanged(running);
	}
}

bool LogPanel::eventFilter(QObject *watched, QEvent *event)
{
	if (!m_text || watched != m_text->viewport())
		return QWidget::eventFilter(watched, event);
	auto linkAt = [this](const QPoint &pos) -> LogLineData * {
		QTextCursor cursor = m_text->cursorForPosition(pos);
		auto *data = static_cast<LogLineData *>(cursor.block().userData());
		if (!data || data->file.isEmpty())
			return nullptr;
		const int inBlock = cursor.positionInBlock();
		if (inBlock < data->start || inBlock >= data->start + data->length)
			return nullptr;
		return data;
	};
	if (event->type() == QEvent::MouseMove) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		m_text->viewport()->setCursor(linkAt(mouse->pos())
			? Qt::PointingHandCursor : Qt::IBeamCursor);
	} else if (event->type() == QEvent::Leave) {
		m_text->viewport()->setCursor(Qt::IBeamCursor);
	} else if (event->type() == QEvent::MouseButtonRelease) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		if (mouse->button() == Qt::LeftButton) {
			if (LogLineData *data = linkAt(mouse->pos())) {
				emit locationActivated(data->file, data->line, data->column);
				return true;
			}
		}
	}
	return QWidget::eventFilter(watched, event);
}

void LogPanel::saveLog()
{
	const QString path = QFileDialog::getSaveFileName(this,
		QStringLiteral("保存运行日志"),
		QStringLiteral("svedit-log-%1.log").arg(
			QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"))),
		QStringLiteral("日志文件 (*.log *.txt);;所有文件 (*)"));
	if (path.isEmpty())
		return;
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		QMessageBox::warning(this, QStringLiteral("保存日志失败"),
			QStringLiteral("无法写入：%1").arg(path));
		return;
	}
	file.write(m_text->toPlainText().toUtf8());
}

} // namespace svedit
