// Perforce 映射与 p4 edit 调用测试：最长前缀、路径边界、只读判定、参数与失败信息。
#include "perforce/P4OpenedScanner.h"
#include "perforce/P4StatusScanner.h"
#include "perforce/Perforce.h"
#include "log/RunLog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

#include <sys/stat.h>
#include <unistd.h>

using namespace svedit;

namespace {

void writeFile(const QString &path, const QByteArray &content) {
	QFile file(path);
	QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
	file.write(content);
}

QByteArray readFile(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return QByteArray();
	return file.readAll();
}

QString makeScript(const QString &dirPath, const QByteArray &body) {
	const QString path = QDir(dirPath).filePath(QStringLiteral("p4"));
	writeFile(path, QByteArray("#!/bin/sh\n") + body);
	QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
	return QDir(dirPath).path();
}

} // namespace

class TestPerforce : public QObject {
	Q_OBJECT

private slots:
	void longestPathPrefixWins() {
		const QVector<P4Client> clients{
			{ QStringLiteral("/work"), QStringLiteral("broad"), QString(), QString() },
			{ QStringLiteral("/work/proj"), QStringLiteral("narrow"), QString(), QString() },
		};
		const P4Client *match = p4::matchClient(clients, QStringLiteral("/work/proj/rtl/top.sv"));
		QVERIFY(match);
		QCOMPARE(match->client, QStringLiteral("narrow"));
	}

	void prefixMatchRespectsPathBoundaries() {
		const QVector<P4Client> clients{
			{ QStringLiteral("/work"), QStringLiteral("broad"), QString(), QString() },
			{ QStringLiteral("/work/proj"), QStringLiteral("narrow"), QString(), QString() },
		};
		const P4Client *match = p4::matchClient(clients, QStringLiteral("/work/projectX/a.sv"));
		QVERIFY(match);
		QCOMPARE(match->client, QStringLiteral("broad"));
	}

	void emptyClientEntriesAreIgnored() {
		const QVector<P4Client> clients{
			{ QStringLiteral("/work"), QString(), QString(), QString() },
		};
		QVERIFY(!p4::matchClient(clients, QStringLiteral("/work/a.sv")));
	}

	void emptyPrefixActsAsFallback() {
		const QVector<P4Client> clients{
			{ QStringLiteral("/work/special"), QStringLiteral("special"), QString(), QString() },
			{ QString(), QStringLiteral("fallback"), QString(), QString() },
		};
		QCOMPARE(p4::matchClient(clients, QStringLiteral("/work/special/a.sv"))->client,
			QStringLiteral("special"));
		QCOMPARE(p4::matchClient(clients, QStringLiteral("/elsewhere/a.sv"))->client,
			QStringLiteral("fallback"));
	}

	void homePrefixIsExpanded() {
		const QVector<P4Client> clients{
			{ QStringLiteral("~/proj"), QStringLiteral("home"), QString(), QString() },
		};
		const QString path = QDir::homePath() + QStringLiteral("/proj/a.sv");
		const P4Client *match = p4::matchClient(clients, path);
		QVERIFY(match);
		QCOMPARE(match->client, QStringLiteral("home"));
	}

	void commandArgumentsCarryClientPortUser() {
		const P4Client client{ QStringLiteral("/tmp"), QStringLiteral("demo"),
			QStringLiteral("perforce:1666"), QStringLiteral("alice") };
		const QStringList args = p4::commandArguments(client,
			{ QStringLiteral("add"), QStringLiteral("/tmp/a.sv") });
		QCOMPARE(args, QStringList({ QStringLiteral("-c"), QStringLiteral("demo"),
			QStringLiteral("-p"), QStringLiteral("perforce:1666"),
			QStringLiteral("-u"), QStringLiteral("alice"),
			QStringLiteral("add"), QStringLiteral("/tmp/a.sv") }));
	}

	void clientFromEnvironmentReadsP4Variables() {
		qputenv("P4CLIENT", " demo_client ");
		qputenv("P4PORT", "perforce:1666");
		qputenv("P4USER", " alice ");
		const P4Client client = p4::clientFromEnvironment(QStringLiteral("/work/root"));
		QCOMPARE(client.pathPrefix, QStringLiteral("/work/root"));
		QCOMPARE(client.client, QStringLiteral("demo_client"));
		QCOMPARE(client.port, QStringLiteral("perforce:1666"));
		QCOMPARE(client.user, QStringLiteral("alice"));

		qunsetenv("P4USER");
		const P4Client fallback = p4::clientFromEnvironment(QString());
		QString login = qEnvironmentVariable("USER").trimmed();
		if (login.isEmpty())
			login = qEnvironmentVariable("USERNAME").trimmed();
		QCOMPARE(fallback.user, login);
		qunsetenv("P4CLIENT");
		qunsetenv("P4PORT");
	}

	void parsesClientRootFromInfoOutput() {
		QCOMPARE(p4::parseClientRoot(QStringLiteral(
			"User name: alice\nClient name: demo\nClient root: /work/demo\n")),
			QStringLiteral("/work/demo"));
		QCOMPARE(p4::parseClientRoot(QStringLiteral("Client root: /work/demo/\n")),
			QStringLiteral("/work/demo"));
		QVERIFY(p4::parseClientRoot(QStringLiteral("Perforce password expired")).isEmpty());
	}

	void readOnlyDetectionAndMakeWritable() {
		// root 可写任何模式的文件，QFileInfo::isWritable 不再反映 0444；
		// 只读判定需以普通用户身份验收（容器内默认 root，故跳过）。
		if (::geteuid() == 0)
			QSKIP("root 用户下忽略基于权限位的只读判定");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("locked.sv"));
		writeFile(path, "module m; endmodule\n");
		QVERIFY(::chmod(path.toLocal8Bit().constData(), 0444) == 0);

		QVERIFY(p4::isReadOnly(path));
		QString error;
		QVERIFY2(p4::makeWritable(path, &error), qPrintable(error));
		QVERIFY(!p4::isReadOnly(path));
		QVERIFY(QFileInfo(path).isWritable());
		QVERIFY(p4::makeWritable(dir.filePath(QStringLiteral("missing.sv")), &error) == false);
		QVERIFY(!error.isEmpty());
	}

	void editPassesClientPortUserAndPath() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString log = dir.filePath(QStringLiteral("p4.log"));
		const QString scriptDir = makeScript(dir.path(),
			QStringLiteral("echo \"$@\" >> \"%1\"\n"
				"echo 'Client demo: file(s) opened for edit'\n"
				"exit 0\n").arg(log).toUtf8());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);

		const QString file = dir.filePath(QStringLiteral("top.sv"));
		writeFile(file, "module top; endmodule\n");
		const P4Client client{ QStringLiteral("/tmp"), QStringLiteral("demo"),
			QStringLiteral("perforce:1666"), QStringLiteral("alice") };
		const p4::EditResult result = p4::edit(client, file, 5000);
		qputenv("PATH", oldPath);

		QVERIFY2(result.ok, qPrintable(result.output));
		QVERIFY(result.output.contains(QStringLiteral("opened for edit")));
		const QString args = QString::fromLocal8Bit(readFile(log)).trimmed();
		QVERIFY2(args.contains(QStringLiteral("-c demo")), qPrintable(args));
		QVERIFY2(args.contains(QStringLiteral("-p perforce:1666")), qPrintable(args));
		QVERIFY2(args.contains(QStringLiteral("-u alice")), qPrintable(args));
		QVERIFY2(args.contains(QStringLiteral("edit ")), qPrintable(args));
		QVERIFY2(args.endsWith(QFileInfo(file).absoluteFilePath()), qPrintable(args));
	}

	void editSurfacesP4FailureOutput() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString scriptDir = makeScript(dir.path(),
			"echo 'no such file(s).' >&2\nexit 1\n");
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);
		const QString file = dir.filePath(QStringLiteral("top.sv"));
		writeFile(file, "module top; endmodule\n");
		svedit::RunLog::instance().clear();
		const p4::EditResult result = p4::edit(
			P4Client{ QStringLiteral("/tmp"), QStringLiteral("demo"), QString(), QString() },
			file, 5000);
		qputenv("PATH", oldPath);
		QVERIFY(!result.ok);
		QVERIFY2(result.output.contains(QStringLiteral("no such file")), qPrintable(result.output));
	}

	void parseOpenedFilesHandlesDefaultAndNumberedChanges() {
		const QString output = QStringLiteral(
			"//depot/proj/top.sv#3 - edit default change (text)\n"
			"//depot/proj/new.sv#1 - add default change (text)\n"
			"//depot/proj/old.sv#7 - delete change 42 (text)\n"
			"//depot/proj/moved.sv#2 - move/add default change (text)\n"
			"//depot/proj/with space.sv#4 - edit change 43 (text)\n");
		const QVector<p4::OpenedFile> files = p4::parseOpenedFiles(output);
		QCOMPARE(files.size(), 5);
		QCOMPARE(files.at(0).depotPath, QStringLiteral("//depot/proj/top.sv"));
		QCOMPARE(files.at(0).revision, 3);
		QCOMPARE(files.at(0).action, QStringLiteral("edit"));
		QVERIFY(files.at(0).defaultChange);
		QCOMPARE(files.at(0).change, QStringLiteral("default"));
		QCOMPARE(files.at(2).action, QStringLiteral("delete"));
		QVERIFY(!files.at(2).defaultChange);
		QCOMPARE(files.at(2).change, QStringLiteral("42"));
		QCOMPARE(files.at(3).action, QStringLiteral("move/add"));
		QCOMPARE(files.at(4).depotPath, QStringLiteral("//depot/proj/with space.sv"));
		QCOMPARE(files.at(4).change, QStringLiteral("43"));
	}

	void parsesPendingChangesAndFstatMap() {
		const QString changes = QStringLiteral(
			"Change 185874 on 2026/10/26 10:00:00 by devuser@devuser_ORG300_main "
			"'proj_a aes sram depth to 64 code\nsecond line'\n"
			"Change 186789 on 2026/10/26 11:00:00 by devuser@devuser_ORG300_main "
			"'proj_b BC AES sram depth'\n");
		const QVector<p4::PendingChange> parsed = p4::parsePendingChanges(changes);
		QCOMPARE(parsed.size(), 2);
		QCOMPARE(parsed.at(0).change, QStringLiteral("185874"));
		QCOMPARE(parsed.at(0).user, QStringLiteral("devuser"));
		QCOMPARE(parsed.at(0).client, QStringLiteral("devuser_ORG300_main"));
		QVERIFY(parsed.at(0).description.contains(QStringLiteral("proj_a aes")));
		QVERIFY(parsed.at(0).description.contains(QStringLiteral("second line")));
		QCOMPARE(parsed.at(1).change, QStringLiteral("186789"));

		const QString where = QStringLiteral(
			"... depotFile //depot/a/top.sv\n"
			"... clientFile /work/a/top.sv\n"
			"... path /work/a/top.sv\n"
			"\n"
			"... depotFile //depot/a/new file.sv\n"
			"... clientFile /work/a/new file.sv\n"
			"... path /work/a/new file.sv\n"
			"\n");
		const QHash<QString, QString> mapping = p4::parseFstatMap(where);
		QCOMPARE(mapping.value(QStringLiteral("//depot/a/top.sv")),
			QStringLiteral("/work/a/top.sv"));
		QCOMPARE(mapping.value(QStringLiteral("//depot/a/new file.sv")),
			QStringLiteral("/work/a/new file.sv"));
	}

	void openedUsesClientAndParsesFakeOutput() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString log = dir.filePath(QStringLiteral("p4.log"));
		const QString scriptDir = makeScript(dir.path(),
			QStringLiteral("echo \"$@\" >> \"%1\"\n"
				"echo '//depot/proj/top.sv#3 - edit default change (text)'\n"
				"exit 0\n").arg(log).toUtf8());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);
		const p4::OpenedResult result = p4::openedFiles(
			P4Client{ dir.path(), QStringLiteral("demo"), QString(), QString() },
			dir.path(), 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(result.ok, qPrintable(result.output));
		QCOMPARE(result.files.size(), 1);
		QCOMPARE(result.files.first().action, QStringLiteral("edit"));
		const QString args = QString::fromLocal8Bit(readFile(log)).trimmed();
		QVERIFY2(args.contains(QStringLiteral("-c demo")), qPrintable(args));
		QVERIFY2(args.contains(QStringLiteral("opened")), qPrintable(args));
	}

	void openedScannerBuildsSnapshotWithChangelistsAndLocalPaths() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString work = QDir(dir.path()).filePath(QStringLiteral("work"));
		QVERIFY(QDir().mkpath(work));
		const QString scriptDir = makeScript(dir.path(), QStringLiteral(
			"case \"$*\" in\n"
			"  *opened*)\n"
			"    echo '//depot/proj/a.sv#3 - edit change 42 (text)'\n"
			"    echo '//depot/proj/b.sv#1 - add default change (text)'\n"
			"    ;;\n"
			"  *changes*)\n"
			"    echo \"Change 42 on 2026/10/26 10:00:00 by devuser@demo 'AES depth'\"\n"
			"    ;;\n"
			"  *fstat*)\n"
			"    echo '... depotFile //depot/proj/a.sv'\n"
			"    echo '... clientFile /work/proj/a.sv'\n"
			"    echo\n"
			"    echo '... depotFile //depot/proj/b.sv'\n"
			"    echo '... clientFile /work/proj/b.sv'\n"
			"    echo\n"
			"    ;;\n"
			"esac\n"
			"exit 0\n").toUtf8());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);
		p4::OpenedScanner scanner;
		bool done = false;
		p4::OpenedSnapshot received;
		QObject::connect(&scanner, &p4::OpenedScanner::snapshotReady,
			[&](const p4::OpenedSnapshot &snapshot) {
				received = snapshot;
				done = true;
			});
		scanner.scan(P4Client{ work, QStringLiteral("demo"), QString(), QString() }, work);
		QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(received.ok, qPrintable(received.error));
		QCOMPARE(received.files.size(), 2);
		QCOMPARE(received.changes.size(), 1);
		QCOMPARE(received.changes.first().description, QStringLiteral("AES depth"));
		QCOMPARE(received.localByDepot.value(QStringLiteral("//depot/proj/a.sv")),
			QStringLiteral("/work/proj/a.sv"));
		QCOMPARE(received.localByDepot.value(QStringLiteral("//depot/proj/b.sv")),
			QStringLiteral("/work/proj/b.sv"));
	}

	void printHeadReturnsRawContentAndSubmitPassesDescription() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString log = dir.filePath(QStringLiteral("p4.log"));
		const QString scriptDir = makeScript(dir.path(),
			QStringLiteral("echo \"$@\" >> \"%1\"\n"
				"case \"$*\" in\n"
				"  *print*) printf 'server content\\n'; exit 0 ;;\n"
				"  *submit*) echo 'Change 123 submitted.'; exit 0 ;;\n"
				"esac\n"
				"exit 1\n").arg(log).toUtf8());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);
		const P4Client client{ dir.path(), QStringLiteral("demo"), QString(), QString() };
		const p4::PrintResult printed = p4::printHead(client,
			dir.filePath(QStringLiteral("top.sv")), dir.path(), 5000);
		QVERIFY2(printed.ok, qPrintable(printed.output));
		QCOMPARE(printed.content, QByteArray("server content\n"));
		const p4::SubmitResult submitted = p4::submitFiles(client,
			{ QStringLiteral("//depot/proj/top.sv"), QStringLiteral("//depot/proj/new.sv") },
			QStringLiteral("RTL 更新"), dir.path(), 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(submitted.ok, qPrintable(submitted.output));
		QVERIFY2(submitted.output.contains(QStringLiteral("submitted")), qPrintable(submitted.output));
		const QString args = QString::fromLocal8Bit(readFile(log));
		QVERIFY2(args.contains(QStringLiteral("submit -d RTL 更新 //depot/proj/top.sv //depot/proj/new.sv")),
			qPrintable(args));
	}

	void multiFileSubmitFallsBackToChangelistOnOldP4() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString log = dir.filePath(QStringLiteral("p4.log"));
		const QString scriptDir = makeScript(dir.path(),
			QStringLiteral("echo \"ARGS:$@\" >> \"%1\"\n"
				"case \"$*\" in\n"
				"  *\"change -i\"*) cat >> \"%1\"; echo 'Change 77 created.'; exit 0 ;;\n"
				"  *\"submit -c 77 -d\"*) echo 'Usage: submit [-c changelist#]' >&2; "
				"echo 'Missing/wrong number of arguments.' >&2; exit 1 ;;\n"
				"  *\"submit -c 77\"*) echo 'Change 77 submitted.'; exit 0 ;;\n"
				"  *\"reopen -c 77\"*) echo 'reopened'; exit 0 ;;\n"
				"  *\"submit -d\"*) echo 'Usage: submit [ -i -s -r -b -f option ] [ -c changelist# ] [file]' >&2; "
				"echo 'Missing/wrong number of arguments.' >&2; exit 1 ;;\n"
				"esac\n"
				"exit 1\n").arg(log).toUtf8());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);
		const P4Client client{ dir.path(), QStringLiteral("demo"), QString(), QStringLiteral("alice") };
		const p4::SubmitResult result = p4::submitFiles(client,
			{ QStringLiteral("//depot/proj/top.sv"), QStringLiteral("//depot/proj/new.sv") },
			QStringLiteral("RTL 更新"), dir.path(), 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(result.ok, qPrintable(result.output));
		QVERIFY2(result.output.contains(QStringLiteral("changelist 77")),
			qPrintable(result.output));
		const QString logText = QString::fromLocal8Bit(readFile(log));
		QVERIFY2(logText.contains(QStringLiteral("Change: new")), qPrintable(logText));
		QVERIFY2(logText.contains(QStringLiteral("Description:\n\tRTL 更新")), qPrintable(logText));
		QVERIFY2(logText.contains(QStringLiteral("reopen -c 77 //depot/proj/top.sv")),
			qPrintable(logText));
		QVERIFY2(logText.contains(QStringLiteral("reopen -c 77 //depot/proj/new.sv")),
			qPrintable(logText));
		QVERIFY2(logText.contains(QStringLiteral("submit -c 77")), qPrintable(logText));
		QVERIFY2(!logText.contains(QStringLiteral("submit -c 77 -d")), qPrintable(logText));
	}

	void submitChangelistNeverPassesDescription() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString log = dir.filePath(QStringLiteral("p4.log"));
		const QString scriptDir = makeScript(dir.path(),
			QStringLiteral("echo \"ARGS:$@\" >> \"%1\"\n"
				"case \"$*\" in\n"
				"  *\"submit -c 192735 -d\"*) echo 'Usage: submit [-c changelist#]' >&2; exit 1 ;;\n"
				"  *\"submit -c 192735\"*) echo 'Change 192735 submitted.'; exit 0 ;;\n"
				"esac\n"
				"exit 1\n").arg(log).toUtf8());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);
		const p4::SubmitResult result = p4::submitChangelist(
			P4Client{ dir.path(), QStringLiteral("demo"), QString(), QStringLiteral("alice") },
			QStringLiteral("192735"), dir.path(), 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(result.ok, qPrintable(result.output));
		const QString logText = QString::fromLocal8Bit(readFile(log));
		QVERIFY2(logText.contains(QStringLiteral("submit -c 192735")), qPrintable(logText));
		QVERIFY2(!logText.contains(QStringLiteral("-d")), qPrintable(logText));
	}

	void parsesFilelogRevisionsAndBranches() {
		const QString output = QStringLiteral(
			"//depot/IP/ORG/sub_a/usr/sv/rtl/top.sv\n"
			"... #3 change 192548 edit on 2026/10/22 13:36:11 by devA@client (text) 'add cdef env'\n"
			"... ... branch from //depot/IP/ORG/old/top.sv (text)\n"
			"... #2 change 192029 edit on 2026/10/13 11:08:00 by devB@client2 (text) '<r checkpoint>'\n"
			"... #1 change 142214 add on 2024/02/14 16:30:00 by devC@client3 (text) 'branch from ORG200'\n");
		const QVector<p4::FileRevision> revisions = p4::parseFilelog(output);
		QCOMPARE(revisions.size(), 3);
		QCOMPARE(revisions.at(0).revision, 3);
		QCOMPARE(revisions.at(0).change, 192548);
		QCOMPARE(revisions.at(0).action, QStringLiteral("edit"));
		QCOMPARE(revisions.at(0).date, QStringLiteral("2026/10/22"));
		QCOMPARE(revisions.at(0).time, QStringLiteral("13:36:11"));
		QCOMPARE(revisions.at(0).user, QStringLiteral("devA"));
		QCOMPARE(revisions.at(0).client, QStringLiteral("client"));
		QCOMPARE(revisions.at(0).description, QStringLiteral("add cdef env"));
		QCOMPARE(revisions.at(0).branchFrom,
			QStringLiteral("//depot/IP/ORG/old/top.sv"));
		QCOMPARE(revisions.at(1).revision, 2);
		QVERIFY(revisions.at(1).description.contains(QStringLiteral("<r checkpoint>")));
		QCOMPARE(revisions.at(2).revision, 1);
		QCOMPARE(revisions.at(2).depotFile,
			QStringLiteral("//depot/IP/ORG/sub_a/usr/sv/rtl/top.sv"));
	}

	void filelogAndRevisionPrintUseExpectedCommands() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString log = dir.filePath(QStringLiteral("p4.log"));
		const QString file = dir.filePath(QStringLiteral("top.sv"));
		writeFile(file, "module top; endmodule\n");
		const QString scriptDir = makeScript(dir.path(),
			QStringLiteral("echo \"ARGS:$@\" >> \"%1\"\n"
				"if echo \"$*\" | grep -q filelog; then\n"
				"  printf \"%s\\n\" \"//depot/proj/top.sv\" \"... #2 change 200 edit on 2026/10/22 10:00:00 by alice@c (text) 'second'\" \"... #1 change 100 add on 2026/10/21 09:00:00 by alice@c (text) 'first'\"\n"
				"  exit 0\n"
				"fi\n"
				"if echo \"$*\" | grep -q \"print -q\"; then\n"
				"  printf \"module top; // rev content\\n\"\n"
				"  exit 0\n"
				"fi\n"
				"exit 1\n").arg(log).toUtf8());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", scriptDir.toLocal8Bit() + ':' + oldPath);
		const P4Client client{ dir.path(), QStringLiteral("demo"), QString(), QStringLiteral("alice") };
		const p4::FilelogResult history = p4::filelog(client, file, dir.path(), 200, 5000);
		const p4::PrintResult printed = p4::printRevision(client, history.depotFile, 1,
			dir.path(), 5000);
		qputenv("PATH", oldPath);
		QVERIFY2(history.ok, qPrintable(history.output));
		QCOMPARE(history.revisions.size(), 2);
		QCOMPARE(history.revisions.first().revision, 2);
		QCOMPARE(history.depotFile, QStringLiteral("//depot/proj/top.sv"));
		QVERIFY2(printed.ok, qPrintable(printed.output));
		QVERIFY(printed.content.contains("rev content"));
		const QString logText = QString::fromLocal8Bit(readFile(log));
		QVERIFY2(logText.contains(QStringLiteral("filelog -l -m 200")), qPrintable(logText));
		QVERIFY2(logText.contains(QStringLiteral("print -q //depot/proj/top.sv#1")),
			qPrintable(logText));
	}

	void statusScannerParsesCleanAndDiffers() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString a = QDir(root).filePath(QStringLiteral("a.sv"));
		const QString b = QDir(root).filePath(QStringLiteral("b.sv"));
		writeFile(a, "module a; endmodule\n");
		writeFile(b, "module b; endmodule\n");
		const QString script = QDir(root).filePath(QStringLiteral("p4"));
		writeFile(script, QStringLiteral(
			"#!/bin/sh\n"
			"echo '... clientFile %1'\n"
			"echo '... headRev 3'\n"
			"echo '... haveRev 3'\n"
			"echo\n"
			"echo '... clientFile %2'\n"
			"echo '... headRev 4'\n"
			"echo '... haveRev 3'\n"
			"echo\n").arg(a, b).toUtf8());
		QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		qputenv("SVEDIT_P4", script.toLocal8Bit());

		p4::StatusScanner scanner;
		QHash<QString, p4::FileStatus> statuses;
		bool done = false;
		QObject::connect(&scanner, &p4::StatusScanner::statusesReady,
			[&](const QHash<QString, p4::FileStatus> &result) {
				statuses = result;
				done = true;
			});
		scanner.setClients({ P4Client{ root, QStringLiteral("demo"), QString(), QString() } });
		scanner.scan(root);
		QTRY_VERIFY_WITH_TIMEOUT(done, 5000);
		QCOMPARE(statuses.value(a), p4::FileStatus::Clean);
		QCOMPARE(statuses.value(b), p4::FileStatus::Differs);
	}

	void syncFilespecAndArgumentsCoverFileDirectoryAndRevision() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString file = dir.filePath(QStringLiteral("a.sv"));
		writeFile(file, "module a; endmodule\n");
		const QString folder = dir.filePath(QStringLiteral("rtl"));
		QVERIFY(QDir().mkpath(folder));

		QCOMPARE(p4::syncFilespec(file, false), QFileInfo(file).absoluteFilePath());
		QCOMPARE(p4::syncFilespec(folder, true),
			QFileInfo(folder).absoluteFilePath() + QStringLiteral("/..."));

		const p4::SyncSpec revision = p4::syncRevisionSpec(file, false, true, 12);
		QVERIFY(revision.ok);
		QCOMPARE(revision.filespec, QFileInfo(file).absoluteFilePath() + QStringLiteral("#12"));
		const p4::SyncSpec change = p4::syncRevisionSpec(file, false, false, 345);
		QVERIFY(change.ok);
		QCOMPARE(change.filespec, QFileInfo(file).absoluteFilePath() + QStringLiteral("@345"));
		const p4::SyncSpec dirChange = p4::syncRevisionSpec(folder, true, false, 99);
		QVERIFY(dirChange.ok);
		QCOMPARE(dirChange.filespec,
			QFileInfo(folder).absoluteFilePath() + QStringLiteral("/...@99"));
		const p4::SyncSpec dirRevision = p4::syncRevisionSpec(folder, true, true, 5);
		QVERIFY(!dirRevision.ok);
		QVERIFY(!dirRevision.error.isEmpty());
		QVERIFY(!p4::syncRevisionSpec(file, false, true, 0).ok);

		QCOMPARE(p4::syncArguments(QStringLiteral("spec"), false),
			(QStringList{QStringLiteral("sync"), QStringLiteral("spec")}));
		QCOMPARE(p4::syncArguments(QStringLiteral("spec"), true),
			(QStringList{QStringLiteral("sync"), QStringLiteral("-f"), QStringLiteral("spec")}));
	}

	void cleanup() {
		qunsetenv("SVEDIT_P4");
		p4::setConfiguredProgram(QString());
	}

	void configuredProgramIsUsedUnlessEnvOverrides() {
		p4::setConfiguredProgram(QStringLiteral("/opt/perforce/bin/p4"));
		qunsetenv("SVEDIT_P4");
		QCOMPARE(p4::programPath(), QStringLiteral("/opt/perforce/bin/p4"));
		qputenv("SVEDIT_P4", "/tmp/env-p4");
		QCOMPARE(p4::programPath(), QStringLiteral("/tmp/env-p4"));
		qunsetenv("SVEDIT_P4");
		p4::setConfiguredProgram(QString());
		QCOMPARE(p4::programPath(), QStringLiteral("p4"));
	}

	void parseSyncOutputSummarizesUpdatesAndErrors() {
		const p4::SyncSummary summary = p4::parseSyncOutput(QStringLiteral(
			"//depot/a.sv#3 - updating /work/a.sv\n"
			"//depot/b.sv#1 - refreshing /work/b.sv\n"
			"file(s) up-to-date.\n"
			"//depot/c.sv - no such file(s).\n"
			"//depot/d.sv - file(s) not in client view.\n"));
		QCOMPARE(summary.updated, 2);
		QVERIFY(summary.upToDate);
		QVERIFY(summary.noSuchFile);
		QVERIFY(summary.notInClientView);
	}

	void missingP4BinaryIsReported() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QByteArray oldPath = qgetenv("PATH");
		qputenv("PATH", dir.path().toLocal8Bit());
		const QString file = dir.filePath(QStringLiteral("top.sv"));
		writeFile(file, "module top; endmodule\n");
		svedit::RunLog::instance().clear();
		const p4::EditResult result = p4::edit(
			P4Client{ QStringLiteral("/tmp"), QStringLiteral("demo"), QString(), QString() },
			file, 3000);
		qputenv("PATH", oldPath);
		QVERIFY(!result.ok);
		QVERIFY2(result.output.contains(QStringLiteral("无法启动 p4")), qPrintable(result.output));
		bool hasEditSource = false;
		bool hasFailedFooter = false;
		for (const svedit::LogRecord &record : svedit::RunLog::instance().records()) {
			if (record.source == QStringLiteral("P4:edit"))
				hasEditSource = true;
			if (record.footer && record.failed
				&& record.source == QStringLiteral("P4:edit"))
				hasFailedFooter = true;
		}
		QVERIFY(hasEditSource);
		QVERIFY(hasFailedFooter);
		svedit::RunLog::instance().clear();
	}
};

QTEST_MAIN(TestPerforce)
#include "tst_perforce.moc"
