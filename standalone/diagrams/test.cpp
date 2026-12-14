#include "Diagram.h"
#include <QtTest>
#include <QTableWidget>
#include <QPlainTextEdit>
using namespace svdiag;
class Diagrams : public QObject {
	Q_OBJECT
  private slots:
	void roundtrip() {
		auto examples = Wave::examples();
		QVERIFY(examples.size() >= 18);
		for (auto data : examples) {
			Wave wave;
			QVERIFY(wave.parse(data).isEmpty());
			QCOMPARE(wave.json(), data);
			QVector<Page> pages;
			QVERIFY(readDiagram(wave.drawio(), pages).isEmpty());
			QCOMPARE(pages.size(), 1);
			auto p = pages.first();
			QVERIFY(p.warnings.isEmpty());
			QVERIFY(p.shapes.size() > 5);
			QCOMPARE(embeddedWave(p.svg(data)), data);
			QCOMPARE(embeddedWave(png(p.raster(), data)), data);
		}
	}
	void compressedPages() {
		QByteArray model =
			R"(<mxGraphModel><root><mxCell id="0"/><mxCell id="1" parent="0"/><mxCell id="g" parent="1" style="group" vertex="1"><mxGeometry x="20" y="40" width="120" height="90"/></mxCell><mxCell id="a" parent="g" value="时钟" vertex="1"><mxGeometry x="5" y="6" width="55" height="30"/></mxCell></root></mxGraphModel>)";
		QVector<Page> pages;
		QVERIFY(readDiagram("<mxfile><diagram>" + model + "</diagram><diagram>" +
								compressed(model.toPercentEncoding()) + "</diagram></mxfile>",
							pages)
					.isEmpty());
		QCOMPARE(pages.size(), 2);
		QCOMPARE(pages.last().shapes.last().rect.topLeft(), QPointF(25, 46));
		QCOMPARE(pages.last().shapes.last().label, QString("时钟"));
		QVERIFY(!readDiagram("<mxfile><diagram>broken</diagram></mxfile>", pages).isEmpty());
		QVERIFY(!readDiagram("<!DOCTYPE x><x/>", pages).isEmpty());
	}
	void paintAndUndo() {
		WaveEditor editor;
		editor.resize(1050, 720);
		editor.show();
		QTest::qWait(60);
		auto grid = editor.findChild<QTableWidget *>("waveGrid");
		QVERIFY(grid);
		auto before = editor.bytes();
		auto cell = grid->visualItemRect(grid->item(1, 0)).center();
		QTest::mouseClick(grid->viewport(), Qt::LeftButton, Qt::NoModifier, cell);
		QVERIFY(editor.bytes() != before);
		QTest::keySequence(grid, QKeySequence::Undo);
		QCOMPARE(editor.bytes(), before);
		auto code = editor.findChild<QPlainTextEdit *>();
		code->selectAll();
		code->insertPlainText("broken");
		QVERIFY(!editor.apply());
	}
	void rtl() {
		Wave wave;
		QVERIFY(wave.parse(Wave::fromRtl("input logic clk, output reg [7:0] dout")).isEmpty());
		QCOMPARE(wave.rows.size(), 2);
		QCOMPARE(wave.rows.last().name(), QString("dout[7:0]"));
	}
};
QTEST_MAIN(Diagrams)
#include "test.moc"
