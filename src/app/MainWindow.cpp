#include <QTreeWidget>
#include "app/SheetView.h"
#include "Diagram.h"
#include "app/MarkdownEditor.h"
#include "app/MediaPreview.h"
#include "compat/StateDirectory.h"
#include "../../standalone/svwave/WaveView.h"
#include "app/MainWindow.h"
#include "app/ProjectWaves.h"
#include "app/EditorTabBar.h"
#include "app/DetachedEditorWindow.h"
#include "app/EncodingRepairDialog.h"
#include "app/ExternalEditor.h"
#include "app/CompareView.h"
#include "app/FolderCompare.h"
#include "diagram/ModuleDiagramWindow.h"
#include "diagram/StateGraphView.h"
#include "diagram/WireUpDialog.h"
#include "diagram/WireUpPlan.h"
#include "diagram/WireSchematic.h"
#include "app/AboutDialog.h"
#include "app/UpdateDialog.h"
#include "app/ChangelogDialog.h"
#include "app/HoverTooltip.h"
#include "app/NotificationDialog.h"
#include "app/P4HistoryDialog.h"
#include "app/P4SubmitDialog.h"
#include "app/ProjectHistoryDialog.h"
#include "app/SearchWindow.h"
#include "app/StartupDialog.h"
#include "app/UsageGuideDialog.h"
#include "auto/VerilogAuto.h"
#include "app/TerminalLauncher.h"
#include "app/Version.h"
#include "tasks/TasksPanel.h"
#include "editor/NumberLiteral.h"
#include "editor/SnippetHighlight.h"
#include "editor/TextTransform.h"
#include "yaml/YamlChecker.h"

#include "app/SignalPathWindow.h"
#include "app/Theme.h"
#include "compat/QtCompat.h"
#include "editor/EditorView.h"
#include "editor/Language.h"
#include "hdl/CodeCompletion.h"
#include "hdl/Preprocessor.h"
#include "input/CandidatePopup.h"
#include "python/PythonOutline.h"
#include "resources/AppIcon.h"
#include "resources/BundledFont.h"
#include "resources/ResourcePaths.h"
#include "resources/FontPolicy.h"
#include "uvm/UvmFieldEditor.h"

#include <QApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QCoreApplication>
#include <QAbstractButton>
#include <QByteArray>
#include <QCheckBox>
#include <QChildEvent>
#include <QClipboard>
#include <QCloseEvent>
#include <QCursor>
#include <QDialog>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QDialogButtonBox>
#include <QShortcut>
#include <QEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMoveEvent>
#include <QResizeEvent>
#include <QInputDialog>
#include <QPlainTextEdit>
#include <QPainter>
#include <QPixmap>
#include <QSplitter>
#include <QStyle>
#include <QUuid>
#include <QPointer>
#include <QPushButton>
#include <QProcess>
#include <QProgressDialog>
#include <QProxyStyle>
#include <QRadioButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QThread>
#include <atomic>
#include <thread>
#include <QTimer>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QIcon>
#include <QKeySequence>
#include <QSize>
#include <QStandardPaths>
#include <QLabel>
#include <QMenu>
#include <QActionGroup>
#include <QMenuBar>
#include <QMessageBox>
#include <QFileDialog>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QThread>
#include <atomic>
#include <thread>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QToolTip>
#include <QUrl>
#include <QUrlQuery>

#include "search/SearchPanel.h"
#include "app/NameInputDialog.h"
#include "hierarchy/HierarchyPanel.h"
#include "issues/IssuesPanel.h"
#include "log/LogPanel.h"
#ifndef Q_OS_WIN
#include "terminal/TerminalPanel.h"
#endif
#include "log/RunLog.h"
#include "clipboard/ClipboardHistory.h"
#include "clipboard/ClipboardPopup.h"
#include "lint/BuiltinLint.h"
#include "lint/LintCleanup.h"
#include "lint/LintRunner.h"
#include "lint/LintTool.h"
#include "uvm/UvmHierarchyPanel.h"
#include "uvm/UvmReceiver.h"
#include "hdl/BuiltinMethods.h"
#include "hdl/CaseGraph.h"
#include "hdl/HdlStructure.h"
#include "hdl/HdlSymbols.h"
#include "hdl/SystemRoutines.h"
#include "outline/OutlinePanel.h"
#include "perforce/Perforce.h"
#include "project/ProjectDialog.h"
#include "project/ProjectWizard.h"
#include "project/LineReference.h"
#include "project/ProjectFile.h"
#include "tree/FileTreePanel.h"

#include <algorithm>
#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifndef Q_OS_WIN
#include <sys/resource.h>
#include <unistd.h>
#endif
#include <cstdio>
#include <functional>

#include <Scintilla.h>

namespace svedit {

namespace {

constexpr int kSnapshotIntervalMs = 10000;
/// 大纲/结构解析的字符闸门：超过就暂停并说明原因（HDL 与 Python 共用同一口径）。
constexpr int kOutlineMaxChars = 2 * 1024 * 1024;
/// 前台每轮外部修改检查的标签数上限；可见标签每轮都查，其余按此上限轮转。
constexpr int kExternalCheckBatch = 8;

/// tabified dock 的 isVisible() 包含非当前页；以该组 QTabBar 的当前项判断实际显示页。
bool dockPageVisible(QDockWidget *dock)
{
	if (!dock || !dock->isVisible() || !dock->widget())
		return false;
	auto *mainWindow = qobject_cast<QMainWindow *>(dock->parentWidget());
	if (!mainWindow)
		return true;
	QList<QDockWidget *> group = mainWindow->tabifiedDockWidgets(dock);
	if (group.isEmpty())
		return true;
	group.append(dock);
	for (const QTabBar *bar : mainWindow->findChildren<QTabBar *>()) {
		QStringList titles;
		for (const QDockWidget *candidate : group)
			titles.append(candidate->windowTitle());
		bool belongsToGroup = false;
		for (int i = 0; i < bar->count(); ++i) {
			if (titles.contains(bar->tabText(i))) {
				belongsToGroup = true;
				break;
			}
		}
		if (belongsToGroup)
			return bar->tabText(bar->currentIndex()) == dock->windowTitle();
	}
	return true;
}

/// 进程累计 CPU 时间（微秒，含全部线程）：衡量解析的平均并行度。
qint64 processCpuMicros()
{
#ifndef Q_OS_WIN
	struct rusage usage;
	if (getrusage(RUSAGE_SELF, &usage) != 0)
		return -1;
	return (qint64(usage.ru_utime.tv_sec) + usage.ru_stime.tv_sec) * 1000000
		+ usage.ru_utime.tv_usec + usage.ru_stime.tv_usec;
#else
	return -1;
#endif
}

/// 批量读盘/解码：文件 IO 与 UTF-8 校验放工作线程，结果回到调用线程统一套标签。
QVector<PreparedLoad> prepareLoads(const QStringList &paths)
{
	QVector<PreparedLoad> prepared(paths.size());
	const int workers = std::clamp(QThread::idealThreadCount(), 1, 8);
	if (paths.size() <= 1 || workers <= 1) {
		for (int i = 0; i < paths.size(); ++i)
			prepared[i] = DocumentService::prepareLoad(paths[i], true);
		return prepared;
	}
	std::atomic<int> next{0};
	std::vector<std::thread> pool;
	pool.reserve(static_cast<size_t>(workers));
	for (int t = 0; t < workers; ++t) {
		pool.emplace_back([&] {
			while (true) {
				const int i = next.fetch_add(1);
				if (i >= paths.size())
					break;
				prepared[i] = DocumentService::prepareLoad(paths[i], true);
			}
		});
	}
	for (auto &thread : pool)
		thread.join();
	return prepared;
}

qint64 currentRssBytes()
{
#ifndef Q_OS_WIN
	QFile file(QStringLiteral("/proc/self/statm"));
	if (!file.open(QIODevice::ReadOnly))
		return -1;
	const QList<QByteArray> fields = file.readAll().simplified().split(' ');
	if (fields.size() < 2)
		return -1;
	bool ok = false;
	const qint64 pages = fields.at(1).toLongLong(&ok);
	if (!ok)
		return -1;
	const long pageSize = sysconf(_SC_PAGESIZE);
	return pages * qint64(pageSize > 0 ? pageSize : 4096);
#else
	return -1;
#endif
}

qint64 peakRssBytes()
{
	QFile file(QStringLiteral("/proc/self/status"));
	if (!file.open(QIODevice::ReadOnly))
		return -1;
	for (const QByteArray &line : file.readAll().split('\n')) {
		if (!line.startsWith("VmHWM:"))
			continue;
		const QList<QByteArray> fields = line.simplified().split(' ');
		if (fields.size() < 2)
			return -1;
		bool ok = false;
		const qint64 kb = fields.at(1).toLongLong(&ok);
		return ok ? kb * 1024 : -1;
	}
	return -1;
}

QString formatMegabytes(qint64 bytes)
{
	return bytes < 0 ? QStringLiteral("—")
		: QStringLiteral("%1 MB").arg(double(bytes) / (1024.0 * 1024.0), 0, 'f', 0);
}

/// 解析耗时/资源：wall 与 CPU 都从同一起点算，UVM 用 -1 表示未跑（后台中或未启用）。
QString parseCostSummary(qint64 wallMs, qint64 indexMs, qint64 uvmMs,
	qint64 cpuMicros, int fileCount)
{
	QString text = QStringLiteral("项目解析完成：%1 s").arg(wallMs / 1000.0, 0, 'f', 1);
	if (uvmMs >= 0)
		text += QStringLiteral("（层次 %1 s + UVM %2 s）")
			.arg(indexMs / 1000.0, 0, 'f', 1).arg(uvmMs / 1000.0, 0, 'f', 1);
	text += QStringLiteral(" · %1 个文件").arg(fileCount);
	text += QStringLiteral(" · 内存 %1（峰值 %2）")
		.arg(formatMegabytes(currentRssBytes()), formatMegabytes(peakRssBytes()));
	if (cpuMicros > 0 && wallMs > 0) {
		text += QStringLiteral(" · CPU 平均 %1 核")
			.arg(double(cpuMicros) / 1000.0 / double(wallMs), 0, 'f', 1);
	}
	return text;
}

/// 影子只在 UVM 索引期间需要：清空并尽量把页还给系统（glibc 默认会把页留在 arena）。
void releaseShadowCache(QHash<QString, QString> *shadows)
{
	if (!shadows)
		return;
	shadows->clear();
	shadows->squeeze();
#ifdef __GLIBC__
	malloc_trim(0);
#endif
}

/// 主窗口自身的停靠/分隔条样式：运行时切主题要整串重建，不能留给
/// QStyleSheetStyle 缓存旧的 palette() 解析结果。
QString mainWindowStyleSheet(const QPalette &palette) {
	return QStringLiteral(
		"QMainWindow::separator { background: %1; width: 6px; height: 6px; }"
		"QMainWindow::separator:hover { background: %2; }"
		"QDockWidget { border: 1px solid %3; }"
		"QDockWidget::title { background: %4; border-bottom: 1px solid %1;"
		" padding: 4px 8px; }"
		"QSplitter::handle { background: %1; }"
		"QSplitter::handle:horizontal { width: 5px; }"
		"QSplitter::handle:vertical { height: 5px; }"
		"QSplitter::handle:hover { background: %2; }"
		// 下拉框：平台样式（DTK）会按系统主题画 QComboBox，不跟着应用调色板走，
		// 于是设置页里出现「别的输入框是主题色、下拉框是系统灰」的错配。这里显式给底色，
		// 不写 ::drop-down / ::down-arrow，箭头仍由基础样式绘制。
		"QComboBox { background: %5; color: %6; border: 1px solid %3;"
		" border-radius: 4px; padding: 2px 6px; }"
		"QComboBox:disabled { color: %7; }"
		"QComboBox QAbstractItemView { background: %5; color: %6;"
		" border: 1px solid %3; selection-background-color: %2;"
		" selection-color: %8; outline: none; }"
		// 按钮同理：平台样式在深色主题下仍按系统色画 QPushButton / QToolButton 的常态与悬停底，
		// 设置页与通知窗里就会出现「深底上一块浅灰胶囊」。这里给显式的四态底色。
		"QPushButton { background: %9; color: %6; border: 1px solid %3;"
		" border-radius: 4px; padding: 4px 10px; }"
		"QPushButton:hover { background: %10; }"
		"QPushButton:pressed { background: %11; }"
		"QPushButton:checked { background: %2; color: %8; }"
		"QPushButton:disabled { background: %12; color: %7; }"
		"QToolButton { border-radius: 4px; }"
		"QToolButton:hover { background: %10; }"
		"QToolButton:pressed { background: %11; }"
		"QToolButton:disabled { color: %7; }")
		.arg(palette.color(QPalette::Midlight).name(),
			palette.color(QPalette::Highlight).name(),
			palette.color(QPalette::Mid).name(),
			palette.color(QPalette::Button).name(),
			palette.color(QPalette::Base).name(),
			palette.color(QPalette::Text).name(),
			mutedTextColor(palette).name(),
			palette.color(QPalette::HighlightedText).name(),
			palette.color(QPalette::Button).name(),
			hoverFillColor(palette).name(),
			pressedFillColor(palette).name(),
			palette.color(QPalette::Window).name());
}

/// 追踪树单页行数与“还有更多”的增量。
constexpr int kTracePopupRowLimit = 40;
constexpr int kTracePopupRowStep = 40;

/// 终端程序：环境变量 SVEDIT_TERMINAL 优先，其次设置页，空则交给桌面自动选择。
QString terminalProgramOverride(const AppSettings &settings) {
	const QString env = qEnvironmentVariable("SVEDIT_TERMINAL").trimmed();
	return env.isEmpty() ? settings.externalTerminal : env;
}

/// 工具栏专用样式：压掉样式自带的按钮边距与项间距。
/// 只改像素度量，绘制仍走当前平台样式，主题切换不受影响。
class CompactToolBarStyle : public QProxyStyle {
public:
	int pixelMetric(PixelMetric metric, const QStyleOption *option,
		const QWidget *widget) const override {
		switch (metric) {
		case PM_ButtonMargin:
			return 3;
		case PM_ToolBarItemSpacing:
			return 1;
		case PM_ToolBarItemMargin:
			return 0;
		case PM_ToolBarFrameWidth:
			return 0;
		default:
			return QProxyStyle::pixelMetric(metric, option, widget);
		}
	}
};

/// 自绘小箭头：QTabBar 的滚动按钮用 arrowType 绘制，图标尺寸不受 setIconSize 控制。
QIcon scrollChevronIcon(bool left, const QColor &color) {
	constexpr int kLogical = 12;
	constexpr int kScale = 2;
	QPixmap pixmap(kLogical * kScale, kLogical * kScale);
	pixmap.setDevicePixelRatio(kScale);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	QPen pen(color);
	pen.setWidthF(1.4);
	pen.setCapStyle(Qt::RoundCap);
	pen.setJoinStyle(Qt::RoundJoin);
	painter.setPen(pen);
	if (left) {
		painter.drawLine(QPointF(7.5, 3.0), QPointF(4.0, 6.0));
		painter.drawLine(QPointF(4.0, 6.0), QPointF(7.5, 9.0));
	} else {
		painter.drawLine(QPointF(4.5, 3.0), QPointF(8.0, 6.0));
		painter.drawLine(QPointF(8.0, 6.0), QPointF(4.5, 9.0));
	}
	return QIcon(pixmap);
}

/// 停靠面板标题栏按钮：部分 Qt6 样式按 PM_SmallIconSize 绘制内置图标，会缩成小点。
QIcon dockButtonIcon(bool close, const QColor &color) {
	constexpr int kLogical = 14;
	constexpr int kScale = 2;
	QPixmap pixmap(kLogical * kScale, kLogical * kScale);
	pixmap.setDevicePixelRatio(kScale);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	QPen pen(color);
	pen.setWidthF(1.4);
	pen.setCapStyle(Qt::RoundCap);
	painter.setPen(pen);
	if (close) {
		painter.drawLine(QPointF(4.0, 4.0), QPointF(10.0, 10.0));
		painter.drawLine(QPointF(10.0, 4.0), QPointF(4.0, 10.0));
	} else {
		painter.drawRect(QRectF(3.5, 4.0, 7.0, 6.0));
	}
	return QIcon(pixmap);
}

/// 标签栏滚动按钮：Qt6 用 arrowType 画大箭头，换成固定 12px 的自绘图标。
/// 该函数可重复调用；已经是自绘状态时直接返回，避免布局事件里反复触发更新。
void applyScrollButtonStyle(QToolButton *button, bool force = false) {
	if (!button)
		return;
	const QString name = button->objectName();
	if (name != QLatin1String("ScrollLeftButton")
		&& name != QLatin1String("ScrollRightButton"))
		return;
	if (!force && button->arrowType() == Qt::NoArrow && button->iconSize() == QSize(12, 12))
		return;
	button->setArrowType(Qt::NoArrow);
	button->setIcon(scrollChevronIcon(name == QLatin1String("ScrollLeftButton"),
		button->palette().color(QPalette::WindowText)));
	button->setIconSize(QSize(12, 12));
}

QString canonicalPath(const QString &path) {
	if (path.isEmpty())
		return QString();
	return QFileInfo(path).absoluteFilePath();
}

QString fileNameOrUntitled(const QString &path) {
	return path.isEmpty() ? QStringLiteral("未命名") : QFileInfo(path).fileName();
}

QString classContextAt(const QString &text, int line) {
	const hdl::HdlDocument document = hdl::parseHdl(text);
	const hdl::HdlUnit *unit = hdl::unitAtLine(document, std::max(0, line));
	return unit && unit->kind == QLatin1String("class") ? unit->name : QString();
}

hdl::SymbolLocation classLocation(const uvm::UvmClass &unit, hdl::SymbolKind kind,
	const QString &detail) {
	hdl::SymbolLocation location;
	location.kind = kind;
	location.symbol = unit.name;
	location.detail = detail.isEmpty() ? QStringLiteral("class %1").arg(unit.name) : detail;
	location.file = unit.file;
	location.line = unit.line;
	location.column = 0;
	return location;
}

hdl::SymbolLocation memberLocation(const uvm::UvmClass *owner, const QString &symbol,
	const uvm::UvmIndex &index) {
	if (!owner)
		return hdl::SymbolLocation();
	for (const uvm::UvmClass *candidate : index.classChain(owner)) {
		for (const uvm::Method &method : candidate->methods) {
			if (method.name != symbol)
				continue;
			hdl::SymbolLocation location;
			location.kind = hdl::SymbolKind::UvmMethod;
			location.symbol = symbol;
			location.detail = QStringLiteral("%1::%2 · %3")
				.arg(candidate->name, method.name, method.kind);
			location.file = candidate->file;
			location.line = method.line;
			location.column = method.column;
			return location;
		}
		for (const uvm::Member &member : candidate->members) {
			if (member.name != symbol)
				continue;
			hdl::SymbolLocation location;
			location.kind = hdl::SymbolKind::UvmMember;
			location.symbol = symbol;
			location.detail = QStringLiteral("%1::%2 · %3")
				.arg(candidate->name, member.name, member.type);
			location.file = candidate->file;
			location.line = member.line;
			location.column = member.column;
			return location;
		}
	}
	return hdl::SymbolLocation();
}

hdl::SymbolLocation resolveUvmSymbol(const uvm::UvmIndex &index, const QString &symbol,
	const QString &currentClassName, const QString &file, const QString &text, int line,
	const uvm::ReceiverExpression &receiver) {
	const uvm::UvmClass *current = currentClassName.isEmpty() ? nullptr
		: index.findClass(currentClassName, file);
	if (receiver.found) {
		const uvm::ReceiverResolution resolved = uvm::resolveReceiver(index, text, line,
			current, file, receiver);
		if (resolved.resolved)
			return memberLocation(resolved.type, symbol, index);
		return hdl::SymbolLocation();
	}
	if (symbol == QLatin1String("super") && current) {
		const uvm::UvmClass *base = index.findClass(current->baseName, file);
		if (base)
			return classLocation(*base, hdl::SymbolKind::UvmClass,
				QStringLiteral("基类 %1").arg(base->name));
	}
	if (symbol == QLatin1String("this") && current)
		return classLocation(*current, hdl::SymbolKind::UvmClass,
			QStringLiteral("当前类 %1").arg(current->name));

	const uvm::UvmClass *byName = index.findClass(symbol, file);
	if (byName)
		return classLocation(*byName, hdl::SymbolKind::UvmClass,
			QStringLiteral("class %1").arg(byName->name));

	return memberLocation(current, symbol, index);
}

/// SVEDIT_STATE_DIR：把恢复快照与会话重定向到指定目录（测试隔离与便携模式用）。
QString stateDirOverride() {
	return stateDirectoryOverride();
}

QString recoveryRootOverride() {
	const QString base = stateDirOverride();
	return base.isEmpty() ? QString() : QDir(base).filePath(QStringLiteral("recovery"));
}

QString sessionPathOverride() {
	const QString base = stateDirOverride();
	return base.isEmpty() ? QString() : QDir(base).filePath(QStringLiteral("session.json"));
}

/// 大工程分析进度：按阶段/文件更新，30ms 内不重复刷界面；测试环境不弹窗。
/// 不提供取消按钮：分析阶段没有事务边界，取消后仍需重新加载整个项目。
class ProjectProgressReporter {
public:
	ProjectProgressReporter(QWidget *parent, const QString &title) {
		if (qEnvironmentVariableIsSet("SVEDIT_TESTS"))
			return;
		m_dialog = new QProgressDialog(QStringLiteral("正在准备项目分析…"), QString(),
			0, 0, parent);
		m_dialog->setWindowTitle(title);
		m_dialog->setWindowModality(Qt::WindowModal);
		m_dialog->setCancelButton(nullptr);
		m_dialog->setMinimumDuration(300);
		m_dialog->setAutoClose(false);
		m_dialog->setAutoReset(false);
		m_dialog->setMinimumWidth(420);
		m_dialog->setValue(0);
		m_clock.start();
	}

	~ProjectProgressReporter() { finish(); }

	project::ProgressCallback callback() {
		return [this](const QString &stage, int current, int total) {
			return update(stage, current, total);
		};
	}

	void finish() {
		if (!m_dialog)
			return;
		if (m_dialog->maximum() > 0)
			m_dialog->setValue(m_dialog->maximum());
		m_dialog->close();
		delete m_dialog;
		m_dialog = nullptr;
	}

private:
	bool update(const QString &stage, int current, int total) {
		if (!m_dialog)
			return true;
		if (m_clock.isValid() && m_clock.elapsed() < 30 && current != total)
			return true;
		if (m_clock.isValid())
			m_clock.restart();
		m_dialog->setLabelText(stage);
		if (total > 0) {
			if (m_dialog->maximum() != total)
				m_dialog->setMaximum(total);
			m_dialog->setValue(std::clamp(current, 0, total));
		} else {
			m_dialog->setRange(0, 0);
		}
		QCoreApplication::processEvents();
		return true;
	}

	QProgressDialog *m_dialog = nullptr;
	QElapsedTimer m_clock;
};

/// 同名模块重复定义时的披露文案（只有一条定义返回空）。
/// 「用第一个」是索引既有约定，但静默生效会让用户以为跳错是自己看漏：这里把
/// 命中位置与其余候选一起说出来，完整清单仍看层次面板的项目提示。
QString duplicateModuleNote(const QString &module,
	const QVector<project::ProjectIndex::Definition> &definitions) {
	if (definitions.size() <= 1)
		return QString();
	auto at = [](const project::ProjectIndex::Definition &definition) {
		return QStringLiteral("%1:%2").arg(QFileInfo(definition.file).fileName())
			.arg(definition.line + 1);
	};
	QStringList others;
	for (int i = 1; i < definitions.size() && i <= 3; ++i)
		others << at(definitions.at(i));
	if (definitions.size() > 4)
		others << QStringLiteral("…");
	return QStringLiteral("%1 重复定义 %2 处，用 %3；另有 %4")
		.arg(module).arg(definitions.size()).arg(at(definitions.first()))
		.arg(others.join(QStringLiteral("、")));
}

} // namespace

MainWindow::MainWindow(QWidget *parent)
	: QMainWindow(parent)
	, m_recovery(recoveryRootOverride())
	, m_session(sessionPathOverride()) {
	m_instanceToken = QUuid::createUuid().toString(QUuid::Id128);
	// 自动化测试默认不弹启动窗口；需要验证时由测试显式开启。
	m_startupChooserEnabled = !qEnvironmentVariableIsSet("SVEDIT_TESTS");
	m_systemUiFont = QApplication::font();
	m_systemUiPalette = QApplication::palette();
	setWindowTitle(QStringLiteral("SVEdit — M1 开发版"));
	setWindowIcon(AppIcon::icon());
	// 文件可以直接拖进窗口打开；编辑区由 Scintilla 的 URL 拖放接管，
	// 这里的窗口级接收兜住工具栏、停靠面板与状态栏等没有接收者的区域。
	setAcceptDrops(true);
	// 停靠面板的统一边框与可抓取分隔条：显式写主题色，切主题时整串重建。
	setStyleSheet(mainWindowStyleSheet(m_systemUiPalette));

	m_editorSplit = new QSplitter(Qt::Horizontal, this);
	m_editorSplit->setObjectName(QStringLiteral("editorSplit"));
	m_editorSplit->setChildrenCollapsible(false);
	m_tabs = createEditorGroup();
	m_editorSplit->addWidget(m_tabs);
	m_activeTabs = m_tabs;
	m_pathBar = new PathBar(this);
	connect(m_pathBar, &PathBar::driverStepRequested, this, &MainWindow::visitDriverStep);
	auto *central = new QWidget(this);
	auto *centralLayout = new QVBoxLayout(central);
	centralLayout->setContentsMargins(0, 0, 0, 0);
	centralLayout->setSpacing(0);
	centralLayout->addWidget(m_editorSplit, 1);
	m_gvimBar = new QWidget(central);
	m_gvimBar->setObjectName(QStringLiteral("gvimStatusBar"));
	m_gvimBar->setStyleSheet(QStringLiteral(
		"QWidget#gvimStatusBar { background: #252a34; }"
		"QLabel { color: #d8e0ec; padding: 2px 8px; }"
		"QLabel#gvimModeLabel { color: #9cdcfe; font-weight: 700; }"
		"QLabel#gvimDetailLabel { color: #e8edf6; }"));
	auto *gvimLayout = new QHBoxLayout(m_gvimBar);
	gvimLayout->setContentsMargins(0, 0, 0, 0);
	gvimLayout->setSpacing(0);
	m_gvimModeLabel = new QLabel(m_gvimBar);
	m_gvimModeLabel->setObjectName(QStringLiteral("gvimModeLabel"));
	m_gvimInfoLabel = new QLabel(m_gvimBar);
	m_gvimInfoLabel->setObjectName(QStringLiteral("gvimInfoLabel"));
	m_gvimDetailLabel = new QLabel(m_gvimBar);
	m_gvimDetailLabel->setObjectName(QStringLiteral("gvimDetailLabel"));
	const QFont gvimFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	m_gvimModeLabel->setFont(gvimFont);
	m_gvimInfoLabel->setFont(gvimFont);
	m_gvimDetailLabel->setFont(gvimFont);
	m_gvimDetailLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_gvimDetailLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	gvimLayout->addWidget(m_gvimModeLabel);
	gvimLayout->addWidget(m_gvimInfoLabel);
	gvimLayout->addWidget(m_gvimDetailLabel, 1);
	m_gvimBar->hide();
	centralLayout->addWidget(m_gvimBar);
	centralLayout->addWidget(m_pathBar);
	setCentralWidget(central);

	connect(m_pathBar, &PathBar::directoryActivated, this,
		[this](const QString &path) { navigateWorkspace(path); });
	connect(m_pathBar, &PathBar::fileActivated, this, &MainWindow::showFileSwitcher);
	connect(m_pathBar, &PathBar::copyRequested, this, [this] {
		const QString text = m_pathBar->copyText();
		if (text.isEmpty())
			return;
		QApplication::clipboard()->setText(text);
		onNotice(QStringLiteral("已复制：%1").arg(text));
	});
	connect(m_pathBar, &PathBar::modeChanged, this, [this](PathBar::Mode) {
		if (m_pathBar->mode() == PathBar::Mode::Hierarchy) {
			m_pathLocked = false;
			m_pathActiveIndex = -1;
		}
		updatePathBar();
	});
	connect(m_pathBar, &PathBar::upRequested, this, &MainWindow::pathBarUp);
	connect(m_pathBar, &PathBar::enterRequested, this, &MainWindow::pathBarEnter);
	connect(m_pathBar, &PathBar::hierarchySegmentActivated, this,
		&MainWindow::activateHierarchySegment);
	connect(m_pathBar, &PathBar::hierarchyChooserRequested, this,
		&MainWindow::showHierarchyChooser);
	connect(m_pathBar, &PathBar::submoduleActivated, this,
		&MainWindow::enterPathSubmodule);


	m_input.setEngine(&m_engine);
	m_engine.setUserStore(&m_pinyinUserStore);

	QString settingsError;
	m_settings = m_settingsStore.load(&settingsError);
	m_notifications.setPath(QFileInfo(m_settingsStore.path()).absolutePath()
		+ QStringLiteral("/notifications.json"));
	m_notifications.setLimits(m_settings.notificationMaxCount,
		m_settings.notificationMaxAgeDays);
	m_notifications.load();

	initializeTemplateLibrary();
	initializeLintTools();

	createActions();
	// 左下角归左栏，底部 dock 区从编辑区左缘开始，不横穿到左栏下方。
	setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
	createFileTreePanel(); // 先建 dock，让“文件树”开关能进视图菜单
	createHierarchyPanel();
	m_waveDock = new QDockWidget(QStringLiteral("项目波形"), this);
	m_waveDock->setObjectName("projectWaveDock");
	m_waveFiles = new ProjectWaves(m_waveDock);
	m_waveDock->setWidget(m_waveFiles);
	m_waveDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	addDockWidget(Qt::LeftDockWidgetArea, m_waveDock);
	tabifyDockWidget(m_fileTreeDock, m_waveDock);
	m_waveDock->hide();
	connect(m_waveFiles, &ProjectWaves::openRequested, this, &MainWindow::openWaveLayout);
	createUvmPanel();
	createOutlinePanel();
	createDiagramDock();
	createTasksPanel();
	createIssuesPanel();
	createMenus();
	createToolBar();
	createFlowWorkspace();
	for (QDockWidget *dock : leftDocks()) {
		connect(dock, &QDockWidget::visibilityChanged, this,
			[this](bool) { updateLeftDockState(); });
	}
	syncLeftDockAction();
	createStatusBar();
	createSearchPanel();
	m_hierarchy->setInputController(&m_input);
	m_hierarchy->setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	m_uvmPanel->setInputController(&m_input);
	m_uvmPanel->setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	m_outline->setInputController(&m_input);
	m_outline->setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	// 文件树与搜索面板共用同一个工作目录：搜索面板是根目录的唯一编辑入口
	connect(m_searchPanel, &SearchPanel::rootPathChanged, this, [this](const QString &path) {
		if (!m_fileTree->setRootDirectory(path)) {
			onNotice(QStringLiteral("文件树无法打开目录：%1").arg(path));
			return;
		}
		// 规范化后的路径写入设置；搜索面板的“浏览…”与菜单“打开目录…”走同一条路径
		const QString canonical = m_fileTree->rootDirectory();
		if (m_settings.workspaceRoot != canonical) {
			m_settings.workspaceRoot = canonical;
			if (!m_hasProject && !m_waveDock->isHidden()) m_waveFiles->scan(canonical);
			saveSettings();
		}
	});
	// 恢复上次工作目录；不存在时保留设置但不改动文件树
	if (!m_settings.workspaceRoot.isEmpty()) {
		if (QFileInfo(m_settings.workspaceRoot).isDir())
			setWorkspaceRoot(m_settings.workspaceRoot);
		else
			onNotice(QStringLiteral("上次的工作目录已不存在：%1").arg(m_settings.workspaceRoot));
	}
	refreshOutline();
	wireInput();
	wireSearch();
	connect(&m_pinyinUserStore, &PinyinUserStore::errorOccurred, this, &MainWindow::onNotice);
	// 小体积个人状态启动即加载，管理窗口不必启用/加载基础词库。
	const QDir learningDir(QFileInfo(SettingsStore::defaultPath()).absolutePath());
	if (!QDir().mkpath(learningDir.absolutePath()))
		onNotice(QStringLiteral("无法创建本地学习目录：%1").arg(learningDir.absolutePath()));
	else
		m_pinyinUserStore.load(learningDir.filePath(QStringLiteral("pinyin_learning.json")));
	// 启动时把持久化的快捷键/显示/输入偏好真正应用到动作与面板（此前只在设置对话框确认时应用）。
	applySettings(m_settings);
	// 恢复上次的停靠布局/主窗口几何；恢复期间不触发保存，避免原样回写。
	restoreWindowLayout();
	auto installFlow = [this] {
		insertToolBar(m_toolBar, m_flowBar);
		insertToolBarBreak(m_toolBar);
		m_flowBar->show();
		syncFlowLayout();
	};
	if (m_settings.layoutHasFlowBar) {
		syncFlowLayout();
	} else if (m_settings.windowState.isEmpty()) {
		installFlow();
	} else {
		// Cocoa 首次显示时还会应用旧布局。等它完成再插入新栏，避免两栏重叠。
		m_flowBar->hide();
		QTimer::singleShot(0, this, installFlow);
	}
	installDockLayoutTracking();
	tuneDockChrome();
	m_layoutRestored = true;
	// 首次启动（没有已保存布局）给文件树留出三列可读宽度；已有布局尊重用户调整。
	if (!qEnvironmentVariableIsSet("SVEDIT_TESTS") && m_settings.windowState.isEmpty()
		&& m_fileTreeDock) {
		QTimer::singleShot(0, this, [this] {
			if (m_fileTreeDock)
				resizeDocks({m_fileTreeDock}, {320}, Qt::Horizontal);
		});
	}

	// 词库按需加载：拼音默认关闭，启动时装载 18.5 万条会白白占用几十 MB RSS。
	// 路径缺失时仍允许点击开关，第一次启用会给出明确失败原因。
	if (ResourcePaths::pinyinDictionaryFile().isEmpty())
		onNotice(QStringLiteral("未找到内置词库文件，启用拼音时会提示"));

	if (!BundledFont::isAvailable())
		onNotice(QStringLiteral("随包字体加载失败，已回退系统等宽字体：") + BundledFont::install().failureReason);

	// 崩溃快照：只写用户状态目录，不自动覆写源文件
	m_snapshotTimer = new QTimer(this);
	m_snapshotTimer->setInterval(kSnapshotIntervalMs);
	connect(m_snapshotTimer, &QTimer::timeout, this, &MainWindow::snapshotDirtyDocuments);
	m_snapshotTimer->start();

	// 打开文档的外部修改监控：只在前台（激活且未最小化）轮询；失焦/最小化停表，
	// 回到前台先全量补查一轮，之后每 1.5 秒最多查 8 个标签（可见页优先，其余轮转）。
	// 未变化时只做 stat；变化内容连续两轮一致才处理，避免载入正在写入的半截文件。
	m_externalTimer = new QTimer(this);
	m_externalTimer->setInterval(1500);
	connect(m_externalTimer, &QTimer::timeout, this, [this] {
		runExternalCheck(false, true, false);
	});

	// 编辑停顿后记一个位置历史点；连续敲键不会每个字符都占一条。
	m_historyTimer = new QTimer(this);
	m_historyTimer->setSingleShot(true);
	m_historyTimer->setInterval(1200);
	connect(m_historyTimer, &QTimer::timeout, this, &MainWindow::recordCurrentLocation);

	m_layoutTimer = new QTimer(this);
	m_layoutTimer->setSingleShot(true);
	m_layoutTimer->setInterval(600);
	connect(m_layoutTimer, &QTimer::timeout, this, &MainWindow::saveWindowLayout);

	// 大纲信号循环：每次跳转重新计时；超时、ESC 或点击大纲外都会退出循环。
	m_signalCycleTimer = new QTimer(this);
	m_signalCycleTimer->setSingleShot(true);
	m_signalCycleTimer->setInterval(std::max(1, m_settings.signalCycleTimeoutSeconds) * 1000);
	connect(m_signalCycleTimer, &QTimer::timeout, this, [this] { resetSignalCycle(true); });
	qApp->installEventFilter(this);

	// 窗口显示后再询问：不再自动加载上次项目/会话，避免大工程在启动阶段卡住。
	// Cocoa dispatches Finder's initial file request on the first event-loop pass.
	// A modal chooser started before that can defer delivery until it closes.
	int startupDelay = 0;
#ifdef Q_OS_MACOS
	if (m_startupChooserEnabled)
		startupDelay = 250;
#endif
	if (m_settings.autoCheckUpdates && !qEnvironmentVariableIsSet("SVEDIT_TESTS"))
		QTimer::singleShot(3000, this, [this] {
			if (m_settings.autoCheckUpdates) checkForUpdates(true);
		});
	QTimer::singleShot(startupDelay, this, [this] {
		if (m_restoreOnStartup && m_startupChooserEnabled && !m_hasProject
			&& m_tabList.isEmpty()) {
			offerStartupChooser();
		}
		if (m_restoreOnStartup) {
			offerRecovery();
			tuneDockChrome();
		}
		if (m_tabList.isEmpty())
			addDocumentTab(QString());
		recordCurrentLocation();
		updateHistoryActions();
	});
}

MainWindow::~MainWindow() {
	// 弹层是顶层 Popup：先于成员析构销毁，避免收尾重绘读到已释放的剪贴板历史。
	delete m_clipboardPopup;
	m_clipboardPopup = nullptr;
	// 通知容器仍存活时完成最后刷新；随后 store 析构兜底不得回调已析构的成员。
	m_pinyinUserStore.flush();
	// QWidget 基类析构会关闭 dock 并再发 visibilityChanged；必须先断开 dock 入站连接，
	// 否则此时 MainWindow 的 QList/布尔成员已析构，槽函数会访问失效成员。
	disconnect(&m_pinyinUserStore, nullptr, this, nullptr);
	for (QDockWidget *dock : findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
		disconnect(dock, nullptr, this, nullptr);
}

void MainWindow::createActions() {
	// 内置输入只提供中文拼音；英文由基础键盘提供，所以这里只有一个开关，
	// 默认关闭 = 键盘完全交回系统输入法（目标计划 R15）。工具栏按钮显示“中/En”。
	m_actBuiltinPinyin = new QAction(QStringLiteral("En"), this);
	m_actBuiltinPinyin->setObjectName(QStringLiteral("actionBuiltinPinyin"));
	m_actBuiltinPinyin->setIconText(QStringLiteral("En"));
	m_actBuiltinPinyin->setCheckable(true);
	m_actBuiltinPinyin->setChecked(false);
	m_actBuiltinPinyin->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Space")));
	m_actBuiltinPinyin->setToolTip(QStringLiteral(
		"内置拼音：关（按钮显示 En）。点击开启后系统输入法让路，字母进内置拼音。"));

	m_actOpen = new QAction(QStringLiteral("打开…"), this);
	m_actOpen->setShortcut(QKeySequence::Open);
	connect(m_actOpen, &QAction::triggered, this, &MainWindow::openFile);

	m_actOpenFolder = new QAction(QStringLiteral("打开目录…(&O)"), this);
	m_actOpenFolder->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+O")));
	m_actOpenFolder->setToolTip(QStringLiteral("选择工作目录（文件树与工程搜索共用），下次启动自动恢复"));
	connect(m_actOpenFolder, &QAction::triggered, this, &MainWindow::openFolderDialog);

	m_actNewProject = new QAction(QStringLiteral("新建项目…(&N)"), this);
	m_actNewProject->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+N")));
	m_actNewProject->setToolTip(QStringLiteral("新建 EDA 文本格式的 .svedit-project 并打开"));
	connect(m_actNewProject, &QAction::triggered, this, &MainWindow::newProject);

	m_actOpenProject = new QAction(QStringLiteral("打开项目…(&P)"), this);
	m_actOpenProject->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+P")));
	m_actOpenProject->setToolTip(QStringLiteral("打开 .svedit-project，按文件列表构建模块层次"));
	connect(m_actOpenProject, &QAction::triggered, this, &MainWindow::openProjectDialog);

	m_actDoubleClickDrive = new QAction(QStringLiteral("双击信号追踪驱动"), this);
	m_actDoubleClickDrive->setObjectName(QStringLiteral("actionDoubleClickDrive"));
	m_actDoubleClickDrive->setCheckable(true);
	m_actDoubleClickDrive->setEnabled(false);
	m_actDoubleClickDrive->setStatusTip(QStringLiteral("双击追踪驱动，Shift + 双击查看负载。仅对当前项目生效"));
	connect(m_actDoubleClickDrive, &QAction::triggered, this, [this](bool enabled) {
		const QString key = project::canonicalHistoryPath(m_project.config.filePath);
		if (enabled == m_project.config.doubleClickDrive)
			m_settings.doubleClickDriveOverrides.remove(key);
		else
			m_settings.doubleClickDriveOverrides.insert(key, enabled);
		saveSettings();
	});

	m_actEditProject = new QAction(QStringLiteral("编辑项目文件…(&E)"), this);
	m_actEditProject->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+E")));
	m_actEditProject->setEnabled(false);
	connect(m_actEditProject, &QAction::triggered, this, [this] {
		if (m_hasProject)
			openPath(m_project.config.filePath);
	});

	m_actOpenFileList = new QAction(QStringLiteral("打开文件列表…(&L)"), this);
	m_actOpenFileList->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+F")));
	m_actOpenFileList->setToolTip(QStringLiteral("直接打开 .f（相对路径按 .f 所在目录解析）"));
	connect(m_actOpenFileList, &QAction::triggered, this, &MainWindow::openFileListDialog);

	m_actSaveProjectAs = new QAction(QStringLiteral("保存为项目…(&S)"), this);
	m_actSaveProjectAs->setObjectName(QStringLiteral("actionSaveProjectAs"));
	m_actSaveProjectAs->setToolTip(
		QStringLiteral("把当前临时打开的文件列表生成为 .svedit-project（项目名与文件名一致）"));
	m_actSaveProjectAs->setEnabled(false);
	connect(m_actSaveProjectAs, &QAction::triggered, this, &MainWindow::saveProjectAs);

	m_actOpenUvm = new QAction(QStringLiteral("打开 UVM 源码(&U)"), this);
	m_actOpenUvm->setToolTip(QStringLiteral("打开 -uvm_home 下的 uvm_pkg.sv（或第一个 UVM 源码文件）"));
	m_actOpenUvm->setEnabled(false);
	connect(m_actOpenUvm, &QAction::triggered, this, [this] {
		if (m_project.uvmFiles.isEmpty()) {
			onNotice(QStringLiteral("当前项目没有加载 UVM 源码"));
			return;
		}
		QString target;
		for (const QString &file : m_project.uvmFiles) {
			if (QFileInfo(file).fileName() == QLatin1String("uvm_pkg.sv")) {
				target = file;
				break;
			}
		}
		if (target.isEmpty())
			target = m_project.uvmFiles.first();
		openPath(target);
	});

	m_actRefreshProject = new QAction(QStringLiteral("刷新项目(&R)"), this);
	m_actRefreshProject->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+R")));
	m_actRefreshProject->setEnabled(false);
	connect(m_actRefreshProject, &QAction::triggered, this, &MainWindow::refreshProject);

	m_actCloseProject = new QAction(QStringLiteral("关闭项目(&C)"), this);
	m_actCloseProject->setObjectName(QStringLiteral("actionCloseProject"));
	m_actCloseProject->setEnabled(false);
	connect(m_actCloseProject, &QAction::triggered, this, &MainWindow::closeProject);

	m_recentProjectsMenu = new QMenu(QStringLiteral("最近项目"), this);
	m_recentProjectsMenu->setObjectName(QStringLiteral("recentProjectsMenu"));
	m_recentProjectsMenu->menuAction()->setObjectName(QStringLiteral("menuRecentProjects"));
	m_recentProjectsMenu->menuAction()->setVisible(false);
	connect(m_recentProjectsMenu, &QMenu::aboutToShow, this,
		&MainWindow::populateRecentProjectsMenu);

	m_recentFilesMenu = new QMenu(QStringLiteral("最近打开的文件"), this);
	m_recentFilesMenu->setObjectName(QStringLiteral("recentFilesMenu"));
	m_recentFilesMenu->menuAction()->setObjectName(QStringLiteral("menuRecentFiles"));
	m_recentFilesMenu->menuAction()->setVisible(!m_settings.recentFiles.isEmpty());
	m_recentFilesMenu->setToolTipsVisible(true);
	connect(m_recentFilesMenu, &QMenu::aboutToShow, this,
		&MainWindow::populateRecentFilesMenu);

	m_actSave = new QAction(QStringLiteral("保存"), this);
	m_actSave->setObjectName(QStringLiteral("actionSave"));
	m_actSave->setShortcut(QKeySequence::Save);
	m_actSave->setIconText(QStringLiteral("保存"));
	connect(m_actSave, &QAction::triggered, this, &MainWindow::saveFile);

	m_actUndo = new QAction(QStringLiteral("撤销"), this);
	m_actUndo->setObjectName(QStringLiteral("actionUndo"));
	m_actUndo->setShortcut(QKeySequence::Undo);
	m_actUndo->setIconText(QStringLiteral("撤销"));
	m_actUndo->setToolTip(QStringLiteral("撤销当前编辑器的上一步操作。快捷键 Ctrl+Z"));
	connect(m_actUndo, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor()) {
			editor->send(SCI_UNDO);
			if (m_markdownEditor) {
				m_markdownEditor->refresh(m_settings.theme);
				m_markdownEditor->focusText();
			} else {
				editor->setFocus();
			}
			updateEditActions();
		}
	});

	m_actRedo = new QAction(QStringLiteral("重做"), this);
	m_actRedo->setObjectName(QStringLiteral("actionRedo"));
	m_actRedo->setShortcut(QKeySequence::Redo);
	m_actRedo->setIconText(QStringLiteral("重做"));
	m_actRedo->setToolTip(QStringLiteral("重做当前编辑器被撤销的操作。快捷键 Ctrl+Shift+Z"));
	connect(m_actRedo, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor()) {
			editor->send(SCI_REDO);
			if (m_markdownEditor) {
				m_markdownEditor->refresh(m_settings.theme);
				m_markdownEditor->focusText();
			} else {
				editor->setFocus();
			}
			updateEditActions();
		}
	});

	m_actSaveAs = new QAction(QStringLiteral("另存为…"), this);
	m_actSaveAs->setShortcut(QKeySequence::SaveAs);
	connect(m_actSaveAs, &QAction::triggered, this, [this] {
		if (DocumentService *document = currentDocument())
			saveDocumentAs(*document, currentEditor());
	});

	m_actRepairEncoding = new QAction(QStringLiteral("修复编码问题…"), this);
	m_actRepairEncoding->setObjectName(QStringLiteral("actionRepairEncoding"));
	m_actRepairEncoding->setToolTip(QStringLiteral(
		"当前文件含非 UTF-8 字节：逐处确认替换内容后覆盖原文件；可选保存原文件副本"));
	connect(m_actRepairEncoding, &QAction::triggered, this, &MainWindow::openEncodingRepair);

	m_actLocateFile = new QAction(QStringLiteral("定位"), this);
	m_actLocateFile->setObjectName(QStringLiteral("actionLocateFile"));
	m_actLocateFile->setIconText(QStringLiteral("定位"));
	m_actLocateFile->setToolTip(QStringLiteral("在文件树中定位并选中当前激活文件"));
	connect(m_actLocateFile, &QAction::triggered, this, &MainWindow::locateCurrentFile);

	m_actGotoLine = new QAction(QStringLiteral("跳行"), this);
	m_actGotoLine->setObjectName(QStringLiteral("actionGotoLine"));
	m_actGotoLine->setIconText(QStringLiteral("跳行"));
	m_actGotoLine->setShortcut(QKeySequence(QStringLiteral("Ctrl+L")));
	m_actGotoLine->setToolTip(QStringLiteral("跳到指定行号。快捷键 Ctrl+L"));
	connect(m_actGotoLine, &QAction::triggered, this, &MainWindow::gotoLineDialog);

	m_actCompare = new QAction(QStringLiteral("文件对比…"), this);
	m_actCompare->setObjectName(QStringLiteral("actionCompare"));
	m_actCompare->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+C")));
	m_actCompare->setToolTip(QStringLiteral(
		"选择两个文件做行级对比；支持左右/上下分栏和同步滚动。快捷键 Ctrl+Alt+C"));
	connect(m_actCompare, &QAction::triggered, this, &MainWindow::compareFiles);

	m_actCompareFolders = new QAction(QStringLiteral("文件夹对比…"), this);
	m_actCompareFolders->setObjectName(QStringLiteral("actionCompareFolders"));
	m_actCompareFolders->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+Shift+C")));
	m_actCompareFolders->setToolTip(QStringLiteral(
		"并排列出两个文件夹里的文件，标出不同、仅左侧、仅右侧；只读，不改文件。快捷键 Ctrl+Alt+Shift+C"));
	connect(m_actCompareFolders, &QAction::triggered, this, &MainWindow::compareFolders);

	m_actNew = new QAction(QStringLiteral("新建标签"), this);
	m_actNew->setObjectName(QStringLiteral("actionNewTab"));
	m_actNew->setShortcut(QKeySequence::New);
	connect(m_actNew, &QAction::triggered, this, [this] {
		addDocumentTab(QString());
		updateStatusBar();
	});

	m_actQuit = new QAction(QStringLiteral("退出"), this);
	m_actQuit->setShortcut(QKeySequence::Quit);
	connect(m_actQuit, &QAction::triggered, this, &QWidget::close);

	m_actAddCaret = new QAction(QStringLiteral("在下一处相同文本添加光标"), this);
	m_actAddCaret->setShortcut(QKeySequence(QStringLiteral("Ctrl+D")));

	m_actSingleCaret = new QAction(QStringLiteral("回到单光标"), this);

	m_actColumnMode = new QAction(QStringLiteral("列编辑模式"), this);
	m_actColumnMode->setIconText(QStringLiteral("列编辑"));
	m_actColumnMode->setObjectName(QStringLiteral("actionColumnMode"));
	m_actColumnMode->setCheckable(true);
	m_actColumnMode->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+M")));
	m_actColumnMode->setToolTip(QStringLiteral(
		"开启后鼠标拖拽按列选择；输入会作用于每一行。Ctrl+Alt+M 切换，ESC 退出。"));
	connect(m_actColumnMode, &QAction::toggled, this, [this](bool enabled) {
		for (Tab &tab : m_tabList) {
			auto *editor = tab.editor;
			if (!editor) continue;
			if (enabled && editor->gvimEnabled()) {
				editor->setProperty("restoreGvAfterColumn", true);
				editor->setGvimEnabled(false);
			}
			editor->setColumnSelectionMode(enabled);
			if (!enabled && editor->property("restoreGvAfterColumn").toBool()) {
				editor->setProperty("restoreGvAfterColumn", false);
				editor->setGvimEnabled(true);
			}
		}
		onNotice(enabled ? QStringLiteral("列编辑模式：拖拽鼠标按列选择，输入作用于所有行（ESC 退出）")
			: QStringLiteral("已恢复普通选择模式"));
		if (EditorView *editor = currentEditor())
			editor->setFocus();
	});

	m_actAnchorOutline = new QAction(QStringLiteral("锚定到大纲信号"), this);
	m_actAnchorOutline->setObjectName(QStringLiteral("actionAnchorOutline"));
	m_actAnchorOutline->setIconText(QStringLiteral("锚定"));
	m_actAnchorOutline->setToolTip(QStringLiteral(
		"选中代码中的信号或端口后点击：在大纲中高亮并居中该信号"));
	connect(m_actAnchorOutline, &QAction::triggered, this, &MainWindow::anchorOutlineSignal);

	m_actAddFileHeader = new QAction(QStringLiteral("添加文件头"), this);
	m_actAddFileHeader->setObjectName(QStringLiteral("actionAddFileHeader"));
	m_actAddFileHeader->setIconText(QStringLiteral("文件头"));
	m_actAddFileHeader->setToolTip(QStringLiteral(
		"在文件顶部插入文件头；模板位于 <状态目录>/templates/headers/default.tmpl"));
	connect(m_actAddFileHeader, &QAction::triggered, this, &MainWindow::addFileHeader);

	m_actGvimMode = new QAction(QStringLiteral("GV模式"), this);
	m_actGvimMode->setObjectName(QStringLiteral("actionGvimMode"));
	m_actGvimMode->setIconText(QStringLiteral("GV模式"));
	m_actGvimMode->setCheckable(true);
	m_actGvimMode->setToolTip(QStringLiteral(
		"GV 模式：v 选字符，V 选行，Ctrl+V 选块，i 插入，Esc 返回 Normal"));
	connect(m_actGvimMode, &QAction::toggled, this, [this](bool enabled) {
		EditorView *editor = currentEditor();
		if (!editor) {
			QSignalBlocker blocker(m_actGvimMode);
			m_actGvimMode->setChecked(false);
			updateGvimUi();
			return;
		}
		editor->setGvimEnabled(enabled);
		updateGvimUi();
		editor->setFocus();
		onNotice(enabled ? QStringLiteral("GV 模式：Normal，i 插入，: 命令，ESC 回到 Normal")
			: QStringLiteral("已退出 GV 模式"));
	});

	m_actSettings = new QAction(QStringLiteral("设置…(&S)"), this);
	m_actSettings->setShortcut(QKeySequence(QStringLiteral("Ctrl+,")));
	connect(m_actSettings, &QAction::triggered, this, &MainWindow::openSettings);

	m_actGenerateInstance = new QAction(QStringLiteral("生成模块例化…(&I)"), this);
	m_actGenerateInstance->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+I")));
	connect(m_actGenerateInstance, &QAction::triggered, this, &MainWindow::generateInstantiation);

	m_actFormat = new QAction(QStringLiteral("格式化文档(&F)"), this);
	m_actFormat->setObjectName(QStringLiteral("formatDocumentAction"));
	m_actFormat->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+Shift+F")));
	m_actFormat->setToolTip(QStringLiteral(
		"按当前缩进/制表符设置调整行首缩进，不重排行内内容。快捷键 Ctrl+Alt+Shift+F"));
	connect(m_actFormat, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor())
			editor->formatDocument();
		else
			onNotice(QStringLiteral("没有可格式化的编辑器"));
	});

	m_actTabsToSpaces = new QAction(QStringLiteral("Tab 转空格(&T)"), this);
	m_actTabsToSpaces->setObjectName(QStringLiteral("tabsToSpacesAction"));
	m_actTabsToSpaces->setToolTip(QStringLiteral(
		"按当前 Tab 宽度把整篇文档的制表符展开为空格（行内对齐也展开）；一次撤销可还原"));
	connect(m_actTabsToSpaces, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor())
			editor->expandTabsToSpaces();
		else
			onNotice(QStringLiteral("没有可转换的编辑器"));
	});

	m_actOpenTerminal = new QAction(QStringLiteral("在终端中打开"), this);
	m_actOpenTerminal->setObjectName(QStringLiteral("actionOpenTerminal"));
	m_actOpenTerminal->setIconText(QStringLiteral("终端"));
	m_actOpenTerminal->setToolTip(QStringLiteral(
		"打开终端（默认内嵌到输出坞的完整终端；方式见输出坞设置 → 终端打开方式；"
		"目录取当前文件所在目录）"));
	connect(m_actOpenTerminal, &QAction::triggered, this, &MainWindow::openTerminalHere);

	m_actLeftDock = new QAction(QStringLiteral("左栏"), this);
	m_actLeftDock->setObjectName(QStringLiteral("actionLeftDock"));
	m_actLeftDock->setCheckable(true);
	m_actLeftDock->setToolTip(QStringLiteral("隐藏/显示左侧面板组；只是隐藏，不关闭"));

	m_actOutputDock = new QAction(QStringLiteral("底栏"), this);
	m_actOutputDock->setObjectName(QStringLiteral("actionOutputDock"));
	m_actOutputDock->setCheckable(true);
	m_actOutputDock->setToolTip(QStringLiteral("隐藏/显示底部输出面板；保留当前页与终端状态"));

	m_actToggleComment = new QAction(QStringLiteral("切换行注释"), this);
	m_actToggleComment->setShortcut(QKeySequence(QStringLiteral("Ctrl+/")));

	m_actCloseTab = new QAction(QStringLiteral("关闭当前标签"), this);
	m_actCloseTab->setObjectName(QStringLiteral("actionCloseTab"));
	// Ctrl+Shift+W 改为“加入模块图”；关闭标签用大多数编辑器常见的 Ctrl+F4。
	m_actCloseTab->setShortcut(QKeySequence(QStringLiteral("Ctrl+F4")));
	m_actCloseTab->setToolTip(QStringLiteral("关闭当前标签。快捷键 Ctrl+F4"));

	m_actFontBigger = new QAction(QStringLiteral("放大字号"), this);
	m_actFontBigger->setShortcut(QKeySequence::ZoomIn);
	connect(m_actFontBigger, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor()) {
			editor->setPointSize(editor->pointSize() + 1);
			updateStatusBar();
		}
	});

	m_actFontSmaller = new QAction(QStringLiteral("缩小字号"), this);
	m_actFontSmaller->setShortcut(QKeySequence::ZoomOut);
	connect(m_actFontSmaller, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor()) {
			editor->setPointSize(editor->pointSize() - 1);
			updateStatusBar();
		}
	});

	m_actSpacingMore = new QAction(QStringLiteral("增大行距"), this);
	m_actSpacingMore->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+Equal")));
	connect(m_actSpacingMore, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor()) {
			editor->setLineSpacingFactor(editor->lineSpacingFactor() + 0.05);
			updateStatusBar();
		}
	});

	m_actSpacingLess = new QAction(QStringLiteral("减小行距"), this);
	m_actSpacingLess->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+Minus")));
	connect(m_actSpacingLess, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor()) {
			editor->setLineSpacingFactor(editor->lineSpacingFactor() - 0.05);
			updateStatusBar();
		}
	});

	QAction *actFontDiag = new QAction(QStringLiteral("字体诊断…"), this);
	connect(actFontDiag, &QAction::triggered, this, &MainWindow::showFontDiagnostics);

	m_actFind = new QAction(QStringLiteral("查找…"), this);
	m_actFind->setShortcut(QKeySequence::Find);
	connect(m_actFind, &QAction::triggered, this, [this] {
		if (auto *editor = currentEditor()) {
			auto *view = editor->findChild<MediaPreview *>();
			if (view && !view->isHidden() && view->focusSearch())
				return;
		}
		m_searchPanel->setCurrentTab(0);
		showSearchPanel();
		m_searchPanel->focusSearchField();
	});

	m_actReplace = new QAction(QStringLiteral("替换…"), this);
	m_actReplace->setShortcut(QKeySequence::Replace);
	connect(m_actReplace, &QAction::triggered, this, [this] {
		m_searchPanel->setCurrentTab(1);
		showSearchPanel();
		m_searchPanel->focusSearchField();
	});

	m_actFindNext = new QAction(QStringLiteral("查找下一个"), this);
	m_actFindNext->setShortcut(QKeySequence(QStringLiteral("F5")));
	connect(m_actFindNext, &QAction::triggered, this, [this] { onFindRequested(false, true); });

	m_actFindPrev = new QAction(QStringLiteral("查找上一个"), this);
	m_actFindPrev->setShortcut(QKeySequence(QStringLiteral("Shift+F5")));
	connect(m_actFindPrev, &QAction::triggered, this, [this] { onFindRequested(true, true); });

	m_actDefinition = new QAction(QStringLiteral("跳转到定义(&D)"), this);
	m_actDefinition->setIconText(QStringLiteral("定义"));
	m_actDefinition->setObjectName(QStringLiteral("actionDefinition"));
	m_actDefinition->setShortcut(QKeySequence(QStringLiteral("F3")));
	m_actDefinition->setToolTip(QStringLiteral(
		"源码中跳到光标符号的定义（含子模块定义）；文件树中打开当前文件。快捷键 F3"));
	connect(m_actDefinition, &QAction::triggered, this, &MainWindow::requestDefinition);

	m_actAssignment = new QAction(QStringLiteral("跳转到赋值(&A)"), this);
	m_actAssignment->setIconText(QStringLiteral("赋值"));
	m_actAssignment->setObjectName(QStringLiteral("actionAssignment"));
	m_actAssignment->setToolTip(QStringLiteral(
		"跳到光标信号被赋值的位置；多处赋值时连续点击在各处之间切换，"
		"跨模块时先停在模块边界，再点一次继续"));
	connect(m_actAssignment, &QAction::triggered, this, &MainWindow::requestAssignment);

	m_actComplete = new QAction(QStringLiteral("代码补全(&C)"), this);
	m_actComplete->setIconText(QStringLiteral("补全"));
	m_actComplete->setObjectName(QStringLiteral("actionCompletion"));
	m_actComplete->setShortcut(QKeySequence(QStringLiteral("Ctrl+Space")));
	m_actComplete->setToolTip(QStringLiteral(
		"按当前前缀补全关键字、当前模块信号与项目模块名。快捷键 Ctrl+Space"));
	connect(m_actComplete, &QAction::triggered, this, &MainWindow::requestCompletion);

	m_actTraceDriver = new QAction(QStringLiteral("追踪信号驱动(&R)"), this);
	m_actTraceDriver->setIconText(QStringLiteral("驱动"));
	m_actTraceDriver->setObjectName(QStringLiteral("actionTraceDriver"));
	m_actTraceDriver->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+D")));
	m_actTraceDriver->setToolTip(QStringLiteral("追踪光标信号的驱动来源。快捷键 Ctrl+Shift+D"));
	connect(m_actTraceDriver, &QAction::triggered, this, [this] { requestSignalTrace(true); });

	m_actTraceLoad = new QAction(QStringLiteral("追踪信号负载(&L)"), this);
	m_actTraceLoad->setIconText(QStringLiteral("负载"));
	m_actTraceLoad->setObjectName(QStringLiteral("actionTraceLoad"));
	m_actTraceLoad->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+L")));
	m_actTraceLoad->setToolTip(QStringLiteral("追踪光标信号的负载/扇出。快捷键 Ctrl+Shift+L"));
	connect(m_actTraceLoad, &QAction::triggered, this, [this] { requestSignalTrace(false); });

	m_actSignalPath = new QAction(QStringLiteral("信号路径图(&G)"), this);
	m_actSignalPath->setIconText(QStringLiteral("路径图"));
	m_actSignalPath->setObjectName(QStringLiteral("actionSignalPath"));
	m_actSignalPath->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+G")));
	m_actSignalPath->setToolTip(QStringLiteral(
		"把光标信号的驱动与负载画成分层路径图。快捷键 Ctrl+Shift+G"));
	connect(m_actSignalPath, &QAction::triggered, this,
		&MainWindow::requestSignalPathAtCursor);

	m_actAddToWave = new QAction(QStringLiteral("加入波形"), this);
	m_actAddToWave->setObjectName(QStringLiteral("actionAddToWave"));
	m_actAddToWave->setShortcut(QKeySequence(QStringLiteral("Ctrl+W")));
	connect(m_actAddToWave, &QAction::triggered, this, [this] {
		if (auto *editor = currentEditor()) {
			int pos = -1;
			const auto symbol = editor->symbolAtCaretOrSelection(&pos);
			addSignalToWave(editor, symbol, editor->lineAtPosition(qMax(0, pos)));
		}
	});
	m_actAddToDiagram = new QAction(QStringLiteral("加入模块图(&W)"), this);
	m_actAddToDiagram->setObjectName(QStringLiteral("actionAddToDiagram"));
	m_actAddToDiagram->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+W")));
	m_actAddToDiagram->setToolTip(QStringLiteral(
		"把光标处/选中的信号加入该模块的只读模块图。快捷键 Ctrl+Shift+W"));
	connect(m_actAddToDiagram, &QAction::triggered, this,
		&MainWindow::addCurrentSignalToDiagram);

	m_actHistoryBack = new QAction(QStringLiteral("上一处"), this);
	m_actHistoryBack->setObjectName(QStringLiteral("actionHistoryBack"));
	m_actHistoryBack->setShortcut(QKeySequence(QStringLiteral("Alt+Left")));
	m_actHistoryBack->setToolTip(QStringLiteral("回到上一个编辑或查看位置。快捷键 Alt+Left"));
	connect(m_actHistoryBack, &QAction::triggered, this, &MainWindow::goBackInHistory);

	m_actHistoryForward = new QAction(QStringLiteral("下一处"), this);
	m_actHistoryForward->setObjectName(QStringLiteral("actionHistoryForward"));
	m_actHistoryForward->setShortcut(QKeySequence(QStringLiteral("Alt+Right")));
	m_actHistoryForward->setToolTip(QStringLiteral("前进到下一个编辑或查看位置。快捷键 Alt+Right"));
	connect(m_actHistoryForward, &QAction::triggered, this, &MainWindow::goForwardInHistory);

	m_actClipboardHistory = new QAction(QStringLiteral("剪切板"), this);
	m_actClipboardHistory->setObjectName(QStringLiteral("actionClipboardHistory"));
	// 终端把 Ctrl+Shift+V 用作粘贴，不能再抢；编辑器内另有同键的局部快捷键（见编辑器接线）。
	m_actClipboardHistory->setShortcut(QKeySequence(QStringLiteral("Ctrl+Alt+V")));
	m_actClipboardHistory->setToolTip(QStringLiteral(
		"剪贴板历史（Ctrl+Alt+V；编辑器内 Ctrl+Shift+V）：滚轮/↑↓ 选择，Enter 插入，"
		"Ctrl+P 固定，Del 删除"));
	connect(m_actClipboardHistory, &QAction::triggered, this, [this] {
		if (m_clipboardPopup && m_clipboardPopup->isVisible()) {
			m_clipboardPopup->hide();
			return;
		}
		openClipboardPopupAt(clipboardAnchorPoint());
	});

	m_actProjectSearch = new QAction(QStringLiteral("在工作目录中搜索…"), this);
	m_actProjectSearch->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+F")));
	connect(m_actProjectSearch, &QAction::triggered, this, [this] {
		m_searchPanel->setProjectScope(true);
		if (m_searchPanel->rootPath().isEmpty()) {
			const QString current = currentDocument() ? currentDocument()->filePath() : QString();
			m_searchPanel->setRootPath(current.isEmpty() ? QDir::homePath() : QFileInfo(current).absolutePath());
		}
		showSearchPanel();
		m_searchPanel->focusSearchField();
	});

	QAction *actEnvDiag = new QAction(QStringLiteral("环境诊断…"), this);
	connect(actEnvDiag, &QAction::triggered, this, &MainWindow::showEnvironmentDiagnostics);
	QAction *actGuide = new QAction(QStringLiteral("使用指南…"), this);
	actGuide->setObjectName(QStringLiteral("actionUsageGuide"));
	actGuide->setShortcut(QKeySequence::HelpContents);
	actGuide->setToolTip(QStringLiteral("查看 SVEdit 特有功能与项目/文件列表语法；F1"));
	connect(actGuide, &QAction::triggered, this, &MainWindow::showUsageGuideDialog);
	QAction *actChangelog = new QAction(QStringLiteral("更新日志…"), this);
	actChangelog->setObjectName(QStringLiteral("actionChangelog"));
	actChangelog->setToolTip(QStringLiteral("查看各版本的主要更新内容，最新版本在最前"));
	connect(actChangelog, &QAction::triggered, this, &MainWindow::showChangelogDialog);
	QAction *actAbout = new QAction(
		QStringLiteral("关于 SVEdit（%1）…").arg(versionString()), this);
	actAbout->setObjectName(QStringLiteral("actionAbout"));
	actAbout->setToolTip(QStringLiteral("查看 SVEdit 和 Qt 版本"));
	connect(actAbout, &QAction::triggered, this, &MainWindow::showAboutDialog);

	for (QAction *action : {m_actOpen, m_actOpenFolder, m_actNewProject, m_actOpenProject,
			m_actEditProject, m_actOpenFileList, m_actOpenUvm, m_actRefreshProject, m_actCloseProject, m_actSave, m_actSaveAs, m_actRepairEncoding, m_actNew, m_actQuit, m_actCloseTab,
			m_actUndo, m_actRedo, m_actCompare, m_actCompareFolders, m_actLocateFile, m_actGotoLine, m_actAddCaret, m_actSingleCaret, m_actColumnMode, m_actToggleComment, m_actGenerateInstance, m_actFormat,
			m_actFontBigger, m_actFontSmaller,
			m_actSpacingMore, m_actSpacingLess, actFontDiag, actEnvDiag, m_actFind, m_actReplace,
			m_actFindNext, m_actFindPrev, m_actProjectSearch, m_actSettings,
			m_actDefinition, m_actAssignment, m_actComplete, m_actTraceDriver, m_actTraceLoad,
			m_actSignalPath, m_actAddToWave, m_actAddToDiagram,
			m_actHistoryBack, m_actHistoryForward, m_actClipboardHistory,
			m_actBuiltinPinyin}) {
		addAction(action);
	}

	m_actionsFile = { m_actNew, m_actOpen, m_actOpenFolder, m_actSave, m_actSaveAs,
		m_actRepairEncoding, m_actCompare, m_actCompareFolders, m_actCloseTab, m_actQuit };
	m_actionsProject = { m_actNewProject, m_actOpenProject };
	if (m_recentProjectsMenu)
		m_actionsProject.append(m_recentProjectsMenu->menuAction());
	m_actionsProject.append({ m_actEditProject, m_actDoubleClickDrive,
		m_actOpenFileList, m_actSaveProjectAs, m_actOpenUvm, m_actRefreshProject,
		m_actCloseProject });
	m_actionsEdit = { m_actUndo, m_actRedo, m_actAddCaret, m_actSingleCaret, m_actColumnMode, m_actToggleComment,
		m_actGenerateInstance, m_actFormat, m_actTabsToSpaces, m_actDefinition, m_actAssignment, m_actComplete, m_actTraceDriver,
		m_actTraceLoad, m_actSignalPath, m_actAddToWave, m_actAddToDiagram, m_actAddFileHeader, m_actClipboardHistory };
	m_actionsSearch = { m_actFind, m_actFindNext, m_actFindPrev, m_actReplace, m_actProjectSearch };
	m_actOutlineEmbedded = new QAction(QStringLiteral("大纲嵌入项目层次（上下）"), this);
	m_actOutlineEmbedded->setObjectName(QStringLiteral("actionOutlineEmbedded"));
	m_actOutlineEmbedded->setCheckable(true);
	m_actOutlineEmbedded->setToolTip(QStringLiteral(
		"开启后大纲作为项目层次窗口的下半部分（同一窗口上下分栏）；默认独立标签页。"));
	connect(m_actOutlineEmbedded, &QAction::toggled, this, [this](bool enabled) {
		if (m_settings.outlineEmbeddedInHierarchy == enabled)
			return;
		m_settings.outlineEmbeddedInHierarchy = enabled;
		applyOutlineEmbedding();
		saveSettings();
	});

	m_minimapGroup = new QActionGroup(this);
	m_minimapGroup->setExclusive(true);
	auto createMinimapAction = [this](const QString &text, const QString &objectName,
		const QString &mode, const QString &tooltip) {
		QAction *action = new QAction(text, this);
		action->setObjectName(objectName);
		action->setCheckable(true);
		action->setToolTip(tooltip);
		m_minimapGroup->addAction(action);
		connect(action, &QAction::triggered, this, [this, mode] {
			applyMinimapMode(mode);
		});
		return action;
	};
	m_actMinimapOff = createMinimapAction(QStringLiteral("关闭"),
		QStringLiteral("actionMinimapOff"), QStringLiteral("off"),
		QStringLiteral("不显示编辑区右侧代码地图（默认）"));
	m_actMinimapRuler = createMinimapAction(QStringLiteral("概览标尺（16px）"),
		QStringLiteral("actionMinimapRuler"), QStringLiteral("ruler"),
		QStringLiteral("右侧 16px 标尺：显示视口框、问题与查找命中位置，不画正文结构"));
	m_actMinimapMap = createMinimapAction(QStringLiteral("结构色带（84px）"),
		QStringLiteral("actionMinimapMap"), QStringLiteral("map"),
		QStringLiteral("右侧 84px 代码地图：按缩进与语法色显示全文结构，单击或拖动定位"));
	m_actMinimapOff->setChecked(true);
	m_actionsView = { m_actHistoryBack, m_actHistoryForward, m_actLocateFile, m_actGotoLine, m_actFontBigger, m_actFontSmaller,
		m_actSpacingMore, m_actSpacingLess, actFontDiag, m_actSettings };
	if (m_fileTreeDock)
		m_actionsView.append(m_fileTreeDock->toggleViewAction());
	if (m_outlineDock)
		m_actionsView.append(m_outlineDock->toggleViewAction());
	if (m_actOutlineEmbedded)
		m_actionsView.append(m_actOutlineEmbedded);
	auto *updates = new QAction("检查更新…", this);
	updates->setObjectName("actionCheckUpdates");
	connect(updates, &QAction::triggered, this, [this] { checkForUpdates(); });
	m_actionsHelp = { actGuide, actChangelog, actEnvDiag, updates, actAbout };
	updateBuiltinPinyinAction();
}

void MainWindow::createMenus() {
	QMenu *fileMenu = menuBar()->addMenu(QStringLiteral("文件(&F)"));
	for (QAction *action : m_actionsFile) {
		fileMenu->addAction(action);
		if (action == m_actOpen && m_recentFilesMenu)
			fileMenu->addMenu(m_recentFilesMenu);
	}

	QMenu *editMenu = menuBar()->addMenu(QStringLiteral("编辑(&E)"));
	for (QAction *action : m_actionsEdit)
		editMenu->addAction(action);

	// 插入菜单：模板（.tmpl）与代码块（.snippet）。
	QMenu *insertMenu = menuBar()->addMenu(QStringLiteral("插入(&I)"));
	insertMenu->setObjectName(QStringLiteral("menuInsert"));

	QMenu *projectMenu = menuBar()->addMenu(QStringLiteral("项目(&P)"));
	for (QAction *action : m_actionsProject)
		projectMenu->addAction(action);

	// 模板：按 HDL / UVM / 片段分组；内置模板 + 用户模板目录 *.tmpl。
	QMenu *templateMenu = insertMenu->addMenu(QStringLiteral("模板(&M)"));
	templateMenu->setObjectName(QStringLiteral("menuInsertTemplates"));
	const QString templateDirectory = hdl::defaultUserTemplateDirectory();
	connect(templateMenu, &QMenu::aboutToShow, this, [this, templateMenu, templateDirectory] {
		hdl::reloadUserTemplates(templateDirectory);
		templateMenu->clear();
		QHash<QString, QMenu *> templateGroups;
		for (const hdl::HdlTemplate &entry : hdl::templates()) {
			QMenu *group = templateGroups.value(entry.group);
			if (!group) {
				group = templateMenu->addMenu(entry.group);
				templateGroups.insert(entry.group, group);
			}
			QAction *action = group->addAction(entry.title);
			connect(action, &QAction::triggered, this, [this, entry] { insertTemplate(entry); });
		}
	});

	// 代码块：内置项按当前文件语言过滤；用户 *.snippet 按目录分组。
	QMenu *snippetMenu = insertMenu->addMenu(QStringLiteral("代码块(&B)"));
	snippetMenu->setObjectName(QStringLiteral("menuInsertSnippets"));
	connect(snippetMenu, &QMenu::aboutToShow, this,
		[this, snippetMenu, templateDirectory] {
			hdl::reloadUserTemplates(templateDirectory);
			snippetMenu->clear();
			EditorView *editor = currentEditor();
			if (!editor) {
				QAction *none = snippetMenu->addAction(QStringLiteral("没有打开的编辑器"));
				none->setEnabled(false);
				return;
			}
			const bool systemVerilog = editor->languageKey() != QLatin1String("verilog");
			for (const hdl::BuiltinSnippet &entry : hdl::builtinSnippets()) {
				if (!hdl::snippetMatchesLanguage(entry.language, systemVerilog))
					continue;
				QAction *action = snippetMenu->addAction(entry.title);
				action->setToolTip(QStringLiteral("插入代码块（触发词 %1）")
					.arg(entry.trigger));
				connect(action, &QAction::triggered, this,
					[this, title = entry.title, text = entry.text] {
						insertCodeBlock(title, text);
					});
			}
			QVector<const hdl::HdlSnippet *> visibleUserSnippets;
			for (const hdl::HdlSnippet &entry : hdl::userSnippets()) {
				if (hdl::snippetMatchesLanguage(entry.language, systemVerilog))
					visibleUserSnippets.append(&entry);
			}
			if (!visibleUserSnippets.isEmpty()) {
				snippetMenu->addSeparator();
				QHash<QString, QMenu *> groups;
				for (const hdl::HdlSnippet *entry : visibleUserSnippets) {
					QMenu *group = groups.value(entry->group);
					if (!group) {
						group = snippetMenu->addMenu(entry->group);
						groups.insert(entry->group, group);
					}
					QAction *action = group->addAction(entry->trigger);
					action->setToolTip(QStringLiteral("用户代码块 · %1").arg(entry->group));
					connect(action, &QAction::triggered, this,
						[this, label = entry->trigger, text = entry->text] {
							insertCodeBlock(label, text);
						});
				}
			}
		});

	insertMenu->addSeparator();
	QAction *openDirectory = insertMenu->addAction(QStringLiteral("打开模板目录…"));
	openDirectory->setToolTip(QStringLiteral(
		"*.snippet 是代码块（文件名即触发词），*.tmpl 是插入模板；"
		"子目录名作分组，首次打开会生成 README.md"));
	connect(openDirectory, &QAction::triggered, this, [this, templateDirectory] {
		if (!QDir().mkpath(templateDirectory)) {
			onNotice(QStringLiteral("无法创建模板目录：%1").arg(templateDirectory));
			return;
		}
		QString readmeError;
		if (!hdl::ensureUserTemplateReadme(templateDirectory, &readmeError)
			&& !readmeError.isEmpty())
			onNotice(readmeError);
		refreshTemplateWatchPaths();
		if (!m_fileTree) {
			onNotice(QStringLiteral("文件树不可用：%1").arg(templateDirectory));
			return;
		}
		QString error;
		if (!m_fileTree->switchToExternalDirectory(templateDirectory,
				QStringLiteral("模板目录"), &error)) {
			onNotice(QStringLiteral("打开模板目录失败：%1").arg(error));
			return;
		}
		if (m_fileTreeDock) {
			m_fileTreeDock->show();
			m_fileTreeDock->raise();
		}
		m_fileTree->setFocus();
		onNotice(QStringLiteral("正在浏览模板目录（点文件树顶部“返回项目”回到工作区）"));
	});
	QAction *reload = insertMenu->addAction(QStringLiteral("重新扫描模板/代码块"));
	connect(reload, &QAction::triggered, this, [this, templateDirectory] {
		QString error;
		hdl::reloadUserTemplates(templateDirectory, &error);
		refreshTemplateWatchPaths();
		onNotice(error.isEmpty()
			? QStringLiteral("模板/代码块已重新扫描")
			: QStringLiteral("模板扫描警告：%1").arg(error));
	});
	insertMenu->addSeparator();
	QAction *settingsAction = insertMenu->addAction(QStringLiteral("模板设置…"));
	connect(settingsAction, &QAction::triggered, this, &MainWindow::openTemplateSettings);

	QMenu *searchMenu = menuBar()->addMenu(QStringLiteral("搜索(&S)"));
	for (QAction *action : m_actionsSearch)
		searchMenu->addAction(action);

	QMenu *viewMenu = menuBar()->addMenu(QStringLiteral("视图(&V)"));
	m_flowViewMenu = viewMenu;
	for (QAction *action : m_actionsView)
		viewMenu->addAction(action);
	viewMenu->addSeparator();
	QMenu *minimapMenu = viewMenu->addMenu(QStringLiteral("代码地图(&M)"));
	minimapMenu->setObjectName(QStringLiteral("menuMinimap"));
	minimapMenu->setToolTip(QStringLiteral("编辑区右侧的概览标尺或结构色带；默认关闭"));
	minimapMenu->addAction(m_actMinimapOff);
	minimapMenu->addAction(m_actMinimapRuler);
	minimapMenu->addAction(m_actMinimapMap);
	viewMenu->addSeparator();
	if (m_fileTreeDock)
		viewMenu->addAction(m_fileTreeDock->toggleViewAction());
	m_actFileTreeIcons = new QAction(QStringLiteral("文件树图标视图(&I)"), this);
	m_actFileTreeIcons->setObjectName(QStringLiteral("actionFileTreeIcons"));
	m_actFileTreeIcons->setCheckable(true);
	m_actFileTreeIcons->setChecked(m_settings.fileTreeIconMode);
	m_actFileTreeIcons->setToolTip(QStringLiteral("在图标网格与列表树之间切换文件树"));
	connect(m_actFileTreeIcons, &QAction::toggled, this, [this](bool icon) {
		if (m_fileTree)
			m_fileTree->setIconMode(icon);
	});
	viewMenu->addAction(m_actFileTreeIcons);
	if (m_hierarchyDock)
		viewMenu->addAction(m_hierarchyDock->toggleViewAction());
	if (m_uvmDock)
		viewMenu->addAction(m_uvmDock->toggleViewAction());
	if (m_outlineDock)
		viewMenu->addAction(m_outlineDock->toggleViewAction());
	if (m_tasksDock)
		viewMenu->addAction(m_tasksDock->toggleViewAction());
	if (m_issuesDock)
		viewMenu->addAction(m_issuesDock->toggleViewAction());
	viewMenu->addSeparator();
	m_svgAction = viewMenu->addAction(QStringLiteral("SVG 预览 / 源码"));
	m_svgAction->setObjectName("svgMode");
	m_svgAction->setVisible(false);
	connect(m_svgAction, &QAction::triggered, this, [this] {
		if (auto *editor = currentEditor()) {
			if (auto *view = editor->findChild<MediaPreview *>())
				view->toggleSource();
		}
	});
	m_markdownAction = viewMenu->addAction(QStringLiteral("Markdown 排版编辑"));
	m_markdownAction->setObjectName(QStringLiteral("markdownMode"));
	m_markdownAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+M")));
	m_markdownAction->setCheckable(true);
	m_markdownAction->setChecked(true);
	connect(m_markdownAction, &QAction::toggled, this, [this](bool enabled) {
		if (auto *editor = currentEditor())
			editor->setProperty("markdownSource", !enabled);
		updateTitle();
	});
	m_languageMenu = viewMenu->addMenu(QStringLiteral("语言模式(&L)"));
	m_languageMenu->setToolTip(QStringLiteral("仅对当前标签临时生效；默认按文件后缀自动识别"));
	connect(m_languageMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildLanguageMenu);

	QMenu *toolsMenu = menuBar()->addMenu(QStringLiteral("工具(&T)"));
	toolsMenu->addAction(QStringLiteral("启动 nWave…"), this, [this] { svwave::WaveView::launchNWave(this); });
	toolsMenu->addAction(QStringLiteral("项目波形…"), this, &MainWindow::showProjectWaves)
		->setObjectName("actionProjectWaves");
	toolsMenu->addAction(QStringLiteral("打开仿真波形…"), this, [this] {
		const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("打开仿真波形"), ProjectWaves::waveDirectory(m_settings.workspaceRoot),
			QStringLiteral("VCD / FST (*.vcd *.fst *.VCD *.FST)"));
		if (!path.isEmpty()) openWaveLayout(path);
	})->setObjectName("actionOpenWaveFile");
	toolsMenu->addAction("新建时序图…", this, [this] { createTiming(nullptr); });
	toolsMenu->addAction("从 RTL 生成时序图…", this, [this] {
		if (auto *editor = currentEditor()) createTiming(editor);
	});
	toolsMenu->addAction("打开 Draw.io 图纸…", this, [this] {
		const auto path = QFileDialog::getOpenFileName(this, "打开 Draw.io 图纸", {}, "Draw.io (*.drawio *.xml)");
		if (path.isEmpty()) return;
		if (DocumentService::binaryPreviewPath(path)) {
			openPath(path);
			return;
		}
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024 * 1024) {
			onNotice("无法读取图纸或文件超过 32 MiB");
			return;
		}
		QDialog dialog(this);
		dialog.resize(1050, 720);
		dialog.setWindowTitle(QFileInfo(path).fileName());
		auto *viewer = new svdiag::Viewer(&dialog);
		(new QVBoxLayout(&dialog))->addWidget(viewer);
		viewer->load(file.readAll());
		connect(viewer, &svdiag::Viewer::locate, &dialog, [&](const QString &label) {
			dialog.accept();
			locateDrawingLabel(label);
		});
		dialog.exec();
	});
	toolsMenu->addSeparator();
	toolsMenu->addAction(m_actOpenTerminal);
	m_actOpenInGvim = toolsMenu->addAction(QStringLiteral("在 gvim 中打开当前文件(&G)"));
	m_actOpenInGvim->setObjectName(QStringLiteral("actionOpenInGvim"));
	m_actOpenInGvim->setIconText(QStringLiteral("GV打开"));
	m_actOpenInGvim->setToolTip(QStringLiteral(
		"用外部 gvim 打开当前文件并跳到光标行；找不到 gvim 时改用终端 vim/nvim"));
	connect(m_actOpenInGvim, &QAction::triggered, this, [this] {
		DocumentService *document = currentDocument();
		EditorView *editor = currentEditor();
		if (!document || document->filePath().isEmpty()) {
			onNotice(QStringLiteral("当前文件尚未保存，无法在 gvim 中打开"));
			return;
		}
		openInGvim(document->filePath(), editor ? editor->currentLine() + 1 : 1);
	});
	toolsMenu->addAction(m_actGvimMode);
	toolsMenu->addSeparator();
	// 对比入口在「文件」菜单里也有（历史位置），这里按用户要求再挂一份到「工具」。
	toolsMenu->addAction(m_actCompare);
	toolsMenu->addAction(m_actCompareFolders);
	toolsMenu->addSeparator();
	QAction *uvmFieldEditor = toolsMenu->addAction(QStringLiteral("编辑 UVM 字段…"));
	uvmFieldEditor->setObjectName(QStringLiteral("actionUvmFieldEditor"));
	uvmFieldEditor->setToolTip(QStringLiteral(
		"为当前 class 的成员生成或更新 uvm_field_* 自动化注册宏"));
	connect(uvmFieldEditor, &QAction::triggered, this,
		&MainWindow::openUvmFieldEditorForCurrentClass);
	m_actP4Submit = toolsMenu->addAction(QStringLiteral("Perforce 提交…"));
	m_actP4Submit->setObjectName(QStringLiteral("actionP4Submit"));
	m_actP4Submit->setToolTip(QStringLiteral("查看默认 changelist 中已打开的文件，勾选并填写说明后提交"));
	connect(m_actP4Submit, &QAction::triggered, this, &MainWindow::openP4Submit);
	m_actP4Submit->setEnabled(!m_settings.p4Clients.isEmpty());
	m_actP4Settings = toolsMenu->addAction(QStringLiteral("Perforce 设置…"));
	m_actP4Settings->setToolTip(QStringLiteral("为不同路径配置多个 Perforce client；只读文件可执行 p4 edit"));
	connect(m_actP4Settings, &QAction::triggered, this, &MainWindow::openP4Settings);

	QMenu *helpMenu = menuBar()->addMenu(QStringLiteral("帮助(&H)"));
	for (QAction *action : m_actionsHelp)
		helpMenu->addAction(action);
}

void MainWindow::restoreWindowLayout() {
	if (m_settings.windowState.isEmpty() && m_settings.windowGeometry.isEmpty())
		return;
	m_layoutRestoring = true;
	if (!m_settings.windowGeometry.isEmpty()) {
		const QByteArray geometry = QByteArray::fromBase64(m_settings.windowGeometry.toLatin1());
		if (!geometry.isEmpty())
			restoreGeometry(geometry);
		// 旧版本可能把超长标签撑出的超大几何保存下来。恢复时按所有屏幕的可用
		// 区域合并边界钳一次，避免仅修标签栏后首次启动仍继承越界窗口；用户
		// 正常调整的、仍落在屏幕范围内的几何保持不动。
		QRect available;
		for (QScreen *screen : QGuiApplication::screens())
			available = available.united(screen->availableGeometry());
		if (!available.isEmpty()) {
			const QRect restored = frameGeometry();
			const int width = qMax(minimumWidth(), qMin(restored.width(), available.width()));
			const int height = qMax(minimumHeight(), qMin(restored.height(), available.height()));
			const int x = qBound(available.left(), restored.x(),
				qMax(available.left(), available.right() - width + 1));
			const int y = qBound(available.top(), restored.y(),
				qMax(available.top(), available.bottom() - height + 1));
			if (restored != QRect(x, y, width, height))
				setGeometry(x, y, width, height);
		}
	}
	if (!m_settings.windowState.isEmpty()) {
		const QByteArray state = QByteArray::fromBase64(m_settings.windowState.toLatin1());
		if (!state.isEmpty())
			restoreState(state);
	}
	// Qt5 的 restoreState 连左下角归属一起恢复：旧版本保存的布局会把左下角还给底部区，
	// 问题面板又横穿到左栏下方。恢复后再声明一次，旧布局也能回到“左栏独占左下角”。
	setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
	m_layoutRestoring = false;
	// 恢复 dock 状态后重新强制一次嵌入布局，避免 restoreState 把独立大纲重新显示出来。
	applyOutlineEmbedding();
	// 底栏每次都从收起状态开始（布局里即使记着展开也不恢复），
	// 用工具栏“底栏”按钮或视图菜单按需打开。
	if (m_issuesDock)
		m_issuesDock->hide();
}

void MainWindow::saveWindowLayout() {
	if (!m_layoutRestored || m_layoutRestoring)
		return;
	if (m_layoutTimer)
		m_layoutTimer->stop();
	m_settings.windowState = QString::fromLatin1(saveState().toBase64());
	m_settings.layoutHasFlowBar = toolBarArea(m_flowBar) != Qt::NoToolBarArea;
	m_settings.windowGeometry = QString::fromLatin1(saveGeometry().toBase64());
	saveSettings();
}

void MainWindow::scheduleWindowLayoutSave() {
	if (!m_layoutRestored || m_layoutRestoring || !m_layoutTimer)
		return;
	m_layoutTimer->start();
}

void MainWindow::installDockLayoutTracking() {
	for (QDockWidget *dock : findChildren<QDockWidget *>()) {
		if (!dock)
			continue;
		dock->installEventFilter(this);
		connect(dock, &QDockWidget::dockLocationChanged, this,
			[this](Qt::DockWidgetArea) {
				// 新的停靠分组会新建标签栏，布局完成后再统一尺寸。
				QTimer::singleShot(0, this, [this] { tuneDockChrome(); });
				scheduleWindowLayoutSave();
			});
		connect(dock, &QDockWidget::topLevelChanged, this,
			[this](bool) { scheduleWindowLayoutSave(); });
		connect(dock, &QDockWidget::visibilityChanged, this, [this](bool) {
			// 停靠页签切换会重建标签栏滚动按钮。
			QTimer::singleShot(0, this, [this] { tuneDockChrome(); });
			scheduleWindowLayoutSave();
		});
	}
}

void MainWindow::tuneDockChrome() {
	// 停靠面板标题栏按钮：Qt6 在高 DPI/样式插件下会缩成小点，这里统一到可点击尺寸。
	const Theme &uiTheme = themeById(m_settings.theme);
	const QColor iconColor = uiTheme.customPalette
		? uiTheme.palette.color(QPalette::WindowText)
		: m_systemUiPalette.color(QPalette::WindowText);
	for (QDockWidget *dock : findChildren<QDockWidget *>()) {
		if (!dock)
			continue;
		for (QAbstractButton *button : dock->findChildren<QAbstractButton *>()) {
			const QString name = button->objectName();
			if (name != QLatin1String("qt_dockwidget_closebutton")
				&& name != QLatin1String("qt_dockwidget_floatbutton"))
				continue;
			const bool close = name == QLatin1String("qt_dockwidget_closebutton");
			// Qt5 的 dock 调色板在自定义主题下可能还是系统默认黑色；统一取主题文字色。
			button->setIcon(dockButtonIcon(close, iconColor));
			button->setIconSize(QSize(14, 14));
			button->setMinimumSize(QSize(20, 20));
		}
	}
	// 页签过多时的左右滚动按钮：Qt6 默认箭头比 Qt5 大一圈，换成自绘小箭头。
	for (QTabBar *bar : findChildren<QTabBar *>()) {
		if (!bar)
			continue;
		// 切换停靠页签/新增页签时 Qt 可能重建滚动按钮，标签栏上的过滤器负责补套。
		if (!bar->property("sveditBarFilter").toBool()) {
			bar->setProperty("sveditBarFilter", true);
			bar->installEventFilter(this);
		}
		for (QToolButton *button : bar->findChildren<QToolButton *>()) {
			applyScrollButtonStyle(button, true);
			if (!button->property("sveditScrollFilter").toBool()) {
				button->setProperty("sveditScrollFilter", true);
				button->installEventFilter(this);
			}
		}
	}
}

void MainWindow::resizeEvent(QResizeEvent *event) {
	QMainWindow::resizeEvent(event);
	scheduleWindowLayoutSave();
}

void MainWindow::moveEvent(QMoveEvent *event) {
	QMainWindow::moveEvent(event);
	scheduleWindowLayoutSave();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *event) {
	if (event->mimeData()->hasUrls()) {
		event->acceptProposedAction();
		return;
	}
	QMainWindow::dragEnterEvent(event);
}

void MainWindow::dragMoveEvent(QDragMoveEvent *event) {
	if (event->mimeData()->hasUrls()) {
		event->acceptProposedAction();
		return;
	}
	QMainWindow::dragMoveEvent(event);
}

void MainWindow::dropEvent(QDropEvent *event) {
	if (event->mimeData()->hasUrls()) {
		event->acceptProposedAction();
		openDroppedUrls(event->mimeData()->urls());
		return;
	}
	QMainWindow::dropEvent(event);
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event) {
	// DTK chameleon 用 palette(Highlight) 画选中态工具按钮的文字，QSS 的 color 不生效；
	// QStyleSheetStyle 又会在 polish 时把按钮调色板重解析回主题值，所以只能在绘制前
	// 逐帧校正。值不变时不做 setPalette，避免触发重绘循环。
	if (event->type() == QEvent::Paint) {
		if (auto *button = qobject_cast<QToolButton *>(watched)) {
			const QVariant checkedText = button->property("sveditCheckedText");
			if (checkedText.isValid()) {
				const QColor wanted = button->isChecked()
					? checkedText.value<QColor>()
					: button->property("sveditThemeHighlight").value<QColor>();
				if (wanted.isValid()
					&& button->palette().color(QPalette::Highlight) != wanted) {
					QPalette palette = button->palette();
					palette.setColor(QPalette::Highlight, wanted);
					button->setPalette(palette);
				}
			}
		}
	}
	if (event->type() == QEvent::Show) {
		auto *widget = qobject_cast<QWidget *>(watched);
		// Qt5/Qt6 的 QTipLabel 默认是透明窗口，QSS 只画文字/边框；这里强制成实色主题底。
		if (widget && widget->windowType() == Qt::ToolTip
			&& widget->metaObject()->className() == QLatin1String("QTipLabel")) {
			const Theme &uiTheme = themeById(m_settings.theme);
			const QPalette &palette = uiTheme.customPalette
				? uiTheme.palette : m_systemUiPalette;
			const QColor background = uiTheme.editor.background;
			const QColor foreground = uiTheme.editor.foreground;
			widget->setAttribute(Qt::WA_TranslucentBackground, false);
			widget->setAutoFillBackground(true);
			QPalette tipPalette = widget->palette();
			tipPalette.setColor(QPalette::ToolTipBase, background);
			tipPalette.setColor(QPalette::ToolTipText, foreground);
			tipPalette.setColor(QPalette::Window, background);
			tipPalette.setColor(QPalette::WindowText, foreground);
			widget->setPalette(tipPalette);
			widget->setStyleSheet(QStringLiteral(
				"background-color: %1; color: %2; border: 1px solid %3;")
				.arg(background.name(), foreground.name(),
					palette.color(QPalette::Mid).name()));
		}
	}
	if (event->type() == QEvent::ShortcutOverride) {
		QWidget *focus = QApplication::focusWidget();
		EditorView *gvim = qobject_cast<EditorView *>(focus);
		for (QWidget *probe = focus; !gvim && probe; probe = probe->parentWidget())
			gvim = qobject_cast<EditorView *>(probe);
		if (gvim && gvim->gvimEnabled()) {
			const auto *key = static_cast<QKeyEvent *>(event);
			const QKeySequence seq(key->key() | int(key->modifiers()));
			if ((m_actAddToWave && m_actAddToWave->shortcuts().contains(seq))
				|| (m_actAddToDiagram && seq == m_actAddToDiagram->shortcut()))
				return false;
			// Other shortcuts belong to GV.
			event->accept();
			return true;
		}
	}
	if (watched == this
		&& (event->type() == QEvent::WindowActivate
			|| event->type() == QEvent::WindowDeactivate
			|| event->type() == QEvent::WindowStateChange
			|| event->type() == QEvent::Show
			|| event->type() == QEvent::Hide)) {
		updateExternalPollingState();
	}
	if (watched == m_labelNotice && event->type() == QEvent::Resize)
		updateNoticeLabel();
	auto *driverButton = m_toolBar && m_actTraceDriver
		? qobject_cast<QToolButton *>(m_toolBar->widgetForAction(m_actTraceDriver)) : nullptr;
	auto *loadButton = m_toolBar && m_actTraceLoad
		? qobject_cast<QToolButton *>(m_toolBar->widgetForAction(m_actTraceLoad)) : nullptr;
	if (watched == driverButton || watched == loadButton) {
		auto *button = static_cast<QToolButton *>(watched);
		if (event->type() == QEvent::MouseButtonRelease) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() == Qt::LeftButton && button->rect().contains(mouse->pos())) {
				// 单击：让松开事件正常走完（释放 Qt 的内部鼠标抓取），临时屏蔽按钮
				// 与动作信号以免打开追踪窗口，随后再弹出位置菜单。
				const bool drivers = button == driverButton;
				QAction *action = drivers ? m_actTraceDriver : m_actTraceLoad;
				button->blockSignals(true);
				action->blockSignals(true);
				QPointer<QToolButton> guardedButton(button);
				QPointer<QAction> guardedAction(action);
				QTimer::singleShot(0, this, [this, guardedButton, guardedAction, drivers] {
					if (guardedButton)
						guardedButton->blockSignals(false);
					if (guardedAction)
						guardedAction->blockSignals(false);
					if (!guardedButton)
						return;
					if (m_settings.tracePopupLayout == QLatin1String("tree")) {
						showTracePositionMenu(drivers, QString(), -1);
						return;
					}
					QMenu *menu = drivers ? m_traceDriverMenu : m_traceLoadMenu;
					if (menu)
						menu->popup(guardedButton->mapToGlobal(
							QPoint(0, guardedButton->height())));
				});
			}
		}
		return QMainWindow::eventFilter(watched, event);
	}
	// QTabBar 会在首次显示/样式变化/页签切换时重建或重设滚动按钮，
	// 因此在标签栏或按钮事件之后再套一次自绘小箭头。
	if (auto *bar = qobject_cast<QTabBar *>(watched)) {
		if (event->type() == QEvent::ChildAdded) {
			auto *child = static_cast<QChildEvent *>(event)->child();
			if (auto *button = qobject_cast<QToolButton *>(child)) {
				QTimer::singleShot(0, button, [button] { applyScrollButtonStyle(button); });
			}
		} else if (event->type() == QEvent::Show || event->type() == QEvent::Polish
			|| event->type() == QEvent::StyleChange
			|| event->type() == QEvent::LayoutRequest) {
			QTimer::singleShot(0, bar, [bar] {
				for (QToolButton *button : bar->findChildren<QToolButton *>())
					applyScrollButtonStyle(button);
			});
		}
	}
	if (auto *button = qobject_cast<QToolButton *>(watched)) {
		if (event->type() == QEvent::Show || event->type() == QEvent::Polish
			|| event->type() == QEvent::StyleChange)
			QTimer::singleShot(0, button, [button] { applyScrollButtonStyle(button); });
	}
	if ((event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove
		|| event->type() == QEvent::Drop) && m_editorSplit) {
		auto *drop = static_cast<QDropEvent *>(event);
		if (drop->mimeData() && drop->mimeData()->hasFormat(QLatin1String(editorTabMimeType()))) {
			QWidget *target = qobject_cast<QWidget *>(watched);
			if (target && (target == m_editorSplit || m_editorSplit->isAncestorOf(target))
				&& !qobject_cast<EditorTabBar *>(target)) {
				if (event->type() != QEvent::Drop) {
					drop->acceptProposedAction();
					return true;
				}
				auto *source = qobject_cast<EditorTabBar *>(drop->source());
				bool ok = false;
				const int sourceIndex = drop->mimeData()
					->data(QLatin1String(editorTabMimeType())).toInt(&ok);
				if (source && ok) {
					Tab *tab = tabAt(source->group(), sourceIndex);
					QWidget *groupWidget = target;
					while (groupWidget && !qobject_cast<QTabWidget *>(groupWidget))
						groupWidget = groupWidget->parentWidget();
					auto *targetGroup = qobject_cast<QTabWidget *>(groupWidget);
					if (!targetGroup)
						targetGroup = activeTabs();
					if (tab && targetGroup) {
						const QPoint globalPos = target->mapToGlobal(drop->pos());
						const QPoint local = targetGroup->mapFromGlobal(globalPos);
						const int w = targetGroup->width();
						const int h = targetGroup->height();
						Qt::Edge edge = static_cast<Qt::Edge>(0);
						if (w > 0 && h > 0) {
							if (local.x() < w / 4)
								edge = Qt::LeftEdge;
							else if (local.x() > (w * 3) / 4)
								edge = Qt::RightEdge;
							else if (local.y() < h / 4)
								edge = Qt::TopEdge;
							else if (local.y() > (h * 3) / 4)
								edge = Qt::BottomEdge;
						}
						if (!m_secondaryTabs) {
							// 单栏时拖到编辑区任意位置都分栏；中间按左右分，靠上/下按上下分。
							if (edge == 0)
								edge = local.x() < w / 2 ? Qt::LeftEdge : Qt::RightEdge;
							splitTab(tab, edge);
						} else if (edge != 0) {
							m_editorSplit->setOrientation(edge == Qt::LeftEdge
								|| edge == Qt::RightEdge ? Qt::Horizontal : Qt::Vertical);
							if (tab->group == targetGroup)
								splitTab(tab, edge);
							else
								moveTabToGroup(tab, targetGroup, -1);
						} else {
							moveTabToGroup(tab, targetGroup, -1);
						}
						drop->acceptProposedAction();
						return true;
					}
				}
			}
		}
	}
	if (m_signalCycle.active && event->type() == QEvent::KeyPress) {
		auto *key = static_cast<QKeyEvent *>(event);
		if (key->key() == Qt::Key_Escape)
			resetSignalCycle(true);
	} else if (m_signalCycle.active && event->type() == QEvent::MouseButtonPress) {
		// qApp 级过滤器拿到的 watched 不一定是最终子控件；以鼠标下真实控件为准。
		QWidget *target = QApplication::widgetAt(QCursor::pos());
		if (!target)
			target = qobject_cast<QWidget *>(watched);
		const bool insideOutline = target && m_outline
			&& (target == m_outline || m_outline->isAncestorOf(target));
		if (!insideOutline)
			resetSignalCycle(false);
	}
	if (qobject_cast<QDockWidget *>(watched)
		&& (event->type() == QEvent::Resize || event->type() == QEvent::Move
			|| event->type() == QEvent::Show || event->type() == QEvent::Hide)) {
		scheduleWindowLayoutSave();
	}
	return QMainWindow::eventFilter(watched, event);
}

void MainWindow::createToolBar() {
	m_toolBar = new QToolBar(QStringLiteral("导航与追踪"), this);
	m_toolBar->setObjectName(QStringLiteral("mainToolBar"));
	m_toolBar->setMovable(false);
	m_toolBar->setFloatable(false);
	m_toolBar->setIconSize(QSize(14, 14));
	// 工具栏只保留文字：图标+文字在 Qt6 下每个按钮要多占近 20px，整条工具栏显得空。
	// 各动作仍保留图标（菜单/其它入口可复用），这里只改变工具栏的呈现方式。
	m_toolBar->setToolButtonStyle(Qt::ToolButtonTextOnly);
	// 用样式度量压掉按钮内部留白，而不是固定宽度（中文会被裁）。
	m_toolBar->setStyle(new CompactToolBarStyle);

	auto add = [this](QAction *action, const char *icon) {
		action->setIcon(QIcon::fromTheme(QString::fromLatin1(icon)));
		m_toolBar->addAction(action);
	};
	add(m_actSave, "document-save");
	add(m_actUndo, "edit-undo");
	add(m_actRedo, "edit-redo");
	m_markdownAction->setIconText(QStringLiteral("排版"));
	m_toolBar->addAction(m_markdownAction);
	m_markdownAction->setVisible(false);
	m_toolBar->addSeparator();
	add(m_actHistoryBack, "go-previous");
	add(m_actHistoryForward, "go-next");
	add(m_actLocateFile, "go-jump");
	add(m_actGotoLine, "go-jump");
	add(m_actLeftDock, "view-list-details");
	add(m_actOutputDock, "dialog-information");
	m_toolBar->addSeparator();
	m_lintButton = new SplitMenuToolButton(m_toolBar);
	m_lintButton->setObjectName(QStringLiteral("lintButton"));
	// 尾随空格撑开文字与自绘 ▾ 的间隙，对齐「书签 ▾」的空格；可见文本仍恒为 Lint。
	m_lintButton->setText(QStringLiteral("Lint "));
	m_lintButton->setPopupMode(QToolButton::MenuButtonPopup);
	m_lintButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_lintButton->setIcon(QIcon::fromTheme(QStringLiteral("tools-report-bug")));
	m_lintMenu = new QMenu(m_lintButton);
	m_lintMenu->setObjectName(QStringLiteral("lintMenu"));
	// 不用 QToolButton::setMenu：菜单打开会把按钮置成 On 状态，平台样式在该状态
	// 用 HighlightedText 画文字，米色主题下整段文字会消失；分裂按钮自己 popup 菜单。
	if (auto *lintButton = qobject_cast<SplitMenuToolButton *>(m_lintButton))
		lintButton->setPopupMenu(m_lintMenu);
	connect(m_lintButton, &QToolButton::clicked, this, &MainWindow::runLint);
	m_toolBar->addWidget(m_lintButton);
	// 不设固定宽度：按钮在应用 UI 字体前创建，手写 text+余量会在 Qt5 字体下
	// 把 Lint 截成“Lin”；交给 sizeHint 随字体与菜单箭头一起算。
	rebuildLintMenu();
	updateLintButton();
	add(m_actClipboardHistory, "edit-paste");
	m_clipboardButton = qobject_cast<QToolButton *>(
		m_toolBar->widgetForAction(m_actClipboardHistory));
	// 剪贴板历史：最近区仅在本次运行；固定项写状态目录，跨会话恢复。
	m_clipboardHistory = std::make_unique<clipboard::ClipboardHistory>();
	m_clipboardHistory->load();
	m_clipboardPopup = new clipboard::ClipboardPopup(m_clipboardHistory.get(), this);
	m_clipboardPopup->setSettings(m_settings);
	connect(m_clipboardPopup, &clipboard::ClipboardPopup::pasteRequested, this,
		[this](const QString &text, bool copyOnly) {
			if (copyOnly) {
				QGuiApplication::clipboard()->setText(text);
				onNotice(QStringLiteral("已复制到剪贴板（未插入）"));
				return;
			}
			EditorView *target = m_clipboardTargetEditor.data();
			if (target && target->insertTextAtSelection(text)) {
				target->setFocus();
				onNotice(QStringLiteral("已插入剪贴板历史内容"));
				return;
			}
			QGuiApplication::clipboard()->setText(text);
			onNotice(QStringLiteral("没有可插入的编辑器或文档只读，已复制到剪贴板"));
		});
	connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] {
		if (!m_clipboardHistory)
			return;
		const QString text = QGuiApplication::clipboard()->text();
		if (text.isEmpty())
			return;
		m_clipboardHistory->addText(text);
		if (m_clipboardPopup && m_clipboardPopup->isVisible())
			m_clipboardPopup->refreshFromHistory();
	});
	m_toolBar->addSeparator();
	add(m_actDefinition, "go-jump");
	add(m_actAssignment, "go-jump");
	add(m_actComplete, "edit-find");
	add(m_actColumnMode, "edit-select");
	add(m_actAnchorOutline, "view-list-details");
	add(m_actAddFileHeader, "insert-text");
	m_toolBar->addSeparator();
	add(m_actTraceDriver, "go-up");
	add(m_actTraceLoad, "go-down");
	m_toolBar->addSeparator();
	add(m_actOpenTerminal, "utilities-terminal");
	add(m_actOpenInGvim, "accessories-text-editor");
	add(m_actGvimMode, "input-keyboard");
	add(m_actBuiltinPinyin, "input-method");
	connect(m_actLeftDock, &QAction::triggered, this, [this](bool shown) {
		setLeftDocksVisible(shown);
	});
	addToolBar(Qt::TopToolBarArea, m_toolBar);
	compactToolBarButtons();

	// 驱动/负载按钮两种模式（设置里可切换）：
	// - 弹窗模式（默认）：单击弹出位置菜单，在按钮下方选择后跳转；
	// - 窗口模式：单击直接打开底部追踪面板。
	// 菜单不挂到 QToolButton 上，弹出和动作抑制由 qApp 级过滤器处理。
	auto *driverButton = qobject_cast<QToolButton *>(
		m_toolBar->widgetForAction(m_actTraceDriver));
	auto *loadButton = qobject_cast<QToolButton *>(
		m_toolBar->widgetForAction(m_actTraceLoad));
	if (driverButton && loadButton) {
		m_traceDriverMenu = new QMenu(this);
		m_traceLoadMenu = new QMenu(this);
		m_traceDriverMenu->setObjectName(QStringLiteral("traceDriverMenu"));
		m_traceLoadMenu->setObjectName(QStringLiteral("traceLoadMenu"));
		connect(m_traceDriverMenu, &QMenu::aboutToShow, this,
			[this] { populateTraceMenu(true); });
		connect(m_traceLoadMenu, &QMenu::aboutToShow, this,
			[this] { populateTraceMenu(false); });
	}
	updateHistoryActions();
}

void MainWindow::initializeTemplateLibrary() {
	m_templateDirectory = hdl::defaultUserTemplateDirectory();
	reloadTemplateLibrary(false);

	m_templateWatcher = new QFileSystemWatcher(this);
	m_templateReloadTimer = new QTimer(this);
	m_templateReloadTimer->setSingleShot(true);
	m_templateReloadTimer->setInterval(250);
	connect(m_templateWatcher, &QFileSystemWatcher::directoryChanged, this,
		[this] { m_templateReloadTimer->start(); });
	connect(m_templateWatcher, &QFileSystemWatcher::fileChanged, this,
		[this] { m_templateReloadTimer->start(); });
	connect(m_templateReloadTimer, &QTimer::timeout, this,
		[this] { reloadTemplateLibrary(true); });
	refreshTemplateWatchPaths();
#ifdef Q_OS_MACOS
	// FSEvents can miss changes while the native watch is being registered.
	// Check metadata only, and rescan templates only when a watched path changes.
	auto *poll = new QTimer(this);
	poll->setInterval(1000);
	connect(poll, &QTimer::timeout, this, [this] {
		if (m_templateReloadTimer->isActive()) return;
		for (auto it = m_templateStamps.cbegin(); it != m_templateStamps.cend(); ++it) {
			if (QFileInfo(it.key()).lastModified() != it.value()) {
				m_templateReloadTimer->start();
				break;
			}
		}
	});
	poll->start();
#endif
}

void MainWindow::reloadTemplateLibrary(bool notify) {
	QString error;
	hdl::reloadUserTemplates(m_templateDirectory, &error);
	refreshTemplateWatchPaths();
	if (notify && !error.isEmpty())
		onNotice(QStringLiteral("模板扫描警告：%1").arg(error));
}

void MainWindow::refreshTemplateWatchPaths() {
	if (!m_templateWatcher)
		return;
	QStringList paths;
	QSet<QString> seen;
	const auto addPath = [&paths, &seen](const QString &path) {
		if (path.isEmpty() || seen.contains(path))
			return;
		seen.insert(path);
		paths.append(path);
	};
	const QFileInfo root(m_templateDirectory);
	if (root.exists()) {
		addPath(root.absoluteFilePath());
		QDirIterator dirs(root.absoluteFilePath(), QDir::Dirs | QDir::NoDotAndDotDot,
			QDirIterator::Subdirectories);
		while (dirs.hasNext())
			addPath(dirs.next());
		QDirIterator files(root.absoluteFilePath(),
			{QStringLiteral("*.tmpl"), QStringLiteral("*.snippet")},
			QDir::Files, QDirIterator::Subdirectories);
		while (files.hasNext())
			addPath(files.next());
	} else {
		const QString parent = root.absolutePath();
		if (QFileInfo(parent).isDir())
			addPath(parent);
	}
	QStringList existing = m_templateWatcher->files();
	existing += m_templateWatcher->directories();
	for (const QString &path : existing) {
		if (!seen.contains(path))
			m_templateWatcher->removePath(path);
	}
#ifdef Q_OS_MACOS
	m_templateStamps.clear();
	m_templateStamps.insert(m_templateDirectory, root.lastModified());
	for (const auto &path : paths)
		if (root.exists()) m_templateStamps.insert(path, QFileInfo(path).lastModified());
#endif
	m_templateWatcher->addPaths(paths);
}

void MainWindow::initializeLintTools()
{
	m_lintTools = m_settings.lintTools;
	m_lintSelectedTool = m_settings.lintSelectedTool.isEmpty()
		? QStringLiteral("builtin") : m_settings.lintSelectedTool;
	bool changed = false;
	for (lint::ToolConfig &tool : m_lintTools) {
		if (lint::initializePresetArguments(&tool))
			changed = true;
	}
	if (!m_settings.lintAutoDiscoveryDone) {
		if (m_lintTools.isEmpty()) {
			const QVector<lint::ToolConfig> discovered = lint::discoverPresetTools();
			if (!discovered.isEmpty()) {
				m_lintTools = discovered;
				m_settings.lintAutoDiscoveryDone = true;
				changed = true;
			}
		} else {
			m_settings.lintAutoDiscoveryDone = true;
			changed = true;
		}
	}
	if (m_lintSelectedTool != QLatin1String("builtin")
		&& lintToolById(m_lintSelectedTool).id.isEmpty())
		m_lintSelectedTool = QStringLiteral("builtin");
	m_settings.lintTools = m_lintTools;
	m_settings.lintSelectedTool = m_lintSelectedTool;
	if (changed)
		saveSettings();

	m_lintSourceTitles.insert(QStringLiteral("lint:builtin"), QStringLiteral("内置 Lint"));
	for (const lint::ToolConfig &tool : m_lintTools)
		m_lintSourceTitles.insert(QStringLiteral("lint:") + tool.id, tool.name);

	m_lintRunner = new lint::LintRunner(this);
	connect(m_lintRunner, &lint::LintRunner::started, this,
		[this](const QString &, const QString &name) {
			showTransientNotice(QStringLiteral("正在运行 Lint：%1…").arg(name));
			updateLintButton();
			rebuildLintMenu();
		});
	connect(m_lintRunner, &lint::LintRunner::finished, this, &MainWindow::finishLint);

	m_lintCleanup = new lint::LintCleanup(this);
	connect(m_lintCleanup, &lint::LintCleanup::started, this, [this](int total) {
		// 菜单由 runLintCleanup() 延迟重建；这里只提示，避免在触发动作的信号里删它。
		showTransientNotice(QStringLiteral("正在清理 %1 个外部工具…").arg(total));
	});
	connect(m_lintCleanup, &lint::LintCleanup::finished, this,
		&MainWindow::finishLintCleanup);
}

void MainWindow::rebuildLintMenu()
{
	if (!m_lintMenu)
		return;
	delete m_lintGroup;
	m_lintGroup = new QActionGroup(m_lintMenu);
	m_lintGroup->setExclusive(true);
	m_lintMenu->clear();
	const bool lintRunning = m_lintRunner && m_lintRunner->running();
	const bool cleanupRunning = m_lintCleanup && m_lintCleanup->running();
	auto addTool = [this, cleanupRunning](const QString &id, const QString &name) {
		QAction *action = m_lintMenu->addAction(name);
		action->setCheckable(true);
		action->setData(id);
		action->setChecked(id == m_lintSelectedTool);
		action->setEnabled(!cleanupRunning);
		m_lintGroup->addAction(action);
		connect(action, &QAction::triggered, this, [this, id] {
			selectLintTool(id, true);
		});
	};
	addTool(QStringLiteral("builtin"), QStringLiteral("内置 Lint"));
	if (!m_lintTools.isEmpty())
		m_lintMenu->addSeparator();
	for (const lint::ToolConfig &tool : m_lintTools)
		addTool(tool.id, tool.name);
	m_lintMenu->addSeparator();
	QAction *settingsAction = m_lintMenu->addAction(QStringLiteral("Lint 工具设置…"));
	settingsAction->setObjectName(QStringLiteral("actionLintSettings"));
	connect(settingsAction, &QAction::triggered, this, &MainWindow::openLintSettings);
	if (lintRunning) {
		QAction *cancelAction = m_lintMenu->addAction(QStringLiteral("取消运行中的 Lint"));
		cancelAction->setObjectName(QStringLiteral("actionLintCancel"));
		connect(cancelAction, &QAction::triggered, m_lintRunner, &lint::LintRunner::cancel);
	}
	if (cleanupRunning) {
		QAction *cancelCleanup = m_lintMenu->addAction(QStringLiteral("取消清理"));
		cancelCleanup->setObjectName(QStringLiteral("actionLintCleanupCancel"));
		connect(cancelCleanup, &QAction::triggered, m_lintCleanup, &lint::LintCleanup::cancel);
	}
	int cleanupCount = 0;
	for (const lint::ToolConfig &tool : m_lintTools) {
		if (!tool.cleanupCommand.trimmed().isEmpty())
			++cleanupCount;
	}
	QAction *cleanupAction = m_lintMenu->addAction(QStringLiteral("清理外部工具"));
	cleanupAction->setObjectName(QStringLiteral("actionLintCleanup"));
	cleanupAction->setEnabled(cleanupCount > 0 && !lintRunning && !cleanupRunning);
	cleanupAction->setToolTip(cleanupCount > 0
		? QStringLiteral("依次执行 %1 个工具的清理指令").arg(cleanupCount)
		: QStringLiteral("没有配置清理指令；可在“Lint 工具设置…”里填写"));
	connect(cleanupAction, &QAction::triggered, this, &MainWindow::runLintCleanup);
}

void MainWindow::updateLintButton()
{
	if (!m_lintButton)
		return;
	const lint::ToolConfig tool = lintToolById(m_lintSelectedTool);
	const QString name = m_lintSelectedTool == QLatin1String("builtin")
		? QStringLiteral("内置 Lint") : (tool.id.isEmpty() ? m_lintSelectedTool : tool.name);
	// 按钮文本恒为 Lint：工具名只进 tooltip 与菜单勾选，避免 Qt5/Qt6 菜单按钮行为差异
	// 或后续改动把选中工具名写上面板按钮。尾随空格只用于撑开与自绘箭头的间隙。
	m_lintButton->setText(QStringLiteral("Lint "));
	m_lintButton->setToolTip(QStringLiteral("Lint：%1（点击运行；右侧箭头选择工具）").arg(name));
}

void MainWindow::selectLintTool(const QString &id, bool runNow)
{
	m_lintSelectedTool = id;
	m_settings.lintSelectedTool = id;
	saveSettings();
	rebuildLintMenu();
	updateLintButton();
	if (runNow)
		runLint();
}

lint::ToolConfig MainWindow::lintToolById(const QString &id) const
{
	for (const lint::ToolConfig &tool : m_lintTools) {
		if (tool.id == id)
			return tool;
	}
	return {};
}

QString MainWindow::currentLintProjectDir() const
{
	if (!m_project.config.projectDir.isEmpty())
		return m_project.config.projectDir;
	if (DocumentService *document = const_cast<MainWindow *>(this)->currentDocument()) {
		const QString path = document->filePath();
		if (!path.isEmpty())
			return QFileInfo(path).absolutePath();
	}
	return QDir::currentPath();
}

QStringList MainWindow::lintProjectFiles(bool includeUvm) const
{
	QStringList files;
	const auto add = [&files](const QString &path) {
		const QString suffix = QFileInfo(path).suffix().toLower();
		if ((suffix == QLatin1String("v") || suffix == QLatin1String("sv"))
			&& !files.contains(path))
			files.append(path);
	};
	if (m_hasProject) {
		for (const QString &path : m_project.files)
			add(path);
		if (includeUvm) {
			for (const QString &path : m_project.uvmFiles)
				add(path);
		}
	}
	if (files.isEmpty()) {
		if (DocumentService *document = const_cast<MainWindow *>(this)->currentDocument()) {
			const QString path = document->filePath();
			if (!path.isEmpty())
				add(path);
		}
	}
	return files;
}

void MainWindow::runLint()
{
	if (m_lintRunner && m_lintRunner->running()) {
		onNotice(QStringLiteral("Lint 正在运行；请等待结束或从 Lint 菜单取消"));
		return;
	}
	if (m_lintCleanup && m_lintCleanup->running()) {
		onNotice(QStringLiteral("正在清理外部工具；请等待结束或从 Lint 菜单取消清理"));
		return;
	}
	const lint::ToolConfig tool = lintToolById(m_lintSelectedTool);
	if (tool.id.isEmpty() && m_lintSelectedTool != QLatin1String("builtin")) {
		m_lintSelectedTool = QStringLiteral("builtin");
		updateLintButton();
	}
	m_lintIssues.clear();
	refreshIssues();
	if (m_lintSelectedTool == QLatin1String("builtin")) {
		runBuiltinLint();
	} else {
		runExternalLint(tool);
	}
}

void MainWindow::runBuiltinLint()
{
	const QStringList files = lintProjectFiles(false);
	if (files.isEmpty()) {
		onNotice(QStringLiteral("没有可 Lint 的 Verilog/SystemVerilog 文件"));
		return;
	}
	showTransientNotice(QStringLiteral("正在运行内置 Lint…"));
	QTimer::singleShot(0, this, [this, files] {
		QVector<issues::Issue> issues;
		if (m_hasProject)
			collectProjectIssues(issues);
		// 打开文件的实时检查（语法/环境/YAML/隐式线网）与项目索引可能重叠，
		// 统一改写来源后按位置与消息去重。
		for (const Tab &tab : m_tabList) {
			if (!tab.editor || !tab.document || tab.document->filePath().isEmpty())
				continue;
			issues += tab.editor->diagnosticIssues();
		}
		issues += lint::scanBuiltinRules(files, QStringLiteral("lint:builtin"));
		for (issues::Issue &issue : issues)
			issue.origin = QStringLiteral("lint:builtin");
		QSet<QString> seen;
		QVector<issues::Issue> unique;
		unique.reserve(issues.size());
		for (const issues::Issue &issue : issues) {
			const QString key = issue.file + QLatin1Char('|') + QString::number(issue.line)
				+ QLatin1Char('|') + QString::number(issue.column) + QLatin1Char('|')
				+ QString::number(static_cast<int>(issue.severity)) + QLatin1Char('|')
				+ issue.message;
			if (seen.contains(key))
				continue;
			seen.insert(key);
			unique.append(issue);
		}
		issues = unique;
		std::sort(issues.begin(), issues.end(), issues::issueLessThan);
		int errors = 0;
		int warnings = 0;
		for (const issues::Issue &issue : issues) {
			if (issue.severity == issues::Severity::Error)
				++errors;
			else if (issue.severity == issues::Severity::Warning)
				++warnings;
		}
		finishLint(QStringLiteral("builtin"), QStringLiteral("内置 Lint"), issues,
			QStringLiteral("内置 Lint：%1 个错误，%2 个警告").arg(errors).arg(warnings),
			false, false);
	});
}

void MainWindow::runExternalLint(const lint::ToolConfig &tool)
{
	lint::LintRunner::Context context;
	context.projectDir = currentLintProjectDir();
	context.files = lintProjectFiles(true);
	context.includeDirs = m_project.includeDirs;
	context.defines = m_project.defines;
	context.top = m_project.config.tops.value(0);
	if (DocumentService *document = currentDocument())
		context.currentFile = document->filePath();
	// 自定义工具的指令可能自带文件列表/工程流程，不强制要求 SVEdit 先有文件；
	// 预设仍需要文件集，否则没有任何输入。
	if (context.files.isEmpty() && tool.kind != lint::ToolKind::Custom) {
		onNotice(QStringLiteral("没有可 Lint 的 Verilog/SystemVerilog 文件"));
		return;
	}
	m_lintRunner->run(tool, context);
	updateLintButton();
	rebuildLintMenu();
}

void MainWindow::finishLint(const QString &toolId, const QString &toolName,
	const QVector<issues::Issue> &issues, const QString &summary, bool canceled, bool failed)
{
	Q_UNUSED(failed)
	// 取消/超时丢弃半截结果，保留上一次面板内容。
	if (canceled) {
		onNotice(summary);
		updateLintButton();
		rebuildLintMenu();
		return;
	}
	m_lintIssues = issues;
	m_lintSourceTitles.insert(QStringLiteral("lint:") + toolId, toolName);
	if (m_issuesPanel) {
		m_issuesPanel->setSourceTitles(m_lintSourceTitles);
		refreshIssues();
		m_issuesPanel->setSourceFilter(QStringLiteral("lint:") + toolId);
	}
	if (m_issuesDock) {
		showOutputDock();
		if (!m_issuesDockSized) {
			m_issuesDockSized = true;
			resizeDocks({m_issuesDock}, {300}, Qt::Vertical);
		}
	}
	onNotice(summary);
	updateLintButton();
	rebuildLintMenu();
}

void MainWindow::runLintCleanup()
{
	if (!m_lintCleanup)
		return;
	if (m_lintRunner && m_lintRunner->running()) {
		onNotice(QStringLiteral("Lint 正在运行；请等待结束后再清理"));
		return;
	}
	if (m_lintCleanup->running())
		return;
	int count = 0;
	for (const lint::ToolConfig &tool : m_lintTools) {
		if (!tool.cleanupCommand.trimmed().isEmpty())
			++count;
	}
	if (count == 0) {
		onNotice(QStringLiteral("没有配置清理指令；可在“Lint 工具设置…”里填写"));
		QTimer::singleShot(0, this, &MainWindow::rebuildLintMenu);
		return;
	}
	lint::CommandContext context;
	context.projectDir = currentLintProjectDir();
	context.files = lintProjectFiles(true);
	context.includeDirs = m_project.includeDirs;
	context.defines = m_project.defines;
	context.top = m_project.config.tops.value(0);
	m_lintCleanup->run(m_lintTools, context);
	// 当前 QAction 的 triggered 信号还在栈上；直接 clear() 会删掉正在发信号的控件。
	QTimer::singleShot(0, this, &MainWindow::rebuildLintMenu);
}

void MainWindow::finishLintCleanup(int succeeded, int failed, int skipped,
	const QString &summary, const QString &details, bool canceled)
{
	Q_UNUSED(succeeded)
	Q_UNUSED(skipped)
	onNotice(summary);
	if (!canceled && failed > 0) {
		QMessageBox box(QMessageBox::Warning, QStringLiteral("清理外部工具"),
			summary, QMessageBox::Ok, this);
		if (!details.isEmpty())
			box.setDetailedText(details);
		box.exec();
	}
	rebuildLintMenu();
}

void MainWindow::openLintSettings()
{
	SettingsDialog dialog(m_settings, shortcutSpecs(), this);
	dialog.setCurrentTab(dialog.lintTabIndex());
	dialog.setInputController(&m_input);
	dialog.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	if (dialog.exec() != QDialog::Accepted)
		return;
	applySettings(dialog.settings());
	saveSettings();
	onNotice(QStringLiteral("Lint 工具设置已保存"));
}

void MainWindow::openTemplateSettings()
{
	SettingsDialog dialog(m_settings, shortcutSpecs(), this);
	dialog.setCurrentTab(dialog.templateTabIndex());
	dialog.setInputController(&m_input);
	dialog.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	const int result = dialog.exec();
	reloadTemplateLibrary(false);
	if (result != QDialog::Accepted)
		return;
	applySettings(dialog.settings());
	saveSettings();
	onNotice(QStringLiteral("模板设置已保存"));
}

void MainWindow::applyLintSettings()
{
	m_lintTools = m_settings.lintTools;
	m_lintSelectedTool = m_settings.lintSelectedTool.isEmpty()
		? QStringLiteral("builtin") : m_settings.lintSelectedTool;
	if (m_lintSelectedTool != QLatin1String("builtin")
		&& lintToolById(m_lintSelectedTool).id.isEmpty())
		m_lintSelectedTool = QStringLiteral("builtin");
	m_lintSourceTitles.clear();
	m_lintSourceTitles.insert(QStringLiteral("lint:builtin"), QStringLiteral("内置 Lint"));
	for (const lint::ToolConfig &tool : m_lintTools)
		m_lintSourceTitles.insert(QStringLiteral("lint:") + tool.id, tool.name);
	if (m_issuesPanel)
		m_issuesPanel->setSourceTitles(m_lintSourceTitles);
	rebuildLintMenu();
	updateLintButton();
}

void MainWindow::compactToolBarButtons() {
	if (!m_toolBar)
		return;
	for (QAction *action : m_toolBar->actions()) {
		if (!action || action->isSeparator())
			continue;
		auto *button = qobject_cast<QToolButton *>(m_toolBar->widgetForAction(action));
		if (!button)
			continue;
		// Qt5 的 QToolButton 可能沿用完整动作文字；工具栏始终用 iconText（短标签）。
		const QString label = action->iconText().isEmpty() ? action->text() : action->iconText();
		if (label.isEmpty())
			continue;
		button->setText(label);
		const QFontMetrics metrics(button->font());
		button->setFixedWidth(metrics.horizontalAdvance(label) + 10);
	}
}

void MainWindow::createStatusBar() {
	m_labelMode = new QLabel(QStringLiteral("系统输入法"), this);
	m_labelPosition = new QLabel(QStringLiteral("行 1, 列 1"), this);
	m_labelCarets = new QLabel(QStringLiteral("光标 1"), this);
	m_labelLanguage = new QLabel(QString(), this);
	m_labelLanguage->setToolTip(QStringLiteral("视图 → 语言模式可临时切换当前文件语言"));
	m_labelEncoding = new QLabel(QStringLiteral("UTF-8 · LF"), this);
	m_labelReadOnly = new QLabel(QStringLiteral("只读"), this);
	m_labelReadOnly->setObjectName(QStringLiteral("readOnlyLabel"));
	// 只读属于警告档（改了可能落不了盘）；主题切换时随档位色一起刷新。
	m_labelReadOnly->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;")
		.arg(semanticColorHtml(SemanticTier::Warning)));
	m_labelReadOnly->hide();
	m_labelFont = new QLabel(QString(), this);
	m_labelNotice = new QLabel(QString(), this);
	m_labelNotice->setObjectName(QStringLiteral("noticeLabel"));
	m_labelNotice->setTextFormat(Qt::PlainText);
	m_labelNotice->setWordWrap(false);
	m_labelNotice->setMinimumWidth(0);
	m_labelNotice->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	m_syntaxHintButton = new QToolButton(this);
	m_syntaxHintButton->setObjectName(QStringLiteral("syntaxHintButton"));
	m_syntaxHintButton->setText(QStringLiteral("提示"));
	m_syntaxHintButton->setAutoRaise(true);
	m_syntaxHintButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_syntaxHintButton->setCursor(Qt::PointingHandCursor);
	m_syntaxHintButton->setToolTip(QStringLiteral("提示：当前场景的语法、补全与操作速查"));
	connect(m_syntaxHintButton, &QToolButton::clicked, this,
		&MainWindow::showSyntaxHintMenu);

	m_noticeButton = new QToolButton(this);
	m_noticeButton->setObjectName(QStringLiteral("notificationButton"));
	m_noticeButton->setAutoRaise(true);
	m_noticeButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_noticeButton->setCursor(Qt::PointingHandCursor);
	connect(m_noticeButton, &QToolButton::clicked, this,
		&MainWindow::showNotificationCenter);

	statusBar()->addWidget(m_labelPosition);
	statusBar()->addWidget(m_labelCarets);
	statusBar()->addWidget(m_labelLanguage);
	statusBar()->addWidget(m_labelEncoding);
	statusBar()->addWidget(m_labelReadOnly);
	statusBar()->addPermanentWidget(m_labelMode);
	statusBar()->addPermanentWidget(m_labelFont);
	statusBar()->addPermanentWidget(m_labelNotice, 1);
	statusBar()->addPermanentWidget(m_syntaxHintButton);
	m_saveProjectHint = new QToolButton(this);
	m_saveProjectHint->setObjectName(QStringLiteral("saveProjectHintButton"));
	m_saveProjectHint->setText(QStringLiteral("保存为项目…"));
	m_saveProjectHint->setAutoRaise(true);
	m_saveProjectHint->setCursor(Qt::PointingHandCursor);
	m_saveProjectHint->setToolTip(
		QStringLiteral("当前是文件列表临时项目：点击生成与项目同名的 .svedit-project"));
	connect(m_saveProjectHint, &QToolButton::clicked, this, &MainWindow::saveProjectAs);
	m_saveProjectHint->hide();
	statusBar()->addPermanentWidget(m_saveProjectHint);
	statusBar()->addPermanentWidget(m_noticeButton);
	updateNotificationButton();
}

void MainWindow::wireInput() {
	connect(m_actBuiltinPinyin, &QAction::toggled, this, [this](bool enabled) {
		if (enabled && !ensurePinyinEngineLoaded()) {
			// 词库不可用：把开关拨回去，但不要再触发一次本处理函数
			{
				const QSignalBlocker blocker(m_actBuiltinPinyin);
				m_actBuiltinPinyin->setChecked(false);
			}
			updateBuiltinPinyinAction();
			updateStatusBar();
			return;
		}
		// 一个开关同时管住代码区与自有输入框，否则两处会各自漂移。
		for (Tab &tab : m_tabList)
			tab.editor->setBuiltinInputEnabled(enabled);
		m_searchPanel->setBuiltinInputEnabled(enabled);
		m_hierarchy->setBuiltinInputEnabled(enabled);
		m_uvmPanel->setBuiltinInputEnabled(enabled);
		m_outline->setBuiltinInputEnabled(enabled);
		if (m_fileTree)
			m_fileTree->setBuiltinInputEnabled(enabled);
		updateBuiltinPinyinAction();
		updateStatusBar();
	});

	connect(m_actAddCaret, &QAction::triggered, this, [this] {
		EditorView *editor = currentEditor();
		if (!editor)
			return;
		if (!editor->addCaretAtNextOccurrence())
			onNotice(QStringLiteral("没有更多相同文本可添加光标"));
		updateStatusBar();
	});
	connect(m_actSingleCaret, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor()) {
			editor->reduceToSingleCaret();
			updateStatusBar();
		}
	});
	connect(m_actToggleComment, &QAction::triggered, this, [this] {
		if (EditorView *editor = currentEditor())
			editor->toggleLineComment();
	});
	connect(m_actCloseTab, &QAction::triggered, this, &MainWindow::closeCurrentTab);

	connect(&m_input, &TextInputController::noticeEmitted, this, &MainWindow::onNotice);
}

void MainWindow::wireEditor(EditorView *editor, DocumentService *document) {
	editor->setInputController(&m_input);
	editor->setFilePath(document->filePath());
	if (document->binaryPreview() || document->isLossy())
		editor->setWriteProtected(true);
	else if (!document->filePath().isEmpty())
		editor->setWriteProtected(p4::isReadOnly(document->filePath()));
	editor->setWriteUnlockHandler([this, editor, document]() -> bool {
		if (document && document->binaryPreview())
			return false;
		if (document && document->isLossy()) {
			// 编码坏字节不能用“强制可写”绕过；必须先修复，修复后会重新加载并解除保护。
			openEncodingRepairForDocument(document);
			return false;
		}
		const QString path = document ? document->filePath() : QString();
		if (path.isEmpty() || !p4::isReadOnly(path))
			return true;
		return promptReadOnlyForDocument(editor, document);
	});
	editor->setFormalPortDirectionResolver([this](const QString &module, const QString &port) {
		return m_projectIndex.portDirection(module, port);
	});
	editor->setAutoModuleResolver([this](const QString &moduleName, auto_::ModuleInfo *info) {
		// 取索引**选定**的那条定义（宏名先展开，重复定义沿用「第一个 wins」），
		// 与层次树/跳转/模块图同一口径；按扫描顺序自己挑第一个同名单元会各说一套。
		const project::ProjectIndex::ParsedUnit *unit = m_projectIndex.moduleUnit(moduleName);
		if (!unit)
			return false;
		if (info)
			*info = auto_::moduleInfoFromUnit(unit->unit, unit->file);
		return true;
	});
	editor->setAutoProjectContext({hdl::projectMacros(m_project.defines), m_project.includeDirs});
	applySettingsToEditor(editor);
	// 新建标签必须继承当前的输入路由，否则切过系统透传后再打开文件会悄悄回到内置输入。
	editor->setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	editor->setColumnSelectionMode(m_actColumnMode->isChecked());
	connect(editor, &EditorView::noticeText, this, &MainWindow::onNotice);
	// Scintilla 把 URL 拖放转成 uriDropped（不往文档里插文本），这里接住按“打开文件”处理。
	connect(editor, &ScintillaEditBase::uriDropped, this, &MainWindow::openDroppedUri);
	connect(editor, &EditorView::minimapThemeChanged, this, &MainWindow::applyMinimapTheme);
	connect(editor, &EditorView::templateCompletionRequested, this,
		[this, editor](const QString &templateId, int prefixStart, int prefixEnd) {
			if (editor == currentEditor())
				insertTemplateFromCompletion(templateId, prefixStart, prefixEnd);
		});
	connect(editor, &EditorView::columnSelectionModeExited, this, [this] {
		if (m_actColumnMode->isChecked())
			m_actColumnMode->setChecked(false);
	});
	connect(editor, &EditorView::gvimStateChanged, this, [this, editor] {
		if (editor == currentEditor())
			updateGvimUi();
	});
	connect(editor, &EditorView::gvimFileCommandRequested, this,
		[this, editor](const QString &command) {
			if (editor == currentEditor())
				handleGvimFileCommand(editor, command);
		});
	// YAML 编辑期诊断：只刷新状态栏提醒，不进通知中心，避免打字过程中刷屏。
	connect(editor, &EditorView::yamlDiagnosticsChanged, this,
		[this, editor](const QVector<yaml::Issue> &issues) {
			if (editor != currentEditor())
				return;
			showTransientNotice(yamlDiagnosticsText(issues));
		});
	connect(editor, &EditorView::diagnosticsChanged, this,
		[this] { scheduleIssuesRefresh(); });
	connect(editor, &EditorView::caretPositionChanged, this, [this, editor] {
		if (editor == currentEditor()) {
			updateStatusBar();
			updateSearchSelectionAvailability();
			m_lastNavigationPoint = navigationPointFor(editor);
			if (editor->gvimEnabled())
				updateGvimBar(editor);
			// 独立窗口有自己的状态行，跟随它自己的当前编辑器。
			if (Tab *tab = tabForEditor(editor); tab && isDetachedGroup(tab->group)) {
				if (DetachedEditorWindow *win = windowForGroup(tab->group))
					refreshDetachedChrome(win);
			}
		}
	});
	connect(editor, &ScintillaEditBase::focusChanged, this, [this, editor](bool focused) {
		if (!focused)
			return;
		Tab *tab = tabForEditor(editor);
		if (!tab || !tab->group || tab->group == m_activeTabs)
			return;
		m_activeTabs = tab->group;
		m_editor = editor;
		m_lastNavigationPoint = navigationPointFor(editor);
		updateStatusBar();
		updateTitle();
		refreshOutline();
		refreshTasks();
		scheduleIssuesRefresh();
	});
	connect(editor, &EditorView::textModified, this, [this, editor] {
		if (m_signalCycle.active)
			resetSignalCycle(false);
		if (m_historyTimer)
			m_historyTimer->start();
		if (editor == currentEditor())
			updateEditActions();
	});
	connect(editor, &EditorView::signalTraceRequested, this,
		[this](const QString &symbol, int position, bool drivers) {
			showTracePositionMenu(drivers, symbol, position);
		});
	connect(editor, &EditorView::signalTraceContextMenuRequested, this,
		&MainWindow::handleTraceContextMenuRequest);
	connect(editor, &EditorView::moduleDiagramRequested, this,
		&MainWindow::addSignalToModuleDiagram);
	connect(editor, &EditorView::drawModuleDiagramRequested, this,
		&MainWindow::drawModuleDiagramForSymbol);
	connect(editor, &EditorView::wireUpRequested, this,
		[this](const QString &symbol, int position) {
			// 光标处是实例名 → 在当前模块的图里从这个实例起；
			// 是端口名 → 走「模块端口」路径（需要父层实例）；
			// 都不是 → 在当前模块的图里让用户选起点。
			EditorView *view = currentEditor();
			DocumentService *document = currentDocument();
			if (!view || !document || symbol.isEmpty() || position < 0) {
				onNotice(QStringLiteral("光标处不是端口或实例名"));
				return;
			}
			const hdl::HdlDocument parsed
				= hdl::parseHdl(analysisText(view->documentText()));
			const hdl::HdlUnit *unit = hdl::unitAtLine(parsed, view->lineAtPosition(position));
			if (!unit) {
				onNotice(QStringLiteral("光标不在模块内"));
				return;
			}
			for (const hdl::HdlInstance &instance : unit->instances) {
				if (instance.instanceName == symbol) {
					showWireUpForInstance(unit->name, symbol);
					return;
				}
			}
			for (const hdl::HdlPort &port : unit->ports) {
				if (port.name == symbol) {
					showWireUpForModule(unit->name, symbol);
					return;
				}
			}
			// 模块名本身：在它的图里接线。
			if (unit->name == symbol) {
				showWireUpForModule(symbol, QString());
				return;
			}
			onNotice(QStringLiteral("光标处不是端口或实例名"));
		});
	connect(editor, &EditorView::signalPathContextMenuRequested, this,
		[this, editor](QMenu *menu, const QString &symbol, int position) {
			if (!menu || symbol.isEmpty() || position < 0)
				return;
			const int line = editor->lineAtPosition(position);
			menu->addAction(QStringLiteral("加入波形"), this, [this, editor, symbol, line] {
				addSignalToWave(editor, symbol, line);
			});
			int candidateCount = 0;
			const QString path = signalPathForSymbolInEditor(editor, symbol, line, &candidateCount);
			if (path.isEmpty())
				return;
			QAction *action = menu->addAction(QStringLiteral("复制信号路径"));
			action->setToolTip(candidateCount > 1
				? QStringLiteral("%1\n该模块共 %2 条层次路径，右键复制当前层次选择")
					.arg(path).arg(candidateCount)
				: path);
			connect(action, &QAction::triggered, this, [this, path, candidateCount] {
				QApplication::clipboard()->setText(path);
				onNotice(candidateCount > 1
					? QStringLiteral("已复制信号路径：%1（该模块共 %2 条层次路径，已复制当前层次选择）")
						.arg(path).arg(candidateCount)
					: QStringLiteral("已复制信号路径：%1").arg(path));
			});
		});
	connect(editor, &EditorView::uvmMethodContextMenuRequested, this,
		[this, editor](QMenu *menu, const QString &symbol, int position) {
			addUvmMethodOverrideMenu(menu, editor, symbol, position);
		});
	connect(editor, &EditorView::uvmFieldEditorContextMenuRequested, this,
		[this, editor](QMenu *menu, int position) {
			if (!menu || position < 0)
				return;
			const QString className = classContextAt(
				analysisTextForFile(editor->documentText(), editor->filePath()),
				editor->lineAtPosition(position));
			if (className.isEmpty())
				return;
			QAction *action = menu->addAction(QStringLiteral("编辑 UVM 字段…"));
			connect(action, &QAction::triggered, this,
				[this, editor, className] { openUvmFieldEditor(editor, className); });
		});
	connect(editor, &EditorView::projectLineContextMenuRequested, this,
		[this](QMenu *menu, const QString &filePath, const QString &lineText, int column) {
			addProjectLineReferenceMenu(menu, filePath, lineText, column);
		});
	connect(editor, &EditorView::symbolDefinitionRequested, this,
		[this, editor](const QString &symbol, int position, bool macro) {
			gotoDefinition(editor, symbol, position, macro);
		});
	editor->setDoubleClickDrive(m_actDoubleClickDrive->isChecked());
	connect(m_actDoubleClickDrive, &QAction::toggled, editor, &EditorView::setDoubleClickDrive);
	connect(editor, &EditorView::waveSignalDropped, this,
		[this, editor](const QString &symbol, int line, const QPoint &point) {
			// 直接使用落点所在波形，避免已有选区或另一个活动波形影响目标。
			auto *hit = QApplication::widgetAt(point);
			for (const auto &tab : m_tabList) {
				auto *wave = tab.editor->findChild<svwave::WaveView *>();
				if (wave && hit && (wave == hit || wave->isAncestorOf(hit))) {
					wave->addSymbol(symbol, editor->filePath(), line);
					return;
				}
			}
		});
	connect(editor, &EditorView::signalDoubleClicked, this,
		[this, editor](const QString &symbol, int position, bool load) {
			if (editor != currentEditor())
				return;
			if (load)
				showTracePositionMenu(false, symbol, position);
			else
				gotoAssignment(editor, symbol, position, true);
		});
	connect(editor, &EditorView::signalAssignmentRequested, this,
		[this, editor](const QString &symbol, int position) {
			gotoAssignment(editor, symbol, position);
		});
	connect(editor, &EditorView::hierarchyUpRequested, this,
		[this, editor](const QString &symbol, int position) {
			gotoHierarchyUp(editor, symbol, position);
		});
	connect(editor, &EditorView::hierarchyEnterRequested, this,
		[this, editor](const QString &symbol, int position) {
			gotoHierarchyEnter(editor, symbol, position);
		});
	connect(editor, &EditorView::caseBranchJumpRequested, this,
		[this, editor](int line, int column) {
			navigateTo(editor->filePath(), line, column, true);
		});
	connect(editor, &EditorView::stateGraphRequested, this,
		[this, editor](int line, const QPoint &globalPos) {
			// 从菜单动作里直接开 Qt::Tool 会和正在收起的菜单抢焦点；等菜单关闭后再弹。
			QTimer::singleShot(0, this, [this, editor, line, globalPos] {
				showStateGraph(editor, line, globalPos);
			});
		});
	// 任务标签高亮用设置里的同一份标签表（含自定义标签）。
	editor->setTaskTags(m_settings.taskTags);
	connect(editor, &EditorView::textCopied, this,
		[this](const QString &file, int line, const QString &text) {
			if (!m_clipboardHistory || text.isEmpty())
				return;
			m_clipboardHistory->addText(text, file, line);
			if (m_clipboardPopup && m_clipboardPopup->isVisible())
				m_clipboardPopup->refreshFromHistory();
		});
	connect(editor, &EditorView::clipboardHistoryRequested, this,
		[this](const QPoint &globalPos) { openClipboardPopupAt(globalPos); });
	// 编辑器内 Ctrl+Shift+V 打开剪贴板历史（终端里的 Ctrl+Shift+V 仍是自己的粘贴）。
	auto *clipboardShortcut = new QShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+V")), editor);
	clipboardShortcut->setContext(Qt::WidgetWithChildrenShortcut);
	clipboardShortcut->setObjectName(QStringLiteral("clipboardHistoryShortcut"));
	connect(clipboardShortcut, &QShortcut::activated, this, [this] {
		if (m_clipboardPopup && m_clipboardPopup->isVisible()) {
			m_clipboardPopup->hide();
			return;
		}
		openClipboardPopupAt(clipboardAnchorPoint());
	});
	connect(editor, &EditorView::symbolHoverRequested, this,
		[this, editor](const QString &symbol, int position, const QPoint &globalPos, bool macro) {
			showSymbolTooltip(editor, symbol, position, globalPos, macro);
		});
	connect(editor, &EditorView::numberHoverRequested, this,
		[this, editor](const QString &token, const QPoint &globalPos) {
			showNumberTooltip(editor, token, globalPos);
		});
	connect(editor, &EditorView::dumpFieldHoverRequested, this,
		[this, editor](int position, const QPoint &globalPos) {
			showDumpFieldTooltip(editor, position, globalPos, false);
		});
	connect(editor, &EditorView::dumpFieldClicked, this,
		[this, editor](int position, const QPoint &globalPos) {
			showDumpFieldTooltip(editor, position, globalPos, true);
		});
	connect(editor, &EditorView::dumpColumnBaseChangeRequested,
		this, &MainWindow::applyDumpColumnBase);
	connect(editor, &EditorView::textModified, this, [this, editor] {
		// 结构体转储的头部/数据都参与解析，正文一变就丢缓存。
		m_dumpCaches.remove(editor);
	});
	connect(editor, &QObject::destroyed, this, [this, editor] {
		m_dumpCaches.remove(editor);
		if (m_dumpTooltipEditor == editor) {
			m_dumpTooltipEditor = nullptr;
			m_dumpTooltipPosition = -1;
		}
	});
	connect(editor, &EditorView::symbolHoverCleared, this, [this] {
		if (m_hoverTooltip && !m_hoverTooltip->pinned()) {
			// 鼠标从编辑器移进提示窗去点链接时不要把它关掉：光标还在窗内就留着，
			// 移出窗外（或点窗外、按 Esc）再收。
			if (m_hoverTooltip->frameGeometry().contains(QCursor::pos()))
				return;
			m_hoverTooltip->dismiss();
		}
		QToolTip::hideText();
	});
	connect(editor, &EditorView::lexerInstalled, this, [this](const QString &description, bool ok) {
		onNotice(ok ? QStringLiteral("词法器: %1").arg(description)
			: QStringLiteral("词法器加载失败: %1").arg(description));
	});
	// 大纲防抖刷新：任何内容变化都从同一条计时器走，避免每键解析
	if (m_outlineTimer)
		connect(editor, &EditorView::textModified, m_outlineTimer, qOverload<>(&QTimer::start));
	connect(editor, &EditorView::textModified, this, [this, editor] {
		m_analysisCache.remove(editor);
		m_analysisLru.removeAll(editor);
	});
	if (m_tasksTimer)
		connect(editor, &EditorView::textModified, m_tasksTimer, qOverload<>(&QTimer::start));
	connect(editor, &ScintillaEditBase::savePointChanged, this, [this, editor, document](bool dirty) {
		// 必须把 Scintilla 的 savePoint 状态回写到文档模型：
		// 快照、退出提示、会话判定都以 document->isDirty() 为准。
		document->setDirty(dirty);
		const int index = indexOfEditor(editor);
		if (index >= 0)
			updateTabPresentation(index);
		if (editor == currentEditor())
			updateTitle();
	});

}

int MainWindow::editorGroupCount() const {
	return m_secondaryTabs ? 2 : 1;
}

QTabWidget *MainWindow::activeTabWidget() const {
	return activeTabs();
}

QTabWidget *MainWindow::activeTabs() const {
	return m_activeTabs ? m_activeTabs : m_tabs;
}

QTabWidget *MainWindow::createEditorGroup(QWidget *host) {
	QWidget *parent = host ? host : (m_editorSplit ? static_cast<QWidget *>(m_editorSplit)
		: static_cast<QWidget *>(this));
	auto *group = new EditorTabWidget(parent);
	group->setObjectName(host ? QStringLiteral("detachedEditorTabs")
		: (m_tabs ? QStringLiteral("editorTabsSplit") : QStringLiteral("editorTabs")));
	// 先换标签栏再设标签属性：Qt 6.4 的 QTabWidget::setTabBar 只有在换栏前
	// 没动过旧标签栏的属性时，才会把新栏交给内部布局管理；反过来会停在
	// sizeHint 的窄宽度，标签被挤出可视区只剩滚动箭头。
	auto *bar = new EditorTabBar(group, group);
	group->installTabBar(bar);
	group->setTabsClosable(false);
	group->setMovable(false);
	group->setDocumentMode(true);
	bar->setTabsClosable(false);
	bar->setElideMode(Qt::ElideRight);
	connect(group, &QTabWidget::currentChanged, this, [this, group](int index) {
		onTabChanged(group, index);
		if (isDetachedGroup(group)) {
			if (DetachedEditorWindow *win = windowForGroup(group))
				refreshDetachedChrome(win);
		}
	});
	connect(group, &QTabWidget::tabCloseRequested, this, [this, group](int index) {
		if (diagram::ModuleDiagramWindow *window = diagramAt(group, index)) {
			closeDiagramTab(window);
			return;
		}
		if (SignalPathWindow *window = signalPathAt(group, index)) {
			closeSignalPathTab(window);
			return;
		}
		if (diagram::StateGraphView *view = stateGraphAt(group, index)) {
			closeStateGraphTab(view);
			return;
		}
		Tab *tab = tabAt(group, index);
		if (!tab)
			return;
		bool cancelled = false;
		closeTab(indexOfEditor(tab->editor), &cancelled);
	});
	connect(bar, &EditorTabBar::closeRequested, this, [this, group](int index) {
		if (diagram::ModuleDiagramWindow *window = diagramAt(group, index)) {
			closeDiagramTab(window);
			return;
		}
		if (SignalPathWindow *window = signalPathAt(group, index)) {
			closeSignalPathTab(window);
			return;
		}
		if (diagram::StateGraphView *view = stateGraphAt(group, index)) {
			closeStateGraphTab(view);
			return;
		}
		Tab *tab = tabAt(group, index);
		if (!tab)
			return;
		bool cancelled = false;
		closeTab(indexOfEditor(tab->editor), &cancelled);
	});
	connect(bar, &EditorTabBar::contextMenuRequested, this,
		[this, group](int index, const QPoint &globalPos) {
			showTabContextMenu(group, index, globalPos);
		});
	connect(bar, &EditorTabBar::overflowTabActivated, this, [this, group](int index) {
		if (index < 0 || index >= group->count())
			return;
		setActiveGroup(group);
		group->setCurrentIndex(index);
		if (EditorView *editor = currentEditor())
			editor->setFocus();
	});
	connect(bar, &EditorTabBar::externalUrlsDropped, this,
		&MainWindow::openDroppedUrls);
	connect(bar, &EditorTabBar::transferRequested, this,
		[this](QTabBar *sourceRaw, int sourceIndex, QTabBar *targetRaw,
			int targetIndex, int edge) {
			auto *source = qobject_cast<EditorTabBar *>(sourceRaw);
			auto *target = qobject_cast<EditorTabBar *>(targetRaw);
			if (!source || !target)
				return;
			Tab *tab = tabAt(source->group(), sourceIndex);
			QTabWidget *targetGroup = target->group();
			if (!tab || !targetGroup)
				return;
			if (isDetachedGroup(targetGroup) && !isDetachedGroup(source->group())
				&& mainEditorTabCount() <= 1) {
				onNotice(QStringLiteral("主窗口至少保留一个标签页"));
				return;
			}
			if (source->group() == targetGroup) {
				if (edge != 0) {
					splitTab(tab, static_cast<Qt::Edge>(edge));
					return;
				}
				if (tab->pinned) {
					onNotice(QStringLiteral("固定标签保持最左侧；请先取消固定再拖动"));
					return;
				}
				const int targetPage = insertionPosition(targetGroup, targetIndex);
				if (targetPage >= 0 && targetPage != sourceIndex)
					targetGroup->tabBar()->moveTab(sourceIndex, targetPage);
				return;
			}
			moveTabToGroup(tab, targetGroup, edge != 0 ? (edge == Qt::LeftEdge
				|| edge == Qt::TopEdge ? 0 : -1) : targetIndex);
			if (targetGroup == m_tabs || targetGroup == m_secondaryTabs) {
				if (edge == Qt::LeftEdge || edge == Qt::RightEdge)
					m_editorSplit->setOrientation(Qt::Horizontal);
				else if (edge == Qt::TopEdge || edge == Qt::BottomEdge)
					m_editorSplit->setOrientation(Qt::Vertical);
			}
		});
	connect(bar, &EditorTabBar::detachRequested, this, [this, group](int index) {
		Tab *tab = tabAt(group, index);
		if (!tab)
			return;
		if (isDetachedGroup(group)) {
			onNotice(QStringLiteral("独立窗口里的标签请拖回主窗口标签栏，或关闭窗口归位"));
			return;
		}
		detachTab(tab, QCursor::pos());
	});
	connect(bar, &QTabBar::tabBarClicked, this, [this, group](int) {
		setActiveGroup(group);
		if (EditorView *editor = currentEditor())
			editor->setFocus();
	});
	group->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	// 新分组的标签栏会重新创建滚动按钮，布局完成后统一换成小箭头。
	QTimer::singleShot(0, this, [this] { tuneDockChrome(); });
	return group;
}

void MainWindow::onTabChanged(QTabWidget *group, int index) {
	if (!group)
		return;
	if (m_activeTabs != group)
		m_activeTabs = group;
	if (!m_programmaticOpen && !m_historyNavigating)
		m_history.record(m_lastNavigationPoint);
	m_editor = currentEditor();
	m_lastNavigationPoint = navigationPointFor(m_editor);
	if (!m_programmaticOpen && !m_historyNavigating)
		recordCurrentLocation();
	resetSignalCycle(false);
	const int globalIndex = currentGlobalIndex();
	if (index >= 0 && globalIndex >= 0)
		applyLanguageForTab(globalIndex);
	if (!m_pathNavigating) {
		m_pathLocked = false;
		m_pathActiveIndex = -1;
	}
	updateStatusBar();
	updateTitle();
	refreshOutline();
	refreshTasks();
	scheduleIssuesRefresh();
	updateGvimUi();
	updateDiagramDock();
}

void MainWindow::setActiveGroup(QTabWidget *group) {
	if (!group || group == m_activeTabs)
		return;
	m_activeTabs = group;
	m_editor = currentEditor();
	m_lastNavigationPoint = navigationPointFor(m_editor);
	updateStatusBar();
	updateTitle();
	refreshOutline();
	refreshTasks();
	scheduleIssuesRefresh();
	updateGvimUi();
	updateDiagramDock();
}

void MainWindow::updateGvimUi() {
	EditorView *editor = currentEditor();
	const bool active = editor && editor->gvimEnabled();
	if (m_actGvimMode) {
		QSignalBlocker blocker(m_actGvimMode);
		m_actGvimMode->setChecked(active);
	}
	if (m_gvimBar)
		m_gvimBar->setVisible(active);
	if (active)
		updateGvimBar(editor);
}

void MainWindow::updateGvimBar(EditorView *editor) {
	if (!editor || !m_gvimBar || m_gvimBar->isHidden())
		return;
	if (m_gvimModeLabel)
		m_gvimModeLabel->setText(editor->gvimModeLabel());
	if (m_gvimInfoLabel) {
		const auto info = editor->gvimInfoText();
		const auto shortInfo = m_gvimInfoLabel->fontMetrics().elidedText(info, Qt::ElideMiddle, 400);
		m_gvimInfoLabel->setText(shortInfo);
		m_gvimInfoLabel->setToolTip(shortInfo == info ? QString() : info);
	}
	if (m_gvimDetailLabel)
		m_gvimDetailLabel->setText(editor->gvimDetailText());
}

MainWindow::Tab *MainWindow::tabForEditor(EditorView *editor) {
	for (Tab &tab : m_tabList) {
		if (tab.editor == editor)
			return &tab;
	}
	return nullptr;
}

MainWindow::Tab *MainWindow::tabAt(QTabWidget *group, int pageIndex) {
	if (!group || pageIndex < 0 || pageIndex >= group->count())
		return nullptr;
	QWidget *page = group->widget(pageIndex);
	for (Tab &tab : m_tabList) {
		if (tab.editor == page)
			return &tab;
	}
	return nullptr;
}

QVector<MainWindow::Tab *> MainWindow::tabsInGroup(QTabWidget *group) const {
	QVector<Tab *> result;
	if (!group)
		return result;
	for (int i = 0; i < group->count(); ++i) {
		QWidget *page = group->widget(i);
		for (int j = 0; j < m_tabList.size(); ++j) {
			if (m_tabList.at(j).editor == page) {
				result.append(const_cast<Tab *>(&m_tabList.at(j)));
				break;
			}
		}
	}
	return result;
}

diagram::ModuleDiagramWindow *MainWindow::diagramAt(QTabWidget *group, int pageIndex) const {
	if (!group || pageIndex < 0 || pageIndex >= group->count())
		return nullptr;
	QWidget *page = group->widget(pageIndex);
	for (const DiagramTab &tab : m_diagramTabs) {
		if (tab.group == group && tab.window.data() == page)
			return tab.window.data();
	}
	return nullptr;
}

void MainWindow::addDiagramTab(diagram::ModuleDiagramWindow *window, QTabWidget *group) {
	if (!window)
		return;
	for (const DiagramTab &tab : m_diagramTabs) {
		if (tab.window.data() == window) {
			activateDiagramTab(window);
			return;
		}
	}
	if (!group)
		group = m_tabs;
	const int at = insertionPosition(group, -1);
	const int page = group->insertTab(at, window,
		QStringLiteral("模块图 · %1").arg(window->moduleName()));
	group->setTabToolTip(page, window->file().isEmpty()
		? window->contextPath() : window->file());
	m_diagramTabs.append({window, group});
	group->setCurrentIndex(page);
	setActiveGroup(group);
	window->setFocus();
}

void MainWindow::activateDiagramTab(diagram::ModuleDiagramWindow *window) {
	if (!window)
		return;
	for (const DiagramTab &tab : m_diagramTabs) {
		if (tab.window.data() != window || !tab.group)
			continue;
		const int page = tab.group->indexOf(window);
		if (page >= 0)
			tab.group->setCurrentIndex(page);
		setActiveGroup(tab.group);
		window->setFocus();
		return;
	}
}

void MainWindow::closeDiagramTab(diagram::ModuleDiagramWindow *window) {
	if (!window)
		return;
	for (auto it = m_moduleDiagrams.begin(); it != m_moduleDiagrams.end();) {
		if (it.value().data() == window)
			it = m_moduleDiagrams.erase(it);
		else
			++it;
	}
	for (int i = 0; i < m_diagramTabs.size(); ++i) {
		if (m_diagramTabs.at(i).window.data() != window)
			continue;
		QTabWidget *group = m_diagramTabs.at(i).group;
		m_diagramTabs.removeAt(i);
		if (group) {
			const int page = group->indexOf(window);
			if (page >= 0)
				group->removeTab(page);
		}
		break;
	}
	// 面板由侧栏的堆栈托管：先从堆栈摘掉并释放，再销毁窗口，避免悬空页。
	if (m_diagramFilterStack) {
		if (QWidget *filter = window->filterWidget()) {
			if (m_diagramFilterStack->indexOf(filter) >= 0) {
				m_diagramFilterStack->removeWidget(filter);
				filter->deleteLater();
			}
		}
	}
	window->detachFilter();
	window->deleteLater();
	m_editor = currentEditor();
	collapseEmptyGroups();
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
}

diagram::StateGraphView *MainWindow::stateGraphAt(QTabWidget *group, int pageIndex) const
{
	if (!group || pageIndex < 0 || pageIndex >= group->count())
		return nullptr;
	QWidget *page = group->widget(pageIndex);
	for (const StateGraphTab &tab : m_stateGraphTabs) {
		if (tab.group == group && tab.view.data() == page)
			return tab.view.data();
	}
	return nullptr;
}

void MainWindow::addStateGraphTab(diagram::StateGraphView *view)
{
	if (!view)
		return;
	QTabWidget *group = m_tabs ? m_tabs : activeTabs();
	if (!group)
		return;
	if (m_stateGraphPopup == view)
		m_stateGraphPopup = nullptr;
	view->setTabMode(true);
	const int at = insertionPosition(group, -1);
	const int page = group->insertTab(at, view,
		QStringLiteral("状态跳转图 · %1").arg(view->selector()));
	group->setTabToolTip(page, view->filePath().isEmpty()
		? QStringLiteral("状态跳转图") : QStringLiteral("%1:%2")
			.arg(view->filePath()).arg(view->headerLine() + 1));
	m_stateGraphTabs.append({view, group});
	group->setCurrentIndex(page);
	setActiveGroup(group);
	view->show();
	view->setFocus();
}

void MainWindow::closeStateGraphTab(diagram::StateGraphView *view)
{
	if (!view)
		return;
	for (int i = 0; i < m_stateGraphTabs.size(); ++i) {
		if (m_stateGraphTabs.at(i).view.data() != view)
			continue;
		QTabWidget *group = m_stateGraphTabs.at(i).group;
		m_stateGraphTabs.removeAt(i);
		if (group) {
			const int page = group->indexOf(view);
			if (page >= 0)
				group->removeTab(page);
		}
		break;
	}
	if (m_stateGraphPopup == view)
		m_stateGraphPopup = nullptr;
	view->deleteLater();
	m_editor = currentEditor();
	collapseEmptyGroups();
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
}

void MainWindow::showStateGraph(EditorView *editor, int line, const QPoint &globalPos)
{
	if (!editor)
		return;
	hdl::StateGraph graph;
	if (!hdl::buildStateGraph(editor->documentText(), line, &graph)) {
		onNotice(QStringLiteral("未在该 case 中找到状态寄存器赋值，无法绘制状态跳转图"));
		return;
	}
	if (m_stateGraphPopup) {
		m_stateGraphPopup->close();
		m_stateGraphPopup->deleteLater();
	}
	const QString file = editor->filePath();
	auto *view = new diagram::StateGraphView(graph, file, m_settings.theme, this);
	QPointer<EditorView> guard(editor);
	connect(view, &diagram::StateGraphView::branchActivated, this,
		[this, guard, file](int targetLine) {
			if (!file.isEmpty()) {
				navigateTo(file, targetLine, 0, true);
				return;
			}
			if (!guard)
				return;
			recordCurrentLocation();
			guard->setCaretPosition(std::max(0, targetLine), 0);
			guard->centerLine(std::max(0, targetLine));
			guard->setFocus();
			recordCurrentLocation();
		});
	connect(view, &diagram::StateGraphView::expandRequested, this,
		[this, view] { addStateGraphTab(view); });
	connect(view, &diagram::StateGraphView::closeRequested, this, [this, view] {
		if (m_stateGraphPopup == view)
			m_stateGraphPopup = nullptr;
		view->deleteLater();
	});
	m_stateGraphPopup = view;
	view->showAt(globalPos);
}

SignalPathWindow *MainWindow::signalPathAt(QTabWidget *group, int pageIndex) const {
	if (!group || pageIndex < 0 || pageIndex >= group->count() || !m_signalPathWindow)
		return nullptr;
	if (m_signalPathGroup != group)
		return nullptr;
	return group->widget(pageIndex) == m_signalPathWindow.data() ? m_signalPathWindow.data()
		: nullptr;
}

void MainWindow::addSignalPathTab(SignalPathWindow *window, QTabWidget *group) {
	if (!window)
		return;
	if (m_signalPathWindow == window && m_signalPathGroup
		&& m_signalPathGroup->indexOf(window) >= 0) {
		activateSignalPathTab(window);
		return;
	}
	if (!group)
		group = m_tabs;
	if (!group)
		return;
	const int at = insertionPosition(group, -1);
	const int page = group->insertTab(at, window,
		QStringLiteral("信号路径图 · %1").arg(window->signal()));
	group->setTabToolTip(page, window->graph().file);
	m_signalPathWindow = window;
	m_signalPathGroup = group;
	group->setCurrentIndex(page);
	setActiveGroup(group);
	window->setFocus();
}

void MainWindow::activateSignalPathTab(SignalPathWindow *window) {
	if (!window || !m_signalPathGroup)
		return;
	const int page = m_signalPathGroup->indexOf(window);
	if (page >= 0)
		m_signalPathGroup->setCurrentIndex(page);
	setActiveGroup(m_signalPathGroup);
	window->setFocus();
}

void MainWindow::closeSignalPathTab(SignalPathWindow *window) {
	if (!window)
		return;
	if (m_signalPathGroup) {
		const int page = m_signalPathGroup->indexOf(window);
		if (page >= 0)
			m_signalPathGroup->removeTab(page);
	}
	m_signalPathWindow = nullptr;
	m_signalPathGroup = nullptr;
	window->deleteLater();
	m_editor = currentEditor();
	collapseEmptyGroups();
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
}

void MainWindow::closeCurrentTab() {
	QTabWidget *group = activeTabs();
	if (!group)
		return;
	if (diagram::ModuleDiagramWindow *window = diagramAt(group, group->currentIndex())) {
		closeDiagramTab(window);
		return;
	}
	if (SignalPathWindow *window = signalPathAt(group, group->currentIndex())) {
		closeSignalPathTab(window);
		return;
	}
	if (diagram::StateGraphView *view = stateGraphAt(group, group->currentIndex())) {
		closeStateGraphTab(view);
		return;
	}
	bool cancelled = false;
	closeTab(currentGlobalIndex(), &cancelled);
}

int MainWindow::currentGlobalIndex() const {
	QTabWidget *group = activeTabs();
	return group ? indexOfEditor(qobject_cast<EditorView *>(group->currentWidget())) : -1;
}

int MainWindow::insertionPosition(QTabWidget *group, int requested) const {
	if (!group)
		return 0;
	int pinned = 0;
	while (pinned < group->count()) {
		QWidget *page = group->widget(pinned);
		bool isPinned = false;
		for (const Tab &tab : m_tabList) {
			if (tab.editor == page && tab.pinned) {
				isPinned = true;
				break;
			}
		}
		if (!isPinned)
			break;
		++pinned;
	}
	if (requested < 0)
		return group->count();
	return std::clamp(requested, pinned, group->count());
}

void MainWindow::updateTabPresentation(int globalIndex) {
	if (globalIndex < 0 || globalIndex >= m_tabList.size())
		return;
	updateTabPresentation(m_tabList[globalIndex]);
}

void MainWindow::updateTabPresentation(Tab &tab) {
	if (!tab.group)
		return;
	const int page = tab.group->indexOf(tab.editor);
	if (page < 0)
		return;
	const QString name = fileNameOrUntitled(tab.document->filePath());
	tab.group->setTabText(page, tab.document->isDirty()
		? QStringLiteral("! %1").arg(name) : name);
	tab.group->setTabIcon(page, tab.pinned ? pinnedTabIcon() : QIcon());
	QString tip = tab.document->filePath().isEmpty()
		? QStringLiteral("未命名文档") : tab.document->filePath();
	if (tab.pinned)
		tip += QStringLiteral("\n已固定在最左侧");
	tab.group->setTabToolTip(page, tip);
	if (auto *bar = qobject_cast<EditorTabBar *>(tab.group->tabBar()))
		bar->refreshOverflow();
}

void MainWindow::addTabToGroup(Tab &tab, QTabWidget *group, int position) {
	if (!group)
		return;
	const int at = insertionPosition(group, position);
	const QString name = fileNameOrUntitled(tab.document->filePath());
	const int page = group->insertTab(at, tab.editor,
		tab.pinned ? pinnedTabIcon() : QIcon(),
		tab.document->isDirty() ? QStringLiteral("! %1").arg(name) : name);
	tab.group = group;
	group->setTabToolTip(page, tab.document->filePath().isEmpty()
		? QStringLiteral("未命名文档") : tab.document->filePath());
}

void MainWindow::removeTabFromGroup(Tab &tab) {
	QTabWidget *group = tab.group;
	if (!group)
		return;
	const int page = group->indexOf(tab.editor);
	if (page >= 0)
		group->removeTab(page);
	tab.group = nullptr;
}

void MainWindow::activateTab(int globalIndex) {
	if (globalIndex < 0 || globalIndex >= m_tabList.size())
		return;
	activateTab(&m_tabList[globalIndex]);
}

void MainWindow::activateTab(Tab *tab) {
	if (tab && m_waveBehindOutput && tab->group == m_waveBehindOutput)
		m_issuesDock->hide();
	if (!tab || !tab->group)
		return;
	if (m_batchOpening) {
		// 批量恢复：只切当前页，整窗状态在批次结束统一刷新。
		m_activeTabs = tab->group;
		const int page = tab->group->indexOf(tab->editor);
		if (page >= 0)
			tab->group->setCurrentIndex(page);
		m_editor = tab->editor;
		if (m_hasProject && tab->document && !tab->document->filePath().isEmpty())
			noteProjectFileViewed(tab->document->filePath());
		return;
	}
	m_activeTabs = tab->group;
	const int page = tab->group->indexOf(tab->editor);
	if (page >= 0)
		tab->group->setCurrentIndex(page);
	m_editor = tab->editor;
	tab->editor->setFocus();
	if (m_hasProject && tab->document && !tab->document->filePath().isEmpty())
		noteProjectFileViewed(tab->document->filePath());
	updateStatusBar();
	updateTitle();
	refreshOutline();
	refreshTasks();
	updateSearchSelectionAvailability();
}

void MainWindow::collapseEmptyGroups() {
	// 独立窗口的标签组被搬空：直接关窗（标签已经搬走，不再询问去向）。
	for (int i = m_detachedWindows.size() - 1; i >= 0; --i) {
		DetachedEditorWindow *win = m_detachedWindows.at(i);
		QTabWidget *group = win ? win->group() : nullptr;
		if (!group || group->count() > 0)
			continue;
		const bool wasActive = m_activeTabs == group;
		if (wasActive)
			m_activeTabs = m_tabs;
		m_detachedWindows.removeAt(i);
		win->hide();
		win->deleteLater();
		if (wasActive) {
			m_editor = currentEditor();
			updateStatusBar();
			updateTitle();
			refreshOutline();
			refreshTasks();
			updatePathBar();
		}
	}
	if (!m_secondaryTabs)
		return;
	if (m_secondaryTabs->count() == 0) {
		if (m_activeTabs == m_secondaryTabs)
			m_activeTabs = m_tabs;
		m_secondaryTabs->hide();
		m_secondaryTabs->setParent(nullptr);
		m_secondaryTabs->deleteLater();
		m_secondaryTabs = nullptr;
		m_editorSplit->setOrientation(Qt::Horizontal);
		return;
	}
	if (m_tabs->count() == 0) {
		// 主栏被拖空时把副栏提升为主栏，保持“始终有一个主标签栏”的约束。
		QTabWidget *oldPrimary = m_tabs;
		m_tabs = m_secondaryTabs;
		m_secondaryTabs = nullptr;
		m_tabs->setObjectName(QStringLiteral("editorTabs"));
		oldPrimary->hide();
		oldPrimary->setParent(nullptr);
		oldPrimary->deleteLater();
		m_activeTabs = m_tabs;
		m_editorSplit->setOrientation(Qt::Horizontal);
	}
}

void MainWindow::moveTabToGroup(Tab *tab, QTabWidget *group, int position) {
	if (!tab || !group)
		return;
	if (tab->group == group) {
		const int from = group->indexOf(tab->editor);
		const int to = insertionPosition(group, position);
		if (from >= 0 && to >= 0 && from != to && !tab->pinned)
			group->tabBar()->moveTab(from, to);
		return;
	}
	QTabWidget *old = tab->group;
	removeTabFromGroup(*tab);
	addTabToGroup(*tab, group, tab->pinned ? 0 : position);
	m_activeTabs = group;
	group->setCurrentWidget(tab->editor);
	collapseEmptyGroups();
	updateTabPresentation(*tab);
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
	tab->editor->setFocus();
	onNotice(QStringLiteral("已移动“%1”%2").arg(fileNameOrUntitled(tab->document->filePath()),
		editorGroupCount() > 1 ? QStringLiteral("，分栏显示") : QString()));
}

void MainWindow::splitTab(Tab *tab, Qt::Edge edge) {
	if (!tab || !tab->group)
		return;
	if (m_secondaryTabs) {
		QTabWidget *target = tab->group == m_tabs ? m_secondaryTabs : m_tabs;
		if (target == tab->group)
			return;
		m_editorSplit->setOrientation(edge == Qt::LeftEdge || edge == Qt::RightEdge
			? Qt::Horizontal : Qt::Vertical);
		moveTabToGroup(tab, target, -1);
		return;
	}
	if (tab->group->count() <= 1) {
		onNotice(QStringLiteral("至少需要两个标签页才能分栏；同一文件请先复制为另一个标签"));
		return;
	}
	m_secondaryTabs = createEditorGroup();
	m_editorSplit->setOrientation(edge == Qt::LeftEdge || edge == Qt::RightEdge
		? Qt::Horizontal : Qt::Vertical);
	if (edge == Qt::LeftEdge || edge == Qt::TopEdge)
		m_editorSplit->insertWidget(0, m_secondaryTabs);
	else
		m_editorSplit->addWidget(m_secondaryTabs);
	moveTabToGroup(tab, m_secondaryTabs, -1);
	const int extent = m_editorSplit->orientation() == Qt::Horizontal
		? m_editorSplit->width() : m_editorSplit->height();
	const int half = std::max(1, extent / 2);
	m_editorSplit->setSizes({half, half});
}

int MainWindow::mainEditorTabCount() const {
	int count = 0;
	for (const Tab &tab : m_tabList) {
		if (tab.group && !isDetachedGroup(tab.group))
			++count;
	}
	return count;
}

bool MainWindow::isDetachedGroup(QTabWidget *group) const {
	return group && group != m_tabs && group != m_secondaryTabs
		&& windowForGroup(group) != nullptr;
}

DetachedEditorWindow *MainWindow::windowForGroup(QTabWidget *group) const {
	if (!group)
		return nullptr;
	for (DetachedEditorWindow *win : m_detachedWindows) {
		if (win && win->group() == group)
			return win;
	}
	return nullptr;
}

PathBar *MainWindow::pathBarForGroup(QTabWidget *group) const {
	if (DetachedEditorWindow *win = windowForGroup(group))
		return win->pathBar();
	return m_pathBar;
}

bool MainWindow::detachTabAt(int globalIndex, const QPoint &globalPos) {
	if (globalIndex < 0 || globalIndex >= m_tabList.size())
		return false;
	return detachTab(&m_tabList[globalIndex],
		globalPos.isNull() ? QCursor::pos() : globalPos);
}

bool MainWindow::detachTab(Tab *tab, const QPoint &globalPos) {
	if (!tab || !tab->group)
		return false;
	if (isDetachedGroup(tab->group)) {
		onNotice(QStringLiteral("该标签已经在独立窗口里"));
		return false;
	}
	if (mainEditorTabCount() <= 1) {
		onNotice(QStringLiteral("主窗口至少保留一个标签页，才能把其它标签独立出去"));
		return false;
	}
	const QString name = fileNameOrUntitled(tab->document->filePath());
	DetachedEditorWindow *win = new DetachedEditorWindow(this);
	m_detachedWindows.append(win);
	connect(win, &QObject::destroyed, this, [this, win] {
		m_detachedWindows.removeAll(win);
	});
	connect(win, &DetachedEditorWindow::closeRequested, this,
		[this, win] { requestCloseDetached(win); });
	connect(win, &DetachedEditorWindow::activated, this, [this, win] {
		if (!win || !win->group())
			return;
		if (m_activeTabs != win->group())
			setActiveGroup(win->group());
		refreshDetachedChrome(win);
		updatePathBar();
	});
	QTabWidget *group = createEditorGroup(win);
	win->attachGroup(group);
	wireDetachedPathBar(win);
	installDetachedShortcuts(win);
	moveTabToGroup(tab, group, 0);
	// 尺寸取编辑区约六成，位置靠近拖出点，并限制在当前屏幕的可用区域里。
	const QSize base = m_editorSplit && m_editorSplit->width() > 0
		? m_editorSplit->size() : QSize(1000, 760);
	const QSize size(std::max(560, base.width() * 3 / 5),
		std::max(380, base.height() * 3 / 5));
	QScreen *screen = QGuiApplication::screenAt(globalPos);
	if (!screen)
		screen = QGuiApplication::primaryScreen();
	const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1920, 1080);
	QPoint topLeft = globalPos - QPoint(70, 22);
	topLeft.setX(std::clamp(topLeft.x(), available.left(),
		std::max(available.left(), available.right() - size.width() + 1)));
	topLeft.setY(std::clamp(topLeft.y(), available.top(),
		std::max(available.top(), available.bottom() - size.height() + 1)));
	win->setGeometry(QRect(topLeft, size));
	win->show();
	win->raise();
	win->activateWindow();
	refreshDetachedChrome(win);
	updatePathBar();
	onNotice(QStringLiteral("已将“%1”独立为窗口；拖回主窗口标签栏或关闭窗口可归位").arg(name));
	return true;
}

void MainWindow::dockTabsBack(DetachedEditorWindow *win) {
	if (!win || !win->group())
		return;
	QTabWidget *target = m_tabs ? m_tabs : m_secondaryTabs;
	if (!target)
		return;
	QPointer<DetachedEditorWindow> guard(win);
	const QVector<Tab *> tabs = tabsInGroup(win->group());
	Tab *last = nullptr;
	for (Tab *tab : tabs) {
		if (!tab)
			continue;
		removeTabFromGroup(*tab);
		addTabToGroup(*tab, target, -1);
		last = tab;
	}
	if (last) {
		m_activeTabs = target;
		target->setCurrentWidget(last->editor);
		m_editor = last->editor;
	}
	collapseEmptyGroups();
	for (Tab *tab : tabs) {
		if (tab)
			updateTabPresentation(*tab);
	}
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
	updatePathBar();
	if (last)
		last->editor->setFocus();
	onNotice(QStringLiteral("独立窗口已关闭，%1 个标签已归位").arg(tabs.size()));
}

void MainWindow::requestCloseDetached(DetachedEditorWindow *win) {
	if (!win || !win->group())
		return;
	QString behavior = m_settings.detachedCloseBehavior;
	if (behavior != QLatin1String("dock") && behavior != QLatin1String("close"))
		behavior = QStringLiteral("ask");
	if (behavior == QLatin1String("ask")) {
		QDialog dialog(win);
		dialog.setWindowTitle(QStringLiteral("关闭独立窗口"));
		auto *layout = new QVBoxLayout(&dialog);
		auto *question = new QLabel(QStringLiteral("独立窗口“%1”里有 %2 个标签。关闭窗口时如何处理？")
			.arg(win->windowTitle().section(QStringLiteral(" — "), 0, 0))
			.arg(win->group()->count()), &dialog);
		question->setWordWrap(true);
		layout->addWidget(question);
		auto *dockRadio = new QRadioButton(QStringLiteral("归位到主窗口标签栏"), &dialog);
		dockRadio->setChecked(true);
		auto *closeRadio = new QRadioButton(QStringLiteral("关闭这些标签"), &dialog);
		auto *hint = new QLabel(QStringLiteral(
			"归位不会丢失标签；关闭时未保存的文档仍会先询问保存。"), &dialog);
		hint->setWordWrap(true);
		auto *remember = new QCheckBox(
			QStringLiteral("记住我的选择（之后可在「设置 → 编辑」中修改）"), &dialog);
		layout->addWidget(dockRadio);
		layout->addWidget(closeRadio);
		layout->addWidget(hint);
		layout->addWidget(remember);
		auto *buttons = new QDialogButtonBox(
			QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
		buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
		buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
		connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
		layout->addWidget(buttons);
		if (dialog.exec() != QDialog::Accepted)
			return;
		behavior = closeRadio->isChecked() ? QStringLiteral("close") : QStringLiteral("dock");
		if (remember->isChecked()) {
			m_settings.detachedCloseBehavior = behavior;
			saveSettings();
		}
	}
	if (behavior == QLatin1String("dock")) {
		dockTabsBack(win);
		return;
	}
	// close：逐个走现有关闭流程（未保存先询问；用户取消则中止关窗）。
	QPointer<DetachedEditorWindow> guard(win);
	const QVector<Tab *> tabs = tabsInGroup(win->group());
	for (Tab *tab : tabs) {
		if (!guard)
			return;
		bool cancelled = false;
		closeTab(indexOfEditor(tab->editor), &cancelled);
		if (cancelled)
			return;
	}
	if (guard)
		guard->closeNow();
}

QString MainWindow::encodingSummary(DocumentService *document) const {
	if (!document)
		return QStringLiteral("UTF-8 · LF");
	if (document->binaryPreview())
		return QStringLiteral("只读预览");
	const LoadReport &report = document->lastLoad();
	const QString eol = report.lineEnding == LineEnding::CrLf ? QStringLiteral("CRLF")
		: (report.lineEnding == LineEnding::Cr ? QStringLiteral("CR") : QStringLiteral("LF"));
	if (report.ok && report.lossy) {
		return QStringLiteral("非 UTF-8 · %1%2 处 · %3")
			.arg(report.encodingIssuesTruncated ? QStringLiteral("至少 ") : QString())
			.arg(report.encodingIssues.size()).arg(eol);
	}
	return QStringLiteral("%1%2 · %3").arg(QStringLiteral("UTF-8"),
		report.hadBom ? QStringLiteral("+BOM") : QString(), eol);
}

QString MainWindow::languageSummaryForEditor(EditorView *editor) const {
	const int index = indexOfEditor(editor);
	if (index < 0)
		return QString();
	if (editor->findChild<MediaPreview *>())
		return QFileInfo(editor->filePath()).suffix().toUpper();
	const QString key = effectiveLanguageKey(index);
	QString text = lang::languageTitle(key);
	if (index < m_tabList.size()) {
		const Tab &tab = m_tabList.at(index);
		if (!tab.languageOverride.isEmpty())
			text += QStringLiteral("（临时）");
		else if (key == QLatin1String("plain") && !tab.document->filePath().isEmpty())
			text += QStringLiteral("（未识别）");
	}
	return text;
}

void MainWindow::refreshDetachedChrome(DetachedEditorWindow *win) {
	if (!win || !win->group())
		return;
	QTabWidget *group = win->group();
	auto *editor = qobject_cast<EditorView *>(group->currentWidget());
	Tab *tab = tabForEditor(editor);
	const QString name = tab ? fileNameOrUntitled(tab->document->filePath())
		: QStringLiteral("独立窗口");
	win->setWindowTitle(QStringLiteral("%1 — SVEdit · 独立窗口").arg(name));
	QStringList parts;
	if (editor)
		parts << editor->caretLineColumnText();
	if (tab && tab->document)
		parts << encodingSummary(tab->document);
	if (editor) {
		const QString language = languageSummaryForEditor(editor);
		if (!language.isEmpty())
			parts << language;
	}
	win->setStatusText(parts.join(QStringLiteral(" · ")));
}

void MainWindow::wireDetachedPathBar(DetachedEditorWindow *win) {
	PathBar *bar = win ? win->pathBar() : nullptr;
	if (!bar)
		return;
	const auto focusGroup = [this, win] {
		if (!win || !win->group())
			return;
		if (m_activeTabs != win->group())
			setActiveGroup(win->group());
	};
	connect(bar, &PathBar::directoryActivated, this, [this, focusGroup](const QString &path) {
		focusGroup();
		navigateWorkspace(path);
	});
	connect(bar, &PathBar::fileActivated, this, [this, focusGroup](const QString &path) {
		focusGroup();
		showFileSwitcher(path);
	});
	connect(bar, &PathBar::copyRequested, this, [focusGroup, bar] {
		focusGroup();
		if (QClipboard *clipboard = QGuiApplication::clipboard())
			clipboard->setText(bar->copyText());
		});
	connect(bar, &PathBar::modeChanged, this, [this, focusGroup](PathBar::Mode) {
		focusGroup();
		m_pathLocked = false;
		m_pathActiveIndex = -1;
		updatePathBar();
	});
	connect(bar, &PathBar::upRequested, this, [this, focusGroup] {
		focusGroup();
		pathBarUp();
	});
	connect(bar, &PathBar::enterRequested, this, [this, focusGroup] {
		focusGroup();
		pathBarEnter();
	});
	connect(bar, &PathBar::hierarchySegmentActivated, this,
		[this, focusGroup](int index) {
			focusGroup();
			activateHierarchySegment(index);
		});
	connect(bar, &PathBar::hierarchyChooserRequested, this, [this, focusGroup] {
		focusGroup();
		showHierarchyChooser();
	});
	connect(bar, &PathBar::submoduleActivated, this, [this, focusGroup](int index) {
		focusGroup();
		enterPathSubmodule(index);
	});
}

void MainWindow::installDetachedShortcuts(DetachedEditorWindow *win) {
	const QVector<QAction *> actions{
		m_actSave, m_actSaveAs, m_actUndo, m_actRedo,
		m_actFind, m_actReplace, m_actFindNext, m_actFindPrev,
		m_actGotoLine, m_actFormat, m_actToggleComment, m_actCloseTab,
		m_actDefinition, m_actAssignment, m_actComplete, m_actColumnMode, m_actAddToWave, m_actAddToDiagram,
		m_actAddCaret, m_actSingleCaret, m_actFontBigger, m_actFontSmaller
	};
	for (QAction *action : actions) {
		if (!action || action->shortcut().isEmpty())
			continue;
		// 主窗口按钮都是 WindowShortcut：按窗口再注册一份，独立窗口激活时才生效。
		for (const auto &sequence : action->shortcuts()) {
			auto *shortcut = new QShortcut(sequence, win);
			shortcut->setContext(Qt::WindowShortcut);
			connect(shortcut, &QShortcut::activated, action, &QAction::trigger);
		}
	}
}

void MainWindow::activateMainGroupContext() {
	QWidget *focus = QApplication::focusWidget();
	QTabWidget *chosen = nullptr;
	QTabWidget *const candidates[] = {m_secondaryTabs, m_tabs};
	for (QTabWidget *group : candidates) {
		if (!group)
			continue;
		if (group == focus || group->isAncestorOf(focus)
			|| group->tabBar() == focus || group->tabBar()->isAncestorOf(focus)) {
			chosen = group;
			break;
		}
	}
	if (!chosen)
		chosen = m_tabs;
	if (chosen && m_activeTabs != chosen) {
		setActiveGroup(chosen);
		updatePathBar();
	}
}

void MainWindow::closeTabsInGroup(QTabWidget *group, const QVector<int> &pageIndexes) {
	QVector<int> order = pageIndexes;
	std::sort(order.begin(), order.end(), std::greater<int>());
	for (int page : order) {
		if (diagram::ModuleDiagramWindow *window = diagramAt(group, page)) {
			closeDiagramTab(window);
			continue;
		}
		if (SignalPathWindow *window = signalPathAt(group, page)) {
			closeSignalPathTab(window);
			continue;
		}
		if (diagram::StateGraphView *view = stateGraphAt(group, page)) {
			closeStateGraphTab(view);
			continue;
		}
		Tab *tab = tabAt(group, page);
		if (!tab)
			continue;
		const int index = indexOfEditor(tab->editor);
		if (index < 0)
			continue;
		bool cancelled = false;
		closeTab(index, &cancelled);
		if (cancelled)
			break;
	}
}

void MainWindow::closeOtherTabs() {
	QTabWidget *group = activeTabs();
	if (!group || group->count() <= 1)
		return;
	const int keep = group->currentIndex();
	QVector<int> pages;
	for (int i = 0; i < group->count(); ++i) {
		if (i != keep)
			pages.append(i);
	}
	closeTabsInGroup(group, pages);
	collapseEmptyGroups();
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
}

void MainWindow::closeAllTabs() {
	QVector<EditorView *> editors;
	editors.reserve(m_tabList.size());
	for (const Tab &tab : m_tabList)
		editors.append(tab.editor);
	bool cancelled = false;
	for (EditorView *editor : editors) {
		const int index = indexOfEditor(editor);
		if (index < 0)
			continue;
		closeTab(index, &cancelled);
		if (cancelled)
			break;
	}
	if (!cancelled) {
		QVector<QPointer<diagram::ModuleDiagramWindow>> diagrams;
		diagrams.reserve(m_diagramTabs.size());
		for (const DiagramTab &tab : m_diagramTabs)
			diagrams.append(tab.window);
		for (const QPointer<diagram::ModuleDiagramWindow> &window : diagrams) {
			if (window)
				closeDiagramTab(window.data());
		}
		if (m_signalPathWindow)
			closeSignalPathTab(m_signalPathWindow.data());
	}
	collapseEmptyGroups();
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
}

void MainWindow::toggleTabPinned(Tab *tab) {
	if (!tab || !tab->group)
		return;
	tab->pinned = !tab->pinned;
	if (tab->pinned) {
		const int page = tab->group->indexOf(tab->editor);
		if (page > 0)
			tab->group->tabBar()->moveTab(page, 0);
	}
	updateTabPresentation(*tab);
	onNotice(tab->pinned ? QStringLiteral("已将“%1”固定在最左侧")
		: QStringLiteral("已取消固定“%1”").arg(fileNameOrUntitled(tab->document->filePath())));
}

QIcon MainWindow::pinnedTabIcon() const {
	QPixmap pixmap(14, 14);
	pixmap.fill(Qt::transparent);
	QPainter painter(&pixmap);
	painter.setRenderHint(QPainter::Antialiasing);
	painter.setPen(QPen(QColor(QStringLiteral("#b45309")), 1.5));
	painter.drawLine(7, 3, 7, 9);
	painter.drawLine(4, 9, 10, 9);
	painter.drawLine(7, 9, 7, 12);
	painter.drawEllipse(QPointF(7, 3), 2, 2);
	painter.end();
	return QIcon(pixmap);
}

void MainWindow::showTabContextMenu(QTabWidget *group, int pageIndex, const QPoint &globalPos) {
	if (diagram::StateGraphView *view = stateGraphAt(group, pageIndex)) {
		group->setCurrentIndex(pageIndex);
		setActiveGroup(group);
		QMenu menu(this);
		QAction *closeTabAction = menu.addAction(QStringLiteral("关闭当前标签页"));
		const QAction *chosen = menu.exec(globalPos);
		if (chosen == closeTabAction)
			closeStateGraphTab(view);
		return;
	}
	if (SignalPathWindow *window = signalPathAt(group, pageIndex)) {
		group->setCurrentIndex(pageIndex);
		setActiveGroup(group);
		QMenu menu(this);
		QAction *closeTabAction = menu.addAction(QStringLiteral("关闭当前标签页"));
		const QAction *chosen = menu.exec(globalPos);
		if (chosen == closeTabAction)
			closeSignalPathTab(window);
		return;
	}
	if (diagram::ModuleDiagramWindow *window = diagramAt(group, pageIndex)) {
		group->setCurrentIndex(pageIndex);
		setActiveGroup(group);
		QMenu menu(this);
		QAction *closeTabAction = menu.addAction(QStringLiteral("关闭当前标签页"));
		QAction *regenerate = menu.addAction(QStringLiteral("重新生成模块图"));
		const QAction *chosen = menu.exec(globalPos);
		if (chosen == closeTabAction)
			closeDiagramTab(window);
		else if (chosen == regenerate)
			window->requestRegenerate();
		return;
	}
	Tab *tab = tabAt(group, pageIndex);
	if (!tab)
		return;
	group->setCurrentIndex(pageIndex);
	setActiveGroup(group);
	QMenu menu(this);
	QAction *closeCurrent = menu.addAction(QStringLiteral("关闭当前标签页"));
	QAction *closeRight = menu.addAction(QStringLiteral("关闭右侧所有标签页"));
	QAction *closeLeft = menu.addAction(QStringLiteral("关闭左侧所有标签页"));
	QAction *closeOthers = menu.addAction(QStringLiteral("关闭其他标签页"));
	QAction *closeAll = menu.addAction(QStringLiteral("关闭所有标签页"));
	closeRight->setEnabled(pageIndex + 1 < group->count());
	closeLeft->setEnabled(pageIndex > 0);
	closeOthers->setEnabled(group->count() > 1);
	closeAll->setEnabled(!m_tabList.isEmpty());
	menu.addSeparator();
	QAction *pin = menu.addAction(tab->pinned
		? QStringLiteral("取消固定") : QStringLiteral("固定在最左侧"));
	menu.addSeparator();
	// .v/.sv 页签：按光标所在模块（无则文件第一个模块）绘制模块图。
	hdl::HdlDocument diagramParsed;
	const hdl::HdlUnit *diagramUnit = nullptr;
	const QString suffix = QFileInfo(tab->document->filePath()).suffix().toLower();
	if ((suffix == QLatin1String("v") || suffix == QLatin1String("sv")) && tab->editor) {
		diagramParsed = hdl::parseHdl(analysisText(tab->editor->documentText()));
		diagramUnit = hdl::unitAtLine(diagramParsed, tab->editor->currentLine());
		if (!diagramUnit && !diagramParsed.units.isEmpty())
			diagramUnit = &diagramParsed.units.first();
	}
	QAction *drawDiagram = nullptr;
	if (diagramUnit)
		drawDiagram = menu.addAction(QStringLiteral("绘制模块图"));
	QAction *drawTiming = diagramUnit ? menu.addAction("从 RTL 生成时序图…") : nullptr;
	QAction *openGvim = menu.addAction(QStringLiteral("在 gvim 中打开（第 %1 行）")
		.arg(tab->editor ? tab->editor->currentLine() + 1 : 1));
	openGvim->setEnabled(!tab->document->filePath().isEmpty());
	menu.addSeparator();
	QAction *splitRight = menu.addAction(QStringLiteral("拆分到右侧（左右分栏）"));
	QAction *splitBottom = menu.addAction(QStringLiteral("拆分到下方（上下分栏）"));
	const bool canSplit = m_secondaryTabs != nullptr || group->count() > 1;
	splitRight->setEnabled(canSplit);
	splitBottom->setEnabled(canSplit);
	QAction *detachWindow = nullptr;
	if (!isDetachedGroup(group)) {
		detachWindow = menu.addAction(QStringLiteral("在独立窗口打开"));
		detachWindow->setEnabled(mainEditorTabCount() > 1);
		detachWindow->setToolTip(mainEditorTabCount() > 1
			? QStringLiteral("把该标签移到普通顶层窗口；拖回标签栏或关闭窗口可归位")
			: QStringLiteral("主窗口至少保留一个标签页"));
	}
	QAction *chosen = menu.exec(globalPos);
	if (!chosen)
		return;
	if (chosen == drawTiming) {
		createTiming(tab->editor);
		return;
	}
	if (chosen == drawDiagram && diagramUnit) {
		openModuleDiagram(diagramUnit->name, tab->document->filePath(), diagramUnit->line,
			diagramUnit->name, false);
		return;
	}
	if (chosen == closeCurrent) {
		bool cancelled = false;
		closeTab(indexOfEditor(tab->editor), &cancelled);
	} else if (chosen == closeRight) {
		QVector<int> pages;
		for (int i = pageIndex + 1; i < group->count(); ++i)
			pages.append(i);
		closeTabsInGroup(group, pages);
	} else if (chosen == closeLeft) {
		QVector<int> pages;
		for (int i = 0; i < pageIndex; ++i)
			pages.append(i);
		closeTabsInGroup(group, pages);
	} else if (chosen == closeOthers) {
		closeOtherTabs();
	} else if (chosen == closeAll) {
		closeAllTabs();
	} else if (chosen == pin) {
		toggleTabPinned(tab);
	} else if (chosen == openGvim) {
		openInGvim(tab->document->filePath(), tab->editor
			? tab->editor->currentLine() + 1 : 1);
	} else if (chosen == splitRight) {
		splitTab(tab, Qt::RightEdge);
	} else if (chosen == splitBottom) {
		splitTab(tab, Qt::BottomEdge);
	} else if (detachWindow && chosen == detachWindow) {
		detachTab(tab, QCursor::pos());
	}
}

int MainWindow::addDocumentTab(const QString &path) {
	Tab tab;
	tab.editor = new EditorView(this);
	tab.document = new DocumentService(this);
	tab.document->setFilePath(path);
	QTabWidget *group = activeTabs();
	tab.group = group;
	wireEditor(tab.editor, tab.document);
	m_tabList.append(tab);
	addTabToGroup(m_tabList.last(), group);
	const int index = m_tabList.size() - 1;
	applyLanguageForTab(index);
	// Initialize once per tab, preserving :gvoff across activation and reload.
	const QString key = tab.editor->languageKey();
	if (!path.isEmpty() && !tab.document->binaryPreview()
		&& (lang::isHdl(key) || key == "python" || key == "tcl" || key == "shell")) {
		if (tab.editor->columnSelectionMode())
			tab.editor->setProperty("restoreGvAfterColumn", true);
		else
			tab.editor->setGvimEnabled(true);
	}
	updateTabPresentation(index);
	m_editor = tab.editor;
	m_activeTabs = group;
	group->setCurrentWidget(tab.editor);
	// 新建即刷新标题里的标签数，并让编辑区拿到焦点——否则启动后第一次敲键会落空。
	// 批量恢复（会话/项目文件）时这些整窗刷新留到批次结束做一次。
	if (!m_batchOpening) {
		updateTitle();
		updateStatusBar();
		refreshOutline();
		refreshTasks();
		tab.editor->setFocus();
	}
	return index;
}

MainWindow::Tab *MainWindow::currentTab() {
	QTabWidget *group = activeTabs();
	if (!group)
		return nullptr;
	return tabAt(group, group->currentIndex());
}

EditorView *MainWindow::currentEditor() {
	QTabWidget *group = activeTabs();
	if (!group)
		return nullptr;
	return qobject_cast<EditorView *>(group->currentWidget());
}

DocumentService *MainWindow::currentDocument() {
	Tab *tab = currentTab();
	return tab ? tab->document : nullptr;
}

int MainWindow::indexOfEditor(const EditorView *editor) const {
	for (int i = 0; i < m_tabList.size(); ++i) {
		if (m_tabList[i].editor == editor)
			return i;
	}
	return -1;
}

int MainWindow::indexOfDocument(const DocumentService *document) const {
	for (int i = 0; i < m_tabList.size(); ++i) {
		if (m_tabList[i].document == document)
			return i;
	}
	return -1;
}

void MainWindow::removeTabAt(int index) {
	if (index < 0 || index >= m_tabList.size())
		return;
	Tab removed = m_tabList.takeAt(index);
	m_analysisCache.remove(removed.editor);
	m_analysisLru.removeAll(removed.editor);
	m_externalPending.remove(removed.document);
	m_externalDismissed.remove(removed.document);
	m_externalMissingNotified.remove(removed.document);
	if (m_externalLastChecked == removed.document)
		m_externalLastChecked = nullptr;
	removeTabFromGroup(removed);
	removed.editor->deleteLater();
	removed.document->deleteLater();
	m_editor = currentEditor();
	collapseEmptyGroups();
	updateTitle();
	updateStatusBar();
	refreshOutline();
	refreshTasks();
}

bool MainWindow::closeTab(int index, bool *cancelled) {
	if (index < 0 || index >= m_tabList.size()) {
		if (cancelled)
			*cancelled = false;
		return false;
	}
	Tab &tab = m_tabList[index];

	if (tab.document->isDirty()) {
		QWidget *dialogParent = windowForGroup(tab.group);
		if (!dialogParent)
			dialogParent = this;
		const QMessageBox::StandardButton choice = QMessageBox::question(dialogParent,
			QStringLiteral("文档有未保存修改"),
			QStringLiteral("“%1” 尚未保存，是否保存后再关闭？").arg(fileNameOrUntitled(tab.document->filePath())),
			QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
		if (choice == QMessageBox::Cancel) {
			if (cancelled)
				*cancelled = true;
			return false;
		}
		if (choice == QMessageBox::Save) {
			QString error;
			if (tab.document->filePath().isEmpty()) {
				if (!saveDocumentAs(*tab.document, tab.editor)) {
					if (cancelled)
						*cancelled = true;
					return false;
				}
			} else if (!tab.document->saveCurrent(textForSaving(tab.editor), &error)) {
				QMessageBox::critical(this, QStringLiteral("保存失败"), error);
				if (cancelled)
					*cancelled = true;
				return false;
			}
		}
	}

	if (cancelled)
		*cancelled = false;

	// 关闭文档即视为放弃其恢复快照；未保存内容已在上面的对话框里处理过
	discardSnapshotFor(index);

	removeTabAt(index);
	return true;
}

bool MainWindow::saveDocumentAs(DocumentService &document, EditorView *editor) {
	if (document.binaryPreview())
		return false;
	if (document.isLossy()) {
		openEncodingRepairForDocument(&document);
		return false;
	}
	const QString suggested = document.filePath().isEmpty()
		? QDir::homePath() : document.filePath();
	const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("另存为"), suggested);
	if (path.isEmpty())
		return false;
	return saveDocumentToPath(document, editor, path);
}

bool MainWindow::saveDocumentAsPath(DocumentService &document, const QString &path) {
	const int index = indexOfDocument(&document);
	if (index < 0)
		return false;
	return saveDocumentToPath(document, m_tabList.at(index).editor, path);
}

bool MainWindow::saveDocumentToPath(DocumentService &document, EditorView *editor,
	const QString &path) {
	if (path.isEmpty() || document.binaryPreview())
		return false;
	if (document.isLossy()) {
		// 只读视图里的 U+FFFD 不是原文件内容，不能另存成新文件。
		openEncodingRepairForDocument(&document);
		return false;
	}
	// 快照 id 与标签绑定而不是路径推导，另存后仍能按 id 清掉旧路径写下的那份。
	QString error;
	if (!document.save(path, textForSaving(editor), &error)) {
		QMessageBox::critical(this, QStringLiteral("保存失败"), error);
		return false;
	}
	editor->setFilePath(document.filePath());
	syncMediaPreview(editor, {});
	editor->send(SCI_SETSAVEPOINT);
	document.markClean();
	if (!document.filePath().isEmpty())
		m_analysisIndexStaleFiles.insert(QFileInfo(document.filePath()).absoluteFilePath());
	const int index = indexOfDocument(&document);
	if (index >= 0) {
		// 已落盘：清掉本实例为该标签写过的快照（含另存前的未命名/旧路径快照）。
		discardSnapshotFor(index);
		m_tabList[index].recoveryId.clear();
		updateTabPresentation(index);
	}
	updateTitle();
	onNotice(QStringLiteral("已保存: %1").arg(path));
	return true;
}

int MainWindow::indexOfPath(const QString &path) const {
	if (path.isEmpty())
		return -1;
	const QFileInfo target(path);
	const QString targetKey = target.canonicalFilePath().isEmpty()
		? target.absoluteFilePath() : target.canonicalFilePath();
	for (int i = 0; i < m_tabList.size(); ++i) {
		const QString candidate = m_tabList.at(i).document->filePath();
		if (candidate.isEmpty())
			continue;
		const QFileInfo info(candidate);
		const QString key = info.canonicalFilePath().isEmpty()
			? info.absoluteFilePath() : info.canonicalFilePath();
		if (key == targetKey)
			return i;
	}
	return -1;
}

bool MainWindow::pathBelongsToProject(const QString &path) const {
	if (!m_hasProject || path.isEmpty())
		return false;
	const auto same = [](const QString &a, const QString &b) {
		if (a.isEmpty() || b.isEmpty())
			return false;
		const QFileInfo left(a);
		const QFileInfo right(b);
		const QString leftKey = left.canonicalFilePath().isEmpty()
			? left.absoluteFilePath() : left.canonicalFilePath();
		const QString rightKey = right.canonicalFilePath().isEmpty()
			? right.absoluteFilePath() : right.canonicalFilePath();
		return leftKey == rightKey;
	};
	if (same(path, m_project.config.filePath))
		return true;
	for (const QString &fileList : m_project.config.filelists) {
		if (same(path, fileList))
			return true;
	}
	return false;
}

bool MainWindow::reloadDocumentFromDisk(int index, bool refreshProjectContext) {
	if (index < 0 || index >= m_tabList.size())
		return false;
	Tab &tab = m_tabList[index];
	if (!tab.document || !tab.editor)
		return false;
	const QString path = tab.document->filePath();
	if (path.isEmpty())
		return false;

	const int caret = static_cast<int>(tab.editor->send(SCI_GETCURRENTPOS));
	const int firstLine = static_cast<int>(tab.editor->send(SCI_GETFIRSTVISIBLELINE));
	QString text;
	const auto prepared = DocumentService::prepareLoad(path, true);
	const LoadReport report = tab.document->applyLoad(prepared, &text);
	if (!report.ok) {
		onNotice(QStringLiteral("重新加载失败：%1").arg(report.error));
		return false;
	}

	m_analysisIndexStaleFiles.insert(QFileInfo(path).absoluteFilePath());
	tab.editor->setDocumentText(text);
	syncMediaPreview(tab.editor, prepared.raw);
	refreshAutoLanguage(index);
	if (report.lossy) {
		tab.editor->setWriteProtected(true);
		onNotice(QStringLiteral("文件含 %1%2 处非 UTF-8 字节，已只读重新加载")
			.arg(report.encodingIssuesTruncated ? QStringLiteral("至少 ") : QString())
			.arg(report.encodingIssues.size()));
	}
	const int length = static_cast<int>(tab.editor->send(SCI_GETTEXTLENGTH));
	tab.editor->send(SCI_SETEMPTYSELECTION, qBound(0, caret, length));
	const int lineCount = static_cast<int>(tab.editor->send(SCI_GETLINECOUNT));
	tab.editor->send(SCI_SETFIRSTVISIBLELINE, qBound(0, firstLine, lineCount - 1));
	tab.editor->send(SCI_SETSAVEPOINT);
	tab.document->markClean();
	discardSnapshotFor(index);
	m_externalDismissed.remove(tab.document);
	m_externalMissingNotified.remove(tab.document);
	m_externalPending.remove(tab.document);
	updateTabPresentation(index);
	updateTitle();
	updateStatusBar();
	if (refreshProjectContext && pathBelongsToProject(path))
		refreshProject();
	return true;
}

void MainWindow::checkExternalChanges(bool immediate, bool prompt) {
	runExternalCheck(immediate, prompt, false);
}

void MainWindow::updateExternalPollingState() {
	// 只有主窗口在前台（激活、可见、未最小化）才轮询；搜索浮窗在前台也算暂停。
	const bool foreground = isVisible() && !isMinimized() && isActiveWindow();
	if (foreground == m_externalPolling)
		return;
	m_externalPolling = foreground;
	if (!m_externalTimer)
		return;
	if (!foreground) {
		m_externalTimer->stop();
		return;
	}
	m_externalTimer->start();
	// 回到前台或从最小化恢复：先完整补查一轮，之后按批次轮转。
	runExternalCheck(false, true, true);
}

void MainWindow::runExternalCheck(bool immediate, bool prompt, bool allDocuments) {
	// 对话框/菜单的事件循环里不重载文档：避免替换正在使用的界面内容。
	if (m_externalCheckBusy || QApplication::activeModalWidget()
		|| QApplication::activePopupWidget())
		return;
	// 重载/刷新项目会进入事件循环；本轮未结束前不再叠加一轮检查。
	QScopedValueRollback<bool> busy(m_externalCheckBusy, true);

	// 可见页（各分栏当前标签）每轮都查；其余按游标轮转，单轮最多 kExternalCheckBatch 个。
	QVector<int> visible;
	QVector<int> others;
	for (int i = 0; i < m_tabList.size(); ++i) {
		const Tab &tab = m_tabList.at(i);
		if (!tab.document || !tab.editor || tab.document->filePath().isEmpty())
			continue;
		if (tab.group && tab.group->currentWidget() == tab.editor)
			visible.append(i);
		else
			others.append(i);
	}
	QVector<int> order = visible;
	if (allDocuments) {
		order += others;
	} else {
		int start = 0;
		for (int i = 0; m_externalLastChecked && i < others.size(); ++i) {
			if (m_tabList.at(others.at(i)).document == m_externalLastChecked) {
				start = i + 1;
				break;
			}
		}
		const int budget = std::max(0,
			kExternalCheckBatch - static_cast<int>(visible.size()));
		QVector<int> rotated;
		for (int n = 0; n < budget && n < others.size(); ++n) {
			const int index = others.at((start + n) % others.size());
			order.append(index);
			rotated.append(index);
		}
		if (!rotated.isEmpty())
			m_externalLastChecked = m_tabList.at(rotated.last()).document;
	}

	for (int index : order) {
		DocumentService *document = m_tabList.at(index).document;
		if (!document || !m_tabList.at(index).editor || document->filePath().isEmpty())
			continue;
		const ExternalCheck check = document->checkExternal();
		if (!check.checked) {
			m_externalPending.remove(document);
			continue;
		}
		if (!check.changed) {
			m_externalPending.remove(document);
			m_externalMissingNotified.remove(document);
			continue;
		}
		if (check.missing) {
			m_externalPending.remove(document);
			if (m_externalMissingNotified.contains(document))
				continue;
			m_externalMissingNotified.insert(document);
			onNotice(QStringLiteral("文件已被其他程序删除：%1（编辑器保留内容，保存可重新创建）")
				.arg(QFileInfo(document->filePath()).fileName()));
			continue;
		}
		m_externalMissingNotified.remove(document);
		if (!immediate) {
			// 正在写入的文件可能只读到半截：同一份磁盘内容连续两轮一致才处理。
			if (m_externalPending.value(document) != check.diskHash) {
				m_externalPending.insert(document, check.diskHash);
				continue;
			}
		}
		m_externalPending.remove(document);
		if (!document->isDirty()) {
			const QString name = QFileInfo(document->filePath()).fileName();
			if (reloadDocumentFromDisk(index, true))
				onNotice(QStringLiteral("文件已被外部修改，已重新加载：%1").arg(name));
			else
				m_externalDismissed.insert(document, check.diskHash);
			continue;
		}
		if (!prompt || !isActiveWindow())
			continue;
		if (m_externalDismissed.value(document) == check.diskHash)
			continue;

		QMessageBox box(this);
		box.setIcon(QMessageBox::Warning);
		box.setWindowTitle(QStringLiteral("文件已被外部修改"));
		box.setText(QStringLiteral("“%1” 在磁盘上的内容已被其他程序修改。")
			.arg(QFileInfo(document->filePath()).fileName()));
		box.setInformativeText(QStringLiteral(
			"重新加载会丢弃当前未保存的修改；保留当前内容后，保存时仍会再次确认是否覆盖磁盘。"));
		QPushButton *reloadButton = box.addButton(QStringLiteral("重新加载磁盘版本"),
			QMessageBox::DestructiveRole);
		QPushButton *keepButton = box.addButton(QStringLiteral("保留当前内容"),
			QMessageBox::RejectRole);
		box.setDefaultButton(keepButton);
		box.exec();
		if (box.clickedButton() == reloadButton) {
			if (!reloadDocumentFromDisk(index, true))
				m_externalDismissed.insert(document, check.diskHash);
		} else {
			m_externalDismissed.insert(document, check.diskHash);
		}
	}
}

bool MainWindow::activateIfOpen(const QString &target) {
	for (int i = 0; i < m_tabList.size(); ++i) {
		if (canonicalPath(m_tabList[i].document->filePath()) == target) {
			activateTab(i);
			// 从最近文件菜单再次点开已打开的文件也应回到列表首位。
			recordRecentFile(target);
			onNotice(QStringLiteral("已切换到已打开的 %1").arg(QFileInfo(target).fileName()));
			return true;
		}
	}
	return false;
}

bool MainWindow::openPath(const QString &path) {
	if (path.endsWith(".fsdb", Qt::CaseInsensitive))
		return svwave::WaveView::launchNWave(this, path);
	const QString target = canonicalPath(path);
	if (activateIfOpen(target))
		return true;
	return openPathPrepared(target, DocumentService::prepareLoad(target, true));
}

bool MainWindow::openPathPrepared(const QString &target, const PreparedLoad &prepared) {
	if (activateIfOpen(target))
		return true;
	EditorView *previous = currentEditor();
	const bool stack = !m_batchOpening && !m_secondaryTabs && previous
		&& lang::isHdl(previous->languageKey()) && activeTabs() == m_tabs
		&& DocumentService::waveformPath(target);
	const int index = addDocumentTab(target);
	QString text;
	const LoadReport report = m_tabList[index].document->applyLoad(prepared, &text);
	if (!report.ok) {
		QMessageBox::warning(this, QStringLiteral("打开失败"), report.error);
		removeTabAt(index);
		return false;
	}

	m_tabList[index].editor->setDocumentText(text);
	syncMediaPreview(m_tabList[index].editor, prepared.raw);
	refreshAutoLanguage(index);
	m_tabList[index].document->markClean();
	recordRecentFile(target);
	activateTab(index);
	if (stack) {
		stackWave(m_tabList[index].editor);
		m_tabs->setCurrentWidget(previous);
		activateTab(index);
	}
	if (report.lossy) {
		m_tabList[index].editor->setWriteProtected(true);
		onNotice(QStringLiteral(
			"%1 含 %2%3 处非 UTF-8 字节，已只读打开；可用“文件 → 修复编码问题…”处理")
			.arg(QFileInfo(target).fileName(),
				report.encodingIssuesTruncated ? QStringLiteral("至少 ") : QString())
			.arg(report.encodingIssues.size()));
		refreshReadOnlyState(m_tabList[index].document);
	}

	if (qEnvironmentVariableIsSet("SVEDIT_TIMING")) {
		const qint64 start = qApp->property("sveditProcessStartMs").toLongLong();
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		// 用 fprintf 而不是 qInfo：日志类别可能被过滤，而这种测量输出必须稳定可见
		fprintf(stderr, "TIMING open %s %lldms (since process start)\n",
			qUtf8Printable(QFileInfo(target).fileName()), static_cast<long long>(now - start));
		fflush(stderr);
	}

	// 首次打开文件时用它所在目录初始化工作区；之后由用户通过搜索面板的“浏览…”决定
	if (m_fileTree && m_fileTree->rootDirectory().isEmpty()) {
		const QString dir = QFileInfo(target).absolutePath();
		if (m_searchPanel) {
			m_searchPanel->setRootPath(dir); // 信号会同步给文件树
			if (m_fileTree->rootDirectory().isEmpty())
				m_fileTree->setRootDirectory(dir);
		} else {
			m_fileTree->setRootDirectory(dir);
		}
	}
	updateTabPresentation(index);
	if (m_searchPanel && m_searchPanel->rootPath().isEmpty())
		m_searchPanel->setRootPath(QFileInfo(target).absolutePath());

	const QString eolName = report.lineEnding == LineEnding::CrLf
		? QStringLiteral("CRLF")
		: (report.lineEnding == LineEnding::Cr ? QStringLiteral("CR") : QStringLiteral("LF"));
	if (DocumentService::binaryPreviewPath(target)) {
		onNotice(QStringLiteral("已打开 %1（%2 字节）").arg(QFileInfo(target).fileName()).arg(report.bytes));
	} else {
		onNotice(QStringLiteral("已打开 %1（%2 字节，UTF-8%3，%4）")
			.arg(QFileInfo(target).fileName())
			.arg(report.bytes)
			.arg(report.hadBom ? QStringLiteral("+BOM") : QString())
			.arg(eolName));
	}
	updateTitle();
	updateStatusBar();
	return true;
}

void MainWindow::openFile() {
	DocumentService *document = currentDocument();
	QString start = QDir::homePath();
	if (document && !document->filePath().isEmpty()) {
		start = QFileInfo(document->filePath()).absolutePath();
	} else if (!m_settings.workspaceRoot.isEmpty()
		&& QFileInfo(m_settings.workspaceRoot).isDir()) {
		start = m_settings.workspaceRoot;
	} else if (!m_settings.recentFiles.isEmpty()) {
		start = QFileInfo(m_settings.recentFiles.first().path).absolutePath();
	}
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("打开文件"), start);
	if (!path.isEmpty())
		navigateTo(path, 0, 0, true);
}

void MainWindow::openCompare(const QString &leftPath, const QString &rightPath,
	const CompareRules &rules) {
	if (leftPath.isEmpty() || rightPath.isEmpty())
		return;
	auto *view = new CompareView(this);
	view->setAttribute(Qt::WA_DeleteOnClose);
	view->setSettings(m_settings);
	view->setRules(rules);
	if (!view->setFiles(leftPath, rightPath)) {
		view->deleteLater();
		return;
	}
	view->resize(1180, 780);
	view->show();
	view->raise();
}

void MainWindow::openFolderCompare(const QString &leftPath, const QString &rightPath) {
	// 单实例：已经开着就复用，只换路径。
	if (!m_folderCompare) {
		m_folderCompare = new FolderCompare(this);
		m_folderCompare->setAttribute(Qt::WA_DeleteOnClose);
		m_folderCompare->setSettings(m_settings);
		connect(m_folderCompare, &FolderCompare::compareFilesRequested, this,
			[this](const QString &left, const QString &right, const CompareRules &rules) {
				openCompare(left, right, rules);
			});
		connect(m_folderCompare, &FolderCompare::openFileRequested, this, [this](const QString &path) {
			openPath(path);
		});
		connect(m_folderCompare, &FolderCompare::locateRequested, this, [this](const QString &path) {
			revealFileInTree(path, 5);
		});
		m_folderCompare->resize(1180, 720);
	}
	m_folderCompare->setFolders(leftPath, rightPath, !leftPath.isEmpty() && !rightPath.isEmpty());
	m_folderCompare->show();
	m_folderCompare->raise();
	m_folderCompare->activateWindow();
}

void MainWindow::compareFolders() {
	QString left = m_settings.workspaceRoot;
	if (DocumentService *document = currentDocument(); document && !document->filePath().isEmpty())
		left = QFileInfo(document->filePath()).absolutePath();
	openFolderCompare(left, QString());
}

void MainWindow::compareFolderWithOther(const QString &path) {
	const QString start = QFileInfo(path).absolutePath();
	const QString right = QFileDialog::getExistingDirectory(this,
		QStringLiteral("选择右侧文件夹（与 %1 对比）").arg(QFileInfo(path).fileName()),
		start.isEmpty() ? QDir::homePath() : start);
	openFolderCompare(path, right);
}

void MainWindow::gotoLineNumber(int oneBasedLine) {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	const int line = std::clamp(oneBasedLine, 1, editor->lineCount());
	recordCurrentLocation();
	editor->gotoLine(line - 1);
	editor->centerLine(line - 1);
	editor->setFocus();
	recordCurrentLocation();
	updateStatusBar();
	onNotice(QStringLiteral("已跳转到第 %1 行").arg(line));
}

void MainWindow::openTerminalPath(const QString &path, int line, int column,
	bool directory) {
	if (path.isEmpty())
		return;
	const QFileInfo info(path);
	if (!info.exists()) {
		onNotice(QStringLiteral("终端路径不存在：%1")
			.arg(QDir::toNativeSeparators(path)));
		return;
	}
	if (directory || info.isDir()) {
		if (!m_fileTree || !info.isDir())
			return;
		const QString absolute = info.canonicalFilePath().isEmpty()
			? info.absoluteFilePath() : info.canonicalFilePath();
		if (m_fileTreeDock) {
			m_fileTreeDock->show();
			m_fileTreeDock->raise();
		}
		const QString root = m_fileTree->rootDirectory();
		if (!root.isEmpty()
			&& QFileInfo(root).canonicalFilePath() == absolute) {
			m_fileTree->setFocus();
			return;
		}
		if (!root.isEmpty() && FileTreePanel::isInsideRoot(root, absolute)) {
			// 模型可能还没索引到该目录：沿用文件树定位的重试（约 3 秒）。
			revealFileInTree(absolute, 25);
			return;
		}
		// 项目根外：临时浏览，不修改项目/工作区根。
		QString error;
		if (m_fileTree->switchToExternalDirectory(absolute,
				QStringLiteral("终端路径"), &error)) {
			m_fileTree->setFocus();
			onNotice(QStringLiteral("临时浏览：%1（可点“返回项目”恢复）")
				.arg(QDir::toNativeSeparators(absolute)));
		} else {
			onNotice(error.isEmpty()
				? QStringLiteral("无法浏览目录：%1")
					.arg(QDir::toNativeSeparators(absolute))
				: error);
		}
		return;
	}
	if (line > 0) {
		// 终端/日志里的 `文件:行[:列]` 链接：走 navigateTo 记「出发 → 落点」，
		// 同文件也要记（openPath 不换标签时 onTabChanged 不会触发）；随后按字符列定位。
		if (!navigateTo(path, line - 1, 0, true))
			return;
		if (EditorView *editor = currentEditor())
			editor->gotoLineColumn(line, column);
		updateStatusBar();
		return;
	}
	openPath(path);
}

void MainWindow::locateCurrentFile() {
	if (!m_fileTree)
		return;
	DocumentService *document = currentDocument();
	const QString path = document ? document->filePath() : QString();
	if (path.isEmpty()) {
		onNotice(QStringLiteral("当前标签没有对应文件，无法在文件树中定位"));
		return;
	}
	if (m_fileTree->selectPath(path)) {
		revealFileInTree(path, 0);
		return;
	}
	const QString root = m_fileTree->rootDirectory();
	if (!root.isEmpty() && FileTreePanel::isInsideRoot(root, path)) {
		// 文件在工作区内但当前模型还没加载完（或刚切换目录），短暂重试即可。
		revealFileInTree(path, 5);
		return;
	}
	// 文件在文件树当前目录之外：把工作区切到文件所在目录后再定位。
	const QString directory = QFileInfo(path).absolutePath();
	setWorkspaceRoot(directory);
	revealFileInTree(path, 6);
}

void MainWindow::revealFileInTree(const QString &path, int attemptsLeft) {
	if (!m_fileTree)
		return;
	if (m_fileTree->selectPath(path)) {
		if (m_fileTreeDock) {
			m_fileTreeDock->show();
			m_fileTreeDock->raise();
		}
		m_fileTree->setFocus();
		onNotice(QStringLiteral("已在文件树中定位：%1").arg(QFileInfo(path).fileName()));
		return;
	}
	if (attemptsLeft > 0) {
		QTimer::singleShot(120, this, [this, path, attemptsLeft] {
			revealFileInTree(path, attemptsLeft - 1);
		});
		return;
	}
	onNotice(QStringLiteral("文件树无法定位：%1").arg(path));
}

void MainWindow::anchorOutlineSignal() {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	QString text = editor->selectedText();
	if (text.trimmed().isEmpty())
		text = editor->symbolAtCaretOrSelection();
	if (text.trimmed().isEmpty()) {
		onNotice(QStringLiteral("请先在代码中选中一个信号或端口"));
		return;
	}
	if (!m_outline)
		return;
	if (m_hierarchyHost) {
		// 大纲已嵌入项目层次：outlineDock 已被摘掉内容并隐藏，show 它只会得到空窗口。
		if (m_hierarchyDock) {
			m_hierarchyDock->show();
			m_hierarchyDock->raise();
		}
	} else if (m_outlineDock) {
		m_outlineDock->show();
		m_outlineDock->raise();
	}
	QString matched;
	bool found = m_outline->focusSignal(text, &matched);
	if (!found) {
		// 刚敲下的声明可能还在防抖队列里；手动刷新后再找一次。
		refreshOutline();
		found = m_outline->focusSignal(text, &matched);
	}
	if (!found) {
		onNotice(QStringLiteral("大纲中没有匹配的信号或端口：%1").arg(text.simplified()));
		return;
	}
	onNotice(QStringLiteral("已在大纲中定位信号：%1").arg(matched));
}

void MainWindow::gotoLineDialog() {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	QInputDialog dialog(this);
	dialog.setWindowTitle(QStringLiteral("跳行"));
	dialog.setLabelText(QStringLiteral("行号（1–%1）：").arg(editor->lineCount()));
	dialog.setInputMode(QInputDialog::IntInput);
	dialog.setIntRange(1, editor->lineCount());
	dialog.setIntValue(editor->currentLine() + 1);
	dialog.setIntStep(1);
	dialog.setOkButtonText(QStringLiteral("确定"));
	dialog.setCancelButtonText(QStringLiteral("取消"));
	if (dialog.exec() == QDialog::Accepted)
		gotoLineNumber(dialog.intValue());
}

void MainWindow::showP4Compare(const QString &path) {
	if (!m_fileTree || path.isEmpty())
		return;
	const P4Client *client = p4::matchClient(m_settings.p4Clients, path);
	if (!client) {
		QMessageBox::warning(this, QStringLiteral("Perforce 比较"),
			QStringLiteral("该路径没有匹配的 Perforce client，请先在工具 → Perforce 设置中配置。"));
		return;
	}
	const QString absolute = QFileInfo(path).absoluteFilePath();
	const p4::FileStatus status = m_fileTree->p4StatusForPath(absolute);
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const p4::PrintResult printed = p4::printHead(*client, absolute,
		QFileInfo(absolute).absolutePath(), 30000);
	QApplication::restoreOverrideCursor();
	if (!printed.ok && status != p4::FileStatus::Added) {
		QMessageBox::warning(this, QStringLiteral("p4 print 失败"),
			printed.output.isEmpty() ? QStringLiteral("无法读取服务器最新版") : printed.output);
		return;
	}

	QFile file(absolute);
	QByteArray localBytes;
	if (file.open(QIODevice::ReadOnly))
		localBytes = file.readAll();
	const bool localExists = QFileInfo::exists(absolute);
	const QString name = QFileInfo(absolute).fileName();
	const QString serverLabel = status == p4::FileStatus::Added
		? QStringLiteral("服务器最新版 · %1（新增，无历史版本）").arg(name)
		: QStringLiteral("服务器最新版 · %1").arg(name);
	const QString localLabel = localExists
		? QStringLiteral("工作区 · %1").arg(name)
		: QStringLiteral("工作区 · %1（文件不存在）").arg(name);
	auto *view = new CompareView(this);
	view->setAttribute(Qt::WA_DeleteOnClose);
	view->setSettings(m_settings);
	view->setContents(serverLabel, QString::fromUtf8(printed.content),
		localLabel, QString::fromUtf8(localBytes), absolute);
	view->resize(1180, 780);
	view->show();
	view->raise();
}

void MainWindow::showP4History(const QString &path) {
	if (path.isEmpty())
		return;
	const P4Client *client = p4::matchClient(m_settings.p4Clients, path);
	if (!client) {
		QMessageBox::warning(this, QStringLiteral("Perforce 版本历史"),
			QStringLiteral("该路径没有匹配的 Perforce client，请先在工具 → Perforce 设置中配置。"));
		return;
	}
	const QString absolute = QFileInfo(path).absoluteFilePath();
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const p4::FilelogResult log = p4::filelog(*client, absolute,
		QFileInfo(absolute).absolutePath(), 200, 30000);
	QApplication::restoreOverrideCursor();
	if (!log.ok) {
		QMessageBox::warning(this, QStringLiteral("p4 filelog 失败"),
			log.output.isEmpty() ? QStringLiteral("无法读取版本历史") : log.output);
		return;
	}
	if (log.revisions.isEmpty()) {
		QString detail = QStringLiteral("该文件没有可显示的历史版本（可能尚未提交）");
		const QString raw = log.output.trimmed();
		if (!raw.isEmpty())
			detail += QStringLiteral("\n\np4 filelog 输出：\n%1").arg(raw.left(600));
		QMessageBox::information(this, QStringLiteral("Perforce 版本历史"), detail);
		return;
	}
	P4HistoryDialog dialog(absolute, log, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const int older = dialog.olderRevision();
	const int newer = dialog.newerRevision();
	const QString depot = dialog.depotFile();
	if (depot.isEmpty() || older <= 0 || newer <= 0 || older == newer)
		return;

	QApplication::setOverrideCursor(Qt::WaitCursor);
	const p4::PrintResult olderPrint = p4::printRevision(*client, depot, older,
		QFileInfo(absolute).absolutePath(), 30000);
	const p4::PrintResult newerPrint = p4::printRevision(*client, depot, newer,
		QFileInfo(absolute).absolutePath(), 30000);
	QApplication::restoreOverrideCursor();
	if (!olderPrint.ok || !newerPrint.ok) {
		QMessageBox::warning(this, QStringLiteral("p4 print 失败"),
			olderPrint.ok ? newerPrint.output : olderPrint.output);
		return;
	}
	auto labelFor = [&log](int revision) {
		for (const p4::FileRevision &entry : log.revisions) {
			if (entry.revision == revision) {
				return QStringLiteral("#%1 · change %2 · %3 %4")
					.arg(revision).arg(entry.change).arg(entry.date, entry.time);
			}
		}
		return QStringLiteral("#%1").arg(revision);
	};
	auto *view = new CompareView(this);
	view->setAttribute(Qt::WA_DeleteOnClose);
	view->setSettings(m_settings);
	view->setContents(labelFor(older), QString::fromUtf8(olderPrint.content),
		labelFor(newer), QString::fromUtf8(newerPrint.content), absolute);
	view->resize(1180, 780);
	view->show();
	view->raise();
}

int MainWindow::dirtyOpenDocumentCountUnder(const QString &path, bool directory) const {
	const auto pathKey = [](const QString &value) {
		const QFileInfo info(value);
		const QString canonical = info.canonicalFilePath();
		return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
	};
	const QString target = pathKey(path);
	if (target.isEmpty())
		return 0;
	const QString prefix = target.endsWith(QLatin1Char('/'))
		? target : target + QLatin1Char('/');
	int count = 0;
	for (const Tab &tab : m_tabList) {
		DocumentService *document = tab.document;
		if (!document || !document->isDirty() || document->filePath().isEmpty())
			continue;
		const QString candidate = pathKey(document->filePath());
		if (directory ? (candidate == target || candidate.startsWith(prefix))
			: candidate == target)
			++count;
	}
	return count;
}

void MainWindow::syncP4Path(const QString &path, bool force) {
	if (m_p4SyncProcess) {
		onNotice(QStringLiteral("已有 Perforce 同步正在进行"));
		return;
	}
	const QFileInfo info(path);
	const bool directory = info.isDir();
	if (!info.isFile() && !directory) {
		QMessageBox::warning(this, QStringLiteral("Perforce 同步"),
			QStringLiteral("路径不存在：%1").arg(path));
		return;
	}
	const P4Client *client = p4::matchClient(m_settings.p4Clients, path);
	if (!client) {
		QMessageBox::warning(this, QStringLiteral("Perforce 同步"),
			QStringLiteral("该路径没有匹配的 Perforce client，请先在工具 → Perforce 设置中配置。"));
		return;
	}
	const QString name = directory
		? QStringLiteral("%1/...").arg(info.fileName().isEmpty()
			? info.absoluteFilePath() : info.fileName())
		: info.fileName();
	const int dirty = dirtyOpenDocumentCountUnder(path, directory);

	if (force) {
		QMessageBox box(this);
		box.setIcon(QMessageBox::Warning);
		box.setWindowTitle(QStringLiteral("强制同步 Perforce"));
		box.setText(QStringLiteral("强制同步 %1 到最新版本？").arg(name));
		QString detail = QStringLiteral(
			"会用服务器版本覆盖工作区文件；未打开、未提交的本地修改会丢失，"
			"已打开文件可能需要 resolve。编辑器中的未保存内容不会被自动保存。");
		if (dirty > 0)
			detail += QStringLiteral("\n\n当前有 %1 个打开的文件存在未保存修改。").arg(dirty);
		box.setInformativeText(detail);
		auto *ack = new QCheckBox(QStringLiteral("我确认覆盖工作区中的本地修改"), &box);
		box.setCheckBox(ack);
		box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
		QPushButton *confirm = box.addButton(QStringLiteral("强制同步"),
			QMessageBox::DestructiveRole);
		confirm->setEnabled(false);
		box.setDefaultButton(confirm);
		connect(ack, &QCheckBox::toggled, confirm, &QPushButton::setEnabled);
		box.exec();
		if (box.clickedButton() != confirm)
			return;
	} else if (directory || dirty > 0) {
		QString question = QStringLiteral("同步 %1 到最新版本？\n\n"
			"会更新工作区中服务器有更新的文件。").arg(name);
		question += dirty > 0
			? QStringLiteral("\n当前有 %1 个打开的文件存在未保存修改，"
				"同步后会要求选择重新加载或保留。").arg(dirty)
			: QStringLiteral("\n编辑器中的未保存内容不会被自动保存。");
		if (QMessageBox::question(this, QStringLiteral("Perforce 同步"), question,
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
			return;
	}

	startP4Sync(path, *client,
		p4::syncArguments(p4::syncFilespec(path, directory), force));
}

void MainWindow::syncP4PathToRevision(const QString &path) {
	if (m_p4SyncProcess) {
		onNotice(QStringLiteral("已有 Perforce 同步正在进行"));
		return;
	}
	const QFileInfo info(path);
	const bool directory = info.isDir();
	if (!info.isFile() && !directory) {
		QMessageBox::warning(this, QStringLiteral("Perforce 同步"),
			QStringLiteral("路径不存在：%1").arg(path));
		return;
	}
	const P4Client *client = p4::matchClient(m_settings.p4Clients, path);
	if (!client) {
		QMessageBox::warning(this, QStringLiteral("Perforce 同步"),
			QStringLiteral("该路径没有匹配的 Perforce client，请先在工具 → Perforce 设置中配置。"));
		return;
	}
	const int dirty = dirtyOpenDocumentCountUnder(path, directory);
	const QString name = directory
		? QStringLiteral("%1（整个子树）").arg(info.fileName())
		: info.fileName();

	QDialog dialog(this);
	dialog.setWindowTitle(QStringLiteral("同步到指定版本/CL"));
	dialog.setMinimumWidth(420);
	auto *layout = new QVBoxLayout(&dialog);
	auto *targetLabel = new QLabel(QStringLiteral("目标：%1").arg(name), &dialog);
	layout->addWidget(targetLabel);

	auto *modeRow = new QHBoxLayout;
	auto *revisionMode = new QRadioButton(QStringLiteral("版本号（#N）"), &dialog);
	revisionMode->setObjectName(QStringLiteral("p4SyncRevisionMode"));
	auto *changeMode = new QRadioButton(QStringLiteral("Changelist（@N）"), &dialog);
	changeMode->setObjectName(QStringLiteral("p4SyncChangeMode"));
	modeRow->addWidget(revisionMode);
	modeRow->addWidget(changeMode);
	modeRow->addStretch(1);
	layout->addLayout(modeRow);

	auto *numberRow = new QHBoxLayout;
	numberRow->addWidget(new QLabel(QStringLiteral("数值："), &dialog));
	auto *number = new QSpinBox(&dialog);
	number->setObjectName(QStringLiteral("p4SyncNumber"));
	number->setRange(1, 2147483647);
	number->setValue(1);
	number->setButtonSymbols(QAbstractSpinBox::NoButtons);
	number->setMinimumWidth(140);
	numberRow->addWidget(number);
	numberRow->addStretch(1);
	layout->addLayout(numberRow);

	auto *preview = new QLabel(&dialog);
	preview->setObjectName(QStringLiteral("p4SyncSpecPreview"));
	preview->setWordWrap(true);
	preview->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(preview);
	auto *hint = new QLabel(directory
		? QStringLiteral("目录同步只能按 Changelist（@N）同步到该 CL 时的子树状态。")
		: QStringLiteral("版本号与 CL 可在 Perforce → 版本历史… 中查看。"), &dialog);
	hint->setWordWrap(true);
	hint->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(hint);
	if (dirty > 0) {
		auto *dirtyLabel = new QLabel(QStringLiteral(
			"当前有 %1 个打开的文件存在未保存修改；同步后需选择重新加载或保留。").arg(dirty),
			&dialog);
		dirtyLabel->setWordWrap(true);
		layout->addWidget(dirtyLabel);
	}
	auto *buttonRow = new QHBoxLayout;
	buttonRow->addStretch(1);
	auto *cancelButton = new QPushButton(QStringLiteral("取消"), &dialog);
	QPushButton *okButton = new QPushButton(QStringLiteral("同步"), &dialog);
	okButton->setDefault(true);
	buttonRow->addWidget(cancelButton);
	buttonRow->addWidget(okButton);
	layout->addLayout(buttonRow);
	connect(cancelButton, &QPushButton::clicked, &dialog, &QDialog::reject);
	connect(okButton, &QPushButton::clicked, &dialog, &QDialog::accept);

	const auto refreshPreview = [&] {
		const p4::SyncSpec spec = p4::syncRevisionSpec(path, directory,
			revisionMode->isChecked(), number->value());
		preview->setText(spec.ok
			? QStringLiteral("p4 sync %1").arg(spec.filespec)
			: QStringLiteral("无法同步：%1").arg(spec.error));
		okButton->setEnabled(spec.ok);
	};
	connect(revisionMode, &QRadioButton::toggled, &dialog,
		[&refreshPreview](bool) { refreshPreview(); });
	connect(changeMode, &QRadioButton::toggled, &dialog,
		[&refreshPreview](bool) { refreshPreview(); });
	connect(number, qOverload<int>(&QSpinBox::valueChanged), &dialog,
		[&refreshPreview](int) { refreshPreview(); });
	if (directory) {
		revisionMode->setEnabled(false);
		revisionMode->setToolTip(QStringLiteral("目录同步只能按 Changelist"));
		changeMode->setChecked(true);
	} else {
		revisionMode->setChecked(true);
	}
	refreshPreview();
	if (dialog.exec() != QDialog::Accepted)
		return;

	const p4::SyncSpec spec = p4::syncRevisionSpec(path, directory,
		revisionMode->isChecked(), number->value());
	if (!spec.ok)
		return;
	startP4Sync(path, *client, p4::syncArguments(spec.filespec, false));
}

void MainWindow::startP4Sync(const QString &path, const P4Client &client,
	const QStringList &arguments) {
	if (m_p4SyncProcess) {
		onNotice(QStringLiteral("已有 Perforce 同步正在进行"));
		return;
	}
	const QFileInfo info(path);
	const QString name = info.fileName().isEmpty()
		? info.absoluteFilePath() : info.fileName();
	const QString workDir = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
	const QString logSource = QStringLiteral("P4:sync");
	auto *process = new QProcess(this);
	process->setProgram(p4::programPath());
	process->setArguments(p4::commandArguments(client, arguments));
	process->setWorkingDirectory(workDir);
	process->setProcessChannelMode(QProcess::MergedChannels);
	m_p4SyncProcess = process;
	RunLog::instance().beginRun(logSource, QStringLiteral("p4"),
		QStringLiteral("sync"), true, workDir);
	RunLog::instance().appendMeta(logSource, QStringLiteral("p4"),
		QStringLiteral("目录  %1").arg(workDir));
	RunLog::instance().appendMeta(logSource, QStringLiteral("p4"),
		QStringLiteral("命令  p4 %1")
			.arg(p4::commandArguments(client, arguments).join(QLatin1Char(' '))));
	m_p4SyncCanceled = false;
	QApplication::setOverrideCursor(Qt::WaitCursor);

	connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
		[this, process, name, logSource](int exitCode, QProcess::ExitStatus status) {
			if (m_p4SyncProcess != process)
				return;
			const QString output = QString::fromUtf8(
				process->readAllStandardOutput()).trimmed();
			RunLog::instance().append(logSource, QStringLiteral("p4"),
				output.isEmpty() ? QStringLiteral("p4 未返回输出。") : output);
			const bool canceled = m_p4SyncCanceled;
			if (m_p4SyncProgress) {
				m_p4SyncProgress->close();
				m_p4SyncProgress->deleteLater();
				m_p4SyncProgress = nullptr;
			}
			QApplication::restoreOverrideCursor();
			m_p4SyncProcess = nullptr;
			m_p4SyncCanceled = false;
			process->deleteLater();
			if (m_fileTree)
				m_fileTree->refreshP4Status();
			// 同步是外部写入：立即全量检查打开文档，干净的重载、脏的提示。
			runExternalCheck(true, true, true);
			if (canceled) {
				RunLog::instance().endRun(logSource, QStringLiteral("p4"),
					QStringLiteral("sync 已取消：%1").arg(name), false);
				onNotice(QStringLiteral("已取消 p4 sync：%1").arg(name));
				return;
			}
			if (status != QProcess::NormalExit || exitCode != 0) {
				RunLog::instance().endRun(logSource, QStringLiteral("p4"),
					QStringLiteral("sync 失败：%1（exit %2）").arg(name).arg(exitCode), true);
				QMessageBox box(this);
				box.setIcon(QMessageBox::Warning);
				box.setWindowTitle(QStringLiteral("Perforce 同步失败"));
				box.setText(QStringLiteral("p4 sync 失败：%1").arg(name));
				box.setInformativeText(output.isEmpty()
					? QStringLiteral("p4 没有返回输出，退出码 %1").arg(exitCode)
					: QStringLiteral("点击“显示详细信息”查看 p4 输出"));
				box.setDetailedText(output);
				box.exec();
				return;
			}
			const p4::SyncSummary summary = p4::parseSyncOutput(output);
			QString logSummary;
			if (summary.updated > 0) {
				logSummary = QStringLiteral("sync 完成：更新 %1 个文件").arg(summary.updated);
			} else if (summary.upToDate) {
				logSummary = QStringLiteral("sync 完成：已是最新版本");
			} else if (summary.noSuchFile || summary.notInClientView) {
				logSummary = QStringLiteral("sync 完成：没有可同步的文件");
			} else {
				logSummary = QStringLiteral("sync 完成");
			}
			RunLog::instance().endRun(logSource, QStringLiteral("p4"), logSummary, false);
			if (summary.updated > 0) {
				onNotice(QStringLiteral("p4 sync %1：更新 %2 个文件")
					.arg(name).arg(summary.updated));
			} else if (summary.upToDate) {
				onNotice(QStringLiteral("p4 sync %1：已是最新版本").arg(name));
			} else if (summary.noSuchFile || summary.notInClientView) {
				onNotice(QStringLiteral("p4 sync %1：没有可同步的文件").arg(name));
			} else {
				onNotice(QStringLiteral("p4 sync 完成：%1").arg(name));
			}
		});
	connect(process, &QProcess::errorOccurred, this,
		[this, process, name, logSource](QProcess::ProcessError error) {
			if (error != QProcess::FailedToStart || m_p4SyncProcess != process)
				return;
			const QString detail = process->errorString();
			if (m_p4SyncProgress) {
				m_p4SyncProgress->close();
				m_p4SyncProgress->deleteLater();
				m_p4SyncProgress = nullptr;
			}
			QApplication::restoreOverrideCursor();
			m_p4SyncProcess = nullptr;
			process->deleteLater();
			RunLog::instance().append(logSource, QStringLiteral("p4"),
				QStringLiteral("无法启动 p4：%1").arg(detail));
			RunLog::instance().endRun(logSource, QStringLiteral("p4"),
				QStringLiteral("sync 启动失败：%1").arg(name), true);
			QMessageBox::warning(this, QStringLiteral("Perforce 同步"),
				QStringLiteral("无法启动 p4：%1\n\n"
					"请确认已安装 Perforce，或设置 SVEDIT_P4 指向可执行文件。")
					.arg(detail.isEmpty() ? name : detail));
		});
	process->start();

	// 快速返回的同步不闪进度框；超过 400ms 才显示，可取消。
	QPointer<QProcess> guard(process);
	QTimer::singleShot(400, this, [this, guard] {
		if (!guard || m_p4SyncProcess != guard || m_p4SyncProgress)
			return;
		auto *progress = new QProgressDialog(QStringLiteral("正在执行 p4 sync…"),
			QStringLiteral("取消"), 0, 0, this);
		progress->setWindowTitle(QStringLiteral("Perforce 同步"));
		progress->setWindowModality(Qt::WindowModal);
		progress->setMinimumDuration(0);
		progress->setAutoClose(false);
		progress->setAutoReset(false);
		connect(progress, &QProgressDialog::canceled, this, [this, guard] {
			if (!guard || m_p4SyncProcess != guard)
				return;
			m_p4SyncCanceled = true;
			guard->kill();
		});
		m_p4SyncProgress = progress;
		progress->show();
	});
}

void MainWindow::openP4Submit() {
	openP4SubmitWithPaths({});
}

void MainWindow::openP4SubmitWithPaths(const QStringList &preferredDepotPaths) {
	QString root = m_fileTree ? m_fileTree->rootDirectory() : QString();
	if (root.isEmpty() || !QFileInfo(root).isDir())
		root = m_settings.workspaceRoot;
	if (root.isEmpty() || !QFileInfo(root).isDir()) {
		if (DocumentService *document = currentDocument(); document && !document->filePath().isEmpty())
			root = QFileInfo(document->filePath()).absolutePath();
	}
	const P4Client *client = p4::matchClient(m_settings.p4Clients,
		root.isEmpty() ? QStringLiteral("/") : root);
	if (!client) {
		QMessageBox::warning(this, QStringLiteral("Perforce 提交"),
			QStringLiteral("当前工作区没有匹配的 Perforce client，请先在工具 → Perforce 设置中配置。"));
		return;
	}
	const QString workdir = !root.isEmpty() && QFileInfo(root).isDir()
		? root : client->pathPrefix;
	P4SubmitDialog dialog(*client, workdir, this);
	dialog.setInputController(&m_input);
	dialog.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	dialog.setPreferredDepotPaths(preferredDepotPaths);
	connect(&dialog, &P4SubmitDialog::submitted, this, [this](const QString &output) {
		if (m_fileTree)
			m_fileTree->refreshP4Status();
		updatePathBar();
		refreshReadOnlyState(currentDocument());
		onNotice(output.isEmpty() ? QStringLiteral("Perforce 提交完成") : output);
	});
	dialog.exec();
}

void MainWindow::submitP4FromTree(const QStringList &depotPaths, const QString &change) {
	const QString number = change.trimmed();
	if (number.isEmpty() || number == QLatin1String("default")) {
		openP4SubmitWithPaths(depotPaths);
		return;
	}
	QString root = m_fileTree ? m_fileTree->rootDirectory() : QString();
	if (root.isEmpty() || !QFileInfo(root).isDir())
		root = m_settings.workspaceRoot;
	if (root.isEmpty() || !QFileInfo(root).isDir()) {
		if (DocumentService *document = currentDocument(); document && !document->filePath().isEmpty())
			root = QFileInfo(document->filePath()).absolutePath();
	}
	const P4Client *client = p4::matchClient(m_settings.p4Clients,
		root.isEmpty() ? QStringLiteral("/") : root);
	if (!client) {
		QMessageBox::warning(this, QStringLiteral("Perforce 提交"),
			QStringLiteral("当前工作区没有匹配的 Perforce client，请先在工具 → Perforce 设置中配置。"));
		return;
	}
	const QString count = depotPaths.isEmpty() ? QString()
		: QStringLiteral("（%1 个文件）").arg(depotPaths.size());
	const QMessageBox::StandardButton choice = QMessageBox::question(this,
		QStringLiteral("提交 Perforce changelist"),
		QStringLiteral("提交 changelist %1%2？\n\n提交说明使用该 changelist 中已保存的内容；"
			"提交范围为整个 changelist。").arg(number, count),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (choice != QMessageBox::Yes)
		return;
	const QString workdir = !root.isEmpty() && QFileInfo(root).isDir()
		? root : client->pathPrefix;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const p4::SubmitResult result = p4::submitChangelist(*client, number, workdir, 120000);
	QApplication::restoreOverrideCursor();
	if (!result.ok) {
		QMessageBox::warning(this, QStringLiteral("Perforce 提交失败"), result.output);
		return;
	}
	if (m_fileTree)
		m_fileTree->refreshP4Status();
	updatePathBar();
	refreshReadOnlyState(currentDocument());
	QMessageBox::information(this, QStringLiteral("Perforce 提交成功"), result.output);
	onNotice(result.output.isEmpty() ? QStringLiteral("Perforce 提交完成") : result.output);
}

void MainWindow::compareFiles() {
	if (DocumentService *document = currentDocument(); document && document->isLossy()) {
		onNotice(QStringLiteral("当前文件含编码问题，请先修复后再对比"));
		return;
	}
	QString left = currentDocument() && !currentDocument()->filePath().isEmpty()
		? currentDocument()->filePath() : QString();
	if (left.isEmpty()) {
		const QString start = m_settings.workspaceRoot.isEmpty()
			? QDir::homePath() : m_settings.workspaceRoot;
		left = QFileDialog::getOpenFileName(this, QStringLiteral("选择左侧文件"), start);
		if (left.isEmpty())
			return;
	}
	const QString right = QFileDialog::getOpenFileName(this,
		QStringLiteral("选择右侧文件（与 %1 对比）").arg(QFileInfo(left).fileName()),
		QFileInfo(left).absolutePath());
	if (right.isEmpty())
		return;
	openCompare(left, right);
}

void MainWindow::compareWithActiveFile(const QString &path) {
	EditorView *editor = currentEditor();
	DocumentService *document = currentDocument();
	if (!editor || !document || document->filePath().isEmpty()) {
		onNotice(QStringLiteral("当前没有已保存的激活文件，无法与文件树项对比"));
		return;
	}
	if (document->isLossy()) {
		onNotice(QStringLiteral("当前文件含编码问题，请先修复后再对比"));
		return;
	}
	const QString activePath = document->filePath();
	if (canonicalPath(activePath) == canonicalPath(path)) {
		onNotice(QStringLiteral("选中文件就是当前激活文件，请选择另一个文件"));
		return;
	}
	DocumentService otherDocument;
	QString otherText;
	const LoadReport report = otherDocument.load(path, &otherText);
	if (!report.ok) {
		QMessageBox::warning(this, QStringLiteral("无法读取对比文件"), report.error);
		return;
	}
	auto *view = new CompareView(this);
	view->setAttribute(Qt::WA_DeleteOnClose);
	view->setSettings(m_settings);
	const QString activeLabel = QFileInfo(activePath).fileName()
		+ (document->isDirty() ? QStringLiteral("（未保存）") : QString());
	view->setContents(activeLabel, editor->documentText(), QFileInfo(path).fileName(),
		otherText, activePath);
	view->resize(1180, 780);
	view->show();
	view->raise();
}

void MainWindow::openFolderDialog() {
	const QString start = (!m_settings.workspaceRoot.isEmpty()
			&& QFileInfo(m_settings.workspaceRoot).isDir())
		? m_settings.workspaceRoot
		: QDir::homePath();
	const QString path = QFileDialog::getExistingDirectory(this, QStringLiteral("打开目录"), start);
	if (!path.isEmpty())
		setWorkspaceRoot(path);
}

void MainWindow::setWorkspaceRoot(const QString &path) {
	const QFileInfo info(path);
	if (path.isEmpty() || !info.isDir()) {
		onNotice(QStringLiteral("工作目录不存在或不是目录：%1").arg(path));
		return;
	}
	const QString canonical = info.canonicalFilePath();
	if (canonical.isEmpty()) {
		onNotice(QStringLiteral("无法解析工作目录：%1").arg(path));
		return;
	}

	if (m_searchPanel->rootPath() == canonical) {
		// 路径没变时 setRootPath 不发信号，仍要保证文件树与保存的路径一致
		if (!m_fileTree->setRootDirectory(canonical)) {
			onNotice(QStringLiteral("文件树无法打开目录：%1").arg(canonical));
			return;
		}
	} else {
		m_searchPanel->setRootPath(canonical); // rootPathChanged 同步文件树并写入设置
		if (m_fileTree->rootDirectory() != canonical)
			return; // 失败原因已由 rootPathChanged 处理函数提示
	}
	recordWorkspaceLocation(canonical);
	if (m_issuesPanel)
		m_issuesPanel->setLocationBaseDir(canonical);
	onNotice(QStringLiteral("工作目录：%1").arg(canonical));
}

void MainWindow::recordWorkspaceLocation(const QString &path) {
	const QString canonical = QFileInfo(path).canonicalFilePath();
	if (canonical.isEmpty() || m_workspaceHistoryNavigating)
		return;
	if (m_workspaceHistoryIndex >= 0
		&& m_workspaceHistoryIndex < m_workspaceHistory.size()
		&& m_workspaceHistory.at(m_workspaceHistoryIndex) == canonical) {
		updateWorkspaceHistoryButtons();
		return;
	}
	if (m_workspaceHistoryIndex + 1 < m_workspaceHistory.size())
		m_workspaceHistory = m_workspaceHistory.mid(0, m_workspaceHistoryIndex + 1);
	m_workspaceHistory.append(canonical);
	const int limit = std::max(1, m_settings.fileTreeHistoryLimit);
	if (m_workspaceHistory.size() > limit)
		m_workspaceHistory = m_workspaceHistory.mid(m_workspaceHistory.size() - limit);
	m_workspaceHistoryIndex = m_workspaceHistory.size() - 1;
	updateWorkspaceHistoryButtons();
}

void MainWindow::updateWorkspaceHistoryButtons() {
	if (!m_fileTree)
		return;
	const bool trash = m_fileTree->trashMode();
	const bool canReturnFromTrash = trash && !m_fileTree->rootDirectory().isEmpty();
	m_fileTree->setHistoryNavigationEnabled(
		canReturnFromTrash || (!trash && m_workspaceHistoryIndex > 0),
		!trash && m_workspaceHistoryIndex >= 0
			&& m_workspaceHistoryIndex + 1 < m_workspaceHistory.size());
}

bool MainWindow::returnFromTrash() {
	if (!m_fileTree || !m_fileTree->trashMode())
		return false;
	const QString root = m_fileTree->rootDirectory();
	m_fileTree->switchToWorkspace();
	if (!root.isEmpty() && m_searchPanel && m_searchPanel->rootPath() != root)
		m_searchPanel->setRootPath(root);
	updateWorkspaceHistoryButtons();
	updatePathBar();
	if (m_fileTreeDock) {
		m_fileTreeDock->show();
		m_fileTreeDock->raise();
		m_fileTree->setFocus();
	}
	return true;
}

bool MainWindow::openProject(const QString &path, QString *error) {
	if (!path.endsWith(QLatin1String(".svedit-project"), Qt::CaseInsensitive))
		return openFileList(path, error);
	QString localError;
	const project::ResolvedProject loaded = project::loadProject(path, &localError,
		m_settings.fileListConditionals);
	if (!localError.isEmpty()) {
		if (error)
			*error = localError;
		return false;
	}
	return applyProject(loaded, error);
}

bool MainWindow::openPathOrWorkspace(const QString &path) {
	const QFileInfo info(path);
	if (info.isDir()) {
		setWorkspaceRoot(info.absoluteFilePath());
		return true;
	}
	if (info.isFile()) {
		// 项目批量恢复可能已把命令行指定的波形打开在源码页旁。
		// 从 RTL 显式打开时补上默认分栏，保留已有分栏和独立窗口。
		auto *source = currentEditor();
		const bool fromRtl = !m_secondaryTabs && activeTabs() == m_tabs && source
			&& lang::isHdl(source->languageKey()) && DocumentService::waveformPath(path);
		if (!openPath(info.absoluteFilePath()))
			return false;
		if (fromRtl && !m_secondaryTabs && activeTabs() == m_tabs && currentEditor()
			&& DocumentService::waveformPath(currentEditor()->filePath()))
			stackWave(currentEditor());
		return true;
	}
	onNotice(QStringLiteral("路径不存在：%1").arg(path));
	return false;
}

void MainWindow::openDroppedUri(const QString &uri) {
	openDroppedUrls({QUrl(uri)});
}

bool MainWindow::openDroppedUrls(const QList<QUrl> &urls) {
	bool handled = false;
	for (const QUrl &url : urls) {
		const QString local = url.toLocalFile();
		if (local.isEmpty()) {
			onNotice(QStringLiteral("仅支持拖入本地文件或目录：%1").arg(url.toString()));
			continue;
		}
		// 与命令行位置参数同一入口：文件建标签打开（已打开则切换），目录设为工作目录。
		openPathOrWorkspace(local);
		handled = true;
	}
	return handled;
}

bool MainWindow::openFileList(const QString &path, QString *error) {
	const QFileInfo info(path);
	QString localError;
	project::ResolvedProject loaded = project::loadFileListProject(path,
		info.absolutePath(), &localError, m_settings.fileListConditionals);
	if (!localError.isEmpty()) {
		if (error)
			*error = localError;
		return false;
	}

	// 仿真器常在工程根目录执行 `vcs -f rtl/xxx.f`，此时 .f 条目相对工程根而不是 .f 所在目录。
	// 若多数条目在当前基准下缺失，自动尝试上一级目录；这是容错，不修改任何文件。
	if (!loaded.files.isEmpty()
		&& loaded.missingFiles.size() * 2 > loaded.files.size()) {
		const QString containingDir = info.absolutePath();
		const QString parentBase = QDir::cleanPath(containingDir + QStringLiteral("/.."));
		if (parentBase != loaded.config.baseDir && QFileInfo(parentBase).isDir()) {
			QString retryError;
			project::ResolvedProject retry = project::loadFileListProject(path, parentBase, &retryError,
				m_settings.fileListConditionals);
			if (retryError.isEmpty() && retry.missingFiles.size() < loaded.missingFiles.size()) {
				retry.warnings.append(QStringLiteral("文件列表相对路径按上一级目录解析：%1")
					.arg(parentBase));
				loaded = retry;
			}
		}
	}
	return applyProject(loaded, error);
}

bool MainWindow::addPathToProject(const QString &path, QString *error) {
	if (!m_hasProject) {
		if (error) *error = QStringLiteral("请先打开项目");
		return false;
	}
	const QFileInfo info(path);
	const bool directory = info.isDir();
	if (!info.isFile() && !directory) {
		if (error) *error = QStringLiteral("只能添加文件、目录或 .f/.lst 文件列表");
		return false;
	}
	const QString configPath = m_project.config.filePath;
	const QFileInfo configInfo(configPath);
	if (!configInfo.isFile()) {
		if (error) *error = QStringLiteral("当前项目配置文件不可用：%1").arg(configPath);
		return false;
	}
	const QString canonical = info.canonicalFilePath().isEmpty()
		? info.absoluteFilePath() : info.canonicalFilePath();
	const QString canonicalConfig = configInfo.canonicalFilePath().isEmpty()
		? configInfo.absoluteFilePath() : configInfo.canonicalFilePath();
	if (canonical == canonicalConfig) {
		if (error) *error = QStringLiteral("不能把项目文件本身添加到项目");
		return false;
	}
	if (path.contains(QLatin1Char('\n')) || path.contains(QLatin1Char('\r'))) {
		if (error) *error = QStringLiteral("路径包含换行，无法写入项目文件");
		return false;
	}
	const auto containsCanonical = [](const QStringList &paths, const QString &target) {
		for (const QString &entry : paths) {
			const QFileInfo item(entry);
			const QString key = item.canonicalFilePath().isEmpty()
				? item.absoluteFilePath() : item.canonicalFilePath();
			if (key == target)
				return true;
		}
		return false;
	};
	const bool fileListEntry = !directory
		&& (path.endsWith(QLatin1String(".f"), Qt::CaseInsensitive)
			|| path.endsWith(QLatin1String(".lst"), Qt::CaseInsensitive));
	if (directory && containsCanonical(m_project.includeDirs, canonical)) {
		if (error) *error = QStringLiteral("该目录已在项目 include 搜索路径中");
		return false;
	}
	if (fileListEntry && containsCanonical(m_project.config.filelists, canonical)) {
		if (error) *error = QStringLiteral("该文件列表已在项目中");
		return false;
	}
	if (!directory && !fileListEntry
		&& (containsCanonical(m_project.files, canonical)
			|| containsCanonical(m_projectIndex.indexedFiles(), canonical))) {
		// include 链文件已经在工程里：再显式加入会把它变成独立编译单元，
		// 可能带来重复定义，按“已在项目中”拒绝。
		if (error) *error = QStringLiteral("该源文件已在项目中（含 include 链）");
		return false;
	}

	const bool projectConfig = configPath.endsWith(QLatin1String(".svedit-project"),
		Qt::CaseInsensitive);
	QString base;
	if (projectConfig)
		base = m_project.config.projectDir;
	else if (m_project.config.filelistRelativeToFile)
		base = QFileInfo(configPath).absolutePath();
	else
		base = m_project.config.baseDir;
	QString relative = QDir(base).relativeFilePath(canonical);
	if (relative.isEmpty())
		relative = canonical;
	auto quoted = [](QString value) {
		if (value.contains(QLatin1Char(' ')) || value.contains(QLatin1Char('\t'))
			|| value.contains(QLatin1Char('#')) || value.contains(QLatin1String("//"))) {
			value.replace(QLatin1Char('\\'), QLatin1String("\\\\"));
			value.replace(QLatin1Char('"'), QLatin1String("\\\""));
			return QStringLiteral("\"%1\"").arg(value);
		}
		return value;
	};
	QString line;
	if (directory) {
		line = projectConfig
			? QStringLiteral("-incdir ") + quoted(relative)
			: QStringLiteral("+incdir+") + quoted(relative);
	} else if (projectConfig) {
		line = (fileListEntry ? QStringLiteral("-f ") : QStringLiteral("-file "))
			+ quoted(relative);
	} else if (fileListEntry) {
		line = QStringLiteral("-f ") + quoted(relative);
	} else {
		line = quoted(relative);
	}

	QFile file(configPath);
	if (!file.open(QIODevice::ReadOnly)) {
		if (error) *error = QStringLiteral("无法读取项目文件：%1").arg(file.errorString());
		return false;
	}
	QString text = QString::fromUtf8(file.readAll());
	file.close();
	if (!text.isEmpty() && !text.endsWith(QLatin1Char('\n')))
		text += QLatin1Char('\n');
	text += line + QLatin1Char('\n');

	QSaveFile output(configPath);
	if (!output.open(QIODevice::WriteOnly) || output.write(text.toUtf8()) < 0
		|| !output.commit()) {
		if (error) *error = QStringLiteral("无法写入项目文件：%1").arg(configPath);
		return false;
	}
	// 这次写入是本进程完成的：同步已打开的项目文件/文件列表编辑器，
	// 否则界面还显示旧内容，之后保存还会被当作外部修改冲突。
	const int openIndex = indexOfPath(configPath);
	if (openIndex >= 0) {
		if (!m_tabList.at(openIndex).document->isDirty()) {
			reloadDocumentFromDisk(openIndex, false); // 项目刷新由下面统一执行
		} else {
			onNotice(QStringLiteral("项目文件已在磁盘更新，但编辑器中有未保存修改，保留当前内容"));
		}
	}
	refreshProject();
	return true;
}

bool MainWindow::applyProject(const project::ResolvedProject &loaded, QString *error) {
	clearAnalysisCache();
	m_analysisIndexStaleFiles.clear();
	if (loaded.files.isEmpty()) {
		if (error)
			*error = QStringLiteral("项目没有解析出任何源文件");
		return false;
	}
	QString workspace = loaded.config.workspaceRoot;
	if (!QFileInfo(workspace).isDir())
		workspace = loaded.config.baseDir;
	if (!QFileInfo(workspace).isDir()) {
		if (error)
			*error = QStringLiteral("项目工作目录不存在：%1").arg(workspace);
		return false;
	}

	const bool fastAnalysis = m_settings.fastProjectAnalysis;
	const bool reuseShadows = m_settings.reusePreprocessShadow;
	QHash<QString, QString> fileShadows;
	const int parseThreads = fastAnalysis
		? std::clamp(QThread::idealThreadCount(), 1, 16) : 1;
	QElapsedTimer parseTimer;
	parseTimer.start();
	const qint64 parseCpuStart = processCpuMicros();
	// 新一代加载开始：之前项目遗留的后台 UVM 结果作废。
	++m_uvmBuildGeneration;

	QApplication::setOverrideCursor(Qt::WaitCursor);
	ProjectProgressReporter progress(this, QStringLiteral("加载项目"));
	project::ProjectIndex index;
	if (!index.build(loaded, m_settings.conditionalCompilation, progress.callback(),
		parseThreads, reuseShadows ? &fileShadows : nullptr)) {
		QApplication::restoreOverrideCursor();
		progress.finish();
		if (error)
			*error = QStringLiteral("已取消项目加载");
		return false;
	}
	const qint64 indexMs = parseTimer.elapsed();
	project::ResolvedProject uvmProject = loaded;
	for (const QString &indexed : index.indexedFiles()) {
		if (!uvmProject.files.contains(indexed))
			uvmProject.files.append(indexed);
	}
	// 快速模式：UVM 索引放后台，先让模块层次可用；关闭加速时保持原来的同步构建。
	const bool uvmDeferred = fastAnalysis && loaded.config.uvmEnabled;
	uvm::UvmIndex uvmIndex;
	qint64 uvmMs = -1;
	if (!uvmDeferred) {
		if (!uvmIndex.build(uvmProject, m_settings.conditionalCompilation,
			progress.callback(), parseThreads,
			reuseShadows ? &fileShadows : nullptr, &index)) {
			QApplication::restoreOverrideCursor();
			progress.finish();
			if (error)
				*error = QStringLiteral("已取消项目加载");
			return false;
		}
		uvmMs = parseTimer.elapsed() - indexMs;
		releaseShadowCache(&fileShadows);
	}
	progress.finish();
	QApplication::restoreOverrideCursor();

	// 切换到另一个项目：先保存旧项目状态，再关闭旧项目的全部标签页（含未保存确认）；
	// 取消关闭则保留旧项目，不加载新项目。刷新同一项目不走这里。
	const bool switchingProject = m_hasProject
		&& project::canonicalHistoryPath(loaded.config.filePath)
			!= project::canonicalHistoryPath(m_settings.projectFile);
	if (switchingProject) {
		captureProjectFilesState();
		closeAllTabs();
		if (!m_tabList.isEmpty()) {
			// 取消切换：保留旧项目，并把刚保存的“最近查看”恢复到内存，避免下次关闭时丢失。
			const QString projectPath = project::canonicalHistoryPath(m_settings.projectFile);
			for (const ProjectFilesState &saved : m_settings.projectFiles) {
				if (project::canonicalHistoryPath(saved.projectPath) == projectPath) {
					m_projectViewedFiles = saved.files;
					break;
				}
			}
			if (error)
				*error = QStringLiteral("已取消项目切换");
			return false;
		}
		closeProjectInternal(false, false);
	} else if (m_hasProject) {
		captureProjectFilesState();
	} else {
		m_projectViewedFiles.clear();
	}
	if (m_lintRunner && m_lintRunner->running())
		m_lintRunner->cancel();
	m_lintIssues.clear();
	m_project = loaded;
	m_projectIndex = index;
	m_uvmIndex = uvmIndex;
	m_projectIssuesDirty = true;
	for (const Tab &tab : m_tabList) {
		if (!tab.editor)
			continue;
		tab.editor->refreshPortHighlight();
		tab.editor->setProjectEnvironmentNames(m_project.config.env.keys());
		tab.editor->setEmacsEnvironment(
			project::resolvedProjectEnvironment(m_project.config));
		tab.editor->setFileListContext(m_project.config, m_settings.fileListConditionals,
			m_settings.dimInactiveBranches);
		tab.editor->setAutoProjectContext({hdl::projectMacros(m_project.defines),
			m_project.includeDirs});
	}
	m_hasProject = true;
	updateFlowProject();
	if (m_fileTree)
		m_fileTree->setProjectAvailable(true);
	if (m_issuesPanel)
		m_issuesPanel->setProjectAvailable(true);
	m_hierarchyChoiceKeys.clear();
	m_pathCandidates.clear();
	m_pathLocked = false;
	m_pathActiveIndex = -1;
	setWorkspaceRoot(workspace);
	m_waveFiles->scan(workspace);
	m_hierarchy->setProject(m_project, m_projectIndex);
	// 恢复该项目上次关闭时的层次状态：聚焦模块优先；模块已不存在时回退到文件视图标记。
	bool restoredIssueFilters = false;
	for (const ProjectFilesState &saved : m_settings.projectFiles) {
		if (project::canonicalHistoryPath(saved.projectPath)
			!= project::canonicalHistoryPath(m_project.config.filePath)) {
			continue;
		}
		if (saved.hierarchyFocusModule.isEmpty()
			|| !m_hierarchy->focusModule(saved.hierarchyFocusModule)) {
			if (saved.hierarchyFilesMode)
				m_hierarchy->setFilesMode(true);
		}
		if (m_issuesPanel) {
			IssuesPanel::FilterState filter;
			filter.projectScope = saved.issueProjectScope;
			filter.source = saved.issueSource;
			filter.severity = saved.issueSeverity;
			filter.group = saved.issueGroup;
			filter.text = saved.issueText;
			m_issuesPanel->setFilterState(filter);
			restoredIssueFilters = true;
		}
		break;
	}
	// 没有该项目的历史时回到默认筛选，避免沿用上一个项目的过滤条件。
	if (!restoredIssueFilters && m_issuesPanel)
		m_issuesPanel->setFilterState(IssuesPanel::FilterState{});
	m_uvmPanel->setIndex(m_uvmIndex);
	updateSearchProjectContext();
	if (m_tasksPanel)
		m_tasksPanel->setProjectAvailable(true);
	m_projectTaskCache.clear();
	m_projectTasksReady = false;
	refreshTasks(false);
	m_hierarchyDock->show();
	m_hierarchyDock->raise();
	if (m_uvmIndex.hasHierarchy()) {
		m_uvmDock->show();
		// 纯 UVM 工程没有 RTL 模块层次时，把 UVM 页签提到前面。
		if (m_projectIndex.roots().isEmpty())
			m_uvmDock->raise();
	} else {
		m_uvmDock->hide();
	}
	m_actRefreshProject->setEnabled(true);
	m_actOpenUvm->setEnabled(!m_project.uvmFiles.isEmpty());
	m_actEditProject->setEnabled(true);
	m_actDoubleClickDrive->setEnabled(true);
	m_actDoubleClickDrive->setChecked(m_settings.doubleClickDriveOverrides.value(
		project::canonicalHistoryPath(m_project.config.filePath), m_project.config.doubleClickDrive));
	m_actCloseProject->setEnabled(true);
	{
		const QString suffix = QFileInfo(m_project.config.filePath).suffix().toLower();
		const bool temporary = suffix == QLatin1String("f") || suffix == QLatin1String("lst");
		m_actSaveProjectAs->setEnabled(temporary);
		if (m_saveProjectHint)
			m_saveProjectHint->setVisible(temporary);
	}
	m_settings.projectFile = project::canonicalHistoryPath(m_project.config.filePath);
	if (!m_settings.projectFile.isEmpty()) {
		project::recordRecentProject(m_settings.recentProjects, m_settings.projectFile,
			project::historyKindForPath(m_settings.projectFile),
			QDateTime::currentMSecsSinceEpoch());
		if (m_recentProjectsMenu)
			m_recentProjectsMenu->menuAction()->setVisible(true);
	}
	saveSettings();

	// 关闭项目时保存过最近查看的文件；重新打开时先询问是否恢复。
	const bool restoredViewedFiles = m_restoringSession
		? false : offerRestoreProjectFiles();

	// 只有一个空白未命名标签时，直接打开顶层定义，避免项目加载后仍停在空白页。
	const bool blankOnly = m_tabList.size() == 1 && currentDocument()
		&& currentDocument()->filePath().isEmpty() && !currentDocument()->isDirty()
		&& currentEditor() && currentEditor()->documentText().isEmpty();
	if (!m_restoringSession && !restoredViewedFiles
		&& (m_tabList.isEmpty() || blankOnly)
		&& !m_projectIndex.roots().isEmpty()) {
		if (blankOnly)
			removeTabAt(0);
		const project::HierarchyNode &root = m_projectIndex.roots().first();
		if (!root.definitionFile.isEmpty()) {
			openPath(root.definitionFile);
			if (EditorView *editor = currentEditor())
				editor->gotoLine(std::max(0, root.definitionLine));
		}
	}
	updateTitle();
	refreshIssues();

	QString notice = QStringLiteral("项目 %1：%2 个文件，%3 个模块，%4 个实例")
		.arg(m_project.config.name).arg(m_project.files.size())
		.arg(m_projectIndex.moduleCount()).arg(m_projectIndex.instanceCount());
	if (m_projectIndex.includedFileCount() > 0)
		notice += QStringLiteral("，include %1").arg(m_projectIndex.includedFileCount());
	if (m_projectIndex.unresolvedCount() > 0)
		notice += QStringLiteral("，未解析 %1").arg(m_projectIndex.unresolvedCount());
	if (!m_projectIndex.warnings().isEmpty())
		notice += QStringLiteral("，警告 %1").arg(m_projectIndex.warnings().size());
	if (!m_project.uvmFiles.isEmpty())
		notice += QStringLiteral("；UVM 源码 %1 个文件").arg(m_project.uvmFiles.size());
	if (m_uvmIndex.hasHierarchy()) {
		notice += QStringLiteral("；UVM：%1 个组件类，%2 个层次节点")
			.arg(m_uvmIndex.componentClassCount()).arg(m_uvmIndex.instanceCount());
	} else if (uvmDeferred) {
		notice += QStringLiteral("；UVM 索引后台解析中");
	}
	{
		const QString suffix = QFileInfo(m_project.config.filePath).suffix().toLower();
		if (suffix == QLatin1String("f") || suffix == QLatin1String("lst"))
			notice += QStringLiteral("；当前为文件列表临时项目，点状态栏「保存为项目…」生成配置文件");
	}
	onNotice(notice);

	if (uvmDeferred) {
		onNotice(QStringLiteral("项目层次已就绪：%1 s（UVM 索引后台解析中…）")
			.arg(indexMs / 1000.0, 0, 'f', 1));
		const int generation = m_uvmBuildGeneration;
		const bool evaluate = m_settings.conditionalCompilation;
		const QElapsedTimer timerSnapshot = parseTimer;
		const qint64 cpuStart = parseCpuStart;
		const int fileCount = index.parsedFileCount();
		// 后台 UVM 解析可能比窗口活得久：事件投到 qApp（生命周期覆盖窗口），
		// 回调里再用 QPointer 检查窗口是否已销毁，避免向已析构的 MainWindow 排队。
		QPointer<MainWindow> self(this);
		QThread *thread = QThread::create([self, generation, uvmProject, evaluate,
			parseThreads, cpuStart, timerSnapshot, indexMs, fileCount,
			shadows = std::move(fileShadows), reuseShadows, macroSource = index]() mutable {
			uvm::UvmIndex built;
			built.build(uvmProject, evaluate, {}, parseThreads,
				reuseShadows ? &shadows : nullptr, &macroSource);
			releaseShadowCache(&shadows);
			const qint64 uvmMs = timerSnapshot.elapsed() - indexMs;
			const qint64 cpuEnd = processCpuMicros();
			QObject *context = qApp;
			if (!context)
				return;
			QMetaObject::invokeMethod(context, [self, generation, built = std::move(built),
				uvmMs, cpuEnd, cpuStart, timerSnapshot, indexMs, fileCount]() mutable {
				if (!self || generation != self->m_uvmBuildGeneration)
					return; // 项目已切换/关闭：丢弃过期结果
				self->m_uvmIndex = std::move(built);
				self->m_projectIssuesDirty = true;
				if (self->m_uvmPanel)
					self->m_uvmPanel->setIndex(self->m_uvmIndex);
				if (self->m_uvmIndex.hasHierarchy()) {
					self->m_uvmDock->show();
					if (self->m_projectIndex.roots().isEmpty())
						self->m_uvmDock->raise();
				}
				self->onNotice(parseCostSummary(timerSnapshot.elapsed(), indexMs, uvmMs,
					cpuEnd - cpuStart, fileCount));
				self->scheduleIssuesRefresh();
			}, Qt::QueuedConnection);
		});
		connect(thread, &QThread::finished, thread, &QObject::deleteLater);
		thread->start();
	} else {
		onNotice(parseCostSummary(parseTimer.elapsed(), indexMs, uvmMs,
			processCpuMicros() - parseCpuStart, index.parsedFileCount()));
	}

	if (qEnvironmentVariableIsSet("SVEDIT_PROJECT_DIAG")) {
		fprintf(stderr, "PROJECT name=%s files=%d missing=%d parsed=%d modules=%d roots=%d instances=%d unresolved=%d duplicates=%d warnings=%d\n",
			qUtf8Printable(m_project.config.name), m_project.files.size(),
			m_project.missingFiles.size(), m_projectIndex.parsedFileCount(),
			m_projectIndex.moduleCount(), m_projectIndex.roots().size(),
			m_projectIndex.instanceCount(), m_projectIndex.unresolvedCount(),
			m_projectIndex.duplicateCount(), m_projectIndex.warnings().size());
		for (const project::HierarchyNode &root : m_projectIndex.roots()) {
			fprintf(stderr, "PROJECT_ROOT %s def=%s:%d children=%d\n",
				qUtf8Printable(root.moduleName), qUtf8Printable(root.definitionFile),
				root.definitionLine + 1, root.children.size());
		}
		fprintf(stderr, "UVM classes=%d components=%d tests=%d nodes=%d unresolved=%d warnings=%d\n",
			m_uvmIndex.classCount(), m_uvmIndex.componentClassCount(),
			m_uvmIndex.testClassCount(), m_uvmIndex.instanceCount(),
			m_uvmIndex.unresolvedCount(), m_uvmIndex.warnings().size());
		for (const uvm::Node &root : m_uvmIndex.roots()) {
			fprintf(stderr, "UVM_ROOT %s class=%s def=%s:%d children=%d\n",
				qUtf8Printable(root.instanceName), qUtf8Printable(root.className),
				qUtf8Printable(root.definitionFile), root.definitionLine + 1,
				root.children.size());
		}
		fflush(stderr);
	}
	return true;
}

void MainWindow::offerStartupChooser() {
	const SessionState session = m_session.load();
	int sessionFiles = 0;
	for (const SessionDocument &entry : session.documents) {
		if (!entry.filePath.isEmpty() && QFile::exists(entry.filePath))
			++sessionFiles;
	}
	const QVector<ProjectHistoryEntry> projects = project::sanitizeRecentProjects(
		m_settings.recentProjects, 50);
	const QVector<RecentFileEntry> files = recent_files::existingRecentFiles(
		m_settings.recentFiles, recent_files::kRecentFileLimit);

	StartupDialog dialog(projects, files, sessionFiles,
		m_settings.projectRestoreFileLimit, this);
	dialog.exec();
	const int restoreLimit = dialog.projectRestoreFileLimit();
	if (restoreLimit != m_settings.projectRestoreFileLimit) {
		m_settings.projectRestoreFileLimit = restoreLimit;
		saveSettings();
	}
	switch (dialog.choice()) {
	case StartupDialog::Choice::Blank:
		return;
	case StartupDialog::Choice::Project:
		if (dialog.selectedPath().isEmpty())
			openProjectDialog();
		else
			openRecentProjectWithPath(dialog.selectedPath());
		break;
	case StartupDialog::Choice::NewProject:
		newProject();
		break;
	case StartupDialog::Choice::File:
		if (dialog.selectedPath().isEmpty()) {
			openFile();
		} else if (!openPath(dialog.selectedPath())) {
			recent_files::removeRecentFile(m_settings.recentFiles, dialog.selectedPath());
			saveSettings();
		}
		break;
	case StartupDialog::Choice::ResumeSession:
		restoreSession();
		break;
	}
}

void MainWindow::recordRecentFile(const QString &path) {
	const QString canonical = project::canonicalHistoryPath(path);
	if (canonical.isEmpty() || !QFileInfo(canonical).isFile())
		return;
	recent_files::recordRecentFile(m_settings.recentFiles, canonical,
		QDateTime::currentMSecsSinceEpoch());
	if (!m_batchOpening)
		saveSettings();
	if (m_recentFilesMenu)
		m_recentFilesMenu->menuAction()->setVisible(!m_settings.recentFiles.isEmpty());
}

void MainWindow::populateRecentFilesMenu() {
	if (!m_recentFilesMenu)
		return;
	m_recentFilesMenu->clear();
	const QVector<RecentFileEntry> entries = recent_files::existingRecentFiles(
		m_settings.recentFiles, recent_files::kRecentFileLimit);
	if (entries.isEmpty()) {
		m_recentFilesMenu->menuAction()->setVisible(false);
		return;
	}
	m_recentFilesMenu->menuAction()->setVisible(true);
	for (const RecentFileEntry &entry : entries) {
		const QFileInfo info(entry.path);
		QAction *action = m_recentFilesMenu->addAction(info.fileName());
		action->setToolTip(QStringLiteral("%1\n最近打开：%2").arg(
			QDir::toNativeSeparators(entry.path),
			QDateTime::fromMSecsSinceEpoch(entry.lastOpenedMs)
				.toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
		action->setData(entry.path);
		connect(action, &QAction::triggered, this, &MainWindow::openRecentFile);
	}
}

void MainWindow::openRecentFile() {
	QAction *action = qobject_cast<QAction *>(sender());
	if (!action)
		return;
	const QString path = action->data().toString();
	if (!QFileInfo(path).isFile()) {
		recent_files::removeRecentFile(m_settings.recentFiles, path);
		saveSettings();
		if (m_recentFilesMenu)
			m_recentFilesMenu->menuAction()->setVisible(
				!recent_files::existingRecentFiles(m_settings.recentFiles,
					recent_files::kRecentFileLimit).isEmpty());
		onNotice(QStringLiteral("最近文件已不存在，已从列表移除：%1").arg(path));
		return;
	}
	openPath(path);
}

void MainWindow::noteProjectFileViewed(const QString &path) {
	if (!m_hasProject || path.isEmpty())
		return;
	const QString canonical = project::canonicalHistoryPath(path);
	if (canonical.isEmpty())
		return;
	recent_files::recordRecentFile(m_projectViewedFiles, canonical,
		QDateTime::currentMSecsSinceEpoch(), recent_files::kProjectRecentFileLimit);
}

void MainWindow::captureProjectFilesState() {
	if (!m_hasProject || m_settings.projectFile.isEmpty())
		return;
	const QString projectPath = project::canonicalHistoryPath(m_settings.projectFile);
	if (projectPath.isEmpty())
		return;
	ProjectFilesState state;
	state.projectPath = projectPath;
	state.files = recent_files::sanitizeRecentFiles(m_projectViewedFiles,
		recent_files::kProjectRecentFileLimit);
	state.savedMs = QDateTime::currentMSecsSinceEpoch();
	if (m_hierarchy) {
		state.hierarchyFocusModule = m_hierarchy->focusedModule();
		state.hierarchyFilesMode = m_hierarchy->filesMode();
	}
	if (m_issuesPanel) {
		const IssuesPanel::FilterState filter = m_issuesPanel->filterState();
		state.issueProjectScope = filter.projectScope;
		state.issueSource = filter.source;
		state.issueSeverity = filter.severity;
		state.issueGroup = filter.group;
		state.issueText = filter.text;
	}
	DocumentService *document = currentDocument();
	EditorView *editor = currentEditor();
	if (document && editor && !document->filePath().isEmpty()) {
		state.activeFile = project::canonicalHistoryPath(document->filePath());
		state.activeCaret = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
		state.activeScrollLine = static_cast<int>(editor->send(SCI_GETFIRSTVISIBLELINE));
		if (!state.activeFile.isEmpty())
			recent_files::recordRecentFile(state.files, state.activeFile, state.savedMs,
				recent_files::kProjectRecentFileLimit);
	}
	for (int i = m_settings.projectFiles.size() - 1; i >= 0; --i) {
		if (project::canonicalHistoryPath(m_settings.projectFiles.at(i).projectPath)
			== projectPath) {
			m_settings.projectFiles.removeAt(i);
		}
	}
	// 即使没有最近查看文件，只要层次面板有聚焦/视图状态也要保存。
	if (!state.files.isEmpty() || !state.activeFile.isEmpty()
		|| !state.hierarchyFocusModule.isEmpty() || state.hierarchyFilesMode
		|| !state.issueProjectScope || !state.issueSource.isEmpty()
		|| state.issueSeverity != 0 || state.issueGroup != 0
		|| !state.issueText.isEmpty()) {
		m_settings.projectFiles.prepend(state);
		constexpr int kMaxProjectFilesStates = 20;
		if (m_settings.projectFiles.size() > kMaxProjectFilesStates)
			m_settings.projectFiles.resize(kMaxProjectFilesStates);
	}
	m_projectViewedFiles.clear();
}

bool MainWindow::offerRestoreProjectFiles() {
	if (!m_hasProject || m_settings.projectFiles.isEmpty())
		return false;
	const int limit = std::clamp(m_settings.projectRestoreFileLimit, 0,
		recent_files::kProjectRecentFileLimit);
	if (limit == 0) {
		// 用户选了 0：打开项目不再询问、也不恢复文件。
		saveSettings();
		return false;
	}
	const QString projectPath = project::canonicalHistoryPath(m_settings.projectFile);
	int stateIndex = -1;
	for (int i = 0; i < m_settings.projectFiles.size(); ++i) {
		if (project::canonicalHistoryPath(m_settings.projectFiles.at(i).projectPath)
			== projectPath) {
			stateIndex = i;
			break;
		}
	}
	if (stateIndex < 0)
		return false;
	const ProjectFilesState state = m_settings.projectFiles.takeAt(stateIndex);
	const QVector<RecentFileEntry> files = recent_files::existingRecentFiles(state.files,
		limit);
	bool anyUnopened = false;
	for (const RecentFileEntry &entry : files) {
		bool opened = false;
		for (const Tab &tab : m_tabList) {
			if (tab.document && canonicalPath(tab.document->filePath())
				== canonicalPath(entry.path)) {
				opened = true;
				break;
			}
		}
		if (!opened) {
			anyUnopened = true;
			break;
		}
	}
	if (files.isEmpty() || !anyUnopened) {
		saveSettings();
		return false;
	}
	QStringList names;
	names.reserve(files.size());
	for (const RecentFileEntry &entry : files)
		names.append(QFileInfo(entry.path).fileName());
	QMessageBox box(QMessageBox::Question, QStringLiteral("打开项目"),
		QStringLiteral("上次关闭该项目时查看了以下 %1 个文件，是否现在打开？\n\n%2")
			.arg(files.size()).arg(names.join(QLatin1Char('\n'))),
		QMessageBox::NoButton, this);
	QPushButton *openButton = box.addButton(QStringLiteral("打开这些文件"),
		QMessageBox::AcceptRole);
	box.addButton(QStringLiteral("不打开"), QMessageBox::RejectRole);
	box.setDefaultButton(openButton);
	box.exec();
	if (box.clickedButton() != openButton) {
		saveSettings();
		return false;
	}
	// 恢复文件前先移除启动时的空白标签，避免多出一个 [No Name]。
	if (m_tabList.size() == 1 && currentDocument()
		&& currentDocument()->filePath().isEmpty() && !currentDocument()->isDirty()
		&& currentEditor() && currentEditor()->documentText().isEmpty()) {
		removeTabAt(0);
	}
	// 批量打开：先并行读盘/解码，再逐个套标签；标题/大纲/任务/设置落盘留到批次结束。
	QStringList paths;
	for (const RecentFileEntry &entry : files)
		paths.append(entry.path);
	const QVector<PreparedLoad> prepared = prepareLoads(paths);
	m_batchOpening = true;
	for (int i = files.size() - 1; i >= 0; --i) {
		const PreparedLoad &prep = prepared.at(i);
		if (!prep.report.ok) {
			onNotice(prep.report.error);
			continue;
		}
		openPathPrepared(canonicalPath(files.at(i).path), prep);
	}
	m_batchOpening = false;
	if (state.activeFile.isEmpty()) {
		updateTitle();
		updateStatusBar();
		refreshOutline();
		refreshTasks();
		updateSearchSelectionAvailability();
	}
	if (!state.activeFile.isEmpty()) {
		for (int i = 0; i < m_tabList.size(); ++i) {
			if (canonicalPath(m_tabList.at(i).document->filePath())
				!= canonicalPath(state.activeFile)) {
				continue;
			}
			activateTab(i);
			if (EditorView *editor = m_tabList.at(i).editor) {
				const int caret = std::clamp(state.activeCaret, 0,
					static_cast<int>(editor->send(SCI_GETTEXTLENGTH)));
				editor->send(SCI_SETSEL, static_cast<uptr_t>(caret),
					static_cast<sptr_t>(caret));
				const int firstVisible = static_cast<int>(
					editor->send(SCI_GETFIRSTVISIBLELINE, 0, 0));
				editor->send(SCI_LINESCROLL, 0, state.activeScrollLine - firstVisible);
				editor->send(SCI_SCROLLCARET, 0, 0);
			}
			break;
		}
	}
	saveSettings();
	return true;
}

void MainWindow::openProjectDialog() {
	const QString start = (!m_settings.workspaceRoot.isEmpty()
			&& QFileInfo(m_settings.workspaceRoot).isDir())
		? m_settings.workspaceRoot : QDir::homePath();
		QFileDialog dialog(this, QStringLiteral("打开项目"), start,
		QStringLiteral("SVEdit 项目 (*.svedit-project);;所有文件 (*)"));
	dialog.setFileMode(QFileDialog::ExistingFile);
	dialog.setAcceptMode(QFileDialog::AcceptOpen);
	// .svedit-project 是点文件；统一用 Qt 对话框并显式打开隐藏项，避免依赖文件管理器的“显示隐藏文件”开关。
	dialog.setOption(QFileDialog::DontUseNativeDialog, true);
	dialog.setFilter(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const QString path = dialog.selectedFiles().value(0);
	if (path.isEmpty())
		return;
	QString error;
	if (!openProject(path, &error))
		QMessageBox::warning(this, QStringLiteral("项目打开失败"), error);
}

void MainWindow::newProject() {
	const QString start = (!m_settings.workspaceRoot.isEmpty()
			&& QFileInfo(m_settings.workspaceRoot).isDir())
		? m_settings.workspaceRoot : QDir::homePath();
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("从文件列表创建项目"),
		start, QStringLiteral("文件列表 (*.f *.F *.lst);;所有文件 (*)"));
	if (path.isEmpty())
		return;
	ProjectWizard wizard(path, QFileInfo(path).absolutePath(), this);
	wizard.setInputController(&m_input);
	wizard.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	QString error;
	if (wizard.exec() != QDialog::Accepted || wizard.projectPath().isEmpty()) {
		// 向导的取消按钮语义是「仅本次临时打开」。
		if (!openFileList(path, &error))
			QMessageBox::warning(this, QStringLiteral("文件列表打开失败"), error);
		else
			onNotice(QStringLiteral("已临时打开文件列表：项目 → 保存为项目… 可生成配置文件"));
		return;
	}
	if (!openProject(wizard.projectPath(), &error))
		QMessageBox::warning(this, QStringLiteral("项目打开失败"), error);
}

void MainWindow::saveProjectAs() {
	if (!m_hasProject)
		return;
	const QString source = m_project.config.filePath;
	const QString suffix = QFileInfo(source).suffix().toLower();
	if (suffix != QLatin1String("f") && suffix != QLatin1String("lst")) {
		onNotice(QStringLiteral("当前项目不是文件列表临时项目，无需另存"));
		return;
	}
	ProjectWizard wizard(source, QFileInfo(source).absolutePath(), this);
	wizard.setInputController(&m_input);
	wizard.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	if (wizard.exec() != QDialog::Accepted || wizard.projectPath().isEmpty())
		return;
	QString error;
	if (!openProject(wizard.projectPath(), &error))
		QMessageBox::warning(this, QStringLiteral("项目打开失败"), error);
}

void MainWindow::openFileListDialog() {
	const QString start = (!m_settings.workspaceRoot.isEmpty()
			&& QFileInfo(m_settings.workspaceRoot).isDir())
		? m_settings.workspaceRoot : QDir::homePath();
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("打开文件列表"), start,
		QStringLiteral("文件列表 (*.f *.F *.lst);;所有文件 (*)"));
	if (path.isEmpty())
		return;
	QString error;
	if (!m_hasProject) {
		ProjectWizard wizard(path, QFileInfo(path).absolutePath(), this);
		wizard.setInputController(&m_input);
		wizard.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
		if (wizard.exec() == QDialog::Accepted && !wizard.projectPath().isEmpty()) {
			if (!openProject(wizard.projectPath(), &error))
				QMessageBox::warning(this, QStringLiteral("项目打开失败"), error);
			return;
		}
	}
	if (!openFileList(path, &error)) {
		QMessageBox::warning(this, QStringLiteral("文件列表打开失败"), error);
		return;
	}
	onNotice(QStringLiteral("已临时打开文件列表：项目 → 保存为项目… 可生成配置文件"));
}

void MainWindow::populateRecentProjectsMenu() {
	if (!m_recentProjectsMenu)
		return;
	m_recentProjectsMenu->clear();
	const QVector<ProjectHistoryEntry> entries = project::sanitizeRecentProjects(
		m_settings.recentProjects, 50);
	if (entries.isEmpty()) {
		m_recentProjectsMenu->menuAction()->setVisible(false);
		QAction *empty = m_recentProjectsMenu->addAction(QStringLiteral("暂无历史项目"));
		empty->setEnabled(false);
		return;
	}
	m_recentProjectsMenu->menuAction()->setVisible(true);
	const QVector<ProjectHistoryEntry> top = project::topRecentProjects(entries, 10);
	for (const ProjectHistoryEntry &entry : top) {
		QAction *action = m_recentProjectsMenu->addAction(QFileInfo(entry.path).fileName());
		action->setToolTip(QStringLiteral("%1\n最近打开：%2")
			.arg(entry.path, QDateTime::fromMSecsSinceEpoch(entry.lastOpenedMs)
				.toString(QStringLiteral("yyyy-MM-dd HH:mm"))));
		action->setData(entry.path);
		connect(action, &QAction::triggered, this, &MainWindow::openRecentProject);
	}
	if (entries.size() > top.size()) {
		m_recentProjectsMenu->addSeparator();
		QAction *all = m_recentProjectsMenu->addAction(QStringLiteral("所有项目（%1）…")
			.arg(entries.size()));
		all->setObjectName(QStringLiteral("actionAllProjects"));
		connect(all, &QAction::triggered, this, &MainWindow::showAllProjectsDialog);
	}
}

void MainWindow::showAllProjectsDialog() {
	const QVector<ProjectHistoryEntry> entries = project::sanitizeRecentProjects(
		m_settings.recentProjects, 50);
	if (entries.isEmpty()) {
		onNotice(QStringLiteral("暂无历史项目"));
		return;
	}
	ProjectHistoryDialog dialog(entries, this);
	dialog.setInputController(&m_input);
	dialog.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	if (dialog.exec() != QDialog::Accepted || dialog.selectedPath().isEmpty())
		return;
	openRecentProjectWithPath(dialog.selectedPath());
}

void MainWindow::openRecentProject() {
	QAction *action = qobject_cast<QAction *>(sender());
	if (!action)
		return;
	openRecentProjectWithPath(action->data().toString());
}

void MainWindow::openRecentProjectWithPath(const QString &rawPath) {
	const QString path = project::canonicalHistoryPath(rawPath);
	if (path.isEmpty())
		return;
	if (!QFileInfo(path).isFile()) {
		project::removeRecentProject(m_settings.recentProjects, path);
		saveSettings();
		onNotice(QStringLiteral("历史项目已不存在，已从列表移除：%1").arg(path));
		return;
	}
	QString error;
	const bool ok = path.endsWith(QLatin1String(".svedit-project"), Qt::CaseInsensitive)
		? openProject(path, &error) : openFileList(path, &error);
	if (!ok) {
		onNotice(QStringLiteral("打开历史项目失败：%1").arg(error.isEmpty() ? path : error));
		QMessageBox::warning(this, QStringLiteral("打开项目失败"), error.isEmpty() ? path : error);
	}
}

void MainWindow::addProjectLineReferenceMenu(QMenu *menu, const QString &filePath,
	const QString &lineText, int cursorColumn) {
	if (!menu || filePath.isEmpty())
		return;
	const QString lowered = filePath.toLower();
	const bool fileListFile = lowered.endsWith(QLatin1String(".f"))
		|| lowered.endsWith(QLatin1String(".lst"));
	const bool projectFile = lowered.endsWith(QLatin1String(".svedit-project"));
	project::LineReference reference;
	if (fileListFile || projectFile) {
		QString baseDir = QFileInfo(filePath).absolutePath();
		if (fileListFile && m_hasProject && !m_project.config.baseDir.isEmpty()) {
			const QString canonical = canonicalPath(filePath);
			for (const QString &list : m_project.config.filelists) {
				if (canonicalPath(list) != canonical)
					continue;
				if (!m_project.config.filelistRelativeToFile)
					baseDir = m_project.config.baseDir;
				break;
			}
		}
		reference = project::referenceAtLine(filePath, lineText, cursorColumn, baseDir,
			m_hasProject ? &m_project.config : nullptr);
	} else {
		const QMap<QString, QString> suffixes = m_settings.languageSuffixes.isEmpty()
			? lang::defaultSuffixMap() : m_settings.languageSuffixes;
		if (!lang::isHdl(lang::detectLanguageKey(filePath, suffixes)))
			return;
		hdl::PreprocessOptions options;
		options.evaluate = false;
		const hdl::PreprocessResult parsed = hdl::preprocess(lineText, options);
		if (parsed.includes.isEmpty())
			return;
		const hdl::IncludeDirective &include = parsed.includes.first();
		const QStringList includeDirs = m_hasProject ? m_project.includeDirs : QStringList();
		reference.path = hdl::resolveIncludePath(include, filePath, includeDirs);
		reference.exists = !reference.path.isEmpty();
		if (!reference.exists) {
			const QString baseDir = include.angled && !includeDirs.isEmpty()
				? includeDirs.first() : QFileInfo(filePath).absolutePath();
			reference.path = QDir::cleanPath(QDir(baseDir).absoluteFilePath(include.path));
		}
	}
	if (reference.path.isEmpty())
		return;

	const QString fileName = QFileInfo(reference.path).fileName();
	QString displayName = fileName.isEmpty() ? reference.path : fileName;
	displayName.replace(QLatin1Char('&'), QStringLiteral("&&"));
	QAction *before = menu->actions().isEmpty() ? nullptr : menu->actions().first();
	if (reference.exists && !reference.isDirectory) {
		QAction *open = new QAction(QStringLiteral("打开引用：%1").arg(displayName), menu);
		open->setToolTip(reference.path);
		menu->insertAction(before, open);
		connect(open, &QAction::triggered, this, [this, path = reference.path] {
			if (!openPath(path))
				onNotice(QStringLiteral("无法打开文件：%1").arg(path));
		});
	} else if (reference.exists && reference.isDirectory) {
		QAction *openDir = new QAction(QStringLiteral("打开引用目录：%1").arg(displayName), menu);
		openDir->setToolTip(reference.path);
		menu->insertAction(before, openDir);
		connect(openDir, &QAction::triggered, this,
			[this, path = reference.path] { openPathOrWorkspace(path); });
	} else {
		QString missingText = QStringLiteral("引用的文件不存在：%1").arg(displayName);
		if (!reference.unresolvedVariables.isEmpty())
			missingText += QStringLiteral("（环境变量未定义：%1）")
				.arg(reference.unresolvedVariables.join(QStringLiteral(", ")));
		QAction *missing = new QAction(missingText, menu);
		missing->setEnabled(false);
		missing->setToolTip(reference.path);
		menu->insertAction(before, missing);
	}
	if (reference.isProject) {
		QAction *openProjectAction = new QAction(QStringLiteral("作为项目打开"), menu);
		menu->insertAction(before, openProjectAction);
		connect(openProjectAction, &QAction::triggered, this, [this, path = reference.path] {
			QString error;
			if (!openProject(path, &error))
				QMessageBox::warning(this, QStringLiteral("项目打开失败"), error);
		});
	}
	QAction *copy = new QAction(QStringLiteral("复制引用路径"), menu);
	copy->setToolTip(reference.path);
	menu->insertAction(before, copy);
	connect(copy, &QAction::triggered, this, [this, path = reference.path] {
		QApplication::clipboard()->setText(path);
		onNotice(QStringLiteral("已复制路径：%1").arg(path));
	});
	if (before)
		menu->insertSeparator(before);
}

void MainWindow::recordProjectHistory(const QString &rawPath, const QString &kind) {
	const QString path = project::canonicalHistoryPath(rawPath);
	if (path.isEmpty())
		return;
	const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
	project::recordRecentProject(m_settings.recentProjects, path,
		kind.isEmpty() ? project::historyKindForPath(path) : kind, nowMs);
	if (m_recentProjectsMenu)
		m_recentProjectsMenu->menuAction()->setVisible(true);
	saveSettings();
}

void MainWindow::refreshProject() {
	if (!m_hasProject)
		return;
	QString error;
	project::ResolvedProject reloaded;
	if (m_project.config.filePath.endsWith(QLatin1String(".svedit-project"), Qt::CaseInsensitive))
		reloaded = project::loadProject(m_project.config.filePath, &error,
			m_settings.fileListConditionals);
	else
		reloaded = project::loadFileListProject(m_project.config.filePath,
			m_project.config.baseDir, &error, m_settings.fileListConditionals);
	if (!error.isEmpty()) {
		onNotice(QStringLiteral("刷新项目失败：%1").arg(error));
		return;
	}
	if (!applyProject(reloaded, &error))
		onNotice(QStringLiteral("刷新项目失败：%1").arg(error));
}

void MainWindow::rebuildProjectAnalysis() {
	if (!m_hasProject)
		return;
	clearAnalysisCache();
	m_analysisIndexStaleFiles.clear();
	++m_uvmBuildGeneration; // 重新分析会同步重建 UVM 索引，丢弃尚未完成的旧后台结果
	const bool reuseShadows = m_settings.reusePreprocessShadow;
	QHash<QString, QString> fileShadows;
	const int parseThreads = m_settings.fastProjectAnalysis
		? std::clamp(QThread::idealThreadCount(), 1, 16) : 1;
	QElapsedTimer parseTimer;
	parseTimer.start();
	const qint64 parseCpuStart = processCpuMicros();
	QApplication::setOverrideCursor(Qt::WaitCursor);
	ProjectProgressReporter progress(this, QStringLiteral("重新分析项目"));
	project::ProjectIndex index;
	if (!index.build(m_project, m_settings.conditionalCompilation,
		progress.callback(), parseThreads, reuseShadows ? &fileShadows : nullptr)) {
		QApplication::restoreOverrideCursor();
		progress.finish();
		onNotice(QStringLiteral("已取消项目重新分析"));
		return;
	}
	const qint64 indexMs = parseTimer.elapsed();
	project::ResolvedProject uvmProject = m_project;
	for (const QString &indexed : index.indexedFiles()) {
		if (!uvmProject.files.contains(indexed))
			uvmProject.files.append(indexed);
	}
	uvm::UvmIndex uvmIndex;
	if (!uvmIndex.build(uvmProject, m_settings.conditionalCompilation,
		progress.callback(), parseThreads, reuseShadows ? &fileShadows : nullptr, &index)) {
		QApplication::restoreOverrideCursor();
		progress.finish();
		onNotice(QStringLiteral("已取消项目重新分析"));
		return;
	}
	releaseShadowCache(&fileShadows);
	progress.finish();
	QApplication::restoreOverrideCursor();
	m_projectIndex = index;
	updateFlowProject();
	m_uvmIndex = uvmIndex;
	m_projectIssuesDirty = true;
	for (const Tab &tab : m_tabList) {
		if (!tab.editor)
			continue;
		tab.editor->refreshPortHighlight();
		tab.editor->setProjectEnvironmentNames(m_project.config.env.keys());
		tab.editor->setEmacsEnvironment(
			project::resolvedProjectEnvironment(m_project.config));
		tab.editor->setFileListContext(m_project.config, m_settings.fileListConditionals,
			m_settings.dimInactiveBranches);
		tab.editor->setAutoProjectContext({hdl::projectMacros(m_project.defines),
			m_project.includeDirs});
	}
	if (m_hierarchy)
		m_hierarchy->setProject(m_project, m_projectIndex);
	if (m_uvmPanel)
		m_uvmPanel->setIndex(m_uvmIndex);
	refreshOutline();
	onNotice(QStringLiteral("条件编译设置已应用到模块层次与 UVM 索引"));
	onNotice(parseCostSummary(parseTimer.elapsed(), indexMs,
		parseTimer.elapsed() - indexMs, processCpuMicros() - parseCpuStart,
		index.parsedFileCount()));
}

void MainWindow::closeProject() {
	closeProjectInternal(true, true);
}

void MainWindow::closeProjectInternal(bool captureState, bool notify) {
	m_driverSteps.clear();
	m_driverLabels.clear();
	m_pathBar->setDriverSteps({}, -1);
	if (!m_hasProject)
		return;
	clearAnalysisCache();
	m_analysisIndexStaleFiles.clear();
	if (captureState)
		captureProjectFilesState();
	if (m_lintRunner && m_lintRunner->running())
		m_lintRunner->cancel();
	m_lintIssues.clear();
	m_hasProject = false;
	updateFlowProject();
	m_actDoubleClickDrive->setChecked(false);
	m_actDoubleClickDrive->setEnabled(false);
	m_waveFiles->scan({});
	m_waveDock->hide();
	if (m_issuesPanel)
		m_issuesPanel->setProjectAvailable(false);
	if (m_fileTree)
		m_fileTree->setProjectAvailable(false);
	m_project = project::ResolvedProject();
	m_projectIndex.clear();
	m_projectIssuesDirty = true;
	m_uvmIndex.clear();
	if (m_actSaveProjectAs)
		m_actSaveProjectAs->setEnabled(false);
	if (m_saveProjectHint)
		m_saveProjectHint->hide();
	++m_uvmBuildGeneration; // 丢弃仍在后台跑的 UVM 索引
	for (const Tab &tab : m_tabList) {
		if (!tab.editor)
			continue;
		tab.editor->refreshPortHighlight();
		tab.editor->setProjectEnvironmentNames(m_project.config.env.keys());
		tab.editor->setEmacsEnvironment(
			project::resolvedProjectEnvironment(m_project.config));
		tab.editor->setFileListContext(m_project.config, m_settings.fileListConditionals,
			m_settings.dimInactiveBranches);
		tab.editor->setAutoProjectContext({hdl::projectMacros(m_project.defines),
			m_project.includeDirs});
	}
	m_hierarchyChoiceKeys.clear();
	m_pathCandidates.clear();
	m_pathNodes.clear();
	m_pathActiveIndex = -1;
	m_pathLocked = false;
	m_hierarchy->clear();
	m_uvmPanel->clear();
	updateSearchProjectContext();
	if (m_tasksPanel)
		m_tasksPanel->setProjectAvailable(false);
	m_projectTaskCache.clear();
	m_projectTasksReady = false;
	refreshTasks(false);
	m_hierarchyDock->hide();
	m_uvmDock->hide();
	m_actRefreshProject->setEnabled(false);
	m_actOpenUvm->setEnabled(false);
	m_actEditProject->setEnabled(false);
	m_actCloseProject->setEnabled(false);
	m_settings.projectFile.clear();
	saveSettings();
	updateTitle();
	refreshIssues();
	if (notify)
		onNotice(QStringLiteral("已关闭项目"));
}

void MainWindow::jumpToLocation(const QString &path, int line) {
	if (path.isEmpty())
		return;
	if (!QFileInfo(path).isFile()) {
		onNotice(QStringLiteral("文件不存在：%1").arg(path));
		return;
	}
	navigateTo(path, line, 0, true);
}

void MainWindow::jumpToUvmMethod(const uvm::MethodRef &method) {
	if (method.file.isEmpty() || method.line < 0) {
		onNotice(QStringLiteral("%1::%2 没有可跳转的源码位置")
			.arg(method.className, method.methodName));
		return;
	}
	jumpToLocation(method.file, method.line);
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	editor->selectRange(method.line, std::max(0, method.column),
		method.methodName.toUtf8().size());
	editor->centerLine(method.line);
	editor->setFocus();
	onNotice(QStringLiteral("已定位到 %1::%2（%3:%4%5）")
		.arg(method.className, method.methodName,
			QFileInfo(method.file).fileName())
		.arg(method.line + 1)
		.arg(method.library ? QStringLiteral(" · UVM 库") : QString()));
}

void MainWindow::addUvmMethodOverrideMenu(QMenu *menu, EditorView *editor,
	const QString &symbol, int position) {
	if (!menu || !editor || symbol.isEmpty() || position < 0
		|| m_uvmIndex.classCount() == 0)
		return;
	const int line = editor->lineAtPosition(position);
	const QString className = classContextAt(
		analysisTextForFile(editor->documentText(), editor->filePath()), line);
	if (className.isEmpty())
		return;
	const uvm::UvmClass *cls = m_uvmIndex.findClass(className, editor->filePath());
	if (!cls)
		return;
	const uvm::Method *method = m_uvmIndex.methodAtLine(*cls, line);
	if (!method || method->name != symbol)
		return;

	const QVector<uvm::MethodRef> bases = m_uvmIndex.overriddenMethods(*cls, symbol);
	const QVector<uvm::MethodRef> derived = m_uvmIndex.overridingMethods(*cls, symbol);
	if (bases.isEmpty() && derived.isEmpty())
		return;

	const auto labelFor = [](const uvm::MethodRef &ref) {
		return QStringLiteral("%1::%2").arg(ref.className, ref.methodName);
	};
	const auto whereFor = [](const uvm::MethodRef &ref) {
		return QStringLiteral("%1:%2").arg(QFileInfo(ref.file).fileName())
			.arg(ref.line + 1);
	};
	const auto tooltipFor = [&](const uvm::MethodRef &ref) {
		return QStringLiteral("%1\n%2:%3\n%4%5")
			.arg(labelFor(ref), ref.file).arg(ref.line + 1).arg(
				ref.kind.isEmpty() ? QString() : ref.kind + QStringLiteral(" · "),
				ref.library ? QStringLiteral("UVM 库") : QStringLiteral("项目源码"))
			+ QStringLiteral("\n按方法名匹配，不比较参数列表。");
	};
	const auto addJump = [this](QMenu *target, const uvm::MethodRef &ref,
		const QString &text, const QString &tooltip) {
		QAction *action = target->addAction(text);
		action->setToolTip(tooltip);
		connect(action, &QAction::triggered, this, [this, ref] { jumpToUvmMethod(ref); });
	};

	if (bases.size() == 1) {
		const uvm::MethodRef &ref = bases.first();
		addJump(menu, ref,
			QStringLiteral("跳转到父类方法 %1").arg(labelFor(ref)),
			tooltipFor(ref));
	} else if (!bases.isEmpty()) {
		QMenu *baseMenu = menu->addMenu(
			QStringLiteral("跳转到父类方法 (%1)").arg(bases.size()));
		for (const uvm::MethodRef &ref : bases) {
			addJump(baseMenu, ref,
				QStringLiteral("%1  %2").arg(labelFor(ref), whereFor(ref)),
				tooltipFor(ref));
		}
	}
	if (!derived.isEmpty()) {
		QMenu *derivedMenu = menu->addMenu(
			QStringLiteral("重写此方法的子类 (%1)").arg(derived.size()));
		for (const uvm::MethodRef &ref : derived) {
			addJump(derivedMenu, ref,
				QStringLiteral("%1  %2").arg(labelFor(ref), whereFor(ref)),
				tooltipFor(ref));
		}
	}
}

void MainWindow::openUvmFieldEditorForCurrentClass() {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	const QString className = classContextAt(
		analysisTextForFile(editor->documentText(), editor->filePath()), editor->currentLine());
	if (className.isEmpty()) {
		onNotice(QStringLiteral("光标不在 class 内"));
		return;
	}
	openUvmFieldEditor(editor, className);
}

void MainWindow::openUvmFieldEditor(EditorView *editor, const QString &className) {
	if (!editor || className.isEmpty())
		return;
	const QString before = editor->documentText();
	// 字段发现用与大纲/悬停相同的预处理影子（未生效分支不算字段），写回仍基于原始缓冲区。
	uvm::UvmFieldEditorDialog dialog(before,
		analysisTextForFile(before, editor->filePath()), className,
		m_settings.indentWidth, m_settings.useTabs, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const QString updated = dialog.updatedText();
	if (updated.isEmpty() || updated == before) {
		onNotice(QStringLiteral("UVM 字段没有变化"));
		return;
	}
	editor->replaceDocumentTextWithUndo(updated);
	if (editor->documentText() == before) {
		onNotice(QStringLiteral("UVM 字段未写入（文件仍只读或编辑被取消）"));
		return;
	}
	onNotice(QStringLiteral("UVM 字段已更新（可撤销）"));
}

bool MainWindow::navigateTo(const QString &file, int line, int column, bool recordHistory) {
	if (recordHistory && !m_historyNavigating)
		recordCurrentLocation();

	const bool previousProgrammatic = m_programmaticOpen;
	m_programmaticOpen = true;
	if (!file.isEmpty()) {
		const QString target = canonicalPath(file);
		const QString current = currentDocument()
			? canonicalPath(currentDocument()->filePath()) : QString();
		if (target != current && !openPath(target)) {
			m_programmaticOpen = previousProgrammatic;
			return false;
		}
	}
	EditorView *editor = currentEditor();
	if (editor) {
		editor->setCaretPosition(std::max(0, line), std::max(0, column));
		editor->centerLine(std::max(0, line));
		editor->setFocus();
		m_lastNavigationPoint = navigationPointFor(editor);
	}
	m_programmaticOpen = previousProgrammatic;
	if (recordHistory && !m_historyNavigating)
		recordCurrentLocation();
	return editor != nullptr;
}

NavigationPoint MainWindow::navigationPointFor(EditorView *editor) const {
	NavigationPoint point;
	if (!editor)
		return point;
	const int index = indexOfEditor(editor);
	if (index < 0 || index >= m_tabList.size())
		return point;
	const QString file = m_tabList.at(index).document->filePath();
	if (file.isEmpty())
		return point;
	point.file = QFileInfo(file).absoluteFilePath();
	point.line = editor->currentLine();
	point.column = editor->currentColumn();
	return point;
}

NavigationPoint MainWindow::currentNavigationPoint() {
	return navigationPointFor(currentEditor());
}

void MainWindow::recordCurrentLocation() {
	if (m_historyNavigating)
		return;
	const NavigationPoint point = currentNavigationPoint();
	if (!point.isValid())
		return;
	m_history.record(point);
	m_lastNavigationPoint = point;
	updateHistoryActions();
}

void MainWindow::updateHistoryActions() {
	if (!m_actHistoryBack || !m_actHistoryForward)
		return;
	m_actHistoryBack->setEnabled(m_history.canGoBack());
	m_actHistoryForward->setEnabled(m_history.canGoForward());
	m_actHistoryBack->setToolTip(QStringLiteral(
		"回到上一个编辑或查看位置（当前 %1 条历史，最多 %2 条）。快捷键 Alt+Left")
		.arg(m_history.size()).arg(m_history.maxEntries()));
	m_actHistoryForward->setToolTip(QStringLiteral(
		"前进到下一个编辑或查看位置（当前 %1 条历史，最多 %2 条）。快捷键 Alt+Right")
		.arg(m_history.size()).arg(m_history.maxEntries()));
}

void MainWindow::goBackInHistory() {
	if (!m_history.canGoBack()) {
		onNotice(QStringLiteral("已经是最早的编辑/查看位置"));
		return;
	}
	const NavigationPoint point = m_history.back();
	m_historyNavigating = true;
	navigateTo(point.file, point.line, point.column, false);
	m_historyNavigating = false;
	m_lastNavigationPoint = point;
	updateHistoryActions();
	onNotice(QStringLiteral("已回到 %1:%2")
		.arg(QFileInfo(point.file).fileName()).arg(point.line + 1));
}

void MainWindow::goForwardInHistory() {
	if (!m_history.canGoForward()) {
		onNotice(QStringLiteral("已经是最新的编辑/查看位置"));
		return;
	}
	const NavigationPoint point = m_history.forward();
	m_historyNavigating = true;
	navigateTo(point.file, point.line, point.column, false);
	m_historyNavigating = false;
	m_lastNavigationPoint = point;
	updateHistoryActions();
	onNotice(QStringLiteral("已前进到 %1:%2")
		.arg(QFileInfo(point.file).fileName()).arg(point.line + 1));
}

void MainWindow::requestDefinition() {
	const QWidget *focus = QApplication::focusWidget();
	if (m_fileTree && focus && (focus == m_fileTree || m_fileTree->isAncestorOf(focus))) {
		// 文件树：F3 打开光标所在行对应的文件。
		m_fileTree->activateCurrent();
		return;
	}
	if (m_outline && focus && (focus == m_outline || m_outline->isAncestorOf(focus))) {
		m_outline->activateCurrent();
		return;
	}
	if (m_uvmPanel && focus && (focus == m_uvmPanel || m_uvmPanel->isAncestorOf(focus))) {
		m_uvmPanel->activateCurrent();
		return;
	}
	if (m_hierarchy && focus && (focus == m_hierarchy || m_hierarchy->isAncestorOf(focus))) {
		m_hierarchy->activateCurrent();
		return;
	}
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	editor->setFocus();
	editor->requestDefinitionAtCaret();
}

void MainWindow::requestCompletion() {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	if (!lang::isHdl(editor->languageKey())) {
		onNotice(QStringLiteral("代码补全目前只支持 Verilog/SystemVerilog/UVM"));
		return;
	}
	editor->setFocus();
	const bool systemVerilog = editor->languageKey() != QLatin1String("verilog");
	const QString text = editor->documentText();
	const int line = editor->currentLine();
	const QStringList lines = text.split(QLatin1Char('\n'));
	const QString lineText = lines.value(line);
	const QByteArray lineBytes = lineText.toUtf8();
	const int caretColumn = std::clamp(editor->currentColumn(), 0,
		static_cast<int>(lineBytes.size()));
	const QString beforeCaret = QString::fromUtf8(lineBytes.constData(), caretColumn);
	int prefixChar = beforeCaret.size();
	while (prefixChar > 0) {
		const QChar ch = beforeCaret.at(prefixChar - 1);
		if (!(ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$')))
			break;
		--prefixChar;
	}
	const int prefixStartByte = beforeCaret.left(prefixChar).toUtf8().size();
	QString beforePrefix = beforeCaret.left(prefixChar);
	while (beforePrefix.endsWith(QLatin1Char(' ')) || beforePrefix.endsWith(QLatin1Char('\t')))
		beforePrefix.chop(1);
	const QString prefix = beforeCaret.mid(prefixChar);
	const bool autoPrefix = !prefix.isEmpty()
		&& (prefix.startsWith(QStringLiteral("AUTO"), Qt::CaseInsensitive)
			|| QStringLiteral("AUTO").startsWith(prefix, Qt::CaseInsensitive));
	if (beforePrefix.endsWith(QLatin1String("/*")) && autoPrefix) {
		// `/*AUTO` 不是普通标识符补全：只列 verilog-mode 指令，避免混入信号/端口候选。
		editor->startCompletion(hdl::autoCommentCandidates());
		return;
	}
	const uvm::ReceiverExpression receiver = uvm::receiverBefore(lineText, prefixStartByte);

	const QString file = currentDocument() ? currentDocument()->filePath() : QString();
	// 语义分析按项目影子；当前行的字面量与光标列仍用原文（行号一致）。
	const QString analyzed = analysisText(text);
	const QString className = classContextAt(analyzed, line);
	const uvm::UvmClass *current = m_uvmIndex.findClass(className, file);

	QVector<hdl::CompletionEntry> entries;
	QSet<QString> seen;
	const auto addUvm = [&](const QString &name, const QString &kind, const QString &detail) {
		if (name.isEmpty() || seen.contains(name))
			return;
		seen.insert(name);
		entries.append({name, detail, kind});
	};
	if (receiver.found) {
		const uvm::ReceiverResolution resolved = uvm::resolveReceiver(m_uvmIndex, text, line,
			current, file, receiver);
		if (resolved.type) {
			for (const uvm::UvmClass *owner : m_uvmIndex.classChain(resolved.type)) {
				for (const uvm::Method &method : owner->methods)
					addUvm(method.name, QStringLiteral("UVM 方法"),
						QStringLiteral("%1::%2 · %3").arg(owner->name, method.name, method.kind));
				for (const uvm::Member &member : owner->members)
					addUvm(member.name, QStringLiteral("UVM 成员"),
						QStringLiteral("%1::%2 · %3").arg(owner->name, member.name, member.type));
				for (const QString &generated : owner->generatedMethods)
					addUvm(generated, QStringLiteral("UVM 宏方法"),
						QStringLiteral("由 UVM 宏生成（无源码位置）"));
			}
		}
		for (const uvm::ApiEntry &api : uvm::apiFallback(resolved.typeName))
			addUvm(api.name, api.kind, api.detail);
		// 内建类型（string / 数组 / 队列 / 关联数组 / mailbox …）没有源码声明：
		// 按接收者的声明类型列出对应成员方法。类句柄仍走上面的 UVM 解析。
		if (systemVerilog) {
			hdl::ReceiverTypeInfo info = hdl::inferReceiverType(analyzed, line, receiver.expression);
			if (!info.found && !resolved.typeName.isEmpty()) {
				info.found = true;
				info.type = resolved.typeName;
			}
			if (info.found) {
				for (const hdl::CompletionEntry &entry
					: hdl::builtinMethodCandidates(info.type, info.memory)) {
					addUvm(entry.text, entry.kind, entry.detail);
				}
				// 虚拟接口句柄：类型可能是宏（virtual `BUS_if dut_if），与悬停/F3 共用
				// 同一条“类型名 → interface 单元”解析，列出端口、体内信号与例程。
				hdl::HdlUnit interfaceUnit;
				if (interfaceUnitForType(info.type, analyzed, file, &interfaceUnit, nullptr)) {
					for (const hdl::HdlPort &port : interfaceUnit.ports) {
						QStringList detail;
						if (!port.direction.isEmpty())
							detail << port.direction;
						if (!port.type.isEmpty())
							detail << port.type;
						if (!port.width.isEmpty())
							detail << port.width;
						QString text = detail.join(QLatin1Char(' '));
						if (!interfaceUnit.name.isEmpty())
							text += (text.isEmpty() ? QString() : QStringLiteral(" · "))
								+ interfaceUnit.name;
						addUvm(port.name, QStringLiteral("接口信号"), text);
					}
					for (const hdl::HdlNamed &declaration : interfaceUnit.declarations) {
						QString detail = declaration.kind;
						if (!declaration.width.isEmpty())
							detail += QLatin1Char(' ') + declaration.width;
						addUvm(declaration.name, QStringLiteral("接口信号"),
							QStringLiteral("%1 · %2").arg(detail, interfaceUnit.name));
					}
					for (const hdl::HdlRoutine &routine : interfaceUnit.routines)
						addUvm(routine.name, QStringLiteral("接口方法"),
							QStringLiteral("%1 · %2").arg(routine.signature, interfaceUnit.name));
				}
			}
		}
	} else {
		entries = hdl::completionCandidates(analyzed, line, m_projectIndex.moduleNames(),
			systemVerilog);
		for (const hdl::CompletionEntry &entry : entries)
			seen.insert(entry.text);
		if (m_uvmIndex.classCount() > 0) {
			if (current) {
				for (const uvm::UvmClass *owner : m_uvmIndex.classChain(current)) {
					for (const uvm::Method &method : owner->methods)
						addUvm(method.name, QStringLiteral("UVM 方法"),
							QStringLiteral("%1::%2 · %3").arg(owner->name, method.name, method.kind));
					for (const uvm::Member &member : owner->members)
						addUvm(member.name, QStringLiteral("UVM 成员"),
							QStringLiteral("%1::%2 · %3").arg(owner->name, member.name, member.type));
					for (const QString &generated : owner->generatedMethods)
						addUvm(generated, QStringLiteral("UVM 宏方法"),
							QStringLiteral("由 UVM 宏生成（无源码位置）"));
				}
			}
			for (const QString &name : m_uvmIndex.classNames())
				addUvm(name, QStringLiteral("UVM 类"), QStringLiteral("UVM/项目类"));
		}
		for (const QString &macro : m_projectIndex.macroNames())
			addUvm(macro, QStringLiteral("UVM 宏"), QStringLiteral("项目宏"));
		for (const QString &member : m_projectIndex.enumMembers())
			addUvm(member, QStringLiteral("枚举"), QStringLiteral("枚举元素"));
		// 代码块/模板：直接追加（触发词可能与关键字同名，靠 kind 区分，不并入 seen 去重）。
		for (const hdl::CompletionEntry &snippet
			: hdl::libraryCompletionCandidates(systemVerilog,
				m_settings.hideBuiltinTemplatesOnDuplicate))
			entries.append(snippet);
	}
	editor->startCompletion(entries);
}

void MainWindow::openModuleDiagram(const QString &moduleName, const QString &definitionFile,
	int definitionLine, const QString &contextPath, bool fromInstance) {
	openModuleDiagramInGroup(moduleName, definitionFile, definitionLine, contextPath,
		fromInstance, nullptr);
}

void MainWindow::openModuleDiagramForModule(const QString &moduleName,
	const QString &contextPath, bool fromInstance) {
	if (moduleName.isEmpty()) {
		onNotice(QStringLiteral("没有可绘制的模块"));
		return;
	}
	const QString currentFile = currentDocument() ? currentDocument()->filePath() : QString();
	QString definitionFile;
	int definitionLine = -1;
	for (const project::ProjectIndex::Definition &definition
		: m_projectIndex.definitions(moduleName)) {
		if (definition.file.isEmpty())
			continue;
		const bool sameFile = !currentFile.isEmpty()
			&& canonicalPath(definition.file) == canonicalPath(currentFile);
		if (definitionFile.isEmpty() || sameFile) {
			definitionFile = definition.file;
			definitionLine = definition.line;
			if (sameFile)
				break;
		}
	}
	if (definitionFile.isEmpty()) {
		// 当前文件尚未进索引（新建/未保存内容）时直接解析当前文本。
		EditorView *editor = currentEditor();
		if (editor) {
			const hdl::HdlDocument parsed = hdl::parseHdl(analysisText(editor->documentText()));
			for (const hdl::HdlUnit &unit : parsed.units) {
				if (unit.name != moduleName)
					continue;
				definitionFile = currentFile;
				definitionLine = unit.line;
				break;
			}
		}
	}
	if (definitionFile.isEmpty()) {
		onNotice(QStringLiteral("未找到模块定义：%1").arg(moduleName));
		return;
	}
	openModuleDiagram(moduleName, definitionFile, std::max(0, definitionLine),
		contextPath.isEmpty() ? moduleName : contextPath, fromInstance);
}

void MainWindow::drawModuleDiagramForSymbol(const QString &symbol, int position) {
	EditorView *editor = currentEditor();
	DocumentService *document = currentDocument();
	if (!editor || !document || symbol.isEmpty() || position < 0) {
		onNotice(QStringLiteral("光标处不是模块或实例名"));
		return;
	}
	const hdl::HdlDocument parsed = hdl::parseHdl(analysisText(editor->documentText()));
	const hdl::HdlUnit *unit = hdl::unitAtLine(parsed, editor->lineAtPosition(position));
	QString moduleName;
	QString contextPath;
	bool fromInstance = false;
	// 实例优先：光标处是实例名时从实例展开。
	if (unit) {
		for (const hdl::HdlInstance &instance : unit->instances) {
			if (instance.instanceName != symbol)
				continue;
			moduleName = instance.moduleName;
			contextPath = symbol;
			fromInstance = true;
			break;
		}
	}
	if (moduleName.isEmpty() && !m_projectIndex.definitions(symbol).isEmpty()) {
		moduleName = symbol;
		contextPath = symbol;
	}
	if (moduleName.isEmpty() && unit && unit->name == symbol) {
		moduleName = symbol;
		contextPath = symbol;
	}
	if (moduleName.isEmpty()) {
		onNotice(QStringLiteral("光标处不是模块或实例名"));
		return;
	}
	openModuleDiagramForModule(moduleName, contextPath, fromInstance);
}

void MainWindow::openModuleDiagramInGroup(const QString &moduleName, const QString &definitionFile,
	int definitionLine, const QString &contextPath, bool fromInstance, QTabWidget *group) {
	(void)fromInstance;
	if (moduleName.isEmpty()) {
		onNotice(QStringLiteral("没有可绘制的模块"));
		return;
	}
	const QString canonicalDef = definitionFile.isEmpty() ? QString()
		: canonicalPath(definitionFile);
	const QString key = canonicalDef + QLatin1Char('|') + moduleName;
	if (diagram::ModuleDiagramWindow *existing = m_moduleDiagrams.value(key).data()) {
		activateDiagramTab(existing);
		return;
	}
	// 模块图按项目影子文本分析：端口/实例来自索引，assign 扫描与隐式判定也要同一份文本。
	QString currentText;
	if (!definitionFile.isEmpty()) {
		if (currentEditor() && currentDocument()
			&& canonicalPath(currentDocument()->filePath()) == canonicalDef) {
			currentText = analysisTextForFile(currentEditor()->documentText(),
				currentDocument()->filePath());
		} else {
			QFile source(definitionFile);
			if (source.open(QIODevice::ReadOnly))
				currentText = analysisTextForFile(QString::fromUtf8(source.readAll()),
					definitionFile);
		}
	}
	const diagram::ModuleGraph graph = diagram::buildModuleGraph(moduleName, definitionFile,
		definitionLine, m_projectIndex, currentText);
	if (graph.topPorts.isEmpty() && graph.blocks.isEmpty() && graph.connections.isEmpty()) {
		onNotice(graph.warnings.isEmpty()
			? QStringLiteral("无法构建模块图：%1").arg(moduleName)
			: QStringLiteral("无法构建模块图：%1").arg(graph.warnings.first()));
		return;
	}
	auto *window = new diagram::ModuleDiagramWindow(graph, m_settings,
		contextPath.isEmpty() ? moduleName : contextPath);
	QTabWidget *targetGroup = group ? group : activeTabs();
	if (!targetGroup)
		targetGroup = m_tabs;
	const QPointer<QTabWidget> groupPointer = targetGroup;
	m_moduleDiagrams.insert(key, window);
	// 画布只负责回答「点的是哪个实例」；数据仍旧走项目索引 + 解析。
	connect(window, &diagram::ModuleDiagramWindow::moduleWireRequested, this,
		[this, window](int block) {
			const diagram::ModuleGraph &graph = window->moduleGraph();
			if (block < 0 || block >= graph.blocks.size())
				return;
			showWireUpForInstance(window->moduleName(),
				graph.blocks.at(block).instanceName);
		});
	connect(window, &diagram::ModuleDiagramWindow::portWireRequested, this,
		[this, window](int block, const QString &port) {
			const diagram::ModuleGraph &graph = window->moduleGraph();
			if (block < 0 || block >= graph.blocks.size())
				return;
			showWireUpForInstance(window->moduleName(),
				graph.blocks.at(block).instanceName, port);
		});
	connect(window, &diagram::ModuleDiagramWindow::locationActivated, this,
		[this](const QString &file, int line) { jumpToLocation(file, line); });
	connect(window, &diagram::ModuleDiagramWindow::moduleActivated, this,
		[this](const QString &module, const QString &file, int line) {
			// 图内右键的是实例：实例所在文件未必是模块定义所在文件。
			// 先在项目索引里按模块名解析定义；索引没有（未加载项目）时
			// 退回实例位置，同文件多模块仍可打开。
			if (!module.isEmpty() && !m_projectIndex.definitions(module).isEmpty()) {
				openModuleDiagramForModule(module, module, false);
				return;
			}
			openModuleDiagram(module, file, line, module, false);
		});
	connect(window, &diagram::ModuleDiagramWindow::layoutSettingsRequested, this,
		[this](const QString &scheme, bool titleInside, bool adaptiveHeight,
			bool remember) {
			if (remember) {
				m_settings.diagramScheme = scheme;
				m_settings.diagramTitleInside = titleInside;
				m_settings.diagramAdaptiveHeight = adaptiveHeight;
			}
			m_settings.diagramRememberOptions = remember;
			saveSettings();
		});
	connect(window, &diagram::ModuleDiagramWindow::noticeRequested,
		this, &MainWindow::onNotice);
	connect(window, &diagram::ModuleDiagramWindow::summaryChanged, this, [this, window] {
		QTabWidget *tabs = activeTabs();
		if (tabs && diagramAt(tabs, tabs->currentIndex()) == window)
			updateSyntaxHintButton();
	});
	connect(window, &diagram::ModuleDiagramWindow::colorSettingsRequested, this,
		[this](const AppSettings &settings) {
			m_settings.diagramBlockFill = settings.diagramBlockFill;
			m_settings.diagramBlockFillCustom = settings.diagramBlockFillCustom;
			m_settings.diagramInputBusColor = settings.diagramInputBusColor;
			m_settings.diagramInputLineColor = settings.diagramInputLineColor;
			m_settings.diagramOutputBusColor = settings.diagramOutputBusColor;
			m_settings.diagramOutputLineColor = settings.diagramOutputLineColor;
			saveSettings();
		});
	connect(window, &diagram::ModuleDiagramWindow::regenerateRequested, this,
		[this, key, moduleName, definitionFile, definitionLine, contextPath, groupPointer] {
			if (auto old = m_moduleDiagrams.take(key)) {
				m_pendingDiagramState.insert(key,
					{old->hiddenSignals(),
						old->shownPorts(), old->hiddenBlocks()});
				closeDiagramTab(old.data());
			}
			openModuleDiagramInGroup(moduleName, definitionFile, definitionLine, contextPath,
				false, groupPointer.data());
		});
	if (m_pendingDiagramState.contains(key)) {
		const auto state = m_pendingDiagramState.take(key);
		window->restoreSignals(state.hidden,
			state.shownPorts, state.hiddenBlocks);
	}
	addDiagramTab(window, targetGroup);
	if (!graph.warnings.isEmpty())
		onNotice(graph.warnings.first());
}

diagram::WireUpScope MainWindow::wireUpScopeFor(const QString &parentModule) {
	// 数据只用项目索引 + HDL 解析：层次树、大纲、模块图都从同一份索引来，
	// 接线不该反过来依赖某个视图窗口。当前编辑器的原文一并传进去，
	// 这样未保存的改动（比如刚加了端口还没存）也能参与判断。
	EditorView *editor = currentEditor();
	DocumentService *document = currentDocument();
	const QString currentFile = document ? document->filePath() : QString();
	const QString currentText = editor ? analysisText(editor->documentText()) : QString();
	return diagram::buildWireUpScope(parentModule, m_projectIndex, currentFile, currentText);
}

void MainWindow::showWireUpForInstance(const QString &parentModule,
	const QString &instanceName, const QString &portName) {
	const diagram::WireUpScope scope = wireUpScopeFor(parentModule);
	if (!scope.isValid()) {
		onNotice(scope.warnings.isEmpty()
			? QStringLiteral("找不到模块 %1 的定义").arg(parentModule)
			: scope.warnings.first());
		return;
	}
	const int block = scope.instanceIndex(instanceName);
	if (block < 0) {
		onNotice(QStringLiteral("%1 里找不到实例 %2").arg(parentModule, instanceName));
		return;
	}
	showWireUpDialog(scope, block, portName);
}

void MainWindow::showWireUpForModule(const QString &moduleName, const QString &portName) {
	// 模块自身的端口要在**父层**里接线：先在项目层次里找它的父实例。
	QString parentModule;
	QString parentInstance;
	std::function<bool(const QVector<project::HierarchyNode> &, const QString &)> walk =
		[&](const QVector<project::HierarchyNode> &nodes, const QString &scope) {
			for (const project::HierarchyNode &node : nodes) {
				const QString canonical = node.resolvedModule.isEmpty()
					? node.moduleName : node.resolvedModule;
				if (!node.instanceName.isEmpty() && canonical == moduleName) {
					parentModule = scope;
					parentInstance = node.instanceName;
					return true;
				}
				if (walk(node.children, node.instanceName.isEmpty()
					? scope : node.instanceName))
					return true;
			}
			return false;
		};
	// 根节点的 scope 就是它自己的模块名。
	for (const project::HierarchyNode &root : m_projectIndex.roots()) {
		if (walk(QVector<project::HierarchyNode>{root}, root.moduleName))
			break;
	}
	if (parentModule.isEmpty() || parentInstance.isEmpty()) {
		// 没有父实例：退化为在**本模块自己内部**接线（起点由对话框选）。
		const diagram::WireUpScope scope = wireUpScopeFor(moduleName);
		if (!scope.isValid()) {
			onNotice(scope.warnings.isEmpty()
				? QStringLiteral("找不到模块 %1 的定义").arg(moduleName)
				: scope.warnings.first());
			return;
		}
		onNotice(QStringLiteral("%1 在项目层次里没有父实例，改为在它自己的模块内部接线")
			.arg(moduleName));
		showWireUpDialog(scope, -1, portName);
		return;
	}
	showWireUpForInstance(parentModule, parentInstance, portName);
}

void MainWindow::showWireUpDialog(const diagram::WireUpScope &scope, int block,
	const QString &sourcePort) {
	// block < 0 是合法状态：入口定不了起点（大纲模块行、代码模块名），由对话框里选。
	if (block >= scope.instances.size())
		return;
	diagram::WireUpDialog dialog(scope, block, sourcePort, m_settings, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const QVector<diagram::WireUpRequest> requests = dialog.requests();
	if (requests.isEmpty())
		return;

	// 取原文：已打开标签用编辑器原文（不是预处理影子，偏移才对得上），否则读盘。
	QHash<QString, QString> texts;
	const auto textFor = [this, &texts](const QString &path) {
		if (texts.contains(path))
			return texts.value(path);
		QString text;
		const QString canon = canonicalPath(path);
		for (int i = 0; i < m_tabList.size(); ++i) {
			if (canonicalPath(m_tabList.at(i).document->filePath()) == canon
				&& m_tabList.at(i).editor) {
				text = m_tabList.at(i).editor->documentText();
				break;
			}
		}
		if (text.isNull()) {
			QFile file(path);
			if (file.open(QIODevice::ReadOnly))
				text = QString::fromUtf8(file.readAll());
		}
		texts.insert(path, text);
		return text;
	};

	// 定义文件与父文件路径都在建 scope 时按项目索引定了（不再从模块图窗口借）。
	// 目标可以比源深若干层：buildWireHops 会把它展开成逐层穿过的 hop 链。
	QVector<diagram::WireHop> hops;
	QStringList hopErrors;
	for (const diagram::WireUpRequest &request : requests) {
		if (request.fromBlock < 0 || request.fromBlock >= scope.instances.size())
			continue;
		QString error;
		const QVector<diagram::WireHop> chain = diagram::buildWireHops(scope,
			scope.instances.at(request.fromBlock).instanceName, request.fromPort,
			request.toPath, request.toPort, request.newPortName,
			request.newSourcePortDirection, &error);
		if (chain.isEmpty()) {
			if (!error.isEmpty())
				hopErrors.append(error);
			continue;
		}
		for (const diagram::WireHop &hop : chain) {
			hops.append(hop);
			// 每一跳的三份原文都要取：父文件、源模块定义、目标模块定义。
			for (const QString &path : {hop.parentFile, hop.fromModuleFile, hop.toModuleFile}) {
				if (!path.isEmpty())
					textFor(path);
			}
		}
	}
	if (!hopErrors.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("无法接线"),
			hopErrors.join(QLatin1Char('\n')));
		return;
	}
	if (hops.isEmpty()) {
		onNotice(QStringLiteral("没有可应用的接线"));
		return;
	}

	const diagram::WirePlan plan = diagram::buildWirePlan(hops, texts);
	if (!plan.errors.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("无法接线"),
			plan.errors.join(QLatin1Char('\n')));
		return;
	}

	// 预览并应用：逐文件列出改动，可整体取消。
	QString preview;
	for (const QString &file : plan.touchedFiles) {
		preview += QStringLiteral("%1\n").arg(QFileInfo(file).fileName());
		for (const diagram::WireEdit &edit : plan.edits) {
			if (edit.file != file)
				continue;
			QString line = edit.text;
			line.replace(QLatin1Char('\n'), QStringLiteral("⏎"));
			line = line.simplified();
			if (line.size() > 90)
				line = line.left(90) + QStringLiteral("…");
			preview += QStringLiteral("  · %1：%2\n").arg(edit.label, line);
		}
	}
	if (!plan.warnings.isEmpty())
		preview += QStringLiteral("\n注意：\n") + plan.warnings.join(QLatin1Char('\n'))
			+ QLatin1Char('\n');

	QMessageBox box(this);
	box.setWindowTitle(QStringLiteral("应用接线 · %1 处改动").arg(plan.edits.size()));
	box.setIcon(QMessageBox::Question);
	box.setText(QStringLiteral("将修改 %1 个文件：").arg(plan.touchedFiles.size()));
	box.setDetailedText(preview);
	box.setInformativeText(preview);
	QPushButton *applyButton = box.addButton(QStringLiteral("应用"),
		QMessageBox::AcceptRole);
	box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
	box.setDefaultButton(applyButton);
	box.exec();
	if (box.clickedButton() != applyButton)
		return;

	if (applyWirePlan(plan.edits)) {
		onNotice(QStringLiteral("接线完成：改了 %1 个文件 %2 处（可 Ctrl+Z 撤销）")
			.arg(plan.touchedFiles.size()).arg(plan.edits.size()));
		// 这个模块的图若正好开着，让它按新的端口/连接重画；没开就不必为它开一个。
		for (auto it = m_moduleDiagrams.begin(); it != m_moduleDiagrams.end(); ++it) {
			if (it.value() && it.value()->moduleName() == scope.parentModule)
				it.value()->requestRegenerate();
		}
	}
}

bool MainWindow::applyWirePlan(const QVector<diagram::WireEdit> &edits) {
	// 按文件分组；文件内按字符偏移降序插入，行号不漂移。
	QMap<QString, QVector<diagram::WireEdit>> byFile;
	for (const diagram::WireEdit &edit : edits)
		byFile[edit.file].append(edit);
	for (auto it = byFile.begin(); it != byFile.end(); ++it) {
		const QString path = it.key();
		if (!openPath(path)) {
			onNotice(QStringLiteral("无法打开 %1，接线未应用").arg(path));
			return false;
		}
		EditorView *editor = nullptr;
		const QString canon = canonicalPath(path);
		for (int i = 0; i < m_tabList.size(); ++i) {
			if (canonicalPath(m_tabList.at(i).document->filePath()) == canon) {
				editor = m_tabList.at(i).editor;
				break;
			}
		}
		if (!editor) {
			onNotice(QStringLiteral("找不到 %1 的编辑器").arg(path));
			return false;
		}
		// 逐个文件内一次撤销：整篇替换而不是多次插入，撤销栈只有一步。
		QString text = editor->documentText();
		const QString original = text;
		QVector<diagram::WireEdit> list = it.value();
		std::sort(list.begin(), list.end(), [](const diagram::WireEdit &a,
			const diagram::WireEdit &b) { return a.offset > b.offset; });
		for (const diagram::WireEdit &edit : list) {
			const int offset = std::clamp(edit.offset, 0, int(text.size()));
			text.insert(offset, edit.text);
		}
		if (text == original)
			continue;
		editor->replaceDocumentTextWithUndo(text);
	}
	return true;
}

void MainWindow::addSignalToModuleDiagram(const QString &symbol, int position) {
	EditorView *editor = currentEditor();
	DocumentService *document = currentDocument();
	if (!editor || !document || document->filePath().isEmpty()) {
		onNotice(QStringLiteral("请先保存当前文件，再添加信号到模块图"));
		return;
	}
	if (symbol.isEmpty() || position < 0) {
		onNotice(QStringLiteral("光标处没有可加入模块图的信号"));
		return;
	}
	const hdl::HdlDocument parsed = hdl::parseHdl(analysisText(editor->documentText()));
	const hdl::HdlUnit *unit = hdl::unitAtLine(parsed, editor->lineAtPosition(position));
	if (!unit) {
		onNotice(QStringLiteral("无法定位当前模块，未加入模块图"));
		return;
	}
	openModuleDiagram(unit->name, document->filePath(), unit->line, unit->name, false);
	const QString key = canonicalPath(document->filePath()) + QLatin1Char('|') + unit->name;
	diagram::ModuleDiagramWindow *window = m_moduleDiagrams.value(key).data();
	if (!window) {
		onNotice(QStringLiteral("模块图未能打开：%1").arg(unit->name));
		return;
	}
	QString message;
	window->addSignal(symbol, &message);
	activateDiagramTab(window);
	if (!message.isEmpty())
		onNotice(message);
}

void MainWindow::addCurrentSignalToDiagram() {
	QWidget *focus = QApplication::focusWidget();
	bool editorFocused = false;
	for (QWidget *widget = focus; widget; widget = widget->parentWidget()) {
		if (qobject_cast<EditorView *>(widget)) {
			editorFocused = true;
			break;
		}
	}
	if (!editorFocused) {
		onNotice(QStringLiteral("请先在编辑器中选中一个信号，再按 Ctrl+Shift+W"));
		return;
	}
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	int position = -1;
	const QString symbol = editor->symbolAtCaretOrSelection(&position);
	if (symbol.isEmpty() || position < 0) {
		onNotice(QStringLiteral("光标处没有可加入模块图的信号"));
		return;
	}
	addSignalToModuleDiagram(symbol, position);
}

// 同一会话的追踪是连续历史，不开启会清除同源记录的外部命令运行。
static void logTrace(const QString &message, const QString &file = {}, int line = -1) {
	QString text = message;
	if (!file.isEmpty() && line >= 0)
		text += QStringLiteral("  → %1:%2").arg(file).arg(line + 1);
	RunLog::instance().appendMeta(QStringLiteral("信号追踪"), QStringLiteral("trace"), text);
}

void MainWindow::showTraceHistory() {
	// 波形标签尚未关闭时只追加历史，不改动当前底栏、来源筛选或波形。
	for (const auto &tab : m_tabList)
		if (DocumentService::waveformPath(tab.editor->filePath()))
			return;
	showLogView();
	if (m_logPanel) m_logPanel->revealTraceHistory();
}

void MainWindow::requestSignalTrace(bool drivers) {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	editor->setFocus();
	editor->requestSignalTrace(drivers);
}

analysis::TraceResult MainWindow::traceAtCursor(bool drivers, bool *ok) {
	if (ok)
		*ok = false;
	EditorView *editor = currentEditor();
	if (!editor)
		return {};
	int position = -1;
	const QString symbol = editor->symbolAtCaretOrSelection(&position);
	if (symbol.isEmpty() || position < 0) {
		onNotice(QStringLiteral("光标处没有可追踪的标识符"));
		return {};
	}
	return traceAtPosition(symbol, position, drivers, ok);
}

analysis::TraceResult MainWindow::traceAtPosition(const QString &symbol, int position,
	bool drivers, bool *ok) {
	if (ok)
		*ok = false;
	EditorView *editor = currentEditor();
	if (!editor)
		return {};
	if (!lang::isHdl(editor->languageKey())) {
		onNotice(QStringLiteral("信号追踪目前只支持 Verilog/SystemVerilog/UVM"));
		return {};
	}
	if (symbol.isEmpty() || position < 0)
		return {};
	const QString file = currentDocument() ? currentDocument()->filePath() : QString();
	const int line = editor->lineAtPosition(position);
	const hdl::HdlDocument document = hdl::parseHdl(analysisText(editor->documentText()));
	const hdl::HdlUnit *unit = hdl::unitAtLine(document, line);
	const QVector<analysis::TraceUnit> units = traceUnits(file);
	analysis::SignalTracer tracer(units, [this](const QString &path) {
		return traceFileText(path);
	}, [this](const QString &name) {
		// 宏名例化要展开成真实模块名，否则跨模块那一跳会被当成「子模块不在索引里」。
		return m_projectIndex.resolvedModuleName(name);
	});
	if (ok)
		*ok = true;
	const auto result = tracer.trace(symbol, unit ? unit->name : QString(), file, std::max(0, line),
		drivers ? analysis::TraceMode::Drivers : analysis::TraceMode::Loads);
	if (!m_refreshingTrace) {
		const QString direction = drivers ? QStringLiteral("Driver") : QStringLiteral("Load");
		logTrace(QStringLiteral("%1 · %2 · %3 处").arg(direction, symbol).arg(result.hits.size()), file, line);
		for (const auto &hit : result.hits)
			logTrace(QStringLiteral("%1 · %2 · %3").arg(direction, symbol, hit.kind),
				hit.file.isEmpty() ? file : hit.file, hit.line);
		showTraceHistory();
	}
	return result;
}

QVector<TracePopupRow> MainWindow::buildTracePopupRows(bool drivers, const QString &symbol,
	int position, QString *title, int rowLimit, bool *truncated) {
	m_tracePopupTargets.clear();
	if (truncated)
		*truncated = false;
	bool ok = false;
	const analysis::TraceResult result = symbol.isEmpty() || position < 0
		? traceAtCursor(drivers, &ok)
		: traceAtPosition(symbol, position, drivers, &ok);
	if (!ok || result.hits.isEmpty())
		return {};
	const QVector<analysis::TraceUnit> units = traceUnits(result.file);
	analysis::SignalTracer tracer(units, [this](const QString &path) {
		return traceFileText(path);
	}, [this](const QString &name) {
		// 宏名例化要展开成真实模块名，否则跨模块那一跳会被当成「子模块不在索引里」。
		return m_projectIndex.resolvedModuleName(name);
	});
	QSet<QString> visiting;
	QSet<QString> seenLocations;
	QHash<QString, QString> groupExpansion;
	int added = 0;
	const EditorThemeColors &colors = themeById(m_settings.theme).editor;
	auto dotColor = [&colors](const QString &kind) {
		if (kind.contains(QStringLiteral("负载")))
			return colors.string;
		if (kind.contains(QStringLiteral("赋值")))
			return colors.classInstance;
		if (kind.contains(QStringLiteral("进入")))
			return colors.uvmConstant;
		return colors.uvmBaseClass;
	};
	struct Node {
		TracePopupRow row;
		QString file;
		int line = -1;
		int column = -1;
		QString symbol;
		QString crossModule; ///< 非空表示这条连接要归入目标模块分组
		QString locationKey; ///< 去重键：file|line|column|kind|signal|module
		QString dedupedKey;  ///< 子行全部被去重时，第一条被抑制行的键
		QString dedupeGroup; ///< 同模块同端口的下游组
		QString refOccurrenceKey; ///< 去重时引用哪一条同组连接的步号
		bool siblingDup = false;  ///< 子行由同组另一条连接展开
		QString retraceSignal;
		QString retraceModule;
		QString retraceFile;
		int retraceLine = -1;
		bool deduped = false;
		QVector<Node> children;
	};
	const auto nodeLess = [](const Node &a, const Node &b, const QString &currentFile) {
		const bool aCurrent = a.file == currentFile;
		const bool bCurrent = b.file == currentFile;
		if (aCurrent != bCurrent)
			return aCurrent;
		if (a.file != b.file)
			return a.file < b.file;
		if (a.line != b.line)
			return a.line < b.line;
		return a.column < b.column;
	};
	const auto sortNodes = [&nodeLess](QVector<Node> &list, const QString &currentFile) {
		std::stable_sort(list.begin(), list.end(), [&](const Node &a, const Node &b) {
			return nodeLess(a, b, currentFile);
		});
	};
	// firstSuppressed：本层直接命中里第一条因全局去重被跳过的行键（供父行加注）。
	std::function<QVector<Node>(const analysis::TraceResult &, int, QString *)> build;
	build = [&](const analysis::TraceResult &res, int depth,
		QString *firstSuppressed) -> QVector<Node> {
		QVector<analysis::TraceHit> ordered = res.hits;
		std::stable_sort(ordered.begin(), ordered.end(),
			[&res](const analysis::TraceHit &a, const analysis::TraceHit &b) {
				const QString fa = a.file.isEmpty() ? res.file : a.file;
				const QString fb = b.file.isEmpty() ? res.file : b.file;
				const bool aCurrent = fa == res.file;
				const bool bCurrent = fb == res.file;
				if (aCurrent != bCurrent)
					return aCurrent;
				if (fa != fb)
					return fa < fb;
				if (a.line != b.line)
					return a.line < b.line;
				return a.column < b.column;
			});
		// 同一文件同一行已经画了赋值目标时，右值读取只是该行的第二个视角：
		// 与路径图“按文件行合并”同口径，避免树里出现成对重复行。
		// 没有目标行的引用/条件读取仍然保留。
		QSet<QString> targetRows;
		for (const analysis::TraceHit &hit : res.hits) {
			if (!hit.locationIsRelated || hit.relatedSignal.isEmpty())
				continue;
			const QString file = hit.file.isEmpty() ? res.file : hit.file;
			targetRows.insert(file + QChar(0x1f) + QString::number(hit.line));
		}
		QVector<Node> nodes;
		for (const analysis::TraceHit &hit : ordered) {
			if (added >= rowLimit) {
				if (truncated)
					*truncated = true;
				break;
			}
			const QString file = hit.file.isEmpty() ? res.file : hit.file;
			if (hit.kind == QStringLiteral("赋值右值")
				&& targetRows.contains(file + QChar(0x1f) + QString::number(hit.line)))
				continue;
			if (hit.moduleHop && !hit.relatedSignal.isEmpty()) {
				const QString key = hit.relatedModule + QChar(0x1f) + hit.relatedSignal;
				Node node;
				node.file = hit.relatedFile.isEmpty() ? file : hit.relatedFile;
				node.line = hit.relatedLine;
				node.column = 0;
				node.symbol = hit.relatedSignal;
				if (!hit.relatedModule.isEmpty() && hit.relatedModule != res.module)
					node.crossModule = hit.relatedModule;
				node.row.where = QStringLiteral("%1:%2")
					.arg(QFileInfo(node.file).fileName()).arg(hit.relatedLine + 1);
				node.row.detail = QStringLiteral("进入 %1.%2")
					.arg(hit.relatedModule, hit.relatedSignal);
				node.row.tag = QStringLiteral("进入模块");
				node.row.dotColor = dotColor(node.row.tag);
				if (depth >= 4 || visiting.contains(key)) {
					node.row.enabled = false;
					node.row.detail = QStringLiteral("层级过深或循环连接");
				} else {
					visiting.insert(key);
					const analysis::TraceResult child = tracer.trace(hit.relatedSignal,
						hit.relatedModule, hit.relatedFile,
						std::max(0, hit.relatedLine), res.mode);
					if (child.hits.isEmpty()) {
						node.row.enabled = false;
						node.row.detail = QStringLiteral("未找到%1")
							.arg(drivers ? QStringLiteral("驱动") : QStringLiteral("负载"));
					} else {
						node.children = build(child, depth + 1, nullptr);
					}
					visiting.remove(key);
				}
				nodes.append(node);
				++added;
				continue;
			}
			const QString location = QStringLiteral("%1|%2|%3|%4|%5|%6")
				.arg(file).arg(hit.line).arg(hit.column).arg(hit.kind)
				.arg(hit.relatedSignal).arg(hit.relatedModule);
			if (seenLocations.contains(location)) {
				if (firstSuppressed && firstSuppressed->isEmpty())
					*firstSuppressed = location;
				continue;
			}
			seenLocations.insert(location);
			Node node;
			node.file = file;
			node.line = hit.line;
			node.column = hit.column;
			node.locationKey = location;
			node.symbol = hit.locationIsRelated && !hit.relatedSignal.isEmpty()
				? hit.relatedSignal : res.signal;
			node.row.where = QStringLiteral("%1:%2")
				.arg(QFileInfo(file).fileName()).arg(hit.line + 1);
			QString detail = hit.detail.simplified();
			if (detail.size() > 72)
				detail = detail.left(71) + QChar(0x2026);
			node.row.detail = detail;
			// 信号只放裸名：文件:行已经给出模块归属，加模块前缀反而拖慢扫读。
			node.row.signal = hit.relatedSignal;
			node.row.tag = hit.kind;
			node.row.dotColor = dotColor(hit.kind);
			++added;

			// 本模块赋值也是链条中间节点：驱动方向的右值来源要能继续展开，
			// 否则追踪到第一条 assign 就停住（负载方向的目标已按 locationIsRelated 展开）。
			const bool localAssignHop = hit.kind == QStringLiteral("连续赋值")
				|| hit.kind == QStringLiteral("过程赋值")
				|| hit.kind == QStringLiteral("声明初始化");
			const bool connectionHop = !hit.relatedSignal.isEmpty()
				&& (hit.locationIsRelated || localAssignHop
					|| hit.relatedModule != res.module
					|| hit.kind == QStringLiteral("实例输出连接")
					|| hit.kind == QStringLiteral("实例输入连接")
					|| hit.kind == QStringLiteral("父模块输入连接")
					|| hit.kind == QStringLiteral("父模块输出连接"));
			if (connectionHop && !hit.relatedModule.isEmpty()
				&& hit.relatedModule != res.module) {
				node.crossModule = hit.relatedModule;
			}
			if (connectionHop && depth < 4) {
				const QString childFile = hit.relatedFile.isEmpty() ? file : hit.relatedFile;
				const QString groupKey = childFile + QChar(0x1f)
					+ QString::number(std::max(0, hit.relatedLine)) + QChar(0x1f)
					+ hit.relatedModule + QChar(0x1f) + hit.relatedSignal;
				const QString preferred = m_traceExpansionPreference.value(groupKey);
				const QString expandedBy = groupExpansion.value(groupKey);
				const QString owner = preferred.isEmpty() ? expandedBy : preferred;
				if (!owner.isEmpty() && owner != node.locationKey) {
					// 同模块同端口的下游行已由同组另一条连接展开（或用户指定了那条）：
					// 这里不重复画，也不随“全部展开”展开，等用户点“切换到此处追踪”。
					node.siblingDup = true;
					node.dedupeGroup = groupKey;
					node.refOccurrenceKey = owner;
				} else {
					const QString key = hit.relatedModule + QChar(0x1f) + hit.relatedSignal;
					if (!visiting.contains(key)) {
						visiting.insert(key);
						const analysis::TraceResult child = tracer.trace(hit.relatedSignal,
							hit.relatedModule, hit.relatedFile,
							std::max(0, hit.relatedLine), res.mode);
						visiting.remove(key);
						if (child.hits.isEmpty()) {
							// 死端不再单占一行：折成父行尾注，只保留真正能继续的链路。
							node.row.detail += QStringLiteral("  （无后续）");
						} else {
							QString suppressed;
							node.children = build(child, depth + 1, &suppressed);
							if (!node.children.isEmpty()) {
								groupExpansion.insert(groupKey, node.locationKey);
							} else if (!suppressed.isEmpty()) {
								// 与别的组重复到一行都不剩：保留旧的“重新扎根”兜底。
								node.deduped = true;
								node.dedupedKey = suppressed;
								node.retraceSignal = hit.relatedSignal;
								node.retraceModule = hit.relatedModule;
								node.retraceFile = childFile;
								node.retraceLine = hit.relatedLine;
							}
						}
					}
				}
			}
			nodes.append(node);
		}

		// 跨模块条目按目标模块归组；组标题占一行，组内仍按源码顺序排列。
		QVector<Node> local;
		QMap<QString, QVector<Node>> crossGroups;
		for (const Node &node : nodes) {
			if (node.crossModule.isEmpty())
				local.append(node);
			else
				crossGroups[node.crossModule].append(node);
		}
		for (auto it = crossGroups.begin(); it != crossGroups.end(); ++it) {
			QVector<Node> children = it.value();
			sortNodes(children, res.file);
			// 只有一条时分组标题没有聚合作用，只会多一层缩进；
			// 目标模块仍可从文件名和代码片段判断，直接提升子行。
			if (children.size() == 1) {
				local.append(children.first());
				continue;
			}
			Node group;
			group.row.header = true;
			group.row.where = QStringLiteral("模块 %1").arg(it.key());
			group.row.detail = QStringLiteral("%1 处").arg(children.size());
			group.row.tag = QStringLiteral("跨模块");
			group.row.dotColor = dotColor(QStringLiteral("进入模块"));
			group.file = children.first().file;
			group.line = children.first().line;
			group.column = children.first().column;
			group.children = children;
			local.append(group);
		}
		sortNodes(local, res.file);
		return local;
	};

	const QVector<Node> roots = build(result, 0, nullptr);
	QVector<TracePopupRow> rows;
	const bool hierarchical = m_settings.traceNumbering == QLatin1String("hierarchical");
	int globalStep = 0;
	int emitted = 0;
	bool full = false;
	QVector<int> counters;
	QHash<QString, QString> keySteps;
	QVector<QPair<int, QString>> pendingDedupeRefs;
	std::function<void(const QVector<Node> &, int, int, const QString &, bool)> flatten;
	// depth 仍是树深（折叠按它判断祖先），level 是显示层级（编号按它走）：
	// 单子链路用 ↳ 平铺、不加深缩进；只有真正的分叉（≥2 个子项）才多一级。
	flatten = [&](const QVector<Node> &list, int depth, int level, const QString &prefix,
		bool chain) {
		for (int i = 0; i < list.size(); ++i) {
			if (emitted >= rowLimit) {
				full = true;
				break;
			}
			const Node &node = list.at(i);
			const bool last = i == list.size() - 1;
			TracePopupRow row = node.row;
			row.connector = prefix + (chain ? QStringLiteral("↳  ")
				: (last ? QStringLiteral("└─") : QStringLiteral("├─")));
			row.depth = depth;
			row.hasChildren = !node.children.isEmpty();
			row.stepText = TracePopup::nextStepText(hierarchical, level, &counters,
				&globalStep);
			if (!node.locationKey.isEmpty())
				keySteps.insert(node.locationKey, row.stepText);
			const int rowIndex = rows.size();
			if (node.deduped) {
				const QString sameStep = keySteps.value(node.dedupedKey);
				row.detail += sameStep.isEmpty()
					? QStringLiteral("  （同上方同名行，点击切换到此处追踪）")
					: QStringLiteral("  （同 %1，点击切换到此处追踪）").arg(sameStep);
			}
			if (node.siblingDup)
				pendingDedupeRefs.append({rowIndex, node.refOccurrenceKey});
			rows.append(row);
			++emitted;
			TracePopupTarget target{node.file, node.line, node.column, node.symbol};
			if (node.deduped) {
				target.retrace = true;
				target.traceSignal = node.retraceSignal;
				target.traceModule = node.retraceModule;
				target.traceFile = node.retraceFile;
				target.traceLine = node.retraceLine;
				target.traceDrivers = drivers;
			}
			if (node.siblingDup) {
				target.dedupeGroup = node.dedupeGroup;
				target.occurrenceKey = node.locationKey;
			}
			m_tracePopupTargets.append(target);
			if (node.children.size() == 1) {
				flatten(node.children, depth + 1, level, prefix, true);
			} else if (node.children.size() > 1) {
				flatten(node.children, depth + 1, level + 1,
					prefix + (chain ? QStringLiteral("   ")
						: (last ? QStringLiteral("   ") : QStringLiteral("│  "))),
					false);
			}
			if (full)
				break;
		}
	};
	flatten(roots, 0, 0, QString(), false);
	for (const auto &pending : pendingDedupeRefs) {
		if (pending.first < 0 || pending.first >= rows.size())
			continue;
		const QString step = keySteps.value(pending.second);
		rows[pending.first].detail += step.isEmpty()
			? QStringLiteral("  （同上方同名行，点击切换到此处追踪）")
			: QStringLiteral("  （同 %1，点击切换到此处追踪）").arg(step);
	}
	if (full || (truncated && *truncated)) {
		TracePopupRow more;
		more.stepText = QStringLiteral("＋");
		more.dotColor = colors.lineNumberFore;
		more.where = QStringLiteral("还有更多");
		more.detail = QStringLiteral("点击继续显示");
		more.tag = QStringLiteral("未显示");
		more.enabled = true;
		more.more = true;
		rows.append(more);
		m_tracePopupTargets.append(TracePopupTarget{});
	}
	if (title) {
		*title = QStringLiteral("%1 · %2")
			.arg(drivers ? QStringLiteral("驱动") : QStringLiteral("负载"),
				result.signal.isEmpty() ? symbol : result.signal);
	}
	return rows;
}

void MainWindow::populateTraceMenu(bool drivers) {
	QMenu *menu = drivers ? m_traceDriverMenu : m_traceLoadMenu;
	if (!menu)
		return;
	menu->clear();
	const QString pendingSymbol = m_pendingTraceSymbol;
	const int pendingPosition = m_pendingTracePosition;
	m_pendingTraceSymbol.clear();
	m_pendingTracePosition = -1;
	bool ok = false;
	const analysis::TraceResult result = pendingSymbol.isEmpty() || pendingPosition < 0
		? traceAtCursor(drivers, &ok)
		: traceAtPosition(pendingSymbol, pendingPosition, drivers, &ok);
	if (!ok) {
		menu->addAction(QStringLiteral("没有可追踪的信号"))->setEnabled(false);
		return;
	}
	if (result.hits.isEmpty()) {
		menu->addAction(drivers ? QStringLiteral("没有找到驱动位置")
			: QStringLiteral("没有找到负载位置"))->setEnabled(false);
		return;
	}

	// 形式端口产生的“进入模块”项不是具体位置。弹窗菜单直接按模块跳进去，
	// 继续追踪到子模块内的真实驱动/负载行，用户点到的就是可跳转的位置。
	const QVector<analysis::TraceUnit> units = traceUnits(result.file);
	analysis::SignalTracer tracer(units, [this](const QString &path) {
		return traceFileText(path);
	}, [this](const QString &name) {
		// 宏名例化要展开成真实模块名，否则跨模块那一跳会被当成「子模块不在索引里」。
		return m_projectIndex.resolvedModuleName(name);
	});
	QSet<QString> visiting;
	QSet<QString> seenLocations;
	QHash<QString, QString> groupExpansion;
	int added = 0;
	std::function<void(QMenu *, const analysis::TraceResult &, int)> appendHits;
	appendHits = [&](QMenu *target, const analysis::TraceResult &res, int depth) {
		QString section;
		for (const analysis::TraceHit &hit : res.hits) {
			if (added >= 40)
				return;
			if (hit.moduleHop && !hit.relatedSignal.isEmpty()) {
				const QString key = hit.relatedModule + QChar(0x1f) + hit.relatedSignal;
				if (depth >= 4 || visiting.contains(key)) {
					QAction *loop = target->addAction(QStringLiteral("%1 · 层级过深或循环连接")
						.arg(hit.relatedModule));
					loop->setEnabled(false);
					++added;
					continue;
				}
				visiting.insert(key);
				const analysis::TraceResult child = tracer.trace(hit.relatedSignal,
					hit.relatedModule, hit.relatedFile, std::max(0, hit.relatedLine), res.mode);
				if (child.hits.isEmpty()) {
					QAction *empty = target->addAction(QStringLiteral("%1 · %2 · 未找到%3")
						.arg(hit.relatedModule, QFileInfo(hit.relatedFile).fileName(),
							drivers ? QStringLiteral("驱动") : QStringLiteral("负载")));
					empty->setToolTip(hit.detail);
					empty->setEnabled(false);
					++added;
				} else {
					appendHits(target, child, depth + 1);
				}
				visiting.remove(key);
				continue;
			}
			const QString file = hit.file.isEmpty() ? res.file : hit.file;
			// 同一位置可能有多个可继续目标；去重键与面板保持一致，不能只看位置。
			const QString location = QStringLiteral("%1|%2|%3|%4|%5|%6")
				.arg(file).arg(hit.line).arg(hit.column).arg(hit.kind)
				.arg(hit.relatedSignal).arg(hit.relatedModule);
			if (seenLocations.contains(location))
				continue;
			seenLocations.insert(location);
			if (hit.kind != section) {
				section = hit.kind;
				target->addSection(section);
			}
			QString detail = hit.detail.simplified();
			if (detail.size() > 52)
				detail = detail.left(51) + QChar(0x2026);
			QString label = QStringLiteral("%1:%2  %3")
				.arg(QFileInfo(file).fileName()).arg(hit.line + 1).arg(detail);
			if (!res.module.isEmpty() && res.module != result.module)
				label = QStringLiteral("%1 · %2").arg(res.module, label);
			if (!hit.relatedSignal.isEmpty()) {
				const QString targetSignal = hit.relatedModule.isEmpty()
					? hit.relatedSignal
					: QStringLiteral("%1.%2").arg(hit.relatedModule, hit.relatedSignal);
				label += QStringLiteral("  → %1").arg(targetSignal);
			}
			QAction *action = target->addAction(label);
			action->setToolTip(hit.detail);
			const QString symbol = hit.locationIsRelated && !hit.relatedSignal.isEmpty()
				? hit.relatedSignal : res.signal;
			connect(action, &QAction::triggered, this, [this, hit, file, symbol] {
				logTrace(QStringLiteral("追踪跳转 · %1").arg(symbol), file, hit.line);
				showTraceHistory();
				showTraceLocation(file, hit.line, hit.column);
				EditorView *editor = currentEditor();
				if (!editor)
					return;
				const int length = symbol.toUtf8().size();
				if (length > 0 && hit.column >= 0)
					editor->selectRange(hit.line, hit.column, length);
			});
			++added;

			// 实例/父模块连接不是终点：在同一个菜单里提供“继续追踪”子菜单，
			// 让 c_to_b -> A.c_out -> C.dout 这类跨层次链可以逐级展开。
			// 本模块赋值也是链条中间节点：驱动方向的右值来源要能继续展开，
			// 否则追踪到第一条 assign 就停住（负载方向的目标已按 locationIsRelated 展开）。
			const bool localAssignHop = hit.kind == QStringLiteral("连续赋值")
				|| hit.kind == QStringLiteral("过程赋值")
				|| hit.kind == QStringLiteral("声明初始化");
			const bool connectionHop = !hit.relatedSignal.isEmpty()
				&& (hit.locationIsRelated || localAssignHop
					|| hit.relatedModule != res.module
					|| hit.kind == QStringLiteral("实例输出连接")
					|| hit.kind == QStringLiteral("实例输入连接")
					|| hit.kind == QStringLiteral("父模块输入连接")
					|| hit.kind == QStringLiteral("父模块输出连接"));
			if (!connectionHop || depth >= 4)
				continue;
			const QString key = hit.relatedModule + QChar(0x1f) + hit.relatedSignal;
			if (visiting.contains(key))
				continue;
			visiting.insert(key);
			const analysis::TraceResult child = tracer.trace(hit.relatedSignal,
				hit.relatedModule, hit.relatedFile, std::max(0, hit.relatedLine), res.mode);
			visiting.remove(key);
			const QString module = hit.relatedModule.isEmpty() ? res.module : hit.relatedModule;
			QMenu *next = target->addMenu(QStringLiteral("继续追踪 → %1.%2")
				.arg(module, hit.relatedSignal));
			next->menuAction()->setToolTip(hit.detail);
			if (child.hits.isEmpty()) {
				QAction *empty = next->addAction(QStringLiteral("未找到%1")
					.arg(drivers ? QStringLiteral("驱动") : QStringLiteral("负载")));
				empty->setEnabled(false);
			} else {
				appendHits(next, child, depth + 1);
			}
		}
	};
	appendHits(menu, result, 0);
}

void MainWindow::showTracePositionMenu(bool drivers, const QString &symbol, int position) {
	if (m_settings.tracePopupLayout == QLatin1String("tree")) {
		m_tracePopupDrivers = drivers;
		m_tracePopupSymbol = symbol;
		m_tracePopupPosition = position;
		m_tracePopupLimit = kTracePopupRowLimit;
		m_traceExpansionPreference.clear();
		QString title;
		bool truncated = false;
		const QVector<TracePopupRow> rows = buildTracePopupRows(drivers, symbol, position,
			&title, m_tracePopupLimit, &truncated);
		if (!rows.isEmpty()) {
			if (!m_tracePopup) {
				m_tracePopup = new TracePopup(this);
				connect(m_tracePopup, &TracePopup::rowActivated, this, [this](int index) {
					if (index < 0 || index >= m_tracePopupTargets.size())
						return;
					const TracePopupTarget target = m_tracePopupTargets.at(index);
					if (!target.dedupeGroup.isEmpty()) {
						// 在同一个弹窗里把展开归属换到这一条（另一条随即变成“同 X”）。
						m_traceExpansionPreference.insert(target.dedupeGroup,
							target.occurrenceKey);
						refreshTracePopupRows();
						return;
					}
					if (target.retrace) {
						if (m_tracePopup)
							m_tracePopup->dismiss();
						showTraceFromNode(target.traceSignal, target.traceModule,
							target.traceFile, target.traceLine, target.traceDrivers);
						return;
					}
					if (target.file.isEmpty() || target.line < 0)
						return;
					if (m_tracePopup)
						m_tracePopup->dismiss();
					logTrace(QStringLiteral("追踪跳转 · %1").arg(target.symbol), target.file, target.line);
					showTraceHistory();
					showTraceLocation(target.file, target.line, target.column);
					EditorView *editor = currentEditor();
					if (!editor)
						return;
					const int length = target.symbol.toUtf8().size();
					if (length > 0 && target.column >= 0)
						editor->selectRange(target.line, target.column, length);
				});
				connect(m_tracePopup, &TracePopup::moreRequested, this, [this] {
					m_tracePopupLimit += kTracePopupRowStep;
					QTimer::singleShot(0, this, [this] { refreshTracePopupRows(); });
				});
				connect(m_tracePopup, &TracePopup::graphRequested, this, [this] {
					EditorView *editor = currentEditor();
					if (!editor)
						return;
					QString symbol = m_tracePopupSymbol;
					int position = m_tracePopupPosition;
					if (symbol.isEmpty() || position < 0)
						symbol = editor->symbolAtCaretOrSelection(&position);
					if (symbol.isEmpty() || position < 0)
						return;
					const QString file = currentDocument()
						? currentDocument()->filePath() : QString();
					const int line = editor->lineAtPosition(position);
					const hdl::HdlDocument document = hdl::parseHdl(
						analysisText(editor->documentText()));
					const hdl::HdlUnit *unit = hdl::unitAtLine(document, line);
					if (m_tracePopup)
						m_tracePopup->dismiss();
					openSignalPathView(symbol, unit ? unit->name : QString(), file, line,
						m_tracePopupDrivers ? analysis::TraceMode::Drivers
							: analysis::TraceMode::Loads, true);
				});
			}
			const EditorThemeColors &colors = themeById(m_settings.theme).editor;
			m_tracePopup->setDefaultWidth(m_settings.tracePopupWidth);
			m_tracePopup->showRows(rows, title, colors.background, colors.selection,
				colors.foreground, colors.lineNumberFore, QCursor::pos(),
				m_settings.traceTreeExpandAll, colors.portSignal);
			return;
		}
	}
	QMenu *menu = drivers ? m_traceDriverMenu : m_traceLoadMenu;
	if (!menu)
		return;
	m_pendingTraceSymbol = symbol;
	m_pendingTracePosition = position;
	// 空树回退到菜单时，aboutToShow 会重新查询同一信号。
	QScopedValueRollback<bool> fallback(m_refreshingTrace, m_settings.tracePopupLayout == QLatin1String("tree"));
	menu->popup(QCursor::pos());
}

void MainWindow::refreshTracePopupRows() {
	if (!m_tracePopup || !m_tracePopup->isVisible())
		return;
	QString title;
	bool truncated = false;
	QScopedValueRollback<bool> refresh(m_refreshingTrace, true);
	const QVector<TracePopupRow> rows = buildTracePopupRows(m_tracePopupDrivers,
		m_tracePopupSymbol, m_tracePopupPosition, &title, m_tracePopupLimit,
		&truncated);
	if (rows.isEmpty())
		return;
	const EditorThemeColors &colors = themeById(m_settings.theme).editor;
	m_tracePopup->updateRows(rows, colors.foreground, colors.lineNumberFore,
		colors.portSignal);
}

void MainWindow::handleTraceContextMenuRequest(const QString &symbol, int position,
	bool drivers) {
	if (symbol.isEmpty() || position < 0)
		return;
	showTracePositionMenu(drivers, symbol, position);
}

void MainWindow::showTraceFromNode(const QString &signal, const QString &module,
	const QString &file, int line, bool drivers) {
	Q_UNUSED(module);
	if (signal.isEmpty() || file.isEmpty() || !QFileInfo::exists(file))
		return;
	if (!openPath(file))
		return;
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	int position = -1;
	if (line >= 0) {
		const int lineStart = static_cast<int>(
			editor->send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(line)));
		const int lineLength = static_cast<int>(
			editor->send(SCI_LINELENGTH, static_cast<uptr_t>(line)));
		QByteArray text(lineLength + 1, '\0');
		editor->send(SCI_GETLINE, static_cast<uptr_t>(line),
			reinterpret_cast<sptr_t>(text.data()));
		const int column = text.indexOf(signal.toUtf8());
		position = lineStart + std::max(0, column);
	}
	if (position < 0)
		return;
	showTracePositionMenu(drivers, signal, position);
}

hdl::PreprocessOptions MainWindow::conditionalOptions(const QString &file) const {
	hdl::PreprocessOptions options;
	// 与项目/UVM 索引同源（ProjectIndex::conditionalPredefined）：工程索引里任何文件定义过的宏
	// 都按已知处理；但本文件自己定义的宏不提前注入，`ifndef GUARD / `define GUARD 的守护必须按
	// 源码顺序求值，否则 define 所在行之前就被当成已定义，整段（如 uvm_pkg.sv）会被淡显。
	options.predefined = m_projectIndex.conditionalPredefined(m_project.defines, file);
	options.evaluate = m_settings.conditionalCompilation;
	options.file = file;
	options.includeDirs = m_project.includeDirs;
	options.followIncludes = true;
	return options;
}

QString MainWindow::analysisTextForFile(const QString &text, const QString &file,
	hdl::PreprocessResult *out) const {
	if (!m_settings.conditionalCompilation) {
		if (out)
			*out = hdl::PreprocessResult();
		return text;
	}
	hdl::PreprocessResult result = hdl::preprocess(text, conditionalOptions(file));
	const QString shadow = result.shadow;
	if (out)
		*out = std::move(result);
	return shadow;
}

QString MainWindow::analysisText(const QString &text, hdl::PreprocessResult *out) {
	const QString file = currentDocument() ? currentDocument()->filePath() : QString();
	return analysisTextForFile(text, file, out);
}

QString MainWindow::rawFileText(const QString &file) const
{
	if (file.isEmpty())
		return {};
	const QString target = QFileInfo(file).absoluteFilePath();
	for (const Tab &tab : m_tabList) {
		if (tab.document->filePath().isEmpty())
			continue;
		if (QFileInfo(tab.document->filePath()).absoluteFilePath() == target)
			return tab.editor->documentText();
	}
	QFile source(target);
	if (!source.open(QIODevice::ReadOnly))
		return {};
	return QString::fromUtf8(source.readAll());
}

QString MainWindow::traceFileText(const QString &file) const {
	if (file.isEmpty()) {
		QTabWidget *group = activeTabs();
		if (auto *editor = group ? qobject_cast<EditorView *>(group->currentWidget()) : nullptr) {
			QString currentFile;
			for (const Tab &tab : m_tabList) {
				if (tab.editor == editor) {
					currentFile = tab.document->filePath();
					break;
				}
			}
			return analysisTextForFile(editor->documentText(), currentFile);
		}
		return QString();
	}
	const QString target = QFileInfo(file).absoluteFilePath();
	for (const Tab &tab : m_tabList) {
		if (QFileInfo(tab.document->filePath()).absoluteFilePath() == target)
			return analysisTextForFile(tab.editor->documentText(), tab.document->filePath());
	}
	QFile source(target);
	if (!source.open(QIODevice::ReadOnly))
		return QString();
	return analysisTextForFile(QString::fromUtf8(source.readAll()), target);
}

std::shared_ptr<const hdl::HdlDocument>
MainWindow::traceAnalysisDocument(const Tab &tab) {
	EditorView *editor = tab.editor;
	if (!editor)
		return {};
	const quint64 revision = editor->textRevision();
	const auto cached = m_analysisCache.constFind(editor);
	if (cached != m_analysisCache.constEnd() && cached->revision == revision) {
		m_analysisLru.removeAll(editor);
		m_analysisLru.append(editor);
		return cached->document;
	}

	const QString file = tab.document->filePath();
	const QString absolute = file.isEmpty() ? QString()
		: QFileInfo(file).absoluteFilePath();
	if (!absolute.isEmpty() && !m_analysisIndexStaleFiles.contains(absolute)
		&& !tab.document->isDirty() && !static_cast<bool>(editor->send(SCI_GETMODIFY))) {
		auto indexed = std::make_shared<hdl::HdlDocument>();
		for (const project::ProjectIndex::ParsedUnit &parsed : m_projectIndex.parsedUnits()) {
			if (QFileInfo(parsed.file).absoluteFilePath() == absolute)
				indexed->units.append(parsed.unit);
		}
		if (!indexed->units.isEmpty()) {
			rememberAnalysis(editor, indexed);
			return indexed;
		}
	}

	const QByteArray bytes = editor->documentBytes();
	editor->setAnalysisText(analysisTextForFile(QString::fromUtf8(bytes), file), &bytes);
	auto analyzed = editor->analysisDocument(bytes);
	rememberAnalysis(editor, analyzed);
	return analyzed;
}

void MainWindow::rememberAnalysis(EditorView *editor,
	const std::shared_ptr<const hdl::HdlDocument> &document) {
	if (!m_settings.sharedAnalysisCache || !editor || !document)
		return;
	m_analysisCache.insert(editor, {editor, editor->textRevision(), document});
	m_analysisLru.removeAll(editor);
	m_analysisLru.append(editor);
	trimAnalysisCache();
}

bool MainWindow::trimAnalysisCache() {
	const auto protectedEditor = [this](EditorView *editor) {
		if (!editor || editor->isVisible() || static_cast<bool>(editor->send(SCI_GETMODIFY)))
			return true;
		for (const Tab &tab : m_tabList) {
			if (tab.editor == editor)
				return tab.document->isDirty();
		}
		return false;
	};
	bool trimmed = false;
	while (true) {
		int evictable = 0;
		for (auto it = m_analysisCache.constBegin(); it != m_analysisCache.constEnd(); ++it) {
			if (!protectedEditor(it.key()))
				++evictable;
		}
		if (evictable <= 8)
			return trimmed;
		EditorView *candidate = nullptr;
		for (EditorView *editor : m_analysisLru) {
			if (m_analysisCache.contains(editor) && !protectedEditor(editor)) {
				candidate = editor;
				break;
			}
		}
		if (!candidate)
			return trimmed;
		candidate->clearAnalysisDocumentCache();
		m_analysisCache.remove(candidate);
		m_analysisLru.removeAll(candidate);
		trimmed = true;
	}
}

void MainWindow::clearAnalysisCache() {
	m_analysisCache.clear();
	m_analysisLru.clear();
	for (const Tab &tab : m_tabList) {
		if (tab.editor)
			tab.editor->invalidateAnalysis();
	}
}

QVector<analysis::TraceUnit> MainWindow::traceUnits(const QString &currentFile) {
	QVector<analysis::TraceUnit> units;
	QSet<QString> openFiles;
	for (const Tab &tab : m_tabList) {
		if (!tab.document->filePath().isEmpty())
			openFiles.insert(QFileInfo(tab.document->filePath()).absoluteFilePath());
	}
	const QString current = currentFile.isEmpty() ? QString()
		: QFileInfo(currentFile).absoluteFilePath();

	// 未修改的工程文件直接复用索引；打开中的文件优先采用编辑器里的最新文本。
	QSet<QString> staleFilesHandled;
	for (const project::ProjectIndex::ParsedUnit &parsed : m_projectIndex.parsedUnits()) {
		const QString file = QFileInfo(parsed.file).absoluteFilePath();
		if (openFiles.contains(file) || (!current.isEmpty() && file == current))
			continue;
		if (m_analysisIndexStaleFiles.contains(file)) {
			if (!staleFilesHandled.contains(file)) {
				staleFilesHandled.insert(file);
				const QString text = traceFileText(file);
				if (!text.isEmpty()) {
					const hdl::HdlDocument document = hdl::parseHdl(text);
					for (const hdl::HdlUnit &unit : document.units)
						units.append({parsed.file, unit});
				}
			}
			continue;
		}
		units.append({parsed.file, parsed.unit});
	}
	for (const Tab &tab : m_tabList) {
		const QString file = tab.document->filePath();
		if (file.isEmpty() && QString() != currentFile)
			continue;
		std::shared_ptr<const hdl::HdlDocument> analyzed;
		if (m_settings.sharedAnalysisCache) {
			analyzed = traceAnalysisDocument(tab);
		} else {
			analyzed = std::make_shared<const hdl::HdlDocument>(hdl::parseHdl(
				analysisTextForFile(tab.editor->documentText(), file)));
		}
		for (const hdl::HdlUnit &unit : analyzed->units)
			units.append({file, unit});
		if (file.isEmpty() && currentFile.isEmpty() && analyzed->units.isEmpty())
			units.append({QString(), hdl::HdlUnit()});
	}
	// 当前文件没有打开成标签（脚本/测试路径）时补一份。
	if (!current.isEmpty() && !openFiles.contains(current)) {
		const QString text = traceFileText(current);
		if (!text.isEmpty()) {
			const hdl::HdlDocument document = hdl::parseHdl(
				analysisTextForFile(text, currentFile));
			for (const hdl::HdlUnit &unit : document.units)
				units.append({currentFile, unit});
		}
	}
	return units;
}

void MainWindow::showTraceLocation(const QString &file, int line, int column) {
	navigateTo(file, line, column, true);
}

analysis::TraceGraph MainWindow::buildSignalPathGraph(const QString &signal,
	const QString &module, const QString &file, int line) {
	const QVector<analysis::TraceUnit> units = traceUnits(file);
	analysis::SignalTracer tracer(units, [this](const QString &path) {
		return traceFileText(path);
	}, [this](const QString &name) {
		return m_projectIndex.resolvedModuleName(name);
	});
	return analysis::buildTraceGraph(tracer, signal, module, file, std::max(0, line));
}

void MainWindow::openSignalPathView(const QString &signal, const QString &module,
	const QString &file, int line, analysis::TraceMode tracedMode, bool focusTracedSide) {
	if (signal.isEmpty()) {
		onNotice(QStringLiteral("光标处没有可画图的信号"));
		return;
	}
	const analysis::TraceGraph graph = buildSignalPathGraph(signal, module, file, line);
	if (!graph.hasContent()) {
		onNotice(QStringLiteral("信号 %1 没有找到驱动或负载位置").arg(signal));
		return;
	}
	if (!m_signalPathWindow) {
		auto *window = new SignalPathWindow(graph, m_settings);
		// 悬停片段用编辑缓冲区里的原始文本，未打开的文件再读磁盘。
		window->setFileTextProvider([this](const QString &target) {
			return rawFileText(target);
		});
		// 片段着色按设置里的后缀映射判定语言，与编辑器打开同一文件时用的词法器一致。
		window->setLanguageKeyProvider([this](const QString &target) {
			return languageKeyForPath(target);
		});
		connect(window, &SignalPathWindow::locationActivated, this,
			[this](const QString &target, int targetLine, int column,
				const QString &symbol) {
				showTraceLocation(target, targetLine, column);
				if (EditorView *editor = currentEditor()) {
					const int length = symbol.toUtf8().size();
					if (length > 0 && column >= 0)
						editor->selectRange(targetLine, column, length);
				}
			});
		addSignalPathTab(window, activeTabs());
	} else {
		m_signalPathWindow->setGraph(graph, m_settings);
		if (m_signalPathGroup) {
			const int page = m_signalPathGroup->indexOf(m_signalPathWindow);
			if (page >= 0) {
				m_signalPathGroup->setTabText(page,
					QStringLiteral("信号路径图 · %1").arg(graph.signal));
				m_signalPathGroup->setTabToolTip(page, graph.file);
			}
		}
		activateSignalPathTab(m_signalPathWindow);
	}
	// 从“只看驱动/只看负载”的追踪结果进来时，先折起另一侧，保留用户用 ＋ 展开的余地。
	SignalPathWindow::InitialFocus focus = SignalPathWindow::InitialFocus::Both;
	if (focusTracedSide) {
		focus = tracedMode == analysis::TraceMode::Drivers
			? SignalPathWindow::InitialFocus::Drivers
			: SignalPathWindow::InitialFocus::Loads;
	}
	if (m_signalPathWindow)
		m_signalPathWindow->setInitialFocus(focus);
}

void MainWindow::requestSignalPathAtCursor() {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	if (!lang::isHdl(editor->languageKey())) {
		onNotice(QStringLiteral("信号路径图目前只支持 Verilog/SystemVerilog/UVM"));
		return;
	}
	int position = -1;
	const QString symbol = editor->symbolAtCaretOrSelection(&position);
	if (symbol.isEmpty() || position < 0) {
		onNotice(QStringLiteral("光标处没有可画图的信号"));
		return;
	}
	const QString file = currentDocument() ? currentDocument()->filePath() : QString();
	const int line = editor->lineAtPosition(position);
	const hdl::HdlDocument document = hdl::parseHdl(analysisText(editor->documentText()));
	const hdl::HdlUnit *unit = hdl::unitAtLine(document, line);
	openSignalPathView(symbol, unit ? unit->name : QString(), file, line);
}

QString MainWindow::autoLanguageKey(int index) const {
	if (index < 0 || index >= m_tabList.size())
		return QStringLiteral("plain");
	const QMap<QString, QString> suffixes = m_settings.languageSuffixes.isEmpty()
		? lang::defaultSuffixMap() : m_settings.languageSuffixes;
	const Tab &tab = m_tabList.at(index);
	// 后缀优先；无后缀约定时按首行识别私有结构体转储（只读一行，不整篇复制）。
	const QString firstLine = tab.editor ? tab.editor->lineTextAt(0) : QString();
	return lang::detectLanguageKeyForText(tab.document->filePath(), firstLine, suffixes);
}

QString MainWindow::languageKeyForPath(const QString &path) const {
	const QMap<QString, QString> suffixes = m_settings.languageSuffixes.isEmpty()
		? lang::defaultSuffixMap() : m_settings.languageSuffixes;
	return lang::detectLanguageKey(path, suffixes);
}

QString MainWindow::highlightedHoverFragment(const QString &code,
	const EditorView *editor) const {
	if (code.isEmpty())
		return {};
	const EditorThemeColors &colors = themeById(m_settings.theme).editor;
	const QString key = editor
		? editor->languageKey() : QStringLiteral("systemverilog");
	return highlightCodeFragmentHtml(code, key, colors);
}

QString MainWindow::effectiveLanguageKey(int index) const {
	if (index < 0 || index >= m_tabList.size())
		return QStringLiteral("plain");
	const Tab &tab = m_tabList.at(index);
	return tab.languageOverride.isEmpty() ? autoLanguageKey(index) : tab.languageOverride;
}

void MainWindow::applyLanguageForTab(int index) {
	if (index < 0 || index >= m_tabList.size())
		return;
	EditorView *editor = m_tabList.at(index).editor;
	if (!editor)
		return;
	QString error;
	if (!editor->setLanguage(effectiveLanguageKey(index), &error) && !error.isEmpty())
		onNotice(QStringLiteral("语言高亮不可用：%1").arg(error));
	if (editor == currentEditor())
		syncMarkdownEditor();
}

void MainWindow::refreshAutoLanguage(int index) {
	if (index < 0 || index >= m_tabList.size())
		return;
	const Tab &tab = m_tabList.at(index);
	if (!tab.editor || !tab.document || !tab.languageOverride.isEmpty())
		return;
	if (autoLanguageKey(index) != tab.editor->languageKey())
		applyLanguageForTab(index);
}

void MainWindow::setTemporaryLanguage(const QString &key) {
	Tab *tab = currentTab();
	if (!tab)
		return;
	tab->languageOverride = key;
	applyLanguageForTab(currentGlobalIndex());
	updateStatusBar();
	refreshOutline();
	onNotice(key.isEmpty()
		? QStringLiteral("语言已恢复为按后缀自动检测")
		: QStringLiteral("当前标签临时使用 %1（不写入设置）").arg(lang::languageTitle(key)));
}

void MainWindow::rebuildLanguageMenu() {
	if (!m_languageMenu)
		return;
	m_languageMenu->clear();
	const int index = currentGlobalIndex();
	if (index < 0 || index >= m_tabList.size()) {
		m_languageMenu->addAction(QStringLiteral("没有打开的文档"))->setEnabled(false);
		return;
	}
	const Tab &tab = m_tabList.at(index);
	const QString autoKey = autoLanguageKey(index);
	QAction *autoAction = m_languageMenu->addAction(
		QStringLiteral("自动检测：%1").arg(lang::languageTitle(autoKey)));
	autoAction->setCheckable(true);
	autoAction->setChecked(tab.languageOverride.isEmpty());
	connect(autoAction, &QAction::triggered, this, [this] { setTemporaryLanguage(QString()); });
	m_languageMenu->addSeparator();
	for (const lang::Language &language : lang::languages()) {
		QAction *action = m_languageMenu->addAction(language.title);
		action->setCheckable(true);
		action->setChecked(effectiveLanguageKey(index) == language.key);
		connect(action, &QAction::triggered, this,
			[this, key = language.key] { setTemporaryLanguage(key); });
	}
}

bool MainWindow::interfaceUnitForType(const QString &typeText, const QString &analyzed,
	const QString &currentFile, hdl::HdlUnit *unit, QString *file) const {
	if (!unit)
		return false;
	QString type = typeText.trimmed();
	if (type.startsWith(QLatin1Char('`')))
		type.remove(0, 1);
	int end = 0;
	while (end < type.size() && (type.at(end).isLetterOrNumber()
		|| type.at(end) == QLatin1Char('_') || type.at(end) == QLatin1Char('$')))
		++end;
	type = type.left(end);
	if (type.isEmpty())
		return false;
	auto accept = [&](const project::ProjectIndex::ParsedUnit *parsed) {
		if (!parsed || parsed->unit.kind != QLatin1String("interface"))
			return false;
		*unit = parsed->unit;
		if (file)
			*file = parsed->file;
		return true;
	};
	// 索引的模块别名已覆盖源码宏与 -define；这里再按工程 -define 直接展开一次，
	// 保持与补全原有兜底一致（索引未收录该文件时仍能解析类型宏）。
	if (accept(m_projectIndex.moduleUnit(type)))
		return true;
	QString macroValue = hdl::projectMacros(m_project.defines).value(type).trimmed();
	if (macroValue.startsWith(QLatin1Char('`')))
		macroValue.remove(0, 1);
	end = 0;
	while (end < macroValue.size() && (macroValue.at(end).isLetterOrNumber()
		|| macroValue.at(end) == QLatin1Char('_') || macroValue.at(end) == QLatin1Char('$')))
		++end;
	macroValue = macroValue.left(end);
	if (!macroValue.isEmpty() && accept(m_projectIndex.moduleUnit(macroValue)))
		return true;
	const hdl::HdlDocument document = hdl::parseHdl(analyzed);
	for (const hdl::HdlUnit &candidate : document.units) {
		if (candidate.kind != QLatin1String("interface") || candidate.name != type)
			continue;
		*unit = candidate;
		if (file)
			*file = currentFile;
		return true;
	}
	return false;
}

hdl::SymbolLocation MainWindow::resolveInterfaceMember(const QString &symbol,
	const QString &analyzed, const QString &text, int line, const QString &file,
	const uvm::ReceiverExpression &receiver) const {
	hdl::ReceiverTypeInfo info = hdl::inferReceiverType(analyzed, line, receiver.expression);
	if (!info.found) {
		const QString className = classContextAt(analyzed, line);
		const uvm::UvmClass *current = className.isEmpty() ? nullptr
			: m_uvmIndex.findClass(className, file);
		const uvm::ReceiverResolution resolved = uvm::resolveReceiver(m_uvmIndex, text, line,
			current, file, receiver);
		if (resolved.typeName.isEmpty())
			return hdl::SymbolLocation();
		info.found = true;
		info.type = resolved.typeName;
	}
	hdl::HdlUnit unit;
	QString unitFile;
	if (!interfaceUnitForType(info.type, analyzed, file, &unit, &unitFile))
		return hdl::SymbolLocation();

	auto detailOf = [](const QStringList &parts) {
		QStringList kept;
		for (const QString &part : parts) {
			if (!part.isEmpty())
				kept << part;
		}
		return kept.join(QLatin1Char(' '));
	};
	hdl::SymbolLocation location;
	location.symbol = symbol;
	location.context = unit.name;
	location.file = unitFile;
	for (const hdl::HdlPort &port : unit.ports) {
		if (port.name != symbol)
			continue;
		QStringList parts;
		parts << port.direction << port.type << port.width;
		location.kind = hdl::SymbolKind::InterfaceSignal;
		location.detail = detailOf(parts);
		location.line = port.line;
		break;
	}
	if (!location.found()) {
		for (const hdl::HdlNamed &declaration : unit.declarations) {
			if (declaration.name != symbol)
				continue;
			QStringList parts;
			parts << declaration.kind << declaration.width;
			location.kind = hdl::SymbolKind::InterfaceSignal;
			location.detail = detailOf(parts);
			location.line = declaration.line;
			break;
		}
	}
	if (!location.found()) {
		for (const hdl::HdlRoutine &routine : unit.routines) {
			if (routine.name != symbol)
				continue;
			location.kind = hdl::SymbolKind::Routine;
			location.signature = routine.signature;
			location.returnType = routine.returnType;
			location.routineKind = routine.kind;
			location.detail = routine.signature.isEmpty()
				? QStringLiteral("%1 %2").arg(routine.kind, routine.name)
				: routine.signature;
			location.line = routine.line;
			break;
		}
	}
	if (!location.found())
		return hdl::SymbolLocation();
	// 声明列：接口文件通常没打开成标签，按原文词边界定位；与“跳转到定义”选中范围同一口径。
	QString declarationText;
	if (!unitFile.isEmpty() && canonicalPath(unitFile) != canonicalPath(file))
		declarationText = traceFileText(unitFile);
	if (declarationText.isEmpty())
		declarationText = analyzed;
	const QString declaration = declarationText.split(QLatin1Char('\n')).value(location.line);
	const int index = hdl::indexOfIdentifier(declaration, symbol);
	if (index >= 0)
		location.column = declaration.left(index).toUtf8().size();
	return location;
}

hdl::SymbolLocation MainWindow::resolveSymbol(EditorView *editor, const QString &symbol,
	int position, bool macro) {
	if (!editor || symbol.isEmpty())
		return hdl::SymbolLocation();
	const int line = editor->lineAtPosition(position);
	const QString text = editor->documentText();
	// 语义判定（局部符号、UVM 类上下文）按项目影子；光标处字面量与列仍用原文。
	const QString analyzed = analysisTextForFile(text, editor->filePath());

	const QByteArray bytes = text.toUtf8();
	int lineStart = 0;
	for (int i = 0; i < line; ++i) {
		const int newline = bytes.indexOf('\n', lineStart);
		if (newline < 0)
			break;
		lineStart = newline + 1;
	}
	int lineEnd = bytes.indexOf('\n', lineStart);
	if (lineEnd < 0)
		lineEnd = bytes.size();
	const QString lineText = QString::fromUtf8(bytes.constData() + lineStart, lineEnd - lineStart);
	const int column = std::clamp(position - lineStart, 0, lineEnd - lineStart);
	const uvm::ReceiverExpression receiver = uvm::receiverBefore(lineText, column);

	const QString file = currentDocument() ? currentDocument()->filePath() : QString();

	// 实例命名连接里的形式端口（如 .c_out(...)）在父层没有声明；
	// 右键/F3 应打开被例化模块，并定位到该端口的声明。
	bool formalPortOnCaret = false;
	auto resolveInstanceFormalPort = [&]() -> hdl::SymbolLocation {
		if (macro)
			return {};
		const int symbolBytes = static_cast<int>(symbol.toUtf8().size());
		const hdl::HdlDocument document = hdl::parseHdl(analyzed);
		const hdl::HdlUnit *unit = hdl::unitAtLine(document, line);
		if (!unit)
			return {};
		for (const hdl::HdlInstance &instance : unit->instances) {
			// 两个子模块有同名形式端口时，归属看光标落在**哪一条连接**上：
			// 解析已记下形式端口名自己的行与字节列，直接比对；按整行文字找 `.名字`
			// 会让源码更靠前的那个实例把光标抢走。
			bool caretOnPort = false;
			for (const hdl::HdlConnection &connection : instance.connections) {
				if (connection.port != symbol || connection.portLine != line)
					continue;
				if (column >= connection.portColumn
					&& column < connection.portColumn + symbolBytes)
					caretOnPort = true;
			}
			if (!caretOnPort)
				continue;
			formalPortOnCaret = true;

			// 用索引**选定**的那条定义（宏名先展开，重复定义沿用「第一个 wins」），与模块图、
			// 层次树同一口径；没进索引时退回当前文件里的同名模块。
			const project::ProjectIndex::ParsedUnit *chosen
				= m_projectIndex.moduleUnit(instance.moduleName);
			const hdl::HdlUnit *childUnit = chosen ? &chosen->unit : nullptr;
			QString childFile = chosen ? chosen->file : QString();
			if (!childUnit) {
				const QString childName = m_projectIndex.resolvedModuleName(instance.moduleName);
				for (const hdl::HdlUnit &candidate : document.units) {
					if (candidate.name != childName)
						continue;
					childUnit = &candidate;
					childFile = file;
					break;
				}
			}
			if (!childUnit)
				continue;
			const hdl::HdlPort *port = nullptr;
			for (const hdl::HdlPort &candidate : childUnit->ports) {
				if (candidate.name == symbol) {
					port = &candidate;
					break;
				}
			}
			if (!port)
				continue;

			hdl::SymbolLocation location;
			location.kind = hdl::SymbolKind::Port;
			location.symbol = symbol;
			location.context = instance.moduleName;
			location.file = childFile;
			location.line = port->line;
			QString detail;
			if (!port->direction.isEmpty())
				detail = port->direction;
			if (!port->type.isEmpty())
				detail += (detail.isEmpty() ? QString() : QStringLiteral(" ")) + port->type;
			if (!port->width.isEmpty())
				detail += (detail.isEmpty() ? QString() : QStringLiteral(" ")) + port->width;
			if (!detail.isEmpty())
				detail += QStringLiteral(" · ");
			detail += QStringLiteral("端口 · %1").arg(instance.moduleName);
			location.detail = detail;
			const QStringList childLines = traceFileText(childFile).split(QLatin1Char('\n'));
			const QString declaration = childLines.value(port->line);
			// 子模块常把前缀相关的端口写在同一行（`CDEF_E2P_MBYIDX_VLD, CDEF_E2P_MBYIDX`）：
			// 按词边界取列，否则选中范围落进前缀名里。
			const int index = hdl::indexOfIdentifier(declaration, symbol);
			if (index >= 0)
				location.column = declaration.left(index).toUtf8().size();
			return location;
		}
		return {};
	};
	const hdl::SymbolLocation formalPort = resolveInstanceFormalPort();
	if (formalPort.found())
		return formalPort;

	// 虚拟接口句柄的成员声明不落在当前文件的结构里（`dut_if.sig` 的信号在 interface
	// 单元）：补全已经按容器类型列出它们，悬停与 F3 也走同一条解析，避免只有候选没有说明。
	if (!macro && receiver.found) {
		const hdl::SymbolLocation interfaceMember = resolveInterfaceMember(symbol, analyzed,
			text, line, file, receiver);
		if (interfaceMember.found())
			return interfaceMember;
	}

	// 光标落在类外方法定义行：反查到类与声明，F3 从实现跳回声明。
	if (!macro) {
		const uvm::MethodDefinitionHit definition = m_uvmIndex.methodDefinitionAt(file, line);
		if (definition.owner && definition.method && definition.method->name == symbol) {
			hdl::SymbolLocation location;
			location.kind = hdl::SymbolKind::UvmMethod;
			location.symbol = definition.method->name;
			location.detail = QStringLiteral("%1::%2 · %3")
				.arg(definition.owner->name, definition.method->name, definition.method->kind);
			location.file = definition.owner->file;
			location.line = definition.method->line;
			location.column = definition.method->column;
			return location;
		}
	}

	hdl::SymbolLocation local = hdl::resolveLocalSymbol(analyzed, symbol, macro, line);
	const QString currentClass = classContextAt(analyzed, line);
	// 类内方法优先走 UVM 索引：那里带签名、父类重写链和定义位置；索引没收录时才退回本地例程。
	const bool localIsClassMethod = local.found()
		&& local.kind == hdl::SymbolKind::Routine && !currentClass.isEmpty();
	if (local.found() && !localIsClassMethod)
		return local;
	// 光标明确在实例形式端口上但子模块端口未索引时，不要退回同名的当前模块端口。
	if (formalPortOnCaret)
		return {};

	const hdl::SymbolLocation uvm = resolveUvmSymbol(m_uvmIndex, symbol, currentClass, file,
		text, line, receiver);
	if (uvm.found())
		return uvm;
	if (local.found())
		return local;

	// 光标明确在反引号宏上时仍跳到 `define 行；只有按模块名引用才走宏别名展开。
	const QVector<project::ProjectIndex::Definition> definitions =
		(macro && m_projectIndex.resolvedModuleName(symbol) != symbol)
			? QVector<project::ProjectIndex::Definition>()
			: m_projectIndex.definitions(symbol);
	if (!definitions.isEmpty()) {
		hdl::SymbolLocation location;
		location.kind = hdl::SymbolKind::Module;
		location.symbol = symbol;
		location.detail = QStringLiteral("module %1").arg(symbol);
		location.file = definitions.first().file;
		location.line = definitions.first().line;
		return location;
	}

	const QVector<project::ProjectIndex::MacroDefinition> macros = m_projectIndex.macros(symbol);
	if (!macros.isEmpty()) {
		const project::ProjectIndex::MacroDefinition *chosen = &macros.first();
		for (const auto &candidate : macros) {
			if (!candidate.file.isEmpty()) {
				chosen = &candidate;
				break;
			}
		}
		hdl::SymbolLocation location;
		location.kind = hdl::SymbolKind::Macro;
		location.symbol = symbol;
		if (chosen->functionLike) {
			location.detail = QStringLiteral("`%1(%2)%3").arg(chosen->name, chosen->parameters,
				chosen->value.isEmpty() ? QString()
					: QStringLiteral(" ") + chosen->value);
		} else {
			location.detail = chosen->value.isEmpty() ? QStringLiteral("（空）") : chosen->value;
		}
		location.file = chosen->file;
		location.line = chosen->line;
		return location;
	}

	return hdl::SymbolLocation();
}

QString MainWindow::duplicateModuleNoteFor(const hdl::SymbolLocation &location) const {
	switch (location.kind) {
	case hdl::SymbolKind::Module:
		return duplicateModuleNote(location.symbol, m_projectIndex.definitions(location.symbol));
	case hdl::SymbolKind::Port:
	case hdl::SymbolKind::Instance:
		// 端口/实例的归属模块才可能重复定义；跳转落在哪一份，取决于索引选定的那条。
		return location.context.isEmpty() ? QString()
			: duplicateModuleNote(location.context, m_projectIndex.definitions(location.context));
	default:
		return QString();
	}
}

void MainWindow::gotoDefinition(EditorView *editor, const QString &symbol, int position,
	bool macro) {
	hdl::SymbolLocation location = resolveSymbol(editor, symbol, position, macro);
	// 方法声明 ↔ 类外实现：在声明上按 F3 去实现，在实现行按 F3 回声明。
	// resolveSymbol 对实现行已经返回了声明位置；这里只处理“站在声明上”的那一半。
	if (location.kind == hdl::SymbolKind::UvmMethod && position >= 0) {
		const int cursorLine = editor->lineAtPosition(position);
		const uvm::MethodDefinitionHit onDefinition = m_uvmIndex.methodDefinitionAt(
			editor->filePath(), cursorLine);
		if (!onDefinition.method) {
			const QString className = classContextAt(
				analysisTextForFile(editor->documentText(), editor->filePath()), cursorLine);
			const uvm::UvmClass *owner = m_uvmIndex.findClass(className, editor->filePath());
			const uvm::Method *method = owner
				? m_uvmIndex.methodAtLine(*owner, cursorLine) : nullptr;
			if (method && method->name == symbol && method->line == cursorLine) {
				if (method->hasDefinition()) {
					location.file = method->definitionFile;
					location.line = method->definitionLine;
					location.column = method->definitionColumn;
					location.detail = QStringLiteral("%1::%2 → %3:%4")
						.arg(owner->name, method->name,
							QFileInfo(method->definitionFile).fileName())
						.arg(method->definitionLine + 1);
				} else {
					onNotice(QStringLiteral("%1::%2 只有声明，没有找到类外定义")
						.arg(owner->name, symbol));
				}
			}
		}
	}
	// 光标在实例名上时，跳到被例化模块的定义，而不是停在实例声明行。
	if (location.kind == hdl::SymbolKind::Instance && !location.context.isEmpty()) {
		const QVector<project::ProjectIndex::Definition> definitions =
			m_projectIndex.definitions(location.context);
		if (!definitions.isEmpty()) {
			location.kind = hdl::SymbolKind::Module;
			location.symbol = location.context;
			location.file = definitions.first().file;
			location.line = definitions.first().line;
			location.column = -1;
			location.detail = QStringLiteral("module %1").arg(location.context);
		} else {
			const hdl::SymbolLocation moduleLocation = hdl::resolveLocalSymbol(
				analysisTextForFile(editor->documentText(), editor->filePath()),
				location.context, false, location.line);
			if (moduleLocation.kind == hdl::SymbolKind::Module)
				location = moduleLocation;
		}
	}
	if (!location.found()) {
		onNotice(QStringLiteral("未找到“%1”的定义（已查当前文件与项目）").arg(symbol));
		return;
	}
	if (location.line < 0 && location.file.isEmpty()) {
		onNotice(QStringLiteral("%1 = %2（来自项目选项，无源码位置）")
			.arg(symbol, location.detail));
		return;
	}

	// 非 ANSI 端口有两个声明位置（端口表行 + 体内 input/output 行）：反复按 F3 在两者之间循环。
	// 光标不在任何候选上时保持原有落点（解析器给的那一行），只有站在候选上才往后翻。
	QString definitionCycleNote;
	if (location.kind == hdl::SymbolKind::Port && !macro) {
		const QString cursorFile = editor->filePath();
		const bool sameFile = location.file.isEmpty()
			|| canonicalPath(location.file) == canonicalPath(cursorFile);
		const QString targetText = location.file.isEmpty()
			? analysisTextForFile(editor->documentText(), cursorFile)
			: traceFileText(location.file);
		const int cursorLine = editor->lineAtPosition(position);
		const QVector<analysis::SignalStep> candidates = analysis::portDeclarationCandidates(
			targetText, symbol, sameFile ? cursorLine : location.line);
		if (candidates.size() > 1) {
			int index = -1;
			for (int i = 0; i < candidates.size(); ++i) {
				if (candidates.at(i).line == location.line) {
					index = i;
					break;
				}
			}
			if (sameFile && cursorLine >= 0) {
				for (int i = 0; i < candidates.size(); ++i) {
					if (candidates.at(i).line != cursorLine)
						continue;
					index = (i + 1) % candidates.size();
					break;
				}
			}
			if (index < 0)
				index = 0;
			location.line = candidates.at(index).line;
			location.column = candidates.at(index).column;
			definitionCycleNote = QStringLiteral(" · 定义 %1/%2，再按 F3 切换")
				.arg(index + 1).arg(candidates.size());
		}
	}

	EditorView *target = editor;
	// 同文件定位不经过 navigateTo：这里补记出发与落点。否则单文件工程里
	// 右键“跳转到定义”/F3 在两端循环时，「上一处 / 下一处」永远回不去。
	bool trackedLocalJump = false;
	if (location.file.isEmpty()) {
		recordCurrentLocation();
		trackedLocalJump = true;
	} else {
		jumpToLocation(location.file, location.line);
		target = currentEditor();
		if (!target)
			return;
	}
	target->gotoLine(std::max(0, location.line));
	if (location.column >= 0) {
		target->selectRange(location.line, location.column, symbol.toUtf8().size());
		target->centerLine(location.line);
	} else {
		target->centerLine(std::max(0, location.line));
	}
	target->setFocus();
	if (trackedLocalJump)
		recordCurrentLocation();
	QString message = QStringLiteral("已定位到 %1（%2）").arg(symbol,
		hdl::symbolKindLabel(location.kind));
	const QString duplicateNote = duplicateModuleNoteFor(location);
	if (!duplicateNote.isEmpty())
		message += QStringLiteral(" · %1").arg(duplicateNote);
	message += definitionCycleNote;
	onNotice(message);
}

bool MainWindow::jumpScopeAt(EditorView *editor, int position, analysis::JumpScope *scope) const {
	if (!editor || !scope || position < 0)
		return false;
	const QString file = editor->filePath();
	const QString analyzed = analysisTextForFile(editor->documentText(), file);
	const hdl::HdlDocument document = hdl::parseHdl(analyzed);
	const hdl::HdlUnit *unit = hdl::unitAtLine(document, editor->lineAtPosition(position));
	if (!unit)
		return false;
	scope->file = file;
	scope->text = analyzed;
	scope->unit = *unit;
	return true;
}

analysis::JumpWorld MainWindow::jumpWorld(const QString &file) {
	analysis::JumpWorld world;
	world.units = traceUnits(file);
	world.textProvider = [this](const QString &path) { return traceFileText(path); };
	world.moduleResolver = [this](const QString &name) {
		// 宏名例化要展开成真实模块名，否则跨模块那一跳会被当成「子模块不在索引里」。
		return m_projectIndex.resolvedModuleName(name);
	};
	return world;
}

bool MainWindow::chooseJumpSite(const QVector<analysis::JumpSite> &sites, const QString &file,
	analysis::JumpSite *out) {
	if (!out || sites.isEmpty())
		return false;
	if (sites.size() == 1) {
		*out = sites.first();
		return true;
	}

	// 锚定路径优先：路径栏锁定或记住过层次选择时，只在当前父实例里挑。
	QString anchorFile;
	int anchorLine = -1;
	const auto anchorFrom = [&](const QVector<PathHierarchyNode> &chain) {
		if (chain.isEmpty())
			return;
		const PathHierarchyNode &last = chain.last();
		if (last.instanceFile.isEmpty())
			return;
		anchorFile = last.instanceFile;
		anchorLine = last.instanceLine;
	};
	if (m_pathLocked && m_pathActiveIndex >= 0 && m_pathActiveIndex < m_pathNodes.size()
		&& canonicalPath(m_pathNodes.at(m_pathActiveIndex).definitionFile) == canonicalPath(file)) {
		anchorFrom(m_pathNodes.mid(0, m_pathActiveIndex + 1));
	}
	if (anchorFile.isEmpty()) {
		const QString savedKey = m_hierarchyChoiceKeys.value(canonicalPath(file));
		if (!savedKey.isEmpty()) {
			for (const QVector<PathHierarchyNode> &candidate : hierarchyPathsForFile(file)) {
				if (hierarchyPathKey(candidate) != savedKey)
					continue;
				anchorFrom(candidate);
				break;
			}
		}
	}
	if (!anchorFile.isEmpty()) {
		QVector<analysis::JumpSite> matching;
		for (const analysis::JumpSite &site : sites) {
			if (canonicalPath(site.file) != canonicalPath(anchorFile))
				continue;
			if (site.instanceLine != anchorLine)
				continue;
			matching.append(site);
		}
		if (!matching.isEmpty()) {
			*out = matching.first();
			return true;
		}
	}

	// 未锚定且多于一处：让用户挑是哪一处例化。
	QMenu menu(this);
	QVector<QAction *> actions;
	for (const analysis::JumpSite &site : sites) {
		const QString label = QStringLiteral("%1 · %2:%3")
			.arg(site.detail.isEmpty() ? analysis::jumpKindLabel(site.kind) : site.detail,
				site.file.isEmpty() ? QStringLiteral("当前文件")
					: QFileInfo(site.file).fileName())
			.arg(site.line + 1);
		actions.append(menu.addAction(label));
	}
	QAction *chosen = menu.exec(QCursor::pos());
	for (int i = 0; i < actions.size(); ++i) {
		if (chosen != actions.at(i))
			continue;
		*out = sites.at(i);
		return true;
	}
	return false;
}

void MainWindow::jumpToSite(const analysis::JumpSite &site, EditorView *editor) {
	if (!site.valid)
		return;
	const QString currentFile = editor ? editor->filePath() : QString();
	const bool sameFile = site.file.isEmpty()
		|| canonicalPath(site.file) == canonicalPath(currentFile);
	const bool toParent = site.kind == analysis::JumpKind::ParentConnection
		|| site.kind == analysis::JumpKind::ParentInstance;
	const bool toChild = site.kind == analysis::JumpKind::ChildPortDeclaration
		|| site.kind == analysis::JumpKind::ChildModule;

	// 层次面包屑跟着走：回父层截掉最后一节，进子模块记住新链。
	if (toParent && m_pathActiveIndex >= 0 && m_pathActiveIndex < m_pathNodes.size()) {
		const QVector<PathHierarchyNode> prefix = m_pathNodes.mid(0, m_pathActiveIndex);
		rememberHierarchyChoice(site.file, prefix);
		m_pathNodes = prefix;
		m_pathActiveIndex = prefix.isEmpty() ? -1 : prefix.size() - 1;
		m_pathLocked = !prefix.isEmpty();
	} else if (toChild && site.instanceLine >= 0) {
		QVector<PathHierarchyNode> anchored;
		if (findInstanceHierarchyPath(site.file, currentFile, site.instanceLine, site.module,
				anchored)) {
			rememberHierarchyChoice(site.file, anchored);
		}
		m_pathLocked = false;
	}

	EditorView *target = editor;
	m_pathNavigating = true;
	// 同文件跳转不经过 navigateTo：补记出发与落点，否则右键“跳转到赋值 /
	// 向上一级 / 进入子模块”在同一文件里跳来跳去时进不了「上一处 / 下一处」历史。
	const bool trackedLocalJump = sameFile && target != nullptr;
	if (trackedLocalJump)
		recordCurrentLocation();
	if (!sameFile) {
		jumpToLocation(site.file, std::max(0, site.line));
		target = currentEditor();
	} else if (target) {
		target->gotoLine(std::max(0, site.line));
	}
	m_pathNavigating = false;
	if (!target)
		return;
	if (site.column >= 0 && !site.symbol.isEmpty())
		target->selectRange(site.line, site.column, std::max(1, site.length));
	target->centerLine(std::max(0, site.line));
	target->setFocus();
	if (trackedLocalJump)
		recordCurrentLocation();
	if (toParent || toChild)
		updatePathBar();
}

void MainWindow::requestAssignment() {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	int position = -1;
	bool macro = false;
	const QString symbol = editor->symbolAtCaretOrSelection(&position, &macro);
	if (symbol.isEmpty() || position < 0) {
		onNotice(QStringLiteral("光标处没有可跳转的信号"));
		return;
	}
	editor->setFocus();
	gotoAssignment(editor, symbol, position);
}

void MainWindow::visitDriverStep(int index) {
	if (index < 0 || index >= m_driverSteps.size()) return;
	auto step = m_driverSteps.at(index);
	// 这里跳到路径中已解析好的具体位置，不再重复执行单步的进出层次逻辑。
	step.kind = analysis::JumpKind::LocalAssignment;
	jumpToSite(step, currentEditor());
	m_pathBar->setDriverSteps(m_driverLabels, index);
}

void MainWindow::followDriver(EditorView *editor, const analysis::JumpWorld &world,
	const analysis::JumpScope &scope, const QString &symbol, int line, int column,
	const analysis::ConnectionContext &context) {
	const auto boundary = analysis::boundaryContinuation(world, scope, context, symbol);
	// 点击实际信号时保留用户指定的操作数，不能一律选表达式中第一个标识符。
	const QString target = boundary.signal.isEmpty() || context.connection.port != symbol
		? symbol : boundary.signal;
	const auto result = analysis::driverPaths(world, scope, target, line, boundary.site);
	if (result.truncated)
		logTrace(QStringLiteral("Driver · %1 · 连接循环或达到追踪上限，路径不完整").arg(symbol));
	if (result.paths.isEmpty()) {
		logTrace(QStringLiteral("Driver · %1 · 未找到驱动").arg(target));
		onNotice(QStringLiteral("未找到 %1 被赋值的位置").arg(target));
		return;
	}

	analysis::JumpSite start;
	start.valid = true;
	start.file = scope.file;
	start.module = scope.unit.name;
	start.symbol = symbol;
	start.length = symbol.toUtf8().size();
	start.line = line;
	start.column = column;
	const auto chains = hierarchyPathsForFile(scope.file);
	const auto saved = m_hierarchyChoiceKeys.value(canonicalPath(scope.file));
	QVector<analysis::JumpSite> choices;
	QVector<QStringList> labels;
	for (const auto &path : result.paths) {
		QStringList names;
		for (const auto &chain : chains) {
			if (chain.isEmpty() || chain.last().moduleName != scope.unit.name) continue;
			int level = chain.size() - 1;
			for (const auto &step : path) {
				if (step.kind != analysis::JumpKind::ParentConnection) break;
				if (level <= 0 || chain.at(level).label != step.instanceName
					|| chain.at(level - 1).moduleName != step.module) {
					level = -1;
					break;
				}
				--level;
			}
			if (level < 0) continue;
			const bool anchored = !saved.isEmpty() && hierarchyPathKey(chain) == saved;
			if (names.isEmpty() || anchored) {
				names.clear();
				for (const auto &node : chain) names << node.label;
			}
			if (anchored) break;
		}
		if (names.isEmpty()) names << scope.unit.name;
		QStringList route{names.join('.') + "." + symbol};
		for (const auto &step : path) {
			if (step.kind == analysis::JumpKind::ParentConnection) {
				if (names.size() > 1) names.removeLast();
				else names = QStringList{step.module};
			} else if (!step.instanceName.isEmpty()) {
				names << step.instanceName;
			}
			const QString signal = step.nextSignal.isEmpty() ? step.symbol : step.nextSignal;
			const QString label = names.join('.') + "." + signal + QStringLiteral(" · %1:%2")
				.arg(QFileInfo(step.file).fileName()).arg(step.line + 1);
			route << label;
			logTrace(QStringLiteral("Driver · %1 · %2 · %3").arg(target,
				result.paths.size() > 1 ? QStringLiteral("候选") : QStringLiteral("路径"), label),
				step.file, step.line);
		}
		auto dest = path.last();
		dest.detail = route.join(QStringLiteral(" → "));
		logTrace(QStringLiteral("Driver · %1").arg(dest.detail));
		choices.append(dest);
		labels.append(route);
	}
	int selected = 0;
	if (choices.size() > 1) {
		QMenu menu(this);
		menu.setToolTipsVisible(true);
		for (int i = 0; i < choices.size(); ++i) {
			auto *item = menu.addAction(labels.at(i).last());
			item->setToolTip(choices.at(i).detail);
			item->setData(i);
		}
		auto *choice = menu.exec(QCursor::pos());
		if (!choice) return;
		selected = choice->data().toInt();
	}
	m_driverSteps = result.paths.at(selected);
	m_driverSteps.prepend(start);
	m_driverLabels = labels.at(selected);
	const auto &dest = choices.at(selected);
	logTrace(QStringLiteral("Driver · %1 · 跳转 · %2").arg(target, analysis::jumpKindLabel(dest.kind)),
		dest.file, dest.line);
	visitDriverStep(m_driverSteps.size() - 1);
}

void MainWindow::gotoAssignment(EditorView *editor, const QString &symbol, int position, bool listSites) {
	if (!editor || symbol.isEmpty() || position < 0) {
		onNotice(QStringLiteral("光标处没有可跳转的信号"));
		return;
	}
	if (listSites) {
		m_driverSteps.clear();
		m_driverLabels.clear();
		m_pathBar->setDriverSteps({}, -1);
		logTrace(QStringLiteral("Driver · %1").arg(symbol), editor->filePath(), editor->lineAtPosition(position));
		showTraceHistory();
	}
	analysis::JumpScope scope;
	if (!jumpScopeAt(editor, position, &scope)) {
		if (listSites) logTrace(QStringLiteral("Driver · %1 · 不在模块或接口内").arg(symbol));
		onNotice(QStringLiteral("光标不在模块/接口内，无法定位赋值"));
		return;
	}
	const int line = editor->lineAtPosition(position);
	const int lineStart = static_cast<int>(editor->send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(line)));
	const int column = std::max(0, position - lineStart);
	const analysis::JumpWorld world = jumpWorld(scope.file);
	if (listSites) {
		for (const auto &instance : scope.unit.instances) {
			if (instance.line != line || instance.instanceName != symbol)
				continue;
			const auto site = analysis::childModuleSite(world, instance);
			logTrace(QStringLiteral("实例 · %1 · %2").arg(symbol, site.valid ? site.module : QStringLiteral("未找到定义")),
				site.file, site.line);
			if (site.valid)
				jumpToSite(site, editor);
			else
				onNotice(QStringLiteral("找不到子模块 %1 的定义").arg(instance.moduleName));
			return;
		}
	}

	// 模块边界：光标正落在实例连接上时，这一次点击负责跨过去（进子模块 / 换成父层实际信号）。
	QString target = symbol;
	const analysis::ConnectionContext context = analysis::connectionContextAt(scope.unit,
		scope.text, line, column);
	if (listSites) {
		followDriver(editor, world, scope, symbol, line, column, context);
		return;
	}
	if (context.inConnection) {
		const analysis::BoundaryContinuation continuation = analysis::boundaryContinuation(
			world, scope, context, symbol);
		if (continuation.found && continuation.enterChild) {
			jumpToSite(continuation.site, editor);
			onNotice(QStringLiteral("已进入子模块 %1 · 端口 %2 的声明（再点一次可继续）")
				.arg(continuation.site.module, continuation.site.symbol));
			return;
		}
		if (continuation.found && !continuation.signal.isEmpty())
			target = continuation.signal;
	}

	const hdl::HdlPort *port = nullptr;
	for (const hdl::HdlPort &candidate : scope.unit.ports) {
		if (candidate.name != target)
			continue;
		port = &candidate;
		break;
	}
	const bool inputPort = port && (port->direction == QLatin1String("input")
		|| port->direction == QLatin1String("inout"));
	const QVector<analysis::JumpSite> sites = inputPort
		? analysis::inputPortAssignmentSites(world, scope, target)
		: analysis::assignmentSites(world, scope, target, line);
	if (sites.isEmpty()) {
		onNotice(QStringLiteral("未找到 %1 被赋值的位置").arg(target));
		return;
	}

	analysis::JumpSite chosen;
	const bool parentBoundary = sites.first().kind == analysis::JumpKind::ParentConnection;
	if (parentBoundary && sites.size() > 1) {
		if (!chooseJumpSite(sites, scope.file, &chosen))
			return;
	} else {
		const int index = analysis::nextSiteIndex(sites, scope.file, line, column);
		if (index < 0) {
			onNotice(QStringLiteral("未找到 %1 被赋值的位置").arg(target));
			return;
		}
		chosen = sites.at(index);
	}
	jumpToSite(chosen, editor);

	QString message;
	switch (chosen.kind) {
	case analysis::JumpKind::ParentConnection:
		message = QStringLiteral("%1 是输入端口：已跳到父模块 %2 里信号被连接的位置，再点一次继续追踪父层信号")
			.arg(target, chosen.module);
		break;
	case analysis::JumpKind::LocalPortDeclaration:
		message = QStringLiteral("没有可用的层次结构：已定位到 %1 的端口声明").arg(target);
		break;
	case analysis::JumpKind::ChildConnection:
		message = QStringLiteral("已定位到 %1 被子模块 %2 接出的位置，再点一次进入子模块")
			.arg(target, chosen.instanceName);
		break;
	default:
		message = QStringLiteral("已定位到 %1 被赋值的位置（%2）")
			.arg(target, analysis::jumpKindLabel(chosen.kind));
		break;
	}
	if (sites.size() > 1 && !parentBoundary && !listSites) {
		int index = -1;
		for (int i = 0; i < sites.size(); ++i) {
			if (sites.at(i).kind != chosen.kind || sites.at(i).line != chosen.line
				|| sites.at(i).column != chosen.column)
				continue;
			index = i;
			break;
		}
		if (index >= 0)
			message += QStringLiteral(" · 第 %1/%2 处，再点一次切换").arg(index + 1).arg(sites.size());
	}
	onNotice(message);
}

void MainWindow::gotoHierarchyUp(EditorView *editor, const QString &symbol, int position) {
	if (!editor)
		return;
	analysis::JumpScope scope;
	if (symbol.isEmpty() || position < 0 || !jumpScopeAt(editor, position, &scope)) {
		// 光标处没有信号：退回面包屑语义（父模块例化行）。
		pathBarUpByNode();
		return;
	}
	const analysis::JumpWorld world = jumpWorld(scope.file);
	const QVector<analysis::JumpSite> sites = analysis::upSites(world, scope, symbol);
	if (sites.isEmpty()) {
		onNotice(QStringLiteral("未找到 %1 所在的父模块").arg(symbol));
		return;
	}
	analysis::JumpSite chosen;
	if (sites.size() > 1) {
		if (!chooseJumpSite(sites, scope.file, &chosen))
			return;
	} else {
		chosen = sites.first();
	}
	jumpToSite(chosen, editor);
	QString message;
	if (chosen.kind == analysis::JumpKind::ParentConnection) {
		message = QStringLiteral("%1 是端口：已跳到父模块 %2 里信号被连接的位置")
			.arg(symbol, chosen.module);
	} else if (chosen.kind == analysis::JumpKind::LocalPortDeclaration) {
		message = QStringLiteral("没有可用的层次结构：已定位到 %1 的端口声明").arg(symbol);
	} else {
		message = QStringLiteral("%1 是内部信号：已跳到父模块 %2 例化本模块的位置")
			.arg(symbol, chosen.module);
	}
	onNotice(message);
}

void MainWindow::gotoHierarchyEnter(EditorView *editor, const QString &symbol, int position) {
	if (!editor)
		return;
	// 光标处没有标识符时也要按光标位置判断是否落在例化处。
	if (position < 0)
		position = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
	analysis::JumpScope scope;
	if (position < 0 || !jumpScopeAt(editor, position, &scope)) {
		onNotice(QStringLiteral("光标不在模块/接口内，无法进入子模块"));
		return;
	}
	const int line = editor->lineAtPosition(position);
	const int lineStart = static_cast<int>(editor->send(SCI_POSITIONFROMLINE,
		static_cast<uptr_t>(line)));
	const int column = std::max(0, position - lineStart);
	const analysis::JumpWorld world = jumpWorld(scope.file);
	const analysis::ConnectionContext context = analysis::connectionContextAt(scope.unit,
		scope.text, line, column);
	const analysis::JumpSite site = analysis::enterSite(world, scope, context);
	if (site.valid) {
		jumpToSite(site, editor);
		onNotice(site.kind == analysis::JumpKind::ChildPortDeclaration
			? QStringLiteral("已进入子模块 %1 · 端口 %2 的声明").arg(site.module, site.symbol)
			: QStringLiteral("已进入子模块 %1（%2）").arg(site.module, site.instanceName));
		return;
	}

	// 光标不在例化处：列出本模块的子模块让用户选；只有一个就直接进。
	const QVector<hdl::HdlInstance> &instances = scope.unit.instances;
	if (instances.isEmpty()) {
		onNotice(QStringLiteral("当前模块没有例化的子模块"));
		return;
	}
	int index = 0;
	if (instances.size() > 1) {
		QMenu menu(this);
		QVector<QAction *> actions;
		for (const hdl::HdlInstance &instance : instances) {
			actions.append(menu.addAction(QStringLiteral("%1 : %2")
				.arg(instance.instanceName, instance.moduleName)));
		}
		QAction *chosen = menu.exec(QCursor::pos());
		index = -1;
		for (int i = 0; i < actions.size(); ++i) {
			if (chosen == actions.at(i)) {
				index = i;
				break;
			}
		}
		if (index < 0)
			return;
	}
	const analysis::JumpSite child = analysis::childModuleSite(world, instances.at(index));
	if (!child.valid) {
		onNotice(QStringLiteral("未找到模块 %1 的定义").arg(instances.at(index).moduleName));
		return;
	}
	jumpToSite(child, editor);
	onNotice(QStringLiteral("已进入子模块 %1（%2）").arg(instances.at(index).moduleName,
		instances.at(index).instanceName));
}

void MainWindow::showSymbolTooltip(EditorView *editor, const QString &symbol, int position,
	const QPoint &globalPos, bool macro) {
	if (m_hoverTooltip && m_hoverTooltip->pinned())
		return;
	// 隐式线网没有声明可解析：命中检测源时给提示档详情与修复入口。
	if (editor && !macro) {
		if (const hdl::HdlImplicitNet *net = editor->implicitNetAtPosition(position)) {
			showImplicitNetHover(editor, net->name, globalPos);
			return;
		}
		// 系统任务/函数没有源码声明：直接查表给出参数、返回类型与说明。
		if (symbol.startsWith(QLatin1Char('$'))) {
			if (const hdl::SystemRoutine *routine = hdl::findSystemRoutine(symbol)) {
				const EditorThemeColors &colors = themeById(m_settings.theme).editor;
				QStringList lines;
				lines << QStringLiteral("<b>%1</b> · 系统%2")
					.arg(routine->name.toHtmlEscaped(),
						routine->kind == QLatin1String("task")
							? QStringLiteral("任务") : QStringLiteral("函数"));
				if (!routine->signature.isEmpty())
					lines << highlightedHoverFragment(routine->signature, editor);
				QString returnLine = routine->returnType;
				if (returnLine.isEmpty())
					returnLine = routine->kind == QLatin1String("task")
						? QStringLiteral("无（task）") : QStringLiteral("void");
				lines << QStringLiteral(
					"返回类型：<span style=\"font-family:monospace\">%1</span>")
					.arg(returnLine.toHtmlEscaped());
				// 码值型返回（0/1、EOF、计数、错误码）单独说明，避免只看到 int 猜含义。
				if (!routine->returnNote.isEmpty()) {
					lines << QStringLiteral("返回值：%1")
						.arg(routine->returnNote.toHtmlEscaped());
				}
				if (!routine->summary.isEmpty()) {
					lines << QStringLiteral("<i style=\"color:%1\">用途：%2</i>")
						.arg(colors.comment.name(), routine->summary.toHtmlEscaped());
				}
				m_hoverMethodLinks.clear();
				m_hoverDefinitionFile.clear();
				m_hoverDefinitionLine = -1;
				m_hoverHtmlCompact = lines.join(QStringLiteral("<br/>"));
				m_hoverHtmlExpanded = m_hoverHtmlCompact;
				ensureHoverTooltip();
				m_hoverTooltip->showHtml(m_hoverHtmlCompact, globalPos, colors.background,
					colors.selection, colors.foreground, colors.lineNumberFore);
				return;
			}
		}
	}
	const hdl::SymbolLocation location = resolveSymbol(editor, symbol, position, macro);
	if (!location.found()) {
		// 内建方法没有声明可跳：只在 `接收者.方法` 的位置按表提示。
		bool memberAccess = false;
		if (!macro && position > 0) {
			const QByteArray bytes = editor->documentText().toUtf8();
			int p = std::clamp(position, 0, static_cast<int>(bytes.size())) - 1;
			while (p >= 0 && (bytes.at(p) == ' ' || bytes.at(p) == '\t'))
				--p;
			memberAccess = p >= 0 && bytes.at(p) == '.';
		}
		if (memberAccess) {
			if (const hdl::BuiltinMethod *method = hdl::findBuiltinMethod(symbol)) {
				const EditorThemeColors &colors = themeById(m_settings.theme).editor;
				auto category = [](const QString &receiver) {
					QStringList parts;
					for (const QString &token : receiver.split(QLatin1Char('/'))) {
						if (token == QLatin1String("string"))
							parts << QStringLiteral("字符串");
						else if (token == QLatin1String("array"))
							parts << QStringLiteral("数组");
						else if (token == QLatin1String("queue"))
							parts << QStringLiteral("队列");
						else if (token == QLatin1String("associative"))
							parts << QStringLiteral("关联数组");
						else if (token == QLatin1String("enum"))
							parts << QStringLiteral("枚举");
						else if (token == QLatin1String("class"))
							parts << QStringLiteral("类");
						else if (token == QLatin1String("process"))
							parts << QStringLiteral("进程");
						else if (token == QLatin1String("mailbox"))
							parts << QStringLiteral("邮箱");
						else if (token == QLatin1String("semaphore"))
							parts << QStringLiteral("信号量");
						else if (token == QLatin1String("event"))
							parts << QStringLiteral("事件");
						else if (token == QLatin1String("covergroup"))
							parts << QStringLiteral("覆盖组");
					}
					return parts.isEmpty() ? QStringLiteral("内建") : parts.join('/');
				};
				const bool stringMethod = method->receiver.startsWith(QLatin1String("string"));
				QStringList lines;
				lines << QStringLiteral("<b>%1</b> · %2方法")
					.arg(method->name.toHtmlEscaped(), category(method->receiver));
				lines << highlightedHoverFragment(
					(stringMethod ? QStringLiteral("string ") : QString()) + method->signature,
					editor);
				QString returnLine = method->returnType;
				if (returnLine.isEmpty())
					returnLine = QStringLiteral("无（void）");
				else if (returnLine == QLatin1String("element"))
					returnLine = QStringLiteral("元素类型");
				else if (returnLine == QLatin1String("enum/int"))
					returnLine = QStringLiteral("枚举值/下标");
				else if (returnLine == QLatin1String("class handle"))
					returnLine = QStringLiteral("类句柄");
				lines << QStringLiteral(
					"返回类型：<span style=\"font-family:monospace\">%1</span>")
					.arg(returnLine.toHtmlEscaped());
				if (!method->summary.isEmpty()) {
					lines << QStringLiteral("<i style=\"color:%1\">%2</i>")
						.arg(colors.comment.name(), method->summary.toHtmlEscaped());
				}
				m_hoverMethodLinks.clear();
				m_hoverDefinitionFile.clear();
				m_hoverDefinitionLine = -1;
				m_hoverHtmlCompact = lines.join(QStringLiteral("<br/>"));
				m_hoverHtmlExpanded = m_hoverHtmlCompact;
				ensureHoverTooltip();
				m_hoverTooltip->showHtml(m_hoverHtmlCompact, globalPos, colors.background,
					colors.selection, colors.foreground, colors.lineNumberFore);
				return;
			}
		}
		return;
	}

	QStringList lines;
	QStringList expandedLines;
	auto addLine = [&](const QString &line) {
		lines << line;
		expandedLines << line;
	};
	addLine(QStringLiteral("<b>%1</b> · %2").arg(location.symbol.toHtmlEscaped(),
		hdl::symbolKindLabel(location.kind)));
	if (location.kind == hdl::SymbolKind::Port && !location.context.isEmpty())
		addLine(QStringLiteral("所属模块：%1").arg(location.context.toHtmlEscaped()));
	else if (location.kind == hdl::SymbolKind::InterfaceSignal && !location.context.isEmpty())
		addLine(QStringLiteral("所属接口：%1").arg(location.context.toHtmlEscaped()));
	else if (location.kind == hdl::SymbolKind::Instance && !location.context.isEmpty())
		addLine(QStringLiteral("实例类型：%1").arg(location.context.toHtmlEscaped()));
	else if (location.kind == hdl::SymbolKind::Routine && !location.context.isEmpty())
		addLine(QStringLiteral("所属：%1").arg(location.context.toHtmlEscaped()));
	else if (location.kind == hdl::SymbolKind::Macro)
		addLine(QStringLiteral("值：%1").arg(location.detail.toHtmlEscaped()));
	m_hoverMethodLinks.clear();
	m_hoverDefinitionFile.clear();
	m_hoverDefinitionLine = -1;
	m_hoverHtmlCompact.clear();
	m_hoverHtmlExpanded.clear();
	const uvm::UvmClass *methodClass = nullptr;
	const uvm::Method *method = nullptr;
	if (location.kind == hdl::SymbolKind::UvmMethod && position >= 0) {
		const int line = editor->lineAtPosition(position);
		const QString className = classContextAt(
		analysisTextForFile(editor->documentText(), editor->filePath()), line);
		const uvm::UvmClass *owner = m_uvmIndex.findClass(className, editor->filePath());
		if (owner) {
			for (const uvm::UvmClass *candidate : m_uvmIndex.classChain(owner)) {
				for (const uvm::Method &item : candidate->methods) {
					if (item.name == symbol) {
						method = &item;
						methodClass = candidate;
						break;
					}
				}
				if (method)
					break;
			}
		}
		// 站在类外实现行时没有类上下文：按定义行反查所属类与声明。
		if (!method) {
			const uvm::MethodDefinitionHit hit = m_uvmIndex.methodDefinitionAt(
				editor->filePath(), line);
			if (hit.owner && hit.method) {
				method = hit.method;
				methodClass = hit.owner;
			}
		}
	}

	QString detailLine = location.detail;
	QString returnType = location.returnType;
	QString routineKind = location.routineKind;
	if (method && methodClass && !method->signature.isEmpty()) {
		QString signature = method->signature;
		const int open = signature.indexOf(QLatin1Char('('));
		const int namePos = signature.lastIndexOf(symbol, open < 0 ? signature.size() - 1 : open);
		if (namePos >= 0)
			signature.insert(namePos, methodClass->name + QStringLiteral("::"));
		detailLine = signature;
		returnType = method->returnType;
		routineKind = method->kind;
	}
	if (location.kind != hdl::SymbolKind::Macro && !detailLine.isEmpty())
		addLine(highlightedHoverFragment(detailLine, editor));
	if (location.kind == hdl::SymbolKind::Routine
		|| (location.kind == hdl::SymbolKind::UvmMethod && method)) {
		QString returnLine;
		if (!returnType.isEmpty())
			returnLine = returnType;
		else if (routineKind == QLatin1String("task"))
			returnLine = QStringLiteral("无（task）");
		else if (symbol == QLatin1String("new"))
			returnLine = QStringLiteral("构造函数（类句柄）");
		else if (routineKind == QLatin1String("function"))
			returnLine = QStringLiteral("void");
		if (!returnLine.isEmpty()) {
			addLine(QStringLiteral("返回类型：<span style=\"font-family:monospace\">%1</span>")
				.arg(returnLine.toHtmlEscaped()));
		}
	}
	if (method && methodClass && method->hasDefinition()) {
		const Theme &uiTheme = themeById(m_settings.theme);
		const QColor linkColor = uiTheme.customPalette
			? uiTheme.palette.color(QPalette::Link)
			: QApplication::palette().color(QPalette::Link);
		m_hoverDefinitionFile = method->definitionFile;
		m_hoverDefinitionLine = method->definitionLine;
		addLine(QStringLiteral("<a href=\"svedit-impl:0\" style=\"color:%1\">实现：%2:%3</a>")
			.arg(linkColor.name(), QFileInfo(method->definitionFile).fileName())
			.arg(method->definitionLine + 1));
	}

	const EditorThemeColors &colors = themeById(m_settings.theme).editor;

	if (location.line >= 0) {
		QString where = QStringLiteral("第 %1 行").arg(location.line + 1);
		if (!location.file.isEmpty()) {
			const QString currentPath = currentDocument() ? currentDocument()->filePath() : QString();
			if (canonicalPath(location.file) != canonicalPath(currentPath))
				where = QStringLiteral("%1:%2").arg(QFileInfo(location.file).fileName())
					.arg(location.line + 1);
		}
		addLine(where);
	}

	// 同名模块重复定义时说明用的是哪一份、还有几份候选：约定是「第一个 wins」，但不该静默。
	const QString duplicateNote = duplicateModuleNoteFor(location);
	if (!duplicateNote.isEmpty())
		addLine(QStringLiteral("<span style=\"color:%1\">%2</span>")
			.arg(colors.lineNumberFore.name(), duplicateNote.toHtmlEscaped()));

	// 方法重写：父类方法名做成可点击链接，点击直达父类声明；子类只给数量。
	if (method && methodClass) {
		const QVector<uvm::MethodRef> bases = m_uvmIndex.overriddenMethods(*methodClass,
			symbol);
		if (!bases.isEmpty()) {
			const Theme &uiTheme = themeById(m_settings.theme);
			const QColor linkColor = uiTheme.customPalette
				? uiTheme.palette.color(QPalette::Link)
				: QApplication::palette().color(QPalette::Link);
			m_hoverMethodLinks = bases;
			QStringList rows;
			rows.reserve(bases.size());
			for (int i = 0; i < bases.size(); ++i) {
				const uvm::MethodRef &base = bases.at(i);
				QString text = base.className + QStringLiteral("::") + base.methodName
					+ QStringLiteral("()");
				if (const uvm::UvmClass *baseClass = m_uvmIndex.findClass(base.className,
						base.file)) {
					if (const uvm::Method *baseMethod = m_uvmIndex.methodAtLine(*baseClass,
							base.line)) {
						const QString &signature = baseMethod->signature;
						const int open = signature.indexOf(QLatin1Char('('));
						const int close = signature.lastIndexOf(QLatin1Char(')'));
						if (open >= 0 && close > open) {
							text = base.className + QStringLiteral("::") + base.methodName
								+ signature.mid(open, close - open + 1);
						}
					}
				}
				rows << QStringLiteral(
					"&nbsp;&nbsp;&nbsp;&nbsp;<a href=\"svedit-method:%1\" "
					"style=\"color:%2\">%3</a>")
					.arg(i).arg(linkColor.name(), text.toHtmlEscaped());
			}
			addLine(QStringLiteral("<span style=\"color:%1\">重写</span>")
				.arg(colors.lineNumberFore.name()));
			for (int i = 0; i < rows.size() && i < 3; ++i)
				lines << rows.at(i);
			if (rows.size() > 3) {
				lines << QStringLiteral(
					"&nbsp;&nbsp;&nbsp;&nbsp;<a href=\"svedit-expand:1\" "
					"style=\"color:%1\">…</a>").arg(linkColor.name());
			}
			expandedLines += rows;
		}
		const int derived = m_uvmIndex.overridingMethods(*methodClass, symbol).size();
		if (derived > 0)
			addLine(QStringLiteral("子类重写：%1 个（右键方法名可跳转）").arg(derived));
	}

	// 悬停行上的注释：上一行纯注释在最前，其次是符号右侧的 // 与 /* */（可跨行）。
	const int hoverLine = editor->lineAtPosition(position);
	QStringList commentRows;
	if (hoverLine >= 0) {
		const QString above = editor->commentLineAbove(hoverLine);
		if (!above.isEmpty()) {
			const QString aboveHtml = above.toHtmlEscaped().replace(QLatin1Char('\n'),
				QStringLiteral("<br/>"));
			commentRows << QStringLiteral(
				"<span style=\"color:%1\">上一行</span>&nbsp;&nbsp;<i style=\"color:%2\">%3</i>")
				.arg(colors.lineNumberFore.name(), colors.comment.name(), aboveHtml);
		}
		const int afterSymbol = position + symbol.toUtf8().size();
		for (const QString &comment : editor->trailingComments(hoverLine, afterSymbol)) {
			const QString commentHtml = comment.toHtmlEscaped().replace(QLatin1Char('\n'),
				QStringLiteral("<br/>"));
			commentRows << QStringLiteral(
				"<span style=\"color:%1\">行尾</span>&nbsp;&nbsp;<i style=\"color:%2\">%3</i>")
				.arg(colors.lineNumberFore.name(), colors.comment.name(), commentHtml);
		}
	}

	// 例程名的声明处注释：从调用处悬停时也要能看到定义上的注释。
	const int declarationLine = method ? method->line : location.line;
	const bool declarationInThisFile = location.file.isEmpty()
		|| canonicalPath(location.file) == canonicalPath(editor->filePath());
	if ((location.kind == hdl::SymbolKind::Routine
			|| (location.kind == hdl::SymbolKind::UvmMethod && method))
		&& declarationInThisFile && declarationLine >= 0
		&& declarationLine != hoverLine) {
		const QString above = editor->commentLineAbove(declarationLine);
		if (!above.isEmpty()) {
			const QString aboveHtml = above.toHtmlEscaped().replace(QLatin1Char('\n'),
				QStringLiteral("<br/>"));
			commentRows << QStringLiteral(
				"<span style=\"color:%1\">声明注释</span>&nbsp;&nbsp;<i style=\"color:%2\">%3</i>")
				.arg(colors.lineNumberFore.name(), colors.comment.name(), aboveHtml);
		}
		const QByteArray documentBytes = editor->documentText().toUtf8();
		int lineStart = 0;
		for (int i = 0; i < declarationLine; ++i) {
			const int newline = documentBytes.indexOf('\n', lineStart);
			if (newline < 0)
				break;
			lineStart = newline + 1;
		}
		const QStringList documentLines = editor->documentText().split(QLatin1Char('\n'));
		const QString declarationText = documentLines.value(declarationLine);
		const int nameIndex = hdl::indexOfIdentifier(declarationText, symbol);
		if (nameIndex >= 0) {
			const int afterName = lineStart
				+ declarationText.left(nameIndex).toUtf8().size() + symbol.toUtf8().size();
			for (const QString &comment : editor->trailingComments(declarationLine, afterName)) {
				const QString commentHtml = comment.toHtmlEscaped().replace(QLatin1Char('\n'),
					QStringLiteral("<br/>"));
				commentRows << QStringLiteral(
					"<span style=\"color:%1\">声明行尾</span>&nbsp;&nbsp;<i style=\"color:%2\">%3</i>")
					.arg(colors.lineNumberFore.name(), colors.comment.name(), commentHtml);
			}
		}
	}
	if (!commentRows.isEmpty()) {
		addLine(QStringLiteral("<hr/>"));
		lines += commentRows;
		expandedLines += commentRows;
	}

	m_hoverHtmlCompact = lines.join(QStringLiteral("<br/>"));
	m_hoverHtmlExpanded = expandedLines.join(QStringLiteral("<br/>"));

	ensureHoverTooltip();
	m_hoverTooltip->showHtml(m_hoverHtmlCompact, globalPos,
		colors.background, colors.selection, colors.foreground, colors.lineNumberFore);
}

void MainWindow::ensureHoverTooltip() {
	if (m_hoverTooltip)
		return;
	m_hoverTooltip = new HoverTooltip(this);
	connect(m_hoverTooltip, &HoverTooltip::linkActivated, this, [this](const QUrl &url) {
		const QString scheme = url.scheme();
		if (scheme == QLatin1String("svedit-dump-map")) {
			handleDumpMapLink(url);
			return;
		}
		if (scheme == QLatin1String("svedit-expand")) {
			m_hoverTooltip->updateHtml(m_hoverHtmlExpanded);
			return;
		}
		if (scheme == QLatin1String("svedit-implicit-fix")
			|| scheme == QLatin1String("svedit-implicit-fix-all")
			|| scheme == QLatin1String("svedit-implicit-off")) {
			EditorView *editor = currentEditor();
			if (!editor)
				return;
			m_hoverTooltip->dismiss();
			if (scheme == QLatin1String("svedit-implicit-off")) {
				editor->setImplicitMarksEnabled(false);
				onNotice(QStringLiteral("当前文件不再标记隐式线网（视图菜单可恢复）"));
				return;
			}
			const QStringList names = scheme == QLatin1String("svedit-implicit-fix")
				? QStringList{QUrl::fromPercentEncoding(url.path().toUtf8())}
				: QStringList();
			const int inserted = editor->declareImplicitNets(names);
			onNotice(inserted > 0
				? QStringLiteral("已补 %1 条 wire 声明（默认 1-bit，请按实际补位宽）").arg(inserted)
				: QStringLiteral("没有需要补的隐式线网"));
			return;
		}
		if (scheme == QLatin1String("svedit-impl")) {
			if (m_hoverDefinitionFile.isEmpty() || m_hoverDefinitionLine < 0)
				return;
			m_hoverTooltip->dismiss();
			jumpToLocation(m_hoverDefinitionFile, m_hoverDefinitionLine);
			return;
		}
		if (scheme != QLatin1String("svedit-method"))
			return;
		bool ok = false;
		const int index = url.path().toInt(&ok);
		if (!ok || index < 0 || index >= m_hoverMethodLinks.size())
			return;
		const uvm::MethodRef ref = m_hoverMethodLinks.at(index);
		m_hoverTooltip->dismiss();
		jumpToUvmMethod(ref);
	});
}

void MainWindow::showImplicitNetHover(EditorView *editor, const QString &name,
	const QPoint &globalPos) {
	if (m_hoverTooltip && m_hoverTooltip->pinned())
		return;
	const Theme &theme = themeById(m_settings.theme);
	const EditorThemeColors &colors = theme.editor;
	const QVector<hdl::HdlImplicitNet> nets = editor->implicitNets();
	QStringList occurrences;
	int sameName = 0;
	for (const hdl::HdlImplicitNet &net : nets) {
		if (net.name != name)
			continue;
		++sameName;
		if (occurrences.size() >= 4)
			continue;
		occurrences << QStringLiteral("· %1%2（第 %3 行）")
			.arg(net.instance.toHtmlEscaped(),
				net.port.isEmpty() ? QString()
					: QStringLiteral(" .%1").arg(net.port.toHtmlEscaped()),
				QString::number(net.line + 1));
	}
	const QString noticeColor = semanticColorHtml(SemanticTier::Notice);
	QStringList lines;
	lines << QStringLiteral("<b>%1</b> · <span style=\"color:%2\">提示 隐式线网（未声明）</span>")
		.arg(name.toHtmlEscaped(), noticeColor);
	for (const QString &line : occurrences)
		lines << line;
	if (sameName > occurrences.size())
		lines << QStringLiteral("… 另有 %1 处").arg(sameName - occurrences.size());
	lines << QStringLiteral("<span style=\"color:%1\">本文件共 %2 处隐式线网；"
		"默认按 1-bit wire 处理，子模块端口更宽时会截断。</span>")
		.arg(colors.lineNumberFore.name())
		.arg(nets.size());
	const QColor linkColor = theme.customPalette
		? theme.palette.color(QPalette::Link)
		: QApplication::palette().color(QPalette::Link);
	auto link = [&linkColor](const QString &scheme, const QString &target,
		const QString &label) {
		return QStringLiteral("<a href=\"%1:%2\" style=\"color:%3\">%4</a>")
			.arg(scheme, target, linkColor.name(), label.toHtmlEscaped());
	};
	lines << link(QStringLiteral("svedit-implicit-fix"), name,
		QStringLiteral("补上 wire 声明（这一处）"))
		+ QStringLiteral("　")
		+ link(QStringLiteral("svedit-implicit-fix-all"), QStringLiteral("all"),
			QStringLiteral("补上 wire 声明（本文件全部）"));
	lines << link(QStringLiteral("svedit-implicit-off"), QStringLiteral("off"),
		QStringLiteral("本文件不标记"));
	m_hoverMethodLinks.clear();
	m_hoverHtmlCompact = lines.join(QStringLiteral("<br/>"));
	m_hoverHtmlExpanded = m_hoverHtmlCompact;
	ensureHoverTooltip();
	m_hoverTooltip->showHtml(m_hoverHtmlCompact, globalPos,
		colors.background, colors.selection, colors.foreground, colors.lineNumberFore);
}

void MainWindow::showNumberTooltip(EditorView *editor, const QString &token,
	const QPoint &globalPos) {
	if (m_hoverTooltip && m_hoverTooltip->pinned())
		return;
	const num::NumberInfo info = num::parseVerilogNumber(token);
	if (!info.valid)
		return;
	QStringList lines;
	QString title = QStringLiteral("<b>%1</b> · 原始：%2")
		.arg(info.token.toHtmlEscaped(), num::baseLabel(info.originalBase));
	if (info.width >= 0)
		title += QStringLiteral(" · 宽 %1 位").arg(info.width);
	if (info.signedLiteral)
		title += QStringLiteral(" · 有符号");
	lines << title;
	if (info.hasUnknown) {
		lines << QStringLiteral("含 x/z/? 位，无法换算为具体数值");
	} else if (info.tooLarge) {
		lines << QStringLiteral("数值超过 128 位，暂不显示进制换算");
	} else {
		const QString binary = num::formatUnsigned(info.value, 2);
		lines << QStringLiteral("二进制：<span style=\"font-family:monospace\">%1</span>")
			.arg(num::formatBinaryGrouped(binary).toHtmlEscaped());
		lines << QStringLiteral("八进制：<span style=\"font-family:monospace\">%1</span>")
			.arg(num::formatUnsigned(info.value, 8).toHtmlEscaped());
		lines << QStringLiteral("十进制：<span style=\"font-family:monospace\">%1</span>")
			.arg(num::formatUnsigned(info.value, 10).toHtmlEscaped());
		lines << QStringLiteral("十六进制：<span style=\"font-family:monospace\">%1</span>")
			.arg(num::formatUnsigned(info.value, 16).toHtmlEscaped());
	}
	QToolTip::showText(globalPos + QPoint(4, 18), lines.join(QStringLiteral("<br/>")),
		editor, QRect(), 6000);
}

void MainWindow::showDumpFieldTooltip(EditorView *editor, int bytePosition,
	const QPoint &globalPos, bool pinned) {
	if (!editor)
		return;
	const DumpCacheEntry *cache = dumpCacheFor(editor);
	if (!cache || !cache->structure.valid()) {
		if (m_hoverTooltip && !m_hoverTooltip->pinned())
			m_hoverTooltip->dismiss();
		return;
	}
	const QString &text = cache->text;
	const QByteArray utf8 = text.toUtf8();
	const int clamped = std::clamp(bytePosition, 0, static_cast<int>(utf8.size()));
	// Scintilla 给的是 UTF-8 字节位置；describe 的头部注释与数据行按 UTF-16 下标定位。
	const int charPosition = QString::fromUtf8(utf8.left(clamped)).size();
	// 自动学习（按叶子数/位宽唯一确定的行）打底，设置里的用户映射优先。
	QMap<QString, QString> mapping = cache->learned;
	const QString keyPrefix = cache->structure.name + QLatin1Char('|');
	for (auto it = m_settings.dumpCmdBranchMap.constBegin();
		it != m_settings.dumpCmdBranchMap.constEnd(); ++it) {
		if (it.key().startsWith(keyPrefix))
			mapping.insert(it.key().mid(keyPrefix.size()), it.value());
	}
	const dump::Description description = dump::describe(text, cache->structure,
		charPosition, mapping);
	if (!description.valid) {
		if (m_hoverTooltip && !m_hoverTooltip->pinned())
			m_hoverTooltip->dismiss();
		return;
	}

	const Theme &theme = themeById(m_settings.theme);
	const EditorThemeColors &colors = theme.editor;
	const QString muted = colors.lineNumberFore.name();
	const QColor linkColor = theme.customPalette
		? theme.palette.color(QPalette::Link)
		: QApplication::palette().color(QPalette::Link);
	auto mono = [](const QString &value) {
		return QStringLiteral("<span style=\"font-family:monospace\">%1</span>")
			.arg(value.toHtmlEscaped());
	};
	// token 是定宽十六进制；纯十六进制且不超过 64 位时补十进制（≤32 位再补二进制）。
	auto valueDetail = [](const QString &raw, int bits) {
		bool allHex = !raw.isEmpty();
		for (const QChar ch : raw) {
			if (!((ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
				|| (ch >= QLatin1Char('a') && ch <= QLatin1Char('f'))
				|| (ch >= QLatin1Char('A') && ch <= QLatin1Char('F')))) {
				allHex = false;
				break;
			}
		}
		if (!allHex)
			return QStringLiteral("（含 X 未知位）");
		if (bits > 64)
			return QString();
		bool ok = false;
		const quint64 value = raw.toULongLong(&ok, 16);
		if (!ok)
			return QString();
		QString detail = QStringLiteral(" · 十进制 %1").arg(value);
		if (bits <= 32)
			detail += QStringLiteral(" · 二进制 %1").arg(QString::number(value, 2));
		return detail;
	};

	QStringList lines;
	if (description.kind == dump::Description::HeaderField) {
		QString title = QStringLiteral("<b>%1</b>").arg(description.path.toHtmlEscaped());
		if (description.container)
			title += QStringLiteral("（容器）");
		if (description.bits > 0)
			title += QStringLiteral(" · %1 位").arg(description.bits);
		lines << title;
		lines << mono(description.declText);
		lines << QStringLiteral("<span style=\"color:%1\">头部声明 · 第 %2 行</span>")
			.arg(muted)
			.arg(description.line + 1);
	} else if (description.kind == dump::Description::DataAddr) {
		lines << QStringLiteral("<b>地址 %1</b>").arg(description.addr.toHtmlEscaped());
		lines << QStringLiteral("<span style=\"color:%1\">数据行的 @地址；同一地址下的 token"
			"按头部字段顺序排列</span>").arg(muted);
		if (!description.annotation.isEmpty())
			lines << mono(description.annotation);
	} else if (description.kind == dump::Description::DataAnnotation) {
		const QString key = description.path;
		lines << QStringLiteral("<b>注解 %1</b>%2")
			.arg(key.toHtmlEscaped(),
				key.isEmpty() ? QString() : QStringLiteral(" · ") + mono(description.rawValue));
		if (!description.annotation.isEmpty())
			lines << mono(description.annotation);
		lines << QStringLiteral("<span style=\"color:%1\">第 %2 行 · 地址 %3</span>")
			.arg(muted)
			.arg(description.line + 1)
			.arg(description.addr.toHtmlEscaped());
	} else {
		// 撞数未定分支时 path 为空：标题留给下面的“值 …”行，避免一行空白。
		if (!description.path.isEmpty()) {
			QString title = QStringLiteral("<b>%1</b>")
				.arg(description.path.toHtmlEscaped());
			// union 分支叶子的 path 已以分支名开头，不再重复。
			if (!description.branch.isEmpty()
				&& !description.path.startsWith(description.branch + QStringLiteral(" › "))
				&& description.path != description.branch) {
				title += QStringLiteral(" · 分支 %1")
					.arg(description.branch.toHtmlEscaped());
			}
			lines << title;
		}
		if (description.bits > 0) {
			lines << QStringLiteral("位宽 %1 位 · 位区间 [%2…%3]")
				.arg(description.bits)
				.arg(description.bitStart)
				.arg(description.bitEnd);
		}
		lines << QStringLiteral("值 %1%2")
			.arg(mono(description.rawValue),
				valueDetail(description.rawValue, description.bits));
		if (description.ambiguous) {
			const QString cmdLabel = description.cmdName.isEmpty()
				? QStringLiteral("Cmd") : description.cmdName;
			lines << QStringLiteral("<span style=\"color:%1\">%2 = %3 撞多个 union 分支：%4"
				"；可指定映射后自动记住</span>")
				.arg(semanticColorHtml(SemanticTier::Warning),
					cmdLabel.toHtmlEscaped(),
					mono(description.cmdValue),
					description.candidateBranches.join(QStringLiteral(" / ")).toHtmlEscaped());
			QUrl url;
			url.setScheme(QStringLiteral("svedit-dump-map"));
			QUrlQuery query;
			query.addQueryItem(QStringLiteral("struct"), cache->structure.name);
			query.addQueryItem(QStringLiteral("cmd"), description.cmdValue);
			query.addQueryItem(QStringLiteral("name"), description.cmdName);
			for (const QString &branch : description.candidateBranches)
				query.addQueryItem(QStringLiteral("cand"), branch);
			url.setQuery(query);
			lines << QStringLiteral("<a href=\"%1\" style=\"color:%2\">指定 Cmd → 分支映射…</a>")
				.arg(QString::fromLatin1(url.toEncoded()), linkColor.name());
		}
		QString footer = QStringLiteral("第 %1 行").arg(description.line + 1);
		if (description.column > 0) {
			footer += QStringLiteral(" · 第 %1 列")
				.arg(description.column - 1 + m_settings.dumpColumnBase);
		}
		footer += QStringLiteral(" · 地址 %1 · 结构体 %2")
			.arg(description.addr.toHtmlEscaped(), cache->structure.name.toHtmlEscaped());
		lines << QStringLiteral("<span style=\"color:%1\">%2</span>").arg(muted, footer);
		if (!description.annotation.isEmpty())
			lines << mono(description.annotation);
	}

	m_dumpTooltipEditor = editor;
	m_dumpTooltipPosition = bytePosition;
	m_dumpTooltipGlobal = globalPos;
	ensureHoverTooltip();
	m_hoverTooltip->showHtml(lines.join(QStringLiteral("<br/>")), globalPos,
		colors.background, colors.selection, colors.foreground, colors.lineNumberFore, pinned);
}

const MainWindow::DumpCacheEntry *MainWindow::dumpCacheFor(EditorView *editor) {
	if (!editor)
		return nullptr;
	const QString text = editor->documentText();
	auto it = m_dumpCaches.find(editor);
	if (it != m_dumpCaches.end() && it->text == text)
		return &it.value();
	DumpCacheEntry entry;
	entry.text = text;
	entry.structure = dump::parseStructure(text);
	if (entry.structure.valid())
		entry.learned = dump::learnCmdBranches(entry.structure, text);
	it = m_dumpCaches.insert(editor, entry);
	return &it.value();
}

void MainWindow::handleDumpMapLink(const QUrl &url) {
	const QUrlQuery query(url);
	const QString structName = query.queryItemValue(QStringLiteral("struct"));
	const QString cmdValue = query.queryItemValue(QStringLiteral("cmd"));
	const QString cmdName = query.queryItemValue(QStringLiteral("name"));
	const QStringList candidates = query.allQueryItemValues(QStringLiteral("cand"),
		QUrl::FullyDecoded);
	if (structName.isEmpty() || cmdValue.isEmpty() || candidates.isEmpty())
		return;
	if (m_hoverTooltip)
		m_hoverTooltip->dismiss();
	promptDumpCmdBranch(structName, cmdName, cmdValue, candidates);
}

void MainWindow::promptDumpCmdBranch(const QString &structName, const QString &cmdName,
	const QString &cmdValue, const QStringList &candidates) {
	if (candidates.isEmpty())
		return;
	// 非阻塞 popup：链接点击发生在 QTextBrowser 的 mouseRelease 里，直接 exec
	// 会被同一次释放立即关掉（合成点击实测），交给事件循环后段再弹。
	auto *menu = new QMenu(this);
	menu->setAttribute(Qt::WA_DeleteOnClose);
	QAction *title = menu->addAction(QStringLiteral("Cmd %1 = %2：union 分支")
		.arg(cmdName.isEmpty() ? QStringLiteral("?") : cmdName, cmdValue));
	title->setEnabled(false);
	const QString key = structName + QLatin1Char('|') + cmdValue;
	const QString current = m_settings.dumpCmdBranchMap.value(key);
	for (const QString &branch : candidates) {
		QAction *action = menu->addAction(branch);
		action->setCheckable(true);
		action->setChecked(branch == current);
		connect(action, &QAction::triggered, this, [this, key, branch, structName, cmdValue] {
			m_settings.dumpCmdBranchMap.insert(key, branch);
			saveSettings();
			// 原提示固定/悬停中：按新映射原地刷新，用户不用重新点一次。
			if (m_dumpTooltipEditor && m_dumpTooltipPosition >= 0) {
				showDumpFieldTooltip(m_dumpTooltipEditor, m_dumpTooltipPosition,
					m_dumpTooltipGlobal, true);
			}
			onNotice(QStringLiteral("已记住 %1：Cmd %2 → %3")
				.arg(structName, cmdValue, branch));
		});
	}
	menu->popup(QCursor::pos());
}

QString MainWindow::textForSaving(EditorView *editor) const {
	if (!editor)
		return QString();
	QString text = editor->documentText();
	if (m_settings.tabConversion == QLatin1String("save"))
		text = tabsToSpaces(text, m_settings.tabWidth);
	return text;
}

void MainWindow::handleGvimFileCommand(EditorView *editor, const QString &command) {
	if (!editor || editor != currentEditor())
		return;
	DocumentService *document = currentDocument();
	if (!document)
		return;
	const int index = currentGlobalIndex();
	auto finish = [editor](const QString &message) {
		editor->gvimSetMessage(message);
	};
	if (command == "sp" || command == "split" || command == "vsp" || command == "vsplit") {
		const bool vertical = command.startsWith('v');
		if (m_secondaryTabs)
			m_editorSplit->setOrientation(vertical ? Qt::Horizontal : Qt::Vertical);
		else if (m_tabs->count() > 1 && activeTabs() == m_tabs)
			splitTab(currentTab(), vertical ? Qt::RightEdge : Qt::BottomEdge);
		else
			finish(QStringLiteral("分栏需要主窗口至少两个标签页"));
		return;
	}
	if (command == "only") {
		for (auto &tab : m_tabList) {
			if (m_secondaryTabs && tab.group == m_secondaryTabs)
				moveTabToGroup(&tab, m_tabs);
		}
		m_tabs->setCurrentWidget(editor);
		editor->setFocus();
		return;
	}
	if (command == QLatin1String("gvoff")) {
		editor->setGvimEnabled(false);
		updateGvimUi();
		return;
	}
	if (command == QLatin1String("w") || command == QLatin1String("wq")
		|| command == QLatin1String("x")) {
		if (command == QLatin1String("x") && !document->isDirty()) {
			if (index >= 0)
				closeTab(index, nullptr);
			return;
		}
		if (document->filePath().isEmpty()) {
			if (!saveDocumentAs(*document, editor)) {
				finish(QStringLiteral("E: 写入已取消"));
				return;
			}
		} else {
			saveFile();
		}
		if (document->isDirty()) {
			finish(QStringLiteral("E: 写入未完成"));
			return;
		}
		const QString name = document->filePath().isEmpty()
			? QStringLiteral("[No Name]") : QFileInfo(document->filePath()).fileName();
		finish(QStringLiteral("已写入 %1").arg(name));
		if ((command == QLatin1String("wq") || command == QLatin1String("x"))
			&& index >= 0) {
			closeTab(index, nullptr);
		}
		return;
	}
	if (command == QLatin1String("q") || command == QLatin1String("q!")) {
		const bool force = command.endsWith(QLatin1Char('!'));
		if (!force && document->isDirty()) {
			finish(QStringLiteral("E37: 有未保存修改（用 :q! 放弃）"));
			return;
		}
		if (index < 0)
			return;
		if (force) {
			discardSnapshotFor(index);
			removeTabAt(index);
		} else {
			closeTab(index, nullptr);
		}
		return;
	}
	if (command == QLatin1String("e") || command == QLatin1String("e!")) {
		const bool force = command.endsWith(QLatin1Char('!'));
		if (!force && document->isDirty()) {
			finish(QStringLiteral("E37: 有未保存修改（用 :e! 放弃并重载）"));
			return;
		}
		if (index >= 0 && reloadDocumentFromDisk(index, true))
			finish(QStringLiteral("已重新载入"));
		else
			finish(QStringLiteral("E: 重新载入失败"));
		return;
	}
}

void MainWindow::openEncodingRepair() {
	openEncodingRepairForDocument(currentDocument());
}

void MainWindow::openEncodingRepairForDocument(DocumentService *document) {
	if (!document)
		return;
	if (!document->isLossy()) {
		onNotice(QStringLiteral("当前文件没有非 UTF-8 字节"));
		return;
	}
	const int index = indexOfDocument(document);
	if (index < 0)
		return;
	if (index != currentGlobalIndex())
		activateTab(index);
	QPointer<EditorView> editor = m_tabList.at(index).editor;
	const LoadReport report = document->lastLoad();
	EncodingRepairDialog dialog(document->filePath(), report.encodingIssues, report.bytes,
		report.encodingIssuesTruncated, this);
	connect(&dialog, &EncodingRepairDialog::issueActivated, this,
		[this, editor](int line) {
			if (!editor)
				return;
			const int target = std::clamp(line - 1, 0, editor->lineCount() - 1);
			recordCurrentLocation();
			editor->gotoLine(target);
			editor->centerLine(target);
			recordCurrentLocation();
		});
	if (dialog.exec() != QDialog::Accepted)
		return;

	const QVector<EncodingRepairEdit> edits = dialog.edits();
	const QString backupPath = dialog.backupPath();
	QString error;
	QString warning;
	bool ok = document->repairAndSave(edits, backupPath, &error, false, &warning);
	if (!ok && error.contains(QStringLiteral("文件只读"))) {
		if (!promptReadOnlyForDocument(editor, document)) {
			onNotice(QStringLiteral("文件仍为只读，未修复"));
			return;
		}
		ok = document->repairAndSave(edits, backupPath, &error, false, &warning);
	}
	if (!ok && error.contains(QStringLiteral("磁盘版本已变化"))) {
		QMessageBox box(this);
		box.setIcon(QMessageBox::Warning);
		box.setWindowTitle(QStringLiteral("文件已被外部修改"));
		box.setText(QStringLiteral("%1\n\n要如何处理？").arg(error));
		QPushButton *reload = box.addButton(QStringLiteral("重新加载磁盘版本"),
			QMessageBox::DestructiveRole);
		QPushButton *overwrite = box.addButton(QStringLiteral("用修复结果覆盖"),
			QMessageBox::AcceptRole);
		QPushButton *cancel = box.addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
		box.setDefaultButton(cancel);
		box.exec();
		if (box.clickedButton() == reload) {
			reloadDocumentFromDisk(index, true);
			return;
		}
		if (box.clickedButton() == overwrite)
			ok = document->repairAndSave(edits, backupPath, &error, true, &warning);
		else
			return;
	}
	if (!ok) {
		QMessageBox box(this);
		box.setIcon(QMessageBox::Critical);
		box.setWindowTitle(QStringLiteral("修复失败"));
		box.setText(error);
		box.addButton(QStringLiteral("确定"), QMessageBox::AcceptRole);
		box.exec();
		return;
	}

	const int repaired = edits.size();
	const QString backupUsed = dialog.backupRequested() ? backupPath : QString();
	reloadDocumentFromDisk(index, true);
	QString message = QStringLiteral("已修复 %1 处编码问题并覆盖原文件").arg(repaired);
	if (!backupUsed.isEmpty())
		message += QStringLiteral("；原文件副本：%1").arg(backupUsed);
	if (!warning.isEmpty())
		message += QStringLiteral("；%1").arg(warning);
	onNotice(message);
}

void MainWindow::saveFile() {
	if (currentDocument() && currentDocument()->binaryPreview())
		return;
	DocumentService *document = currentDocument();
	EditorView *editor = currentEditor();
	if (!document || !editor)
		return;
	if (document->isLossy()) {
		openEncodingRepairForDocument(document);
		return;
	}
	if (document->filePath().isEmpty()) {
		saveDocumentAs(*document, editor);
		return;
	}

	if (p4::isReadOnly(document->filePath())
		&& !promptReadOnlyForDocument(editor, document)) {
		onNotice(QStringLiteral("文件只读，未保存"));
		return;
	}

	QString error;
	QString warning;
	if (!document->saveCurrent(textForSaving(editor), &error, false, &warning)) {
		if (error.contains(QStringLiteral("文件只读"))) {
			if (promptReadOnlyForDocument(editor, document)) {
				saveFile();
				return;
			}
			onNotice(QStringLiteral("文件仍为只读，未保存"));
			return;
		}
		if (error.contains(QStringLiteral("磁盘版本已变化"))) {
			// 外部修改冲突：显式给出重新加载/覆盖/取消三条路，默认不覆盖
			const QMessageBox::StandardButton choice = QMessageBox::question(this,
				QStringLiteral("文件已被外部修改"),
				QStringLiteral("%1\n\n要如何处理？\n· 放弃修改并重新加载磁盘版本\n· 用当前编辑器内容覆盖磁盘\n· 取消，保持未保存")
					.arg(error),
				QMessageBox::Discard | QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
			if (choice == QMessageBox::Yes) {
				QString forceError;
				QString forceWarning;
				if (document->saveCurrent(textForSaving(editor), &forceError, true, &forceWarning)) {
					editor->send(SCI_SETSAVEPOINT);
					document->markClean();
					m_analysisIndexStaleFiles.insert(QFileInfo(document->filePath()).absoluteFilePath());
					discardSnapshotFor(indexOfEditor(editor));
					updateTabPresentation(indexOfEditor(editor));
					updateTitle();
					onNotice(forceWarning.isEmpty() ? QStringLiteral("已按你的确认覆盖磁盘文件") : forceWarning);
					return;
				}
				QMessageBox::critical(this, QStringLiteral("保存失败"), forceError);
				return;
			}
			if (choice == QMessageBox::Discard) {
				const int reloadIndex = indexOfEditor(editor);
				if (reloadIndex >= 0 && reloadDocumentFromDisk(reloadIndex, true))
					onNotice(QStringLiteral("已重新加载磁盘版本"));
			}
			return;
		}
		QMessageBox::critical(this, QStringLiteral("保存失败"), error);
		return;
	}
	editor->send(SCI_SETSAVEPOINT);
	document->markClean();
	m_analysisIndexStaleFiles.insert(QFileInfo(document->filePath()).absoluteFilePath());
	discardSnapshotFor(indexOfEditor(editor));
	updateTabPresentation(indexOfEditor(editor));
	updateTitle();
	// 多硬链接告警：保存本身成功，但必须让用户知道链接关系已改变
	onNotice(warning.isEmpty() ? QStringLiteral("已保存: %1").arg(document->filePath()) : warning);
}

SessionState MainWindow::currentSessionState() const {
	SessionState state;
	if (m_hasProject)
		state.projectFile = project::canonicalHistoryPath(m_settings.projectFile);
	state.workspaceRoot = m_settings.workspaceRoot;
	const int current = currentGlobalIndex();
	for (int i = 0; i < m_tabList.size(); ++i) {
		const QString path = m_tabList[i].document->filePath();
		if (path.isEmpty())
			continue; // 未命名文档由恢复快照负责，不进会话
		SessionDocument entry;
		entry.filePath = path;
		entry.caret = static_cast<int>(m_tabList[i].editor->send(SCI_GETCURRENTPOS, 0, 0));
		entry.scrollLine = static_cast<int>(m_tabList[i].editor->send(SCI_GETFIRSTVISIBLELINE, 0, 0));
		// PDF 的纵向位置以零基页号记录，沿用会话中的 scrollLine。
		if (auto *view = m_tabList[i].editor->findChild<MediaPreview *>())
			if (m_tabList[i].document->binaryPreview())
				entry.scrollLine = view->pageIndex();
		entry.active = (i == current);
		state.documents.append(entry);
		if (entry.active)
			state.activeIndex = i;
	}
	return state;
}

void MainWindow::saveSession() {
	QString error;
	if (!m_session.save(currentSessionState(), &error))
		onNotice(QStringLiteral("会话保存失败：%1").arg(error));
}

void MainWindow::restoreSession() {
	if (m_sessionRestoreDone)
		return;
	m_sessionRestoreDone = true;

	QString error;
	const SessionState state = m_session.load(&error);
	if (!error.isEmpty())
		onNotice(error);

	// 先恢复项目：否则只有一堆游离文件，任务/层次/补全都处在“无项目”状态。
	if (!state.projectFile.isEmpty() && QFileInfo::exists(state.projectFile)) {
		const bool alreadyOpen = m_hasProject
			&& project::canonicalHistoryPath(m_settings.projectFile)
				== project::canonicalHistoryPath(state.projectFile);
		if (!alreadyOpen) {
			m_restoringSession = true;
			QString projectError;
			if (!openProject(state.projectFile, &projectError)) {
				onNotice(QStringLiteral("恢复项目失败：%1")
					.arg(projectError.isEmpty() ? state.projectFile : projectError));
			}
			m_restoringSession = false;
		}
	} else if (!state.workspaceRoot.isEmpty() && !m_hasProject
		&& QFileInfo(state.workspaceRoot).isDir()) {
		setWorkspaceRoot(state.workspaceRoot);
	}
	if (state.documents.isEmpty())
		return;

	// 启动时那个空白标签在批量恢复里没有意义。
	if (m_tabList.size() == 1 && currentDocument()
		&& currentDocument()->filePath().isEmpty() && !currentDocument()->isDirty()
		&& currentEditor() && currentEditor()->documentText().isEmpty()) {
		removeTabAt(0);
	}

	int lossyCount = 0;
	QStringList paths;
	for (const SessionDocument &entry : state.documents) {
		if (QFile::exists(entry.filePath))
			paths.append(entry.filePath);
	}
	const QVector<PreparedLoad> prepared = prepareLoads(paths);
	int preparedIndex = 0;
	m_batchOpening = true;
	for (const SessionDocument &entry : state.documents) {
		if (!QFile::exists(entry.filePath)) {
			onNotice(QStringLiteral("会话中的文件已不存在，已跳过：%1").arg(entry.filePath));
			continue;
		}
		const PreparedLoad &prep = prepared.at(preparedIndex++);
		if (!prep.report.ok) {
			onNotice(prep.report.error);
			continue;
		}
		const int index = addDocumentTab(entry.filePath);
		QString text;
		const LoadReport report = m_tabList[index].document->applyLoad(prep, &text);
		m_tabList[index].editor->setDocumentText(text);
		syncMediaPreview(m_tabList[index].editor, prep.raw);
		if (auto *view = m_tabList[index].editor->findChild<MediaPreview *>())
			view->restorePage(entry.scrollLine);
		refreshAutoLanguage(index);
		m_tabList[index].document->markClean();
		if (report.lossy) {
			++lossyCount;
			m_tabList[index].editor->setWriteProtected(true);
		}
		m_tabList[index].editor->send(SCI_SETSEL, entry.caret, entry.caret);
		// 恢复滚动位置：按目标行与当前首行的差值滚动（Scintilla 无“跳到指定顶行”消息）
		const int firstVisible = static_cast<int>(m_tabList[index].editor->send(SCI_GETFIRSTVISIBLELINE, 0, 0));
		m_tabList[index].editor->send(SCI_LINESCROLL, 0, entry.scrollLine - firstVisible);
		m_tabList[index].editor->send(SCI_SCROLLCARET, 0, 0);
		updateTabPresentation(index);
	}
	m_batchOpening = false;

	const bool activated = state.activeIndex >= 0
		&& state.activeIndex < m_tabList.size();
	if (activated)
		activateTab(state.activeIndex);
	if (!activated) {
		updateTitle();
		updateStatusBar();
		refreshOutline();
		refreshTasks();
		updateSearchSelectionAvailability();
	}
	saveSettings();
	onNotice(QStringLiteral("已恢复上次会话：%1 个文件").arg(m_tabList.size()));
	if (lossyCount > 0) {
		onNotice(QStringLiteral("其中 %1 个文件含非 UTF-8 字节，已只读打开；"
			"可用“文件 → 修复编码问题…”处理").arg(lossyCount));
	}
}

void MainWindow::offerRecovery() {
	QStringList errors;
	QVector<RecoveryRecord> records = m_recovery.list(&errors);
	if (!errors.isEmpty())
		onNotice(errors.join(QStringLiteral("; ")));
	// 只跳过仍由存活实例持有的快照；刚崩溃的快照即使只有几秒也照常恢复。
	// 用 PID + 进程启动时间判断，PID 被复用时不会把新进程误认为快照主人。
	int activeSkipped = 0;
	records = RecoveryStore::selectRecoverable(records, &activeSkipped);
	if (activeSkipped > 0) {
		onNotice(QStringLiteral("另有 %1 个恢复快照属于运行中的实例，已保留")
			.arg(activeSkipped));
	}
	if (records.isEmpty())
		return;

	QStringList lines;
	for (const RecoveryRecord &record : records)
		lines << QStringLiteral("· %1（%2 字）").arg(fileNameOrUntitled(record.filePath)).arg(record.content.size());

	const QMessageBox::StandardButton choice = QMessageBox::question(this,
		QStringLiteral("发现未保存的恢复快照"),
		QStringLiteral("上次异常退出时有未保存的文档：\n%1\n\n是否恢复为未保存修改？（不会自动写入源文件）")
			.arg(lines.join(QLatin1Char('\n'))),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);

	if (choice != QMessageBox::Yes) {
		// 只丢弃本次列出的快照，不动其他运行实例的活跃快照。
		for (const RecoveryRecord &record : records)
			m_recovery.remove(record.id);
		onNotice(QStringLiteral("已丢弃 %1 个恢复快照").arg(records.size()));
		return;
	}

	for (const RecoveryRecord &record : records) {
		const int index = addDocumentTab(record.filePath);
		m_tabList[index].editor->setDocumentText(record.content);
		refreshAutoLanguage(index);
		m_tabList[index].document->setDirty(true);
		// 不沿用旧 id：同一份快照可能被两个实例同时恢复，各自生成新 id 才不会互覆。
		m_tabList[index].recoveryId.clear();
		if (!record.filePath.isEmpty()) {
			// 恢复的标签未经 load()：从磁盘字节建立外部修改比对基准与
			// 行尾/BOM 记录，之后的保存才不会被默认 LF/无 BOM 编码覆写。
			m_tabList[index].document->adoptDiskBaseline();
		}
		updateTabPresentation(index);
		if (record.filePath.isEmpty() && m_tabList.at(index).group) {
			const int page = m_tabList.at(index).group->indexOf(m_tabList.at(index).editor);
			if (page >= 0)
				m_tabList.at(index).group->setTabToolTip(page,
					QStringLiteral("来自崩溃恢复（未命名）"));
		}
		m_recovery.remove(record.id);
	}
	onNotice(QStringLiteral("已恢复 %1 个文档为未保存修改").arg(records.size()));
}

QString MainWindow::newRecoveryId(const QString &filePath) const {
	// 命名与未命名标签都按标签分配：同一文件在两个实例里也不会写同一份快照。
	return (filePath.isEmpty() ? QStringLiteral("u-") : QStringLiteral("f-"))
		+ QUuid::createUuid().toString(QUuid::Id128);
}

void MainWindow::snapshotDirtyDocuments() {
	for (Tab &tab : m_tabList) {
		if (!tab.document->isDirty())
			continue;
		RecoveryRecord record;
		record.filePath = tab.document->filePath();
		record.displayName = fileNameOrUntitled(tab.document->filePath());
		record.content = tab.editor->documentText();
		if (tab.recoveryId.isEmpty())
			tab.recoveryId = newRecoveryId(record.filePath);
		record.id = tab.recoveryId;
		record.ownerToken = m_instanceToken;
		record.ownerPid = QCoreApplication::applicationPid();
		record.ownerStartTicks = RecoveryStore::currentProcessStartTicks();
		QString error;
		if (!m_recovery.writeSnapshot(record, &error)) {
			onNotice(QStringLiteral("恢复快照写入失败：%1").arg(error));
			return; // 本轮放弃，避免每 10 秒刷屏
		}
	}
}

void MainWindow::discardSnapshotFor(int index) {
	if (index < 0 || index >= m_tabList.size())
		return;
	const Tab &tab = m_tabList.at(index);
	if (tab.recoveryId.isEmpty())
		return;
	const QVector<RecoveryRecord> records = m_recovery.list();
	for (const RecoveryRecord &record : records) {
		// 只清理本实例写下的这一份；其他运行实例与旧崩溃快照必须保留到用户确认。
		if (record.ownerToken == m_instanceToken && record.id == tab.recoveryId)
			m_recovery.remove(record.id);
	}
}

bool MainWindow::ensurePinyinEngineLoaded() {
	// 仅个人词也会让 isReady() 为真；不能因此跳过首次启用的基础词库加载。
	if (!m_engine.sourcePath().isEmpty())
		return true;
	if (m_engineLoadAttempted)
		return false;
	m_engineLoadAttempted = true;

	QElapsedTimer loadTimer;
	loadTimer.start();
	const QString path = ResourcePaths::pinyinDictionaryFile();
	QString error;
	if (path.isEmpty()) {
		error = QStringLiteral("未找到内置词库文件");
	} else if (!m_engine.loadDictionary(path, &error)) {
		// error 已由引擎填写
	} else {
		QString userNote;
		const QString userPath = QDir(QFileInfo(SettingsStore::defaultPath()).absolutePath())
			.filePath(QStringLiteral("pinyin_user.tsv"));
		if (QFileInfo::exists(userPath)) {
			const int before = m_engine.entryCount();
			QString userError;
			if (m_engine.appendDictionary(userPath, &userError)) {
				userNote = QStringLiteral("；本地用户词库 %1 条")
					.arg(m_engine.entryCount() - before);
			} else {
				userNote = QStringLiteral("；本地用户词库加载失败：%1").arg(userError);
			}
		}
		onNotice(QStringLiteral("内置词库已就绪：%1 条%2")
			.arg(m_engine.entryCount()).arg(userNote));
		if (qEnvironmentVariableIsSet("SVEDIT_TIMING")) {
			fprintf(stderr, "TIMING pinyin-load %lldms entries=%d\n",
				static_cast<long long>(loadTimer.elapsed()), m_engine.entryCount());
			fflush(stderr);
		}
		return true;
	}

	onNotice(QStringLiteral("内置拼音不可用：%1").arg(error));
	return false;
}

void MainWindow::createFileTreePanel() {
	m_fileTree = new FileTreePanel(this);
	m_fileTree->setInputController(&m_input);
	m_fileTree->setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());

	m_fileTreeDock = new QDockWidget(QStringLiteral("文件树"), this);
	m_fileTreeDock->setObjectName(QStringLiteral("fileTreeDock"));
	m_fileTreeDock->setWidget(m_fileTree);
	m_fileTreeDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	m_fileTreeDock->toggleViewAction()->setText(QStringLiteral("文件树(&T)"));
	addDockWidget(Qt::LeftDockWidgetArea, m_fileTreeDock);
	// 五个面板都不要 dock 标题栏：浮动/关闭改由头行末尾的「⋯」菜单承担
	m_fileTree->setPanelDock(m_fileTreeDock);

	connect(m_fileTree, &FileTreePanel::fileActivated, this, [this](const QString &path) {
		navigateTo(path, 0, 0, true);
	});
	connect(m_fileTree, &FileTreePanel::openFolderRequested, this, &MainWindow::openFolderDialog);
	connect(m_fileTree, &FileTreePanel::upRequested, this, &MainWindow::workspaceUp);
	connect(m_fileTree, &FileTreePanel::backRequested, this, &MainWindow::workspaceBack);
	connect(m_fileTree, &FileTreePanel::forwardRequested, this, &MainWindow::workspaceForward);
	connect(m_fileTree, &FileTreePanel::openSelectedDirectoryRequested, this,
		&MainWindow::setWorkspaceRoot);
	connect(m_fileTree, &FileTreePanel::p4StateChanged, this, [this] {
		refreshReadOnlyState(currentDocument());
		updatePathBar();
	});
	connect(m_fileTree, &FileTreePanel::p4SyncRequested, this, &MainWindow::syncP4Path);
	connect(m_fileTree, &FileTreePanel::p4SyncRevisionRequested, this,
		&MainWindow::syncP4PathToRevision);
	connect(m_fileTree, &FileTreePanel::p4DiffRequested, this, &MainWindow::showP4Compare);
	connect(m_fileTree, &FileTreePanel::p4HistoryRequested, this, &MainWindow::showP4History);
	connect(m_fileTree, &FileTreePanel::p4SubmitRequested, this,
		&MainWindow::submitP4FromTree);
	connect(m_fileTree, &FileTreePanel::iconModeChanged, this, [this](bool icon) {
		if (m_actFileTreeIcons && m_actFileTreeIcons->isChecked() != icon) {
			const QSignalBlocker blocker(m_actFileTreeIcons);
			m_actFileTreeIcons->setChecked(icon);
		}
		if (m_settings.fileTreeIconMode == icon)
			return;
		m_settings.fileTreeIconMode = icon;
		saveSettings();
	});
	connect(m_fileTree, &FileTreePanel::columnVisibilityChanged, this,
		[this](const QStringList &hidden) {
			if (m_settings.fileTreeHiddenColumns == hidden)
				return;
			m_settings.fileTreeHiddenColumns = hidden;
			saveSettings();
		});
	connect(m_fileTree, &FileTreePanel::bookmarksChanged, this,
		[this](const QVector<DirectoryBookmark> &bookmarks) {
			if (m_settings.directoryBookmarks == bookmarks)
				return;
			m_settings.directoryBookmarks = bookmarks;
			saveSettings();
		});
	connect(m_fileTree, &FileTreePanel::bookmarkStripPreferredChanged, this,
		[this](bool preferred) {
			if (m_settings.fileTreeBookmarkStripPreferred == preferred)
				return;
			m_settings.fileTreeBookmarkStripPreferred = preferred;
			saveSettings();
		});
	connect(m_fileTree, &FileTreePanel::bookmarkMaxRowsChanged, this,
		[this](int rows) {
			if (m_settings.fileTreeBookmarkStripRows == rows)
				return;
			m_settings.fileTreeBookmarkStripRows = rows;
			saveSettings();
		});
	connect(m_fileTree, &FileTreePanel::addToProjectRequested, this,
		[this](const QString &path) {
			QString error;
			if (!addPathToProject(path, &error))
				QMessageBox::warning(this, QStringLiteral("添加到 svedit-project 失败"), error);
			else
				onNotice(QStringLiteral("%1：%2")
					.arg(QFileInfo(path).isDir()
						? QStringLiteral("已添加 include 搜索目录") : QStringLiteral("已添加到项目"),
						QFileInfo(path).fileName()));
		});
	connect(m_fileTree, &FileTreePanel::terminalRequested, this,
		[this](const QString &directory) { openTerminalAt(directory); });
	connect(m_fileTree, &FileTreePanel::gvimRequested, this, [this](const QString &path) {
		const int index = indexOfPath(path);
		const int line = index >= 0 && m_tabList.at(index).editor
			? m_tabList.at(index).editor->currentLine() + 1 : 1;
		openInGvim(path, line);
	});
	connect(m_fileTree, &FileTreePanel::trashModeChanged, this, [this](bool) {
		updateWorkspaceHistoryButtons();
		updatePathBar();
	});
	connect(m_fileTree, &FileTreePanel::externalModeChanged, this, [this](bool) {
		updateWorkspaceHistoryButtons();
		updatePathBar();
	});
	connect(m_fileTree, &FileTreePanel::compareFilesRequested, this,
		[this](const QStringList &paths) {
			if (paths.size() == 2)
				openCompare(paths.at(0), paths.at(1));
		});
	connect(m_fileTree, &FileTreePanel::compareWithActiveFileRequested, this,
		&MainWindow::compareWithActiveFile);
	connect(m_fileTree, &FileTreePanel::compareFoldersRequested, this,
		[this](const QStringList &paths) {
			if (paths.size() == 2)
				openFolderCompare(paths.at(0), paths.at(1));
		});
	connect(m_fileTree, &FileTreePanel::compareFolderWithOtherRequested, this,
		&MainWindow::compareFolderWithOther);
	connect(m_fileTree, &FileTreePanel::notice, this, &MainWindow::onNotice);
}

void MainWindow::createHierarchyPanel() {
	m_hierarchy = new HierarchyPanel(this);
	m_hierarchyDock = new QDockWidget(QStringLiteral("项目层次"), this);
	m_hierarchyDock->setObjectName(QStringLiteral("hierarchyDock"));
	m_hierarchyDock->setWidget(m_hierarchy);
	m_hierarchyDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	m_hierarchyDock->toggleViewAction()->setText(QStringLiteral("项目层次(&H)"));
	addDockWidget(Qt::LeftDockWidgetArea, m_hierarchyDock);
	m_hierarchy->setPanelDock(m_hierarchyDock);
	tabifyDockWidget(m_fileTreeDock, m_hierarchyDock);
	m_fileTreeDock->raise();
	m_hierarchyDock->hide();

	connect(m_hierarchy, &HierarchyPanel::locationActivated, this, &MainWindow::jumpToLocation);
	connect(m_hierarchy, &HierarchyPanel::wireUpRequested, this,
		[this](const QString &parentModule, const QString &instanceName) {
			showWireUpForInstance(parentModule, instanceName);
		});
	connect(m_hierarchy, &HierarchyPanel::moduleDiagramRequested, this,
		&MainWindow::openModuleDiagram);
	connect(m_hierarchy, &HierarchyPanel::refreshRequested, this, &MainWindow::refreshProject);
}

void MainWindow::createUvmPanel() {
	m_uvmPanel = new UvmHierarchyPanel(this);
	m_uvmDock = new QDockWidget(QStringLiteral("UVM 层次"), this);
	m_uvmDock->setObjectName(QStringLiteral("uvmDock"));
	m_uvmDock->setWidget(m_uvmPanel);
	m_uvmDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	m_uvmDock->toggleViewAction()->setText(QStringLiteral("UVM 层次(&U)"));
	addDockWidget(Qt::LeftDockWidgetArea, m_uvmDock);
	m_uvmPanel->setPanelDock(m_uvmDock);
	tabifyDockWidget(m_hierarchyDock, m_uvmDock);
	m_uvmDock->hide();

	connect(m_uvmPanel, &UvmHierarchyPanel::locationActivated, this,
		&MainWindow::jumpToLocation);
	// 成员表列宽/隐藏列跨会话记住。
	m_uvmPanel->setMemberColumnState(m_settings.uvmMemberColumnWidths,
		m_settings.uvmMemberHiddenColumns);
	if (!m_uvmColumnSaveTimer) {
		m_uvmColumnSaveTimer = new QTimer(this);
		m_uvmColumnSaveTimer->setSingleShot(true);
		m_uvmColumnSaveTimer->setInterval(300);
		connect(m_uvmColumnSaveTimer, &QTimer::timeout, this, [this] { saveSettings(); });
	}
	connect(m_uvmPanel, &UvmHierarchyPanel::memberColumnStateChanged, this,
		[this](const QList<int> &widths, const QStringList &hiddenColumns) {
			if (m_settings.uvmMemberColumnWidths == widths
				&& m_settings.uvmMemberHiddenColumns == hiddenColumns)
				return;
			m_settings.uvmMemberColumnWidths = widths;
			m_settings.uvmMemberHiddenColumns = hiddenColumns;
			// 拖动列边界会逐像素发信号：防抖后再写 settings.json。
			m_uvmColumnSaveTimer->start();
		});
	connect(m_uvmPanel, &UvmHierarchyPanel::refreshRequested, this,
		&MainWindow::refreshProject);
}

QVector<ShortcutEntry> MainWindow::shortcutSpecs() {
	if (!m_shortcutSpecs.isEmpty())
		return m_shortcutSpecs;

	auto add = [this](const QString &id, const QString &title, QAction *action) {
		const QString sequence = action
			? action->shortcut().toString(QKeySequence::PortableText) : QString();
		m_shortcutSpecs.append({id, title, sequence});
	};
	add(QStringLiteral("new"), QStringLiteral("新建标签"), m_actNew);
	add(QStringLiteral("open"), QStringLiteral("打开"), m_actOpen);
	add(QStringLiteral("openFolder"), QStringLiteral("打开目录"), m_actOpenFolder);
	add(QStringLiteral("newProject"), QStringLiteral("新建项目"), m_actNewProject);
	add(QStringLiteral("openProject"), QStringLiteral("打开项目"), m_actOpenProject);
	add(QStringLiteral("editProject"), QStringLiteral("编辑项目文件"), m_actEditProject);
	add(QStringLiteral("openFileList"), QStringLiteral("打开文件列表"), m_actOpenFileList);
	add(QStringLiteral("refreshProject"), QStringLiteral("刷新项目"), m_actRefreshProject);
	add(QStringLiteral("closeProject"), QStringLiteral("关闭项目"), m_actCloseProject);
	add(QStringLiteral("save"), QStringLiteral("保存"), m_actSave);
	add(QStringLiteral("saveAs"), QStringLiteral("另存为"), m_actSaveAs);
	add(QStringLiteral("closeTab"), QStringLiteral("关闭标签"), m_actCloseTab);
	add(QStringLiteral("quit"), QStringLiteral("退出"), m_actQuit);
	add(QStringLiteral("addCaret"), QStringLiteral("添加光标"), m_actAddCaret);
	add(QStringLiteral("columnMode"), QStringLiteral("列编辑模式"), m_actColumnMode);
	add(QStringLiteral("toggleComment"), QStringLiteral("切换行注释"), m_actToggleComment);
	add(QStringLiteral("instantiate"), QStringLiteral("生成模块例化"), m_actGenerateInstance);
	add(QStringLiteral("format"), QStringLiteral("格式化文档"), m_actFormat);
	add(QStringLiteral("tabsToSpaces"), QStringLiteral("Tab 转空格"), m_actTabsToSpaces);
	add(QStringLiteral("find"), QStringLiteral("查找"), m_actFind);
	add(QStringLiteral("findNext"), QStringLiteral("查找下一个"), m_actFindNext);
	add(QStringLiteral("findPrev"), QStringLiteral("查找上一个"), m_actFindPrev);
	add(QStringLiteral("definition"), QStringLiteral("跳转到定义"), m_actDefinition);
	add(QStringLiteral("completion"), QStringLiteral("代码补全"), m_actComplete);
	add(QStringLiteral("traceDriver"), QStringLiteral("追踪信号驱动"), m_actTraceDriver);
	add(QStringLiteral("traceLoad"), QStringLiteral("追踪信号负载"), m_actTraceLoad);
	add(QStringLiteral("signalPath"), QStringLiteral("信号路径图"), m_actSignalPath);
	add(QStringLiteral("addToWave"), QStringLiteral("加入波形"), m_actAddToWave);
	add(QStringLiteral("addToDiagram"), QStringLiteral("加入模块图"), m_actAddToDiagram);
	add(QStringLiteral("gotoLine"), QStringLiteral("跳行"), m_actGotoLine);
	add(QStringLiteral("historyBack"), QStringLiteral("上一处编辑/查看点"), m_actHistoryBack);
	add(QStringLiteral("historyForward"), QStringLiteral("下一处编辑/查看点"), m_actHistoryForward);
	add(QStringLiteral("clipboardHistory"), QStringLiteral("剪贴板历史"), m_actClipboardHistory);
	add(QStringLiteral("replace"), QStringLiteral("替换"), m_actReplace);
	add(QStringLiteral("projectSearch"), QStringLiteral("在工作目录中搜索"), m_actProjectSearch);
	add(QStringLiteral("fontBigger"), QStringLiteral("放大字号"), m_actFontBigger);
	add(QStringLiteral("fontSmaller"), QStringLiteral("缩小字号"), m_actFontSmaller);
	add(QStringLiteral("spacingMore"), QStringLiteral("增大行距"), m_actSpacingMore);
	add(QStringLiteral("spacingLess"), QStringLiteral("减小行距"), m_actSpacingLess);
	add(QStringLiteral("builtinPinyin"), QStringLiteral("切换内置拼音"), m_actBuiltinPinyin);
	add(QStringLiteral("settings"), QStringLiteral("设置"), m_actSettings);
	return m_shortcutSpecs;
}

void MainWindow::applyUiFont() {
	const auto font = uiFontForSettings(m_systemUiFont, m_settings);
	QApplication::setFont(font);
	// 平台样式可能为后创建的弹出控件单独指定字号。
	for (const char *type : {"QMenu", "QComboBox", "QComboBoxListView"})
		QApplication::setFont(font, type);
	QToolTip::setFont(font);
	// Qt5 的 QStyleSheetStyle 会为已有控件解析出固定字体，setFont() 不保证重新推送；
	// 与上面的 palette 处理同理，这里显式覆盖所有顶层窗口。停靠面板随后由
	// applyPanelFonts() 按面板字号再覆盖，因此不受影响。
	for (QWidget *widget : QApplication::topLevelWidgets()) {
		if (widget)
			applyFontToWidgetTree(widget, font);
	}
}

void MainWindow::applyPanelFonts() {
	QFont font = QApplication::font();
	font = areaFont(font, m_settings.fonts.value("panel"));
	font.setPointSizeF(m_settings.panelPointSize);
	const QVector<QWidget *> panels{
		m_fileTree, m_hierarchy, m_uvmPanel, m_outline, m_tasksPanel,
		m_searchPanel};
	for (QWidget *panel : panels) {
		if (panel)
			applyFontToWidgetTree(panel, font);
	}
}

void MainWindow::applySettingsToEditor(EditorView *editor) {
	if (!editor)
		return;
	editor->setSharedAnalysisEnabled(m_settings.sharedAnalysisCache);
	editor->setTheme(themeById(m_settings.theme).editor);
	editor->setCandidateTheme(candidateThemeById(m_settings.candidateTheme).colors);
	const auto families = codeFont(m_settings).families();
	if (m_settings.fonts.value("code").empty())
		editor->setFontFamily(m_settings.fontFamily);
	else
		editor->setFontFamily(families.value(0), families.mid(1));
	editor->setPointSize(m_settings.pointSize);
	editor->setLineSpacingFactor(m_settings.lineSpacing);
	editor->setUseTabs(m_settings.useTabs
		&& m_settings.tabConversion != QLatin1String("realtime"));
	editor->setTabWidth(m_settings.tabWidth);
	editor->setIndentWidth(m_settings.indentWidth);
	editor->setLineNumbersVisible(m_settings.showLineNumbers);
	editor->setChangeHistoryEnabled(m_settings.changeHistoryMargin);
	editor->setHighlightCurrentLine(m_settings.highlightCurrentLine);
	editor->setShowWhitespace(m_settings.showWhitespace);
	editor->setShowIndentGuides(m_settings.showIndentGuides);
	editor->setMinimapMode(minimapModeFromKey(m_settings.minimapMode));
	editor->setMinimapTheme(m_settings.minimapTheme);
	editor->setDumpColumnBase(m_settings.dumpColumnBase);
	editor->setProjectEnvironmentNames(m_project.config.env.keys());
	editor->setEmacsEnvironment(project::resolvedProjectEnvironment(m_project.config));
	editor->setFileListContext(m_project.config, m_settings.fileListConditionals,
		m_settings.dimInactiveBranches);
}

void MainWindow::applyMinimapMode(const QString &mode) {
	const QString key = minimapModeKey(minimapModeFromKey(mode));
	if (m_settings.minimapMode == key)
		return;
	m_settings.minimapMode = key;
	const MinimapMode parsed = minimapModeFromKey(key);
	for (const Tab &tab : m_tabList) {
		if (tab.editor)
			tab.editor->setMinimapMode(parsed);
	}
	saveSettings();
}

void MainWindow::applyMinimapTheme(const QString &theme) {
	const QString key = minimapThemeKey(minimapThemeFromKey(theme));
	if (m_settings.minimapTheme == key)
		return;
	m_settings.minimapTheme = key;
	for (const Tab &tab : m_tabList) {
		if (tab.editor)
			tab.editor->setMinimapTheme(key);
	}
	saveSettings();
}

void MainWindow::applyDumpColumnBase(int base) {
	const int normalized = base == 0 ? 0 : 1;
	if (m_settings.dumpColumnBase == normalized)
		return;
	m_settings.dumpColumnBase = normalized;
	for (const Tab &tab : m_tabList) {
		if (tab.editor)
			tab.editor->setDumpColumnBase(normalized);
	}
	// 固定释义底部也带列号，已打开时按新起点刷新一次，避免和标尺对不上。
	if (m_hoverTooltip && m_hoverTooltip->pinned() && m_dumpTooltipEditor) {
		showDumpFieldTooltip(m_dumpTooltipEditor, m_dumpTooltipPosition,
			m_dumpTooltipGlobal, true);
	}
	saveSettings();
}

void MainWindow::applySettings(const AppSettings &settings) {
	const QString previousTheme = m_settings.theme;
	const bool fontsChanged = settings.fonts != m_settings.fonts || settings.fontFamily != m_settings.fontFamily
		|| settings.pointSize != m_settings.pointSize || settings.uiPointSize != m_settings.uiPointSize;
	setDiagramFontChoice(settings.fonts.value("diagram"));
	const bool conditionalChanged = m_settings.conditionalCompilation
		!= settings.conditionalCompilation;
	const bool fileListConditionsChanged = m_settings.fileListConditionals
		!= settings.fileListConditionals;
	const bool notificationLimitsChanged = m_settings.notificationMaxCount
			!= settings.notificationMaxCount
		|| m_settings.notificationMaxAgeDays != settings.notificationMaxAgeDays;
	const bool sharedAnalysisChanged = m_settings.sharedAnalysisCache
		!= settings.sharedAnalysisCache;
	m_settings = settings;
	if (m_clipboardPopup)
		m_clipboardPopup->setSettings(m_settings);
	if (sharedAnalysisChanged) {
		clearAnalysisCache();
		m_projectTasksReady = false;
	}
	// P4 状态扫描与同步进程统一使用设置页配置的 p4（环境变量仍优先）。
	p4::setConfiguredProgram(m_settings.p4Program);
	const int historyLimit = std::max(1, m_settings.fileTreeHistoryLimit);
	if (m_workspaceHistory.size() > historyLimit) {
		const int removed = m_workspaceHistory.size() - historyLimit;
		m_workspaceHistory = m_workspaceHistory.mid(removed);
		m_workspaceHistoryIndex = std::max(0, m_workspaceHistoryIndex - removed);
		updateWorkspaceHistoryButtons();
	}

	m_actTraceDriver->setToolTip(QStringLiteral(
		"单击选择光标信号的驱动位置（位置菜单）。快捷键 Ctrl+Shift+D"));
	m_actTraceLoad->setToolTip(QStringLiteral(
		"单击选择光标信号的负载/扇出位置（位置菜单）。快捷键 Ctrl+Shift+L"));

	const QMap<QString, QAction *> actions{
		{QStringLiteral("new"), m_actNew},
		{QStringLiteral("open"), m_actOpen},
		{QStringLiteral("openFolder"), m_actOpenFolder},
		{QStringLiteral("newProject"), m_actNewProject},
		{QStringLiteral("openProject"), m_actOpenProject},
		{QStringLiteral("editProject"), m_actEditProject},
		{QStringLiteral("openFileList"), m_actOpenFileList},
		{QStringLiteral("refreshProject"), m_actRefreshProject},
		{QStringLiteral("closeProject"), m_actCloseProject},
		{QStringLiteral("save"), m_actSave},
		{QStringLiteral("saveAs"), m_actSaveAs},
		{QStringLiteral("closeTab"), m_actCloseTab},
		{QStringLiteral("quit"), m_actQuit},
		{QStringLiteral("addCaret"), m_actAddCaret},
		{QStringLiteral("toggleComment"), m_actToggleComment},
		{QStringLiteral("instantiate"), m_actGenerateInstance},
		{QStringLiteral("format"), m_actFormat},
		{QStringLiteral("tabsToSpaces"), m_actTabsToSpaces},
		{QStringLiteral("find"), m_actFind},
		{QStringLiteral("findNext"), m_actFindNext},
		{QStringLiteral("findPrev"), m_actFindPrev},
		{QStringLiteral("definition"), m_actDefinition},
		{QStringLiteral("completion"), m_actComplete},
		{QStringLiteral("traceDriver"), m_actTraceDriver},
		{QStringLiteral("traceLoad"), m_actTraceLoad},
		{QStringLiteral("signalPath"), m_actSignalPath},
		{QStringLiteral("addToWave"), m_actAddToWave},
		{QStringLiteral("addToDiagram"), m_actAddToDiagram},
		{QStringLiteral("historyBack"), m_actHistoryBack},
		{QStringLiteral("historyForward"), m_actHistoryForward},
		{QStringLiteral("replace"), m_actReplace},
		{QStringLiteral("projectSearch"), m_actProjectSearch},
		{QStringLiteral("fontBigger"), m_actFontBigger},
		{QStringLiteral("fontSmaller"), m_actFontSmaller},
		{QStringLiteral("spacingMore"), m_actSpacingMore},
		{QStringLiteral("spacingLess"), m_actSpacingLess},
		{QStringLiteral("builtinPinyin"), m_actBuiltinPinyin},
		{QStringLiteral("settings"), m_actSettings},
		{QStringLiteral("gotoLine"), m_actGotoLine},
	};
	for (const ShortcutEntry &spec : shortcutSpecs()) {
		QAction *action = actions.value(spec.id);
		if (!action)
			continue;
		const QString configured = m_settings.shortcuts.value(spec.id);
		action->setShortcut(QKeySequence(configured.isEmpty() ? spec.defaultSequence : configured));
#ifdef Q_OS_MACOS
		// Qt maps Control to Command and Meta to the physical Control key on macOS.
		if (action == m_actAddToWave && action->shortcut() == QKeySequence(QStringLiteral("Ctrl+W")))
			action->setShortcuts({action->shortcut(), QKeySequence(QStringLiteral("Meta+W"))});
#endif
	}

	if (m_actOutlineEmbedded) {
		const QSignalBlocker blocker(m_actOutlineEmbedded);
		m_actOutlineEmbedded->setChecked(m_settings.outlineEmbeddedInHierarchy);
	}
	applyOutlineEmbedding();
	{
		QAction *minimapAction = m_actMinimapOff;
		switch (minimapModeFromKey(m_settings.minimapMode)) {
		case MinimapMode::Ruler:
			minimapAction = m_actMinimapRuler;
			break;
		case MinimapMode::Map:
			minimapAction = m_actMinimapMap;
			break;
		case MinimapMode::Off:
			break;
		}
		if (minimapAction) {
			// 互斥组靠 QAction 的 toggled 摘掉其他项；这里只有 triggered 接线，
			// 因此不要用 QSignalBlocker，否则会把“关闭”和当前档同时留在勾选态。
			minimapAction->setChecked(true);
		}
	}

	// 档位色由面板拼状态文字时按「当前主题」取，所以先把 id 落到 Theme 层，
	// 再让各面板重发一次状态行（见 docs/语义色档位.md）。
	setCurrentThemeId(m_settings.theme);
	const Theme &uiTheme = themeById(m_settings.theme);
	const QPalette palette = uiTheme.customPalette ? uiTheme.palette : m_systemUiPalette;
	QApplication::setPalette(palette);
	// QToolTip 是独立顶层窗口，不会可靠继承 QApplication::setPalette 的结果；
	// Qt5 还会用 QStyleSheetStyle 重新计算工具提示颜色，因此除 palette 外再给
	// QToolTip 一条全局样式规则，颜色直接取当前主题的编辑器底色/前景色。
	QPalette tipPalette = palette;
	tipPalette.setColor(QPalette::ToolTipBase, uiTheme.editor.background);
	tipPalette.setColor(QPalette::ToolTipText, uiTheme.editor.foreground);
	QToolTip::setPalette(tipPalette);
	qApp->setStyleSheet(QStringLiteral(
		"QToolTip { background-color: %1; color: %2; border: 1px solid %3; padding: 2px 4px; }")
		.arg(uiTheme.editor.background.name(), uiTheme.editor.foreground.name(),
			uiTheme.palette.color(QPalette::Mid).name()));
	// 根窗口样式表用显式主题色重建；随后再给每个现存控件推 palette，
	// 顺序不能反——QStyleSheetStyle 会在挂样式表时把旧 palette 缓存给子树。
	setStyleSheet(mainWindowStyleSheet(palette) + workspaceStyleSheet(uiTheme));
	for (QWidget *widget : QApplication::allWidgets())
		widget->setPalette(palette);
	// 只换 palette 不够：平台样式（DTK）会缓存控件的绘制结果，主题切换后
	// 微调按钮、分隔条这类仍按上一个主题画。显式 unpolish/polish 逼它重取颜色。
	if (QStyle *appStyle = QApplication::style()) {
		for (QWidget *widget : QApplication::allWidgets()) {
			appStyle->unpolish(widget);
			appStyle->polish(widget);
		}
	}
	// Qt5 在重新 polish 时可能恢复根窗口和中央区域上次缓存的 Window 色。
	for (QWidget *widget : QApplication::allWidgets())
		widget->setPalette(palette);
	applyUiFont();
	applyPanelFonts();
	const auto output = areaFont(QApplication::font(), m_settings.fonts.value("output"));
	if (m_logPanel) {
		if (auto *text = m_logPanel->findChild<QPlainTextEdit *>("logText"))
			text->setFont(output);
	}
	if (m_issuesPanel) {
		if (auto *tree = m_issuesPanel->findChild<QTreeWidget *>("issueTree"))
			tree->setFont(output);
	}
	for (const auto &tab : m_tabList) {
		if (tab.editor) {
			if (auto *sheet = tab.editor->findChild<SheetView *>())
				sheet->applyFonts(m_settings);
		}
	}
	if (m_markdownEditor)
		m_markdownEditor->setFonts(m_settings);
	if (fontsChanged) {
		for (const auto &diagram : m_moduleDiagrams)
			if (diagram)
				diagram->refreshFonts();
	}
	compactToolBarButtons();
	const QPalette navigation = navigationPalette(uiTheme, palette);
	if (m_toolBar) {
		// 工具栏带样式表，QStyleSheetStyle 会锁住旧 palette；先摘掉样式表再设
		// palette，最后重新挂上新主题的选中色，运行时切换才会立即变底色。
		m_toolBar->setStyleSheet(QString());
		m_toolBar->setPalette(navigation);
		m_toolBar->setStyleSheet(toolBarCheckedStyleSheet(navigation));
		// DTK chameleon 会用 Highlight 画选中按钮文字，QSS 的 color 管不到；
		// 浅色主题下 Highlight 恰好等于填充蓝，文字就整块消失。只改可切换按钮的
		// Highlight，别动工具栏整体，避免菜单等子控件继承后把选中行也刷成同色。
		const QColor checkedText = toolBarCheckedTextColor(navigation);
		const QColor themeHighlight = navigation.color(QPalette::Highlight);
		for (QAction *action : m_toolBar->actions()) {
			if (!action || !action->isCheckable())
				continue;
			auto *button = qobject_cast<QToolButton *>(
				m_toolBar->widgetForAction(action));
			if (!button)
				continue;
			// QSS polish 会在 show()/切主题时重解析按钮调色板，直接 setPalette 会被
			// 覆盖；把成对颜色记在属性上，eventFilter 在每次绘制前补齐（见 Paint 分支）。
			button->setProperty("sveditCheckedText", checkedText);
			button->setProperty("sveditThemeHighlight", themeHighlight);
			button->installEventFilter(this);
			QPalette buttonPalette = navigation;
			buttonPalette.setColor(QPalette::Highlight,
				action->isChecked() ? checkedText : themeHighlight);
			button->setPalette(buttonPalette);
		}
	}
#ifndef Q_OS_WIN
	if (m_terminalPanel) {
		m_terminalPanel->setShellOverride(m_settings.terminalShell);
		m_terminalPanel->setBackend(m_settings.terminalBackend);
		m_terminalPanel->setTerminalFontFamily(m_settings.terminalFontFamily, m_settings.fonts.value("terminal").chinese);
		m_terminalPanel->setTerminalFontSize(m_settings.terminalFontSize);
		m_terminalPanel->setTabsMode(m_settings.terminalTabsMode);
		m_terminalPanel->applyTheme();
	}
#endif
	if (m_logPanel) {
		m_logPanel->applyPreferences(m_settings.logAutoScroll,
			m_settings.logAppendSameSource, m_settings.logHighlightColor);
		m_logPanel->applyShellOverride(m_settings.terminalShell);
		m_logPanel->applyTerminalBackend(m_settings.terminalBackend);
		m_logPanel->applyTerminalOpenMode(m_settings.terminalOpenMode);
		m_logPanel->applyTerminalTabsMode(m_settings.terminalTabsMode);
		m_logPanel->applyTerminalFontFamily(m_settings.terminalFontFamily);
		m_logPanel->applyTerminalFontSize(m_settings.terminalFontSize);
	}
	tuneDockChrome(); // 图标颜色跟随新主题
	if (auto *lintButton = qobject_cast<SplitMenuToolButton *>(m_lintButton)) {
		// 自绘菜单箭头按钮自带样式表，主题切换后把文字色重新钉一次：菜单打开
		// （On）状态在部分样式下会改用 HighlightedText，米色主题会整段文字消失。
		lintButton->setTextColor(navigation.color(QPalette::ButtonText));
	}
	if (previousTheme != m_settings.theme || fontsChanged) {
		if (m_markdownEditor)
			m_markdownEditor->refresh(m_settings.theme);
		// 状态行/状态标签的颜色来自档位色，主题变了要重发一次。
		if (m_hierarchy)
			m_hierarchy->refreshStatusColor();
		if (m_uvmPanel)
			m_uvmPanel->refreshStatusColor();
		if (m_outline)
			m_outline->refreshStatusColor();
		if (m_issuesPanel)
			m_issuesPanel->refreshColors();
		if (m_tasksPanel)
			m_tasksPanel->refreshColors();
			if (m_logPanel)
				m_logPanel->refreshColors();
		if (m_labelReadOnly)
			m_labelReadOnly->setStyleSheet(QStringLiteral("color: %1; font-weight: bold;")
				.arg(semanticColorHtml(SemanticTier::Warning)));
		// 已打开的模块图是独立 QWidget，缓存了画布配色与侧栏 inline 样式。
		for (const auto &diagram : m_moduleDiagrams) {
			if (diagram)
				diagram->applyTheme(m_settings.theme);
		}
		if (m_signalPathWindow)
			m_signalPathWindow->applyTheme(m_settings.theme);
		for (const StateGraphTab &tab : m_stateGraphTabs) {
			if (tab.view)
				tab.view->applyTheme(m_settings.theme);
		}
		if (m_stateGraphPopup)
			m_stateGraphPopup->applyTheme(m_settings.theme);
		// 对比窗口的 Scintilla 主题也是创建时写入的。
		for (CompareView *view : findChildren<CompareView *>())
			view->setSettings(m_settings);
		for (FolderCompare *view : findChildren<FolderCompare *>())
			view->setSettings(m_settings);
	}
	if (m_signalCycleTimer) {
		if (m_settings.signalCycleTimeoutSeconds > 0) {
			m_signalCycleTimer->setInterval(m_settings.signalCycleTimeoutSeconds * 1000);
			if (m_signalCycle.active)
				m_signalCycleTimer->start();
		} else {
			m_signalCycleTimer->stop();
		}
	}
	if (m_fileTree) {
		m_fileTree->setIconMode(m_settings.fileTreeIconMode);
		m_fileTree->setHiddenColumns(m_settings.fileTreeHiddenColumns);
		m_fileTree->setBookmarks(m_settings.directoryBookmarks);
		m_fileTree->setBookmarkStripPreferred(m_settings.fileTreeBookmarkStripPreferred);
		m_fileTree->setBookmarkMaxRows(m_settings.fileTreeBookmarkStripRows);
		if (m_actFileTreeIcons && m_actFileTreeIcons->isChecked()
			!= m_settings.fileTreeIconMode) {
			const QSignalBlocker blocker(m_actFileTreeIcons);
			m_actFileTreeIcons->setChecked(m_settings.fileTreeIconMode);
		}
		m_fileTree->setLanguageSuffixes(m_settings.languageSuffixes);
		m_fileTree->setP4Settings(m_settings.p4Clients, m_settings.p4ShowBadges);
	if (m_actP4Submit)
		m_actP4Submit->setEnabled(!m_settings.p4Clients.isEmpty());
	}
	if (m_tasksPanel) {
		m_tasksPanel->setTags(m_settings.taskTags);
		for (const Tab &tab : m_tabList) {
			if (tab.editor)
				tab.editor->setTaskTags(m_settings.taskTags);
		}
		m_taskMatcher.setTags(m_settings.taskTags);
		m_projectTaskCache.clear();
		m_projectTasksReady = false;
		refreshTasks(false);
	}
	for (int i = 0; i < m_tabList.size(); ++i) {
		applySettingsToEditor(m_tabList.at(i).editor);
		applyLanguageForTab(i);
	}

	// 输入偏好：让开关状态与设置一致（开启会按需加载词库）
	m_pinyinUserStore.setLearningEnabled(m_settings.pinyinLearning);
	m_engine.setFuzzyEnabled(m_settings.pinyinFuzzy);
	if (m_actBuiltinPinyin->isChecked() != m_settings.builtinPinyin)
		m_actBuiltinPinyin->setChecked(m_settings.builtinPinyin);
	updateBuiltinPinyinAction();
	if (fileListConditionsChanged && m_hasProject)
		refreshProject();
	else if (conditionalChanged && m_hasProject)
		rebuildProjectAnalysis();
	else
		refreshOutline();
	if (notificationLimitsChanged) {
		m_notifications.setLimits(m_settings.notificationMaxCount,
			m_settings.notificationMaxAgeDays);
		m_notifications.prune();
		m_notifications.save();
		updateNotificationButton();
	}
	applyLintSettings();
	updateStatusBar();
}

void MainWindow::saveSettings() {
	// 搜索历史存在面板里：写盘前同步回来，避免被设置对话框的旧副本覆盖。
	if (m_searchPanel) {
		m_settings.searchHistory = m_searchPanel->findHistory();
		m_settings.replaceHistory = m_searchPanel->replaceHistory();
	}
	QString error;
	if (!m_settingsStore.save(m_settings, &error))
		onNotice(error);
}

void MainWindow::openSettings() {
	SettingsDialog dialog(m_settings, shortcutSpecs(), this);
	dialog.setInputController(&m_input);
	dialog.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	if (dialog.exec() != QDialog::Accepted)
		return;
	applySettings(dialog.settings());
	saveSettings();
	onNotice(QStringLiteral("设置已保存"));
}

void MainWindow::openP4Settings() {
	SettingsDialog dialog(m_settings, shortcutSpecs(), this);
	dialog.setCurrentTab(6); // Perforce 页
	dialog.setInputController(&m_input);
	dialog.setBuiltinInputEnabled(m_actBuiltinPinyin->isChecked());
	if (dialog.exec() != QDialog::Accepted)
		return;
	applySettings(dialog.settings());
	saveSettings();
	onNotice(QStringLiteral("Perforce 设置已保存；只读文件编辑/保存前会再次询问"));
}

namespace {
constexpr int kMaxHierarchyPaths = 200;
}

void MainWindow::collectHierarchyPaths(const QVector<project::HierarchyNode> &nodes,
	const QString &target, QVector<QVector<PathHierarchyNode>> &out,
	QVector<PathHierarchyNode> &stack) const {
	for (const project::HierarchyNode &node : nodes) {
		if (out.size() >= kMaxHierarchyPaths)
			return;
		PathHierarchyNode entry;
		// 层次条只显示例化名；根节点没有例化名，用顶层模块名作锚点。
		entry.label = node.instanceName.isEmpty() ? node.moduleName : node.instanceName;
		entry.moduleName = node.moduleName;
		entry.instanceFile = node.instanceFile;
		entry.instanceLine = node.instanceLine;
		entry.definitionFile = node.definitionFile;
		entry.definitionLine = node.definitionLine;
		stack.append(entry);
		if (!node.definitionFile.isEmpty() && canonicalPath(node.definitionFile) == target)
			out.append(stack);
		collectHierarchyPaths(node.children, target, out, stack);
		stack.removeLast();
	}
}

QVector<QVector<MainWindow::PathHierarchyNode>> MainWindow::hierarchyPathsForFile(
	const QString &file) const {
	QVector<QVector<PathHierarchyNode>> out;
	const QString target = canonicalPath(file);
	if (!m_hasProject || target.isEmpty())
		return out;
	QVector<PathHierarchyNode> stack;
	collectHierarchyPaths(m_projectIndex.roots(), target, out, stack);
	return out;
}

QString MainWindow::signalPathForSymbol(const QString &symbol, int line,
	int *candidateCount) {
	return signalPathForSymbolInEditor(currentEditor(), symbol, line, candidateCount);
}

QString MainWindow::signalPathForSymbolInEditor(EditorView *editor, const QString &symbol,
	int line, int *candidateCount) {
	if (candidateCount)
		*candidateCount = 0;
	if (!editor || symbol.isEmpty())
		return QString();
	if (line < 0)
		line = editor->currentLine();
	const hdl::HdlDocument document = hdl::parseHdl(analysisText(editor->documentText()));
	const hdl::HdlUnit *unit = hdl::unitAtLine(document, line);
	if (!unit)
		return QString();

	bool signalLike = false;
	for (const hdl::HdlPort &port : unit->ports) {
		if (port.name == symbol) {
			signalLike = true;
			break;
		}
	}
	if (!signalLike) {
		for (const hdl::HdlNamed &named : unit->declarations) {
			if (named.name == symbol) {
				signalLike = true;
				break;
			}
		}
	}
	if (!signalLike) {
		for (const hdl::HdlImplicitNet &net : hdl::findImplicitNets(*unit, document)) {
			if (net.name == symbol) {
				signalLike = true;
				break;
			}
		}
	}
	if (!signalLike)
		return QString();

	const QString file = editor->filePath();
	const QVector<QVector<PathHierarchyNode>> allCandidates = hierarchyPathsForFile(file);
	QVector<QVector<PathHierarchyNode>> matching;
	for (const QVector<PathHierarchyNode> &chain : allCandidates) {
		if (chain.isEmpty())
			continue;
		const PathHierarchyNode &last = chain.last();
		if (last.moduleName != unit->name)
			continue;
		if (!file.isEmpty() && !last.definitionFile.isEmpty()
			&& canonicalPath(last.definitionFile) != canonicalPath(file)) {
			continue;
		}
		matching.append(chain);
	}
	if (candidateCount)
		*candidateCount = matching.size();

	QVector<PathHierarchyNode> chosen;
	if (!m_pathIsUvm && !m_pathNodes.isEmpty()) {
		const QString activeKey = hierarchyPathKey(m_pathNodes);
		for (const QVector<PathHierarchyNode> &chain : matching) {
			if (hierarchyPathKey(chain) == activeKey) {
				chosen = chain;
				break;
			}
		}
	}
	if (chosen.isEmpty()) {
		const QString savedKey = m_hierarchyChoiceKeys.value(canonicalPath(file));
		if (!savedKey.isEmpty()) {
			for (const QVector<PathHierarchyNode> &chain : matching) {
				if (hierarchyPathKey(chain) == savedKey) {
					chosen = chain;
					break;
				}
			}
		}
	}
	if (chosen.isEmpty() && !matching.isEmpty())
		chosen = matching.first();

	QStringList parts;
	for (const PathHierarchyNode &node : chosen)
		parts << node.label;
	if (parts.isEmpty() && !unit->name.isEmpty())
		parts << unit->name;
	if (parts.isEmpty())
		return QString();
	parts << symbol;
	return parts.join(QLatin1Char('.'));
}

void MainWindow::copySignalPathForEditor(EditorView *editor, const QString &symbol, int line) {
	int candidateCount = 0;
	const QString path = signalPathForSymbolInEditor(editor, symbol, line, &candidateCount);
	if (path.isEmpty()) {
		onNotice(QStringLiteral("当前标识符不是所在模块的信号/端口：%1").arg(symbol));
		return;
	}
	QApplication::clipboard()->setText(path);
	onNotice(candidateCount > 1
		? QStringLiteral("已复制信号路径：%1（该模块共 %2 条层次路径，已复制当前层次选择）")
			.arg(path).arg(candidateCount)
		: QStringLiteral("已复制信号路径：%1").arg(path));
}

void MainWindow::collectUvmPaths(const QVector<uvm::Node> &nodes, const QString &target,
	QVector<QVector<PathUvmNode>> &out, QVector<PathUvmNode> &stack) const {
	for (const uvm::Node &node : nodes) {
		if (out.size() >= 100)
			return;
		PathUvmNode pathNode;
		pathNode.instanceName = node.instanceName;
		pathNode.className = node.className;
		pathNode.label = node.instanceName.isEmpty() ? node.className : node.instanceName;
		pathNode.definitionFile = node.definitionFile;
		pathNode.definitionLine = node.definitionLine;
		pathNode.createFile = node.createFile;
		pathNode.createLine = node.createLine;
		stack.append(pathNode);

		const bool definitionMatch = !node.definitionFile.isEmpty()
			&& canonicalPath(node.definitionFile) == target;
		const bool createMatch = !node.createFile.isEmpty()
			&& canonicalPath(node.createFile) == target;
		if (definitionMatch || createMatch)
			out.append(stack);

		collectUvmPaths(node.children, target, out, stack);
		stack.removeLast();
	}
}

QVector<QVector<MainWindow::PathUvmNode>> MainWindow::uvmHierarchyPathsForFile(
	const QString &file) const {
	QVector<QVector<PathUvmNode>> out;
	const QString target = canonicalPath(file);
	if (!m_hasProject || target.isEmpty() || m_uvmIndex.roots().isEmpty())
		return out;
	QVector<PathUvmNode> stack;
	collectUvmPaths(m_uvmIndex.roots(), target, out, stack);
	return out;
}

QString MainWindow::uvmHierarchyPathKey(const QVector<PathUvmNode> &chain) {
	QStringList parts;
	for (const PathUvmNode &node : chain) {
		parts << QStringLiteral("%1@%2:%3>%4:%5")
			.arg(node.className, node.definitionFile)
			.arg(node.definitionLine).arg(node.createFile).arg(node.createLine);
	}
	return parts.join(QLatin1Char('|'));
}

QString MainWindow::hierarchyPathKey(const QVector<PathHierarchyNode> &chain) {
	QStringList parts;
	for (const PathHierarchyNode &node : chain) {
		parts << QStringLiteral("%1@%2:%3>%4:%5").arg(node.moduleName, node.instanceFile)
			.arg(node.instanceLine).arg(node.definitionFile).arg(node.definitionLine);
	}
	return parts.join(QLatin1Char('|'));
}

void MainWindow::rememberHierarchyChoice(const QString &file,
	const QVector<PathHierarchyNode> &chain) {
	const QString key = canonicalPath(file);
	if (!key.isEmpty() && !chain.isEmpty())
		m_hierarchyChoiceKeys.insert(key, hierarchyPathKey(chain));
}

bool MainWindow::findInstanceHierarchyPath(const QString &targetFile, const QString &parentFile,
	int parentLine, const QString &moduleName, QVector<PathHierarchyNode> &chain) const {
	const QString parent = canonicalPath(parentFile);
	for (const QVector<PathHierarchyNode> &candidate : hierarchyPathsForFile(targetFile)) {
		if (candidate.isEmpty())
			continue;
		const PathHierarchyNode &last = candidate.last();
		if (last.moduleName != moduleName)
			continue;
		if (canonicalPath(last.instanceFile) != parent || last.instanceLine != parentLine)
			continue;
		chain = candidate;
		return true;
	}
	return false;
}

void MainWindow::updatePathBar() {
	PathBar *bar = pathBarForGroup(activeTabs());
	if (!bar)
		return;
	// 独立窗口的文件模式上下导航会改动主窗口工作区，这里只显示路径与复制。
	const bool detachedBar = bar != m_pathBar;
	DocumentService *document = currentDocument();
	const QString path = document ? document->filePath() : QString();
	bar->setFilePath(path);

	if (bar->mode() == PathBar::Mode::File) {
		m_pathIsUvm = false;
		m_uvmPathCandidates.clear();
		m_uvmPathNodes.clear();
		bar->setSubmodules({}, {});
		bar->setCopyText(path);
		const QString root = m_fileTree ? m_fileTree->rootDirectory() : QString();
		bool up = false;
		if (!root.isEmpty()) {
			const QFileInfo info(root);
			up = info.absolutePath() != root;
		}
		bar->setNavigationEnabled(detachedBar ? false : up,
			detachedBar ? false : m_workspaceHistoryIndex > 0);
		return;
	}

	const QVector<QVector<PathUvmNode>> uvmCandidates = uvmHierarchyPathsForFile(path);
	if (!uvmCandidates.isEmpty()) {
		m_pathIsUvm = true;
		m_pathCandidates.clear();
		m_uvmPathCandidates = uvmCandidates;
		const QString savedKey = m_hierarchyChoiceKeys.value(canonicalPath(path));
		int choiceIndex = 0;
		if (savedKey.startsWith(QLatin1String("uvm:"))) {
			const QString wanted = savedKey.mid(4);
			for (int i = 0; i < uvmCandidates.size(); ++i) {
				if (uvmHierarchyPathKey(uvmCandidates.at(i)) == wanted) {
					choiceIndex = i;
					break;
				}
			}
		}
		m_uvmPathNodes = uvmCandidates.at(choiceIndex);
		m_pathActiveIndex = m_uvmPathNodes.size() - 1;
		QStringList labels;
		QStringList tooltips;
		for (const PathUvmNode &node : m_uvmPathNodes) {
			labels << node.label;
			QStringList tip;
			if (!node.className.isEmpty())
				tip << QStringLiteral("类：%1").arg(node.className);
			if (!node.definitionFile.isEmpty())
				tip << QStringLiteral("定义：%1:%2")
					.arg(QFileInfo(node.definitionFile).fileName())
					.arg(node.definitionLine + 1);
			if (!node.createFile.isEmpty())
				tip << QStringLiteral("创建：%1:%2")
					.arg(QFileInfo(node.createFile).fileName())
					.arg(node.createLine + 1);
			tooltips << tip.join(QLatin1Char('\n'));
		}
		bar->setHierarchy(labels, tooltips, m_pathActiveIndex);
		bar->setHierarchyChoices(uvmCandidates.size(), choiceIndex);
		bar->setCopyText(labels.join(QLatin1Char('.')));
		bar->setSubmodules({}, {});
		bar->setNavigationEnabled(false, false);
		return;
	}

	m_pathIsUvm = false;
	m_uvmPathCandidates.clear();
	m_uvmPathNodes.clear();
	const QVector<QVector<PathHierarchyNode>> candidates = hierarchyPathsForFile(path);
	m_pathCandidates = candidates;
	bool keepCurrent = false;
	const int choiceIndex = chooseHierarchyChainIndex(path, candidates, &keepCurrent);
	if (candidates.isEmpty()) {
		m_pathNodes.clear();
		m_pathActiveIndex = -1;
	} else if (!keepCurrent) {
		m_pathNodes = candidates.at(choiceIndex);
		m_pathActiveIndex = m_pathNodes.size() - 1;
	}

	QStringList labels;
	QStringList tooltips;
	for (const PathHierarchyNode &node : m_pathNodes) {
		labels << node.label;
		QStringList tip;
		if (!node.moduleName.isEmpty())
			tip << QStringLiteral("模块：%1").arg(node.moduleName);
		if (!node.definitionFile.isEmpty())
			tip << QStringLiteral("定义：%1:%2").arg(QFileInfo(node.definitionFile).fileName())
				.arg(node.definitionLine + 1);
		if (!node.instanceFile.isEmpty())
			tip << QStringLiteral("例化：%1:%2").arg(QFileInfo(node.instanceFile).fileName())
				.arg(node.instanceLine + 1);
		tooltips << tip.join(QLatin1Char('\n'));
	}
	bar->setHierarchy(labels, tooltips, m_pathActiveIndex);
	bar->setHierarchyChoices(candidates.size(), choiceIndex);
	bar->setCopyText(labels.join(QLatin1Char('.')));

	m_pathSubmodules.clear();
	QStringList submoduleLabels;
	QStringList submoduleTips;
	if (EditorView *editor = currentEditor()) {
		const hdl::HdlDocument structure = hdl::parseHdl(analysisText(editor->documentText()));
		const hdl::HdlUnit *unit = hdl::unitAtLine(structure, editor->currentLine());
		if (!unit && !structure.units.isEmpty())
			unit = &structure.units.first();
		if (unit) {
			m_pathSubmodules = unit->instances;
			for (const hdl::HdlInstance &instance : m_pathSubmodules) {
				submoduleLabels << QStringLiteral("%1 : %2")
					.arg(instance.instanceName, instance.moduleName);
				QStringList tip;
				tip << QStringLiteral("例化行：%1:%2")
					.arg(path.isEmpty() ? QStringLiteral("当前文件")
						: QFileInfo(path).fileName()).arg(instance.line + 1);
				const QVector<project::ProjectIndex::Definition> defs =
					m_projectIndex.definitions(instance.moduleName);
				if (!defs.isEmpty())
					tip << QStringLiteral("定义：%1:%2")
						.arg(QFileInfo(defs.first().file).fileName()).arg(defs.first().line + 1);
				else
					tip << QStringLiteral("项目中未找到模块定义");
				submoduleTips << tip.join(QLatin1Char('\n'));
			}
		}
	}
	bar->setSubmodules(submoduleLabels, submoduleTips);

	bool up = false;
	bool enter = false;
	if (m_pathActiveIndex >= 0 && m_pathActiveIndex < m_pathNodes.size()) {
		const PathHierarchyNode &node = m_pathNodes.at(m_pathActiveIndex);
		up = !node.instanceFile.isEmpty();
		enter = !node.definitionFile.isEmpty();
	}
	// 层次模式的向上/进入按光标处信号决定落点（与右键「向上一级 / 进入子模块」同一套语义）：
	// 端口没有父模块时也要能回到声明行，光标不在例化处时也要能列出子模块，
	// 所以 HDL 文件里这两个按钮始终可用，不再只看当前路径节点有没有例化/定义。
	if (EditorView *editor = currentEditor()) {
		if (lang::isHdl(editor->languageKey())) {
			up = true;
			enter = true;
		}
	}
	bar->setNavigationEnabled(up, enter);
}

void MainWindow::navigateWorkspace(const QString &path, bool remember) {
	const QFileInfo info(path);
	if (!info.isDir()) {
		onNotice(QStringLiteral("目录不存在：%1").arg(path));
		return;
	}
	const QString canonical = info.canonicalFilePath();
	if (canonical.isEmpty())
		return;
	Q_UNUSED(remember);
	setWorkspaceRoot(canonical);
	if (m_fileTreeDock) {
		m_fileTreeDock->show();
		m_fileTreeDock->raise();
		m_fileTree->setFocus();
	}
	updatePathBar();
}

void MainWindow::workspaceUp() {
	if (returnFromTrash())
		return;
	const QString root = m_fileTree ? m_fileTree->rootDirectory() : QString();
	if (root.isEmpty())
		return;
	const QFileInfo info(root);
	const QString parent = info.absolutePath();
	if (parent == root)
		return;
	navigateWorkspace(parent);
}

void MainWindow::workspaceBack() {
	if (returnFromTrash())
		return;
	if (m_workspaceHistoryIndex <= 0)
		return;
	const QString previous = m_workspaceHistory.at(--m_workspaceHistoryIndex);
	m_workspaceHistoryNavigating = true;
	setWorkspaceRoot(previous);
	m_workspaceHistoryNavigating = false;
	updateWorkspaceHistoryButtons();
	updatePathBar();
}

void MainWindow::workspaceForward() {
	if (m_workspaceHistoryIndex < 0
		|| m_workspaceHistoryIndex + 1 >= m_workspaceHistory.size())
		return;
	const QString next = m_workspaceHistory.at(++m_workspaceHistoryIndex);
	m_workspaceHistoryNavigating = true;
	setWorkspaceRoot(next);
	m_workspaceHistoryNavigating = false;
	updateWorkspaceHistoryButtons();
	updatePathBar();
}

void MainWindow::showFileSwitcher(const QString &path) {
	const QFileInfo info(path);
	if (!info.isFile())
		return;
	QMenu menu(this);
	QAction *current = nullptr;
	const QFileInfoList files = QDir(info.absolutePath()).entryInfoList(
		QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
	const int shown = std::min(300, static_cast<int>(files.size()));
	for (int i = 0; i < shown; ++i) {
		const QFileInfo &entry = files.at(i);
		QAction *action = menu.addAction(entry.fileName());
		action->setToolTip(entry.absoluteFilePath());
		if (entry.absoluteFilePath() == info.absoluteFilePath())
			current = action;
		connect(action, &QAction::triggered, this,
			[this, file = entry.absoluteFilePath()] { navigateTo(file, 0, 0, true); });
	}
	if (files.size() > shown)
		menu.addAction(QStringLiteral("…（仅显示前 %1 个）").arg(shown))->setEnabled(false);
	if (current) {
		current->setCheckable(true);
		current->setChecked(true);
	}
	menu.exec(QCursor::pos());
}

void MainWindow::showHierarchyChooser() {
	PathBar *bar = pathBarForGroup(activeTabs());
	if (!bar || bar->mode() != PathBar::Mode::Hierarchy)
		return;
	const int count = m_pathIsUvm ? m_uvmPathCandidates.size() : m_pathCandidates.size();
	if (count <= 1)
		return;
	QMenu menu(this);
	QAction *title = menu.addAction(QStringLiteral("选择%1（%2 处）")
		.arg(m_pathIsUvm ? QStringLiteral("UVM 实例路径") : QStringLiteral("例化路径"))
		.arg(count));
	title->setEnabled(false);
	menu.addSeparator();
	const QString currentKey = m_pathIsUvm
		? uvmHierarchyPathKey(m_uvmPathNodes) : hierarchyPathKey(m_pathNodes);
	for (int i = 0; i < count; ++i) {
		QStringList labels;
		QString file;
		int line = -1;
		QString key;
		if (m_pathIsUvm) {
			const QVector<PathUvmNode> &chain = m_uvmPathCandidates.at(i);
			for (const PathUvmNode &node : chain)
				labels << node.label;
			const PathUvmNode &last = chain.last();
			file = !last.definitionFile.isEmpty() ? last.definitionFile : last.createFile;
			line = !last.definitionFile.isEmpty() ? last.definitionLine : last.createLine;
			key = uvmHierarchyPathKey(chain);
		} else {
			const QVector<PathHierarchyNode> &chain = m_pathCandidates.at(i);
			for (const PathHierarchyNode &node : chain)
				labels << node.label;
			const PathHierarchyNode &last = chain.last();
			file = !last.instanceFile.isEmpty() ? last.instanceFile : last.definitionFile;
			line = !last.instanceFile.isEmpty() ? last.instanceLine : last.definitionLine;
			key = hierarchyPathKey(chain);
		}
		QString text = labels.join(QLatin1Char('.'));
		if (!file.isEmpty())
			text += QStringLiteral("  —  %1:%2").arg(QFileInfo(file).fileName()).arg(line + 1);
		QAction *action = menu.addAction(text);
		action->setCheckable(true);
		action->setChecked(key == currentKey);
		connect(action, &QAction::triggered, this, [this, i] { applyHierarchyChoice(i); });
	}
	menu.exec(QCursor::pos());
}

void MainWindow::applyHierarchyChoice(int index) {
	if (m_pathIsUvm) {
		if (index < 0 || index >= m_uvmPathCandidates.size())
			return;
		const QString file = currentDocument() ? currentDocument()->filePath() : QString();
		m_uvmPathNodes = m_uvmPathCandidates.at(index);
		m_pathActiveIndex = m_uvmPathNodes.size() - 1;
		m_pathLocked = true;
		if (!canonicalPath(file).isEmpty())
			m_hierarchyChoiceKeys.insert(canonicalPath(file),
				QStringLiteral("uvm:") + uvmHierarchyPathKey(m_uvmPathNodes));
		updatePathBar();
		return;
	}
	if (index < 0 || index >= m_pathCandidates.size())
		return;
	const QString file = currentDocument() ? currentDocument()->filePath() : QString();
	m_pathNodes = m_pathCandidates.at(index);
	m_pathActiveIndex = m_pathNodes.size() - 1;
	m_pathLocked = true;
	rememberHierarchyChoice(file, m_pathNodes);
	updatePathBar();
}

void MainWindow::activateHierarchySegment(int index) {
	if (m_pathIsUvm) {
		if (index < 0 || index >= m_uvmPathNodes.size())
			return;
		const PathUvmNode &node = m_uvmPathNodes.at(index);
		const QString file = !node.definitionFile.isEmpty()
			? node.definitionFile : node.createFile;
		const int line = !node.definitionFile.isEmpty()
			? node.definitionLine : node.createLine;
		if (file.isEmpty())
			return;
		m_pathActiveIndex = index;
		m_pathNavigating = true;
		jumpToLocation(file, std::max(0, line));
		m_pathNavigating = false;
		updatePathBar();
		return;
	}
	if (index < 0 || index >= m_pathNodes.size())
		return;
	const PathHierarchyNode &node = m_pathNodes.at(index);
	const bool hasInstance = !node.instanceFile.isEmpty();
	const QString file = hasInstance ? node.instanceFile : node.definitionFile;
	const int line = hasInstance ? node.instanceLine : node.definitionLine;
	QVector<PathHierarchyNode> prefix = hasInstance
		? m_pathNodes.mid(0, index) : m_pathNodes.mid(0, index + 1);
	rememberHierarchyChoice(file, prefix);
	m_pathNodes = prefix;
	m_pathActiveIndex = prefix.isEmpty() ? -1 : prefix.size() - 1;
	m_pathLocked = !prefix.isEmpty();
	m_pathNavigating = true;
	jumpToLocation(file, std::max(0, line));
	m_pathNavigating = false;
	updatePathBar();
}

void MainWindow::enterPathSubmodule(int index) {
	if (index < 0 || index >= m_pathSubmodules.size() || !currentDocument())
		return;
	const hdl::HdlInstance instance = m_pathSubmodules.at(index);
	const QString parentFile = currentDocument()->filePath();
	const QVector<project::ProjectIndex::Definition> definitions =
		m_projectIndex.definitions(instance.moduleName);
	if (definitions.isEmpty()) {
		m_pathNavigating = true;
		jumpToLocation(parentFile, std::max(0, instance.line));
		m_pathNavigating = false;
		onNotice(QStringLiteral("未找到模块 %1 的定义；已跳到例化行 %2")
			.arg(instance.moduleName).arg(instance.line + 1));
		return;
	}
	const project::ProjectIndex::Definition definition = definitions.first();
	QVector<PathHierarchyNode> anchored;
	if (findInstanceHierarchyPath(definition.file, parentFile, instance.line,
		instance.moduleName, anchored)) {
		rememberHierarchyChoice(definition.file, anchored);
	}
	m_pathLocked = false;
	m_pathNavigating = true;
	jumpToLocation(definition.file, std::max(0, definition.line));
	m_pathNavigating = false;
	onNotice(QStringLiteral("进入子模块 %1（%2）")
		.arg(instance.moduleName, instance.instanceName));
}

void MainWindow::pathBarUp() {
	PathBar *bar = pathBarForGroup(activeTabs());
	if (bar && bar->mode() == PathBar::Mode::File) {
		workspaceUp();
		return;
	}
	if (m_pathIsUvm)
		return;
	// 层次模式按光标处信号决定落点：端口回父模块连接，内部信号回父模块例化行。
	if (EditorView *editor = currentEditor()) {
		if (lang::isHdl(editor->languageKey())) {
			int position = -1;
			bool macro = false;
			const QString symbol = editor->symbolAtCaretOrSelection(&position, &macro);
			if (!symbol.isEmpty() && position >= 0) {
				gotoHierarchyUp(editor, symbol, position);
				return;
			}
		}
	}
	pathBarUpByNode();
}

/// 当前文件该用哪条 HDL 层次链：先沿用已锁定且与当前文件一致的链（keepCurrent=true，
/// 调用方保留现有 m_pathActiveIndex），其次记住的选择，最后第 0 条；
/// candidates 为空时返回 -1。路径栏层次模式与右键「向上一级」回退共用这套选法。
int MainWindow::chooseHierarchyChainIndex(const QString &path,
	const QVector<QVector<PathHierarchyNode>> &candidates, bool *keepCurrent) const {
	if (keepCurrent)
		*keepCurrent = false;
	if (candidates.isEmpty())
		return -1;
	if (m_pathLocked && !m_pathNodes.isEmpty()
		&& !m_pathNodes.last().definitionFile.isEmpty()
		&& canonicalPath(m_pathNodes.last().definitionFile) == canonicalPath(path)) {
		const QString currentKey = hierarchyPathKey(m_pathNodes);
		for (int i = 0; i < candidates.size(); ++i) {
			if (hierarchyPathKey(candidates.at(i)) == currentKey) {
				if (keepCurrent)
					*keepCurrent = true;
				return i;
			}
		}
	}
	const QString savedKey = m_hierarchyChoiceKeys.value(canonicalPath(path));
	if (!savedKey.isEmpty()) {
		for (int i = 0; i < candidates.size(); ++i) {
			if (hierarchyPathKey(candidates.at(i)) == savedKey)
				return i;
		}
	}
	return 0;
}

bool MainWindow::ensurePathNodesForCurrentFile() {
	DocumentService *document = currentDocument();
	const QString path = document ? document->filePath() : QString();
	if (path.isEmpty())
		return false;
	// 层次模式下 updatePathBar 已经算好当前文件的链；路径模式直接 return，
	// m_pathNodes 要么是空的、要么还是上一个文件的旧链，两种都不能用来跳。
	const bool usable = m_pathActiveIndex >= 0 && m_pathActiveIndex < m_pathNodes.size()
		&& !m_pathNodes.at(m_pathActiveIndex).definitionFile.isEmpty()
		&& canonicalPath(m_pathNodes.at(m_pathActiveIndex).definitionFile)
			== canonicalPath(path);
	if (usable)
		return true;
	const QVector<QVector<PathHierarchyNode>> candidates = hierarchyPathsForFile(path);
	if (candidates.isEmpty()) {
		m_pathCandidates.clear();
		m_pathNodes.clear();
		m_pathActiveIndex = -1;
		return false;
	}
	// 与路径栏层次模式共用同一套选法：锁定中的链 > 记住的选择 > 第 0 条。
	bool keepCurrent = false;
	const int choiceIndex = chooseHierarchyChainIndex(path, candidates, &keepCurrent);
	m_pathCandidates = candidates;
	if (!keepCurrent) {
		m_pathNodes = candidates.at(choiceIndex);
		m_pathActiveIndex = m_pathNodes.size() - 1;
	}
	return true;
}

void MainWindow::pathBarUpByNode() {
	if (!ensurePathNodesForCurrentFile()) {
		onNotice(QStringLiteral("当前文件不在项目层次里，没有可退回的父模块"));
		return;
	}
	if (m_pathActiveIndex < 0 || m_pathActiveIndex >= m_pathNodes.size())
		return;
	// 按值拷贝：下面 m_pathNodes = prefix 会释放 node 引用的那份缓冲，
	// 之后再读 node.instanceFile / instanceLine 就是悬垂引用（Qt5 上实测段错误）。
	const PathHierarchyNode node = m_pathNodes.at(m_pathActiveIndex);
	if (node.instanceFile.isEmpty()) {
		onNotice(QStringLiteral("%1 没有父模块例化位置").arg(node.moduleName));
		return;
	}
	const QVector<PathHierarchyNode> prefix = m_pathNodes.mid(0, m_pathActiveIndex);
	rememberHierarchyChoice(node.instanceFile, prefix);
	m_pathNodes = prefix;
	m_pathActiveIndex = prefix.isEmpty() ? -1 : prefix.size() - 1;
	m_pathLocked = !prefix.isEmpty();
	m_pathNavigating = true;
	jumpToLocation(node.instanceFile, std::max(0, node.instanceLine));
	m_pathNavigating = false;
	updatePathBar();
}

void MainWindow::pathBarEnter() {
	PathBar *bar = pathBarForGroup(activeTabs());
	if (bar && bar->mode() == PathBar::Mode::File) {
		workspaceBack();
		return;
	}
	if (m_pathIsUvm)
		return;
	// 层次模式按光标位置决定：例化行进入定义，连接处进入并落到被连接端口的声明，
	// 都不是则列出子模块让用户选（只有一个直接进）。
	if (EditorView *editor = currentEditor()) {
		if (lang::isHdl(editor->languageKey())) {
			int position = -1;
			bool macro = false;
			const QString symbol = editor->symbolAtCaretOrSelection(&position, &macro);
			gotoHierarchyEnter(editor, symbol, position);
			return;
		}
	}
	pathBarEnterByNode();
}

void MainWindow::pathBarEnterByNode() {
	// 光标停在例化行时，“进入”优先落到被例化模块的定义。
	if (EditorView *editor = currentEditor()) {
		int start = 0;
		int end = 0;
		editor->selectionByteRange(&start, &end);
		const int line = editor->lineAtPosition(start);
		const hdl::HdlDocument structure = hdl::parseHdl(analysisText(editor->documentText()));
		for (const hdl::HdlUnit &unit : structure.units) {
			if (line < unit.line || (unit.endLine >= 0 && line > unit.endLine))
				continue;
			for (const hdl::HdlInstance &instance : unit.instances) {
				if (instance.line != line)
					continue;
				const QVector<project::ProjectIndex::Definition> definitions =
					m_projectIndex.definitions(instance.moduleName);
				if (definitions.isEmpty())
					continue;
				const QString parentFile = currentDocument() ? currentDocument()->filePath() : QString();
				QVector<PathHierarchyNode> anchored;
				if (findInstanceHierarchyPath(definitions.first().file, parentFile, line,
					instance.moduleName, anchored)) {
					rememberHierarchyChoice(definitions.first().file, anchored);
				}
				m_pathLocked = false;
				m_pathNavigating = true;
				jumpToLocation(definitions.first().file, std::max(0, definitions.first().line));
				m_pathNavigating = false;
				updatePathBar();
				return;
			}
		}
	}

	if (m_pathActiveIndex < 0 || m_pathActiveIndex >= m_pathNodes.size())
		return;
	const PathHierarchyNode &node = m_pathNodes.at(m_pathActiveIndex);
	if (node.definitionFile.isEmpty())
		return;
	rememberHierarchyChoice(node.definitionFile, m_pathNodes);
	m_pathLocked = false;
	m_pathNavigating = true;
	jumpToLocation(node.definitionFile, std::max(0, node.definitionLine));
	m_pathNavigating = false;
	updatePathBar();
}

void MainWindow::refreshReadOnlyState(DocumentService *document) {
	if (!document)
		return;
	const QString path = document->filePath();
	const bool lossy = document->isLossy();
	const bool readOnly = document->binaryPreview() || lossy || (!path.isEmpty() && p4::isReadOnly(path));
	const int index = indexOfDocument(document);
	if (index >= 0 && index < m_tabList.size() && m_tabList.at(index).editor)
		m_tabList.at(index).editor->setWriteProtected(readOnly);
	if (document != currentDocument() || !m_labelReadOnly)
		return;
	m_labelReadOnly->setVisible(readOnly);
	if (document->binaryPreview()) {
		m_labelReadOnly->setText(QStringLiteral("只读 · 预览"));
		m_labelReadOnly->setToolTip(QStringLiteral("PDF、PNG 和 XLSX 仅供阅读"));
	} else if (lossy) {
		m_labelReadOnly->setText(QStringLiteral("只读 · 编码问题"));
		m_labelReadOnly->setToolTip(QStringLiteral(
			"文件含非 UTF-8 字节；请用“文件 → 修复编码问题…”逐处修复并覆盖原文件"));
	} else {
		m_labelReadOnly->setText(QStringLiteral("只读"));
		m_labelReadOnly->setToolTip(
			QStringLiteral("当前文件不可写；首次编辑或保存前会提示 p4 edit/强制可写"));
	}
}

bool MainWindow::promptReadOnlyForDocument(EditorView *editor, DocumentService *document) {
	Q_UNUSED(editor);
	if (!document)
		return false;
	const QString path = document->filePath();
	if (path.isEmpty() || !p4::isReadOnly(path))
		return true;

	const P4Client *client = p4::matchClient(m_settings.p4Clients, path);
	QMessageBox box(this);
	box.setIcon(QMessageBox::Warning);
	box.setWindowTitle(QStringLiteral("文件只读"));
	QString text = QStringLiteral("“%1”当前不可写。\n\n").arg(QFileInfo(path).fileName());
	if (client) {
		text += QStringLiteral("匹配到 Perforce client“%1”。可以执行 p4 edit 签出，"
			"或只为本次强制添加写权限。").arg(client->client);
	} else {
		text += QStringLiteral("没有匹配的 Perforce 映射。可强制添加写权限，"
			"或在“工具 → Perforce 设置…”中配置 client 后使用 p4 edit。");
	}
	box.setText(text);
	QPushButton *p4Button = nullptr;
	QPushButton *configButton = nullptr;
	QPushButton *chmodButton = box.addButton(QStringLiteral("强制可写"),
		QMessageBox::ActionRole);
	QPushButton *keepButton = box.addButton(QStringLiteral("保持只读"), QMessageBox::RejectRole);
	if (client)
		p4Button = box.addButton(QStringLiteral("p4 edit 签出"), QMessageBox::AcceptRole);
	else
		configButton = box.addButton(QStringLiteral("设置 Perforce…"), QMessageBox::ActionRole);
	box.setDefaultButton(p4Button ? static_cast<QPushButton *>(p4Button) : chmodButton);
	box.exec();

	if (box.clickedButton() == keepButton) {
		onNotice(QStringLiteral("文件保持只读，未写入任何修改"));
		return false;
	}
	if (box.clickedButton() == configButton) {
		openP4Settings();
		return !p4::isReadOnly(path);
	}
	if (box.clickedButton() == chmodButton) {
		QString error;
		if (!p4::makeWritable(path, &error)) {
			QMessageBox::warning(this, QStringLiteral("强制可写失败"), error);
			return false;
		}
		onNotice(QStringLiteral("已为 %1 添加写权限").arg(QFileInfo(path).fileName()));
		if (m_fileTree)
			m_fileTree->refresh();
		refreshReadOnlyState(document);
		updatePathBar();
		return true;
	}
	if (box.clickedButton() == p4Button && client) {
		QApplication::setOverrideCursor(Qt::WaitCursor);
		const p4::EditResult result = p4::edit(*client, path);
		QApplication::restoreOverrideCursor();
		if (!result.ok) {
			QMessageBox::warning(this, QStringLiteral("p4 edit 失败"), result.output);
			openP4Settings();
			return false;
		}
		onNotice(QStringLiteral("p4 edit 成功：%1").arg(result.output));
		if (m_fileTree)
			m_fileTree->refresh();
		refreshReadOnlyState(document);
		updatePathBar();
		return true;
	}
	return false;
}

void MainWindow::createTasksPanel() {
	m_tasksPanel = new TasksPanel(this);
	m_taskMatcher.setTags(m_settings.taskTags);
	m_tasksPanel->setTags(m_settings.taskTags);
	m_tasksPanel->setProjectAvailable(m_hasProject);
	m_tasksDock = new QDockWidget(QStringLiteral("任务"), this);
	m_tasksDock->setObjectName(QStringLiteral("tasksDock"));
	m_tasksDock->setWidget(m_tasksPanel);
	m_tasksDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	m_tasksDock->toggleViewAction()->setText(QStringLiteral("任务(&K)"));
	addDockWidget(Qt::LeftDockWidgetArea, m_tasksDock);
	m_tasksPanel->setPanelDock(m_tasksDock);
	if (m_outlineDock)
		tabifyDockWidget(m_outlineDock, m_tasksDock);
	else if (m_fileTreeDock)
		tabifyDockWidget(m_fileTreeDock, m_tasksDock);
	if (m_fileTreeDock)
		m_fileTreeDock->raise();

	m_tasksTimer = new QTimer(this);
	m_tasksTimer->setSingleShot(true);
	m_tasksTimer->setInterval(350);
	connect(m_tasksTimer, &QTimer::timeout, this, [this] { refreshTasks(false); });
	connect(m_tasksPanel, &TasksPanel::refreshRequested, this, [this] {
		refreshTasks(true, true);
	});
	connect(m_tasksPanel, &TasksPanel::scopeChanged, this,
		[this](bool) { refreshTasks(false); });
	connect(m_tasksPanel, &TasksPanel::taskActivated, this, &MainWindow::showTaskLocation);
	connect(m_tasksDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
		if (visible && m_settings.sharedAnalysisCache)
			refreshTasks(false, true);
	});
	refreshTasks(false);
}

QList<QDockWidget *> MainWindow::leftDocks() const
{
	QList<QDockWidget *> docks;
	for (QDockWidget *dock : {m_fileTreeDock, m_hierarchyDock, m_uvmDock,
		m_outlineDock, m_tasksDock, m_diagramDock, m_waveDock, m_flowDock}) {
		if (dock)
			docks.append(dock);
	}
	return docks;
}

void MainWindow::syncLeftDockAction()
{
	if (!m_actLeftDock)
		return;
	const QList<QDockWidget *> docks = leftDocks();
	const bool visible = std::any_of(docks.cbegin(), docks.cend(),
		[](QDockWidget *dock) { return dock->isVisible(); });
	const QSignalBlocker blocker(m_actLeftDock);
	m_actLeftDock->setChecked(visible);
}

void MainWindow::rememberLeftDockLayout()
{
	const QList<QDockWidget *> docks = leftDocks();
	QList<QDockWidget *> remaining = docks;
	m_leftDockGroupsToRestore.clear();
	while (true) {
		QDockWidget *first = nullptr;
		for (QDockWidget *dock : remaining) {
			if (dock && dock->isVisible()) {
				first = dock;
				break;
			}
		}
		if (!first)
			break;
		remaining.removeAll(first);

		QList<QDockWidget *> group;
		for (QDockWidget *dock : tabifiedDockWidgets(first)) {
			if (dock && dock->isVisible() && remaining.contains(dock)) {
				group.append(dock);
				remaining.removeAll(dock);
			}
		}
		group.append(first);

		// Qt 会把最后一个 dock 也隐藏时拆掉整组页签；先按标签栏原顺序记下成员，
		// 恢复时显式重建，不能只 show 隐藏前的当前页。
		QTabBar *tabBar = nullptr;
		for (QTabBar *candidate : findChildren<QTabBar *>()) {
			for (int i = 0; i < candidate->count(); ++i) {
				const QString title = candidate->tabText(i);
				bool belongs = false;
				for (QDockWidget *dock : group) {
					if (dock->windowTitle() == title) {
						belongs = true;
						break;
					}
				}
				if (belongs) {
					tabBar = candidate;
					break;
				}
			}
			if (tabBar)
				break;
		}

		QList<QDockWidget *> ordered;
		if (tabBar) {
			for (int i = 0; i < tabBar->count(); ++i) {
				const QString title = tabBar->tabText(i);
				for (QDockWidget *dock : group) {
					if (dock->windowTitle() == title) {
						ordered.append(dock);
						break;
					}
				}
			}
		}
		for (QDockWidget *dock : group) {
			if (!ordered.contains(dock))
				ordered.append(dock);
		}

		QDockWidget *active = nullptr;
		if (tabBar) {
			const QString title = tabBar->tabText(tabBar->currentIndex());
			for (QDockWidget *dock : ordered) {
				if (dock->windowTitle() == title) {
					active = dock;
					break;
				}
			}
		}
		if (!active) {
			for (QDockWidget *dock : ordered) {
				if (dockPageVisible(dock)) {
					active = dock;
					break;
				}
			}
		}
		if (!active)
			active = first;
		m_leftDockGroupsToRestore.append({ordered, active});
	}
}

void MainWindow::updateLeftDockState()
{
	if (m_updatingLeftDocks)
		return;
	const QList<QDockWidget *> docks = leftDocks();
	const bool anyVisible = std::any_of(docks.cbegin(), docks.cend(),
		[](QDockWidget *dock) { return dock->isVisible(); });
	m_leftDocksHidden = !anyVisible;
	if (anyVisible)
		rememberLeftDockLayout();
	syncLeftDockAction();
}

void MainWindow::setLeftDocksVisible(bool visible)
{
	const QList<QDockWidget *> docks = leftDocks();
	if (docks.isEmpty())
		return;
	if (!visible) {
		rememberLeftDockLayout();
		m_leftDocksHidden = true;
		m_updatingLeftDocks = true;
		// Qt 隐藏 tabified dock 的当前页时会自动露出下一项；单次遍历可能把
		// 已隐藏的页签再显示出来。每轮至少消掉一个当前可见页，最多 N+1 轮清空。
		for (int pass = 0; pass <= docks.size(); ++pass) {
			bool anyVisible = false;
			for (QDockWidget *dock : docks) {
				if (dock->isVisible()) {
					anyVisible = true;
					dock->hide();
				}
			}
			if (!anyVisible)
				break;
		}
		m_updatingLeftDocks = false;
		syncLeftDockAction();
		return;
	}

	QList<LeftDockGroup> groups = m_leftDockGroupsToRestore;
	if (groups.isEmpty() && m_fileTreeDock) {
		LeftDockGroup fallback;
		fallback.docks.append(m_fileTreeDock);
		fallback.active = m_fileTreeDock;
		groups.append(fallback);
	}
	m_leftDocksHidden = false;
	m_updatingLeftDocks = true;
	for (const LeftDockGroup &group : groups) {
		QList<QDockWidget *> members;
		for (QDockWidget *dock : group.docks) {
			if (dock && docks.contains(dock))
				members.append(dock);
		}
		if (members.isEmpty())
			continue;
		// 先让成员重新进入布局，再按原顺序 tabify；全隐藏状态下 Qt 不会只为
		// 隐藏控件重建页签关系。
		for (QDockWidget *dock : members)
			dock->show();
		for (int i = 1; i < members.size(); ++i)
			tabifyDockWidget(members.first(), members.at(i));
		QDockWidget *active = group.active && members.contains(group.active)
			? group.active : members.first();
		active->raise();
	}
	m_updatingLeftDocks = false;
	updateLeftDockState();
}

void MainWindow::createIssuesPanel() {
	m_issuesPanel = new IssuesPanel(this);
	m_issuesPanel->setObjectName(QStringLiteral("issuesPanel"));
	m_logPanel = new LogPanel(this);
	m_logPanel->setObjectName(QStringLiteral("logPanel"));
	m_outputStack = new QStackedWidget(this);
	m_outputStack->setObjectName(QStringLiteral("issuesOutputStack"));
#ifndef Q_OS_WIN
	m_terminalPanel = new TerminalPanel(this);
	m_terminalPanel->setObjectName(QStringLiteral("terminalPanel"));
#endif
	m_outputStack->addWidget(m_issuesPanel);
	m_outputStack->addWidget(m_logPanel);
#ifndef Q_OS_WIN
	m_outputStack->addWidget(m_terminalPanel);
#endif
	m_outputStack->setCurrentWidget(m_issuesPanel);
	m_issuesDock = new QDockWidget(QStringLiteral("底栏"), this);
	m_issuesDock->setObjectName(QStringLiteral("issuesDock"));
	m_issuesDock->setWidget(m_outputStack);
	m_issuesDock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::RightDockWidgetArea);
	m_issuesDock->toggleViewAction()->setText(QStringLiteral("底栏(&B)"));
	m_issuesDock->toggleViewAction()->setObjectName(QStringLiteral("actionIssuesDock"));
	addDockWidget(Qt::BottomDockWidgetArea, m_issuesDock);
	m_issuesDock->raise();
	m_issuesPanel->setPanelDock(m_issuesDock);
	m_logPanel->setPanelDock(m_issuesDock);
#ifndef Q_OS_WIN
	m_terminalPanel->setPanelDock(m_issuesDock);
#endif
	m_issuesPanel->setProjectAvailable(m_hasProject);
	m_issuesPanel->setHiddenColumns(m_settings.issueHiddenColumns);
	m_logPanel->setIssueCount(0);
	connect(m_issuesPanel, &IssuesPanel::logRequested, this, &MainWindow::showLogView);
	connect(m_issuesPanel, &IssuesPanel::terminalRequested, this, &MainWindow::showTerminalView);
	connect(m_logPanel, &LogPanel::issuesRequested, this, &MainWindow::showIssuesView);
	connect(m_logPanel, &LogPanel::terminalRequested, this, &MainWindow::showTerminalView);
#ifndef Q_OS_WIN
	connect(m_terminalPanel, &TerminalPanel::issuesRequested, this, &MainWindow::showIssuesView);
#endif
	connect(m_issuesPanel, &IssuesPanel::dockSettingsRequested, this,
		[this](QWidget *anchor) {
			if (m_logPanel)
				m_logPanel->showSettingsPopup(anchor);
		});
#ifndef Q_OS_WIN
	connect(m_terminalPanel, &TerminalPanel::dockSettingsRequested, this,
		[this](QWidget *anchor) {
			if (m_logPanel)
				m_logPanel->showSettingsPopup(anchor);
		});
	connect(m_terminalPanel, &TerminalPanel::logRequested, this, &MainWindow::showLogView);
	connect(m_terminalPanel, &TerminalPanel::externalTerminalRequested, this, [this] {
		if (!m_terminalPanel)
			return;
		QString directory = m_terminalPanel->currentDirectory();
		if (directory.isEmpty())
			directory = terminalDirectory();
		openTerminalAt(directory, true);
	});
	connect(m_terminalPanel, &TerminalPanel::pathOpenRequested, this,
		&MainWindow::openTerminalPath);
	m_terminalPanel->setProjectRootProvider([this] {
		if (m_fileTree && !m_fileTree->rootDirectory().isEmpty())
			return m_fileTree->rootDirectory();
		return m_settings.workspaceRoot;
	});
#endif
	connect(m_issuesPanel, &IssuesPanel::logLocateRequested, this, &MainWindow::locateIssueInLog);
	connect(m_logPanel, &LogPanel::preferencesChanged, this, [this] {
		if (!m_logPanel)
			return;
		m_settings.logAutoScroll = m_logPanel->autoScrollEnabled();
		m_settings.logAppendSameSource = m_logPanel->appendSameSource();
		m_settings.logHighlightColor = m_logPanel->highlightColorId();
		m_settings.terminalShell = m_logPanel->shellOverride();
		m_settings.terminalBackend = m_logPanel->terminalBackend();
		m_settings.terminalOpenMode = m_logPanel->terminalOpenMode();
		m_settings.terminalTabsMode = m_logPanel->terminalTabsMode();
		m_settings.terminalFontFamily = m_logPanel->terminalFontFamily();
		m_settings.terminalFontSize = m_logPanel->terminalFontSize();
#ifndef Q_OS_WIN
		if (m_terminalPanel) {
			m_terminalPanel->setShellOverride(m_settings.terminalShell);
			m_terminalPanel->setBackend(m_settings.terminalBackend);
			m_terminalPanel->setTerminalFontFamily(m_settings.terminalFontFamily, m_settings.fonts.value("terminal").chinese);
			m_terminalPanel->setTerminalFontSize(m_settings.terminalFontSize);
			m_terminalPanel->setTabsMode(m_settings.terminalTabsMode);
			}
#endif
		saveSettings();
	});
	connect(m_logPanel, &LogPanel::notice, this, &MainWindow::onNotice);
	connect(m_logPanel, &LogPanel::locationActivated, this,
		[this](const QString &file, int line, int column) {
			if (!file.isEmpty() && line >= 0)
				navigateTo(file, line, column, true);
		});
	connect(m_issuesPanel, &IssuesPanel::issueCountChanged,
		m_logPanel, &LogPanel::setIssueCount);
	connect(m_logPanel, &LogPanel::runningChanged,
		m_issuesPanel, &IssuesPanel::setLogRunning);

	RunLog &runLog = RunLog::instance();
	connect(&runLog, &RunLog::runStarted, this,
		[this](const QString &, const QString &category, const QString &, bool autoShow) {
			if (!autoShow || !(category == QLatin1String("lint")
				|| category == QLatin1String("cleanup") || category == QLatin1String("p4")))
				return;
			// 底栏原本收起时连日志页一起弹出：只 show() 会停在问题页/终端页，
			// 用户看不到刚跑的那条命令。已经可见时不抢当前页（终端会话与问题筛选保持原样）。
			const bool wasVisible = m_issuesDock && m_issuesDock->isVisible();
			if (!wasVisible && m_outputStack && m_logPanel)
				m_outputStack->setCurrentWidget(m_logPanel);
			showOutputDock();
		});

	resizeDocks({m_issuesDock}, {300}, Qt::Vertical);
	// 底栏每次启动都从收起状态开始；工具栏“底栏”按钮与视图菜单只切可见性，
	// 不关闭面板、不切换当前页，也不中断正在运行的终端。
	if (m_actOutputDock) {
		connect(m_actOutputDock, &QAction::triggered, this, [this](bool shown) {
			if (shown)
				showOutputDock();
			else if (m_issuesDock)
				m_issuesDock->hide();
		});
		connect(m_issuesDock, &QDockWidget::visibilityChanged,
			m_actOutputDock, &QAction::setChecked);
		m_actOutputDock->setChecked(false);
	}
	m_issuesDock->hide();
	connect(m_issuesDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
		if (!visible) {
			if (m_waveBehindOutput) {
				m_waveBehindOutput->show();
				m_waveBehindOutput.clear();
			}
			return;
		}
		if (!m_secondaryTabs || m_editorSplit->orientation() != Qt::Vertical) return;
		auto *bottom = qobject_cast<QTabWidget *>(m_editorSplit->widget(1));
		auto *editor = bottom ? qobject_cast<EditorView *>(bottom->currentWidget()) : nullptr;
		if (!editor || !DocumentService::waveformPath(editor->filePath())) return;
		m_waveBehindOutput = bottom;
		if (m_activeTabs == bottom)
			setActiveGroup(qobject_cast<QTabWidget *>(m_editorSplit->widget(0)));
		bottom->hide();
	});

	connect(m_issuesPanel, &IssuesPanel::columnVisibilityChanged, this,
		[this](const QStringList &hidden) {
			if (m_settings.issueHiddenColumns == hidden)
				return;
			m_settings.issueHiddenColumns = hidden;
			saveSettings();
		});

	m_issuesTimer = new QTimer(this);
	m_issuesTimer->setSingleShot(true);
	m_issuesTimer->setInterval(250);
	connect(m_issuesTimer, &QTimer::timeout, this, &MainWindow::refreshIssues);
	connect(m_issuesPanel, &IssuesPanel::issueActivated, this,
		[this](const QString &file, int line, int) { showTaskLocation(file, line); });
	connect(m_issuesPanel, &IssuesPanel::refreshRequested, this, &MainWindow::refreshIssues);
	refreshIssues();
}

void MainWindow::showOutputDock()
{
	if (!m_issuesDock)
		return;
	m_issuesDock->show();
	m_issuesDock->raise();
}

void MainWindow::showIssuesView()
{
	if (!m_outputStack || !m_issuesPanel)
		return;
	m_outputStack->setCurrentWidget(m_issuesPanel);
	showOutputDock();
}

void MainWindow::showLogView()
{
	if (!m_outputStack || !m_logPanel)
		return;
	m_outputStack->setCurrentWidget(m_logPanel);
	showOutputDock();
}

void MainWindow::scheduleIssuesRefresh() {
	if (m_issuesTimer)
		m_issuesTimer->start();
}

void MainWindow::refreshIssues() {
	if (!m_issuesPanel)
		return;
	if (m_projectIssuesDirty) {
		m_projectIssues.clear();
		m_projectIssues.reserve(m_projectIndex.implicitNets().size()
			+ m_projectIndex.warningDetails().size() + m_uvmIndex.diagnostics().size());
		collectProjectIssues(m_projectIssues);
		m_projectIssuesDirty = false;
	}
	QVector<issues::Issue> projectIssues = m_projectIssues;
	projectIssues += m_lintIssues;
	m_issueStore.setProject(projectIssues);

	m_issueStore.clearLive();
	QString currentPath;
	if (DocumentService *document = currentDocument())
		currentPath = document->filePath();
	// 一个打开文档可能带出 include 子文件的预处理诊断。先按真实文件聚合，再一次性
	// 写入 live：子文件只接管实际产生的来源，不能连带压掉它自己的语法/隐式线网结果。
	QHash<QString, QSet<QString>> liveOrigins;
	QHash<QString, QVector<issues::Issue>> liveIssues;
	QSet<QString> liveIssueKeys;
	auto addLiveGroup = [&](const QString &file, const QSet<QString> &origins,
		const QVector<issues::Issue> &items) {
		const QString key = QFileInfo(file).absoluteFilePath();
		liveOrigins[key].unite(origins);
		QVector<issues::Issue> &destination = liveIssues[key];
		for (const issues::Issue &item : items) {
			const QString identity = QStringLiteral("%1:%2:%3:%4:%5:%6:%7")
				.arg(item.file).arg(item.line).arg(item.column)
				.arg(static_cast<int>(item.severity)).arg(item.origin, item.code, item.message);
			if (liveIssueKeys.contains(identity))
				continue;
			liveIssueKeys.insert(identity);
			destination.append(item);
		}
	};
	for (const Tab &tab : m_tabList) {
		if (!tab.editor || !tab.document)
			continue;
		const QString file = tab.document->filePath();
		if (file.isEmpty())
			continue;
		QSet<QString> origins = tab.editor->diagnosticOrigins();
		// 语义分析已跑过就由文档结果代表该文件的隐式线网；用户关掉标记时，
		// 空结果同样生效（该文件不再出现在问题面板里），不回退到项目索引的旧行号。
		if (tab.editor->diagnosticsReady())
			origins.insert(QStringLiteral("implicit"));
		const QVector<issues::Issue> found = tab.editor->diagnosticIssues();
		QHash<QString, QVector<issues::Issue>> byFile;
		for (const issues::Issue &item : found)
			byFile[QFileInfo(item.file).absoluteFilePath()].append(item);
		const QString rootKey = QFileInfo(file).absoluteFilePath();
		addLiveGroup(file, origins, byFile.value(rootKey));
		for (auto it = byFile.begin(); it != byFile.end(); ++it) {
			if (it.key() == rootKey)
				continue;
			QSet<QString> childOrigins;
			for (const issues::Issue &item : it.value())
				childOrigins.insert(item.origin);
			addLiveGroup(it.key(), childOrigins, it.value());
		}
	}
	QHash<QString, issues::IssueStore::LiveEntry> liveEntries;
	for (auto it = liveOrigins.begin(); it != liveOrigins.end(); ++it) {
		issues::IssueStore::LiveEntry entry;
		entry.origins = it.value();
		entry.issues = liveIssues.value(it.key());
		liveEntries.insert(it.key(), entry);
	}
	m_issueStore.replaceLive(liveEntries);
	m_issuesPanel->setCurrentFile(currentPath);
	m_issuesPanel->setSourceTitles(m_lintSourceTitles);
	const QVector<issues::Issue> mergedIssues = m_issueStore.issues();
	m_issuesPanel->setIssues(mergedIssues);

	// 问题面板 → 编辑器页边竖条：同一行只取最高严重度，未打开的文件只留在面板里。
	QHash<QString, QVector<issues::Issue>> issuesByFile;
	for (const issues::Issue &issue : mergedIssues) {
		if (issue.file.isEmpty() || issue.line < 0)
			continue;
		issuesByFile[QFileInfo(issue.file).absoluteFilePath()].append(issue);
	}
	for (const Tab &tab : m_tabList) {
		if (!tab.editor)
			continue;
		const QString file = tab.document ? tab.document->filePath() : QString();
		if (file.isEmpty()) {
			tab.editor->setProblemIssues(QVector<issues::Issue>());
			continue;
		}
		tab.editor->setProblemIssues(
			issuesByFile.value(QFileInfo(file).absoluteFilePath()));
	}
	if (m_issuesDock && m_issuesDock->isVisible() && !m_issuesDockSized) {
		m_issuesDockSized = true;
		resizeDocks({m_issuesDock}, {300}, Qt::Vertical);
	}
}

void MainWindow::collectProjectIssues(QVector<issues::Issue> &out) {
	for (const project::ProjectIndex::ImplicitNet &entry : m_projectIndex.implicitNets()) {
		issues::Issue issue;
		issue.file = entry.file;
		issue.line = entry.net.line;
		issue.column = entry.net.column;
		issue.severity = issues::Severity::Notice;
		issue.origin = QStringLiteral("implicit");
		issue.message = issues::implicitNetMessage(entry.net.name, entry.net.instance,
			entry.net.port);
		out.append(issue);
	}
	for (const project::ProjectIndex::Warning &warning : m_projectIndex.warningDetails()) {
		issues::Issue issue;
		issue.file = warning.file;
		issue.line = warning.line;
		issue.severity = issues::Severity::Warning;
		issue.origin = warning.origin;
		issue.message = warning.message;
		issue.code = warning.code;
		out.append(issue);
	}
	for (const uvm::UvmDiagnostic &diagnostic : m_uvmIndex.diagnostics()) {
		issues::Issue issue;
		issue.file = diagnostic.file;
		issue.line = diagnostic.line;
		issue.column = diagnostic.column;
		issue.severity = diagnostic.severity == uvm::UvmDiagnostic::Severity::Error
			? issues::Severity::Error : issues::Severity::Warning;
		issue.origin = QStringLiteral("uvm");
		issue.message = diagnostic.message;
		out.append(issue);
	}
}

bool MainWindow::tasksPanelVisible() const {
	if (!m_tasksDock || !m_tasksPanel || !m_tasksDock->isVisible()
		|| !m_tasksPanel->isVisible())
		return false;
	const QString title = m_tasksDock->windowTitle();
	for (const QTabBar *bar : findChildren<QTabBar *>(QString(), Qt::FindDirectChildrenOnly)) {
		bool containsTasks = false;
		for (int i = 0; i < bar->count(); ++i) {
			if (bar->tabText(i) == title) {
				containsTasks = true;
				break;
			}
		}
		if (containsTasks)
			return bar->tabText(bar->currentIndex()) == title;
	}
	return true;
}

void MainWindow::refreshTasks(bool rescanProject, bool userRequested) {
	if (!m_tasksPanel)
		return;
	m_taskMatcher.setTags(m_settings.taskTags);
	DocumentService *document = currentDocument();
	EditorView *editor = currentEditor();
	const QString currentPath = document && !document->filePath().isEmpty()
		? QFileInfo(document->filePath()).absoluteFilePath() : QString();
	const QString currentText = editor ? editor->documentText() : QString();
	QVector<tasks::TaskItem> visible;
	const bool projectScope = m_tasksPanel->projectScope() && m_hasProject;
	if (projectScope) {
		const bool scanProject = !m_settings.sharedAnalysisCache || userRequested
			|| tasksPanelVisible();
		if (!scanProject && !m_projectTasksReady) {
			m_tasksPanel->setTasks({});
			return;
		}
		if (scanProject && (rescanProject || !m_projectTasksReady)) {
			m_projectTaskCache.clear();
			// 项目范围 = 工程索引实际读过的文件（显式清单 + include 链），与“模块层次”
			// 的展示口径一致；索引尚未就绪时退回显式清单。
			const QStringList &indexed = m_projectIndex.indexedFiles();
			const QStringList &candidates = indexed.isEmpty() ? m_project.files : indexed;
			QSet<QString> scanned;
			for (const QString &path : candidates) {
				const QFileInfo info(path);
				const QString absolute = info.absoluteFilePath();
				if (scanned.contains(absolute))
					continue;
				scanned.insert(absolute);
				if (!info.isFile() || info.size() > 8 * 1024 * 1024)
					continue;
				// 当前文件的扫描统一放到循环后用内存文本做，避免磁盘内容滞后。
				if (!currentPath.isEmpty() && absolute == currentPath)
					continue;
				QFile file(path);
				if (!file.open(QIODevice::ReadOnly))
					continue;
				const QString text = QString::fromUtf8(file.readAll());
				m_projectTaskCache.insert(absolute, m_taskMatcher.scan(text, absolute));
			}
			m_projectTasksReady = true;
		}
		// 当前打开的文件始终按编辑器里的文本重扫：不在项目文件清单、超过扫描上限、
		// 或有未保存修改时，项目范围也不能漏掉它的任务。
		if (!currentPath.isEmpty()) {
			m_projectTaskCache.insert(currentPath, m_taskMatcher.scan(currentText, currentPath));
		}
		for (auto it = m_projectTaskCache.constBegin(); it != m_projectTaskCache.constEnd(); ++it)
			visible += it.value();
		if (currentPath.isEmpty())
			visible += m_taskMatcher.scan(currentText, QString());
	} else {
		visible = m_taskMatcher.scan(currentText, currentPath);
	}
	m_tasksPanel->setTasks(visible);
}

QPoint MainWindow::clipboardAnchorPoint() {
	EditorView *editor = currentEditor();
	if (editor) {
		const sptr_t position = editor->send(SCI_GETCURRENTPOS);
		const int x = static_cast<int>(editor->send(SCI_POINTXFROMPOSITION, 0, position));
		const int y = static_cast<int>(editor->send(SCI_POINTYFROMPOSITION, 0, position));
		const int row = static_cast<int>(editor->send(SCI_LINEFROMPOSITION, position));
		const int lineHeight = static_cast<int>(editor->send(SCI_TEXTHEIGHT, row));
		return editor->viewport()->mapToGlobal(QPoint(x, y + std::max(1, lineHeight)));
	}
	if (m_clipboardButton && m_clipboardButton->isVisible())
		return m_clipboardButton->mapToGlobal(QPoint(0, m_clipboardButton->height()));
	return mapToGlobal(rect().center());
}

void MainWindow::openClipboardPopupAt(const QPoint &globalAnchor) {
	if (!m_clipboardPopup || !m_clipboardHistory)
		return;
	m_clipboardTargetEditor = currentEditor();
	m_clipboardPopup->refreshFromHistory();
	m_clipboardPopup->showAt(globalAnchor);
}

void MainWindow::showTaskLocation(const QString &file, int line) {
	if (!file.isEmpty()) {
		jumpToLocation(file, line);
		return;
	}
	if (EditorView *editor = currentEditor()) {
		// 同文件的任务条目点击同样是一次查看点跳转，补记历史（跨文件走 jumpToLocation）。
		recordCurrentLocation();
		editor->gotoLine(std::max(0, line));
		editor->centerLine(std::max(0, line));
		editor->setFocus();
		recordCurrentLocation();
	}
}

void MainWindow::createDiagramDock() {
	// 与文件树/项目层次同一列：可拖动、浮动，也可与它们叠成标签。
	m_diagramFilterStack = new QStackedWidget(this);
	m_diagramFilterStack->setObjectName(QStringLiteral("diagramFilterStack"));
	m_diagramDock = new QDockWidget(QStringLiteral("模块图筛选"), this);
	m_diagramDock->setObjectName(QStringLiteral("diagramDock"));
	m_diagramDock->setWidget(m_diagramFilterStack);
	m_diagramDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	m_diagramDock->toggleViewAction()->setText(QStringLiteral("模块图筛选(&M)"));
	addDockWidget(Qt::LeftDockWidgetArea, m_diagramDock);
	if (m_hierarchyDock)
		tabifyDockWidget(m_hierarchyDock, m_diagramDock);
	m_diagramDock->hide();
}

void MainWindow::updateDiagramDock() {
	if (!m_diagramDock || !m_diagramFilterStack)
		return;
	QWidget *filter = nullptr;
	if (m_activeTabs) {
		if (diagram::ModuleDiagramWindow *diagram = diagramAt(m_activeTabs,
			m_activeTabs->currentIndex()))
			filter = diagram->filterWidget();
	}
	if (!filter) {
		m_diagramDock->hide();
		return;
	}
	if (m_diagramFilterStack->indexOf(filter) < 0)
		m_diagramFilterStack->addWidget(filter);
	m_diagramFilterStack->setCurrentWidget(filter);
	filter->show();
	// 切换模块图标签不应把用户整组隐藏的左栏重新弹出来。
	if (!m_leftDocksHidden) {
		m_diagramDock->show();
		m_diagramDock->raise();
	}
}

void MainWindow::createOutlinePanel() {
	m_outline = new OutlinePanel(this);
	connect(m_outline, &OutlinePanel::copySignalPathRequested, this,
		[this](const QString &name, int line) {
			copySignalPathForEditor(currentEditor(), name, line);
		});
	connect(m_outline, &OutlinePanel::addToDiagramRequested, this,
		[this](const QString &name, int line) {
			EditorView *editor = currentEditor();
			if (!editor)
				return;
			const int position = static_cast<int>(
				editor->send(SCI_POSITIONFROMLINE, std::max(0, line)));
			addSignalToModuleDiagram(name, position);
		});
	m_outlineDock = new QDockWidget(QStringLiteral("大纲"), this);
	m_outlineDock->setObjectName(QStringLiteral("outlineDock"));
	m_outlineDock->setWidget(m_outline);
	m_outlineDock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
	m_outlineDock->toggleViewAction()->setText(QStringLiteral("大纲(&O)"));
	addDockWidget(Qt::LeftDockWidgetArea, m_outlineDock);
	m_outline->setPanelDock(m_outlineDock);
	if (m_fileTreeDock)
		tabifyDockWidget(m_fileTreeDock, m_outlineDock);
	if (m_fileTreeDock)
		m_fileTreeDock->raise();

	m_outlineTimer = new QTimer(this);
	m_outlineTimer->setSingleShot(true);
	m_outlineTimer->setInterval(300);
	connect(m_outline, &OutlinePanel::drawModuleDiagramRequested, this,
		[this](const QString &moduleName, const QString &contextPath, bool fromInstance) {
			openModuleDiagramForModule(moduleName, contextPath, fromInstance);
		});
	connect(m_outline, &OutlinePanel::wireUpRequested, this,
		[this](const QString &moduleName, const QString &portName) {
			showWireUpForModule(moduleName, portName);
		});
	connect(m_outlineTimer, &QTimer::timeout, this, &MainWindow::refreshOutline);

	connect(m_outline, &OutlinePanel::lineActivated, this, [this](int line) {
		resetSignalCycle(false);
		navigateTo(QString(), line, 0, true);
	});
	connect(m_outline, &OutlinePanel::portActivated, this,
		[this](const QString &name, int hintLine) { onOutlinePortActivated(name, hintLine); });
	connect(m_outline, &OutlinePanel::signalActivated, this,
		[this](const QString &name, int hintLine) { onOutlineSignalActivated(name, hintLine); });
	connect(m_outline, &OutlinePanel::parameterActivated, this,
		[this](const QString &name, int hintLine) { onOutlineParameterActivated(name, hintLine); });
	connect(m_outline, &OutlinePanel::instanceDefinitionRequested, this,
		[this](const QString &moduleName, int instanceLine) {
			const QVector<project::ProjectIndex::Definition> definitions =
				m_projectIndex.definitions(moduleName);
			if (!definitions.isEmpty()) {
				jumpToLocation(definitions.first().file, definitions.first().line);
				return;
			}
			if (EditorView *editor = currentEditor()) {
				const hdl::HdlDocument parsed = hdl::parseHdl(analysisText(editor->documentText()));
				for (const hdl::HdlUnit &unit : parsed.units) {
					if (unit.name == moduleName) {
						jumpToLocation(editor->filePath(), unit.line);
						return;
					}
				}
			}
			onNotice(QStringLiteral("未找到子模块“%1”的定义").arg(moduleName));
			Q_UNUSED(instanceLine);
		});
	// 大纲「隐式」分组右键：修复入口作用在当前编辑器（大纲显示的就是当前文件）。
	connect(m_outline, &OutlinePanel::implicitFixRequested, this,
		[this](const QString &netName) {
			EditorView *editor = currentEditor();
			if (!editor)
				return;
			const QStringList names = netName.isEmpty()
				? QStringList() : QStringList{netName};
			const int inserted = editor->declareImplicitNets(names);
			onNotice(inserted > 0
				? QStringLiteral("已补 %1 条 wire 声明（默认 1-bit，请按实际补位宽）").arg(inserted)
				: QStringLiteral("没有需要补的隐式线网"));
			refreshOutline();
		});
	connect(m_outline, &OutlinePanel::implicitMarksToggled, this,
		[this](bool enabled) {
			EditorView *editor = currentEditor();
			if (!editor)
				return;
			editor->setImplicitMarksEnabled(enabled);
			onNotice(enabled ? QStringLiteral("已恢复标记隐式线网")
				: QStringLiteral("当前文件不再标记隐式线网"));
		});
}

void MainWindow::onOutlinePortActivated(const QString &name, int hintLine) {
	startOutlineSymbolCycle(name, hintLine, QStringLiteral("端口"));
}

void MainWindow::onOutlineSignalActivated(const QString &name, int hintLine) {
	startOutlineSymbolCycle(name, hintLine, QStringLiteral("信号"));
}

void MainWindow::onOutlineParameterActivated(const QString &name, int hintLine) {
	startOutlineSymbolCycle(name, hintLine, QStringLiteral("参数"));
}

void MainWindow::startOutlineSymbolCycle(const QString &name, int hintLine,
	const QString &category) {
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	if (m_signalCycle.active && m_signalCycle.symbol == name
		&& m_signalCycle.category == category) {
		advanceSignalCycle();
		return;
	}
	resetSignalCycle(false);
	QVector<analysis::SignalStep> steps = analysis::signalCycleSteps(
		editor->documentText(), name, hintLine);
	if (steps.isEmpty()) {
		onNotice(QStringLiteral("%1 %2：没有找到定义、赋值或使用位置")
			.arg(category, name));
		return;
	}
	m_signalCycle.active = true;
	m_signalCycle.symbol = name;
	m_signalCycle.category = category;
	m_signalCycle.steps = std::move(steps);
	m_signalCycle.nextIndex = 0;
	advanceSignalCycle();
}

void MainWindow::advanceSignalCycle() {
	EditorView *editor = currentEditor();
	if (!editor || !m_signalCycle.active || m_signalCycle.steps.isEmpty()) {
		resetSignalCycle(false);
		return;
	}
	const int ordinal = m_signalCycle.nextIndex + 1;
	const analysis::SignalStep step = m_signalCycle.steps.at(m_signalCycle.nextIndex);
	m_signalCycle.nextIndex = (m_signalCycle.nextIndex + 1) % m_signalCycle.steps.size();
	// 大纲里点端口/信号/参数是逐点循环的查看点，每跳一步都记入历史（同一文件内的快路径）。
	recordCurrentLocation();
	editor->selectRange(step.line, step.column, step.length);
	editor->centerLine(step.line);
	editor->setFocus();
	recordCurrentLocation();
	if (m_settings.signalCycleTimeoutSeconds > 0)
		m_signalCycleTimer->start();
	onNotice(QStringLiteral("%1 %2：%3（%4/%5）")
		.arg(m_signalCycle.category, m_signalCycle.symbol,
			analysis::signalStepLabel(step.kind))
		.arg(ordinal).arg(m_signalCycle.steps.size()));
}

void MainWindow::resetSignalCycle(bool notify) {
	const bool wasActive = m_signalCycle.active;
	m_signalCycle = SignalCycle();
	if (m_signalCycleTimer)
		m_signalCycleTimer->stop();
	if (notify && wasActive)
		onNotice(QStringLiteral("信号循环已重置"));
}

void MainWindow::updateOutlineHostTitle() {
	if (!m_outlineHostTitle)
		return;
	QString name = QStringLiteral("大纲");
	if (DocumentService *document = currentDocument()) {
		if (!document->filePath().isEmpty())
			name = QFileInfo(document->filePath()).completeBaseName();
	}
	m_outlineHostTitle->setText(name.isEmpty()
		? QStringLiteral("大纲") : QStringLiteral("大纲 · %1").arg(name));
}

void MainWindow::applyOutlineEmbedding() {
	if (!m_hierarchyDock || !m_outlineDock || !m_hierarchy || !m_outline)
		return;
	const bool embed = m_settings.outlineEmbeddedInHierarchy;
	const bool wasEmbedded = m_hierarchyHost != nullptr;
	if (embed) {
		if (!wasEmbedded) {
			m_outlineDock->hide();
			auto *host = new QWidget;
			host->setObjectName(QStringLiteral("hierarchyOutlineHost"));
			auto *hostLayout = new QVBoxLayout(host);
			hostLayout->setContentsMargins(0, 0, 0, 0);
			hostLayout->setSpacing(0);
			// 两个面板都先从 dock 上摘下，再装进同一个上下 splitter。
			m_hierarchy->setParent(nullptr);
			m_hierarchyDock->setWidget(nullptr);
			m_outline->setParent(nullptr);
			m_outlineDock->setWidget(nullptr);
			auto *splitter = new QSplitter(Qt::Vertical, host);
			splitter->setObjectName(QStringLiteral("hierarchyOutlineSplitter"));
			splitter->setChildrenCollapsible(false);
			splitter->addWidget(m_hierarchy);
			auto *outlineHost = new QWidget(splitter);
			auto *outlineLayout = new QVBoxLayout(outlineHost);
			outlineLayout->setContentsMargins(0, 0, 0, 0);
			outlineLayout->setSpacing(0);
			m_outlineHostTitle = new QLabel(QStringLiteral("大纲"), outlineHost);
			m_outlineHostTitle->setObjectName(QStringLiteral("outlineHostTitle"));
			QFont titleFont = m_outlineHostTitle->font();
			titleFont.setBold(true);
			m_outlineHostTitle->setFont(titleFont);
			m_outlineHostTitle->setContentsMargins(8, 4, 8, 4);
			m_outlineHostTitle->setAutoFillBackground(true);
			outlineLayout->addWidget(m_outlineHostTitle);
			outlineLayout->addWidget(m_outline, 1);
			splitter->addWidget(outlineHost);
			splitter->setStretchFactor(0, 3);
			splitter->setStretchFactor(1, 4);
			splitter->setSizes({260, 420});
			hostLayout->addWidget(splitter, 1);
			m_hierarchyHost = host;
			m_hierarchySplitter = splitter;
			m_hierarchyDock->setWidget(host);
			// 内嵌的大纲没有自己的 dock，「⋯」面板菜单（浮动/关闭）不适用，整条隐藏
			m_outline->setPanelDock(nullptr);
			updateOutlineHostTitle();
		}
		if (m_outlineHostTitle) {
			// Qt5 的 palette(midlight) 会落到系统灰蓝色；显式使用当前主题的按钮底色。
			const Theme &uiTheme = themeById(m_settings.theme);
			const QPalette &palette = uiTheme.customPalette
				? uiTheme.palette : m_systemUiPalette;
			m_outlineHostTitle->setStyleSheet(QStringLiteral(
				"background: %1; color: %2; border-bottom: 1px solid %3;")
				.arg(palette.color(QPalette::Button).name(),
					palette.color(QPalette::WindowText).name(),
					palette.color(QPalette::Mid).name()));
		}
		m_outlineDock->hide();
		m_outlineDock->toggleViewAction()->setEnabled(false);
		m_hierarchyDock->show();
		m_hierarchyDock->raise();
		return;
	}
	if (wasEmbedded) {
		m_hierarchy->setParent(nullptr);
		m_outline->setParent(nullptr);
		m_hierarchyDock->setWidget(m_hierarchy);
		m_outlineDock->setWidget(m_outline);
		m_outline->setPanelDock(m_outlineDock);
		delete m_hierarchyHost;
		m_hierarchyHost = nullptr;
		m_hierarchySplitter = nullptr;
		m_outlineHostTitle = nullptr;
		m_outlineDock->toggleViewAction()->setEnabled(true);
		m_outlineDock->show();
		m_outlineDock->raise();
	}
}

void MainWindow::refreshOutline() {
	scheduleIssuesRefresh();
	if (!m_outline)
		return;
	updateOutlineHostTitle();
	EditorView *editor = currentEditor();
	if (!editor) {
		m_outline->clear();
		return;
	}
	const int tabIndex = currentGlobalIndex();
	const QString language = effectiveLanguageKey(tabIndex);
	// 大纲展开状态的记忆按文档区分：换文件就是换一棵大纲，记忆作废。
	const QString outlineKey = currentDocument() && !currentDocument()->filePath().isEmpty()
		? currentDocument()->filePath()
		: QStringLiteral("tab:%1").arg(tabIndex);
	if (!lang::isHdl(language)) {
		// 文件列表的条件块由编辑器按当前文本自己淡显，不能被这里清掉。
		editor->clearPreprocessDiagnostics();
		if (!lang::isConfigStyled(language))
			editor->setConditionalLines({}, false, false);
		if (language == QLatin1String("python")) {
			refreshPythonOutline(editor, outlineKey);
			return;
		}
		m_outline->setUnavailable(QStringLiteral("%1：结构化大纲仅支持 Verilog/SystemVerilog/UVM")
			.arg(lang::languageTitle(language)));
		return;
	}
	const QByteArray bytes = editor->documentBytes();
	const QString text = QString::fromUtf8(bytes);
	// 大文件不解析大纲：R18 要求"允许显式关闭耗时功能"，这里自动暂停并说明原因
	if (text.size() > kOutlineMaxChars) {
		editor->clearPreprocessDiagnostics();
		m_outline->setUnavailable(QStringLiteral("文件较大（%1 字符），大纲已暂停以保证编辑响应")
			.arg(text.size()));
		return;
	}
	hdl::PreprocessResult pre;
	QString analyzed;
	if (m_settings.conditionalCompilation) {
		analyzed = analysisText(text, &pre);
	} else {
		// 关闭条件编译只表示不裁剪影子文本；孤立的 else/endif 等结构问题仍应提示。
		// 不跟随 include，避免把当前未启用的 include 机制当成实时检查的一部分。
		hdl::PreprocessOptions options = conditionalOptions(
			currentDocument() ? currentDocument()->filePath() : QString());
		options.evaluate = false;
		options.followIncludes = false;
		pre = hdl::preprocess(text, options);
		analyzed = text;
	}
	editor->setConditionalLines(pre.lines, m_settings.conditionalCompilation
		&& m_settings.dimInactiveBranches, m_settings.conditionalCompilation
		&& m_settings.dimInactiveBranches);
	// 语义分析（隐式标记/悬停计数、端口与类指示）和大纲读同一份影子文本。
	editor->setAnalysisText(analyzed, &bytes);
	editor->setPreprocessDiagnostics(pre.diagnostics);
	const auto analyzedDocument = editor->analysisDocument(bytes);
	m_outline->setDocument(*analyzedDocument, outlineKey);
	if (m_settings.sharedAnalysisCache)
		rememberAnalysis(editor, analyzedDocument);
}

void MainWindow::refreshPythonOutline(EditorView *editor, const QString &sourceKey) {
	const QString text = editor->documentText();
	if (text.size() > kOutlineMaxChars) {
		m_outline->setUnavailable(QStringLiteral("文件较大（%1 字符），大纲已暂停以保证编辑响应")
			.arg(text.size()));
		return;
	}
	const python::OutlineDocument document = python::parseOutline(text);
	int classes = 0;
	int functions = 0;
	QVector<const outline::Entry *> pending;
	for (const outline::Entry &entry : document.entries)
		pending.append(&entry);
	while (!pending.isEmpty()) {
		const outline::Entry *entry = pending.takeLast();
		if (entry->kind == QLatin1String("class"))
			++classes;
		else if (entry->kind == QLatin1String("def"))
			++functions;
		for (const outline::Entry &child : entry->children)
			pending.append(&child);
	}
	QStringList counts;
	if (classes > 0)
		counts << QStringLiteral("%1 个类").arg(classes);
	if (functions > 0)
		counts << QStringLiteral("%1 个函数/方法").arg(functions);
	QString summary;
	QString tooltip;
	bool warning = false;
	if (counts.isEmpty()) {
		summary = QStringLiteral("未识别到函数或类");
		tooltip = QStringLiteral("Python 大纲按行首 def/class 与缩进层级生成；"
			"字符串（含三引号）与注释里的同名文本不计入。");
		warning = true;
	} else {
		summary = counts.join(QStringLiteral(" · "));
		tooltip = QStringLiteral("按行首 def/class 与缩进层级生成，不做求值；"
			"方法与内层函数挂在所属类/函数之下，装饰器不单独成项。");
	}
	if (!document.notes.isEmpty()) {
		summary += QStringLiteral(" · %1 条提示").arg(document.notes.size());
		tooltip += QLatin1Char('\n') + document.notes.join(QLatin1Char('\n'));
		warning = true;
	}
	m_outline->setEntries(document.entries, summary, tooltip, warning, sourceKey);
}

void MainWindow::addFileHeader() {
	EditorView *editor = currentEditor();
	DocumentService *document = currentDocument();
	if (!editor || !document) {
		onNotice(QStringLiteral("没有打开的文档"));
		return;
	}
	const QString directory = QDir(hdl::defaultUserTemplateDirectory())
		.filePath(QStringLiteral("headers"));
	const QString path = QDir(directory).filePath(QStringLiteral("default.tmpl"));
	QString templateText;
	const QFileInfo templateInfo(path);
	if (!templateInfo.isFile()) {
		if (!QDir().mkpath(directory)) {
			onNotice(QStringLiteral("无法创建文件头模板目录：%1").arg(directory));
			return;
		}
		templateText = QStringLiteral(
			"// ============================================================\n"
			"// File    : ${name}\n"
			"// Author  : ${user}\n"
			"// Date    : ${date}\n"
			"// Project : ${project}\n"
			"// Purpose :\n"
			"// ============================================================\n\n");
		QFile seed(path);
		if (!seed.open(QIODevice::WriteOnly)) {
			onNotice(QStringLiteral("无法创建默认文件头模板：%1").arg(path));
			return;
		}
		seed.write(templateText.toUtf8());
		seed.close();
		onNotice(QStringLiteral("已创建默认文件头模板：%1；可编辑后再次使用").arg(path));
	} else {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			onNotice(QStringLiteral("无法读取文件头模板：%1").arg(path));
			return;
		}
		templateText = QString::fromUtf8(file.readAll());
	}
	if (templateText.trimmed().isEmpty()) {
		onNotice(QStringLiteral("文件头模板为空：%1").arg(path));
		return;
	}

	QHash<QString, QString> variables;
	const QString filePath = document->filePath();
	const QFileInfo fileInfo(filePath);
	const QString name = fileInfo.completeBaseName().isEmpty()
		? QStringLiteral("unnamed") : fileInfo.completeBaseName();
	QString user = qEnvironmentVariable("USER");
	if (user.isEmpty())
		user = qEnvironmentVariable("LOGNAME");
	if (user.isEmpty())
		user = QStringLiteral("unknown");
	variables.insert(QStringLiteral("name"), name);
	variables.insert(QStringLiteral("file"), filePath);
	variables.insert(QStringLiteral("dir"), fileInfo.absolutePath());
	variables.insert(QStringLiteral("date"), QDate::currentDate().toString(QStringLiteral("yyyy-MM-dd")));
	variables.insert(QStringLiteral("time"), QTime::currentTime().toString(QStringLiteral("HH:mm:ss")));
	variables.insert(QStringLiteral("year"), QString::number(QDate::currentDate().year()));
	variables.insert(QStringLiteral("user"), user);
	variables.insert(QStringLiteral("project"), m_hasProject ? m_project.config.name : QString());
	hdl::HdlTemplate header;
	header.text = templateText;
	header.needsName = templateText.contains(QStringLiteral("${name}"));
	const QString expanded = hdl::expandTemplate(header, name, variables);

	int offset = 0;
	const QString current = editor->documentText();
	if (current.startsWith(QLatin1String("#!"))) {
		const int newline = current.indexOf(QLatin1Char('\n'));
		if (newline >= 0)
			offset = newline + 1;
	}
	QString marker;
	for (const QString &line : expanded.split(QLatin1Char('\n'))) {
		if (!line.trimmed().isEmpty()) {
			marker = line.trimmed();
			break;
		}
	}
	if (!marker.isEmpty() && current.mid(offset).startsWith(marker)) {
		onNotice(QStringLiteral("文件头已存在，未重复添加"));
		return;
	}
	if (!editor->insertFileHeader(expanded)) {
		onNotice(QStringLiteral("无法添加文件头：当前文件只读或不允许修改"));
		return;
	}
	onNotice(QStringLiteral("已添加文件头：%1").arg(name));
	editor->setFocus();
}

void MainWindow::insertTemplate(const hdl::HdlTemplate &entry) {
	insertTemplateAt(entry, -1, -1);
}

void MainWindow::insertTemplateAt(const hdl::HdlTemplate &entry, int replaceStart,
	int replaceEnd) {
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	if (DocumentService *document = currentDocument(); document && document->isLossy()) {
		openEncodingRepairForDocument(document);
		return;
	}

	QString name;
	if (entry.needsName) {
		bool accepted = false;
		name = NameInputDialog::getText(this, &m_input, m_actBuiltinPinyin->isChecked(),
			QStringLiteral("插入模板：%1").arg(entry.title),
			QStringLiteral("名称（替换占位 ${name}）："), QString(), &accepted);
		if (!accepted)
			return;
		if (name.isEmpty()) {
			onNotice(QStringLiteral("名称不能为空，未插入"));
			return;
		}
	}
	const QString expanded = hdl::expandTemplate(entry, name);
	if (replaceStart >= 0 && replaceEnd >= replaceStart) {
		if (!editor->replaceRangeWithText(replaceStart, replaceEnd, expanded)) {
			onNotice(QStringLiteral("无法插入模板：当前文件只读或不允许修改"));
			return;
		}
	} else {
		editor->insertCommittedText(expanded);
	}
	editor->setFocus();
	onNotice(QStringLiteral("已插入模板：%1").arg(entry.title));
}

void MainWindow::insertTemplateFromCompletion(const QString &templateId, int prefixStart,
	int prefixEnd) {
	for (const hdl::HdlTemplate &entry : hdl::templates()) {
		if (entry.id != templateId)
			continue;
		insertTemplateAt(entry, prefixStart, prefixEnd);
		return;
	}
	onNotice(QStringLiteral("模板已不存在：%1").arg(templateId));
}

void MainWindow::insertCodeBlock(const QString &label, const QString &snippet) {
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	if (DocumentService *document = currentDocument(); document && document->isLossy()) {
		openEncodingRepairForDocument(document);
		return;
	}
	if (!editor->insertSnippetAtCaret(snippet)) {
		onNotice(QStringLiteral("无法插入代码块：当前文件只读或不允许修改"));
		return;
	}
	editor->setFocus();
	onNotice(QStringLiteral("已插入代码块：%1").arg(label));
}

bool MainWindow::confirmInsertion(const QString &title, const QString &code) {
	// Enter 明确等于“插入”：不依赖按钮焦点/autoDefault 的细节（实测会落到取消上）
	class PreviewDialog : public QDialog {
	public:
		PreviewDialog(const QString &title, const QString &code, QWidget *parent)
			: QDialog(parent) {
			setWindowTitle(title);
			setModal(true);
			resize(640, 420);
			auto *layout = new QVBoxLayout(this);
			auto *preview = new QPlainTextEdit(this);
			preview->setReadOnly(true);
			preview->setFocusPolicy(Qt::NoFocus);
			preview->setPlainText(code);
			layout->addWidget(preview, 1);
			auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
			QPushButton *insert = buttons->button(QDialogButtonBox::Ok);
			insert->setText(QStringLiteral("插入"));
			insert->setDefault(true);
			layout->addWidget(buttons);
			connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
			connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
			insert->setFocus();
		}

	protected:
		void keyPressEvent(QKeyEvent *event) override {
			if (event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) {
				accept();
				return;
			}
			QDialog::keyPressEvent(event);
		}
	};

	PreviewDialog dialog(title, code, this);
	return dialog.exec() == QDialog::Accepted;
}

void MainWindow::insertBlockAtCursor(const QString &code) {
	EditorView *editor = currentEditor();
	if (!editor || code.isEmpty())
		return;
	QString block = code;
	if (!block.endsWith(QLatin1Char('\n')))
		block += QLatin1Char('\n');
	if (editor->currentColumn() > 0)
		block.prepend(QLatin1Char('\n'));
	editor->insertCommittedText(block);
	editor->setFocus();
}

void MainWindow::generateInstantiation() {
	EditorView *editor = currentEditor();
	if (!editor) {
		onNotice(QStringLiteral("没有可用的编辑区"));
		return;
	}

	const hdl::HdlDocument document = hdl::parseHdl(analysisText(editor->documentText()));
	QVector<const hdl::HdlUnit *> candidates;
	for (const hdl::HdlUnit &unit : document.units) {
		if (unit.hasBody())
			candidates.append(&unit);
	}
	if (candidates.isEmpty()) {
		onNotice(QStringLiteral("当前文件里没有可例化的 module/interface"));
		return;
	}

	const hdl::HdlUnit *unit = candidates.first();
	if (candidates.size() > 1) {
		QStringList names;
		for (const hdl::HdlUnit *candidate : candidates)
			names << QStringLiteral("%1 %2").arg(candidate->kind, candidate->name);
		bool accepted = false;
		const QString picked = QInputDialog::getItem(this, QStringLiteral("生成模块例化"),
			QStringLiteral("选择要例化的模块："), names, 0, false, &accepted);
		if (!accepted)
			return;
		const int index = names.indexOf(picked);
		if (index < 0)
			return;
		unit = candidates.at(index);
	}

	bool accepted = false;
	const QString instance = NameInputDialog::getText(this, &m_input, m_actBuiltinPinyin->isChecked(),
		QStringLiteral("生成模块例化"), QStringLiteral("实例名："),
		QStringLiteral("u_") + unit->name, &accepted);
	if (!accepted)
		return;
	if (instance.trimmed().isEmpty()) {
		onNotice(QStringLiteral("实例名不能为空，未生成"));
		return;
	}

	const QString code = hdl::generateInstance(*unit, instance);
	if (!confirmInsertion(QStringLiteral("模块例化预览 — %1").arg(unit->name), code))
		return;
	insertBlockAtCursor(code);
	onNotice(QStringLiteral("已插入 %1 的例化").arg(unit->name));
}

void MainWindow::updateFileTreeOpenFiles() {
	if (!m_fileTree)
		return;
	QStringList paths;
	for (const Tab &tab : m_tabList) {
		const QString path = tab.document->filePath();
		if (!path.isEmpty())
			paths << path;
	}
	m_fileTree->setOpenFiles(paths);
}

void MainWindow::createSearchPanel() {
	m_searchWindow = new SearchWindow(this);
	m_searchWindow->setObjectName(QStringLiteral("searchWindow"));
	m_searchPanel = m_searchWindow->panel();
	m_searchPanel->setFindHistory(m_settings.searchHistory);
	m_searchPanel->setReplaceHistory(m_settings.replaceHistory);
	if (!m_settings.searchWindowGeometry.isEmpty()) {
		const QByteArray saved = QByteArray::fromBase64(
			m_settings.searchWindowGeometry.toLatin1());
		m_searchWindow->restoreSavedGeometry(saved);
	}
	m_searchWindow->hide();

	m_searchWindowSaveTimer = new QTimer(this);
	m_searchWindowSaveTimer->setSingleShot(true);
	m_searchWindowSaveTimer->setInterval(700);
	connect(m_searchWindowSaveTimer, &QTimer::timeout, this, &MainWindow::saveSearchWindowGeometry);
	connect(m_searchWindow, &SearchWindow::geometryChanged, this,
		&MainWindow::scheduleSearchWindowGeometrySave);
	connect(m_searchPanel, &SearchPanel::historyChanged, this,
		&MainWindow::scheduleSearchWindowGeometrySave);
}

void MainWindow::showSearchPanel() {
	updateSearchSelectionAvailability();
	if (m_searchPanel) {
		EditorView *editor = currentEditor();
		const QString selected = editor ? editor->selectedText().trimmed() : QString();
		if (!selected.isEmpty() && !selected.contains(QLatin1Char('\n')))
			m_searchPanel->setSearchText(selected);
	}
	m_searchWindow->showSearchPanel();
	scheduleSearchWindowGeometrySave();
}

void MainWindow::updateSearchSelectionAvailability() {
	if (!m_searchPanel)
		return;
	EditorView *editor = currentEditor();
	int start = 0;
	int end = 0;
	if (editor)
		editor->selectionByteRange(&start, &end);
	m_searchPanel->setSelectionAvailable(editor && end > start);
}

void MainWindow::scheduleSearchWindowGeometrySave() {
	if (m_searchWindowSaveTimer)
		m_searchWindowSaveTimer->start();
}

void MainWindow::saveSearchWindowGeometry() {
	if (!m_searchWindow)
		return;
	m_settings.searchWindowGeometry = QString::fromLatin1(
		m_searchWindow->saveGeometry().toBase64());
	saveSettings();
}

void MainWindow::wireSearch() {
	m_searchPanel->setInputController(&m_input);
	connect(m_searchPanel, &SearchPanel::findRequested, this, [this](bool backwards) {
		onFindRequested(backwards, false);
	});
	connect(m_searchPanel, &SearchPanel::countRequested, this, &MainWindow::onCountRequested);
	connect(m_searchPanel, &SearchPanel::findAllInFileRequested, this, &MainWindow::onFindAllInFile);
	connect(m_searchPanel, &SearchPanel::openDocumentsSearchRequested, this, &MainWindow::onOpenDocumentsSearch);
	connect(m_searchPanel, &SearchPanel::replaceRequested, this, &MainWindow::onReplaceRequested);
	connect(m_searchPanel, &SearchPanel::replaceAllInFileRequested, this, &MainWindow::onReplaceAllInFile);
	connect(m_searchPanel, &SearchPanel::replaceOpenDocumentsRequested, this,
		&MainWindow::onReplaceOpenDocuments);
	connect(m_searchPanel, &SearchPanel::markAllRequested, this, &MainWindow::onMarkAll);
	connect(m_searchPanel, &SearchPanel::clearMarksRequested, this, &MainWindow::onClearMarks);
	connect(m_searchPanel, &SearchPanel::copyMarkedTextRequested, this, &MainWindow::onCopyMarkedText);
	connect(m_searchPanel, &SearchPanel::projectSearchRequested, this, &MainWindow::onProjectSearch);
	connect(m_searchPanel, &SearchPanel::wholeProjectSearchRequested, this,
		&MainWindow::onWholeProjectSearch);
	connect(m_searchPanel, &SearchPanel::projectReplaceRequested, this, &MainWindow::onProjectReplace);
	connect(m_searchPanel, &SearchPanel::cancelRequested, this, [this] {
		if (qEnvironmentVariableIsSet("SVEDIT_TIMING")) {
			m_cancelTimer.start();
			m_cancelPending = true;
		}
		m_searchRunner.cancel();
		m_searchPanel->setStatus(QStringLiteral("正在取消…"));
	});
	connect(m_searchPanel, &SearchPanel::openMatchRequested, this, &MainWindow::onOpenMatch);
	connect(m_searchPanel, &SearchPanel::closeRequested, this, [this] {
		if (m_searchWindow)
			m_searchWindow->close();
	});
	connect(&m_searchRunner, &SearchRunner::reportReady, this, &MainWindow::onSearchReport);
	connect(&m_replaceRunner, &SearchRunner::reportReady, this, &MainWindow::onReplaceScanReport);
}

QHash<QString, QString> MainWindow::openDocumentContents() const {
	QHash<QString, QString> contents;
	for (const Tab &tab : m_tabList) {
		const QString path = tab.document->filePath();
		if (path.isEmpty())
			continue;
		// 与 SearchModel::scanDirectory 的查找键一致用 canonical 路径：
		// 经符号链接打开的文档才能命中内存内容，而不是被磁盘旧文本顶替。
		const QFileInfo info(path);
		const QString key = info.canonicalFilePath();
		contents.insert(key.isEmpty() ? info.absoluteFilePath() : key,
			tab.editor->documentText());
	}
	return contents;
}

namespace {

/// 每行起始的 UTF-8 字节偏移（行间按 '\n' 计 1 字节），与 SearchMatch 的列口径一致。
QVector<qint64> searchLineStarts(const QString &text)
{
	const QStringList lines = text.split(QLatin1Char('\n'));
	QVector<qint64> starts(lines.size());
	qint64 offset = 0;
	for (int i = 0; i < lines.size(); ++i) {
		starts[i] = offset;
		offset += lines.at(i).toUtf8().size() + 1;
	}
	return starts;
}

} // namespace

void MainWindow::onFindRequested(bool backwards, bool preferSelection) {
	if (m_searchPanel && m_searchPanel->openDocumentsScope()) {
		findInOpenDocuments(backwards, preferSelection);
		return;
	}
	findInCurrentDocument(backwards, preferSelection);
}

void MainWindow::findInOpenDocuments(bool backwards, bool preferSelection) {
	EditorView *editor = currentEditor();
	if (!editor) {
		m_searchPanel->setStatus(QStringLiteral("没有可搜索的打开文档"));
		return;
	}
	SearchOptions options = m_searchPanel->options();
	const QString selected = editor->selectedText().trimmed();
	const bool selectionCandidate = !selected.isEmpty() && !selected.contains(QLatin1Char('\n'));
	const QWidget *focus = QApplication::focusWidget();
	const bool panelFocused = m_searchWindow && m_searchWindow->isVisible() && m_searchPanel->isVisible()
		&& focus && (focus == m_searchPanel || m_searchPanel->isAncestorOf(focus));
	bool useSelection = preferSelection && !panelFocused && selectionCandidate;
	if (!useSelection && options.pattern.trimmed().isEmpty() && selectionCandidate) {
		useSelection = true;
		m_searchPanel->setSearchText(selected);
	}
	if (useSelection) {
		options.pattern = selected;
		if (m_searchPanel->searchText() != selected)
			m_searchPanel->setSearchText(selected);
	}
	if (options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}

	// 按可见页签顺序排列；活动标签页优先，其他分栏按创建顺序追加。
	QVector<Tab *> docs;
	auto appendDocs = [&](QTabWidget *group) {
		if (!group)
			return;
		for (int i = 0; i < group->count(); ++i) {
			auto *view = qobject_cast<EditorView *>(group->widget(i));
			Tab *tab = tabForEditor(view);
			if (tab && tab->document && !tab->document->filePath().isEmpty())
				docs.append(tab);
		}
	};
	appendDocs(m_activeTabs);
	for (Tab &tab : m_tabList) {
		if (tab.group != m_activeTabs && tab.document && !tab.document->filePath().isEmpty())
			docs.append(&tab);
	}
	DocumentService *currentDoc = currentDocument();
	if (docs.isEmpty() || !currentDoc) {
		m_searchPanel->setStatus(QStringLiteral("没有已保存的打开文档"));
		return;
	}

	const QString currentPath = canonicalPath(currentDoc->filePath());
	int startDoc = 0;
	for (int i = 0; i < docs.size(); ++i) {
		if (canonicalPath(docs.at(i)->document->filePath()) == currentPath) {
			startDoc = i;
			break;
		}
	}

	auto scanDoc = [&](int index) {
		Tab *tab = docs.at(index);
		return SearchModel::findInText(canonicalPath(tab->document->filePath()),
			tab->editor->documentText(), options);
	};

	// 起点：当前文档有光标时从当前选区/光标起算——向后取第一个起点不早于选区
	// 后缘（无选区即光标）的命中，向前取最后一个结束不晚于选区前缘的命中；
	// 当前文档不在列表里（例如未命名页签）时退回文档首/尾。
	int anchorStart = 0;
	int anchorEnd = 0;
	const bool anchorValid = docs.at(startDoc)->document == currentDoc;
	if (anchorValid)
		editor->selectionByteRange(&anchorStart, &anchorEnd);

	QVector<SearchMatch> matches = scanDoc(startDoc);
	int chosen = -1;
	int docIndex = startDoc;
	if (!matches.isEmpty()) {
		const int last = static_cast<int>(matches.size()) - 1;
		if (!anchorValid) {
			chosen = backwards ? last : 0;
		} else {
			const QVector<qint64> lineStarts =
				searchLineStarts(docs.at(startDoc)->editor->documentText());
			if (backwards) {
				for (int i = last; i >= 0; --i) {
					const qint64 start = lineStarts.value(matches.at(i).line, 0)
						+ matches.at(i).column;
					if (start + matches.at(i).length <= anchorStart) {
						chosen = i;
						break;
					}
				}
			} else {
				for (int i = 0; i <= last; ++i) {
					const qint64 start = lineStarts.value(matches.at(i).line, 0)
						+ matches.at(i).column;
					if (start >= anchorEnd) {
						chosen = i;
						break;
					}
				}
			}
		}
	}

	bool wrapped = false;
	if (chosen < 0) {
		const int count = docs.size();
		const int maxSteps = options.wrapAround
			? count : (backwards ? startDoc : count - 1 - startDoc);
		for (int step = 1; step <= maxSteps; ++step) {
			int next = backwards ? startDoc - step : startDoc + step;
			if (next < 0 || next >= count) {
				if (!options.wrapAround)
					break;
				next = (next % count + count) % count;
				wrapped = true;
			}
			QVector<SearchMatch> nextMatches = scanDoc(next);
			if (!nextMatches.isEmpty()) {
				docIndex = next;
				matches = nextMatches;
				chosen = backwards ? static_cast<int>(matches.size()) - 1 : 0;
				break;
			}
			if (options.wrapAround && next == startDoc)
				break;
		}
	}

	if (chosen < 0) {
		m_searchPanel->setStatus(options.wrapAround
			? QStringLiteral("打开文档中无匹配")
			: (backwards ? QStringLiteral("已到打开文档开头，未循环查找")
				: QStringLiteral("已到打开文档末尾，未循环查找")));
		return;
	}

	Tab *target = docs.at(docIndex);
	if (target != docs.at(startDoc))
		activateTab(target);
	EditorView *targetEditor = target->editor;
	const SearchMatch &match = matches.at(chosen);
	targetEditor->selectRange(match.line, match.column, match.length);
	targetEditor->setFocus();
	m_fileMatches = matches;
	m_fileMatchIndex = -1;

	QString status = QStringLiteral("打开文档 · %1 · 命中 %2 处 · 第 %3/%4 处")
		.arg(QFileInfo(target->document->filePath()).fileName())
		.arg(matches.size()).arg(chosen + 1).arg(matches.size());
	if (target != docs.at(startDoc))
		status += QStringLiteral(" · 已跳转");
	if (wrapped)
		status += backwards ? QStringLiteral(" · 已回到末尾") : QStringLiteral(" · 已回到开头");
	m_searchPanel->setStatus(status);
	if (wrapped)
		onNotice(backwards ? QStringLiteral("已循环到最后一个打开文档")
			: QStringLiteral("已循环到第一个打开文档"));
}

void MainWindow::findInCurrentDocument(bool backwards, bool preferSelection) {
	EditorView *editor = currentEditor();
	SearchOptions options = m_searchPanel->options();
	const QString selected = editor ? editor->selectedText().trimmed() : QString();
	const bool selectionCandidate = !selected.isEmpty() && !selected.contains(QLatin1Char('\n'));

	const QWidget *focus = QApplication::focusWidget();
	const bool panelFocused = m_searchWindow && m_searchWindow->isVisible() && m_searchPanel->isVisible()
		&& focus && (focus == m_searchPanel || m_searchPanel->isAncestorOf(focus));
	bool useSelection = preferSelection && !panelFocused && selectionCandidate;
	// 搜索框为空时，点击“搜索/下一个”也把当前选中词作为默认查询。
	if (!useSelection && options.pattern.trimmed().isEmpty() && selectionCandidate) {
		useSelection = true;
		m_searchPanel->setSearchText(selected);
	}
	if (useSelection) {
		options.pattern = selected;
		if (m_searchPanel->searchText() != selected)
			m_searchPanel->setSearchText(selected);
	}
	if (!editor || options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}

	const bool selectionScope = !useSelection && m_searchPanel->selectionScope();
	int rangeStart = -1;
	int rangeEnd = -1;
	if (selectionScope) {
		// 命中会改变编辑器选区，所以范围只在"用户给了新选区"或"搜索条件变了"时更新
		const QString signature = QStringLiteral("%1|%2|%3|%4|%5")
			.arg(options.pattern).arg(options.useRegex).arg(options.caseSensitive)
			.arg(options.wholeWord).arg(options.useEscapes);
		int selStart = 0;
		int selEnd = 0;
		editor->selectionByteRange(&selStart, &selEnd);
		const bool signatureChanged = signature != m_lastFindSignature;
		const bool selectionOutsideOldRange = m_selRangeStart < 0
			|| selStart < m_selRangeStart || selEnd > m_selRangeEnd;
		if (signatureChanged || selectionOutsideOldRange) {
			m_selRangeStart = selStart;
			m_selRangeEnd = selEnd;
			m_fileMatchIndex = -1;
		}
		m_lastFindSignature = signature;
		if (m_selRangeStart == m_selRangeEnd) {
			m_searchPanel->setStatus(QStringLiteral("请先在编辑器中选择要搜索的范围"));
			return;
		}
		rangeStart = m_selRangeStart;
		rangeEnd = m_selRangeEnd;
	} else {
		m_selRangeStart = -1;
		m_selRangeEnd = -1;
	}

	const QVector<SearchMatch> matches = SearchModel::findInText(
		QStringLiteral("buffer"), editor->documentText(), options, rangeStart, rangeEnd);

	m_fileMatches = matches;
	if (matches.isEmpty()) {
		m_searchPanel->setStatus(selectionScope
			? QStringLiteral("选区内无匹配")
			: QStringLiteral("无匹配"));
		return;
	}

	// 从末尾回卷到开头（或反过来）时明确提示，避免用户以为没反应。
	bool wrapped = false;
	const int last = static_cast<int>(matches.size()) - 1;
	int chosen = -1;
	if (selectionScope) {
		// 选区是搜索范围而不是起点：按上次的命中序号推进，第一次取范围首/尾。
		if (m_fileMatchIndex < 0 || m_fileMatchIndex >= matches.size()) {
			m_fileMatchIndex = backwards ? last : 0;
		} else if (!backwards) {
			if (m_fileMatchIndex == last) {
				if (!options.wrapAround) {
					m_searchPanel->setStatus(QStringLiteral("已到末尾，未循环查找"));
					return;
				}
				m_fileMatchIndex = 0;
				wrapped = true;
			} else {
				++m_fileMatchIndex;
			}
		} else {
			if (m_fileMatchIndex == 0) {
				if (!options.wrapAround) {
					m_searchPanel->setStatus(QStringLiteral("已到开头，未循环查找"));
					return;
				}
				m_fileMatchIndex = last;
				wrapped = true;
			} else {
				--m_fileMatchIndex;
			}
		}
		chosen = m_fileMatchIndex;
	} else {
		// 普通查找（含替换后的续查）从编辑器当前选区/光标定起点：向后找第一个
		// 起点不早于选区后缘（无选区即光标）的命中，向前找最后一个结束不晚于
		// 选区前缘的命中。命中刚选中时选区就是那一处，下一次自然落到相邻命中。
		int selStart = 0;
		int selEnd = 0;
		editor->selectionByteRange(&selStart, &selEnd);
		const QVector<qint64> lineStarts = searchLineStarts(editor->documentText());
		if (backwards) {
			for (int i = last; i >= 0; --i) {
				const qint64 start = lineStarts.value(matches.at(i).line, 0)
					+ matches.at(i).column;
				if (start + matches.at(i).length <= selStart) {
					chosen = i;
					break;
				}
			}
		} else {
			for (int i = 0; i <= last; ++i) {
				const qint64 start = lineStarts.value(matches.at(i).line, 0)
					+ matches.at(i).column;
				if (start >= selEnd) {
					chosen = i;
					break;
				}
			}
		}
		if (chosen < 0) {
			if (!options.wrapAround) {
				m_searchPanel->setStatus(backwards ? QStringLiteral("已到开头，未循环查找")
					: QStringLiteral("已到末尾，未循环查找"));
				return;
			}
			chosen = backwards ? last : 0;
			wrapped = true;
		}
		m_fileMatchIndex = chosen;
	}

	const SearchMatch &match = matches.at(chosen);
	editor->selectRange(match.line, match.column, match.length);
	editor->setFocus();

	QString status = QStringLiteral("命中 %1 处 · 第 %2/%3 处")
		.arg(matches.size()).arg(chosen + 1).arg(matches.size());
	if (wrapped)
		status += backwards ? QStringLiteral(" · 已回到末尾") : QStringLiteral(" · 已回到开头");
	m_searchPanel->setStatus(status);
	if (wrapped)
		onNotice(backwards ? QStringLiteral("已循环到文件末尾") : QStringLiteral("已循环到文件开头"));
}

void MainWindow::onReplaceAllInFile(const SearchOptions &options, const QString &replacement) {
	EditorView *editor = currentEditor();
	if (!editor || options.pattern.isEmpty())
		return;

	ReplaceOutcome outcome = SearchModel::replaceInText(editor->documentText(), options, replacement);
	if (!outcome.error.isEmpty()) {
		m_searchPanel->setStatus(outcome.error);
		onNotice(outcome.error);
		return;
	}
	if (outcome.replaced == 0) {
		m_searchPanel->setStatus(QStringLiteral("没有可替换的命中"));
		return;
	}

	if (m_searchPanel->selectionScope()) {
		int rangeStart = 0;
		int rangeEnd = 0;
		editor->selectionByteRange(&rangeStart, &rangeEnd);
		if (rangeStart >= rangeEnd) {
			m_searchPanel->setStatus(QStringLiteral("请先在编辑器中选择替换范围"));
			return;
		}
		const QStringList lines = editor->documentText().split(QLatin1Char('\n'));
		QVector<qint64> lineStarts(lines.size());
		qint64 offset = 0;
		for (int i = 0; i < lines.size(); ++i) {
			lineStarts[i] = offset;
			offset += lines.at(i).toUtf8().size() + 1;
		}
		QVector<SearchEdit> filtered;
		for (const SearchEdit &edit : outcome.edits) {
			const qint64 start = lineStarts.value(edit.line, 0) + edit.column;
			const qint64 end = start + edit.length;
			if (start >= rangeStart && end <= rangeEnd)
				filtered.append(edit);
		}
		outcome.edits = filtered;
		outcome.replaced = filtered.size();
		if (outcome.replaced == 0) {
			m_searchPanel->setStatus(QStringLiteral("选区内没有可替换的命中"));
			return;
		}
	}

	const int applied = editor->applyEdits(outcome.edits); // 一次撤销可全部还原
	m_fileMatchIndex = -1;
	m_searchPanel->setStatus(QStringLiteral("已替换 %1 处（未保存）").arg(applied));
	onNotice(QStringLiteral("已替换 %1 处，尚未写入磁盘").arg(applied));
}

void MainWindow::onReplaceRequested(const SearchOptions &options, const QString &replacement) {
	EditorView *editor = currentEditor();
	if (!editor || options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	// 选区必须正好是全文中的一个命中；只看选区自身会把 ^/$ 等锚点误判为命中。
	auto selectionIsMatch = [&]() {
		int start = 0;
		int end = 0;
		editor->selectionByteRange(&start, &end);
		if (start >= end)
			return false;
		const QString text = editor->documentText();
		const QVector<SearchMatch> matches = SearchModel::findInText(
			QStringLiteral("buffer"), text, options);
		const QStringList lines = text.split(QLatin1Char('\n'));
		QVector<qint64> lineStarts(lines.size());
		qint64 offset = 0;
		for (int i = 0; i < lines.size(); ++i) {
			lineStarts[i] = offset;
			offset += lines.at(i).toUtf8().size() + 1;
		}
		for (const SearchMatch &match : matches) {
			const qint64 matchStart = lineStarts.value(match.line, 0) + match.column;
			if (matchStart == start && matchStart + match.length == end)
				return true;
		}
		return false;
	};
	QString selected = editor->selectedText();
	if (!selectionIsMatch()) {
		findInCurrentDocument(false, false);
		editor = currentEditor();
		if (!editor)
			return;
		selected = editor->selectedText();
	}
	if (!selectionIsMatch()) {
		m_searchPanel->setStatus(QStringLiteral("没有可替换的命中"));
		return;
	}
	const ReplaceOutcome outcome = SearchModel::replaceInText(selected, options, replacement);
	if (!outcome.error.isEmpty()) {
		m_searchPanel->setStatus(outcome.error);
		onNotice(outcome.error);
		return;
	}
	if (outcome.replaced == 0) {
		m_searchPanel->setStatus(QStringLiteral("没有可替换的命中"));
		return;
	}
	if (!editor->replaceSelectionWithText(outcome.newText)) {
		m_searchPanel->setStatus(QStringLiteral("当前文档不可写，未替换"));
		return;
	}
	// 下一处从替换文本末尾开始找：替换后光标落在新文本末尾，普通查找从光标起算，
	// 被替换掉的命中不会再命中，也不会跳过紧邻的下一处。
	m_fileMatchIndex = -1;
	m_searchPanel->setStatus(QStringLiteral("已替换 1 处（未保存）"));
	onNotice(QStringLiteral("已替换 1 处，尚未写入磁盘"));
}

void MainWindow::onReplaceOpenDocuments(const SearchOptions &options, const QString &replacement) {
	if (options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	int files = 0;
	int replaced = 0;
	QString firstError;
	for (const Tab &tab : m_tabList) {
		ReplaceOutcome outcome = SearchModel::replaceInText(
			tab.editor->documentText(), options, replacement);
		if (!outcome.error.isEmpty()) {
			if (firstError.isEmpty())
				firstError = outcome.error;
			continue;
		}
		if (outcome.replaced == 0)
			continue;
		const int applied = tab.editor->applyEdits(outcome.edits);
		if (applied > 0) {
			++files;
			replaced += applied;
		}
	}
	m_fileMatchIndex = -1;
	if (replaced == 0) {
		m_searchPanel->setStatus(firstError.isEmpty()
			? QStringLiteral("打开的文件中没有可替换的命中")
			: firstError);
		return;
	}
	const QString status = QStringLiteral("已在 %1 个打开文件替换 %2 处（均未保存）")
		.arg(files).arg(replaced);
	m_searchPanel->setStatus(status);
	onNotice(status);
}

void MainWindow::onMarkAll(const SearchOptions &options, const QColor &color,
	bool wholeLine, bool clearPrevious) {
	EditorView *editor = currentEditor();
	if (!editor || options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	int rangeStart = -1;
	int rangeEnd = -1;
	if (m_searchPanel->selectionScope())
		editor->selectionByteRange(&rangeStart, &rangeEnd);
	const QVector<SearchMatch> matches = SearchModel::findInText(
		QStringLiteral("buffer"), editor->documentText(), options, rangeStart, rangeEnd);
	const int marked = editor->markSearchMatches(matches, color, wholeLine, clearPrevious);
	if (marked == 0) {
		m_searchPanel->setStatus(matches.isEmpty()
			? QStringLiteral("没有可标记的命中")
			: QStringLiteral("标记区间为空"));
		return;
	}
	m_searchPanel->setStatus(QStringLiteral("已标记 %1 处").arg(marked));
}

void MainWindow::onClearMarks() {
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	editor->clearSearchMarks();
	m_searchPanel->setStatus(QStringLiteral("已清除当前文档的标记"));
}

void MainWindow::onCopyMarkedText() {
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	const QString text = editor->markedText();
	if (text.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("当前文档没有标记文本"));
		return;
	}
	QApplication::clipboard()->setText(text);
	m_searchPanel->setStatus(QStringLiteral("已复制 %1 个字符的标记文本").arg(text.size()));
}

void MainWindow::onCountRequested(const SearchOptions &options) {
	EditorView *editor = currentEditor();
	if (!editor || options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	if (m_searchPanel->openDocumentsScope()) {
		int total = 0;
		int files = 0;
		for (const Tab &tab : m_tabList) {
			if (tab.document->filePath().isEmpty())
				continue;
			++files;
			total += SearchModel::findInText(canonicalPath(tab.document->filePath()),
				tab.editor->documentText(), options).size();
		}
		if (files == 0)
			m_searchPanel->setStatus(QStringLiteral("没有已保存的打开文档"));
		else
			m_searchPanel->setStatus(QStringLiteral("打开文档命中 %1 处（%2 个文件）")
				.arg(total).arg(files));
		return;
	}
	int rangeStart = -1;
	int rangeEnd = -1;
	if (m_searchPanel->selectionScope())
		editor->selectionByteRange(&rangeStart, &rangeEnd);
	const QVector<SearchMatch> matches = SearchModel::findInText(
		QStringLiteral("buffer"), editor->documentText(), options, rangeStart, rangeEnd);
	m_searchPanel->setStatus(m_searchPanel->selectionScope()
		? QStringLiteral("选区内命中 %1 处").arg(matches.size())
		: QStringLiteral("当前文件命中 %1 处").arg(matches.size()));
}

void MainWindow::onFindAllInFile(const SearchOptions &options) {
	EditorView *editor = currentEditor();
	if (!editor || options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	int rangeStart = -1;
	int rangeEnd = -1;
	if (m_searchPanel->selectionScope())
		editor->selectionByteRange(&rangeStart, &rangeEnd);
	ScanReport report;
	report.filesScanned = 1;
	report.bytesScanned = editor->documentText().toUtf8().size();
	report.matches = SearchModel::findInText(
		QStringLiteral("buffer"), editor->documentText(), options, rangeStart, rangeEnd);
	const QString path = currentDocument() && !currentDocument()->filePath().isEmpty()
		? QFileInfo(currentDocument()->filePath()).absoluteFilePath() : QStringLiteral("当前文件");
	for (SearchMatch &match : report.matches) {
		match.filePath = path;
		match.fromMemory = true;
	}
	m_fileMatches = report.matches;
	m_fileMatchIndex = -1;
	m_searchPanel->showResults(report);
}

void MainWindow::onOpenDocumentsSearch(const SearchOptions &options) {
	if (options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	ScanReport report;
	for (const Tab &tab : m_tabList) {
		if (tab.document->filePath().isEmpty())
			continue;
		const QString path = QFileInfo(tab.document->filePath()).absoluteFilePath();
		QVector<SearchMatch> matches = SearchModel::findInText(path, tab.editor->documentText(), options);
		for (SearchMatch &match : matches)
			match.fromMemory = true;
		report.matches += matches;
		report.bytesScanned += tab.editor->documentText().toUtf8().size();
		++report.filesScanned;
	}
	if (report.matches.isEmpty())
		m_searchPanel->setStatus(QStringLiteral("已打开的文档中没有匹配"));
	m_searchPanel->showResults(report);
}

void MainWindow::onProjectSearch(const SearchOptions &options, const QString &root) {
	if (options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	if (root.isEmpty() || !QFileInfo(root).isDir()) {
		m_searchPanel->setStatus(QStringLiteral("工作目录无效"));
		return;
	}
	m_searchPanel->setStatus(QStringLiteral("正在搜索 %1 …").arg(root));
	// 之前取消按钮从未被启用，用户无法中止长搜索（AT-18 的"取消 ≤1s"因此不可能达成）
	m_searchPanel->setSearchRunning(true);
	if (qEnvironmentVariableIsSet("SVEDIT_TIMING")) {
		m_searchTimer.start();
		m_searchPending = true;
	}
	m_searchRunner.start(root, options, openDocumentContents());
}

void MainWindow::updateSearchProjectContext() {
	if (!m_searchPanel)
		return;
	m_searchPanel->setProjectContext(m_hasProject, !m_project.uvmFiles.isEmpty());
}

QStringList MainWindow::projectSearchFiles(bool includeUvmLibrary) const {
	QSet<QString> libraryKeys;
	QString uvmHomeKey;
	if (!m_project.config.uvmHome.isEmpty()) {
		const QFileInfo home(m_project.config.uvmHome);
		uvmHomeKey = home.canonicalFilePath().isEmpty()
			? home.absoluteFilePath() : home.canonicalFilePath();
	}
	for (const QString &file : m_project.uvmFiles) {
		const QFileInfo info(file);
		const QString key = info.canonicalFilePath().isEmpty()
			? info.absoluteFilePath() : info.canonicalFilePath();
		if (!key.isEmpty())
			libraryKeys.insert(key);
	}
	const auto isLibraryFile = [&](const QString &key) {
		if (libraryKeys.contains(key))
			return true;
		return !uvmHomeKey.isEmpty()
			&& (key == uvmHomeKey || key.startsWith(uvmHomeKey + QLatin1Char('/')));
	};

	QSet<QString> seen;
	QStringList result;
	const auto add = [&](const QString &path) {
		const QFileInfo info(path);
		if (!info.isFile())
			return;
		const QString canonical = info.canonicalFilePath();
		const QString key = canonical.isEmpty() ? info.absoluteFilePath() : canonical;
		if (key.isEmpty() || seen.contains(key))
			return;
		if (!includeUvmLibrary && isLibraryFile(key))
			return;
		seen.insert(key);
		result.append(key);
	};
	for (const QString &path : m_projectIndex.indexedFiles())
		add(path);
	for (const QString &path : m_project.files)
		add(path);
	std::sort(result.begin(), result.end(), [](const QString &a, const QString &b) {
		return a.compare(b, Qt::CaseInsensitive) < 0;
	});
	return result;
}

void MainWindow::onWholeProjectSearch(const SearchOptions &options, bool includeUvmLibrary) {
	if (options.pattern.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("查找内容为空"));
		return;
	}
	if (!m_hasProject) {
		m_searchPanel->setStatus(QStringLiteral("整个项目搜索需要先打开 .svedit-project 或 .f"));
		return;
	}
	QStringList files = projectSearchFiles(includeUvmLibrary);
	if (options.restrictToGlobs && !options.includeGlobs.isEmpty()) {
		QStringList filtered;
		for (const QString &file : files) {
			if (SearchModel::matchesGlob(QFileInfo(file).fileName(), options.includeGlobs))
				filtered.append(file);
		}
		files = filtered;
	}
	if (files.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("项目中没有可搜索的源文件"));
		return;
	}
	m_searchPanel->setStatus(QStringLiteral("正在搜索整个项目：%1 个文件（%2 UVM 库）…")
		.arg(files.size()).arg(includeUvmLibrary ? QStringLiteral("含") : QStringLiteral("不含")));
	m_searchPanel->setSearchRunning(true);
	if (qEnvironmentVariableIsSet("SVEDIT_TIMING")) {
		m_searchTimer.start();
		m_searchPending = true;
	}
	m_searchRunner.startFiles(files, options, openDocumentContents());
}

void MainWindow::onSearchReport(const ScanReport &report) {
	m_searchPanel->setSearchRunning(false);
	if (qEnvironmentVariableIsSet("SVEDIT_TIMING")) {
		if (m_searchPending) {
			m_searchPending = false;
			fprintf(stderr, "TIMING search matches=%d files=%d elapsed=%lldms cancelled=%d\n",
				static_cast<int>(report.matches.size()), report.filesScanned,
				static_cast<long long>(m_searchTimer.elapsed()), report.cancelled ? 1 : 0);
			fflush(stderr);
		}
		if (m_cancelPending && report.cancelled) {
			m_cancelPending = false;
			fprintf(stderr, "TIMING search-cancel elapsed=%lldms\n",
				static_cast<long long>(m_cancelTimer.elapsed()));
			fflush(stderr);
		}
	}
	m_searchPanel->showResults(report);
}

void MainWindow::onOpenMatch(const SearchMatch &match) {
	if (match.filePath.isEmpty())
		return;
	const QString file = match.filePath == QStringLiteral("当前文件") ? QString() : match.filePath;
	if (!navigateTo(file, match.line, match.column, true))
		return;
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	editor->selectRange(match.line, match.column, match.length);
	editor->setFocus();
}

void MainWindow::onProjectReplace(const SearchOptions &options, const QString &replacement, const QString &root) {
	if (options.pattern.isEmpty() || root.isEmpty())
		return;
	if (!QFileInfo(root).isDir()) {
		m_searchPanel->setStatus(QStringLiteral("工作目录无效"));
		return;
	}

	// 先算出影响范围再征求确认：跨文件替换默认只产生内存中的脏文档，不静默写盘。
	// 扫描放后台线程，确认框在扫描完成后弹出，大工程不会冻住界面。
	m_pendingReplaceOptions = options;
	m_pendingReplaceReplacement = replacement;
	m_replaceScanPending = true;
	m_searchPanel->setStatus(QStringLiteral("正在扫描替换范围 %1 …").arg(root));
	m_replaceRunner.start(root, options, openDocumentContents());
}

void MainWindow::onReplaceScanReport(const ScanReport &report) {
	if (!m_replaceScanPending)
		return;
	m_replaceScanPending = false;
	const SearchOptions options = m_pendingReplaceOptions;
	const QString replacement = m_pendingReplaceReplacement;
	m_pendingReplaceOptions = SearchOptions();
	m_pendingReplaceReplacement.clear();

	if (!report.error.isEmpty()) {
		m_searchPanel->setStatus(report.error);
		return;
	}
	if (report.cancelled) {
		m_searchPanel->setStatus(QStringLiteral("替换范围扫描已取消，未做任何修改"));
		return;
	}
	if (report.matches.isEmpty()) {
		m_searchPanel->setStatus(QStringLiteral("没有命中，无需替换"));
		return;
	}

	QHash<QString, QVector<SearchMatch>> matchesByFile;
	for (const SearchMatch &match : report.matches)
		matchesByFile[match.filePath].append(match);

	const QMessageBox::StandardButton choice = QMessageBox::question(this,
		QStringLiteral("跨文件替换"),
		QStringLiteral("将在 %1 个文件的 %2 处命中执行替换。\n"
			"结果只会写入编辑器中的未保存文档，不会自动覆盖磁盘文件。是否继续？")
			.arg(matchesByFile.size()).arg(report.matches.size()),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (choice != QMessageBox::Yes) {
		m_searchPanel->setStatus(QStringLiteral("已取消跨文件替换"));
		return;
	}

	int appliedFiles = 0;
	int appliedEdits = 0;
	const QStringList files = matchesByFile.keys();
	for (const QString &file : files) {
		if (!openPath(file))
			continue;
		EditorView *editor = currentEditor();
		DocumentService *document = currentDocument();
		if (!editor || !document || document->filePath().isEmpty()
			|| canonicalPath(document->filePath()) != file)
			continue; // 打开失败或路径不一致时跳过，避免改错文件
		const QString currentText = editor->documentText();
		const ReplaceOutcome outcome = SearchModel::replaceInText(currentText, options, replacement);
		if (!outcome.error.isEmpty() || outcome.replaced == 0)
			continue;
		// 扫描是后台执行的，确认前用户可能继续编辑；只应用扫描时确认过的
		// 行列与行文本都未变化的命中，避免替换确认框里没有统计到的内容。
		const QVector<SearchEdit> confirmed = SearchModel::filterEditsToScan(
			outcome.edits, currentText, matchesByFile.value(file));
		if (confirmed.isEmpty())
			continue;
		const int applied = editor->applyEdits(confirmed);
		if (applied <= 0)
			continue;
		appliedEdits += applied;
		++appliedFiles;
	}

	const QString summary = appliedEdits == 0
		? QStringLiteral("当前文本与扫描结果不一致，未替换任何内容")
		: QStringLiteral("已在 %1 个文件替换 %2 处（均未保存）")
			.arg(appliedFiles).arg(appliedEdits);
	m_searchPanel->setStatus(summary);
	onNotice(summary);
}

void MainWindow::updateBuiltinPinyinAction() {
	if (!m_actBuiltinPinyin)
		return;
	const bool enabled = m_actBuiltinPinyin->isChecked();
	const QString label = enabled ? QStringLiteral("中") : QStringLiteral("En");
	m_actBuiltinPinyin->setText(label);
	m_actBuiltinPinyin->setIconText(label);
	m_actBuiltinPinyin->setToolTip(enabled
		? QStringLiteral("内置拼音：开（按钮显示 中）。点击关闭，键盘交回系统输入法。"
			"快捷键 Ctrl+Shift+Space")
		: QStringLiteral("内置拼音：关（按钮显示 En）。点击开启后字母进内置拼音。"
			"快捷键 Ctrl+Shift+Space"));
	if (m_toolBar) {
		// compactToolBarButtons() 会显式 setText；动作文字变化不保证自动同步到按钮。
		if (auto *button = qobject_cast<QToolButton *>(
				m_toolBar->widgetForAction(m_actBuiltinPinyin))) {
			button->setText(label);
			// 与 compactToolBarButtons() 同一口径；按钮会在 En/中 之间切换，
			// 不能沿用按上一个标签算出的固定宽度。
			const QFontMetrics metrics(button->font());
			button->setFixedWidth(metrics.horizontalAdvance(label) + 10);
		}
	}
}

void MainWindow::enableBuiltinPinyin() {
	if (m_actBuiltinPinyin->isEnabled())
		m_actBuiltinPinyin->trigger();
}

void MainWindow::snapshotNow() {
	snapshotDirtyDocuments();
}

void MainWindow::updateStatusBar() {
	updateFlowContext();
	EditorView *editor = currentEditor();
	m_labelMode->setText(m_actBuiltinPinyin->isChecked()
		? QStringLiteral("内置拼音")
		: QStringLiteral("系统输入法"));
	const bool binary = currentDocument() && currentDocument()->binaryPreview();
	m_labelPosition->setVisible(!binary);
	m_labelCarets->setVisible(!binary);
	m_labelEncoding->setVisible(!binary);
	m_labelFont->setVisible(!binary);
	m_labelPosition->setText(editor ? editor->caretLineColumnText() : QStringLiteral("行 -, 列 -"));
	if (DocumentService *document = currentDocument(); document && m_labelEncoding) {
		const LoadReport &report = document->lastLoad();
		const QString eol = report.lineEnding == LineEnding::CrLf ? QStringLiteral("CRLF")
			: (report.lineEnding == LineEnding::Cr ? QStringLiteral("CR") : QStringLiteral("LF"));
		if (report.ok && report.lossy) {
			m_labelEncoding->setText(QStringLiteral("非 UTF-8 · %1%2 处 · %3")
				.arg(report.encodingIssuesTruncated ? QStringLiteral("至少 ") : QString())
				.arg(report.encodingIssues.size()).arg(eol));
			m_labelEncoding->setToolTip(QStringLiteral(
				"文件含非法 UTF-8 字节，已按只读视图打开；修复后才能保存"));
		} else {
			m_labelEncoding->setText(QStringLiteral("%1%2 · %3")
				.arg(QStringLiteral("UTF-8"), report.hadBom ? QStringLiteral("+BOM") : QString(), eol));
			m_labelEncoding->setToolTip(QString());
		}
	} else if (m_labelEncoding) {
		m_labelEncoding->setText(QStringLiteral("UTF-8 · LF"));
		m_labelEncoding->setToolTip(QString());
	}
	m_labelCarets->setText(QStringLiteral("光标 %1").arg(editor ? editor->selectionCount() : 0));
	if (m_labelLanguage)
		m_labelLanguage->setText(editor ? languageSummaryForEditor(editor) : lang::languageTitle("plain"));
	m_labelFont->setText(editor
		? QStringLiteral("%1 %2pt / 行距 %3").arg(editor->resolvedFontFamily())
			.arg(editor->pointSize()).arg(editor->lineSpacingFactor(), 0, 'f', 2)
		: QString());
	// 切换标签后恢复当前 YAML 文件的诊断提醒（内容不变时是空操作）。
	if (editor && effectiveLanguageKey(currentGlobalIndex()) == QLatin1String("yaml"))
		showTransientNotice(yamlDiagnosticsText(editor->yamlIssues()));
	refreshReadOnlyState(currentDocument());
	updateEditActions();
}

void MainWindow::updateEditActions() {
	EditorView *editor = currentEditor();
	const bool hasEditor = editor != nullptr;
	if (m_actOpenInGvim) {
		DocumentService *document = currentDocument();
		m_actOpenInGvim->setEnabled(document && !document->filePath().isEmpty());
	}
	const bool canSave = hasEditor && currentDocument() && !currentDocument()->binaryPreview();
	if (m_actSave)
		m_actSave->setEnabled(canSave);
	if (m_actSaveAs)
		m_actSaveAs->setEnabled(canSave);
	if (m_actRepairEncoding) {
		DocumentService *document = currentDocument();
		m_actRepairEncoding->setEnabled(document && document->isLossy());
	}
	if (m_actUndo)
		m_actUndo->setEnabled(hasEditor && editor->send(SCI_CANUNDO) != 0);
	if (m_actRedo)
		m_actRedo->setEnabled(hasEditor && editor->send(SCI_CANREDO) != 0);
	updateSyntaxHintButton();
}

QString MainWindow::syntaxHintKind() {
	if (QTabWidget *tabs = activeTabs()) {
		const int page = tabs->currentIndex();
		if (diagramAt(tabs, page))
			return QStringLiteral("diagram");
		if (signalPathAt(tabs, page))
			return QStringLiteral("signalpath");
		if (stateGraphAt(tabs, page))
			return QStringLiteral("stategraph");
		if (qobject_cast<CompareView *>(tabs->currentWidget()))
			return QStringLiteral("compare");
	}
	EditorView *editor = currentEditor();
	if (!editor)
		return QStringLiteral("empty");
	DocumentService *document = currentDocument();
	if (!document || document->filePath().isEmpty())
		return QStringLiteral("empty");
	const QString path = document->filePath();
	const QString suffix = QFileInfo(path).suffix().toLower();
	if (suffix == QLatin1String("tmpl"))
		return QStringLiteral("template");
	if (suffix == QLatin1String("svedit-project") || suffix == QLatin1String("f")
		|| suffix == QLatin1String("lst"))
		return QStringLiteral("project");
	const QString language = effectiveLanguageKey(currentGlobalIndex());
	if (lang::isHdl(language))
		return QStringLiteral("hdl");
	if (language == QLatin1String("yaml"))
		return QStringLiteral("yaml");
	return QStringLiteral("text");
}

void MainWindow::updateSyntaxHintButton() {
	if (!m_syntaxHintButton)
		return;
	// 提示按钮常显：每个场景都有可看的内容，避免用户以为功能只对个别文件开放。
	m_syntaxHintButton->setVisible(true);
	const QString kind = syntaxHintKind();
	QString tooltip;
	if (kind == QLatin1String("diagram")) {
		if (QTabWidget *tabs = activeTabs()) {
			if (diagram::ModuleDiagramWindow *diagram = diagramAt(tabs, tabs->currentIndex())) {
				tooltip = diagram->summaryLines().join(QLatin1Char('\n'));
			}
		}
	} else if (kind == QLatin1String("signalpath")) {
		tooltip = QStringLiteral("信号路径图：悬停查看源码片段；空白区滚轮缩放；"
			"框头 X/N 切换路径（默认第 1 路）；折叠按钮可收起整侧或子树");
	} else if (kind == QLatin1String("stategraph")) {
		tooltip = QStringLiteral("状态跳转图：条件可切换具体/序号/智能；"
			"点序号或对应连线在下方显示实际条件；点状态跳回分支源码");
	} else if (kind == QLatin1String("compare")) {
		tooltip = QStringLiteral("文件对比：差异行左右对齐，可忽略空白或同步滚动；"
			"点击工具栏按钮切换显示方式");
	} else if (kind == QLatin1String("template")) {
		tooltip = QStringLiteral(
			"模板语法变量：${name} ${file} ${dir} ${date} ${time} ${user} ${project} ${year}");
	} else if (kind == QLatin1String("project")) {
		tooltip = QStringLiteral(
			"项目/文件列表语法：-f -file -incdir -define -top -env -uvm -uvm_home 等");
	} else if (kind == QLatin1String("hdl")) {
		tooltip = QStringLiteral("HDL 提示：Ctrl+Space 按声明类型补全（系统任务/内建方法）；"
			"F3 跳转定义；悬停查看签名、返回类型与注释");
	} else if (kind == QLatin1String("yaml")) {
		EditorView *editor = currentEditor();
		tooltip = yamlDiagnosticsText(editor ? editor->yamlIssues() : QVector<yaml::Issue>());
	} else if (kind == QLatin1String("text")) {
		tooltip = QStringLiteral("编辑提示：保存、查找替换、语言模式与使用指南");
	} else {
		tooltip = QStringLiteral("快速开始：打开文件/项目，查看快捷键与使用指南");
	}
	if (m_labelReadOnly && m_labelReadOnly->isVisible())
		tooltip += QStringLiteral("\n当前文件只读；保存前请先另存为");
	m_syntaxHintButton->setToolTip(tooltip);
}

void MainWindow::appendTerminalHint(QMenu &menu) {
	// 终端页可见时才有：悬停不再弹窗，路径操作说明收进“提示”菜单（2026-11-19 用户选定）。
#ifndef Q_OS_WIN
	if (!m_outputStack || !m_terminalPanel || !m_issuesDock || !m_issuesDock->isVisible()
		|| m_outputStack->currentWidget() != m_terminalPanel)
		return;
	menu.addSection(QStringLiteral("终端"));
	QAction *action = menu.addAction(
		QStringLiteral("Ctrl+点击打开；应用占用鼠标时 Shift+右键菜单"));
	action->setEnabled(false);
#else
	Q_UNUSED(menu);
#endif
}

void MainWindow::showSyntaxHintMenu() {
	if (!m_syntaxHintButton)
		return;
	const QString kind = syntaxHintKind();
	if (kind == QLatin1String("empty")) {
		QMenu menu(this);
		menu.addSection(QStringLiteral("快速开始"));
		if (m_actOpen)
			menu.addAction(m_actOpen);
		if (m_actOpenProject)
			menu.addAction(m_actOpenProject);
		if (m_actOpenFileList)
			menu.addAction(m_actOpenFileList);
		menu.addSection(QStringLiteral("常用提示"));
		for (const QString &line : QStringList{
			QStringLiteral("Ctrl+Space：HDL 补全（打开源码后可用）"),
			QStringLiteral("F3：跳转定义；悬停查看签名、返回类型与注释"),
			QStringLiteral("通知中心保存最近操作与错误信息") }) {
			QAction *action = menu.addAction(line);
			action->setEnabled(false);
		}
		appendTerminalHint(menu);
		const QSize hint = menu.sizeHint();
		const QPoint button = m_syntaxHintButton->mapToGlobal(QPoint(0, 0));
		QPoint position(button.x() + m_syntaxHintButton->width() - hint.width(),
			button.y() - hint.height());
		if (const QScreen *screen = QGuiApplication::screenAt(button)) {
			const QRect available = screen->availableGeometry();
			position.setX(std::clamp(position.x(), available.left() + 4,
				std::max(available.left() + 4, available.right() - hint.width() - 4)));
			position.setY(std::clamp(position.y(), available.top() + 4,
				std::max(available.top() + 4, available.bottom() - hint.height() - 4)));
		}
		menu.exec(position);
		return;
	}
	if (kind == QLatin1String("signalpath")) {
		QMenu menu(this);
		menu.addSection(QStringLiteral("信号路径图"));
		for (const QString &line : QStringList{
			QStringLiteral("悬停信号名：查看 ±2 行源码片段"),
			QStringLiteral("空白区滚轮：缩放/滚动，不改变编辑区缩放"),
			QStringLiteral("框头 X/N：切换该模块的路径（默认第 1 路）"),
			QStringLiteral("折叠按钮：收起整侧或子树，留出展开区") }) {
			QAction *action = menu.addAction(line);
			action->setEnabled(false);
		}
		appendTerminalHint(menu);
		const QSize hint = menu.sizeHint();
		const QPoint button = m_syntaxHintButton->mapToGlobal(QPoint(0, 0));
		QPoint position(button.x() + m_syntaxHintButton->width() - hint.width(),
			button.y() - hint.height());
		if (const QScreen *screen = QGuiApplication::screenAt(button)) {
			const QRect available = screen->availableGeometry();
			position.setX(std::clamp(position.x(), available.left() + 4,
				std::max(available.left() + 4, available.right() - hint.width() - 4)));
			position.setY(std::clamp(position.y(), available.top() + 4,
				std::max(available.top() + 4, available.bottom() - hint.height() - 4)));
		}
		menu.exec(position);
		return;
	}
	if (kind == QLatin1String("compare")) {
		QMenu menu(this);
		menu.addSection(QStringLiteral("文件对比"));
		for (const QString &line : QStringList{
			QStringLiteral("差异行左右对齐，色块标出新增/删除/修改"),
			QStringLiteral("可忽略空白差异后重新对齐"),
			QStringLiteral("工具栏可切换同步滚动与并排/上下布局") }) {
			QAction *action = menu.addAction(line);
			action->setEnabled(false);
		}
		appendTerminalHint(menu);
		const QSize hint = menu.sizeHint();
		const QPoint button = m_syntaxHintButton->mapToGlobal(QPoint(0, 0));
		QPoint position(button.x() + m_syntaxHintButton->width() - hint.width(),
			button.y() - hint.height());
		if (const QScreen *screen = QGuiApplication::screenAt(button)) {
			const QRect available = screen->availableGeometry();
			position.setX(std::clamp(position.x(), available.left() + 4,
				std::max(available.left() + 4, available.right() - hint.width() - 4)));
			position.setY(std::clamp(position.y(), available.top() + 4,
				std::max(available.top() + 4, available.bottom() - hint.height() - 4)));
		}
		menu.exec(position);
		return;
	}
	if (QTabWidget *tabs = activeTabs()) {
		if (diagram::ModuleDiagramWindow *diagram = diagramAt(tabs, tabs->currentIndex())) {
			QMenu menu(this);
			menu.addSection(QStringLiteral("模块图"));
			for (const QString &line : diagram->summaryLines()) {
				QAction *action = menu.addAction(line);
				action->setEnabled(false);
			}
			appendTerminalHint(menu);
			const QSize hint = menu.sizeHint();
			const QPoint button = m_syntaxHintButton->mapToGlobal(QPoint(0, 0));
			QPoint position(button.x() + m_syntaxHintButton->width() - hint.width(),
				button.y() - hint.height());
			if (const QScreen *screen = QGuiApplication::screenAt(button)) {
				const QRect available = screen->availableGeometry();
				position.setX(std::clamp(position.x(), available.left() + 4,
					std::max(available.left() + 4,
						available.right() - hint.width() - 4)));
				position.setY(std::clamp(position.y(), available.top() + 4,
					std::max(available.top() + 4,
						available.bottom() - hint.height() - 4)));
			}
			menu.exec(position);
			return;
		}
	}
	EditorView *editor = currentEditor();
	if (!editor)
		return;
	DocumentService *document = currentDocument();
	const QString path = document ? document->filePath() : QString();
	const QString suffix = QFileInfo(path).suffix().toLower();
	QMenu menu(this);
	auto addOption = [&menu](const QString &label, const QString &insert,
		const QString &tooltip) {
		QAction *action = menu.addAction(label);
		action->setData(insert);
		action->setToolTip(tooltip);
	};
	if (suffix == QLatin1String("tmpl")) {
		menu.addSection(QStringLiteral("模板变量（点击插入）"));
		addOption(QStringLiteral("${name}      文件名（不含后缀）"), QStringLiteral("${name}"),
			QStringLiteral("新建文件/插入模板时按文件名替换"));
		addOption(QStringLiteral("${file}      当前文件完整路径"), QStringLiteral("${file}"),
			QStringLiteral("当前文件完整路径"));
		addOption(QStringLiteral("${dir}       当前文件所在目录"), QStringLiteral("${dir}"),
			QStringLiteral("当前文件所在目录"));
		addOption(QStringLiteral("${date}      当前日期"), QStringLiteral("${date}"),
			QStringLiteral("yyyy-MM-dd"));
		addOption(QStringLiteral("${time}      当前时间"), QStringLiteral("${time}"),
			QStringLiteral("HH:mm:ss"));
		addOption(QStringLiteral("${user}      登录用户名"), QStringLiteral("${user}"),
			QStringLiteral("当前登录用户名"));
		addOption(QStringLiteral("${project}   当前项目名"), QStringLiteral("${project}"),
			QStringLiteral("当前打开项目的显示名"));
		addOption(QStringLiteral("${year}      当前年份"), QStringLiteral("${year}"),
			QStringLiteral("当前年份"));
	} else if (suffix == QLatin1String("f") || suffix == QLatin1String("lst")) {
		menu.addSection(QStringLiteral("文件列表语法（点击插入）"));
		addOption(QStringLiteral("+incdir+DIR"), QStringLiteral("+incdir+"),
			QStringLiteral("追加 include 搜索目录"));
		addOption(QStringLiteral("+define+NAME=VALUE"), QStringLiteral("+define+"),
			QStringLiteral("预定义宏"));
		addOption(QStringLiteral("-f FILE"), QStringLiteral("-f "),
			QStringLiteral("嵌套文件列表"));
		addOption(QStringLiteral("-v FILE"), QStringLiteral("-v "),
			QStringLiteral("库文件"));
		addOption(QStringLiteral("# svedit-env NAME=VALUE"), QStringLiteral("# svedit-env "),
			QStringLiteral("当前 .f 的局部环境变量"));
	} else if (suffix == QLatin1String("svedit-project")) {
		menu.addSection(QStringLiteral("项目选项（点击插入）"));
		addOption(QStringLiteral("-name NAME          项目显示名"), QStringLiteral("-name "),
			QStringLiteral("项目显示名"));
		addOption(QStringLiteral("-base DIR          解析基准"), QStringLiteral("-base "),
			QStringLiteral("文件列表条目的解析基准"));
		addOption(QStringLiteral("-workspace DIR     文件树工作目录"), QStringLiteral("-workspace "),
			QStringLiteral("文件树与工程搜索使用的工作目录"));
		addOption(QStringLiteral("-f FILE            嵌套文件列表"), QStringLiteral("-f "),
			QStringLiteral("文件列表"));
		addOption(QStringLiteral("-file PATH         源文件"), QStringLiteral("-file "),
			QStringLiteral("显式源文件"));
		addOption(QStringLiteral("-incdir DIR        include 搜索路径"), QStringLiteral("-incdir "),
			QStringLiteral("include 搜索路径"));
		addOption(QStringLiteral("-define NAME=VALUE 预定义宏"), QStringLiteral("-define "),
			QStringLiteral("预定义宏"));
		addOption(QStringLiteral("-top MODULE        顶层模块"), QStringLiteral("-top "),
			QStringLiteral("顶层模块"));
		addOption(QStringLiteral("-env NAME=VALUE    项目环境变量"), QStringLiteral("-env "),
			QStringLiteral("项目级环境变量"));
		addOption(QStringLiteral("-uvm_home DIR      UVM 源码根"), QStringLiteral("-uvm_home "),
			QStringLiteral("UVM 源码根目录"));
		addOption(QStringLiteral("-uvm               加载 UVM"), QStringLiteral("-uvm"),
			QStringLiteral("加载 uvm_home/src 下的 UVM 源码"));
		addOption(QStringLiteral("-doubleClickDrive  双击追踪驱动"), QStringLiteral("-doubleClickDrive"),
			QStringLiteral("默认双击追踪驱动，Shift + 双击查看负载"));
		addOption(QStringLiteral("-filelistbase FILE .f 相对该文件"), QStringLiteral("-filelistbase "),
			QStringLiteral(".f 内相对路径相对该文件所在目录"));
	} else if (lang::isHdl(effectiveLanguageKey(currentGlobalIndex()))) {
		menu.addSection(QStringLiteral("代码提示"));
		for (const QString &line : QStringList{
			QStringLiteral("Ctrl+Space：按声明类型补全（系统任务/内建方法）"),
			QStringLiteral("F3：跳转定义；悬停显示签名、返回类型与注释"),
			QStringLiteral("Ctrl+Shift+D / Ctrl+Shift+L：驱动/负载追踪") }) {
			QAction *action = menu.addAction(line);
			action->setEnabled(false);
		}
		menu.addSection(QStringLiteral("常用结构（点击插入）"));
		addOption(QStringLiteral("always_ff @(posedge clk) …"),
			QStringLiteral("always_ff @(posedge clk) begin\n\nend\n"),
			QStringLiteral("时序逻辑骨架"));
		addOption(QStringLiteral("always_comb …"),
			QStringLiteral("always_comb begin\n\nend\n"),
			QStringLiteral("组合逻辑骨架"));
		addOption(QStringLiteral("function automatic …"),
			QStringLiteral("function automatic void name();\nendfunction\n"),
			QStringLiteral("自动函数骨架"));
		addOption(QStringLiteral("task automatic …"),
			QStringLiteral("task automatic name();\nendtask\n"),
			QStringLiteral("自动任务骨架"));
		addOption(QStringLiteral("class … endclass"),
			QStringLiteral("class name;\nendclass\n"),
			QStringLiteral("类骨架"));
		addOption(QStringLiteral("`uvm_component_utils(…)"),
			QStringLiteral("`uvm_component_utils()\n"),
			QStringLiteral("UVM 组件注册宏"));
	} else if (effectiveLanguageKey(currentGlobalIndex()) == QLatin1String("yaml")) {
		menu.addSection(QStringLiteral("YAML 检查"));
		const QVector<yaml::Issue> issues = editor->yamlIssues();
		if (issues.isEmpty()) {
			QAction *action = menu.addAction(QStringLiteral("未发现问题"));
			action->setEnabled(false);
		} else {
			int shown = 0;
			for (const yaml::Issue &issue : issues) {
				if (shown >= 12)
					break;
				QAction *action = menu.addAction(QStringLiteral("第 %1 行：%2")
					.arg(issue.line + 1).arg(issue.message));
				action->setData(issue.line);
				action->setToolTip(issue.severity == yaml::Severity::Error
					? QStringLiteral("错误") : QStringLiteral("警告"));
				++shown;
			}
			if (issues.size() > shown) {
				QAction *more = menu.addAction(QStringLiteral("还有 %1 条问题")
					.arg(issues.size() - shown));
				more->setEnabled(false);
			}
		}
	} else {
		menu.addSection(QStringLiteral("编辑提示"));
		for (const QString &line : QStringList{
			QStringLiteral("Ctrl+S 保存；Ctrl+F 查找；Ctrl+H 替换"),
			QStringLiteral("视图 → 语言模式可临时切换当前文件语言"),
			QStringLiteral("右键菜单支持复制、粘贴、格式化与外部打开") }) {
			QAction *action = menu.addAction(line);
			action->setEnabled(false);
		}
	}
	if (menu.isEmpty())
		return;
	appendTerminalHint(menu);
	menu.addSeparator();
	QAction *guide = menu.addAction(QStringLiteral("查看完整使用指南…"));
	guide->setData(QString());
	if (effectiveLanguageKey(currentGlobalIndex()) == QLatin1String("yaml")) {
		connect(&menu, &QMenu::triggered, this, [this, guide](QAction *action) {
			if (action == guide) {
				showUsageGuideDialog();
				return;
			}
			if (!action->data().isValid())
				return;
			EditorView *target = currentEditor();
			if (!target)
				return;
			const int line = action->data().toInt();
			const int position = static_cast<int>(target->send(SCI_POSITIONFROMLINE, line));
			target->send(SCI_GOTOPOS, static_cast<uptr_t>(position));
			target->send(SCI_SCROLLCARET);
			target->setFocus();
		});
	} else {
		connect(&menu, &QMenu::triggered, this, [this, suffix](QAction *action) {
			const QString text = action->data().toString();
			if (text.isEmpty()) {
				showUsageGuideDialog();
				return;
			}
			EditorView *target = currentEditor();
			if (!target)
				return;
			const bool lineOption = suffix == QLatin1String("svedit-project")
				|| suffix == QLatin1String("f") || suffix == QLatin1String("lst");
			bool inserted = false;
			if (!lineOption) {
				inserted = target->insertCommittedText(text);
			} else {
				const int selectionStart = static_cast<int>(target->send(SCI_GETSELECTIONSTART));
				const int selectionEnd = static_cast<int>(target->send(SCI_GETSELECTIONEND));
				if (selectionStart != selectionEnd) {
					inserted = target->insertCommittedText(text);
				} else {
					const int line = target->currentLine();
					const int lineStart = static_cast<int>(target->send(SCI_POSITIONFROMLINE, line));
					const int lineEnd = static_cast<int>(target->send(SCI_GETLINEENDPOSITION, line));
					if (target->lineTextAt(line).trimmed().isEmpty()) {
						// 空行：替换该行的空白缩进，让选项从行首开始。
						target->send(SCI_SETSEL, static_cast<uptr_t>(lineStart),
							static_cast<sptr_t>(lineEnd));
						inserted = target->insertCommittedText(text);
					} else {
						// 当前行已有内容：另起一行，选项落在新行行首。
						const int eolMode = static_cast<int>(target->send(SCI_GETEOLMODE));
						const QString newline = eolMode == SC_EOL_CRLF ? QStringLiteral("\r\n")
							: (eolMode == SC_EOL_CR ? QStringLiteral("\r") : QStringLiteral("\n"));
						target->send(SCI_SETEMPTYSELECTION, static_cast<uptr_t>(lineEnd));
						inserted = target->insertCommittedText(newline + text);
					}
				}
			}
			if (!inserted)
				onNotice(QStringLiteral("当前文件只读，无法插入语法提示"));
			target->setFocus();
		});
	}
	const QSize hint = menu.sizeHint();
	const QPoint button = m_syntaxHintButton->mapToGlobal(QPoint(0, 0));
	QPoint position(button.x() + m_syntaxHintButton->width() - hint.width(),
		button.y() - hint.height());
	if (const QScreen *screen = QGuiApplication::screenAt(button)) {
		const QRect available = screen->availableGeometry();
		position.setX(std::clamp(position.x(), available.left() + 4,
			std::max(available.left() + 4, available.right() - hint.width() - 4)));
		position.setY(std::clamp(position.y(), available.top() + 4,
			std::max(available.top() + 4, available.bottom() - hint.height() - 4)));
	}
	menu.exec(position);
}

void MainWindow::onNotice(const QString &message) {
	const QString text = message.trimmed();
	if (text.isEmpty())
		return;
	m_notifications.add(text);
	m_noticeText = text;
	updateNoticeLabel();
	updateNotificationButton();
}

void MainWindow::showTransientNotice(const QString &text) {
	// 与 onNotice 的区别：不写入通知历史。编辑期的即时状态（如 YAML 诊断）
	// 每次按键都会变化，进入通知中心只会刷屏。
	if (m_noticeText == text)
		return;
	m_noticeText = text;
	updateNoticeLabel();
}

QString MainWindow::yamlDiagnosticsText(const QVector<yaml::Issue> &issues) {
	if (issues.isEmpty())
		return QStringLiteral("YAML 格式检查：未发现问题");
	int errors = 0;
	int warnings = 0;
	for (const yaml::Issue &issue : issues) {
		if (issue.severity == yaml::Severity::Error)
			++errors;
		else
			++warnings;
	}
	const yaml::Issue &first = issues.first();
	return QStringLiteral("YAML：%1 错误 / %2 警告，第 %3 行：%4")
		.arg(errors).arg(warnings).arg(first.line + 1).arg(first.message);
}

void MainWindow::updateNoticeLabel() {
	if (!m_labelNotice)
		return;
	const QString singleLine = m_noticeText.simplified();
	m_labelNotice->setToolTip(m_noticeText);
	if (m_labelNotice->width() > 20) {
		m_labelNotice->setText(m_labelNotice->fontMetrics().elidedText(singleLine,
			Qt::ElideRight, m_labelNotice->width()));
	} else {
		m_labelNotice->setText(singleLine);
	}
}

void MainWindow::updateNotificationButton() {
	if (!m_noticeButton)
		return;
	const int unread = m_notifications.unreadCount();
	m_noticeButton->setText(unread > 0
		? QStringLiteral("通知 (%1)").arg(unread) : QStringLiteral("通知"));
	m_noticeButton->setToolTip(unread > 0
		? QStringLiteral("通知中心：%1 条未读").arg(unread)
		: QStringLiteral("通知中心"));
	QFont font = m_noticeButton->font();
	font.setBold(unread > 0);
	m_noticeButton->setFont(font);
}

QString MainWindow::terminalDirectory() {
	QString directory;
	if (DocumentService *document = currentDocument(); document
		&& !document->filePath().isEmpty()) {
		const QFileInfo info(document->filePath());
		directory = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
	}
	if (directory.isEmpty() || !QFileInfo(directory).isDir()) {
		if (m_fileTree)
			directory = m_fileTree->rootDirectory();
	}
	return directory;
}

void MainWindow::openTerminalHere() {
	openTerminalAt(terminalDirectory());
}

void MainWindow::locateIssueInLog(const QString &origin, const QString &message) {
	if (!origin.startsWith(QLatin1String("lint:")))
		return;
	const QString id = origin.mid(5);
	if (id == QLatin1String("builtin")) {
		onNotice(QStringLiteral("内置 Lint 不写运行日志，无法定位到日志"));
		return;
	}
	const lint::ToolConfig tool = lintToolById(id);
	const QString name = tool.id.isEmpty() ? id : tool.name;
	const QString source = QStringLiteral("Lint:") + name;
	showLogView();
	const LogPanel::LocateResult result = m_logPanel ? m_logPanel->locate(source, message)
		: LogPanel::LocateResult::SourceMissing;
	if (result == LogPanel::LocateResult::SourceMissing)
		onNotice(QStringLiteral("日志里没有 %1 的运行记录，先运行一次该工具").arg(source));
	else if (result == LogPanel::LocateResult::TextMissing)
		onNotice(QStringLiteral("日志中没有该问题的原文，已定位到 %1 最近一次运行").arg(source));
}

void MainWindow::showTerminalView() {
#ifndef Q_OS_WIN
	if (!m_outputStack || !m_terminalPanel)
		return;
	m_outputStack->setCurrentWidget(m_terminalPanel);
	showOutputDock();
	// 只是切页时不打断已有 shell；未启动才按当前目录起一个。
	if (!m_terminalPanel->running())
		m_terminalPanel->startShell(terminalDirectory());
#else
	openTerminalAt(terminalDirectory(), true);
#endif
}

void MainWindow::openTerminalAt(const QString &directory, bool forceExternal) {
#ifndef Q_OS_WIN
	if (!m_outputStack || !m_terminalPanel)
		return;
	if (!forceExternal) {
		m_outputStack->setCurrentWidget(m_terminalPanel);
		showOutputDock();
	}
#else
	Q_UNUSED(forceExternal);
#endif
	QString target = directory;
	if (target.isEmpty() || !QFileInfo(target).isDir())
		target = QDir::homePath();
	// 目录落在某个 Perforce client 视图下时，把该 client 的连接变量带进 shell；
	// P4PASSWD 仍只跟随本进程环境，不写入任何脚本。
	QMap<QString, QString> env;
	if (const P4Client *client = p4::matchClient(m_settings.p4Clients, target)) {
		if (!client->client.trimmed().isEmpty())
			env.insert(QStringLiteral("P4CLIENT"), client->client.trimmed());
		if (!client->port.trimmed().isEmpty())
			env.insert(QStringLiteral("P4PORT"), client->port.trimmed());
		if (!client->user.trimmed().isEmpty())
			env.insert(QStringLiteral("P4USER"), client->user.trimmed());
	}
#ifndef Q_OS_WIN
	if (!forceExternal && m_settings.terminalOpenMode == QLatin1String("embedded")) {
		// 在输出坞的终端页里起 shell（已运行时由面板发 cd）。
		m_terminalPanel->startShell(target, env);
		onNotice(env.isEmpty()
			? QStringLiteral("终端：%1").arg(QDir::toNativeSeparators(target))
			: QStringLiteral("终端：%1（P4CLIENT=%2）")
				.arg(QDir::toNativeSeparators(target),
					env.value(QStringLiteral("P4CLIENT"))));
		return;
	}
#endif
	// 终端页“独立窗口”或设置显式选择独立终端窗口。
	const terminal::LaunchResult result = terminal::launchAt(target,
		terminalProgramOverride(m_settings), env);
	if (result.started) {
		onNotice(env.isEmpty()
			? QStringLiteral("已在终端中打开：%1（%2）")
				.arg(QDir::toNativeSeparators(target), QFileInfo(result.program).fileName())
			: QStringLiteral("已在终端中打开：%1（%2，P4CLIENT=%3）")
				.arg(QDir::toNativeSeparators(target), QFileInfo(result.program).fileName(),
					env.value(QStringLiteral("P4CLIENT"))));
	} else {
		onNotice(result.error);
	}
}

void MainWindow::openInGvim(const QString &path, int line) {
	if (path.isEmpty()) {
		onNotice(QStringLiteral("当前文件尚未保存，无法在 gvim 中打开"));
		return;
	}
	const QFileInfo info(path);
	if (!info.isFile()) {
		QMessageBox::warning(this, QStringLiteral("在 gvim 中打开"),
			QStringLiteral("文件不存在：%1").arg(path));
		return;
	}

	const int index = indexOfPath(path);
	if (index >= 0) {
		Tab &tab = m_tabList[index];
		if (tab.document->isDirty()) {
			QMessageBox box(this);
			box.setIcon(QMessageBox::Question);
			box.setWindowTitle(QStringLiteral("在 gvim 中打开"));
			box.setText(QStringLiteral("“%1” 有未保存修改。").arg(info.fileName()));
			box.setInformativeText(QStringLiteral(
				"gvim 打开的是磁盘版本。直接打开磁盘版本时，gvim 保存后回到 SVEdit "
				"会提示外部修改；选择保存则先写入当前修改。"));
			QPushButton *save = box.addButton(QStringLiteral("保存并打开"),
				QMessageBox::AcceptRole);
			box.addButton(QStringLiteral("打开磁盘版本"), QMessageBox::DestructiveRole);
			QPushButton *cancel = box.addButton(QStringLiteral("取消"),
				QMessageBox::RejectRole);
			box.setDefaultButton(save);
			box.exec();
			if (!box.clickedButton() || box.clickedButton() == cancel)
				return;
			if (box.clickedButton() == save) {
				activateTab(index);
				saveFile();
				if (tab.document->isDirty())
					return;
			}
		}
		if (line <= 0 && tab.editor)
			line = tab.editor->currentLine() + 1;
	}
	if (line <= 0)
		line = 1;

	const QString absolute = info.absoluteFilePath();
	const QString directory = info.absolutePath();
	const QString gvim = external::gvimProgram(m_settings.externalGvim);
	if (!gvim.isEmpty()
		&& QProcess::startDetached(gvim, external::gvimArguments(absolute, line), directory)) {
		onNotice(QStringLiteral("已在 gvim 中打开 %1（第 %2 行）")
			.arg(info.fileName()).arg(line));
		return;
	}
	const QString override = qEnvironmentVariable("SVEDIT_GVIM").trimmed();
	if (gvim.isEmpty() && !override.isEmpty()) {
		onNotice(QStringLiteral("SVEDIT_GVIM 不可执行：%1，改用终端 vim").arg(override));
	}
	if (!m_settings.fallbackToTerminalVim) {
		QMessageBox::warning(this, QStringLiteral("在 gvim 中打开"),
			QStringLiteral("未找到可用的 gvim，且设置中已关闭“找不到 gvim 时用终端 vim/nvim”。\n"
				"请在 设置 → 外部工具 中指定 gvim 路径，或打开该回退选项。"));
		return;
	}

	const QString nvim = QStandardPaths::findExecutable(QStringLiteral("nvim"));
	const QString vim = nvim.isEmpty()
		? QStandardPaths::findExecutable(QStringLiteral("vim")) : nvim;
	if (vim.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("在 gvim 中打开"),
			QStringLiteral("未找到 gvim/nvim/vim。\n"
				"可安装 gvim，或设置 SVEDIT_GVIM 指向 gvim 可执行文件。"));
		return;
	}
	QStringList command{vim};
	command << QStringLiteral("+%1").arg(line) << absolute;
	const terminal::LaunchResult result = terminal::launchAt(directory,
		terminalProgramOverride(m_settings), {}, command);
	if (!result.started) {
		QMessageBox::warning(this, QStringLiteral("在终端中打开失败"), result.error);
		return;
	}
	onNotice(QStringLiteral("已在终端 %1 中打开 %2（第 %3 行）")
		.arg(QFileInfo(vim).fileName(), info.fileName()).arg(line));
}

void MainWindow::showNotificationCenter() {
	NotificationDialog dialog(&m_notifications, this);
	connect(&dialog, &NotificationDialog::changed, this,
		&MainWindow::updateNotificationButton);
	dialog.exec();
	updateNotificationButton();
}

void MainWindow::createTiming(EditorView *rtl) {
	QByteArray data;
	if (rtl) {
		const auto selected = rtl->selectedText();
		data = svdiag::Wave::fromRtl(analysisText(selected.isEmpty() ? rtl->documentText() : selected));
		if (data.isEmpty()) {
			onNotice("未找到信号声明，请选中 RTL 端口或信号定义。");
			return;
		}
	}
	if (!svdiag::editWave(this, data)) return;
	QFileDialog dialog(this, "新建时序图", "timing.wavejson", "WaveJSON (*.wavejson)");
	dialog.setAcceptMode(QFileDialog::AcceptSave);
	dialog.setDefaultSuffix("wavejson");
	while (dialog.exec() == QDialog::Accepted) {
		const auto path = dialog.selectedFiles().value(0);
		if (path.endsWith(".wavejson", Qt::CaseInsensitive) && !QFileInfo::exists(path)) {
			QFile file(path);
			if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
				if (file.write(data) == data.size() && file.flush()) {
					file.close();
					openPath(path);
					return;
				}
				file.remove();
			}
		}
		QMessageBox::warning(this, "新建时序图", "请指定可写目录下尚不存在的 .wavejson 文件。");
	}
}

void MainWindow::locateDrawingLabel(const QString &label) {
	QStringList choices;
	QVector<project::ProjectIndex::Definition> defs;
	static const QRegularExpression token("[a-zA-Z_][a-zA-Z_0-9$]*");
	auto matches = token.globalMatch(label.left(1024));
	while (matches.hasNext()) {
		const auto name = matches.next().captured();
		for (const auto &def : m_projectIndex.definitions(name)) {
			const auto choice = QString("%1   %2:%3").arg(name, def.file).arg(def.line + 1);
			if (!choices.contains(choice)) {
				choices.append(choice);
				defs.append(def);
			}
		}
	}
	if (defs.isEmpty()) {
		onNotice("当前项目索引中未找到对应的模块定义");
		return;
	}
	const int i = defs.size() == 1 ? 0 : choices.indexOf(QInputDialog::getItem(this, "定位模块", "定义", choices, 0, false));
	if (i >= 0) jumpToLocation(defs[i].file, defs[i].line);
}

void MainWindow::showProjectWaves() {
	const auto &config = m_project.config;
	const QString root = m_hasProject
		? (QFileInfo(config.workspaceRoot).isDir() ? config.workspaceRoot : config.baseDir)
		: m_settings.workspaceRoot;
	m_waveFiles->scan(root);
	m_waveDock->show();
	m_waveDock->raise();
}

void MainWindow::addSignalToWave(EditorView *editor, const QString &symbol, int line) {
	if (!lang::isHdl(editor->languageKey()))
		return;
	const QString source = editor->filePath();
	int first = 0, last = 0;
	editor->selectionByteRange(&first, &last);
	QVector<QPair<QString, int>> batch;
	if (last > first && (symbol.isEmpty() || editor->selectedText().trimmed() != symbol)) {
		const auto bytes = editor->documentText().toUtf8();
		const auto doc = hdl::parseHdl(analysisTextForFile(QString::fromUtf8(bytes), source));
		const auto *unit = hdl::unitAtLine(doc, editor->lineAtPosition(first));
		if (!unit || hdl::unitAtLine(doc, editor->lineAtPosition(last - 1)) != unit) {
			onNotice(QStringLiteral("请在同一模块内选择要加入波形的代码"));
			return;
		}
		QSet<QString> candidates;
		for (const auto &port : unit->ports)
			candidates.insert(port.name);
		for (const auto &decl : unit->declarations)
			candidates.insert(decl.name);
		for (const auto &net : hdl::findImplicitNets(*unit, doc))
			candidates.insert(net.name);

		editor->send(SCI_COLOURISE, first, last);
		auto ident = [](char c) {
			return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z')
				|| (c >= '0' && c <= '9') || c == '_' || c == '$';
		};
		for (int i = first; i < last && i < bytes.size();) {
			if (!ident(bytes.at(i))) {
				++i;
				continue;
			}
			const int start = i;
			while (i < bytes.size() && ident(bytes.at(i)))
				++i;
			if (i > last || (start && (ident(bytes.at(start - 1)) || bytes.at(start - 1) == '`'))
				|| !editor->isSignalToken(start))
				continue;
			int prev = start - 1;
			while (prev >= 0 && QByteArray(" \t\n\r").contains(bytes.at(prev)))
				--prev;
			if (prev >= 0 && bytes.at(prev) == '.')
				continue;
			const auto name = QString::fromUtf8(bytes.mid(start, i - start));
			if (candidates.remove(name))
				batch.append(qMakePair(name, editor->lineAtPosition(start)));
		}
	}
	if (batch.isEmpty() && (symbol.isEmpty() || (last > first && editor->selectedText().trimmed() != symbol))) {
		onNotice(QStringLiteral("选区中未找到可加入波形的信号"));
		return;
	}
	auto *target = m_waveTarget.data();
	if (!target || indexOfEditor(target) < 0) {
		target = nullptr;
		for (const auto &tab : m_tabList)
			if (tab.editor->findChild<svwave::WaveView *>())
				target = tab.editor;
	}
	if (!target) {
		const auto path = QFileDialog::getOpenFileName(this, QStringLiteral("选择仿真波形"),
			ProjectWaves::waveDirectory(m_settings.workspaceRoot.isEmpty() ? QFileInfo(source).absolutePath() : m_settings.workspaceRoot),
			QStringLiteral("VCD / FST (*.vcd *.fst *.VCD *.FST)"));
		if (path.isEmpty() || !openPath(path)) return;
		target = currentEditor();
	}
	if (auto *wave = target->findChild<svwave::WaveView *>()) {
		activateTab(indexOfEditor(target));
		if (batch.isEmpty())
			wave->addSymbol(symbol, source, line);
		else
			wave->addSymbols(batch, source);
	}
}

void MainWindow::locateWaveSignal(EditorView *wave, QString file, int line, const QString &fullName) {
	QStringList parts = fullName.split('.');
	const QString name = parts.takeLast().section('[', 0, 0).trimmed();
	if (name.isEmpty()) return;
	if (file.isEmpty() || !QFileInfo(file).isFile()) {
		// 仿真器可能加上 tb、TOP 等前缀，从靠近信号的实例向外比较。
		struct Match { QString file, module; int line; QVector<PathHierarchyNode> chain; };
		QVector<Match> best;
		int score = -1;
		for (const auto &unit : traceUnits(QString())) {
			if (unit.file.isEmpty()) continue;
			int declaration = -1;
			for (const auto &port : unit.unit.ports)
				if (port.name == name) declaration = port.line;
			for (const auto &item : unit.unit.declarations)
				if (item.name == name) declaration = item.line;
			if (declaration < 0) continue;
			int rank = parts.value(parts.size() - 1) == unit.unit.name ? 1 : 0;
			QVector<PathHierarchyNode> matched;
			for (const auto &chain : hierarchyPathsForFile(unit.file)) {
				if (chain.isEmpty() || chain.last().moduleName != unit.unit.name) continue;
				int n = 0;
				while (n < chain.size() && n < parts.size()
					&& chain.at(chain.size() - n - 1).label == parts.at(parts.size() - n - 1)) ++n;
				if (n > 0 && n >= rank) {
					rank = n;
					matched = chain;
				}
			}
			if (rank < score) continue;
			if (rank > score) best.clear();
			score = rank;
			best.append({unit.file, unit.unit.name, declaration, matched});
		}
		if (best.isEmpty()) {
			onNotice(QStringLiteral("工程和已打开的 RTL 中未找到 %1 的声明").arg(fullName));
			return;
		}
		int choice = 0;
		if (best.size() > 1) {
			QMenu menu(wave);
			for (int i = 0; i < best.size(); ++i) {
				const auto &hit = best.at(i);
				menu.addAction(QStringLiteral("%1.%2 · %3:%4").arg(hit.module, name, hit.file)
					.arg(hit.line + 1))->setData(i);
			}
			auto *action = menu.exec(QCursor::pos());
			if (!action) return;
			choice = action->data().toInt();
		}
		const auto &hit = best.at(choice);
		file = hit.file;
		line = hit.line;
		if (!hit.chain.isEmpty()) rememberHierarchyChoice(file, hit.chain);
	}
	// 未打开的 RTL 要在源码组中新建，避免把下方波形盖掉。
	if (auto *tab = tabForEditor(wave)) {
		auto *group = tab->group;
		if (isDetachedGroup(group)) setActiveGroup(m_tabs);
		else if (m_secondaryTabs) setActiveGroup(group == m_tabs ? m_secondaryTabs : m_tabs);
	}
	if (!navigateTo(file, line, 0, true)) return;
	auto *editor = currentEditor();
	const auto text = editor->documentText().section('\n', line, line);
	const auto match = QRegularExpression(QStringLiteral("(?<![a-zA-Z0-9_$])%1(?![a-zA-Z0-9_$])")
		.arg(QRegularExpression::escape(name))).match(text);
	if (match.hasMatch())
		editor->selectRange(line, text.left(match.capturedStart()).toUtf8().size(), name.toUtf8().size());
	editor->window()->raise();
	editor->window()->activateWindow();
}

void MainWindow::openWaveLayout(const QString &path) {
	if (DocumentService::waveformPath(path) && m_waveBehindOutput)
		m_issuesDock->hide();
	if (!openPath(path) || !DocumentService::waveformPath(path)) return;
	auto *editor = currentEditor();
	if (editor && DocumentService::waveformPath(editor->filePath()))
		stackWave(editor);
}

void MainWindow::stackWave(EditorView *editor) {
	if (m_issuesDock) m_issuesDock->hide();
	Tab *tab = tabForEditor(editor);
	if (!tab) return;
	if (isDetachedGroup(tab->group))
		moveTabToGroup(tab, m_tabs, -1);
	if (!m_secondaryTabs) {
		if (tab->group->count() > 1)
			splitTab(tab, Qt::BottomEdge);
		else
			onNotice(QStringLiteral("打开源码后可使用上下布局"));
		return;
	}
	auto *bottom = qobject_cast<QTabWidget *>(m_editorSplit->widget(1));
	if (!bottom) return;
	m_editorSplit->setOrientation(Qt::Vertical);
	if (tab->group != bottom) {
		if (tab->group->count() > 1)
			moveTabToGroup(tab, bottom, -1);
		else
			m_editorSplit->insertWidget(0, bottom);
	}
	const int half = qMax(1, m_editorSplit->height() / 2);
	m_editorSplit->setSizes({half, half});
}

void MainWindow::syncMediaPreview(EditorView *editor, const QByteArray &raw) {
	const QString path = editor->filePath();
	const bool svg = path.endsWith(".svg", Qt::CaseInsensitive);
	auto *view = editor->findChild<MediaPreview *>();
	const auto ext = QFileInfo(path).suffix().toLower();
	const bool wave = ext == "wavejson" || ext == "wavedrom" || path.endsWith(".wave.json", Qt::CaseInsensitive)
		|| (ext == "json" && ((raw.isEmpty() && view && view->findChild<QAction *>("editTiming"))
			|| (raw.contains("\"wave\"") && svdiag::Wave().parse(raw).isEmpty())));
	if (view && view->property("previewType").toString() != ext) {
		editor->setFocusProxy(nullptr);
		delete view;
		view = nullptr;
	}
	if (!svg && !wave && !path.endsWith(".csv", Qt::CaseInsensitive) && !DocumentService::binaryPreviewPath(path)) {
		if (view) {
			editor->setFocusProxy(nullptr);
			delete view;
		}
		return;
	}
	if (!view) {
		view = new MediaPreview(editor);
		if (auto *sheet = view->findChild<SheetView *>())
			sheet->applyFonts(m_settings);
		view->setProperty("previewType", ext);
		if (auto *sim = view->findChild<svwave::WaveView *>()) {
			m_waveTarget = editor;
			sim->enableProjectBrowser();
			auto *menu = sim->layoutMenu();
			auto *before = menu->actions().first();
			auto layoutAction = [menu, before](const QString &name, const QString &text) {
				auto *action = new QAction(text, menu);
				action->setObjectName(name);
				menu->insertAction(before, action);
				return action;
			};
			auto *stack = layoutAction("waveStack", QStringLiteral("默认布局（上方源码，下方波形）"));
			auto *detach = layoutAction("waveDetach", QStringLiteral("独立窗口"));
			auto *dock = layoutAction("waveDock", QStringLiteral("回到主窗口标签页"));
			menu->insertSeparator(before);
			connect(stack, &QAction::triggered, this, [this, editor] { stackWave(editor); });
			connect(detach, &QAction::triggered, this, [this, editor] {
				auto *tab = tabForEditor(editor);
				if (!tab || isDetachedGroup(tab->group)) return;
				if (mainEditorTabCount() == 1) addDocumentTab(QString());
				if (detachTab(tabForEditor(editor), mapToGlobal(QPoint(100, 60)))) {
					if (auto *win = windowForGroup(tabForEditor(editor)->group))
						win->resize(size().boundedTo(win->screen()->availableGeometry().size()));
				}
			});
			connect(dock, &QAction::triggered, this, [this, editor] {
				auto *tab = tabForEditor(editor);
				if (tab && tab->group != m_tabs) moveTabToGroup(tab, m_tabs, -1);
				activateTab(indexOfEditor(editor));
				raise();
				activateWindow();
			});
			connect(menu, &QMenu::aboutToShow, this, [this, editor, detach, dock] {
				auto *tab = tabForEditor(editor);
				detach->setEnabled(tab && !isDetachedGroup(tab->group));
				dock->setEnabled(tab && tab->group != m_tabs);
			});
			connect(sim, &svwave::WaveView::browseProject, this, &MainWindow::showProjectWaves);
			connect(sim, &svwave::WaveView::locate, this, [this, editor](const QString &file, int line, const QString &name) {
				locateWaveSignal(editor, file, line, name);
			});
		}
		connect(view, &MediaPreview::locate, this, &MainWindow::locateDrawingLabel);
		connect(view, &MediaPreview::activated, this, [this, editor] {
			if (DocumentService::waveformPath(editor->filePath())) m_waveTarget = editor;
			if (auto *tab = tabForEditor(editor))
				setActiveGroup(tab->group);
		});
		view->show();
		view->raise();
	}
	view->load(svg || wave ? editor->documentText().toUtf8() : raw);
}

void MainWindow::syncMarkdownEditor() {
	if (!m_markdownAction)
		return;
	EditorView *editor = currentEditor();
	if (editor && DocumentService::waveformPath(editor->filePath())) m_waveTarget = editor;
	if (m_svgAction) {
		bool csv = editor && editor->filePath().endsWith(".csv", Qt::CaseInsensitive);
		const bool wave = editor && editor->findChild<QAction *>("editTiming");
		m_svgAction->setText(wave ? "时序图 / 源码" : csv ? "CSV 表格 / 源码" : "SVG 预览 / 源码");
		m_svgAction->setVisible(wave || csv || (editor && editor->filePath().endsWith(".svg", Qt::CaseInsensitive)));
	}
	const bool markdown = editor && !editor->findChild<MediaPreview *>() && !isDetachedGroup(activeTabs())
		&& editor->languageKey() == QStringLiteral("markdown");
	if (markdown) {
		QSignalBlocker blocker(m_markdownAction);
		m_markdownAction->setChecked(!editor->property("markdownSource").toBool());
	}
	m_markdownAction->setEnabled(markdown);
	m_markdownAction->setVisible(markdown);
	if (!markdown || !m_markdownAction->isChecked())
		editor = nullptr;
	if (m_markdownEditor && m_markdownEditor->parentWidget() == editor)
		return;
	if (m_markdownEditor) {
		auto *previous = m_markdownEditor->parentWidget();
		m_markdownEditor->hide();
		m_markdownEditor->deleteLater();
		m_markdownEditor = nullptr;
		if (previous == currentEditor())
			previous->setFocus();
	}
	if (editor) {
		m_markdownEditor = new MarkdownEditor(editor, m_markdownAction);
		m_markdownEditor->setFonts(m_settings);
		connect(m_markdownEditor, &MarkdownEditor::openDocument, this,
			[this](const QString &path, const QString &fragment) {
				if (openPath(path) && !fragment.isEmpty() && m_markdownEditor) {
					auto *page = m_markdownEditor.data();
					QTimer::singleShot(0, page, [page, fragment] { page->jumpTo(fragment); });
				}
			});
		QTimer::singleShot(0, m_markdownEditor, [this, editor] {
			if (currentEditor() == editor && m_fileTree)
				m_fileTree->revealDocument(editor->filePath());
		});
		m_markdownEditor->refresh(m_settings.theme);
		m_markdownEditor->show();
		m_markdownEditor->raise();
		m_markdownEditor->focusText();
	}
}

void MainWindow::updateTitle() {
	syncMarkdownEditor();
	if (m_markdownEditor) {
		QStringList files;
		for (const auto &tab : m_tabList)
			if (tab.document && !tab.document->filePath().isEmpty())
				files << tab.document->filePath();
		m_markdownEditor->setOpenFiles(files);
	}
	QTabWidget *group = activeTabs();
	if (isDetachedGroup(group))
		group = m_tabs; // 主窗口标题只跟随主窗口的标签组
	EditorView *titleEditor = group ? qobject_cast<EditorView *>(group->currentWidget()) : nullptr;
	Tab *titleTab = tabForEditor(titleEditor);
	DocumentService *document = titleTab ? titleTab->document : nullptr;
	const bool pathTab = group && signalPathAt(group, group->currentIndex());
	diagram::StateGraphView *graphTab = group
		? stateGraphAt(group, group->currentIndex()) : nullptr;
	const QString name = pathTab ? QStringLiteral("信号路径图")
		: (graphTab ? QStringLiteral("状态跳转图 · %1").arg(graphTab->selector())
			: (document ? fileNameOrUntitled(document->filePath()) : QStringLiteral("未命名")));
	const bool dirty = document && document->isDirty();
	QString title = QStringLiteral("%1%2 — SVEdit M1 开发版（%3 个标签）")
		.arg(dirty ? QStringLiteral("! ") : QString(), name).arg(m_tabList.size());
	if (m_hasProject)
		title += QStringLiteral(" · 项目 %1").arg(m_project.config.name);
	setWindowTitle(title);
	updateFileTreeOpenFiles();
	updatePathBar();
}

void MainWindow::showFontDiagnostics() {
	EditorView *editor = currentEditor();
	QMessageBox::information(this, QStringLiteral("字体诊断"),
		BundledFont::diagnosticsText(editor ? editor->pointSize() : 12));
}

void MainWindow::checkForUpdates(bool automatic) {
	if (auto *existing = findChild<UpdateDialog *>()) {
		if (!automatic) existing->present();
		return;
	}
	auto *dialog = new UpdateDialog(this, [this] {
		if (!saveAllDirtyDocuments()) return false;
		saveSession();
		saveWindowLayout();
		return true;
	});
	connect(dialog, &UpdateDialog::backgroundError, this, &MainWindow::onNotice);
	dialog->check(automatic);
}

void MainWindow::showAboutDialog() {
	// 非模态单实例：与更新日志一致，再次触发只提到最前，避免堆叠窗口。
	for (AboutDialog *existing : findChildren<AboutDialog *>()) {
		existing->show();
		existing->raise();
		existing->activateWindow();
		return;
	}
	AboutDialog *dialog = new AboutDialog(this);
	connect(dialog, &AboutDialog::updateRequested, this, [this] { checkForUpdates(); });
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
}

void MainWindow::showUsageGuideDialog() {
	for (UsageGuideDialog *existing : findChildren<UsageGuideDialog *>()) {
		existing->show();
		existing->raise();
		existing->activateWindow();
		return;
	}
	UsageGuideDialog *dialog = new UsageGuideDialog(this);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
}

void MainWindow::showChangelogDialog() {
	// 非模态：已打开时只是提到最前，不堆叠多个窗口。
	for (ChangelogDialog *existing : findChildren<ChangelogDialog *>()) {
		existing->show();
		existing->raise();
		existing->activateWindow();
		return;
	}
	ChangelogDialog *dialog = new ChangelogDialog(this);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->show();
	dialog->raise();
	dialog->activateWindow();
}

void MainWindow::showEnvironmentDiagnostics() {
	EditorView *editor = currentEditor();
	const QString qtVersion = QString::fromLatin1(qVersion());
	const QString fontPath = BundledFont::isAvailable()
		? BundledFont::install().path : QStringLiteral("(不可用)");
	const QString dictionary = m_engine.isReady()
		? QStringLiteral("%1 条，来自 %2").arg(m_engine.entryCount()).arg(m_engine.sourcePath())
		: QStringLiteral("(未加载)");
	const QString preedit = m_input.isPreeditActive()
		? m_input.preeditRaw() : QStringLiteral("(空)");

	QStringList lines;
	lines << QStringLiteral("Qt 运行版本: %1（主版本 %2）").arg(qtVersion).arg(compat::qtMajorVersion());
	lines << QStringLiteral("应用版本: %1").arg(QCoreApplication::applicationVersion());
	const QString resourceRoot = ResourcePaths::root();
	lines << QStringLiteral("资源根目录: %1").arg(resourceRoot.isEmpty()
		? QStringLiteral("(未找到)") : resourceRoot);
	lines << QStringLiteral("随包字体: %1").arg(fontPath);
	lines << QStringLiteral("解析字体家族: %1").arg(editor ? editor->resolvedFontFamily() : QString());
	lines << QStringLiteral("内置词库: %1").arg(dictionary);
	lines << QStringLiteral("内置拼音: %1，预编辑: %2")
		.arg(m_actBuiltinPinyin->isChecked() ? QStringLiteral("开") : QStringLiteral("关"))
		.arg(preedit);
	lines << QStringLiteral("标签数: %1，光标数: %2")
		.arg(m_tabList.size()).arg(editor ? editor->selectionCount() : 0);
	lines << QStringLiteral("恢复快照目录: %1%2").arg(m_recovery.root(),
		m_recovery.isPrivate() ? QStringLiteral("（仅本人可读写）") : QStringLiteral("（权限偏松，请检查）"));
	// 键盘路径诊断：ssh -X 场景下输入法守护进程不可达时按键会被输入法层整个吞掉，
	// 这一行用来区分"内置拼音坏了"与"根本没拿到按键"。
	const QString display = qEnvironmentVariable("DISPLAY");
	const bool forwarded = !display.isEmpty() && !display.startsWith(QLatin1Char(':'))
		&& !display.startsWith(QLatin1String("unix:"));
	lines << QStringLiteral("键盘路径: DISPLAY=%1（%2），QT_IM_MODULE=%3，会话总线=%4")
		.arg(display.isEmpty() ? QStringLiteral("(未设置)") : display,
			forwarded ? QStringLiteral("X11 转发") : QStringLiteral("本机"),
			qEnvironmentVariable("QT_IM_MODULE").isEmpty()
				? QStringLiteral("(未设置)") : qEnvironmentVariable("QT_IM_MODULE"),
			qEnvironmentVariableIsSet("DBUS_SESSION_BUS_ADDRESS")
				? QStringLiteral("有") : QStringLiteral("无"));
	if (forwarded && qEnvironmentVariable("QT_IM_MODULE") != QLatin1String("none")) {
		lines << QStringLiteral("提醒: 这是 X11 转发会话且未禁用平台输入法模块。若键盘无响应，"
			"请用随包启动脚本（会自动禁用）或设 QT_IM_MODULE=none 后重试；"
			"内置拼音不需要系统输入法。");
	}
	QMessageBox::information(this, QStringLiteral("环境诊断"), lines.join(QLatin1Char('\n')));
}

void MainWindow::changeEvent(QEvent *event) {
	QMainWindow::changeEvent(event);
	if (event->type() == QEvent::ActivationChange && isActiveWindow())
		activateMainGroupContext();
}

bool MainWindow::saveAllDirtyDocuments() {
	for (Tab &tab : m_tabList) {
		if (!tab.document->isDirty()) continue;
		if (tab.document->filePath().isEmpty()) {
			if (!saveDocumentAs(*tab.document, tab.editor)) return false;
			continue;
		}
		QString error;
		if (!tab.document->saveCurrent(textForSaving(tab.editor), &error)) {
			QMessageBox::critical(this, QStringLiteral("保存失败"), error);
			return false;
		}
	}
	return true;
}

void MainWindow::closeEvent(QCloseEvent *event) {
	// 独立窗口先归位：m_tabList 本来就包含全部标签，退出流程照旧统一询问。
	const QVector<DetachedEditorWindow *> detached = m_detachedWindows;
	for (DetachedEditorWindow *win : detached)
		dockTabsBack(win);
	bool anyDirty = false;
	for (const Tab &tab : m_tabList) {
		if (tab.document->isDirty()) {
			anyDirty = true;
			break;
		}
	}

	bool allSaved = false;
	if (anyDirty) {
		const QMessageBox::StandardButton choice = QMessageBox::question(this,
			QStringLiteral("有未保存的文档"),
			QStringLiteral("存在未保存修改。保存全部并退出？\n（选择“放弃”会保留恢复快照，供下次启动找回）"),
			QMessageBox::SaveAll | QMessageBox::Discard | QMessageBox::Cancel);

		if (choice == QMessageBox::Cancel) {
			event->ignore();
			return;
		}
		if (choice == QMessageBox::SaveAll) {
			if (!saveAllDirtyDocuments()) {
				event->ignore();
				return;
			}
			allSaved = true;
		}
	}

	// 本来就干净或全部保存成功时，清掉本实例标签对应的快照；未保存退出（放弃）
	// 时保留快照供下次找回。只按 id/路径清：恢复目录跨实例共享，
	// 全量 removeAll 会误删其他正在运行实例的活跃快照。
	if (!anyDirty || allSaved) {
		for (int i = 0; i < m_tabList.size(); ++i)
			discardSnapshotFor(i);
	}

	if (m_hasProject)
		captureProjectFilesState();
	saveSearchWindowGeometry();
	saveWindowLayout();
	saveSettings(); // 布局未恢复时 saveWindowLayout 会提前返回，这里兜底落盘项目文件状态
	saveSession();
	m_pinyinUserStore.flush(); // 错误由 errorOccurred 转入通知；析构时还会兜底刷新。
	event->accept();
}

} // namespace svedit
