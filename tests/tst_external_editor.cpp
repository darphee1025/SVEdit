// 外部 gvim：server 复用参数与 SVEDIT_GVIM 覆盖。
#include "app/ExternalEditor.h"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using svedit::external::gvimArguments;
using svedit::external::gvimProgram;

class TestExternalEditor : public QObject {
	Q_OBJECT

private slots:
	void cleanup() {
		qunsetenv("SVEDIT_GVIM");
	}

	void argumentsReuseServerAndJumpToLine() {
		QCOMPARE(gvimArguments(QStringLiteral("/tmp/a.sv"), 42),
			(QStringList{QStringLiteral("--servername"), QStringLiteral("SVEDIT"),
				QStringLiteral("--remote-tab-silent"), QStringLiteral("+42"),
				QStringLiteral("/tmp/a.sv")}));
		QCOMPARE(gvimArguments(QStringLiteral("/tmp/a.sv"), 0),
			(QStringList{QStringLiteral("--servername"), QStringLiteral("SVEDIT"),
				QStringLiteral("--remote-tab-silent"), QStringLiteral("/tmp/a.sv")}));
	}

	void configuredPathIsUsedUnlessEnvOverrides() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const auto makeScript = [&dir](const QString &name) -> QString {
			const QString path = QDir(dir.path()).filePath(name);
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly))
				return QString();
			file.write("#!/bin/sh\nexit 0\n");
			file.close();
			QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
				| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
			return QFileInfo(path).absoluteFilePath();
		};
		const QString configured = makeScript(QStringLiteral("gvim-configured"));
		const QString env = makeScript(QStringLiteral("gvim-env"));
		QVERIFY(!configured.isEmpty() && !env.isEmpty());

		qunsetenv("SVEDIT_GVIM");
		QCOMPARE(gvimProgram(configured), configured);
		qputenv("SVEDIT_GVIM", env.toLocal8Bit());
		QCOMPARE(gvimProgram(configured), env);
		qputenv("SVEDIT_GVIM", "/nonexistent/gvim");
		QVERIFY(gvimProgram(configured).isEmpty());
		qunsetenv("SVEDIT_GVIM");
		QVERIFY(gvimProgram("/nonexistent/gvim").isEmpty());
	}

	void programOverrideMustBeExecutable() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString script = dir.filePath(QStringLiteral("gvim"));
		QFile file(script);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("#!/bin/sh\nexit 0\n");
		file.close();
		QFile::setPermissions(script, QFileDevice::ReadOwner | QFileDevice::WriteOwner
			| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup);
		qputenv("SVEDIT_GVIM", script.toLocal8Bit());
		QCOMPARE(gvimProgram(), QFileInfo(script).absoluteFilePath());

		qputenv("SVEDIT_GVIM", "/nonexistent/gvim");
		QVERIFY(gvimProgram().isEmpty());
	}
};

QTEST_GUILESS_MAIN(TestExternalEditor)
#include "tst_external_editor.moc"
