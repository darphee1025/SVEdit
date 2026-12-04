#include "app/P4SubmitDialog.h"
#include "input/TextInputPlainTextEdit.h"

#include <QDir>
#include <QFile>
#include <QCheckBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using svedit::P4Client;
using svedit::P4SubmitDialog;

namespace {

QByteArray readFile(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return QByteArray();
	return file.readAll();
}

QString makeP4Script(const QString &dirPath) {
	const QString path = QDir(dirPath).filePath(QStringLiteral("p4"));
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return QString();
	file.write("#!/bin/sh\n"
		"echo \"$@\" >> \"$P4_TEST_LOG\"\n"
		"echo '//depot/proj/top.sv#3 - edit default change (text)'\n"
		"echo '//depot/proj/old.sv#1 - add change 42 (text)'\n"
		"exit 0\n");
	file.close();
	QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
	return path;
}

} // namespace

class TestP4SubmitDialog : public QObject {
	Q_OBJECT

private slots:
	void listsDefaultAndNumberedOpenedFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString script = makeP4Script(dir.path());
		QVERIFY(!script.isEmpty());
		const QString log = dir.filePath(QStringLiteral("p4.log"));
		const QByteArray oldPath = qgetenv("PATH");
		const QByteArray oldLog = qgetenv("P4_TEST_LOG");
		qputenv("PATH", dir.path().toLocal8Bit() + ':' + oldPath);
		qputenv("P4_TEST_LOG", log.toLocal8Bit());

		P4Client client{ dir.path(), QStringLiteral("demo"), QString(), QString() };
		P4SubmitDialog dialog(client, dir.path());
		dialog.show();
		QTableWidget *table = dialog.findChild<QTableWidget *>(QStringLiteral("p4OpenedTable"));
		QVERIFY(table);
		QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 2, 2000);
		QCOMPARE(table->item(0, 2)->text(), QStringLiteral("edit"));
		QCOMPARE(table->item(1, 3)->text(), QStringLiteral("change 42"));
		auto *defaultCheck = qobject_cast<QCheckBox *>(table->cellWidget(0, 0));
		auto *numberedCheck = qobject_cast<QCheckBox *>(table->cellWidget(1, 0));
		QVERIFY(defaultCheck);
		QVERIFY(numberedCheck);
		QVERIFY(defaultCheck->isEnabled());
		QVERIFY(!numberedCheck->isEnabled());

		QPushButton *submit = dialog.findChild<QPushButton *>(QStringLiteral("p4SubmitButton"));
		QVERIFY(submit);
		QVERIFY(!submit->isEnabled());
		defaultCheck->setChecked(true);
		QVERIFY(!submit->isEnabled());
		auto *description = dialog.findChild<QPlainTextEdit *>(QStringLiteral("p4SubmitDescription"));
		QVERIFY(description);
		description->setPlainText(QStringLiteral("测试提交说明"));
		QTRY_VERIFY(submit->isEnabled());

		qputenv("PATH", oldPath);
		qputenv("P4_TEST_LOG", oldLog);
		QVERIFY(QString::fromLocal8Bit(readFile(log)).contains(QStringLiteral("opened")));
	}

	void preferredDefaultFilesArePreselected() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString script = makeP4Script(dir.path());
		QVERIFY(!script.isEmpty());
		const QByteArray oldPath = qgetenv("PATH");
		const QByteArray oldLog = qgetenv("P4_TEST_LOG");
		qputenv("PATH", dir.path().toLocal8Bit() + ':' + oldPath);
		qputenv("P4_TEST_LOG", dir.filePath(QStringLiteral("p4.log")).toLocal8Bit());

		P4Client client{ dir.path(), QStringLiteral("demo"), QString(), QString() };
		P4SubmitDialog dialog(client, dir.path());
		dialog.setPreferredDepotPaths({ QStringLiteral("//depot/proj/top.sv") });
		dialog.show();
		QTableWidget *table = dialog.findChild<QTableWidget *>(QStringLiteral("p4OpenedTable"));
		QVERIFY(table);
		QTRY_COMPARE_WITH_TIMEOUT(table->rowCount(), 2, 2000);
		auto *defaultCheck = qobject_cast<QCheckBox *>(table->cellWidget(0, 0));
		auto *numberedCheck = qobject_cast<QCheckBox *>(table->cellWidget(1, 0));
		QVERIFY(defaultCheck);
		QVERIFY(numberedCheck);
		QVERIFY(defaultCheck->isChecked());
		QVERIFY(!numberedCheck->isChecked());

		qputenv("PATH", oldPath);
		qputenv("P4_TEST_LOG", oldLog);
	}

	void descriptionUsesBuiltinInputWidget() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		P4Client client{ dir.path(), QStringLiteral("demo"), QString(), QString() };
		P4SubmitDialog dialog(client, dir.path());
		auto *description = dialog.findChild<svedit::TextInputPlainTextEdit *>(
			QStringLiteral("p4SubmitDescription"));
		QVERIFY2(description != nullptr,
			"P4 提交说明必须使用支持内置拼音的多行输入控件");
		QVERIFY(!description->builtinInputEnabled());
		dialog.setBuiltinInputEnabled(true);
		QVERIFY(description->builtinInputEnabled());
		description->setPlainText(QStringLiteral("中文提交说明"));
		QCOMPARE(description->toPlainText(), QStringLiteral("中文提交说明"));
	}
};

QTEST_MAIN(TestP4SubmitDialog)
#include "tst_p4_submit_dialog.moc"
