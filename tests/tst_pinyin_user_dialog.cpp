#include "input/PinyinUserDialog.h"
#include "input/PinyinUserStore.h"

#include <QApplication>
#include <QFile>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

using namespace svedit;

class TestPinyinUserDialog : public QObject {
	Q_OBJECT
private:
	static void answerConfirmation(QMessageBox::StandardButton answer) {
		QTimer::singleShot(0, [answer] {
			auto *box = qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
			if (box && box->button(answer))
				box->button(answer)->click();
		});
	}

private slots:
	void filtersAndDeletesOnlyVisibleSelection() {
		PinyinUserStore store;
		store.learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
		store.learn(QStringLiteral("实例"), QStringLiteral("shi li"), false);
		PinyinUserDialog dialog(&store);
		auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("pinyinUserTable"));
		auto *filter = dialog.findChild<QLineEdit *>(QStringLiteral("pinyinUserFilter"));
		auto *remove = dialog.findChild<QPushButton *>(QStringLiteral("pinyinUserRemove"));
		QVERIFY(table && filter && remove);
		QCOMPARE(table->rowCount(), 2);
		QVERIFY(!remove->isEnabled());
		filter->setText(QStringLiteral("FUWEI"));
		int visible = -1;
		for (int row = 0; row < table->rowCount(); ++row) {
			if (!table->isRowHidden(row)) {
				QVERIFY(visible < 0);
				visible = row;
			}
		}
		QVERIFY(visible >= 0);
		table->selectRow(visible);
		QVERIFY(remove->isEnabled());
		answerConfirmation(QMessageBox::No);
		remove->click();
		QCOMPARE(store.entries().size(), 2);
		answerConfirmation(QMessageBox::Yes);
		remove->click();
		QCOMPARE(store.entries().size(), 1);
		QCOMPARE(store.entries().first().word, QStringLiteral("实例"));
		QCOMPARE(table->rowCount(), 1);
		filter->clear();
		QVERIFY(!table->isRowHidden(0));
	}

	void resetPreservesWordsAndClearRequiresConfirmation() {
		PinyinUserStore store;
		store.learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
		store.learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
		PinyinUserDialog dialog(&store);
		auto *reset = dialog.findChild<QPushButton *>(QStringLiteral("pinyinUserReset"));
		auto *clear = dialog.findChild<QPushButton *>(QStringLiteral("pinyinUserClear"));
		QVERIFY(reset && clear);
		reset->click();
		QCOMPARE(store.entries().size(), 1);
		QCOMPARE(store.entries().first().count, 0);
		QCOMPARE(store.entries().first().lastUsed, qint64(0));
		QVERIFY(store.entries().first().userWord);
		answerConfirmation(QMessageBox::No);
		clear->click();
		QCOMPARE(store.entries().size(), 1);
		answerConfirmation(QMessageBox::Yes);
		clear->click();
		QVERIFY(store.entries().isEmpty());
		QVERIFY(!clear->isEnabled());
	}

	void importExportAndErrorFeedback() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString source = dir.filePath(QStringLiteral("source.tsv"));
		const QByteArray content = QStringLiteral("复位窗口\tfu wei chuang kou\t3\n").toUtf8();
		QFile file(source);
		QVERIFY(file.open(QIODevice::WriteOnly));
		QCOMPARE(file.write(content), qint64(content.size()));
		file.close();
		PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		PinyinUserDialog dialog(&store);
		QVERIFY(dialog.importTsv(source));
		QCOMPARE(store.entries().size(), 1);
		QCOMPARE(store.entries().first().word, QStringLiteral("复位窗口"));
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), content);
		file.close();
		const QString exported = dir.filePath(QStringLiteral("export.tsv"));
		QVERIFY(dialog.exportTsv(exported));
		PinyinUserStore other;
		QVERIFY(other.importTsv(exported));
		QCOMPARE(other.entries().size(), 1);
		QCOMPARE(other.entries().first().word, QStringLiteral("复位窗口"));
		QVERIFY(!dialog.importTsv(dir.filePath(QStringLiteral("missing.tsv"))));
		auto *status = dialog.findChild<QLabel *>(QStringLiteral("pinyinUserStatus"));
		QVERIFY(status);
		QVERIFY(status->text().contains(QStringLiteral("失败")));
	}

	void managementNeverOverwritesLegacyDictionary() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QFile legacy(dir.filePath(QStringLiteral("pinyin_user.tsv")));
		const QByteArray original = QStringLiteral("旧词\tjiu ci\t5\n").toUtf8();
		QVERIFY(legacy.open(QIODevice::WriteOnly));
		QCOMPARE(legacy.write(original), qint64(original.size()));
		legacy.close();
		PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		store.learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
		PinyinUserDialog dialog(&store);
		auto *clear = dialog.findChild<QPushButton *>(QStringLiteral("pinyinUserClear"));
		QVERIFY(clear);
		answerConfirmation(QMessageBox::Yes);
		clear->click();
		QVERIFY(store.flush());
		QVERIFY(legacy.open(QIODevice::ReadOnly));
		QCOMPARE(legacy.readAll(), original);
	}

	void importAndResetDoNotRewriteLegacyDictionary() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QFile legacy(dir.filePath(QStringLiteral("pinyin_user.tsv")));
		const QByteArray original = QStringLiteral("旧词\tjiu ci\t5\n").toUtf8();
		QVERIFY(legacy.open(QIODevice::WriteOnly));
		QCOMPARE(legacy.write(original), qint64(original.size()));
		legacy.close();
		QFile source(dir.filePath(QStringLiteral("new.tsv")));
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write(QStringLiteral("窗口\tchuang kou\t3\n").toUtf8());
		source.close();
		PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		PinyinUserDialog dialog(&store);
		QVERIFY(dialog.importTsv(source.fileName()));
		QVERIFY(legacy.open(QIODevice::ReadOnly));
		QCOMPARE(legacy.readAll(), original);
		legacy.close();
		auto *reset = dialog.findChild<QPushButton *>(QStringLiteral("pinyinUserReset"));
		QVERIFY(reset);
		reset->click();
		QVERIFY(legacy.open(QIODevice::ReadOnly));
		QCOMPARE(legacy.readAll(), original);
	}

	void clearKeepsImportedWordsAndRemovesLearning() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QFile source(dir.filePath(QStringLiteral("source.tsv")));
		QVERIFY(source.open(QIODevice::WriteOnly));
		source.write(QStringLiteral("窗口\tchuang kou\t3\n").toUtf8());
		source.close();
		PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("pinyin_learning.json"))));
		PinyinUserDialog dialog(&store);
		QVERIFY(dialog.importTsv(source.fileName()));
		store.learn(QStringLiteral("复位窗口"), QStringLiteral("fu wei chuang kou"), true);
		QCOMPARE(store.entries().size(), 2);
		auto *clear = dialog.findChild<QPushButton *>(QStringLiteral("pinyinUserClear"));
		QVERIFY(clear);
		answerConfirmation(QMessageBox::Yes);
		clear->click();
		QCOMPARE(store.entries().size(), 1);
		QCOMPARE(store.entries().first().word, QStringLiteral("窗口"));
	}

	void nullOrDestroyedStoreDisablesManagement() {
		auto *store = new PinyinUserStore;
		PinyinUserDialog dialog(store);
		delete store;
		auto *importButton = dialog.findChild<QPushButton *>(QStringLiteral("pinyinUserImport"));
		QVERIFY(importButton);
		QVERIFY(!importButton->isEnabled());
		QVERIFY(!dialog.importTsv(QStringLiteral("missing.tsv")));
	}
};

QTEST_MAIN(TestPinyinUserDialog)
#include "tst_pinyin_user_dialog.moc"
