#include "app/CompareView.h"
#include "editor/EditorView.h"

#include <QComboBox>
#include <QColor>
#include <QFile>
#include <QFontMetrics>
#include <QImage>
#include <QLabel>
#include <QSplitter>
#include <QSplitterHandle>
#include <QToolButton>
#include <QTemporaryDir>
#include <QDir>
#include <QtTest>

#include <QAction>
#include <QActionGroup>
#include <QCheckBox>
#include <QMenu>
#include <QPushButton>
#include <Scintilla.h>

using svedit::CompareView;
using svedit::EditorView;

class TestCompareView : public QObject {
	Q_OBJECT

private slots:
	void setContentsComparesServerAndWorkspaceTexts() {
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("服务器最新版 · top.sv"),
			QStringLiteral("module top;\n  logic old;\nendmodule\n"),
			QStringLiteral("工作区 · top.sv"),
			QStringLiteral("module top;\n  logic new;\nendmodule\n"),
			QStringLiteral("/tmp/top.sv"));
		view.show();
		QTest::qWait(30);
		QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		QVERIFY(view.windowTitle().contains(QStringLiteral("服务器最新版")));
		bool sawOld = false;
		bool sawNew = false;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("logic old")))
				sawOld = true;
			if (editor->documentText().contains(QStringLiteral("logic new")))
				sawNew = true;
			QCOMPARE(editor->send(SCI_GETREADONLY), 1);
		}
		QVERIFY(sawOld && sawNew);
	}

	void diffCountNavigationAndConnectorGutter() {
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"), QStringLiteral("a\nold1\nb\nold2\nc\n"),
			QStringLiteral("right"), QStringLiteral("a\nnew1\nb\nnew2\nc\n"),
			QStringLiteral("/tmp/demo.sv"));
		view.show();
		QTest::qWait(30);
		QLabel *count = view.findChild<QLabel *>(QStringLiteral("compareDiffCount"));
		QVERIFY(count != nullptr);
		QVERIFY2(count->text().contains(QStringLiteral("2")), qPrintable(count->text()));
		// 计数标签按最长形态预留宽度：窄窗口下整条工具栏顶宽窗口，而不是把「不同」裁掉。
		const QFontMetrics metrics = count->fontMetrics();
		const int reserved = count->minimumWidth();
		QVERIFY2(reserved >= metrics.horizontalAdvance(QStringLiteral("共 888 处不同 · 888/888")),
			qPrintable(QStringLiteral("预留宽度 %1").arg(reserved)));
		QVERIFY2(count->width() >= metrics.horizontalAdvance(count->text()),
			qPrintable(QStringLiteral("标签宽 %1，文字宽 %2")
				.arg(count->width()).arg(metrics.horizontalAdvance(count->text()))));
		QToolButton *prev = view.findChild<QToolButton *>(QStringLiteral("comparePrevDiff"));
		QToolButton *next = view.findChild<QToolButton *>(QStringLiteral("compareNextDiff"));
		QVERIFY(prev && next);
		QVERIFY(prev->isEnabled());
		QVERIFY(next->isEnabled());
		next->click();
		QVERIFY2(count->text().contains(QStringLiteral("1/2")), qPrintable(count->text()));
		// 带上「第几处」后文字变长，但预留宽度不变，窗口不会在翻页时跳一下。
		QCOMPARE(count->minimumWidth(), reserved);
		QVERIFY2(count->width() >= metrics.horizontalAdvance(count->text()),
			qPrintable(QStringLiteral("标签宽 %1，文字宽 %2")
				.arg(count->width()).arg(metrics.horizontalAdvance(count->text()))));
		prev->click();
		QVERIFY2(count->text().contains(QStringLiteral("2/2")), qPrintable(count->text()));
		QSplitter *splitter = view.findChild<QSplitter *>(QStringLiteral("compareSplitter"));
		QVERIFY(splitter != nullptr);
		QVERIFY2(splitter->handleWidth() >= 20, "对比窗口需要可见的连接带");
		QSplitterHandle *handle = splitter->handle(1);
		QVERIFY(handle != nullptr);
		QVERIFY(handle->height() > 20);
		// 抓取手柄自身确认连接线真的画出来了，而不是仅有一个空白宽缝。
		const QImage gutter = handle->grab().toImage();
		QVERIFY(!gutter.isNull());
		const QColor background = gutter.pixelColor(gutter.width() - 2, 2);
		bool paintedConnector = false;
		for (int y = 2; y < gutter.height() - 2 && !paintedConnector; ++y) {
			for (int x = 2; x < gutter.width() - 2; ++x) {
				if (gutter.pixelColor(x, y) != background) {
					paintedConnector = true;
					break;
				}
			}
		}
		QVERIFY2(paintedConnector, "对比连接带应绘制差异连线");
	}

	void loadsBothSidesMarksDiffAndSyncsScroll() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString leftPath = QDir(dir.path()).filePath(QStringLiteral("left.sv"));
		const QString rightPath = QDir(dir.path()).filePath(QStringLiteral("right.sv"));
		QString leftText = QStringLiteral("module demo;\n  logic a;\n");
		QString rightText = QStringLiteral("module demo;\n  logic b;\n");
		for (int i = 0; i < 40; ++i) {
			leftText += QStringLiteral("  // left %1\n").arg(i);
			rightText += QStringLiteral("  // right %1\n").arg(i);
		}
		leftText += QStringLiteral("endmodule\n");
		rightText += QStringLiteral("endmodule\n");
		{
			QFile file(leftPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(leftText.toUtf8());
		}
		{
			QFile file(rightPath);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(rightText.toUtf8());
		}

		CompareView view;
		view.setSettings(svedit::AppSettings());
		QVERIFY(view.setFiles(leftPath, rightPath));
		view.show();
		QTest::qWait(50);

		QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		EditorView *left = nullptr;
		EditorView *right = nullptr;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("logic a")))
				left = editor;
			else if (editor->documentText().contains(QStringLiteral("logic b")))
				right = editor;
		}
		QVERIFY(left && right);
		QCOMPARE(left->send(SCI_GETREADONLY), 1);
		QCOMPARE(right->send(SCI_GETREADONLY), 1);
		QVERIFY((left->send(SCI_MARKERGET, 1) & (1 << 20)) != 0);
		QVERIFY((right->send(SCI_MARKERGET, 1) & (1 << 21)) != 0);

		left->send(SCI_SETFIRSTVISIBLELINE, 12);
		QMetaObject::invokeMethod(left, "verticalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(right->send(SCI_GETFIRSTVISIBLELINE)), 12);

		auto *combo = view.findChild<QComboBox *>();
		QVERIFY(combo);
		combo->setCurrentIndex(1);
		auto *splitter = view.findChild<QSplitter *>();
		QVERIFY(splitter);
		QCOMPARE(splitter->orientation(), Qt::Vertical);
	}

	// 同步滚动按差异块对齐：头部插入 40 行后，未变更区域仍然左右同屏。
	void syncScrollAlignsThroughInsertedLines() {
		QString leftText;
		QString rightText;
		for (int i = 0; i < 40; ++i)
			leftText += QStringLiteral("  // added %1\n").arg(i);
		for (int i = 0; i < 60; ++i) {
			leftText += QStringLiteral("  // same %1\n").arg(i);
			rightText += QStringLiteral("  // same %1\n").arg(i);
		}
		leftText += QStringLiteral("endmodule\n");
		rightText += QStringLiteral("endmodule\n");
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"), leftText,
			QStringLiteral("right"), rightText, QStringLiteral("/tmp/align.sv"));
		view.show();
		QTest::qWait(50);
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		EditorView *left = nullptr;
		EditorView *right = nullptr;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("added")))
				left = editor;
			else
				right = editor;
		}
		QVERIFY(left && right);
		// 左侧第 50 行对应右侧第 10 行（40 行纯插入的累计偏移）。
		left->send(SCI_SETFIRSTVISIBLELINE, 50);
		QMetaObject::invokeMethod(left, "verticalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(right->send(SCI_GETFIRSTVISIBLELINE)), 10);
		right->send(SCI_SETFIRSTVISIBLELINE, 15);
		QMetaObject::invokeMethod(right, "verticalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(left->send(SCI_GETFIRSTVISIBLELINE)), 55);
		// hunk 内部（纯插入）：目标侧没有对应行，落在 hunk 起点。
		left->send(SCI_SETFIRSTVISIBLELINE, 20);
		QMetaObject::invokeMethod(left, "verticalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(right->send(SCI_GETFIRSTVISIBLELINE)), 0);
	}

	// 不等长替换块：hunk 内按相对位置比例落点，hunk 之后按累计偏移平移。
	void syncScrollMapsInsideUnequalReplacementHunk() {
		QString leftText;
		QString rightText;
		for (int i = 0; i < 60; ++i) {
			leftText += QStringLiteral("  // same %1\n").arg(i);
			rightText += QStringLiteral("  // same %1\n").arg(i);
		}
		for (int i = 0; i < 5; ++i)
			leftText += QStringLiteral("  // left old %1\n").arg(i);
		for (int i = 0; i < 3; ++i)
			rightText += QStringLiteral("  // right new %1\n").arg(i);
		for (int i = 0; i < 100; ++i) {
			leftText += QStringLiteral("  // tail %1\n").arg(i);
			rightText += QStringLiteral("  // tail %1\n").arg(i);
		}
		leftText += QStringLiteral("endmodule\n");
		rightText += QStringLiteral("endmodule\n");
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"), leftText,
			QStringLiteral("right"), rightText, QStringLiteral("/tmp/unequal.sv"));
		view.show();
		QTest::qWait(50);
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		EditorView *left = nullptr;
		EditorView *right = nullptr;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("left old")))
				left = editor;
			else
				right = editor;
		}
		QVERIFY(left && right);
		// hunk：左 60..64（5 行）↔ 右 60..62（3 行）。
		// 左 62（偏移 2）→ 右 60 + 2*3/5 = 61。
		left->send(SCI_SETFIRSTVISIBLELINE, 62);
		QMetaObject::invokeMethod(left, "verticalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(right->send(SCI_GETFIRSTVISIBLELINE)), 61);
		// hunk 之后累计偏移 -2：左 66 → 右 64，反向 64 → 66。
		left->send(SCI_SETFIRSTVISIBLELINE, 66);
		QMetaObject::invokeMethod(left, "verticalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(right->send(SCI_GETFIRSTVISIBLELINE)), 64);
		right->send(SCI_SETFIRSTVISIBLELINE, 64);
		QMetaObject::invokeMethod(right, "verticalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(left->send(SCI_GETFIRSTVISIBLELINE)), 66);
	}

	// 对比视图折叠栏收成 0：显示行必须等于文档行，差异映射才成立。
	void foldMarginHiddenSoDisplayLinesStayAligned() {
		CompareView view;
		view.setContents(QStringLiteral("left"), QStringLiteral("a\nb\n"),
			QStringLiteral("right"), QStringLiteral("a\nc\n"),
			QStringLiteral("/tmp/fold.sv"));
		view.show();
		QTest::qWait(30);
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		for (EditorView *editor : editors)
			QCOMPARE(static_cast<int>(editor->send(SCI_GETMARGINWIDTHN, 3)), 0);
	}

	// 横向同步：长行时两侧保持同一水平偏移；关闭后互不影响，重新开启立即对齐。
	void horizontalScrollSyncsAndRespectsToggle() {
		const QString longLine = QString(400, QLatin1Char('x'));
		QString leftText;
		QString rightText;
		for (int i = 0; i < 40; ++i) {
			leftText += QStringLiteral("%1 // l%2\n").arg(longLine).arg(i);
			rightText += QStringLiteral("%1 // r%2\n").arg(longLine).arg(i);
		}
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"), leftText,
			QStringLiteral("right"), rightText, QStringLiteral("/tmp/hscroll.sv"));
		view.show();
		QTest::qWait(50);
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		EditorView *left = nullptr;
		EditorView *right = nullptr;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("// l0")))
				left = editor;
			else
				right = editor;
		}
		QVERIFY(left && right);
		left->send(SCI_SETXOFFSET, 40);
		QMetaObject::invokeMethod(left, "horizontalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(right->send(SCI_GETXOFFSET)), 40);
		right->send(SCI_SETXOFFSET, 25);
		QMetaObject::invokeMethod(right, "horizontalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(left->send(SCI_GETXOFFSET)), 25);
		auto *syncHorizontal = view.findChild<QCheckBox *>(
			QStringLiteral("compareSyncHorizontal"));
		QVERIFY(syncHorizontal);
		QVERIFY2(syncHorizontal->isChecked(), "横向同步默认开启");
		syncHorizontal->setChecked(false);
		left->send(SCI_SETXOFFSET, 60);
		QMetaObject::invokeMethod(left, "horizontalScrolled", Qt::DirectConnection, Q_ARG(int, 0));
		QCOMPARE(static_cast<int>(right->send(SCI_GETXOFFSET)), 25);
		syncHorizontal->setChecked(true);
		QCOMPARE(static_cast<int>(right->send(SCI_GETXOFFSET)), 60);
	}

	void bdeLineMarkersCoverEveryChangedLine() {
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"),
			QStringLiteral("module top;\n  logic bus;\n  logic sel;\n  assign x = 8'hA5;\n"
				"  assign y = sel ? 2'b01 : 2'b10;\n  // same\n  assign z = 1'b0;\nendmodule\n"),
			QStringLiteral("right"),
			QStringLiteral("module top;\n  logic bus;\n  wire sel;\n  assign x = 8'h5A;\n"
				"  assign y = sel ? 2'b10 : 2'b01;\n  // same\n  assign z = 1'b1;\nendmodule\n"),
			QStringLiteral("/tmp/demo.sv"));
		view.show();
		QTest::qWait(40);
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		EditorView *left = nullptr;
		EditorView *right = nullptr;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("A5")))
				left = editor;
			else if (editor->documentText().contains(QStringLiteral("5A")))
				right = editor;
		}
		QVERIFY(left && right);
		for (int line : {2, 3, 4, 6}) {
			QVERIFY2((left->send(SCI_MARKERGET, line) & (1 << 20)) != 0,
				qPrintable(QStringLiteral("左侧第 %1 行缺少底色 marker").arg(line)));
			QVERIFY2((left->send(SCI_MARKERGET, line) & (1 << 22)) != 0,
				qPrintable(QStringLiteral("左侧第 %1 行缺少色条 marker").arg(line)));
			QVERIFY2((right->send(SCI_MARKERGET, line) & (1 << 21)) != 0,
				qPrintable(QStringLiteral("右侧第 %1 行缺少底色 marker").arg(line)));
			QVERIFY2((right->send(SCI_MARKERGET, line) & (1 << 23)) != 0,
				qPrintable(QStringLiteral("右侧第 %1 行缺少色条 marker").arg(line)));
		}
	}

	// 文件对比的「忽略空白」默认开（在「比较选项」菜单里）：仅空白色差异不标行；关掉后立即重算。
	void ignoreWhitespaceDefaultsOnAndRecomputesOnToggle() {
		CompareView view;
		view.setContents(QStringLiteral("left"),
			QStringLiteral("module top;\n  wire a = b + c;\nendmodule\n"),
			QStringLiteral("right"),
			QStringLiteral("module top;\nwire a=b+c;\nendmodule\n"),
			QStringLiteral("/tmp/spacing.sv"));
		auto *ignore = view.findChild<QAction *>(QStringLiteral("compareIgnoreWhitespace"));
		QVERIFY(ignore != nullptr);
		QVERIFY2(ignore->isChecked(), "忽略空白默认开启");
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		auto barMask = [](EditorView *editor, int line) {
			return static_cast<int>(editor->send(SCI_MARKERGET, line))
				& ((1 << 22) | (1 << 23));
		};
		for (EditorView *editor : editors)
			QCOMPARE(barMask(editor, 1), 0);
		ignore->setChecked(false);
		QCoreApplication::processEvents();
		int marked = 0;
		for (EditorView *editor : editors) {
			if (barMask(editor, 1) != 0)
				++marked;
		}
		QCOMPARE(marked, 2);
	}

	void bdeStyleMarksBarsTokensAndColoredHunk() {
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"),
			QStringLiteral("module top;\n  logic old;\n  assign x = 8'hA5;\nendmodule\n"),
			QStringLiteral("right"),
			QStringLiteral("module top;\n  logic new;\n  assign x = 8'h5A;\nendmodule\n"),
			QStringLiteral("/tmp/demo.sv"));
		view.resize(900, 500);
		view.show();
		QTest::qWait(50);
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		EditorView *left = nullptr;
		EditorView *right = nullptr;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("old")))
				left = editor;
			else if (editor->documentText().contains(QStringLiteral("new")))
				right = editor;
		}
		QVERIFY(left && right);
		// 行级淡底 + 左侧实色条仍分别使用 marker；色条在独立 margin。
		QVERIFY((left->send(SCI_MARKERGET, 1) & (1 << 20)) != 0);
		QVERIFY((right->send(SCI_MARKERGET, 1) & (1 << 21)) != 0);
		QVERIFY((left->send(SCI_MARKERGET, 1) & (1 << 22)) != 0);
		QVERIFY((right->send(SCI_MARKERGET, 1) & (1 << 23)) != 0);
		QCOMPARE(static_cast<int>(left->send(SCI_GETMARGINWIDTHN, 2)), 7);
		// 对比视图是两个磁盘版本的快照，「行 vs 磁盘」的改动脉条整块关闭。
		QCOMPARE(static_cast<int>(left->send(SCI_GETCHANGEHISTORY)), 0);
		QCOMPARE(static_cast<int>(right->send(SCI_GETCHANGEHISTORY)), 0);
		QCOMPARE(static_cast<int>(left->send(SCI_GETMARGINWIDTHN, 0)), 0);
		// 只给变化的 token 加指示器：old/new 有值，未变化的 logic 没有。
		const QByteArray leftBytes = left->documentText().toUtf8();
		const QByteArray rightBytes = right->documentText().toUtf8();
		const int leftOld = leftBytes.indexOf("old");
		const int leftLogic = leftBytes.indexOf("logic");
		const int rightNew = rightBytes.indexOf("new");
		QVERIFY(leftOld >= 0 && leftLogic >= 0 && rightNew >= 0);
		QVERIFY(static_cast<int>(left->send(SCI_INDICATORVALUEAT, 14, leftOld)) != 0);
		QCOMPARE(static_cast<int>(left->send(SCI_INDICATORVALUEAT, 14, leftLogic)), 0);
		QVERIFY(static_cast<int>(right->send(SCI_INDICATORVALUEAT, 14, rightNew)) != 0);

		QSplitter *splitter = view.findChild<QSplitter *>(QStringLiteral("compareSplitter"));
		QVERIFY(splitter && splitter->handle(1));
		const QImage gutter = splitter->handle(1)->grab().toImage();
		bool sawRed = false;
		bool sawGreen = false;
		for (int y = 2; y < gutter.height() - 2; ++y) {
			for (int x = 2; x < gutter.width() - 2; ++x) {
				const QColor c = gutter.pixelColor(x, y);
				if (c.red() > 120 && c.red() > c.green() + 30)
					sawRed = true;
				if (c.green() > 100 && c.green() > c.red() + 20)
					sawGreen = true;
			}
		}
		QVERIFY2(sawRed && sawGreen, "hunk 连接带应使用红/绿实色锚点");
	}

	// 单页（合并）视图：同一页里 -/+ 用红/绿行显示差异，旧/新行号各一列，
	// token 级高亮；默认仍是左右分栏，选择不写进设置。
	void unifiedModeShowsInlineDiffAndNavigatesInOnePage() {
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"),
			QStringLiteral("module top;\n  logic old;\n  assign x = 8'hA5;\nendmodule\n"),
			QStringLiteral("right"),
			QStringLiteral("module top;\n  logic new;\n  assign x = 8'h5A;\nendmodule\n"),
			QStringLiteral("/tmp/demo.sv"));
		view.resize(900, 500);
		view.show();
		QTest::qWait(50);
		QComboBox *layout = view.findChild<QComboBox *>();
		QVERIFY(layout != nullptr);
		QCOMPARE(layout->count(), 3);
		QVERIFY(layout->itemText(2).contains(QStringLiteral("单页")));
		QCOMPARE(layout->currentIndex(), 0);
		QVERIFY(view.findChild<EditorView *>(QStringLiteral("compareUnifiedEditor")) == nullptr);

		layout->setCurrentIndex(2);
		QTest::qWait(30);
		EditorView *unified = view.findChild<EditorView *>(QStringLiteral("compareUnifiedEditor"));
		QVERIFY(unified != nullptr);
		QVERIFY(unified->isVisible());
		QCOMPARE(static_cast<int>(unified->send(SCI_GETREADONLY)), 1);
		// 双栏的两侧在单页模式下隐藏；同步滚动没有对象可同步。
		for (EditorView *editor : view.findChildren<EditorView *>()) {
			if (editor == unified)
				continue;
			QVERIFY2(!editor->isVisible(), "单页模式应隐藏左右两栏");
		}
		QCheckBox *sync = view.findChild<QCheckBox *>(QStringLiteral("compareSyncVertical"));
		QVERIFY(sync != nullptr);
		QVERIFY(!sync->isEnabled());

		const QString text = unified->documentText();
		// 行序：module、@@ 头、-旧两行、+新两行、endmodule：两行改动合成一个差异块。
		QVERIFY2(text.contains(QStringLiteral("@@ -2,2 +2,2 @@")), qPrintable(text));
		QVERIFY(text.contains(QStringLiteral("  logic old")));
		QVERIFY(text.contains(QStringLiteral("  logic new")));
		QVERIFY((unified->send(SCI_MARKERGET, 2) & (1 << 8)) != 0); // 删除行加减号
		QVERIFY((unified->send(SCI_MARKERGET, 4) & (1 << 9)) != 0); // 新增行加减号
		QVERIFY((unified->send(SCI_MARKERGET, 2) & (1 << 20)) != 0); // 删除行红底
		QVERIFY((unified->send(SCI_MARKERGET, 4) & (1 << 21)) != 0); // 新增行绿底
		QVERIFY(static_cast<int>(unified->send(SCI_GETMARGINWIDTHN, 4)) > 0); // 旧/新行号
		QVERIFY(static_cast<int>(unified->send(SCI_GETMARGINWIDTHN, 5)) > 0); // 加减号
		// word 级：old/new 有指示器，未变化的 logic 没有；红用 14，绿用 6。
		const QByteArray merged = text.toUtf8();
		const int oldOffset = merged.indexOf("old");
		const int newOffset = merged.indexOf("new");
		const int logicOffset = merged.indexOf("logic");
		QVERIFY(oldOffset >= 0 && newOffset >= 0 && logicOffset >= 0);
		QVERIFY(static_cast<int>(unified->send(SCI_INDICATORVALUEAT, 14, oldOffset)) != 0);
		QCOMPARE(static_cast<int>(unified->send(SCI_INDICATORVALUEAT, 14, logicOffset)), 0);
		QVERIFY(static_cast<int>(unified->send(SCI_INDICATORVALUEAT, 6, newOffset)) != 0);
		// 旧/新行号文本：删除行只有旧行号，新增行只有新行号。
		char buffer[64] = {0};
		unified->send(SCI_MARGINGETTEXT, 2, reinterpret_cast<sptr_t>(buffer));
		QVERIFY2(QString::fromUtf8(buffer).contains(QStringLiteral("2")),
			qPrintable(QString::fromUtf8(buffer)));
		// 上一处/下一处 在单页里直接滚动合并文档。
		QToolButton *next = view.findChild<QToolButton *>(QStringLiteral("compareNextDiff"));
		QVERIFY(next && next->isEnabled());
		next->click();
		QLabel *count = view.findChild<QLabel *>(QStringLiteral("compareDiffCount"));
		QVERIFY2(count->text().contains(QStringLiteral("1/1")), qPrintable(count->text()));
		// 完全相同的两份文本：单页里只剩上下文行，没有 @@ 头，计数归零。
		view.setContents(QStringLiteral("a"), QStringLiteral("module m;\nendmodule\n"),
			QStringLiteral("b"), QStringLiteral("module m;\nendmodule\n"),
			QStringLiteral("/tmp/same.sv"));
		QTest::qWait(20);
		QVERIFY(unified->isVisible());
		QVERIFY(!unified->documentText().contains(QStringLiteral("@@")));
		QVERIFY2(count->text().contains(QStringLiteral("0")), qPrintable(count->text()));

		// 切回左右分栏：两栏恢复显示，单页隐藏。
		layout->setCurrentIndex(0);
		QTest::qWait(30);
		QVERIFY(!unified->isVisible());
		int visibleSides = 0;
		for (EditorView *editor : view.findChildren<EditorView *>()) {
			if (editor != unified && editor->isVisible())
				++visibleSides;
		}
		QCOMPARE(visibleSides, 2);
		QVERIFY(sync->isEnabled());
	}

	// 「忽略空白」与「注释」收在工具栏的「比较选项」菜单里：单行工具栏在三档界面字体下都放得下
	// （2026-12-05 用户在三种排布里选定）。「忽略空白」仍默认开，注释三态默认「不忽略注释」。
	void optionsLiveInCompareOptionsMenu() {
		CompareView view;
		QVERIFY(view.findChild<QCheckBox *>(QStringLiteral("compareIgnoreWhitespace")) == nullptr);
		QToolButton *button = view.findChild<QToolButton *>(QStringLiteral("compareOptionsButton"));
		QVERIFY(button != nullptr);
		QVERIFY(button->menu() != nullptr);
		QVERIFY(button->popupMode() == QToolButton::InstantPopup);
		QAction *ignore = view.findChild<QAction *>(QStringLiteral("compareIgnoreWhitespace"));
		QVERIFY(ignore != nullptr);
		QVERIFY(ignore->isCheckable());
		QVERIFY(ignore->isChecked());
		QActionGroup *group = view.findChild<QActionGroup *>(QStringLiteral("compareCommentGroup"));
		QVERIFY(group != nullptr);
		QCOMPARE(group->actions().size(), 3);
		QAction *keep = view.findChild<QAction *>(QStringLiteral("compareCommentMode0"));
		QVERIFY(keep != nullptr);
		QCOMPARE(group->checkedAction(), keep);
		QVERIFY(view.rules().ignoreWhitespace);
		QVERIFY(view.rules().commentMode == svedit::analysis::CommentMode::Keep);
	}

	// 注释三态：默认「不忽略」与原来一致；「仅忽略文件头的注释」把文件头里文字不同的注释改成
	// 灰色细条、不计入处数；「忽略全部注释」只剩代码改动。被忽略的块不参与「上一处/下一处」。
	void commentModesMarkIgnoredLinesAsGrayBars() {
		const QString left = QStringLiteral(
			"//  ALU top\n"
			"//  v1.2 2026-11-28\n"
			"//  Copyright ACME\n"
			"//\n"
			"\n"
			"module alu (\n"
			"  input logic clk,\n"
			"  assign y = a + b;   // add\n"
			"  // TODO: pipeline\n"
			"  assign z = 1'b0;\n"
			"endmodule\n");
		const QString right = QStringLiteral(
			"//  ALU top\n"
			"//  v1.3 2026-12-04\n"
			"\n"
			"module alu (\n"
			"  input logic clk,\n"
			"  assign y = a + b;   // sum\n"
			"  assign z = 1'b1;\n"
			"endmodule\n");
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"), left, QStringLiteral("right"), right,
			QStringLiteral("/tmp/alu_top.sv"));
		const QList<EditorView *> editors = view.findChildren<EditorView *>();
		QCOMPARE(editors.size(), 2);
		EditorView *leftEditor = nullptr;
		EditorView *rightEditor = nullptr;
		for (EditorView *editor : editors) {
			if (editor->documentText().contains(QStringLiteral("Copyright")))
				leftEditor = editor;
			else
				rightEditor = editor;
		}
		QVERIFY(leftEditor && rightEditor);
		const int grayBar = 1 << 19;
		const int redBar = (1 << 20) | (1 << 22);
		const int greenBar = (1 << 21) | (1 << 23);
		auto markers = [](EditorView *editor, int line) {
			return static_cast<int>(editor->send(SCI_MARKERGET, line));
		};
		QLabel *count = view.findChild<QLabel *>(QStringLiteral("compareDiffCount"));
		QLabel *summary = view.findChild<QLabel *>(QStringLiteral("compareSummary"));
		QToolButton *next = view.findChild<QToolButton *>(QStringLiteral("compareNextDiff"));
		QVERIFY(count != nullptr);
		QVERIFY(summary != nullptr);
		QVERIFY(next != nullptr);
		QActionGroup *group = view.findChild<QActionGroup *>(QStringLiteral("compareCommentGroup"));
		QVERIFY(group != nullptr);

		// 默认：注释照常算差异，没有灰色细条。
		QCOMPARE(view.hunkCount(), 2);
		QVERIFY2(count->text().contains(QStringLiteral("共 2 处不同")), qPrintable(count->text()));
		QVERIFY((markers(leftEditor, 1) & grayBar) == 0);
		QVERIFY((markers(leftEditor, 1) & redBar) != 0);

		// 仅忽略文件头的注释。
		view.setRules({true, svedit::analysis::CommentMode::HeaderOnly});
		QCOMPARE(view.hunkCount(), 1);
		QVERIFY2(count->text().contains(QStringLiteral("共 1 处不同")), qPrintable(count->text()));
		QCOMPARE(view.ignoredLineCount(), 4);
		for (int line : {1, 2, 3}) {
			QVERIFY2((markers(leftEditor, line) & grayBar) != 0,
				qPrintable(QStringLiteral("左侧第 %1 行应有灰色细条").arg(line)));
			QVERIFY((markers(leftEditor, line) & redBar) == 0);
		}
		QVERIFY((markers(rightEditor, 1) & grayBar) != 0);
		QVERIFY((markers(leftEditor, 0) & grayBar) == 0); // 两侧相同的注释不算差异
		QVERIFY((markers(leftEditor, 7) & redBar) != 0);  // 文件头之外照常算
		QVERIFY((markers(rightEditor, 5) & greenBar) != 0);
		QVERIFY2(summary->text().contains(QStringLiteral("另有 4 行仅文件头注释或空行不同（已忽略）")),
			qPrintable(summary->text()));
		QCOMPARE(group->checkedAction(), view.findChild<QAction *>(QStringLiteral("compareCommentMode1")));

		// 忽略全部注释。
		view.setRules({true, svedit::analysis::CommentMode::All});
		QCOMPARE(view.hunkCount(), 1);
		// 被忽略的注释行：文件头左 3 + 右 1、行尾注释左右各 1、TODO 1。
		QCOMPARE(view.ignoredLineCount(), 7);
		for (int line : {1, 2, 3, 7, 8})
			QVERIFY2((markers(leftEditor, line) & grayBar) != 0,
				qPrintable(QStringLiteral("左侧第 %1 行应有灰色细条").arg(line)));
		for (int line : {1, 5})
			QVERIFY2((markers(rightEditor, line) & grayBar) != 0,
				qPrintable(QStringLiteral("右侧第 %1 行应有灰色细条").arg(line)));
		QVERIFY((markers(leftEditor, 8) & redBar) == 0); // TODO 注释行不再算差异
		QVERIFY((markers(leftEditor, 9) & redBar) != 0);
		QVERIFY((markers(rightEditor, 6) & greenBar) != 0);
		QVERIFY2(summary->text().contains(QStringLiteral("另有 7 行仅注释或空行不同（已忽略）")),
			qPrintable(summary->text()));
		next->click();
		QVERIFY2(count->text().contains(QStringLiteral("1/1")), qPrintable(count->text()));

		// 切回「不忽略注释」恢复默认结果。
		view.setRules({true, svedit::analysis::CommentMode::Keep});
		QCOMPARE(view.hunkCount(), 2);
		QCOMPARE(view.ignoredLineCount(), 0);
		QVERIFY((markers(leftEditor, 1) & grayBar) == 0);
		QVERIFY((markers(leftEditor, 1) & redBar) != 0);
	}

	// 规则由外部带入（文件夹对比打开文件对比时）：先设规则再装内容也生效。
	void rulesAppliedBeforeContentsAndIgnoreWhitespaceFromMenu() {
		CompareView view;
		view.setRules({false, svedit::analysis::CommentMode::All});
		QAction *ignore = view.findChild<QAction *>(QStringLiteral("compareIgnoreWhitespace"));
		QVERIFY(ignore != nullptr);
		QVERIFY(!ignore->isChecked());
		view.setContents(QStringLiteral("left"),
			QStringLiteral("# build\nSRCS = \"a.v\";\n"),
			QStringLiteral("right"),
			QStringLiteral("# BUILD\nSRCS=\"a.v\";\n"),
			QStringLiteral("/tmp/build.sh"));
		QCOMPARE(view.hunkCount(), 1); // 关掉忽略空白后，两侧代码行的空格差异是真的
		QCOMPARE(view.ignoredLineCount(), 2);
		ignore->setChecked(true);
		QCOMPARE(view.hunkCount(), 0);
		QVERIFY(view.rules().ignoreWhitespace);
	}

	// 注释按语言识别：脚本用 #；纯文本没有约定的注释写法，选项不起作用也不误伤。
	void commentStyleFollowsFileLanguage() {
		CompareView view;
		view.setRules({true, svedit::analysis::CommentMode::All});
		const QString left = QStringLiteral("# build\nSRCS=\"a.v\"\n");
		const QString right = QStringLiteral("# BUILD\nSRCS=\"a.v\"\n");
		view.setContents(QStringLiteral("left"), left, QStringLiteral("right"), right,
			QStringLiteral("/tmp/build.sh"));
		QCOMPARE(view.hunkCount(), 0);
		QCOMPARE(view.ignoredLineCount(), 2);
		view.setContents(QStringLiteral("left"), left, QStringLiteral("right"), right,
			QStringLiteral("/tmp/notes.txt"));
		QCOMPARE(view.hunkCount(), 1);
		QCOMPARE(view.ignoredLineCount(), 0);
	}

	// 窗口内「最大化 / 还原」按钮：点一下占满屏幕，再点一下回到原来的大小；
	// 按钮文字跟着窗口状态走，窗口标志里也带上了窗口管理器要的最大化提示。
	void maximizeButtonTogglesWindowState() {
		CompareView view;
		view.setSettings(svedit::AppSettings());
		view.setContents(QStringLiteral("left"), QStringLiteral("a\n"), QStringLiteral("right"),
			QStringLiteral("a\n"), QStringLiteral("/tmp/demo.sv"));
		view.show();
		QTest::qWait(30);
		QVERIFY(view.windowFlags().testFlag(Qt::WindowMaximizeButtonHint));
		QPushButton *button = view.findChild<QPushButton *>(QStringLiteral("compareMaximize"));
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
};

QTEST_MAIN(TestCompareView)
#include "tst_compare_view.moc"
