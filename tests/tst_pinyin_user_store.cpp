#include "input/PinyinUserStore.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using svedit::PinyinUserStore;

class TestPinyinUserStore : public QObject {
	Q_OBJECT
private:
	static PinyinUserStore::Entry entry(const PinyinUserStore &store, const QString &word,
		const QString &pinyin = QString()) {
		for (const auto &item : store.entries())
			if (item.word == word && (pinyin.isEmpty() || item.pinyin == pinyin)) return item;
		return {};
	}
	static bool write(const QString &path, const QByteArray &bytes) {
		QFile file(path);
		return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
	}
	static QByteArray read(const QString &path) {
		QFile file(path);
		return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
	}
private slots:
	void immediateMemoryDebounceAndDestruction() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		{
			PinyinUserStore store;
			QVERIFY(store.load(path));
			QSignalSpy changed(&store, &PinyinUserStore::changed);
			store.learn(QStringLiteral("复位"), QStringLiteral("FU'WEI"), true);
			QCOMPARE(store.entries().size(), 1);
			QCOMPARE(entry(store, QStringLiteral("复位")).pinyin, QStringLiteral("fu wei"));
			QCOMPARE(changed.count(), 1);
			QVERIFY(!QFile::exists(path));
			QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(path), 3000);
			store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		}
		PinyinUserStore reloaded;
		QVERIFY(reloaded.load(path));
		QCOMPARE(entry(reloaded, QStringLiteral("复位")).count, 2);
		QVERIFY(entry(reloaded, QStringLiteral("复位")).lastUsed > 0);
		QVERIFY(entry(reloaded, QStringLiteral("复位")).userWord);
		QVERIFY(!QFile::exists(dir.filePath(QStringLiteral("pinyin_user.tsv"))));
	}

	void disabledLearningKeepsHistoryAndReadings() {
		PinyinUserStore store;
		store.learn(QStringLiteral("行"), QStringLiteral("hang"), false);
		store.learn(QStringLiteral("行"), QStringLiteral("xing"), false);
		QCOMPARE(store.entries().size(), 2);
		store.setLearningEnabled(false);
		QVERIFY(!store.learningEnabled());
		store.learn(QStringLiteral("行"), QStringLiteral("hang"), false);
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QCOMPARE(store.entries().size(), 2);
		QCOMPARE(entry(store, QStringLiteral("行"), QStringLiteral("hang")).count, 1);
		store.setLearningEnabled(true);
		store.learn(QStringLiteral("行"), QStringLiteral("hang"), false);
		QCOMPARE(entry(store, QStringLiteral("行"), QStringLiteral("hang")).count, 2);
	}

	void rejectsInvalidWordsAndIncompletePinyin() {
		PinyinUserStore store;
		QSignalSpy errors(&store, &PinyinUserStore::errorOccurred);
		store.learn(QStringLiteral("复A"), QStringLiteral("fu a"), true);
		store.learn(QStringLiteral("复位"), QStringLiteral("fuwei"), true);
		store.learn(QStringLiteral("复位"), QStringLiteral("fu w"), true);
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei shi"), true);
		store.learn(QStringLiteral("复\n位"), QStringLiteral("fu wei"), true);
		QVERIFY(store.entries().isEmpty());
		QCOMPARE(errors.count(), 5);
		store.learn(QStringLiteral("女"), QStringLiteral("nü"), false);
		QCOMPARE(entry(store, QStringLiteral("女")).pinyin, QStringLiteral("nv"));
	}

	void badLoadAndBadImportAreTransactional() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(store.flush());
		const QByteArray original = read(path);
		const QString broken = dir.filePath(QStringLiteral("broken.json"));
		QVERIFY(write(broken, "{broken"));
		QString error;
		QSignalSpy errors(&store, &PinyinUserStore::errorOccurred);
		QVERIFY(!store.load(broken, &error));
		QVERIFY(!error.isEmpty());
		QCOMPARE(store.entries().size(), 1);
		const QString imported = dir.filePath(QStringLiteral("bad.tsv"));
		QVERIFY(write(imported, "窗口\tchuang kou\t5\n非法\txxx fa\t1\n"));
		QVERIFY(!store.importTsv(imported, &error));
		QCOMPARE(store.entries().size(), 1);
		QCOMPARE(read(path), original);
		QVERIFY(write(imported, QByteArray("复\tfu\t1\n") + QByteArray(1, char(0xff))));
		QVERIFY(!store.importTsv(imported, &error));
		QVERIFY(errors.count() >= 3);
		QVERIFY(write(broken, "{\"version\":999}"));
		QVERIFY(!store.load(broken, &error));
		QCOMPARE(store.entries().size(), 1);
	}

	void writeFailureKeepsPendingAndRetries() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		store.learn(QStringLiteral("窗口"), QStringLiteral("chuang kou"), true);
		// 将目标替换成目录，避免 root/权限环境导致只读测试失效。
		QVERIFY(QDir().mkdir(path));
		QString error;
		QSignalSpy errors(&store, &PinyinUserStore::errorOccurred);
		QVERIFY(!store.flush(&error));
		QVERIFY(!error.isEmpty());
		QCOMPARE(store.entries().size(), 1);
		QVERIFY(QDir().rmdir(path));
		QVERIFY(store.flush(&error));
		PinyinUserStore other;
		QVERIFY(other.load(path));
		QCOMPARE(entry(other, QStringLiteral("窗口")).count, 1);
		QVERIFY(errors.count() >= 1);
	}

	void lockConflictIsNonblockingAndTimerRetries() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		QLockFile lock(path + QStringLiteral(".lock"));
		QVERIFY(lock.tryLock(0));
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QElapsedTimer elapsed;
		elapsed.start();
		QString error;
		QVERIFY(!store.flush(&error));
		QVERIFY(elapsed.elapsed() < 500);
		QVERIFY(!error.isEmpty());
		QVERIFY(!QFile::exists(path));
		lock.unlock();
		QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(path), 3000);
		PinyinUserStore other;
		QVERIFY(other.load(path));
		QCOMPARE(entry(other, QStringLiteral("复位")).count, 1);
	}

	void independentInstancesMergeOnlyDeltas() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore first, second;
		QVERIFY(first.load(path));
		QVERIFY(second.load(path));
		first.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		second.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		second.learn(QStringLiteral("窗口"), QStringLiteral("chuang kou"), true);
		QVERIFY(first.flush());
		QVERIFY(second.flush());
		first.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(first.flush());
		QVERIFY(second.flush());
		PinyinUserStore check;
		QVERIFY(check.load(path));
		QCOMPARE(entry(check, QStringLiteral("复位")).count, 3);
		QCOMPARE(entry(check, QStringLiteral("窗口")).count, 1);
	}

	void deletionCannotBeResurrectedByOldInstance() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore first, old;
		QVERIFY(first.load(path));
		first.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(first.flush());
		QVERIFY(old.load(path));
		old.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(first.removeEntry(QStringLiteral("复位"), QStringLiteral("fu wei")));
		old.learn(QStringLiteral("窗口"), QStringLiteral("chuang kou"), true);
		QVERIFY(old.flush());
		QVERIFY(entry(old, QStringLiteral("复位")).word.isEmpty());
		QCOMPARE(entry(old, QStringLiteral("窗口")).count, 1);
		// 已看到删除版本的新选择允许显式重新学习，而不是永久封禁词条。
		old.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(old.flush());
		PinyinUserStore check;
		QVERIFY(check.load(path));
		QCOMPARE(entry(check, QStringLiteral("复位")).count, 1);
	}

	void clearAndResetCannotBeUndoneByStaleFlush() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore first, old;
		QVERIFY(first.load(path));
		first.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		first.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(first.flush());
		QVERIFY(old.load(path));
		old.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(first.resetRanking());
		QVERIFY(old.flush());
		QCOMPARE(entry(old, QStringLiteral("复位")).count, 0);
		QCOMPARE(entry(old, QStringLiteral("复位")).lastUsed, qint64(0));
		QVERIFY(entry(old, QStringLiteral("复位")).userWord);
		old.learn(QStringLiteral("窗口"), QStringLiteral("chuang kou"), true);
		QVERIFY(first.clearLearning());
		QVERIFY(old.flush());
		QVERIFY(old.entries().isEmpty());
		PinyinUserStore check;
		QVERIFY(check.load(path));
		QVERIFY(check.entries().isEmpty());
	}

	void destructiveOperationSurvivesLockConflict() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore store, old;
		QVERIFY(store.load(path));
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QVERIFY(store.flush());
		QVERIFY(old.load(path));
		old.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		QLockFile lock(path + QStringLiteral(".lock"));
		QVERIFY(lock.tryLock(0));
		QString error;
		QVERIFY(!store.clearLearning(&error));
		QVERIFY(store.entries().isEmpty());
		store.learn(QStringLiteral("窗口"), QStringLiteral("chuang kou"), true);
		lock.unlock();
		QVERIFY(store.flush());
		QVERIFY(old.flush());
		QVERIFY(entry(old, QStringLiteral("复位")).word.isEmpty());
		QCOMPARE(entry(old, QStringLiteral("窗口")).count, 1);
	}

	void importExportSeparateFromAutomaticLearning() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		const QString imported = dir.filePath(QStringLiteral("import.tsv"));
		QVERIFY(write(imported, "# no base dictionary domain filtering\n北京\tbei jing\t200\n姚明\tyao ming\t10\n行\thang\t3\n行\txing\t5\n"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		store.setLearningEnabled(false);
		QVERIFY(store.importTsv(imported));
		QCOMPARE(store.entries().size(), 4);
		QVERIFY(entry(store, QStringLiteral("北京")).userWord);
		QCOMPARE(entry(store, QStringLiteral("北京")).count, 200);
		store.setLearningEnabled(true);
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		store.learn(QStringLiteral("北京"), QStringLiteral("bei jing"), false);
		QVERIFY(store.flush());
		const QString exported = dir.filePath(QStringLiteral("export.tsv"));
		QVERIFY(store.exportTsv(exported));
		QVERIFY(read(exported).contains("复位\tfu wei\t1"));
		QVERIFY(read(exported).contains("北京\tbei jing\t201"));
		QVERIFY(!read(dir.filePath(QStringLiteral("pinyin_user.tsv"))).contains("复位"));
		const auto json = QJsonDocument::fromJson(read(path)).object();
		QVERIFY(!json.contains(QStringLiteral("userDictionary")));
		QVERIFY(store.clearLearning());
		QCOMPARE(store.entries().size(), 4);
		QCOMPARE(entry(store, QStringLiteral("北京")).count, 200);
		QVERIFY(store.resetRanking());
		QCOMPARE(entry(store, QStringLiteral("北京")).count, 0);
		QVERIFY(store.removeEntry(QStringLiteral("行"), QStringLiteral("hang")));
		QVERIFY(entry(store, QStringLiteral("行"), QStringLiteral("hang")).word.isEmpty());
		QVERIFY(!entry(store, QStringLiteral("行"), QStringLiteral("xing")).word.isEmpty());
		PinyinUserStore reloaded;
		QVERIFY(reloaded.load(path));
		QCOMPARE(reloaded.entries().size(), 3);
		QString error;
		QVERIFY(!store.exportTsv(path, &error));
		QVERIFY(!store.exportTsv(dir.filePath(QStringLiteral("pinyin_user.tsv")), &error));
	}

	void importNeverTouchesLegacyUserDictionary() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		const QString legacy = dir.filePath(QStringLiteral("pinyin_user.tsv"));
		const QString imported = dir.filePath(QStringLiteral("import.tsv"));
		const QByteArray original = QStringLiteral("旧词\tjiu ci\t5\n").toUtf8();
		QVERIFY(write(legacy, original));
		QVERIFY(write(imported, "窗口\tchuang kou\t3\n"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		QVERIFY(store.importTsv(imported));
		QVERIFY(store.flush());
		QCOMPARE(read(legacy), original);
		QVERIFY(read(dir.filePath(QStringLiteral("pinyin_imports.tsv"))).contains("窗口"));
	}

	void importedDeletionAndResetRejectOldLearning() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		const QString imported = dir.filePath(QStringLiteral("import.tsv"));
		QVERIFY(write(imported, "北京\tbei jing\t100\n窗口\tchuang kou\t20\n"));
		PinyinUserStore first, old;
		QVERIFY(first.load(path));
		QVERIFY(first.importTsv(imported));
		QVERIFY(old.load(path));
		old.learn(QStringLiteral("北京"), QStringLiteral("bei jing"), true);
		QVERIFY(first.removeEntry(QStringLiteral("北京"), QStringLiteral("bei jing")));
		QVERIFY(old.flush());
		QVERIFY(entry(old, QStringLiteral("北京")).word.isEmpty());
		old.learn(QStringLiteral("窗口"), QStringLiteral("chuang kou"), true);
		QVERIFY(first.resetRanking());
		QVERIFY(old.flush());
		QCOMPARE(entry(old, QStringLiteral("窗口")).count, 0);
	}

	void importCommitJournalRecoversWithoutDoubleCounting() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		const QString user = dir.filePath(QStringLiteral("pinyin_imports.tsv"));
		const QString imported = dir.filePath(QStringLiteral("import.tsv"));
		QVERIFY(write(imported, "北京\tbei jing\t100\n"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		// 先阻断用户 TSV 文件；读取也会失败，因此先验证旧数据及待保存增量保留。
		QVERIFY(QDir().mkdir(user));
		QString error;
		QVERIFY(!store.importTsv(imported, &error));
		QVERIFY(entry(store, QStringLiteral("北京")).word.isEmpty());
		QCOMPARE(entry(store, QStringLiteral("复位")).count, 1);
		QVERIFY(QDir().rmdir(user));
		QVERIFY(store.importTsv(imported));
		QVERIFY(store.flush());
		// 模拟 JSON 已提交、TSV 尚未物化的崩溃中间状态。
		QJsonObject root = QJsonDocument::fromJson(read(path)).object();
		root.insert(QStringLiteral("userDictionary"), QStringLiteral("# journal\n北京\tbei jing\t100\n"));
		QVERIFY(write(path, QJsonDocument(root).toJson()));
		QVERIFY(QFile::remove(user));
		PinyinUserStore recovered;
		QVERIFY(recovered.load(path));
		QCOMPARE(entry(recovered, QStringLiteral("北京")).count, 100);
		QCOMPARE(entry(recovered, QStringLiteral("复位")).count, 1);
		QVERIFY(recovered.flush());
		QVERIFY(QFile::exists(user));
		QVERIFY(!QJsonDocument::fromJson(read(path)).object().contains(QStringLiteral("userDictionary")));
	}

	void automaticLearningHasRecordLimit() {
		PinyinUserStore store;
		for (int i = 0; i < 10000; ++i)
			store.learn(QString(QChar(0x4e00 + i)), QStringLiteral("fu"), false);
		QCOMPARE(store.entries().size(), 10000);
		QSignalSpy errors(&store, &PinyinUserStore::errorOccurred);
		store.learn(QString(QChar(0x4e00 + 10000)), QStringLiteral("fu"), false);
		QCOMPARE(store.entries().size(), 10000);
		QCOMPARE(errors.count(), 1);
		store.learn(QString(QChar(0x4e00)), QStringLiteral("fu"), false);
		QCOMPARE(entry(store, QString(QChar(0x4e00))).count, 2);
	}

	void learnFromChangedSignalIsNotLostDuringFlush() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		store.learn(QStringLiteral("复位"), QStringLiteral("fu wei"), true);
		bool once = false;
		connect(&store, &PinyinUserStore::changed, &store, [&] {
			if (once) return;
			once = true;
			store.learn(QStringLiteral("窗口"), QStringLiteral("chuang kou"), true);
		});
		QVERIFY(store.flush());
		QVERIFY(store.flush());
		PinyinUserStore other;
		QVERIFY(other.load(path));
		QCOMPARE(entry(other, QStringLiteral("复位")).count, 1);
		QCOMPARE(entry(other, QStringLiteral("窗口")).count, 1);
	}

	void importWriteFailurePreservesPreviousImport() {
		QTemporaryDir dir;
		const QString path = dir.filePath(QStringLiteral("pinyin_learning.json"));
		const QString imported = dir.filePath(QStringLiteral("import.tsv"));
		QVERIFY(write(imported, "北京\tbei jing\t100\n"));
		PinyinUserStore store;
		QVERIFY(store.load(path));
		QVERIFY(store.importTsv(imported));
		QVERIFY(write(imported, "北京\tbei jing\t200\n窗口\tchuang kou\t5\n"));
		QLockFile lock(path + QStringLiteral(".lock"));
		QVERIFY(lock.tryLock(0));
		QString error;
		QVERIFY(!store.importTsv(imported, &error));
		QCOMPARE(entry(store, QStringLiteral("北京")).count, 100);
		QVERIFY(entry(store, QStringLiteral("窗口")).word.isEmpty());
		lock.unlock();
		QVERIFY(store.flush());
		PinyinUserStore other;
		QVERIFY(other.load(path));
		QCOMPARE(entry(other, QStringLiteral("北京")).count, 100);
		QVERIFY(entry(other, QStringLiteral("窗口")).word.isEmpty());
	}

	void importLimitsAndRoundTrip() {
		QTemporaryDir dir;
		const QString imported = dir.filePath(QStringLiteral("import.tsv"));
		QByteArray rows;
		for (int i = 0; i < 10001; ++i) rows += "复\tfu\t1\n";
		QVERIFY(write(imported, rows));
		PinyinUserStore store;
		QString error;
		QVERIFY(!store.importTsv(imported, &error));
		QVERIFY(store.entries().isEmpty());
		QVERIFY(write(imported, "复位\tfu wei\t-1\n"));
		QVERIFY(!store.importTsv(imported));
		QVERIFY(write(imported, "复位\tfu wei\t1000000001\n"));
		QVERIFY(!store.importTsv(imported));
		QVERIFY(write(imported, "复位\tfu wei\t5\n复位\tfu wei\t3\n"));
		QVERIFY(store.importTsv(imported));
		QCOMPARE(entry(store, QStringLiteral("复位")).count, 5);
		const QString exported = dir.filePath(QStringLiteral("export.tsv"));
		QVERIFY(store.exportTsv(exported));
		PinyinUserStore other;
		QVERIFY(other.importTsv(exported));
		QCOMPARE(other.entries().size(), 1);
		QCOMPARE(entry(other, QStringLiteral("复位")).count, 5);
	}
};

QTEST_GUILESS_MAIN(TestPinyinUserStore)
#include "tst_pinyin_user_store.moc"
