// 终端启动：P4 环境脚本的生成与各终端的参数形式。
#include "app/TerminalLauncher.h"

#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QtTest>

using svedit::terminal::buildCandidates;
using svedit::terminal::LaunchSpec;

class TestTerminalLauncher : public QObject {
	Q_OBJECT

private slots:
	void envScriptExportsBeforeLoginShell() {
		QMap<QString, QString> env;
		env.insert(QStringLiteral("P4CLIENT"), QStringLiteral("shilin_linux"));
		env.insert(QStringLiteral("P4PORT"), QStringLiteral("ssl:perforce.example:1666"));
		env.insert(QStringLiteral("P4USER"), QStringLiteral("o'hare"));
		env.insert(QStringLiteral("bad-name"), QStringLiteral("skip me"));
		// 用 /bin/sh 作为“终端程序”占位：候选只由它决定，容器里没有装任何终端也能跑。
		const QVector<LaunchSpec> candidates = buildCandidates(
			QStringLiteral("/tmp"), QStringLiteral("/bin/sh"), nullptr, env);
		QVERIFY(!candidates.isEmpty());
		int checked = 0;
		for (const LaunchSpec &spec : candidates) {
			const QString script = spec.arguments.value(spec.arguments.size() - 1);
			if (!script.endsWith(QStringLiteral(".sh")))
				continue;
			++checked;
			QVERIFY2(QFileInfo(script).isExecutable(), script.toUtf8());
			QFile file(script);
			QVERIFY(file.open(QIODevice::ReadOnly));
			const QString text = QString::fromUtf8(file.readAll());
			// 目录与变量值都走单引号包裹，值里的单引号按 sh 规则转义。
			QVERIFY2(text.contains(QStringLiteral("cd '/tmp'")), text.toUtf8());
			QVERIFY(text.contains(QStringLiteral("export P4CLIENT='shilin_linux'")));
			QVERIFY(text.contains(QStringLiteral("export P4PORT='ssl:perforce.example:1666'")));
			QVERIFY(text.contains(QStringLiteral("export P4USER='o'\\''hare'")));
			QVERIFY(text.contains(QStringLiteral("exec \"${SHELL:-sh}\"")));
			QVERIFY2(!text.contains(QStringLiteral("bad-name")), text.toUtf8());
		}
		QCOMPARE(checked, candidates.size()); // 每个候选都要带上脚本
	}

	void commandScriptExecutesRequestedProgram() {
		const QStringList command{QStringLiteral("vim"), QStringLiteral("+42"),
			QStringLiteral("/tmp/a file.sv")};
		const QVector<LaunchSpec> candidates = buildCandidates(
			QStringLiteral("/tmp"), QStringLiteral("/bin/sh"), nullptr,
			QMap<QString, QString>(), command);
		QVERIFY(!candidates.isEmpty());
		int checked = 0;
		for (const LaunchSpec &spec : candidates) {
			const QString script = spec.arguments.value(spec.arguments.size() - 1);
			if (!script.endsWith(QStringLiteral(".sh")))
				continue;
			++checked;
			QFile file(script);
			QVERIFY(file.open(QIODevice::ReadOnly));
			const QString text = QString::fromUtf8(file.readAll());
			QVERIFY2(text.contains(
				QStringLiteral("exec 'vim' '+42' '/tmp/a file.sv'")), text.toUtf8());
			QVERIFY2(!text.contains(QStringLiteral("${SHELL:-sh}")), text.toUtf8());
		}
		QCOMPARE(checked, candidates.size());
	}

	void withoutEnvKeepsPlainWorkingDirectoryArguments() {
		const QVector<LaunchSpec> candidates = buildCandidates(
			QStringLiteral("/tmp"), QStringLiteral("/bin/sh"));
		QVERIFY(!candidates.isEmpty());
		for (const LaunchSpec &spec : candidates) {
			for (const QString &argument : spec.arguments)
				QVERIFY(!argument.endsWith(QStringLiteral(".sh")));
		}
	}
};

QTEST_GUILESS_MAIN(TestTerminalLauncher)
#include "tst_terminal_launcher.moc"
