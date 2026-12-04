// 方法悬停：完整签名、父类重写链接（每行一个、最多 3 个、… 展开）与点击跳转。
#include "app/HoverTooltip.h"
#include "app/MainWindow.h"
#include "editor/EditorView.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QtTest>

#include <Scintilla.h>

using svedit::EditorView;
using svedit::HoverTooltip;
using svedit::MainWindow;

namespace {

struct HoverContext {
	QTemporaryDir dir;
	QString root;
	QString stateDir;
};

void writeText(const QString &path, const QString &text) {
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

/// 悬停 needle 首次出现的位置，返回提示窗及其浏览框；失败返回 nullptr。
HoverTooltip *hoverSymbol(MainWindow &window, EditorView *editor, const QString &needle,
	QTextBrowser **browserOut) {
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
	if (browserOut)
		*browserOut = tip->findChild<QTextBrowser *>(QStringLiteral("hoverTooltipBrowser"));
	return tip;
}

} // namespace

class TestHoverUvmMethod : public QObject {
	Q_OBJECT
private slots:
	void signatureAndOverrideLinkJumpToParent() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		const QString baseFile = QDir(root).filePath(QStringLiteral("tb_base.sv"));
		const QString testFile = QDir(root).filePath(QStringLiteral("soc_top_test.sv"));
		writeText(baseFile, QStringLiteral("class base_test;\n"
			"    virtual function void set_env();\n"
			"    endfunction\n"
			"endclass\n"));
		writeText(testFile, QStringLiteral("class soc_top_test extends base_test;\n"
			"    virtual function void set_env();\n"
			"    endfunction\n"
			"endclass\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("tb_base.sv"),
			QStringLiteral("soc_top_test.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(testFile));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);

		QTextBrowser *browser = nullptr;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("set_env"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString plain = browser->toPlainText();
		QVERIFY2(plain.contains(QStringLiteral("virtual function void soc_top_test::set_env()")),
			qPrintable(plain));
		QVERIFY2(plain.contains(QStringLiteral("重写")), qPrintable(plain));
		QVERIFY2(plain.contains(QStringLiteral("base_test::set_env()")), qPrintable(plain));
		QVERIFY(browser->document()->toHtml().contains(QStringLiteral("svedit-method:0")));

		browser->anchorClicked(QUrl(QStringLiteral("svedit-method:0")));
		QTest::qWait(50);
		QVERIFY(window.currentDocument());
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("tb_base.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
	}

	void routineAndSystemTaskHoverShowSignatureCommentAndReturnType() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		const QString file = QDir(root).filePath(QStringLiteral("demo.sv"));
		writeText(file, QStringLiteral(
			"module demo;\n"
			"  // 计算和并返回\n"
			"  function automatic int add(input int a, input int b);\n"
			"    return a + b;\n"
			"  endfunction\n"
			"  initial begin\n"
			"    $display(\"sum=%0d\", add(1, 2));\n"
			"    int n;\n"
			"    n = $sscanf(\"a=1\", \"a=%d\", n);\n"
			"  end\n"
			"endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("demo.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);

		QTextBrowser *browser = nullptr;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("add(1"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString routine = browser->toPlainText();
		QVERIFY2(routine.contains(
			QStringLiteral("function automatic int add(input int a, input int b)")),
			qPrintable(routine));
		QVERIFY2(routine.contains(QStringLiteral("返回类型：int")), qPrintable(routine));
		QVERIFY2(routine.contains(QStringLiteral("计算和并返回")), qPrintable(routine));
		QVERIFY2(routine.contains(QStringLiteral("所属：demo")), qPrintable(routine));

		browser = nullptr;
		tip = hoverSymbol(window, editor, QStringLiteral("$display"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString system = browser->toPlainText();
		QVERIFY2(system.contains(QStringLiteral("系统任务")), qPrintable(system));
		QVERIFY2(system.contains(
			QStringLiteral("$display(input string format, input ... args)")),
			qPrintable(system));
		QVERIFY2(system.contains(QStringLiteral("返回类型：无（task）")), qPrintable(system));
		QVERIFY2(system.contains(QStringLiteral("用途：按格式输出")), qPrintable(system));

		browser = nullptr;
		tip = hoverSymbol(window, editor, QStringLiteral("$sscanf"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString scan = browser->toPlainText();
		QVERIFY2(scan.contains(QStringLiteral("系统函数")), qPrintable(scan));
		QVERIFY2(scan.contains(
			QStringLiteral("$sscanf(input string str, input string format, output ... args)")),
			qPrintable(scan));
		QVERIFY2(scan.contains(QStringLiteral("返回类型：int")), qPrintable(scan));
		QVERIFY2(scan.contains(QStringLiteral("返回值：返回成功匹配并赋值的参数个数")),
			qPrintable(scan));
		QVERIFY2(scan.contains(QStringLiteral("用途：按格式从字符串读取")), qPrintable(scan));
	}

	void stringMethodHoverShowsSubstrSignature() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		const QString file = QDir(root).filePath(QStringLiteral("string_demo.sv"));
		writeText(file, QStringLiteral(
			"module demo;\n"
			"  string s;\n"
			"  initial begin\n"
			"    s = \"hello\";\n"
			"    $display(\"%s\", s.substr(1, 3));\n"
			"  end\n"
			"endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("string_demo.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);

		QTextBrowser *browser = nullptr;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("substr"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString plain = browser->toPlainText();
		QVERIFY2(plain.contains(QStringLiteral("字符串方法")), qPrintable(plain));
		QVERIFY2(plain.contains(QStringLiteral("string substr(input int i, input int j)")),
			qPrintable(plain));
		QVERIFY2(plain.contains(QStringLiteral("返回类型：string")), qPrintable(plain));
		QVERIFY2(plain.contains(QStringLiteral("子串")), qPrintable(plain));
	}

	void builtinMethodHoverCoversClassAndMailboxGroups() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		const QString file = QDir(root).filePath(QStringLiteral("builtin_demo.sv"));
		writeText(file, QStringLiteral(
			"module demo;\n"
			"  initial begin\n"
			"    obj.randomize();\n"
			"    mb.put(1);\n"
			"  end\n"
			"endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("builtin_demo.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(file));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);

		QTextBrowser *browser = nullptr;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("randomize"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString randomize = browser->toPlainText();
		QVERIFY2(randomize.contains(QStringLiteral("类方法")), qPrintable(randomize));
		QVERIFY2(randomize.contains(QStringLiteral("randomize() [with { ... }]")),
			qPrintable(randomize));
		QVERIFY2(randomize.contains(QStringLiteral("返回类型：int")), qPrintable(randomize));

		browser = nullptr;
		tip = hoverSymbol(window, editor, QStringLiteral("put"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString put = browser->toPlainText();
		QVERIFY2(put.contains(QStringLiteral("邮箱/信号量方法")), qPrintable(put));
		QVERIFY2(put.contains(QStringLiteral("put(input item_or_keyCount)")), qPrintable(put));
		QVERIFY2(put.contains(QStringLiteral("返回类型：无（void）")), qPrintable(put));
	}

	void interfaceMemberHoverShowsSignalInfo() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		writeText(QDir(root).filePath(QStringLiteral("defs.v")), QStringLiteral("`define MY_IF my_if\n"));
		const QString interfaceFile = QDir(root).filePath(QStringLiteral("my_if.sv"));
		const QString useFile = QDir(root).filePath(QStringLiteral("use.sv"));
		writeText(interfaceFile, QStringLiteral(
			"interface my_if(input logic clk);\n"
			"  logic sig_alpha;\n"
			"  logic [7:0] sig_beta;\n"
			"endinterface\n"));
		writeText(useFile, QStringLiteral(
			"class drv;\n"
			"  protected virtual `MY_IF dut_if;\n"
			"  task run();\n"
			"    dut_if.sig_beta = 8'h0;\n"
			"    @(posedge dut_if.clk);\n"
			"  endtask\n"
			"endclass\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("iface.svedit-project"));
		writeProject(projectPath, {QStringLiteral("defs.v"), QStringLiteral("my_if.sv"),
			QStringLiteral("use.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(useFile));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);

		// 类成员类型是宏（`MY_IF -> my_if）：悬停成员信号要给类型/位宽与所属接口。
		QTextBrowser *browser = nullptr;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("sig_beta"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString signal = browser->toPlainText();
		QVERIFY2(signal.contains(QStringLiteral("接口信号")), qPrintable(signal));
		QVERIFY2(signal.contains(QStringLiteral("logic [7:0]")), qPrintable(signal));
		QVERIFY2(signal.contains(QStringLiteral("所属接口：my_if")), qPrintable(signal));
		QVERIFY2(signal.contains(QStringLiteral("my_if.sv:3")), qPrintable(signal));

		// 接口端口同样按声明方向/类型提示。
		browser = nullptr;
		tip = hoverSymbol(window, editor, QStringLiteral("clk"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString port = browser->toPlainText();
		QVERIFY2(port.contains(QStringLiteral("接口信号")), qPrintable(port));
		QVERIFY2(port.contains(QStringLiteral("input logic")), qPrintable(port));
		QVERIFY2(port.contains(QStringLiteral("my_if.sv:1")), qPrintable(port));

		// F3 与悬停共用解析：从引用跳到接口内的声明。
		const QString text = editor->documentText();
		const int charIndex = text.indexOf(QStringLiteral("sig_beta"));
		QVERIFY(charIndex >= 0);
		editor->send(SCI_GOTOPOS, static_cast<int>(text.left(charIndex).toUtf8().size()));
		editor->setFocus();
		auto *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition);
		definition->trigger();
		QTest::qWait(80);
		QVERIFY(window.currentDocument());
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("my_if.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 2);
	}

	void multipleOverridesListThreeThenExpand() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		const QStringList names{QStringLiteral("A"), QStringLiteral("B"), QStringLiteral("C"),
			QStringLiteral("D"), QStringLiteral("E")};
		QStringList files;
		for (int i = 0; i < names.size(); ++i) {
			const QString parent = i == 0 ? QString()
				: QStringLiteral(" extends ") + names.at(i - 1);
			const QString name = names.at(i) + QStringLiteral(".sv");
			writeText(QDir(root).filePath(name),
				QStringLiteral("class %1%2;\n"
					"    virtual function void hook();\n"
					"    endfunction\n"
					"endclass\n").arg(names.at(i), parent));
			files << name;
		}
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, files);

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("E.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);

		QTextBrowser *browser = nullptr;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("hook"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString compact = browser->toPlainText();
		// 签名里有一个 ::hook()，另有 3 个父类链接；第 4 个用 … 收起。
		QCOMPARE(compact.count(QStringLiteral("::hook()")), 4);
		QVERIFY2(compact.contains(QStringLiteral("…")), qPrintable(compact));

		browser->anchorClicked(QUrl(QStringLiteral("svedit-expand:1")));
		QTest::qWait(30);
		const QString expanded = browser->toPlainText();
		QCOMPARE(expanded.count(QStringLiteral("::hook()")), 5);
		QVERIFY2(!expanded.contains(QStringLiteral("…")), qPrintable(expanded));
		QVERIFY2(tip->isVisible(), "展开后提示窗应保持显示");

		browser->anchorClicked(QUrl(QStringLiteral("svedit-method:3")));
		QTest::qWait(50);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("A.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 1);
	}

	void f3TogglesBetweenDeclarationAndImplementation() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		const QString classFile = QDir(root).filePath(QStringLiteral("driver.sv"));
		const QString implFile = QDir(root).filePath(QStringLiteral("driver_impl.sv"));
		writeText(classFile, QStringLiteral(
			"class my_driver;\n"
			"    extern function void build();\n"
			"    extern task run();\n"
			"endclass\n"));
		writeText(implFile, QStringLiteral(
			"function void my_driver::build();\n"
			"endfunction\n"
			"\n"
			"task my_driver::run();\n"
			"endtask\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("driver.sv"),
			QStringLiteral("driver_impl.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(implFile));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);
		auto caretOn = [&](const QString &needle) {
			const QString text = editor->documentText();
			const int charIndex = text.indexOf(needle);
			if (charIndex < 0)
				return false;
			editor->send(SCI_GOTOPOS, static_cast<int>(text.left(charIndex).toUtf8().size()));
			editor->setFocus();
			return true;
		};
		auto *definition = window.findChild<QAction *>(QStringLiteral("actionDefinition"));
		QVERIFY(definition);

		QVERIFY(caretOn(QStringLiteral("run"))); // 类外定义行
		definition->trigger();
		QTest::qWait(80);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("driver.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 2); // extern task run();

		editor = window.currentEditor();
		QVERIFY(caretOn(QStringLiteral("run"))); // 类内声明行
		definition->trigger();
		QTest::qWait(80);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("driver_impl.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 3); // task my_driver::run();
	}

	void hoverShowsImplementationLink() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString stateDir = QDir(dir.path()).filePath(QStringLiteral("state"));
		QVERIFY(QDir().mkpath(stateDir));
		qputenv("SVEDIT_STATE_DIR", stateDir.toLocal8Bit());
		const QString root = dir.path();
		const QString classFile = QDir(root).filePath(QStringLiteral("driver.sv"));
		const QString implFile = QDir(root).filePath(QStringLiteral("driver_impl.sv"));
		writeText(classFile, QStringLiteral(
			"class my_driver;\n"
			"    extern task run();\n"
			"endclass\n"));
		writeText(implFile, QStringLiteral(
			"task my_driver::run();\n"
			"endtask\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("demo.svedit-project"));
		writeProject(projectPath, {QStringLiteral("driver.sv"),
			QStringLiteral("driver_impl.sv")});

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1000, 700);
		window.show();
		QString error;
		QVERIFY2(window.openProject(projectPath, &error), qPrintable(error));
		QVERIFY(window.openPath(classFile));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor);
		editor->setFocus();
		QTest::qWait(30);

		QTextBrowser *browser = nullptr;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("run"), &browser);
		QVERIFY(tip);
		QVERIFY(browser);
		const QString plain = browser->toPlainText();
		QVERIFY2(plain.contains(QStringLiteral("实现：driver_impl.sv:1")), qPrintable(plain));
		QVERIFY(browser->document()->toHtml().contains(QStringLiteral("svedit-impl:0")));

		browser->anchorClicked(QUrl(QStringLiteral("svedit-impl:0")));
		QTest::qWait(50);
		QCOMPARE(QFileInfo(window.currentDocument()->filePath()).fileName(),
			QStringLiteral("driver_impl.sv"));
		QCOMPARE(window.currentEditor()->currentLine(), 0);
	}
};

QTEST_MAIN(TestHoverUvmMethod)
#include "tst_hover_uvm_method.moc"
