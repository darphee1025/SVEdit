// 同名模块重复定义与宏名实例：跳转与悬停要说明用的是哪一份定义，不能静默挑首个。
#include "app/HoverTooltip.h"
#include "app/MainWindow.h"
#include "editor/EditorView.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QAction>
#include <QLabel>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QtTest>

#include <Scintilla.h>

using svedit::EditorView;
using svedit::HoverTooltip;
using svedit::MainWindow;

namespace {

void writeText(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
	file.close();
}

void writeProject(const QString &path, const QStringList &files) {
	QStringList lines{QStringLiteral("-name demo"), QStringLiteral("-base ."),
		QStringLiteral("-workspace .")};
	for (const QString &file : files)
		lines << QStringLiteral("-file %1").arg(file);
	writeText(path, lines.join(QLatin1Char('\n')) + QLatin1Char('\n'));
}

/// 悬停 needle 首次出现的位置，返回提示窗与其文本；失败返回 nullptr。
HoverTooltip *hoverSymbol(MainWindow &window, EditorView *editor, const QString &needle,
	QString *plainOut) {
	const QString text = editor->documentText();
	const int charIndex = text.indexOf(needle);
	if (charIndex < 0)
		return nullptr;
	const int pos = static_cast<int>(text.left(charIndex).toUtf8().size());
	const int x = static_cast<int>(editor->send(SCI_POINTXFROMPOSITION, 0, pos)) + 2;
	const int y = static_cast<int>(editor->send(SCI_POINTYFROMPOSITION, 0, pos)) + 2;
	QTest::mouseMove(editor->viewport(), QPoint(2, 2));
	QTest::qWait(20);
	QTest::mouseMove(editor->viewport(), QPoint(x, y));
	QTest::qWait(1300);
	HoverTooltip *tip = window.findChild<HoverTooltip *>();
	if (!tip || !tip->isVisible())
		return nullptr;
	if (plainOut) {
		auto *browser = tip->findChild<QTextBrowser *>(QStringLiteral("hoverTooltipBrowser"));
		*plainOut = browser ? browser->toPlainText() : QString();
	}
	return tip;
}

QString noticeText(MainWindow &window) {
	auto *label = window.findChild<QLabel *>(QStringLiteral("noticeLabel"));
	return label ? label->text() : QString();
}

/// 状态栏标签按宽度省略，完整消息在标签 tooltip（与通知中心）里。
QString noticeFullText(MainWindow &window) {
	auto *label = window.findChild<QLabel *>(QStringLiteral("noticeLabel"));
	return label ? label->toolTip() : QString();
}

} // namespace

class TestDuplicateModuleNotice : public QObject {
	Q_OBJECT
private slots:
	void jumpOnInstanceNameDisclosesOtherDefinitions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		writeText(QDir(root).filePath(QStringLiteral("parent.sv")), QStringLiteral(
			"module parent (input logic sys_clk, input logic data_in, output logic data_out);\n"
			"  child u_c (.clk(sys_clk), .din(data_in), .dout(data_out));\n"
			"endmodule\n"));
		writeText(QDir(root).filePath(QStringLiteral("child_a.sv")), QStringLiteral(
			"module child (\n"
			"  input  logic clk,\n"
			"  input  logic din,\n"
			"  output logic dout\n"
			");\n"
			"endmodule\n"));
		writeText(QDir(root).filePath(QStringLiteral("child_b.sv")), QStringLiteral(
			"module child (input logic other);\n"
			"endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("child_a.sv"), QStringLiteral("child_b.sv"),
			QStringLiteral("parent.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);

		// 光标在实例名 u_c 上：仍按「第一个 wins」跳 child_a.sv，但状态栏必须说出另有候选。
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("parent.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(1, 9);
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("child_a.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 0);
		const QString notice = noticeText(window);
		// 状态栏正文可能被省略号截断；完整告警在 tooltip 里。
		QVERIFY2(notice.startsWith(QStringLiteral("已定位到 u_c")), qPrintable(notice));
		const QString full = noticeFullText(window);
		QVERIFY2(full.contains(QStringLiteral("重复定义 2 处")), qPrintable(full));
		QVERIFY2(full.contains(QStringLiteral("child_a.sv:1")), qPrintable(full));
		QVERIFY2(full.contains(QStringLiteral("child_b.sv:1")), qPrintable(full));
	}

	void hoverOnFormalPortDisclosesOtherDefinitions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		writeText(QDir(root).filePath(QStringLiteral("parent.sv")), QStringLiteral(
			"module parent (input logic sys_clk, input logic data_in, output logic data_out);\n"
			"  child u_c (.clk(sys_clk), .din(data_in), .dout(data_out));\n"
			"endmodule\n"));
		writeText(QDir(root).filePath(QStringLiteral("child_a.sv")), QStringLiteral(
			"module child (\n"
			"  input  logic clk,\n"
			"  input  logic din,\n"
			"  output logic dout\n"
			");\n"
			"endmodule\n"));
		writeText(QDir(root).filePath(QStringLiteral("child_b.sv")), QStringLiteral(
			"module child (input logic other);\n"
			"endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("child_a.sv"), QStringLiteral("child_b.sv"),
			QStringLiteral("parent.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("parent.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setFocus();
		QTest::qWait(30);

		QString plain;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("din"), &plain);
		QVERIFY(tip != nullptr);
		QVERIFY2(plain.contains(QStringLiteral("child_a.sv:3")), qPrintable(plain));
		QVERIFY2(plain.contains(QStringLiteral("重复定义 2 处")), qPrintable(plain));
		QVERIFY2(plain.contains(QStringLiteral("child_b.sv:1")), qPrintable(plain));
	}

	void singleDefinitionStaysQuiet() {
		// 只有一份定义时不该出现重复提示：否则每个跳转都带一句噪声。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		writeText(QDir(root).filePath(QStringLiteral("parent.sv")), QStringLiteral(
			"module parent (input logic sys_clk);\n"
			"  child u_c (.clk(sys_clk));\n"
			"endmodule\n"));
		writeText(QDir(root).filePath(QStringLiteral("child.sv")), QStringLiteral(
			"module child (input logic clk);\n"
			"endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("child.sv"), QStringLiteral("parent.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("parent.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(1, 8);
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("child.sv"), qPrintable(window.currentDocument()->filePath()));
		const QString notice = noticeText(window);
		QVERIFY2(!notice.contains(QStringLiteral("重复定义")), qPrintable(notice));
		const QString full = noticeFullText(window);
		QVERIFY2(!full.contains(QStringLiteral("重复定义")), qPrintable(full));
	}

	void formalPortJumpThroughMacroInstanceUsesRealModule() {
		// 实例写的是 `define 宏名：形式端口跳转要展开成真实模块再查，不能停在「未找到」。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		writeText(QDir(root).filePath(QStringLiteral("defs.sv")), QStringLiteral(
			"`define RAM ram_cell\n"));
		writeText(QDir(root).filePath(QStringLiteral("top.sv")), QStringLiteral(
			"module top (input logic clk, output logic q);\n"
			"  `RAM u_ram (.a(clk), .y(q));\n"
			"endmodule\n"));
		writeText(QDir(root).filePath(QStringLiteral("ram.sv")), QStringLiteral(
			"module ram_cell (\n"
			"  input  logic a,\n"
			"  output logic y\n"
			");\n"
			"endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("defs.sv"), QStringLiteral("ram.sv"),
			QStringLiteral("top.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QAction *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition != nullptr);

		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("top.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setCaretPosition(1, 15); // `RAM u_ram (.a(clk)...) 里的形式端口 a
		definition->trigger();
		QTest::qWait(20);
		QVERIFY2(QFileInfo(window.currentDocument()->filePath()).fileName()
			== QStringLiteral("ram.sv"), qPrintable(window.currentDocument()->filePath()));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
		QCOMPARE(window.currentEditor()->selectedText(), QStringLiteral("a"));
	}
};

QTEST_MAIN(TestDuplicateModuleNotice)
#include "tst_duplicate_module_notice.moc"
