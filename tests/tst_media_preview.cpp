#include "../standalone/svwave/WaveView.h"
#include <QListWidget>
#include <Scintilla.h>
#include <QDockWidget>
#include <QToolButton>
#include "log/RunLog.h"
#include <QComboBox>
#include <QCheckBox>
#include "app/ProjectWaves.h"
#include "Diagram.h"
#include "app/MainWindow.h"
#include "app/Theme.h"
#include "app/Workbook.h"
#include "app/SheetView.h"
#include "resources/BundledFont.h"
#include "app/MathRenderer.h"
#include <QTextEdit>
#include <QInputDialog>
#include <QPlainTextEdit>
#include <QTimer>
#include <QTableView>
#include "app/MediaPreview.h"
#include "doc/DocumentService.h"
#include "editor/EditorView.h"
#include <QAction>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QClipboard>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QtTest>

using namespace svedit;

namespace {
QByteArray samplePdf() {
	QByteArray data("%PDF-1.4\n");
	QVector<int> offsets;
	auto add = [&](const QByteArray &obj) {
		offsets.append(data.size());
		data += QByteArray::number(offsets.size()) + " 0 obj\n" + obj + "\nendobj\n";
	};
	add("<< /Type /Catalog /Pages 2 0 R /Outlines 8 0 R >>");
	add("<< /Type /Pages /Kids [3 0 R 4 0 R] /Count 2 /MediaBox [0 0 300 400] "
		"/Resources << /Font << /F1 5 0 R >> >> >>");
	add("<< /Type /Page /Parent 2 0 R /Contents 6 0 R >>");
	add("<< /Type /Page /Parent 2 0 R /Contents 7 0 R >>");
	add("<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>");
	for (QByteArray word : {QByteArray("Spec"), QByteArray("Register")}) {
		QByteArray stream = "BT /F1 18 Tf 50 320 Td (" + word + ") Tj ET\n";
		add("<< /Length " + QByteArray::number(stream.size()) + " >>\nstream\n" + stream + "endstream");
	}
	add("<< /Type /Outlines /First 9 0 R /Last 9 0 R /Count 1 >>");
	add("<< /Title (Map) /Parent 8 0 R /Dest [4 0 R /Fit] >>");
	int xref = data.size();
	data += "xref\n0 10\n0000000000 65535 f \n";
	for (auto offset : offsets)
		data += QByteArray::number(offset).rightJustified(10, '0') + " 00000 n \n";
	return data + "trailer\n<< /Size 10 /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xref) + "\n%%EOF\n";
}
bool writeFile(const QString &path, const QByteArray &raw) {
	QFile file(path);
	return file.open(QIODevice::WriteOnly) && file.write(raw) == raw.size();
}
}

class MediaTest : public QObject {
	Q_OBJECT
private slots:
	void projectWaveDiscoveryAndGvPaging() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		QCOMPARE(ProjectWaves::waveDirectory(dir.path()), dir.path());
		QVERIFY(QDir(dir.path()).mkpath("sim/results"));
		QVERIFY(writeFile(dir.filePath("sim/results/a.VCD"), ""));
		QVERIFY(writeFile(dir.filePath("b.fst"), ""));
		QVERIFY(writeFile(dir.filePath("sim/c.fsdb"), ""));
		QVERIFY(writeFile(dir.filePath("sim/ignore.vcd.log"), ""));
		QByteArray content("module top;\n");
		for (int i = 0; i < 500; ++i)
			content += "wire signal_" + QByteArray::number(i) + ";\n";
		content += "endmodule\n";
		QVERIFY(writeFile(dir.filePath("top.v"),content));
		QVERIFY(writeFile(dir.filePath("demo.svedit-project"),
			"-name demo\n-base .\n-workspace .\n-file top.v\n-top top\n"));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.resize(1150,730);
		w.show();
		w.activateWindow();
		QString error;
		QVERIFY2(w.openProject(dir.filePath("demo.svedit-project"),&error),qPrintable(error));
		auto files=w.findChild<QListWidget *>("projectWaveFiles");
		QVERIFY(files);
		QTRY_COMPARE(files->count(),3);
		QCOMPARE(files->findItems("b.fst", Qt::MatchStartsWith).size(),1);
		QVERIFY(files->item(0)->text().startsWith("sim/"));
		QVERIFY(files->item(1)->text().startsWith("sim/"));
		QCOMPARE(files->findItems("sim/results/a.VCD",Qt::MatchStartsWith).size(),1);
		QVERIFY(w.openPath(dir.filePath("top.v")));
		auto *editor=w.currentEditor();
		editor->setFocus();
		QTRY_VERIFY(editor->hasFocus());
		editor->setCaretPosition(1,2);
		QTest::keyClick(editor,Qt::Key_Right);
		QCOMPARE(editor->currentColumn(),3);
		QTest::keyClick(editor,Qt::Key_Left,Qt::KeypadModifier);
		QCOMPARE(editor->currentColumn(),2);
		QTest::keyClick(editor,Qt::Key_Down);
		QCOMPARE(editor->currentLine(),2);
		QTest::keyClick(editor,Qt::Key_Up);
		QCOMPARE(editor->currentLine(),1);
		QTest::keyClick(editor,Qt::Key_F,Qt::ControlModifier);
		int page=editor->currentLine();
		QVERIFY(page>4);
		QTest::keyClick(editor,Qt::Key_B,Qt::ControlModifier);
		QVERIFY(editor->currentLine()<page);
		editor->setCaretPosition(1,2);
		QTest::keyClick(editor,Qt::Key_D,Qt::ControlModifier);
		QVERIFY(editor->currentLine()>1 && editor->currentLine()<page);
		QTest::keyClick(editor,Qt::Key_U,Qt::ControlModifier);
		QCOMPARE(editor->currentLine(),1);
		QTest::keyClick(editor,Qt::Key_PageDown);
		int down=editor->currentLine();
		QVERIFY(down>4);
		QTest::keyClick(editor,Qt::Key_PageUp);
		QVERIFY(editor->currentLine()<down);
#ifdef Q_OS_MACOS
		QTest::keyClick(editor,Qt::Key_F,Qt::MetaModifier);
		QVERIFY(editor->currentLine()>4);
#endif
		QCOMPARE(editor->documentText().toUtf8(),content);
		QCOMPARE(editor->gvimMode(),EditorView::GvimMode::Normal);
	}
	void projectCodeAndMarkdown() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		QVERIFY(writeFile(dir.filePath("top.v"), "module top; endmodule\n"));
		QVERIFY(writeFile(dir.filePath("notes.md"), "# Reading\n"));
		QVERIFY(writeFile(dir.filePath("demo.svedit-project"),
			"-name demo\n-base .\n-workspace .\n-file top.v\n-top top\n"));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QString error;
		QVERIFY2(w.openProject(dir.filePath("demo.svedit-project"), &error), qPrintable(error));
		QVERIFY(w.openPath(dir.filePath("top.v")));
		QVERIFY(w.currentEditor()->gvimEnabled());
		QCOMPARE(w.currentEditor()->gvimMode(), EditorView::GvimMode::Normal);
		QVERIFY(w.openPath(dir.filePath("notes.md")));
		QVERIFY(!w.currentEditor()->gvimEnabled());
		auto reader = w.currentEditor()->findChild<QTextEdit *>("markdownText");
		QVERIFY(reader);
		QTRY_VERIFY(reader->isVisible() && reader->toPlainText().contains("Reading"));
		QVERIFY(reader->isReadOnly());
		QCOMPARE(reader->palette().color(QPalette::Base), themeById("sepia").editor.background);
		QTest::keyClicks(reader, "abc");
		QCOMPARE(w.currentEditor()->documentText(), QString("# Reading\n"));
		QVERIFY(w.close());
		MainWindow restored;
		restored.setRestoreOnStartup(false);
		restored.show();
		restored.restoreSession();
		QVERIFY(restored.hasProject());
		QVERIFY(restored.openPath(dir.filePath("notes.md")));
		auto page = restored.currentEditor()->findChild<QTextEdit *>("markdownText");
		QVERIFY(page && page->isReadOnly());
		QVERIFY(restored.openPath(dir.filePath("top.v")));
		QVERIFY(restored.currentEditor()->gvimEnabled());
		QCOMPARE(restored.currentEditor()->gvimMode(), EditorView::GvimMode::Normal);
	}

	void markdownPageThemes() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		const auto path = dir.filePath("page.md");
		QVERIFY(writeFile(path, "# Heading\n\nSome **text** here.\n\n```sv\nwire test;\n```\n"));
		QVERIFY(w.openPath(path));
		auto *editor = w.currentEditor();
		auto *themes = editor->findChild<QComboBox *>("markdownTheme");
		auto *reader = editor->findChild<QTextEdit *>("markdownText");
		QVERIFY(themes && reader);
		QTRY_VERIFY(reader->isVisible());
		const auto source = editor->documentText();
		const auto original = reader->palette().color(QPalette::Base);
		QTRY_VERIFY(reader->toPlainText().contains("text"));
		reader->setTextCursor(reader->document()->find("text"));
		QVERIFY(themes->count() >= 5);
		QVERIFY(themes->findData("navy") > 0);
		for (int i = themes->count() - 1; i >= 0; --i) {
			themes->setCurrentIndex(i);
			QCOMPARE(reader->palette().color(QPalette::Base),
				i ? themeById(themes->currentData().toString()).editor.background : original);
			QCOMPARE(reader->viewport()->grab().toImage().pixelColor(5, 5), reader->palette().color(QPalette::Base));
			QCOMPARE(reader->textCursor().selectedText(), QString("text"));
			QCOMPARE(editor->documentText(), source);
			QVERIFY(reader->isReadOnly());
		}
	}
	void middleDragToWave() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		if (!QFileInfo::exists(QCoreApplication::applicationDirPath()+"/svwave-reader"))
			QSKIP("svwave-reader unavailable");
		const auto source = dir.filePath("top.sv");
		const auto path = dir.filePath("top.vcd");
		QVERIFY(writeFile(source, "module top; wire clk; // clk\nendmodule\n"));
		QVERIFY(writeFile(path, "$timescale 1ns $end\n$scope module tb $end\n"
			"$var wire 1 ! clk $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n"));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.resize(1000, 740);
		w.show();
		QVERIFY(w.openPath(source));
		auto *code = w.currentEditor();
		QVERIFY(w.openPath(path));
		auto *wave = w.currentEditor()->findChild<svwave::WaveView *>();
		QVERIFY(wave);
		QTRY_VERIFY(wave->ready() && wave->isVisible() && code->isVisible());
		QVERIFY(w.openPath(source));
		const auto original = code->documentText();
		code->send(SCI_COLOURISE, 0, -1);
		code->send(SCI_SETSEL, 0, 6);
		auto *view = code->viewport();
		auto drop = view->mapFromGlobal(wave->mapToGlobal(wave->rect().center()));
		auto drag = [&](int pos, QPoint dest) {
			const auto scale = qMax(1.0, view->property("ScintillaScale").toDouble());
			QPoint from(qRound((code->send(SCI_POINTXFROMPOSITION, 0, pos)+1)/scale),
				qRound((code->send(SCI_POINTYFROMPOSITION, 0, pos)+3)/scale));
			QTest::mousePress(view, Qt::MiddleButton, Qt::NoModifier, from);
			QMouseEvent move(QEvent::MouseMove, dest, view->mapToGlobal(dest),
				Qt::NoButton, Qt::MiddleButton, Qt::NoModifier);
			QApplication::sendEvent(view, &move);
			QTest::mouseRelease(view, Qt::MiddleButton, Qt::NoModifier, dest);
		};
		drag(original.lastIndexOf("clk")+1, drop);
		drag(original.indexOf("clk")+1, view->rect().center());
		QVERIFY(wave->selectedNames().isEmpty());
		drag(original.indexOf("clk")+1, drop);
		QTRY_COMPARE(wave->selectedNames(), QStringList{"tb.clk"});
		QCOMPARE(code->documentText(), original);
		QCOMPARE(code->selectedText(), QStringLiteral("module"));
	}

	void waveLayoutRoundTrip() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		if (!QFileInfo::exists(QCoreApplication::applicationDirPath()+"/svwave-reader"))
			QSKIP("svwave-reader unavailable");
		const auto source = dir.filePath("top.sv");
		const auto path = dir.filePath("top.vcd");
		QVERIFY(writeFile(source, "module top; wire clk; endmodule\n"));
		QVERIFY(writeFile(path, "$timescale 1ns $end\n$scope module tb $end\n"
			"$var wire 1 ! clk $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n"));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.resize(1100, 760);
		w.show();
		QVERIFY(w.openPath(source));
		auto *code = w.currentEditor();
		QVERIFY(w.openPath(path));
		auto *wave = w.currentEditor()->findChild<svwave::WaveView *>();
		QVERIFY(wave);
		QTRY_VERIFY(wave->ready());
		QCOMPARE(w.editorGroupCount(), 2);
		QTRY_VERIFY(code->isVisible() && wave->isVisible());
		QVERIFY(code->mapToGlobal(QPoint()).y() < wave->mapToGlobal(QPoint()).y());
		auto *buttons = wave->findChild<QComboBox *>("waveButtons");
		QVERIFY(buttons && buttons->isVisible());
		auto *tree = wave->findChild<QTreeWidget *>("waveTree");
		QVERIFY(tree && !tree->isVisible());
		auto *radix = wave->findChild<QComboBox *>("waveRadix");
		QVERIFY(radix && radix->isVisible());
		for (auto *action : wave->findChildren<QAction *>())
			if (action->text() == "＋信号") action->trigger();
		QTRY_VERIFY(tree->isVisible());
		wave->findChild<QAction *>("waveHierarchy")->trigger();
		auto *output = w.findChild<QDockWidget *>("issuesDock");
		QVERIFY(output);
		QVERIFY(w.openPath(source));
		const auto count = RunLog::instance().records().size();
		emit code->signalDoubleClicked("clk", code->documentText().indexOf("clk"), false);
		QVERIFY(RunLog::instance().records().size() > count);
		QVERIFY(!output->isVisible() && wave->isVisible());
		auto *logAction = w.findChild<QAction *>("flowLog");
		auto *waveAction = w.findChild<QAction *>("flowReturnWave");
		QVERIFY(logAction && waveAction);
		logAction->trigger();
		QTRY_VERIFY(output->isVisible() && !wave->isVisible() && code->isVisible());
		waveAction->trigger();
		QTRY_VERIFY(!output->isVisible() && wave->isVisible() && code->isVisible());
		output->show();
		QTRY_VERIFY(!wave->isVisible() && code->isVisible());
		output->hide();
		QTRY_VERIFY(wave->isVisible());
		buttons->setCurrentIndex(1);
		wave->addSymbol("clk");
		QTRY_COMPARE(wave->selectedNames(), QStringList{"tb.clk"});
		auto *detach = wave->findChild<QAction *>("waveDetach");
		auto *dock = wave->findChild<QAction *>("waveDock");
		auto *stack = wave->findChild<QAction *>("waveStack");
		QVERIFY(detach && dock && stack);
		const auto original = wave->layoutData();
		detach->trigger();
		QCOMPARE(w.detachedWindowCount(), 1);
		QVERIFY(wave->window() != &w);
		dock->trigger();
		QCOMPARE(w.detachedWindowCount(), 0);
		QCOMPARE(w.editorGroupCount(), 1);
		QVERIFY(wave->window() == &w);
		QVERIFY(w.openPath(source));
		QVERIFY(w.openPathOrWorkspace(path));
		QCOMPARE(w.editorGroupCount(), 2);
		QCOMPARE(wave->layoutData(), original);
		dock->trigger();
		QCOMPARE(w.editorGroupCount(), 1);
		auto *browser = w.findChild<ProjectWaves *>();
		QVERIFY(browser);
		emit browser->openRequested(path);
		QCOMPARE(w.editorGroupCount(), 2);
		stack->trigger();
		QCOMPARE(w.editorGroupCount(), 2);
		QCOMPARE(wave->layoutData(), original);
		QCOMPARE(buttons->currentIndex(), 1);
	}

	void waveformInstanceLocation() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		const auto project = dir.filePath("demo.svedit-project");
		const auto top = dir.filePath("top.sv"), leaf = dir.filePath("leaf.sv");
		const auto path = dir.filePath("tb.vcd");
		QVERIFY(writeFile(project, "-file top.sv\n-file leaf.sv\n-top top\n-doubleClickDrive\n"));
		QVERIFY(writeFile(top, "module top;\nwire data;\nleaf u0(.q(data));\nendmodule\n"));
		QVERIFY(writeFile(leaf, "module leaf(output wire q);\nwire data;\nassign q = data;\nendmodule\n"));
		QVERIFY(writeFile(path, "$timescale 1ns $end\n$scope module tb $end\n$scope module u0 $end\n"
			"$var wire 1 ! data $end\n$upscope $end\n$upscope $end\n$enddefinitions $end\n#0\n0!\n#5\n1!\n"));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openProject(project));
		QVERIFY(w.openPath(top));
		auto *editor = w.currentEditor();
		emit editor->signalDoubleClicked("data", editor->documentText().indexOf("data"), false);
		QCOMPARE(w.currentEditor()->filePath(), leaf);
		QCOMPARE(w.currentEditor()->currentLine(), 2);
		auto *prev = w.findChild<QToolButton *>("driverPrevious");
		QVERIFY(prev && prev->isVisible());
		prev->click();
		QCOMPARE(w.currentEditor()->filePath(), top);
		QCOMPARE(w.currentEditor()->currentLine(), 2);
		QVERIFY(w.openPath(path));
		auto *wave = w.currentEditor()->findChild<svwave::WaveView *>();
		QVERIFY(wave);
		QTRY_VERIFY(wave->ready());
		wave->addSymbol("data");
		QTRY_COMPARE(wave->selectedNames().size(), 1);
		auto *canvas = wave->findChild<QWidget *>("waveCanvas");
		QVERIFY(canvas);
		QTest::mouseDClick(canvas, Qt::LeftButton, {}, QPoint(40, 48));
		QCOMPARE(w.currentEditor()->filePath(), leaf);
		QCOMPARE(w.currentEditor()->selectedText(), QString("data"));
		QVERIFY(wave->isVisible());
	}

	void waveformShortcut() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		const auto path = dir.filePath("test.VCD");
		QVERIFY(writeFile(path, "$timescale 1ns $end\n$scope module tb $end\n"
			"$var wire 1 ! clk $end\n$var wire 1 # data $end\n$upscope $end\n"
			"$enddefinitions $end\n#0\n0!\n1#\n#5\n1!\n0#\n"));
		const auto prep = DocumentService::prepareLoad(path, true);
		QVERIFY(prep.report.ok && prep.raw.isEmpty());
		QCOMPARE(prep.report.bytes, QFileInfo(path).size());
		if (!QFileInfo::exists(QCoreApplication::applicationDirPath()+"/svwave-reader"))
			QSKIP("svwave-reader unavailable");
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		w.activateWindow();
		QVERIFY(w.openPath(path));
		auto wave = w.currentEditor()->findChild<svwave::WaveView *>();
		QVERIFY(wave);
		QVERIFY(!w.currentEditor()->gvimEnabled());
		QTRY_VERIFY(wave->ready());
		w.resize(1180, 760);
		QTRY_COMPARE(wave->parentWidget()->geometry(), w.currentEditor()->viewport()->geometry());
		auto code = dir.filePath("top.v");
		QVERIFY(writeFile(code, "module top;\nwire clk;\nwire data;\nendmodule\n"));
		for (int i = 1; i <= 2; ++i) {
			QVERIFY(w.openPath(code));
			auto editor = w.currentEditor();
			editor->setFocus();
			QTRY_VERIFY(editor->hasFocus());
			editor->setCaretPosition(i, 6);
			if (i == 2) QTest::keyClick(editor, Qt::Key_I);
			QTest::keyClick(editor, Qt::Key_W, Qt::ControlModifier);
			QTRY_COMPARE(int(wave->selectedNames().size()), i);
		}
		QCOMPARE(wave->selectedNames(), (QStringList{"tb.clk", "tb.data"}));
		auto list = wave->findChild<QListWidget *>("waveSignals");
		QVERIFY(list);
		list->itemDoubleClicked(list->item(0));
		QTRY_COMPARE(w.currentEditor()->filePath(), code);
	}

	void waveformSelectionShortcut() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		if (!QFileInfo::exists(QCoreApplication::applicationDirPath()+"/svwave-reader"))
			QSKIP("svwave-reader unavailable");
		const auto wavePath = dir.filePath("batch.vcd");
		QVERIFY(writeFile(wavePath, "$timescale 1ns $end\n$scope module tb $end\n"
			"$var wire 1 ! clk $end\n$var wire 1 # data $end\n$var wire 1 % other $end\n"
			"$upscope $end\n$enddefinitions $end\n#0\n0!\n1#\n0%\n#5\n1!\n0#\n"));
		const auto code = dir.filePath("demo.sv");
		QVERIFY(writeFile(code, "module demo;\nwire clk, data, other;\nassign data = clk & clk; // other\nendmodule\n"));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		w.activateWindow();
		QVERIFY(w.openPath(wavePath));
		auto *wave = w.currentEditor()->findChild<svwave::WaveView *>();
		QVERIFY(wave);
		QTRY_VERIFY(wave->ready());
		QVERIFY(w.openPath(code));
		auto *editor = w.currentEditor();
		editor->setFocus();
		QTRY_VERIFY(editor->hasFocus());
		editor->selectRange(2, 0, 34);
#ifdef Q_OS_MACOS
		QTest::keyClick(editor, Qt::Key_W, Qt::MetaModifier);
#else
		QTest::keyClick(editor, Qt::Key_W, Qt::ControlModifier);
#endif
		QTRY_COMPARE(wave->selectedNames(), (QStringList{"tb.data", "tb.clk"}));
	}

	void timingAndDrawingTabs() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		auto json = svdiag::Wave::examples().first();
		svdiag::Wave wave;
		QVERIFY(wave.parse(json).isEmpty());
		auto timing = dir.filePath("test.wavejson"), diagram = dir.filePath("test.drawio");
		QVERIFY(writeFile(timing, json));
		QVERIFY(writeFile(diagram, wave.drawio()));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(timing));
		auto editor = w.currentEditor();
		auto preview = editor->findChild<MediaPreview *>();
		QVERIFY(preview && preview->findChild<svdiag::Viewer *>()->page());
		preview->toggleSource();
		QVERIFY(preview->isHidden());
		QCOMPARE(editor->documentText().toUtf8(), json);
		preview->toggleSource();
		auto action = preview->findChild<QAction *>("editTiming");
		QVERIFY(action);
		QTimer::singleShot(60, &w, [] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			if (!dialog) return;
			auto *code = dialog->findChild<QPlainTextEdit *>("waveCode");
			auto *buttons = dialog->findChild<QDialogButtonBox *>();
			if (!code || !buttons) { dialog->reject(); return; }
			code->selectAll();
			code->insertPlainText(R"({"signal":[{"name":"test_ready","wave":"01.."}]})");
			buttons->button(QDialogButtonBox::Ok)->click();
		});
		action->trigger();
		QVERIFY(editor->documentText().contains("test_ready"));
		QVERIFY(w.currentDocument()->isDirty());
		editor->send(SCI_UNDO);
		QCOMPARE(editor->documentText().toUtf8(), json);
		QVERIFY(w.openPath(diagram));
		QVERIFY(w.currentEditor()->writeProtected());
		QVERIFY(w.currentEditor()->findChild<svdiag::Viewer *>()->page());
		QVERIFY(DocumentService::binaryPreviewPath("test.drawio.xml"));
		QVERIFY(!DocumentService::binaryPreviewPath("test.xml"));
	}
	void markdownTimingRoundTrip() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		auto path = dir.filePath("wave.md");
		QByteArray raw = "Before $x$\n\n~~~wavedrom\n" + svdiag::Wave::examples().first() +
			"~~~\n\nAfter\n\n~~~wavejson\ninvalid\n~~~\n";
		QVERIFY(writeFile(path, raw));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(path));
		auto reader = w.findChild<QTextEdit *>("markdownText");
		auto *editMode = w.findChild<QAction *>("markdownEdit");
		QVERIFY(reader && reader->isReadOnly() && editMode);
		editMode->trigger();
		QVERIFY(!reader->isReadOnly());
		QVERIFY(reader);
		QTRY_COMPARE(reader->toPlainText().count(QChar::ObjectReplacementCharacter), 2);
		QVERIFY(reader->toPlainText().contains("invalid"));
		reader->setTextCursor(reader->document()->find("After"));
		reader->insertPlainText("Tail");
		QCOMPARE(w.currentEditor()->documentText(), QString::fromUtf8(raw).replace("After", "Tail"));
	}
	void independentDocumentFonts() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.path().toUtf8());
		AppSettings settings;
		const auto han = BundledFont::install().chosenFamily;
		settings.fonts["code"] = {"Ubuntu Mono", han, 0};
		settings.fonts["markdown"] = {"Ubuntu Mono", han, 16};
		settings.fonts["heading"] = {{}, {}, 22};
		settings.fonts["mdCode"] = {"Ubuntu Mono", han, 14};
		settings.fonts["sheet"] = {"Ubuntu Mono", han, 17};
		settings.fonts["output"] = {{}, {}, 15};
		QVERIFY(SettingsStore().save(settings));
		const auto path = dir.filePath("fonts.md");
		const QByteArray source("# Header\n\nBody 中文 **bold** `inline`\n\n```cpp\nint value;\n```\n");
		QVERIFY(writeFile(path,source));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(path));
		QCOMPARE(w.currentEditor()->resolvedFontFamily(), QString("Ubuntu Mono"));
		QCOMPARE(QApplication::font().pointSize(), 12);
		auto *log = w.findChild<QPlainTextEdit *>("logText");
		auto *issues = w.findChild<QTreeWidget *>("issueTree");
		QVERIFY(log && issues);
		QCOMPARE(log->font().pointSize(), 15);
		QCOMPARE(issues->font().pointSize(), 15);
		auto *reader = w.currentEditor()->findChild<QTextEdit *>("markdownText");
		QVERIFY(reader);
		QTRY_VERIFY(reader->toPlainText().contains("Header"));
		auto format = [reader](const QString &text) { return reader->document()->find(text).charFormat(); };
		QCOMPARE(format("Body").fontPointSize(), 16.0);
		QCOMPARE(format("Header").fontPointSize(), 22.0);
		QCOMPARE(format("inline").fontPointSize(), 14.0);
		QCOMPARE(format("value").fontPointSize(), 14.0);
		QCOMPARE(format("inline").font().families().value(0), QString("Ubuntu Mono"));
		QCOMPARE(format("Header").font().pointSize(), 22);
		QVERIFY(format("bold").fontWeight() >= QFont::Bold);
		QCOMPARE(w.currentEditor()->documentText().toUtf8(), source);

		QVERIFY(w.openPath(QFINDTESTDATA("fixtures/registers.xlsx")));
		auto *sheet = w.currentEditor()->findChild<SheetView *>();
		auto *table = w.currentEditor()->findChild<QTableView *>("sheetTable");
		QVERIFY(sheet && table);
		QCOMPARE(table->font().pointSize(), 17);
		auto title = table->model()->index(0,0);
		QVERIFY(title.data(Qt::FontRole).value<QFont>().bold());
		QCOMPARE(title.data(Qt::FontRole).value<QFont>().pointSize(), 17);
		QAction *preferences = nullptr;
		for (auto *action : w.findChildren<QAction *>())
			if (action->shortcut() == QKeySequence("Ctrl+,"))
				preferences = action;
		QVERIFY(preferences);
		QTimer::singleShot(0, &w, [] {
			auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
			if (!dialog)
				return;
			dialog->findChild<QCheckBox *>("useWorkbookFonts")->setChecked(true);
			dialog->findChild<QSpinBox *>("sheetFontSize")->setValue(19);
			dialog->findChild<QSpinBox *>("uiFontSize")->setValue(13);
			dialog->findChild<QSpinBox *>("panelFontSize")->setValue(14);
			dialog->accept();
		});
		preferences->trigger();
		QCOMPARE(table->font().pointSize(), 19);
		QCOMPARE(QApplication::font().pointSize(), 13);
		QCOMPARE(w.currentEditor()->pointSize(), 12);
		QCOMPARE(log->font().pointSize(), 15);
		QVERIFY(SettingsStore().load().useWorkbookFonts);
		QCOMPARE(title.data(Qt::FontRole).value<QFont>().pointSize(), 11);
		QVERIFY(w.currentEditor()->writeProtected());
		const auto csv = dir.filePath("data.csv");
		QVERIFY(writeFile(csv, "signal,name\nA,中文\n"));
		QVERIFY(w.openPath(csv));
		auto *csvTable = w.currentEditor()->findChild<QTableView *>("sheetTable");
		QVERIFY(csvTable);
		QCOMPARE(csvTable->font().pointSize(), 19);
	}
	void workbookReadOnlyAndSheets() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR",dir.filePath("state").toUtf8());
		const auto path = dir.filePath("map.XLSX");
		QVERIFY(QFile::copy(QFINDTESTDATA("fixtures/registers.xlsx"),path));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(path));
		QVERIFY(w.currentEditor()->writeProtected());
		QVERIFY(!w.currentDocument()->save(path,"oops",nullptr,true));
		auto table = w.currentEditor()->findChild<QTableView *>("sheetTable");
		auto tabs = w.currentEditor()->findChild<QTabBar *>("sheetTabs");
		QVERIFY(table && tabs);
		QCOMPARE(tabs->count(),2);
		QCOMPARE(table->columnSpan(0,0),4);
		QCOMPARE(table->rowSpan(2,0),2);
		QCOMPARE(table->model()->index(2,1).data().toString(),QString("ADC_EN"));
		QCOMPARE(table->model()->index(4,2).data().toString(),QString("1"));
		QCOMPARE(table->model()->index(4,2).data(Qt::ToolTipRole).toString(),QString("=SUM(C3:C4)"));
		tabs->setCurrentIndex(1);
		QCOMPARE(table->model()->index(1,0).data().toString(),QString("SCLK"));
		QVERIFY(writeFile(path,"broken"));
		w.checkExternalChanges(true,false);
		QTRY_COMPARE(table->model()->rowCount(),0);
	}
	void csvSourceSearchAndCopy() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR",dir.filePath("state").toUtf8());
		const auto path = dir.filePath("data.csv");
		const QByteArray raw("name,value,note\r\nCLK,10,\"a,b\"\r\nADC,2,\"a\"\"b\nc\"\r\n");
		QVERIFY(writeFile(path,raw));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(path));
		auto table = w.currentEditor()->findChild<QTableView *>("sheetTable");
		auto view = w.currentEditor()->findChild<MediaPreview *>();
		QVERIFY(table && view);
		auto model = table->model();
		QCOMPARE(model->rowCount(),3);
		QCOMPARE(model->index(2,2).data().toString(),QString("a\"b\nc"));
		QCOMPARE(model->index(1,2).data().toString(),QString("a,b"));
		model->sort(1,Qt::AscendingOrder);
		QCOMPARE(model->index(1,0).data().toString(),QString("ADC"));
		QVERIFY(view->focusSearch());
		auto query = view->findChild<QLineEdit *>("sheetQuery");
		query->setText("CLK");
		QTest::keyClick(query,Qt::Key_Return);
		QCOMPARE(table->currentIndex().data().toString(),QString("CLK"));
		for (auto a : view->findChildren<QAction *>()) {
			if (a->text()=="复制" || a->text().startsWith("冻结") || a->text()=="筛选")
				a->trigger();
		}
		QCOMPARE(QApplication::clipboard()->text(),QString("CLK"));
		QCOMPARE(model->rowCount(),2);
		view->toggleSource();
		QVERIFY(view->isHidden());
		w.currentEditor()->setDocumentText("A,B\nCLK,42");
		view->toggleSource();
		QCOMPARE(model->index(1,1).data().toString(),QString("42"));
		QCOMPARE(DocumentService::prepareLoad(path).raw,raw);
		Workbook book;
		QVERIFY(book.load(QByteArray::fromHex("d6d0cec42c31"),true).isEmpty());
		QCOMPARE(book.sheets.first().cells.value(0).text,QString("中文"));
		QVERIFY(!book.load("\"unterminated",true).isEmpty());
	}
	void markdownMathRoundTrip() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR",dir.filePath("state").toUtf8());
		const auto path = dir.filePath("math.md");
		const QByteArray raw("ADC $x^2$ value\n\n$$\n\\frac{a}{b}\n$$\n\nAfter\n\n`$code$`\n\n```sv\n$past$\n```");
		QVERIFY(writeFile(path,raw));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.resize(1240,800);
		w.show();
		QVERIFY(w.openPath(path));
		auto reader = w.findChild<QTextEdit *>("markdownText");
		auto *editMode = w.findChild<QAction *>("markdownEdit");
		QVERIFY(reader && reader->isReadOnly() && editMode);
		editMode->trigger();
		QVERIFY(!reader->isReadOnly());
		QVERIFY(reader);
		QTRY_COMPARE(reader->toPlainText().count(QChar::ObjectReplacementCharacter),2);
		QVERIFY(reader->toPlainText().contains("$code$"));
		QVERIFY(reader->toPlainText().contains("$past$"));
		reader->setTextCursor(reader->document()->find("After"));
		reader->insertPlainText("Tail");
		QCOMPARE(w.currentEditor()->documentText(),QString::fromUtf8(raw).replace("After","Tail"));
		QApplication::processEvents();
		QTextCursor eq(reader->document());
		eq.setPosition(reader->toPlainText().indexOf(QChar::ObjectReplacementCharacter));
		reader->setTextCursor(eq);
		reader->ensureCursorVisible();
		const auto point = reader->cursorRect(eq).center() + QPoint(3,0);
		QVERIFY(reader->viewport()->rect().contains(point));
		QTimer::singleShot(50, reader, [] {
			if (auto dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget())) {
				if (auto input = dialog->findChild<QPlainTextEdit *>())
					input->setPlainText("y^3");
				else
					dialog->setTextValue("y^3");
				dialog->accept();
			}
		});
		QTest::mouseClick(reader->viewport(),Qt::LeftButton,Qt::NoModifier,point);
		QVERIFY(w.currentEditor()->documentText().contains("$y^3$"));
		QString error;
		auto img = renderFormula("\\begin{cases}0 & x<1\\\\1 & x>1\\end{cases}",true,Qt::black,error);
		QVERIFY2(!img.isNull(),qPrintable(error));
		QVERIFY(renderFormula("\\frac{a}",true,Qt::black,error).isNull());
		QVERIFY(!error.isEmpty());
	}
	void pdfSearchAndCopy() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		const QString path = dir.filePath("spec.PDF");
		QVERIFY(writeFile(path, samplePdf()));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(path));
		QVERIFY(w.currentEditor()->writeProtected());
		QVERIFY(w.currentEditor()->documentText().isEmpty());
		auto view = w.currentEditor()->findChild<MediaPreview *>();
		QVERIFY(view);
		auto number = view->findChild<QSpinBox *>("pdfPage");
		QCOMPARE(number->maximum(), 2);
		QCOMPARE(view->findChild<QTreeWidget *>("pdfOutline")->topLevelItem(0)->text(0), QString("Map"));
		QVERIFY(view->focusSearch());
		view->findChild<QLineEdit *>("pdfSearch")->setText("register");
		QTRY_COMPARE(number->value(), 2);
		for (auto a : view->findChildren<QAction *>())
			if (a->text() == "复制")
				a->trigger();
		QCOMPARE(QApplication::clipboard()->text(), QString("Register"));
		QVERIFY(!w.currentDocument()->save(path, "oops", nullptr, true));
		QVERIFY(!w.saveDocumentAsPath(*w.currentDocument(), dir.filePath("copy.txt")));
		QCOMPARE(DocumentService::prepareLoad(path).raw, samplePdf());
		QVERIFY(w.openPath(path));
		QCOMPARE(w.currentEditor()->findChild<MediaPreview *>(), view);
		QCOMPARE(view->pageIndex(), 1);
		view->restorePage(0);
		QCOMPARE(number->value(), 1);
		view->restorePage(42);
		QCOMPARE(number->value(), 2);
	}

	void pngReloadAndProtection() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		const QString path = dir.filePath("wave.png");
		QImage image(80, 40, QImage::Format_RGB32);
		image.fill(Qt::white);
		QVERIFY(image.save(path));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(path));
		auto canvas = w.currentEditor()->findChild<QLabel *>("mediaCanvas");
		QVERIFY(canvas);
		QTRY_VERIFY(canvas->height() > 0 && canvas->width() > canvas->height());
		QVERIFY(image.scaled(40, 120).save(path));
		w.checkExternalChanges(true, false);
		QTRY_VERIFY(canvas->width() < canvas->height());
		QVERIFY(!w.currentDocument()->isDirty());
		DocumentService text;
		QVERIFY(!text.save(path, "oops", nullptr, true));
		QCOMPARE(QImage(path).height(), 120);
	}

	void splitKeepsCodeIntact() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		auto code = dir.filePath("top.sv");
		auto pdf = dir.filePath("manual.pdf");
		QVERIFY(writeFile(code, "module top; endmodule"));
		QVERIFY(writeFile(pdf, samplePdf()));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.resize(1200, 800);
		w.show();
		QVERIFY(w.openPath(code));
		auto editor = w.currentEditor();
		QVERIFY(w.openPath(pdf));
		auto view = w.currentEditor()->findChild<MediaPreview *>();
		QVERIFY(view);
		auto bar = w.primaryTabWidget()->tabBar();
		QVERIFY(QMetaObject::invokeMethod(bar, "transferRequested", Qt::DirectConnection,
			Q_ARG(QTabBar *, bar), Q_ARG(int, 1),
			Q_ARG(QTabBar *, bar), Q_ARG(int, 0), Q_ARG(int, Qt::RightEdge)));
		QCOMPARE(w.editorGroupCount(), 2);
		QTRY_VERIFY(editor->isVisible() && view->isVisible());
		QVERIFY(w.openPath(code));
		QCOMPARE(w.currentEditor(), editor);
		QTest::mouseClick(view->findChild<QLineEdit *>("pdfSearch"), Qt::LeftButton);
		QCOMPARE(QFileInfo(w.currentDocument()->filePath()).canonicalFilePath(), QFileInfo(pdf).canonicalFilePath());
		QVERIFY(!w.findChild<QAction *>("actionSave")->isEnabled());
		QCOMPARE(editor->documentText(), QString("module top; endmodule"));
		QVERIFY(writeFile(pdf, "broken"));
		w.checkExternalChanges(true, false);
		QVERIFY(!view->findChild<QSpinBox *>("pdfPage")->isEnabled());
		QVERIFY(writeFile(pdf, samplePdf()));
		w.checkExternalChanges(true, false);
		QVERIFY(view->findChild<QSpinBox *>("pdfPage")->isEnabled());
	}

	void svgSourceRoundTrip() {
		QTemporaryDir dir;
		qputenv("SVEDIT_STATE_DIR", dir.filePath("state").toUtf8());
		auto path = dir.filePath("diagram.svg");
		QByteArray svg("<svg xmlns='http://www.w3.org/2000/svg' width='60' height='30'>"
			"<rect width='60' height='30' fill='red'/></svg>");
		QVERIFY(writeFile(path, svg));
		MainWindow w;
		w.setRestoreOnStartup(false);
		w.show();
		QVERIFY(w.openPath(path));
		auto editor = w.currentEditor();
		auto canvas = editor->findChild<QLabel *>("mediaCanvas");
		QVERIFY(canvas);
		QTRY_VERIFY(canvas->isVisible() && canvas->width() > canvas->height());
		QCOMPARE(canvas->grab().toImage().pixelColor(1,1), QColor(Qt::red));
		auto mode = w.findChild<QAction *>("svgMode");
		QVERIFY(mode && mode->isVisible());
		mode->trigger();
		QVERIFY(!canvas->isVisible());
		editor->setDocumentText(QString::fromUtf8(svg).replace("red","blue"));
		mode->trigger();
		QTRY_VERIFY(canvas->isVisible());
		QCOMPARE(canvas->grab().toImage().pixelColor(1,1), QColor(Qt::blue));
		QCOMPARE(DocumentService::prepareLoad(path).raw, svg);
	}
};
QTEST_MAIN(MediaTest)
#include "tst_media_preview.moc"
