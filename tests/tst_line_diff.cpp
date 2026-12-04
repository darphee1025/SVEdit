#include "analysis/LineDiff.h"

#include <QtTest>

using svedit::analysis::DiffLineKind;
using svedit::analysis::diffLines;

class TestLineDiff : public QObject {
	Q_OBJECT

private slots:
	void equalFilesHaveNoDifferences() {
		const auto result = diffLines(QStringLiteral("a\nb\n"), QStringLiteral("a\nb\n"));
		QCOMPARE(result.left.size(), 3);
		QCOMPARE(result.right.size(), 3);
		QCOMPARE(result.leftOnly, 0);
		QCOMPARE(result.rightOnly, 0);
		QVERIFY(result.left.at(0) == DiffLineKind::Unchanged);
	}

	void insertionOnlyMarksRightSide() {
		const auto result = diffLines(QStringLiteral("a\nc\n"), QStringLiteral("a\nb\nc\n"));
		QCOMPARE(result.leftOnly, 0);
		QCOMPARE(result.rightOnly, 1);
		QVERIFY(result.left.at(0) == DiffLineKind::Unchanged);
		QVERIFY(result.left.at(1) == DiffLineKind::Unchanged);
		QVERIFY(result.right.at(1) == DiffLineKind::RightOnly);
		QVERIFY(result.right.at(2) == DiffLineKind::Unchanged);
	}

	void replacementMarksBothSides() {
		const auto result = diffLines(QStringLiteral("a\nold\nc\n"), QStringLiteral("a\nnew\nc\n"));
		QCOMPARE(result.leftOnly, 1);
		QCOMPARE(result.rightOnly, 1);
		QVERIFY(result.left.at(1) == DiffLineKind::LeftOnly);
		QVERIFY(result.right.at(1) == DiffLineKind::RightOnly);
	}

	// 忽略空白：缩进/对齐/行内空格差异不算行差异；真正的字面变化仍能识别。
	void ignoreWhitespaceTreatsSpacingAsEqual() {
		const QString left = QStringLiteral("  wire a = b + c;\n\tassign d = e;\n");
		const QString right = QStringLiteral("wire a=b+c;\nassign d = e ;\n");
		svedit::analysis::DiffOptions options;
		options.ignoreWhitespace = true;
		const auto ignored = diffLines(left, right, options);
		QCOMPARE(ignored.leftOnly, 0);
		QCOMPARE(ignored.rightOnly, 0);
		const auto strict = diffLines(left, right);
		QCOMPARE(strict.leftOnly, 2);
		QCOMPARE(strict.rightOnly, 2);

		const auto changed = diffLines(QStringLiteral("  wire a;\n"),
			QStringLiteral(" wire b;\n"), options);
		QCOMPARE(changed.leftOnly, 1);
		QCOMPARE(changed.rightOnly, 1);

		// CRLF 与 LF 的差异也属于空白差异。
		const auto endings = diffLines(QStringLiteral("a\r\nb\r\n"),
			QStringLiteral("a\nb\n"), options);
		QCOMPARE(endings.leftOnly, 0);
		QCOMPARE(endings.rightOnly, 0);
	}
};

QTEST_MAIN(TestLineDiff)
#include "tst_line_diff.moc"
