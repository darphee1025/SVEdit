// 文件管理器启动：Exec 字段码剥离、参数拼装与候选顺序（不真正启动进程）。
#include "app/FileManagerLauncher.h"

#include <QDir>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QtTest>

using svedit::filemanager::argumentsFor;
using svedit::filemanager::buildCandidates;
using svedit::filemanager::LaunchSpec;
using svedit::filemanager::reveal;
using svedit::filemanager::stripDesktopFieldCodes;

class TestFileManagerLauncher : public QObject {
	Q_OBJECT

private slots:
	void stripsDesktopFieldCodes() {
		QCOMPARE(stripDesktopFieldCodes(QStringLiteral("dolphin %u")),
			QStringLiteral("dolphin"));
		QCOMPARE(stripDesktopFieldCodes(QStringLiteral("/usr/bin/dde-file-manager -n %U")),
			QStringLiteral("/usr/bin/dde-file-manager -n"));
		QCOMPARE(stripDesktopFieldCodes(QStringLiteral("nautilus --browser %F")),
			QStringLiteral("nautilus --browser"));
		QCOMPARE(stripDesktopFieldCodes(QStringLiteral("echo 100%%")),
			QStringLiteral("echo 100%"));
	}

	void passesDirectoryAsPlainArgument() {
		const QStringList args = argumentsFor(QStringLiteral("/usr/bin/dolphin"),
			QStringLiteral("/tmp/demo dir"));
		QCOMPARE(args, QStringList{QStringLiteral("/tmp/demo dir")});
	}

	void envOverrideBecomesFirstCandidate() {
		const QByteArray previous = qgetenv("SVEDIT_FILE_MANAGER");
		qputenv("SVEDIT_FILE_MANAGER", QByteArrayLiteral("/bin/sh"));
		const QVector<LaunchSpec> candidates = buildCandidates(QStringLiteral("/tmp"));
		if (previous.isEmpty())
			qunsetenv("SVEDIT_FILE_MANAGER");
		else
			qputenv("SVEDIT_FILE_MANAGER", previous);
		QVERIFY(!candidates.isEmpty());
		QCOMPARE(QFileInfo(candidates.first().program).fileName(), QStringLiteral("sh"));
		QCOMPARE(candidates.first().arguments, QStringList{QStringLiteral("/tmp")});
	}

	void missingDirectoryIsRejected() {
		QStringList notes;
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(!reveal(QDir(dir.path()).filePath(QStringLiteral("nope")), QString(), &notes));
		QVERIFY(!notes.isEmpty());
	}
};

QTEST_GUILESS_MAIN(TestFileManagerLauncher)
#include "tst_file_manager_launcher.moc"
