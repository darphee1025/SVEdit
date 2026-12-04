// YAML 结构检查测试：常见编辑错误能被及时发现，合法构造不误报。
#include "yaml/YamlChecker.h"

#include <QFile>
#include <QtTest>

using svedit::yaml::Issue;
using svedit::yaml::Severity;
using svedit::yaml::checkYaml;

namespace {

bool hasIssue(const QVector<Issue> &issues, int line, Severity severity, const QString &part) {
	for (const Issue &issue : issues) {
		if (issue.line == line && issue.severity == severity
			&& issue.message.contains(part))
			return true;
	}
	return false;
}

} // namespace

class TestYamlChecker : public QObject {
	Q_OBJECT

private slots:
	void validDocumentsHaveNoIssues() {
		const QString text = QStringLiteral(
			"# 顶层注释\n"
			"name: svedit\n"
			"version: 1.0\n"
			"url: http://example.com/x#y\n"
			"enabled: true\n"
			"pipeline:\n"
			"  stages:\n"
			"    - build\n"
			"    - test\n"
			"  artifacts:\n"
			"    paths:\n"
			"      - dist/\n"
			"      - out/*.txt\n"
			"matrix:\n"
			"- 1\n"
			"- 2\n"
			"flow: {a: 1, b: [2, 3]}\n"
			"quoted: \"含: 冒号 # 与引号\"\n"
			"list_inline:\n"
			"  - name: a\n"
			"    value: 1\n"
			"  - name: b\n"
			"    value: 2\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY2(issues.isEmpty(), qPrintable([issues] {
			QString all;
			for (const Issue &issue : issues)
				all += QStringLiteral("%1:%2 %3\n").arg(issue.line + 1).arg(issue.column).arg(issue.message);
			return all;
		}()));
	}

	void blockScalarsAndFlowContinuationAreContent() {
		const QString text = QStringLiteral(
			"script: |\n"
			"  echo hello\n"
			"      # 深缩进的 # 行是内容\n"
			"folded: >\n"
			"  文本行\n"
			"flow: [1,\n"
			"  2,\n"
			"  3]\n"
			"after: ok\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY2(issues.isEmpty(), qPrintable([issues] {
			QString all;
			for (const Issue &issue : issues)
				all += QStringLiteral("%1:%2 %3\n").arg(issue.line + 1).arg(issue.column).arg(issue.message);
			return all;
		}()));
	}

	void tabInIndentationIsError() {
		const QString text = QStringLiteral("a: 1\n\tb: 2\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 1, Severity::Error, QStringLiteral("制表符")));
	}

	void colonWithoutSpaceIsWarning() {
		const QString text = QStringLiteral("key:value\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 0, Severity::Warning, QStringLiteral("冒号后应有空格")));
	}

	void duplicateKeysAreWarned() {
		const QString text = QStringLiteral("a: 1\nb: 2\na: 3\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 2, Severity::Warning, QStringLiteral("重复的键：a")));
		// 序列项里的同名内联键属于不同映射，不算重复
		const QVector<Issue> listText = checkYaml(QStringLiteral(
			"steps:\n  - name: a\n  - name: b\n"));
		QVERIFY(!hasIssue(listText, 1, Severity::Warning, QStringLiteral("重复"))
			&& !hasIssue(listText, 2, Severity::Warning, QStringLiteral("重复")));
	}

	void unbalancedFlowIsError() {
		QVERIFY(hasIssue(checkYaml(QStringLiteral("a: [1, 2\n")),
			0, Severity::Error, QStringLiteral("未闭合")));
		QVERIFY(hasIssue(checkYaml(QStringLiteral("a: 1]\n")),
			0, Severity::Error, QStringLiteral("多余的 ]")));
		QVERIFY(hasIssue(checkYaml(QStringLiteral("a: {b: 1\n")),
			0, Severity::Error, QStringLiteral("未闭合")));
	}

	void unclosedQuoteIsError() {
		const QString text = QStringLiteral("a: \"未闭合\nb: 1\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 0, Severity::Error, QStringLiteral("引号未闭合")));
	}

	void danglingDedentIsError() {
		// 3 空格不与任何层级（0/2）对齐，且取值行下方不能开始新的键
		const QString text = QStringLiteral("a:\n  b: 1\n   c: 2\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 2, Severity::Error, QStringLiteral("缩进错误")));
		// 回退到从未出现过的层级（4 → 2，外层只有 0）
		const QVector<Issue> dedented = checkYaml(
			QStringLiteral("a:\n    b: 1\n  c: 2\n"));
		QVERIFY(hasIssue(dedented, 2, Severity::Error, QStringLiteral("对齐")));
	}

	void sequenceAfterValuedKeyAtSameLevelIsError() {
		const QString text = QStringLiteral("a: 1\n- b\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 1, Severity::Error, QStringLiteral("序列项")));
	}

	void mappingKeyInSequenceLevelIsError() {
		const QString text = QStringLiteral("- a\n- b\nkey: 1\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 2, Severity::Error, QStringLiteral("映射键")));
	}

	void deeperIndentAfterValuedLineIsWarning() {
		// 无冒号的更深行是多行普通标量延续：合法但容易是笔误，给警告
		const QString text = QStringLiteral("a: 1\n  b\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 1, Severity::Warning, QStringLiteral("多行标量")));
		// 带冒号的更深行则是确定的错误（普通标量续行不允许冒号）
		const QVector<Issue> withColon = checkYaml(QStringLiteral("a: 1\n  b: 2\n"));
		QVERIFY(hasIssue(withColon, 1, Severity::Error, QStringLiteral("缩进错误")));
	}

	void missingSpaceAfterDashIsWarning() {
		const QString text = QStringLiteral("steps:\n  -name: build\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY(hasIssue(issues, 1, Severity::Warning, QStringLiteral("- 后应有空格")));
	}

	void multiDocumentSeparatorsResetState() {
		const QString text = QStringLiteral("a: 1\n---\nb: 2\n");
		const QVector<Issue> issues = checkYaml(text);
		QVERIFY2(issues.isEmpty(), qPrintable([issues] {
			QString all;
			for (const Issue &issue : issues)
				all += issue.message + QLatin1Char('\n');
			return all;
		}()));
	}

	void plainScalarWithDashIsNotSequence() {
		// `a - b` 是普通标量；普通标量行不参与序列/映射判定
		const QVector<Issue> issues = checkYaml(QStringLiteral("title: a - b\n"));
		QVERIFY(issues.isEmpty());
	}

	void emptyAndTrivialInputsAreClean() {
		QVERIFY(checkYaml(QString()).isEmpty());
		QVERIFY(checkYaml(QStringLiteral("\n\n")).isEmpty());
		QVERIFY(checkYaml(QStringLiteral("# only comment\n")).isEmpty());
		QVERIFY(checkYaml(QStringLiteral("---\n")).isEmpty());
	}

	void exampleFilePassesClean() {
		QFile file(QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR) + QStringLiteral("/yaml_demo.yml"));
		QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
		const QVector<Issue> issues = checkYaml(QString::fromUtf8(file.readAll()));
		QVERIFY2(issues.isEmpty(), qPrintable([issues] {
			QString all;
			for (const Issue &issue : issues)
				all += QStringLiteral("%1:%2 %3\n").arg(issue.line + 1).arg(issue.column).arg(issue.message);
			return all;
		}()));
	}
};

QTEST_GUILESS_MAIN(TestYamlChecker)
#include "tst_yaml_checker.moc"
