// 问题汇总层：文档级结果覆盖同来源的项目级结果，不同来源并列保留，输出排序稳定。
#include "issues/IssueStore.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;

namespace {

issues::Issue makeIssue(const QString &file, int line, issues::Severity severity,
	const QString &origin, const QString &message) {
	issues::Issue issue;
	issue.file = file;
	issue.line = line;
	issue.column = 0;
	issue.severity = severity;
	issue.origin = origin;
	issue.message = message;
	return issue;
}

} // namespace

class TestIssueStore : public QObject {
	Q_OBJECT

private slots:
	void liveResultsShadowProjectResultsOfTheSameOrigin() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		issues::IssueStore store;
		store.setProject({
			makeIssue(a, 1, issues::Severity::Notice, QStringLiteral("implicit"),
				QStringLiteral("项目里的隐式线网")),
			makeIssue(a, 9, issues::Severity::Warning, QStringLiteral("project"),
				QStringLiteral("重复定义")),
			makeIssue(b, 3, issues::Severity::Notice, QStringLiteral("implicit"),
				QStringLiteral("b 的隐式线网")),
		});
		store.setLive(a, {QStringLiteral("implicit")}, {
			makeIssue(a, 5, issues::Severity::Notice, QStringLiteral("implicit"),
				QStringLiteral("编辑器里的隐式线网")),
		});

		const QVector<issues::Issue> merged = store.issues();
		int implicitA = 0;
		int duplicateA = 0;
		bool sawLiveNet = false;
		bool sawProjectNetA = false;
		bool sawProjectNetB = false;
		for (const issues::Issue &issue : merged) {
			if (issue.file == a && issue.origin == QLatin1String("implicit")) {
				++implicitA;
				sawLiveNet = sawLiveNet || issue.line == 5;
				sawProjectNetA = sawProjectNetA || issue.line == 1;
			}
			if (issue.file == a && issue.origin == QLatin1String("project"))
				++duplicateA;
			if (issue.file == b && issue.origin == QLatin1String("implicit"))
				sawProjectNetB = true;
		}
		QCOMPARE(implicitA, 1);
		QVERIFY(sawLiveNet);
		QVERIFY(!sawProjectNetA);
		QCOMPARE(duplicateA, 1); // 不同来源不被文档级结果遮蔽
		QVERIFY(sawProjectNetB);
	}

	void childFileLiveResultsOnlyShadowTheSameOrigin() {
		const QString child = QStringLiteral("/p/defs.svh");
		issues::IssueStore store;
		store.setProject({
			makeIssue(child, 1, issues::Severity::Warning, QStringLiteral("preprocess"),
				QStringLiteral("项目里的旧预处理问题")),
			makeIssue(child, 2, issues::Severity::Error, QStringLiteral("hdl"),
				QStringLiteral("项目里的结构问题")),
		});
		store.setLive(child, {QStringLiteral("preprocess")}, {
			makeIssue(child, 7, issues::Severity::Warning, QStringLiteral("preprocess"),
				QStringLiteral("当前文档里的预处理问题")),
		});
		const QVector<issues::Issue> merged = store.issues();
		QCOMPARE(merged.size(), 2);
		QCOMPARE(merged.at(0).origin, QStringLiteral("hdl"));
		QCOMPARE(merged.at(1).origin, QStringLiteral("preprocess"));
		QCOMPARE(merged.at(1).line, 7);
		QVERIFY(!merged.at(1).message.contains(QStringLiteral("旧")));

		// 父文件不再产生子文件诊断时，整批替换必须撤掉上次的子文件 live 条目，
		// 同时恢复项目里同来源的结果，不能把旧实时问题永久留在面板。
		store.replaceLive({});
		const QVector<issues::Issue> restored = store.issues();
		QCOMPARE(restored.size(), 2);
		QCOMPARE(restored.at(1).origin, QStringLiteral("preprocess"));
		QCOMPARE(restored.at(1).message, QStringLiteral("项目里的旧预处理问题"));
	}

	void liveResultsWithoutImplicitOriginKeepProjectNets() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		issues::IssueStore store;
		store.setProject({
			makeIssue(a, 2, issues::Severity::Notice, QStringLiteral("implicit"),
				QStringLiteral("项目隐式线网")),
		});
		store.setLive(a, {QStringLiteral("syntax")}, {
			makeIssue(a, 4, issues::Severity::Error, QStringLiteral("syntax"),
				QStringLiteral("括号未闭合")),
		});
		const QVector<issues::Issue> merged = store.issues();
		QCOMPARE(merged.size(), 2);
		QCOMPARE(merged.at(0).origin, QStringLiteral("syntax")); // 错误排在前
		QCOMPARE(merged.at(1).origin, QStringLiteral("implicit"));
	}

	void orderingIsSeverityThenLocation() {
		issues::IssueStore store;
		store.setProject({
			makeIssue(QStringLiteral("/p/z.sv"), 10, issues::Severity::Warning,
				QStringLiteral("project"), QStringLiteral("w")),
			makeIssue(QStringLiteral("/p/a.sv"), 3, issues::Severity::Error,
				QStringLiteral("syntax"), QStringLiteral("e")),
			makeIssue(QStringLiteral("/p/a.sv"), 1, issues::Severity::Notice,
				QStringLiteral("implicit"), QStringLiteral("n")),
		});
		const QVector<issues::Issue> merged = store.issues();
		QCOMPARE(merged.size(), 3);
		QCOMPARE(merged.at(0).severity, issues::Severity::Error);
		QCOMPARE(merged.at(1).severity, issues::Severity::Warning);
		QCOMPARE(merged.at(2).severity, issues::Severity::Notice);
	}

	void itemsWithoutLocationSurviveAndSortLastWithinSeverity() {
		issues::IssueStore store;
		store.setProject({
			makeIssue(QString(), -1, issues::Severity::Warning, QStringLiteral("uvm"),
				QStringLiteral("未解析的类")),
			makeIssue(QStringLiteral("/p/a.sv"), 2, issues::Severity::Warning,
				QStringLiteral("project"), QStringLiteral("定位得到")),
		});
		const QVector<issues::Issue> merged = store.issues();
		QCOMPARE(merged.size(), 2);
		QVERIFY(!merged.at(0).file.isEmpty());
		QVERIFY(merged.at(1).file.isEmpty());
	}

	void clearDropsEverything() {
		issues::IssueStore store;
		store.setProject({
			makeIssue(QStringLiteral("/p/a.sv"), 1, issues::Severity::Error,
				QStringLiteral("syntax"), QStringLiteral("e")),
		});
		store.setLive(QStringLiteral("/p/a.sv"), {QStringLiteral("syntax")}, {});
		store.clear();
		QVERIFY(store.issues().isEmpty());
	}
};

QTEST_MAIN(TestIssueStore)
#include "tst_issue_store.moc"
