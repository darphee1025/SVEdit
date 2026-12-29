// 设置持久化验收（R16）：往返一致、越界回落、损坏文件降级、快捷键冲突检测。
#include "app/SettingsDialog.h"
#include "app/Theme.h"
#include "resources/BundledFont.h"
#include "resources/FontPolicy.h"
#include <QTextLayout>
#include "hdl/HdlTemplates.h"
#include "settings/AppSettings.h"
#include "input/TextInputEdit.h"
#include "input/PinyinUserDialog.h"
#include "input/PinyinUserStore.h"

#include <QTimer>
#include <QSet>

#include <cmath>

#include <QDir>
#include <QJsonDocument>
#include <QJsonObject>
#include <QFile>
#include <QFileInfo>
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

using namespace svedit;

class TestSettings : public QObject {
	Q_OBJECT

private slots:
	void roundTripsAllFields() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));

		AppSettings settings;
		settings.fontFamily = QStringLiteral("DejaVu Sans Mono");
		settings.fonts["markdown"] = {"Times New Roman", "Songti SC", 15};
		settings.fonts["terminal"] = {{}, "SimSun", 0};
		settings.useWorkbookFonts = true;
		settings.workspaceRoot = QStringLiteral("/work/sv");
		settings.projectFile = QStringLiteral("/work/sv/.svedit-project");
		settings.fileTreeHistoryLimit = 87;
		settings.detachedCloseBehavior = QStringLiteral("close");
		settings.fileTreeIconMode = true;
		settings.recentProjects = {
			ProjectHistoryEntry{ QStringLiteral("/work/sv/top.svedit-project"),
				QStringLiteral("project"), 123456789000 },
			ProjectHistoryEntry{ QStringLiteral("/work/old.f"), QStringLiteral("filelist"),
				123456788000 }
		};
		settings.recentFiles = {
			RecentFileEntry{ QStringLiteral("/work/sv/rtl/top.sv"), 123456789500 },
			RecentFileEntry{ QStringLiteral("/work/sv/rtl/defs.svh"), 123456788500 }
		};
		settings.projectFiles = {
			ProjectFilesState{ QStringLiteral("/work/sv/chip.svedit-project"),
				{ RecentFileEntry{ QStringLiteral("/work/sv/rtl/top.sv"), 123456789900 } },
				QStringLiteral("/work/sv/rtl/top.sv"), 42, 3, 123456789900,
				QStringLiteral("top"), true, false, QStringLiteral("implicit"), 2, 1,
				QStringLiteral("net") }
		};
		settings.pointSize = 16;
		settings.uiPointSize = 14;
		settings.panelPointSize = 17;
		settings.signalCycleTimeoutSeconds = 12;
		settings.theme = QStringLiteral("dark");
		settings.candidateTheme = QStringLiteral("qingfeng");
		settings.windowState = QString::fromLatin1(QByteArray("dock-state").toBase64());
		settings.windowGeometry = QString::fromLatin1(QByteArray("window-geometry").toBase64());
		settings.searchWindowGeometry = QString::fromLatin1(QByteArray("search-geometry").toBase64());
		settings.searchHistory = QStringList{ QStringLiteral("uvm_analysis_port"),
			QStringLiteral("clk") };
		settings.replaceHistory = QStringList{ QStringLiteral("$1 // TODO") };
		settings.lineSpacing = 1.4;
		settings.useTabs = true;
		settings.tabConversion = QStringLiteral("save");
		settings.tabWidth = 8;
		settings.indentWidth = 3;
		settings.showLineNumbers = false;
		settings.highlightCurrentLine = false;
		settings.showWhitespace = true;
		settings.showIndentGuides = false;
		settings.minimapMode = QStringLiteral("map");
		settings.minimapTheme = QStringLiteral("blocks");
		settings.builtinPinyin = true;
		settings.pinyinLearning = false;
		settings.pinyinFuzzy = true;
		settings.tracePopupWidth = 900;
		settings.fileListConditionals = false;
		settings.conditionalCompilation = false;
		settings.fastProjectAnalysis = false;
		settings.reusePreprocessShadow = false;
		settings.sharedAnalysisCache = true;
		settings.dimInactiveBranches = false;
		settings.changeHistoryMargin = false;
		settings.notificationMaxCount = 12;
		settings.notificationMaxAgeDays = 7;
		settings.languageSuffixes.insert(QStringLiteral(".myv"), QStringLiteral("verilog"));
		settings.languageSuffixes.insert(QStringLiteral(".flow"), QStringLiteral("tcl"));
		settings.dumpColumnBase = 0;
		settings.p4Clients.append(P4Client{ QStringLiteral("/work/proj"),
			QStringLiteral("proj_client"), QStringLiteral("perforce:1666"), QStringLiteral("alice") });
		settings.externalGvim = QStringLiteral("/opt/vim/bin/gvim");
		settings.externalTerminal = QStringLiteral("/usr/bin/kitty");
		settings.terminalFontFamily = QStringLiteral("DejaVu Sans Mono");
		settings.terminalTabsMode = QStringLiteral("capsules");
		settings.projectRestoreFileLimit = 14;
		settings.p4Program = QStringLiteral("/opt/perforce/bin/p4");
		settings.fallbackToTerminalVim = false;
		settings.p4ShowBadges = false;
		settings.taskTags = { { QStringLiteral("REVIEW"), TaskPriority::High },
			{ QStringLiteral("TODO"), TaskPriority::Medium } };
		settings.directoryBookmarks = {
			{ QStringLiteral("rtl"), QStringLiteral("/work/sv/rtl") },
			{ QStringLiteral("仿真顶层"), QStringLiteral("/work/sv/verif/tb") }
		};
		settings.fileTreeBookmarkStripPreferred = false;
		settings.fileTreeBookmarkStripRows = 3;
		settings.fileTreeHiddenColumns = QStringList{ QStringLiteral("size") };
		settings.issueHiddenColumns = QStringList{ QStringLiteral("source") };
		settings.uvmMemberColumnWidths = QList<int>{210, 190, 120};
		settings.uvmMemberHiddenColumns = QStringList{ QStringLiteral("kind") };
		settings.hideBuiltinTemplatesOnDuplicate = true;
		settings.shortcuts.insert(QStringLiteral("save"), QStringLiteral("Ctrl+Shift+S"));

		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));
		const AppSettings loaded = store.load(&error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QVERIFY(!loaded.fileListConditionals);
		QCOMPARE(loaded, settings);
		QCOMPARE(loaded.dumpColumnBase, 0);
		QCOMPARE(loaded.projectFiles.size(), 1);
		QCOMPARE(loaded.projectFiles.first().hierarchyFocusModule, QStringLiteral("top"));
		QVERIFY(loaded.projectFiles.first().hierarchyFilesMode);
		QVERIFY(!loaded.projectFiles.first().issueProjectScope);
		QCOMPARE(loaded.projectFiles.first().issueSource, QStringLiteral("implicit"));
		QCOMPARE(loaded.projectFiles.first().issueSeverity, 2);
		QCOMPARE(loaded.projectFiles.first().issueGroup, 1);
		QCOMPARE(loaded.projectFiles.first().issueText, QStringLiteral("net"));
		QCOMPARE(loaded.directoryBookmarks.size(), 2);
		QCOMPARE(loaded.directoryBookmarks.at(1).name, QStringLiteral("仿真顶层"));
		QVERIFY(!loaded.fileTreeBookmarkStripPreferred);
		QCOMPARE(loaded.fileTreeBookmarkStripRows, 3);
		QCOMPARE(loaded.fileTreeHiddenColumns, QStringList{ QStringLiteral("size") });
		QCOMPARE(loaded.issueHiddenColumns, QStringList{ QStringLiteral("source") });
	}

	void sharedAnalysisOptionDefaultsOffAndRoundTripsDialog() {
		AppSettings defaults;
		QVERIFY(!defaults.sharedAnalysisCache);
		SettingsDialog dialog(defaults, {});
		auto *option = dialog.findChild<QCheckBox *>(
			QStringLiteral("settingsSharedAnalysisCache"));
		QVERIFY(option);
		QVERIFY(!option->isChecked());
		option->setChecked(true);
		QVERIFY(!dialog.settings().sharedAnalysisCache);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QVERIFY(dialog.settings().sharedAnalysisCache);
	}

	// 书签与列显隐的取值边界：行数 1–5、按路径去重、上限 24、只认 size/modified
	void bookmarkSettingsAreSanitized() {
		AppSettings settings;
		settings.fileTreeBookmarkStripRows = 99;
		settings.directoryBookmarks = {
			{ QStringLiteral("a"), QStringLiteral("/work/a") },
			{ QStringLiteral("dup 名"), QStringLiteral("/work/a") },
			{ QStringLiteral("空路径"), QString() },
		};
		for (int i = 0; i < 30; ++i)
			settings.directoryBookmarks.append(
				{QStringLiteral("n%1").arg(i), QStringLiteral("/work/x%1").arg(i)});
		settings.fileTreeHiddenColumns = QStringList{
			QStringLiteral("size"), QStringLiteral("name"), QStringLiteral("type"),
			QStringLiteral("modified"), QStringLiteral("size") };
		settings.issueHiddenColumns = QStringList{
			QStringLiteral("message"), QStringLiteral("source"), QStringLiteral("source"),
			QStringLiteral("location") };

		const AppSettings clean = SettingsStore::sanitized(settings);
		QCOMPARE(clean.fileTreeBookmarkStripRows, 5);
		QCOMPARE(clean.directoryBookmarks.size(), 24);
		// 同路径只留先出现的那条命名；空路径丢弃
		QCOMPARE(clean.directoryBookmarks.at(0).name, QStringLiteral("a"));
		const DirectoryBookmark duplicate{ QStringLiteral("dup 名"), QStringLiteral("/work/a") };
		QVERIFY(!clean.directoryBookmarks.contains(duplicate));
		// 名称列不可隐藏、类型列本来就常隐：只认 size / modified，且不重复
		const QStringList expectedHidden{ QStringLiteral("size"), QStringLiteral("modified") };
		QCOMPARE(clean.fileTreeHiddenColumns, expectedHidden);
		// 问题列不可隐藏；来源/位置去重后保留
		const QStringList expectedIssueHidden{ QStringLiteral("source"),
			QStringLiteral("location") };
		QCOMPARE(clean.issueHiddenColumns, expectedIssueHidden);

		AppSettings low;
		low.fileTreeBookmarkStripRows = 0;
		QCOMPARE(SettingsStore::sanitized(low).fileTreeBookmarkStripRows, 1);

		// 代码地图只认 off / ruler / map；拼错或旧版本残留一律回落到关闭。
		AppSettings minimap;
		minimap.minimapMode = QStringLiteral("ruler");
		QCOMPARE(SettingsStore::sanitized(minimap).minimapMode, QStringLiteral("ruler"));
		minimap.minimapMode = QStringLiteral("map");
		QCOMPARE(SettingsStore::sanitized(minimap).minimapMode, QStringLiteral("map"));
		minimap.minimapMode = QStringLiteral("MAP");
		QCOMPARE(SettingsStore::sanitized(minimap).minimapMode, QStringLiteral("off"));
		minimap.minimapMode = QString();
		QCOMPARE(SettingsStore::sanitized(minimap).minimapMode, QStringLiteral("off"));

		AppSettings terminal;
		terminal.terminalFontFamily = QStringLiteral("  DejaVu Sans Mono  ");
		AppSettings restoreLimit;
		restoreLimit.projectRestoreFileLimit = 99;
		QCOMPARE(SettingsStore::sanitized(restoreLimit).projectRestoreFileLimit, 20);
		restoreLimit.projectRestoreFileLimit = -4;
		QCOMPARE(SettingsStore::sanitized(restoreLimit).projectRestoreFileLimit, 0);
		AppSettings tabsMode;
		tabsMode.terminalTabsMode = QStringLiteral("bogus");
		QCOMPARE(SettingsStore::sanitized(tabsMode).terminalTabsMode,
			QStringLiteral("dropdown"));
		QCOMPARE(SettingsStore::sanitized(terminal).terminalFontFamily,
			QStringLiteral("DejaVu Sans Mono"));
	}

	void terminalDefaultsAreEmbeddedGhostty() {
		AppSettings defaults;
		QCOMPARE(defaults.terminalOpenMode, QStringLiteral("embedded"));
		QCOMPARE(defaults.terminalBackend, QStringLiteral("ghostty"));
		QCOMPARE(defaults.terminalFontFamily, QStringLiteral("svedit-bundled-mono"));
		QCOMPARE(defaults.terminalFontSize, 13);

		// 非法值回落到新默认；显式选择“独立窗口 / 行式”仍保留。
		AppSettings invalid;
		invalid.terminalOpenMode = QStringLiteral("bogus");
		invalid.terminalBackend = QStringLiteral("bogus");
		invalid.terminalFontSize = 99;
		const AppSettings cleaned = SettingsStore::sanitized(invalid);
		QCOMPARE(cleaned.terminalOpenMode, QStringLiteral("embedded"));
		QCOMPARE(cleaned.terminalBackend, QStringLiteral("ghostty"));
		QCOMPARE(cleaned.terminalFontSize, 13);

		AppSettings explicitChoice;
		explicitChoice.terminalOpenMode = QStringLiteral("external");
		explicitChoice.terminalBackend = QStringLiteral("line");
		const AppSettings kept = SettingsStore::sanitized(explicitChoice);
		QCOMPARE(kept.terminalOpenMode, QStringLiteral("external"));
		QCOMPARE(kept.terminalBackend, QStringLiteral("line"));
	}

	void terminalFontDefaultsSurviveMissingKeys() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("settings.json"));
		{
			QFile f(path);
			QVERIFY(f.open(QIODevice::WriteOnly));
			f.write("{}");
		}
		SettingsStore store(path);
		const AppSettings defaults = store.load();
		QCOMPARE(defaults.terminalFontFamily, QStringLiteral("svedit-bundled-mono"));
		QCOMPARE(defaults.terminalFontSize, 13);

		{
			QFile f(path);
			QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
			f.write("{\"terminalFontFamily\":\"\",\"terminalFontSize\":0}");
		}
		const AppSettings explicitSystem = store.load();
		QCOMPARE(explicitSystem.terminalFontFamily, QString());
		QCOMPARE(explicitSystem.terminalFontSize, 0);
	}

	void pinyinLearningDefaultsAndDialog() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("settings.json"));
		QFile legacy(path);
		QVERIFY(legacy.open(QIODevice::WriteOnly));
		legacy.write("{\"version\":1,\"builtinPinyin\":false}");
		legacy.close();
		QVERIFY(SettingsStore(path).load().pinyinLearning);
		QVERIFY(!SettingsStore(path).load().pinyinFuzzy);
		AppSettings settings;
		settings.pinyinLearning = false;
		settings.pinyinFuzzy = true;
		QVERIFY(settings != AppSettings());
		SettingsDialog dialog(settings, {});
		auto *learning = dialog.findChild<QCheckBox *>(QStringLiteral("settingsPinyinLearning"));
		auto *fuzzy = dialog.findChild<QCheckBox *>(QStringLiteral("settingsPinyinFuzzy"));
		auto *manage = dialog.findChild<QPushButton *>(QStringLiteral("settingsManagePinyinUsers"));
		QVERIFY(learning && fuzzy && manage);
		auto *indexStatus = dialog.findChild<QLabel *>(QStringLiteral("settingsPinyinIndexStatus"));
		auto *indexGenerate = dialog.findChild<QPushButton *>(QStringLiteral("settingsPinyinIndexGenerate"));
		auto *indexRegenerate = dialog.findChild<QPushButton *>(QStringLiteral("settingsPinyinIndexRegenerate"));
		auto *indexRemove = dialog.findChild<QPushButton *>(QStringLiteral("settingsPinyinIndexRemove"));
		QVERIFY(indexStatus && indexGenerate && indexRegenerate && indexRemove);
		QVERIFY(!indexStatus->text().isEmpty());
		QVERIFY2(indexStatus->text().contains(QStringLiteral("已生成"))
			|| indexStatus->text().contains(QStringLiteral("不可写")), qPrintable(indexStatus->text()));
		QVERIFY(!indexGenerate->isEnabled()); // 正式索引已生成时只提供重新生成/删除
		QVERIFY(indexRemove->isEnabled() == indexRegenerate->isEnabled());
		QVERIFY(!learning->isChecked());
		QVERIFY(fuzzy->isChecked());
		QVERIFY(!manage->isEnabled());
		learning->setChecked(true);
		fuzzy->setChecked(false);
		QVERIFY(!dialog.settings().pinyinLearning); // 未确认前仍是原设置
		QVERIFY(dialog.settings().pinyinFuzzy);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QVERIFY(dialog.settings().pinyinLearning);
		QVERIFY(!dialog.settings().pinyinFuzzy);
		QVERIFY(SettingsStore(path).save(dialog.settings()));
		QVERIFY(SettingsStore(path).load().pinyinLearning);
		QVERIFY(!SettingsStore(path).load().pinyinFuzzy);
	}

	void userManagementIsImmediateAndDoesNotLoadBaseDictionary() {
		PinyinUserStore store;
		store.learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
		PinyinEngine engine;
		engine.setUserStore(&store);
		TextInputController controller;
		controller.setEngine(&engine);
		SettingsDialog dialog(AppSettings(), {});
		dialog.setInputController(&controller);
		auto *manage = dialog.findChild<QPushButton *>(QStringLiteral("settingsManagePinyinUsers"));
		QVERIFY(manage && manage->isEnabled());
		bool opened = false;
		QTimer::singleShot(0, [&] {
			auto *manager = qobject_cast<PinyinUserDialog *>(QApplication::activeModalWidget());
			if (!manager)
				return;
			opened = true;
			auto *reset = manager->findChild<QPushButton *>(QStringLiteral("pinyinUserReset"));
			if (reset)
				reset->click();
			manager->reject();
		});
		manage->click();
		QVERIFY(opened);
		dialog.close();
		QCOMPARE(store.entries().size(), 1);
		QCOMPARE(store.entries().first().count, 0);
		QVERIFY(engine.sourcePath().isEmpty());
		QCOMPARE(engine.entryCount(), 0);
	}

	void lintToolsTabEditsTools() {
		AppSettings settings;
		lint::ToolConfig custom;
		custom.id = QStringLiteral("custom-vcs");
		custom.name = QStringLiteral("VCS");
		custom.kind = lint::ToolKind::Custom;
		custom.workingDirectory = QStringLiteral("/opt/vcs/run");
		custom.arguments = QStringLiteral("/opt/vcs/bin/vcs -f {filelist}");
		custom.cleanupCommand = QStringLiteral("rm -rf csrc");
		custom.keywords = { lint::KeywordRule{QStringLiteral("^Error: (?<message>.*)$"),
			issues::Severity::Error} };
		settings.lintTools = {custom};

		SettingsDialog dialog(settings, {});
		QVERIFY(dialog.lintTabIndex() >= 0);
		auto *list = dialog.findChild<QListWidget *>(QStringLiteral("settingsLintToolList"));
		auto *name = dialog.findChild<QLineEdit *>(QStringLiteral("lintToolName"));
		auto *path = dialog.findChild<QLineEdit *>(QStringLiteral("lintToolPath"));
		auto *command = dialog.findChild<QPlainTextEdit *>(QStringLiteral("lintToolCommand"));
		auto *cleanup = dialog.findChild<QLineEdit *>(QStringLiteral("lintToolCleanup"));
		auto *addCustom = dialog.findChild<QPushButton *>(QStringLiteral("lintAddCustom"));
		auto *emptyHint = dialog.findChild<QLabel *>(QStringLiteral("lintEmptyHint"));
		QVERIFY(list);
		QVERIFY(name);
		QVERIFY(path);
		QVERIFY(command);
		QVERIFY(cleanup);
		QVERIFY(addCustom);
		QVERIFY(emptyHint);
		// QSS 的 palette(placeholder-text) 不被 Qt 解析（会退回正文色），
		// 提示文字必须走前景角色，才能拿到主题里 ≥4.5:1 的弱化色。
		QVERIFY(emptyHint->foregroundRole() == QPalette::PlaceholderText);
		QCOMPARE(list->count(), 1);
		QCOMPARE(name->text(), QStringLiteral("VCS"));
		QCOMPARE(path->text(), QStringLiteral("/opt/vcs/run"));
		QCOMPARE(command->toPlainText(), custom.arguments);
		QCOMPARE(cleanup->text(), QStringLiteral("rm -rf csrc"));
		QVERIFY(!command->isHidden());
		QVERIFY(!cleanup->isHidden());

		name->setText(QStringLiteral("VCS Lint"));
		addCustom->click();
		QCOMPARE(list->count(), 2);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QCOMPARE(dialog.result(), int(QDialog::Accepted));
		const AppSettings result = dialog.settings();
		QCOMPARE(result.lintTools.size(), 2);
		QCOMPARE(result.lintTools.first().id, QStringLiteral("custom-vcs"));
		QCOMPARE(result.lintTools.first().name, QStringLiteral("VCS Lint"));
		QCOMPARE(result.lintTools.first().workingDirectory, QStringLiteral("/opt/vcs/run"));
		QCOMPARE(result.lintTools.first().arguments, custom.arguments);
		QCOMPARE(result.lintTools.first().cleanupCommand, QStringLiteral("rm -rf csrc"));
		QCOMPARE(result.lintTools.first().keywords, custom.keywords);
		QCOMPARE(result.lintTools.at(1).kind, lint::ToolKind::Custom);
		QVERIFY(!result.lintTools.at(1).id.isEmpty());
		QVERIFY(result.lintTools.at(1).arguments.isEmpty());
	}

	void lintKeywordTemplatesMenu() {
		AppSettings settings;
		lint::ToolConfig custom;
		custom.id = QStringLiteral("custom-x");
		custom.name = QStringLiteral("自定义工具");
		custom.kind = lint::ToolKind::Custom;
		custom.arguments = QStringLiteral("my_lint --run {files}");
		custom.cleanupCommand = QStringLiteral("rm -f lint.log");
		custom.keywords = { {QStringLiteral("^Error: (?<message>.*)$"),
			issues::Severity::Error} };
		settings.lintTools = {custom};

		SettingsDialog dialog(settings, {});
		auto *label = dialog.findChild<QLabel *>(QStringLiteral("lintToolKeywordsLabel"));
		auto *menu = dialog.findChild<QMenu *>(QStringLiteral("lintKeywordTemplateMenu"));
		auto *vcs = dialog.findChild<QAction *>(QStringLiteral("lintKeywordTemplateVcs"));
		auto *xcelium = dialog.findChild<QAction *>(
			QStringLiteral("lintKeywordTemplateXcelium"));
		auto *help = dialog.findChild<QAction *>(QStringLiteral("lintKeywordTemplateHelp"));
		auto *keywords = dialog.findChild<QPlainTextEdit *>(QStringLiteral("lintToolKeywords"));
		auto *name = dialog.findChild<QLineEdit *>(QStringLiteral("lintToolName"));
		auto *command = dialog.findChild<QPlainTextEdit *>(QStringLiteral("lintToolCommand"));
		auto *cleanup = dialog.findChild<QLineEdit *>(QStringLiteral("lintToolCleanup"));
		QVERIFY(label);
		QVERIFY(menu);
		QVERIFY(vcs);
		QVERIFY(xcelium);
		QVERIFY(help);
		QVERIFY(keywords);
		QVERIFY(name);
		QVERIFY(command);
		QVERIFY(cleanup);

		dialog.show();
		QCoreApplication::processEvents();
		const QPoint linkPoint(label->fontMetrics().horizontalAdvance(
			QStringLiteral("关键字：")) + 4, label->fontMetrics().height() / 2);
		QTest::mouseClick(label, Qt::LeftButton, Qt::NoModifier, linkPoint);
		QVERIFY(menu->isVisible());
		vcs->trigger();
		menu->close();
		QVERIFY(!menu->isVisible());
		QCOMPARE(keywords->toPlainText(), lint::keywordRulesText(lint::vcsKeywordRules()));
		QCOMPARE(name->text(), QStringLiteral("VCS"));
		QCOMPARE(command->toPlainText(), custom.arguments);
		QCOMPARE(cleanup->text(), custom.cleanupCommand);

		name->setText(QStringLiteral("我的工具"));
		xcelium->trigger();
		QCOMPARE(keywords->toPlainText(),
			lint::keywordRulesText(lint::xceliumKeywordRules()));
		QCOMPARE(name->text(), QStringLiteral("我的工具"));
		QCOMPARE(command->toPlainText(), custom.arguments);
		QCOMPARE(cleanup->text(), custom.cleanupCommand);

		bool showedHelp = false;
		QTimer::singleShot(0, [&] {
			auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			if (!box)
				return;
			showedHelp = true;
			QVERIFY(box->informativeText().contains(QStringLiteral("命名分组")));
			QVERIFY(box->detailedText().contains(QStringLiteral("对应规则")));
			box->close();
		});
		help->trigger();
		QVERIFY(showedHelp);
		QCOMPARE(keywords->toPlainText(),
			lint::keywordRulesText(lint::xceliumKeywordRules()));
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		const AppSettings result = dialog.settings();
		QCOMPARE(result.lintTools.size(), 1);
		QCOMPARE(result.lintTools.first().keywords, lint::xceliumKeywordRules());
		QCOMPARE(result.lintTools.first().arguments, custom.arguments);
		QCOMPARE(result.lintTools.first().cleanupCommand, custom.cleanupCommand);
	}

	void lintPresetArgumentsAndHints() {
		AppSettings settings;
		lint::ToolConfig slang;
		slang.id = QStringLiteral("slang");
		slang.name = QStringLiteral("slang");
		slang.kind = lint::ToolKind::Slang;
		slang.path = QStringLiteral("/opt/eda/slang");
		slang.preset = true;
		lint::ToolConfig verilator;
		verilator.id = QStringLiteral("verilator");
		verilator.name = QStringLiteral("Verilator");
		verilator.kind = lint::ToolKind::Verilator;
		verilator.path = QStringLiteral("/opt/eda/verilator");
		verilator.preset = true;
		verilator.arguments = QStringLiteral("-Wno-WIDTH");
		verilator.argumentsInitialized = true;
		lint::ToolConfig custom;
		custom.id = QStringLiteral("custom-x");
		custom.name = QStringLiteral("X");
		custom.kind = lint::ToolKind::Custom;
		custom.workingDirectory = QStringLiteral("/opt/x/run");
		custom.arguments = QStringLiteral("/opt/x/bin/x {files}");
		custom.cleanupCommand = QStringLiteral("rm -f x.log");
		settings.lintTools = {slang, verilator, custom};

		SettingsDialog dialog(settings, {});
		auto *list = dialog.findChild<QListWidget *>(QStringLiteral("settingsLintToolList"));
		auto *arguments = dialog.findChild<QLineEdit *>(QStringLiteral("lintToolArguments"));
		auto *command = dialog.findChild<QPlainTextEdit *>(QStringLiteral("lintToolCommand"));
		auto *cleanup = dialog.findChild<QLineEdit *>(QStringLiteral("lintToolCleanup"));
		auto *commandHelp = dialog.findChild<QToolButton *>(QStringLiteral("lintToolCommandHelp"));
		auto *cleanupHelp = dialog.findChild<QToolButton *>(QStringLiteral("lintToolCleanupHelp"));
		auto *label = dialog.findChild<QLabel *>(QStringLiteral("lintToolArgumentsLabel"));
		auto *hint = dialog.findChild<QLabel *>(QStringLiteral("lintToolArgumentsHint"));
		auto *keywords = dialog.findChild<QPlainTextEdit *>(QStringLiteral("lintToolKeywords"));
		QVERIFY(list);
		QVERIFY(arguments);
		QVERIFY(command);
		QVERIFY(cleanup);
		QVERIFY(commandHelp);
		QVERIFY(cleanupHelp);
		QVERIFY(label);
		QVERIFY(hint);
		QVERIFY(keywords);
		QCOMPARE(list->count(), 3);

		// 旧配置里空的 slang 预设会自动补上默认值；提示给出常用参数及含义。
		QCOMPARE(arguments->text(), QStringLiteral("--error-limit=200"));
		QCOMPARE(label->text(), QStringLiteral("额外参数："));
		QVERIFY(!hint->isHidden());
		QVERIFY(hint->text().contains(QStringLiteral("0=不限")));
		QVERIFY(keywords->isHidden());

		// 清空即用户明确不要默认参数，切走再切回不能回填。
		arguments->clear();

		list->setCurrentRow(1);
		QCOMPARE(arguments->text(), QStringLiteral("-Wno-WIDTH"));
		QCOMPARE(label->text(), QStringLiteral("额外参数："));
		QVERIFY(hint->text().contains(QStringLiteral("EOFNEWLINE")));
		QVERIFY(keywords->isHidden());
		list->setCurrentRow(0);
		QVERIFY(arguments->text().isEmpty());

		list->setCurrentRow(2);
		QCOMPARE(label->text(), QStringLiteral("执行指令："));
		QVERIFY(hint->isHidden());
		QVERIFY(arguments->isHidden());
		QVERIFY(!command->isHidden());
		QVERIFY(!cleanup->isHidden());
		QVERIFY(!commandHelp->isHidden());
		QVERIFY(!cleanupHelp->isHidden());
		QVERIFY(!keywords->isHidden());
		QCOMPARE(command->toPlainText(), custom.arguments);
		QCOMPARE(cleanup->text(), custom.cleanupCommand);

		list->setCurrentRow(0);
		QVERIFY(command->isHidden());
		QVERIFY(cleanup->isHidden());
		QVERIFY(commandHelp->isHidden());
		QVERIFY(cleanupHelp->isHidden());
		arguments->setText(QStringLiteral("--error-limit=200 -Wnone"));
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		const AppSettings result = dialog.settings();
		QCOMPARE(result.lintTools.at(0).arguments,
			QStringLiteral("--error-limit=200 -Wnone"));
		QVERIFY(result.lintTools.at(0).argumentsInitialized);
		QCOMPARE(result.lintTools.at(1).arguments, QStringLiteral("-Wno-WIDTH"));
		QCOMPARE(result.lintTools.at(2).arguments, custom.arguments);
		QCOMPARE(result.lintTools.at(2).cleanupCommand, custom.cleanupCommand);
		QCOMPARE(result.lintTools.at(2).workingDirectory, custom.workingDirectory);
	}

	void templateTabEditsHideAndExportsBuiltins() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QByteArray previousState = qgetenv("SVEDIT_STATE_DIR");
		qputenv("SVEDIT_STATE_DIR", dir.path().toUtf8());
		{
			AppSettings settings;
			SettingsDialog dialog(settings, {});
			QVERIFY(dialog.templateTabIndex() >= 0);
			auto *hide = dialog.findChild<QCheckBox *>(
				QStringLiteral("settingsTemplateHideBuiltin"));
			auto *exportButton = dialog.findChild<QPushButton *>(
				QStringLiteral("settingsTemplateExportBuiltins"));
			auto *directory = dialog.findChild<QLineEdit *>(
				QStringLiteral("settingsTemplateDirectory"));
			auto *status = dialog.findChild<QLabel *>(
				QStringLiteral("settingsTemplateStatus"));
			QVERIFY(hide);
			QVERIFY(exportButton);
			QVERIFY(directory);
			QVERIFY(status);
			QCOMPARE(QFileInfo(directory->text()).absoluteFilePath(),
				QDir(dir.path()).filePath(QStringLiteral("templates")));

			exportButton->click();
			QVERIFY(QFileInfo::exists(
				QDir(directory->text()).filePath(QStringLiteral("README.md"))));
			QVERIFY(QFileInfo::exists(
				QDir(directory->text()).filePath(QStringLiteral("templates/module.tmpl"))));
			QVERIFY(QFileInfo::exists(
				QDir(directory->text()).filePath(QStringLiteral("snippets/case.snippet"))));
			QVERIFY2(status->text().contains(QStringLiteral("已导出"))
				&& status->text().contains(QStringLiteral("代码块")),
				qPrintable(status->text()));

			hide->setChecked(true);
			QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
			QVERIFY(dialog.settings().hideBuiltinTemplatesOnDuplicate);
		}
		if (previousState.isEmpty())
			qunsetenv("SVEDIT_STATE_DIR");
		else
			qputenv("SVEDIT_STATE_DIR", previousState);
		hdl::reloadUserTemplates(QStringLiteral("/nonexistent-svedit-templates"));
	}

	void fileListDefaults() {
		const AppSettings defaults;
		QVERIFY(defaults.fileListConditionals);
		AppSettings disabled = defaults;
		disabled.fileListConditionals = false;
		QVERIFY(disabled != defaults);
		QCOMPARE(disabled.conditionalCompilation, defaults.conditionalCompilation);

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("settings.json"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		const QByteArray legacyJson = "{\"version\":1,\"conditionalCompilation\":false,"
			"\"dimInactiveBranches\":false}";
		QCOMPARE(file.write(legacyJson), qint64(legacyJson.size()));
		file.close();

		QString error;
		const AppSettings loaded = SettingsStore(path).load(&error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QVERIFY(loaded.fileListConditionals);
		QVERIFY(!loaded.conditionalCompilation);
		QVERIFY(!loaded.dimInactiveBranches);
	}

	void fileListDialog() {
		SettingsDialog dialog(AppSettings(), {});
		auto *fileList = dialog.findChild<QCheckBox *>(
			QStringLiteral("settingsFileListConditionals"));
		auto *conditional = dialog.findChild<QCheckBox *>(
			QStringLiteral("settingsConditionalCompilation"));
		QVERIFY(fileList != nullptr);
		QVERIFY(conditional != nullptr);
		QCOMPARE(fileList->text(), QStringLiteral("按宏选择文件列表条件分支"));
		QVERIFY(fileList->isChecked());
		QVERIFY(fileList->isEnabled());
		fileList->setChecked(false);
		QVERIFY(conditional->isChecked());

		conditional->setChecked(false);
		QVERIFY(!fileList->isChecked());
		QVERIFY(fileList->isEnabled());
		fileList->setChecked(true);
		QVERIFY(!conditional->isChecked());
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QCOMPARE(dialog.result(), int(QDialog::Accepted));
		QVERIFY(dialog.settings().fileListConditionals);
		QVERIFY(!dialog.settings().conditionalCompilation);

		fileList->setChecked(false);
		QVERIFY(!conditional->isChecked());
		conditional->setChecked(true);
		QVERIFY(!fileList->isChecked());
		QVERIFY(fileList->isEnabled());
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QVERIFY(!dialog.settings().fileListConditionals);
		QVERIFY(dialog.settings().conditionalCompilation);

		AppSettings disabled = dialog.settings();
		disabled.conditionalCompilation = false;
		SettingsDialog restored(disabled, {});
		auto *restoredFileList = restored.findChild<QCheckBox *>(
			QStringLiteral("settingsFileListConditionals"));
		auto *restoredConditional = restored.findChild<QCheckBox *>(
			QStringLiteral("settingsConditionalCompilation"));
		auto *buttons = restored.findChild<QDialogButtonBox *>();
		QVERIFY(restoredFileList != nullptr);
		QVERIFY(restoredConditional != nullptr);
		QVERIFY(buttons != nullptr);
		QVERIFY(!restoredFileList->isChecked());
		QVERIFY(restoredFileList->isEnabled());
		QVERIFY(!restoredConditional->isChecked());
		QAbstractButton *reset = nullptr;
		for (QAbstractButton *button : buttons->buttons()) {
			if (buttons->buttonRole(button) == QDialogButtonBox::ResetRole)
				reset = button;
		}
		QVERIFY(reset != nullptr);
		reset->click();
		QVERIFY(restoredFileList->isChecked());
		QVERIFY(restoredConditional->isChecked());
		QCOMPARE(restored.settings(), disabled);
		QVERIFY(QMetaObject::invokeMethod(&restored, "accept", Qt::DirectConnection));
		QCOMPARE(restored.result(), int(QDialog::Accepted));
		QVERIFY(restored.settings().fileListConditionals);
		QVERIFY(restored.settings().conditionalCompilation);
	}

	void externalToolsSettingsRoundTrip() {
		AppSettings settings;
		settings.externalGvim = QStringLiteral("/fake/gvim");
		settings.externalTerminal = QStringLiteral("/fake/terminal");
		settings.p4Program = QStringLiteral("/fake/p4");
		settings.fallbackToTerminalVim = false;
		SettingsDialog dialog(settings, {});
		auto *gvim = dialog.findChild<QLineEdit *>(QStringLiteral("externalGvimEdit"));
		auto *terminal = dialog.findChild<QLineEdit *>(QStringLiteral("externalTerminalEdit"));
		auto *p4 = dialog.findChild<QLineEdit *>(QStringLiteral("p4ProgramEdit"));
		auto *fallback = dialog.findChild<QCheckBox *>(
			QStringLiteral("fallbackToTerminalVim"));
		QVERIFY(gvim && terminal && p4 && fallback);
		QCOMPARE(gvim->text(), QStringLiteral("/fake/gvim"));
		QCOMPARE(terminal->text(), QStringLiteral("/fake/terminal"));
		QCOMPARE(p4->text(), QStringLiteral("/fake/p4"));
		QVERIFY(!fallback->isChecked());

		gvim->setText(QStringLiteral("/new/gvim"));
		terminal->setText(QStringLiteral("/new/terminal"));
		p4->setText(QStringLiteral("/new/p4"));
		fallback->setChecked(true);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		const AppSettings edited = dialog.settings();
		QCOMPARE(edited.externalGvim, QStringLiteral("/new/gvim"));
		QCOMPARE(edited.externalTerminal, QStringLiteral("/new/terminal"));
		QCOMPARE(edited.p4Program, QStringLiteral("/new/p4"));
		QVERIFY(edited.fallbackToTerminalVim);
	}

	void independentFontRowsAndPresets() {
		AppSettings old;
		old.pointSize = 17;
		old.fontFamily = "Ubuntu Mono";
		SettingsDialog dialog(old, {});
		auto combo = [&dialog](const QString &name) { return dialog.findChild<QComboBox *>(name); };
		for (const QString key : {"code","ui","panel","markdown","heading","mdCode",
				"sheet","output","terminal","diagram"}) {
			auto *zh = combo(key + "ChineseFont");
			auto *en = combo(key + "LatinFont");
			QVERIFY(zh && en && zh->isEditable() && en->isEditable());
			QVERIFY(zh->findData(BundledFont::install().chosenFamily) >= 0);
			QVERIFY2(en->findData("Ubuntu Mono") >= 0, qPrintable(key));
			QVERIFY(dialog.findChild<QSpinBox *>(key + "FontSize"));
		}
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QVERIFY(dialog.settings().fonts.isEmpty());
		QCOMPARE(dialog.settings().pointSize, 17);
		QCOMPARE(dialog.settings().fontFamily, old.fontFamily);
		QVERIFY(!dialog.settings().useWorkbookFonts);
		auto *preset = combo("fontPresets");
		QVERIFY(preset);
		QVERIFY(QMetaObject::invokeMethod(preset, "activated", Q_ARG(int, 1)));
		QVERIFY(!combo("markdownChineseFont")->currentData().toString().isEmpty());
		QVERIFY(!combo("markdownLatinFont")->currentData().toString().isEmpty());
		QCOMPARE(combo("codeLatinFont")->currentIndex(), 0);
		dialog.findChild<QPushButton *>("headingFontReset")->click();
		dialog.findChild<QSpinBox *>("sheetFontSize")->setValue(19);
		dialog.findChild<QCheckBox *>("useWorkbookFonts")->setChecked(true);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		const auto updated = dialog.settings();
		QVERIFY(updated.fonts.contains("markdown"));
		QVERIFY(!updated.fonts.contains("heading"));
		QCOMPARE(updated.fonts.value("sheet").size, 19);
		QVERIFY(updated.useWorkbookFonts);
		QCOMPARE(updated.pointSize, 17);
		QCOMPARE(updated.terminalFontFamily, old.terminalFontFamily);
	}

	void mixedScriptGlyphsAndMissingFonts() {
		const auto bundled = BundledFont::install().chosenFamily;
		const auto base = codeFont({});
		QCOMPARE(base.families().first(), bundled);
		QCOMPARE(areaFont(base, {"Missing-font-987", "Missing-font-123", 0}).families(), base.families());
		const auto mixed = areaFont(base, {"Ubuntu Mono", bundled, 16});
		QCOMPARE(mixed.pointSize(), 16);
		auto runs = [](const QFont &font) {
			QTextLayout layout(QStringLiteral("RTL123中文"), font);
			layout.beginLayout();
			layout.createLine();
			layout.endLayout();
			QStringList result;
			for (const auto &run : layout.glyphRuns())
				// Qt5 basic 字体引擎可能把整个回退序列放在第一个字形组的名字里。
				result << run.rawFont().familyName().section(',', 0, 0);
			return result;
		};
		const auto families = runs(mixed);
		QVERIFY2(families.contains("Ubuntu Mono"), qPrintable(families.join(", ")));
		QVERIFY2(families.contains(bundled), qPrintable(families.join(", ")));
		if (!availableFamily("Songti SC").isEmpty() && !availableFamily("Times New Roman").isEmpty()) {
			const auto custom = runs(areaFont(base, {"Times New Roman", "Songti SC", 14}));
			QVERIFY(custom.contains("Times New Roman") && custom.contains("Songti SC"));
			const auto chineseOnly = runs(areaFont(base, {{}, "Songti SC", 0}));
			QVERIFY(chineseOnly.contains("SVEdit Latin Mono") && chineseOnly.contains("Songti SC"));
		}
	}

	void dialogIsCompactResizableAndListsBundledFonts() {
		AppSettings settings;
		SettingsDialog dialog(settings, {});
		QVERIFY(dialog.isSizeGripEnabled());
		QVERIFY2(dialog.minimumWidth() <= 640,
			qPrintable(QStringLiteral("minimumWidth=%1").arg(dialog.minimumWidth())));
		dialog.resize(620, 480);
		QVERIFY2(dialog.width() <= 640,
			qPrintable(QStringLiteral("width=%1").arg(dialog.width())));

		QComboBox *fonts = dialog.findChild<QComboBox *>(QStringLiteral("settingsFontCombo"));
		QVERIFY(fonts != nullptr);
		QStringList items;
		for (int i = 0; i < fonts->count(); ++i)
			items << fonts->itemText(i);
		QVERIFY2(items.contains(QStringLiteral("随包：霞鹜文楷等宽")), qPrintable(items.join(", ")));
		QVERIFY2(items.contains(QStringLiteral("随包：Ubuntu Mono")), qPrintable(items.join(", ")));
	}

	void tracePopupLayoutDefaultsToTree() {
		AppSettings defaults;
		SettingsDialog dialog(defaults, {});
		auto *layout = dialog.findChild<QComboBox *>(QStringLiteral("settingsTracePopupLayout"));
		QVERIFY(layout != nullptr);
		QCOMPARE(layout->currentData().toString(), QStringLiteral("tree"));
		QCOMPARE(layout->currentText(), QStringLiteral("纵向追踪树（默认）"));
	}

	void detachedCloseSettingDefaultsToAskAndIsEditable() {
		AppSettings defaults;
		QCOMPARE(defaults.detachedCloseBehavior, QStringLiteral("ask"));
		SettingsDialog dialog(defaults, {});
		auto *combo = dialog.findChild<QComboBox *>(QStringLiteral("settingsDetachedClose"));
		QVERIFY(combo != nullptr);
		QCOMPARE(combo->currentData().toString(), QStringLiteral("ask"));
		QCOMPARE(combo->count(), 3);
		QCOMPARE(combo->itemData(1).toString(), QStringLiteral("dock"));
		QCOMPARE(combo->itemData(2).toString(), QStringLiteral("close"));
		combo->setCurrentIndex(combo->findData(QStringLiteral("dock")));
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QCOMPARE(dialog.settings().detachedCloseBehavior, QStringLiteral("dock"));
	}

	void conditionalSettingsDefaultOnAndAreEditable() {
		AppSettings defaults;
		QVERIFY(defaults.conditionalCompilation);
		QVERIFY(defaults.dimInactiveBranches);
		SettingsDialog dialog(defaults, {});
		auto *conditional = dialog.findChild<QCheckBox *>(
			QStringLiteral("settingsConditionalCompilation"));
		auto *dim = dialog.findChild<QCheckBox *>(QStringLiteral("settingsDimInactiveBranches"));
		QVERIFY(conditional != nullptr);
		QVERIFY(dim != nullptr);
		QVERIFY(conditional->isChecked());
		QVERIFY(dim->isChecked());
		conditional->setChecked(false);
		QVERIFY(!dim->isEnabled());
		conditional->setChecked(true);
		QVERIFY(dim->isEnabled());
	}

	void defaultsMatchEditorAndInterfaceFont() {
		const AppSettings defaults;
		QCOMPARE(defaults.theme, QStringLiteral("sepia"));
		QCOMPARE(themes().first().id, defaults.theme);
		QCOMPARE(themeById("invalid").id, defaults.theme);
		QCOMPARE(defaults.pointSize, 12);
		QCOMPARE(defaults.uiPointSize, 12);
		QCOMPARE(defaults.panelPointSize, 12);
		QCOMPARE(defaults.signalCycleTimeoutSeconds, 8);
		QCOMPARE(defaults.notificationMaxCount, 36);
		QCOMPARE(defaults.notificationMaxAgeDays, 3);
		QCOMPARE(defaults.tabConversion, QStringLiteral("none"));
		QCOMPARE(defaults.candidateTheme, QStringLiteral("glass"));
		QCOMPARE(defaults.taskTags.size(), 4);
		QCOMPARE(defaults.taskTags.first().name, QStringLiteral("FIXME"));
		QCOMPARE(defaults.taskTags.first().priority, TaskPriority::High);
	}

	void notificationRetentionIsEditable() {
		AppSettings settings;
		SettingsDialog dialog(settings, {});
		auto *count = dialog.findChild<QSpinBox *>(
			QStringLiteral("settingsNotificationMaxCount"));
		auto *days = dialog.findChild<QSpinBox *>(
			QStringLiteral("settingsNotificationMaxAgeDays"));
		QVERIFY(count != nullptr);
		QVERIFY(days != nullptr);
		QCOMPARE(count->value(), 36);
		QCOMPARE(days->value(), 3);
		QCOMPARE(count->minimum(), 1);
		QCOMPARE(count->maximum(), 200);
		QCOMPARE(days->minimum(), 1);
		QCOMPARE(days->maximum(), 365);
		count->setValue(50);
		days->setValue(10);
		dialog.show();
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QCOMPARE(dialog.settings().notificationMaxCount, 50);
		QCOMPARE(dialog.settings().notificationMaxAgeDays, 10);
	}

	void p4ColumnsResizeIndependentlyAndTabsSkipFocusRing() {
		AppSettings settings;
		SettingsDialog dialog(settings, {});
		auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("settingsP4Table"));
		QVERIFY(table != nullptr);
		QHeaderView *header = table->horizontalHeader();
		QVERIFY(!header->stretchLastSection());
		for (int column = 0; column < table->columnCount(); ++column)
			QCOMPARE(header->sectionResizeMode(column), QHeaderView::Interactive);
		const int first = table->columnWidth(0);
		const int second = table->columnWidth(1);
		table->setColumnWidth(0, first + 30);
		QCOMPARE(table->columnWidth(0), first + 30);
		QCOMPARE(table->columnWidth(1), second);

		auto *tabs = dialog.findChild<QTabWidget *>();
		QVERIFY(tabs != nullptr);
		QCOMPARE(tabs->tabBar()->focusPolicy(), Qt::NoFocus);
	}

	void addMappingUsesEnvironmentDefaults() {
		qunsetenv("P4CLIENT");
		qunsetenv("P4PORT");
		qputenv("P4USER", "alice");
		AppSettings settings;
		settings.workspaceRoot = QStringLiteral("/work/demo");
		SettingsDialog dialog(settings, {});
		auto *add = dialog.findChild<QPushButton *>(QStringLiteral("addP4Mapping"));
		QVERIFY(add != nullptr);
		add->click();
		auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("settingsP4Table"));
		QVERIFY(table != nullptr);
		QCOMPARE(table->rowCount(), 1);
		QCOMPARE(table->item(0, 0)->text(), QStringLiteral("/work/demo"));
		QCOMPARE(table->item(0, 1)->text(), QString());
		QCOMPARE(table->item(0, 2)->text(), QString());
		QCOMPARE(table->item(0, 3)->text(), QStringLiteral("alice"));
		qunsetenv("P4USER");
	}

	void invalidCandidateThemeFallsBack() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		AppSettings settings;
		settings.candidateTheme = QStringLiteral("neon");
		QString error;
		QVERIFY(store.save(settings, &error));
		QCOMPARE(store.load(&error).candidateTheme, QStringLiteral("glass"));
	}

	void clampsOutOfRangeValues() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		AppSettings settings;
		settings.pointSize = 200;
		settings.lineSpacing = 9.0;
		settings.tabWidth = 0;
		settings.indentWidth = 99;
		settings.uiPointSize = 99;
		settings.panelPointSize = 99;
		settings.signalCycleTimeoutSeconds = 99;
		settings.notificationMaxCount = 0;
		settings.notificationMaxAgeDays = 9999;
		settings.tabConversion = QStringLiteral("invalid-mode");
		QString error;
		QVERIFY(store.save(settings, &error));
		const AppSettings loaded = store.load(&error);
		QCOMPARE(loaded.pointSize, 48);
		QCOMPARE(loaded.uiPointSize, 32);
		QCOMPARE(loaded.panelPointSize, 36);
		QCOMPARE(loaded.signalCycleTimeoutSeconds, 60);
		QCOMPARE(loaded.notificationMaxCount, 1);
		QCOMPARE(loaded.notificationMaxAgeDays, 365);
		QCOMPARE(loaded.tabConversion, QStringLiteral("none"));
		QCOMPARE(loaded.theme, QStringLiteral("sepia"));
		QCOMPARE(loaded.lineSpacing, 3.0);
		QCOMPARE(loaded.tabWidth, 1);
		QCOMPARE(loaded.indentWidth, 16);
	}

	void searchHistoryIsCappedAndDeduped() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		AppSettings settings;
		QStringList many;
		for (int i = 0; i < 30; ++i)
			many << QStringLiteral("pat%1").arg(i);
		many << QStringLiteral("pat5") << QString();
		settings.searchHistory = many;
		settings.replaceHistory = QStringList{ QStringLiteral("  spaced  "),
			QStringLiteral("spaced") };
		QString error;
		QVERIFY(store.save(settings, &error));
		const AppSettings loaded = store.load(&error);
		QCOMPARE(loaded.searchHistory.size(), 20);
		QCOMPARE(loaded.searchHistory.first(), QStringLiteral("pat0"));
		QCOMPARE(loaded.searchHistory.last(), QStringLiteral("pat19"));
		// 去空格后同名项只保留第一条，空项丢弃。
		QCOMPARE(loaded.replaceHistory, QStringList{QStringLiteral("spaced")});
	}

	void corruptFileFallsBackAndReports() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("settings.json"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("{ not json");
		file.close();

		SettingsStore store(path);
		QString error;
		const AppSettings loaded = store.load(&error);
		QVERIFY(!error.isEmpty());
		QCOMPARE(loaded, AppSettings());
	}

	void missingFileIsDefaultsWithoutError() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		QString error;
		const AppSettings loaded = store.load(&error);
		QVERIFY(error.isEmpty());
		QCOMPARE(loaded, AppSettings());
	}

	void defaultPathHonoursStateDirOverride() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.path().toLocal8Bit());
		QCOMPARE(SettingsStore::defaultPath(), dir.filePath(QStringLiteral("settings.json")));
		qunsetenv("SVEDIT_STATE_DIR");
	}

	void invalidThemeFallsBackToSepia() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		AppSettings settings;
		settings.theme = QStringLiteral("unknown-theme");
		QString error;
		QVERIFY(store.save(settings, &error));
		QCOMPARE(store.load(&error).theme, QStringLiteral("sepia"));
	}

	void sanitizesTaskTags() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		AppSettings settings;
		settings.taskTags = {
			{ QStringLiteral(" ok "), TaskPriority::Low },
			{ QStringLiteral("BAD TAG"), TaskPriority::High },
			{ QStringLiteral("OK"), TaskPriority::High },
			{ QStringLiteral("X"), static_cast<TaskPriority>(9) },
			{ QString(), TaskPriority::Medium },
		};
		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));
		const AppSettings loaded = store.load(&error);
		QCOMPARE(loaded.taskTags.size(), 2);
		QCOMPARE(loaded.taskTags.at(0).name, QStringLiteral("ok"));
		QCOMPARE(loaded.taskTags.at(0).priority, TaskPriority::Low);
		QCOMPARE(loaded.taskTags.at(1).name, QStringLiteral("X"));
		QCOMPARE(loaded.taskTags.at(1).priority, TaskPriority::Medium);
	}

	void customThemeMenuTextUsesNormalForeground() {
		// deepin 的弹出菜单用 BrightText 绘制文字，不能再用警告红色。
		for (const Theme &theme : themes()) {
			if (!theme.customPalette)
				continue;
			QVERIFY2(theme.palette.color(QPalette::BrightText)
				== theme.palette.color(QPalette::Text), qPrintable(theme.id));
		}
	}

	void tracePopupLayoutAndNumberingRoundTrip() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("settings.json"));
		SettingsStore store(path);
		AppSettings settings;
		QCOMPARE(settings.tracePopupLayout, QStringLiteral("tree"));
		QCOMPARE(settings.diagramScheme, QStringLiteral("fast"));
		QVERIFY(!settings.diagramTitleInside);
		QVERIFY(!settings.diagramAdaptiveHeight);
		QVERIFY(settings.diagramRememberOptions);
		QCOMPARE(settings.diagramBlockFill, QStringLiteral("theme"));
		QCOMPARE(settings.diagramBlockFillCustom, QStringLiteral("#d9d6f6"));
		QVERIFY(settings.diagramInputBusColor.isEmpty());
		QVERIFY(settings.diagramOutputLineColor.isEmpty());
		QCOMPARE(settings.traceNumbering, QStringLiteral("global"));
		QVERIFY(!settings.traceTreeExpandAll);
		settings.tracePopupLayout = QStringLiteral("submenu");
		settings.diagramScheme = QStringLiteral("grid");
		settings.diagramTitleInside = true;
		settings.diagramAdaptiveHeight = true;
		settings.diagramRememberOptions = false;
		settings.diagramBlockFill = QStringLiteral("custom");
		settings.diagramBlockFillCustom = QStringLiteral("#112233");
		settings.diagramInputBusColor = QStringLiteral("#123456");
		settings.diagramInputLineColor = QStringLiteral("#234567");
		settings.diagramOutputBusColor = QStringLiteral("#345678");
		settings.diagramOutputLineColor = QStringLiteral("#456789");
		settings.traceNumbering = QStringLiteral("hierarchical");
		settings.traceTreeExpandAll = true;
		QVERIFY(store.save(settings));
		const AppSettings loaded = store.load();
		QCOMPARE(loaded.tracePopupLayout, QStringLiteral("submenu"));
		QCOMPARE(loaded.diagramScheme, QStringLiteral("grid"));
		QCOMPARE(loaded.diagramTitleInside, true);
		QCOMPARE(loaded.diagramAdaptiveHeight, true);
		QCOMPARE(loaded.diagramRememberOptions, false);
		QCOMPARE(loaded.diagramBlockFill, QStringLiteral("custom"));
		QCOMPARE(loaded.diagramBlockFillCustom, QStringLiteral("#112233"));
		QCOMPARE(loaded.diagramInputBusColor, QStringLiteral("#123456"));
		QCOMPARE(loaded.diagramInputLineColor, QStringLiteral("#234567"));
		QCOMPARE(loaded.diagramOutputBusColor, QStringLiteral("#345678"));
		QCOMPARE(loaded.diagramOutputLineColor, QStringLiteral("#456789"));
		QCOMPARE(loaded.traceNumbering, QStringLiteral("hierarchical"));
		QVERIFY(loaded.traceTreeExpandAll);

		settings.tracePopupLayout = QStringLiteral("bogus");
		settings.diagramScheme = QStringLiteral("bogus");
		settings.diagramBlockFill = QStringLiteral("bogus");
		settings.diagramBlockFillCustom = QStringLiteral("not-a-color");
		settings.diagramInputBusColor = QStringLiteral("also-bad");
		settings.traceNumbering = QStringLiteral("bogus");
		QVERIFY(store.save(settings));
		const AppSettings sanitized = store.load();
		QCOMPARE(sanitized.tracePopupLayout, QStringLiteral("tree"));
		QCOMPARE(sanitized.diagramScheme, QStringLiteral("fast"));
		QCOMPARE(sanitized.diagramBlockFill, QStringLiteral("theme"));
		QCOMPARE(sanitized.diagramBlockFillCustom, QStringLiteral("#d9d6f6"));
		QVERIFY(sanitized.diagramInputBusColor.isEmpty());
		QCOMPARE(sanitized.traceNumbering, QStringLiteral("global"));
	}

	void diagramSchemeMigratesFromLegacyEngineFineness() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("settings.json"));
		const auto writeLegacy = [&path](const QString &engine, const QString &fineness) {
			QJsonObject root;
			root.insert(QStringLiteral("version"), 1);
			root.insert(QStringLiteral("diagramLayoutEngine"), engine);
			root.insert(QStringLiteral("diagramFineness"), fineness);
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(QJsonDocument(root).toJson());
		};
		SettingsStore store(path);
		writeLegacy(QStringLiteral("grid"), QStringLiteral("refine"));
		QCOMPARE(store.load().diagramScheme, QStringLiteral("grid"));
		writeLegacy(QStringLiteral("elk"), QStringLiteral("refine"));
		QCOMPARE(store.load().diagramScheme, QStringLiteral("refine"));
		writeLegacy(QStringLiteral("elk"), QStringLiteral("fast"));
		QCOMPARE(store.load().diagramScheme, QStringLiteral("fast"));
	}

	void semanticColorsAreDistinctAndReadable() {
		auto contrast = [](const QColor &first, const QColor &second) {
			auto channel = [](qreal value) {
				return value <= 0.04045 ? value / 12.92
					: std::pow((value + 0.055) / 1.055, 2.4);
			};
			auto luminance = [channel](const QColor &color) {
				return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF())
					+ 0.0722 * channel(color.blueF());
			};
			const qreal a = luminance(first);
			const qreal b = luminance(second);
			return a > b ? (a + 0.05) / (b + 0.05) : (b + 0.05) / (a + 0.05);
		};
		for (const Theme &theme : themes()) {
			const EditorThemeColors &colors = theme.editor;
			const QVector<QColor> semantic{colors.className, colors.uvmBaseClass,
				colors.classInstance, colors.uvmConstant, colors.routineName};
			QSet<QString> distinct;
			for (const QColor &color : semantic) {
				QVERIFY2(color.isValid(), qPrintable(theme.id));
				QVERIFY2(contrast(color, colors.background) >= 4.4, qPrintable(theme.id));
				distinct.insert(color.name());
			}
			QVERIFY2(distinct.size() == 5, qPrintable(theme.id));
		}
	}

	void minimapNeutralIsSoftAndReadable() {
		auto contrast = [](const QColor &first, const QColor &second) {
			auto channel = [](qreal value) {
				return value <= 0.04045 ? value / 12.92
					: std::pow((value + 0.055) / 1.055, 2.4);
			};
			auto luminance = [channel](const QColor &color) {
				return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF())
					+ 0.0722 * channel(color.blueF());
			};
			const qreal a = luminance(first);
			const qreal b = luminance(second);
			return a > b ? (a + 0.05) / (b + 0.05) : (b + 0.05) / (a + 0.05);
		};
		for (const Theme &theme : themes()) {
			const QColor &neutral = theme.editor.minimapNeutral;
			const QColor &background = theme.editor.background;
			QVERIFY2(neutral.isValid(), qPrintable(theme.id));
			// 条状图形按 3:1 下限推导；必须仍比正文淡，否则整条带又发黑。
			QVERIFY2(contrast(neutral, background) >= 2.9, qPrintable(theme.id));
			QVERIFY2(contrast(neutral, background)
				< contrast(theme.editor.foreground, background), qPrintable(theme.id));
		}
		// 2026-11-19 用户从实窗候选中选定石板蓝灰；浅色主题保持锚点原值。
		QCOMPARE(themeById(QStringLiteral("sepia")).editor.minimapNeutral.name(),
			QStringLiteral("#5f7484"));
	}

	void solarizedLightTextMeetsContrastThresholds() {
		// 原版 Solarized Light 的正文 4.1:1、注释 2.5:1，中文小字号看起来发虚。
		const Theme &theme = themeById(QStringLiteral("solarized-light"));
		auto contrast = [](const QColor &first, const QColor &second) {
			auto channel = [](qreal value) {
				return value <= 0.04045 ? value / 12.92
					: std::pow((value + 0.055) / 1.055, 2.4);
			};
			auto luminance = [channel](const QColor &color) {
				return 0.2126 * channel(color.redF()) + 0.7152 * channel(color.greenF())
					+ 0.0722 * channel(color.blueF());
			};
			const qreal a = luminance(first);
			const qreal b = luminance(second);
			return a > b ? (a + 0.05) / (b + 0.05) : (b + 0.05) / (a + 0.05);
		};
		QVERIFY(contrast(theme.editor.foreground, theme.editor.background) >= 5.0);
		QVERIFY(contrast(theme.editor.comment, theme.editor.background) >= 3.4);
		QVERIFY(contrast(theme.editor.keyword, theme.editor.background) >= 4.3);
		QVERIFY(contrast(theme.editor.string, theme.editor.background) >= 4.3);
		QVERIFY(contrast(theme.palette.color(QPalette::Text),
			theme.palette.color(QPalette::Base)) >= 5.0);
	}

	void popularSyntaxThemesAreAccepted() {
		const QStringList themes{ QStringLiteral("light"), QStringLiteral("system"),
			QStringLiteral("dark"), QStringLiteral("sepia"), QStringLiteral("green"),
			QStringLiteral("one-dark"), QStringLiteral("monokai"),
			QStringLiteral("solarized-light"), QStringLiteral("dracula"), QStringLiteral("navy") };
		for (const QString &theme : themes) {
			QTemporaryDir dir;
			SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
			AppSettings settings;
			settings.theme = theme;
			QString error;
			QVERIFY2(store.save(settings, &error), qPrintable(error));
			QCOMPARE(store.load(&error).theme, theme);
		}
	}

	void sanitizesLanguageSuffixesAndP4Clients() {
		QTemporaryDir dir;
		SettingsStore store(dir.filePath(QStringLiteral("settings.json")));
		AppSettings settings;
		settings.languageSuffixes.insert(QStringLiteral(" .MYV "), QStringLiteral("verilog"));
		settings.languageSuffixes.insert(QStringLiteral(".bad suffix"), QStringLiteral("python"));
		settings.languageSuffixes.insert(QStringLiteral(".v"), QStringLiteral("klingon"));
		settings.p4Clients.append(P4Client{ QStringLiteral("  /work/proj  "),
			QStringLiteral("  demo  "), QStringLiteral(" perforce:1666 "), QStringLiteral(" alice ") });
		settings.p4Clients.append(P4Client{ QStringLiteral("   "), QString(), QString(), QString() });
		settings.p4Clients.append(P4Client{ QString(), QStringLiteral("fallback"), QString(), QString() });
		settings.p4ShowBadges = false;
		settings.dumpColumnBase = 7;

		QString error;
		QVERIFY2(store.save(settings, &error), qPrintable(error));
		const AppSettings loaded = store.load(&error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(loaded.languageSuffixes.size(), 1);
		QCOMPARE(loaded.languageSuffixes.value(QStringLiteral(".myv")), QStringLiteral("verilog"));
		QCOMPARE(loaded.p4Clients.size(), 2);
		QCOMPARE(loaded.p4Clients.at(0).pathPrefix, QStringLiteral("/work/proj"));
		QCOMPARE(loaded.p4Clients.at(0).client, QStringLiteral("demo"));
		QCOMPARE(loaded.p4Clients.at(0).port, QStringLiteral("perforce:1666"));
		QCOMPARE(loaded.p4Clients.at(0).user, QStringLiteral("alice"));
		QCOMPARE(loaded.p4Clients.at(1).client, QStringLiteral("fallback"));
		QVERIFY(!loaded.p4ShowBadges);
		QCOMPARE(loaded.dumpColumnBase, 1);
	}

	void tableEditorsUseBuiltinInputWidget() {
		SettingsDialog dialog(AppSettings(), {});
		dialog.setBuiltinInputEnabled(true);
		const QStringList tables{QStringLiteral("settingsLanguageTable"),
			QStringLiteral("settingsP4Table"), QStringLiteral("settingsTaskTable")};
		for (const QString &name : tables) {
			auto *table = dialog.findChild<QTableWidget *>(name);
			QVERIFY2(table != nullptr, qPrintable(name));
			QVERIFY(table->itemDelegate() != nullptr);
			QStyleOptionViewItem option;
			QWidget *editor = table->itemDelegate()->createEditor(table, option, QModelIndex());
			auto *input = qobject_cast<TextInputEdit *>(editor);
			QVERIFY2(input != nullptr, qPrintable(name));
			QVERIFY2(input->builtinInputEnabled(), qPrintable(name));
			delete editor;
		}
	}

	void tracePopupWidthDefaultsToWiderValueAndRoundTripsThroughDialog() {
		AppSettings settings;
		QCOMPARE(settings.tracePopupWidth, 864); // 旧版固定 640，加宽 35%
		SettingsDialog dialog(settings, {});
		auto *width = dialog.findChild<QSpinBox *>(
			QStringLiteral("settingsTracePopupWidth"));
		QVERIFY(width != nullptr);
		QCOMPARE(width->value(), 864);
		width->setValue(920);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QCOMPARE(dialog.settings().tracePopupWidth, 920);
	}

	void detectsShortcutConflicts() {
		const QVector<ShortcutEntry> specs{
			{QStringLiteral("save"), QStringLiteral("保存"), QStringLiteral("Ctrl+S")},
			{QStringLiteral("find"), QStringLiteral("查找"), QStringLiteral("Ctrl+F")},
		};
		AppSettings settings;
		QVERIFY(SettingsDialog::findConflicts(settings, specs).isEmpty());

		settings.shortcuts.insert(QStringLiteral("find"), QStringLiteral("Ctrl+S"));
		const QStringList conflicts = SettingsDialog::findConflicts(settings, specs);
		QCOMPARE(conflicts.size(), 1);
		QVERIFY2(conflicts.at(0).contains(QStringLiteral("Ctrl+S")), qPrintable(conflicts.at(0)));
		QVERIFY(conflicts.at(0).contains(QStringLiteral("保存")));
	}

	void fastProjectAnalysisDefaultsOnAndRoundTripsThroughDialog() {
		AppSettings settings;
		QVERIFY2(settings.fastProjectAnalysis, "解析加速默认开启");
		QVERIFY2(settings.reusePreprocessShadow, "影子复用默认开启");
		settings.fastProjectAnalysis = false;
		SettingsDialog dialog(settings, {});
		auto *fast = dialog.findChild<QCheckBox *>(
			QStringLiteral("settingsFastProjectAnalysis"));
		QVERIFY(fast != nullptr);
		QVERIFY(!fast->isChecked());
		fast->setChecked(true);
		auto *reuse = dialog.findChild<QCheckBox *>(
			QStringLiteral("settingsReusePreprocessShadow"));
		QVERIFY(reuse != nullptr);
		QVERIFY2(reuse->isChecked(), "影子复用默认开启");
		reuse->setChecked(false);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QVERIFY(dialog.settings().fastProjectAnalysis);
		QVERIFY(!dialog.settings().reusePreprocessShadow);
	}

	void changeHistoryMarginDefaultsOnAndRoundTripsThroughDialog() {
		AppSettings settings;
		QVERIFY2(settings.changeHistoryMargin, "改动脉条默认开启");
		settings.changeHistoryMargin = false;
		SettingsDialog dialog(settings, {});
		auto *box = dialog.findChild<QCheckBox *>(
			QStringLiteral("settingsChangeHistoryMargin"));
		QVERIFY(box != nullptr);
		QVERIFY(!box->isChecked());
		box->setChecked(true);
		QVERIFY(QMetaObject::invokeMethod(&dialog, "accept", Qt::DirectConnection));
		QVERIFY(dialog.settings().changeHistoryMargin);
	}
};

QTEST_MAIN(TestSettings)
#include "tst_settings.moc"
