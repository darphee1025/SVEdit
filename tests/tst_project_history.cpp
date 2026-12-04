// 最近项目历史逻辑：canonical 去重、排序、Top N、过滤与容量上限。
#include "project/ProjectHistory.h"

#include <QTemporaryDir>
#include <QFile>
#include <QtTest>

using svedit::ProjectHistoryEntry;
using namespace svedit::project;

class TestProjectHistory : public QObject {
	Q_OBJECT

private slots:
	void recordsMostRecentFirstAndDeduplicatesByCanonicalPath() {
		QVector<ProjectHistoryEntry> entries;
		recordRecentProject(entries, QStringLiteral("/work/a.svedit-project"),
			QStringLiteral("project"), 1000);
		recordRecentProject(entries, QStringLiteral("/work/b.svedit-project"),
			QStringLiteral("project"), 2000);
		recordRecentProject(entries, QStringLiteral("/work/a.svedit-project"),
			QStringLiteral("project"), 3000);
		QCOMPARE(entries.size(), 2);
		QCOMPARE(entries.at(0).path, QStringLiteral("/work/a.svedit-project"));
		QCOMPARE(entries.at(0).lastOpenedMs, qint64(3000));
		QCOMPARE(entries.at(1).path, QStringLiteral("/work/b.svedit-project"));
	}

	void filtersSortsAndCapsHistory() {
		QVector<ProjectHistoryEntry> entries;
		for (int i = 0; i < 60; ++i)
			recordRecentProject(entries, QStringLiteral("/work/p%1.svedit-project").arg(i),
				QStringLiteral("project"), 1000 + i);
		QCOMPARE(entries.size(), 50);
		QCOMPARE(entries.constFirst().path, QStringLiteral("/work/p59.svedit-project"));

		const QVector<ProjectHistoryEntry> top = topRecentProjects(entries, 10);
		QCOMPARE(top.size(), 10);
		QCOMPARE(top.last().path, QStringLiteral("/work/p50.svedit-project"));

		const QVector<ProjectHistoryEntry> filtered = filterRecentProjects(entries,
			QStringLiteral("P59"));
		QCOMPARE(filtered.size(), 1);
		QCOMPARE(filtered.first().path, QStringLiteral("/work/p59.svedit-project"));
	}

	void normalizesDeduplicatesAndRemovesPaths() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = QDir(dir.path()).filePath(QStringLiteral("real.svedit-project"));
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("{}\n");
		file.close();

		QVector<ProjectHistoryEntry> entries;
		recordRecentProject(entries, path, QStringLiteral("project"), 10);
		recordRecentProject(entries, QDir(dir.path()).filePath(QStringLiteral("./real.svedit-project")),
			QStringLiteral("project"), 20);
		QCOMPARE(entries.size(), 1);
		QCOMPARE(entries.first().path, QFileInfo(path).canonicalFilePath());

		removeRecentProject(entries, path);
		QCOMPARE(entries.size(), 0);
	}
};

QTEST_GUILESS_MAIN(TestProjectHistory)
#include "tst_project_history.moc"
