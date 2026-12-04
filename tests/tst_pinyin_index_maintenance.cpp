#include "input/PinyinEngine.h"
#include "input/PinyinIndexMaintenance.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;

class TestPinyinIndexMaintenance : public QObject {
	Q_OBJECT

private slots:
	void generatesValidIndexWithoutChangingSources() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString dictionary = dir.filePath(QStringLiteral("pinyin_full.tsv"));
		const QString userFile = dir.filePath(QStringLiteral("pinyin_user.tsv"));
		QFile source(dictionary);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("中国\tzhong guo\t100\n上海\t shang hai\t90\n");
		source.close();
		QFile user(userFile);
		QVERIFY(user.open(QIODevice::WriteOnly));
		user.write("私有词\tsi you ci\t999\n");
		user.close();
		const QByteArray sourceBefore = [&dictionary] {
			QFile file(dictionary);
			return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
		}();
		const QByteArray userBefore = [&userFile] {
			QFile file(userFile);
			return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
		}();

		const QString generator = QDir(QCoreApplication::applicationDirPath())
			.filePath(QStringLiteral("svedit_pinyin_index"));
		auto state = PinyinIndexMaintenance::inspect(dictionary, generator);
		QCOMPARE(state.status, PinyinIndexMaintenance::Status::Missing);
		QVERIFY(state.directoryWritable);
		PinyinIndexMaintenance task;
		QSignalSpy finished(&task, &PinyinIndexMaintenance::finished);
		QString error;
		QVERIFY2(task.startGenerate(state, &error), qPrintable(error));
		QVERIFY(finished.wait(10000));
		QCOMPARE(finished.count(), 1);
		QCOMPARE(finished.at(0).at(0).toBool(), true);
		QVERIFY2(PinyinEngine::validateIndexCache(state.indexPath, dictionary, &error), qPrintable(error));
		QCOMPARE(PinyinIndexMaintenance::inspect(dictionary, generator).status,
			PinyinIndexMaintenance::Status::Valid);

		QFile sourceAfter(dictionary);
		QVERIFY(sourceAfter.open(QIODevice::ReadOnly));
		QCOMPARE(sourceAfter.readAll(), sourceBefore);
		QFile userAfter(userFile);
		QVERIFY(userAfter.open(QIODevice::ReadOnly));
		QCOMPARE(userAfter.readAll(), userBefore);
	}

	void detectsDamageAndDeletesOnlyIndex() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString dictionary = dir.filePath(QStringLiteral("words.tsv"));
		QFile source(dictionary);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("中国\tzhong guo\t100\n");
		source.close();
		const QString generator = QDir(QCoreApplication::applicationDirPath())
			.filePath(QStringLiteral("svedit_pinyin_index"));
		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionaryUncached(dictionary, &error), qPrintable(error));
		auto state = PinyinIndexMaintenance::inspect(dictionary, generator);
		QVERIFY2(engine.saveIndexCache(state.indexPath, &error), qPrintable(error));
		QFile index(state.indexPath);
		QVERIFY(index.open(QIODevice::Append));
		index.write("trailing");
		index.close();
		QCOMPARE(PinyinIndexMaintenance::inspect(dictionary, generator).status,
			PinyinIndexMaintenance::Status::Corrupt);
		QVERIFY(PinyinIndexMaintenance::removeIndex(state, &error));
		QVERIFY(!QFileInfo::exists(state.indexPath));
		QVERIFY(QFileInfo::exists(dictionary));
		QCOMPARE(PinyinIndexMaintenance::inspect(dictionary, generator).status,
			PinyinIndexMaintenance::Status::Missing);
	}

	void cancellationKeepsPreviousIndex() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString dictionary = dir.filePath(QStringLiteral("words.tsv"));
		QFile source(dictionary);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("中国\tzhong guo\t100\n");
		source.close();
		const QString realGenerator = QDir(QCoreApplication::applicationDirPath())
			.filePath(QStringLiteral("svedit_pinyin_index"));
		PinyinEngine engine;
		QString error;
		QVERIFY2(engine.loadDictionaryUncached(dictionary, &error), qPrintable(error));
		const QString index = dir.filePath(QStringLiteral("words.index"));
		QVERIFY2(engine.saveIndexCache(index, &error), qPrintable(error));
		QFile oldIndex(index);
		QVERIFY(oldIndex.open(QIODevice::ReadOnly));
		const QByteArray before = oldIndex.readAll();
		oldIndex.close();

		const QString slowGenerator = dir.filePath(QStringLiteral("slow-generator"));
		QFile script(slowGenerator);
		QVERIFY(script.open(QIODevice::WriteOnly));
		QString quotedGenerator = realGenerator;
		quotedGenerator.replace(QLatin1Char('\''), QStringLiteral("'\\''"));
		script.write("#!/bin/sh\nsleep 2\nexec '" + quotedGenerator.toUtf8()
			+ "' \"$1\" \"$2\"\n");
		script.close();
		QVERIFY(QFile::setPermissions(slowGenerator, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
		auto state = PinyinIndexMaintenance::inspect(dictionary, slowGenerator);
		PinyinIndexMaintenance task;
		QSignalSpy finished(&task, &PinyinIndexMaintenance::finished);
		QVERIFY2(task.startGenerate(state, &error), qPrintable(error));
		task.cancel();
		QVERIFY(finished.wait(5000));
		QCOMPARE(finished.count(), 1);
		QCOMPARE(finished.at(0).at(0).toBool(), false);
		QVERIFY(finished.at(0).at(1).toString().contains(QStringLiteral("已取消")));
		QFile after(index);
		QVERIFY(after.open(QIODevice::ReadOnly));
		QCOMPARE(after.readAll(), before);
	}

	void reportsMissingGeneratorAndReadOnlyDirectory() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString dictionary = dir.filePath(QStringLiteral("words.tsv"));
		QFile source(dictionary);
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write("中国\tzhong guo\t100\n");
		source.close();
		const QString missingGenerator = dir.filePath(QStringLiteral("missing-generator"));
		auto state = PinyinIndexMaintenance::inspect(dictionary, missingGenerator);
		QCOMPARE(state.status, PinyinIndexMaintenance::Status::GeneratorMissing);
		PinyinIndexMaintenance task;
		QString error;
		QVERIFY(!task.startGenerate(state, &error));
		QCOMPARE(error, QStringLiteral("找不到可执行的索引生成器"));

		const QFile::Permissions oldPermissions = QFileInfo(dir.path()).permissions();
		QVERIFY(QFile::setPermissions(dir.path(), QFile::ReadOwner | QFile::ExeOwner));
		if (QFileInfo(dir.path()).isWritable()) {
			QVERIFY(QFile::setPermissions(dir.path(), oldPermissions));
			QSKIP("当前用户可绕过目录权限位（例如 root），无法用 chmod 验证");
		}
		state = PinyinIndexMaintenance::inspect(dictionary, missingGenerator);
		QVERIFY(!state.directoryWritable);
		PinyinIndexMaintenance readOnlyTask;
		QVERIFY(!readOnlyTask.startGenerate(state, &error));
		QCOMPARE(error, QStringLiteral("索引目录不可写，请联系管理员"));
		QVERIFY(QFile::setPermissions(dir.path(), oldPermissions));
	}
};

QTEST_GUILESS_MAIN(TestPinyinIndexMaintenance)
#include "tst_pinyin_index_maintenance.moc"
