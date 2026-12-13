#include "app/MainWindow.h"
#include "app/MediaPreview.h"
#include "doc/DocumentService.h"
#include "editor/EditorView.h"
#include <QAction>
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
