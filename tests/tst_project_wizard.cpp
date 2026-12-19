// 从文件列表创建项目向导：预填、环境变量快照、名称/路径同步、写入内容。
#include "project/ProjectWizard.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

using svedit::ProjectWizard;

namespace {

void writeFile(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
}

QLineEdit *edit(ProjectWizard &wizard, const char *name) {
	return wizard.findChild<QLineEdit *>(QString::fromLatin1(name));
}

int envRow(QTableWidget *table, const QString &name) {
	for (int row = 0; row < table->rowCount(); ++row) {
		if (table->item(row, 1) && table->item(row, 1)->text() == name)
			return row;
	}
	return -1;
}

QString readAll(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return QString();
	return QString::fromUtf8(file.readAll());
}

} // namespace

class TestProjectWizard : public QObject {
	Q_OBJECT
private slots:
	// 预填 + 系统环境变量快照写入 -env；-f 用相对路径，不写 -top。
	void createsConfigWithSnapshot() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/main.f"), QStringLiteral("$WIZ_SNAP/a.v\n"));
		writeFile(root + QStringLiteral("/a.v"), QStringLiteral("module a; endmodule\n"));
		qputenv("WIZ_SNAP", "/opt/wiz");

		ProjectWizard wizard(root + QStringLiteral("/main.f"), root);
		QCOMPARE(edit(wizard, "wizardNameEdit")->text(), QStringLiteral("main"));
		QCOMPARE(edit(wizard, "wizardPathEdit")->text(),
			QDir(root).filePath(QStringLiteral("main.svedit-project")));
		QCOMPARE(edit(wizard, "wizardFileListEdit")->text(), QStringLiteral("main.f"));
		QCOMPARE(edit(wizard, "wizardBaseDirEdit")->text(), QDir(root).absolutePath());
		QCOMPARE(edit(wizard, "wizardWorkspaceEdit")->text(), QDir(root).absolutePath());

		auto *table = wizard.findChild<QTableWidget *>(QStringLiteral("wizardEnvTable"));
		QVERIFY(table != nullptr);
		const int row = envRow(table, QStringLiteral("WIZ_SNAP"));
		QVERIFY2(row >= 0, "应扫描出文件列表里引用的变量");
		QCOMPARE(table->item(row, 3)->text(), QStringLiteral("系统环境 · 快照"));
		auto *check = table->cellWidget(row, 0)->findChild<QCheckBox *>();
		QVERIFY(check && check->isChecked());

		QVERIFY(QMetaObject::invokeMethod(&wizard, "accept", Qt::DirectConnection));
		const QString configPath = QDir(root).filePath(QStringLiteral("main.svedit-project"));
		QCOMPARE(wizard.projectPath(), configPath);
		const QString text = readAll(configPath);
		QVERIFY(text.contains(QStringLiteral("\n-doubleClickDrive\n")));
		QVERIFY2(text.contains(QStringLiteral("-name main")), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("-f main.f")), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("-base %1").arg(QDir(root).absolutePath())),
			qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("-env WIZ_SNAP=/opt/wiz")), qPrintable(text));
		QVERIFY2(!text.contains(QStringLiteral("\n-top ")), qPrintable(text));
		qunsetenv("WIZ_SNAP");
	}

	// 文件列表内 # svedit-env 定义的变量不写入 -env（即使系统里也有同名）。
	void fileListDefinedEnvIsNotWritten() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/main.f"), QStringLiteral(
			"# svedit-env start\n"
			"LOCAL_VAR=/local\n"
			"# svedit-env end\n"
			"$LOCAL_VAR/a.v\n"));
		writeFile(root + QStringLiteral("/a.v"), QStringLiteral("module a; endmodule\n"));
		qputenv("LOCAL_VAR", "/system");

		ProjectWizard wizard(root + QStringLiteral("/main.f"), root);
		auto *table = wizard.findChild<QTableWidget *>(QStringLiteral("wizardEnvTable"));
		QVERIFY(table != nullptr);
		const int row = envRow(table, QStringLiteral("LOCAL_VAR"));
		QVERIFY(row >= 0);
		QCOMPARE(table->item(row, 3)->text(), QStringLiteral("文件列表内定义"));
		auto *check = table->cellWidget(row, 0)->findChild<QCheckBox *>();
		QVERIFY(check && !check->isChecked());
		QVERIFY(!check->isEnabled());
		QVERIFY(QMetaObject::invokeMethod(&wizard, "accept", Qt::DirectConnection));
		const QString text = readAll(QDir(root).filePath(QStringLiteral("main.svedit-project")));
		QVERIFY2(!text.contains(QStringLiteral("-env LOCAL_VAR")), qPrintable(text));
		qunsetenv("LOCAL_VAR");
	}

	// 缺失变量默认可留空（不写）；填写后写入 -env。
	void missingEnvIsOptional() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/main.f"), QStringLiteral("$WIZ_MISSING/a.v\n"));
		qunsetenv("WIZ_MISSING");

		{
			ProjectWizard wizard(root + QStringLiteral("/main.f"), root);
			auto *table = wizard.findChild<QTableWidget *>(QStringLiteral("wizardEnvTable"));
			QVERIFY(table != nullptr);
			const int row = envRow(table, QStringLiteral("WIZ_MISSING"));
			QVERIFY(row >= 0);
			QCOMPARE(table->item(row, 3)->text(), QStringLiteral("缺失（可填写）"));
			auto *value = qobject_cast<QLineEdit *>(table->cellWidget(row, 2));
			QVERIFY(value != nullptr);
			QVERIFY(value->text().isEmpty());
			QVERIFY(QMetaObject::invokeMethod(&wizard, "accept", Qt::DirectConnection));
			const QString text = readAll(QDir(root).filePath(
				QStringLiteral("main.svedit-project")));
			QVERIFY2(!text.contains(QStringLiteral("-env WIZ_MISSING")), qPrintable(text));
		}
		QFile::remove(QDir(root).filePath(QStringLiteral("main.svedit-project")));
		{
			ProjectWizard wizard(root + QStringLiteral("/main.f"), root);
			auto *table = wizard.findChild<QTableWidget *>(QStringLiteral("wizardEnvTable"));
			const int row = envRow(table, QStringLiteral("WIZ_MISSING"));
			QVERIFY(row >= 0);
			auto *value = qobject_cast<QLineEdit *>(table->cellWidget(row, 2));
			QVERIFY(value != nullptr);
			value->setText(QStringLiteral("/opt/missing"));
			QVERIFY(QMetaObject::invokeMethod(&wizard, "accept", Qt::DirectConnection));
			const QString text = readAll(QDir(root).filePath(
				QStringLiteral("main.svedit-project")));
			QVERIFY2(text.contains(QStringLiteral("-env WIZ_MISSING=/opt/missing")),
				qPrintable(text));
		}
	}

	// 项目名与配置文件路径互相同步。
	void nameAndPathStayInSync() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/main.f"), QStringLiteral("a.v\n"));
		ProjectWizard wizard(root + QStringLiteral("/main.f"), root);
		QLineEdit *name = edit(wizard, "wizardNameEdit");
		QLineEdit *path = edit(wizard, "wizardPathEdit");
		name->setText(QStringLiteral("renamed"));
		emit name->textEdited(name->text());
		QCOMPARE(QFileInfo(path->text()).fileName(),
			QStringLiteral("renamed.svedit-project"));

		path->setText(QDir(root).filePath(QStringLiteral("third.svedit-project")));
		emit path->textEdited(path->text());
		QCOMPARE(name->text(), QStringLiteral("third"));
	}

	// UVM_HOME 存在时默认勾选加载 UVM 并写 -uvm_home/-uvm。
	void uvmHomeIsDetectedAndWritten() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/main.f"), QStringLiteral("a.v\n"));
		writeFile(root + QStringLiteral("/uvm/src/uvm_pkg.sv"),
			QStringLiteral("package uvm_pkg; endpackage\n"));
		qputenv("UVM_HOME", QDir(root).filePath(QStringLiteral("uvm")).toLocal8Bit());

		ProjectWizard wizard(root + QStringLiteral("/main.f"), root);
		auto *uvm = wizard.findChild<QCheckBox *>(QStringLiteral("wizardUvmCheck"));
		QVERIFY(uvm != nullptr);
		QVERIFY(uvm->isVisibleTo(&wizard));
		QVERIFY(uvm->isChecked());
		QVERIFY(QMetaObject::invokeMethod(&wizard, "accept", Qt::DirectConnection));
		const QString text = readAll(QDir(root).filePath(QStringLiteral("main.svedit-project")));
		QVERIFY2(text.contains(QStringLiteral("-uvm_home %1")
			.arg(QDir(root).filePath(QStringLiteral("uvm")))), qPrintable(text));
		QVERIFY2(text.contains(QStringLiteral("-uvm\n")), qPrintable(text));
		qunsetenv("UVM_HOME");
	}
};

QTEST_MAIN(TestProjectWizard)
#include "tst_project_wizard.moc"
