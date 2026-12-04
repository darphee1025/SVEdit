// 搜索替换核心逻辑测试：字面量/正则/大小写/整词、UTF-8 列语义、
// 工作目录扫描的跳过与边界、取消、内存内容优先。
#include "search/SearchModel.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include <atomic>
#include <algorithm>

using svedit::ReplaceOutcome;
using svedit::ScanReport;
using svedit::SearchModel;
using svedit::SearchOptions;

namespace {

void writeText(const QString &path, const QByteArray &content) {
	QFile file(path);
	if (file.open(QIODevice::WriteOnly)) {
		file.write(content);
		file.close();
	}
}

SearchOptions literal(const QString &pattern) {
	SearchOptions options;
	options.pattern = pattern;
	return options;
}

} // namespace

class TestSearchModel : public QObject {
	Q_OBJECT

private slots:
	void findsLiteralMatches() {
		const QString text = QStringLiteral("assign clk = clk;\nlogic clks;\n");
		const auto matches = SearchModel::findInText(QStringLiteral("m.sv"), text, literal(QStringLiteral("clk")));
		QCOMPARE(matches.size(), 3); // 字面量是子串匹配，clks 中的 clk 同样命中
		QCOMPARE(matches[0].line, 0);
		QCOMPARE(matches[0].column, 7);
		QCOMPARE(matches[0].length, 3);
		QCOMPARE(matches[2].line, 1);
	}

	void wholeWordSkipsLongerIdentifiers() {
		SearchOptions options = literal(QStringLiteral("clk"));
		options.wholeWord = true;
		const QString text = QStringLiteral("assign clk = clks;\n");
		const auto matches = SearchModel::findInText(QStringLiteral("m.sv"), text, options);
		QCOMPARE(matches.size(), 1);
		QCOMPARE(matches[0].column, 7);
	}

	void caseSensitivityIsHonoured() {
		const QString text = QStringLiteral("CLK clk Clk\n");

		SearchOptions insensitive = literal(QStringLiteral("clk"));
		QCOMPARE(SearchModel::findInText(QStringLiteral("m.sv"), text, insensitive).size(), 3);

		SearchOptions sensitive = insensitive;
		sensitive.caseSensitive = true;
		QCOMPARE(SearchModel::findInText(QStringLiteral("m.sv"), text, sensitive).size(), 1);
	}

	void columnsUseUtf8Bytes() {
		const QString text = QStringLiteral("// 中文 clk\n"); // "// " 3 字节 + 中文 6 字节 + 空格 1 字节
		const auto matches = SearchModel::findInText(QStringLiteral("m.sv"), text, literal(QStringLiteral("clk")));
		QCOMPARE(matches.size(), 1);
		QCOMPARE(matches[0].column, 10);
	}

	void regexReplacementExpandsCaptureGroups() {
		SearchOptions options;
		options.pattern = QStringLiteral("(\\w+)\\s*<=\\s*(\\w+)");
		options.useRegex = true;
		const QString text = QStringLiteral("a <= b;\n  c <= d;\n");

		const auto outcome = SearchModel::replaceInText(text, options, QStringLiteral("$2 -> $1"));
		QCOMPARE(outcome.replaced, 2);
		QVERIFY(outcome.error.isEmpty());
		QCOMPARE(outcome.newText, QStringLiteral("b -> a;\n  d -> c;\n"));
	}

	void literalReplacementIsVerbatim() {
		SearchOptions options = literal(QStringLiteral("clk"));
		const QString text = QStringLiteral("clk clk\n");
		const auto outcome = SearchModel::replaceInText(text, options, QStringLiteral("$1"));
		QCOMPARE(outcome.replaced, 2);
		QCOMPARE(outcome.newText, QStringLiteral("$1 $1\n")); // 字面量模式不解释 $1
	}

	void invalidRegexReportsError() {
		SearchOptions options;
		options.pattern = QStringLiteral("module(");
		options.useRegex = true;
		const auto outcome = SearchModel::replaceInText(QStringLiteral("x\n"), options, QStringLiteral("y"));
		QCOMPARE(outcome.replaced, 0);
		QVERIFY(outcome.error.contains(QStringLiteral("正则表达式无效")));

		// 扫描路径同样必须给出错误而不是崩溃
		std::atomic_bool cancel { false };
		const ScanReport report = SearchModel::scanDirectory(QStringLiteral("/"), options, {}, cancel);
		QVERIFY(report.error.contains(QStringLiteral("正则表达式无效")));
	}

	void zeroWidthMatchesAreNotReplaced() {
		SearchOptions options;
		options.pattern = QStringLiteral("x*");
		options.useRegex = true;
		const QString text = QStringLiteral("abc\n");
		const auto outcome = SearchModel::replaceInText(text, options, QStringLiteral("-"));
		QCOMPARE(outcome.replaced, 0);
		QCOMPARE(outcome.newText, text); // 不破坏原文
		QVERIFY(outcome.error.contains(QStringLiteral("空字符串")));
	}

	void emptyPatternIsRejected() {
		const auto matches = SearchModel::findInText(QStringLiteral("m.sv"), QStringLiteral("abc"), literal(QString()));
		QCOMPARE(matches.size(), 0);
		const auto outcome = SearchModel::replaceInText(QStringLiteral("abc"), literal(QString()), QStringLiteral("x"));
		QVERIFY(outcome.error.contains(QStringLiteral("为空")));
	}

	void maxMatchesTruncates() {
		SearchOptions options = literal(QStringLiteral("a"));
		options.maxMatches = 3;
		const QString text = QStringLiteral("a a a a a a\n");
		const auto matches = SearchModel::findInText(QStringLiteral("m.sv"), text, options);
		QCOMPARE(matches.size(), 3);
	}

	void scansProjectTreeWithSkips() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		QDir().mkpath(root + QStringLiteral("/rtl/sub"));
		QDir().mkpath(root + QStringLiteral("/sim"));
		QDir().mkpath(root + QStringLiteral("/.git"));

		writeText(root + QStringLiteral("/rtl/top.sv"), "module top;\nendmodule\n");
		writeText(root + QStringLiteral("/rtl/sub/leaf.sv"), "module leaf;\nendmodule\n");
		writeText(root + QStringLiteral("/sim/dump.sv"), "module top;\n");   // 排除目录
		writeText(root + QStringLiteral("/.git/x.sv"), "module top;\n");     // 隐藏目录
		writeText(root + QStringLiteral("/rtl/notes.txt"), "module top;\n"); // 不匹配包含模式
		writeText(root + QStringLiteral("/rtl/binary.sv"), QByteArray("module \xFF\xFE top;\n")); // 非 UTF-8

		std::atomic_bool cancel { false };
		// 用 endmodule 而不是 module：字面量匹配是子串匹配，module 会命中 endmodule
		const ScanReport report = SearchModel::scanDirectory(root, literal(QStringLiteral("endmodule")), {}, cancel);

		QCOMPARE(report.matches.size(), 2);
		QVERIFY(!report.error.isEmpty() == false);
		QVERIFY2(std::any_of(report.skipped.begin(), report.skipped.end(), [](const QString &s) {
			return s.contains(QStringLiteral("非 UTF-8"));
		}), qPrintable(report.skipped.join(QLatin1Char('|'))));
		QVERIFY(std::none_of(report.matches.begin(), report.matches.end(), [](const svedit::SearchMatch &m) {
			return m.filePath.contains(QStringLiteral("/sim/")) || m.filePath.contains(QStringLiteral("/.git/"));
		}));
	}

	void selectionRangeLimitsMatches() {
		const QString text = QStringLiteral("module a;\nmodule b;\nmodule c;\n");
		const auto all = SearchModel::findInText(QStringLiteral("m"), text, literal(QStringLiteral("module")));
		QCOMPARE(all.size(), 3);

		// 只覆盖第二行：字节区间 [10, 16)
		const int line1Start = static_cast<int>(QStringLiteral("module a;\n").toUtf8().size());
		QCOMPARE(line1Start, 10);
		const auto inside = SearchModel::findInText(QStringLiteral("m"), text,
			literal(QStringLiteral("module")), line1Start, line1Start + 6);
		QCOMPARE(inside.size(), 1);
		QCOMPARE(inside[0].line, 1);

		// 命中跨越选区右边界时不收（整段命中必须在范围内）
		const auto straddling = SearchModel::findInText(QStringLiteral("m"), text,
			literal(QStringLiteral("module")), line1Start, line1Start + 5);
		QCOMPARE(straddling.size(), 0);
	}

	void selectionRangeUsesByteOffsetsForUtf8() {
		const QString text = QStringLiteral("// 中文 module\nmodule\n");
		const int firstLineBytes = static_cast<int>(QStringLiteral("// 中文 module\n").toUtf8().size());
		const auto inside = SearchModel::findInText(QStringLiteral("m"), text,
			literal(QStringLiteral("module")), 0, firstLineBytes);
		QCOMPARE(inside.size(), 1);
		QCOMPARE(inside[0].line, 0);
	}

	void replacementSupportsDollarAndBackslashBackrefs() {
		SearchOptions options;
		options.pattern = QStringLiteral("(\\w+)_(\\w+)");
		options.useRegex = true;
		const QString text = QStringLiteral("foo_bar baz_qux");

		ReplaceOutcome out = SearchModel::replaceInText(text, options, QStringLiteral("$2_$1"));
		QCOMPARE(out.error, QString());
		QCOMPARE(out.replaced, 2);
		QCOMPARE(out.newText, QStringLiteral("bar_foo qux_baz"));

		// 两种引用语法等价；文档里写清以免用户以为只有一种
		out = SearchModel::replaceInText(text, options, QStringLiteral("\\2_\\1"));
		QCOMPARE(out.newText, QStringLiteral("bar_foo qux_baz"));
	}

	void regexDialectSupportsWordBoundaryAndLookahead() {
		SearchOptions options;
		options.useRegex = true;
		options.pattern = QStringLiteral("\\bfoo(?=_)"); // 词边界 + 前瞻（PCRE 方言）
		const auto matches = SearchModel::findInText(QStringLiteral("m"),
			QStringLiteral("foo_bar foo"), options);
		QCOMPARE(matches.size(), 1);
		QCOMPARE(matches[0].column, 0);
	}

	void openDocumentsOverrideDiskContent() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString file = QDir(root).filePath(QStringLiteral("a.sv"));
		writeText(file, "module disk_name;\n");

		QHash<QString, QString> openDocs;
		openDocs.insert(QFileInfo(file).canonicalFilePath(), QStringLiteral("module memory_name;\n"));

		std::atomic_bool cancel { false };
		const ScanReport diskOnly = SearchModel::scanDirectory(root, literal(QStringLiteral("disk_name")), openDocs, cancel);
		QCOMPARE(diskOnly.matches.size(), 0); // 内存版本已改名，磁盘版本不得参与

		const ScanReport memoryHit = SearchModel::scanDirectory(root, literal(QStringLiteral("memory_name")), openDocs, cancel);
		QCOMPARE(memoryHit.matches.size(), 1);
		QCOMPARE(memoryHit.matches[0].fromMemory, true);
	}

	void symlinkOutsideRootIsSkipped() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString outside = QDir(dir.path()).filePath(QStringLiteral("../%1_outside.sv").arg(QFileInfo(dir.path()).fileName()));
		const QString outsideCanonical = QFileInfo(outside).absoluteFilePath();
		writeText(outsideCanonical, "module outside;\n");

		QFile::link(outsideCanonical, QDir(root).filePath(QStringLiteral("link_out.sv")));

		std::atomic_bool cancel { false };
		const ScanReport report = SearchModel::scanDirectory(root, literal(QStringLiteral("module")), {}, cancel);
		QVERIFY2(std::any_of(report.skipped.begin(), report.skipped.end(), [](const QString &s) {
			return s.contains(QStringLiteral("工作目录之外"));
		}), qPrintable(QStringLiteral("skipped=%1 matches=%2").arg(report.skipped.join(QLatin1Char('|')))
			.arg(report.matches.size())));
		QCOMPARE(report.matches.size(), 0);
		QFile::remove(outsideCanonical);
	}

	void directorySymlinkLoopTerminates() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		QDir().mkpath(root + QStringLiteral("/rtl"));
		writeText(root + QStringLiteral("/rtl/a.sv"), "module a;\n");
		QFile::link(root + QStringLiteral("/rtl"), root + QStringLiteral("/rtl/loop"));

		std::atomic_bool cancel { false };
		const ScanReport report = SearchModel::scanDirectory(root, literal(QStringLiteral("module")), {}, cancel);
		QCOMPARE(report.matches.size(), 1); // 循环链接不得导致重复或卡死
	}

	void cancelStopsScan() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		for (int i = 0; i < 50; ++i)
			writeText(QDir(root).filePath(QStringLiteral("f%1.sv").arg(i)), "module m;\n");

		std::atomic_bool cancel { true };
		const ScanReport report = SearchModel::scanDirectory(root, literal(QStringLiteral("module")), {}, cancel);
		QCOMPARE(report.cancelled, true);
	}

	void globFiltering() {
		QStringList globs { QStringLiteral("*.sv"), QStringLiteral("*.v") };
		QCOMPARE(SearchModel::matchesGlob(QStringLiteral("top.sv"), globs), true);
		QCOMPARE(SearchModel::matchesGlob(QStringLiteral("top.vh"), globs), false);
		QCOMPARE(SearchModel::matchesGlob(QStringLiteral("anything"), {}), true);
	}

	void globRequiresFullFileNameMatch() {
		// Qt 5.15 的 wildcard 转换不锚定，必须显式加 \A..\z：
		// `a.v.bak`、`x.sv.orig` 不能被 `*.v` / `*.sv` 命中。
		const QStringList globs { QStringLiteral("*.v"), QStringLiteral("*.sv") };
		QCOMPARE(SearchModel::matchesGlob(QStringLiteral("a.v.bak"), globs), false);
		QCOMPARE(SearchModel::matchesGlob(QStringLiteral("x.sv.orig"), globs), false);
		QCOMPARE(SearchModel::matchesGlob(QStringLiteral("top.sv"), globs), true);
		QCOMPARE(SearchModel::matchesGlob(QStringLiteral("top.v"), globs), true);
	}

	void wholeWordAllowsPunctuationEdges() {
		// `\b` 包裹对以标点开头/结尾的模式永远 0 命中；环视只约束两侧不是单词字符。
		SearchOptions options;
		options.pattern = QStringLiteral("--flag");
		options.wholeWord = true;
		const QVector<svedit::SearchMatch> matches = SearchModel::findInText(
			QStringLiteral("cmd.sv"), QStringLiteral("run --flag now\nplain\n"), options);
		QCOMPARE(matches.size(), 1);
	}

	void symlinkedWorkspaceRootIsScanned() {
		// root 本身含符号链接分量时也必须照常扫描：
		// canonical 目标与非 canonical root 前缀永远对不上会静默 0 命中。
		QTemporaryDir real;
		QVERIFY(real.isValid());
		writeText(QDir(real.path()).filePath(QStringLiteral("a.sv")), "module a;\nendmodule\n");
		QTemporaryDir link;
		QVERIFY(link.isValid());
		const QString linkedRoot = QDir(link.path()).filePath(QStringLiteral("ws"));
		if (!QFile::link(real.path(), linkedRoot))
			QSKIP("当前环境不能创建符号链接");

		std::atomic_bool cancel { false };
		const ScanReport report = SearchModel::scanDirectory(linkedRoot,
			literal(QStringLiteral("endmodule")), {}, cancel);
		QCOMPARE(report.matches.size(), 1);
	}

	void confirmedEditsIgnoreNewOrChangedOccurrences() {
		// 后台扫描后用户继续编辑：新出现的命中和被改动的行都不能进入替换。
		const SearchOptions options = literal(QStringLiteral("foo"));
		const QString scannedText = QStringLiteral("foo\nbar\nfoo\n");
		const QVector<svedit::SearchMatch> scanned = SearchModel::findInText(
			QStringLiteral("a.sv"), scannedText, options);
		QCOMPARE(scanned.size(), 2);

		const QString edited = QStringLiteral("foo\nnew foo\nfoo changed\n");
		const ReplaceOutcome outcome = SearchModel::replaceInText(edited, options,
			QStringLiteral("X"));
		QCOMPARE(outcome.replaced, 3);
		const QVector<svedit::SearchEdit> confirmed = SearchModel::filterEditsToScan(
			outcome.edits, edited, scanned);
		QCOMPARE(confirmed.size(), 1);
		QCOMPARE(confirmed.first().line, 0);
	}

	void scansOnlyExplicitFileList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString b = QDir(dir.path()).filePath(QStringLiteral("b.sv"));
		const QString outside = QDir(dir.path()).filePath(QStringLiteral("outside.sv"));
		writeText(a, "foo\nfoo\n");
		writeText(b, "foo\n");
		writeText(outside, "foo\n");

		std::atomic_bool cancel { false };
		QHash<QString, QString> memory;
		memory.insert(QFileInfo(a).canonicalFilePath(), QStringLiteral("foo\nfoo\n"));
		const ScanReport report = SearchModel::scanFiles({ a, b }, literal(QStringLiteral("foo")),
			memory, cancel);
		QCOMPARE(report.matches.size(), 3);
		QCOMPARE(report.filesScanned, 2);
		QVERIFY(report.error.isEmpty());
		for (const svedit::SearchMatch &match : report.matches) {
			QVERIFY(match.filePath == QFileInfo(a).canonicalFilePath()
				|| match.filePath == QFileInfo(b).canonicalFilePath());
			if (match.filePath == QFileInfo(a).canonicalFilePath())
				QVERIFY(match.fromMemory);
		}
	}

	void scanFilesReportsMissingAndNonUtf8() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString missing = QDir(dir.path()).filePath(QStringLiteral("missing.sv"));
		const QString binary = QDir(dir.path()).filePath(QStringLiteral("bin.sv"));
		writeText(binary, QByteArray::fromHex("fffe00"));
		std::atomic_bool cancel { false };
		const ScanReport report = SearchModel::scanFiles({ missing, binary },
			literal(QStringLiteral("foo")), {}, cancel);
		QCOMPARE(report.matches.size(), 0);
		QCOMPARE(report.skipped.size(), 2);
	}

	void expandsEscapesInPatternAndReplacement() {
		SearchOptions options;
		options.pattern = QStringLiteral("a\\tb\\x41");
		options.useEscapes = true;
		const QString text = QStringLiteral("a\tbA\na tbA\n");
		const QVector<svedit::SearchMatch> matches = SearchModel::findInText(
			QStringLiteral("m.sv"), text, options);
		QCOMPARE(matches.size(), 1);
		QCOMPARE(matches.first().column, 0);

		const ReplaceOutcome outcome = SearchModel::replaceInText(text, options,
			QStringLiteral("x\\ty"));
		QCOMPARE(outcome.replaced, 1);
		QCOMPARE(outcome.newText, QStringLiteral("x\ty\na tbA\n"));
	}

	void expandsNewlineAcrossLines() {
		SearchOptions options;
		options.pattern = QStringLiteral("foo\\nbar");
		options.useEscapes = true;
		const QString text = QStringLiteral("foo\nbar\nfoo\nbaz\n");
		const QVector<svedit::SearchMatch> matches = SearchModel::findInText(
			QStringLiteral("m.sv"), text, options);
		QCOMPARE(matches.size(), 1);
		QCOMPARE(matches.first().line, 0);
		QCOMPARE(matches.first().column, 0);
		QCOMPARE(matches.first().length, 7);

		const ReplaceOutcome outcome = SearchModel::replaceInText(text, options,
			QStringLiteral("X"));
		QCOMPARE(outcome.replaced, 1);
		QCOMPARE(outcome.newText, QStringLiteral("X\nfoo\nbaz\n"));
		QCOMPARE(outcome.edits.first().line, 0);
		QCOMPARE(outcome.edits.first().length, 7);
	}

	void multilineLiteralUsesUtf8ByteLength() {
		SearchOptions options;
		options.pattern = QStringLiteral("中文\\n行");
		options.useEscapes = true;
		const QString text = QStringLiteral("中文\n行\n");
		const QVector<svedit::SearchMatch> matches = SearchModel::findInText(
			QStringLiteral("m.sv"), text, options);
		QCOMPARE(matches.size(), 1);
		QCOMPARE(matches.first().line, 0);
		QCOMPARE(matches.first().column, 0);
		QCOMPARE(matches.first().length,
			QStringLiteral("中文\n行").toUtf8().size());
		const ReplaceOutcome outcome = SearchModel::replaceInText(text, options,
			QStringLiteral("X"));
		QCOMPARE(outcome.replaced, 1);
		QCOMPARE(outcome.newText, QStringLiteral("X\n"));
	}

	void multilineLiteralAcceptsCrlf() {
		SearchOptions options;
		options.pattern = QStringLiteral("foo\\nbar");
		options.useEscapes = true;
		const QString text = QStringLiteral("foo\r\nbar\r\n");
		const QVector<svedit::SearchMatch> matches = SearchModel::findInText(
			QStringLiteral("m.sv"), text, options);
		QCOMPARE(matches.size(), 1);
		QCOMPARE(matches.first().line, 0);
		QCOMPARE(matches.first().column, 0);
		QCOMPARE(matches.first().length, 8);

		const ReplaceOutcome outcome = SearchModel::replaceInText(text, options,
			QStringLiteral("X"));
		QCOMPARE(outcome.replaced, 1);
		QCOMPARE(outcome.newText, QStringLiteral("X\r\n"));
	}

	void honorsRecursiveAndHiddenDirectoryOptions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		QVERIFY(QDir(root).mkpath(QStringLiteral("sub")));
		QVERIFY(QDir(root).mkpath(QStringLiteral(".hidden")));
		writeText(QDir(root).filePath(QStringLiteral("top.sv")), "module top; endmodule\n");
		writeText(QDir(root).filePath(QStringLiteral("sub/nested.sv")), "module nested; endmodule\n");
		writeText(QDir(root).filePath(QStringLiteral(".hidden/secret.sv")), "module secret; endmodule\n");

		std::atomic_bool cancel { false };
		SearchOptions options = literal(QStringLiteral("module"));
		const ScanReport nested = SearchModel::scanDirectory(root, options, {}, cancel);
		QCOMPARE(nested.filesScanned, 2);

		options.recursive = false;
		const ScanReport topOnly = SearchModel::scanDirectory(root, options, {}, cancel);
		QCOMPARE(topOnly.filesScanned, 1);

		options.includeHidden = true;
		options.recursive = true;
		const ScanReport withHidden = SearchModel::scanDirectory(root, options, {}, cancel);
		QCOMPARE(withHidden.filesScanned, 3);
	}

	void confirmedEditsNormalizeCrlfAndBom() {
		// 磁盘扫描保留 CRLF 的 '\r' 与首行 BOM，编辑器内存文本没有；
		// 位置/行文本归一化后仍应确认同一处命中。
		const SearchOptions options = literal(QStringLiteral("foo"));
		const QString scannedText = QString(QChar(0xFEFF))
			+ QStringLiteral("foo\r\nbar\r\n");
		const QVector<svedit::SearchMatch> scanned = SearchModel::findInText(
			QStringLiteral("a.sv"), scannedText, options);
		QCOMPARE(scanned.size(), 1);

		const QString current = QStringLiteral("foo\nbar\n");
		const ReplaceOutcome outcome = SearchModel::replaceInText(current, options,
			QStringLiteral("X"));
		QCOMPARE(outcome.replaced, 1);
		const QVector<svedit::SearchEdit> confirmed = SearchModel::filterEditsToScan(
			outcome.edits, current, scanned);
		QCOMPARE(confirmed.size(), 1);
		QCOMPARE(confirmed.first().line, 0);
		QCOMPARE(confirmed.first().column, 0);
	}
};

QTEST_GUILESS_MAIN(TestSearchModel)
#include "tst_search_model.moc"
