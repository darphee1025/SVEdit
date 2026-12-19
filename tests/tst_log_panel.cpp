// 输出坞日志页：来源筛选、运行状态、固定关闭按钮与问题切换计数。
#include "log/LogPanel.h"
#include "log/RunLog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QGuiApplication>
#include <QScreen>
#include <QDockWidget>
#include <QFile>
#include <QLabel>
#include <QPlainTextEdit>
#include <QSignalSpy>
#include <QTextBlock>
#include <QToolButton>
#include <QtTest>

using namespace svedit;

class TestLogPanel : public QObject {
	Q_OBJECT

private slots:
	void init()
	{
		RunLog::instance().clear();
	}

	void showsRunsAndFiltersByCategory()
	{
		LogPanel panel;
		RunLog &log = RunLog::instance();
		log.beginRun(QStringLiteral("Lint:slang"), QStringLiteral("lint"),
			QString(), false);
		log.append(QStringLiteral("Lint:slang"), QStringLiteral("lint"),
			QStringLiteral("loading 2 files"));
		log.append(QStringLiteral("Lint:slang"), QStringLiteral("lint"),
			QStringLiteral("*E,ASRT: assertion failed"));
		log.endRun(QStringLiteral("Lint:slang"), QStringLiteral("lint"),
			QStringLiteral("退出码 0"), false);
		log.beginRun(QStringLiteral("P4:sync"), QStringLiteral("p4"),
			QStringLiteral("sync"), false);
		log.append(QStringLiteral("P4:sync"), QStringLiteral("p4"),
			QStringLiteral("p4 sync output"));
		log.endRun(QStringLiteral("P4:sync"), QStringLiteral("p4"),
			QStringLiteral("exit 0"), false);

		auto *text = panel.findChild<QPlainTextEdit *>(QStringLiteral("logText"));
		auto *filter = panel.findChild<QComboBox *>(QStringLiteral("logSourceFilter"));
		auto *status = panel.findChild<QLabel *>(QStringLiteral("logStatus"));
		QVERIFY(text);
		QVERIFY(filter);
		QVERIFY(status);
		QVERIFY(text->toPlainText().contains(QStringLiteral("Lint:slang")));
		QVERIFY(text->toPlainText().contains(QStringLiteral("assertion failed")));
		QVERIFY(text->toPlainText().contains(QStringLiteral("P4:sync")));
		QVERIFY(status->text().contains(QStringLiteral("共")));

		filter->setCurrentIndex(filter->findData(QStringLiteral("lint")));
		QVERIFY(text->toPlainText().contains(QStringLiteral("Lint:slang")));
		QVERIFY(!text->toPlainText().contains(QStringLiteral("P4:sync")));
		filter->setCurrentIndex(filter->findData(QStringLiteral("p4")));
		QVERIFY(text->toPlainText().contains(QStringLiteral("P4:sync")));
		QVERIFY(!text->toPlainText().contains(QStringLiteral("Lint:slang")));
	}

	void keepsOnlyLatestRunByDefault()
	{
		LogPanel panel;
		RunLog &log = RunLog::instance();
		const QString source = QStringLiteral("Lint:ext_sim");
		log.beginRun(source, QStringLiteral("lint"), QString(), false);
		log.append(source, QStringLiteral("lint"), QStringLiteral("OLD_RUN_MARK"));
		log.endRun(source, QStringLiteral("lint"), QStringLiteral("exit 1"), true);
		log.beginRun(source, QStringLiteral("lint"), QString(), false);
		log.append(source, QStringLiteral("lint"), QStringLiteral("NEW_RUN_MARK"));
		log.endRun(source, QStringLiteral("lint"), QStringLiteral("exit 0"), false);

		auto *text = panel.findChild<QPlainTextEdit *>(QStringLiteral("logText"));
		auto *settingsButton = panel.findChild<QToolButton *>(QStringLiteral("logSettingsButton"));
		QVERIFY(text);
		QVERIFY(settingsButton); // 头行 ⚙ 入口
		// 默认“同源追加”关闭：同一来源只保留最新一次。
		QVERIFY2(text->toPlainText().contains(QStringLiteral("NEW_RUN_MARK")),
			qPrintable(text->toPlainText()));
		QVERIFY2(!text->toPlainText().contains(QStringLiteral("OLD_RUN_MARK")),
			qPrintable(text->toPlainText()));

		// 打开同源追加：后续运行累积保留。
		panel.applyPreferences(true, true, QStringLiteral("mint"));
		log.beginRun(source, QStringLiteral("lint"), QString(), false);
		log.append(source, QStringLiteral("lint"), QStringLiteral("THIRD_RUN_MARK"));
		log.endRun(source, QStringLiteral("lint"), QStringLiteral("exit 0"), false);
		QVERIFY2(text->toPlainText().contains(QStringLiteral("NEW_RUN_MARK")),
			qPrintable(text->toPlainText()));
		QVERIFY2(text->toPlainText().contains(QStringLiteral("THIRD_RUN_MARK")),
			qPrintable(text->toPlainText()));

		// 重新关闭：立即折叠为每来源最后一次运行。
		panel.applyPreferences(true, false, QStringLiteral("mint"));
		QVERIFY(text->toPlainText().contains(QStringLiteral("THIRD_RUN_MARK")));
		QVERIFY(!text->toPlainText().contains(QStringLiteral("NEW_RUN_MARK")));
	}

	void highlightUsesSelectedPreset()
	{
		LogPanel panel;
		RunLog &log = RunLog::instance();
		const QString source = QStringLiteral("Lint:hl");
		log.beginRun(source, QStringLiteral("lint"), QString(), false);
		log.append(source, QStringLiteral("lint"), QStringLiteral("fatal: highlighted line"));
		log.endRun(source, QStringLiteral("lint"), QStringLiteral("exit 1"), true);
		panel.applyPreferences(true, false, QStringLiteral("amber"));
		auto *text = panel.findChild<QPlainTextEdit *>(QStringLiteral("logText"));
		auto *next = panel.findChild<QToolButton *>(QStringLiteral("logNextProblem"));
		QVERIFY(text);
		QVERIFY(next);
		next->click();
		const QList<QTextEdit::ExtraSelection> selections = text->extraSelections();
		QVERIFY(!selections.isEmpty());
		QCOMPARE(selections.first().format.background().color(), QColor(201, 138, 0, 230));
	}

	void terminalTabsModeComboDefaultsToDropdown() {
		LogPanel panel;
		panel.resize(800, 400);
		panel.show();
		auto *gear = panel.findChild<QToolButton *>(
			QStringLiteral("logSettingsButton"));
		QVERIFY(gear);
		gear->click();
		auto *combo = panel.findChild<QComboBox *>(
			QStringLiteral("logTerminalTabsMode"));
		QVERIFY(combo);
		QCOMPARE(combo->currentData().toString(), QStringLiteral("dropdown"));
		QVERIFY(combo->currentText().contains(QStringLiteral("默认")));
		QSignalSpy changed(&panel, &LogPanel::preferencesChanged);
		combo->setCurrentIndex(combo->findData(QStringLiteral("capsules")));
		QCOMPARE(panel.terminalTabsMode(), QStringLiteral("capsules"));
		QVERIFY(changed.count() >= 1);
		panel.applyTerminalTabsMode(QStringLiteral("bogus"));
		QCOMPARE(panel.terminalTabsMode(), QStringLiteral("dropdown"));
	}


	void terminalOpenModeComboIsInDockSettings() {
		LogPanel panel;
		panel.resize(800, 400);
		panel.show();
		auto *gear = panel.findChild<QToolButton *>(
			QStringLiteral("logSettingsButton"));
		QVERIFY(gear);
		gear->click();
		auto *combo = panel.findChild<QComboBox *>(
			QStringLiteral("logTerminalOpenMode"));
		QVERIFY(combo);
		QCOMPARE(combo->currentData().toString(), QStringLiteral("embedded"));
		QVERIFY(combo->currentText().contains(QStringLiteral("默认")));
		QSignalSpy changed(&panel, &LogPanel::preferencesChanged);
		combo->setCurrentIndex(combo->findData(QStringLiteral("external")));
		QCOMPARE(panel.terminalOpenMode(), QStringLiteral("external"));
		QVERIFY(changed.count() >= 1);
		panel.applyTerminalOpenMode(QStringLiteral("bogus"));
		QCOMPARE(panel.terminalOpenMode(), QStringLiteral("embedded"));
	}

	void terminalFontSizeComboIsInDockSettings() {
		LogPanel panel;
		panel.resize(800, 400);
		panel.show();
		auto *gear = panel.findChild<QToolButton *>(
			QStringLiteral("logSettingsButton"));
		QVERIFY(gear);
		gear->click();
		auto *combo = panel.findChild<QComboBox *>(
			QStringLiteral("logTerminalFontSize"));
		QVERIFY(combo);
		QCOMPARE(combo->currentData().toInt(), 13);
		QCOMPARE(combo->currentText(), QStringLiteral("13 磅"));
		QSignalSpy changed(&panel, &LogPanel::preferencesChanged);
		combo->setCurrentIndex(combo->findData(12));
		QCOMPARE(panel.terminalFontSize(), 12);
		QVERIFY(changed.count() >= 1);
		panel.applyTerminalFontSize(99);
		QCOMPARE(panel.terminalFontSize(), 13);
		// 弹层居中到当前屏幕（避让输出坞/窗口边缘）。
		auto *popup = panel.findChild<QWidget *>(QStringLiteral("logSettingsPopup"));
		QVERIFY(popup);
		const QRect available = QGuiApplication::primaryScreen()->availableGeometry();
		const QPoint center = popup->mapToGlobal(QPoint(popup->width() / 2,
			popup->height() / 2));
		// 窗口框架在 Qt5 offscreen 上会带几像素偏移；只验证“居中”而不是精确像素。
		QVERIFY2(qAbs(center.x() - available.center().x()) <= 6
			&& qAbs(center.y() - available.center().y()) <= 6,
			qPrintable(QStringLiteral("popup center %1,%2 vs screen %3,%4")
				.arg(center.x()).arg(center.y())
				.arg(available.center().x()).arg(available.center().y())));
	}

	void terminalFontFamilyComboIsInDockSettings() {
		LogPanel panel;
		panel.resize(800, 400);
		panel.show();
		auto *gear = panel.findChild<QToolButton *>(
			QStringLiteral("logSettingsButton"));
		QVERIFY(gear);
		gear->click();
		auto *combo = panel.findChild<QComboBox *>(
			QStringLiteral("logTerminalFontFamily"));
		QVERIFY(combo);
		QCOMPARE(combo->currentData().toString(), QStringLiteral("svedit-bundled-mono"));
		QCOMPARE(combo->currentText(), QStringLiteral("随包：霞鹜文楷等宽"));

		QSignalSpy changed(&panel, &LogPanel::preferencesChanged);
		const QString family = QStringLiteral("DejaVu Sans Mono");
		panel.applyTerminalFontFamily(family);
		QCOMPARE(panel.terminalFontFamily(), family);
		QCOMPARE(combo->currentData().toString(), family);
		combo->setCurrentIndex(combo->findData(QString()));
		QCOMPARE(panel.terminalFontFamily(), QString());
		QVERIFY(changed.count() >= 1);
	}

	void terminalBackendComboIsInDockSettings() {
		LogPanel panel;
		panel.resize(800, 400);
		panel.show();
		auto *gear = panel.findChild<QToolButton *>(
			QStringLiteral("logSettingsButton"));
		auto *tabs = panel.findChild<QWidget *>(QStringLiteral("dockPageTabs"));
		QVERIFY(gear);
		QVERIFY(tabs);
		QTest::qWait(0);
		QVERIFY2(gear->x() < tabs->x(), "⚙ 应在三页切换按钮之前");
		gear->click();
		auto *combo = panel.findChild<QComboBox *>(
			QStringLiteral("logTerminalBackend"));
		QVERIFY(combo);
		QCOMPARE(combo->currentData().toString(), QStringLiteral("ghostty"));
		QVERIFY(combo->currentText().contains(QStringLiteral("默认")));
		const int lineIndex = combo->findData(QStringLiteral("line"));
		QVERIFY(lineIndex >= 0);
		QSignalSpy changed(&panel, &LogPanel::preferencesChanged);
		combo->setCurrentIndex(lineIndex);
		QCOMPARE(panel.terminalBackend(), QStringLiteral("line"));
		QVERIFY(changed.count() >= 1);
		panel.applyTerminalBackend(QStringLiteral("bogus"));
		QCOMPARE(panel.terminalBackend(), QStringLiteral("ghostty"));
	}

	void sourceFilterListsConcreteSources()
	{
		LogPanel panel;
		RunLog &log = RunLog::instance();
		log.beginRun(QStringLiteral("Lint:ext_sim"), QStringLiteral("lint"), QString(), false);
		log.append(QStringLiteral("Lint:ext_sim"), QStringLiteral("lint"), QStringLiteral("lint out"));
		log.endRun(QStringLiteral("Lint:ext_sim"), QStringLiteral("lint"), QStringLiteral("exit 0"), false);
		log.beginRun(QStringLiteral("Cleanup:ORG300"), QStringLiteral("cleanup"), QString(), false);
		log.append(QStringLiteral("Cleanup:ORG300"), QStringLiteral("cleanup"), QStringLiteral("clean out"));
		log.endRun(QStringLiteral("Cleanup:ORG300"), QStringLiteral("cleanup"), QStringLiteral("exit 0"), false);

		auto *filter = panel.findChild<QComboBox *>(QStringLiteral("logSourceFilter"));
		QVERIFY(filter);
		const int index = filter->findData(QStringLiteral("src:Lint:ext_sim"));
		QVERIFY2(index >= 0, "per-source entry missing");
		filter->setCurrentIndex(index);
		auto *text = panel.findChild<QPlainTextEdit *>(QStringLiteral("logText"));
		QVERIFY(text->toPlainText().contains(QStringLiteral("lint out")));
		QVERIFY(!text->toPlainText().contains(QStringLiteral("clean out")));
	}

	void navigatesProblemLines()
	{
		LogPanel panel;
		RunLog &log = RunLog::instance();
		const QString source = QStringLiteral("Lint:nav");
		log.beginRun(source, QStringLiteral("lint"), QString(), false);
		log.appendMeta(source, QStringLiteral("lint"), QStringLiteral("命令  echo 'fatal: in command'"));
		log.append(source, QStringLiteral("lint"), QStringLiteral("fatal: boom here"));
		log.append(source, QStringLiteral("lint"), QStringLiteral("another plain"));
		log.append(source, QStringLiteral("lint"), QStringLiteral("design warning: careful"));
		log.endRun(source, QStringLiteral("lint"), QStringLiteral("exit 1"), true);

		auto *text = panel.findChild<QPlainTextEdit *>(QStringLiteral("logText"));
		auto *next = panel.findChild<QToolButton *>(QStringLiteral("logNextProblem"));
		auto *prev = panel.findChild<QToolButton *>(QStringLiteral("logPrevProblem"));
		QVERIFY(text);
		QVERIFY(next);
		QVERIFY(prev);
		const auto lineText = [text] { return text->textCursor().block().text(); };

		next->click();
		QVERIFY2(lineText().contains(QStringLiteral("fatal: boom")), qPrintable(lineText()));
		next->click();
		QVERIFY2(lineText().contains(QStringLiteral("design warning: careful")), qPrintable(lineText()));
		next->click(); // 循环回第一条
		QVERIFY2(lineText().contains(QStringLiteral("fatal: boom")), qPrintable(lineText()));
		prev->click(); // 从第一条往回绕到最后
		QVERIFY2(lineText().contains(QStringLiteral("design warning: careful")), qPrintable(lineText()));
	}

	void locateFindsIssueTextInSource()
	{
		LogPanel panel;
		RunLog &log = RunLog::instance();
		log.beginRun(QStringLiteral("Lint:ext_sim"), QStringLiteral("lint"), QString(), false);
		log.append(QStringLiteral("Lint:ext_sim"), QStringLiteral("lint"),
			QStringLiteral("bin/xp.setup: line 4: setenv: command not found"));
		log.endRun(QStringLiteral("Lint:ext_sim"), QStringLiteral("lint"), QStringLiteral("exit 1"), true);
		log.beginRun(QStringLiteral("P4:sync"), QStringLiteral("p4"), QString(), false);
		log.append(QStringLiteral("P4:sync"), QStringLiteral("p4"), QStringLiteral("sync output"));
		log.endRun(QStringLiteral("P4:sync"), QStringLiteral("p4"), QStringLiteral("exit 0"), false);

		auto *text = panel.findChild<QPlainTextEdit *>(QStringLiteral("logText"));
		auto *filter = panel.findChild<QComboBox *>(QStringLiteral("logSourceFilter"));
		QVERIFY(text);
		QVERIFY(filter);
		QCOMPARE(panel.locate(QStringLiteral("Lint:ext_sim"),
			QStringLiteral("setenv: command not found")), LogPanel::LocateResult::Located);
		// 多行消息只用第一行匹配。
		QCOMPARE(panel.locate(QStringLiteral("Lint:ext_sim"),
			QStringLiteral("bin/xp.setup: line 4: setenv: command not found\nextra line")),
			LogPanel::LocateResult::Located);
		QCOMPARE(filter->currentData().toString(), QStringLiteral("src:Lint:ext_sim"));
		QVERIFY2(text->textCursor().block().text().contains(QStringLiteral("setenv")),
			qPrintable(text->textCursor().block().text()));
		QVERIFY(!text->toPlainText().contains(QStringLiteral("sync output")));

		QCOMPARE(panel.locate(QStringLiteral("Lint:ext_sim"), QStringLiteral("no such text")),
			LogPanel::LocateResult::TextMissing);
		QCOMPARE(panel.locate(QStringLiteral("Lint:unknown"), QStringLiteral("x")),
			LogPanel::LocateResult::SourceMissing);
	}

	void closeButtonClosesDock()
	{
		QDockWidget dock;
		LogPanel panel;
		dock.setWidget(&panel);
		panel.setPanelDock(&dock);
		dock.show();
		QVERIFY(dock.isVisible());
		auto *close = panel.findChild<QToolButton *>(QStringLiteral("logClose"));
		QVERIFY(close);
		QVERIFY(!close->isHidden());
		close->click();
		QVERIFY(!dock.isVisible());
	}


	void traceHistoryLocationAndFilter()
	{
		QTemporaryDir dir;
		QFile source(dir.filePath(QStringLiteral("模块 top.sv")));
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.close();
		LogPanel panel;
		panel.resize(1050, 300);
		panel.show();
		auto *filter = panel.findChild<QComboBox *>("logSourceFilter");
		auto *text = panel.findChild<QPlainTextEdit *>("logText");
		QVERIFY(filter && text);
		QTRY_VERIFY(filter->width() >= filter->fontMetrics().horizontalAdvance("全部") + 32);
		RunLog::instance().appendMeta("信号追踪", "trace", "Load · clk  → " + source.fileName() + ":7");
		panel.revealTraceHistory();
		QCOMPARE(filter->currentData().toString(), QStringLiteral("all"));
		QTextCursor cursor(text->document());
		cursor.setPosition(text->toPlainText().indexOf("模块"));
		QSignalSpy spy(&panel, &LogPanel::locationActivated);
		QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::NoModifier, text->cursorRect(cursor).center());
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.first()[0].toString(), source.fileName());
		QCOMPARE(spy.first()[1].toInt(), 6);
	}

	void locationLinkEmitsResolvedFileAndLine()
	{
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("rtl")));
		QFile source(QDir(dir.path()).filePath(QStringLiteral("rtl/top.sv")));
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("module top; endmodule\n");
		source.close();

		LogPanel panel;
		panel.resize(800, 320);
		panel.show();
		QTest::qWait(10);
		RunLog &log = RunLog::instance();
		log.beginRun(QStringLiteral("Lint:test"), QStringLiteral("lint"),
			QString(), false, dir.path());
		log.append(QStringLiteral("Lint:test"), QStringLiteral("lint"),
			QStringLiteral("rtl/top.sv:4:2: error: broken elbow"));
		log.endRun(QStringLiteral("Lint:test"), QStringLiteral("lint"),
			QStringLiteral("exit 1"), true);
		QTest::qWait(10);

		auto *text = panel.findChild<QPlainTextEdit *>(QStringLiteral("logText"));
		QVERIFY(text);
		QTextBlock block;
		for (QTextBlock candidate = text->document()->begin(); candidate.isValid();
			candidate = candidate.next()) {
			if (candidate.text().contains(QStringLiteral("rtl/top.sv:4:2"))) {
				block = candidate;
				break;
			}
		}
		QVERIFY(block.isValid());
		const int token = block.text().indexOf(QStringLiteral("rtl/top.sv"));
		QVERIFY(token >= 0);
		QTextCursor cursor(text->document());
		cursor.setPosition(block.position() + token + 2);
		const QRect rect = text->cursorRect(cursor);
		QSignalSpy spy(&panel, &LogPanel::locationActivated);
		QTest::mouseClick(text->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
		QCOMPARE(spy.count(), 1);
		const QList<QVariant> args = spy.first();
		QCOMPARE(args.at(0).toString(),
			QDir(dir.path()).filePath(QStringLiteral("rtl/top.sv")));
		QCOMPARE(args.at(1).toInt(), 3);
		QCOMPARE(args.at(2).toInt(), 1);
		log.clear();
	}

	void switchCarriesIssueCountAndEmits()
	{
		LogPanel panel;
		auto *switchButton = panel.findChild<QToolButton *>(
			QStringLiteral("dockTabIssues"));
		QVERIFY(switchButton);
		panel.setIssueCount(3);
		QVERIFY(switchButton->text().contains(QStringLiteral("3")));
		QSignalSpy spy(&panel, &LogPanel::issuesRequested);
		switchButton->click();
		QCOMPARE(spy.count(), 1);
	}
};

QTEST_MAIN(TestLogPanel)
#include "tst_log_panel.moc"
