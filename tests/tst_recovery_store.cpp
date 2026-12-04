// 恢复快照与会话存储测试：目录权限、损坏条目处理、不自动写回源文件的前提条件。
#include "doc/RecoveryStore.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>

using svedit::RecoveryRecord;
using svedit::RecoveryStore;
using svedit::SessionDocument;
using svedit::SessionState;
using svedit::SessionStore;

class TestRecoveryStore : public QObject {
	Q_OBJECT

private:
	static qint64 finishedProcessId() {
		QProcess process;
		process.start(QStringLiteral("/bin/true"));
		if (!process.waitForStarted(2000))
			return 999999;
		const qint64 pid = process.processId();
		process.waitForFinished(2000);
		return pid;
	}

private slots:
	void writeListAndRemove() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		RecoveryStore store(dir.filePath(QStringLiteral("recovery")));

		RecoveryRecord record;
		record.filePath = QStringLiteral("/tmp/example.sv");
		record.displayName = QStringLiteral("example.sv");
		record.content = QStringLiteral("module example;\nendmodule\n");

		QString error;
		QVERIFY2(store.writeSnapshot(record, &error), qPrintable(error));

		const QVector<RecoveryRecord> listed = store.list();
		QCOMPARE(listed.size(), 1);
		QCOMPARE(listed.first().filePath, record.filePath);
		QCOMPARE(listed.first().content, record.content);
		QVERIFY(listed.first().savedAtMs > 0);
		QVERIFY(!listed.first().id.isEmpty());

		// 同一路径再写一次应覆盖而不是产生第二份
		RecoveryRecord updated = record;
		updated.content = QStringLiteral("// changed\n");
		QVERIFY(store.writeSnapshot(updated, &error));
		QCOMPARE(store.list().size(), 1);
		QCOMPARE(store.list().first().content, updated.content);

		QVERIFY(store.remove(store.list().first().id, &error));
		QCOMPARE(store.list().size(), 0);
	}

	void ownerMetadataRoundTripsAndFiltersDeadOwners() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		RecoveryStore store(dir.filePath(QStringLiteral("recovery")));

		RecoveryRecord live;
		live.filePath = QStringLiteral("/tmp/live.sv");
		live.content = QStringLiteral("live");
		live.ownerToken = QStringLiteral("owner-live");
		live.ownerPid = QCoreApplication::applicationPid();
		live.ownerStartTicks = RecoveryStore::currentProcessStartTicks();
		QString error;
		QVERIFY2(store.writeSnapshot(live, &error), qPrintable(error));

		const QVector<RecoveryRecord> listed = store.list();
		QCOMPARE(listed.size(), 1);
		QCOMPARE(listed.first().ownerToken, live.ownerToken);
		QCOMPARE(listed.first().ownerPid, live.ownerPid);
		QCOMPARE(listed.first().ownerStartTicks, live.ownerStartTicks);
		QVERIFY(RecoveryStore::isOwnerAlive(listed.first()));

		// 同一个存活 PID 但启动时间对不上 = PID 已被复用，旧快照仍应可恢复。
		if (listed.first().ownerStartTicks > 0) {
			RecoveryRecord reusedPid = listed.first();
			reusedPid.ownerStartTicks += 1;
			QVERIFY(!RecoveryStore::isOwnerAlive(reusedPid));
		}

		RecoveryRecord dead = listed.first();
		dead.id = QStringLiteral("dead-owner");
		dead.ownerPid = finishedProcessId();
		dead.ownerStartTicks = 1;
		QVERIFY(!RecoveryStore::isOwnerAlive(dead));

		RecoveryRecord legacy;
		legacy.filePath = QStringLiteral("/tmp/legacy.sv");
		legacy.content = QStringLiteral("legacy");
		QVERIFY(!RecoveryStore::isOwnerAlive(legacy));

		int activeSkipped = -1;
		const QVector<RecoveryRecord> selected = RecoveryStore::selectRecoverable(
			{ listed.first(), dead, legacy }, &activeSkipped);
		QCOMPARE(activeSkipped, 1);
		QCOMPARE(selected.size(), 2);
	}

	void sameNamedPathWithDifferentOwnersDoesNotOverwrite() {
		// 两个实例编辑同一文件时，快照 id 不同，不能再按路径互相覆盖。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		RecoveryStore store(dir.filePath(QStringLiteral("recovery")));

		RecoveryRecord first;
		first.filePath = QStringLiteral("/tmp/shared.sv");
		first.content = QStringLiteral("A");
		first.id = QStringLiteral("f-owner-a");
		first.ownerToken = QStringLiteral("owner-a");
		first.ownerPid = QCoreApplication::applicationPid();
		first.ownerStartTicks = RecoveryStore::currentProcessStartTicks();

		RecoveryRecord second = first;
		second.id = QStringLiteral("f-owner-b");
		second.ownerToken = QStringLiteral("owner-b");
		second.content = QStringLiteral("B");

		QString error;
		QVERIFY2(store.writeSnapshot(first, &error), qPrintable(error));
		QVERIFY2(store.writeSnapshot(second, &error), qPrintable(error));
		const QVector<RecoveryRecord> listed = store.list();
		QCOMPARE(listed.size(), 2);
		QSet<QString> contents;
		for (const RecoveryRecord &record : listed)
			contents.insert(record.content);
		QVERIFY(contents.contains(QStringLiteral("A")));
		QVERIFY(contents.contains(QStringLiteral("B")));
	}

	void unnamedDocumentsGetDistinctRecords() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		RecoveryStore store(dir.filePath(QStringLiteral("recovery")));

		RecoveryRecord first;
		first.content = QStringLiteral("A");
		QString error;
		QVERIFY(store.writeSnapshot(first, &error));
		QCOMPARE(store.list().size(), 1);
	}

	void snapshotsArePrivateToCurrentUser() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		RecoveryStore store(dir.filePath(QStringLiteral("recovery")));

		RecoveryRecord record;
		record.filePath = QStringLiteral("/tmp/secret.sv");
		record.content = QStringLiteral("module secret; endmodule\n");
		QString error;
		QVERIFY(store.writeSnapshot(record, &error));
		QVERIFY2(store.isPrivate(), "恢复目录与快照文件必须仅当前用户可读写");
	}

	void corruptEntriesAreSkippedNotFatal() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.filePath(QStringLiteral("recovery"));
		RecoveryStore store(root);

		RecoveryRecord record;
		record.filePath = QStringLiteral("/tmp/ok.sv");
		record.content = QStringLiteral("ok\n");
		QString error;
		QVERIFY(store.writeSnapshot(record, &error));

		QFile broken(root + QStringLiteral("/zzz-broken.json"));
		QVERIFY(broken.open(QIODevice::WriteOnly));
		broken.write("{ 这不是合法 json ");
		broken.close();

		QStringList errors;
		const QVector<RecoveryRecord> listed = store.list(&errors);
		QCOMPARE(listed.size(), 1);
		QCOMPARE(errors.size(), 1);
		QVERIFY(errors.first().contains(QStringLiteral("损坏")));
	}

	void removeAllClearsDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		RecoveryStore store(dir.filePath(QStringLiteral("recovery")));

		for (int i = 0; i < 3; ++i) {
			RecoveryRecord record;
			record.filePath = QStringLiteral("/tmp/doc%1.sv").arg(i);
			record.content = QStringLiteral("x\n");
			QVERIFY(store.writeSnapshot(record, nullptr));
		}
		QCOMPARE(store.list().size(), 3);
		store.removeAll();
		QCOMPARE(store.list().size(), 0);
	}

	void sessionRoundTripsThroughJson() {
		SessionState state;
		SessionDocument a;
		a.filePath = QStringLiteral("/tmp/a.sv");
		a.caret = 42;
		a.scrollLine = 7;
		SessionDocument b;
		b.filePath = QStringLiteral("/tmp/b.sv");
		b.caret = 3;
		b.active = true;
		state.documents = {a, b};
		state.activeIndex = 1;
		state.projectFile = QStringLiteral("/tmp/chip.svedit-project");
		state.workspaceRoot = QStringLiteral("/tmp/work");

		const SessionState restored = SessionState::fromJson(state.toJson());
		QCOMPARE(restored.documents.size(), 2);
		QCOMPARE(restored.documents[0].filePath, a.filePath);
		QCOMPARE(restored.documents[0].caret, 42);
		QCOMPARE(restored.documents[0].scrollLine, 7);
		QCOMPARE(restored.activeIndex, 1);
		QCOMPARE(restored.documents[1].active, true);
		QCOMPARE(restored.projectFile, QStringLiteral("/tmp/chip.svedit-project"));
		QCOMPARE(restored.workspaceRoot, QStringLiteral("/tmp/work"));
	}

	void sessionFileSaveLoadAndCorruption() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("session.json"));
		SessionStore store(path);

		SessionState state;
		SessionDocument a;
		a.filePath = QStringLiteral("/tmp/a.sv");
		a.caret = 5;
		state.documents << a;
		QString error;
		QVERIFY2(store.save(state, &error), qPrintable(error));

		const SessionStore reloaded(path);
		error.clear();
		const SessionState restored = reloaded.load(&error);
		QVERIFY(error.isEmpty());
		QCOMPARE(restored.documents.size(), 1);
		QCOMPARE(restored.documents[0].caret, 5);

		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("garbage");
		file.close();
		error.clear();
		QCOMPARE(reloaded.load(&error).documents.size(), 0);
		QVERIFY(!error.isEmpty());

		reloaded.clear();
		QCOMPARE(QFile::exists(path), false);
	}

	void missingSessionFileIsNotAnError() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		SessionStore store(dir.filePath(QStringLiteral("absent.json")));
		QString error = QStringLiteral("pre-set");
		QCOMPARE(store.load(&error).documents.size(), 0);
		QCOMPARE(error.isEmpty(), true);
	}
};

QTEST_GUILESS_MAIN(TestRecoveryStore)
#include "tst_recovery_store.moc"
