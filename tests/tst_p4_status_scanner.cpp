// P4 状态扫描：fstat 记录解析、六类状态映射、p4 缺失时的失败路径。
#include "perforce/P4StatusScanner.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;

namespace {

void writeFile(const QString &path) {
	QFile file(path);
	QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
	file.write("module demo; endmodule\n");
}

QString makeFakeP4(const QString &dirPath, const QString &root, bool emptyOutput = false) {
	const QString path = QDir(dirPath).filePath(QStringLiteral("p4"));
	QString script = QStringLiteral("#!/bin/sh\n");
	if (!emptyOutput) {
		script += QStringLiteral(
			"root='%1'\n"
			"rec() {\n"
			"  echo \"... depotFile //depot/$1\"\n"
			"  echo \"... clientFile $root/$1\"\n"
			"  echo \"... headRev $2\"\n"
			"  echo \"... haveRev $3\"\n"
			"  if [ -n \"$4\" ]; then echo \"... action $4\"; fi\n"
			"  echo\n"
			"}\n"
			"rec p4_add.sv 0 0 add\n"
			"rec p4_edit.sv 3 3 edit\n"
			"rec p4_clean.sv 2 2 ''\n"
			"rec p4_diff.sv 5 2 ''\n"
			"rec p4_conflict.sv 4 3 edit\n").arg(root);
	}
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return QString();
	file.write(script.toUtf8());
	file.close();
	QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
	return QDir(dirPath).path();
}

} // namespace

class TestP4StatusScanner : public QObject {
	Q_OBJECT

private slots:
	void mapsFstatRecordsToSixStatuses() {
		QTemporaryDir root;
		QTemporaryDir bin;
		QVERIFY(root.isValid() && bin.isValid());
		const QString r = QFileInfo(root.path()).canonicalFilePath();
		for (const QString &name : { QStringLiteral("p4_add.sv"), QStringLiteral("p4_edit.sv"),
			QStringLiteral("p4_clean.sv"), QStringLiteral("p4_diff.sv"),
			QStringLiteral("p4_conflict.sv"), QStringLiteral("p4_free.sv") }) {
			writeFile(QDir(r).filePath(name));
		}
		const QString scriptDir = makeFakeP4(bin.path(), r);
		QVERIFY(!scriptDir.isEmpty());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);

		p4::StatusScanner scanner;
		scanner.setClients({ P4Client{ r, QStringLiteral("demo"), QString(), QString() } });
		QHash<QString, p4::FileStatus> statuses;
		bool done = false;
		connect(&scanner, &p4::StatusScanner::statusesReady, this,
			[&](const QHash<QString, p4::FileStatus> &result) {
				statuses = result;
				done = true;
			});
		scanner.scan(r);
		QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
		qputenv("PATH", oldPath);

		auto status = [&](const QString &name) {
			return statuses.value(QDir(r).filePath(name), p4::FileStatus::NotManaged);
		};
		QCOMPARE(status(QStringLiteral("p4_add.sv")), p4::FileStatus::Added);
		QCOMPARE(status(QStringLiteral("p4_edit.sv")), p4::FileStatus::Edited);
		QCOMPARE(status(QStringLiteral("p4_clean.sv")), p4::FileStatus::Clean);
		QCOMPARE(status(QStringLiteral("p4_diff.sv")), p4::FileStatus::Differs);
		QCOMPARE(status(QStringLiteral("p4_conflict.sv")), p4::FileStatus::Conflict);
		QCOMPARE(status(QStringLiteral("p4_free.sv")), p4::FileStatus::NotManaged);
	}

	void skipsClientsWithoutPathOverlap() {
		QTemporaryDir scanRoot;
		QTemporaryDir clientRoot;
		QTemporaryDir bin;
		QVERIFY(scanRoot.isValid() && clientRoot.isValid() && bin.isValid());
		writeFile(QDir(scanRoot.path()).filePath(QStringLiteral("a.sv")));
		const QString marker = QDir(bin.path()).filePath(QStringLiteral("called"));
		const QString script = QStringLiteral("#!/bin/sh\necho \"$@\" >> '%1'\nexit 0\n").arg(marker);
		const QString p4Path = QDir(bin.path()).filePath(QStringLiteral("p4"));
		QFile file(p4Path);
		QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
		file.write(script.toUtf8());
		file.close();
		QFile::setPermissions(p4Path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", bin.path().toLocal8Bit() + ':' + oldPath);

		p4::StatusScanner scanner;
		scanner.setClients({ P4Client{ QFileInfo(clientRoot.path()).canonicalFilePath(),
			QStringLiteral("demo"), QString(), QString() } });
		bool done = false;
		bool failed = false;
		connect(&scanner, &p4::StatusScanner::statusesReady, this,
			[&](const QHash<QString, p4::FileStatus> &) { done = true; });
		connect(&scanner, &p4::StatusScanner::scanFailed, this,
			[&](const QString &) { failed = true; });
		scanner.scan(scanRoot.path());
		QTRY_VERIFY_WITH_TIMEOUT(done || failed, 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(done, "与 client root 无交集的目录应直接返回空状态");
		QVERIFY(!failed);
		QVERIFY2(!QFile::exists(marker), "不在 client root 下时不应调用 p4");
	}

	void ignoresOutOfScopeClientError() {
		QTemporaryDir root;
		QTemporaryDir bin;
		QVERIFY(root.isValid() && bin.isValid());
		writeFile(QDir(root.path()).filePath(QStringLiteral("a.sv")));
		const QString script = QStringLiteral(
			"#!/bin/sh\n"
			"echo \"Path '/other/file' is not under client's root '/demo/root'.\" >&2\n"
			"exit 1\n");
		const QString p4Path = QDir(bin.path()).filePath(QStringLiteral("p4"));
		QFile file(p4Path);
		QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
		file.write(script.toUtf8());
		file.close();
		QFile::setPermissions(p4Path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", bin.path().toLocal8Bit() + ':' + oldPath);

		p4::StatusScanner scanner;
		scanner.setClients({ P4Client{ root.path(), QStringLiteral("demo"), QString(), QString() } });
		bool done = false;
		bool failed = false;
		connect(&scanner, &p4::StatusScanner::statusesReady, this,
			[&](const QHash<QString, p4::FileStatus> &) { done = true; });
		connect(&scanner, &p4::StatusScanner::scanFailed, this,
			[&](const QString &) { failed = true; });
		scanner.scan(root.path());
		QTRY_VERIFY_WITH_TIMEOUT(done || failed, 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(done, "client root 之外导致的 p4 错误不应弹失败提示");
		QVERIFY(!failed);
	}

	void missingP4ReportsFailure() {
		QTemporaryDir root;
		QTemporaryDir emptyBin;
		QVERIFY(root.isValid() && emptyBin.isValid());
		writeFile(QDir(root.path()).filePath(QStringLiteral("a.sv")));
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", emptyBin.path().toLocal8Bit());

		p4::StatusScanner scanner;
		scanner.setClients({ P4Client{ root.path(), QStringLiteral("demo"), QString(), QString() } });
		bool failed = false;
		QString message;
		connect(&scanner, &p4::StatusScanner::scanFailed, this, [&](const QString &text) {
			failed = true;
			message = text;
		});
		scanner.scan(root.path());
		QTRY_VERIFY_WITH_TIMEOUT(failed, 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(message.contains(QStringLiteral("无法启动 p4")), qPrintable(message));
	}
};

QTEST_MAIN(TestP4StatusScanner)
#include "tst_p4_status_scanner.moc"
