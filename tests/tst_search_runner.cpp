// 后台搜索执行器测试：结果回主线程、可取消、重复发起不并发。
#include "search/SearchRunner.h"

#include <QDir>
#include <QFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using svedit::ScanReport;
using svedit::SearchOptions;
using svedit::SearchRunner;

namespace {

void write(const QString &path, const QByteArray &content) {
	QFile file(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(content);
		file.close();
	}
}

SearchOptions patternLiteral(const QString &pattern) {
	SearchOptions options;
	options.pattern = pattern;
	return options;
}

} // namespace

class TestSearchRunner : public QObject {
	Q_OBJECT

private slots:
	void emitsReportOnMainThread() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		write(QDir(dir.path()).filePath(QStringLiteral("top.sv")), "module top;\nendmodule\n");

		SearchRunner runner;
		QSignalSpy spy(&runner, &SearchRunner::reportReady);
		QVERIFY(spy.isValid());

		runner.start(dir.path(), patternLiteral(QStringLiteral("endmodule")), {});
		QCOMPARE(runner.isRunning(), true);
		QVERIFY(spy.wait(5000));
		QCOMPARE(runner.isRunning(), false);

		const auto arguments = spy.takeFirst();
		const ScanReport report = arguments.at(0).value<ScanReport>();
		QCOMPARE(report.matches.size(), 1);
		QVERIFY(report.error.isEmpty());
	}

	void startFilesScansOnlyListedFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString b = QDir(dir.path()).filePath(QStringLiteral("b.sv"));
		write(a, "module a; endmodule\n");
		write(b, "module b; endmodule\n");
		write(QDir(dir.path()).filePath(QStringLiteral("not-listed.sv")), "endmodule\n");

		SearchRunner runner;
		QSignalSpy spy(&runner, &SearchRunner::reportReady);
		runner.startFiles({ a, b }, patternLiteral(QStringLiteral("endmodule")), {});
		QVERIFY(spy.wait(5000));
		const ScanReport report = spy.takeFirst().at(0).value<ScanReport>();
		QCOMPARE(report.matches.size(), 2);
		QCOMPARE(report.filesScanned, 2);
	}

	void cancelStopsWork() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		for (int i = 0; i < 200; ++i)
			write(QDir(dir.path()).filePath(QStringLiteral("f%1.sv").arg(i)), "module m;\nendmodule\n");

		SearchRunner runner;
		QSignalSpy spy(&runner, &SearchRunner::reportReady);
		runner.start(dir.path(), patternLiteral(QStringLiteral("endmodule")), {});
		runner.cancel();
		QVERIFY(spy.wait(5000));

		const ScanReport report = spy.takeFirst().at(0).value<ScanReport>();
		QCOMPARE(report.cancelled, true);
	}

	void restartingCancelsPreviousRun() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		write(QDir(dir.path()).filePath(QStringLiteral("a.sv")), "module a;\n");

		SearchRunner runner;
		QSignalSpy spy(&runner, &SearchRunner::reportReady);
		runner.start(dir.path(), patternLiteral(QStringLiteral("module")), {});
		runner.start(dir.path(), patternLiteral(QStringLiteral("nothing_matches_here")), {});
		QVERIFY(spy.wait(5000));
		// 至少收到一次结果；不允许并发跑两个扫描
		QCOMPARE(runner.isRunning(), false);
	}

	void rapidRestartKeepsRunningStateUntilCurrentScanReports() {
		// 旧线程的过期回执不得清掉新扫描的状态：连续 start 后 isRunning
		// 必须保持 true 直到当前扫描回报，之后仍能取消/收到结果。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		for (int i = 0; i < 100; ++i)
			write(QDir(dir.path()).filePath(QStringLiteral("f%1.sv").arg(i)), "module m;\nendmodule\n");

		SearchRunner runner;
		QSignalSpy spy(&runner, &SearchRunner::reportReady);
		runner.start(dir.path(), patternLiteral(QStringLiteral("module")), {});
		runner.start(dir.path(), patternLiteral(QStringLiteral("endmodule")), {});
		QCOMPARE(runner.isRunning(), true);
		runner.cancel();
		QVERIFY(spy.wait(5000));
		QCOMPARE(runner.isRunning(), false);
		// 只收到当前（被取消）扫描的回报，过期回执被丢弃且不再触发信号
		QCOMPARE(spy.count(), 1);
	}

	void destructorDuringScanIsSafe() {
		// 扫描进行中析构：取消标志由线程持有，wait 干净返回后对象销毁不悬空。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		for (int i = 0; i < 400; ++i)
			write(QDir(dir.path()).filePath(QStringLiteral("f%1.sv").arg(i)),
				"module m;\nendmodule\n");

		{
			SearchRunner runner;
			runner.start(dir.path(), patternLiteral(QStringLiteral("module")), {});
		} // 未等结果直接析构
		QVERIFY(true); // 到达这里即没有崩溃
	}
};

QTEST_GUILESS_MAIN(TestSearchRunner)
#include "tst_search_runner.moc"
