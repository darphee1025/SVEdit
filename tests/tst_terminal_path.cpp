// 终端路径识别：cwd/项目根解析、行列、引号与转义、URL 拒绝、宽字符列映射。
// 纯逻辑表驱动测试，不创建窗口。
#include "terminal/TerminalPath.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest>

using svedit::TerminalPathHit;
using svedit::TerminalPathKind;
using svedit::detectTerminalPath;
using svedit::detectTerminalPathAtText;
using svedit::detectTerminalPathInText;
using svedit::terminalPathCommandBases;

namespace {

QStringList cellsOf(const QString &text)
{
	QStringList cells;
	for (const QChar ch : text)
		cells.append(QString(ch));
	return cells;
}

int cellOfSubstring(const QString &text, const QString &needle, int extra = 0)
{
	const int index = static_cast<int>(text.indexOf(needle));
	return index < 0 ? -1 : index + extra;
}

bool writeFile(const QString &path, const QByteArray &contents = "module top;\n")
{
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly))
		return false;
	file.write(contents);
	return true;
}

QString canonicalOf(const QString &path)
{
	const QFileInfo info(path);
	const QString canonical = info.canonicalFilePath();
	return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

} // namespace

class TestTerminalPath : public QObject {
	Q_OBJECT

private slots:
	void relativePathWithLineAndColumn() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("rtl/top.sv"));
		QVERIFY(writeFile(file));
		const QString line = QStringLiteral("error: ./rtl/top.sv:12:3: bad thing");
		const QStringList cells = cellsOf(line);
		const TerminalPathHit hit = detectTerminalPath(cells, QStringList(),
			cellOfSubstring(line, QStringLiteral("top.sv")), dir.path(), QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.kind, TerminalPathKind::File);
		QCOMPARE(hit.absolute, canonicalOf(file));
		QCOMPARE(hit.line, 12);
		QCOMPARE(hit.column, 3);
		// 复制路径用原始写法（不含行列与尾随冒号），tooltip 才显示绝对路径。
		QCOMPARE(hit.raw, QStringLiteral("./rtl/top.sv"));
		QCOMPARE(hit.cellStart, cellOfSubstring(line, QStringLiteral("./rtl")));
		// 下划线覆盖整个 token（含尾随冒号：token 以空白为界）。
		QCOMPARE(hit.cellEnd, cellOfSubstring(line, QStringLiteral(": bad")));
	}

	void absolutePathAndHomeDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		QVERIFY(writeFile(file));
		const QString line = file;
		const TerminalPathHit hit = detectTerminalPath(cellsOf(line), QStringList(),
			3, dir.path(), QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.absolute, canonicalOf(file));
		QCOMPARE(hit.line, 0);
		const TerminalPathHit home = detectTerminalPath(cellsOf(QStringLiteral("~")),
			QStringList(), 0, QString(), QString());
		QVERIFY(home.isValid());
		QCOMPARE(home.kind, TerminalPathKind::Directory);
		QCOMPARE(home.absolute, canonicalOf(QDir::homePath()));
	}

	void cwdWinsOverProjectRootAndRootFallbackIsUnique() {
		QTemporaryDir cwdDir;
		QTemporaryDir rootDir;
		QVERIFY(cwdDir.isValid() && rootDir.isValid());
		const QString rootFile = QDir(rootDir.path()).filePath(
			QStringLiteral("src/chip.sv"));
		QVERIFY(writeFile(rootFile));
		const QString line = QStringLiteral("reading src/chip.sv");
		const QStringList cells = cellsOf(line);
		const int cursor = cellOfSubstring(line, QStringLiteral("src/chip.sv"), 3);

		const TerminalPathHit viaRoot = detectTerminalPath(cells, QStringList(),
			cursor, cwdDir.path(), rootDir.path());
		QVERIFY(viaRoot.isValid());
		QCOMPARE(viaRoot.absolute, canonicalOf(rootFile));

		const QString cwdFile = QDir(cwdDir.path()).filePath(
			QStringLiteral("src/chip.sv"));
		QVERIFY(writeFile(cwdFile));
		const TerminalPathHit viaCwd = detectTerminalPath(cells, QStringList(),
			cursor, cwdDir.path(), rootDir.path());
		QVERIFY(viaCwd.isValid());
		QCOMPARE(viaCwd.absolute, canonicalOf(cwdFile));
	}

	void projectRootFallbackSkipsAmbiguity() {
		QTemporaryDir cwdDir;
		QTemporaryDir rootDir;
		QVERIFY(cwdDir.isValid() && rootDir.isValid());
		QVERIFY(writeFile(QDir(rootDir.path()).filePath(QStringLiteral("x.sv"))));
		// 同名的字面文件也存在：两个候选都命中项目根 → 不猜。
		QVERIFY(writeFile(QDir(rootDir.path()).filePath(QStringLiteral("x.sv:4"))));
		const QString line = QStringLiteral("see x.sv:4");
		const TerminalPathHit hit = detectTerminalPath(cellsOf(line), QStringList(),
			cellOfSubstring(line, QStringLiteral("x.sv")), cwdDir.path(),
			rootDir.path());
		QVERIFY2(!hit.isValid(), "项目根兜底必须唯一命中");
	}

	void lineColumnSyntaxes() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		QVERIFY(writeFile(file));
		const struct {
			QString token;
			int line;
			int column;
		} cases[] = {
			{QStringLiteral("a.sv:12"), 12, 0},
			{QStringLiteral("a.sv:12:5"), 12, 5},
			{QStringLiteral("a.sv(12,5)"), 12, 5},
			{QStringLiteral("a.sv(12)"), 12, 0},
		};
		for (const auto &testCase : cases) {
			const QString text = QStringLiteral("at ") + testCase.token;
			const TerminalPathHit hit = detectTerminalPath(cellsOf(text),
				QStringList(), 3, dir.path(), QString());
			QVERIFY2(hit.isValid(), qPrintable(testCase.token));
			QCOMPARE(hit.absolute, canonicalOf(file));
			QCOMPARE(hit.line, testCase.line);
			QCOMPARE(hit.column, testCase.column);
			QCOMPARE(hit.raw, QStringLiteral("a.sv"));
		}
	}

	void trailingPunctuationAndTrailingColon() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("run.log"));
		QVERIFY(writeFile(file));
		for (const QString &suffix : {QStringLiteral(","), QStringLiteral(";"),
				 QStringLiteral(")"), QStringLiteral("]"), QStringLiteral(".")}) {
			const QString text = QStringLiteral("wrote ./run.log") + suffix;
			const TerminalPathHit hit = detectTerminalPath(cellsOf(text),
				QStringList(), cellOfSubstring(text, QStringLiteral("run.log")),
				dir.path(), QString());
			QVERIFY2(hit.isValid(), qPrintable(suffix));
			QCOMPARE(hit.absolute, canonicalOf(file));
		}
		// grep -n 风格：文件后紧跟冒号，再是正文。
		const QString grepLine = QStringLiteral("run.log:12: error");
		const TerminalPathHit hit = detectTerminalPath(cellsOf(grepLine),
			QStringList(), 0, dir.path(), QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.absolute, canonicalOf(file));
		QCOMPARE(hit.line, 12);
	}

	void quotedAndEscapedSpaces() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("a b.sv"));
		QVERIFY(writeFile(file));
		const QString quoted = QStringLiteral("see \"%1\"").arg(file);
		const TerminalPathHit quotedHit = detectTerminalPath(cellsOf(quoted),
			QStringList(), 6, dir.path(), QString());
		QVERIFY(quotedHit.isValid());
		QCOMPARE(quotedHit.absolute, canonicalOf(file));
		QCOMPARE(quotedHit.raw, file);
		QVERIFY(quotedHit.cellStart < quotedHit.cellEnd);

		const QString escaped = QStringLiteral("see a\\ b.sv");
		const TerminalPathHit escapedHit = detectTerminalPath(cellsOf(escaped),
			QStringList(), 6, dir.path(), QString());
		QVERIFY(escapedHit.isValid());
		QCOMPARE(escapedHit.absolute, canonicalOf(file));
		QCOMPARE(escapedHit.raw, QStringLiteral("a b.sv"));
	}

	void rejectsUrlsOptionsNumbersAndMissingPaths() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(writeFile(QDir(dir.path()).filePath(QStringLiteral("a.sv"))));
		const QStringList rejected = {
			QStringLiteral("http://example.com/a.sv"),
			QStringLiteral("https://example.com/a.sv:12"),
			QStringLiteral("mailto:someone@example.com"),
			QStringLiteral("--flag"),
			QStringLiteral("-x"),
			QStringLiteral("1234"),
			QStringLiteral("missing.sv"),
		};
		for (const QString &token : rejected) {
			const TerminalPathHit hit = detectTerminalPath(cellsOf(token),
				QStringList(), 1, dir.path(), QString());
			QVERIFY2(!hit.isValid(), qPrintable(token));
		}
	}

	void directoriesIgnoreLineSuffix() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString sub = QDir(dir.path()).filePath(QStringLiteral("rtl"));
		QVERIFY(QDir().mkpath(sub));
		const QString text = QStringLiteral("output ./rtl:12");
		const TerminalPathHit hit = detectTerminalPath(cellsOf(text),
			QStringList(), cellOfSubstring(text, QStringLiteral("./rtl"), 2),
			dir.path(), QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.kind, TerminalPathKind::Directory);
		QCOMPARE(hit.absolute, canonicalOf(sub));
		QCOMPARE(hit.line, 0);
		QCOMPARE(hit.column, 0);
	}

	void longestCandidateBeatsLiteralColonName() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString plain = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		QVERIFY(writeFile(plain));
		// 连字面文件 a.sv:12:3 都存在：仍按 a.sv:12:3 解析，而不是当文件名。
		QVERIFY(writeFile(QDir(dir.path()).filePath(QStringLiteral("a.sv:12:3"))));
		const TerminalPathHit hit = detectTerminalPath(
			cellsOf(QStringLiteral("a.sv:12:3")), QStringList(), 0, dir.path(),
			QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.absolute, canonicalOf(plain));
		QCOMPARE(hit.line, 12);
		QCOMPARE(hit.column, 3);
	}

	void literalColonNameStillResolvesWhenBaseMissing() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString literal = QDir(dir.path()).filePath(QStringLiteral("odd:12"));
		QVERIFY(writeFile(literal));
		const TerminalPathHit hit = detectTerminalPath(
			cellsOf(QStringLiteral("odd:12")), QStringList(), 0, dir.path(),
			QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.absolute, canonicalOf(literal));
		QCOMPARE(hit.line, 0);
	}

	void pathWithColonInName() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("weird:name.sv"));
		QVERIFY(writeFile(file));
		const TerminalPathHit hit = detectTerminalPath(
			cellsOf(QStringLiteral("weird:name.sv")), QStringList(), 0, dir.path(),
			QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.absolute, canonicalOf(file));
	}

	void wideCharacterCellMapping() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(writeFile(QDir(dir.path()).filePath(QStringLiteral("a.sv"))));
		// 「中」占两列：leading 在第 0 列，第 1 列是 spacer（传空串），随后是空格。
		const QStringList cells = {QStringLiteral("中"), QString(),
			QStringLiteral(" "), QStringLiteral("a"), QStringLiteral("."),
			QStringLiteral("s"), QStringLiteral("v")};
		const TerminalPathHit hit = detectTerminalPath(cells, QStringList(), 3,
			dir.path(), QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.absolute, canonicalOf(
			QDir(dir.path()).filePath(QStringLiteral("a.sv"))));
		QCOMPARE(hit.cellStart, 3);
		QCOMPARE(hit.cellEnd, 6);
	}

	void osc8LinkTakesPriority() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("a b.sv"));
		QVERIFY(writeFile(file));
		const QString uri = QUrl::fromLocalFile(file).toString();
		const QStringList cells = cellsOf(QStringLiteral("click"));
		QStringList uris;
		for (int i = 0; i < cells.size(); ++i)
			uris.append(i >= 1 && i <= 3 ? uri : QString());
		const TerminalPathHit hit = detectTerminalPath(cells, uris, 2,
			QString(), QString());
		QVERIFY(hit.isValid());
		QCOMPARE(hit.absolute, canonicalOf(file));
		QCOMPARE(hit.cellStart, 1);
		QCOMPARE(hit.cellEnd, 3);

		// 非本地 host 的 file:// 不认，也不把可见文字当路径。
		QStringList remote;
		for (int i = 0; i < cells.size(); ++i)
			remote.append(QStringLiteral("file://example.com/tmp/a.sv"));
		QVERIFY(!detectTerminalPath(cells, remote, 2, QString(), QString()).isValid());
	}

	void commandBasesResolveLsListedNames() {
		QTemporaryDir cwdDir;
		QTemporaryDir listedDir;
		QVERIFY(cwdDir.isValid() && listedDir.isValid());
		const QString file = QDir(listedDir.path()).filePath(QStringLiteral("a.sv"));
		QVERIFY(writeFile(file));
		const QString sub = QDir(listedDir.path()).filePath(QStringLiteral("subdir"));
		QVERIFY(QDir().mkpath(sub));
		const QString command = QStringLiteral("P> ls -l %1").arg(listedDir.path());
		const QStringList bases = terminalPathCommandBases(command, cwdDir.path());
		QCOMPARE(bases.size(), 1);
		QCOMPARE(bases.first(), canonicalOf(listedDir.path()));

		// 裸文件名：cwd 没有，命令目录里找到。
		const TerminalPathHit fileHit = detectTerminalPath(
			cellsOf(QStringLiteral("a.sv")), QStringList(), 0, cwdDir.path(),
			QString(), bases);
		QVERIFY(fileHit.isValid());
		QCOMPARE(fileHit.absolute, canonicalOf(file));
		QCOMPARE(fileHit.raw, QStringLiteral("a.sv"));
		const TerminalPathHit dirHit = detectTerminalPath(
			cellsOf(QStringLiteral("subdir")), QStringList(), 0, cwdDir.path(),
			QString(), bases);
		QVERIFY(dirHit.isValid());
		QCOMPARE(dirHit.kind, TerminalPathKind::Directory);
		QCOMPARE(dirHit.absolute, canonicalOf(sub));
	}

	void commandBasesPromptAndGuards() {
		QTemporaryDir cwdDir;
		QVERIFY(cwdDir.isValid());
		const QString listed = QDir(cwdDir.path()).filePath(QStringLiteral("listed"));
		QVERIFY(QDir().mkpath(listed));
		const QString file = QDir(listed).filePath(QStringLiteral("a.sv"));
		QVERIFY(writeFile(file));

		QCOMPARE(terminalPathCommandBases(QStringLiteral("ls listed"),
			cwdDir.path()).size(), 1);
		QCOMPARE(terminalPathCommandBases(QStringLiteral("P> ls -l listed"),
			cwdDir.path()).size(), 1);
		QCOMPARE(terminalPathCommandBases(
			QStringLiteral("user@host:/tmp$ ls --color=auto listed"),
			cwdDir.path()).size(), 1);
		QCOMPARE(terminalPathCommandBases(QStringLiteral("$ ls ./listed"),
			cwdDir.path()).first(), canonicalOf(listed));
		// 不是命令词：echo / alias / ll 都不认。
		QVERIFY(terminalPathCommandBases(QStringLiteral("echo ls listed"),
			cwdDir.path()).isEmpty());
		QVERIFY(terminalPathCommandBases(QStringLiteral("ll listed"),
			cwdDir.path()).isEmpty());
		// 参数不是目录：不产出基准。
		QVERIFY(terminalPathCommandBases(QStringLiteral("P> ls listed/a.sv"),
			cwdDir.path()).isEmpty());
	}

	void lsContextLosesToCwdAndSkipsAmbiguousBases() {
		QTemporaryDir cwdDir;
		QTemporaryDir listedA;
		QTemporaryDir listedB;
		QVERIFY(cwdDir.isValid() && listedA.isValid() && listedB.isValid());
		const QString cwdFile = QDir(cwdDir.path()).filePath(QStringLiteral("dup.sv"));
		const QString fileA = QDir(listedA.path()).filePath(QStringLiteral("dup.sv"));
		const QString fileB = QDir(listedB.path()).filePath(QStringLiteral("dup.sv"));
		QVERIFY(writeFile(cwdFile));
		QVERIFY(writeFile(fileA));
		QVERIFY(writeFile(fileB));
		const QStringList bases = {canonicalOf(listedA.path()),
			canonicalOf(listedB.path())};

		// cwd 命中时仍以 cwd 为准。
		const TerminalPathHit cwdHit = detectTerminalPath(
			cellsOf(QStringLiteral("dup.sv")), QStringList(), 0, cwdDir.path(),
			QString(), bases);
		QVERIFY(cwdHit.isValid());
		QCOMPARE(cwdHit.absolute, canonicalOf(cwdFile));

		// cwd 没有时，多个 ls 目录都命中 → 不猜。
		const TerminalPathHit ambiguous = detectTerminalPath(
			cellsOf(QStringLiteral("dup.sv")), QStringList(), 0,
			QString(), QString(), bases);
		QVERIFY(!ambiguous.isValid());

		// 没有命令基准时裸文件名不解析（项目根为空）。
		QVERIFY(!detectTerminalPath(cellsOf(QStringLiteral("dup.sv")),
			QStringList(), 0, QString(), QString()).isValid());
	}

	void textOffsetAndSelectionDetection() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = QDir(dir.path()).filePath(QStringLiteral("run.log"));
		QVERIFY(writeFile(file));
		const QString line = QStringLiteral("wrote ./run.log:4");
		const TerminalPathHit atCursor = detectTerminalPathAtText(line,
			cellOfSubstring(line, QStringLiteral("run.log")), dir.path(), QString());
		QVERIFY(atCursor.isValid());
		QCOMPARE(atCursor.line, 4);

		QVERIFY(!detectTerminalPathAtText(line, 5, dir.path(), QString()).isValid());

		const TerminalPathHit selected = detectTerminalPathInText(
			QStringLiteral("  ./run.log:4\n"), dir.path(), QString());
		QVERIFY(selected.isValid());
		QCOMPARE(selected.line, 4);
		QVERIFY(!detectTerminalPathInText(QStringLiteral("a.sv\nb.sv"), dir.path(),
			QString()).isValid());

		// 多个 token 中只有一个能解析 → 用它。
		const TerminalPathHit unique = detectTerminalPathInText(
			QStringLiteral("./run.log not-a-path"), dir.path(), QString());
		QVERIFY(unique.isValid());
		QCOMPARE(unique.absolute, canonicalOf(file));
		// 两个都能解析 → 有歧义，不提供入口。
		QVERIFY(writeFile(QDir(dir.path()).filePath(QStringLiteral("other.log"))));
		QVERIFY(!detectTerminalPathInText(
			QStringLiteral("./run.log ./other.log"), dir.path(), QString()).isValid());
	}
};

QTEST_MAIN(TestTerminalPath)
#include "tst_terminal_path.moc"