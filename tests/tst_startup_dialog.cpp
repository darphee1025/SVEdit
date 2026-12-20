// 启动选择窗口与最近文件历史：不自动加载旧工程，快捷项只列仍存在的文件。
#include "app/StartupDialog.h"
#include "settings/RecentFiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QListWidget>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QTemporaryDir>
#include <QtTest>

using svedit::RecentFileEntry;
using svedit::StartupDialog;
using svedit::recent_files::existingRecentFiles;
using svedit::recent_files::recordRecentFile;
using svedit::recent_files::sanitizeRecentFiles;

namespace {

QString writeFile(const QString &dir, const QString &name, const QByteArray &content) {
	const QString path = QDir(dir).filePath(name);
	QFile file(path);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		file.write(content);
	return QFileInfo(path).absoluteFilePath();
}

} // namespace

class TestStartupDialog : public QObject {
	Q_OBJECT

private slots:
	void recentFilesDeduplicateAndKeepNewestFirst() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString first = writeFile(dir.path(), QStringLiteral("first.sv"), "a");
		const QString second = writeFile(dir.path(), QStringLiteral("second.sv"), "b");
		const QString third = writeFile(dir.path(), QStringLiteral("third.sv"), "c");

		QVector<RecentFileEntry> files;
		recordRecentFile(files, first, 100);
		recordRecentFile(files, second, 200);
		recordRecentFile(files, third, 300);
		QCOMPARE(files.size(), 3);
		QCOMPARE(files.at(0).path, third);
		QCOMPARE(files.at(1).path, second);

		recordRecentFile(files, second, 400);
		QCOMPARE(files.size(), 3);
		QCOMPARE(files.at(0).path, second);
		QCOMPARE(files.at(1).path, third);
		QCOMPARE(files.at(2).path, first);

		QVector<RecentFileEntry> capped = files;
		recordRecentFile(capped, first, 500, 2);
		QCOMPARE(capped.size(), 2);
		QCOMPARE(capped.at(0).path, first);
	}

	void recentFilesKeepAtMostTwenty() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVector<RecentFileEntry> files;
		QString newest;
		for (int i = 0; i < 25; ++i) {
			newest = writeFile(dir.path(), QStringLiteral("f%1.sv").arg(i), "x");
			recordRecentFile(files, newest, i + 1);
		}
		QCOMPARE(files.size(), svedit::recent_files::kRecentFileLimit);
		QCOMPARE(files.first().path, newest);
		QCOMPARE(sanitizeRecentFiles(files, 0).size(), svedit::recent_files::kRecentFileLimit);
	}

	void recentFilesFilterMissingEntries() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString alive = writeFile(dir.path(), QStringLiteral("alive.sv"), "a");
		const QString gone = QDir(dir.path()).filePath(QStringLiteral("gone.sv"));
		QVector<RecentFileEntry> files{
			{ gone, 300 },
			{ alive, 200 },
			{ gone, 100 }, // 去重
		};
		const QVector<RecentFileEntry> existing = existingRecentFiles(files, 8);
		QCOMPARE(existing.size(), 1);
		QCOMPARE(existing.first().path, alive);
		QCOMPARE(sanitizeRecentFiles(files, 1).size(), 1);
	}

	void listsRecentShortcutsAndOpensProjectOnDoubleClick() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString project = writeFile(dir.path(), QStringLiteral("chip.svedit-project"),
			"-name chip\n");
		const QString fileListPath = writeFile(dir.path(), QStringLiteral("rtl.f"),
			"rtl/top.sv\n");
		const QString source = writeFile(dir.path(), QStringLiteral("top.sv"),
			"module top; endmodule\n");
		const QString missing = QDir(dir.path()).filePath(QStringLiteral("missing.sv"));

		QVector<svedit::ProjectHistoryEntry> projects{
			{ fileListPath, QStringLiteral("filelist"), 200 },
			{ project, QStringLiteral("project"), 300 },
			{ QDir(dir.path()).filePath(QStringLiteral("gone.svedit-project")),
				QStringLiteral("project"), 100 },
		};
		QVector<RecentFileEntry> files{
			{ source, 300 },
			{ missing, 200 },
		};

		StartupDialog dialog(projects, files, 0);
		auto *tagline = dialog.findChild<QLabel *>(QStringLiteral("startupTagline"));
		QVERIFY(tagline && tagline->text() == QStringLiteral("RTL 设计与验证工作台"));
		dialog.show();
		QVERIFY(QTest::qWaitForWindowExposed(&dialog));
		auto *projectList = dialog.findChild<QListWidget *>(QStringLiteral("startupProjectList"));
		auto *fileList = dialog.findChild<QListWidget *>(QStringLiteral("startupFileList"));
		QVERIFY(projectList && fileList);
		QVERIFY2(projectList->height() >= 150,
			qPrintable(QStringLiteral("project list height=%1").arg(projectList->height())));
		QVERIFY2(fileList->height() >= 150,
			qPrintable(QStringLiteral("file list height=%1").arg(fileList->height())));
		QCOMPARE(projectList->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
		QCOMPARE(fileList->horizontalScrollBarPolicy(), Qt::ScrollBarAlwaysOff);
		QCOMPARE(projectList->count(), 2);
		QCOMPARE(fileList->count(), 1);
		QCOMPARE(projectList->item(0)->data(Qt::UserRole).toString(), project);
		QCOMPARE(projectList->item(1)->data(Qt::UserRole).toString(), fileListPath);
		QCOMPARE(fileList->item(0)->data(Qt::UserRole).toString(), source);
		QVERIFY(projectList->item(0)->text().startsWith(QStringLiteral("chip ")));

		projectList->setCurrentRow(0);
		projectList->itemDoubleClicked(projectList->item(0));
		QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
		QCOMPARE(dialog.choice(), StartupDialog::Choice::Project);
		QCOMPARE(dialog.selectedPath(), project);
	}

	void opensRecentFileAndProvidesPickerButtons() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString source = writeFile(dir.path(), QStringLiteral("top.sv"),
			"module top; endmodule\n");
		QVector<RecentFileEntry> files{ { source, 300 } };

		{
			StartupDialog dialog({}, files, 0);
			dialog.show();
			QVERIFY(QTest::qWaitForWindowExposed(&dialog));
			auto *fileList = dialog.findChild<QListWidget *>(QStringLiteral("startupFileList"));
			QVERIFY(fileList);
			fileList->setCurrentRow(0);
			fileList->itemActivated(fileList->item(0));
			QCOMPARE(dialog.choice(), StartupDialog::Choice::File);
			QCOMPARE(dialog.selectedPath(), source);
		}
		{
			StartupDialog dialog({}, {}, 0);
			auto *openProject = dialog.findChild<QPushButton *>(
				QStringLiteral("startupOpenProjectButton"));
			auto *openFile = dialog.findChild<QPushButton *>(
				QStringLiteral("startupOpenFileButton"));
			QVERIFY(openProject && openFile);
			openProject->click();
			QCOMPARE(dialog.choice(), StartupDialog::Choice::Project);
			QVERIFY(dialog.selectedPath().isEmpty());
		}
		{
			StartupDialog dialog({}, {}, 0);
			auto *newProject = dialog.findChild<QPushButton *>(
				QStringLiteral("startupNewProjectButton"));
			QVERIFY(newProject != nullptr);
			QCOMPARE(newProject->text(), QStringLiteral("新建项目…"));
			newProject->click();
			QCOMPARE(dialog.choice(), StartupDialog::Choice::NewProject);
			QVERIFY(dialog.selectedPath().isEmpty());
		}
		{
			StartupDialog dialog({}, {}, 0);
			auto *openFile = dialog.findChild<QPushButton *>(
				QStringLiteral("startupOpenFileButton"));
			QVERIFY(openFile);
			openFile->click();
			QCOMPARE(dialog.choice(), StartupDialog::Choice::File);
			QVERIFY(dialog.selectedPath().isEmpty());
		}
	}

	void blankAndSessionChoices() {
		StartupDialog blankDialog({}, {}, 0);
		QVERIFY(blankDialog.findChild<QPushButton *>(
			QStringLiteral("startupResumeButton")) == nullptr);
		blankDialog.findChild<QPushButton *>(QStringLiteral("startupBlankButton"))->click();
		QCOMPARE(blankDialog.choice(), StartupDialog::Choice::Blank);
		QVERIFY(blankDialog.selectedPath().isEmpty());

		StartupDialog sessionDialog({}, {}, 3);
		auto *resume = sessionDialog.findChild<QPushButton *>(
			QStringLiteral("startupResumeButton"));
		QVERIFY(resume != nullptr);
		QVERIFY(resume->text().contains(QStringLiteral("3")));
		resume->click();
		QCOMPARE(sessionDialog.choice(), StartupDialog::Choice::ResumeSession);
	}
	void restoreFileLimitSpinClampsAndExposesValue() {
		StartupDialog dialog({}, {}, 0, 8);
		auto *spin = dialog.findChild<QSpinBox *>(
			QStringLiteral("startupRestoreFileLimit"));
		QVERIFY(spin);
		QCOMPARE(spin->minimum(), 0);
		QCOMPARE(spin->maximum(), 20);
		QCOMPARE(spin->value(), 8);
		QCOMPARE(dialog.projectRestoreFileLimit(), 8);
		spin->setValue(20);
		QCOMPARE(dialog.projectRestoreFileLimit(), 20);
		spin->setValue(0);
		QCOMPARE(dialog.projectRestoreFileLimit(), 0);

		StartupDialog clamped({}, {}, 0, 99);
		QCOMPARE(clamped.projectRestoreFileLimit(), 20);
		StartupDialog negative({}, {}, 0, -3);
		QCOMPARE(negative.projectRestoreFileLimit(), 0);
	}

};

QTEST_MAIN(TestStartupDialog)
#include "tst_startup_dialog.moc"
