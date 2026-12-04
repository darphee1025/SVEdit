#include "app/NavigationHistory.h"

#include <QtTest>

using namespace svedit;

class TestNavigationHistory : public QObject {
	Q_OBJECT

private:
	static NavigationPoint point(const QString &file, int line, int column = 0) {
		NavigationPoint p;
		p.file = file;
		p.line = line;
		p.column = column;
		return p;
	}

private slots:
	void recordsAndNavigates() {
		NavigationHistory history;
		history.record(point(QStringLiteral("/a.sv"), 1));
		history.record(point(QStringLiteral("/a.sv"), 4));
		history.record(point(QStringLiteral("/b.sv"), 2));
		QCOMPARE(history.size(), 3);
		QVERIFY(history.canGoBack());
		QVERIFY(!history.canGoForward());
		QCOMPARE(history.back().line, 4);
		QCOMPARE(history.back().line, 1);
		QVERIFY(!history.canGoBack());
		QCOMPARE(history.forward().line, 4);
		QCOMPARE(history.forward().file, QStringLiteral("/b.sv"));
		QVERIFY(!history.canGoForward());
	}

	void ignoresConsecutiveDuplicate() {
		NavigationHistory history;
		history.record(point(QStringLiteral("/a.sv"), 1, 2));
		history.record(point(QStringLiteral("/a.sv"), 1, 2));
		QCOMPARE(history.size(), 1);
	}

	void truncatesForwardBranch() {
		NavigationHistory history;
		history.record(point(QStringLiteral("/a.sv"), 1));
		history.record(point(QStringLiteral("/a.sv"), 2));
		history.record(point(QStringLiteral("/a.sv"), 3));
		history.back();
		history.back();
		history.record(point(QStringLiteral("/b.sv"), 9));
		QCOMPARE(history.size(), 2);
		QVERIFY(!history.canGoForward());
		QCOMPARE(history.back().line, 1);
	}

	void capsAtTwoHundredEntries() {
		NavigationHistory history;
		for (int i = 0; i < 205; ++i)
			history.record(point(QStringLiteral("/a.sv"), i));
		QCOMPARE(history.size(), 200);
		QCOMPARE(history.maxEntries(), 200);
		int line = 0;
		bool first = true;
		while (history.canGoBack()) {
			line = history.back().line;
			first = false;
		}
		QVERIFY(!first);
		QCOMPARE(line, 5); // 最旧的 0..4 被丢弃
	}
};

QTEST_MAIN(TestNavigationHistory)
#include "tst_navigation_history.moc"
