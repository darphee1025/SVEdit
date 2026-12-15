#include "WaveView.h"
#include <QtTest>
#include <QListWidget>
#include <QInputDialog>
#include <QComboBox>
#include <QLabel>
#include <QAction>
class WaveTest : public QObject {
	Q_OBJECT
  private slots:
	void stress() {
		const QString path = qEnvironmentVariable("SVWAVE_STRESS");
		if (path.isEmpty())
			QSKIP("Optional stress fixture");
		svwave::WaveView view;
		view.resize(1180, 700);
		view.show();
		QElapsedTimer elapsed;
		elapsed.start();
		view.open(path);
		view.addSymbol("stress.data[1023:0]");
		auto list = view.findChild<QListWidget *>();
		QTRY_VERIFY_WITH_TIMEOUT(list->count() == 1 && list->item(0)->text().endsWith("CAFEBABE"), 120000);
		view.grab();
		qInfo() << "First waveform (ms)" << elapsed.elapsed();
	}
	void externalWaveArgument() {
#ifdef Q_OS_UNIX
		QTemporaryDir dir;
		auto log = dir.filePath("arg");
		auto input = dir.filePath("trace wave.fsdb");
		QFile stub(dir.filePath("mock nWave"));
		QVERIFY(stub.open(QIODevice::WriteOnly));
		stub.write("#!/bin/sh\nprintf '%s' \"$1\" > \"$(dirname \"$0\")/arg\"\n");
		stub.close();
		QVERIFY(stub.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
		const auto before = qgetenv("SVEDIT_NWAVE");
		qputenv("SVEDIT_NWAVE", stub.fileName().toUtf8());
		const bool launched = svwave::WaveView::launchNWave(nullptr, input);
		if (before.isNull())
			qunsetenv("SVEDIT_NWAVE");
		else
			qputenv("SVEDIT_NWAVE", before);
		QVERIFY(launched);
		QTRY_COMPARE(QFileInfo(log).size(), qint64(input.toUtf8().size()));
		QFile out(log);
		QVERIFY(out.open(QIODevice::ReadOnly));
		QCOMPARE(out.readAll(), input.toUtf8());
#endif
	}
	void ascendingBusAndUnknownClock() {
		QTemporaryDir dir;
		QFile file(dir.filePath("ascending.vcd"));
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("$timescale 10ps $end\n$scope module top $end\n"
				   "$var wire 4 ! bus [0:3] $end\n$var wire 1 # clk $end\n$upscope $end\n"
				   "$enddefinitions $end\n#0\nb10xz !\n0#\n#1\n1#\n#2\nx#\n#3\n1#\n");
		file.close();
		svwave::WaveView view;
		view.open(file.fileName());
		view.addSymbol("bus");
		auto list = view.findChild<QListWidget *>();
		QTRY_VERIFY(list->count() == 1 && list->item(0)->text().endsWith("X"));
		view.findChild<QAction *>("expandBus")->trigger();
		QCOMPARE(list->count(), 5);
		QVERIFY(list->item(1)->text().contains("bus[0]") && list->item(1)->text().endsWith("1"));
		QVERIFY(list->item(4)->text().contains("bus[3]") &&
				list->item(4)->text().endsWith("z", Qt::CaseInsensitive));
		view.addSymbol("clk");
		QTRY_VERIFY(list->item(5)->text().endsWith("0"));
		QVERIFY(!view.findChild<QLabel *>("waveMeasurement")->text().contains("Hz"));
	}
	void formats_data() {
		QTest::addColumn<QString>("ext");
		QTest::newRow("VCD") << QString("vcd");
		QTest::newRow("FST") << QString("fst");
	}
	void formats() {
		QFETCH(QString, ext);
		svwave::WaveView view;
		view.resize(1100, 650);
		view.show();
		view.open(QFileInfo(QString::fromUtf8(__FILE__)).dir().filePath("test." + ext));
		view.addSymbol("tb.clk");
		view.addSymbol("tb.q[7:0]");
		auto list = view.findChild<QListWidget *>();
		QTRY_COMPARE(list->count(), 2);
		auto canvas = view.findChild<QWidget *>("waveCanvas");
		QVERIFY(canvas);
		QTRY_VERIFY(list->item(1)->text().endsWith("XX"));
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(canvas->width() / 5, 60));
		QTRY_VERIFY(list->item(1)->text().endsWith("55"));
		view.open(view.path());
		QTRY_VERIFY(list->count() == 2 && list->item(1)->text().endsWith("55"));
		list->setCurrentRow(1);
		auto *radix = view.findChild<QComboBox *>("waveRadix");
		QVERIFY(radix);
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(canvas->width() * 3 / 10, 60));
		QTRY_VERIFY(list->item(1)->text().endsWith("AA"));
		auto units = view.findChild<QComboBox *>("waveUnits");
		auto clock = view.findChild<QComboBox *>("waveClock");
		auto measure = view.findChild<QLabel *>("waveMeasurement");
		QVERIFY(units && clock && measure);
		units->setCurrentText("ns");
		auto paths = view.findChild<QAction *>("waveFullPaths");
		QVERIFY(paths && !paths->isChecked());
		QVERIFY(!list->item(1)->text().contains("tb.") && list->item(1)->text().contains("q[7:0]"));
		QCOMPARE(list->item(1)->toolTip(), QString("tb.q[7:0]"));
		paths->trigger();
		QVERIFY(list->item(1)->text().contains("tb.q[7:0]"));
		clock->setCurrentText("tb.clk");
		QTRY_VERIFY(measure->text().contains("10 ns") && measure->text().contains("100 MHz") &&
					measure->text().contains("50%"));
		radix->setCurrentIndex(4);
		QVERIFY(list->item(1)->text().endsWith("252"));
		auto expand = view.findChild<QAction *>("expandBus");
		QVERIFY(expand);
		expand->trigger();
		QCOMPARE(list->count(), 10);
		QVERIFY(list->item(2)->text().contains("q[7]") && list->item(2)->text().endsWith("1"));
		QVERIFY(list->item(9)->text().contains("q[0]") && list->item(9)->text().endsWith("0"));
		auto saved = view.layoutData();
		paths->trigger();
		expand->trigger();
		QCOMPARE(list->count(), 2);
		units->setCurrentIndex(0);
		radix->setCurrentIndex(0);
		clock->setCurrentIndex(0);
		QVERIFY(view.applyLayout(saved));
		QVERIFY(paths->isChecked());
		QTRY_VERIFY(list->count() == 10 && list->item(1)->text().endsWith("252"));
		QCOMPARE(units->currentText(), QString("ns"));
		QCOMPARE(clock->currentText(), QString("tb.clk"));
		list->setCurrentRow(0);
		QCOMPARE(radix->currentIndex(), 0);
		list->setCurrentRow(1);
		QCOMPARE(radix->currentIndex(), 4);
		expand->trigger();
		radix->setCurrentIndex(3);
		QVERIFY(list->item(1)->text().endsWith("-86"));
		radix->setCurrentIndex(2);
		QVERIFY(list->item(1)->text().endsWith("170"));
		radix->setCurrentIndex(1);
		QVERIFY(list->item(1)->text().endsWith("10101010"));
		radix->setCurrentIndex(0);
		QTest::mouseClick(canvas, Qt::LeftButton, Qt::NoModifier, QPoint(canvas->width() / 2, 60));
		QTRY_VERIFY(list->item(1)->text().endsWith("ZZ"));
		QTimer::singleShot(0, &view, [] {
			auto *dialog = qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
			if (dialog) {
				dialog->setTextValue("tb.u0.q[7:0]");
				dialog->accept();
			}
		});
		view.addSymbol("q");
		QCOMPARE(view.selectedNames().last(), QString("tb.u0.q[7:0]"));
	}
};
QTEST_MAIN(WaveTest)
#include "test.moc"
