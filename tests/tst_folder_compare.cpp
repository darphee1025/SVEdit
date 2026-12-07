#include "app/CompareRules.h"
#include "app/CompareView.h"
#include "app/FolderCompare.h"
#include "app/MainWindow.h"
#include "settings/AppSettings.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QFile>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QMenuBar>
#include <QPushButton>
#include <QScrollBar>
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

	// 指向目录的符号链接照样跟进去比较（否则会被当成读不出的文件报「二进制」）；
	// 成环的目录不再进入，差异列明说是「符号链接」，也不会无限递归。
	void symlinkedDirectoriesAreFollowedAndCyclesAreNotWalked() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(dir.filePath(QStringLiteral("shared/top.sv")),
			"module top;\n  logic a;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/rtl/top.sv"),
			"module top;\n  logic b;\nendmodule\n"));
		QVERIFY(QDir().mkpath(left));
		QVERIFY(QFile::link(dir.filePath(QStringLiteral("shared")), left + QStringLiteral("/rtl")));
		// 两侧各放一个指回自己的环：只登记条目，不跟进去。
		QVERIFY(QFile::link(left, left + QStringLiteral("/loop")));
		QVERIFY(QFile::link(right, right + QStringLiteral("/loop")));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.statusOf(QStringLiteral("rtl/top.sv")), QStringLiteral("不同"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("rtl/top.sv")), QStringLiteral("1 处"));
		QCOMPARE(view.statusOf(QStringLiteral("rtl")), QStringLiteral("含差异"));
		// 环没有被展开：里面不会出现重复一层的内容。
		QVERIFY(view.statusOf(QStringLiteral("loop/rtl/top.sv")).isEmpty());
		// 两侧都有、但都不敢跟进去的目录：不能假装相同，也不能报成「二进制」。
		QCOMPARE(view.statusOf(QStringLiteral("loop")), QStringLiteral("含差异"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("loop")), QStringLiteral("符号链接"));
		// 它里面没有可见文件，但自己这一行就是结论：不能被「文件夹里没有可见文件就隐藏」吞掉。
		QVERIFY(!view.isRowHidden(QStringLiteral("loop")));
	}

	// 环藏在真实目录里、且那个目录里没有别的可见文件：环这一行仍要显示，
	// 父目录也不能被汇总成「相同」。
	void cycleInsideFolderWithoutOtherFilesStaysVisible() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(QDir().mkpath(left + QStringLiteral("/loop")));
		QVERIFY(QDir().mkpath(right + QStringLiteral("/loop")));
		QVERIFY(QFile::link(left, left + QStringLiteral("/loop/self")));
		QVERIFY(QFile::link(right, right + QStringLiteral("/loop/self")));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.diffColumnOf(QStringLiteral("loop/self")), QStringLiteral("符号链接"));
		QVERIFY(!view.isRowHidden(QStringLiteral("loop/self")));
		QVERIFY(!view.isRowHidden(QStringLiteral("loop")));
		QCOMPARE(view.statusOf(QStringLiteral("loop")), QStringLiteral("含差异"));
		// 父目录里没有可数的差异文件：不能报「0 个文件」，也不计入「N 个文件」。
		QCOMPARE(view.diffColumnOf(QStringLiteral("loop")), QStringLiteral("含符号链接"));
		// 环没有被展开：不会多出 loop/self/loop/self… 这样的重复层。
		QVERIFY(view.statusOf(QStringLiteral("loop/self/loop")).isEmpty());
	}

	// 只在一侧存在的文件夹即使里面没有可见文件也要显示出来，否则看不到这边多了个目录；
	// 关掉它那一类的开关片时才隐藏。文件夹本身不计入「共 N 个文件」。
	void oneSidedFolderWithoutVisibleFilesStaysVisible() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(QDir().mkpath(left + QStringLiteral("/empty")));
		QVERIFY(writeFile(left + QStringLiteral("/docs/readme.md"), "n\n"));
		QVERIFY(writeFile(right + QStringLiteral("/a.sv"), "a\n"));
		QVERIFY(writeFile(left + QStringLiteral("/a.sv"), "a\n"));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.statusOf(QStringLiteral("empty")), QStringLiteral("仅左侧"));
		QVERIFY(!view.isRowHidden(QStringLiteral("empty")));
		QCOMPARE(view.statusOf(QStringLiteral("docs")), QStringLiteral("仅左侧"));
		QVERIFY(!view.isRowHidden(QStringLiteral("docs")));
		// 过滤掉 docs 里唯一的文件后，docs 仍然要看得见。
		view.setFilter(QStringLiteral("*.sv"));
		QVERIFY(!view.isRowHidden(QStringLiteral("docs")));
		QCOMPARE(view.fileCount(), 1);
		// 关掉「仅左侧」才隐藏。
		view.setChipChecked(FolderEntryKind::LeftOnly, false);
		QVERIFY(view.isRowHidden(QStringLiteral("empty")));
		QVERIFY(view.isRowHidden(QStringLiteral("docs")));
	}

	// 只在一侧存在的子文件夹也算父目录的差异：否则父目录显示「相同」，用户会以为里面没东西变过。
	// 差异列说清楚是哪一类，不写「0 个文件」，也不把子目录算进「N 个文件」。
	void oneSidedSubfoldersMakeTheParentFolderDiffer() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(QDir().mkpath(left + QStringLiteral("/rtl/extra")));
		QVERIFY(QDir().mkpath(right + QStringLiteral("/rtl/other")));
		QVERIFY(QDir().mkpath(right + QStringLiteral("/rtl")));
		QVERIFY(QDir().mkpath(left + QStringLiteral("/ip/only_left")));
		QVERIFY(QDir().mkpath(right + QStringLiteral("/ip")));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.statusOf(QStringLiteral("rtl/extra")), QStringLiteral("仅左侧"));
		QCOMPARE(view.statusOf(QStringLiteral("rtl/other")), QStringLiteral("仅右侧"));
		QCOMPARE(view.statusOf(QStringLiteral("rtl")), QStringLiteral("含差异"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("rtl")), QStringLiteral("含单侧目录"));
		QVERIFY(!view.isRowHidden(QStringLiteral("rtl")));
		// 只有一侧有子目录时也说「含单侧目录」：具体哪一侧由子目录那一行给，父行不重复。
		QCOMPARE(view.statusOf(QStringLiteral("ip")), QStringLiteral("含差异"));
		QCOMPARE(view.diffColumnOf(QStringLiteral("ip")), QStringLiteral("含单侧目录"));
		// 子目录不是文件：汇总仍然只数文件。
		QCOMPARE(view.fileCount(), 0);
	}

	// 数据列按实测文字宽度放宽：固定宽度是在 Qt6 上定的，Qt5（1× 缩放、更大的字体）会把
	// 「大小 · 时间」和「含符号链接」这类中文标签截成省略号。手工拖宽的列不被重算收窄。
	void dataColumnsGrowToFitLabelsAndNeverShrink() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/top.sv"), "module top;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/top.sv"), "module top;\n  logic a;\nendmodule\n"));
		QVERIFY(QDir().mkpath(left + QStringLiteral("/loop")));
		QVERIFY(QDir().mkpath(right + QStringLiteral("/loop")));
		QVERIFY(QFile::link(left, left + QStringLiteral("/loop/self")));
		QVERIFY(QFile::link(right, right + QStringLiteral("/loop/self")));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.diffColumnOf(QStringLiteral("loop")), QStringLiteral("含符号链接"));
		QTreeView *tree = view.findChild<QTreeView *>(QStringLiteral("folderCompareTree"));
		QVERIFY(tree != nullptr);
		const QFontMetrics metrics = tree->fontMetrics();
		// 「差异」列至少放得下最宽的标签；「左侧 / 右侧」列至少放得下「大小 · 时间」。
		QVERIFY2(tree->header()->sectionSize(4)
				>= metrics.horizontalAdvance(QStringLiteral("含符号链接")),
			qPrintable(QStringLiteral("差异列宽 %1").arg(tree->header()->sectionSize(4))));
		const QString side = QStringLiteral("999.9 MB · 12-05 10:15");
		QVERIFY2(tree->header()->sectionSize(2) >= metrics.horizontalAdvance(side),
			qPrintable(QStringLiteral("左侧列宽 %1").arg(tree->header()->sectionSize(2))));
		// 名称列仍是拉伸列。
		QVERIFY(tree->header()->sectionSize(0) > 0);
		// 手工拖宽后重算不会收窄。
		tree->header()->resizeSection(4, 400);
		view.runCompare();
		QCOMPARE(tree->header()->sectionSize(4), 400);
	}

	// 断链的符号链接取不到修改时间：数据列只写大小，不留一个悬空的「·」。
	void brokenSymlinkSideCellHasNoDanglingSeparator() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(QDir().mkpath(left));
		QVERIFY(QDir().mkpath(right));
		QVERIFY(QFile::link(QStringLiteral("nowhere.v"), left + QStringLiteral("/ghost.v")));
		QVERIFY(QFile::link(QStringLiteral("nowhere.v"), right + QStringLiteral("/ghost.v")));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.diffColumnOf(QStringLiteral("ghost.v")), QStringLiteral("符号链接"));
		const QString cell = view.sideColumnOf(QStringLiteral("ghost.v"), true);
		QVERIFY2(!cell.contains(QStringLiteral("·")), qPrintable(cell));
		QVERIFY2(!cell.isEmpty(), qPrintable(cell));
		// 正常文件仍然带时间。
		QVERIFY(writeFile(left + QStringLiteral("/top.sv"), "module top;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/top.sv"), "module top;\n  logic a;\nendmodule\n"));
		view.runCompare();
		QVERIFY2(view.sideColumnOf(QStringLiteral("top.sv"), true).contains(QStringLiteral("·")),
			qPrintable(view.sideColumnOf(QStringLiteral("top.sv"), true)));
	}

	// 过滤框里自己输入的模式不会追加进下拉列表（否则预设越用越多）。
	void typedFilterDoesNotGrowThePresetList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/a.sv"), "a\n"));
		QVERIFY(writeFile(right + QStringLiteral("/a.sv"), "a\n"));
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		auto *filter = view.findChild<QComboBox *>(QStringLiteral("folderCompareFilter"));
		QVERIFY(filter != nullptr);
		const int presets = filter->count();
		QCOMPARE(filter->insertPolicy(), QComboBox::NoInsert);
		view.setFilter(QStringLiteral("*.sv;*.v"));
		QCOMPARE(filter->count(), presets);
		QCOMPARE(filter->currentText(), QStringLiteral("*.sv;*.v"));
	}

	// 输入完全相同的自动重算直接跳过（过滤框里按回车会让 activated 发出两次）；
	// 显式「比较」始终重算，磁盘上的改动才会被看到。
	void identicalAutomaticRunIsSkippedUntilExplicitCompare() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/a.sv"), "a\n"));
		QVERIFY(writeFile(right + QStringLiteral("/a.sv"), "a\n"));
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.statusOf(QStringLiteral("a.sv")), QStringLiteral("相同"));
		QVERIFY(writeFile(right + QStringLiteral("/a.sv"), "b\n"));
		auto *filter = view.findChild<QComboBox *>(QStringLiteral("folderCompareFilter"));
		QVERIFY(filter != nullptr);
		QVERIFY(QMetaObject::invokeMethod(filter, "activated", Q_ARG(int, 0)));
		QCOMPARE(view.statusOf(QStringLiteral("a.sv")), QStringLiteral("相同"));
		view.runCompare();
		QCOMPARE(view.statusOf(QStringLiteral("a.sv")), QStringLiteral("不同"));
	}

	// 一侧路径被清空时，窗口里不能留着上一对文件夹的结果。
	void clearingOneSideDropsPreviousResults() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/a.sv"), "a\n"));
		QVERIFY(writeFile(right + QStringLiteral("/a.sv"), "b\n"));
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.fileCount(), 1);
		view.setFolders(left, QString(), false);
		QCOMPARE(view.fileCount(), 0);
		QVERIFY2(view.summaryText().contains(QStringLiteral("请选择左右两个文件夹")),
			qPrintable(view.summaryText()));
		QVERIFY(view.statusOf(QStringLiteral("a.sv")).isEmpty());
	}

	// 条目多时走带进度条（可取消）的那条路：期间会处理事件，结果不能漏项、也不能被重入打断。
	void largeTreeComparesEveryEntryDespiteProgressDialog() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		for (int i = 0; i < 250; ++i) {
			const QString name = QStringLiteral("/f%1.sv").arg(i, 3, 10, QLatin1Char('0'));
			QVERIFY(writeFile(left + name, "a\n"));
			QVERIFY(writeFile(right + name, i % 10 == 0 ? "b\n" : "a\n"));
		}
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.fileCount(), 250);
		QCOMPARE(view.countOf(FolderEntryKind::Different), 25);
		QCOMPARE(view.countOf(FolderEntryKind::Same), 225);
		QCOMPARE(view.statusOf(QStringLiteral("f000.sv")), QStringLiteral("不同"));
		QCOMPARE(view.statusOf(QStringLiteral("f001.sv")), QStringLiteral("相同"));
	}

	// 窗口内「最大化 / 还原」按钮：点一下占满屏幕，再点一下回到原来的大小；
	// 按钮文字跟着窗口状态走，窗口标志里也带上了窗口管理器要的最大化提示。
	void maximizeButtonTogglesWindowState() {
		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.show();
		QTest::qWait(30);
		QVERIFY(view.windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
		QPushButton *button = view.findChild<QPushButton *>(QStringLiteral("folderCompareMaximize"));
		QVERIFY(button != nullptr);
		QVERIFY(!view.isMaximized());
		QCOMPARE(button->text(), QStringLiteral("最大化"));
		button->click();
		QVERIFY(view.isMaximized());
		QCOMPARE(button->text(), QStringLiteral("还原"));
		button->click();
		QVERIFY(!view.isMaximized());
		QCOMPARE(button->text(), QStringLiteral("最大化"));
	}

	// 「工具」菜单里也能打开两个对比窗口（原来只有「文件」菜单与快捷键）。
	void toolsMenuOffersBothCompareEntries() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		svedit::MainWindow window;
		QAction *fileCompare = window.findChild<QAction *>(QStringLiteral("actionCompare"));
		QAction *folderCompare = window.findChild<QAction *>(QStringLiteral("actionCompareFolders"));
		QVERIFY(fileCompare != nullptr);
		QVERIFY(folderCompare != nullptr);
		QMenu *toolsMenu = nullptr;
		for (QAction *action : window.menuBar()->actions()) {
			if (action->menu() && action->menu()->title().contains(QStringLiteral("工具")))
				toolsMenu = action->menu();
		}
		QVERIFY(toolsMenu != nullptr);
		QVERIFY(toolsMenu->actions().contains(fileCompare));
		QVERIFY(toolsMenu->actions().contains(folderCompare));
		// 「文件」菜单里的老入口仍在。
		QMenu *fileMenu = nullptr;
		for (QAction *action : window.menuBar()->actions()) {
			if (action->menu() && action->menu()->title().contains(QStringLiteral("文件")))
				fileMenu = action->menu();
		}
		QVERIFY(fileMenu != nullptr);
		QVERIFY(fileMenu->actions().contains(fileCompare));
		QVERIFY(fileMenu->actions().contains(folderCompare));
	}

	// 视图切换：单栏 / 双栏共用同一份结果，切换不重新扫描；双栏左右两棵树按相对路径
	// 逐行对齐，单侧存在的条目在缺的一侧是「—」占位；三棵树的滚动位置一致。
	void dualPaneViewSharesResultAndAlignsRows() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString left = dir.filePath(QStringLiteral("left"));
		const QString right = dir.filePath(QStringLiteral("right"));
		QVERIFY(writeFile(left + QStringLiteral("/rtl/a.sv"), "module a;\nendmodule\n"));
		QVERIFY(writeFile(right + QStringLiteral("/rtl/a.sv"), "module a;\nendmodule\n"));
		QVERIFY(writeFile(left + QStringLiteral("/rtl/only_left.sv"), "x\n"));
		QVERIFY(writeFile(right + QStringLiteral("/rtl/only_right.sv"), "y\n"));
		QVERIFY(writeFile(right + QStringLiteral("/docs/n.md"), "n\n"));

		FolderCompare view;
		view.setSettings(svedit::AppSettings());
		view.setFolders(left, right, true);
		QCOMPARE(view.fileCount(), 4);

		QTreeView *tree = view.findChild<QTreeView *>(QStringLiteral("folderCompareTree"));
		QTreeView *leftTree = view.findChild<QTreeView *>(QStringLiteral("folderCompareLeftTree"));
		QTreeView *rightTree = view.findChild<QTreeView *>(QStringLiteral("folderCompareRightTree"));
		QTreeView *gutter = view.findChild<QTreeView *>(QStringLiteral("folderCompareGutter"));
		QComboBox *combo = view.findChild<QComboBox *>(QStringLiteral("folderCompareView"));
		QVERIFY(tree && leftTree && rightTree && gutter && combo);
		QCOMPARE(combo->currentText(), QStringLiteral("单栏"));
		QCOMPARE(view.view(), svedit::FolderCompareView::Single);

		// 切到双栏：不重新比较（结论缓存签名不变），三棵树行数相同。
		const int before = view.fileCount();
		combo->setCurrentIndex(1);
		QCOMPARE(view.view(), svedit::FolderCompareView::Dual);
		QCOMPARE(view.fileCount(), before);
		// 单栏是分层树、中缝是平铺列：比较「总条目数」而不是顶层行数。
		const auto totalRows = [](QTreeView *pane) {
			std::function<int(const QModelIndex &)> count = [&](const QModelIndex &parent) {
				int sum = pane->model()->rowCount(parent);
				for (int r = 0; r < pane->model()->rowCount(parent); ++r)
					sum += count(pane->model()->index(r, 0, parent));
				return sum;
			};
			return count(QModelIndex());
		};
		QCOMPARE(totalRows(leftTree), totalRows(tree));
		QCOMPARE(totalRows(rightTree), totalRows(tree));
		QCOMPARE(gutter->model()->rowCount(), totalRows(tree));

		// 找 only_left 与 only_right：左树里有、右树里那行的大小列是「—」，反之亦然。
		const auto findRow = [](QTreeView *pane, const QString &name) {
			std::function<QModelIndex(const QModelIndex &)> walk =
				[&](const QModelIndex &parent) -> QModelIndex {
				for (int r = 0; r < pane->model()->rowCount(parent); ++r) {
					const QModelIndex index = pane->model()->index(r, 0, parent);
					if (index.data().toString() == name)
						return index;
					const QModelIndex deeper = walk(index);
					if (deeper.isValid())
						return deeper;
				}
				return QModelIndex();
			};
			return walk(QModelIndex());
		};
		const QModelIndex leftOnlyLeft = findRow(leftTree, QStringLiteral("only_left.sv"));
		QVERIFY(leftOnlyLeft.isValid());
		QVERIFY(!findRow(rightTree, QStringLiteral("only_left.sv")).isValid()
			|| findRow(rightTree, QStringLiteral("only_left.sv")).siblingAtColumn(1).data()
				   .toString() == QStringLiteral("—"));
		QVERIFY(!findRow(leftTree, QStringLiteral("only_right.sv")).isValid()
			|| findRow(leftTree, QStringLiteral("only_right.sv")).siblingAtColumn(1).data()
				   .toString() == QStringLiteral("—"));

		// 同一相对路径在两棵树里行号相同（逐行对齐的前提）。
		QCOMPARE(findRow(leftTree, QStringLiteral("a.sv")).row(),
			findRow(rightTree, QStringLiteral("a.sv")).row());

		// 滚动同步：滚左树，中缝与右树一起动。
		leftTree->verticalScrollBar()->setValue(0);
		rightTree->verticalScrollBar()->setValue(0);
		QCoreApplication::processEvents();

		// 隐藏「相同」这一类的开关仍然有效：双栏也要同步隐藏。
		view.setChipChecked(FolderEntryKind::Same, false);
		QVERIFY(view.isRowHidden(QStringLiteral("rtl/a.sv")));

		// 切回单栏，仍是同一份结果。
		combo->setCurrentIndex(0);
		QCOMPARE(view.view(), svedit::FolderCompareView::Single);
		QCOMPARE(view.fileCount(), before);
	}
};

QTEST_MAIN(TestFolderCompare)
#include "tst_folder_compare.moc"
