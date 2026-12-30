#include <QTextTable>
// 多标签、脏标记与崩溃快照的端到端链路验证（offscreen，状态目录重定向到临时目录）。
#include "app/MainWindow.h"
#include "project/ProjectFile.h"
#include "app/ChangelogDialog.h"
#include "issues/IssuesPanel.h"
#include "log/LogPanel.h"
#include "log/RunLog.h"
#include "app/EncodingRepairDialog.h"
#include "app/Version.h"
#include "PtyGuard.h"
#include "project/ProjectDialog.h"
#include "input/TextInputEdit.h"
#include "app/ProjectHistoryDialog.h"
#include "app/PathBar.h"
#include "app/CompareView.h"
#include "diagram/ModuleDiagramWindow.h"
#include "diagram/StateGraphView.h"
#include "app/SearchWindow.h"
#include "app/SignalPathWindow.h"
#include "app/TracePopup.h"
#include "app/DetachedEditorWindow.h"
#include "app/EditorTabBar.h"
#include "tasks/TasksPanel.h"
#include "doc/RecoveryStore.h"
#include "editor/EditorView.h"
#include "editor/Minimap.h"
#include "hdl/HdlTemplates.h"
#include "app/Theme.h"
#include "app/SettingsDialog.h"
#include "terminal/TerminalPanel.h"
#include "terminal/GhosttyTerminalView.h"
#include "lint/LintRunner.h"
#include "lint/LintTool.h"
#include "settings/AppSettings.h"
#include "hierarchy/HierarchyPanel.h"
#include "outline/OutlinePanel.h"
#include "search/SearchPanel.h"
#include "tree/FileTreePanel.h"
#include "resources/BundledFont.h"
#include "resources/ResourcePaths.h"
#include "uvm/UvmHierarchyPanel.h"

#include <QAction>
#include <QCheckBox>
#include <QAbstractItemView>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QClipboard>
#include <QAbstractButton>
#include <QApplication>
#include <QKeyEvent>
#include <QByteArray>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDockWidget>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QPlainTextEdit>
#include <QStackedWidget>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QGuiApplication>
#include <QImage>
#include <QTextBrowser>
#include <QLabel>
#include <QLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QWheelEvent>
#include <QMap>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <QShortcut>
#include <QSpinBox>
#include <QTabBar>
#include <QTableWidget>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalSpy>
#include <QStatusBar>
#include <QSplitter>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QDeadlineTimer>
#include <QToolBar>
#include <QHeaderView>
#include <QToolButton>
#include <QToolTip>
#include <QTreeView>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QUrl>
#include <QtTest>

#include <cmath>

using svedit::AppSettings;
using svedit::CompareView;
using svedit::DetachedEditorWindow;
using svedit::DocumentService;
using svedit::EditorView;
using svedit::EncodingRepairDialog;
using svedit::MainWindow;
using svedit::MinimapMode;
using svedit::MinimapWidget;
using svedit::RecoveryRecord;
using svedit::RecoveryStore;
using svedit::SearchOptions;
using svedit::SettingsStore;
using svedit::SessionState;

class TestMainWindowTabs : public QObject {
	Q_OBJECT

private:
	QString makeSample(const QString &dirPath, const QString &name) const {
		const QString path = QDir(dirPath).filePath(name);
		QFile file(path);
		if (file.open(QIODevice::WriteOnly)) {
			file.write("module demo (\n    input logic clk\n);\nendmodule\n");
			file.close();
		}
		return path;
	}

	static QString writeSwitchProject(const QString &dirPath, const QString &name,
		bool withExtra) {
		const QString root = QDir(dirPath).filePath(name);
		if (!QDir().mkpath(root))
			return QString();
		QFile top(QDir(root).filePath(name + QStringLiteral("_top.sv")));
		if (!top.open(QIODevice::WriteOnly))
			return QString();
		top.write("module " + name.toUtf8() + "_top; endmodule\n");
		top.close();
		QString body = QStringLiteral("-name %1\n-base .\n-workspace .\n-file %1_top.sv\n")
			.arg(name);
		if (withExtra) {
			QFile extra(QDir(root).filePath(QStringLiteral("extra.sv")));
			if (!extra.open(QIODevice::WriteOnly))
				return QString();
			extra.write("module extra; endmodule\n");
			extra.close();
			body += QStringLiteral("-file extra.sv\n");
		}
		body += QStringLiteral("-top %1_top\n").arg(name);
		const QString projectPath = QDir(root).filePath(name + QStringLiteral(".svedit-project"));
		QFile project(projectPath);
		if (!project.open(QIODevice::WriteOnly))
			return QString();
		project.write(body.toUtf8());
		project.close();
		return projectPath;
	}

	QTreeWidgetItem *findOutlineItem(QTreeWidget *tree, const QString &prefix) const {
		for (QTreeWidgetItemIterator it(tree); *it; ++it) {
			if ((*it)->text(0).startsWith(prefix))
				return *it;
		}
		return nullptr;
	}

	/// 把按钮从其真实背景上裁下来；按钮可能住在模块图独立窗口或主窗口 dock 里，
	/// 统一按按钮自己的顶层取图，避免跨窗口坐标映射。
	QImage grabNamedButton(MainWindow &window, const QString &objectName) const {
		auto *button = window.findChild<QToolButton *>(objectName);
		if (!button)
			return QImage();
		return grabButtonRegionIn(button->window(), objectName);
	}

	QImage grabButtonRegionIn(QWidget *root, const QString &objectName) const {
		auto *button = root->findChild<QToolButton *>(objectName);
		if (!button)
			return QImage();
		const QImage shot = root->grab().toImage().convertToFormat(QImage::Format_ARGB32);
		const QRect rect(button->mapTo(root, QPoint(0, 0)), button->size());
		return shot.copy(rect.intersected(shot.rect()));
	}

	/// 打开模块图窗口（与 themeSwitchUpdatesOpenModuleDiagram 同一条入口链路）。
	svedit::diagram::ModuleDiagramWindow *openDiagramForProbe(MainWindow &window,
		const QString &file) const {
		if (!window.openPath(file))
			return nullptr;
		EditorView *editor = window.currentEditor();
		if (!editor)
			return nullptr;
		const QByteArray bytes = editor->documentText().toUtf8();
		const int pos = bytes.indexOf("module top");
		if (pos < 0)
			return nullptr;
		if (!QMetaObject::invokeMethod(editor, "drawModuleDiagramRequested",
				Q_ARG(QString, QStringLiteral("top")), Q_ARG(int, pos)))
			return nullptr;
		svedit::diagram::ModuleDiagramWindow *diagram = nullptr;
		for (int i = 0; i < 60 && !diagram; ++i) {
			QTest::qWait(50);
			diagram = window.findChild<svedit::diagram::ModuleDiagramWindow *>();
		}
		if (!diagram)
			return nullptr;
		diagram->show();
		QTest::qWait(150);
		return diagram;
	}

	/// 裁片底色取出现最多的像素（QMap 保证并列时结果稳定），墨色取与底色明暗差最大的像素。
	/// 返回 +1 表示字比底亮、-1 表示字比底暗、0 表示裁片里认不出墨色。
	int inkPolarity(const QImage &image) const {
		if (image.isNull() || image.width() < 8 || image.height() < 8)
			return 0;
		QMap<QRgb, int> counts;
		for (int y = 0; y < image.height(); ++y) {
			for (int x = 0; x < image.width(); ++x)
				++counts[image.pixel(x, y)];
		}
		QRgb modal = 0;
		int modalCount = -1;
		for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
			if (it.value() > modalCount) {
				modalCount = it.value();
				modal = it.key();
			}
		}
		const QColor base = QColor::fromRgba(modal);
		const int baseLum = base.red() + base.green() + base.blue();
		int bestDelta = 0;
		int bestLum = baseLum;
		for (int y = 0; y < image.height(); ++y) {
			for (int x = 0; x < image.width(); ++x) {
				const QColor c = image.pixelColor(x, y);
				const int lum = c.red() + c.green() + c.blue();
				const int delta = qAbs(lum - baseLum);
				if (delta > bestDelta) {
					bestDelta = delta;
					bestLum = lum;
				}
			}
		}
		if (bestDelta < 90)
			return 0;
		return bestLum > baseLum ? 1 : -1;
	}

	/// 裁片里最亮/最暗的两个像素，用来直接读出文字色与底色。
	QString describeColors(const QImage &image) const {
		QColor dark, light;
		int darkLum = 1 << 30, lightLum = -1;
		for (int y = 0; y < image.height(); ++y) {
			for (int x = 0; x < image.width(); ++x) {
				const QColor c = image.pixelColor(x, y);
				const int lum = c.red() + c.green() + c.blue();
				if (lum < darkLum) { darkLum = lum; dark = c; }
				if (lum > lightLum) { lightLum = lum; light = c; }
			}
		}
		return QStringLiteral("dark=%1 light=%2").arg(dark.name(), light.name());
	}

	bool switchThemeViaDialog(MainWindow &window, const QString &themeId) {
		QAction *settingsAction = nullptr;
		for (QAction *action : window.findChildren<QAction *>()) {
			if (action->shortcut() == QKeySequence(QStringLiteral("Ctrl+,")))
				settingsAction = action;
		}
		if (!settingsAction)
			return false;
		bool accepted = false;
		QTimer::singleShot(0, &window, [&] {
			auto *dialog = window.findChild<svedit::SettingsDialog *>();
			if (!dialog)
				return;
			QComboBox *themeCombo = nullptr;
			for (QComboBox *combo : dialog->findChildren<QComboBox *>()) {
				if (combo->findData(themeId) >= 0) {
					themeCombo = combo;
					break;
				}
			}
			if (!themeCombo) {
				dialog->close();
				return;
			}
			themeCombo->setCurrentIndex(themeCombo->findData(themeId));
			accepted = QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
		settingsAction->trigger();
		QTest::qWait(120);
		return accepted;
	}

private slots:
	void cleanup() {
		qunsetenv("SVEDIT_P4");
		qunsetenv("SVEDIT_FAKE_P4_LOG");
		qunsetenv("SVEDIT_GVIM");
		qunsetenv("SVEDIT_GVIM_LOG");
	}

	void navyThemeRoundTrip() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.path().toLocal8Bit());
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		const auto path = writeScratch(dir.path(), "demo.sv", "module demo; endmodule\n");
		QVERIFY(w.openPath(path));
		auto *editor = w.currentEditor();
		const auto source = editor->documentText();
		QVERIFY(switchThemeViaDialog(w, "navy"));
		QCOMPARE(SettingsStore(dir.filePath("settings.json")).load().theme, QString("navy"));
		QCOMPARE(svedit::currentTheme().editor.keyword, QColor("#115fa8"));
		QCOMPARE(w.palette().color(QPalette::Window), QColor("#f5f7fa"));
		QCOMPARE(w.centralWidget()->palette().color(QPalette::Window), QColor("#f5f7fa"));
		QVERIFY(w.mainToolBar()->styleSheet().contains("#15263c"));
		QVERIFY(w.styleSheet().contains("waveSignals"));
		QVERIFY(switchThemeViaDialog(w, "sepia"));
		QCOMPARE(w.palette().color(QPalette::Window), QColor("#f4ecd8"));
		QCOMPARE(w.centralWidget()->palette().color(QPalette::Window), QColor("#f4ecd8"));
		QVERIFY(!w.mainToolBar()->styleSheet().contains("#15263c"));
		QVERIFY(!w.styleSheet().contains("waveSignals"));
		QCOMPARE(w.currentEditor(), editor);
		QCOMPARE(editor->documentText(), source);
	}

	void legacyToolbarGetsOwnRow() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.path().toLocal8Bit());
		QMainWindow legacy;
		legacy.addToolBar("导航与追踪")->setObjectName("mainToolBar");
		AppSettings settings;
		settings.windowState = QString::fromLatin1(legacy.saveState().toBase64());
		QVERIFY(SettingsStore(dir.filePath("settings.json")).save(settings));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.resize(980, 700);
		w.show();
		auto *flow = w.findChild<QToolBar *>("flowToolBar");
		QVERIFY(flow);
		QTRY_VERIFY(flow->isVisible());
		QTRY_VERIFY(flow->geometry().bottom() < w.mainToolBar()->geometry().top());
	}

	void classicWorkspaceRestores() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toLocal8Bit());
		{
			MainWindow w;
			w.setRestoreOnStartup(false);
			w.show();
			auto *toggle = w.findChild<QAction *>("actionFlowWorkspace");
			QVERIFY(toggle && toggle->isChecked());
			toggle->trigger();
			QVERIFY(w.close());
		}
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.findChild<QToolBar *>("flowToolBar")->isHidden());
		QVERIFY(w.findChild<QToolBar *>("flowViews")->isHidden());
		QVERIFY(w.mainToolBar()->isVisible());
	}

	void flowWorkspacePreservesEditor() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toLocal8Bit());
		const auto path = writeScratch(dir.path(), "demo.sv", "module demo; wire data; endmodule\n");
		const auto project = writeScratch(dir.path(), "demo.svedit-project", "-top demo\n-file demo.sv\n");
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.resize(1280, 800);
		w.show();
		auto *toggle = w.findChild<QAction *>("actionFlowWorkspace");
		auto *bar = w.findChild<QToolBar *>("flowToolBar");
		auto *views = w.findChild<QToolBar *>("flowViews");
		auto *tree = w.findChild<QTreeWidget *>("flowTree");
		auto *ai = w.findChild<QDockWidget *>("flowAssistant");
		auto *context = w.findChild<QLabel *>("flowContext");
		auto *top = w.findChild<QAction *>("flowTop");
		QVERIFY(toggle && bar && views && tree && ai && context && top);
		QTRY_VERIFY(bar->isVisible() && views->isVisible());
		QVERIFY(!ai->isVisible() && !top->isEnabled());
		QCOMPARE(tree->topLevelItemCount(), 4);
		for (int i = 1; i < tree->topLevelItemCount(); ++i) {
			auto *group = tree->topLevelItem(i);
			for (int j = 0; j < group->childCount(); ++j)
				QVERIFY(group->child(j)->isDisabled());
		}
		QVERIFY(w.openProject(project));
		QVERIFY(top->isEnabled() && top->text().contains("demo"));
		QVERIFY(w.openPath(path));
		auto *editor = w.currentEditor();
		QVERIFY(editor);
		const auto before = editor->documentText();
		ai->toggleViewAction()->trigger();
		QTRY_VERIFY(context->text().contains("demo.sv"));
		toggle->trigger();
		QTRY_VERIFY(!bar->isVisible() && !views->isVisible() && !ai->isVisible());
		QVERIFY(w.mainToolBar()->isVisible());
		toggle->trigger();
		QTRY_VERIFY(bar->isVisible() && views->isVisible() && tree->isVisible());
		QCOMPARE(w.currentEditor(), editor);
		QCOMPARE(editor->documentText(), before);
		QVERIFY(views->actions().contains(w.findChild<QAction *>("actionAddToWave")));
		// QWidget 析构隐藏侧栏时不应再调用 MainWindow 的槽。
		ai->show();
		QTRY_VERIFY(ai->isVisible());
	}

	void markdownEditingTracksSourceAndTabs() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toLocal8Bit());
		QImage image(12, 8, QImage::Format_RGB32);
		image.fill(Qt::white);
		QVERIFY(image.save(dir.filePath("figure.png")));
		QFile file(dir.filePath("notes.md"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		const QByteArray source("# Title\n\n![diagram](figure.png)\n\n| A | B |\n|---|---|\n| 1 | 2 |\n\n"
			"## RTL\n\n```sv\nmodule example;\nendmodule\n```\n");
		QCOMPARE(file.write(source), qint64(source.size()));
		file.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file.fileName()));
		auto *editor = window.currentEditor();
		QCOMPARE(editor->languageKey(), QStringLiteral("markdown"));
		auto *panel = window.findChild<QWidget *>("markdownEditor");
		QVERIFY(panel);
		QTRY_VERIFY(!panel->isHidden());
		auto *reader = panel->findChild<QTextEdit *>("markdownText");
		auto *editMode = window.findChild<QAction *>("markdownEdit");
		QVERIFY(reader && reader->isReadOnly() && editMode);
		editMode->trigger();
		QVERIFY(!reader->isReadOnly());
		auto *outline = panel->findChild<QTreeWidget *>("markdownOutline");
		QVERIFY(reader && !reader->isReadOnly() && outline);
		QTRY_COMPARE(outline->topLevelItemCount(), 1);
		QCOMPARE(outline->topLevelItem(0)->childCount(), 1);
		QVERIFY(reader->document()->toHtml().contains("<table"));
		QCOMPARE(reader->document()->resource(QTextDocument::ImageResource, QUrl("figure.png"))
			.value<QImage>().size(), image.size());
		QCOMPARE(reader->document()->resource(QTextDocument::ImageResource,
			QUrl::fromLocalFile(dir.filePath("figure.png"))).value<QImage>().size(), QSize(1, 1));
		auto code = reader->document()->find("module");
		QVERIFY(!code.isNull());
		QVERIFY(code.charFormat().hasProperty(QTextFormat::ForegroundBrush));
		QCOMPARE(editor->documentText(), QString::fromUtf8(source));
		reader->setTextCursor(reader->document()->find("Title"));
		reader->insertPlainText(QStringLiteral("设计说明"));
		QString expected = QString::fromUtf8(source);
		expected.replace("Title", QStringLiteral("设计说明"));
		QCOMPARE(editor->documentText(), expected);
		QVERIFY(outline->topLevelItem(0)->text(0).contains(QStringLiteral("设计说明")));
		reader->setTextCursor(reader->document()->find("2"));
		reader->insertPlainText(QStringLiteral("32"));
		expected.replace("| 1 | 2 |", "| 1 | 32 |");
		QCOMPARE(editor->documentText(), expected);
		reader->setTextCursor(reader->document()->find("example"));
		reader->insertPlainText(QStringLiteral("demo"));
		expected.replace("example", "demo");
		QCOMPARE(editor->documentText(), expected);
		reader->setTextCursor(reader->document()->find("RTL"));
		for (auto *button : panel->findChildren<QAction *>()) {
			if (button->text() == QStringLiteral("粗体"))
				button->trigger();
		}
		expected.replace("RTL", "**RTL**");
		QCOMPARE(editor->documentText(), expected);
		QVERIFY(reader->document()->find("RTL").charFormat().fontWeight() >= QFont::Bold);
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), source);
		file.close();
		auto *mode = window.findChild<QAction *>("markdownMode");
		QVERIFY(mode);
		mode->trigger();
		QVERIFY(panel->isHidden());
		QCOMPARE(editor->documentText(), expected);
		mode->trigger();
		auto *save = window.findChild<QAction *>("actionSave");
		QVERIFY(save);
		save->trigger();
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), expected.toUtf8());
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("next.sv"))));
		QVERIFY(!mode->isEnabled());
	}

	void markdownTypingFormatsAndUndoes() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toLocal8Bit());
		QFile file(dir.filePath("empty.md"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file.fileName()));
		window.show();
		auto *reader = window.findChild<QTextEdit *>("markdownText");
		auto *editMode = window.findChild<QAction *>("markdownEdit");
		QVERIFY(reader && reader->isReadOnly() && editMode);
		editMode->trigger();
		QVERIFY(!reader->isReadOnly());
		QVERIFY(reader);
		QTRY_VERIFY(reader->isVisible());
		QTest::keyClicks(reader, "# Notes");
		QTRY_COMPARE(reader->toPlainText(), QStringLiteral("Notes"));
		QCOMPARE(reader->textCursor().blockFormat().headingLevel(), 1);
		QTest::keyClick(reader, Qt::Key_Return);
		QTest::keyClicks(reader, "test");
		auto *editor = window.currentEditor();
		QCOMPARE(editor->documentText(), QStringLiteral("# Notes\n\ntest"));
		reader->setTextCursor(reader->document()->find("test"));
		QTest::keyClick(reader, Qt::Key_B, Qt::ControlModifier);
		QCOMPARE(editor->documentText(), QStringLiteral("# Notes\n\n**test**"));
		auto *undo = window.findChild<QAction *>("actionUndo");
		QVERIFY(undo);
		QTest::keyClicks(reader, "!");
		QCOMPARE(editor->documentText(), QStringLiteral("# Notes\n\n**test**!"));
		reader->selectAll();
		reader->insertPlainText(QStringLiteral("unsafe"));
		QTRY_COMPARE(reader->toPlainText(), QStringLiteral("Notes\ntest!"));
		QCOMPARE(editor->documentText(), QStringLiteral("# Notes\n\n**test**!"));
		undo->trigger();
		undo->trigger();
		QCOMPARE(editor->documentText(), QStringLiteral("# Notes\n\ntest"));
		QCOMPARE(reader->toPlainText(), QStringLiteral("Notes\ntest"));
	}

	void markdownToolbarBoldSpaces() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		QFile file(dir.filePath("bold.md"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("A 中文 B");
		file.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1500, 800);
		QVERIFY(window.openPath(file.fileName()));
		window.show();
		auto *reader = window.findChild<QTextEdit *>("markdownText");
		auto *editMode = window.findChild<QAction *>("markdownEdit");
		QVERIFY(reader && reader->isReadOnly() && editMode);
		editMode->trigger();
		QVERIFY(!reader->isReadOnly());
		auto *tools = window.findChild<QToolBar *>("markdownTools");
		QVERIFY(reader && tools);
		QTRY_VERIFY(reader->isVisible());
		QWidget *bold = nullptr;
		for (auto *action : tools->actions())
			if (action->text() == QStringLiteral("粗体"))
				bold = tools->widgetForAction(action);
		QVERIFY(bold);
		QTRY_VERIFY(bold->isVisible());
		QCoreApplication::processEvents();
		reader->setTextCursor(reader->document()->find(" 中文 "));
		QVERIFY(reader->textCursor().hasSelection());
		QTest::mouseClick(bold, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(), QStringLiteral("A **中文** B"));
		QVERIFY(reader->document()->find("中文").charFormat().fontWeight() >= QFont::Bold);
		reader->setTextCursor(reader->document()->find(" 中文 "));
		QVERIFY(reader->textCursor().hasSelection());
		QTest::mouseClick(bold, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(), QStringLiteral("A 中文 B"));
	}

	void markdownHtmlTable() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toLocal8Bit());
		QFile file(dir.filePath("regs.md"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		const QByteArray source("<table>\n<tr><th colspan='2'><p>版本号</p></th></tr>\n"
			"<tr>\n<td rowspan=\"2\"><p>基本规格</p></td><td>工艺</td></tr>\n"
			"<tr><td>电源</td></tr>\n</table>\n\n## OR-DR\n\nAfter\n\n```html\n<table><tr><td>literal</td></tr></table>\n```");
		file.write(source);
		file.close();
		makeSample(dir.path(), "next.md");
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(file.fileName()));
		auto *reader = window.findChild<QTextEdit *>("markdownText");
		auto *editMode = window.findChild<QAction *>("markdownEdit");
		QVERIFY(reader && reader->isReadOnly() && editMode);
		editMode->trigger();
		QVERIFY(!reader->isReadOnly());
		QVERIFY(reader);
		QTRY_VERIFY(reader->toPlainText().contains("<table><tr><td>literal"));
		auto *table = reader->document()->find("基本规格").currentTable();
		QVERIFY(table);
		QCOMPARE(table->cellAt(1, 0).rowSpan(), 2);
		QCOMPARE(table->cellAt(0, 0).columnSpan(), 2);
		QCOMPARE(reader->document()->find("OR-DR").blockFormat().headingLevel(), 2);
		QVERIFY(!reader->toPlainText().contains("<div"));
		QVERIFY(reader->document()->toHtml().contains("<table"));
		reader->setTextCursor(reader->document()->find("After"));
		reader->insertPlainText("Tail");
		QCOMPARE(window.currentEditor()->documentText(), QString::fromUtf8(source).replace("After", "Tail"));
	}

	void markdownRegisterAndLinks() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toLocal8Bit());
		QFile file(dir.filePath("regs.md"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		const QByteArray source("# Regs\n\n[Jump](#414-conreg4) [Next](next.md)\n\n### 4.1.4 conreg4\n"
			"<div style='display:flex'><div><div>conreg4</div><div>Comment: MSC virtual index</div></div>"
			"<div><div><span>Address:</span><span>0X03</span></div>"
			"<div><span>Reset value:</span><span>0XF7</span></div></div></div>\n\nAfter");
		file.write(source);
		file.close();
		makeSample(dir.path(), "next.md");
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(file.fileName()));
		auto *reader = window.findChild<QTextEdit *>("markdownText");
		auto *editMode = window.findChild<QAction *>("markdownEdit");
		QVERIFY(reader && reader->isReadOnly() && editMode);
		editMode->trigger();
		QVERIFY(!reader->isReadOnly());
		QVERIFY(reader);
		QTRY_VERIFY(reader->toPlainText().contains("0XF7"));
		QVERIFY(!reader->toPlainText().contains("<div"));
		QVERIFY(reader->document()->toHtml().contains("<table"));
		reader->setTextCursor(reader->document()->find("After"));
		reader->insertPlainText("Tail");
		QCOMPARE(window.currentEditor()->documentText(), QString::fromUtf8(source).replace("After", "Tail"));
		auto click = [reader](const QString &label) {
			auto c = reader->document()->find(label);
			c.setPosition(c.selectionStart() + 1);
			QTest::mouseClick(reader->viewport(), Qt::LeftButton, Qt::NoModifier, reader->cursorRect(c).center());
		};
		click("Jump");
		QTRY_COMPARE(reader->textCursor().block().text(), QStringLiteral("4.1.4 conreg4"));
		click("Next");
		QTRY_VERIFY(window.currentEditor()->filePath().endsWith("next.md"));
		auto *files = window.currentEditor()->findChild<QTreeWidget *>("markdownOpenFiles");
		QVERIFY(files);
		QTRY_VERIFY(findOutlineItem(files, "regs.md"));
		QVERIFY(findOutlineItem(files, "next.md"));
		auto *tools = window.currentEditor()->findChild<QToolBar *>("markdownTools");
		QVERIFY(tools);
		for (auto *action : tools->actions())
			if (action->text() == "表格")
				action->trigger();
		QVERIFY(window.currentEditor()->documentText().contains("| --- | --- |"));
	}

	void openPathReusesExistingTab() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);

		const QString sample = makeSample(dir.path(), QStringLiteral("a.sv"));
		QVERIFY(window.openPath(sample));
		QCOMPARE(window.tabCount(), 1);
		QVERIFY(window.openPath(sample));
		QCOMPARE(window.tabCount(), 1); // 同一路径不得重复打开

		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("b.sv"))));
		QCOMPARE(window.tabCount(), 2);

		// 启动时空列表才补一个“未命名”标签；已带文件时不得多出空标签
		window.show();
		QTest::qWait(50);
		QCOMPARE(window.tabCount(), 2);
	}

	/// 拖文件进编辑区（Scintilla URL 拖放 → uriDropped）或标签栏都要按“打开文件”处理：
	/// 新建标签、已打开则切换、不把 URL 文本插进文档。
	void droppedFilesOpenFromEditorAndTabBar() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		const QString first = makeSample(dir.path(), QStringLiteral("first.sv"));
		QVERIFY(window.openPath(first));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QString originalText = editor->documentText();
		const QString a = makeSample(dir.path(), QStringLiteral("drop-a.sv"));
		const QString b = makeSample(dir.path(), QStringLiteral("drop-b.sv"));
		{
			QMimeData mime;
			mime.setUrls({QUrl::fromLocalFile(a), QUrl::fromLocalFile(b)});
			QDragEnterEvent enter(QPoint(40, 40), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			// 真实拖放落在滚动区的 viewport 上，由 QAbstractScrollArea 转发给编辑器。
			QApplication::sendEvent(editor->viewport(), &enter);
			QVERIFY(enter.isAccepted());
			QDropEvent drop(QPointF(40, 40), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(editor->viewport(), &drop);
			QVERIFY(drop.isAccepted());
		}
		QCOMPARE(window.tabCount(), 3);
		QCOMPARE(QFileInfo(window.currentEditor()->filePath()).canonicalFilePath(),
			QFileInfo(b).canonicalFilePath());
		// URL 拖放只发通知，不得把 uri 文本插进原来的文档。
		QCOMPARE(editor->documentText(), originalText);

		// 再拖一次已打开的文件：切回已有标签，不重复开。
		{
			QMimeData mime;
			mime.setUrls({QUrl::fromLocalFile(a)});
			QDragEnterEvent enter(QPoint(40, 40), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(editor->viewport(), &enter);
			QVERIFY(enter.isAccepted());
			QDropEvent drop(QPointF(40, 40), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(editor->viewport(), &drop);
			QVERIFY(drop.isAccepted());
		}
		QCOMPARE(window.tabCount(), 3);
		QCOMPARE(QFileInfo(window.currentEditor()->filePath()).canonicalFilePath(),
			QFileInfo(a).canonicalFilePath());

		// 落在滚动条/代码地图（滚动区自身，viewport 之外）的拖放也要接回同一路径。
		const QString d = makeSample(dir.path(), QStringLiteral("drop-d.sv"));
		{
			QMimeData mime;
			mime.setUrls({QUrl::fromLocalFile(d)});
			QDragEnterEvent enter(QPoint(40, 40), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(editor, &enter);
			QVERIFY(enter.isAccepted());
			QDropEvent drop(QPointF(40, 40), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(editor, &drop);
			QVERIFY(drop.isAccepted());
		}
		QCOMPARE(window.tabCount(), 4);
		QCOMPARE(QFileInfo(window.currentEditor()->filePath()).canonicalFilePath(),
			QFileInfo(d).canonicalFilePath());

		// 标签栏也接受外部文件（内部标签拖动的 MIME 不含 URL）。
		auto *bar = window.findChild<svedit::EditorTabBar *>();
		QVERIFY(bar);
		const QString c = makeSample(dir.path(), QStringLiteral("drop-c.sv"));
		{
			QMimeData mime;
			mime.setUrls({QUrl::fromLocalFile(c)});
			QDragEnterEvent enter(QPoint(10, 10), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(bar, &enter);
			QVERIFY(enter.isAccepted());
			QDropEvent drop(QPointF(10, 10), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(bar, &drop);
			QVERIFY(drop.isAccepted());
		}
		QCOMPARE(window.tabCount(), 5);
		QCOMPARE(QFileInfo(window.currentEditor()->filePath()).canonicalFilePath(),
			QFileInfo(c).canonicalFilePath());
	}

	/// 窗口级兜底（工具栏/停靠面板等区域）：本地文件照常打开，远程 URL 忽略，
	/// 目录与命令行位置参数同一入口——设为工作目录。
	void droppedDirectoryBecomesWorkspaceAndRemoteUrlIgnored() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		const QString file = makeSample(dir.path(), QStringLiteral("chrome-drop.sv"));
		{
			QMimeData mime;
			mime.setUrls({QUrl::fromLocalFile(file),
				QUrl(QStringLiteral("https://example.com/not-local.sv"))});
			QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(&window, &enter);
			QVERIFY(enter.isAccepted());
			QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(&window, &drop);
			QVERIFY(drop.isAccepted());
		}
		QCOMPARE(window.tabCount(), 1);
		QCOMPARE(QFileInfo(window.currentEditor()->filePath()).canonicalFilePath(),
			QFileInfo(file).canonicalFilePath());

		const QString root = QDir(dir.path()).filePath(QStringLiteral("workspace"));
		QVERIFY(QDir().mkpath(root));
		{
			QMimeData mime;
			mime.setUrls({QUrl::fromLocalFile(root)});
			QDragEnterEvent enter(QPoint(5, 5), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(&window, &enter);
			QVERIFY(enter.isAccepted());
			QDropEvent drop(QPointF(5, 5), Qt::CopyAction, &mime,
				Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(&window, &drop);
			QVERIFY(drop.isAccepted());
		}
		QCOMPARE(QFileInfo(window.workspaceRoot()).canonicalFilePath(),
			QFileInfo(root).canonicalFilePath());
	}

	void terminalPathOpensFilesAndDirectories() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("proj"));
		QVERIFY(QDir().mkpath(QDir(root).filePath(QStringLiteral("rtl"))));
		const QString file = QDir(root).filePath(QStringLiteral("rtl/top.sv"));
		{
			QFile sample(file);
			QVERIFY(sample.open(QIODevice::WriteOnly));
			QByteArray body;
			for (int i = 1; i <= 30; ++i)
				body += QStringLiteral("// line %1\n").arg(i).toUtf8();
			QCOMPARE(sample.write(body), qint64(body.size()));
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		auto *tree = window.findChild<svedit::FileTreePanel *>();
		QVERIFY(tree);
		// 文件树与搜索面板共用工作目录；用主窗口入口设置，避免两边不同步。
		window.setWorkspaceRoot(root);
		QCOMPARE(QFileInfo(tree->rootDirectory()).canonicalFilePath(),
			QFileInfo(root).canonicalFilePath());

		// 文件：当前窗口新建标签并定位到 1 基行列。
		QVERIFY(QMetaObject::invokeMethod(&window, "openTerminalPath",
			Qt::DirectConnection, Q_ARG(QString, file), Q_ARG(int, 12),
			Q_ARG(int, 3), Q_ARG(bool, false)));
		QCOMPARE(window.tabCount(), 1);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QCOMPARE(QFileInfo(editor->filePath()).canonicalFilePath(),
			QFileInfo(file).canonicalFilePath());
		QCOMPARE(editor->currentLine(), 11);

		// 工作区根内目录：在文件树定位，不进入临时浏览。
		const QString sub = QDir(root).filePath(QStringLiteral("rtl"));
		QVERIFY(QMetaObject::invokeMethod(&window, "openTerminalPath",
			Qt::DirectConnection, Q_ARG(QString, sub), Q_ARG(int, 0),
			Q_ARG(int, 0), Q_ARG(bool, true)));
		QTRY_COMPARE(QFileInfo(tree->selectedPath()).canonicalFilePath(),
			QFileInfo(sub).canonicalFilePath());
		QVERIFY(!tree->externalMode());

		// 根外目录：临时浏览可返回项目，工作区根保持不变。
		QTemporaryDir outside;
		QVERIFY(outside.isValid());
		const QString workspaceBefore = window.workspaceRoot();
		QVERIFY(QMetaObject::invokeMethod(&window, "openTerminalPath",
			Qt::DirectConnection, Q_ARG(QString, outside.path()),
			Q_ARG(int, 0), Q_ARG(int, 0), Q_ARG(bool, true)));
		QVERIFY(tree->externalMode());
		QCOMPARE(QFileInfo(tree->rootDirectory()).canonicalFilePath(),
			QFileInfo(outside.path()).canonicalFilePath());
		QCOMPARE(window.workspaceRoot(), workspaceBefore);
		tree->switchToWorkspace();
		QVERIFY(!tree->externalMode());
		QCOMPARE(QFileInfo(tree->rootDirectory()).canonicalFilePath(),
			QFileInfo(root).canonicalFilePath());
	}

	void opensInvalidUtf8AsReadOnlyTab() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("broken.sv"));
		const QByteArray broken("module m;\n// 8+5\x81" "1\nendmodule\n");
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
			QCOMPARE(file.write(broken), qint64(broken.size()));
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		QCOMPARE(window.tabCount(), 1);
		EditorView *editor = window.currentEditor();
		DocumentService *document = window.currentDocument();
		QVERIFY(editor);
		QVERIFY(document);
		QVERIFY(document->isLossy());
		QCOMPARE(document->lastLoad().encodingIssues.size(), 1);
		QVERIFY(editor->send(SCI_GETREADONLY) != 0);
		QVERIFY(editor->documentText().contains(QChar(0xFFFD)));

		QFile after(path);
		QVERIFY(after.open(QIODevice::ReadOnly));
		QCOMPARE(after.readAll(), broken); // 打开只读视图不改原文件
	}

	void repairsInvalidUtf8ThroughDialog() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("broken.sv"));
		const QByteArray broken("module m;\n// 8+5\x81" "1\nendmodule\n");
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
			QCOMPARE(file.write(broken), qint64(broken.size()));
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		auto *repair = window.findChild<QAction *>(QStringLiteral("actionRepairEncoding"));
		QVERIFY(repair);
		QVERIFY(repair->isEnabled());

		QTimer::singleShot(100, this, [&] {
			EncodingRepairDialog *dialog = nullptr;
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				if (auto *candidate = qobject_cast<EncodingRepairDialog *>(widget);
					candidate && candidate->isVisible()) {
					dialog = candidate;
					break;
				}
			}
			QVERIFY(dialog);
			auto *table = dialog->findChild<QTableWidget *>(
				QStringLiteral("encodingRepairTable"));
			QVERIFY(table);
			QCOMPARE(table->rowCount(), 1);
			table->item(0, 5)->setText(QStringLiteral("×"));
			auto *apply = dialog->findChild<QPushButton *>(
				QStringLiteral("encodingRepairApply"));
			QVERIFY(apply);
			QVERIFY(apply->isEnabled());
			apply->click();
		});
		repair->trigger();

		QFile after(path);
		QVERIFY(after.open(QIODevice::ReadOnly));
		QCOMPARE(after.readAll(), QByteArray("module m;\n// 8+5×1\nendmodule\n"));
		QVERIFY(window.currentDocument());
		QVERIFY(!window.currentDocument()->isLossy());
		QVERIFY(window.currentEditor());
		QCOMPARE(window.currentEditor()->send(SCI_GETREADONLY), sptr_t(0));
	}

	void builtinPinyinToggleLivesOnToolbarRightOfGvim() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);

		for (QAction *action : window.menuBar()->actions())
			QVERIFY2(!action->text().startsWith(QStringLiteral("输入")),
				"输入菜单应已取消");
		auto *pinyin = window.findChild<QAction *>(QStringLiteral("actionBuiltinPinyin"));
		auto *gvim = window.findChild<QAction *>(QStringLiteral("actionGvimMode"));
		auto *bar = window.findChild<QToolBar *>(QStringLiteral("mainToolBar"));
		QVERIFY(pinyin);
		QVERIFY(gvim);
		QVERIFY(bar);
		QCOMPARE(pinyin->text(), QStringLiteral("En"));
		const QList<QAction *> actions = bar->actions();
		const int gvimIndex = actions.indexOf(gvim);
		QVERIFY(gvimIndex >= 0);
		QCOMPARE(actions.indexOf(pinyin), gvimIndex + 1);

		auto *button = qobject_cast<QToolButton *>(bar->widgetForAction(pinyin));
		QVERIFY(button);
		QCOMPARE(button->text(), QStringLiteral("En"));
		pinyin->trigger();
		QVERIFY2(pinyin->isChecked(), "内置词库应可从源码树资源加载");
		QCOMPARE(pinyin->text(), QStringLiteral("中"));
		QCOMPARE(button->text(), QStringLiteral("中"));
		pinyin->trigger();
		QCOMPARE(pinyin->text(), QStringLiteral("En"));
		QCOMPARE(button->text(), QStringLiteral("En"));
	}

	void autoCommentCompletionInsertsMarker() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("auto.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
			file.write("module m;\n  /*AUTO\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setCaretPosition(1, 8);
		editor->setFocus();
		QAction *completion = window.findChild<QAction *>(QStringLiteral("actionCompletion"));
		QVERIFY(completion);
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY(editor->completionActive());
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY(!editor->completionActive());
		QVERIFY2(editor->documentText().contains(QStringLiteral("/*AUTOARG*/")),
			qPrintable(editor->documentText()));
	}

	void insertMenuHostsTemplatesAndCodeBlocks() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("insert.sv"))));

		QMenu *insert = window.findChild<QMenu *>(QStringLiteral("menuInsert"));
		QMenu *templates = window.findChild<QMenu *>(
			QStringLiteral("menuInsertTemplates"));
		QMenu *snippets = window.findChild<QMenu *>(
			QStringLiteral("menuInsertSnippets"));
		QVERIFY(insert);
		QVERIFY(templates);
		QVERIFY(snippets);
		QVERIFY(window.menuBar()->actions().contains(insert->menuAction()));

		QVERIFY(QMetaObject::invokeMethod(templates, "aboutToShow", Qt::DirectConnection));
		QVERIFY(!templates->actions().isEmpty());
		QVERIFY(QMetaObject::invokeMethod(snippets, "aboutToShow", Qt::DirectConnection));
		QAction *caseAction = nullptr;
		for (QAction *action : snippets->actions()) {
			if (action->text().startsWith(QStringLiteral("case"))) {
				caseAction = action;
				break;
			}
		}
		QVERIFY(caseAction);

		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setCaretPosition(0, 0);
		caseAction->trigger();
		QVERIFY2(editor->documentText().contains(QStringLiteral("case (expr)")),
			qPrintable(editor->documentText()));

		QAction *editAction = nullptr;
		for (QAction *action : window.menuBar()->actions()) {
			if (action->text().startsWith(QStringLiteral("编辑"))) {
				editAction = action;
				break;
			}
		}
		QVERIFY(editAction);
		QVERIFY(editAction->menu());
		for (QAction *action : editAction->menu()->actions())
			QVERIFY(!action->text().contains(QStringLiteral("插入模板")));
	}

	void openPathRecordsRecentFileWithoutDuplicates() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		const QString sample = makeSample(dir.path(), QStringLiteral("recent.sv"));
		QVERIFY(window.openPath(sample));
		QVERIFY(window.openPath(sample));

		SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		const AppSettings saved = store.load();
		QCOMPARE(saved.recentFiles.size(), 1);
		QCOMPARE(QFileInfo(saved.recentFiles.first().path).canonicalFilePath(),
			QFileInfo(sample).canonicalFilePath());
	}

	void startupDoesNotAutoLoadSavedProject() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString sample = makeSample(dir.path(), QStringLiteral("top.sv"));
		const QString projectFile = QDir(dir.path()).filePath(
			QStringLiteral("auto.svedit-project"));
		QFile project(projectFile);
		QVERIFY(project.open(QIODevice::WriteOnly | QIODevice::Truncate));
		project.write(QStringLiteral("-name auto\n-base %1\n-file %2\n")
			.arg(QDir(dir.path()).absolutePath(), sample).toUtf8());
		project.close();

		AppSettings settings;
		settings.workspaceRoot = dir.path();
		settings.projectFile = projectFile;
		SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));

		// 以前会在窗口显示前自动打开 settings.projectFile；现在必须停在空白编辑器。
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(100);
		QVERIFY(!window.hasProject());
		QCOMPARE(window.tabCount(), 1);
		QVERIFY(window.currentDocument()->filePath().isEmpty());
	}

	void commandLinePathAcceptsFileOrDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString workspace = QDir(dir.path()).filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(QDir(workspace).filePath(QStringLiteral("rtl"))));
		const QString sample = QDir(workspace).filePath(QStringLiteral("rtl/top.sv"));
		QFile file(sample);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("module top; endmodule\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPathOrWorkspace(workspace));
		QCOMPARE(window.fileTreePanel()->rootDirectory(), QFileInfo(workspace).canonicalFilePath());
		QVERIFY(window.openPathOrWorkspace(sample));
		QCOMPARE(window.tabCount(), 1);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(sample).canonicalFilePath());
		QVERIFY(!window.openPathOrWorkspace(QDir(dir.path()).filePath(QStringLiteral("missing"))));
	}

	void openingFilePopulatesOutlineAfterLoad() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		const QString sample = makeSample(dir.path(), QStringLiteral("outline.sv"));
		QVERIFY(window.openPath(sample));

		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline != nullptr);
		QTRY_VERIFY_WITH_TIMEOUT(outline->treeWidget()->topLevelItemCount() > 0, 1500);
		QCOMPARE(outline->treeWidget()->topLevelItem(0)->text(0), QStringLiteral("module demo"));
	}

	void temporaryLanguageSelectionUpdatesEditorAndOutline() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("noext"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("puts \"hello\"\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QCOMPARE(editor->languageKey(), QStringLiteral("plain"));

		QMenu *languageMenu = nullptr;
		for (QMenu *menu : window.findChildren<QMenu *>()) {
			if (menu->title().startsWith(QStringLiteral("语言模式")))
				languageMenu = menu;
		}
		QVERIFY(languageMenu);
		languageMenu->popup(QPoint(0, 0));
		QTest::qWait(10);
		languageMenu->hide();

		QAction *tclAction = nullptr;
		QAction *autoAction = nullptr;
		for (QAction *action : languageMenu->actions()) {
			if (action->text() == QStringLiteral("Tcl"))
				tclAction = action;
			if (action->text().startsWith(QStringLiteral("自动检测")))
				autoAction = action;
		}
		QVERIFY(tclAction);
		QVERIFY(autoAction);
		tclAction->trigger();
		QCOMPARE(editor->languageKey(), QStringLiteral("tcl"));

		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline);
		QString outlineText;
		for (QLabel *label : outline->findChildren<QLabel *>())
			outlineText += label->text();
		QVERIFY2(outlineText.contains(QStringLiteral("Tcl")), qPrintable(outlineText));

		autoAction->trigger();
		QCOMPARE(editor->languageKey(), QStringLiteral("plain"));
		outlineText.clear();
		for (QLabel *label : outline->findChildren<QLabel *>())
			outlineText += label->text();
		QVERIFY2(outlineText.contains(QStringLiteral("纯文本")), qPrintable(outlineText));
	}

	void pythonFileGetsClassAndFunctionOutline() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("runner.py"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(
			"import os\n"
			"\n"
			"class Runner:\n"
			"    def __init__(self, cfg):\n"
			"        self.cfg = cfg\n"
			"\n"
			"    def run(self):\n"
			"        return self.cfg\n"
			"\n"
			"def main(argv):\n"
			"    return Runner(argv).run()\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));

		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline != nullptr);
		QTRY_COMPARE_WITH_TIMEOUT(outline->treeWidget()->topLevelItemCount(), 2, 1500);
		QTreeWidgetItem *runner = outline->treeWidget()->topLevelItem(0);
		QCOMPARE(runner->text(0), QStringLiteral("class Runner"));
		QCOMPARE(runner->childCount(), 2);
		QCOMPARE(runner->child(0)->text(0), QStringLiteral("def __init__(self, cfg)"));
		QCOMPARE(runner->child(1)->text(0), QStringLiteral("def run(self)"));
		QCOMPARE(outline->treeWidget()->topLevelItem(1)->text(0), QStringLiteral("def main(argv)"));

		// 状态行给计数，且不再显示“仅支持 Verilog/SystemVerilog/UVM”。
		QString status;
		for (QLabel *label : outline->findChildren<QLabel *>())
			status += label->text();
		QVERIFY2(status.contains(QStringLiteral("1 个类")), qPrintable(status));
		QVERIFY2(status.contains(QStringLiteral("3 个函数/方法")), qPrintable(status));
		QVERIFY2(!status.contains(QStringLiteral("仅支持")), qPrintable(status));

		// 选中方法项后 F3/回车路径跳到 def 所在行（0 基 6）。
		outline->treeWidget()->setCurrentItem(runner->child(1));
		QSignalSpy lineSpy(outline, &svedit::OutlinePanel::lineActivated);
		outline->activateCurrent();
		QCOMPARE(lineSpy.count(), 1);
		QCOMPARE(lineSpy.at(0).at(0).toInt(), 6);
	}

	void definitionRequestJumpsToSignalDeclaration() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("defs.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(
			"module demo (\n"
			"  input logic clk\n"
			");\n"
			"  always_ff @(posedge clk) begin\n"
			"  end\n"
			"endmodule\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const int position = editor->documentText().lastIndexOf(QStringLiteral("clk"));
		emit editor->symbolDefinitionRequested(QStringLiteral("clk"), position, false);
		const int line = static_cast<int>(editor->send(SCI_LINEFROMPOSITION,
			static_cast<uptr_t>(editor->send(SCI_GETCURRENTPOS))));
		QCOMPARE(line, 1); // 端口声明行
		QCOMPARE(editor->selectedText(), QStringLiteral("clk"));
	}

	// 同文件内的右键跳转（定义 / 赋值）也必须进「上一处 / 下一处」历史：
	// 以前只有跨文件才走 navigateTo 记录，同一文件里跳来跳去回不去。
	// 剪贴板历史：三个入口（工具栏动作/快捷键、右键信号）、插入一步撤销、
	// 固定项跨会话保留（只落盘固定项）。
	void clipboardHistoryEntriesPasteUndoAndPersistPins() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("clip.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module demo;\n  assign q = x;\n  // hook\nendmodule\n");
		}

		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QVERIFY(window.openPath(path));
			EditorView *editor = window.currentEditor();
			QVERIFY(editor != nullptr);

			QAction *action = window.findChild<QAction *>(QStringLiteral("actionClipboardHistory"));
			QVERIFY(action != nullptr);
			// 全局动作避开终端粘贴（Ctrl+Shift+V），编辑器内另有同键局部快捷键。
			QCOMPARE(action->shortcut(), QKeySequence(QStringLiteral("Ctrl+Alt+V")));
			QToolBar *toolBar = window.findChild<QToolBar *>(QStringLiteral("mainToolBar"));
			QVERIFY(toolBar != nullptr);
			QVERIFY(toolBar->widgetForAction(action) != nullptr);
			bool sawEditorShortcut = false;
			for (QShortcut *shortcut : editor->findChildren<QShortcut *>(
					QStringLiteral("clipboardHistoryShortcut"))) {
				sawEditorShortcut = sawEditorShortcut
					|| shortcut->key() == QKeySequence(QStringLiteral("Ctrl+Shift+V"));
			}
			QVERIFY2(sawEditorShortcut, "编辑器内应有 Ctrl+Shift+V 的剪贴板历史快捷键");

			// 编辑器内复制（等价于 Ctrl+C 的接线）：来源记成 文件:行。
			emit editor->textCopied(editor->filePath(), 1, QStringLiteral("data"));

			// 入口一：快捷键动作打开；固定这条并关闭。
			action->trigger();
			auto *popup = window.findChild<QWidget *>(QStringLiteral("clipboardPopup"));
			QVERIFY(popup != nullptr);
			QVERIFY(popup->isVisible());
			auto *search = popup->findChild<QLineEdit *>(QStringLiteral("clipboardSearch"));
			QVERIFY(search != nullptr);
			QTest::keyClick(search, Qt::Key_P, Qt::ControlModifier);
			QTest::keyClick(search, Qt::Key_Escape);
			QVERIFY(!popup->isVisible());

			// 入口二：右键菜单信号在同一位置打开。
			emit editor->clipboardHistoryRequested(QPoint(300, 300));
			QVERIFY(popup->isVisible());

			// Enter 插入到光标处，一步撤销还原。
			editor->setCaretPosition(2, 0);
			QTest::keyClick(search, Qt::Key_Return);
			QVERIFY2(editor->documentText().contains(QStringLiteral("data")),
				qPrintable(editor->documentText()));
			editor->send(SCI_UNDO);
			QVERIFY(!editor->documentText().contains(QStringLiteral("data")));
		}

		// 重新启动：固定项还在（只落盘固定项，最近区不保留）。
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QVERIFY(window.openPath(path));
			EditorView *editor = window.currentEditor();
			QVERIFY(editor != nullptr);
			QAction *action = window.findChild<QAction *>(QStringLiteral("actionClipboardHistory"));
			QVERIFY(action != nullptr);
			editor->setCaretPosition(2, 0);
			action->trigger();
			auto *popup = window.findChild<QWidget *>(QStringLiteral("clipboardPopup"));
			auto *search = popup->findChild<QLineEdit *>(QStringLiteral("clipboardSearch"));
			QVERIFY(search != nullptr);
			QTest::keyClick(search, Qt::Key_Return);
			QVERIFY2(editor->documentText().contains(QStringLiteral("data")),
				qPrintable(editor->documentText()));
		}
		qputenv("SVEDIT_STATE_DIR", QByteArray());
	}

	// 设置的标签表推送到编辑器：源码里的 TODO 用任务标签样式（中=102），正文提及不改色。
	// UVM 成员表列宽/隐藏列跨会话保存：拖动/隐藏后防抖写入设置，重启恢复。
	void uvmMemberColumnsPersistAcrossRestart() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			auto *panel = window.findChild<svedit::UvmHierarchyPanel *>();
			QVERIFY(panel != nullptr);
			auto *members = panel->findChild<QTreeWidget *>(QStringLiteral("uvmMembers"));
			QVERIFY(members != nullptr);
			panel->setMemberColumnState({260, 190, 110}, {QStringLiteral("type")});
			// 模拟用户拖宽首列：触发 memberColumnStateChanged → 防抖保存。
			members->header()->resizeSection(0, 280);
			QTest::qWait(450);
		}
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			auto *panel = window.findChild<svedit::UvmHierarchyPanel *>();
			QVERIFY(panel != nullptr);
			QVERIFY(panel->memberHiddenColumns().contains(QStringLiteral("type")));
			QCOMPARE(panel->memberColumnWidths().value(0), 280);
		}
		qputenv("SVEDIT_STATE_DIR", QByteArray());
	}

	void sourceTaskTagsFollowSettings() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("tasks.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("module m;\n  // TODO: real task\n  // prose TODO mention\nendmodule\n");
		file.close();
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int tag = bytes.indexOf("TODO");
		const int prose = bytes.indexOf("prose TODO") + 6;
		QVERIFY(tag >= 0 && prose >= 0);
		QTRY_COMPARE_WITH_TIMEOUT(static_cast<int>(editor->send(SCI_GETSTYLEAT, tag)), 102, 800);
		QVERIFY(static_cast<int>(editor->send(SCI_GETSTYLEAT, prose)) != 102);
		qputenv("SVEDIT_STATE_DIR", QByteArray());
	}

	void sameFileJumpsJoinHistory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("same.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(
			"module demo (\n"
			"  input logic clk,\n"
			"  input logic a,\n"
			"  output logic y\n"
			");\n"
			"  logic w;\n"
			"  assign w = a;\n"
			"  always_ff @(posedge clk) begin\n"
			"    y <= w;\n"
			"  end\n"
			"endmodule\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const auto currentLine = [editor] {
			return static_cast<int>(editor->send(SCI_LINEFROMPOSITION,
				static_cast<uptr_t>(editor->send(SCI_GETCURRENTPOS))));
		};

		// ① 跳转到定义：clk 从 always 行跳回端口声明行，再按历史退回原行。
		const int clkPos = editor->documentText().lastIndexOf(QStringLiteral("clk"));
		emit editor->symbolDefinitionRequested(QStringLiteral("clk"), clkPos, false);
		QCOMPARE(currentLine(), 1);
		QAction *back = window.findChild<QAction *>(QStringLiteral("actionHistoryBack"));
		QVERIFY(back != nullptr);
		QVERIFY2(back->isEnabled(), "同文件定义跳转应进入上一处历史");
		back->trigger();
		QCOMPARE(currentLine(), 0);

		// ② 跳转到赋值：从读取处跳到 assign 行，再退回读取行。
		editor->setCaretPosition(8, 9);
		const int readPos = editor->documentText().lastIndexOf(QStringLiteral("w;"));
		emit editor->signalAssignmentRequested(QStringLiteral("w"), readPos);
		QCOMPARE(currentLine(), 6);
		back->trigger();
		QCOMPARE(currentLine(), 8);

		// ③ 终端/日志里的 `文件:行` 链接：同文件跳到指定行也要能回退。
		QVERIFY(QMetaObject::invokeMethod(&window, "openTerminalPath",
			Qt::DirectConnection, Q_ARG(QString, path), Q_ARG(int, 10),
			Q_ARG(int, 1), Q_ARG(bool, false)));
		QCOMPARE(currentLine(), 9);
		back->trigger();
		QCOMPARE(currentLine(), 8);

		// ④ 大纲里点信号（端口/参数同一入口）逐点循环跳转，也进历史。
		auto *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline != nullptr);
		emit outline->signalActivated(QStringLiteral("w"), 8);
		QVERIFY2(currentLine() != 8, "信号循环应跳到定义/赋值/使用位置");
		back->trigger();
		QCOMPARE(currentLine(), 8);
	}

	void dirtyDocumentProducesSnapshotWithoutTouchingSource() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);

		const QString sample = makeSample(dir.path(), QStringLiteral("dirty.sv"));
		QVERIFY(window.openPath(sample));
		const QByteArray before = [&sample] {
			QFile file(sample);
			file.open(QIODevice::ReadOnly);
			return file.readAll();
		}();

		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QCOMPARE(editor->documentText().toUtf8(), before);

		editor->insertCommittedText(QStringLiteral("// 未保存修改\n"));
		QCOMPARE(window.currentDocument()->isDirty(), true);

		window.snapshotNow();

		RecoveryStore store(QDir(stateDir).filePath(QStringLiteral("recovery")));
		const QVector<RecoveryRecord> records = store.list();
		QCOMPARE(records.size(), 1);
		QCOMPARE(records.first().filePath, QFileInfo(sample).absoluteFilePath());
		QVERIFY(records.first().content.contains(QStringLiteral("未保存修改")));
		QVERIFY(store.isPrivate());

		// 关键安全性质：快照不得改写源文件
		QFile file(sample);
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), before);
	}

	void yamlFileGetsDiagnosticsAndFormatAction() {
		// 打开带错误的 .yml：编辑后状态栏出现提醒（不入通知中心）；
		// 格式化动作把制表符缩进换成空格。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		const QString path = QDir(dir.path()).filePath(QStringLiteral("config.yml"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("build:\n\tstage: build\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);
		QVERIFY(window.openPath(path));

		window.currentEditor()->setDocumentText(QStringLiteral("build:\n\tstage: build\n"));
		QTest::qWait(700);
		QVERIFY(!window.currentEditor()->yamlIssues().isEmpty());
		QLabel *notice = window.findChild<QLabel *>(QStringLiteral("noticeLabel"));
		QVERIFY(notice != nullptr);
		QVERIFY2(notice->text().contains(QStringLiteral("YAML")),
			qPrintable(notice->text()));

		QAction *format = window.findChild<QAction *>(QStringLiteral("formatDocumentAction"));
		QVERIFY(format != nullptr);
		format->trigger();
		QCOMPARE(window.currentEditor()->documentText(),
			QStringLiteral("build:\n  stage: build\n"));
	}

	void twoUnnamedDirtyTabsKeepSeparateSnapshots() {
		// 多个未命名脏标签的快照不得互覆：每个标签一个独立 id，
		// 否则崩溃后只能找回最后一个未命名文档。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);
		QCOMPARE(window.tabCount(), 1); // 启动补的未命名标签
		window.currentEditor()->insertCommittedText(QStringLiteral("// scratch A\n"));

		QAction *newTab = window.findChild<QAction *>(QStringLiteral("actionNewTab"));
		QVERIFY(newTab != nullptr);
		newTab->trigger();
		QCOMPARE(window.tabCount(), 2);
		QCOMPARE(window.currentDocument()->filePath(), QString());
		window.currentEditor()->insertCommittedText(QStringLiteral("// scratch B\n"));

		window.snapshotNow();

		RecoveryStore store(QDir(stateDir).filePath(QStringLiteral("recovery")));
		const QVector<RecoveryRecord> records = store.list();
		QCOMPARE(records.size(), 2);
		QCOMPARE(records.at(0).filePath, QString());
		QCOMPARE(records.at(1).filePath, QString());
		QVERIFY(records.at(0).id != records.at(1).id);
		bool sawA = false;
		bool sawB = false;
		for (const RecoveryRecord &record : records) {
			sawA = sawA || record.content.contains(QStringLiteral("scratch A"));
			sawB = sawB || record.content.contains(QStringLiteral("scratch B"));
		}
		QVERIFY2(sawA, "第一个未命名标签的快照还在");
		QVERIFY2(sawB, "第二个未命名标签的快照也在");
	}

	void searchWindowStaysOnScreenAndPersistsGeometry() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		svedit::SearchWindow *searchWindow = window.searchWindowWidget();
		QVERIFY(searchWindow != nullptr);
		searchWindow->showSearchPanel();
		QTest::qWait(50);

		// 故意移到屏幕外：最高优先级约束应把它整体拉回当前屏幕可用区。
		searchWindow->setGeometry(90000, 90000, 700, 320);
		for (int i = 0; i < 20 && searchWindow->geometry().x() > 10000; ++i)
			QTest::qWait(25);
		QScreen *screen = searchWindow->screen();
		if (!screen)
			screen = QGuiApplication::primaryScreen();
		QVERIFY(screen != nullptr);
		const QRect available = screen->availableGeometry();
		const QRect geometry = searchWindow->geometry();
		const QString geometryText = QStringLiteral("window=%1,%2,%3x%4 screen=%5,%6,%7x%8")
			.arg(geometry.x()).arg(geometry.y()).arg(geometry.width()).arg(geometry.height())
			.arg(available.x()).arg(available.y()).arg(available.width()).arg(available.height());
		QVERIFY2(geometry.left() >= available.left(), qPrintable(geometryText));
		QVERIFY2(geometry.top() >= available.top(), qPrintable(geometryText));
		QVERIFY2(geometry.right() <= available.right(), qPrintable(geometryText));
		QVERIFY2(geometry.bottom() <= available.bottom(), qPrintable(geometryText));

		searchWindow->setMinimumSize(520, 220);
		searchWindow->resize(721, 331);
		const QPoint moved = searchWindow->geometry().topLeft() + QPoint(17, 13);
		searchWindow->move(moved);
		QTest::qWait(50);
		window.saveSearchWindowGeometry();
		SettingsStore store;
		QCOMPARE(store.load().searchWindowGeometry.isEmpty(), false);

		MainWindow reopened;
		reopened.setRestoreOnStartup(false);
		reopened.show();
		svedit::SearchWindow *restored = reopened.searchWindowWidget();
		QVERIFY(restored != nullptr);
		QVERIFY2(restored->hasUserGeometry(), "重启后应识别用户保存过搜索窗几何");
	}

	void helpMenuShowsTagVersion() {
		MainWindow window;
		window.setRestoreOnStartup(false);
		QAction *about = window.findChild<QAction *>(QStringLiteral("actionAbout"));
		QVERIFY(about != nullptr);
		const QString version = svedit::versionString();
		QVERIFY2(!version.isEmpty(), "构建必须提供版本号");
		QVERIFY2(version.startsWith(QLatin1Char('v')) || version == QLatin1String("dev"),
			qPrintable(version));
		QVERIFY2(about->text().contains(version), qPrintable(about->text()));
	}

	void aboutDialogShowsVersions() {
		MainWindow window;
		window.setRestoreOnStartup(false);
		QAction *about = window.findChild<QAction *>(QStringLiteral("actionAbout"));
		QVERIFY(about != nullptr);
		QVERIFY2(about->text().contains(QStringLiteral("关于 SVEdit")),
			qPrintable(about->text()));

		about->trigger();
		auto *dialog = window.findChild<QDialog *>(QStringLiteral("aboutDialog"));
		QVERIFY(dialog != nullptr);
		QVERIFY(dialog->isVisible());

		auto *title = dialog->findChild<QLabel *>(QStringLiteral("aboutTitle"));
		auto *details = dialog->findChild<QLabel *>(QStringLiteral("aboutDescription"));
		QVERIFY(title && title->text().contains(svedit::versionString()));
		QVERIFY(details && details->text().contains(QString::fromLatin1(qVersion())));
		QVERIFY(details->text().contains(QStringLiteral("RTL 设计与验证工作台")));
		QCOMPARE(dialog->findChildren<QLabel *>().size(), 2);
		QVERIFY(dialog->findChild<QPushButton *>(QStringLiteral("aboutCloseButton")));
		QVERIFY(dialog->findChild<QPushButton *>("aboutCheckUpdates"));
		QVERIFY(window.findChild<QAction *>("actionCheckUpdates"));

		// 单实例：再次触发只提到最前，不堆叠第二个窗口。
		about->trigger();
		QCOMPARE(window.findChildren<QDialog *>(QStringLiteral("aboutDialog")).size(), 1);
		dialog->close();
	}

	void uvmHierarchyAppearsInPathBar() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		qputenv("SVEDIT_STATE_DIR", QDir(root).filePath(QStringLiteral("state")).toLocal8Bit());
		auto write = [&](const QString &name, const QString &text) {
			const QString path = QDir(root).filePath(name);
			QDir().mkpath(QFileInfo(path).absolutePath());
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(text.toUtf8());
		};
		write(QStringLiteral("top.sv"), QStringLiteral(
			"module tb; initial run_test(\"tb_test\"); endmodule\n"));
		write(QStringLiteral("test.sv"), QStringLiteral(
			"class tb_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"));
		write(QStringLiteral("env.sv"), QStringLiteral(
			"class my_env extends uvm_env;\nendclass\n"));
		write(QStringLiteral("files.f"), QStringLiteral(
			"top.sv\ntest.sv\nenv.sv\n"));
		write(QStringLiteral("demo.svedit-project"), QStringLiteral(
			"-name demo\n-base %1\n-workspace %1\n-f files.f\n").arg(root));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("demo.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("env.sv"))));
		svedit::PathBar *pathBar = window.findChild<svedit::PathBar *>();
		QVERIFY(pathBar != nullptr);
		QToolButton *mode = nullptr;
		for (QToolButton *button : pathBar->findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("路径")) {
				mode = button;
				break;
			}
		}
		QVERIFY(mode != nullptr);
		mode->click();
		QCOMPARE(pathBar->mode(), svedit::PathBar::Mode::Hierarchy);
		QTRY_COMPARE_WITH_TIMEOUT(pathBar->copyText(), QStringLiteral("tb_test.env"), 1000);
	}

	void closeOtherTabsKeepsCurrent() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		const QString a = makeSample(dir.path(), QStringLiteral("a.sv"));
		const QString b = makeSample(dir.path(), QStringLiteral("b.sv"));
		const QString c = makeSample(dir.path(), QStringLiteral("c.sv"));
		QVERIFY(window.openPath(a));
		QVERIFY(window.openPath(b));
		QVERIFY(window.openPath(c));
		QCOMPARE(window.tabCount(), 3);
		window.closeOtherTabs();
		QCOMPARE(window.tabCount(), 1);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(c).canonicalFilePath());
	}

	void editorTabsUseCompactHorizontalPadding() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("short.sv"))));
		svedit::EditorTabBar *bar = window.findChild<svedit::EditorTabBar *>();
		QVERIFY(bar != nullptr);
		QVERIFY(bar->count() > 0);
		const QFontMetrics metrics(bar->font());
		const int textWidth = metrics.horizontalAdvance(bar->tabText(0));
		const int width = bar->tabRect(0).width();
		// TabBarStyle 将水平内边距从 24 缩到 12，同时必须保留完整文件名和关闭按钮空间。
		QVERIFY2(width >= textWidth + 16 + 12,
			qPrintable(QStringLiteral("tab width=%1 text=%2").arg(width).arg(textWidth)));
		QVERIFY2(width <= textWidth + 16 + 12 + 8,
			qPrintable(QStringLiteral("tab width=%1 text=%2").arg(width).arg(textWidth)));
	}

	void readOnlyFileIsProtectedBeforeEditing() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = makeSample(dir.path(), QStringLiteral("readonly.sv"));
		QVERIFY(QFile::setPermissions(file,
			QFileDevice::ReadOwner | QFileDevice::ReadUser));
		if (QFileInfo(file).isWritable())
			QSKIP("当前用户仍可写（通常是以 root 运行），无法构造只读文件场景");
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QVERIFY2(editor->writeProtected(),
			"只读文件载入后必须立即写保护，避免第一次编辑先落盘再询问");
		QLabel *label = window.findChild<QLabel *>(QStringLiteral("readOnlyLabel"));
		QVERIFY(label != nullptr);
		QVERIFY(!label->isHidden());
		QCOMPARE(label->text(), QStringLiteral("只读"));
		QVERIFY(QFile::setPermissions(file,
			QFileDevice::ReadOwner | QFileDevice::WriteOwner
				| QFileDevice::ReadUser | QFileDevice::WriteUser));
	}

	void locateActionSelectsCurrentFileInTree() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("workspace"));
		const QString rtl = QDir(root).filePath(QStringLiteral("rtl"));
		QVERIFY(QDir().mkpath(rtl));
		const QString file = QDir(rtl).filePath(QStringLiteral("top.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module top; endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		window.setWorkspaceRoot(root);
		QVERIFY(window.openPath(file));
		QAction *locate = window.findChild<QAction *>(QStringLiteral("actionLocateFile"));
		QVERIFY(locate != nullptr);
		QVERIFY(window.mainToolBar()->actions().contains(locate));
		locate->trigger();
		QCOMPARE(QFileInfo(window.fileTreePanel()->selectedPath()).canonicalFilePath(),
			QFileInfo(file).canonicalFilePath());

		// 当前文件在文件树工作区之外：定位应切换工作区并选中文件。
		QTemporaryDir outside;
		QVERIFY(outside.isValid());
		const QString outsideFile = QDir(outside.path()).filePath(QStringLiteral("outside.sv"));
		{
			QFile out(outsideFile);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module outside; endmodule\n");
		}
		const QString outsideRoot = QFileInfo(outside.path()).canonicalFilePath();
		QVERIFY(window.openPath(outsideFile));
		locate->trigger();
		QTRY_COMPARE_WITH_TIMEOUT(window.fileTreePanel()->rootDirectory(), outsideRoot, 5000);
		QTRY_COMPARE_WITH_TIMEOUT(QFileInfo(window.fileTreePanel()->selectedPath()).canonicalFilePath(),
			QFileInfo(outsideFile).canonicalFilePath(), 5000);
	}

	void fileTreeHistoryBackForwardRespectsConfiguredLimit() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store;
			AppSettings settings = store.load();
			settings.fileTreeHistoryLimit = 2;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString a = QDir(dir.path()).filePath(QStringLiteral("a"));
		const QString b = QDir(dir.path()).filePath(QStringLiteral("b"));
		const QString c = QDir(dir.path()).filePath(QStringLiteral("c"));
		QVERIFY(QDir().mkpath(a));
		QVERIFY(QDir().mkpath(b));
		QVERIFY(QDir().mkpath(c));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		window.setWorkspaceRoot(a);
		window.setWorkspaceRoot(b);
		window.setWorkspaceRoot(c);
		QToolButton *back = window.fileTreePanel()->findChild<QToolButton *>(
			QStringLiteral("fileTreeBackButton"));
		QToolButton *forward = window.fileTreePanel()->findChild<QToolButton *>(
			QStringLiteral("fileTreeForwardButton"));
		QVERIFY(back && forward);
		QVERIFY(back->isEnabled());
		QVERIFY(!forward->isEnabled());
		back->click();
		QCOMPARE(QFileInfo(window.fileTreePanel()->rootDirectory()).canonicalFilePath(),
			QFileInfo(b).canonicalFilePath());
		QVERIFY(!back->isEnabled()); // 限制 2 条：a 已被裁掉
		QVERIFY(forward->isEnabled());
		forward->click();
		QCOMPARE(QFileInfo(window.fileTreePanel()->rootDirectory()).canonicalFilePath(),
			QFileInfo(c).canonicalFilePath());
	}

	void projectLineContextMenuOffersReferenceOpen() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString rtl = QDir(dir.path()).filePath(QStringLiteral("rtl"));
		QVERIFY(QDir().mkpath(rtl));
		const QString source = QDir(rtl).filePath(QStringLiteral("top.sv"));
		const QString nested = QDir(rtl).filePath(QStringLiteral("nested.f"));
		{
			QFile file(source);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module top; endmodule\n");
		}
		{
			QFile file(nested);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("top.sv\n");
		}
		const QString list = QDir(rtl).filePath(QStringLiteral("files.f"));
		{
			QFile file(list);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("top.sv\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QMenu menu;
		QAction *original = menu.addAction(QStringLiteral("跳转到定义"));
		window.addProjectLineReferenceMenu(&menu, list, QStringLiteral("top.sv"), 2);
		QCOMPARE(menu.actions().size(), 4);
		QAction *open = menu.actions().first();
		QCOMPARE(open->text(), QStringLiteral("打开引用：top.sv"));
		QVERIFY(open->isEnabled());
		QVERIFY(open->menu() == nullptr);
		QCOMPARE(open->toolTip(), source);
		QCOMPARE(menu.actions().at(1)->text(), QStringLiteral("复制引用路径"));
		QVERIFY(menu.actions().at(2)->isSeparator());
		QCOMPARE(menu.actions().at(3), original);
		open->trigger();
		QCOMPARE(window.currentDocument()->filePath(), source);

		QMenu projectMenu;
		window.addProjectLineReferenceMenu(&projectMenu, list, QStringLiteral("-f nested.f"), 0);
		QCOMPARE(projectMenu.actions().size(), 2);
		QAction *openNested = projectMenu.actions().first();
		QCOMPARE(openNested->text(), QStringLiteral("打开引用：nested.f"));
		QVERIFY(openNested->menu() == nullptr);
		QCOMPARE(projectMenu.actions().at(1)->text(), QStringLiteral("复制引用路径"));
		openNested->trigger();
		QVERIFY(!window.hasProject());
		QCOMPARE(window.currentEditor()->documentText(), QStringLiteral("top.sv\n"));
	}

	void projectLineContextMenuHandlesOtherReferences_data() {
		QTest::addColumn<QString>("documentName");
		QTest::addColumn<QString>("line");
		QTest::addColumn<QString>("label");
		QTest::addColumn<bool>("enabled");
		QTest::newRow("directory") << QStringLiteral("demo.svedit-project")
			<< QStringLiteral("-include inc") << QStringLiteral("打开引用目录：inc") << true;
		QTest::newRow("file-list-incdir") << QStringLiteral("files.f")
			<< QStringLiteral("+incdir+inc") << QStringLiteral("打开引用目录：inc") << true;
		QTest::newRow("lst-incdir") << QStringLiteral("files.lst")
			<< QStringLiteral("+incdir+inc") << QStringLiteral("打开引用目录：inc") << true;
		QTest::newRow("missing") << QStringLiteral("demo.svedit-project")
			<< QStringLiteral("-f missing.f") << QStringLiteral("引用的文件不存在：missing.f") << false;
		QTest::newRow("comment") << QStringLiteral("demo.svedit-project")
			<< QStringLiteral("# -f missing.f") << QString() << false;
		QTest::newRow("blank") << QStringLiteral("demo.svedit-project")
			<< QString() << QString() << false;
	}

	void projectLineContextMenuHandlesOtherReferences() {
		QFETCH(QString, documentName);
		QFETCH(QString, line);
		QFETCH(QString, label);
		QFETCH(bool, enabled);
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		QVERIFY(QDir().mkpath(QDir(dir.path()).filePath(QStringLiteral("inc"))));
		const QString project = QDir(dir.path()).filePath(documentName);
		MainWindow window;
		window.setRestoreOnStartup(false);
		QMenu menu;
		QAction *original = menu.addAction(QStringLiteral("跳转到定义"));
		window.addProjectLineReferenceMenu(&menu, project, line, 0);
		if (label.isEmpty()) {
			QCOMPARE(menu.actions().size(), 1);
			QCOMPARE(menu.actions().first(), original);
			return;
		}
		QCOMPARE(menu.actions().size(), 4);
		QCOMPARE(menu.actions().first()->text(), label);
		QCOMPARE(menu.actions().first()->isEnabled(), enabled);
		QVERIFY(menu.actions().first()->menu() == nullptr);
		QCOMPARE(menu.actions().at(1)->text(), QStringLiteral("复制引用路径"));
		QVERIFY(menu.actions().at(2)->isSeparator());
		QCOMPARE(menu.actions().at(3), original);
	}

	void hdlIncludeContextMenuOpensReference_data() {
		QTest::addColumn<QString>("documentName");
		QTest::addColumn<QString>("line");
		QTest::addColumn<QString>("expectedPath");
		QTest::addColumn<bool>("loadProject");
		QTest::addColumn<bool>("exists");
		QTest::newRow("quoted-local") << QStringLiteral("main.sv")
			<< QStringLiteral("  `include \"common.svh\" // header")
			<< QStringLiteral("rtl/common.svh") << true << true;
		QTest::newRow("quoted-project-directory") << QStringLiteral("main.v")
			<< QStringLiteral("`include \"search.svh\"")
			<< QStringLiteral("inc/search.svh") << true << true;
		QTest::newRow("angle-project-order") << QStringLiteral("main.vh")
			<< QStringLiteral("`include <common.svh>")
			<< QStringLiteral("inc/common.svh") << true << true;
		QTest::newRow("standalone-header") << QStringLiteral("main.svh")
			<< QStringLiteral("`include \"common.svh\"")
			<< QStringLiteral("rtl/common.svh") << false << true;
		QTest::newRow("missing") << QStringLiteral("main.sv")
			<< QStringLiteral("`include \"missing.svh\"")
			<< QStringLiteral("rtl/missing.svh") << true << false;
		QTest::newRow("comment") << QStringLiteral("main.sv")
			<< QStringLiteral("// `include \"common.svh\"") << QString() << true << false;
		QTest::newRow("block-comment") << QStringLiteral("main.sv")
			<< QStringLiteral("/* `include \"common.svh\" */") << QString() << true << false;
		QTest::newRow("ordinary-code") << QStringLiteral("main.sv")
			<< QStringLiteral("module main;") << QString() << true << false;
		QTest::newRow("string") << QStringLiteral("main.sv")
			<< QStringLiteral("string text = \"`include \\\"common.svh\\\"\";")
			<< QString() << true << false;
		QTest::newRow("non-hdl") << QStringLiteral("main.txt")
			<< QStringLiteral("`include \"common.svh\"") << QString() << false << false;
	}

	void hdlIncludeContextMenuOpensReference() {
		QFETCH(QString, documentName);
		QFETCH(QString, line);
		QFETCH(QString, expectedPath);
		QFETCH(bool, loadProject);
		QFETCH(bool, exists);
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = dir.filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		for (const QString &subdir : {QStringLiteral("rtl"), QStringLiteral("inc"), QStringLiteral("other")}) {
			const QString path = dir.filePath(subdir);
			QVERIFY(QDir().mkpath(path));
			makeSample(path, QStringLiteral("common.svh"));
		}
		makeSample(dir.filePath(QStringLiteral("inc")), QStringLiteral("search.svh"));
		const QString sourcePath = makeSample(dir.filePath(QStringLiteral("rtl")), documentName);
		const QString projectPath = dir.filePath(QStringLiteral("demo.svedit-project"));
		QFile project(projectPath);
		QVERIFY(project.open(QIODevice::WriteOnly));
		project.write(QStringLiteral("-file rtl/%1\n-include inc\n-include other\n")
			.arg(documentName).toUtf8());
		project.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		if (loadProject) {
			QString error;
			QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		}
		QVERIFY(window.openPath(sourcePath));
		const QString workspace = window.workspaceRoot();
		const int tabCount = window.tabCount();
		QMenu menu;
		QAction *original = menu.addAction(QStringLiteral("跳转到定义"));
		window.addProjectLineReferenceMenu(&menu, sourcePath, line, 0);
		if (expectedPath.isEmpty()) {
			QCOMPARE(menu.actions().size(), 1);
			QCOMPARE(menu.actions().first(), original);
			return;
		}
		QCOMPARE(menu.actions().size(), 4);
		QAction *open = menu.actions().first();
		QCOMPARE(open->text(), (exists ? QStringLiteral("打开引用：%1")
			: QStringLiteral("引用的文件不存在：%1")).arg(QFileInfo(expectedPath).fileName()));
		QVERIFY(open->menu() == nullptr);
		QCOMPARE(open->isEnabled(), exists);
		QCOMPARE(open->toolTip(), dir.filePath(expectedPath));
		QCOMPARE(menu.actions().at(1)->text(), QStringLiteral("复制引用路径"));
		QVERIFY(menu.actions().at(2)->isSeparator());
		QCOMPARE(menu.actions().at(3), original);
		if (exists) {
			open->trigger();
			QCOMPARE(window.currentDocument()->filePath(), dir.filePath(expectedPath));
			QCOMPARE(window.tabCount(), tabCount + 1);
		}
		QCOMPARE(window.hasProject(), loadProject);
		QCOMPARE(window.workspaceRoot(), workspace);
		if (loadProject) {
			QCOMPARE(window.hierarchyPanel()->fileItemCount(), 1);
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			QCOMPARE(store.load().projectFile, projectPath);
		}
	}

	void openingReferencedFileListPreservesProject_data() {
		QTest::addColumn<QString>("suffix");
		QTest::newRow("f") << QStringLiteral("f");
		QTest::newRow("lst") << QStringLiteral("lst");
	}

	void openingReferencedFileListPreservesProject() {
		QFETCH(QString, suffix);
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString rtl = QDir(dir.path()).filePath(QStringLiteral("rtl"));
		QVERIFY(QDir().mkpath(rtl));
		makeSample(dir.path(), QStringLiteral("parent.sv"));
		const QString sourcePath = QDir(rtl).filePath(QStringLiteral("child.sv"));
		QFile source(sourcePath);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module child; endmodule\n");
		source.close();
		const QString listName = QStringLiteral("nested.%1").arg(suffix);
		const QString listPath = QDir(rtl).filePath(listName);
		QFile list(listPath);
		QVERIFY(list.open(QIODevice::WriteOnly));
		list.write("child.sv\n");
		list.close();
		const QString projectPath = QDir(dir.path()).filePath(QStringLiteral("parent.svedit-project"));
		const QString referenceLine = QStringLiteral("-f rtl/%1").arg(listName);
		QFile project(projectPath);
		QVERIFY(project.open(QIODevice::WriteOnly));
		project.write((QStringLiteral("-name parent\n-base rtl\n-workspace .\n-file parent.sv\n")
			+ referenceLine + QLatin1Char('\n')).toUtf8());
		project.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(projectPath));
		const QString workspace = window.workspaceRoot();
		const int tabCount = window.tabCount();
		QCOMPARE(window.hierarchyPanel()->fileItemCount(), 2);
		QCOMPARE(window.hierarchyPanel()->rootItemCount(), 2);

		QMenu menu;
		QAction *original = menu.addAction(QStringLiteral("跳转到定义"));
		window.addProjectLineReferenceMenu(&menu, projectPath, referenceLine, 0);
		QCOMPARE(menu.actions().size(), 4);
		QAction *open = menu.actions().first();
		QCOMPARE(open->text(), QStringLiteral("打开引用：%1").arg(listName));
		QVERIFY(open->isEnabled());
		QVERIFY(open->menu() == nullptr);
		QCOMPARE(menu.actions().at(1)->text(), QStringLiteral("复制引用路径"));
		QVERIFY(menu.actions().at(2)->isSeparator());
		QCOMPARE(menu.actions().at(3), original);
		open->trigger();
		QVERIFY(window.hasProject());
		QCOMPARE(window.workspaceRoot(), workspace);
		QCOMPARE(window.hierarchyPanel()->fileItemCount(), 2);
		QCOMPARE(window.hierarchyPanel()->rootItemCount(), 2);
		QCOMPARE(window.tabCount(), tabCount + 1);
		QCOMPARE(window.currentDocument()->filePath(), listPath);
		QCOMPARE(window.currentEditor()->documentText(), QStringLiteral("child.sv\n"));
		SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QCOMPARE(store.load().projectFile, projectPath);
		open->trigger();
		QCOMPARE(window.tabCount(), tabCount + 1);
	}

	void fileListEditorUsesProjectContextWithoutHdlConditionals() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = dir.path() + QStringLiteral("/state");
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		AppSettings settings;
		settings.conditionalCompilation = false;
		settings.fileListConditionals = true;
		settings.dimInactiveBranches = true;
		SettingsStore store(stateDir + QStringLiteral("/settings.json"));
		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));
		makeSample(dir.path(), QStringLiteral("real.sv"));
		const QString listPath = dir.path() + QStringLiteral("/list.f");
		QFile list(listPath);
		QVERIFY(list.open(QIODevice::WriteOnly));
		list.write("#ifdef OFF\n$ROOT/missing.sv\n#else\n$ROOT/real.sv\n#endif\n");
		list.close();
		const QString projectPath = dir.path() + QStringLiteral("/test.svedit-project");
		QFile project(projectPath);
		QVERIFY(project.open(QIODevice::WriteOnly));
		project.write(QStringLiteral("-env ROOT=%1\n-base .\n-f list.f\n")
			.arg(dir.path()).toUtf8());
		project.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(listPath));
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		EditorView *editor = window.currentEditor();
		QTRY_COMPARE(editor->conditionalLines().size(), 6);
		QCOMPARE(editor->conditionalLines().at(1).kind, svedit::hdl::ConditionalLineKind::Inactive);
		QCOMPARE(editor->conditionalLines().at(3).kind, svedit::hdl::ConditionalLineKind::Active);
		QWidget *overlay = editor->findChild<QWidget *>(QStringLiteral("conditionalOverlay"));
		QVERIFY(overlay);
		QVERIFY(!overlay->isHidden());
		QVERIFY(editor->send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
		const auto sourceStart = editor->send(SCI_POSITIONFROMLINE, 3);
		QCOMPARE(editor->send(SCI_INDICATORVALUEAT, 15, sourceStart), sptr_t(0));
		QCOMPARE(editor->send(SCI_INDICATORVALUEAT, 17, sourceStart), sptr_t(0));
		editor->send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT);
		editor->send(SCI_FOLDLINE, 0, SC_FOLDACTION_EXPAND);
		QTest::qWait(220);
		QCOMPARE(editor->send(SCI_GETMODIFY), sptr_t(0));
		QVERIFY(!window.currentDocument()->isDirty());
	}

	void hdlConditionalsUseProjectIndexMacrosLikeJumpToDefinition() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = dir.path() + QStringLiteral("/state");
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.conditionalCompilation = true;
			settings.dimInactiveBranches = true;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString root = dir.path() + QStringLiteral("/cond-index");
		QVERIFY(QDir().mkpath(root));
		const auto write = [](const QString &path, const QByteArray &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			file.close();
			return true;
		};
		// 宏定义在另一个文件，use.sv 没有 include 它：跳转靠全工程索引能找到，
		// 条件编译也必须按同一份宏集合求值，不能一边“已定义”一边按未定义灰掉。
		QVERIFY(write(root + QStringLiteral("/defs.sv"),
			"`define WIDE 1\n"
			"module defs; endmodule\n"));
		QVERIFY(write(root + QStringLiteral("/use.sv"),
			"`ifdef WIDE\n"
			"module wide_top; endmodule\n"
			"`else\n"
			"module narrow_top; endmodule\n"
			"`endif\n"));
		QVERIFY(write(root + QStringLiteral("/cond.svedit-project"),
			"-name cond-index\n-base .\n-workspace .\n"
			"-file defs.sv\n-file use.sv\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("cond.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("use.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QTRY_COMPARE(editor->conditionalLines().size(), 6);
		QCOMPARE(editor->conditionalLines().at(1).kind, svedit::hdl::ConditionalLineKind::Active);
		QCOMPARE(editor->conditionalLines().at(3).kind, svedit::hdl::ConditionalLineKind::Inactive);
		QTest::qWait(750);
		for (const svedit::issues::Issue &issue : editor->diagnosticIssues()) {
			QVERIFY(issue.origin != QLatin1String("preprocess"));
			QVERIFY(issue.origin != QLatin1String("hdl"));
		}
	}

	void sameFileDefineDoesNotDisableItsOwnIncludeGuard() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = dir.path() + QStringLiteral("/state");
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.conditionalCompilation = true;
			settings.dimInactiveBranches = true;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString root = dir.path() + QStringLiteral("/guard");
		QVERIFY(QDir().mkpath(root));
		const auto write = [](const QString &path, const QByteArray &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			file.close();
			return true;
		};
		// 文件自己的 define 必须按源码顺序生效：索引里已有 GUARD_X，也不能在第 1 行前注入。
		QVERIFY(write(root + QStringLiteral("/guard.sv"),
			"`ifndef GUARD_X\n"
			"`define GUARD_X\n"
			"module guard_top; endmodule\n"
			"`endif\n"));
		QVERIFY(write(root + QStringLiteral("/guard.svedit-project"),
			"-name guard\n-base .\n-workspace .\n-file guard.sv\n-top guard_top\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("guard.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("guard.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QTRY_VERIFY(editor->conditionalLines().size() >= 4);
		const QVector<svedit::hdl::ConditionalLine> lines = editor->conditionalLines();
		QCOMPARE(lines.at(1).kind, svedit::hdl::ConditionalLineKind::Active);
		QCOMPARE(lines.at(2).kind, svedit::hdl::ConditionalLineKind::Active);
		QCOMPARE(lines.at(3).kind, svedit::hdl::ConditionalLineKind::Active);
	}

	void fileListSaveAsRefreshesRelativePathDiagnostics() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", (dir.path() + QStringLiteral("/state")).toLocal8Bit());
		const QString oldDir = dir.path() + QStringLiteral("/old");
		const QString newDir = dir.path() + QStringLiteral("/new");
		QVERIFY(QDir().mkpath(oldDir + QStringLiteral("/inc")));
		QVERIFY(QDir().mkpath(newDir));
		QFile list(oldDir + QStringLiteral("/list.f"));
		QVERIFY(list.open(QIODevice::WriteOnly));
		list.write("-incdir inc\n");
		list.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(list.fileName()));
		EditorView *editor = window.currentEditor();
		QTRY_COMPARE(editor->conditionalLines().size(), 2);
		QCOMPARE(editor->send(SCI_INDICATORVALUEAT, 15, 1), sptr_t(0));
		const QString newPath = newDir + QStringLiteral("/list.f");
		QVERIFY(window.saveDocumentAsPath(*window.currentDocument(), newPath));
		QCOMPARE(editor->filePath(), newPath);
		QTRY_VERIFY(editor->send(SCI_INDICATORVALUEAT, 15, 1) != 0);
	}

	void auxiliaryEditableFieldsUseBuiltinInputWidget() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);

		const QStringList mainFilters{
			QStringLiteral("outlineFilter"), QStringLiteral("hierarchyFilter"),
			QStringLiteral("uvmFilter"), QStringLiteral("searchRootEdit")
		};
		for (const QString &name : mainFilters) {
			auto *field = window.findChild<QLineEdit *>(name);
			QVERIFY2(field != nullptr, qPrintable(name));
			QVERIFY2(qobject_cast<svedit::TextInputEdit *>(field) != nullptr,
				qPrintable(QStringLiteral("%1 未接入内置输入控件").arg(name)));
		}

		svedit::ProjectDialog projectDialog(dir.path());
		const QStringList projectFields{
			QStringLiteral("projectPathEdit"), QStringLiteral("projectNameEdit"),
			QStringLiteral("projectFileListEdit"), QStringLiteral("projectBaseDirEdit"),
			QStringLiteral("projectWorkspaceEdit"), QStringLiteral("projectTopEdit")
		};
		projectDialog.setBuiltinInputEnabled(true);
		for (const QString &name : projectFields) {
			auto *field = qobject_cast<svedit::TextInputEdit *>(
				projectDialog.findChild<QLineEdit *>(name));
			QVERIFY2(field != nullptr, qPrintable(name));
			QVERIFY2(field->builtinInputEnabled(), qPrintable(name));
		}

		QVector<svedit::ProjectHistoryEntry> history;
		history.append(svedit::ProjectHistoryEntry{ projectDialog.projectPath(),
			QStringLiteral("project"), 1000 });
		svedit::ProjectHistoryDialog historyDialog(history);
		auto *historyFilter = qobject_cast<svedit::TextInputEdit *>(
			historyDialog.findChild<QLineEdit *>(QStringLiteral("projectHistoryFilter")));
		QVERIFY(historyFilter != nullptr);
		historyDialog.setBuiltinInputEnabled(true);
		QVERIFY(historyFilter->builtinInputEnabled());
	}

	void recentProjectsMenuShowsTopTenAndAllEntry() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);

		for (int i = 0; i < 12; ++i) {
			const QString path = QDir(dir.path()).filePath(QStringLiteral("p%1.svedit-project").arg(i));
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("{}\n");
			window.recordProjectHistory(path, QStringLiteral("project"));
			QTest::qWait(2); // 保证测试中的 lastOpenedMs 有稳定先后顺序
		}

		QMenu *menu = window.recentProjectsMenu();
		QVERIFY(menu != nullptr);
		QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));
		int recentActions = 0;
		QAction *allAction = nullptr;
		for (QAction *action : menu->actions()) {
			if (action->objectName() == QLatin1String("actionAllProjects")) {
				allAction = action;
				continue;
			}
			if (!action->data().toString().isEmpty())
				++recentActions;
		}
		QCOMPARE(recentActions, 10);
		QVERIFY2(allAction != nullptr, "超过 10 个历史项目时应显示所有项目入口");
		QVERIFY2(allAction->text().contains(QStringLiteral("12")), qPrintable(allAction->text()));
	}

	void openingMissingRecentProjectRemovesHistoryEntry() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);
		const QString gone = QDir(dir.path()).filePath(QStringLiteral("gone.svedit-project"));
		window.recordProjectHistory(gone, QStringLiteral("project"));

		QMenu *menu = window.recentProjectsMenu();
		QVERIFY(menu != nullptr);
		QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));
		QAction *missing = nullptr;
		for (QAction *action : menu->actions()) {
			if (!action->data().toString().isEmpty()) {
				missing = action;
				break;
			}
		}
		QVERIFY(missing != nullptr);
		missing->trigger();
		QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));
		QVERIFY2(!menu->menuAction()->isVisible(),
			"移除最后一个缺失项目后最近项目菜单应隐藏");
	}

	void saveAsRemovesOldPathSnapshot() {
		// 另存为会改变 document.filePath()：旧路径的脏快照必须一起清理，
		// 不能留到下次启动被当作崩溃内容恢复。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);
		const QString oldPath = makeSample(dir.path(), QStringLiteral("old.sv"));
		QVERIFY(window.openPath(oldPath));
		window.currentEditor()->insertCommittedText(QStringLiteral("// dirty\n"));
		QVERIFY(window.currentDocument()->isDirty());
		window.snapshotNow();

		RecoveryStore store(QDir(stateDir).filePath(QStringLiteral("recovery")));
		const QVector<RecoveryRecord> before = store.list();
		QCOMPARE(before.size(), 1);
		QCOMPARE(QFileInfo(before.first().filePath).canonicalFilePath(),
			QFileInfo(oldPath).canonicalFilePath());
		QVERIFY2(!before.first().ownerToken.isEmpty(), "快照必须记录实例身份");

		const QString newPath = QDir(dir.path()).filePath(QStringLiteral("new.sv"));
		QVERIFY(window.saveDocumentAsPath(*window.currentDocument(), newPath));
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(newPath).canonicalFilePath());
		QCOMPARE(store.list().size(), 0);
		QVERIFY(QFile::exists(newPath));
	}

	void snapshotCleanupDoesNotDeleteOtherInstance() {
		// 保存/另存只清理本实例 owner 的记录；同一路径下其他实例的快照必须保留。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);
		const QString oldPath = makeSample(dir.path(), QStringLiteral("shared.sv"));
		QVERIFY(window.openPath(oldPath));
		window.currentEditor()->insertCommittedText(QStringLiteral("// mine\n"));
		window.snapshotNow();

		RecoveryStore store(QDir(stateDir).filePath(QStringLiteral("recovery")));
		RecoveryRecord foreign;
		foreign.id = QStringLiteral("f-foreign-instance");
		foreign.filePath = QFileInfo(oldPath).canonicalFilePath();
		foreign.content = QStringLiteral("// other instance\n");
		foreign.ownerToken = QStringLiteral("other-instance");
		foreign.ownerPid = 0;
		QString error;
		QVERIFY2(store.writeSnapshot(foreign, &error), qPrintable(error));
		QCOMPARE(store.list().size(), 2);

		const QString newPath = QDir(dir.path()).filePath(QStringLiteral("shared-new.sv"));
		QVERIFY(window.saveDocumentAsPath(*window.currentDocument(), newPath));
		const QVector<RecoveryRecord> left = store.list();
		QCOMPARE(left.size(), 1);
		QCOMPARE(left.first().id, foreign.id);
		QCOMPARE(left.first().ownerToken, foreign.ownerToken);
	}

	void openFolderUpdatesTreeAndPersists() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString project = QDir(dir.path()).filePath(QStringLiteral("project"));
		QVERIFY(QDir().mkpath(QDir(project).filePath(QStringLiteral("rtl"))));
		const QString canonical = QFileInfo(project).canonicalFilePath();

		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			window.setWorkspaceRoot(project);
			QCOMPARE(window.workspaceRoot(), canonical);
			QVERIFY(window.fileTreePanel() != nullptr);
			QCOMPARE(window.fileTreePanel()->rootDirectory(), canonical);

			// 无效目录只提示，不改变当前工作区
			window.setWorkspaceRoot(QDir(dir.path()).filePath(QStringLiteral("missing")));
			QCOMPARE(window.workspaceRoot(), canonical);
			QCOMPARE(window.fileTreePanel()->rootDirectory(), canonical);
		}

		QVERIFY(QFile::exists(QDir(stateDir).filePath(QStringLiteral("settings.json"))));

		// 下次启动自动恢复上次工作目录
		MainWindow restored;
		restored.setRestoreOnStartup(false);
		QCOMPARE(restored.workspaceRoot(), canonical);
		QCOMPARE(restored.fileTreePanel()->rootDirectory(), canonical);
	}

	void projectLoadsHierarchyAndPersists() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("project"));
		QVERIFY(QDir().mkpath(root));
		QFile top(QDir(root).filePath(QStringLiteral("top.sv")));
		QVERIFY(top.open(QIODevice::WriteOnly));
		top.write("module top; leaf u_leaf (.a(a)); endmodule\n");
		top.close();
		QFile leaf(QDir(root).filePath(QStringLiteral("leaf.sv")));
		QVERIFY(leaf.open(QIODevice::WriteOnly));
		leaf.write("module leaf; endmodule\n");
		leaf.close();
		const QString projectPath = QDir(root).filePath(QStringLiteral(".svedit-project"));
		QFile projectFile(projectPath);
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name demo\n"
			"-base .\n"
			"-workspace .\n"
			"-file top.sv\n"
			"-file leaf.sv\n"
			"-top top\n");
		projectFile.close();

		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QString error;
			QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
			QVERIFY(window.hasProject());
			QCOMPARE(window.workspaceRoot(), QFileInfo(root).canonicalFilePath());
			QCOMPARE(window.fileTreePanel()->rootDirectory(), QFileInfo(root).canonicalFilePath());
			QVERIFY(window.hierarchyPanel() != nullptr);
			QCOMPARE(window.hierarchyPanel()->rootItemCount(), 1);
			QCOMPARE(window.hierarchyPanel()->fileItemCount(), 2);

			// 从层次树 Enter/双击实例应打开模块定义（leaf.sv）；单击则看父模块里的例化处。
			QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("leaf.sv"))));
			QTreeWidget *tree = nullptr;
			for (QTreeWidget *candidate : window.hierarchyPanel()->findChildren<QTreeWidget *>()) {
				if (candidate->topLevelItemCount() > 0
					&& candidate->topLevelItem(0)->text(0).contains(QStringLiteral("顶层")))
					tree = candidate;
			}
			QVERIFY(tree != nullptr);
			QTreeWidgetItem *rootItem = tree->topLevelItem(0);
			QVERIFY(rootItem->childCount() > 0);
			tree->setCurrentItem(rootItem->child(0));
			QTest::keyClick(tree, Qt::Key_Return);
			QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
				QFileInfo(QDir(root).filePath(QStringLiteral("leaf.sv"))).canonicalFilePath());
		}

		MainWindow restored;
		restored.setRestoreOnStartup(false);
		restored.show();
		QTest::qWait(80);
		// 启动不再自动加载上次项目：由启动选择窗口/最近项目显式打开。
		QVERIFY(!restored.hasProject());
		QCOMPARE(restored.tabCount(), 1);
		SettingsStore store(QDir(dir.path()).filePath(QStringLiteral("state/settings.json")));
		const AppSettings restoredSettings = store.load();
		QCOMPARE(QFileInfo(restoredSettings.projectFile).canonicalFilePath(),
			QFileInfo(projectPath).canonicalFilePath());
		QVERIFY(!restoredSettings.recentProjects.isEmpty());
		QString reopenError;
		QVERIFY2(restored.openProject(projectPath, &reopenError), qPrintable(reopenError));
		QCOMPARE(restored.hierarchyPanel()->rootItemCount(), 1);
		QCOMPARE(restored.hierarchyPanel()->fileItemCount(), 2);
	}

	void projectRemembersHierarchyFocusAndFilesMode() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("hier-state"));
		QVERIFY(QDir().mkpath(root));
		QFile top(QDir(root).filePath(QStringLiteral("top.sv")));
		QVERIFY(top.open(QIODevice::WriteOnly));
		top.write("module top; leaf u_leaf (); endmodule\n");
		top.close();
		QFile leaf(QDir(root).filePath(QStringLiteral("leaf.sv")));
		QVERIFY(leaf.open(QIODevice::WriteOnly));
		leaf.write("module leaf; endmodule\n");
		leaf.close();
		const QString projectPath = QDir(root).filePath(QStringLiteral("hier.svedit-project"));
		QFile projectFile(projectPath);
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name hier-state\n-base .\n-workspace .\n"
			"-file top.sv\n-file leaf.sv\n-top top\n");
		projectFile.close();

		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QString error;
			QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
			QVERIFY(window.hierarchyPanel()->focusModule(QStringLiteral("top")));
			QAction *close = window.findChild<QAction *>(QStringLiteral("actionCloseProject"));
			QVERIFY(close != nullptr);
			close->trigger();
			QVERIFY(!window.hasProject());
		}
		{
			MainWindow reopened;
			reopened.setRestoreOnStartup(false);
			reopened.show();
			auto *answer = new QTimer(&reopened);
			answer->setInterval(20);
			QObject::connect(answer, &QTimer::timeout, [answer] {
				for (QWidget *widget : QApplication::topLevelWidgets()) {
					auto *box = qobject_cast<QMessageBox *>(widget);
					if (!box)
						continue;
					for (QAbstractButton *button : box->buttons()) {
						if (button->text().contains(QStringLiteral("不打开"))) {
							button->click();
							answer->stop();
							return;
						}
					}
				}
			});
			answer->start();
			QString error;
			QVERIFY2(reopened.openProject(projectPath, &error), qPrintable(error));
			answer->stop();
			QVERIFY2(reopened.hierarchyPanel()->moduleFocused(), "重开项目应恢复聚焦模块");
			QCOMPARE(reopened.hierarchyPanel()->focusedModule(), QStringLiteral("top"));
			// 文件视图也随项目记忆：先清聚焦再切文件视图，关闭后重开仍在文件视图。
			reopened.hierarchyPanel()->clearModuleFocus();
			reopened.hierarchyPanel()->setFilesMode(true);
			QAction *close = reopened.findChild<QAction *>(QStringLiteral("actionCloseProject"));
			QVERIFY(close != nullptr);
			close->trigger();
		}
		MainWindow restored;
		restored.setRestoreOnStartup(false);
		restored.show();
		auto *answer = new QTimer(&restored);
		answer->setInterval(20);
		QObject::connect(answer, &QTimer::timeout, [answer] {
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *box = qobject_cast<QMessageBox *>(widget);
				if (!box)
					continue;
				for (QAbstractButton *button : box->buttons()) {
					if (button->text().contains(QStringLiteral("不打开"))) {
						button->click();
						answer->stop();
						return;
					}
				}
			}
		});
		answer->start();
		QString error;
		QVERIFY2(restored.openProject(projectPath, &error), qPrintable(error));
		answer->stop();
		QVERIFY2(restored.hierarchyPanel()->filesMode(), "重开项目应恢复文件视图");
		QVERIFY(!restored.hierarchyPanel()->moduleFocused());
	}

	void issuePanelProblemsMarkEditorMargin() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("broken.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
			file.write("module top;\n"
				"  initial begin\n"
				"    call(a];\n"
				"  end\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		bool errorBar = false;
		for (int attempt = 0; attempt < 150 && !errorBar; ++attempt) {
			const int lines = editor->lineCount();
			for (int line = 0; line < lines; ++line) {
				if (static_cast<int>(editor->send(SCI_MARKERGET, line)) & (1 << 4)) {
					errorBar = true;
					break;
				}
			}
			if (!errorBar)
				QTest::qWait(20);
		}
		QVERIFY2(errorBar, "问题面板的错误应在编辑器页边画出错误档竖条");
		QCOMPARE(static_cast<int>(editor->send(SCI_GETMARGINWIDTHN, 2)), 14);

		editor->setDocumentText(QStringLiteral("module top;\nendmodule\n"));
		bool cleared = false;
		for (int attempt = 0; attempt < 150 && !cleared; ++attempt) {
			const int lines = editor->lineCount();
			bool any = false;
			for (int line = 0; line < lines; ++line) {
				if (static_cast<int>(editor->send(SCI_MARKERGET, line)) & 0xF8)
					any = true;
			}
			cleared = !any
				&& static_cast<int>(editor->send(SCI_GETMARGINWIDTHN, 2)) == 0;
			if (!cleared)
				QTest::qWait(20);
		}
		QVERIFY2(cleared, "问题消失后页边列应收回到 0");
	}

	void currentFileHdlAndPreprocessIssuesReachPanelAndClear() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("live.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
			file.write("module broken;\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		auto *panel = window.findChild<svedit::IssuesPanel *>(QStringLiteral("issuesPanel"));
		auto *tree = window.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(panel != nullptr);
		QVERIFY(tree != nullptr);

		auto hasIssue = [&tree](const QString &origin, int line) {
			for (QTreeWidgetItemIterator it(tree); *it; ++it) {
				if ((*it)->data(0, Qt::UserRole + 5).toString() == origin
					&& (*it)->data(0, Qt::UserRole + 1).toInt() == line)
					return true;
			}
			return false;
		};
		panel->setSourceFilter(QStringLiteral("hdl"));
		QTRY_VERIFY2(hasIssue(QStringLiteral("hdl"), 0),
			"未闭合 module 应进入当前文件问题面板");
		QCOMPARE(static_cast<int>(editor->send(SCI_MARKERGET, 0)) & (1 << 4), 1 << 4);

		editor->setDocumentText(QStringLiteral("module broken;\nendmodule\n"));
		for (int attempt = 0; attempt < 100; ++attempt) {
			if (!hasIssue(QStringLiteral("hdl"), 0)
				&& static_cast<int>(editor->send(SCI_GETMARGINWIDTHN, 2)) == 0)
				break;
			QTest::qWait(20);
		}
		QVERIFY(!hasIssue(QStringLiteral("hdl"), 0));
		QCOMPARE(static_cast<int>(editor->send(SCI_GETMARGINWIDTHN, 2)), 0);

		editor->setDocumentText(QStringLiteral(
			"module top;\n"
			"`else\n"
			"endmodule\n"));
		panel->setSourceFilter(QStringLiteral("preprocess"));
		QTRY_VERIFY2(hasIssue(QStringLiteral("preprocess"), 1),
			"孤立 else 应实时进入预处理来源");
		QVERIFY(static_cast<int>(editor->send(SCI_MARKERGET, 1)) & (1 << 5));

		editor->setDocumentText(QStringLiteral("module top;\nendmodule\n"));
		for (int attempt = 0; attempt < 100; ++attempt) {
			if (!hasIssue(QStringLiteral("preprocess"), 1)
				&& static_cast<int>(editor->send(SCI_GETMARGINWIDTHN, 2)) == 0)
				break;
			QTest::qWait(20);
		}
		QVERIFY(!hasIssue(QStringLiteral("preprocess"), 1));
		QCOMPARE(static_cast<int>(editor->send(SCI_GETMARGINWIDTHN, 2)), 0);
	}

	void issuePanelAggregatesProjectLevelImplicitNets() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("issues"));
		QVERIFY(QDir().mkpath(root));
		auto write = [&root](const QString &name, const QByteArray &text) {
			QFile file(QDir(root).filePath(name));
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			return true;
		};
		QVERIFY(write(QStringLiteral("top.sv"),
			"module top;\n  child u_c (.clk(clk));\nendmodule\n"));
		QVERIFY(write(QStringLiteral("child.sv"),
			"module child;\n  leaf u_l (.din(orphan_net));\nendmodule\n"));
		QVERIFY(write(QStringLiteral("leaf.sv"), "module leaf; endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("issues.svedit-project"));
		QFile projectFile(projectPath);
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name issues\n-base .\n-workspace .\n"
			"-file top.sv\n-file child.sv\n-file leaf.sv\n-top top\n");
		projectFile.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));

		auto *dock = window.findChild<QDockWidget *>(QStringLiteral("issuesDock"));
		QVERIFY(dock != nullptr);
		// 底栏默认收起；工具栏“底栏”按钮可开关，并与停靠窗可见性双向同步。
		QVERIFY(!dock->isVisible());
		auto *outputAction = window.findChild<QAction *>(QStringLiteral("actionOutputDock"));
		QVERIFY(outputAction != nullptr);
		QVERIFY(outputAction->isCheckable());
		QVERIFY(!outputAction->isChecked());
		auto *toolBar = window.findChild<QToolBar *>(QStringLiteral("mainToolBar"));
		QVERIFY(toolBar != nullptr);
		QVERIFY(toolBar->widgetForAction(outputAction) != nullptr);
		outputAction->trigger();
		QVERIFY(dock->isVisible());
		outputAction->trigger();
		QVERIFY(!dock->isVisible());
		outputAction->trigger();
		QVERIFY(dock->isVisible());
		QVERIFY(outputAction->isChecked());
		// 底部面板只占编辑区宽度，左栏一直延伸到窗口底部。
		QCOMPARE(window.corner(Qt::BottomLeftCorner), Qt::LeftDockWidgetArea);
		auto *tree = window.findChild<QTreeWidget *>(QStringLiteral("issueTree"));
		QVERIFY(tree != nullptr);

		// child.sv 未打开，隐式线网必须来自项目级扫描。
		QTreeWidgetItem *target = nullptr;
		for (int attempt = 0; attempt < 50 && !target; ++attempt) {
			tree->expandAll();
			for (QTreeWidgetItemIterator it(tree); *it; ++it) {
				const QString file = (*it)->data(0, Qt::UserRole).toString();
				if (file.endsWith(QStringLiteral("/child.sv"))
					&& (*it)->text(1).contains(QStringLiteral("orphan_net"))) {
					target = *it;
					break;
				}
			}
			if (!target)
				QTest::qWait(20);
		}
		QVERIFY2(target != nullptr, "项目级隐式线网应出现在问题面板");
		QCOMPARE(target->data(0, Qt::UserRole + 1).toInt(), 1);
		QCOMPARE(target->text(2), QStringLiteral("隐式线网"));

		const QRect rect = tree->visualItemRect(target);
		QVERIFY(rect.isValid());
		QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
		QTRY_VERIFY2(window.currentDocument() != nullptr,
			"点击后应打开目标文件");
		QTRY_COMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("child.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
	}

	void staleLayoutKeepsIssuesPanelOutOfLeftDock() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = dir.filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		// 旧版本保存的布局：左下角归底部区，问题面板会横穿到左栏下方。
		QByteArray legacyState;
		QByteArray legacyGeometry;
		{
			MainWindow legacy;
			legacy.setRestoreOnStartup(false);
			legacy.setCorner(Qt::BottomLeftCorner, Qt::BottomDockWidgetArea);
			legacy.resize(1200, 800);
			legacy.show();
			QTest::qWait(50);
			legacyState = legacy.saveState().toBase64();
			legacyGeometry = legacy.saveGeometry().toBase64();
		}
		SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		AppSettings saved = store.load();
		saved.windowState = QString::fromLatin1(legacyState);
		saved.windowGeometry = QString::fromLatin1(legacyGeometry);
		QString saveError;
		QVERIFY2(store.save(saved, &saveError), qPrintable(saveError));

		MainWindow restored;
		restored.setRestoreOnStartup(false);
		restored.show();
		QTest::qWait(120);
		// Qt5 的 restoreState 会把角落归属一起恢复，必须在恢复后重新声明。
		QCOMPARE(restored.corner(Qt::BottomLeftCorner), Qt::LeftDockWidgetArea);
		auto *treeDock = restored.findChild<QDockWidget *>(QStringLiteral("fileTreeDock"));
		auto *issuesDock = restored.findChild<QDockWidget *>(QStringLiteral("issuesDock"));
		QVERIFY(treeDock != nullptr);
		QVERIFY(issuesDock != nullptr);
		QVERIFY(treeDock->isVisible());
		// 问题面板不参与布局持久化：即使旧布局记着展开，启动时也保持收起。
		QVERIFY(!issuesDock->isVisible());
		auto *outputAction = restored.findChild<QAction *>(QStringLiteral("actionOutputDock"));
		QVERIFY(outputAction != nullptr);
		outputAction->trigger();
		QVERIFY(issuesDock->isVisible());
		QVERIFY2(issuesDock->geometry().left() >= treeDock->geometry().right() - 1,
			qPrintable(QStringLiteral("问题面板左缘 %1 应不早于左栏右缘 %2")
				.arg(issuesDock->geometry().left()).arg(treeDock->geometry().right())));
	}

	void switchingProjectClosesOldTabs() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString projectA = writeSwitchProject(dir.path(), QStringLiteral("proj_a"), true);
		const QString projectB = writeSwitchProject(dir.path(), QStringLiteral("proj_b"), false);
		QVERIFY(!projectA.isEmpty());
		QVERIFY(!projectB.isEmpty());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectA, &error), qPrintable(error));
		QVERIFY(window.openPath(QDir(dir.path()).filePath(
			QStringLiteral("proj_a/extra.sv"))));
		QVERIFY(window.tabCount() >= 2);

		// 切换项目：旧项目的标签页全部关闭，新项目自动打开自己的顶层定义。
		QVERIFY2(window.openProject(projectB, &error), qPrintable(error));
		QCOMPARE(window.tabCount(), 1);
		QVERIFY(window.currentDocument() != nullptr);
		QVERIFY2(window.currentDocument()->filePath().endsWith(
			QStringLiteral("proj_b_top.sv")), qPrintable(window.currentDocument()->filePath()));
	}

	void cancellingProjectSwitchKeepsCurrentProject() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString projectA = writeSwitchProject(dir.path(), QStringLiteral("keep_a"), false);
		const QString projectB = writeSwitchProject(dir.path(), QStringLiteral("keep_b"), false);
		QVERIFY(!projectA.isEmpty());
		QVERIFY(!projectB.isEmpty());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectA, &error), qPrintable(error));
		QVERIFY(window.currentEditor() != nullptr);
		QVERIFY(window.currentEditor()->insertCommittedText(QStringLiteral("// dirty\n")));
		QVERIFY(window.currentDocument()->isDirty());

		auto *answer = new QTimer(&window);
		answer->setInterval(20);
		QObject::connect(answer, &QTimer::timeout, [answer] {
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *box = qobject_cast<QMessageBox *>(widget);
				if (!box)
					continue;
				if (QAbstractButton *cancel = box->button(QMessageBox::Cancel)) {
					cancel->click();
					answer->stop();
					return;
				}
			}
		});
		answer->start();
		QVERIFY2(!window.openProject(projectB, &error), "取消未保存提示后不应切换项目");
		answer->stop();
		QCOMPARE(error, QStringLiteral("已取消项目切换"));
		QVERIFY(window.hasProject());
		QVERIFY(window.currentDocument() != nullptr);
		QVERIFY2(window.currentDocument()->filePath().endsWith(
			QStringLiteral("keep_a_top.sv")), qPrintable(window.currentDocument()->filePath()));
		QVERIFY(window.currentDocument()->isDirty());
	}

	void uvmProjectLoadsComponentHierarchy() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("uvm"));
		QVERIFY(QDir().mkpath(root));
		QFile tb(QDir(root).filePath(QStringLiteral("tb.sv")));
		QVERIFY(tb.open(QIODevice::WriteOnly));
		tb.write("module tb; initial run_test(\"tb_test\"); endmodule\n"
			"class tb_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n");
		tb.close();
		QFile env(QDir(root).filePath(QStringLiteral("env.sv")));
		QVERIFY(env.open(QIODevice::WriteOnly));
		env.write("class my_env extends uvm_env;\n"
			"  uvm_analysis_port #(my_item) ap;\n"
			"endclass\n");
		env.close();
		QFile projectFile(QDir(root).filePath(QStringLiteral(".svedit-project")));
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name uvm-demo\n-base .\n-workspace .\n"
			"-file tb.sv\n-file env.sv\n");
		projectFile.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral(".svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.uvmPanel() != nullptr);
		QCOMPARE(window.uvmPanel()->rootItemCount(), 1);
		QCOMPARE(window.uvmPanel()->selectedClassName(), QStringLiteral("tb_test"));
		QCOMPARE(window.uvmPanel()->memberItemCount(), 1); // tb_test 的 env 句柄
		QVERIFY(window.findChild<QDockWidget *>(QStringLiteral("uvmDock")) != nullptr);
	}

	void uvmMethodOverrideMenuJumpsBetweenBaseAndChild() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("uvm-override"));
		QVERIFY(QDir().mkpath(root));
		auto write = [](const QString &path, const QByteArray &bytes) {
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(bytes);
		};
		const QString basePath = QDir(root).filePath(QStringLiteral("base.sv"));
		const QString childPath = QDir(root).filePath(QStringLiteral("child.sv"));
		write(basePath, "class base_c;\n"
			"  virtual function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"endclass\n");
		write(childPath, "class child_c extends base_c;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"endclass\n");
		const QString projectPath = QDir(root).filePath(QStringLiteral(".svedit-project"));
		write(projectPath, "-name uvm-override\n-base .\n-workspace .\n"
			"-file base.sv\n-file child.sv\n");

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));

		// 子类方法：直接列出父类定义并可跳转。
		QVERIFY(window.openPath(childPath));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const int childPosition = editor->documentText().indexOf(QStringLiteral("build_phase"));
		QVERIFY(childPosition > 0);
		QMenu baseMenu;
		window.addUvmMethodOverrideMenu(&baseMenu, editor, QStringLiteral("build_phase"),
			childPosition);
		QCOMPARE(baseMenu.actions().size(), 1);
		QAction *toBase = baseMenu.actions().first();
		QVERIFY2(toBase->text().contains(QStringLiteral("父类方法")),
			qPrintable(toBase->text()));
		QVERIFY2(toBase->text().contains(QStringLiteral("base_c::build_phase")),
			qPrintable(toBase->text()));
		toBase->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("base.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		int selectionStart = 0;
		int selectionEnd = 0;
		window.currentEditor()->selectionByteRange(&selectionStart, &selectionEnd);
		QCOMPARE(selectionEnd - selectionStart, 11); // build_phase

		// 父类方法：列出重写它的子类，并可直接跳到子类方法。
		QVERIFY(window.openPath(basePath));
		editor = window.currentEditor();
		const int basePosition = editor->documentText().indexOf(QStringLiteral("build_phase"));
		QVERIFY(basePosition > 0);
		QMenu childMenu;
		window.addUvmMethodOverrideMenu(&childMenu, editor, QStringLiteral("build_phase"),
			basePosition);
		QCOMPARE(childMenu.actions().size(), 1);
		QAction *overrides = childMenu.actions().first();
		QVERIFY2(overrides->text().contains(QStringLiteral("(1)")),
			qPrintable(overrides->text()));
		QVERIFY(overrides->menu() != nullptr);
		QCOMPARE(overrides->menu()->actions().size(), 1);
		QAction *toChild = overrides->menu()->actions().first();
		QVERIFY2(toChild->text().contains(QStringLiteral("child_c::build_phase")),
			qPrintable(toChild->text()));
		toChild->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("child.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
	}

	void uvmSourceEnablesCompletionAndInheritedJump() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("uvm-project"));
		const QString uvmHome = QDir(root).filePath(QStringLiteral("uvm-src"));
		QVERIFY(QDir().mkpath(QDir(uvmHome).filePath(QStringLiteral("src/base"))));
		QVERIFY(QDir().mkpath(QDir(uvmHome).filePath(QStringLiteral("src/comps"))));
		QVERIFY(QDir().mkpath(QDir(uvmHome).filePath(QStringLiteral("src/macros"))));
		auto write = [](const QString &path, const QByteArray &bytes) {
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(bytes);
		};
		write(QDir(uvmHome).filePath(QStringLiteral("src/base/uvm_object.svh")),
			"class uvm_object;\n"
			"  string m_name;\n"
			"  virtual function string get_name();\n"
			"    return m_name;\n"
			"  endfunction\n"
			"endclass\n");
		write(QDir(uvmHome).filePath(QStringLiteral("src/comps/uvm_component.svh")),
			"class uvm_component extends uvm_object;\n"
			"  extern virtual function void build_phase(uvm_phase phase);\n"
			"endclass\n");
		write(QDir(uvmHome).filePath(QStringLiteral("src/comps/uvm_test.svh")),
			"class uvm_test extends uvm_component;\n"
			"endclass\n");
		write(QDir(uvmHome).filePath(QStringLiteral("src/base/uvm_phase.svh")),
			"class uvm_phase;\n"
			"  function void raise_objection();\n"
			"  endfunction\n"
			"endclass\n");
		write(QDir(uvmHome).filePath(QStringLiteral("src/macros/uvm_message_defines.svh")),
			"`define uvm_info(ID, MSG, VERBOSITY) \\\n"
			"  begin \\\n"
			"  end\n");
		const QString tbPath = QDir(root).filePath(QStringLiteral("tb.sv"));
		write(tbPath, "class my_test extends uvm_test;\n"
			"  function new(string name=\"my_test\", uvm_component parent=null);\n"
			"    super.new(name, parent);\n"
			"  endfunction\n"
			"  virtual function void run_phase(uvm_phase phase);\n"
			"    string n = get_name();\n"
			"    string m = m_name;\n"
			"    get_n\n"
			"    uvm_in\n"
			"    phase.raise_o\n"
			"    phase.raise_objection();\n"
			"  endfunction\n"
			"endclass\n");
		const QString projectPath = QDir(root).filePath(QStringLiteral(".svedit-project"));
		write(projectPath, "-name uvm-demo\n-base .\n-workspace .\n-file tb.sv\n"
			"-uvm_home uvm-src\n-uvm\n");

		// UVM 索引后台构建是异步的；本用例立即验证跳转，走同步路径（关闭解析加速）。
		AppSettings testSettings;
		testSettings.fastProjectAnalysis = false;
		SettingsStore testStore(QDir(dir.path()).filePath(
			QStringLiteral("state/settings.json")));
		QString settingsError;
		QVERIFY2(testStore.save(testSettings, &settingsError), qPrintable(settingsError));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QAction *openUvm = nullptr;
		for (QAction *action : window.findChildren<QAction *>()) {
			if (action->text().contains(QStringLiteral("打开 UVM 源码")))
				openUvm = action;
		}
		QVERIFY(openUvm != nullptr);
		QVERIFY(openUvm->isEnabled());
		openUvm->trigger();
		QVERIFY(window.currentDocument() != nullptr);
		QVERIFY2(window.currentDocument()->filePath().startsWith(uvmHome),
			qPrintable(window.currentDocument()->filePath()));

		QVERIFY(window.openPath(tbPath));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);

		const QString text = editor->documentText();
		const auto caretFor = [&text](const QString &needle, int from) -> QPair<int, int> {
			const int index = text.indexOf(needle, from);
			if (index < 0)
				return {-1, -1};
			const int line = text.left(index).count(QLatin1Char('\n'));
			const int lineStart = text.lastIndexOf(QLatin1Char('\n'), index - 1) + 1;
			return {line, text.mid(lineStart, index - lineStart).toUtf8().size()};
		};

		// 子类方法体中调用父类方法：跳回 uvm_object::get_name。
		auto caret = caretFor(QStringLiteral("get_name"), 0);
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second);
		editor->setFocus();
		definition->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("uvm_object.svh"));
		QVERIFY(window.currentEditor() != nullptr);
		QCOMPARE(window.currentEditor()->currentLine(), 2);

		// 继承来的成员变量也跳到父类声明。
		QVERIFY(window.openPath(tbPath));
		editor = window.currentEditor();
		caret = caretFor(QStringLiteral("m_name"), 0);
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second);
		editor->setFocus();
		definition->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("uvm_object.svh"));
		QVERIFY(window.currentEditor() != nullptr);
		QCOMPARE(window.currentEditor()->currentLine(), 1);

		// extends 父类跳到父类定义。
		QVERIFY(window.openPath(tbPath));
		editor = window.currentEditor();
		caret = caretFor(QStringLiteral("uvm_test"), 0);
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second);
		editor->setFocus();
		definition->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("uvm_test.svh"));

		// 子类中补全继承来的 get_name。
		QVERIFY(window.openPath(tbPath));
		editor = window.currentEditor();
		caret = caretFor(QStringLiteral("get_n"), 0);
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second + 5);
		editor->setFocus();
		QAction *completion = window.findChild<QAction *>(QStringLiteral("actionCompletion"));
		QVERIFY(completion != nullptr);
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY2(editor->completionActive(), "UVM 父类方法应进入补全列表");
		QTest::keyClicks(editor, QStringLiteral("ame"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("get_name")),
			qPrintable(editor->documentText()));

		// 接收者类型推断：phase 来自 run_phase 参数，应只补全 uvm_phase 的方法。
		QVERIFY(window.openPath(tbPath));
		editor = window.currentEditor();
		caret = caretFor(QStringLiteral("raise_o"), 0);
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second + 7);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY(editor->completionActive());
		QTest::keyClicks(editor, QStringLiteral("bjection"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("raise_objection")),
			qPrintable(editor->documentText()));

		// phase.raise_objection 的 F3 应跳到 uvm_phase 声明。
		QVERIFY(window.openPath(tbPath));
		editor = window.currentEditor();
		caret = caretFor(QStringLiteral("raise_objection"), 0);
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second);
		editor->setFocus();
		definition->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("uvm_phase.svh"));

		// UVM 宏也来自 -uvm_home 的源码索引。
		QVERIFY(window.openPath(tbPath));
		editor = window.currentEditor();
		caret = caretFor(QStringLiteral("uvm_in"), 0);
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second + 6);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY(editor->completionActive());
		QTest::keyClicks(editor, QStringLiteral("fo"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("uvm_info")),
			qPrintable(editor->documentText()));
	}

	void hierarchyPathUsesInstanceNamesAndDots() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("project"));
		QVERIFY(QDir().mkpath(root));
		QFile top(QDir(root).filePath(QStringLiteral("top.sv")));
		QVERIFY(top.open(QIODevice::WriteOnly));
		top.write("module top; leaf u_leaf (); endmodule\n");
		top.close();
		QFile leaf(QDir(root).filePath(QStringLiteral("leaf.sv")));
		QVERIFY(leaf.open(QIODevice::WriteOnly));
		leaf.write("module leaf; endmodule\n");
		leaf.close();
		QFile projectFile(QDir(root).filePath(QStringLiteral(".svedit-project")));
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name demo\n-base .\n-workspace .\n-file top.sv\n-file leaf.sv\n-top top\n");
		projectFile.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral(".svedit-project")), &error),
			qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("leaf.sv"))));

		svedit::PathBar *pathBar = window.findChild<svedit::PathBar *>();
		QVERIFY(pathBar);
		QToolButton *modeButton = nullptr;
		for (QToolButton *button : pathBar->findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("路径"))
				modeButton = button;
		}
		QVERIFY(modeButton);
		modeButton->click();
		QCoreApplication::processEvents();
		QCOMPARE(pathBar->mode(), svedit::PathBar::Mode::Hierarchy);
		QCOMPARE(pathBar->copyText(), QStringLiteral("top.u_leaf"));

		QStringList buttonTexts;
		for (QToolButton *button : pathBar->findChildren<QToolButton *>())
			buttonTexts << button->text();
		QVERIFY2(buttonTexts.contains(QStringLiteral("top")), qPrintable(buttonTexts.join(',')));
		QVERIFY2(buttonTexts.contains(QStringLiteral("u_leaf")), qPrintable(buttonTexts.join(',')));
		QVERIFY2(!buttonTexts.contains(QStringLiteral("u_leaf : leaf")),
			qPrintable(buttonTexts.join(',')));
	}

	void hierarchyChooserAndInstanceAnchor() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("project"));
		QVERIFY(QDir().mkpath(root));
		QFile top(QDir(root).filePath(QStringLiteral("top.sv")));
		QVERIFY(top.open(QIODevice::WriteOnly));
		top.write("module top;\n  leaf u_a ();\n  leaf u_b ();\nendmodule\n");
		top.close();
		QFile leaf(QDir(root).filePath(QStringLiteral("leaf.sv")));
		QVERIFY(leaf.open(QIODevice::WriteOnly));
		leaf.write("module leaf; endmodule\n");
		leaf.close();
		QFile projectFile(QDir(root).filePath(QStringLiteral(".svedit-project")));
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name demo\n-base .\n-workspace .\n-file top.sv\n-file leaf.sv\n-top top\n");
		projectFile.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral(".svedit-project")), &error),
			qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("leaf.sv"))));

		svedit::PathBar *pathBar = window.findChild<svedit::PathBar *>();
		QVERIFY(pathBar);
		QToolButton *modeButton = nullptr;
		QToolButton *enterButton = nullptr;
		for (QToolButton *button : pathBar->findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("路径"))
				modeButton = button;
			if (button->text() == QStringLiteral("进入"))
				enterButton = button;
		}
		QVERIFY(modeButton);
		QVERIFY(enterButton);
		modeButton->click();
		QCoreApplication::processEvents();
		QCOMPARE(pathBar->copyText(), QStringLiteral("top.u_a")); // 默认明确取第一条
		QToolButton *choice = pathBar->findChild<QToolButton *>(QStringLiteral("hierarchyChoice"));
		QVERIFY(choice);
		QVERIFY(!choice->isHidden());
		QVERIFY2(choice->text().contains(QStringLiteral("2 处")), qPrintable(choice->text()));

		// 选择器切到第二条例化路径，复制文本与选中标记同步。
		QVERIFY(QMetaObject::invokeMethod(&window, "applyHierarchyChoice", Q_ARG(int, 1)));
		QCoreApplication::processEvents();
		QCOMPARE(pathBar->copyText(), QStringLiteral("top.u_b"));
		QVERIFY2(choice->toolTip().contains(QStringLiteral("2/2")), qPrintable(choice->toolTip()));
		QVERIFY(QMetaObject::invokeMethod(&window, "applyHierarchyChoice", Q_ARG(int, 0)));
		QCoreApplication::processEvents();
		QCOMPARE(pathBar->copyText(), QStringLiteral("top.u_a"));

		// 从 top.sv 的 u_b 例化行“进入”，路径必须锚定到 u_b，而不是第一条 u_a。
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("top.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->gotoLine(2);
		QCoreApplication::processEvents();
		QVERIFY(enterButton->isEnabled());
		enterButton->click();
		QCoreApplication::processEvents();
		QCOMPARE(pathBar->copyText(), QStringLiteral("top.u_b"));
		QVERIFY2(choice->toolTip().contains(QStringLiteral("2/2")), qPrintable(choice->toolTip()));
	}

	void hierarchyUpFallsBackToParentInstanceInFileMode() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("project"));
		QVERIFY(QDir().mkpath(root));
		QFile top(QDir(root).filePath(QStringLiteral("top.sv")));
		QVERIFY(top.open(QIODevice::WriteOnly));
		top.write("module top;\n  leaf u_leaf ();\nendmodule\n");
		top.close();
		QFile leaf(QDir(root).filePath(QStringLiteral("leaf.sv")));
		QVERIFY(leaf.open(QIODevice::WriteOnly));
		leaf.write("module leaf;\nendmodule\n");
		leaf.close();
		QFile projectFile(QDir(root).filePath(QStringLiteral(".svedit-project")));
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name demo\n-base .\n-workspace .\n-file top.sv\n-file leaf.sv\n-top top\n");
		projectFile.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral(".svedit-project")), &error),
			qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("leaf.sv"))));

		svedit::PathBar *pathBar = window.findChild<svedit::PathBar *>();
		QVERIFY(pathBar);
		// 路径栏停在「路径」模式：层次链不再由 updatePathBar 维护，
		// 右键「向上一级」在光标处没有信号时仍要按层次回退到父模块例化行。
		QCOMPARE(pathBar->mode(), svedit::PathBar::Mode::File);

		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QVERIFY(QMetaObject::invokeMethod(editor, "hierarchyUpRequested",
			Q_ARG(QString, QString()), Q_ARG(int, -1)));
		QTest::qWait(50);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("top.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		QCOMPARE(pathBar->mode(), svedit::PathBar::Mode::File);

		// 层次结构模式下同一动作落点一致（回退实现共用，顺带守住面包屑截断的悬垂引用）。
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("leaf.sv"))));
		QToolButton *modeButton = nullptr;
		for (QToolButton *button : pathBar->findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("路径"))
				modeButton = button;
		}
		QVERIFY(modeButton);
		modeButton->click();
		QCoreApplication::processEvents();
		QCOMPARE(pathBar->mode(), svedit::PathBar::Mode::Hierarchy);
		editor = window.currentEditor();
		QVERIFY(editor);
		QVERIFY(QMetaObject::invokeMethod(editor, "hierarchyUpRequested",
			Q_ARG(QString, QString()), Q_ARG(int, -1)));
		QTest::qWait(50);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("top.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
	}

	void sharedAnalysisTasksScanOnlyWhenPanelIsVisible() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		AppSettings settings;
		settings.sharedAnalysisCache = true;
		QString error;
		QVERIFY2(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json")))
			.save(settings, &error), qPrintable(error));

		const QString root = QDir(dir.path()).filePath(QStringLiteral("proj"));
		QVERIFY(QDir().mkpath(root));
		for (const QString &name : {QStringLiteral("a.sv"), QStringLiteral("b.sv")}) {
			QFile file(QDir(root).filePath(name));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QStringLiteral("// TODO: %1\nmodule %2; endmodule\n")
				.arg(name, name.left(1)).toUtf8());
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("-base .\n-file a.sv\n-file b.sv\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openProject(projectPath));
		auto *panel = window.findChild<svedit::TasksPanel *>();
		auto *dock = window.findChild<QDockWidget *>(QStringLiteral("tasksDock"));
		auto *tree = panel ? panel->findChild<QTreeWidget *>(QStringLiteral("taskTree"))
			: nullptr;
		QVERIFY(panel && dock && tree);
		QTest::qWait(400);
		QCOMPARE(tree->topLevelItemCount(), 0);

		QTabBar *dockTabs = nullptr;
		for (QTabBar *bar : window.findChildren<QTabBar *>(QString(), Qt::FindDirectChildrenOnly)) {
			for (int i = 0; i < bar->count(); ++i) {
				if (bar->tabText(i) == QStringLiteral("任务")) {
					dockTabs = bar;
					bar->setCurrentIndex(i);
					break;
				}
			}
			if (dockTabs)
				break;
		}
		QVERIFY(dockTabs);
		QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 2, 2000);
	}

	void sharedAnalysisCacheIsBoundedAndDirtyTextWins() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		AppSettings settings;
		settings.sharedAnalysisCache = true;
		QString error;
		QVERIFY2(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json")))
			.save(settings, &error), qPrintable(error));

		const QString root = QDir(dir.path()).filePath(QStringLiteral("proj"));
		QVERIFY(QDir().mkpath(root));
		QStringList files;
		QString projectText = QStringLiteral("-base .\n");
		for (int i = 0; i < 10; ++i) {
			const QString name = QStringLiteral("f%1.sv").arg(i);
			const QString path = QDir(root).filePath(name);
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QStringLiteral("module m%1; endmodule\n").arg(i).toUtf8());
			files.append(path);
			projectText += QStringLiteral("-file %1\n").arg(name);
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(projectText.toUtf8());
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openProject(projectPath));
		const auto setSharedAnalysis = [&window, stateDir](bool enabled) {
			QTimer::singleShot(0, [&window, enabled] {
				auto *dialog = qobject_cast<svedit::SettingsDialog *>(QApplication::activeModalWidget());
				if (!dialog)
					return;
				auto *option = dialog->findChild<QCheckBox *>(
					QStringLiteral("settingsSharedAnalysisCache"));
				if (!option)
					return;
				option->setChecked(enabled);
				QVERIFY(QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection));
			});
			QAction *settingsAction = nullptr;
			for (QAction *action : window.findChildren<QAction *>()) {
				if (action->text().startsWith(QStringLiteral("设置"))) {
					settingsAction = action;
					break;
				}
			}
			QVERIFY(settingsAction);
			settingsAction->trigger();
			QCOMPARE(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json")))
				.load().sharedAnalysisCache, enabled);
		};
		for (const QString &path : files)
			QVERIFY(window.openPath(path));
		window.traceUnits(files.first());
		QVERIFY(window.analysisCacheSize() > 0);
		QVERIFY(window.analysisCacheSize() <= 9);

		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setDocumentText(QStringLiteral("module dirty_current; endmodule\n"));
		window.currentDocument()->setDirty(true);
		const auto units = window.traceUnits(window.currentDocument()->filePath());
		bool foundDirty = false;
		for (const auto &traceUnit : units) {
			if (traceUnit.unit.name == QStringLiteral("dirty_current"))
				foundDirty = true;
		}
		QVERIFY(foundDirty);
		QVERIFY(window.analysisCacheSize() <= 9);

		setSharedAnalysis(false);
		editor->setDocumentText(QStringLiteral(
			"module saved_current; endmodule\nmodule saved_extra; endmodule\n"));
		window.currentDocument()->setDirty(true);
		QVERIFY(QMetaObject::invokeMethod(&window, "saveFile", Qt::DirectConnection));
		QVERIFY(!window.currentDocument()->isDirty());
		setSharedAnalysis(true);
		const auto afterSave = window.traceUnits(window.currentDocument()->filePath());
		bool foundSaved = false;
		for (const auto &traceUnit : afterSave) {
			if (traceUnit.unit.name == QStringLiteral("saved_current"))
				foundSaved = true;
		}
		QVERIFY(foundSaved);

		QFile file(window.currentDocument()->filePath());
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(QStringLiteral(
			"module reloaded_current; endmodule\nmodule reloaded_extra; endmodule\n").toUtf8());
		file.close();
		QString command = QStringLiteral("e!");
		QVERIFY(QMetaObject::invokeMethod(&window, "handleGvimFileCommand",
			Qt::DirectConnection, QGenericArgument("EditorView*", &editor),
			QGenericArgument("QString", &command)));
		const auto afterReload = window.traceUnits(window.currentDocument()->filePath());
		bool foundReloaded = false;
		for (const auto &traceUnit : afterReload) {
			if (traceUnit.unit.name == QStringLiteral("reloaded_current"))
				foundReloaded = true;
		}
		QVERIFY(foundReloaded);

		QAction *closeTab = window.findChild<QAction *>(QStringLiteral("actionCloseTab"));
		QVERIFY(closeTab);
		closeTab->trigger();
		const auto afterClose = window.traceUnits(window.currentDocument()->filePath());
		int reloadedCount = 0;
		for (const auto &traceUnit : afterClose) {
			if (traceUnit.unit.name == QStringLiteral("reloaded_current"))
				++reloadedCount;
		}
		QCOMPARE(reloadedCount, 1);
	}

	void tasksPanelTracksCurrentFile() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("tasks.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("module top;\n"
			"// FIXME: high issue\n"
			"// TODO: medium issue\n"
			"// INFO: note\n"
			"endmodule\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(path));
		svedit::TasksPanel *panel = window.findChild<svedit::TasksPanel *>();
		QVERIFY(panel);
		QTreeWidget *tree = panel->findChild<QTreeWidget *>(QStringLiteral("taskTree"));
		QVERIFY(tree);
		QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 3, 2000);
		QCOMPARE(tree->topLevelItem(0)->text(1), QStringLiteral("FIXME"));
		QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("!"));

		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setDocumentText(editor->documentText() + QStringLiteral("// MARK: marker\n"));
		QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 4, 2500);
	}

	void tasksPanelKeepsOpenFileOutsideProjectFileList() {
		// 2026-11-20 用户截图：第 48 行的 `//TODO : codec_a…` 在“项目”范围的任务面板里丢失。
		// 项目清单只列 listed.sv；当前打开的 outside.sv 不在清单里，也必须被扫描。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("proj"));
		QVERIFY(QDir().mkpath(root));
		const QString listed = QDir(root).filePath(QStringLiteral("listed.sv"));
		{
			QFile file(listed);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("// TODO: listed task\nmodule listed; endmodule\n");
		}
		const QString outside = QDir(root).filePath(QStringLiteral("outside.sv"));
		{
			QFile file(outside);
			QVERIFY(file.open(QIODevice::WriteOnly));
			QString body = QStringLiteral("module outside;\n");
			for (int i = 0; i < 46; ++i)
				body += QStringLiteral("  logic [7:0] sig_%1;\n").arg(i);
			body += QStringLiteral("  //TODO : codec_a需要64bit来比较c80\n");
			body += QStringLiteral("endmodule\n");
			file.write(body.toUtf8());
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("-base .\n-file listed.sv\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openProject(projectPath));
		QVERIFY(window.openPath(outside));
		auto *panel = window.findChild<svedit::TasksPanel *>();
		QVERIFY(panel);
		auto *tree = panel->findChild<QTreeWidget *>(QStringLiteral("taskTree"));
		QVERIFY(tree);
		QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItemCount() >= 1, 2500);
		QVERIFY(panel->projectScope());
		bool found = false;
		for (int i = 0; i < tree->topLevelItemCount(); ++i) {
			if (tree->topLevelItem(i)->text(3).startsWith(QStringLiteral("codec_a")))
				found = true;
		}
		QVERIFY2(found, "项目范围必须包含当前打开文件的 TODO（即使不在项目文件清单里）");
	}

	void tasksPanelScansIncludeChainFiles() {
		// 工程编译清单只有 top.sv；checkpoints.svh 通过 `include 进入工程，
		// 与“模块层次”的口径一致，即使没打开也要扫到它的 TODO。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("proj"));
		QVERIFY(QDir().mkpath(QDir(root).filePath(QStringLiteral("checkpoints"))));
		{
			QFile file(QDir(root).filePath(QStringLiteral("top.sv")));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("`include \"checkpoints/leaf.svh\"\n"
				"module top; endmodule\n");
		}
		{
			QFile file(QDir(root).filePath(QStringLiteral("checkpoints/leaf.svh")));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("//TODO : codec_a需要64bit来比较c80\n");
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("-base .\n-file top.sv\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openProject(projectPath));
		auto *panel = window.findChild<svedit::TasksPanel *>();
		QVERIFY(panel);
		auto *tree = panel->findChild<QTreeWidget *>(QStringLiteral("taskTree"));
		QVERIFY(tree);
		QVERIFY(panel->projectScope());
		QTRY_VERIFY_WITH_TIMEOUT(([&] {
			for (int i = 0; i < tree->topLevelItemCount(); ++i) {
				if (tree->topLevelItem(i)->text(3).startsWith(QStringLiteral("codec_a")))
					return true;
			}
			return false;
		})(), 3000);
	}

	void realProjectTasksIncludeCheckpoint() {
		// 本机真实工程回归：私有工程路径与命中项不进仓库，按需在环境变量里给出。
		const QString projectPath = qEnvironmentVariable("SVEDIT_REAL_TASKS_PROJECT");
		const QString expectedHit = qEnvironmentVariable("SVEDIT_REAL_TASKS_HIT");
		if (projectPath.isEmpty() || expectedHit.isEmpty() || !QFile::exists(projectPath))
			QSKIP("未设置 SVEDIT_REAL_TASKS_PROJECT / SVEDIT_REAL_TASKS_HIT，跳过");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		auto *panel = window.findChild<svedit::TasksPanel *>();
		QVERIFY(panel);
		auto *tree = panel->findChild<QTreeWidget *>(QStringLiteral("taskTree"));
		QVERIFY(tree);
		QVERIFY(panel->projectScope());
		QTRY_VERIFY_WITH_TIMEOUT(([&] {
			for (int i = 0; i < tree->topLevelItemCount(); ++i) {
				const QTreeWidgetItem *item = tree->topLevelItem(i);
				if (item->text(2) == expectedHit
					&& item->text(3) == QStringLiteral("test"))
					return true;
			}
			return false;
		})(), 5000);
	}

	void terminalTabsModePreferenceReachesPanel() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString path = makeSample(dir.path(), QStringLiteral("top.sv"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(30);
		QVERIFY(window.openPath(path));
		auto *action = window.findChild<QAction *>(QStringLiteral("actionOpenTerminal"));
		QVERIFY(action);
		action->trigger();
		auto *panel = window.findChild<svedit::TerminalPanel *>();
		QVERIFY(panel);
		QTRY_VERIFY(panel->sessionCount() >= 1);
		QCOMPARE(panel->tabsMode(), QStringLiteral("dropdown"));

		// 输出坞设置切换后必须立即作用到当前终端面板，并写入设置。
		auto *gear = panel->findChild<QToolButton *>(
			QStringLiteral("terminalSettingsButton"));
		QVERIFY(gear);
		gear->click();
		QComboBox *combo = nullptr;
		QTRY_VERIFY((combo = window.findChild<QComboBox *>(
			QStringLiteral("logTerminalTabsMode"))) != nullptr);
		combo->setCurrentIndex(combo->findData(QStringLiteral("capsules")));
		QTRY_COMPARE(panel->tabsMode(), QStringLiteral("capsules"));
		QFile settings(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settings.open(QIODevice::ReadOnly));
		const QString text = QString::fromUtf8(settings.readAll());
		QVERIFY2(text.contains(QStringLiteral("\"terminalTabsMode\": \"capsules\"")),
			qPrintable(text));
		panel->stopShell();
	}

	void appliesUiPointSizeFromSettings() {
		const QFont original = QApplication::font();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		QVERIFY(QDir().mkpath(stateDir));
		const QString settingsPath = QDir(stateDir).filePath(QStringLiteral("settings.json"));
		auto writeSettings = [&settingsPath](int uiPointSize) {
			QFile file(settingsPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QStringLiteral("{\"uiPointSize\":%1}\n").arg(uiPointSize).toUtf8());
			file.close();
		};

		writeSettings(16);
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QCOMPARE(QApplication::font().pointSize(), 16);
		}
		QApplication::setFont(original);

		writeSettings(0);
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QCOMPARE(QApplication::font().pointSize(), original.pointSize());
		}
		QApplication::setFont(original);
	}

	void searchPanelCountsAndSearchesOpenDocuments() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString a = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString b = QDir(dir.path()).filePath(QStringLiteral("b.sv"));
		{
			QFile fa(a);
			QVERIFY(fa.open(QIODevice::WriteOnly));
			fa.write("alpha\n");
			QFile fb(b);
			QVERIFY(fb.open(QIODevice::WriteOnly));
			fb.write("alpha alpha\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(a));
		QVERIFY(window.openPath(b));

		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		svedit::SearchOptions options;
		options.pattern = QStringLiteral("alpha");
		panel->setOptions(options);
		auto button = [panel](const QString &text) -> QPushButton * {
			for (QPushButton *candidate : panel->findChildren<QPushButton *>())
				if (candidate->text() == text)
					return candidate;
			return nullptr;
		};
		QPushButton *countButton = button(QStringLiteral("计数"));
		QPushButton *allButton = panel->findChild<QPushButton *>(
			QStringLiteral("searchFindAllButton"));
		auto *openDocs = panel->findChild<QRadioButton *>(
			QStringLiteral("searchScopeOpenDocuments"));
		QVERIFY(countButton != nullptr);
		QVERIFY(allButton != nullptr);
		QVERIFY(openDocs != nullptr);

		QTest::mouseClick(countButton, Qt::LeftButton);
		QVERIFY2(panel->statusText().contains(QStringLiteral("命中 2 处")),
			qPrintable(panel->statusText()));

		QTreeWidget *results = panel->findChild<QTreeWidget *>();
		QVERIFY(results != nullptr);
		QTest::mouseClick(allButton, Qt::LeftButton);
		QCOMPARE(results->topLevelItemCount(), 2);
		openDocs->setChecked(true);
		QTest::mouseClick(allButton, Qt::LeftButton);
		QCOMPARE(results->topLevelItemCount(), 3);
		QTest::mouseClick(countButton, Qt::LeftButton);
		QVERIFY2(panel->statusText().contains(QStringLiteral("打开文档命中 3 处（2 个文件）")),
			qPrintable(panel->statusText()));
	}

	void findPrefillsSelectionAndF5SearchesIt() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("sel.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("alpha beta alpha gamma alpha\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);

		QAction *findAction = nullptr;
		QAction *findNextAction = nullptr;
		for (QAction *action : window.findChildren<QAction *>()) {
			if (action->shortcut() == QKeySequence(QKeySequence::Find))
				findAction = action;
			if (action->shortcut() == QKeySequence(QStringLiteral("F5")))
				findNextAction = action;
		}
		QVERIFY(findAction != nullptr);
		QVERIFY(findNextAction != nullptr);

		editor->selectRange(0, 0, 5);
		QCOMPARE(editor->selectedText(), QStringLiteral("alpha"));
		findAction->trigger();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		QCOMPARE(panel->searchText(), QStringLiteral("alpha"));

		editor->setFocus();
		findNextAction->trigger();
		int start = 0;
		int end = 0;
		editor->selectionByteRange(&start, &end);
		QCOMPARE(editor->selectedText(), QStringLiteral("alpha"));
		QVERIFY2(start > 5, qPrintable(QStringLiteral("F5 仍停在第一个命中: start=%1").arg(start)));
	}

	void defaultShortcutKeysAreF5AndCtrlShiftSpace() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);

		bool pinyin = false;
		bool findNext = false;
		bool findPrev = false;
		for (QAction *action : window.findChildren<QAction *>()) {
			const QKeySequence shortcut = action->shortcut();
			if (action->isCheckable() && shortcut == QKeySequence(QStringLiteral("Ctrl+Shift+Space")))
				pinyin = true;
			if (shortcut == QKeySequence(QStringLiteral("F5")))
				findNext = true;
			if (shortcut == QKeySequence(QStringLiteral("Shift+F5")))
				findPrev = true;
		}
		QVERIFY2(pinyin, "内置拼音开关应默认绑定 Ctrl+Shift+Space");
		QVERIFY2(findNext, "查找下一个应默认绑定 F5");
		QVERIFY2(findPrev, "查找上一个应默认绑定 Shift+F5");

		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QAction *completion = window.findChild<QAction *>(QStringLiteral("actionCompletion"));
		QAction *traceDriver = window.findChild<QAction *>(QStringLiteral("actionTraceDriver"));
		QAction *traceLoad = window.findChild<QAction *>(QStringLiteral("actionTraceLoad"));
		QAction *back = window.findChild<QAction *>(QStringLiteral("actionHistoryBack"));
		QAction *forward = window.findChild<QAction *>(QStringLiteral("actionHistoryForward"));
		QVERIFY(definition && definition->shortcut() == QKeySequence(QStringLiteral("F3")));
		QVERIFY(completion && completion->shortcut() == QKeySequence(QStringLiteral("Ctrl+Space")));
		QVERIFY(traceDriver && traceDriver->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+D")));
		QVERIFY(traceLoad && traceLoad->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+L")));
		QVERIFY(back && back->shortcut() == QKeySequence(QStringLiteral("Alt+Left")));
		QVERIFY(forward && forward->shortcut() == QKeySequence(QStringLiteral("Alt+Right")));

		// 工具栏必须带上两处历史点按钮与驱动/负载按钮。
		QToolBar *toolBar = window.mainToolBar();
		QVERIFY(toolBar != nullptr);
		QVERIFY(toolBar->actions().contains(back));
		QVERIFY(toolBar->actions().contains(forward));
		QVERIFY(toolBar->actions().contains(traceDriver));
		QVERIFY(toolBar->actions().contains(traceLoad));
	}

	void completionActionReplacesPrefix() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("completion.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m;\n  b\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(1, 3);
		editor->setFocus();

		QAction *completion = window.findChild<QAction *>(QStringLiteral("actionCompletion"));
		QVERIFY(completion != nullptr);
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY2(editor->completionActive(), "Ctrl+Space 应弹出补全列表");
		QTest::keyClicks(editor, QStringLiteral("eg"));
		QVERIFY2(editor->completionActive(), "继续输入应在前缀内过滤而不是关闭补全");
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY(!editor->completionActive());
		QVERIFY2(editor->documentText().contains(QStringLiteral("  begin")),
			qPrintable(editor->documentText()));
	}

	void userSnippetAndTemplateEnterCompletion() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString state = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", state.toLocal8Bit());
		const QString templates = QDir(state).filePath(QStringLiteral("templates"));
		QVERIFY(QDir().mkpath(templates));
		{
			QFile snippet(QDir(templates).filePath(QStringLiteral("zz_case.snippet")));
			QVERIFY(snippet.open(QIODevice::WriteOnly));
			snippet.write("case (${expr})\n>${body}\nendcase\n");
		}
		{
			QFile tmpl(QDir(templates).filePath(QStringLiteral("zz_tpl.tmpl")));
			QVERIFY(tmpl.open(QIODevice::WriteOnly));
			tmpl.write("// user template\n");
		}

		const QString snippetSample = QDir(dir.path()).filePath(QStringLiteral("snippet.sv"));
		{
			QFile file(snippetSample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m;\n  zz_c\nendmodule\n");
		}
		const QString templateSample = QDir(dir.path()).filePath(QStringLiteral("template.sv"));
		{
			QFile file(templateSample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m;\n  zz_t\nendmodule\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(snippetSample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(1, 6);
		editor->setFocus();
		QAction *completion = window.findChild<QAction *>(QStringLiteral("actionCompletion"));
		QVERIFY(completion != nullptr);
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY(editor->completionActive());
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("case (expr)")),
			qPrintable(editor->documentText()));
		QVERIFY(editor->documentText().contains(QStringLiteral("endcase")));
		QVERIFY(!editor->documentText().contains(QStringLiteral("zz_c")));

		QVERIFY(window.openPath(templateSample));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(1, 6);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY(editor->completionActive());
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("// user template")),
			qPrintable(editor->documentText()));
		QVERIFY(!editor->documentText().contains(QStringLiteral("zz_t")));
	}

	void templateWatcherReloadsChangedDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString state = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", state.toLocal8Bit());
		const QString templates = QDir(state).filePath(QStringLiteral("templates"));
		QVERIFY(QDir().mkpath(templates));
		svedit::hdl::reloadUserTemplates(templates);
		QCOMPARE(svedit::hdl::userSnippets().size(), 0);

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QFile file(QDir(templates).filePath(QStringLiteral("zz_watch.snippet")));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("// watched\n");
		file.close();
		QTRY_VERIFY_WITH_TIMEOUT(svedit::hdl::userSnippets().size() == 1, 3000);
		QCOMPARE(svedit::hdl::userSnippets().first().trigger, QStringLiteral("zz_watch"));
		svedit::hdl::reloadUserTemplates(QStringLiteral("/nonexistent-svedit-templates"));
	}

	void builtinReceiverCompletionUsesDeclaredType() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("receiver.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m;\n"
				"  string text;\n"
				"  int values[4];\n"
				"  initial begin\n"
				"    text.\n"
				"    values.\n"
				"  end\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *completion = window.findChild<QAction *>(QStringLiteral("actionCompletion"));
		QVERIFY(completion != nullptr);

		// string 变量只列字符串方法。
		editor->setCaretPosition(4, 9);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY2(editor->completionActive(), "string 变量后应弹出字符串方法");
		QTest::keyClicks(editor, QStringLiteral("sub"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("text.substr")),
			qPrintable(editor->documentText()));

		// 定长数组列数组方法。
		editor->setCaretPosition(5, 11);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY2(editor->completionActive(), "数组变量后应弹出数组方法");
		QTest::keyClicks(editor, QStringLiteral("so"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("values.sort")),
			qPrintable(editor->documentText()));
	}

	void interfaceMemberCompletionFollowsMacroType() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("iface"));
		QVERIFY(QDir().mkpath(root));
		auto write = [&root](const QString &name, const QByteArray &text) {
			QFile file(QDir(root).filePath(name));
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			return true;
		};
		QVERIFY(write(QStringLiteral("defs.v"),
			"`define MY_IF my_if\n"));
		QVERIFY(write(QStringLiteral("my_if.sv"),
			"interface my_if(input logic clk);\n"
			"  logic sig_alpha;\n"
			"  logic [7:0] sig_beta;\n"
			"endinterface\n"));
		QVERIFY(write(QStringLiteral("use.sv"),
			"class drv;\n"
			"  protected virtual `MY_IF dut_if;\n"
			"  task run();\n"
			"    dut_if.\n"
			"    dut_if.\n"
			"    dut_if.\n"
			"  endtask\n"
			"endclass\n"));
		QVERIFY(write(QStringLiteral("iface.svedit-project"),
			"-name iface\n-base .\n-workspace .\n-file defs.v\n-file my_if.sv\n-file use.sv\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("iface.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("use.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *completion = window.findChild<QAction *>(QStringLiteral("actionCompletion"));
		QVERIFY(completion != nullptr);

		// 类成员类型是宏：`MY_IF -> my_if，补全应列出接口端口与体内信号。
		editor->setCaretPosition(3, 11);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY2(editor->completionActive(), "接口句柄后应弹出接口成员");
		QTest::keyClicks(editor, QStringLiteral("sig_alpha"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("dut_if.sig_alpha")),
			qPrintable(editor->documentText()));

		editor->setCaretPosition(4, 11);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY2(editor->completionActive(), "接口体内信号应可再次补全");
		QTest::keyClicks(editor, QStringLiteral("sig_beta"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("dut_if.sig_beta")),
			qPrintable(editor->documentText()));

		editor->setCaretPosition(5, 11);
		editor->setFocus();
		if (editor->gvimEnabled() && editor->gvimMode() == EditorView::GvimMode::Normal)
			QTest::keyClick(editor, Qt::Key_I);
		completion->trigger();
		QVERIFY2(editor->completionActive(), "接口端口应进入候选");
		QTest::keyClicks(editor, QStringLiteral("clk"));
		QTest::keyClick(editor, Qt::Key_Return);
		QVERIFY2(editor->documentText().contains(QStringLiteral("dut_if.clk")),
			qPrintable(editor->documentText()));
	}

	void emacsAutoInheritsProjectEnvironment() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("emacsenv"));
		QVERIFY(QDir().mkpath(root));
		const QString probe = QDir(root).filePath(QStringLiteral("probe.txt"));
		const QString script = QDir(root).filePath(QStringLiteral("fake-emacs.sh"));
		{
			QFile file(script);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QStringLiteral(
				"#!/bin/sh\ncp \"$SVEAUTO_IN\" \"$SVEAUTO_OUT\"\n"
				"printf '%s' \"$PROJ_ROOT\" > $PROBE_OUT_FROM_PROJECT\n").toUtf8());
		}
		QVERIFY(QFile::setPermissions(script,
			QFile::permissions(script) | QFileDevice::ExeOwner));
		{
			QFile file(QDir(root).filePath(QStringLiteral("use.sv")));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m;\nendmodule\n");
		}
		{
			QFile file(QDir(root).filePath(QStringLiteral("p.svedit-project")));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QStringLiteral("-name emacsenv\n-base .\n-workspace .\n"
				"-env PROJ_ROOT=%1\n-env PROBE_OUT_FROM_PROJECT=%2\n-file use.sv\n")
				.arg(root, probe).toUtf8());
		}
		const QByteArray oldEmacs = qgetenv("SVEDIT_EMACS");
		qputenv("SVEDIT_EMACS", script.toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(
			QStringLiteral("p.svedit-project")), &error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("use.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->expandVerilogAutoWithEmacs();
		QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(probe), 5000);
		QFile probeFile(probe);
		QVERIFY(probeFile.open(QIODevice::ReadOnly));
		QCOMPARE(QString::fromUtf8(probeFile.readAll()), QDir(root).absolutePath());
		if (oldEmacs.isEmpty())
			qunsetenv("SVEDIT_EMACS");
		else
			qputenv("SVEDIT_EMACS", oldEmacs);
	}

	void definitionOnInterfaceInstanceMemberOpensInterface() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("iface_inst"));
		QVERIFY(QDir().mkpath(root));
		auto write = [&root](const QString &name, const QByteArray &text) {
			QFile file(QDir(root).filePath(name));
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			return true;
		};
		QVERIFY(write(QStringLiteral("bus_top_if.sv"),
			"interface bus_top_if;\n"
			"  bit [1:0] BUS_R0Type;\n"
			"endinterface\n"));
		QVERIFY(write(QStringLiteral("use.sv"),
			"module top;\n"
			"  bus_top_if bus_top_if();\n"
			"  initial begin\n"
			"    x = bus_top_if.BUS_R0Type;\n"
			"  end\n"
			"endmodule\n"));
		QVERIFY(write(QStringLiteral("iface_inst.svedit-project"),
			"-name iface_inst\n-base .\n-workspace .\n"
			"-file bus_top_if.sv\n-file use.sv\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(
			QStringLiteral("iface_inst.svedit-project")), &error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("use.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *definition = window.findChild<QAction *>(
			QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);
		// 第 4 行 bus_top_if.BUS_R0Type 的成员名。
		editor->setCaretPosition(3, 26);
		editor->setFocus();
		definition->trigger();
		QTest::qWait(30);
		QVERIFY(window.currentDocument() != nullptr);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("bus_top_if.sv"),
			qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("BUS_R0Type"));
	}

	void panelFontSizeIsAppliedSeparatelyFromUi() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		QFile settingsFile(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settingsFile.open(QIODevice::WriteOnly));
		settingsFile.write("{\"version\":1,\"fontFamily\":\"Ubuntu Mono\","
			"\"uiPointSize\":13,\"panelPointSize\":17}");
		settingsFile.close();
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		QCOMPARE(QApplication::font().pointSizeF(), 13.0);
		QVERIFY(QApplication::font().families().contains(QStringLiteral("Ubuntu Mono")));
		QVERIFY(QApplication::font().families().contains(
			svedit::BundledFont::install().chosenFamily));
		// Qt5 下菜单/工具栏/状态栏不会随 QApplication::setFont 自动换族；
		// 这里必须显式覆盖，否则界面中文会显示成方框。
		QMenu lateMenu(&window);
		QComboBox lateCombo(&window);
		lateCombo.addItem(QStringLiteral("左键 + 右键"));
		QCOMPARE(lateMenu.font().pointSizeF(), 13.0);
		QCOMPARE(lateCombo.font().pointSizeF(), 13.0);
		QCOMPARE(lateCombo.view()->font().pointSizeF(), 13.0);
		const QFont menuFont = window.menuBar()->font();
		QCOMPARE(menuFont.pointSizeF(), 13.0);
		QVERIFY(menuFont.families().contains(QStringLiteral("Ubuntu Mono")));
		QVERIFY(menuFont.families().contains(
			svedit::BundledFont::install().chosenFamily));
		QVERIFY(window.mainToolBar()->font().families().contains(
			svedit::BundledFont::install().chosenFamily));
		QVERIFY(window.statusBar()->font().families().contains(
			svedit::BundledFont::install().chosenFamily));
		QVERIFY(window.fileTreePanel() != nullptr);
		QCOMPARE(window.fileTreePanel()->font().pointSizeF(), 17.0);
		QVERIFY(window.fileTreePanel()->font().families().contains(
			QStringLiteral("Ubuntu Mono")));
		QVERIFY(window.fileTreePanel()->font().families().contains(
			svedit::BundledFont::install().chosenFamily));
	}

	void outlinePortJumpsToDirectionAndSignalCycles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("nav.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(
			"module demo (\n"
			"  input logic a,\n"
			"  b,\n"
			"  output logic y\n"
			");\n"
			"  logic data;\n"
			"  logic q;\n"
			"  assign data = a;\n"
			"  always_comb begin\n"
			"    data = q;\n"
			"  end\n"
			"  assign y = data;\n"
			"endmodule\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(path));
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline);
		QTRY_VERIFY_WITH_TIMEOUT(outline->treeWidget()->topLevelItemCount() > 0, 1500);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);

		QTreeWidgetItem *portB = findOutlineItem(outline->treeWidget(), QStringLiteral("b : input"));
		QVERIFY2(portB != nullptr, "未找到端口 b");
		QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
			Q_ARG(QTreeWidgetItem *, portB), Q_ARG(int, 0));
		QCOMPARE(editor->currentLine(), 1); // input 关键字所在行，而不是 module 头

		QTreeWidgetItem *signalData = findOutlineItem(outline->treeWidget(), QStringLiteral("data"));
		QVERIFY2(signalData != nullptr, "未找到信号 data");
		QVector<int> expectedLines{5, 7, 9, 11, 5};
		for (int expected : expectedLines) {
			QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
				Q_ARG(QTreeWidgetItem *, signalData), Q_ARG(int, 0));
			QCOMPARE(editor->currentLine(), expected);
		}

		QTest::keyClick(&window, Qt::Key_Escape);
		QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
			Q_ARG(QTreeWidgetItem *, signalData), Q_ARG(int, 0));
		QCOMPARE(editor->currentLine(), 5); // ESC 后从定义重新开始
	}

	void outlinePortsAndParametersUseTheCycleMode() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("cycle.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(
			"module demo #(\n"
			"  parameter int LIMIT = 4\n"
			") (\n"
			"  input logic clk,\n"
			"  output logic [LIMIT-1:0] y\n"
			");\n"
			"  logic [LIMIT-1:0] tmp;\n"
			"  logic [LIMIT-1:0] out;\n"
			"  assign y = tmp;\n"
			"  assign out = y;\n"
			"endmodule\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(path));
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline);
		QTRY_VERIFY_WITH_TIMEOUT(outline->treeWidget()->topLevelItemCount() > 0, 1500);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);

		QTreeWidgetItem *portY = findOutlineItem(outline->treeWidget(), QStringLiteral("y : output"));
		QVERIFY(portY);
		QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
			Q_ARG(QTreeWidgetItem *, portY), Q_ARG(int, 0));
		QCOMPARE(editor->currentLine(), 4); // output 方向声明
		QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
			Q_ARG(QTreeWidgetItem *, portY), Q_ARG(int, 0));
		QCOMPARE(editor->currentLine(), 8); // 赋值
		QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
			Q_ARG(QTreeWidgetItem *, portY), Q_ARG(int, 0));
		QCOMPARE(editor->currentLine(), 9); // 使用

		QTest::keyClick(&window, Qt::Key_Escape);
		QTreeWidgetItem *paramLimit = findOutlineItem(outline->treeWidget(), QStringLiteral("LIMIT"));
		QVERIFY(paramLimit);
		QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
			Q_ARG(QTreeWidgetItem *, paramLimit), Q_ARG(int, 0));
		QCOMPARE(editor->currentLine(), 1); // 参数声明
		QMetaObject::invokeMethod(outline->treeWidget(), "itemClicked", Qt::DirectConnection,
			Q_ARG(QTreeWidgetItem *, paramLimit), Q_ARG(int, 0));
		QCOMPARE(editor->currentLine(), 4); // 端口位宽使用
	}

	void tabTransferSplitsIntoSecondGroup() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		for (const QString &name : {QStringLiteral("one.sv"), QStringLiteral("two.sv"),
			QStringLiteral("three.sv")}) {
			QFile file(QDir(dir.path()).filePath(name));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m; endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(QDir(dir.path()).filePath(QStringLiteral("one.sv"))));
		QVERIFY(window.openPath(QDir(dir.path()).filePath(QStringLiteral("two.sv"))));
		QVERIFY(window.openPath(QDir(dir.path()).filePath(QStringLiteral("three.sv"))));
		QCOMPARE(window.editorGroupCount(), 1);
		QTabWidget *tabs = window.primaryTabWidget();
		QVERIFY(tabs);
		auto *bar = qobject_cast<svedit::EditorTabBar *>(tabs->tabBar());
		QVERIFY(bar);
		QVERIFY(QMetaObject::invokeMethod(bar, "transferRequested", Qt::DirectConnection,
			Q_ARG(QTabBar *, bar), Q_ARG(int, 0),
			Q_ARG(QTabBar *, bar), Q_ARG(int, 0), Q_ARG(int, Qt::RightEdge)));
		QCOMPARE(window.editorGroupCount(), 2);
		QCOMPARE(window.tabCount(), 3);
		QVERIFY(window.currentEditor() != nullptr);

		// 第二次分栏改为上下方向：仍用主栏的同一个标签栏，拖到底边。
		QVERIFY(QMetaObject::invokeMethod(bar, "transferRequested", Qt::DirectConnection,
			Q_ARG(QTabBar *, bar), Q_ARG(int, 0),
			Q_ARG(QTabBar *, bar), Q_ARG(int, 0), Q_ARG(int, Qt::BottomEdge)));
		QCOMPARE(window.editorGroupCount(), 2);
		QSplitter *splitter = window.findChild<QSplitter *>(QStringLiteral("editorSplit"));
		QVERIFY(splitter);
		QCOMPARE(splitter->orientation(), Qt::Vertical);

		QAction *save = window.findChild<QAction *>(QStringLiteral("actionSave"));
		QAction *undo = window.findChild<QAction *>(QStringLiteral("actionUndo"));
		QAction *redo = window.findChild<QAction *>(QStringLiteral("actionRedo"));
		QVERIFY(save && undo && redo);
		QVERIFY(window.mainToolBar()->actions().contains(save));
		QVERIFY(window.mainToolBar()->actions().contains(undo));
		QVERIFY(window.mainToolBar()->actions().contains(redo));
		QCOMPARE(window.findChild<QAction *>(QStringLiteral("actionTraceDriver"))->iconText(),
			QStringLiteral("驱动"));
		QCOMPARE(window.findChild<QAction *>(QStringLiteral("actionTraceLoad"))->iconText(),
			QStringLiteral("负载"));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setCaretPosition(0, 0);
		editor->insertCommittedText(QStringLiteral("// edit"));
		QTRY_VERIFY(undo->isEnabled());
		undo->trigger();
		QTRY_VERIFY(redo->isEnabled());
	}

	void tabOverflowKeepsNaturalWidthsAndOpensSearchableList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		QStringList files;
		for (int i = 0; i < 8; ++i) {
			const QString name = QStringLiteral("tab_%1_very_long_file_name.sv")
				.arg(i, 2, 10, QLatin1Char('0'));
			const QString path = QDir(dir.path()).filePath(name);
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m; endmodule\n");
			files.append(path);
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1534, 600);
		window.show();
		for (const QString &path : files)
			QVERIFY(window.openPath(path));
		QTest::qWait(50);

		QTabWidget *tabs = window.primaryTabWidget();
		QVERIFY(tabs);
		auto *bar = qobject_cast<svedit::EditorTabBar *>(tabs->tabBar());
		QVERIFY(bar);
		auto *overflow = bar->findChild<QToolButton *>(QStringLiteral("editorTabOverflowButton"));
		QVERIFY(overflow);
		QTRY_VERIFY(overflow->isVisible());
		int hidden = 0;
		int visibleCount = 0;
		int visibleWidth = 0;
		for (int i = 0; i < bar->count(); ++i) {
			if (bar->isTabVisible(i)) {
				++visibleCount;
				visibleWidth += bar->tabRect(i).width();
				QVERIFY2(bar->tabRect(i).width() >= bar->naturalTabSizeHint(i).width() - 1,
					qPrintable(QStringLiteral("标签 %1 被压缩：%2 < %3")
						.arg(i).arg(bar->tabRect(i).width())
						.arg(bar->naturalTabSizeHint(i).width())));
			} else {
				++hidden;
			}
		}
		QVERIFY2(visibleCount >= 4,
			qPrintable(QStringLiteral("栏宽 %1 应至少容纳四个自然宽度标签，实际 %2 个；首标签自然宽 %3，可见标签总宽 %4")
				.arg(bar->width()).arg(visibleCount)
				.arg(bar->naturalTabSizeHint(0).width()).arg(visibleWidth)));
		QVERIFY(hidden > 0);
		QCOMPARE(overflow->text(), QStringLiteral("»%1").arg(hidden));
		QVERIFY(visibleWidth <= bar->width());

		QTest::mouseClick(overflow, Qt::LeftButton);
		auto *popup = qobject_cast<QWidget *>(QApplication::activePopupWidget());
		QVERIFY(popup);
		auto *search = popup->findChild<QLineEdit *>(QStringLiteral("editorTabOverflowSearch"));
		auto *list = popup->findChild<QListWidget *>(QStringLiteral("editorTabOverflowList"));
		QVERIFY(search);
		QVERIFY(list);
		QCOMPARE(list->count(), hidden);
		search->setText(QStringLiteral("tab_03"));
		QListWidgetItem *match = nullptr;
		for (int i = 0; i < list->count(); ++i) {
			if (!list->item(i)->isHidden())
				match = list->item(i);
		}
		QVERIFY(match);
		QVERIFY(!match->isHidden());
		QCOMPARE(match->data(Qt::UserRole).toInt(), 3);
		QTRY_VERIFY(!list->visualItemRect(match).isEmpty());
		QTest::mouseClick(list->viewport(), Qt::LeftButton, Qt::NoModifier,
			list->visualItemRect(match).center());
		QTRY_COMPARE(tabs->currentIndex(), 3);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(files.at(3)).canonicalFilePath());
		QVERIFY(bar->isTabVisible(3));

		QAction *closeTab = window.findChild<QAction *>(QStringLiteral("actionCloseTab"));
		QVERIFY(closeTab);
		closeTab->trigger();
		QCOMPARE(tabs->count(), 7);
		QVERIFY(tabs->currentIndex() >= 0);
		QVERIFY(bar->isTabVisible(tabs->currentIndex()));

		int allTabsWidth = 0;
		for (int i = 0; i < bar->count(); ++i)
			allTabsWidth += bar->naturalTabSizeHint(i).width();
		const int chromeWidth = qMax(0, window.width() - bar->width());
		window.resize(qMax(1800, allTabsWidth + chromeWidth + 80), 800);
		QTRY_VERIFY(overflow->isHidden());
		for (int i = 0; i < bar->count(); ++i)
			QVERIFY(bar->isTabVisible(i));
		QTest::qWait(50);
		for (int i = 0; i < bar->count(); ++i) {
			const QRect rect = bar->tabRect(i);
			QVERIFY2(!rect.isEmpty(), qPrintable(QStringLiteral("加宽后标签 %1 仍为空 rect").arg(i)));
			QVERIFY2(rect.width() >= bar->naturalTabSizeHint(i).width() - 1,
				qPrintable(QStringLiteral("加宽后标签 %1 被压缩：%2 < %3")
					.arg(i).arg(rect.width()).arg(bar->naturalTabSizeHint(i).width())));
		}
	}

	void longCurrentTabStaysInsideBarWithoutExpandingWindow() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString longName = QString(240, QLatin1Char('a')) + QStringLiteral(".sv");
		const QString longPath = QDir(dir.path()).filePath(longName);
		QFile longFile(longPath);
		QVERIFY(longFile.open(QIODevice::WriteOnly));
		longFile.write("module long_name; endmodule\n");
		longFile.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		const int requestedWidth = 1280;
		window.resize(requestedWidth, 720);
		window.show();
		QVERIFY(window.openPath(longPath));
		QTest::qWait(50);

		auto *tabs = window.primaryTabWidget();
		QVERIFY(tabs);
		auto *bar = qobject_cast<svedit::EditorTabBar *>(tabs->tabBar());
		QVERIFY(bar);
		auto *overflow = bar->findChild<QToolButton *>(QStringLiteral("editorTabOverflowButton"));
		QVERIFY(overflow);
		QVERIFY(window.width() <= requestedWidth);
		QVERIFY(window.minimumSizeHint().width() <= requestedWidth);
		QVERIFY2(bar->naturalTabSizeHint(0).width() > bar->width(),
			qPrintable(QStringLiteral("样本应确实超长：自然宽 %1，栏宽 %2")
				.arg(bar->naturalTabSizeHint(0).width()).arg(bar->width())));
		QVERIFY(overflow->isHidden());
		QVERIFY(bar->tabRect(0).right() < bar->width());
		QCOMPARE(bar->tabText(0), longName);
		QCOMPARE(bar->tabToolTip(0), longPath);

		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("short.sv"))));
		QVERIFY(tabs->count() == 2);
		tabs->setCurrentIndex(0);
		QTest::qWait(50);
		QTRY_VERIFY(overflow->isVisible());
		QVERIFY(bar->isTabVisible(0));
		QVERIFY(!bar->isTabVisible(1));
		QCOMPARE(overflow->text(), QStringLiteral("»1"));
		QVERIFY2(bar->tabRect(0).right() < overflow->geometry().left(),
			qPrintable(QStringLiteral("超长当前标签 %1 不应压住折叠按钮 %2")
				.arg(bar->tabRect(0).right()).arg(overflow->geometry().left())));

		// 切回普通标签时恢复自然宽度；再切到超长标签并在窄栏重排，仍不得越界。
		tabs->setCurrentIndex(1);
		QTest::qWait(30);
		QVERIFY(bar->isTabVisible(1));
		QVERIFY(!bar->isTabVisible(0));
		QCOMPARE(bar->tabRect(1).width(), bar->naturalTabSizeHint(1).width());
		tabs->setCurrentIndex(0);
		window.resize(1000, 720);
		QTest::qWait(50);
		QVERIFY(window.width() <= 1000);
		QVERIFY(bar->tabRect(0).right() < overflow->geometry().left());
	}

	void restoredOversizedGeometryIsClampedToAvailableScreens() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		QRect available;
		for (QScreen *screen : QGuiApplication::screens())
			available = available.united(screen->availableGeometry());
		QVERIFY(!available.isEmpty());

		QWidget legacy;
		legacy.resize(available.width() + 1600, available.height() + 800);
		legacy.move(available.left() - 500, available.top() - 300);
		SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		AppSettings saved = store.load();
		saved.windowGeometry = QString::fromLatin1(legacy.saveGeometry().toBase64());
		QString saveError;
		QVERIFY2(store.save(saved, &saveError), qPrintable(saveError));

		MainWindow restored;
		restored.setRestoreOnStartup(false);
		restored.show();
		QTest::qWait(120);
		const QRect frame = restored.frameGeometry();
		// offscreen 测试屏只有 800px，应用自身最小宽度可能比它多几像素；允许这个
		// 不可压缩下界，但仍必须证明旧状态的数千像素几何已被收回。
		const int allowedWidth = qMax(available.width(), restored.minimumWidth()) + 4;
		const int allowedHeight = qMax(available.height(), restored.minimumHeight()) + 4;
		const QString geometryText = QStringLiteral("window=%1,%2,%3x%4 available=%5,%6,%7x%8 min=%9x%10")
			.arg(frame.x()).arg(frame.y()).arg(frame.width()).arg(frame.height())
			.arg(available.x()).arg(available.y()).arg(available.width()).arg(available.height())
			.arg(restored.minimumWidth()).arg(restored.minimumHeight());
		QVERIFY2(frame.left() >= available.left() - 2, qPrintable(geometryText));
		QVERIFY2(frame.top() >= available.top() - 2, qPrintable(geometryText));
		QVERIFY2(frame.right() <= available.left() + allowedWidth, qPrintable(geometryText));
		QVERIFY2(frame.bottom() <= available.top() + allowedHeight, qPrintable(geometryText));
	}

	void closeButtonClosesTabsAfterSplit() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		for (const QString &name : {QStringLiteral("one.sv"), QStringLiteral("two.sv"),
			QStringLiteral("three.sv")}) {
			QFile file(QDir(dir.path()).filePath(name));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m; endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(QDir(dir.path()).filePath(QStringLiteral("one.sv"))));
		QVERIFY(window.openPath(QDir(dir.path()).filePath(QStringLiteral("two.sv"))));
		QVERIFY(window.openPath(QDir(dir.path()).filePath(QStringLiteral("three.sv"))));
		QTabWidget *primary = window.primaryTabWidget();
		QVERIFY(primary);
		auto *primaryBar = qobject_cast<svedit::EditorTabBar *>(primary->tabBar());
		QVERIFY(primaryBar);
		QVERIFY(QMetaObject::invokeMethod(primaryBar, "transferRequested", Qt::DirectConnection,
			Q_ARG(QTabBar *, primaryBar), Q_ARG(int, 0),
			Q_ARG(QTabBar *, primaryBar), Q_ARG(int, 0), Q_ARG(int, Qt::RightEdge)));
		QCOMPARE(window.editorGroupCount(), 2);

		QTabWidget *secondary = window.findChild<QTabWidget *>(QStringLiteral("editorTabsSplit"));
		QVERIFY(secondary);
		auto *secondaryBar = qobject_cast<svedit::EditorTabBar *>(secondary->tabBar());
		QVERIFY(secondaryBar);
		QVERIFY(secondary->count() > 0);
		const int index = secondary->currentIndex();
		QWidget *closeButton = secondaryBar->tabButton(index, QTabBar::RightSide);
		QVERIFY2(closeButton != nullptr, "标签应带自定义关闭按钮");
		// offscreen 下窗口要先曝光，合成鼠标移动才会被路由到标签栏；全量跑本二进制时
		// 曝光事件可能还没派发（单独跑该函数反而通过），等一下就稳定。
		QVERIFY(QTest::qWaitForWindowExposed(&window));
		QVERIFY2(!closeButton->property("active").toBool(), "未悬停时关闭按钮不应显示");
		QTest::mouseMove(secondaryBar, secondaryBar->tabRect(index).center());
		QTRY_VERIFY(closeButton->property("active").toBool());
		const int before = window.tabCount();
		QTest::mouseClick(closeButton, Qt::LeftButton);
		QTRY_COMPARE(window.tabCount(), before - 1);
	}

	void tabCloseButtonOnlyShowsOnHover() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("hover-a.sv"))));
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("hover-b.sv"))));
		auto *bar = qobject_cast<svedit::EditorTabBar *>(window.primaryTabWidget()->tabBar());
		QVERIFY(bar != nullptr);
		QWidget *first = bar->tabButton(0, QTabBar::RightSide);
		QWidget *second = bar->tabButton(1, QTabBar::RightSide);
		QVERIFY(first != nullptr);
		QVERIFY(second != nullptr);
		QVERIFY(!first->property("active").toBool());
		QVERIFY(!second->property("active").toBool());

		const int firstWidth = bar->tabRect(0).width();
		QTest::mouseMove(bar, bar->tabRect(0).center());
		QTRY_VERIFY(first->property("active").toBool());
		QVERIFY(!second->property("active").toBool());
		QCOMPARE(bar->tabRect(0).width(), firstWidth);

		QTest::mouseMove(bar, bar->tabRect(1).center());
		QTRY_VERIFY(second->property("active").toBool());
		QVERIFY(!first->property("active").toBool());

		QEvent leave(QEvent::Leave);
		QApplication::sendEvent(bar, &leave);
		QVERIFY(!first->property("active").toBool());
		QVERIFY(!second->property("active").toBool());
	}

	void qtCloseButtonWidgetClosesTab() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QTest::qWait(50);
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("a.sv"))));
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("b.sv"))));
		QTabWidget *primary = window.primaryTabWidget();
		QVERIFY(primary != nullptr);
		auto *bar = qobject_cast<svedit::EditorTabBar *>(primary->tabBar());
		QVERIFY(bar != nullptr);
		const int index = bar->currentIndex();
		QWidget *closeButton = bar->tabButton(index, QTabBar::RightSide);
		QVERIFY(closeButton != nullptr);
		QVERIFY2(!closeButton->property("active").toBool(), "未悬停时关闭按钮不应显示");
		QTest::mouseMove(bar, bar->tabRect(index).center());
		QTRY_VERIFY(closeButton->property("active").toBool());
		const int before = window.tabCount();
		QTest::mouseClick(closeButton, Qt::LeftButton);
		QTRY_COMPARE(window.tabCount(), before - 1);
	}

	void perforceCompareUsesTheSharedCompareView() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		QFile settingsFile(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settingsFile.open(QIODevice::WriteOnly));
		settingsFile.write(QStringLiteral("{\"version\":1,\"workspaceRoot\":\"%1\","
			"\"p4Clients\":[{\"pathPrefix\":\"%1\",\"client\":\"demo\"}]}")
			.arg(dir.path()).toUtf8());
		settingsFile.close();
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QFile local(file);
		QVERIFY(local.open(QIODevice::WriteOnly));
		local.write("module top;\n  logic working;\nendmodule\n");
		local.close();

		const QString script = QDir(dir.path()).filePath(QStringLiteral("p4"));
		QFile scriptFile(script);
		QVERIFY(scriptFile.open(QIODevice::WriteOnly));
		scriptFile.write("#!/bin/sh\n"
			"case \"$*\" in *print*) printf 'module top;\\n  logic server;\\nendmodule\\n'; exit 0 ;; esac\n"
			"exit 0\n");
		scriptFile.close();
		QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", dir.path().toLocal8Bit() + ':' + oldPath);

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(file));
		QVERIFY(QMetaObject::invokeMethod(window.fileTreePanel(), "p4DiffRequested",
			Qt::DirectConnection, Q_ARG(QString, file)));
		QTRY_VERIFY_WITH_TIMEOUT(!window.findChildren<CompareView *>().isEmpty(), 2000);
		CompareView *compare = window.findChildren<CompareView *>().constLast();
		QVERIFY(compare);
		QList<EditorView *> editors = compare->findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		bool sawServer = false;
		bool sawWorking = false;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("logic server")))
				sawServer = true;
			if (editor->documentText().contains(QStringLiteral("logic working")))
				sawWorking = true;
		}
		QVERIFY(sawServer && sawWorking);
		qputenv("PATH", oldPath);
	}

	void perforceSyncUsesSelectedPathAndClient() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		QFile settingsFile(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settingsFile.open(QIODevice::WriteOnly));
		settingsFile.write(QStringLiteral("{\"version\":1,\"workspaceRoot\":\"%1\","
			"\"p4Clients\":[{\"pathPrefix\":\"%1\",\"client\":\"demo\"}]}")
			.arg(dir.path()).toUtf8());
		settingsFile.close();
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		const QString file = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QFile local(file);
		QVERIFY(local.open(QIODevice::WriteOnly));
		local.write("module top; endmodule\n");
		local.close();

		const QString log = QDir(dir.path()).filePath(QStringLiteral("p4-sync.log"));
		const QString script = QDir(dir.path()).filePath(QStringLiteral("fake-p4"));
		QFile scriptFile(script);
		QVERIFY(scriptFile.open(QIODevice::WriteOnly));
		scriptFile.write("#!/bin/sh\n"
			"printf '%s\\n' \"$*\" >> \"$SVEDIT_FAKE_P4_LOG\"\n"
			"exit 0\n");
		scriptFile.close();
		QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		qputenv("SVEDIT_P4", script.toLocal8Bit());
		qputenv("SVEDIT_FAKE_P4_LOG", log.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(file));
		QVERIFY(QMetaObject::invokeMethod(&window, "syncP4Path", Qt::DirectConnection,
			Q_ARG(QString, file), Q_ARG(bool, false)));
		const auto sawSync = [&log] {
			QFile f(log);
			if (!f.open(QIODevice::ReadOnly))
				return false;
			return f.readAll().contains("sync");
		};
		QTRY_VERIFY_WITH_TIMEOUT(sawSync(), 5000);
		QFile logFile(log);
		QVERIFY(logFile.open(QIODevice::ReadOnly));
		const QString calls = QString::fromLocal8Bit(logFile.readAll());
		QVERIFY2(calls.contains(QStringLiteral("-c demo sync")), qPrintable(calls));
		QVERIFY2(calls.contains(file), qPrintable(calls));
		QTest::qWait(150);
	}

	void perforceSpecificSyncDialogCoversFileAndDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		QFile settingsFile(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settingsFile.open(QIODevice::WriteOnly));
		settingsFile.write(QStringLiteral("{\"version\":1,\"workspaceRoot\":\"%1\","
			"\"p4Clients\":[{\"pathPrefix\":\"%1\",\"client\":\"demo\"}]}")
			.arg(dir.path()).toUtf8());
		settingsFile.close();
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QFile local(file);
		QVERIFY(local.open(QIODevice::WriteOnly));
		local.write("module top; endmodule\n");
		local.close();
		const QString folder = QDir(dir.path()).filePath(QStringLiteral("rtl"));
		QVERIFY(QDir().mkpath(folder));
		const QString script = QDir(dir.path()).filePath(QStringLiteral("fake-p4"));
		QFile scriptFile(script);
		QVERIFY(scriptFile.open(QIODevice::WriteOnly));
		scriptFile.write("#!/bin/sh\nexit 0\n");
		scriptFile.close();
		QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		qputenv("SVEDIT_P4", script.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();

		const auto inspectDialog = [this](bool directory) {
			QDialog *dialog = nullptr;
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *candidate = qobject_cast<QDialog *>(widget);
				if (candidate && candidate->windowTitle() == QStringLiteral("同步到指定版本/CL")
					&& candidate->isVisible()) {
					dialog = candidate;
					break;
				}
			}
			QVERIFY(dialog != nullptr);
			auto *revision = dialog->findChild<QRadioButton *>(
				QStringLiteral("p4SyncRevisionMode"));
			auto *change = dialog->findChild<QRadioButton *>(
				QStringLiteral("p4SyncChangeMode"));
			auto *number = dialog->findChild<QSpinBox *>(QStringLiteral("p4SyncNumber"));
			auto *preview = dialog->findChild<QLabel *>(QStringLiteral("p4SyncSpecPreview"));
			QVERIFY(revision && change && number && preview);
			QCOMPARE(number->value(), 1);
			if (directory) {
				QVERIFY(!revision->isEnabled());
				QVERIFY(change->isChecked());
				QVERIFY2(preview->text().endsWith(QStringLiteral("/...@1")),
					qPrintable(preview->text()));
			} else {
				QVERIFY(revision->isEnabled());
				QVERIFY(revision->isChecked());
				QVERIFY2(preview->text().endsWith(QStringLiteral("#1")),
					qPrintable(preview->text()));
				change->setChecked(true);
				QVERIFY2(preview->text().endsWith(QStringLiteral("@1")),
					qPrintable(preview->text()));
			}
			dialog->reject();
		};

		QTimer::singleShot(100, this, [&] { inspectDialog(false); });
		QVERIFY(QMetaObject::invokeMethod(&window, "syncP4PathToRevision",
			Qt::DirectConnection, Q_ARG(QString, file)));
		QTimer::singleShot(100, this, [&] { inspectDialog(true); });
		QVERIFY(QMetaObject::invokeMethod(&window, "syncP4PathToRevision",
			Qt::DirectConnection, Q_ARG(QString, folder)));
	}

	void perforceForceSyncRequiresExplicitAcknowledgement() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		QFile settingsFile(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settingsFile.open(QIODevice::WriteOnly));
		settingsFile.write(QStringLiteral("{\"version\":1,\"workspaceRoot\":\"%1\","
			"\"p4Clients\":[{\"pathPrefix\":\"%1\",\"client\":\"demo\"}]}")
			.arg(dir.path()).toUtf8());
		settingsFile.close();
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QFile local(file);
		QVERIFY(local.open(QIODevice::WriteOnly));
		local.write("module top; endmodule\n");
		local.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTimer::singleShot(100, this, [&] {
			QMessageBox *box = nullptr;
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *candidate = qobject_cast<QMessageBox *>(widget);
				if (candidate && candidate->text().startsWith(QStringLiteral("强制同步 "))
					&& candidate->isVisible()) {
					box = candidate;
					break;
				}
			}
			if (!box && QApplication::activeModalWidget())
				QApplication::activeModalWidget()->close();
			QVERIFY(box != nullptr);
			auto *ack = box->findChild<QCheckBox *>();
			QVERIFY(ack != nullptr);
			QPushButton *confirm = nullptr;
			QPushButton *cancel = nullptr;
			for (QPushButton *button : box->findChildren<QPushButton *>()) {
				if (button->text() == QStringLiteral("强制同步"))
					confirm = button;
				else if (button->text() == QStringLiteral("取消"))
					cancel = button;
			}
			QVERIFY(confirm && cancel);
			QVERIFY2(!confirm->isEnabled(), "未勾选确认前不能执行强制同步");
			ack->setChecked(true);
			QVERIFY(confirm->isEnabled());
			cancel->click();
		});
		QVERIFY(QMetaObject::invokeMethod(&window, "syncP4Path", Qt::DirectConnection,
			Q_ARG(QString, file), Q_ARG(bool, true)));
	}

	void gvimOpenUsesServerFlagsAndLine() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QFile local(file);
		QVERIFY(local.open(QIODevice::WriteOnly));
		local.write("module top;\nendmodule\n");
		local.close();
		const QString log = QDir(dir.path()).filePath(QStringLiteral("gvim.log"));
		const QString script = QDir(dir.path()).filePath(QStringLiteral("fake-gvim"));
		QFile scriptFile(script);
		QVERIFY(scriptFile.open(QIODevice::WriteOnly));
		scriptFile.write("#!/bin/sh\n"
			"printf '%s\\n' \"$*\" > \"$SVEDIT_GVIM_LOG\"\n"
			"exit 0\n");
		scriptFile.close();
		QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		// 走设置页保存的外部工具路径，不依赖环境变量。
		QFile settingsFile(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settingsFile.open(QIODevice::WriteOnly));
		settingsFile.write(QStringLiteral("{\"version\":1,\"externalGvim\":\"%1\"}")
			.arg(script).toUtf8());
		settingsFile.close();
		qputenv("SVEDIT_GVIM_LOG", log.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(file));
		QAction *gvim = window.findChild<QAction *>(QStringLiteral("actionOpenInGvim"));
		QVERIFY(gvim != nullptr);
		QVERIFY(window.mainToolBar()->actions().contains(gvim));
		QCOMPARE(gvim->iconText(), QStringLiteral("GV打开"));
		QVERIFY(window.mainToolBar()->actions().indexOf(gvim)
			> window.mainToolBar()->actions().indexOf(
				window.findChild<QAction *>(QStringLiteral("actionOpenTerminal"))));
		QVERIFY(QMetaObject::invokeMethod(&window, "openInGvim", Qt::DirectConnection,
			Q_ARG(QString, file), Q_ARG(int, 3)));
		const auto logged = [&log] {
			QFile f(log);
			return f.open(QIODevice::ReadOnly) && f.readAll().contains("--servername");
		};
		QTRY_VERIFY_WITH_TIMEOUT(logged(), 5000);
		QFile logFile(log);
		QVERIFY(logFile.open(QIODevice::ReadOnly));
		const QString args = QString::fromLocal8Bit(logFile.readAll());
		QVERIFY2(args.contains(QStringLiteral("--servername SVEDIT --remote-tab-silent +3")),
			qPrintable(args));
		QVERIFY2(args.contains(file), qPrintable(args));
	}

	void gvimOpenDirtyPromptCanCancel() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("dirty.sv"));
		QFile local(file);
		QVERIFY(local.open(QIODevice::WriteOnly));
		local.write("module dirty;\nendmodule\n");
		local.close();
		const QString log = QDir(dir.path()).filePath(QStringLiteral("gvim-dirty.log"));
		const QString script = QDir(dir.path()).filePath(QStringLiteral("fake-gvim"));
		QFile scriptFile(script);
		QVERIFY(scriptFile.open(QIODevice::WriteOnly));
		scriptFile.write("#!/bin/sh\n"
			"printf '%s\\n' \"$*\" > \"$SVEDIT_GVIM_LOG\"\n"
			"exit 0\n");
		scriptFile.close();
		QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		qputenv("SVEDIT_GVIM", script.toLocal8Bit());
		qputenv("SVEDIT_GVIM_LOG", log.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QByteArray appended("// unsaved\n");
		editor->send(SCI_APPENDTEXT, appended.size(),
			reinterpret_cast<sptr_t>(appended.constData()));
		QTRY_VERIFY(window.currentDocument()->isDirty());
		QTimer::singleShot(100, this, [&] {
			QMessageBox *box = nullptr;
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *candidate = qobject_cast<QMessageBox *>(widget);
				if (candidate && candidate->informativeText().contains(QStringLiteral("gvim 打开的是磁盘版本"))
					&& candidate->isVisible()) {
					box = candidate;
					break;
				}
			}
			if (!box && QApplication::activeModalWidget())
				QApplication::activeModalWidget()->close();
			QVERIFY(box != nullptr);
			for (QPushButton *button : box->findChildren<QPushButton *>()) {
				if (button->text() == QStringLiteral("取消")) {
					button->click();
					return;
				}
			}
			QFAIL("未找到取消按钮");
		});
		QVERIFY(QMetaObject::invokeMethod(&window, "openInGvim", Qt::DirectConnection,
			Q_ARG(QString, file), Q_ARG(int, 1)));
		QTest::qWait(150);
		QVERIFY2(!QFileInfo::exists(log), "取消后不应启动 gvim");
	}

	void gotoLineActionUsesCtrlLAndJumps() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("lines.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		for (int i = 0; i < 12; ++i)
			file.write("// line\n");
		file.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(path));
		QAction *gotoLine = window.findChild<QAction *>(QStringLiteral("actionGotoLine"));
		QVERIFY(gotoLine);
		QCOMPARE(gotoLine->shortcut(), QKeySequence(QStringLiteral("Ctrl+L")));
		QVERIFY(window.mainToolBar()->actions().contains(gotoLine));
		window.gotoLineNumber(7);
		QCOMPARE(window.currentEditor()->currentLine(), 6);
	}

	void saveClearsDirtyMarkAndConvertsTabs() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		QFile settingsFile(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(settingsFile.open(QIODevice::WriteOnly));
		settingsFile.write("{\"version\":1,\"tabConversion\":\"save\",\"tabWidth\":4,"
			"\"useTabs\":true}");
		settingsFile.close();
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("tabs.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("\tmodule m;\n\tlogic a;\nendmodule\n");
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->insertCommittedText(QStringLiteral("// edit\n"));
		QTRY_VERIFY(window.currentDocument()->isDirty());
		QTabWidget *tabs = window.primaryTabWidget();
		QVERIFY(tabs);
		const int page = tabs->currentIndex();
		QVERIFY(tabs->tabText(page).startsWith(QStringLiteral("!")));
		QVERIFY(QMetaObject::invokeMethod(&window, "saveFile", Qt::DirectConnection));
		QTRY_VERIFY(!window.currentDocument()->isDirty());
		QVERIFY(!tabs->tabText(page).contains(QStringLiteral("!")));

		QFile saved(path);
		QVERIFY(saved.open(QIODevice::ReadOnly));
		const QByteArray bytes = saved.readAll();
		QVERIFY(!bytes.contains('\t'));
		QVERIFY(bytes.contains("    module"));
	}

	void columnModeActionTogglesAllEditors() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString first = QDir(dir.path()).filePath(QStringLiteral("column-a.sv"));
		const QString second = QDir(dir.path()).filePath(QStringLiteral("column-b.sv"));
		for (const QString &path : {first, second}) {
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(first));
		QAction *column = window.findChild<QAction *>(QStringLiteral("actionColumnMode"));
		QVERIFY(column != nullptr);
		QVERIFY(column->isCheckable());
		QCOMPARE(column->shortcut().toString(QKeySequence::PortableText),
			QStringLiteral("Ctrl+Alt+M"));
		QAction *anchor = window.findChild<QAction *>(QStringLiteral("actionAnchorOutline"));
		QVERIFY(anchor != nullptr);
		QVERIFY(window.mainToolBar()->actions().contains(anchor));
		QCOMPARE(window.mainToolBar()->actions().indexOf(anchor),
			window.mainToolBar()->actions().indexOf(column) + 1);
		column->trigger();
		QVERIFY(window.currentEditor() != nullptr);
		QVERIFY(window.currentEditor()->columnSelectionMode());
		QVERIFY(window.mainToolBar()->actions().contains(column));
		QVERIFY(window.openPath(second));
		QVERIFY(window.currentEditor()->columnSelectionMode());
		column->trigger();
		QVERIFY(!window.currentEditor()->columnSelectionMode());

		column->trigger();
		QVERIFY(window.currentEditor()->columnSelectionMode());
		QVERIFY(!window.currentEditor()->gvimEnabled());
		QTest::keyClick(window.currentEditor(), Qt::Key_Escape);
		QVERIFY(!window.currentEditor()->columnSelectionMode());
		QVERIFY(!column->isChecked());
		QVERIFY(window.currentEditor()->gvimEnabled());
	}

	void anchorActionCentersSelectedSignalInOutline() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("anchor.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module anchor;\n"
				"  logic acc;\n"
				"  logic other;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int start = bytes.indexOf("acc;");
		QVERIFY(start >= 0);
		editor->send(SCI_SETSEL, static_cast<uptr_t>(start),
			static_cast<sptr_t>(start + 3));
		QAction *anchor = window.findChild<QAction *>(QStringLiteral("actionAnchorOutline"));
		QVERIFY(anchor);
		anchor->trigger();
		QTRY_VERIFY_WITH_TIMEOUT(outline->treeWidget()->currentItem() != nullptr, 3000);
		QTreeWidgetItem *current = outline->treeWidget()->currentItem();
		QVERIFY(current->text(0).contains(QStringLiteral("acc")));
		QVERIFY(current->parent() != nullptr);
		QVERIFY(current->parent()->isExpanded());
	}


	void ctrlWAddsSignalToModuleDiagram() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("diagram.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module top(input logic clk, input logic [7:0] din, output logic [7:0] dout);\n"
				"  logic [7:0] mid;\n"
				"  assign mid = din;\n"
				"  u_a u_a(.clk(clk), .din(din), .dout(mid));\n"
				"  u_b u_b(.clk(clk), .din(mid), .dout(dout));\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(file));
		QAction *add = window.findChild<QAction *>(QStringLiteral("actionAddToDiagram"));
		QVERIFY(add);
		QCOMPARE(add->shortcut().toString(QKeySequence::PortableText), QStringLiteral("Ctrl+Shift+W"));
		QAction *close = window.findChild<QAction *>(QStringLiteral("actionCloseTab"));
		QVERIFY(close);
		QCOMPARE(close->shortcut().toString(QKeySequence::PortableText), QStringLiteral("Ctrl+F4"));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int start = bytes.indexOf("din");
		QVERIFY(start >= 0);
		editor->send(SCI_SETSEL, static_cast<uptr_t>(start), static_cast<sptr_t>(start + 3));
		editor->setFocus();
		QTest::qWait(20);
		add->trigger();
		QTRY_VERIFY_WITH_TIMEOUT(window.findChild<svedit::diagram::ModuleDiagramWindow *>() != nullptr, 3000);
		auto *diagram = window.findChild<svedit::diagram::ModuleDiagramWindow *>();
		QVERIFY(diagram);
		QCOMPARE(diagram->moduleName(), QStringLiteral("top"));
		auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("editorTabs"));
		QVERIFY(tabs);
		const int page = tabs->indexOf(diagram);
		QVERIFY(page >= 0);
		QVERIFY(tabs->tabText(page).startsWith(QStringLiteral("模块图 · ")));
		QVERIFY(diagram->isVisible());

		auto *scroll = diagram->findChild<QScrollArea *>(QStringLiteral("moduleDiagramScroll"));
		QVERIFY(scroll);
		QWidget *canvas = scroll->widget();
		QVERIFY(canvas);
		QToolButton *fitButton = diagram->findChild<QToolButton *>(
			QStringLiteral("diagramFitButton"));
		QToolButton *actualSizeButton = diagram->findChild<QToolButton *>(
			QStringLiteral("diagramActualSizeButton"));
		QVERIFY(fitButton);
		QVERIFY(actualSizeButton);
		QTest::mouseClick(actualSizeButton, Qt::LeftButton);
		const QSize actualSize = canvas->size();
		// 默认问题面板占去底部高度，窗口需足够高才让适配缩放大于 1。
		window.resize(2200, 1000);
		QTest::qWait(50);
		QCOMPARE(canvas->size(), actualSize);
		QTest::mouseClick(fitButton, Qt::LeftButton);
		QTest::qWait(50);
		QVERIFY2(canvas->width() > actualSize.width()
			|| canvas->height() > actualSize.height(), qPrintable(QStringLiteral(
				"actual=%1x%2 fitted=%3x%4 viewport=%5x%6")
				.arg(actualSize.width()).arg(actualSize.height())
				.arg(canvas->width()).arg(canvas->height())
				.arg(scroll->viewport()->width()).arg(scroll->viewport()->height())));
		const QSize fittedSize = canvas->size();
		window.resize(2400, 960);
		QTRY_VERIFY(canvas->size() != fittedSize);
		QTest::mouseClick(actualSizeButton, Qt::LeftButton);
		QTest::mouseMove(canvas, QPoint(200, 110));
		QTRY_VERIFY(canvas->toolTip().contains(QStringLiteral("u_a")));
		QVERIFY(canvas->toolTip().contains(QStringLiteral("0 入 · 0 出")));
		QTest::mouseMove(canvas, QPoint(10, 10));
		QToolTip::hideText();

		const int tabCount = tabs->count();
		add->trigger();
		QTest::qWait(30);
		QCOMPARE(tabs->count(), tabCount);

		// 重新生成要保留隐藏集合与显式端口。
		diagram->restoreSignals({QStringLiteral("clk")},
			{QStringLiteral("u_a|din")}, {QStringLiteral("u_a")});
		QVERIFY(diagram->shownPorts().contains(QStringLiteral("u_a|din")));
		QVERIFY(diagram->hiddenBlocks().contains(QStringLiteral("u_a")));
		QVERIFY(QMetaObject::invokeMethod(diagram, "regenerateRequested"));
		QTRY_VERIFY_WITH_TIMEOUT(([&window, diagram] {
			for (auto *candidate : window.findChildren<
				svedit::diagram::ModuleDiagramWindow *>()) {
				if (candidate != diagram && candidate->isVisible())
					return true;
			}
			return false;
		})(), 3000);
		svedit::diagram::ModuleDiagramWindow *fresh = nullptr;
		for (auto *candidate : window.findChildren<
			svedit::diagram::ModuleDiagramWindow *>()) {
			if (candidate != diagram && candidate->isVisible())
				fresh = candidate;
		}
		QVERIFY(fresh);
		QVERIFY(fresh->hiddenSignals().contains(QStringLiteral("clk")));
		QVERIFY(fresh->shownPorts().contains(QStringLiteral("u_a|din")));
		QVERIFY(fresh->hiddenBlocks().contains(QStringLiteral("u_a")));
		QVERIFY(tabs->indexOf(fresh) >= 0);

		QAction *closeTab = window.findChild<QAction *>(QStringLiteral("actionCloseTab"));
		QVERIFY(closeTab);
		closeTab->trigger();
		QTRY_VERIFY_WITH_TIMEOUT(window.findChildren<
			svedit::diagram::ModuleDiagramWindow *>().isEmpty(), 3000);
		QVERIFY(window.currentEditor() != nullptr);
	}

	void diagramColorsPopupAppliesAndPersists() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("colors.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module top(input logic clk, input logic din, output logic dout);\n"
				"  child u_a(.clk(clk), .din(din), .dout(dout));\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int modulePos = bytes.indexOf("module top");
		QVERIFY(modulePos >= 0);
		QVERIFY(QMetaObject::invokeMethod(editor, "drawModuleDiagramRequested",
			Q_ARG(QString, QStringLiteral("top")), Q_ARG(int, modulePos)));
		svedit::diagram::ModuleDiagramWindow *diagram = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &diagram] {
			diagram = window.findChild<svedit::diagram::ModuleDiagramWindow *>();
			return diagram != nullptr;
		})(), 3000);
		QWidget *filter = diagram->filterWidget();
		QVERIFY(filter);
		for (QLabel *label : filter->findChildren<QLabel *>())
			QVERIFY(label->text() != QStringLiteral("筛选与布局"));

		auto *colorButton = filter->findChild<QToolButton *>(
			QStringLiteral("diagramColorButton"));
		QVERIFY(colorButton);
		QToolButton *regenerate = nullptr;
		for (QToolButton *button : filter->findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("重新生成"))
				regenerate = button;
		}
		QVERIFY(regenerate);
		QVERIFY2(colorButton->mapTo(filter, QPoint(0, 0)).x()
			< regenerate->mapTo(filter, QPoint(0, 0)).x(), "配色按钮应位于重新生成左侧");

		QTest::mouseClick(colorButton, Qt::LeftButton);
		QWidget *popup = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &popup] {
			popup = window.findChild<QWidget *>(QStringLiteral("diagramColorPopup"));
			return popup != nullptr && popup->isVisible();
		})(), 2000);
		auto *mode = popup->findChild<QComboBox *>(QStringLiteral("diagramFillMode"));
		auto *preview = popup->findChild<QLabel *>(QStringLiteral("diagramFillPreview"));
		auto *pick = popup->findChild<QToolButton *>(QStringLiteral("diagramFillPick"));
		auto *inLine = popup->findChild<QToolButton *>(
			QStringLiteral("diagramInputLineColor"));
		auto *outBus = popup->findChild<QToolButton *>(
			QStringLiteral("diagramOutputBusColor"));
		auto *reset = popup->findChild<QToolButton *>(QStringLiteral("diagramColorsReset"));
		QVERIFY(mode && preview && pick && inLine && outBus && reset);
		QCOMPARE(mode->currentData().toString(), QStringLiteral("theme"));
		QCOMPARE(inLine->text(), QStringLiteral("默认蓝"));
		QCOMPARE(outBus->text(), QStringLiteral("默认绿"));
		QVERIFY(!pick->isEnabled());

		mode->setCurrentIndex(mode->findData(QStringLiteral("elegant")));
		QTest::qWait(30);
		QVERIFY2(preview->styleSheet().contains(QStringLiteral("#d9d6f6")),
			qPrintable(preview->styleSheet()));
		SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QCOMPARE(store.load().diagramBlockFill, QStringLiteral("elegant"));

		mode->setCurrentIndex(mode->findData(QStringLiteral("custom")));
		QVERIFY(pick->isEnabled());
		reset->click();
		QTest::qWait(30);
		QCOMPARE(mode->currentData().toString(), QStringLiteral("theme"));
		QCOMPARE(inLine->text(), QStringLiteral("默认蓝"));
		QCOMPARE(outBus->text(), QStringLiteral("默认绿"));
		QCOMPARE(store.load().diagramBlockFill, QStringLiteral("theme"));
	}

	void moduleDiagramColorOverridesPaint() {
		const auto colorPixels = [](const AppSettings &settings, const QColor &needle,
			int tolerance = 0) {
			svedit::diagram::ModuleDiagramWindow window(focusFixture(), settings,
				QStringLiteral("top"));
			window.resize(1100, 760);
			window.show();
			QTest::qWait(80);
			auto *actual = window.findChild<QToolButton *>(
				QStringLiteral("diagramActualSizeButton"));
			if (actual)
				actual->click();
			QTest::qWait(30);
			auto *scroll = window.findChild<QScrollArea *>(
				QStringLiteral("moduleDiagramScroll"));
			QWidget *canvas = scroll ? scroll->widget() : nullptr;
			if (!canvas)
				return 0;
			const QImage image = canvas->grab().toImage().convertToFormat(
				QImage::Format_ARGB32);
			int hits = 0;
			for (int y = 0; y < image.height(); ++y) {
				for (int x = 0; x < image.width(); ++x) {
					const QColor pixel = image.pixelColor(x, y);
					if (std::abs(pixel.red() - needle.red()) <= tolerance
						&& std::abs(pixel.green() - needle.green()) <= tolerance
						&& std::abs(pixel.blue() - needle.blue()) <= tolerance)
						++hits;
				}
			}
			return hits;
		};
		svedit::AppSettings settings;
		settings.theme = QStringLiteral("sepia");
		settings.diagramBlockFill = QStringLiteral("elegant");
		QVERIFY2(colorPixels(settings, QColor(QStringLiteral("#d9d6f6"))) > 500,
			"浅色优雅紫应出现在块体填充中");
		settings.theme = QStringLiteral("dark");
		QVERIFY2(colorPixels(settings, QColor(QStringLiteral("#3a3560"))) > 500,
			"深色优雅紫应使用更暗的填充");
		settings.theme = QStringLiteral("sepia");
		settings.diagramBlockFill = QStringLiteral("custom");
		settings.diagramBlockFillCustom = QStringLiteral("#cfe8d5");
		QVERIFY2(colorPixels(settings, QColor(QStringLiteral("#cfe8d5"))) > 500,
			"自定义块体填充应生效");
		settings.diagramBlockFill = QStringLiteral("theme");
		settings.diagramInputBusColor = QStringLiteral("#c0392b");
		settings.diagramInputLineColor = QStringLiteral("#c0392b");
		settings.diagramOutputBusColor = QStringLiteral("#8e44ad");
		settings.diagramOutputLineColor = QStringLiteral("#8e44ad");
		QVERIFY2(colorPixels(settings, QColor(QStringLiteral("#c0392b")), 12) > 20,
			"输入总线/线条应使用自定义红色");
		QVERIFY2(colorPixels(settings, QColor(QStringLiteral("#8e44ad")), 12) > 20,
			"输出总线/线条应使用自定义紫色");
	}

	void moduleDiagramPanUsesGlobalDelta() {
		svedit::diagram::ModuleGraph graph;
		graph.moduleName = QStringLiteral("top");
		graph.file = QStringLiteral("top.sv");
		svedit::diagram::BlockInfo block;
		block.instanceName = QStringLiteral("u_solo");
		block.moduleName = QStringLiteral("leaf");
		graph.blocks.append(block);
		svedit::AppSettings settings;
		svedit::diagram::ModuleDiagramWindow window(graph, settings, QStringLiteral("top"));
		window.resize(520, 420);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 3000);
		auto *scroll = window.findChild<QScrollArea *>(QStringLiteral("moduleDiagramScroll"));
		QVERIFY(scroll);
		QWidget *canvas = scroll->widget();
		QVERIFY(canvas);
		auto *actual = window.findChild<QToolButton *>(
			QStringLiteral("diagramActualSizeButton"));
		QVERIFY(actual);
		QTest::mouseClick(actual, Qt::LeftButton);
		for (int i = 0; i < 12; ++i) {
			QWheelEvent wheel(QPointF(20, 20), QPointF(canvas->mapToGlobal(QPoint(20, 20))),
				QPoint(), QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
				Qt::NoScrollPhase, false);
			QApplication::sendEvent(canvas, &wheel);
		}
		QTest::qWait(50);
		QScrollBar *h = scroll->horizontalScrollBar();
		QScrollBar *v = scroll->verticalScrollBar();
		QVERIFY2(h->maximum() > 120, qPrintable(QString::number(h->maximum())));
		QVERIFY2(v->maximum() > 120, qPrintable(QString::number(v->maximum())));
		h->setValue(h->maximum());
		v->setValue(v->maximum());
		QTest::qWait(20);
		const int originH = h->value();
		const int originV = v->value();
		const QPoint localStart(originH + scroll->viewport()->width() - 12,
			originV + scroll->viewport()->height() - 12);
		const QPoint globalStart = canvas->mapToGlobal(localStart);
		QMouseEvent press(QEvent::MouseButtonPress, QPointF(localStart),
			QPointF(globalStart), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(canvas, &press);
		for (int step = 1; step <= 4; ++step) {
			const QPoint global = globalStart + QPoint(step * 20, step * 15);
			const QPoint local = canvas->mapFromGlobal(global);
			QMouseEvent move(QEvent::MouseMove, QPointF(local), QPointF(global),
				Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
			QApplication::sendEvent(canvas, &move);
			QCOMPARE(h->value(), originH - step * 20);
			QCOMPARE(v->value(), originV - step * 15);
		}
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(localStart),
			QPointF(globalStart), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
		QApplication::sendEvent(canvas, &release);
	}

	void moduleDiagramSummaryLivesInStatusBarHint() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("hint.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module top(input logic clk, input logic din, output logic dout);\n"
				"  assign dout = din;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int modulePos = bytes.indexOf("module top");
		QVERIFY(modulePos >= 0);
		QVERIFY(QMetaObject::invokeMethod(editor, "drawModuleDiagramRequested",
			Q_ARG(QString, QStringLiteral("top")), Q_ARG(int, modulePos)));
		svedit::diagram::ModuleDiagramWindow *diagram = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &diagram] {
			diagram = window.findChild<svedit::diagram::ModuleDiagramWindow *>();
			return diagram != nullptr;
		})(), 3000);
		QTest::qWait(80);

		// 画布不再显示“只读快照”和整行摘要；信息改由状态栏提示按钮承载。
		for (QLabel *label : diagram->findChildren<QLabel *>()) {
			QVERIFY(label->text() != QStringLiteral("只读快照"));
			QVERIFY(!label->text().contains(QStringLiteral("单击方块：输入")));
		}
		QVERIFY(!diagram->summaryLines().isEmpty());

		auto *hint = window.findChild<QToolButton *>(QStringLiteral("syntaxHintButton"));
		QVERIFY(hint);
		QVERIFY(hint->isVisible());
		QCOMPARE(hint->text(), QStringLiteral("提示"));
		QVERIFY2(hint->toolTip().contains(
			QStringLiteral("单击方块：输入 → 输出 → 双向 → 复位")), qPrintable(hint->toolTip()));

		// 提示按钮常显；切到源码页签后改为 HDL 提示，不再隐藏。
		auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("editorTabs"));
		QVERIFY(tabs);
		tabs->setCurrentWidget(editor);
		QTest::qWait(50);
		QVERIFY(hint->isVisible());
		QVERIFY2(hint->toolTip().contains(QStringLiteral("HDL")), qPrintable(hint->toolTip()));
		tabs->setCurrentWidget(diagram);
		QTest::qWait(50);
		QVERIFY(hint->isVisible());
		QVERIFY2(hint->toolTip().contains(
			QStringLiteral("单击方块：输入 → 输出 → 双向 → 复位")), qPrintable(hint->toolTip()));

		// 点击提示：弹层列出摘要、循环高亮与退出方式。
		QStringList popupLines;
		QTimer::singleShot(50, [&popupLines] {
			if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
				for (QAction *action : menu->actions()) {
					if (!action->text().isEmpty())
						popupLines << action->text();
				}
				menu->close();
			}
		});
		QTest::mouseClick(hint, Qt::LeftButton);
		QTest::qWait(50);
		const QString popupText = popupLines.join(QLatin1Char('\n'));
		QVERIFY2(popupText.contains(QStringLiteral("单击方块：输入 → 输出 → 双向 → 复位")),
			qPrintable(popupText));
		QVERIFY2(popupText.contains(QStringLiteral("Esc 或点击画布空白处退出")),
			qPrintable(popupText));
	}

	static svedit::diagram::ModuleGraph focusFixture() {
		using namespace svedit::diagram;
		ModuleGraph graph;
		graph.moduleName = QStringLiteral("top");
		graph.file = QStringLiteral("top.sv");
		const auto addTopPort = [&graph](const QString &name, const QString &direction) {
			PortInfo port;
			port.name = name;
			port.direction = direction;
			graph.topPorts.append(port);
		};
		addTopPort(QStringLiteral("clk"), QStringLiteral("input"));
		addTopPort(QStringLiteral("din"), QStringLiteral("input"));
		addTopPort(QStringLiteral("dout"), QStringLiteral("output"));
		const auto addBlock = [&graph](const QString &name, const QStringList &ins,
			const QStringList &outs) {
			BlockInfo block;
			block.instanceName = name;
			block.moduleName = name;
			for (const QString &portName : ins) {
				PortInfo port;
				port.name = portName;
				port.direction = QStringLiteral("input");
				block.ports.append(port);
			}
			for (const QString &portName : outs) {
				PortInfo port;
				port.name = portName;
				port.direction = QStringLiteral("output");
				block.ports.append(port);
			}
			graph.blocks.append(block);
		};
		addBlock(QStringLiteral("u_a"), {QStringLiteral("clk"), QStringLiteral("din"),
			QStringLiteral("i1"), QStringLiteral("i2")},
			{QStringLiteral("q1"), QStringLiteral("q2")});
		addBlock(QStringLiteral("u_b"), {QStringLiteral("clk"), QStringLiteral("d1"),
			QStringLiteral("d2")}, {QStringLiteral("dout")});
		addBlock(QStringLiteral("u_c"), {QStringLiteral("clk")},
			{QStringLiteral("p1"), QStringLiteral("p2")});
		const auto link = [&graph](int block, const QString &port, const QString &net,
			bool input, bool output) {
			ConnectionInfo connection;
			connection.block = block;
			connection.port = port;
			connection.net = net;
			connection.parentSignal = net;
			connection.childInput = input;
			connection.childOutput = output;
			graph.connections.append(connection);
		};
		link(0, QStringLiteral("din"), QStringLiteral("din"), true, false);
		link(0, QStringLiteral("i1"), QStringLiteral("p1"), true, false);
		link(0, QStringLiteral("i2"), QStringLiteral("p2"), true, false);
		link(2, QStringLiteral("p1"), QStringLiteral("p1"), false, true);
		link(2, QStringLiteral("p2"), QStringLiteral("p2"), false, true);
		link(0, QStringLiteral("q1"), QStringLiteral("q1"), false, true);
		link(0, QStringLiteral("q2"), QStringLiteral("q2"), false, true);
		link(1, QStringLiteral("d1"), QStringLiteral("q1"), true, false);
		link(1, QStringLiteral("d2"), QStringLiteral("q2"), true, false);
		link(1, QStringLiteral("dout"), QStringLiteral("dout"), false, true);
		return graph;
	}

	void moduleDiagramClickFocusCycle() {
		svedit::AppSettings settings;
		svedit::diagram::ModuleDiagramWindow window(focusFixture(), settings,
			QStringLiteral("top"));
		window.resize(1400, 900);
		window.show();
		QTRY_VERIFY_WITH_TIMEOUT(window.isVisible(), 3000);
		QTest::qWait(50);

		// 摘要与“只读快照”都已移出画布，改由状态栏提示按钮承载。
		for (QLabel *label : window.findChildren<QLabel *>()) {
			QVERIFY(!label->text().contains(QStringLiteral("单击方块：输入")));
			QVERIFY(label->text() != QStringLiteral("只读快照"));
		}
		QVERIFY(!window.summaryLines().isEmpty());
		// 隐藏时钟/复位按钮已移除。
		for (QToolButton *button : window.findChildren<QToolButton *>())
			QVERIFY(button->text() != QStringLiteral("隐藏时钟/复位"));

		auto *scroll = window.findChild<QScrollArea *>(QStringLiteral("moduleDiagramScroll"));
		QVERIFY(scroll);
		QWidget *canvas = scroll->widget();
		QVERIFY(canvas);
		auto *actual = window.findChild<QToolButton *>(
			QStringLiteral("diagramActualSizeButton"));
		QVERIFY(actual);
		QTest::mouseClick(actual, Qt::LeftButton);
		QTest::qWait(50);

		const auto hoverAt = [canvas](int x, int y) {
			QMouseEvent move(QEvent::MouseMove, QPointF(x, y), Qt::NoButton,
				Qt::NoButton, Qt::NoModifier);
			QApplication::sendEvent(canvas, &move);
		};
		const auto clickAt = [canvas](const QPoint &point) {
			QMouseEvent press(QEvent::MouseButtonPress, QPointF(point), Qt::LeftButton,
				Qt::LeftButton, Qt::NoModifier);
			QMouseEvent release(QEvent::MouseButtonRelease, QPointF(point), Qt::LeftButton,
				Qt::NoButton, Qt::NoModifier);
			QApplication::sendEvent(canvas, &press);
			QApplication::sendEvent(canvas, &release);
			QApplication::processEvents();
		};
		const auto grab = [canvas, &hoverAt] {
			hoverAt(2, 2);
			QApplication::processEvents();
			return canvas->grab().toImage().convertToFormat(QImage::Format_ARGB32);
		};

		// 找一块方块内部的点：悬停提示带“入 · ”。
		QPoint blockPoint(-1, -1);
		for (int y = 30; y < canvas->height() && blockPoint.x() < 0; y += 8) {
			for (int x = 30; x < canvas->width(); x += 8) {
				hoverAt(x, y);
				if (!canvas->toolTip().contains(QStringLiteral("u_a"))
					|| !canvas->toolTip().contains(QStringLiteral("入 · ")))
					continue;
				blockPoint = QPoint(x, y);
				break;
			}
		}
		QVERIFY2(blockPoint.x() >= 0, qPrintable(QStringLiteral(
			"canvas %1x%2").arg(canvas->width()).arg(canvas->height())));

		const QImage base = grab();
		clickAt(blockPoint);
		const QImage inputs = grab();
		QVERIFY(inputs != base);
		clickAt(blockPoint);
		const QImage outputs = grab();
		QVERIFY(outputs != base);
		QVERIFY(outputs != inputs);
		clickAt(blockPoint);
		const QImage both = grab();
		QVERIFY(both != base);
		QVERIFY(both != inputs);
		QVERIFY(both != outputs);
		clickAt(blockPoint);
		QCOMPARE(grab(), base);

		// Esc 立即恢复。
		clickAt(blockPoint);
		QVERIFY(grab() != base);
		canvas->setFocus();
		QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
		QApplication::sendEvent(canvas, &escape);
		QApplication::processEvents();
		QCOMPARE(grab(), base);

		// 不再自动复位：静置 5 秒仍保持高亮，单击空白处才退出。
		clickAt(blockPoint);
		const QImage held = grab();
		QTest::qWait(5200);
		QCOMPARE(grab(), held);
		clickAt(QPoint(4, 4));
		QCOMPARE(grab(), base);
	}

	void moduleDiagramRefineRendersBlocks() {
		svedit::AppSettings settings;
		settings.diagramScheme = QStringLiteral("refine");
		svedit::diagram::ModuleDiagramWindow window(focusFixture(), settings,
			QStringLiteral("top"));
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.isVisible());
		QTest::qWait(50);
		auto *scroll = window.findChild<QScrollArea *>(QStringLiteral("moduleDiagramScroll"));
		QVERIFY(scroll);
		QWidget *canvas = scroll->widget();
		QVERIFY(canvas);
		auto *actual = window.findChild<QToolButton *>(
			QStringLiteral("diagramActualSizeButton"));
		QVERIFY(actual);
		QTest::mouseClick(actual, Qt::LeftButton);
		QTest::qWait(30);
		bool found = false;
		for (int y = 30; y < canvas->height() && !found; y += 8) {
			for (int x = 30; x < canvas->width(); x += 8) {
				QMouseEvent move(QEvent::MouseMove, QPointF(x, y), Qt::NoButton,
					Qt::NoButton, Qt::NoModifier);
				QApplication::sendEvent(canvas, &move);
				if (canvas->toolTip().contains(QStringLiteral("入 · "))) {
					found = true;
					break;
				}
			}
		}
		QVERIFY(found);
	}

	void moduleDiagramFilterLivesInDock() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("diagram.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module top(input logic clk, input logic [7:0] din, output logic [7:0] dout);\n"
				"  logic [7:0] mid;\n"
				"  assign mid = din;\n"
				"  u_a u_a(.clk(clk), .din(din), .dout(mid));\n"
				"  u_b u_b(.clk(clk), .din(mid), .dout(dout));\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1400, 900);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int start = bytes.indexOf("din");
		QVERIFY(start >= 0);
		editor->send(SCI_SETSEL, static_cast<uptr_t>(start), static_cast<sptr_t>(start + 3));
		editor->setFocus();
		QTest::qWait(20);
		QAction *add = window.findChild<QAction *>(QStringLiteral("actionAddToDiagram"));
		QVERIFY(add);
		add->trigger();
		QTRY_VERIFY_WITH_TIMEOUT(window.findChild<
			svedit::diagram::ModuleDiagramWindow *>() != nullptr, 3000);
		auto *diagram = window.findChild<svedit::diagram::ModuleDiagramWindow *>();
		QVERIFY(diagram);

		auto *dock = window.findChild<QDockWidget *>(QStringLiteral("diagramDock"));
		QVERIFY(dock);
		QTRY_VERIFY_WITH_TIMEOUT(dock->isVisible(), 3000);
		QVERIFY(dock->allowedAreas() & Qt::LeftDockWidgetArea);
		// 面板属于侧栏，不是画布页的一部分。
		QLineEdit *moduleSearch = nullptr;
		for (QLineEdit *edit : window.findChildren<QLineEdit *>()) {
			if (edit->placeholderText().contains(QStringLiteral("搜索子模块")))
				moduleSearch = edit;
		}
		QVERIFY(moduleSearch);
		QVERIFY(dock->isAncestorOf(moduleSearch));
		QVERIFY(!diagram->isAncestorOf(moduleSearch));

		// 切回文档页签时侧栏让位；再切回模块图恢复。
		auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("editorTabs"));
		QVERIFY(tabs);
		tabs->setCurrentWidget(editor);
		QTest::qWait(50);
		QVERIFY(!dock->isVisible());
		tabs->setCurrentWidget(diagram);
		QTRY_VERIFY_WITH_TIMEOUT(dock->isVisible(), 3000);
	}

	void moduleDiagramGridSchemeRenders() {
		svedit::AppSettings settings;
		settings.diagramScheme = QStringLiteral("grid");
		svedit::diagram::ModuleDiagramWindow window(focusFixture(), settings,
			QStringLiteral("top"));
		window.resize(1400, 900);
		window.show();
		QVERIFY(window.isVisible());
		QTest::qWait(80);
		auto *scroll = window.findChild<QScrollArea *>(QStringLiteral("moduleDiagramScroll"));
		QVERIFY(scroll);
		QWidget *canvas = scroll->widget();
		QVERIFY(canvas);
		auto *actual = window.findChild<QToolButton *>(
			QStringLiteral("diagramActualSizeButton"));
		QVERIFY(actual);
		QTest::mouseClick(actual, Qt::LeftButton);
		QTest::qWait(30);
		bool found = false;
		for (int y = 30; y < canvas->height() && !found; y += 8) {
			for (int x = 30; x < canvas->width(); x += 8) {
				QMouseEvent move(QEvent::MouseMove, QPointF(x, y), Qt::NoButton,
					Qt::NoButton, Qt::NoModifier);
				QApplication::sendEvent(canvas, &move);
				if (canvas->toolTip().contains(QStringLiteral("入 · "))) {
					found = true;
					break;
				}
			}
		}
		QVERIFY2(found, "网格精修画布应显示子模块方块");
		canvas->grab().save(QStringLiteral("/tmp/grid-scheme-canvas.png"));
	}

	void moduleDiagramChildBlockOpensAcrossFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		const auto write = [&root](const QString &name, const QString &text) {
			QFile out(QDir(root).filePath(name));
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write(text.toUtf8());
		};
		write(QStringLiteral("top.sv"),
			QStringLiteral("module top(input logic clk, input logic [7:0] din,"
				" output logic [7:0] dout);\n"
				"  logic [7:0] mid;\n"
				"  leaf_a u_a(.din(din), .q(mid));\n"
				"  leaf_b u_b(.d(mid), .dout(dout));\n"
				"endmodule\n"));
		write(QStringLiteral("leaf.sv"),
			QStringLiteral("module leaf_a(input logic [7:0] din, output logic [7:0] q);\n"
				"  assign q = din;\n"
				"endmodule\n"
				"module leaf_b(input logic [7:0] d, output logic [7:0] dout);\n"
				"  assign dout = d;\n"
				"endmodule\n"));
		write(QStringLiteral("files.f"), QStringLiteral("top.sv\nleaf.sv\n"));
		write(QStringLiteral("demo.svedit-project"),
			QStringLiteral("-name demo\n-base %1\n-workspace %1\n-f files.f\n").arg(root));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("demo.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("top.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int start = bytes.indexOf("din");
		QVERIFY(start >= 0);
		editor->send(SCI_SETSEL, static_cast<uptr_t>(start), static_cast<sptr_t>(start + 3));
		editor->setFocus();
		QTest::qWait(20);
		QAction *add = window.findChild<QAction *>(QStringLiteral("actionAddToDiagram"));
		QVERIFY(add);
		add->trigger();
		QTRY_VERIFY_WITH_TIMEOUT(window.findChild<
			svedit::diagram::ModuleDiagramWindow *>() != nullptr, 3000);
		auto *top = window.findChild<svedit::diagram::ModuleDiagramWindow *>();
		QVERIFY(top);
		QCOMPARE(top->moduleName(), QStringLiteral("top"));

		// 模拟画布右键“绘制此模块的模块图”：实例 u_a 在 top.sv，定义在 leaf.sv。
		QVERIFY(QMetaObject::invokeMethod(top, "moduleActivated",
			Q_ARG(QString, QStringLiteral("leaf_a")),
			Q_ARG(QString, QDir(root).filePath(QStringLiteral("top.sv"))),
			Q_ARG(int, 3)));
		QTRY_VERIFY_WITH_TIMEOUT(([&window] {
			for (auto *candidate : window.findChildren<
				svedit::diagram::ModuleDiagramWindow *>()) {
				if (candidate->moduleName() == QStringLiteral("leaf_a"))
					return true;
			}
			return false;
		})(), 3000);
		svedit::diagram::ModuleDiagramWindow *child = nullptr;
		for (auto *candidate : window.findChildren<
			svedit::diagram::ModuleDiagramWindow *>()) {
			if (candidate->moduleName() == QStringLiteral("leaf_a"))
				child = candidate;
		}
		QVERIFY(child);
		QCOMPARE(QFileInfo(child->file()).fileName(), QStringLiteral("leaf.sv"));
	}

	void moduleDiagramMenusResolveModuleAndInstance() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("tree.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module leaf_a(input logic clk, input logic [7:0] din,"
				" output logic [7:0] q1, output logic [7:0] q2);\n"
				"  assign q1 = din;\n"
				"  assign q2 = din;\n"
				"endmodule\n"
				"module leaf_b(input logic clk, input logic [7:0] d1, input logic [7:0] d2,"
				" output logic [7:0] dout);\n"
				"  assign dout = d1 | d2;\n"
				"endmodule\n"
				"module top(input logic clk, input logic [7:0] din, output logic [7:0] dout);\n"
				"  logic [7:0] q1, q2;\n"
				"  leaf_a u_a(.clk(clk), .din(din), .q1(q1), .q2(q2));\n"
				"  leaf_b u_b(.clk(clk), .d1(q1), .d2(q2), .dout(dout));\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();

		const auto diagramFor = [&window](const QString &module) {
			for (auto *candidate : window.findChildren<
				svedit::diagram::ModuleDiagramWindow *>()) {
				if (candidate->moduleName() == module)
					return candidate;
			}
			return static_cast<svedit::diagram::ModuleDiagramWindow *>(nullptr);
		};

		// 源码右键：实例名 u_a → 打开 leaf_a（从实例展开）。
		const int instancePos = bytes.indexOf(" u_a(") + 1;
		QVERIFY(instancePos > 0);
		QVERIFY(QMetaObject::invokeMethod(editor, "drawModuleDiagramRequested",
			Q_ARG(QString, QStringLiteral("u_a")), Q_ARG(int, instancePos)));
		QTRY_VERIFY_WITH_TIMEOUT(diagramFor(QStringLiteral("leaf_a")) != nullptr, 3000);

		// 源码右键：模块定义名 leaf_a → 复用同一页签。
		const int modulePos = bytes.indexOf("module leaf_a");
		QVERIFY(modulePos >= 0);
		QVERIFY(QMetaObject::invokeMethod(editor, "drawModuleDiagramRequested",
			Q_ARG(QString, QStringLiteral("leaf_a")), Q_ARG(int, modulePos)));
		QTest::qWait(50);
		int leafWindows = 0;
		for (auto *candidate : window.findChildren<svedit::diagram::ModuleDiagramWindow *>()) {
			if (candidate->moduleName() == QStringLiteral("leaf_a"))
				++leafWindows;
		}
		QCOMPARE(leafWindows, 1);

		// 非模块/实例名（端口 clk）不打开新页签。
		const int before = window.findChildren<svedit::diagram::ModuleDiagramWindow *>().size();
		const int portPos = bytes.indexOf("input logic clk");
		QVERIFY(portPos >= 0);
		QVERIFY(QMetaObject::invokeMethod(editor, "drawModuleDiagramRequested",
			Q_ARG(QString, QStringLiteral("clk")), Q_ARG(int, portPos)));
		QTest::qWait(50);
		QCOMPARE(window.findChildren<svedit::diagram::ModuleDiagramWindow *>().size(), before);

		// 大纲右键：实例项从实例展开（u_b → leaf_b）。先切回文档页签，
		// 让“当前文件”回退解析可用（真实使用中项目索引已有定义）。
		if (auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("editorTabs")))
			tabs->setCurrentWidget(editor);
		QTest::qWait(30);
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline);
		QVERIFY(QMetaObject::invokeMethod(outline, "drawModuleDiagramRequested",
			Q_ARG(QString, QStringLiteral("leaf_b")),
			Q_ARG(QString, QStringLiteral("u_b")), Q_ARG(bool, true)));
		QTRY_VERIFY_WITH_TIMEOUT(diagramFor(QStringLiteral("leaf_b")) != nullptr, 3000);
	}

	void moduleDiagramSidebarHasImplicitCategory() {
		svedit::AppSettings settings;
		svedit::diagram::ModuleGraph graph = focusFixture();
		auto addSignal = [&graph](const QString &name, const QString &direction,
			bool topPort, bool implicit) {
			svedit::diagram::SignalInfo signal;
			signal.name = name;
			signal.kind = implicit ? QStringLiteral("implicit")
				: (topPort ? QStringLiteral("port") : QStringLiteral("declaration"));
			signal.direction = direction;
			signal.topPort = topPort;
			signal.structural = true;
			signal.implicitNet = implicit;
			graph.signalList.append(signal);
			if (implicit)
				graph.implicitSignals.insert(name);
		};
		addSignal(QStringLiteral("clk"), QStringLiteral("input"), true, false);
		addSignal(QStringLiteral("dout"), QStringLiteral("output"), true, false);
		addSignal(QStringLiteral("mid"), QString(), false, false);
		addSignal(QStringLiteral("CDEF_E2P_MBYIDX"), QString(), false, true);

		svedit::diagram::ModuleDiagramWindow window(graph, settings, QStringLiteral("top"));
		window.resize(1400, 900);
		window.show();
		QVERIFY(window.isVisible());
		QTest::qWait(50);

		auto headerFor = [&window](const QString &key) {
			return window.findChild<QToolButton *>(
				QStringLiteral("signalGroup_%1_header").arg(key));
		};
		QToolButton *input = headerFor(QStringLiteral("input"));
		QToolButton *output = headerFor(QStringLiteral("output"));
		QToolButton *implicit = headerFor(QStringLiteral("implicit"));
		QToolButton *internal = headerFor(QStringLiteral("internal"));
		QVERIFY(input && output && implicit && internal);
		// 分类顺序按侧栏布局里的行号判定（像素位置在离屏环境下还没算完）：
		// 输入 → 输出 → 隐式 → 内部信号（隐式排在内部信号前，和大纲同一理由）
		auto rowInLayout = [](QToolButton *header) {
			QWidget *parent = header->parentWidget();
			QLayout *layout = parent ? parent->layout() : nullptr;
			return layout ? layout->indexOf(header) : -1;
		};
		const int inputRow = rowInLayout(input);
		const int outputRow = rowInLayout(output);
		const int implicitRow = rowInLayout(implicit);
		const int internalRow = rowInLayout(internal);
		QVERIFY2(inputRow >= 0 && inputRow < outputRow && outputRow < implicitRow
			&& implicitRow < internalRow,
			qPrintable(QStringLiteral("顺序 %1/%2/%3/%4").arg(inputRow).arg(outputRow)
				.arg(implicitRow).arg(internalRow)));
		QVERIFY2(implicit->text().contains(QStringLiteral("隐式 (1)")),
			qPrintable(implicit->text()));
		// 组名用提示档的文字口径色（不是黑色，也不是错误红）
		const QString notice = svedit::semanticColorHtml(svedit::SemanticTier::Notice);
		QVERIFY2(implicit->styleSheet().contains(notice), qPrintable(implicit->styleSheet()));
		QVERIFY(notice != svedit::semanticMarkColorHtml(svedit::SemanticTier::Error));

		auto *body = window.findChild<QWidget *>(QStringLiteral("signalGroup_implicit_body"));
		QVERIFY(body != nullptr);
		QCOMPARE(body->findChildren<QCheckBox *>().size(), 1);
		auto *count = window.findChild<QLabel *>(QStringLiteral("signalCountLabel"));
		QVERIFY(count != nullptr);
		const int before = count->text().section(QLatin1Char('/'), 0, 0).trimmed().toInt();
		body->findChildren<QCheckBox *>().first()->click();
		QTest::qWait(50);
		const int after = window.findChild<QLabel *>(QStringLiteral("signalCountLabel"))
			->text().section(QLatin1Char('/'), 0, 0).trimmed().toInt();
		QVERIFY2(after == before - 1,
			qPrintable(QStringLiteral("取消勾选隐式线网后图上路数应从 %1 降到 %2").arg(before).arg(after)));
	}

	void moduleDiagramSidebarLayoutSection() {
		svedit::AppSettings settings;
		svedit::diagram::ModuleGraph graph = focusFixture();
		const auto addSignal = [&graph](const QString &name, const QString &direction,
			bool topPort) {
			svedit::diagram::SignalInfo signal;
			signal.name = name;
			signal.kind = topPort ? QStringLiteral("port") : QStringLiteral("declaration");
			signal.direction = direction;
			signal.topPort = topPort;
			signal.structural = true;
			graph.signalList.append(signal);
		};
		addSignal(QStringLiteral("clk"), QStringLiteral("input"), true);
		addSignal(QStringLiteral("dout"), QStringLiteral("output"), true);
		addSignal(QStringLiteral("n1"), QStringLiteral("input"), false);
		svedit::diagram::ModuleDiagramWindow window(graph, settings,
			QStringLiteral("top"));
		window.resize(1400, 900);
		window.show();
		QVERIFY(window.isVisible());
		QTest::qWait(50);

		auto *scheme = window.findChild<QToolButton *>(
			QStringLiteral("diagramSchemeButton"));
		QVERIFY(scheme);
		// 方案与"配色/重新生成"同一套扁平样式：整颗按钮点开菜单，箭头写进文字。
		QCOMPARE(scheme->popupMode(), QToolButton::InstantPopup);
		QVERIFY(scheme->autoRaise());
		QVERIFY(scheme->menu());
		const QList<QAction *> schemeActions = scheme->menu()->actions();
		QCOMPARE(schemeActions.size(), 4);
		QCOMPARE(scheme->text(), QStringLiteral("快速 ▾"));
		const QStringList schemeLabels = {QStringLiteral("快速"), QStringLiteral("简修"),
			QStringLiteral("深修"), QStringLiteral("网格")};
		for (int i = 0; i < schemeLabels.size(); ++i) {
			QCOMPARE(schemeActions.at(i)->text(), schemeLabels.at(i));
			QVERIFY2(schemeActions.at(i)->isCheckable(),
				"方案菜单项必须可勾选，否则看不出当前所选");
		}
		QVERIFY(schemeActions.at(0)->isChecked());

		QCheckBox *titleInside = nullptr;
		QCheckBox *adaptive = nullptr;
		QCheckBox *remember = nullptr;
		for (QCheckBox *check : window.findChildren<QCheckBox *>()) {
			if (check->text() == QStringLiteral("标题内置"))
				titleInside = check;
			else if (check->text() == QStringLiteral("自适应高"))
				adaptive = check;
			else if (check->text() == QStringLiteral("记住选项"))
				remember = check;
		}
		QVERIFY(titleInside);
		QVERIFY(adaptive);
		QVERIFY(remember);
		QVERIFY(remember->isChecked());
		QVERIFY(adaptive->isEnabled());

		QSignalSpy optionsSpy(&window,
			&svedit::diagram::ModuleDiagramWindow::layoutSettingsRequested);
		titleInside->setChecked(true);
		QCOMPARE(optionsSpy.count(), 1);
		QCOMPARE(optionsSpy.at(0).at(0).toString(), QStringLiteral("fast"));
		QCOMPARE(optionsSpy.at(0).at(1).toBool(), true);
		QCOMPARE(optionsSpy.at(0).at(3).toBool(), true);

		schemeActions.at(3)->trigger();
		QCOMPARE(scheme->text(), QStringLiteral("网格 ▾"));
		QVERIFY(!schemeActions.at(0)->isChecked());
		QVERIFY(schemeActions.at(3)->isChecked());
		QVERIFY(!adaptive->isEnabled());
		QCOMPARE(optionsSpy.last().at(0).toString(), QStringLiteral("grid"));

		QToolButton *regen = nullptr;
		for (QToolButton *button : window.findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("重新生成"))
				regen = button;
		}
		QVERIFY(regen);

		schemeActions.at(0)->trigger();
		QVERIFY(adaptive->isEnabled());
		QCOMPARE(optionsSpy.last().at(0).toString(), QStringLiteral("fast"));

		// 选项只待应用；点“重新生成”后才更新框图并发出通知。
		QSignalSpy noticeSpy(&window,
			&svedit::diagram::ModuleDiagramWindow::noticeRequested);
		schemeActions.at(1)->trigger();
		titleInside->setChecked(true);
		adaptive->setChecked(true);
		noticeSpy.clear();
		regen->click();
		QCOMPARE(regen->text(), QStringLiteral("生成中（100%）"));
		QVERIFY(!regen->isEnabled());
		QVERIFY(!noticeSpy.isEmpty());
		QTRY_COMPARE_WITH_TIMEOUT(regen->text(), QStringLiteral("重新生成"), 1500);
		QVERIFY(regen->isEnabled());
		QVERIFY(noticeSpy.last().at(0).toString().contains(QStringLiteral("简修")));
		QVERIFY(noticeSpy.last().at(0).toString().contains(QStringLiteral("标题内置")));
		QVERIFY(noticeSpy.last().at(0).toString().contains(QStringLiteral("自适应高")));
		const QString summary = window.summaryLines().join(QStringLiteral(" · "));
		QVERIFY2(summary.contains(QStringLiteral("简修")), qPrintable(summary));
		QVERIFY2(summary.contains(QStringLiteral("标题内置")), qPrintable(summary));
		QVERIFY2(summary.contains(QStringLiteral("自适应高")), qPrintable(summary));

		// 侧栏搜索支持正则：u_a|u_c 命中两个子模块，u_b 隐藏。
		QLineEdit *moduleSearch = nullptr;
		for (QLineEdit *edit : window.findChildren<QLineEdit *>()) {
			if (edit->placeholderText().contains(QStringLiteral("搜索子模块")))
				moduleSearch = edit;
		}
		QVERIFY(moduleSearch);
		moduleSearch->setText(QStringLiteral("^u_a$|^u_c$"));
		QTest::qWait(20);
		const auto visibleBlockRows = [&window, moduleSearch] {
			// 面板可能由侧栏托管（不在窗口布局里）：按“面板显示时是否可见”判断。
			QWidget *filter = moduleSearch;
			while (filter->parentWidget() && filter->parentWidget() != &window)
				filter = filter->parentWidget();
			QStringList names;
			for (QCheckBox *check : window.findChildren<QCheckBox *>()) {
				const QString text = check->text();
				if ((text == QStringLiteral("u_a") || text == QStringLiteral("u_b")
						|| text == QStringLiteral("u_c"))
					&& check->isVisibleTo(filter)) {
					names.append(text);
				}
			}
			names.sort();
			return names;
		};
		QCOMPARE(visibleBlockRows(), QStringList({QStringLiteral("u_a"), QStringLiteral("u_c")}));
		// `*` 视同 `.*`：*_a 只命中 u_a。
		moduleSearch->setText(QStringLiteral("*_a"));
		QTest::qWait(20);
		QCOMPARE(visibleBlockRows(), QStringList({QStringLiteral("u_a")}));
		moduleSearch->setText(QString());
		QTest::qWait(100);
		QCOMPARE(visibleBlockRows().size(), 3);

		// 搜索框右端小三角与滚轮都能弹出/关闭搜索历史。
		QAction *historyButton = nullptr;
		for (QAction *action : moduleSearch->actions()) {
			if (action->objectName() == QStringLiteral("moduleSearchHistoryButton"))
				historyButton = action;
		}
		QVERIFY(historyButton);
		moduleSearch->setText(QStringLiteral("u_a_history_unique"));
		historyButton->trigger();
		QMenu *historyMenu = window.findChild<QMenu *>(
			QStringLiteral("moduleSearchHistoryMenu"));
		QVERIFY(historyMenu);
		QTRY_VERIFY_WITH_TIMEOUT(historyMenu->isVisible(), 1000);
		bool sawHistory = false;
		for (QAction *action : historyMenu->actions()) {
			if (action->text() == QStringLiteral("u_a_history_unique"))
				sawHistory = true;
		}
		QVERIFY(sawHistory);
		historyButton->trigger();
		QTRY_VERIFY_WITH_TIMEOUT(!historyMenu->isVisible(), 1000);
		QWheelEvent wheel(QPointF(10, 10), QPointF(10, 10), QPoint(),
			QPoint(0, 120), Qt::NoButton, Qt::NoModifier,
			Qt::NoScrollPhase, false);
		QApplication::sendEvent(moduleSearch, &wheel);
		QTRY_VERIFY_WITH_TIMEOUT(historyMenu->isVisible(), 1000);
		QTest::qWait(100);
		QApplication::sendEvent(historyMenu, &wheel);
		QTRY_VERIFY_WITH_TIMEOUT(!historyMenu->isVisible(), 1500);
		moduleSearch->setText(QString());
		QTest::qWait(100);
		QCOMPARE(visibleBlockRows().size(), 3);

		// 信号分类折叠：有展开时按钮为“折叠”，全折叠后变“展开”，点击全展开。
		QWidget *filterRoot = moduleSearch;
		while (filterRoot->parentWidget() && filterRoot->parentWidget() != &window)
			filterRoot = filterRoot->parentWidget();
		auto *fold = window.findChild<QToolButton *>(QStringLiteral("signalFoldButton"));
		QVERIFY(fold);
		QCOMPARE(fold->text(), QStringLiteral("折叠"));
		int groupCount = 0;
		for (const QString &key : {QStringLiteral("input"), QStringLiteral("output"),
				QStringLiteral("implicit"), QStringLiteral("internal")}) {
			auto *header = window.findChild<QToolButton *>(
				QStringLiteral("signalGroup_%1_header").arg(key));
			if (!header)
				continue;
			++groupCount;
			header->click();
			QTest::qWait(30);
		}
		QVERIFY(groupCount > 0);
		QCOMPARE(fold->text(), QStringLiteral("展开"));
		QWidget *inputBody = window.findChild<QWidget *>(
			QStringLiteral("signalGroup_input_body"));
		if (inputBody)
			QVERIFY(!inputBody->isVisibleTo(filterRoot));
		fold->click();
		QTest::qWait(30);
		QCOMPARE(fold->text(), QStringLiteral("折叠"));
		inputBody = window.findChild<QWidget *>(QStringLiteral("signalGroup_input_body"));
		if (inputBody)
			QVERIFY(inputBody->isVisibleTo(filterRoot));
		window.grab().save(QStringLiteral("/tmp/sidebar-preview.png"));
	}

	void moduleDiagramShowsSingleNetGraph() {
		using namespace svedit::diagram;
		ModuleGraph graph;
		graph.moduleName = QStringLiteral("top");
		graph.file = QStringLiteral("top.sv");
		const auto addPort = [&graph](const QString &name, const QString &direction) {
			PortInfo port;
			port.name = name;
			port.direction = direction;
			graph.topPorts.append(port);
		};
		addPort(QStringLiteral("din"), QStringLiteral("input"));
		addPort(QStringLiteral("dout"), QStringLiteral("output"));
		const auto addBlock = [&graph](const QString &name, const QStringList &ins,
			const QStringList &outs) {
			BlockInfo block;
			block.instanceName = name;
			block.moduleName = name;
			for (const QString &portName : ins) {
				PortInfo port;
				port.name = portName;
				port.direction = QStringLiteral("input");
				block.ports.append(port);
			}
			for (const QString &portName : outs) {
				PortInfo port;
				port.name = portName;
				port.direction = QStringLiteral("output");
				block.ports.append(port);
			}
			graph.blocks.append(block);
		};
		addBlock(QStringLiteral("u_a"), {QStringLiteral("din")}, {QStringLiteral("mid")});
		addBlock(QStringLiteral("u_b"), {QStringLiteral("mid")}, {QStringLiteral("dout")});
		const auto link = [&graph](int block, const QString &port, const QString &net,
			bool input, bool output) {
			ConnectionInfo connection;
			connection.block = block;
			connection.port = port;
			connection.net = net;
			connection.parentSignal = net;
			connection.childInput = input;
			connection.childOutput = output;
			graph.connections.append(connection);
		};
		link(0, QStringLiteral("din"), QStringLiteral("din"), true, false);
		link(0, QStringLiteral("mid"), QStringLiteral("mid"), false, true);
		link(1, QStringLiteral("mid"), QStringLiteral("mid"), true, false);
		link(1, QStringLiteral("dout"), QStringLiteral("dout"), false, true);

		svedit::AppSettings settings;
		ModuleDiagramWindow window(graph, settings, QStringLiteral("top"));
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.isVisible());
		QTest::qWait(50);
		auto *scroll = window.findChild<QScrollArea *>(QStringLiteral("moduleDiagramScroll"));
		QVERIFY(scroll);
		QWidget *canvas = scroll->widget();
		QVERIFY(canvas);
		auto *actual = window.findChild<QToolButton *>(
			QStringLiteral("diagramActualSizeButton"));
		QVERIFY(actual);
		QTest::mouseClick(actual, Qt::LeftButton);
		QTest::qWait(30);

		// 单根网络也要画出来：ELK 画布上应能找到子模块方块。
		bool found = false;
		for (int y = 30; y < canvas->height() && !found; y += 8) {
			for (int x = 30; x < canvas->width(); x += 8) {
				QMouseEvent move(QEvent::MouseMove, QPointF(x, y), Qt::NoButton,
					Qt::NoButton, Qt::NoModifier);
				QApplication::sendEvent(canvas, &move);
				if (canvas->toolTip().contains(QStringLiteral("入 · "))) {
					found = true;
					break;
				}
			}
		}
		QVERIFY2(found, "只有单根网络的模块图画布不应为空");
	}

	void syntaxHintButtonAppearsForEveryScenario() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString source = QDir(dir.path()).filePath(QStringLiteral("plain.sv"));
		const QString tmpl = QDir(dir.path()).filePath(QStringLiteral("demo.tmpl"));
		const QString yaml = QDir(dir.path()).filePath(QStringLiteral("config.yaml"));
		const QString text = QDir(dir.path()).filePath(QStringLiteral("notes.txt"));
		{
			QFile out(source);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module plain;\nendmodule\n");
		}
		{
			QFile out(tmpl);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module ${name};\nendmodule\n");
		}
		{
			QFile out(yaml);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("key: [1, 2\n");
		}
		{
			QFile out(text);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("plain text\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1180, 760);
		window.show();
		QToolButton *hint = window.findChild<QToolButton *>(
			QStringLiteral("syntaxHintButton"));
		QVERIFY2(hint, "状态栏应有语法提示按钮");
		// 空白页也常显：给出快速开始与通用快捷键。
		QVERIFY(!hint->isHidden());
		QVERIFY2(hint->toolTip().contains(QStringLiteral("快速开始")), qPrintable(hint->toolTip()));
		QStringList popupLines;
		QTimer::singleShot(50, [&popupLines] {
			if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
				for (QAction *action : menu->actions()) {
					if (!action->text().isEmpty())
						popupLines << action->text();
				}
				menu->close();
			}
		});
		QTest::mouseClick(hint, Qt::LeftButton);
		QTest::qWait(50);
		QVERIFY2(popupLines.join(QLatin1Char('\n')).contains(QStringLiteral("快速开始")),
			qPrintable(popupLines.join(QLatin1Char('\n'))));

		// HDL 源码：常显并给出补全/跳转提示与常用结构。
		QVERIFY(window.openPath(source));
		QVERIFY(!hint->isHidden());
		QVERIFY2(hint->toolTip().contains(QStringLiteral("HDL")), qPrintable(hint->toolTip()));
		popupLines.clear();
		QTimer::singleShot(50, [&popupLines] {
			if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
				for (QAction *action : menu->actions()) {
					if (!action->text().isEmpty())
						popupLines << action->text();
				}
				menu->close();
			}
		});
		QTest::mouseClick(hint, Qt::LeftButton);
		QTest::qWait(50);
		const QString hdlPopup = popupLines.join(QLatin1Char('\n'));
		QVERIFY2(hdlPopup.contains(QStringLiteral("Ctrl+Space")), qPrintable(hdlPopup));
		QVERIFY2(hdlPopup.contains(QStringLiteral("always_ff")), qPrintable(hdlPopup));

		QVERIFY(window.openPath(tmpl));
		QVERIFY(!hint->isHidden());
		QVERIFY2(hint->toolTip().contains(QStringLiteral("模板")), qPrintable(hint->toolTip()));

		QVERIFY(window.openPath(yaml));
		QVERIFY(!hint->isHidden());
		QVERIFY2(hint->toolTip().contains(QStringLiteral("YAML")), qPrintable(hint->toolTip()));
		popupLines.clear();
		QTimer::singleShot(50, [&popupLines] {
			if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
				for (QAction *action : menu->actions()) {
					if (!action->text().isEmpty())
						popupLines << action->text();
				}
				menu->close();
			}
		});
		QTest::mouseClick(hint, Qt::LeftButton);
		QTest::qWait(50);
		QVERIFY2(popupLines.join(QLatin1Char('\n')).contains(QStringLiteral("YAML 检查")),
			qPrintable(popupLines.join(QLatin1Char('\n'))));

		QVERIFY(window.openPath(text));
		QVERIFY(!hint->isHidden());
		QVERIFY2(hint->toolTip().contains(QStringLiteral("编辑提示")), qPrintable(hint->toolTip()));
		QVERIFY(window.openPath(source));
		QVERIFY(!hint->isHidden());
		QVERIFY(hint->toolTip().contains(QStringLiteral("HDL")));
	}

	void syntaxHintInsertsProjectOptionOnNewLine() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString fileList = QDir(dir.path()).filePath(QStringLiteral("files.f"));
		{
			QFile out(fileList);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("+incdir+rtl\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1180, 760);
		window.show();
		QVERIFY(window.openPath(fileList));
		QToolButton *hint = window.findChild<QToolButton *>(
			QStringLiteral("syntaxHintButton"));
		QVERIFY(hint);
		QTRY_VERIFY(!hint->isHidden());
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->send(SCI_GOTOPOS, editor->send(SCI_POSITIONFROMLINE, 0)
			+ editor->send(SCI_GETLINEENDPOSITION, 0)
			- editor->send(SCI_POSITIONFROMLINE, 0));
		QTimer::singleShot(50, [] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text().startsWith(QStringLiteral("-f "))) {
					action->trigger();
					menu->close();
					return;
				}
			}
		});
		hint->click();
		QVERIFY2(editor->documentText().contains(QStringLiteral("\n-f ")),
			qPrintable(editor->documentText()));
	}

	void themeUpdatesNativeTooltipPalette() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		AppSettings settings;
		settings.theme = QStringLiteral("sepia");
		SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json"))).save(settings);

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		// 追踪弹窗里的原生提示必须跟随主题，否则米色主题下会回到黑底。
		QCOMPARE(QToolTip::palette().color(QPalette::ToolTipBase),
			QColor(QStringLiteral("#f4ecd8")));
		QCOMPARE(QToolTip::palette().color(QPalette::ToolTipText),
			QColor(QStringLiteral("#3b3228")));
		QVERIFY2(qApp->styleSheet().contains(QStringLiteral("QToolTip")),
			"Qt5 的原生 tooltip 还需要全局样式表才能采用主题底色");
	}

	void anchorActionInEmbeddedOutlineKeepsDockHidden() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("embed-anchor.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module embed_anchor;\n"
				"  logic acc;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(file));
		QAction *embed = window.findChild<QAction *>(QStringLiteral("actionOutlineEmbedded"));
		QVERIFY(embed);
		embed->trigger();
		QVERIFY(embed->isChecked());
		QDockWidget *outlineDock = window.findChild<QDockWidget *>(
			QStringLiteral("outlineDock"));
		QDockWidget *hierarchyDock = window.findChild<QDockWidget *>(
			QStringLiteral("hierarchyDock"));
		QVERIFY(outlineDock);
		QVERIFY(hierarchyDock);
		QVERIFY(outlineDock->isHidden());
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int start = bytes.indexOf("acc;");
		QVERIFY(start >= 0);
		editor->send(SCI_SETSEL, static_cast<uptr_t>(start),
			static_cast<sptr_t>(start + 3));
		QAction *anchor = window.findChild<QAction *>(QStringLiteral("actionAnchorOutline"));
		QVERIFY(anchor);
		anchor->trigger();
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline);
		QTRY_VERIFY_WITH_TIMEOUT(outline->treeWidget()->currentItem() != nullptr, 3000);
		QVERIFY2(outlineDock->isHidden(),
			"大纲嵌入后锚定不应再显示空的 outlineDock");
		QVERIFY2(!hierarchyDock->isHidden(), "锚定时应显示嵌入大纲的层次面板");
	}


	void addFileHeaderUsesCustomTemplateAndDoesNotDuplicate() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString state = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", state.toLocal8Bit());
		const QString templateDir = QDir(state).filePath(QStringLiteral("templates/headers"));
		QVERIFY(QDir().mkpath(templateDir));
		{
			QFile tpl(QDir(templateDir).filePath(QStringLiteral("default.tmpl")));
			QVERIFY(tpl.open(QIODevice::WriteOnly));
			tpl.write("// ${name} | ${date} | ${user}\n");
		}
		const QString file = QDir(dir.path()).filePath(QStringLiteral("header.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module header;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QAction *header = window.findChild<QAction *>(QStringLiteral("actionAddFileHeader"));
		QVERIFY(header);
		QVERIFY(window.mainToolBar()->actions().contains(header));
		header->trigger();
		const QString inserted = editor->documentText();
		QVERIFY2(inserted.startsWith(QStringLiteral("// header |")), qPrintable(inserted));
		QVERIFY(inserted.contains(QStringLiteral("| ")));
		header->trigger();
		QCOMPARE(editor->documentText(), inserted);
		editor->send(SCI_UNDO);
		QCOMPARE(editor->documentText(), QStringLiteral("module header;\nendmodule\n"));
	}

	void systemVerilogDefaultsToGvPerTab() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		MainWindow w;
		w.setRestoreOnStartup(false);
		for (auto name : {"top.sv", "defs.SVH", "legacy.v", "defs.vh", "check.py", "run.sh", "setup.tcl", "notes.md", "notes.txt", "config.yaml"}) {
			QFile f(dir.filePath(name));
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("example\n");
			f.close();
			QVERIFY(w.openPath(f.fileName()));
			auto editor = w.currentEditor();
			const bool sv = !QStringList{"md", "txt", "yaml"}.contains(QFileInfo(name).suffix());
			QCOMPARE(editor->gvimEnabled(), sv);
			if (!sv) continue;
			QCOMPARE(editor->gvimMode(), EditorView::GvimMode::Normal);
			QTest::keyClicks(editor, QStringLiteral("j"));
			QCOMPARE(editor->documentText(), QStringLiteral("example\n"));
			QTest::keyClicks(editor, QStringLiteral(":gvoff"));
			QTest::keyClick(editor, Qt::Key_Return);
			QVERIFY(!editor->gvimEnabled());
		}
		QVERIFY(w.openPath(dir.filePath("top.sv")));
		QVERIFY(!w.currentEditor()->gvimEnabled());
	}
	void gvimSplitAndBlockShortcut() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		for (auto name : {"left.sv", "right.sv"}) {
			QFile file(dir.filePath(name));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("wire a;\nwire b;\n");
			file.close();
			QVERIFY(window.openPath(file.fileName()));
		}
		auto *editor = window.currentEditor();
		editor->setFocus();
		QTRY_COMPARE(QApplication::focusWidget(), editor);
		QTest::keyClick(editor, Qt::Key_V, Qt::ControlModifier);
		QCOMPARE(editor->gvimMode(), EditorView::GvimMode::VisualBlock);
		QTest::keyClicks(editor, "jI//");
		QTest::keyClick(editor, Qt::Key_Escape);
		QCOMPARE(editor->documentText(), QStringLiteral("//wire a;\n//wire b;\n"));
		QTest::keyClicks(editor, ":vsp");
		QTest::keyClick(editor, Qt::Key_Return);
		QCOMPARE(window.editorGroupCount(), 2);
		QTest::keyClicks(editor, ":only");
		QTest::keyClick(editor, Qt::Key_Return);
		QCOMPARE(window.editorGroupCount(), 1);
		QCOMPARE(window.currentEditor(), editor);
		QCOMPARE(editor->documentText(), QStringLiteral("//wire a;\n//wire b;\n"));
	}

	void gvimModeTogglesEditorAndShowsStatusBar() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("gvim.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module gvim;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QAction *gvimOpen = window.findChild<QAction *>(QStringLiteral("actionOpenInGvim"));
		QAction *gvimMode = window.findChild<QAction *>(QStringLiteral("actionGvimMode"));
		QVERIFY(gvimOpen && gvimMode);
		QVERIFY(window.mainToolBar()->actions().contains(gvimMode));
		QCOMPARE(window.mainToolBar()->actions().indexOf(gvimMode),
			window.mainToolBar()->actions().indexOf(gvimOpen) + 1);
		QWidget *bar = window.findChild<QWidget *>(QStringLiteral("gvimStatusBar"));
		QVERIFY(bar);
		QCOMPARE(editor->gvimMode(), EditorView::GvimMode::Normal);
		QVERIFY(gvimMode->isChecked());
		QVERIFY(editor->gvimEnabled());
		QVERIFY(bar->isVisible());
		QLabel *modeLabel = window.findChild<QLabel *>(QStringLiteral("gvimModeLabel"));
		QVERIFY(modeLabel);
		QCOMPARE(modeLabel->text(), QStringLiteral("-- NORMAL --"));

		editor->setFocus();
		QTRY_COMPARE(QApplication::focusWidget(), editor);
		QKeyEvent overrideEvent(QEvent::ShortcutOverride, Qt::Key_L, Qt::ControlModifier);
		QApplication::sendEvent(editor, &overrideEvent);
		QVERIFY2(overrideEvent.isAccepted(), "GV模式应拦截普通 QAction 快捷键");

		QTest::keyClicks(editor, QStringLiteral("i"));
		QCOMPARE(modeLabel->text(), QStringLiteral("-- INSERT --"));
		QTest::keyClicks(editor, QStringLiteral("X"));
		QTest::keyClick(editor, Qt::Key_Escape);
		QCOMPARE(editor->gvimMode(), EditorView::GvimMode::Normal);
		QVERIFY(editor->documentText().startsWith(QStringLiteral("Xmodule")));

		gvimMode->trigger();
		QVERIFY(!editor->gvimEnabled());
		QVERIFY(!bar->isVisible());
		QVERIFY(!gvimMode->isChecked());
	}

	void projectReopenOffersRecentFilesAndPosition() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("proj"));
		QVERIFY(QDir().mkpath(root));
		QStringList body;
		for (int i = 0; i < 80; ++i)
			body << QStringLiteral("// line %1").arg(i + 1);
		const QVector<QPair<QString, QString>> files{
			{ QDir(root).filePath(QStringLiteral("top.sv")),
				QStringLiteral("module top; leaf u(); endmodule\n") },
			{ QDir(root).filePath(QStringLiteral("leaf.sv")),
				QStringLiteral("module leaf; endmodule\n") },
			{ QDir(root).filePath(QStringLiteral("tb.sv")),
				body.join(QLatin1Char('\n')) + QLatin1Char('\n') }};
		for (const auto &pair : files) {
			QFile file(pair.first);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(pair.second.toUtf8());
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral(".svedit-project"));
		QFile projectFile(projectPath);
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name proj\n-base .\n-workspace .\n"
			"-file top.sv\n-file leaf.sv\n-file tb.sv\n-top top\n");
		projectFile.close();

		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			window.resize(1100, 760);
			window.show();
			QString error;
			QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
			QVERIFY(window.openPath(files.at(1).first));
			QVERIFY(window.openPath(files.at(2).first));
			EditorView *editor = window.currentEditor();
			QVERIFY(editor);
			editor->gotoLine(60);
			QTest::qWait(30);
			QAction *closeProjectAction = window.findChild<QAction *>(
				QStringLiteral("actionCloseProject"));
			QVERIFY(closeProjectAction);
			closeProjectAction->trigger();
		}

		const AppSettings saved = SettingsStore(
			QDir(stateDir).filePath(QStringLiteral("settings.json"))).load();
		QCOMPARE(saved.projectFiles.size(), 1);
		const svedit::ProjectFilesState &state = saved.projectFiles.first();
		QCOMPARE(state.files.size(), 3);
		QCOMPARE(state.files.first().path, QFileInfo(files.at(2).first).canonicalFilePath());
		QCOMPARE(state.activeFile, QFileInfo(files.at(2).first).canonicalFilePath());
		QVERIFY(state.activeCaret > 0);

		MainWindow restored;
		restored.setRestoreOnStartup(false);
		restored.resize(1100, 760);
		restored.show();
		auto *answer = new QTimer(&restored);
		answer->setInterval(20);
		QObject::connect(answer, &QTimer::timeout, [answer] {
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *box = qobject_cast<QMessageBox *>(widget);
				if (!box)
					continue;
				for (QAbstractButton *button : box->buttons()) {
					if (button->text().contains(QStringLiteral("打开这些文件"))) {
						button->click();
						answer->stop();
						return;
					}
				}
			}
		});
		answer->start();
		QString error;
		QVERIFY2(restored.openProject(projectPath, &error), qPrintable(error));
		answer->stop();
		QCOMPARE(restored.tabCount(), 3);
		QCOMPARE(QFileInfo(restored.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(files.at(2).first).canonicalFilePath());
		QTest::qWait(20);
		QCOMPARE(restored.currentEditor()->currentLine(), 60);
	}

	void projectRecentFilesKeepConfiguredLimit() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("proj"));
		QVERIFY(QDir().mkpath(root));
		QFile top(QDir(root).filePath(QStringLiteral("top.sv")));
		QVERIFY(top.open(QIODevice::WriteOnly));
		top.write("module top; endmodule\n");
		top.close();
		const QString projectPath = QDir(root).filePath(QStringLiteral(".svedit-project"));
		QFile projectFile(projectPath);
		QVERIFY(projectFile.open(QIODevice::WriteOnly));
		projectFile.write("-name proj\n-base .\n-workspace .\n-file top.sv\n-top top\n");
		projectFile.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QStringList opened;
		for (int i = 0; i < 22; ++i) {
			const QString path = QDir(root).filePath(QStringLiteral("extra%1.sv").arg(i));
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m; endmodule\n");
			file.close();
			QVERIFY(window.openPath(path));
			opened.append(QFileInfo(path).canonicalFilePath());
		}
		QAction *closeProjectAction = window.findChild<QAction *>(
			QStringLiteral("actionCloseProject"));
		QVERIFY(closeProjectAction);
		closeProjectAction->trigger();

		const AppSettings saved = SettingsStore(
			QDir(stateDir).filePath(QStringLiteral("settings.json"))).load();
		QCOMPARE(saved.projectFiles.size(), 1);
		const QVector<svedit::RecentFileEntry> &state = saved.projectFiles.first().files;
		QCOMPARE(state.size(), svedit::recent_files::kProjectRecentFileLimit);
		QCOMPARE(state.first().path, opened.last());
		for (const auto &entry : state)
			QVERIFY(entry.path != opened.at(0) && entry.path != opened.at(1));
	}

	void outlineEmbeddingModeMovesOutlineUnderHierarchy() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QAction *embed = window.findChild<QAction *>(
			QStringLiteral("actionOutlineEmbedded"));
		QVERIFY(embed);
		QVERIFY(!embed->isChecked());
		embed->trigger();
		QVERIFY(embed->isChecked());
		QSplitter *splitter = window.findChild<QSplitter *>(
			QStringLiteral("hierarchyOutlineSplitter"));
		QVERIFY2(splitter != nullptr, "开启后应出现项目层次+大纲的上下分栏");
		QDockWidget *outlineDock = window.findChild<QDockWidget *>(
			QStringLiteral("outlineDock"));
		QVERIFY(outlineDock);
		QVERIFY(outlineDock->isHidden());
		QVERIFY(!outlineDock->toggleViewAction()->isEnabled());
		const AppSettings saved = SettingsStore(
			QDir(stateDir).filePath(QStringLiteral("settings.json"))).load();
		QVERIFY(saved.outlineEmbeddedInHierarchy);

		embed->trigger();
		QVERIFY(!embed->isChecked());
		QVERIFY(window.findChild<QSplitter *>(
			QStringLiteral("hierarchyOutlineSplitter")) == nullptr);
		QVERIFY(outlineDock->toggleViewAction()->isEnabled());
	}

	void fileMenuListsRecentFilesNewestFirst() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString first = QDir(dir.path()).filePath(QStringLiteral("first.sv"));
		const QString second = QDir(dir.path()).filePath(QStringLiteral("second.sv"));
		for (const QString &path : {first, second}) {
			QFile out(path);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module m;\nendmodule\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QMenu *recent = window.recentFilesMenu();
		QVERIFY(recent);
		QVERIFY2(!recent->menuAction()->isVisible(), "没有历史时文件菜单不显示最近打开");
		QVERIFY(window.openPath(first));
		QVERIFY(window.openPath(second));
		QVERIFY(recent->menuAction()->isVisible());

		recent->aboutToShow();
		QCOMPARE(recent->actions().size(), 2);
		const QString canonicalFirst = QFileInfo(first).canonicalFilePath();
		const QString canonicalSecond = QFileInfo(second).canonicalFilePath();
		QCOMPARE(recent->actions().at(0)->data().toString(), canonicalSecond);
		QCOMPARE(recent->actions().at(1)->data().toString(), canonicalFirst);

		QAction *openFirst = recent->actions().at(1);
		openFirst->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			canonicalFirst);
		// 再次点开已打开的文件也回到列表首位
		recent->aboutToShow();
		QCOMPARE(recent->actions().size(), 2);
		QCOMPARE(recent->actions().at(0)->data().toString(), canonicalFirst);
	}

	void gvimFileCommandsSaveAndForceClose() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString first = QDir(dir.path()).filePath(QStringLiteral("first.sv"));
		const QString second = QDir(dir.path()).filePath(QStringLiteral("second.sv"));
		for (const QString &path : {first, second}) {
			QFile out(path);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module m;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(first));
		QVERIFY(window.openPath(second));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		QVERIFY(editor->insertCommittedText(QStringLiteral("// dirty\n")));
		QAction *gvimMode = window.findChild<QAction *>(QStringLiteral("actionGvimMode"));
		QVERIFY(gvimMode);
		QVERIFY(gvimMode->isChecked());
		editor->setFocus();
		QTRY_COMPARE(QApplication::focusWidget(), editor);
		QTest::keyClicks(editor, QStringLiteral(":w"));
		QTest::keyClick(editor, Qt::Key_Return);
		QFile saved(second);
		QVERIFY(saved.open(QIODevice::ReadOnly));
		QVERIFY(saved.readAll().contains("// dirty"));
		QVERIFY(!window.currentDocument()->isDirty());
		QTest::keyClicks(editor, QStringLiteral(":q!"));
		QTest::keyClick(editor, Qt::Key_Return);
		QTRY_COMPARE_WITH_TIMEOUT(window.primaryTabWidget()->count(), 1, 3000);
	}

	void f3InFileTreeOpensCurrentFile() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("project"));
		QVERIFY(QDir().mkpath(root));
		const QString first = QDir(root).filePath(QStringLiteral("first.sv"));
		const QString second = QDir(root).filePath(QStringLiteral("second.sv"));
		for (const QString &path : {first, second}) {
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module m;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		window.setWorkspaceRoot(root);
		QVERIFY(window.openPath(first));
		QTest::qWait(100);

		QVERIFY(window.fileTreePanel()->selectPath(second));
		QTest::qWait(50);
		QTreeView *view = window.fileTreePanel()->findChild<QTreeView *>();
		QVERIFY(view != nullptr);
		view->setFocus();
		QTest::keyClick(view, Qt::Key_F3);
		QTest::qWait(50);
		QVERIFY(window.currentDocument() != nullptr);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("second.sv"));
	}

	void definitionActionJumpsToInstanceModule() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("defs.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module leaf(input a, output y);\n"
				"  assign y = a;\n"
				"endmodule\n"
				"module top(input clk, output dout);\n"
				"  leaf u_leaf(.a(clk), .y(dout));\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);

		editor->setCaretPosition(4, 2); // leaf
		editor->setFocus();
		definition->trigger();
		QCOMPARE(editor->currentLine(), 0);

		editor->setCaretPosition(4, 9); // u_leaf
		definition->trigger();
		QCOMPARE(editor->currentLine(), 0);
	}

	void f3FindsModuleDefinitionAcrossProjectFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("project"));
		QVERIFY(QDir().mkpath(root));
		const QString topPath = QDir(root).filePath(QStringLiteral("top.sv"));
		const QString leafPath = QDir(root).filePath(QStringLiteral("leaf.sv"));
		{
			QFile top(topPath);
			QVERIFY(top.open(QIODevice::WriteOnly));
			top.write("module top; leaf u_leaf (.a(a)); endmodule\n");
		}
		{
			QFile leaf(leafPath);
			QVERIFY(leaf.open(QIODevice::WriteOnly));
			leaf.write("module leaf; endmodule\n");
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral(".svedit-project"));
		{
			QFile projectFile(projectPath);
			QVERIFY(projectFile.open(QIODevice::WriteOnly));
			projectFile.write("-name demo\n-base .\n-workspace .\n"
				"-file top.sv\n-file leaf.sv\n-top top\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(topPath));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);

		editor->setCaretPosition(0, 13); // 模块类型名 leaf
		editor->setFocus();
		definition->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(leafPath).canonicalFilePath());

		QVERIFY(window.openPath(topPath));
		editor = window.currentEditor();
		editor->setCaretPosition(0, 19); // 实例名 u_leaf
		editor->setFocus();
		definition->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(leafPath).canonicalFilePath());
	}

	void signalPathActionOpensGraphTab() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("signal-path.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module leaf(input a, output y);\n"
				"  assign y = a;\n"
				"endmodule\n"
				"module top(input clk, input [7:0] din, output [7:0] dout);\n"
				"  wire [7:0] data;\n"
				"  assign data = din;\n"
				"  always_ff @(posedge clk) data <= data + 1;\n"
				"  leaf u_leaf(.a(clk), .y(dout));\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(5, 9);
		editor->setFocus();

		QAction *pathAction = window.findChild<QAction *>(
			QStringLiteral("actionSignalPath"));
		QVERIFY(pathAction != nullptr);
		QVERIFY(pathAction->shortcut() == QKeySequence(QStringLiteral("Ctrl+Shift+G")));
		pathAction->trigger();
		QTest::qWait(80);

		auto *pathWindow = window.findChild<svedit::SignalPathWindow *>();
		QVERIFY(pathWindow != nullptr);
		QCOMPARE(pathWindow->signal(), QStringLiteral("data"));
		QVERIFY(pathWindow->nodeCount() > 1);
		QTabWidget *tabs = window.primaryTabWidget();
		QVERIFY(tabs != nullptr);
		const int page = tabs->indexOf(pathWindow);
		QVERIFY(page >= 0);
		QCOMPARE(tabs->currentWidget(), pathWindow);
		QVERIFY(window.windowTitle().contains(QStringLiteral("信号路径图")));
		QVERIFY2(tabs->tabText(page).contains(QStringLiteral("信号路径图")),
			qPrintable(tabs->tabText(page)));

		auto *laneButton = pathWindow->findChild<QToolButton *>(
			QStringLiteral("signalPathModeLane"));
		QVERIFY(laneButton != nullptr);
		laneButton->click();
		QCOMPARE(pathWindow->mode(), svedit::SignalPathWindow::Mode::Lanes);

		QAction *closeTab = window.findChild<QAction *>(QStringLiteral("actionCloseTab"));
		QVERIFY(closeTab != nullptr);
		closeTab->trigger();
		QTest::qWait(30);
		QVERIFY(window.findChild<svedit::SignalPathWindow *>() == nullptr);
		QVERIFY(tabs->indexOf(nullptr) < 0);

		pathAction->trigger();
		QTest::qWait(80);
		QVERIFY(window.findChild<svedit::SignalPathWindow *>() != nullptr);
	}

	void historyBackReturnsToPreviousTab() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString first = QDir(dir.path()).filePath(QStringLiteral("first.sv"));
		const QString second = QDir(dir.path()).filePath(QStringLiteral("second.sv"));
		{
			QFile file(first);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module first;\n// 1\n// 2\n// 3\nendmodule\n");
		}
		{
			QFile file(second);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module second;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(first));
		QVERIFY(window.openPath(second));

		QTabWidget *tabs = window.findChild<QTabWidget *>(QStringLiteral("editorTabs"));
		QVERIFY(tabs != nullptr);
		QVERIFY(tabs->count() >= 2);
		tabs->setCurrentIndex(0);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(3, 0);
		QTest::qWait(20);
		tabs->setCurrentIndex(1);
		tabs->setCurrentIndex(0);
		editor->setCaretPosition(3, 0);
		QTest::qWait(20);
		tabs->setCurrentIndex(1);

		QAction *back = window.findChild<QAction *>(QStringLiteral("actionHistoryBack"));
		QVERIFY(back != nullptr);
		QVERIFY(back->isEnabled());
		back->trigger();
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("first.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 3);
	}

	void tracePopupFormalPortMenuJumpsIntoChild() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("formal-menu.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module leaf(input a, output y);\n"
				"  assign y = a;\n"
				"endmodule\n"
				"module top(input clk, input [7:0] din, output [7:0] dout);\n"
				"  wire [7:0] data;\n"
				"  assign data = din;\n"
				"  leaf u_leaf(.a(clk), .y(dout));\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(6, 24);
		editor->setFocus();

		QAction *trace = window.findChild<QAction *>(QStringLiteral("actionTraceDriver"));
		QVERIFY(trace != nullptr);
		auto *button = qobject_cast<QToolButton *>(
			window.mainToolBar()->widgetForAction(trace));
		QVERIFY(button != nullptr);
		QMenu *menu = window.findChild<QMenu *>(QStringLiteral("traceDriverMenu"));
		QVERIFY(menu != nullptr);
		QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));

		QAction *intoChild = nullptr;
		for (QAction *action : menu->actions()) {
			if (action->isSeparator() || !action->isEnabled())
				continue;
			if (action->text().contains(QStringLiteral("leaf ·"))
				&& action->text().contains(QStringLiteral(":2"))) {
				intoChild = action;
				break;
			}
		}
		QVERIFY2(intoChild != nullptr, "弹窗菜单应直接列出 leaf 内部的驱动行");

		intoChild->trigger();
		QTest::qWait(30);
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("y"));
	}

	void outlineAndDimmingFollowConditionals() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("conditional.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("`define USE_B\n"
				"module top;\n"
				"`ifdef USE_B\n"
				"  mod_b u_b ();\n"
				"`else\n"
				"  mod_a u_a ();\n"
				"`endif\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline != nullptr);
		QTreeWidget *tree = outline->treeWidget();
		QCOMPARE(tree->topLevelItemCount(), 1);
		QTreeWidgetItem *group = nullptr;
		for (int i = 0; i < tree->topLevelItem(0)->childCount(); ++i) {
			if (tree->topLevelItem(0)->child(i)->text(0).startsWith(QStringLiteral("子模块")))
				group = tree->topLevelItem(0)->child(i);
		}
		QVERIFY(group != nullptr);
		QCOMPARE(group->childCount(), 1);
		QVERIFY(group->child(0)->text(0).startsWith(QStringLiteral("u_b")));

		QWidget *overlay = window.findChild<QWidget *>(QStringLiteral("conditionalOverlay"));
		QVERIFY(overlay != nullptr);
		QVERIFY2(overlay->isVisible(), "未启用分支存在时应显示淡显覆盖层");
	}

	void includeMacrosDriveConditionalOutline() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		{
			QFile defs(dir.filePath(QStringLiteral("defs.svh")));
			QVERIFY(defs.open(QIODevice::WriteOnly));
			defs.write("`define USE_B\n");
		}
		const QString sample = dir.filePath(QStringLiteral("include-conditional.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("`include \"defs.svh\"\n"
				"module top;\n"
				"`ifdef USE_B\n"
				"  mod_b u_b ();\n"
				"`else\n"
				"  mod_a u_a ();\n"
				"`endif\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline != nullptr);
		QTreeWidget *tree = outline->treeWidget();
		QTreeWidgetItem *group = nullptr;
		for (int i = 0; i < tree->topLevelItem(0)->childCount(); ++i) {
			if (tree->topLevelItem(0)->child(i)->text(0).startsWith(QStringLiteral("子模块")))
				group = tree->topLevelItem(0)->child(i);
		}
		QVERIFY(group != nullptr);
		QCOMPARE(group->childCount(), 1);
		QVERIFY2(group->child(0)->text(0).startsWith(QStringLiteral("u_b")),
			qPrintable(group->child(0)->text(0)));
	}

	void referencedFileUsesActiveProjectEnvironment() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.filePath(QStringLiteral("state")).toLocal8Bit());
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("lists/sub")));
		const QString sourcePath = makeSample(dir.path(), QStringLiteral("top.v"));
		const QString line = QStringLiteral("$SVEDIT_REF_PROJECT_ROOT/top.v");
		const QString listPath = dir.filePath(QStringLiteral("lists/sub/files.f"));
		{
			QFile file(listPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write((line + QLatin1Char('\n')).toUtf8());
		}
		const QString projectPath = dir.filePath(QStringLiteral("main.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("-env SVEDIT_REF_PROJECT_ROOT=${PROJECT_DIR}\n-f lists/sub/files.f\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(listPath));
		const QString workspace = window.workspaceRoot();
		QMenu menu;
		menu.addAction(QStringLiteral("原有动作"));
		window.addProjectLineReferenceMenu(&menu, listPath, line, 0);
		QCOMPARE(menu.actions().first()->text(), QStringLiteral("打开引用：top.v"));
		QVERIFY(menu.actions().first()->isEnabled());
		QCOMPARE(menu.actions().first()->toolTip(), sourcePath);
		menu.actions().first()->trigger();
		QCOMPARE(window.currentDocument()->filePath(), sourcePath);
		QCOMPARE(window.workspaceRoot(), workspace);
		QCOMPARE(SettingsStore().load().projectFile, projectPath);
	}

	void fileListConditionSettingReloadsProject_data() {
		QTest::addColumn<bool>("standalone");
		QTest::addColumn<bool>("enabled");
		QTest::newRow("project-default") << false << true;
		QTest::newRow("project-disabled") << false << false;
		QTest::newRow("standalone-default") << true << true;
		QTest::newRow("standalone-disabled") << true << false;
	}

	void fileListConditionSettingReloadsProject() {
		QFETCH(bool, standalone);
		QFETCH(bool, enabled);
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.filePath(QStringLiteral("state")).toLocal8Bit());
		SettingsStore store;
		AppSettings settings;
		settings.fileListConditionals = enabled;
		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));
		makeSample(dir.path(), QStringLiteral("chosen.v"));
		makeSample(dir.path(), QStringLiteral("other.v"));
		const QString listPath = dir.filePath(QStringLiteral("files.f"));
		{
			QFile file(listPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("+define+FLAG\n#ifdef FLAG\nchosen.v\n#else\nother.v\n#endif\n");
		}
		const QString projectPath = dir.filePath(QStringLiteral("main.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("-f files.f\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		const QString openedPath = standalone ? listPath : projectPath;
		QVERIFY2(window.openProject(openedPath, &error), qPrintable(error));
		auto *hierarchy = window.findChild<svedit::HierarchyPanel *>();
		QVERIFY(hierarchy != nullptr);
		QCOMPARE(hierarchy->fileItemCount(), enabled ? 1 : 2);
		QVERIFY(window.openPath(listPath));
		window.currentEditor()->insertCommittedText(QStringLiteral("// unsaved\n"));
		const QString buffer = window.currentEditor()->documentText();
		const int tabs = window.tabCount();
		const QString workspace = window.workspaceRoot();
		QAction *settingsAction = nullptr;
		for (QAction *action : window.findChildren<QAction *>()) {
			if (action->shortcut() == QKeySequence(QStringLiteral("Ctrl+,")))
				settingsAction = action;
		}
		QVERIFY(settingsAction != nullptr);
		for (bool selectBranches : {false, true}) {
			bool toggled = false;
			QTimer::singleShot(0, &window, [&] {
				auto *dialog = window.findChild<svedit::SettingsDialog *>();
				if (!dialog)
					return;
				auto *check = dialog->findChild<QCheckBox *>(QStringLiteral("settingsFileListConditionals"));
				if (check) {
					check->setChecked(selectBranches);
					toggled = QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
				} else {
					dialog->close();
				}
			});
			settingsAction->trigger();
			QVERIFY(toggled);
			QCOMPARE(hierarchy->fileItemCount(), selectBranches ? 1 : 2);
			QCOMPARE(store.load().fileListConditionals, selectBranches);
			QCOMPARE(store.load().projectFile, openedPath);
			QCOMPARE(window.workspaceRoot(), workspace);
			QCOMPARE(window.tabCount(), tabs);
			QCOMPARE(window.currentEditor()->documentText(), buffer);
			QVERIFY(window.currentDocument()->isDirty());
		}
	}

	void conditionalOffShowsAllBranchesWithoutDimming() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		{
			SettingsStore store;
			AppSettings settings = store.load();
			settings.conditionalCompilation = false;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("conditional-off.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("`define USE_B\n"
				"module top;\n"
				"`ifdef USE_B\n"
				"  mod_b u_b ();\n"
				"`else\n"
				"  mod_a u_a ();\n"
				"`endif\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		svedit::OutlinePanel *outline = window.findChild<svedit::OutlinePanel *>();
		QVERIFY(outline != nullptr);
		QTreeWidget *tree = outline->treeWidget();
		QTreeWidgetItem *group = nullptr;
		for (int i = 0; i < tree->topLevelItem(0)->childCount(); ++i) {
			if (tree->topLevelItem(0)->child(i)->text(0).startsWith(QStringLiteral("子模块")))
				group = tree->topLevelItem(0)->child(i);
		}
		QVERIFY(group != nullptr);
		QCOMPARE(group->childCount(), 2);
		QWidget *overlay = window.findChild<QWidget *>(QStringLiteral("conditionalOverlay"));
		QVERIFY(overlay != nullptr);
		QVERIFY2(!overlay->isVisible(), "关闭条件编译时不应淡显");
	}

	void outlineFilterAcceptsTypingAndDeletion() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("outline-filter.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module top(input clk, input [7:0] din, output [7:0] dout);\n"
				"  logic [7:0] data;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		QLineEdit *filter = window.findChild<QLineEdit *>(QStringLiteral("outlineFilter"));
		QVERIFY(filter != nullptr);
		filter->setFocus();
		QTest::qWait(20);

		QTest::keyClicks(filter, QStringLiteral("dout"));
		QCOMPARE(filter->text(), QStringLiteral("dout"));
		QTest::keyClick(filter, Qt::Key_Backspace);
		QCOMPARE(filter->text(), QStringLiteral("dou"));
		QTest::keyClick(filter, Qt::Key_A, Qt::ControlModifier);
		QTest::keyClick(filter, Qt::Key_Delete);
		QVERIFY2(filter->text().isEmpty(), qPrintable(filter->text()));
	}

	void formalPortColorsUseChildDirections() {
		const QString root = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR "/port_driver");
		const QString projectFile = root + QStringLiteral("/port_driver.svedit-project");
		if (!QFileInfo(projectFile).isFile())
			QSKIP("port_driver 示例不在源码树中");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectFile, &error), qPrintable(error));
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QTest::qWait(200);
		const QByteArray bytes = editor->documentText().toUtf8();
		auto indicatorAt = [&](const QByteArray &needle, int indicator) -> sptr_t {
			const int index = bytes.indexOf(needle);
			if (index < 0)
				return -1;
			return editor->send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(index + 1));
		};
		QVERIFY2(indicatorAt(QByteArrayLiteral(".c_out"), 21) != 0,
			"A.c_out 形式端口应按 output 着色");
		QVERIFY2(indicatorAt(QByteArrayLiteral(".clk"), 20) != 0,
			"A.clk 形式端口应按 input 着色");
		QCOMPARE(indicatorAt(QByteArrayLiteral(".c_out"), 20), 0);
		QCOMPARE(indicatorAt(QByteArrayLiteral(".clk"), 21), 0);
	}

	void tracePopupLoadShowsAssignmentTarget() {
		const QString root = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR "/port_driver");
		const QString projectFile = root + QStringLiteral("/port_driver.svedit-project");
		if (!QFileInfo(projectFile).isFile())
			QSKIP("port_driver 示例不在源码树中");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectFile, &error), qPrintable(error));
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/c.sv")));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(17, 17); // assign dout = stage;
		editor->setFocus();

		QAction *trace = window.findChild<QAction *>(QStringLiteral("actionTraceLoad"));
		QVERIFY(trace != nullptr);
		QMenu *menu = window.findChild<QMenu *>(QStringLiteral("traceLoadMenu"));
		QVERIFY(menu != nullptr);
		QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));

		const QList<QAction *> actions = menu->actions();
		QAction *continueDout = nullptr;
		int continueIndex = -1;
		for (int i = 0; i < actions.size(); ++i) {
			if (actions.at(i)->menu() && actions.at(i)->text().contains(QStringLiteral("继续追踪"))
				&& actions.at(i)->text().contains(QStringLiteral("dout"))) {
				continueDout = actions.at(i);
				continueIndex = i;
				break;
			}
		}
		QVERIFY2(continueDout != nullptr, "负载菜单应提供 dout 的继续追踪入口");
		QAction *target = nullptr;
		for (int i = continueIndex - 1; i >= 0; --i) {
			if (!actions.at(i)->menu() && actions.at(i)->isEnabled()
				&& !actions.at(i)->text().isEmpty()) {
				target = actions.at(i);
				break;
			}
		}
		QVERIFY2(target != nullptr, "dout 目标项应可跳转");
		target->trigger();
		QTest::qWait(30);
		QVERIFY(window.currentDocument() != nullptr);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("c.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 17);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("dout"));
	}

	void traceTreeGroupsCrossModuleAndFollowsSource() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("tree");
			settings.traceTreeExpandAll = true;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString root = QDir(dir.path()).filePath(QStringLiteral("trace-order"));
		QVERIFY(QDir().mkpath(root));
		const auto write = [](const QString &path, const QByteArray &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			file.close();
			return true;
		};
		QVERIFY(write(QDir(root).filePath(QStringLiteral("top.sv")),
			"module top(input logic sig, output logic o);\n"
			"  logic a;\n"
			"  logic b;\n"
			"  assign a = sig;\n"
			"  assign b = sig;\n"
			"  child u_x(.i(sig));\n"
			"  child u_y(.i(sig));\n"
			"  logic c;\n"
			"  assign c = sig;\n"
			"  assign o = a | b | c;\n"
			"endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("child.sv")),
			"module child(input logic i);\n"
			"  logic x;\n"
			"  logic y;\n"
			"  assign x = i;\n"
			"  assign y = i;\n"
			"endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("order.svedit-project")),
			"-name trace-order\n-base .\n-workspace .\n"
			"-file top.sv\n-file child.sv\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("order.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("top.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setCaretPosition(0, 23); // module top(input logic sig, ...
		const int position = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
		window.handleTraceContextMenuRequest(QStringLiteral("sig"), position, false);

		svedit::TracePopup *popup = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &popup] {
			popup = window.findChild<svedit::TracePopup *>();
			return popup != nullptr && popup->isVisible();
		})(), 3000);
		QTest::qWait(50);
		QStringList rows;
		for (QWidget *row : popup->findChildren<QWidget *>(QStringLiteral("tracePopupRow"))) {
			QStringList parts;
			for (QLabel *label : row->findChildren<QLabel *>())
				parts << label->text();
			rows << parts.join(QLatin1Char('|'));
		}
		const auto firstRow = [&rows](const QString &needle) {
			for (int i = 0; i < rows.size(); ++i) {
				if (rows.at(i).contains(needle))
					return i;
			}
			return -1;
		};
		const int targetA = firstRow(QStringLiteral("top.sv:4"));
		const int targetB = firstRow(QStringLiteral("top.sv:5"));
		const int group = firstRow(QStringLiteral("模块 child"));
		const int targetC = firstRow(QStringLiteral("top.sv:9"));
		QVERIFY2(targetA >= 0, qPrintable(rows.join(QLatin1Char('\n'))));
		QVERIFY(targetB > targetA);
		QVERIFY(group > targetB);
		QVERIFY(targetC > group);
		QVERIFY(rows.at(group).contains(QStringLiteral("2 处")));
		QVERIFY(rows.at(group).contains(QStringLiteral("跨模块")));
		int childRow = -1;
		for (int i = group + 1; i < targetC; ++i) {
			if (rows.at(i).contains(QStringLiteral("child.sv:"))) {
				childRow = i;
				break;
			}
		}
		QVERIFY2(childRow > group, qPrintable(rows.join(QLatin1Char('\n'))));
	}

	void traceTreeDriversExpandThroughAssignSources() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("tree");
			settings.traceTreeExpandAll = true;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString root = QDir(dir.path()).filePath(QStringLiteral("trace-drivers"));
		QVERIFY(QDir().mkpath(root));
		const QString top = QDir(root).filePath(QStringLiteral("top.sv"));
		{
			QFile file(top);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module top(input logic sig, output logic o);\n"
				"  logic a;\n"
				"  logic b;\n"
				"  assign a = sig;\n"
				"  assign b = sig;\n"
				"  assign o = a | b;\n"
				"endmodule\n");
		}
		const QString projectPath = QDir(root).filePath(
			QStringLiteral("drivers.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("-name trace-drivers\n-base .\n-workspace .\n-file top.sv\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(top));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QString text = editor->documentText();
		const int lineStart = text.indexOf(QStringLiteral("assign o = a | b;"));
		QVERIFY(lineStart >= 0);
		const int position = lineStart + text.mid(lineStart).indexOf(QStringLiteral("o ="));
		window.handleTraceContextMenuRequest(QStringLiteral("o"), position, true);

		svedit::TracePopup *popup = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &popup] {
			popup = window.findChild<svedit::TracePopup *>();
			return popup != nullptr && popup->isVisible();
		})(), 3000);
		QTest::qWait(50);
		QStringList rows;
		for (QWidget *row : popup->findChildren<QWidget *>(QStringLiteral("tracePopupRow"))) {
			QStringList parts;
			for (QLabel *label : row->findChildren<QLabel *>())
				parts << label->text();
			rows << parts.join(QLatin1Char('|'));
		}
		QVERIFY2(rows.size() >= 2, qPrintable(rows.join(QLatin1Char('\n'))));
		QVERIFY2(rows.filter(QStringLiteral("top.sv:4")).size() >= 1,
			qPrintable(rows.join(QLatin1Char('\n'))));
		QVERIFY2(rows.filter(QStringLiteral("top.sv:5")).size() >= 1,
			qPrintable(rows.join(QLatin1Char('\n'))));
	}

	void traceTreeAnnotatesDedupedBranchAndRetraces() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("tree");
			settings.traceTreeExpandAll = true;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString root = QDir(dir.path()).filePath(QStringLiteral("trace-dedup"));
		QVERIFY(QDir().mkpath(root));
		const QString top = QDir(root).filePath(QStringLiteral("top.sv"));
		{
			QFile file(top);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module leaf(input logic i, output logic y);\n"
				"  assign y = i;\n"
				"endmodule\n"
				"module top(input logic s, output logic o1, output logic o2);\n"
				"  leaf u1(.i(s), .y(o1));\n"
				"  leaf u2(.i(s), .y(o2));\n"
				"  logic both;\n"
				"  assign both = o1 & o2;\n"
				"endmodule\n");
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("dedup.svedit-project"));
		{
			QFile file(projectPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("-name trace-dedup\n-base .\n-workspace .\n-file top.sv\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(top));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QString text = editor->documentText();
		const int lineStart = text.indexOf(QStringLiteral("assign both"));
		QVERIFY(lineStart >= 0);
		const int position = lineStart + text.mid(lineStart).indexOf(QStringLiteral("both"));
		window.handleTraceContextMenuRequest(QStringLiteral("both"), position, true);

		svedit::TracePopup *popup = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &popup] {
			popup = window.findChild<svedit::TracePopup *>();
			return popup != nullptr && popup->isVisible();
		})(), 3000);
		QTest::qWait(50);
		const auto rowTexts = [&popup] {
			QStringList texts;
			for (QWidget *row : popup->findChildren<QWidget *>(
				QStringLiteral("tracePopupRow"))) {
				QStringList parts;
				for (QLabel *label : row->findChildren<QLabel *>())
					parts << label->text();
				texts << parts.join(QLatin1Char('|'));
			}
			return texts;
		};
		QStringList rows = rowTexts();
		int annotated = -1;
		for (int i = 0; i < rows.size(); ++i) {
			if (rows.at(i).contains(QStringLiteral("点击切换到此处追踪"))) {
				annotated = i;
				QVERIFY2(rows.at(i).contains(QStringLiteral("（同 ")),
					qPrintable(rows.at(i)));
				break;
			}
		}
		QVERIFY2(annotated >= 0, qPrintable(rows.join(QLatin1Char('\n'))));

		// 点击去重行：在同一个弹窗里把展开归属换到这一条，
		// 原来展开的那条（u1 的 .y）反过来变成“同 X”。
		QVERIFY(QMetaObject::invokeMethod(popup, "rowActivated", Qt::DirectConnection,
			Q_ARG(int, annotated)));
		QTest::qWait(100);
		QVERIFY(popup->isVisible());
		QCOMPARE(window.findChildren<svedit::TracePopup *>().size(), 1);
		QStringList after = rowTexts();
		QString joined = after.join(QLatin1Char('\n'));
		QVERIFY2(joined.contains(QStringLiteral("assign y = i")), qPrintable(joined));
		bool otherAnnotated = false;
		for (const QString &row : after) {
			if (row.contains(QStringLiteral("top.sv:5"))
				&& row.contains(QStringLiteral("点击切换到此处追踪"))) {
				otherAnnotated = true;
			}
			if (row.contains(QStringLiteral("top.sv:6"))
				&& row.contains(QStringLiteral("点击切换到此处追踪")))
				QFAIL(qPrintable(joined));
		}
		QVERIFY2(otherAnnotated, qPrintable(joined));
	}

	void traceTreeHidesSingleGroupHeaderAndDuplicateRightHandRows() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("tree");
			settings.traceTreeExpandAll = true;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString root = QDir(dir.path()).filePath(QStringLiteral("trace-single-group"));
		QVERIFY(QDir().mkpath(root));
		const auto write = [](const QString &path, const QByteArray &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			file.close();
			return true;
		};
		QVERIFY(write(QDir(root).filePath(QStringLiteral("top.sv")),
			"module top(input logic sig, output logic o);\n"
			"  logic a;\n"
			"  assign a = sig;\n"
			"  leaf u_l(.i(a));\n"
			"  always_comb begin\n"
			"    assert (sig);\n"
			"  end\n"
			"  assign o = a;\n"
			"endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("leaf.sv")),
			"module leaf(input logic i, output logic o);\n"
			"  assign o = i;\n"
			"endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("single.svedit-project")),
			"-name trace-single-group\n-base .\n-workspace .\n"
			"-file top.sv\n-file leaf.sv\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("single.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("top.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setCaretPosition(0, 23); // module top(input logic sig, ...
		const int position = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
		window.handleTraceContextMenuRequest(QStringLiteral("sig"), position, false);

		svedit::TracePopup *popup = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &popup] {
			popup = window.findChild<svedit::TracePopup *>();
			return popup != nullptr && popup->isVisible();
		})(), 3000);
		QTest::qWait(50);
		QStringList rows;
		for (QWidget *row : popup->findChildren<QWidget *>(QStringLiteral("tracePopupRow"))) {
			QStringList parts;
			for (QLabel *label : row->findChildren<QLabel *>())
				parts << label->text();
			rows << parts.join(QLatin1Char('|'));
		}
		const QString dump = rows.join(QLatin1Char('\n'));
		const auto countRows = [&rows](const QString &needle) {
			int count = 0;
			for (const QString &row : rows) {
				if (row.contains(needle))
					++count;
			}
			return count;
		};
		QCOMPARE(countRows(QStringLiteral("top.sv:3")), 1);
		QVERIFY2(countRows(QStringLiteral("赋值右值")) == 0, qPrintable(dump));
		QVERIFY2(countRows(QStringLiteral("模块 leaf")) == 0, qPrintable(dump));
		QCOMPARE(countRows(QStringLiteral("top.sv:4")), 1);
		QVERIFY2(countRows(QStringLiteral("实例输入连接")) >= 1, qPrintable(dump));
		QVERIFY2(countRows(QStringLiteral("leaf.sv:")) >= 1, qPrintable(dump));
		// 没有赋值目标的纯引用行仍然保留，不能被“去重”误删。
		QVERIFY2(countRows(QStringLiteral("|引用")) >= 1, qPrintable(dump));
		// 信号直接接在位置后（文件:行::信号），只放裸名；行尾不再重复“→ 模块.信号”。
		QStringList targetRow;
		for (const QString &row : rows) {
			if (row.contains(QStringLiteral("top.sv:3"))) {
				targetRow = row.split(QLatin1Char('|'));
				break;
			}
		}
		QVERIFY2(!targetRow.isEmpty(), qPrintable(dump));
		QCOMPARE(targetRow.value(2), QStringLiteral("top.sv:3::"));
		QCOMPARE(targetRow.value(3), QStringLiteral("a"));
		QVERIFY2(targetRow.value(4).contains(QStringLiteral("assign a = sig")),
			qPrintable(dump));
		for (const QString &row : rows)
			QVERIFY2(!row.contains(QStringLiteral("→")), qPrintable(dump));
	}

	void traceTreeHierarchicalNumberingDeepensOnlyAtRealBranches() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("tree");
			settings.traceTreeExpandAll = true;
			settings.traceNumbering = QStringLiteral("hierarchical");
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString root = QDir(dir.path()).filePath(QStringLiteral("trace-numbering"));
		QVERIFY(QDir().mkpath(root));
		const auto write = [](const QString &path, const QByteArray &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			file.close();
			return true;
		};
		QVERIFY(write(QDir(root).filePath(QStringLiteral("a.sv")),
			"module a;\n"
			"  logic x;\n"
			"  b u_b(.x(x));\n"
			"  c u_c0(.y(x));\n"
			"  c u_c1(.y(x));\n"
			"endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("b.sv")),
			"module b(input logic p, output logic x);\n"
			"  assign x = p;\n"
			"endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("c.sv")),
			"module c(input logic y, output logic z, output logic w);\n"
			"  assign z = y;\n"
			"  assign w = ~y;\n"
			"endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("numbering.svedit-project")),
			"-name trace-numbering\n-base .\n-workspace .\n"
			"-file a.sv\n-file b.sv\n-file c.sv\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("numbering.svedit-project")),
			&error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("b.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setCaretPosition(0, 23); // module b(input logic p, ...
		const int position = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
		window.handleTraceContextMenuRequest(QStringLiteral("p"), position, false);

		svedit::TracePopup *popup = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &popup] {
			popup = window.findChild<svedit::TracePopup *>();
			return popup != nullptr && popup->isVisible();
		})(), 3000);
		QTest::qWait(50);
		QStringList rows;
		for (QWidget *row : popup->findChildren<QWidget *>(QStringLiteral("tracePopupRow"))) {
			QStringList parts;
			for (QLabel *label : row->findChildren<QLabel *>())
				parts << label->text();
			rows << parts.join(QLatin1Char('|'));
		}
		const QString dump = rows.join(QLatin1Char('\n'));
		const auto rowParts = [&rows](const QString &needle) {
			for (const QString &row : rows) {
				if (row.contains(needle))
					return row.split(QLatin1Char('|'));
			}
			return QStringList();
		};
		const auto rowStep = [&rowParts](const QString &needle) {
			return rowParts(needle).value(1);
		};
		// 单子链路（b → 父模块 a → 分组标题）用 ↳ 平铺、不加深；
		// 只有 y 驱动 z/w 这样的真分支才多一级，编号跟随显示层级。
		QCOMPARE(rowStep(QStringLiteral("b.sv:2")), QStringLiteral("1"));
		QCOMPARE(rowStep(QStringLiteral("a.sv:3")), QStringLiteral("2"));
		QCOMPARE(rowStep(QStringLiteral("模块 c")), QStringLiteral("3"));
		QCOMPARE(rowStep(QStringLiteral("a.sv:4")), QStringLiteral("3.1"));
		QCOMPARE(rowStep(QStringLiteral("c.sv:2")), QStringLiteral("3.1.1"));
		QCOMPARE(rowStep(QStringLiteral("c.sv:3")), QStringLiteral("3.1.2"));
		QCOMPARE(rowStep(QStringLiteral("a.sv:5")), QStringLiteral("3.2"));
		QCOMPARE(rowParts(QStringLiteral("b.sv:2")).value(0), QStringLiteral("└─"));
		QCOMPARE(rowParts(QStringLiteral("a.sv:3")).value(0), QStringLiteral("↳  "));
		QCOMPARE(rowParts(QStringLiteral("模块 c")).value(0), QStringLiteral("↳  "));
		QCOMPARE(rowParts(QStringLiteral("a.sv:4")).value(0), QStringLiteral("   ├─"));
		// 死端不再单占一行，折成父行尾注。
		QVERIFY2(!dump.contains(QStringLiteral("继续追踪")), qPrintable(dump));
		QVERIFY2(!dump.contains(QStringLiteral("未找到负载")), qPrintable(dump));
		QVERIFY2(rowParts(QStringLiteral("c.sv:2")).value(4)
			.contains(QStringLiteral("（无后续）")), qPrintable(dump));
		QVERIFY2(rowParts(QStringLiteral("c.sv:3")).value(4)
			.contains(QStringLiteral("（无后续）")), qPrintable(dump));
		for (const QString &row : rows) {
			const QStringList parts = row.split(QLatin1Char('|'));
			const QString step = parts.value(1);
			QVERIFY2(step.count(QLatin1Char('.')) <= 2,
				qPrintable(dump));
		}
	}

	void traceTreeShowsMoreAndLoadsNextPage() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("tree");
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString file = QDir(dir.path()).filePath(QStringLiteral("loads.sv"));
		{
			// 死端不再占行后，需要超过一页的真实目标行来触发“还有更多”。
			QString text = QStringLiteral("module loads(input logic sig);\n"
				"  logic [49:0] t;\n");
			for (int i = 0; i < 50; ++i)
				text += QStringLiteral("  assign t[%1] = sig;\n").arg(i);
			text += QStringLiteral("endmodule\n");
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write(text.toUtf8());
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setCaretPosition(0, 26); // module loads(input logic sig
		const int position = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
		window.handleTraceContextMenuRequest(QStringLiteral("sig"), position, false);

		svedit::TracePopup *popup = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &popup] {
			popup = window.findChild<svedit::TracePopup *>();
			return popup != nullptr && popup->isVisible();
		})(), 3000);
		QTest::qWait(50);
		const auto rowWidgets = [popup] {
			return popup->findChildren<QWidget *>(QStringLiteral("tracePopupRow"));
		};
		const auto hasMoreRow = [&rowWidgets] {
			for (QWidget *row : rowWidgets()) {
				for (QLabel *label : row->findChildren<QLabel *>()) {
					if (label->text() == QStringLiteral("还有更多"))
						return row;
				}
			}
			return static_cast<QWidget *>(nullptr);
		};
		const int before = rowWidgets().size();
		QWidget *more = hasMoreRow();
		QVERIFY2(more != nullptr, "超过一页应显示“还有更多”");
		if (auto *scroll = popup->findChild<QScrollArea *>(
			QStringLiteral("tracePopupScroll"))) {
			scroll->verticalScrollBar()->setValue(scroll->verticalScrollBar()->maximum());
			QTest::qWait(30);
		}
		const QPoint center = more->rect().center();
		QMouseEvent release(QEvent::MouseButtonRelease, QPointF(center),
			QPointF(more->mapToGlobal(center)), Qt::LeftButton, Qt::NoButton,
			Qt::NoModifier);
		QApplication::sendEvent(more, &release);
		QTRY_VERIFY_WITH_TIMEOUT(rowWidgets().size() > before, 3000);
		QVERIFY2(hasMoreRow() == nullptr, "第二页应覆盖全部负载并移除“还有更多”");
	}

	void definitionOnInstanceFormalPortOpensChildPort() {
		const QString root = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR "/port_driver");
		const QString projectFile = root + QStringLiteral("/port_driver.svedit-project");
		if (!QFileInfo(projectFile).isFile())
			QSKIP("port_driver 示例不在源码树中");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectFile, &error), qPrintable(error));
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		// A u_a 的 .c_out(c_to_b)
		editor->setCaretPosition(15, 7);
		editor->setFocus();
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);
		definition->trigger();
		QTest::qWait(30);
		QVERIFY(window.currentDocument() != nullptr);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("a.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 6);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("c_out"));

		// .rst_n 与顶层端口同名：形式端口应优先跳到 A.rst_n，而不是 top.rst_n。
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(13, 7); // 第 14 行 .rst_n 的端口名
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("a.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 4);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("rst_n"));

		// 括号里的实际信号 rst_n 仍应解析到当前 top.rst_n。
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(13, 12); // .rst_n(rst_n) 的实际信号
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("top.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 4);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("rst_n"));
	}

	void definitionOnFormalPortPicksCaretInstance() {
		// top.sv 里 A 与 B 都连接 .clk/.rst_n：同名形式端口必须按光标所在的那一条实例语句归属，
		// 不能因为前面的实例也有同名端口就先拿走。
		const QString root = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR "/port_driver");
		const QString projectFile = root + QStringLiteral("/port_driver.svedit-project");
		if (!QFileInfo(projectFile).isFile())
			QSKIP("port_driver 示例不在源码树中");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectFile, &error), qPrintable(error));
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);

		// 第 13 行 A u_a 的 .clk → a.sv 的 clk
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(12, 7);
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("a.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 3);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("clk"));

		// 第 20 行 B u_b 的 .clk → b.sv 的 clk（同名端口分属两个不同子模块）
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(19, 7);
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("b.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 2);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("clk"));

		// 第 21 行 B u_b 的 .rst_n → b.sv 的 rst_n
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(20, 7);
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("b.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 3);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("rst_n"));
	}

	void definitionOnChildPortPicksExactColumn() {
		// 子模块把前缀相关的端口写在同一行（din_vld, din）：跳进来的选中范围必须是查的那个名字，
		// 不能落在 din_vld 头上。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		qputenv("SVEDIT_STATE_DIR", QDir(root).filePath(QStringLiteral("state")).toLocal8Bit());
		auto write = [&](const QString &name, const QString &text) {
			const QString path = QDir(root).filePath(name);
			QDir().mkpath(QFileInfo(path).absolutePath());
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(text.toUtf8());
		};
		write(QStringLiteral("rtl/parent.sv"), QStringLiteral(
			"module parent (input logic din);\n"
			"  child u_c (.din(din), .din_vld(din));\n"
			"endmodule\n"));
		write(QStringLiteral("rtl/child.sv"), QStringLiteral(
			"module child (\n"
			"  input logic din_vld, din\n"
			");\n"
			"endmodule\n"));
		write(QStringLiteral("files.f"), QStringLiteral("rtl/parent.sv\nrtl/child.sv\n"));
		write(QStringLiteral("demo.svedit-project"), QStringLiteral(
			"-name demo\n-base %1\n-workspace %1\n-f files.f\n").arg(root));
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("demo.svedit-project")),
			&error), qPrintable(error));
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);
		const QString parent = QDir(root).filePath(QStringLiteral("rtl/parent.sv"));
		auto jumpFrom = [&](int line, int column) {
			QVERIFY(window.openPath(parent));
			EditorView *editor = window.currentEditor();
			QVERIFY(editor != nullptr);
			editor->setCaretPosition(line, column);
			definition->trigger();
			QTest::qWait(20);
		};

		jumpFrom(1, 16); // .din 的端口名
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("child.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("din"));
		// 选区起点在第 23 列才是行尾那个 din；落在 14 说明选中的是 din_vld 的头三个字母。
		QCOMPARE(window.currentEditor()->currentColumn(), 23);

		// 同一行的前缀名自己也要能跳对。
		jumpFrom(1, 27); // .din_vld 的端口名
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("child.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("din_vld"));
	}

	void tracePopupContinuesThroughNestedPortChain() {
		const QString root = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR "/port_driver");
		const QString projectFile = root + QStringLiteral("/port_driver.svedit-project");
		if (!QFileInfo(projectFile).isFile())
			QSKIP("port_driver 示例不在源码树中");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectFile, &error), qPrintable(error));
		QVERIFY(window.openPath(root + QStringLiteral("/rtl/top.sv")));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(9, 15); // logic [7:0] c_to_b;
		editor->setFocus();

		QAction *trace = window.findChild<QAction *>(QStringLiteral("actionTraceDriver"));
		QVERIFY(trace != nullptr);
		QMenu *menu = window.findChild<QMenu *>(QStringLiteral("traceDriverMenu"));
		QVERIFY(menu != nullptr);
		QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));

		QAction *intoA = nullptr;
		for (QAction *action : menu->actions()) {
			if (action->menu() && action->text().contains(QStringLiteral("继续追踪"))
				&& action->text().contains(QStringLiteral("A.c_out"))) {
				intoA = action;
				break;
			}
		}
		QVERIFY2(intoA != nullptr, "菜单应提供 c_to_b → A.c_out 的继续追踪入口");
		QMenu *aMenu = intoA->menu();
		QVERIFY(aMenu != nullptr);
		bool hasCContinue = false;
		QAction *jumpInA = nullptr;
		for (QAction *action : aMenu->actions()) {
			if (action->menu() && action->text().contains(QStringLiteral("C.dout")))
				hasCContinue = true;
			if (!action->menu() && action->isEnabled()
				&& action->text().contains(QStringLiteral("a.sv"))
				&& action->text().contains(QStringLiteral("dout(c_out)"))) {
				jumpInA = action;
			}
		}
		QVERIFY2(hasCContinue, "进入 A 后应能继续到 C.dout");
		QVERIFY2(jumpInA != nullptr, "A 内应列出 u_c 的实例输出连接");
		jumpInA->trigger();
		QTest::qWait(30);
		QVERIFY(window.currentDocument() != nullptr);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("a.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("c_out"));
	}

	void tracePopupMenuJumpsAndSelectsSignal() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("trace-menu.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module top(input clk, input [7:0] din, output [7:0] dout);\n"
				"  wire [7:0] data;\n"
				"  assign data = din;\n"
				"  assign dout = data;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(2, 9); // 第二行的 data
		editor->setFocus();

		QAction *trace = window.findChild<QAction *>(QStringLiteral("actionTraceDriver"));
		QVERIFY(trace != nullptr);
		auto *button = qobject_cast<QToolButton *>(
			window.mainToolBar()->widgetForAction(trace));
		QVERIFY(button != nullptr);
		QMenu *menu = window.findChild<QMenu *>(QStringLiteral("traceDriverMenu"));
		QVERIFY(menu != nullptr);

		QVERIFY(QMetaObject::invokeMethod(menu, "aboutToShow", Qt::DirectConnection));
		QAction *jump = nullptr;
		for (QAction *action : menu->actions()) {
			if (!action->isSeparator() && action->isEnabled()) {
				jump = action;
				break;
			}
		}
		QVERIFY(jump != nullptr);

		jump->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("data"));
	}

	void popupModeClickShowsMenuWithoutTriggeringTrace() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		{
			SettingsStore store;
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("submenu");
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("trace-hold.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module top(input clk, input [7:0] din, output [7:0] dout);\n"
				"  wire [7:0] data;\n"
				"  assign data = din;\n"
				"  assign dout = data;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(2, 9);
		editor->setFocus();

		QAction *trace = window.findChild<QAction *>(QStringLiteral("actionTraceDriver"));
		QVERIFY(trace != nullptr);
		QSignalSpy triggered(trace, &QAction::triggered);
		auto *button = qobject_cast<QToolButton *>(
			window.mainToolBar()->widgetForAction(trace));
		QVERIFY(button != nullptr);
		QMenu *menu = window.findChild<QMenu *>(QStringLiteral("traceDriverMenu"));
		QVERIFY(menu != nullptr);

		QTest::mouseClick(button, Qt::LeftButton);
		QTest::qWait(50);
		QVERIFY2(menu->isVisible(), "弹窗模式下单击应弹出位置菜单");
		QTest::qWait(400);
		QVERIFY2(menu->isVisible(), "菜单应稳定保持打开");
		QCOMPARE(triggered.count(), 0);
		QVERIFY2(menu->isVisible(), "松开后菜单应保持打开");
		menu->hide();
	}

	void contextTraceFollowsToolbarPopupMode() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		{
			SettingsStore store;
			AppSettings settings = store.load();
			settings.tracePopupLayout = QStringLiteral("submenu");
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString sample = QDir(dir.path()).filePath(QStringLiteral("context-trace-menu.sv"));
		{
			QFile file(sample);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module top(input clk, input [7:0] din, output [7:0] dout);\n"
				"  wire [7:0] data;\n"
				"  assign data = din;\n"
				"  assign dout = data;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(sample));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(2, 9);
		editor->setFocus();

		QMenu *menu = window.findChild<QMenu *>(QStringLiteral("traceDriverMenu"));
		QVERIFY(menu != nullptr);
		const int position = static_cast<int>(editor->send(SCI_GETCURRENTPOS));
		window.handleTraceContextMenuRequest(QStringLiteral("data"), position, true);

		QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 500);
		QAction *jump = nullptr;
		for (QAction *action : menu->actions()) {
			if (!action->isSeparator() && action->isEnabled()) {
				jump = action;
				break;
			}
		}
		QVERIFY(jump != nullptr);
		jump->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("data"));
	}

	void defaultDocksTabWithFileTree() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QTest::qWait(60);
		auto *fileTree = window.findChild<QDockWidget *>(QStringLiteral("fileTreeDock"));
		auto *hierarchy = window.findChild<QDockWidget *>(QStringLiteral("hierarchyDock"));
		auto *outline = window.findChild<QDockWidget *>(QStringLiteral("outlineDock"));
		auto *tasks = window.findChild<QDockWidget *>(QStringLiteral("tasksDock"));
		QVERIFY(fileTree && hierarchy && outline && tasks);
		Q_UNUSED(hierarchy);
		const QList<QDockWidget *> tabs = window.tabifiedDockWidgets(fileTree);
		QVERIFY2(tabs.contains(outline), "大纲应与文件树叠放");
		QVERIFY2(tabs.contains(tasks), "任务应与文件树叠放");
		QCOMPARE(window.dockWidgetArea(outline), Qt::LeftDockWidgetArea);
		QCOMPARE(window.dockWidgetArea(tasks), Qt::LeftDockWidgetArea);
		QVERIFY(!outline->isHidden());
		QVERIFY(!tasks->isHidden());
	}

	void windowLayoutPersistsAcrossRestart() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			window.resize(1100, 760);
			window.show();
			QTest::qWait(60);
			QDockWidget *tasks = window.findChild<QDockWidget *>(QStringLiteral("tasksDock"));
			QDockWidget *outline = window.findChild<QDockWidget *>(QStringLiteral("outlineDock"));
			QVERIFY(tasks != nullptr);
			QVERIFY(outline != nullptr);
			window.addDockWidget(Qt::LeftDockWidgetArea, tasks);
			outline->hide();
			QTest::qWait(80);
			window.close();
		}
		QVERIFY(QFile::exists(QDir(stateDir).filePath(QStringLiteral("settings.json"))));

		MainWindow restored;
		restored.setRestoreOnStartup(false);
		restored.show();
		QTest::qWait(80);
		QDockWidget *tasks = restored.findChild<QDockWidget *>(QStringLiteral("tasksDock"));
		QDockWidget *outline = restored.findChild<QDockWidget *>(QStringLiteral("outlineDock"));
		QVERIFY(tasks != nullptr);
		QVERIFY(outline != nullptr);
		QCOMPARE(restored.dockWidgetArea(tasks), Qt::LeftDockWidgetArea);
		QVERIFY2(outline->isHidden(), "隐藏的大纲 dock 应在重启后保持隐藏");
	}

	void themeSwitchUpdatesToolbarImmediately() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		AppSettings settings;
		settings.theme = QStringLiteral("light");
		QVERIFY(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json")))
			.save(settings));
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(80);
		auto *toolbar = window.findChild<QToolBar *>(QStringLiteral("mainToolBar"));
		QVERIFY(toolbar);
		const QColor before = toolbar->grab().toImage().pixelColor(
			toolbar->width() - 20, toolbar->height() / 2);

		QAction *settingsAction = nullptr;
		for (QAction *action : window.findChildren<QAction *>()) {
			if (action->shortcut() == QKeySequence(QStringLiteral("Ctrl+,")))
				settingsAction = action;
		}
		QVERIFY(settingsAction);
		bool accepted = false;
		QTimer::singleShot(0, &window, [&] {
			auto *dialog = window.findChild<svedit::SettingsDialog *>();
			if (!dialog)
				return;
			QComboBox *themeCombo = nullptr;
			for (QComboBox *combo : dialog->findChildren<QComboBox *>()) {
				if (combo->findData(QStringLiteral("sepia")) >= 0) {
					themeCombo = combo;
					break;
				}
			}
			if (!themeCombo) {
				dialog->close();
				return;
			}
			themeCombo->setCurrentIndex(themeCombo->findData(QStringLiteral("sepia")));
			accepted = QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
		settingsAction->trigger();
		QVERIFY(accepted);
		QTest::qWait(100);
		const QColor sepiaWindow =
			svedit::themeById(QStringLiteral("sepia")).palette.color(QPalette::Window);
		QCOMPARE(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json")))
			.load().theme, QStringLiteral("sepia"));
		QCOMPARE(QApplication::palette().color(QPalette::Window), sepiaWindow);
		if (window.centralWidget()) {
			QCOMPARE(window.centralWidget()->palette().color(QPalette::Window),
				sepiaWindow);
		}
		QVERIFY2(toolbar->styleSheet().contains(sepiaWindow.name()),
			qPrintable(toolbar->styleSheet()));
		const QImage afterImage = toolbar->grab().toImage();
		const QColor after = afterImage.pixelColor(toolbar->width() - 20,
			toolbar->height() / 2);
		const int distance = std::abs(after.red() - sepiaWindow.red())
			+ std::abs(after.green() - sepiaWindow.green())
			+ std::abs(after.blue() - sepiaWindow.blue());
		QVERIFY2(distance < 24, qPrintable(QStringLiteral("before=%1 after=%2 want=%3")
			.arg(before.name(), after.name(), sepiaWindow.name())));
	}

	/// 工具栏可切换按钮的选中态：填充色、文字色都要可辨认。
	/// DTK chameleon 会把选中按钮文字画成 palette(Highlight)（QSS color 不生效），
	/// 浅色主题下 Highlight 恰好等于填充蓝就会"整块消失"；这里同时守住
	/// 「按钮 Highlight 已改成配对文字色」与「离屏渲染确实画出了文字」。
	void checkedToolBarButtonTextStaysReadable() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			AppSettings settings;
			settings.theme = QStringLiteral("light");
			QVERIFY(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json")))
				.save(settings));
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(80);
		auto *toolbar = window.findChild<QToolBar *>(QStringLiteral("mainToolBar"));
		QVERIFY(toolbar);
		auto *action = window.findChild<QAction *>(QStringLiteral("actionOutputDock"));
		QVERIFY(action != nullptr);
		QVERIFY(action->isCheckable());
		action->setChecked(true);
		QTest::qWait(40);
		auto *button = qobject_cast<QToolButton *>(toolbar->widgetForAction(action));
		QVERIFY(button != nullptr);
		const QPalette appPalette = QApplication::palette();
		// show()/QSS polish 会把按钮 Highlight 重解析回主题值；绘制前过滤器负责补齐，
		// 这里先触发一次绘制再读，确保验证的是实际绘制所用的调色板。
		button->repaint();
		QTest::qWait(10);
		QCOMPARE(button->palette().color(QPalette::Highlight),
			svedit::toolBarCheckedTextColor(appPalette));

		const QImage image = button->grab().toImage().convertToFormat(
			QImage::Format_ARGB32);
		QVERIFY(!image.isNull());
		QHash<QRgb, int> counts;
		for (int y = 0; y < image.height(); ++y)
			for (int x = 0; x < image.width(); ++x)
				++counts[image.pixel(x, y)];
		QRgb fill = 0;
		int fillCount = 0;
		for (auto it = counts.cbegin(); it != counts.cend(); ++it) {
			if (it.value() > fillCount) {
				fillCount = it.value();
				fill = it.key();
			}
		}
		const QColor fillColor(fill);
		const auto contrast = [](const QColor &a, const QColor &b) {
			const auto linear = [](qreal v) {
				return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4);
			};
			const auto lum = [&](const QColor &c) {
				return 0.2126 * linear(c.redF()) + 0.7152 * linear(c.greenF())
					+ 0.0722 * linear(c.blueF());
			};
			const qreal la = lum(a);
			const qreal lb = lum(b);
			return (qMax(la, lb) + 0.05) / (qMin(la, lb) + 0.05);
		};
		QVERIFY2(contrast(fillColor, appPalette.color(QPalette::Window)) >= 2.5,
			qPrintable(QStringLiteral("选中填充 %1 与工具栏底 %2 太接近")
				.arg(fillColor.name(), appPalette.color(QPalette::Window).name())));
		int readable = 0;
		for (int y = 0; y < image.height(); ++y)
			for (int x = 0; x < image.width(); ++x)
				if (contrast(image.pixelColor(x, y), fillColor) >= 4.5)
					++readable;
		QVERIFY2(readable >= 10,
			qPrintable(QStringLiteral("选中按钮内只有 %1 个可读文字像素（填充 %2）")
				.arg(readable).arg(fillColor.name())));
		action->setChecked(false);
	}

	/// 面板头部按钮的样式表按 palette() 取色，运行时切主题必须由新调色板重新解析；
	/// 否则暗色主题的浅色字会留在米色面板上。用"墨色相对底色的明暗极性"取证，
	/// 不依赖字体度量与停靠布局，Qt5(QStyleSheetStyle 缓存) 与 Qt6 同一条判据。
	void panelHeaderButtonsFollowThemeSwitch() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			AppSettings s;
			s.theme = QStringLiteral("dark");
			QVERIFY(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json"))).save(s));
		}
		const QString file = QDir(dir.path()).filePath(QStringLiteral("theme.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module top(input logic clk, input logic din, output logic dout);\n"
				"  assign dout = din;\n"
				"endmodule\n");
		}
		const QStringList names = {
			QStringLiteral("diagramFitButton"),
			QStringLiteral("diagramActualSizeButton"),
		};
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QTest::qWait(150);
		QVERIFY(openDiagramForProbe(window, file) != nullptr);
		for (const QString &name : names) {
			const QImage image = grabNamedButton(window, name);
			QVERIFY2(image.width() > 8 && image.width() < 200,
				qPrintable(QStringLiteral("%1 crop=%2x%3").arg(name)
					.arg(image.width()).arg(image.height())));
			const int polarity = inkPolarity(image);
			qWarning() << name << "dark" << describeColors(image);
			QVERIFY2(polarity > 0, qPrintable(QStringLiteral(
				"%1 在暗色主题下应是浅字深底，实际极性 %2，颜色 %3")
					.arg(name).arg(polarity).arg(describeColors(image))));
		}
		QVERIFY(switchThemeViaDialog(window, QStringLiteral("sepia")));
		QTest::qWait(150);
		for (const QString &name : names) {
			const QImage image = grabNamedButton(window, name);
			QVERIFY2(image.width() > 8 && image.width() < 200,
				qPrintable(QStringLiteral("%1 crop=%2x%3").arg(name)
					.arg(image.width()).arg(image.height())));
			const int polarity = inkPolarity(image);
			qWarning() << name << "sepia" << describeColors(image);
			QVERIFY2(polarity < 0, qPrintable(QStringLiteral(
				"%1 切到米色主题后文字必须跟着变深（样式表被旧 palette 缓存则不会翻转）,"
				"实际极性 %2，颜色 %3").arg(name).arg(polarity).arg(describeColors(image))));
		}
	}

	void themeSwitchUpdatesOpenModuleDiagram() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		AppSettings settings;
		settings.theme = QStringLiteral("light");
		QVERIFY(SettingsStore(QDir(stateDir).filePath(QStringLiteral("settings.json")))
			.save(settings));
		const QString file = QDir(dir.path()).filePath(QStringLiteral("theme.sv"));
		{
			QFile out(file);
			QVERIFY(out.open(QIODevice::WriteOnly));
			out.write("module top(input logic clk, input logic din, output logic dout);\n"
				"  assign dout = din;\n"
				"endmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const QByteArray bytes = editor->documentText().toUtf8();
		const int pos = bytes.indexOf("module top");
		QVERIFY(pos >= 0);
		QVERIFY(QMetaObject::invokeMethod(editor, "drawModuleDiagramRequested",
			Q_ARG(QString, QStringLiteral("top")), Q_ARG(int, pos)));
		svedit::diagram::ModuleDiagramWindow *diagram = nullptr;
		QTRY_VERIFY_WITH_TIMEOUT(([&window, &diagram] {
			diagram = window.findChild<svedit::diagram::ModuleDiagramWindow *>();
			return diagram != nullptr;
		})(), 3000);
		QTest::qWait(80);
		auto *scroll = diagram->findChild<QScrollArea *>(
			QStringLiteral("moduleDiagramScroll"));
		QVERIFY(scroll);
		QWidget *canvas = scroll->widget();
		QVERIFY(canvas);

		QAction *settingsAction = nullptr;
		for (QAction *action : window.findChildren<QAction *>()) {
			if (action->shortcut() == QKeySequence(QStringLiteral("Ctrl+,")))
				settingsAction = action;
		}
		QVERIFY(settingsAction);
		bool accepted = false;
		QTimer::singleShot(0, &window, [&] {
			auto *dialog = window.findChild<svedit::SettingsDialog *>();
			if (!dialog)
				return;
			QComboBox *themeCombo = nullptr;
			for (QComboBox *combo : dialog->findChildren<QComboBox *>()) {
				if (combo->findData(QStringLiteral("sepia")) >= 0) {
					themeCombo = combo;
					break;
				}
			}
			if (!themeCombo) {
				dialog->close();
				return;
			}
			themeCombo->setCurrentIndex(themeCombo->findData(QStringLiteral("sepia")));
			accepted = QMetaObject::invokeMethod(dialog, "accept", Qt::DirectConnection);
		});
		settingsAction->trigger();
		QVERIFY(accepted);
		QTest::qWait(120);

		const svedit::Theme &sepia = svedit::themeById(QStringLiteral("sepia"));
		const QImage canvasImage = canvas->grab().toImage();
		const QColor background = canvasImage.pixelColor(4, 4);
		const QColor expected = sepia.editor.background;
		const int distance = std::abs(background.red() - expected.red())
			+ std::abs(background.green() - expected.green())
			+ std::abs(background.blue() - expected.blue());
		QVERIFY2(distance < 24, qPrintable(QStringLiteral("canvas=%1 want=%2")
			.arg(background.name(), expected.name())));
		auto *title = diagram->findChild<QLabel *>(QStringLiteral("diagramTitleLabel"));
		QVERIFY(title);
		QVERIFY2(title->styleSheet().contains(sepia.editor.foreground.name()),
			qPrintable(title->styleSheet()));
		QVERIFY(diagram->filterWidget());
		QVERIFY2(diagram->filterWidget()->styleSheet().contains(
			sepia.palette.color(QPalette::Base).name()),
			qPrintable(diagram->filterWidget()->styleSheet()));
	}

	void appliedThemeStylesCheckedToolBarButtons() {
		const QPalette original = QApplication::palette();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		QVERIFY(QDir().mkpath(stateDir));
		QFile file(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("{\"theme\":\"sepia\"}\n");
		file.close();
		{
			const svedit::Theme &sepia = svedit::themeById(QStringLiteral("sepia"));
			MainWindow window;
			window.setRestoreOnStartup(false);
			QVERIFY(window.mainToolBar() != nullptr);
			const QString style = window.mainToolBar()->styleSheet();
			QVERIFY2(style.contains(QStringLiteral("QToolButton:checked")), qPrintable(style));
			// 米色的 Highlight(#d8c9a8) 与工具栏底色几乎同色，选中态改用主题强调色。
			QVERIFY2(style.contains(sepia.palette.color(QPalette::Link).name()),
				qPrintable(style));
		}
		QApplication::setPalette(original);
	}

	void appliesThemePaletteFromSettings() {
		const QPalette original = QApplication::palette();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		QVERIFY(QDir().mkpath(stateDir));
		QFile file(QDir(stateDir).filePath(QStringLiteral("settings.json")));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("{\"theme\":\"dark\"}\n");
		file.close();
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QCOMPARE(QApplication::palette().color(QPalette::Window),
				svedit::themeById(QStringLiteral("dark")).palette.color(QPalette::Window));
		}
		QApplication::setPalette(original);
	}

	void dockChromeAndTabOverflowButtonUseCompactSizes() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(30);

		auto *dock = window.findChild<QDockWidget *>(QStringLiteral("fileTreeDock"));
		QVERIFY(dock != nullptr);
		auto *close = dock->findChild<QAbstractButton *>(QStringLiteral("qt_dockwidget_closebutton"));
		QVERIFY(close != nullptr);
		QCOMPARE(close->iconSize(), QSize(14, 14));
		QVERIFY(close->minimumWidth() >= 20);
		QVERIFY(close->minimumHeight() >= 20);

		auto *bar = window.findChild<svedit::EditorTabBar *>();
		QVERIFY(bar != nullptr);
		auto *overflow = bar->findChild<QToolButton *>(QStringLiteral("editorTabOverflowButton"));
		QVERIFY(overflow != nullptr);
		QVERIFY(overflow->isHidden());
		QVERIFY(overflow->autoRaise());
		QCOMPARE(overflow->focusPolicy(), Qt::NoFocus);
	}

	void cleanDocumentIsNotSnapshotted() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(50);
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("clean.sv"))));

		window.snapshotNow();
		RecoveryStore store(QDir(stateDir).filePath(QStringLiteral("recovery")));
		QCOMPARE(store.list().size(), 0); // 未修改的文档不留快照
	}

	void openingSearchPrefillsSelectedSignalAndSelectsIt() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		QFile source(file);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module top;\nwire toPM_NTC_P;\nendmodule\n");
		source.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QString signal = QStringLiteral("toPM_NTC_P");
		const QString text = editor->documentText();
		const int offset = text.indexOf(signal);
		QVERIFY(offset >= 0);
		const int line = text.left(offset).count(QLatin1Char('\n'));
		const int lineStart = text.lastIndexOf(QLatin1Char('\n'), offset - 1) + 1;
		editor->selectRange(line, offset - lineStart, signal.size());
		QCOMPARE(editor->selectedText(), signal);
		editor->setFocus();
		QAction *findAction = nullptr;
		for (QAction *action : window.findChildren<QAction *>()) {
			if (action->shortcut() == QKeySequence(QKeySequence::Find))
				findAction = action;
		}
		QVERIFY(findAction != nullptr);
		findAction->trigger();
		QTest::qWait(50);

		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		auto *find = panel->findChild<QLineEdit *>(QStringLiteral("searchFindEdit"));
		QVERIFY(find != nullptr);
		QCOMPARE(find->text(), signal);
		QTRY_VERIFY(find->hasFocus());
		QCOMPARE(find->selectedText(), signal);
	}

	void projectSearchFromPanelPopulatesResults() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());

		{
			QFile a(QDir(dir.path()).filePath(QStringLiteral("a.sv")));
			QVERIFY(a.open(QIODevice::WriteOnly));
			a.write("module a;\nendmodule\n");
			QFile b(QDir(dir.path()).filePath(QStringLiteral("b.sv")));
			QVERIFY(b.open(QIODevice::WriteOnly));
			b.write("module b;\nendmodule\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();

		svedit::SearchPanel *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		// 搜索面板现在在独立浮动窗口中；显示其所属顶层窗口即可测试真实交互。
		panel->window()->show();
		QTest::qWait(50);
		svedit::SearchOptions options;
		options.pattern = QStringLiteral("endmodule");
		panel->setOptions(options);
		panel->setRootPath(dir.path());
		panel->setProjectScope(true);
		auto *findEdit = panel->findChild<QLineEdit *>(QStringLiteral("searchFindEdit"));
		auto *replaceEdit = panel->findChild<QLineEdit *>(QStringLiteral("searchReplaceEdit"));
		QVERIFY(findEdit != nullptr);
		QVERIFY(replaceEdit != nullptr);

		QPushButton *searchButton = panel->findChild<QPushButton *>(
			QStringLiteral("searchProjectButton"));
		QVERIFY(searchButton != nullptr);
		QTest::mouseClick(searchButton, Qt::LeftButton);

		QTreeWidget *tree = panel->findChild<QTreeWidget *>();
		QVERIFY(tree != nullptr);
		QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 2, 8000);
	}

	void addPathToProjectUpdatesProjectFileAndFileList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		QFile a(QDir(root).filePath(QStringLiteral("a.sv")));
		QVERIFY(a.open(QIODevice::WriteOnly));
		a.write("module a; endmodule\n");
		a.close();
		QFile b(QDir(root).filePath(QStringLiteral("b.sv")));
		QVERIFY(b.open(QIODevice::WriteOnly));
		b.write("module b; endmodule\n");
		b.close();
		const QString projectPath = QDir(root).filePath(QStringLiteral("p.svedit-project"));
		QFile project(projectPath);
		QVERIFY(project.open(QIODevice::WriteOnly));
		project.write("-name p\n-base .\n-file a.sv\n");
		project.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QCOMPARE(window.hierarchyPanel()->fileItemCount(), 1);
		QVERIFY2(window.addPathToProject(QDir(root).filePath(QStringLiteral("b.sv")), &error),
			qPrintable(error));
		QCOMPARE(window.hierarchyPanel()->fileItemCount(), 2);
		QFile updated(projectPath);
		QVERIFY(updated.open(QIODevice::ReadOnly));
		const QString text = QString::fromUtf8(updated.readAll());
		updated.close();
		QVERIFY2(text.contains(QStringLiteral("-file b.sv")), qPrintable(text));
		QCOMPARE(window.addPathToProject(QDir(root).filePath(QStringLiteral("b.sv")), &error), false);
		QVERIFY2(error.contains(QStringLiteral("已在项目")), qPrintable(error));

		// 目录写入 -incdir，重复添加应被拒绝。
		const QString includeDir = QDir(root).filePath(QStringLiteral("inc dir"));
		QVERIFY(QDir().mkpath(includeDir));
		QVERIFY2(window.addPathToProject(includeDir, &error), qPrintable(error));
		QFile withInclude(projectPath);
		QVERIFY(withInclude.open(QIODevice::ReadOnly));
		const QString includeText = QString::fromUtf8(withInclude.readAll());
		withInclude.close();
		QVERIFY2(includeText.contains(QStringLiteral("-incdir \"inc dir\"")),
			qPrintable(includeText));
		QCOMPARE(window.addPathToProject(includeDir, &error), false);
		QVERIFY2(error.contains(QStringLiteral("include")), qPrintable(error));

		// .f 项目：追加源文件时直接写相对 baseDir 的裸路径。
		const QString listPath = QDir(root).filePath(QStringLiteral("files.f"));
		QFile list(listPath);
		QVERIFY(list.open(QIODevice::WriteOnly));
		list.write("a.sv\n");
		list.close();
		MainWindow fileListWindow;
		fileListWindow.setRestoreOnStartup(false);
		QVERIFY2(fileListWindow.openFileList(listPath, &error), qPrintable(error));
		QVERIFY2(fileListWindow.addPathToProject(QDir(root).filePath(QStringLiteral("b.sv")),
			&error), qPrintable(error));
		QFile listUpdated(listPath);
		QVERIFY(listUpdated.open(QIODevice::ReadOnly));
		const QString listText = QString::fromUtf8(listUpdated.readAll());
		listUpdated.close();
		QVERIFY2(listText.contains(QStringLiteral("b.sv")), qPrintable(listText));
		QCOMPARE(fileListWindow.hierarchyPanel()->fileItemCount(), 2);
		// 文件列表临时项目提供「保存为项目…」入口。
		QAction *saveAsProject = fileListWindow.findChild<QAction *>(
			QStringLiteral("actionSaveProjectAs"));
		QVERIFY(saveAsProject != nullptr);
		QVERIFY2(saveAsProject->isEnabled(), "临时文件列表项目应可保存为项目");
		QToolButton *saveHint = fileListWindow.findChild<QToolButton *>(
			QStringLiteral("saveProjectHintButton"));
		QVERIFY(saveHint != nullptr);
		QVERIFY2(!saveHint->isHidden(), "临时文件列表项目应在状态栏给保存提示");

		QVERIFY2(fileListWindow.addPathToProject(includeDir, &error), qPrintable(error));
		QFile listWithInclude(listPath);
		QVERIFY(listWithInclude.open(QIODevice::ReadOnly));
		const QString listIncludeText = QString::fromUtf8(listWithInclude.readAll());
		listWithInclude.close();
		QVERIFY2(listIncludeText.contains(QStringLiteral("+incdir+\"inc dir\"")),
			qPrintable(listIncludeText));
		QCOMPARE(fileListWindow.addPathToProject(includeDir, &error), false);
		QVERIFY2(error.contains(QStringLiteral("include")), qPrintable(error));
	}

	void externalModificationReloadsCleanDocumentAndKeepsCaret() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("external.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("alpha\nbeta\ngamma\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->selectRange(1, 0, 0);
		QTest::qWait(20);
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
			f.write("alpha\nBETA\ngamma\ndelta\n");
		}
		window.checkExternalChanges(true, true);
		QCOMPARE(editor->documentText(), QStringLiteral("alpha\nBETA\ngamma\ndelta\n"));
		QCOMPARE(static_cast<int>(editor->send(SCI_LINEFROMPOSITION,
			editor->send(SCI_GETCURRENTPOS))), 1);
		QVERIFY(!window.currentDocument()->isDirty());

		// 重载已刷新磁盘基准：之后的正常保存不应再被当成外部修改冲突。
		const QByteArray appended("edit\n");
		editor->send(SCI_APPENDTEXT, appended.size(),
			reinterpret_cast<sptr_t>(appended.constData()));
		QVERIFY(window.currentDocument()->isDirty());
		QString error;
		QVERIFY2(window.currentDocument()->saveCurrent(editor->documentText(), &error),
			qPrintable(error));

		// 文件被其他程序删除：保留编辑器内容，只提示一次，不崩溃。
		QVERIFY(QFile::remove(file));
		window.checkExternalChanges(true, true);
		QVERIFY(!editor->documentText().isEmpty());
		window.checkExternalChanges(true, true);
	}

	void externalModificationKeepsDirtyBufferAndSaveStaysProtected() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("dirty.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("one\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QByteArray appended("edit\n");
		editor->send(SCI_APPENDTEXT, appended.size(),
			reinterpret_cast<sptr_t>(appended.constData()));
		QTRY_VERIFY(window.currentDocument()->isDirty());
		QTest::qWait(20);
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
			f.write("TWO!\n");
		}
		// prompt=false：只做检测，不弹窗；脏文档不得被静默重载。
		window.checkExternalChanges(true, false);
		QCOMPARE(editor->documentText(), QStringLiteral("one\nedit\n"));
		QVERIFY(window.currentDocument()->isDirty());
		QString error;
		QVERIFY(!window.currentDocument()->saveCurrent(editor->documentText(), &error));
		QVERIFY2(error.contains(QStringLiteral("磁盘版本已变化")), qPrintable(error));
		QFile disk(file);
		QVERIFY(disk.open(QIODevice::ReadOnly));
		QCOMPARE(QString::fromUtf8(disk.readAll()), QStringLiteral("TWO!\n"));
	}

	void externalPollingChecksVisibleFirstAndRotatesBatches() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const int tabCount = 10;
		QStringList files;
		for (int i = 0; i < tabCount; ++i) {
			const QString file = QDir(dir.path()).filePath(QStringLiteral("tab%1.sv").arg(i));
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("v0\n");
			files.append(file);
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		for (const QString &file : files)
			QVERIFY(window.openPath(file));
		window.show();
		EditorView *visibleEditor = window.currentEditor();
		QVERIFY(visibleEditor != nullptr);

		for (int i = 0; i < tabCount; ++i) {
			QFile f(files.at(i));
			QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
			f.write(QStringLiteral("changed-%1\n").arg(i).toUtf8());
		}
		auto changedCount = [&window, &files] {
			int changed = 0;
			for (EditorView *view : window.findChildren<EditorView *>()) {
				if (files.contains(view->filePath())
					&& view->documentText().startsWith(QStringLiteral("changed-")))
					++changed;
			}
			return changed;
		};
		window.checkExternalChanges(true, false);
		// 可见页必须优先：它是最后打开的 tab，不在首轮的 7 个轮转名额里。
		QCOMPARE(changedCount(), 8);
		QVERIFY(visibleEditor->documentText().startsWith(QStringLiteral("changed-")));
		window.checkExternalChanges(true, false);
		QCOMPARE(changedCount(), tabCount);
	}

	void externalProjectConfigChangeReloadsEditorAndProject() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		for (const QString &name : {QStringLiteral("a.sv"), QStringLiteral("b.sv")}) {
			QFile f(QDir(root).filePath(name));
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module top; endmodule\n");
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("p.svedit-project"));
		{
			QFile f(projectPath);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("-name p\n-base .\n-file a.sv\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(projectPath));
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QCOMPARE(window.hierarchyPanel()->fileItemCount(), 1);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QCOMPARE(editor->filePath(), projectPath);
		QTest::qWait(20);
		{
			QFile f(projectPath);
			QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Append));
			f.write("-file b.sv\n");
		}
		window.checkExternalChanges(true, true);
		QVERIFY2(editor->documentText().contains(QStringLiteral("-file b.sv")),
			qPrintable(editor->documentText()));
		QVERIFY(!window.currentDocument()->isDirty());
		QCOMPARE(window.hierarchyPanel()->fileItemCount(), 2);
	}

	void addPathToProjectRejectsIncludeChainFile() {
		// include 链文件已经在工程里：显式再加入会变成独立编译单元，应被拒绝。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR",
			QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		{
			QFile top(QDir(root).filePath(QStringLiteral("top.sv")));
			QVERIFY(top.open(QIODevice::WriteOnly));
			top.write("`include \"leaf_inc.sv\"\nmodule top; endmodule\n");
		}
		{
			QFile leaf(QDir(root).filePath(QStringLiteral("leaf_inc.sv")));
			QVERIFY(leaf.open(QIODevice::WriteOnly));
			leaf.write("// leaf\n");
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("p.svedit-project"));
		{
			QFile project(projectPath);
			QVERIFY(project.open(QIODevice::WriteOnly));
			project.write("-name p\n-base .\n-file top.sv\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QCOMPARE(window.addPathToProject(QDir(root).filePath(QStringLiteral("leaf_inc.sv")),
			&error), false);
		QVERIFY2(error.contains(QStringLiteral("include")), qPrintable(error));
	}

	void addPathToProjectRefreshesOpenConfigEditor() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		for (const QString &name : {QStringLiteral("a.sv"), QStringLiteral("b.sv")}) {
			QFile f(QDir(root).filePath(name));
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module top; endmodule\n");
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("p.svedit-project"));
		{
			QFile f(projectPath);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("-name p\n-base .\n-file a.sv\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(projectPath));
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QCOMPARE(editor->filePath(), projectPath);

		QVERIFY2(window.addPathToProject(QDir(root).filePath(QStringLiteral("b.sv")), &error),
			qPrintable(error));
		QVERIFY2(editor->documentText().contains(QStringLiteral("-file b.sv")),
			qPrintable(editor->documentText()));
		QVERIFY(!window.currentDocument()->isDirty());
		QCOMPARE(window.hierarchyPanel()->fileItemCount(), 2);

		// 本进程写入后基准已同步：再编辑保存不应弹出“磁盘已变化”冲突。
		const QByteArray appended("# note\n");
		editor->send(SCI_APPENDTEXT, appended.size(),
			reinterpret_cast<sptr_t>(appended.constData()));
		QString saveError;
		QVERIFY2(window.currentDocument()->saveCurrent(editor->documentText(), &saveError),
			qPrintable(saveError));
	}

	void fileTreeBackFromTrashReturnsToPreviousWorkspace() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QByteArray oldHome = qgetenv("HOME");
		const QByteArray oldXdg = qgetenv("XDG_DATA_HOME");
		const QString dataHome = dir.filePath(QStringLiteral("xdg"));
		qputenv("HOME", dir.path().toLocal8Bit());
		qputenv("XDG_DATA_HOME", dataHome.toLocal8Bit());
		qputenv("SVEDIT_STATE_DIR", dir.filePath(QStringLiteral("state")).toLocal8Bit());
		const QString workspace = dir.filePath(QStringLiteral("work"));
		const QString sub = dir.filePath(QStringLiteral("work/sub"));
		QVERIFY(QDir().mkpath(sub));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(30);
		window.setWorkspaceRoot(workspace);
		window.setWorkspaceRoot(sub);
		svedit::FileTreePanel *tree = window.fileTreePanel();
		QVERIFY(tree != nullptr);
		auto *back = tree->findChild<QToolButton *>(QStringLiteral("fileTreeBackButton"));
		QVERIFY(back != nullptr);
		QVERIFY2(back->isEnabled(), "进入回收站前应可返回上一个目录");

		QString error;
		QVERIFY2(tree->switchToTrash(&error), qPrintable(error));
		QVERIFY(tree->trashMode());
		QVERIFY2(back->isEnabled(), "回收站模式必须保留返回工作区的入口");
		QTest::mouseClick(back, Qt::LeftButton);
		QTRY_VERIFY(!tree->trashMode());
		QCOMPARE(tree->rootDirectory(), QFileInfo(sub).canonicalFilePath());
		QCOMPARE(window.workspaceRoot(), QFileInfo(sub).canonicalFilePath());

		// 回到工作区后再按返回，才沿普通工作目录历史回到上一级。
		QVERIFY(back->isEnabled());
		QTest::mouseClick(back, Qt::LeftButton);
		QTRY_COMPARE(tree->rootDirectory(), QFileInfo(workspace).canonicalFilePath());
		// 只有当前目录一条历史时普通返回本应禁用；进入回收站后仍必须能回来。
		QVERIFY(!back->isEnabled());
		QVERIFY2(tree->switchToTrash(&error), qPrintable(error));
		QVERIFY2(back->isEnabled(), "单条历史时回收站仍应提供返回工作区");
		QTest::mouseClick(back, Qt::LeftButton);
		QTRY_VERIFY(!tree->trashMode());
		QCOMPARE(tree->rootDirectory(), QFileInfo(workspace).canonicalFilePath());
		qputenv("HOME", oldHome);
		qputenv("XDG_DATA_HOME", oldXdg);
	}

	void fileTreeIconViewMenuTogglesPanel() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QTest::qWait(30);
		QAction *action = window.findChild<QAction *>(QStringLiteral("actionFileTreeIcons"));
		QVERIFY(action != nullptr);
		QVERIFY(action->isCheckable());
		QVERIFY(!window.fileTreePanel()->iconMode());
		action->trigger();
		QVERIFY(window.fileTreePanel()->iconMode());
		action->trigger();
		QVERIFY(!window.fileTreePanel()->iconMode());
	}

	void wholeProjectSearchIncludesUserFilesAndOptionalUvmLibrary() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		QFile user(QDir(root).filePath(QStringLiteral("user.sv")));
		QVERIFY(user.open(QIODevice::WriteOnly));
		user.write("module user; // MARKER_USER\nendmodule\n");
		user.close();
		QVERIFY(QDir().mkpath(QDir(root).filePath(QStringLiteral("uvm/src"))));
		QFile library(QDir(root).filePath(QStringLiteral("uvm/src/uvm_pkg.sv")));
		QVERIFY(library.open(QIODevice::WriteOnly));
		library.write("package uvm_pkg; // MARKER_LIB\nendpackage\n");
		library.close();
		const QString projectFile = QDir(root).filePath(QStringLiteral("proj.svedit-project"));
		QFile project(projectFile);
		QVERIFY(project.open(QIODevice::WriteOnly));
		project.write(QStringLiteral("-name p\n-base %1\n-file user.sv\n-uvm_home %1/uvm\n-uvm\n")
			.arg(root).toUtf8());
		project.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		auto *tabs = panel->findChild<QTabWidget *>(QStringLiteral("searchTabs"));
		QVERIFY(tabs != nullptr);
		QVERIFY2(!tabs->isTabEnabled(3), "没有项目时“项目中查找”页签不可选");

		QString error;
		QVERIFY2(window.openProject(projectFile, &error), qPrintable(error));
		QVERIFY(tabs->isTabEnabled(3));
		panel->setWholeProjectScope(true);
		svedit::SearchOptions options;
		options.pattern = QStringLiteral("MARKER");
		panel->setOptions(options);
		auto *uvmBox = panel->findChild<QCheckBox *>(QStringLiteral("searchIncludeUvmLibrary"));
		QVERIFY(uvmBox != nullptr);
		QVERIFY2(uvmBox->isVisible(), "项目启用 UVM 后应显示“含 UVM 库”");
		QVERIFY(uvmBox->isEnabled());
		QVERIFY(!uvmBox->isChecked());
		QPushButton *searchButton = panel->findChild<QPushButton *>(
			QStringLiteral("searchProjectAllButton"));
		QVERIFY(searchButton != nullptr);
		QTreeWidget *tree = panel->findChild<QTreeWidget *>();
		QVERIFY(tree != nullptr);

		QTest::mouseClick(searchButton, Qt::LeftButton);
		QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 1, 8000);

		uvmBox->setChecked(true);
		QTest::mouseClick(searchButton, Qt::LeftButton);
		QTRY_COMPARE_WITH_TIMEOUT(tree->topLevelItemCount(), 2, 8000);
	}

	/// M3 退出条件：未提交拼音不得进入文档、保存结果或恢复快照
	void preeditNeverEntersDocumentSaveOrSnapshot() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("p.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nendmodule\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		window.enableBuiltinPinyin(); // 加载词库并让系统输入法让路
		auto *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setFocus();

		QCOMPARE(editor->gvimMode(), EditorView::GvimMode::Normal);
		QTest::keyClick(editor, Qt::Key_I);
		QCOMPARE(editor->gvimMode(), EditorView::GvimMode::Insert);
		// 先提交一个真实字符让文档变脏，再输入未确认拼音
		editor->insertCommittedText(QStringLiteral("x"));
		for (const QChar ch : QStringLiteral("nihao")) {
			QKeyEvent event(QEvent::KeyPress, ch.toUpper().unicode(), Qt::NoModifier, QString(ch));
			QApplication::sendEvent(editor, &event);
		}
		QVERIFY2(!editor->documentText().contains(QStringLiteral("nihao")),
			qPrintable(editor->documentText()));

		// 快照：只应包含已提交内容
		window.snapshotNow();
		RecoveryStore recovery(QDir(stateDir).filePath(QStringLiteral("recovery")));
		const QVector<RecoveryRecord> records = recovery.list();
		QCOMPARE(records.size(), 1);
		QVERIFY2(!records.at(0).content.contains(QStringLiteral("nihao")),
			qPrintable(records.at(0).content));
		QVERIFY(records.at(0).content.contains(QStringLiteral("x")));

		// 保存：文件同样不得出现拼音
		QString error;
		QVERIFY2(window.currentDocument()->saveCurrent(editor->documentText(), &error),
			qPrintable(error));
		QFile saved(file);
		QVERIFY(saved.open(QIODevice::ReadOnly));
		const QString disk = QString::fromUtf8(saved.readAll());
		QVERIFY2(!disk.contains(QStringLiteral("nihao")), qPrintable(disk));
		QVERIFY(disk.contains(QStringLiteral("x")));
		QVERIFY(editor->inputController()->isPreeditActive());
		QCOMPARE(editor->inputController()->preeditRaw(), QStringLiteral("nihao"));
	}

	void pinyinUserStateLoadsWithoutBaseAndFlushesOnClose() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.path().toLocal8Bit());
		AppSettings settings;
		settings.builtinPinyin = false;
		settings.pinyinLearning = false;
		QVERIFY(SettingsStore().save(settings));
		const QString learningPath = dir.filePath(QStringLiteral("pinyin_learning.json"));
		{
			svedit::PinyinUserStore initial;
			QVERIFY(initial.load(learningPath));
			initial.learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
			QVERIFY(initial.flush());
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(makeSample(dir.path(), QStringLiteral("learning.sv"))));
		auto *engine = window.currentEditor()->inputController()->engine();
		QVERIFY(engine);
		QCOMPARE(engine->entryCount(), 0);
		QVERIFY(engine->sourcePath().isEmpty());
		auto *store = engine->userStore();
		QVERIFY(store);
		QVERIFY(!store->learningEnabled());
		QCOMPARE(store->entries().size(), 1);
		const int count = store->entries().first().count;
		store->learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
		QCOMPARE(store->entries().first().count, count);
		QVERIFY(!engine->lookup(QStringLiteral("fuweichuangkou")).isEmpty());
		window.enableBuiltinPinyin();
		QVERIFY(!engine->sourcePath().isEmpty()); // 用户词已可用也不能跳过首次基础加载
		store->setLearningEnabled(true);
		store->learn(QStringLiteral("释放"), QStringLiteral("shi fang"), true);
		QVERIFY(window.close());
		// 窗口仍存活：验证的是 closeEvent 显式 flush，而非析构兜底。
		svedit::PinyinUserStore reopened;
		QVERIFY(reopened.load(learningPath));
		QCOMPARE(reopened.entries().size(), 2);
	}

	void sessionStateTracksOpenTabs() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);

		const QString first = makeSample(dir.path(), QStringLiteral("s1.sv"));
		const QString second = makeSample(dir.path(), QStringLiteral("s2.sv"));
		QVERIFY(window.openPath(first));
		QVERIFY(window.openPath(second));
		window.currentEditor()->send(SCI_SETSEL, 5, 5);

		const SessionState state = window.currentSessionState();
		QCOMPARE(state.documents.size(), 2);
		QCOMPARE(state.documents[1].filePath, QFileInfo(second).absoluteFilePath());
		QCOMPARE(state.activeIndex, 1);
		QCOMPARE(state.documents[1].caret, 5);
	}

	void restoreSessionReopensProjectAndFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = QDir(dir.path()).filePath(QStringLiteral("resume-proj"));
		QVERIFY(QDir().mkpath(root));
		const auto write = [](const QString &path, const QByteArray &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
				return false;
			file.write(text);
			return true;
		};
		QVERIFY(write(QDir(root).filePath(QStringLiteral("a.sv")), "module a; endmodule\n"));
		QVERIFY(write(QDir(root).filePath(QStringLiteral("b.sv")), "module b; endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("p.svedit-project"));
		QVERIFY(write(projectPath, "-name p\n-base .\n-workspace .\n"
			"-file a.sv\n-file b.sv\n"));
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			QString error;
			QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
			QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("a.sv"))));
			QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("b.sv"))));
			const SessionState state = window.currentSessionState();
			QCOMPARE(state.projectFile, svedit::project::canonicalHistoryPath(projectPath));
			QCOMPARE(state.documents.size(), 2);
			QVERIFY(window.close());
		}

		MainWindow resumed;
		resumed.setRestoreOnStartup(false);
		resumed.restoreSession();
		QVERIFY2(resumed.hasProject(), "恢复会话必须同时打开项目");
		QCOMPARE(svedit::project::canonicalHistoryPath(resumed.currentSessionState().projectFile),
			svedit::project::canonicalHistoryPath(projectPath));
		QCOMPARE(resumed.tabCount(), 2);
		for (int i = 0; i < resumed.tabCount(); ++i) {
			const QString file = resumed.currentSessionState().documents.value(i).filePath;
			QVERIFY(!file.isEmpty());
		}
	}

	void findWrapsAndReportsStatus() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("wrap.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nmodule b;\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		svedit::SearchOptions options;
		options.pattern = QStringLiteral("module");
		panel->setOptions(options);
		panel->setSelectionScope(false);

		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 1/2")), qPrintable(panel->statusText()));
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 2/2")), qPrintable(panel->statusText()));
		// 第三次从末尾回卷：必须给出"已回到开头"，否则用户会以为没有反应
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 1/2")), qPrintable(panel->statusText()));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已回到开头")), qPrintable(panel->statusText()));
	}

	void findAndCountAcrossOpenDocuments() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString fileA = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString fileB = QDir(dir.path()).filePath(QStringLiteral("b.sv"));
		{
			QFile f(fileA);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nendmodule\n");
		}
		{
			QFile f(fileB);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module b;\nendmodule\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(fileA));
		QVERIFY(window.openPath(fileB));
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		svedit::SearchOptions options;
		options.pattern = QStringLiteral("module");
		options.wholeWord = true;
		panel->setOptions(options);
		panel->setCurrentTab(0);
		auto *openDocs = panel->findChild<QRadioButton *>(
			QStringLiteral("searchScopeOpenDocuments"));
		QVERIFY(openDocs != nullptr);
		openDocs->setChecked(true);
		QVERIFY(panel->openDocumentsScope());

		auto *count = panel->findChild<QPushButton *>(QStringLiteral("searchCountButton"));
		QVERIFY(count != nullptr);
		count->click();
		QVERIFY2(panel->statusText().contains(QStringLiteral("打开文档命中 2 处（2 个文件）")),
			qPrintable(panel->statusText()));

		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("b.sv")),
			qPrintable(panel->statusText()));
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("a.sv")),
			qPrintable(panel->statusText()));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已跳转")),
			qPrintable(panel->statusText()));
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(fileA).canonicalFilePath());
	}

	void findStartsFromCaretInBothDirections() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("caret.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nmodule b;\nmodule c;\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		SearchOptions options;
		options.pattern = QStringLiteral("module");
		panel->setOptions(options);
		panel->setSelectionScope(false);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);

		// 光标在第二行行首：向下第一处应是第 2/3 处（而不是从文件开头算的第 1 处）。
		editor->setCaretPosition(1, 0);
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 2/3")),
			qPrintable(panel->statusText()));
		// 再向下推进到第 3/3 处。
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 3/3")),
			qPrintable(panel->statusText()));
		// 向上从当前命中回到第 2/3 处。
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, true)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 2/3")),
			qPrintable(panel->statusText()));

		// 把光标放到第三行行尾再向上：第一处应是光标之前的第 3/3 处。
		editor->setCaretPosition(2, QByteArray("module c;").size());
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, true)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 3/3")),
			qPrintable(panel->statusText()));

		// 光标在文末向下：循环开启时回卷到第 1/3 处并提示。
		editor->setCaretPosition(2, QByteArray("module c;").size());
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 1/3")),
			qPrintable(panel->statusText()));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已回到开头")),
			qPrintable(panel->statusText()));

		// 关闭循环查找：光标在文末向下不再从文件开头兜底。
		auto *loop = panel->findChild<QCheckBox *>(QStringLiteral("searchLoop"));
		QVERIFY(loop != nullptr);
		loop->setChecked(false);
		editor->setCaretPosition(2, QByteArray("module c;").size());
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已到末尾")),
			qPrintable(panel->statusText()));
	}

	void findAcrossOpenDocumentsStartsAtCaret() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString fileA = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString fileB = QDir(dir.path()).filePath(QStringLiteral("b.sv"));
		{
			QFile f(fileA);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nendmodule\n");
		}
		{
			QFile f(fileB);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module b;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(fileA));
		QVERIFY(window.openPath(fileB));
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		SearchOptions options;
		options.pattern = QStringLiteral("module");
		options.wholeWord = true;
		panel->setOptions(options);
		panel->setCurrentTab(0);
		auto *openDocs = panel->findChild<QRadioButton *>(
			QStringLiteral("searchScopeOpenDocuments"));
		QVERIFY(openDocs != nullptr);
		openDocs->setChecked(true);
		QVERIFY(panel->openDocumentsScope());
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		// 光标放到 b.sv 末行（最后一处命中之后）：向下应从下一个文档的命中算起。
		editor->setCaretPosition(1, 0);
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("a.sv")),
			qPrintable(panel->statusText()));
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).canonicalFilePath(),
			QFileInfo(fileA).canonicalFilePath());
	}

	void findWithoutLoopStopsAtEdge() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("no-loop.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nmodule b;\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		SearchOptions options;
		options.pattern = QStringLiteral("module");
		panel->setOptions(options);
		panel->setSelectionScope(false);
		auto *loop = panel->findChild<QCheckBox *>(QStringLiteral("searchLoop"));
		QVERIFY(loop != nullptr);
		loop->setChecked(false);

		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 1/2")), qPrintable(panel->statusText()));
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("第 2/2")), qPrintable(panel->statusText()));
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已到末尾")), qPrintable(panel->statusText()));
	}

	void searchPanelMarksCopiesAndClears() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("marks.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("alpha alpha\nbeta alpha\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		panel->setSearchText(QStringLiteral("alpha"));
		panel->setCurrentTab(4);

		auto *markAll = panel->findChild<QPushButton *>(QStringLiteral("searchMarkAllButton"));
		auto *copy = panel->findChild<QPushButton *>(QStringLiteral("searchMarkCopyButton"));
		auto *clear = panel->findChild<QPushButton *>(QStringLiteral("searchMarkClearButton"));
		QVERIFY(markAll && copy && clear);
		QTest::mouseClick(markAll, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->markedText(),
			QStringLiteral("alpha\nalpha\nalpha"));
		// Scintilla 指示器颜色按 BGR 存储；红色样式必须写成 0x3539E5。
		QCOMPARE(static_cast<long>(window.currentEditor()->send(SCI_INDICGETFORE, 16)),
			0x3539E5L);
		// 再次全部标记不应把同一区间复制两遍。
		QTest::mouseClick(markAll, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->markedText(),
			QStringLiteral("alpha\nalpha\nalpha"));

		QTest::mouseClick(copy, Qt::LeftButton);
		QCOMPARE(QApplication::clipboard()->text(),
			QStringLiteral("alpha\nalpha\nalpha"));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已复制")),
			qPrintable(panel->statusText()));

		QTest::mouseClick(clear, Qt::LeftButton);
		QVERIFY(window.currentEditor()->markedText().isEmpty());
	}

	void replaceSupportsEmptyText() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("empty-replace.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("foo\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		panel->setSearchText(QStringLiteral("foo"));
		panel->setCurrentTab(1);
		auto *replace = panel->findChild<QPushButton *>(QStringLiteral("searchReplaceButton"));
		QVERIFY(replace != nullptr);
		QTest::mouseClick(replace, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(), QStringLiteral("\n"));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已替换 1 处")),
			qPrintable(panel->statusText()));
	}

	void repeatedReplaceSkipsInsertedPattern() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("repeat-replace.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("foo foo foo\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		panel->setSearchText(QStringLiteral("foo"));
		panel->setCurrentTab(1);
		auto *replacement = panel->findChild<QLineEdit *>(QStringLiteral("searchReplaceEdit"));
		QVERIFY(replacement != nullptr);
		replacement->setText(QStringLiteral("foobar"));
		auto *replace = panel->findChild<QPushButton *>(QStringLiteral("searchReplaceButton"));
		QVERIFY(replace != nullptr);
		QTest::mouseClick(replace, Qt::LeftButton);
		// 每点一次替换只前进一处：被替换的命中消失后，下一次必须落在紧邻的下一处，
		// 不能按旧命中序号递增而跳过一个。
		QCOMPARE(window.currentEditor()->documentText(),
			QStringLiteral("foobar foo foo\n"));
		QTest::mouseClick(replace, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(),
			QStringLiteral("foobar foobar foo\n"));
		QTest::mouseClick(replace, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(),
			QStringLiteral("foobar foobar foobar\n"));
	}

	void replaceUsesExistingSelectionWhenItMatches() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("selection-replace.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("foo bar foo\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		panel->setSearchText(QStringLiteral("foo"));
		panel->setCurrentTab(1);
		auto *replacement = panel->findChild<QLineEdit *>(QStringLiteral("searchReplaceEdit"));
		QVERIFY(replacement != nullptr);
		replacement->setText(QStringLiteral("baz"));
		window.currentEditor()->selectRange(0, 0, 3);
		auto *replace = panel->findChild<QPushButton *>(QStringLiteral("searchReplaceButton"));
		QVERIFY(replace != nullptr);
		QTest::mouseClick(replace, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(),
			QStringLiteral("baz bar foo\n"));
	}

	void extendedSearchReplacesAcrossLines() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("multiline.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("foo\nbar\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		window.show();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		panel->setSearchText(QStringLiteral("foo\\nbar"));
		panel->setCurrentTab(1);
		auto *expanded = panel->findChild<QRadioButton *>(
			QStringLiteral("searchModeExpanded"));
		QVERIFY(expanded != nullptr);
		expanded->setChecked(true);
		auto *replacement = panel->findChild<QLineEdit *>(QStringLiteral("searchReplaceEdit"));
		QVERIFY(replacement != nullptr);
		replacement->setText(QStringLiteral("joined"));
		auto *replaceAll = panel->findChild<QPushButton *>(
			QStringLiteral("searchReplaceAllButton"));
		QVERIFY(replaceAll != nullptr);
		QTest::mouseClick(replaceAll, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(), QStringLiteral("joined\n"));
	}

	void searchPanelReplacesCurrentAndOpenDocuments() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString a = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString b = QDir(dir.path()).filePath(QStringLiteral("b.sv"));
		{
			QFile fa(a);
			QVERIFY(fa.open(QIODevice::WriteOnly));
			fa.write("foo foo\n");
			QFile fb(b);
			QVERIFY(fb.open(QIODevice::WriteOnly));
			fb.write("foo\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(a));
		QVERIFY(window.openPath(b));
		window.show();
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		panel->window()->show();
		QTest::qWait(50);
		panel->setSearchText(QStringLiteral("foo"));
		panel->setCurrentTab(1);
		auto *replacement = panel->findChild<QLineEdit *>(QStringLiteral("searchReplaceEdit"));
		QVERIFY(replacement != nullptr);
		replacement->setText(QStringLiteral("bar"));

		auto *replace = panel->findChild<QPushButton *>(QStringLiteral("searchReplaceButton"));
		auto *replaceAll = panel->findChild<QPushButton *>(
			QStringLiteral("searchReplaceAllButton"));
		QVERIFY(replace && replaceAll);
		QTest::mouseClick(replace, Qt::LeftButton);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QCOMPARE(editor->documentText(), QStringLiteral("bar\n"));
		QVERIFY(window.currentDocument()->isDirty());

		auto *openDocs = panel->findChild<QRadioButton *>(
			QStringLiteral("searchScopeOpenDocuments"));
		QVERIFY(openDocs != nullptr);
		openDocs->setChecked(true);
		QTest::mouseClick(replaceAll, Qt::LeftButton);
		QCOMPARE(window.currentEditor()->documentText(), QStringLiteral("bar\n"));
		bool sawA = false;
		for (EditorView *view : window.findChildren<EditorView *>()) {
			if (QFileInfo(view->filePath()) == QFileInfo(a)) {
				QCOMPARE(view->documentText(), QStringLiteral("bar bar\n"));
				sawA = true;
			}
		}
		QVERIFY(sawA);
	}

	void replaceAllHonorsSelectionScope() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("selreplace.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("foo foo\nfoo\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		auto *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->selectRange(0, 0, 7);
		panel->setSearchText(QStringLiteral("foo"));
		panel->setSelectionScope(true);
		QVERIFY(panel->selectionScope());
		panel->setCurrentTab(1);
		auto *replacement = panel->findChild<QLineEdit *>(QStringLiteral("searchReplaceEdit"));
		QVERIFY(replacement != nullptr);
		replacement->setText(QStringLiteral("bar"));
		auto *replaceAll = panel->findChild<QPushButton *>(
			QStringLiteral("searchReplaceAllButton"));
		QVERIFY(replaceAll != nullptr);
		replaceAll->click();
		QCOMPARE(editor->documentText(), QStringLiteral("bar bar\nfoo\n"));
	}

	void selectionScopeOnlySearchesSelection() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("sel.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nmodule b;\nmodule c;\n");
		}

		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		auto *panel = window.findChild<svedit::SearchPanel *>();
		QVERIFY(panel != nullptr);
		auto *editor = window.currentEditor();
		QVERIFY(editor != nullptr);

		// 只选中第二行的 module
		editor->selectRange(1, 0, 6);
		svedit::SearchOptions options;
		options.pattern = QStringLiteral("module");
		panel->setOptions(options);
		panel->setSelectionScope(true);

		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("命中 1 处")), qPrintable(panel->statusText()));
		// 再查一次：选区已缩成上一个命中，范围必须沿用（否则会变成在命中里找命中）
		QVERIFY(QMetaObject::invokeMethod(panel, "findRequested", Q_ARG(bool, false)));
		QVERIFY2(panel->statusText().contains(QStringLiteral("命中 1 处")), qPrintable(panel->statusText()));
		QVERIFY2(panel->statusText().contains(QStringLiteral("已回到开头")), qPrintable(panel->statusText()));
	}
	void verilogAutoResolvesModulesFromProjectIndex() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString rtl = QDir(root).filePath(QStringLiteral("rtl"));
		QVERIFY(QDir().mkpath(rtl));
		auto write = [&](const QString &name, const QByteArray &content) {
			QFile file(QDir(rtl).filePath(name));
			QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
			file.write(content);
		};
		write(QStringLiteral("child.sv"), QByteArray(
			"module child (input [3:0] din, output [3:0] dout);\n"
			"endmodule\n"));
		write(QStringLiteral("top.sv"), QByteArray(
			"module top (/*AUTOARG*/);\n"
			"  /*AUTOINPUT*/\n"
			"  /*AUTOOUTPUT*/\n"
			"  child u_child (/*AUTOINST*/);\n"
			"endmodule\n"));
		write(QStringLiteral("files.f"), QByteArray("top.sv\nchild.sv\n"));
		QFile project(QDir(root).filePath(QStringLiteral("auto_demo.svedit-project")));
		QVERIFY(project.open(QIODevice::WriteOnly));
		project.write("-name auto_demo\n-base .\n-workspace rtl\n-f rtl/files.f\n"
			"-filelistBase file\n");
		project.close();

		qputenv("SVEDIT_STATE_DIR", QDir(root).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(
			QStringLiteral("auto_demo.svedit-project")), &error), qPrintable(error));
		QVERIFY(window.openPath(QDir(rtl).filePath(QStringLiteral("top.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->expandVerilogAuto();
		const QString text = editor->documentText();
		QVERIFY2(text.contains(QStringLiteral(".din (din[3:0])")), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral(".dout (dout[3:0])")), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("input [3:0] din;")), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("output [3:0] dout;")), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("// Outputs")), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("// Inputs")), qPrintable(text));
	}

	void hierarchicalSignalPathUsesInstanceChain() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topPath = QDir(root).filePath(QStringLiteral("top.sv"));
		const QString childPath = QDir(root).filePath(QStringLiteral("child.sv"));
		{
			QFile f(topPath);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module top;\n  child u0 ();\n  child u1 ();\nendmodule\n");
		}
		{
			QFile f(childPath);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module child;\n  logic data;\nendmodule\n");
		}
		{
			QFile f(QDir(root).filePath(QStringLiteral("hier.svedit-project")));
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("-name hier\n-base .\n-workspace .\n-file top.sv\n-file child.sv\n-top top\n");
		}
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QString error;
		QVERIFY2(window.openProject(QDir(root).filePath(QStringLiteral("hier.svedit-project")), &error),
			qPrintable(error));
		QVERIFY(window.openPath(childPath));
		int candidates = 0;
		const QString path = window.signalPathForSymbol(QStringLiteral("data"), 1, &candidates);
		QCOMPARE(candidates, 2);
		QVERIFY2(path.startsWith(QStringLiteral("top.u")), qPrintable(path));
		QVERIFY2(path.endsWith(QStringLiteral(".data")), qPrintable(path));
		QVERIFY(window.signalPathForSymbol(QStringLiteral("not_a_signal"), 1, &candidates).isEmpty());
	}

	void signalPathFallsBackWithoutProject() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("solo.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module solo;\n  logic sig;\nendmodule\n");
		}
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		int candidates = 7;
		QCOMPARE(window.signalPathForSymbol(QStringLiteral("sig"), 1, &candidates),
			QStringLiteral("solo.sig"));
		QCOMPARE(candidates, 0);
	}

	void terminalActionOpensAtActiveFileDirectory() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString work = QDir(dir.path()).filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(work));
		const QString file = QDir(work).filePath(QStringLiteral("a.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nendmodule\n");
		}
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		{
			// 本用例只验证目录跟随；显式用行式后端，避免与完整终端渲染时序耦合。
			svedit::AppSettings settings;
			settings.terminalOpenMode = QStringLiteral("embedded");
			settings.terminalBackend = QStringLiteral("line");
			svedit::SettingsStore store(
				QDir(dir.path()).filePath(QStringLiteral("state/settings.json")));
			QString err;
			QVERIFY2(store.save(settings, &err), qPrintable(err));
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		QAction *action = window.findChild<QAction *>(QStringLiteral("actionOpenTerminal"));
		QVERIFY(action != nullptr);
		auto *toolbar = window.findChild<QToolBar *>(QStringLiteral("mainToolBar"));
		QVERIFY(toolbar != nullptr);
		QVERIFY(toolbar->actions().contains(action));
		auto *panel = window.findChild<svedit::TerminalPanel *>(QStringLiteral("terminalPanel"));
		QVERIFY(panel != nullptr);
		auto *stack = window.findChild<QStackedWidget *>(QStringLiteral("issuesOutputStack"));
		QVERIFY(stack != nullptr);
		// 工具栏“终端”改为内嵌：切到输出坞的终端页并在当前文件目录起 shell。
		action->trigger();
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(panel));
		QVERIFY2(panel->running(), "embedded shell did not start");
		panel->sendBytes(QByteArrayLiteral("pwd\n"));
		const QString expected = QDir(work).canonicalPath();
		QTRY_VERIFY2(panel->plainText().contains(expected), qPrintable(panel->plainText()));

		// 文件树右键“在这里打开终端”指向显式目录：已在跑的 shell 里 cd 过去。
		const QString other = QDir(dir.path()).filePath(QStringLiteral("other dir"));
		QVERIFY(QDir().mkpath(other));
		window.openTerminalAt(other);
		QVERIFY(panel->running());
		panel->sendBytes(QByteArrayLiteral("pwd\n"));
		const QString expectedOther = QDir(other).canonicalPath();
		QTRY_VERIFY2(panel->plainText().contains(expectedOther), qPrintable(panel->plainText()));
		panel->stopShell();
	}

	void terminalPathHintJoinsSyntaxHintMenuOnlyWhileTerminalShown() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString work = QDir(dir.path()).filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(work));
		const QString file = QDir(work).filePath(QStringLiteral("a.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nendmodule\n");
		}
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		{
			svedit::AppSettings settings;
			settings.terminalOpenMode = QStringLiteral("embedded");
			settings.terminalBackend = QStringLiteral("line");
			svedit::SettingsStore store(
				QDir(dir.path()).filePath(QStringLiteral("state/settings.json")));
			QString err;
			QVERIFY2(store.save(settings, &err), qPrintable(err));
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1100, 760);
		window.show();
		QVERIFY(window.openPath(file));
		auto *action = window.findChild<QAction *>(QStringLiteral("actionOpenTerminal"));
		QVERIFY(action);
		auto *panel = window.findChild<svedit::TerminalPanel *>(QStringLiteral("terminalPanel"));
		QVERIFY(panel);
		auto *stack = window.findChild<QStackedWidget *>(QStringLiteral("issuesOutputStack"));
		QVERIFY(stack);
		auto *hint = window.findChild<QToolButton *>(QStringLiteral("syntaxHintButton"));
		QVERIFY(hint);
		const QString line = QStringLiteral(
			"Ctrl+点击打开；应用占用鼠标时 Shift+右键菜单");
		QStringList popupLines;
		const auto popupText = [hint, &popupLines] {
			popupLines.clear();
			QTimer::singleShot(40, [&popupLines] {
				if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
					for (QAction *action : menu->actions()) {
						if (!action->text().isEmpty())
							popupLines << action->text();
					}
					menu->close();
				}
			});
			QTest::mouseClick(hint, Qt::LeftButton);
			QTest::qWait(100);
			return popupLines.join(QLatin1Char('\n'));
		};

		// 终端页未打开：菜单里没有终端小节。
		QVERIFY2(!popupText().contains(line), "terminal hint leaked before terminal opened");

		action->trigger();
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(panel));
		QVERIFY(panel->running());
		QVERIFY2(popupText().contains(QStringLiteral("终端")), "missing terminal section");
		QVERIFY2(popupText().contains(line), "missing terminal path hint");

		// 切到其它输出页：终端不再可见，提示随之消失。
		const int terminalIndex = stack->indexOf(panel);
		QVERIFY(terminalIndex >= 0);
		stack->setCurrentIndex(terminalIndex == 0 ? 1 : 0);
		QTest::qWait(20);
		QVERIFY2(!popupText().contains(line), "terminal hint lingered on another output page");
		panel->stopShell();
	}

	void terminalActionUsesEmbeddedGhosttyByDefault() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString work = QDir(dir.path()).filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(work));
		const QString file = QDir(work).filePath(QStringLiteral("a.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nendmodule\n");
		}
		const QString fake = QDir(dir.path()).filePath(QStringLiteral("fake-terminal"));
		{
			QFile f(fake);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("#!/bin/sh\nprintf '%s\\n' \"$PWD\" > \"$SVEDIT_TEST_TERMINAL_LOG\"\n");
		}
		QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		const QString log = QDir(dir.path()).filePath(QStringLiteral("terminal.log"));
		qputenv("SVEDIT_TERMINAL", fake.toLocal8Bit());
		qputenv("SVEDIT_TEST_TERMINAL_LOG", log.toLocal8Bit());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		QAction *action = window.findChild<QAction *>(QStringLiteral("actionOpenTerminal"));
		QVERIFY(action != nullptr);
		auto *panel = window.findChild<svedit::TerminalPanel *>(QStringLiteral("terminalPanel"));
		QVERIFY(panel);
		action->trigger();
		QVERIFY2(panel->running(), "default embedded shell did not start");
		QCOMPARE(panel->backend(), QStringLiteral("ghostty"));
		QTest::qWait(150);
		QVERIFY2(!QFileInfo::exists(log), "default terminal must not launch an external window");
		panel->stopShell();
		qunsetenv("SVEDIT_TERMINAL");
		qunsetenv("SVEDIT_TEST_TERMINAL_LOG");
	}

	void externalTerminalButtonLaunchesIndependentWindow() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString work = QDir(dir.path()).filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(work));
		const QString file = QDir(work).filePath(QStringLiteral("a.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module a;\nendmodule\n");
		}
		const QString fake = QDir(dir.path()).filePath(QStringLiteral("fake-terminal"));
		{
			QFile f(fake);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("#!/bin/sh\nprintf '%s\\n' \"$PWD\" > \"$SVEDIT_TEST_TERMINAL_LOG\"\n");
		}
		QFile::setPermissions(fake, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		const QString log = QDir(dir.path()).filePath(QStringLiteral("terminal.log"));
		qputenv("SVEDIT_TERMINAL", fake.toLocal8Bit());
		qputenv("SVEDIT_TEST_TERMINAL_LOG", log.toLocal8Bit());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		auto *action = window.findChild<QAction *>(QStringLiteral("actionOpenTerminal"));
		QVERIFY(action);
		auto *panel = window.findChild<svedit::TerminalPanel *>(QStringLiteral("terminalPanel"));
		QVERIFY(panel);
		action->trigger();
		QVERIFY(panel->running());
		// 等子进程完成 chdir/exec；刚 fork 时 /proc/<pid>/cwd 仍是父进程目录。
		QTest::qWait(300);

		auto *button = panel->findChild<QToolButton *>(QStringLiteral("terminalExternal"));
		QVERIFY(button);
		QCOMPARE(button->text(), QStringLiteral("独立窗口"));
		button->click();
		QTRY_VERIFY2(QFileInfo::exists(log), "external terminal was not launched from dock button");
		QFile logFile(log);
		QVERIFY(logFile.open(QIODevice::ReadOnly));
		QCOMPARE(QFileInfo(QString::fromLocal8Bit(logFile.readAll()).trimmed()).canonicalFilePath(),
			QFileInfo(work).canonicalFilePath());
		// 外部窗口不结束内嵌 shell，也不改变默认设置。
		QVERIFY(panel->running());
		QCOMPARE(panel->backend(), QStringLiteral("ghostty"));
		panel->stopShell();
		qunsetenv("SVEDIT_TERMINAL");
		qunsetenv("SVEDIT_TEST_TERMINAL_LOG");
	}

	void formatActionFormatsCurrentEditorAndUndo() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("messy.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module m;\nalways @(*) begin\nx = 1;\nend\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *format = window.findChild<QAction *>(QStringLiteral("formatDocumentAction"));
		QVERIFY(format != nullptr);
		QCOMPARE(format->shortcut(), QKeySequence(QStringLiteral("Ctrl+Alt+Shift+F")));
		format->trigger();
		QVERIFY2(editor->documentText().contains(QStringLiteral("\n    always")),
			qPrintable(editor->documentText()));
		QVERIFY2(editor->documentText().contains(QStringLiteral("\n        x = 1;")),
			qPrintable(editor->documentText()));
		editor->send(SCI_UNDO);
		QCOMPARE(editor->documentText(),
			QStringLiteral("module m;\nalways @(*) begin\nx = 1;\nend\nendmodule\n"));
	}

	void tabsToSpacesActionConvertsCurrentEditorAndUndoes() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("tabs.sv"));
		{
			QFile f(file);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("module m;\n\twire a;\n\tassign a = b;\nc\td;\nendmodule\n");
		}
		MainWindow window;
		window.setRestoreOnStartup(false);
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *convert = window.findChild<QAction *>(QStringLiteral("tabsToSpacesAction"));
		QVERIFY(convert != nullptr);
		convert->trigger();
		QVERIFY(!editor->documentText().contains(QLatin1Char('\t')));
		QVERIFY2(editor->documentText().contains(QStringLiteral("\n    wire a;")),
			qPrintable(editor->documentText()));
		QVERIFY2(editor->documentText().contains(QStringLiteral("\nc   d;")),
			qPrintable(editor->documentText()));
		editor->send(SCI_UNDO);
		QCOMPARE(editor->documentText(),
			QStringLiteral("module m;\n\twire a;\n\tassign a = b;\nc\td;\nendmodule\n"));
	}

	void helpMenuUsageGuideCoversProjectSyntax() {
		const QString guidePath = svedit::ResourcePaths::usageGuideFile();
		QVERIFY2(!guidePath.isEmpty(), "构建生成的 usage-guide.html 应可定位");
		QFile guideFile(guidePath);
		QVERIFY(guideFile.open(QIODevice::ReadOnly));
		const QByteArray guideHtml = guideFile.readAll();
		QVERIFY2(guideHtml.contains("Generated by tools/generate_usage_guide.cmake"),
			"F1 必须加载构建生成文件，而不是旧的手工 HTML");
		QVERIFY2(guideHtml.contains("<p class=\"note\"><strong>注意：</strong> 项目文件不支持 "
			"<code>/* ... */</code> 块注释；<code>.f</code> 文件支持。</p>"),
			"单行引用提示不能渲染成空段落");
		QVERIFY2(guideHtml.contains("<table><thead><tr><th>语法</th><th>作用</th>"),
			"Markdown 表头必须留在 thead，不能被分隔行或首条数据顶替");
		QVERIFY2(guideHtml.contains("<code>`SOC_BLK_RAM BLK_RAM_0 (…)</code>"),
			"双反引号代码跨行要保留 HDL 宏反引号");
		QVERIFY2(guideHtml.contains("<code>`BUS_if dut_if;</code>"),
			"接口声明示例不能被单反引号截断");
		QVERIFY2(guideHtml.contains("<strong>端口连接写 <code>.*</code></strong>"),
			"粗体中的代码跨行不能被星号正则破坏");
		// 列表缩进续行必须留在同一个 <li> 内；HTML 标签配平检查抓不到这种语义错误。
		const int continuation = guideHtml.indexOf("括号与引号闭合");
		QVERIFY(continuation >= 0);
		QVERIFY(guideHtml.lastIndexOf("<li>", continuation)
			> guideHtml.lastIndexOf("</li>", continuation));
		QVERIFY(guideHtml.indexOf("</li>", continuation) > continuation);
		const QRegularExpression sourceLine(
			QStringLiteral("^(docs/使用指南/[^\\t\\n]+\\.md)\\t([0-9a-f]{64})$"),
			QRegularExpression::MultilineOption);
		auto matches = sourceLine.globalMatch(QString::fromUtf8(guideHtml));
		QByteArray sourceContent;
		int sourceCount = 0;
		while (matches.hasNext()) {
			const QRegularExpressionMatch match = matches.next();
			const QString relative = match.captured(1);
			QFile source(QDir(QStringLiteral(SVEDIT_SOURCE_RESOURCE_DIR))
				.absoluteFilePath(QStringLiteral("../") + relative));
			QVERIFY2(source.open(QIODevice::ReadOnly), qPrintable(relative));
			const QByteArray content = source.readAll();
			QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(content,
				QCryptographicHash::Sha256).toHex()), match.captured(2));
			sourceContent += content;
			++sourceCount;
		}
		QVERIFY2(sourceCount >= 30, "F1 应合并多个独立主题，而非单个长文档");
		const QRegularExpression aggregate(QStringLiteral(
			"SVEDIT_USAGE_GUIDE_SOURCE_SHA256 ([0-9a-f]{64})"));
		const QRegularExpressionMatch aggregateMatch = aggregate.match(QString::fromUtf8(guideHtml));
		QVERIFY(aggregateMatch.hasMatch());
		QCOMPARE(QString::fromLatin1(QCryptographicHash::hash(sourceContent,
			QCryptographicHash::Sha256).toHex()), aggregateMatch.captured(1));

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QAction *guide = window.findChild<QAction *>(QStringLiteral("actionUsageGuide"));
		QVERIFY(guide != nullptr);
		guide->trigger();
		QDialog *dialog = window.findChild<QDialog *>(QStringLiteral("usageGuideDialog"));
		QVERIFY(dialog != nullptr);
		QVERIFY(dialog->isVisible());
		QTextBrowser *browser = dialog->findChild<QTextBrowser *>(
			QStringLiteral("usageGuideBrowser"));
		QVERIFY(browser != nullptr);
		// 官方文档链接要在系统浏览器打开；页内锚点仍由 QTextBrowser 处理。
		QVERIFY(browser->openExternalLinks());
		const QString text = browser->toPlainText();
		for (const QString &token : { QStringLiteral("-uvm_home"),
			QStringLiteral("-filelistBase"), QStringLiteral("svedit-env start"),
			QStringLiteral("整个项目"), QStringLiteral("--error-limit=200"),
			QStringLiteral("-Wno-EOFNEWLINE"), QStringLiteral("TooManyErrors"),
			QStringLiteral("slang Command Line Reference"),
			QStringLiteral("Verilator Errors and Warnings") }) {
			QVERIFY2(text.contains(token), qPrintable(QStringLiteral("指南缺少：%1").arg(token)));
		}
		QLineEdit *search = dialog->findChild<QLineEdit *>(QStringLiteral("usageGuideSearch"));
		QVERIFY(search != nullptr);
		search->setText(QStringLiteral("filelistBase"));
		QTest::keyClick(search, Qt::Key_Return);
		QTRY_VERIFY(browser->textCursor().selectedText().contains(
			QStringLiteral("filelistBase")));
		dialog->close();
	}

	void changelogParsingSkipsCommentsAndBadLines() {
		// 文本资源是人工维护的：注释、空行、缺摘要、非 v 开头的行都要稳住。
		const QVector<svedit::ChangelogEntry> entries = svedit::parseChangelogText(QStringLiteral(
			"# 头部注释\n"
			"\n"
			"v261026.4 只读前置保护\n"
			"no-version-line\n"
			"v-bad\n"
			"261026.3 缺 v 前缀\n"
			"v261026.1 历史项目菜单\n"));
		QCOMPARE(entries.size(), 2);
		QCOMPARE(entries.at(0).version, QStringLiteral("v261026.4"));
		QCOMPARE(entries.at(0).summary, QStringLiteral("只读前置保护"));
		QCOMPARE(entries.at(1).version, QStringLiteral("v261026.1"));

		QVERIFY(svedit::parseChangelogText(QString()).isEmpty());
	}

	void helpMenuChangelogShowsNewestFirst() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);

		QAction *changelog = window.findChild<QAction *>(QStringLiteral("actionChangelog"));
		QVERIFY2(changelog != nullptr, "帮助菜单应包含更新日志动作");
		changelog->trigger();
		QDialog *dialog = window.findChild<QDialog *>(QStringLiteral("changelogDialog"));
		QVERIFY2(dialog != nullptr, "触发后应出现更新日志弹窗");
		QVERIFY(dialog->isVisible());

		QTextBrowser *browser = dialog->findChild<QTextBrowser *>(QStringLiteral("changelogBrowser"));
		QVERIFY(browser != nullptr);
		const QString text = browser->toPlainText();
		QVERIFY2(text.contains(QStringLiteral("v261026.4")), qPrintable(text.left(200)));
		QVERIFY2(text.contains(QStringLiteral("只读前置保护")), qPrintable(text.left(200)));
		// 最新版本在最前：v261026.4 的位置先于 v261025.3 与 v261022.2
		const int newest = text.indexOf(QStringLiteral("v261026.4"));
		QVERIFY(newest >= 0);
		QVERIFY(newest < text.indexOf(QStringLiteral("v261025.3")));
		QVERIFY(newest < text.indexOf(QStringLiteral("v261022.2")));

		changelog->trigger(); // 再次触发应把已有窗口提到最前而不是新建
		QCOMPARE(window.findChildren<QDialog *>(QStringLiteral("changelogDialog")).size(), 1);
		dialog->close();
		QVERIFY(!dialog->isVisible());
	}

	void leftDockToggleHidesWholeGroupAndRestoresCurrentPage() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QTest::qWait(50);

		auto *toolbar = window.findChild<QToolBar *>(QStringLiteral("mainToolBar"));
		auto *leftAction = window.findChild<QAction *>(QStringLiteral("actionLeftDock"));
		auto *bottomAction = window.findChild<QAction *>(QStringLiteral("actionOutputDock"));
		QVERIFY(toolbar);
		QVERIFY(leftAction);
		QVERIFY(bottomAction);
		QVERIFY(!window.findChild<QAction *>(QStringLiteral("actionIssuesPanel")));
		QVERIFY(toolbar->widgetForAction(leftAction));
		QVERIFY(toolbar->widgetForAction(bottomAction));

		const QStringList labels = [toolbar]() {
			QStringList result;
			for (QAction *action : toolbar->actions()) {
				if (action && !action->isSeparator())
					result.append(action->text());
			}
			return result;
		}();
		const int gotoIndex = labels.indexOf(QStringLiteral("跳行"));
		QVERIFY(gotoIndex >= 0);
		QCOMPARE(labels.at(gotoIndex + 1), QStringLiteral("左栏"));
		QCOMPARE(labels.at(gotoIndex + 2), QStringLiteral("底栏"));

		QList<QDockWidget *> leftDocks;
		for (const QString &name : {QStringLiteral("fileTreeDock"),
			QStringLiteral("hierarchyDock"), QStringLiteral("uvmDock"),
			QStringLiteral("outlineDock"), QStringLiteral("tasksDock"),
			QStringLiteral("diagramDock")}) {
			auto *dock = window.findChild<QDockWidget *>(name);
			QVERIFY(dock);
			leftDocks.append(dock);
		}
		auto *fileTree = window.findChild<QDockWidget *>(QStringLiteral("fileTreeDock"));
		auto *hierarchy = window.findChild<QDockWidget *>(QStringLiteral("hierarchyDock"));
		auto *tasks = window.findChild<QDockWidget *>(QStringLiteral("tasksDock"));
		QVERIFY(fileTree);
		QVERIFY(hierarchy);
		QVERIFY(tasks);
		// 模拟用户已经打开任务页；它与文件树/层次结构同组，不能在全栏隐藏后掉队。
		tasks->show();
		if (!window.tabifiedDockWidgets(fileTree).contains(tasks))
			window.tabifyDockWidget(fileTree, tasks);
		hierarchy->show();
		hierarchy->raise();
		QTest::qWait(30);
		QVERIFY(leftAction->isChecked());

		// 不只检查当前页：整组页签与面板对象都必须在隐藏/恢复后原样保留。
		QList<QWidget *> widgetsBefore;
		for (QDockWidget *dock : leftDocks)
			widgetsBefore.append(dock->widget());
		const QList<QDockWidget *> tabsBefore = window.tabifiedDockWidgets(fileTree);
		QStringList tabTitlesBefore;
		for (const QTabBar *bar : window.findChildren<QTabBar *>()) {
			QStringList titles;
			for (int i = 0; i < bar->count(); ++i)
				titles.append(bar->tabText(i));
			if (titles.contains(fileTree->windowTitle())) {
				tabTitlesBefore = titles;
				break;
			}
		}
		QVERIFY2(!tabTitlesBefore.isEmpty(), "左栏应显示停靠页签");

		leftAction->trigger();
		for (QDockWidget *dock : leftDocks)
			QVERIFY2(!dock->isVisible(), qPrintable(dock->objectName()));
		QVERIFY(!leftAction->isChecked());

		leftAction->trigger();
		QVERIFY(leftAction->isChecked());
		QVERIFY(hierarchy->isVisible());
		QVERIFY(hierarchy->widget()->isVisible());
		const QList<QDockWidget *> tabsAfter = window.tabifiedDockWidgets(fileTree);
		QCOMPARE(tabsAfter.size(), tabsBefore.size());
		for (QDockWidget *dock : tabsBefore)
			QVERIFY2(tabsAfter.contains(dock), qPrintable(dock->objectName()));
		for (int i = 0; i < leftDocks.size(); ++i) {
			QDockWidget *dock = leftDocks.at(i);
			QCOMPARE(window.findChild<QDockWidget *>(dock->objectName()), dock);
			QCOMPARE(dock->widget(), widgetsBefore.at(i));
		}
		bool foundGroupTabBar = false;
		for (QTabBar *bar : window.findChildren<QTabBar *>()) {
			QStringList titles;
			for (int i = 0; i < bar->count(); ++i)
				titles.append(bar->tabText(i));
			if (!titles.contains(fileTree->windowTitle()))
				continue;
			foundGroupTabBar = true;
			QCOMPARE(titles, tabTitlesBefore);
			QCOMPARE(bar->tabText(bar->currentIndex()), hierarchy->windowTitle());
		}
		QVERIFY2(foundGroupTabBar, "恢复左栏后应仍显示整组页签");
		// 再切回项目层次并重复一次：页签组与当前页仍应完整恢复。
		hierarchy->show();
		hierarchy->raise();
		leftAction->trigger();
		for (QDockWidget *dock : leftDocks)
			QVERIFY2(!dock->isVisible(), qPrintable(dock->objectName()));
		QVERIFY(!leftAction->isChecked());
		leftAction->trigger();
		QTRY_VERIFY(hierarchy->isVisible());
		QVERIFY(leftAction->isChecked());
		QCOMPARE(window.tabifiedDockWidgets(fileTree).size(), tabsBefore.size());

		// 底栏占据下方时，QMainWindow 的重新布局可能延迟显示左栏；必须等事件落定后仍整组不可见。
		bottomAction->trigger();
		QTRY_VERIFY(bottomAction->isChecked());
		QTest::qWait(30);
		auto *leftButton = toolbar->widgetForAction(leftAction);
		QVERIFY(leftButton);
		QTest::mouseClick(leftButton, Qt::LeftButton);
		for (QDockWidget *dock : leftDocks) {
			QTRY_VERIFY2(!dock->isVisible(), qPrintable(dock->objectName()));
		}
		QVERIFY(!leftAction->isChecked());
		QVERIFY(bottomAction->isChecked());
	}

	void outputDockSwitchesAndAutoShowKeepsPage() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();

		auto *dock = window.findChild<QDockWidget *>(QStringLiteral("issuesDock"));
		auto *stack = window.findChild<QStackedWidget *>(QStringLiteral("issuesOutputStack"));
		auto *issues = window.findChild<svedit::IssuesPanel *>(QStringLiteral("issuesPanel"));
		auto *logPanel = window.findChild<svedit::LogPanel *>(QStringLiteral("logPanel"));
		auto *terminal = window.findChild<svedit::TerminalPanel *>(QStringLiteral("terminalPanel"));
		auto *outputAction = window.findChild<QAction *>(QStringLiteral("actionOutputDock"));
		QVERIFY(dock);
		QVERIFY(stack);
		QVERIFY(issues);
		QVERIFY(logPanel);
		QVERIFY(terminal);
		QVERIFY(outputAction);
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(issues));
		QVERIFY(!dock->isVisible());

		outputAction->trigger();
		QTRY_VERIFY(dock->isVisible());
		QVERIFY(outputAction->isChecked());
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(issues));

		auto *toLog = issues->findChild<QToolButton *>(QStringLiteral("dockTabLog"));
		QVERIFY(toLog);
		toLog->click();
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(logPanel));
		auto *toIssues = logPanel->findChild<QToolButton *>(QStringLiteral("dockTabIssues"));
		QVERIFY(toIssues);
		toIssues->click();
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(issues));

		// 底栏按钮只切可见性：日志与终端当前页都原样保留。
		toLog->click();
		outputAction->trigger();
		QVERIFY(!dock->isVisible());
		QVERIFY(!outputAction->isChecked());
		outputAction->trigger();
		QTRY_VERIFY(dock->isVisible());
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(logPanel));
		stack->setCurrentWidget(terminal);
		outputAction->trigger();
		outputAction->trigger();
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(terminal));
		stack->setCurrentWidget(issues);

		// 外部工具启动：底栏原本收起时连日志页一起弹出（只 show() 会停在问题页/终端页，
		// 用户看不到刚跑的那条命令）；底栏已经可见时不抢当前页。
		dock->hide();
		svedit::RunLog &log = svedit::RunLog::instance();
		log.clear();
		for (const QString &category : {QStringLiteral("lint"), QStringLiteral("cleanup"),
			QStringLiteral("p4")}) {
			const QString source = QStringLiteral("Test:") + category;
			stack->setCurrentWidget(issues);
			log.beginRun(source, category, QString(), true);
			QTRY_VERIFY(dock->isVisible());
			QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(logPanel));
			// 已经可见：只保证可见，不抢走终端/问题页。
			stack->setCurrentWidget(terminal);
			const QString again = source + QStringLiteral(":again");
			log.beginRun(again, category, QString(), true);
			QTRY_VERIFY(dock->isVisible());
			QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(terminal));
			log.endRun(source, category, QStringLiteral("exit 0"), false);
			log.endRun(again, category, QStringLiteral("exit 0"), false);
			dock->hide();
			QVERIFY(!dock->isVisible());
		}
		log.beginRun(QStringLiteral("P4:info"), QStringLiteral("p4"), QString(), false);
		QVERIFY(!dock->isVisible());
		log.endRun(QStringLiteral("P4:info"), QStringLiteral("p4"), QStringLiteral("exit 0"), false);
		log.clear();

		// 内置 Lint 不写运行日志：完成时只显示底栏，来源仍筛成刚跑完的工具。
		toLog->click();
		dock->hide();
		const QString sourceFile = makeSample(dir.path(), QStringLiteral("toggle-lint.sv"));
		QVERIFY(window.openPath(sourceFile));
		auto *lintButton = window.findChild<QToolButton *>(QStringLiteral("lintButton"));
		QVERIFY(lintButton);
		lintButton->click();
		QTRY_VERIFY(dock->isVisible());
		QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(logPanel));
		auto *runner = window.findChild<svedit::lint::LintRunner *>();
		QVERIFY(runner);
		QTRY_VERIFY2(!runner->running(), "lint runner still running");
		log.clear();

		auto *close = issues->findChild<QToolButton *>(QStringLiteral("issueClose"));
		QVERIFY(close);
		close->click();
		QVERIFY(!dock->isVisible());
	}

	void outputDockTogglePreservesTerminalSessions() {
		REQUIRE_PTY();
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();

		auto *dock = window.findChild<QDockWidget *>(QStringLiteral("issuesDock"));
		auto *stack = window.findChild<QStackedWidget *>(QStringLiteral("issuesOutputStack"));
		auto *terminal = window.findChild<svedit::TerminalPanel *>(QStringLiteral("terminalPanel"));
		auto *outputAction = window.findChild<QAction *>(QStringLiteral("actionOutputDock"));
		QVERIFY(dock);
		QVERIFY(stack);
		QVERIFY(terminal);
		QVERIFY(outputAction);
		terminal->setBackend(QStringLiteral("ghostty"));
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("session-a"))));
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("session-b"))));
		QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("session-c"))));

		const QStringList directories = {QStringLiteral("session-a"), QStringLiteral("session-b"),
			QStringLiteral("session-c")};
		const QStringList markers = {QStringLiteral("SVEDIT_SESSION_A"), QStringLiteral("SVEDIT_SESSION_B"),
			QStringLiteral("SVEDIT_SESSION_C")};
		auto hasText = [terminal](const QString &marker) {
			QString compact;
			for (const QChar ch : terminal->plainText()) {
				if (!ch.isSpace())
					compact.append(ch);
			}
			return compact.contains(marker);
		};
		for (int i = 0; i < directories.size(); ++i) {
			if (i == 0)
				terminal->startShell(dir.filePath(directories.at(i)));
			else
				QCOMPARE(terminal->newSession(dir.filePath(directories.at(i))), i);
			QTRY_COMPARE(terminal->sessionCount(), i + 1);
			terminal->sendBytes(QByteArrayLiteral("printf '\\033[2J\\033[H")
				+ markers.at(i).toUtf8() + QByteArrayLiteral("\\n'\n"));
			QTRY_VERIFY2(hasText(markers.at(i)), qPrintable(terminal->plainText()));
		}

		const QList<svedit::GhosttyTerminalView *> sessions = terminal->findChildren<
			svedit::GhosttyTerminalView *>(QStringLiteral("ghosttyTerminal"));
		QCOMPARE(sessions.size(), 3);
		QList<qint64> childPids;
		for (auto *session : sessions) {
			QVERIFY(session);
			QVERIFY(session->running());
			childPids.append(session->childPid());
		}
		terminal->activateSession(1);
		terminal->setSessionCustomTitle(1, QStringLiteral("保留中的会话"));
		stack->setCurrentWidget(terminal);
		outputAction->trigger();
		QTRY_VERIFY(dock->isVisible());

		for (int cycle = 0; cycle < 3; ++cycle) {
			outputAction->trigger();
			QVERIFY(!dock->isVisible());
			QVERIFY(!outputAction->isChecked());
			QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(terminal));
			QCOMPARE(terminal->sessionCount(), 3);
			QCOMPARE(terminal->activeSession(), 1);
			QVERIFY(terminal->running());
			QCOMPARE(terminal->sessionCustomTitle(1), QStringLiteral("保留中的会话"));
			const QList<svedit::GhosttyTerminalView *> hiddenSessions = terminal->findChildren<
				svedit::GhosttyTerminalView *>(QStringLiteral("ghosttyTerminal"));
			QCOMPARE(hiddenSessions.size(), sessions.size());
			for (int i = 0; i < sessions.size(); ++i) {
				auto *session = sessions.at(i);
				QVERIFY2(hiddenSessions.contains(session), qPrintable(session->objectName()));
				QVERIFY(session->running());
				QCOMPARE(session->childPid(), childPids.at(i));
				QString hiddenText;
				for (const QChar ch : session->plainText()) {
					if (!ch.isSpace())
						hiddenText.append(ch);
				}
				QVERIFY2(hiddenText.contains(markers.at(i)), qPrintable(session->plainText()));
			}

			outputAction->trigger();
			QTRY_VERIFY(dock->isVisible());
			QVERIFY(outputAction->isChecked());
			QCOMPARE(stack->currentWidget(), static_cast<QWidget *>(terminal));
			QCOMPARE(terminal->sessionCount(), 3);
			QCOMPARE(terminal->activeSession(), 1);
			QVERIFY2(hasText(markers.at(1)), qPrintable(terminal->plainText()));
		}
		terminal->stopShell();
	}

	void lintButtonKeepsLintTextAfterToolSelection() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		svedit::AppSettings settings;
		svedit::lint::ToolConfig tool;
		tool.id = QStringLiteral("t1");
		tool.name = QStringLiteral("ext_sim");
		tool.kind = svedit::lint::ToolKind::Custom;
		tool.workingDirectory = dir.path();
		tool.arguments = QStringLiteral("exit 0");
		settings.lintTools.append(tool);
		settings.lintSelectedTool = QStringLiteral("t1");
		svedit::SettingsStore store(QDir(dir.path()).filePath(QStringLiteral("state/settings.json")));
		QString err;
		QVERIFY2(store.save(settings, &err), qPrintable(err));
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		auto *button = window.findChild<QToolButton *>(QStringLiteral("lintButton"));
		QVERIFY(button);
		// 箭头与「书签 ▾」同款自绘：分裂按钮类型与 MenuButtonPopup（点主体运行、
		// 点右侧弹菜单）不得回退成系统指示器盒或整颗弹菜单。
		QCOMPARE(button->metaObject()->className(), "svedit::SplitMenuToolButton");
		QCOMPARE(button->popupMode(), QToolButton::MenuButtonPopup);
		QVERIFY(button->styleSheet().contains(QStringLiteral("menu-indicator")));
		QVERIFY2(button->styleSheet().contains(QStringLiteral("color:")),
			"text color must be pinned by QSS so the open-menu state cannot make it vanish");
		QCOMPARE(button->text().trimmed(), QStringLiteral("Lint"));
		QVERIFY(button->toolTip().contains(QStringLiteral("ext_sim")));
		auto *menu = window.findChild<QMenu *>(QStringLiteral("lintMenu"));
		QVERIFY(menu);
		// 右侧箭头区的弹菜单走实窗取证：离屏平台的弹出菜单会抓住鼠标事件不放，
		// 在测试里触发会挂住整个进程。
		QAction *toolAction = nullptr;
		for (QAction *a : menu->actions())
			if (a->data().toString() == QLatin1String("t1"))
				toolAction = a;
		QVERIFY(toolAction);
		toolAction->trigger();
		auto *runner = window.findChild<svedit::lint::LintRunner *>();
		QVERIFY(runner);
		QTRY_VERIFY2(!runner->running(), "runner still running");
		QTest::qWait(200);
		// 选中/运行自定义工具后按钮文本仍恒为 Lint，工具名只进 tooltip 与菜单。
		QCOMPARE(button->text().trimmed(), QStringLiteral("Lint"));
	}

	void editorTabBarStretchesToTabWidget() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("tab.sv"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("module tab;\nendmodule\n");
		file.close();
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(path));
		auto *tabs = window.findChild<QTabWidget *>(QStringLiteral("editorTabs"));
		QVERIFY(tabs);
		QTabBar *bar = tabs->tabBar();
		QVERIFY(bar);
		QCOMPARE(bar->count(), 1);
		// 标签栏必须被 QTabWidget 的布局拉满：曾因先设标签属性再换栏，换进来的
		// 标签栏停在 sizeHint 的窄宽度，标签被挤出可视区只剩滚动箭头。
		QTRY_VERIFY2(bar->width() >= tabs->width() - 8,
			qPrintable(QStringLiteral("bar=%1 tabs=%2").arg(bar->width()).arg(tabs->width())));
		// 标签本身按内容宽度排布，不拉伸成整条。
		QVERIFY2(bar->tabRect(0).width() < tabs->width(),
			qPrintable(QStringLiteral("tab width %1 vs bar %2")
				.arg(bar->tabRect(0).width()).arg(bar->width())));
		QVERIFY(!bar->tabText(0).isEmpty());
	}

	void minimapMenuModesKeepPathBarClear() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1280, 800);
		window.show();
		QTest::qWait(50);

		QAction *off = window.findChild<QAction *>(QStringLiteral("actionMinimapOff"));
		QAction *ruler = window.findChild<QAction *>(QStringLiteral("actionMinimapRuler"));
		QAction *map = window.findChild<QAction *>(QStringLiteral("actionMinimapMap"));
		QVERIFY(off && ruler && map);
		QMenu *menu = window.findChild<QMenu *>(QStringLiteral("menuMinimap"));
		QVERIFY(menu);
		QVERIFY(menu->actions().contains(off));
		QVERIFY(menu->actions().contains(ruler));
		QVERIFY(menu->actions().contains(map));
		// 默认关闭：启动时不应悄悄占掉编辑区右侧宽度。
		QVERIFY(off->isChecked());

		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		MinimapWidget *minimap = editor->findChild<MinimapWidget *>(
			QStringLiteral("editorMinimap"));
		QVERIFY(minimap);

		map->trigger();
		QTest::qWait(50);
		QCOMPARE(editor->minimapMode(), MinimapMode::Map);
		QVERIFY(map->isChecked());
		QVERIFY(!off->isChecked());
		QVERIFY(!ruler->isChecked());
		QCOMPARE(static_cast<int>(editor->send(SCI_GETMARGINRIGHT)), 84);
		QVERIFY(minimap->isVisible());

		auto *pathBar = window.findChild<svedit::PathBar *>();
		QVERIFY(pathBar);
		const QRect mapRect(minimap->mapToGlobal(QPoint(0, 0)), minimap->size());
		const QRect pathRect(pathBar->mapToGlobal(QPoint(0, 0)), pathBar->size());
		QVERIFY2(!mapRect.intersects(pathRect),
			qPrintable(QStringLiteral("代码地图 %1,%2 %3x%4 压住了路径栏 %5,%6 %7x%8")
				.arg(mapRect.x()).arg(mapRect.y()).arg(mapRect.width()).arg(mapRect.height())
				.arg(pathRect.x()).arg(pathRect.y()).arg(pathRect.width()).arg(pathRect.height())));
		QVERIFY(mapRect.bottom() < pathRect.top());

		ruler->trigger();
		QTest::qWait(50);
		QCOMPARE(editor->minimapMode(), MinimapMode::Ruler);
		QVERIFY(ruler->isChecked());
		QVERIFY(!map->isChecked());
		QVERIFY(!off->isChecked());
		QCOMPARE(static_cast<int>(editor->send(SCI_GETMARGINRIGHT)), 16);
		QCOMPARE(minimap->width(), 16);
		QVERIFY(minimap->isVisible());

		off->trigger();
		QTest::qWait(50);
		QCOMPARE(editor->minimapMode(), MinimapMode::Off);
		QCOMPARE(static_cast<int>(editor->send(SCI_GETMARGINRIGHT)), 1);
		QVERIFY(minimap->isHidden());
	}

	// ---- 赋值跳转 / 定义循环 / 上下级跳转 ----

	static QPair<int, int> caretForToken(const QString &text, const QString &needle, int from) {
		const int index = text.indexOf(needle, from);
		if (index < 0)
			return {-1, -1};
		const int line = text.left(index).count(QLatin1Char('\n'));
		const int lineStart = text.lastIndexOf(QLatin1Char('\n'), index - 1) + 1;
		return {line, text.mid(lineStart, index - lineStart).toUtf8().size()};
	}

	static QString writeScratch(const QString &dirPath, const QString &name, const QByteArray &body) {
		const QString path = QDir(dirPath).filePath(name);
		QFile file(path);
		if (!file.open(QIODevice::WriteOnly))
			return QString();
		file.write(body);
		file.close();
		return path;
	}

	void assignmentActionSitsRightOfDefinitionInToolBar() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();

		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QAction *assignment = window.findChild<QAction *>(QStringLiteral("actionAssignment"));
		QVERIFY(definition != nullptr);
		QVERIFY(assignment != nullptr);
		// 赋值不占快捷键，避免与既有领域快捷键冲突。
		QVERIFY(assignment->shortcut().isEmpty());
		QCOMPARE(assignment->iconText(), QStringLiteral("赋值"));

		QToolBar *toolBar = window.mainToolBar();
		QVERIFY(toolBar != nullptr);
		const QList<QAction *> actions = toolBar->actions();
		const int definitionIndex = actions.indexOf(definition);
		QVERIFY(definitionIndex >= 0);
		QVERIFY(definitionIndex + 1 < actions.size());
		QCOMPARE(actions.at(definitionIndex + 1), assignment);
	}

	void definitionCyclesBetweenNonAnsiPortDeclarations() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = writeScratch(dir.path(), QStringLiteral("non_ansi.v"),
			"module non_ansi (\n"
			"  l2cif_piu_read_data_vld,\n"
			"  other\n"
			");\n"
			"  input l2cif_piu_read_data_vld;\n"
			"  output other;\n"
			"  assign other = l2cif_piu_read_data_vld;\n"
			"endmodule\n");
		QVERIFY(!path.isEmpty());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);

		const QString text = editor->documentText();
		const QPair<int, int> caret = caretForToken(text,
			QStringLiteral("l2cif_piu_read_data_vld"), text.indexOf(QStringLiteral("assign other")));
		QVERIFY(caret.first >= 0);
		editor->setCaretPosition(caret.first, caret.second);
		editor->setFocus();

		// 从使用处按 F3：先到端口表行（原有行为不变）。
		definition->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("l2cif_piu_read_data_vld"));
		// 再按：到体内 input 声明行。
		definition->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->currentLine(), 4);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("l2cif_piu_read_data_vld"));
		// 再按：回到端口表行。
		definition->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->currentLine(), 1);
	}

	void doubleClickInstanceEntersChild() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		const auto child = writeScratch(dir.path(), "child.sv", "module child(input logic a);\nendmodule\n");
		const auto top = writeScratch(dir.path(), "top.sv",
			"module top;\nwire a;\nchild u0(.a(a));\nchild u1(.a(a));\nendmodule\n");
		const auto project = writeScratch(dir.path(), "test.svedit-project",
			"-doubleClickDrive\n-file child.sv\n-file top.sv\n-top top\n");
		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openProject(project));
		QVERIFY(window.openPath(top));
		auto *editor = window.currentEditor();
		QVERIFY(editor);
		const int pos = editor->documentText().indexOf("u1");
		QVERIFY(pos >= 0);
		emit editor->signalDoubleClicked("u1", pos, false);
		QCOMPARE(QFileInfo(window.currentEditor()->filePath()).canonicalFilePath(), QFileInfo(child).canonicalFilePath());
		QCOMPARE(window.currentEditor()->selectedText(), QString("child"));
	}

	void fileListDriveDefaultsAndOverrides() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		writeScratch(dir.path(), "demo.sv", "module demo; endmodule\n");
		AppSettings settings;
		settings.projectRestoreFileLimit = 0;
		QVERIFY(SettingsStore(dir.filePath("state/settings.json")).save(settings));
		const auto f = writeScratch(dir.path(), "top.f", "demo.sv\n");
		const auto lst = writeScratch(dir.path(), "top.lst", "demo.sv\n");
		for (int pass = 0; pass < 2; ++pass) {
			MainWindow w;
			w.setRestoreOnStartup(false);
			auto *toggle = w.findChild<QAction *>("actionDoubleClickDrive");
			QVERIFY(toggle && w.openProject(f));
			QCOMPARE(toggle->isChecked(), pass == 0);
			if (!pass) toggle->trigger();
			QVERIFY(w.openProject(lst));
			QVERIFY(toggle->isChecked());
			QVERIFY(w.openFileList(f));
			QVERIFY(!toggle->isChecked());
		}
	}

	void doubleClickDriveIsProjectLocal() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", (dir.path() + QStringLiteral("/state")).toLocal8Bit());
		// 反复切换项目时不弹出最近文件恢复对话框。
		AppSettings settings;
		settings.projectRestoreFileLimit = 0;
		QVERIFY(SettingsStore(dir.filePath("state/settings.json")).save(settings));
		writeScratch(dir.path(), QStringLiteral("demo.f"), "demo.sv\n");
		const QString oldPath = writeScratch(dir.path(), QStringLiteral("old.svedit-project"),
			"-f demo.f\n");
		const QString newPath = writeScratch(dir.path(), QStringLiteral("new.svedit-project"),
			"-doubleClickDrive\n-file demo.sv\n");
		const QString source = writeScratch(dir.path(), QStringLiteral("demo.sv"),
			"module demo;\n  wire data;\n  assign data = 1'b1;\n  wire used;\n"
			"  assign used = data;\n  assign used = ~data;\nendmodule\n");
		{
			MainWindow window;
			window.setRestoreOnStartup(false);
			window.resize(1200, 800);
			window.show();
			auto *toggle = window.findChild<QAction *>(QStringLiteral("actionDoubleClickDrive"));
			QVERIFY(toggle && !toggle->isEnabled() && !toggle->isChecked());
			QVERIFY(window.openProject(oldPath));
			QVERIFY(toggle->isEnabled() && toggle->isChecked());
			toggle->trigger();
			QVERIFY(!toggle->isChecked());
			QVERIFY(window.openProject(newPath));
			QVERIFY(toggle->isChecked());
			QVERIFY(window.openProject(oldPath));
			QVERIFY(!toggle->isChecked());
			toggle->trigger();
			QVERIFY(toggle->isChecked());
			QVERIFY(window.openPath(source));
			EditorView *editor = window.currentEditor();
			QVERIFY(editor);
			QTest::qWait(50);
			editor->send(SCI_COLOURISE, 0, -1);
			const auto click = [editor](int pos) {
				const int x = editor->send(SCI_POINTXFROMPOSITION, 0, pos);
				const int y = editor->send(SCI_POINTYFROMPOSITION, 0, pos);
				const qreal stored = editor->viewport()->property("ScintillaScale").toDouble();
				const qreal scale = stored > 0 ? stored : 1;
				const QPoint pt(qRound((x + 1) / scale), qRound((y + 3) / scale));
				QTest::mouseDClick(editor->viewport(), Qt::LeftButton, Qt::NoModifier, pt);
				QTest::mouseRelease(editor->viewport(), Qt::LeftButton, Qt::NoModifier, pt);
			};
			const int use = editor->documentText().lastIndexOf(QStringLiteral("data")) + 1;
			auto &history = svedit::RunLog::instance();
			history.clear();
			auto *dock = window.findChild<QDockWidget *>("issuesDock");
			auto *log = window.findChild<svedit::LogPanel *>("logPanel");
			QVERIFY(dock && log);
			dock->hide();
			click(use);
			QTRY_VERIFY(log->isVisible());
			QCOMPARE(editor->currentLine(), 2);
			QCOMPARE(editor->selectedText(), QStringLiteral("data"));
			int choices = 0;
			QTimer::singleShot(0, editor, [&choices] {
				if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget())) {
					choices = menu->actions().size();
					menu->close();
				}
			});
			click(editor->documentText().indexOf(QStringLiteral("used")) + 1);
			QCOMPARE(choices, 2);
			auto *issues = log->findChild<QToolButton *>("dockTabIssues");
			auto *sourceFilter = log->findChild<QComboBox *>("logSourceFilter");
			QVERIFY(issues && sourceFilter);
			sourceFilter->setCurrentIndex(sourceFilter->findData("lint"));
			issues->click();
			QVERIFY(!log->isVisible());
			emit editor->signalDoubleClicked("data", use, true);
			QTRY_VERIFY(log->isVisible());
			QCOMPARE(sourceFilter->currentData().toString(), QStringLiteral("src:信号追踪"));
			QStringList lines;
			for (const auto &record : history.records())
				if (record.category == "trace") lines.append(record.text);
			QVERIFY(lines.join("\n").contains("Driver · data · 跳转"));
			QVERIFY(lines.join("\n").contains("Driver · used · 候选"));
			QVERIFY(lines.join("\n").contains("Load · data"));
			QVERIFY(lines.last().contains("demo.sv:"));
			auto *filter = window.findChild<QComboBox *>("logSourceFilter");
			QVERIFY(filter && filter->findData("src:信号追踪") >= 0);
			if (auto *popup = window.findChild<svedit::TracePopup *>()) popup->dismiss();
			if (auto *menu = QApplication::activePopupWidget()) menu->close();
			toggle->trigger();
			click(use);
			QCOMPARE(editor->currentLine(), 5);
			QVERIFY(!toggle->isChecked());
		}
		MainWindow restored;
		restored.setRestoreOnStartup(false);
		QVERIFY(restored.openProject(oldPath));
		auto *toggle = restored.findChild<QAction *>(QStringLiteral("actionDoubleClickDrive"));
		QVERIFY(toggle && !toggle->isChecked());
		QVERIFY(restored.openProject(newPath));
		QVERIFY(toggle->isChecked());
		toggle->trigger();
		QVERIFY(!toggle->isChecked());
		QVERIFY(restored.openProject(newPath));
		QVERIFY(!toggle->isChecked());
		toggle->trigger();
		QVERIFY(toggle->isChecked());
		auto *close = restored.findChild<QAction *>(QStringLiteral("actionCloseProject"));
		QVERIFY(close);
		close->trigger();
		QVERIFY(!toggle->isEnabled() && !toggle->isChecked());
		QFile oldConfig(oldPath);
		QVERIFY(oldConfig.open(QIODevice::ReadOnly));
		QCOMPARE(oldConfig.readAll(), QByteArray("-f demo.f\n"));
		QFile config(newPath);
		QVERIFY(config.open(QIODevice::ReadOnly));
		QCOMPARE(config.readAll(), QByteArray("-doubleClickDrive\n-file demo.sv\n"));
	}

	void assignmentActionCyclesAndFallsBackToPortDeclaration() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = writeScratch(dir.path(), QStringLiteral("demo.v"),
			"module demo (\n"
			"  clk,\n"
			"  dout\n"
			");\n"
			"  input clk;\n"
			"  output dout;\n"
			"  wire w;\n"
			"  assign w = clk;\n"
			"  assign dout = w;\n"
			"  assign w = ~clk;\n"
			"endmodule\n");
		QVERIFY(!path.isEmpty());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(path));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		QAction *assignment = window.findChild<QAction *>(QStringLiteral("actionAssignment"));
		QVERIFY(assignment != nullptr);

		const QString text = editor->documentText();
		const QPair<int, int> onUse = caretForToken(text, QStringLiteral("w"),
			text.indexOf(QStringLiteral("assign dout = w")));
		QVERIFY(onUse.first == 8);
		editor->setCaretPosition(onUse.first, onUse.second);
		editor->setFocus();

		// 两处赋值：连续点击在两行之间切换（先取光标之后的那一处，再回绕）。
		assignment->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->currentLine(), 9);
		assignment->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->currentLine(), 7);
		assignment->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->currentLine(), 9);

		// 输入端口且没有层次结构：跳到 input 声明行。
		const QPair<int, int> onClock = caretForToken(text, QStringLiteral("clk"),
			text.indexOf(QStringLiteral("assign w = clk")));
		QVERIFY(onClock.first == 7);
		editor->setCaretPosition(onClock.first, onClock.second);
		editor->setFocus();
		assignment->trigger();
		QTest::qWait(20);
		QCOMPARE(window.currentEditor()->currentLine(), 4);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("clk"));
	}

	void assignmentAndHierarchyStopAtModuleBoundaries() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString childPath = writeScratch(dir.path(), QStringLiteral("child.sv"),
			"module child (\n"
			"  a,\n"
			"  y\n"
			");\n"
			"  input a;\n"
			"  output y;\n"
			"  assign y = a;\n"
			"endmodule\n");
		const QString midPath = writeScratch(dir.path(), QStringLiteral("mid.sv"),
			"module mid (\n"
			"  clk,\n"
			"  dout\n"
			");\n"
			"  input clk;\n"
			"  output dout;\n"
			"  wire w;\n"
			"  assign w = clk;\n"
			"  child u_child (\n"
			"    .a(w),\n"
			"    .y(dout)\n"
			"  );\n"
			"endmodule\n");
		const QString topPath = writeScratch(dir.path(), QStringLiteral("top.sv"),
			"module top (\n"
			"  clk\n"
			");\n"
			"  input clk;\n"
			"  wire m_dout;\n"
			"  mid u_mid (\n"
			"    .clk(clk),\n"
			"    .dout(m_dout)\n"
			"  );\n"
			"endmodule\n");
		QVERIFY(!childPath.isEmpty() && !midPath.isEmpty() && !topPath.isEmpty());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		// 三个文件都打开成标签：没有工程时追踪/跳转仍能看到彼此的单元。
		QVERIFY(window.openPath(childPath));
		QVERIFY(window.openPath(topPath));
		QVERIFY(window.openPath(midPath));
		QAction *assignment = window.findChild<QAction *>(QStringLiteral("actionAssignment"));
		QVERIFY(assignment != nullptr);

		// 1) 输出端口由子模块接出：先停在例化连接处（模块边界）。
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QString midText = editor->documentText();
		const QPair<int, int> onDout = caretForToken(midText, QStringLiteral("dout"),
			midText.indexOf(QStringLiteral("output dout")));
		QVERIFY(onDout.first == 5);
		editor->setCaretPosition(onDout.first, onDout.second);
		editor->setFocus();
		assignment->trigger();
		QTest::qWait(20);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("mid.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 10);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("y"));

		// 2) 再点一次：进入子模块，落到该输出端口的声明行。
		assignment->trigger();
		QTest::qWait(30);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("child.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 5);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("y"));

		// 3) 输入端口向上：跳到父模块里信号被连接的位置。
		QVERIFY(window.openPath(midPath));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QPair<int, int> onClock = caretForToken(editor->documentText(),
			QStringLiteral("clk"), editor->documentText().indexOf(QStringLiteral("input clk")));
		QVERIFY(onClock.first == 4);
		editor->setCaretPosition(onClock.first, onClock.second);
		editor->setFocus();
		QVERIFY(QMetaObject::invokeMethod(editor, "hierarchyUpRequested",
			Q_ARG(QString, QStringLiteral("clk")),
			Q_ARG(int, static_cast<int>(editor->send(SCI_GETCURRENTPOS)))));
		QTest::qWait(30);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("top.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 6);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("clk"));

		// 4) 内部信号向上：跳到父模块例化本模块的那一行。
		QVERIFY(window.openPath(midPath));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QPair<int, int> onWire = caretForToken(editor->documentText(),
			QStringLiteral("w"), editor->documentText().indexOf(QStringLiteral("wire w")));
		QVERIFY(onWire.first == 6);
		editor->setCaretPosition(onWire.first, onWire.second);
		editor->setFocus();
		QVERIFY(QMetaObject::invokeMethod(editor, "hierarchyUpRequested",
			Q_ARG(QString, QStringLiteral("w")),
			Q_ARG(int, static_cast<int>(editor->send(SCI_GETCURRENTPOS)))));
		QTest::qWait(30);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("top.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 5);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("u_mid"));

		// 5) 进入：光标在连接里 → 进入子模块并落到被连接端口的声明。
		QVERIFY(window.openPath(midPath));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		const QPair<int, int> onPort = caretForToken(editor->documentText(),
			QStringLiteral("a"), editor->documentText().indexOf(QStringLiteral(".a(w)")));
		QVERIFY(onPort.first == 9);
		editor->setCaretPosition(onPort.first, onPort.second);
		editor->setFocus();
		QVERIFY(QMetaObject::invokeMethod(editor, "hierarchyEnterRequested",
			Q_ARG(QString, QStringLiteral("a")),
			Q_ARG(int, static_cast<int>(editor->send(SCI_GETCURRENTPOS)))));
		QTest::qWait(30);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("child.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 4);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("a"));

		// 6) 进入：光标不在例化处且只有一个子模块 → 直接进入子模块定义。
		QVERIFY(window.openPath(midPath));
		editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(7, 2);
		editor->setFocus();
		QVERIFY(QMetaObject::invokeMethod(editor, "hierarchyEnterRequested",
			Q_ARG(QString, QString()), Q_ARG(int, -1)));
		QTest::qWait(30);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("child.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 0);
	}

	// 标签独立成窗口：带自己的路径栏/状态行与快捷键；关闭时按设置“归位”或“关闭标签”。
	void detachedTabWindowDocksBackBySetting() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QDir().mkpath(stateDir);
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			AppSettings settings;
			settings.detachedCloseBehavior = QStringLiteral("dock");
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString a = makeSample(dir.path(), QStringLiteral("a.sv"));
		const QString b = makeSample(dir.path(), QStringLiteral("b.sv"));

		MainWindow window;
		window.show();
		QVERIFY(window.openPath(a));
		QVERIFY(window.openPath(b));
		QCOMPARE(window.tabCount(), 2);
		QCOMPARE(window.detachedWindowCount(), 0);

		QVERIFY(window.detachTabAt(1));
		QCOMPARE(window.detachedWindowCount(), 1);
		QCOMPARE(window.tabCount(), 2);
		DetachedEditorWindow *detached = nullptr;
		for (QWidget *widget : QApplication::topLevelWidgets()) {
			if (widget->objectName() == QLatin1String("detachedEditorWindow"))
				detached = qobject_cast<DetachedEditorWindow *>(widget);
		}
		QVERIFY(detached != nullptr);
		QVERIFY(detached->isWindow());
		QCOMPARE(detached->group()->count(), 1);
		QCOMPARE(detached->group()->window(), detached);
		// 路径栏与状态行跟到独立窗口；快捷键按窗口注册了一份。
		QVERIFY(detached->pathBar() != nullptr);
		QCOMPARE(detached->pathBar()->copyText(), b);
		QVERIFY(!detached->findChildren<QShortcut *>().isEmpty());
		auto *status = detached->findChild<QLabel *>(QStringLiteral("detachedStatusLabel"));
		QVERIFY(status != nullptr);
		QVERIFY(status->text().contains(QStringLiteral("列")));

		// 主窗口至少保留一个标签页：剩下一个时拒绝再独立。
		QVERIFY(!window.detachTabAt(0));
		QCOMPARE(window.detachedWindowCount(), 1);

		// 设置=归位：关闭独立窗口，标签回到主窗口。
		detached->close();
		QTRY_COMPARE(window.detachedWindowCount(), 0);
		QCOMPARE(window.tabCount(), 2);
		QCOMPARE(window.primaryTabWidget()->count(), 2);
	}

	// 设置=关闭标签：关闭独立窗口时按现有关闭流程关掉里面的标签。
	void detachedTabWindowClosesTabsBySetting() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QDir().mkpath(stateDir);
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		{
			AppSettings settings;
			settings.detachedCloseBehavior = QStringLiteral("close");
			SettingsStore store(QDir(stateDir).filePath(QStringLiteral("settings.json")));
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
		}
		const QString a = makeSample(dir.path(), QStringLiteral("a.sv"));
		const QString b = makeSample(dir.path(), QStringLiteral("b.sv"));

		MainWindow window;
		window.show();
		QVERIFY(window.openPath(a));
		QVERIFY(window.openPath(b));
		QVERIFY(window.detachTabAt(1));
		DetachedEditorWindow *detached = nullptr;
		for (QWidget *widget : QApplication::topLevelWidgets()) {
			if (widget->objectName() == QLatin1String("detachedEditorWindow"))
				detached = qobject_cast<DetachedEditorWindow *>(widget);
		}
		QVERIFY(detached != nullptr);
		detached->close();
		QTRY_COMPARE(window.detachedWindowCount(), 0);
		QCOMPARE(window.tabCount(), 1);
	}

	// 默认“每次询问”：关闭时弹对话框，取消则窗口保持不动。
	void detachedTabWindowAsksAndCancelKeepsWindow() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QDir().mkpath(stateDir);
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString a = makeSample(dir.path(), QStringLiteral("a.sv"));
		const QString b = makeSample(dir.path(), QStringLiteral("b.sv"));

		MainWindow window;
		window.show();
		QVERIFY(window.openPath(a));
		QVERIFY(window.openPath(b));
		QVERIFY(window.detachTabAt(1));
		DetachedEditorWindow *detached = nullptr;
		for (QWidget *widget : QApplication::topLevelWidgets()) {
			if (widget->objectName() == QLatin1String("detachedEditorWindow"))
				detached = qobject_cast<DetachedEditorWindow *>(widget);
		}
		QVERIFY(detached != nullptr);

		bool sawDialog = false;
		QTimer::singleShot(20, [&sawDialog] {
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *dialog = qobject_cast<QDialog *>(widget);
				if (!dialog || !dialog->isVisible()
					|| dialog->windowTitle() != QStringLiteral("关闭独立窗口"))
					continue;
				sawDialog = true;
				if (auto *buttons = dialog->findChild<QDialogButtonBox *>())
					buttons->rejected();
			}
		});
		detached->close();
		QVERIFY(sawDialog);
		QCOMPARE(window.detachedWindowCount(), 1);
		QCOMPARE(window.tabCount(), 2);
	}

	void stateGraphPopupExpandsToTab() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("fsm.sv"));
		const QString text = QStringLiteral(
			"module fsm;\n"
			"always_comb begin\n"
			"  case (state)\n"
			"    IDLE: state_n = en ? RUN : IDLE;\n"
			"    RUN: if (done) state_n = IDLE;\n"
			"    default: state_n = RUN;\n"
			"  endcase\n"
			"end\n"
			"endmodule\n");
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(text.toUtf8());
		file.close();

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.show();
		QVERIFY(window.openPath(path));
		QTest::qWait(80);
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		const int index = text.indexOf(QStringLiteral("case (state)"));
		const int line = text.left(index).count(QLatin1Char('\n'));
		const int bytePos = text.left(index).toUtf8().size();
		const int x = static_cast<int>(editor->send(SCI_POINTXFROMPOSITION, 0, bytePos));
		const int y = static_cast<int>(editor->send(SCI_POINTYFROMPOSITION, 0, bytePos));
		const int height = static_cast<int>(editor->send(SCI_TEXTHEIGHT, line));
		const qreal storedScale = editor->viewport()->property("ScintillaScale").toDouble();
		const qreal scale = storedScale > 0.0 ? storedScale : 1.0;
		const QPoint point(qRound((x + 1) / scale), qRound((y + height / 2) / scale));
		bool triggered = false;
		QTimer menuTimer;
		connect(&menuTimer, &QTimer::timeout, editor, [&] {
			for (QMenu *menu : editor->findChildren<QMenu *>()) {
				for (QAction *action : menu->actions()) {
					if (action->text() == QStringLiteral("状态跳转图…")) {
						action->trigger();
						triggered = true;
					}
				}
				if (menu->isVisible())
					menu->close();
			}
		});
		menuTimer.start(0);
		QContextMenuEvent event(QContextMenuEvent::Mouse, point,
			editor->viewport()->mapToGlobal(point));
		QApplication::sendEvent(editor->viewport(), &event);
		menuTimer.stop();
		QVERIFY(triggered);
		svedit::diagram::StateGraphView *view = nullptr;
		for (int i = 0; i < 60 && !view; ++i) {
			QTest::qWait(20);
			view = window.findChild<svedit::diagram::StateGraphView *>();
		}
		QVERIFY(view);
		QVERIFY(!view->tabMode());
		QCOMPARE(view->conditionMode(),
			static_cast<int>(svedit::diagram::StateGraphView::Indexed));
		QCOMPARE(view->edgeCount(), 3);
		QVERIFY(QMetaObject::invokeMethod(view, "expandRequested"));
		for (int i = 0; i < 60 && !view->tabMode(); ++i)
			QTest::qWait(20);
		QVERIFY(view->tabMode());
		QTabWidget *group = nullptr;
		for (QTabWidget *tabs : window.findChildren<QTabWidget *>()) {
			if (tabs->indexOf(view) >= 0) {
				group = tabs;
				break;
			}
		}
		QVERIFY(group);
		QVERIFY(group->tabText(group->indexOf(view)).contains(QStringLiteral("状态跳转图")));
	}
};

QTEST_MAIN(TestMainWindowTabs)
#include "tst_main_window_tabs.moc"
