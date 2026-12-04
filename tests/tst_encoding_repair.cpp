// 非 UTF-8 坏字节扫描与修复：只处理主体为 UTF-8 的零星坏字节。
#include "doc/EncodingRepair.h"

#include <QByteArray>
#include <QString>
#include <QtTest>

using svedit::EncodingIssue;
using svedit::EncodingRepairEdit;
using svedit::EncodingRepairResult;
using svedit::repairInvalidUtf8;
using svedit::scanInvalidUtf8;

namespace {

QVector<EncodingRepairEdit> editsFor(const QVector<EncodingIssue> &issues,
	const QString &replacement) {
	QVector<EncodingRepairEdit> edits;
	for (const EncodingIssue &issue : issues)
		edits.append({issue.byteOffset, issue.byteLength, replacement});
	return edits;
}

} // namespace

class TestEncodingRepair : public QObject {
	Q_OBJECT

private slots:
	void scansTheRealWorldPattern() {
		QByteArray data = "module top;\n";
		data += "  // 8-PEL; 8+5\x81" "1\n";
		data += "  // 4-PEL; 4+7\x81" "1\n";
		data += "  // 注释正常\n";
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		QCOMPARE(issues.size(), 2);
		QCOMPARE(issues.at(0).line, 2);
		QCOMPARE(issues.at(0).byteLength, 1);
		QCOMPARE(issues.at(0).bytes, QByteArray("\x81"));
		QVERIFY(issues.at(0).context.contains(QStringLiteral("[0x81]")));
		QCOMPARE(issues.at(1).line, 3);
		QVERIFY(issues.at(1).byteOffset > issues.at(0).byteOffset);
	}

	void validUtf8HasNoIssues() {
		QCOMPARE(scanInvalidUtf8(QByteArray("module top;\n// 中文注释\n")).size(), 0);
		QCOMPARE(scanInvalidUtf8(QByteArray("a\r\nb\r\n")).size(), 0);
		QCOMPARE(scanInvalidUtf8(QByteArray()).size(), 0);
	}

	void groupsTruncatedSequenceWithItsContinuations() {
		const QByteArray data("ab\xE4\xB8" "cd");
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		QCOMPARE(issues.size(), 1);
		QCOMPARE(issues.at(0).byteOffset, 2);
		QCOMPARE(issues.at(0).byteLength, 2);
		QCOMPARE(issues.at(0).bytes, QByteArray("\xE4\xB8"));
	}

	void stopsAtInvalidContinuation() {
		const QByteArray data("a\xE4" "A\x80" "b");
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		QCOMPARE(issues.size(), 2);
		QCOMPARE(issues.at(0).byteOffset, 1);
		QCOMPARE(issues.at(0).byteLength, 1);
		QCOMPARE(issues.at(1).byteOffset, 3);
		QCOMPARE(issues.at(1).byteLength, 1);
	}

	void reportsLineNumbersForCrLfAndLoneCr() {
		const QByteArray data("a\r\nb\rc\x81" "d");
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		QCOMPARE(issues.size(), 1);
		QCOMPARE(issues.at(0).line, 3);
		QCOMPARE(issues.at(0).column, 2);
	}

	void repairsWithReplacementText() {
		const QByteArray data("a\x81" "b\x82" "c");
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		QCOMPARE(issues.size(), 2);
		const EncodingRepairResult result = repairInvalidUtf8(data,
			{{issues.at(0).byteOffset, issues.at(0).byteLength, QStringLiteral("×")},
				{issues.at(1).byteOffset, issues.at(1).byteLength, QStringLiteral("?")}});
		QVERIFY2(result.ok, qPrintable(result.error));
		QCOMPARE(result.bytes, QByteArray("a×b?c"));
		QCOMPARE(scanInvalidUtf8(result.bytes).size(), 0);
	}

	void repairsByDeleting() {
		const QByteArray data("abc\x81" "def");
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		const EncodingRepairResult result = repairInvalidUtf8(data,
			editsFor(issues, QString()));
		QVERIFY2(result.ok, qPrintable(result.error));
		QCOMPARE(result.bytes, QByteArray("abcdef"));
	}

	void rejectsEditsThatDoNotMatchIssues() {
		const QByteArray data("a\x81" "b");
		EncodingRepairResult result = repairInvalidUtf8(data,
			{{1, 1, QStringLiteral("?")}, {1, 1, QStringLiteral("x")}});
		QVERIFY(!result.ok);
		result = repairInvalidUtf8(data, {{0, 1, QStringLiteral("?")}});
		QVERIFY(!result.ok);
		result = repairInvalidUtf8(data, {{1, 0, QStringLiteral("?")}});
		QVERIFY(!result.ok);
	}

	void rejectsNulReplacement() {
		const QByteArray data("a\x81" "b");
		const EncodingRepairResult result = repairInvalidUtf8(data,
			{{1, 1, QString(QChar(0))}});
		QVERIFY(!result.ok);
		QVERIFY(result.error.contains(QStringLiteral("NUL")));
	}

	void longLineKeepsMarkerVisible() {
		QByteArray data(300, 'x');
		data += "\x81";
		data += QByteArray(300, 'y');
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		QCOMPARE(issues.size(), 1);
		QVERIFY(issues.at(0).context.contains(QStringLiteral("[0x81]")));
		QVERIFY(issues.at(0).context.startsWith(QStringLiteral("…")));
		QVERIFY(issues.at(0).context.endsWith(QStringLiteral("…")));
	}

	void truncatesHugeIssueLists() {
		QByteArray data;
		for (int i = 0; i < 10; ++i) {
			data += 'a';
			data += '\x81';
		}
		bool truncated = false;
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data, &truncated, 3);
		QVERIFY(truncated);
		QCOMPARE(issues.size(), 3);
		QVERIFY(scanInvalidUtf8(QByteArray("abc"), &truncated).isEmpty());
		QVERIFY(!truncated);
	}

	void repairsTruncatedSequenceAsOneSpan() {
		const QByteArray data("ab\xE4\xB8" "cd");
		const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
		const EncodingRepairResult result = repairInvalidUtf8(data,
			editsFor(issues, QStringLiteral("中")));
		QVERIFY2(result.ok, qPrintable(result.error));
		QCOMPARE(result.bytes, QByteArray("ab中cd"));
	}
};

QTEST_GUILESS_MAIN(TestEncodingRepair)
#include "tst_encoding_repair.moc"
