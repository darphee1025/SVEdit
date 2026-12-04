// 修复向导 UI：默认替换、逐行编辑、备份开关与密集坏字节保护。
#include "app/EncodingRepairDialog.h"

#include <QCheckBox>
#include <QDir>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using svedit::EncodingIssue;
using svedit::EncodingRepairDialog;

namespace {

EncodingIssue issueAt(int offset, int length, int line, const QByteArray &bytes) {
	EncodingIssue issue;
	issue.byteOffset = offset;
	issue.byteLength = length;
	issue.line = line;
	issue.column = 1;
	issue.bytes = bytes;
	issue.context = QStringLiteral("// x[%1]y")
		.arg(QString::fromLatin1(bytes.toHex()));
	return issue;
}

} // namespace

class TestEncodingRepairDialog : public QObject {
	Q_OBJECT

private slots:
	void editsFollowTableText() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("broken.sv"));
		EncodingRepairDialog dialog(path,
			{issueAt(10, 1, 2, QByteArray("\x81")),
				issueAt(30, 2, 3, QByteArray("\xE4\xB8"))}, 100);
		auto *table = dialog.findChild<QTableWidget *>(QStringLiteral("encodingRepairTable"));
		QVERIFY(table);
		QCOMPARE(table->rowCount(), 2);
		QCOMPARE(table->item(0, 5)->text(), QStringLiteral("?"));
		QCOMPARE(table->item(1, 5)->text(), QStringLiteral("?"));

		table->item(0, 5)->setText(QStringLiteral("×"));
		table->item(1, 5)->setText(QString());
		const QVector<svedit::EncodingRepairEdit> edits = dialog.edits();
		QCOMPARE(edits.size(), 2);
		QCOMPARE(edits.at(0).byteOffset, 10);
		QCOMPARE(edits.at(0).replacement, QStringLiteral("×"));
		QCOMPARE(edits.at(1).byteOffset, 30);
		QVERIFY(edits.at(1).replacement.isEmpty());
	}

	void backupStartsUncheckedAndProposesPathWhenEnabled() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("broken.sv"));
		EncodingRepairDialog dialog(path, {issueAt(0, 1, 1, QByteArray("\x81"))}, 10);
		auto *backup = dialog.findChild<QCheckBox *>(QStringLiteral("encodingRepairBackup"));
		auto *backupPath = dialog.findChild<QLineEdit *>(
			QStringLiteral("encodingRepairBackupPath"));
		QVERIFY(backup);
		QVERIFY(backupPath);
		QVERIFY(!dialog.backupRequested());
		QVERIFY(dialog.backupPath().isEmpty());

		backup->setChecked(true);
		QVERIFY(dialog.backupRequested());
		QVERIFY(!dialog.backupPath().isEmpty());
		QCOMPARE(dialog.backupPath(), path + QStringLiteral(".bak"));
	}

	void usesChineseCancelButton() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		EncodingRepairDialog dialog(dir.filePath(QStringLiteral("broken.sv")),
			{issueAt(0, 1, 1, QByteArray("\x81"))}, 10);
		bool found = false;
		for (QPushButton *button : dialog.findChildren<QPushButton *>()) {
			if (button->text() == QStringLiteral("取消"))
				found = true;
		}
		QVERIFY(found);
	}

	void denseFileDisablesApply() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVector<EncodingIssue> issues;
		for (int i = 0; i < 300; ++i)
			issues.append(issueAt(i, 1, i + 1, QByteArray("\x81")));
		EncodingRepairDialog dialog(dir.filePath(QStringLiteral("gbk.sv")), issues, 600);
		auto *apply = dialog.findChild<QPushButton *>(QStringLiteral("encodingRepairApply"));
		QVERIFY(apply);
		QVERIFY(!apply->isEnabled());
		QVERIFY(dialog.findChild<QWidget *>(
			QStringLiteral("encodingRepairDenseWarning")) != nullptr);
	}
};

QTEST_MAIN(TestEncodingRepairDialog)
#include "tst_encoding_repair_dialog.moc"
