#include "app/CompareView.h"
#include "editor/EditorView.h"

#include <QComboBox>
#include <QColor>
#include <QFile>
#include <QImage>
#include <QLabel>
#include <QSplitter>
#include <QSplitterHandle>
#include <QToolButton>
#include <QTemporaryDir>
#include <QDir>
#include <QtTest>

#include <QCheckBox>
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
		QToolButton *prev = view.findChild<QToolButton *>(QStringLiteral("comparePrevDiff"));
		QToolButton *next = view.findChild<QToolButton *>(QStringLiteral("compareNextDiff"));
		QVERIFY(prev && next);
		QVERIFY(prev->isEnabled());
		QVERIFY(next->isEnabled());
		next->click();
		QVERIFY2(count->text().contains(QStringLiteral("1/2")), qPrintable(count->text()));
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

	// 文件对比的「忽略空白」默认开：仅空白色差异不标行；关掉后立即重算。
	void ignoreWhitespaceDefaultsOnAndRecomputesOnToggle() {
		CompareView view;
		view.setContents(QStringLiteral("left"),
			QStringLiteral("module top;\n  wire a = b + c;\nendmodule\n"),
			QStringLiteral("right"),
			QStringLiteral("module top;\nwire a=b+c;\nendmodule\n"),
			QStringLiteral("/tmp/spacing.sv"));
		auto *ignore = view.findChild<QCheckBox *>(
			QStringLiteral("compareIgnoreWhitespace"));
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
};

QTEST_MAIN(TestCompareView)
#include "tst_compare_view.moc"
