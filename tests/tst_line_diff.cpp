#include "analysis/LineDiff.h"

#include <QtTest>

using svedit::analysis::CommentMode;
using svedit::analysis::CommentStyle;
using svedit::analysis::DiffHunk;
using svedit::analysis::DiffLineKind;
using svedit::analysis::DiffOptions;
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

	// 差异块按文档顺序给出起止，供对比窗口的跳转、连接带与滚动对齐使用。
	void hunksListEveryChangeInOrder() {
		const auto result = diffLines(QStringLiteral("a\nold1\nb\nold2\nc\n"),
			QStringLiteral("a\nnew1\nb\nnew2\nc\n"));
		QCOMPARE(result.hunks.size(), 2);
		QCOMPARE(result.hunks.at(0).leftStart, 1);
		QCOMPARE(result.hunks.at(0).leftCount, 1);
		QCOMPARE(result.hunks.at(0).rightStart, 1);
		QCOMPARE(result.hunks.at(0).rightCount, 1);
		QVERIFY(!result.hunks.at(0).ignored);
		QCOMPARE(result.hunks.at(1).leftStart, 3);
		QCOMPARE(result.hunks.at(1).rightStart, 3);
		// 末尾纯插入：目标侧计数为 0。
		const auto tail = diffLines(QStringLiteral("a\nb\n"), QStringLiteral("a\nb\nc\nd\n"));
		QCOMPARE(tail.hunks.size(), 1);
		QCOMPARE(tail.hunks.at(0).leftStart, 2);
		QCOMPARE(tail.hunks.at(0).leftCount, 0);
		QCOMPARE(tail.hunks.at(0).rightCount, 2);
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

	// 忽略空白时按归一化后的行求最优对齐：只有空白不同的行照常与对侧配对，
	// 不会因为旁边有真实改动就被一起报成差异。
	void ignoreWhitespaceAlignsNormalizedLinesNextToRealChanges() {
		DiffOptions options;
		options.ignoreWhitespace = true;
		const auto result = diffLines(QStringLiteral("A\nB \n"), QStringLiteral("A \nA\nB\n"), options);
		QCOMPARE(result.leftOnly, 0);
		QCOMPARE(result.rightOnly, 1);
		QVERIFY(result.right.at(1) == DiffLineKind::RightOnly);
		QVERIFY(result.left.at(1) == DiffLineKind::Unchanged);
	}

	// 注释三态的默认值是「不忽略注释」：结果与不带注释选项时完全一致。
	void commentModeKeepMatchesPlainDiff() {
		const QString left = QStringLiteral("// header\nmodule top;\n  logic a; // one\nendmodule\n");
		const QString right = QStringLiteral("// header2\nmodule top;\n  logic a; // two\nendmodule\n");
		DiffOptions options;
		options.commentMode = CommentMode::Keep;
		const auto plain = diffLines(left, right);
		const auto keep = diffLines(left, right, options);
		QCOMPARE(keep.leftOnly, plain.leftOnly);
		QCOMPARE(keep.rightOnly, plain.rightOnly);
		QCOMPARE(keep.hunks.size(), plain.hunks.size());
		QCOMPARE(keep.ignoredLines, 0);
		QVERIFY(!keep.leftSkipped.contains(true));
		QVERIFY(!keep.leftIgnored.contains(true));
		QVERIFY(!keep.rightIgnored.contains(true));
	}

	// 仅忽略文件头的注释：第一段代码之前的注释不算差异；文件头之外照常。
	void headerOnlyIgnoresLeadingComments() {
		const QString left = QStringLiteral(
			"//  ALU top\n"
			"//  v1.2 2026-11-28\n"
			"//  Copyright ACME\n"
			"//\n"
			"\n"
			"module alu (\n"
			"  input logic clk,\n"
			"  assign y = a + b;   // add\n"
			"  // TODO: pipeline\n"
			"  assign z = 1'b0;\n"
			"endmodule\n");
		const QString right = QStringLiteral(
			"//  ALU top\n"
			"//  v1.3 2026-12-04\n"
			"\n"
			"module alu (\n"
			"  input logic clk,\n"
			"  assign y = a + b;   // sum\n"
			"  assign z = 1'b0;\n"
			"endmodule\n");
		DiffOptions options;
		options.commentMode = CommentMode::HeaderOnly;
		const auto result = diffLines(left, right, options);
		// 文件头：左侧第 1–3 行与右侧第 1 行文字不同 → 已忽略；第 0 行两边相同。
		for (int line : {1, 2, 3})
			QVERIFY2(result.leftIgnored.at(line), qPrintable(QStringLiteral("左侧第 %1 行应标记为已忽略").arg(line)));
		QVERIFY(result.rightIgnored.at(1));
		QVERIFY(!result.leftIgnored.at(0));
		QVERIFY(!result.leftSkipped.at(4)); // 空行与对侧的空行配对，不是被跳过的注释行
		QVERIFY(!result.leftSkipped.at(8)); // 第一段代码之后的注释不属于文件头
		// 文件头之外照常：行尾注释与整行注释的改动仍是差异。
		QCOMPARE(result.leftOnly, 2);
		QCOMPARE(result.rightOnly, 1);
		QVERIFY(result.left.at(7) == DiffLineKind::LeftOnly);
		QVERIFY(result.right.at(5) == DiffLineKind::RightOnly);
		QCOMPARE(result.ignoredLines, 4);
		// 差异块：先是只含被忽略注释的块，再是真实改动。
		QCOMPARE(result.hunks.size(), 2);
		QVERIFY(result.hunks.at(0).ignored);
		QCOMPARE(result.hunks.at(0).leftCount, 4);
		QCOMPARE(result.hunks.at(0).rightCount, 2);
		QVERIFY(!result.hunks.at(1).ignored);
		QCOMPARE(result.hunks.at(1).leftStart, 7);
		QCOMPARE(result.hunks.at(1).rightStart, 5);
	}

	// 忽略全部注释：文件头、行尾注释、整行注释都不算差异，只剩代码改动。
	void allCommentsIgnoresInlineAndStandaloneComments() {
		const QString left = QStringLiteral(
			"//  ALU top\n"
			"//  v1.2 2026-11-28\n"
			"\n"
			"module alu (\n"
			"  assign y = a + b;   // add\n"
			"  // TODO: pipeline\n"
			"  assign zero = (a == b);\n"
			"endmodule\n");
		const QString right = QStringLiteral(
			"//  ALU top\n"
			"//  v1.3 2026-12-04\n"
			"\n"
			"module alu (\n"
			"  assign y = a + b;   // sum\n"
			"  assign zero = (a[7:0] == b[7:0]);\n"
			"endmodule\n");
		DiffOptions options;
		options.commentMode = CommentMode::All;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 1);
		QCOMPARE(result.rightOnly, 1);
		// 被忽略的注释行：左侧 1 + 右侧 1（文件头）+ 左右各 1（行尾注释）+ 左侧 1（TODO）。
		QCOMPARE(result.ignoredLines, 5);
		QVERIFY(result.leftIgnored.at(4) && result.rightIgnored.at(4));
		QVERIFY(result.leftSkipped.at(5));
		QVERIFY(result.leftIgnored.at(5));
		QVERIFY(result.left.at(6) == DiffLineKind::LeftOnly);
		QVERIFY(result.right.at(5) == DiffLineKind::RightOnly);
		// TODO 注释行与真实改动相邻，同属一个普通差异块。
		QCOMPARE(result.hunks.size(), 2);
		QVERIFY(result.hunks.at(0).ignored);
		QVERIFY(!result.hunks.at(1).ignored);
		QCOMPARE(result.hunks.at(1).leftStart, 5);
		QCOMPARE(result.hunks.at(1).leftCount, 2);
		QCOMPARE(result.hunks.at(1).rightStart, 5);
		QCOMPARE(result.hunks.at(1).rightCount, 1);
	}

	// 代码相同、只有行尾或块注释文字不同：不算差异，只标「已忽略」。
	void allCommentsTreatsEqualCodeWithDifferentCommentsAsIgnored() {
		const QString left = QStringLiteral(
			"  assign a = 1; // one\n"
			"  /* block */ assign b = 2;\n"
			"  assign c = 3;\n");
		const QString right = QStringLiteral(
			"  assign a = 1; // 1\n"
			"  /* BLOCK */ assign b = 2;\n"
			"  assign c = 3;\n");
		DiffOptions options;
		options.commentMode = CommentMode::All;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 0);
		QCOMPARE(result.rightOnly, 0);
		QCOMPARE(result.ignoredLines, 4);
		QVERIFY(result.hunks.isEmpty());
		QVERIFY(!result.leftIgnored.at(2));
		// 不忽略注释时，这两行是普通差异。
		const auto keep = diffLines(left, right);
		QCOMPARE(keep.leftOnly, 2);
		QCOMPARE(keep.rightOnly, 2);
	}

	// 字符串里的 // 与 /* 不是注释：字符串内容的不同是真实差异。
	void commentMarkersInsideStringsAreCode() {
		const QString left = QStringLiteral(
			"  s = \"http://x/*y\";\n"
			"  t = 1;\n");
		const QString right = QStringLiteral(
			"  s = \"http://z/*y\";\n"
			"  t = 1;\n");
		DiffOptions options;
		options.commentMode = CommentMode::All;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 1);
		QCOMPARE(result.rightOnly, 1);
		QCOMPARE(result.ignoredLines, 0);
	}

	// 脚本类语言用 # 注释：行首或空白之后的 # 才是注释，${#a}、'a#b' 里的不算。
	void hashCommentsFollowWhitespaceRule() {
		const QString left = QStringLiteral(
			"#!/bin/bash\n"
			"# build script\n"
			"SRCS=\"a.v b.v\"  # sources\n"
			"echo ${#SRCS}\n"
			"echo 'a#b'\n"
			"run\n");
		const QString right = QStringLiteral(
			"#!/bin/bash\n"
			"# BUILD SCRIPT\n"
			"SRCS=\"a.v b.v\"  # source files\n"
			"echo ${#OTHER}\n"
			"echo 'a#c'\n"
			"run\n");
		DiffOptions options;
		options.commentMode = CommentMode::All;
		options.commentStyle = CommentStyle::Hash;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 2);
		QCOMPARE(result.rightOnly, 2);
		QVERIFY(result.left.at(3) == DiffLineKind::LeftOnly);
		QVERIFY(result.left.at(4) == DiffLineKind::LeftOnly);
		QCOMPARE(result.ignoredLines, 4);
		QVERIFY(result.leftIgnored.at(1) && result.rightIgnored.at(1));
		QVERIFY(result.leftIgnored.at(2) && result.rightIgnored.at(2));
		QVERIFY(!result.leftIgnored.at(0)); // 两侧相同的注释不算差异
	}

	// Tcl 的 # 只在命令起始位置才是注释。
	void tclCommentsOnlyAtCommandStart() {
		const QString left = QStringLiteral(
			"# comment\n"
			"puts #foo\n"
			"set x 1;# trailing\n");
		const QString right = QStringLiteral(
			"# COMMENT\n"
			"puts #bar\n"
			"set x 1;# other\n");
		DiffOptions options;
		options.commentMode = CommentMode::All;
		options.commentStyle = CommentStyle::Tcl;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 1);
		QCOMPARE(result.rightOnly, 1);
		QCOMPARE(result.ignoredLines, 4);
	}

	// 不识别注释的语言（纯文本、日志）：注释模式不起作用。
	void commentModesDoNothingWithoutCommentStyle() {
		const QString left = QStringLiteral("# a\nx 1\n");
		const QString right = QStringLiteral("# b\nx 1\n");
		DiffOptions options;
		options.commentMode = CommentMode::All;
		options.commentStyle = CommentStyle::None;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 1);
		QCOMPARE(result.rightOnly, 1);
		QCOMPARE(result.ignoredLines, 0);
	}

	// 块注释跨行时，注释占用的每一行都是「仅注释行」；代码部分照常比较。
	void blockCommentsSpanningLinesAreSkippedPerLine() {
		const QString left = QStringLiteral(
			"/*\n"
			" * header block\n"
			" */\n"
			"module m;\n"
			"endmodule\n");
		const QString right = QStringLiteral(
			"/*\n"
			" * HEADER BLOCK\n"
			" * second line\n"
			" */\n"
			"module m;\n"
			"endmodule\n");
		DiffOptions options;
		options.commentMode = CommentMode::All;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 0);
		QCOMPARE(result.rightOnly, 0);
		QCOMPARE(result.leftSkipped.count(true), 3);
		QCOMPARE(result.rightSkipped.count(true), 4);
		QCOMPARE(result.ignoredLines, 3); // 左侧 1 行、右侧 2 行文字不同
		QCOMPARE(result.hunks.size(), 1);
		QVERIFY(result.hunks.at(0).ignored);
		// 滚动对齐需要用到这个块：左侧第 3 行之后的代码对应右侧第 4 行之后。
		QCOMPARE(result.hunks.at(0).leftStart, 0);
		QCOMPARE(result.hunks.at(0).leftCount, 3);
		QCOMPARE(result.hunks.at(0).rightCount, 4);
	}

	// 忽略注释时「这里空了一行」与「这里多了一行注释」是同一件事：
	// 纯空白行与对侧没配上的注释行配对，两边都只标「已忽略」，不计入处数。
	void blankLinesPairWithUnmatchedComments() {
		DiffOptions options;
		options.commentMode = CommentMode::All;
		const auto result = diffLines(QStringLiteral("a;\n\nb;\n"),
			QStringLiteral("a;\n// note\nb;\n"), options);
		QCOMPARE(result.leftOnly, 0);
		QCOMPARE(result.rightOnly, 0);
		QCOMPARE(result.ignoredLines, 2);
		QVERIFY(result.leftSkipped.at(1));
		QVERIFY(result.leftIgnored.at(1));
		QVERIFY(result.left.at(1) == DiffLineKind::Unchanged);
		QVERIFY(result.rightSkipped.at(1));
		QVERIFY(result.rightIgnored.at(1));
		QCOMPARE(result.hunks.size(), 1);
		QVERIFY(result.hunks.at(0).ignored);
		// 反方向同样成立：注释行在左、空白行在右。
		const auto mirrored = diffLines(QStringLiteral("a;\n// note\nb;\n"),
			QStringLiteral("a;\n\nb;\n"), options);
		QCOMPARE(mirrored.leftOnly, 0);
		QCOMPARE(mirrored.rightOnly, 0);
		QCOMPARE(mirrored.ignoredLines, 2);
		QVERIFY(mirrored.rightSkipped.at(1) && mirrored.rightIgnored.at(1));
		QVERIFY(mirrored.leftIgnored.at(1));
		// 不忽略注释时仍是真实差异。
		const auto keep = diffLines(QStringLiteral("a;\n\nb;\n"),
			QStringLiteral("a;\n// note\nb;\n"));
		QCOMPARE(keep.leftOnly, 1);
		QCOMPARE(keep.rightOnly, 1);
	}

	// 配对只在「空白行 ↔ 注释行」之间发生：空白行对面没有注释行时照常算差异。
	void blankLinesWithoutMatchingCommentStayDifferences() {
		DiffOptions options;
		options.commentMode = CommentMode::All;
		const auto nothing = diffLines(QStringLiteral("a;\n\nb;\n"), QStringLiteral("a;\nb;\n"), options);
		QCOMPARE(nothing.leftOnly, 1);
		QCOMPARE(nothing.rightOnly, 0);
		QVERIFY(!nothing.leftSkipped.at(1));
		QVERIFY(nothing.left.at(1) == DiffLineKind::LeftOnly);
		QCOMPARE(nothing.ignoredLines, 0);
		// 两侧都是空白行、只是行数不同：多出来的那一行仍算差异。
		const auto both = diffLines(QStringLiteral("a;\n\n\nb;\n"), QStringLiteral("a;\n\nb;\n"), options);
		QCOMPARE(both.leftOnly, 1);
		QCOMPARE(both.rightOnly, 0);
		QVERIFY(!both.leftIgnored.contains(true));
	}

	// 空白行与注释行配对后，即使旁边还有真实改动，同一块里也只剩真实改动计入处数。
	void pairedBlankLinesNextToRealChangesKeepTheRealChange() {
		DiffOptions options;
		options.commentMode = CommentMode::All;
		const auto result = diffLines(QStringLiteral("a;\n\nb;\n"),
			QStringLiteral("a;\n// note\nc;\n"), options);
		QCOMPARE(result.leftOnly, 1);
		QCOMPARE(result.rightOnly, 1);
		QCOMPARE(result.ignoredLines, 2);
		QVERIFY(result.leftIgnored.at(1) && result.leftSkipped.at(1));
		QVERIFY(result.left.at(2) == DiffLineKind::LeftOnly);
		QVERIFY(result.right.at(2) == DiffLineKind::RightOnly);
		QCOMPARE(result.hunks.size(), 1);
		QVERIFY(!result.hunks.at(0).ignored);
	}

	// 仅忽略文件头注释时，只有文件头里的空白行参与配对；代码之后的空白行照常算差异。
	void headerOnlyPairsBlankLinesInsideTheHeaderOnly() {
		const QString left = QStringLiteral("// h\n\nmodule m;\nendmodule\n");
		const QString right = QStringLiteral("// h\n// extra\nmodule m;\nendmodule\n");
		DiffOptions options;
		options.commentMode = CommentMode::HeaderOnly;
		const auto result = diffLines(left, right, options);
		QCOMPARE(result.leftOnly, 0);
		QCOMPARE(result.rightOnly, 0);
		QCOMPARE(result.ignoredLines, 2);
		QVERIFY(result.leftSkipped.at(1) && result.leftIgnored.at(1));
		QVERIFY(result.rightIgnored.at(1));

		const QString bodyLeft = QStringLiteral("module m;\n\nendmodule\n");
		const QString bodyRight = QStringLiteral("module m;\n// note\nendmodule\n");
		const auto body = diffLines(bodyLeft, bodyRight, options);
		QCOMPARE(body.leftOnly, 1);
		QCOMPARE(body.rightOnly, 1);
		QCOMPARE(body.ignoredLines, 0);
		QVERIFY(!body.leftSkipped.at(1));
	}
};

QTEST_MAIN(TestLineDiff)
#include "tst_line_diff.moc"
