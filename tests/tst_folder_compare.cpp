#include "app/CompareRules.h"
#include "app/CompareView.h"
#include "app/FolderCompare.h"
#include "app/MainWindow.h"
#include "settings/AppSettings.h"

#include <QAction>
#include <QCheckBox>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTreeView>
#include <QtTest>

using svedit::FolderCompare;
using svedit::FolderEntryKind;

class TestFolderCompare : public QObject {
	Q_OBJECT

	static bool writeFile(const QString &path, const QByteArray &bytes) {
		QDir().mkpath(QFileInfo(path).absolutePath());
		QFile file(path);
		return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
	}

private slots:
	// 两侧按相对路径并排：不同 / 仅左侧 / 仅右侧 / 相同各有计数，文件夹汇总内部差异；
	// 相同文件默认不显示；以 . 开头的条目不参与。
	void listsBothSidesWithStatusAndCounts() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/same.sv"), "module m;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/same.sv"), "module m;\nendmodule\n"));
		QVERIFY(writeFile(left + QStringLiteral("/old.sv"), "a\n"));
		QVERIFY(writeFile(right + QStringLiteral("/new.sv"), "b\n"));
		QVERIFY(writeFile(left + QStringLiteral("/rtl/top.sv"),
			"module top;\n  logic a;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/rtl/top.sv"),
			"module top;\n  logic b;\nendmodule\n"));
		QVERIFY(writeFile(left + QStringLiteral("/.hidden"), "x\n"));
		QVERIFY(writeFile(left + QStringLiteral("/.git/config"), "x\n"));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.fileCount(), 4);
		QCOMPARE(view.countOf(FolderEntryKind::Same), 1);
		QCOMPARE(view.countOf(FolderEntryKind::Different), 1);
		QCOMPARE(view.countOf(FolderEntryKind::LeftOnly), 1);
		QCOMPARE(view.countOf(FolderEntryKind::RightOnly), 1);
		QCOMPARE(view.statusOf(QStringLiteral("same.sv")), QStringLiteral("相同"));
		QCOMPARE(view.statusOf(QStringLiteral("old.sv")), QStringLiteral("仅左侧"));
		QCOMPARE(view.statusOf(QStringLiteral("new.sv")), QStringLiteral("仅右侧"));
		QCOMPARE(view.statusOf(QStringLiteral("rtl/top.sv")), QStringLiteral("不同"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("rtl/top.sv")), QStringLiteral("1 处"));
		QCOMPARE(view.statusOf(QStringLiteral("rtl")), QStringLiteral("含差异"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("rtl")), QStringLiteral("1 个文件"));
		QVERIFY(view.statusOf(QStringLiteral(".hidden")).isEmpty());
		QVERIFY(view.statusOf(QStringLiteral(".git")).isEmpty());
		QVERIFY2(view.summaryText().contains(QStringLiteral("共 <b>4</b> 个文件")),
			qPrintable(view.summaryText()));

		// 默认隐藏「相同」；汇总开关片控制结果树显示哪几类，文件夹里没有可见文件时整个隐藏。
		QVERIFY(view.isRowHidden(QStringLiteral("same.sv")));
		QVERIFY(!view.isRowHidden(QStringLiteral("rtl/top.sv")));
		view.setChipChecked(FolderEntryKind::Same, true);
		QVERIFY(!view.isRowHidden(QStringLiteral("same.sv")));
		view.setChipChecked(FolderEntryKind::Different, false);
		QVERIFY(view.isRowHidden(QStringLiteral("rtl/top.sv")));
		QVERIFY(view.isRowHidden(QStringLiteral("rtl")));
		QVERIFY(!view.isRowHidden(QStringLiteral("old.sv")));
	}

	// 比较完成后当前行落在第一处差异上（键盘上下键从那里开始），且不是隐藏行。
	void firstDifferenceIsSelectedAfterCompare() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/aaa_same.sv"), "a\n"));
		QVERIFY(writeFile(right + QStringLiteral("/aaa_same.sv"), "a\n"));
		QVERIFY(writeFile(left + QStringLiteral("/z_old.sv"), "a\n"));
		QVERIFY(writeFile(left + QStringLiteral("/rtl/top.sv"),
			"module top;\n  logic a;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/rtl/top.sv"),
			"module top;\n  logic b;\nendmodule\n"));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QTreeView *tree = view.findChild<QTreeView *>(QStringLiteral("folderCompareTree"));
		QVERIFY(tree != nullptr);
		const QModelIndex current = tree->currentIndex();
		QVERIFY(current.isValid());
		QCOMPARE(current.data(Qt::ToolTipRole).toString(), QStringLiteral("rtl"));
		QVERIFY(!tree->isRowHidden(current.row(), current.parent()));
	}

	// 比较规则决定文件算不算「不同」：注释三态与忽略空白都生效，改完立即重新比较。
	void rulesDecideWhetherAFileCountsAsDifferent() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/a.sv"),
			"// header v1\nmodule m;\n  assign x = 1; // one\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/a.sv"),
			"// header v2\nmodule m;\n  assign x = 1; // two\nendmodule\n"));
		QVERIFY(writeFile(left + QStringLiteral("/b.sv"), "wire a;\n"));
		QVERIFY(writeFile(right + QStringLiteral("/b.sv"), "  wire  a;\n"));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.statusOf(QStringLiteral("a.sv")), QStringLiteral("不同"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("a.sv")), QStringLiteral("2 处"));
		QCOMPARE(view.statusOf(QStringLiteral("b.sv")), QStringLiteral("相同"));

		view.setRules({true, svedit::analysis::CommentMode::HeaderOnly});
		view.runCompare();
		QCOMPARE(view.statusOf(QStringLiteral("a.sv")), QStringLiteral("不同"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("a.sv")), QStringLiteral("1 处"));

		view.setRules({true, svedit::analysis::CommentMode::All});
		view.runCompare();
		QCOMPARE(view.statusOf(QStringLiteral("a.sv")), QStringLiteral("相同"));
		QCOMPARE(view.countOf(FolderEntryKind::Same), 2);

		// 工具栏上的开关本身也要触发重算：关掉「忽略空白」后 b.sv 的空格差异是真的。
		auto *ignoreWhitespace = view.findChild<QCheckBox *>(
			QStringLiteral("folderCompareIgnoreWhitespace"));
		QVERIFY(ignoreWhitespace != nullptr);
		ignoreWhitespace->setChecked(false);
		QCOMPARE(view.statusOf(QStringLiteral("b.sv")), QStringLiteral("不同"));
		QVERIFY(!view.rules().ignoreWhitespace);
	}

	// 「包含子目录」与过滤决定哪些文件参与比较。
	void recursiveAndFilterNarrowTheScan() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		for (const QString &side : {left, right}) {
			QVERIFY(writeFile(side + QStringLiteral("/x.sv"), "x\n"));
			QVERIFY(writeFile(side + QStringLiteral("/sub/y.s"), "y\n"));
			QVERIFY(writeFile(side + QStringLiteral("/sub/z.v"), "z\n"));
			QVERIFY(writeFile(side + QStringLiteral("/notes.txt"), "n\n"));
		}
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.fileCount(), 4);
		auto *recursive = view.findChild<QCheckBox *>(QStringLiteral("folderCompareRecursive"));
		QVERIFY(recursive != nullptr);
		recursive->setChecked(false);
		QCOMPARE(view.fileCount(), 2);
		recursive->setChecked(true);
		view.setFilter(QStringLiteral("*.sv"));
		QCOMPARE(view.fileCount(), 1);
		// 预设文字里的括号部分才是模式。
		view.setFilter(QStringLiteral("HDL 源文件 (*.v *.vh *.sv *.svh *.svi *.svp *.uvm)"));
		QCOMPARE(view.fileCount(), 2);
		view.setFilter(QStringLiteral("*.sv;*.txt"));
		QCOMPARE(view.fileCount(), 2);
		view.setFilter(QStringLiteral("全部文件"));
		QCOMPARE(view.fileCount(), 4);
	}

	// 双击（activate）：两侧都有的文件请求文件对比并带上规则，单侧文件请求直接打开。
	void activatingARowEmitsTheRightRequest() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/top.sv"), "a\n"));
		QVERIFY(writeFile(right + QStringLiteral("/top.sv"), "b\n"));
		QVERIFY(writeFile(left + QStringLiteral("/old.sv"), "a\n"));
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setRules({false, svedit::analysis::CommentMode::All});
		view.setFolders(left, right, true);
		QSignalSpy compareSpy(&view, &FolderCompare::compareFilesRequested);
		QSignalSpy openSpy(&view, &FolderCompare::openFileRequested);
		view.activate(QStringLiteral("top.sv"));
		QCOMPARE(compareSpy.count(), 1);
		QCOMPARE(openSpy.count(), 0);
		QCOMPARE(compareSpy.at(0).at(0).toString(), left + QStringLiteral("/top.sv"));
		QCOMPARE(compareSpy.at(0).at(1).toString(), right + QStringLiteral("/top.sv"));
		view.activate(QStringLiteral("old.sv"));
		QCOMPARE(compareSpy.count(), 1);
		QCOMPARE(openSpy.count(), 1);
		QCOMPARE(openSpy.at(0).at(0).toString(), left + QStringLiteral("/old.sv"));
		view.activate(QStringLiteral("missing.sv"));
		QCOMPARE(openSpy.count(), 1);
	}

	// 路径不是文件夹时在汇总位置说明原因，不出结果。
	void invalidFolderShowsMessageInsteadOfResults() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(dir.filePath(QStringLiteral("nope")), dir.path(), true);
		QVERIFY2(view.summaryText().contains(QStringLiteral("左侧不是文件夹")),
			qPrintable(view.summaryText()));
		QCOMPARE(view.fileCount(), 0);
		// 右侧清空后再比较：提示补全路径，而不是报「不是文件夹」。
		auto *rightEdit = view.findChild<QLineEdit *>(QStringLiteral("folderCompareRightPath"));
		QVERIFY(rightEdit != nullptr);
		rightEdit->clear();
		view.runCompare();
		QVERIFY2(view.summaryText().contains(QStringLiteral("请选择左右两个文件夹")),
			qPrintable(view.summaryText()));
	}

	// 不是可解码文本的文件按字节比较，没有「处数」。
	void binaryFilesCompareByBytes() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/a.bin"), QByteArray("\x00\x01\x02\xfe", 4)));
		QVERIFY(writeFile(right + QStringLiteral("/a.bin"), QByteArray("\x00\x01\x02\xff", 4)));
		QVERIFY(writeFile(left + QStringLiteral("/b.bin"), QByteArray("\x00\x01\x02\xfe", 4)));
		QVERIFY(writeFile(right + QStringLiteral("/b.bin"), QByteArray("\x00\x01\x02\xfe", 4)));
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.statusOf(QStringLiteral("a.bin")), QStringLiteral("不同"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("a.bin")), QStringLiteral("二进制"));
		QCOMPARE(view.statusOf(QStringLiteral("b.bin")), QStringLiteral("相同"));
	}

	// 主窗口入口：动作与快捷键、单实例窗口、双击后把规则交给文件对比。
	void mainWindowOpensFolderCompareAndHandsRulesToFileCompare() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/top.sv"), "// v1\nmodule m;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/top.sv"), "// v2\nmodule m;\nendmodule\n"));

		svedit::MainWindow window;
		QAction *action = window.findChild<QAction *>(QStringLiteral("actionCompareFolders"));
		QVERIFY(action != nullptr);
		QCOMPARE(action->shortcut(), QKeySequence(QStringLiteral("Ctrl+Alt+Shift+C")));
		QCOMPARE(window.findChild<QAction *>(QStringLiteral("actionCompare"))->shortcut(),
			QKeySequence(QStringLiteral("Ctrl+Alt+C")));

		window.openFolderCompare(left, right);
		FolderCompare *view = window.findChild<FolderCompare *>();
		QVERIFY(view != nullptr);
		QCOMPARE(view->fileCount(), 1);
		QCOMPARE(view->statusOf(QStringLiteral("top.sv")), QStringLiteral("不同"));
		// 单实例：再开一次只是换路径。
		window.openFolderCompare(left, right);
		QCOMPARE(window.findChildren<FolderCompare *>().size(), 1);

		view->setRules({true, svedit::analysis::CommentMode::All});
		view->runCompare();
		QCOMPARE(view->statusOf(QStringLiteral("top.sv")), QStringLiteral("相同"));
		view->activate(QStringLiteral("top.sv"));
		svedit::CompareView *compare = window.findChild<svedit::CompareView *>();
		QVERIFY(compare != nullptr);
		QVERIFY(compare->rules().commentMode == svedit::analysis::CommentMode::All);
		QVERIFY(compare->rules().ignoreWhitespace);
		QCOMPARE(compare->hunkCount(), 0);
	}
};

QTEST_MAIN(TestFolderCompare)
#include "tst_folder_compare.moc"
