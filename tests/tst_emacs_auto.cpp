// Emacs 后端：前置条件、临时副本清理、命令行输出，以及真实 emacs 的端到端展开。
// 没有 emacs 的机器（含基线容器）跳过端到端条目，前置条件条目仍然跑。
#include "auto/EmacsAuto.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;

class TestEmacsAuto : public QObject {
	Q_OBJECT

private:
	static bool writeText(const QString &path, const QString &text) {
		QFile file(path);
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
			return false;
		const QByteArray utf8 = text.toUtf8();
		return file.write(utf8) == utf8.size();
	}

	static QString readText(const QString &path) {
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
			return QString();
		return QString::fromUtf8(file.readAll());
	}

	static QString leafSource() {
		return QStringLiteral(
			"module sub (\n"
			"   input  wire       clk,\n"
			"   input  wire [7:0] din,\n"
			"   output reg  [7:0] dout\n"
			");\n"
			"endmodule\n");
	}

	// AUTO_TEMPLATE 里的 @"(lisp)" 是内置实现明确不支持的部分（退回同名连接并警告）。
	static QString topSource() {
		return QStringLiteral(
			"module top (/*AUTOARG*/);\n"
			"   /*AUTOINPUT*/\n"
			"   /*AUTOOUTPUT*/\n"
			"   /*AUTOWIRE*/\n"
			"   /* sub AUTO_TEMPLATE (\n"
			"      .clk  (sys_clk),\n"
			"      .din  (@\"(concat \\\"bus_\\\" vl-width)\"),\n"
			"      .dout (@\"(upcase vl-name)\"),\n"
			"      ); */\n"
			"   sub u_sub (/*AUTOINST*/);\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-library-directories:(\".\")\n"
			"// End:\n");
	}

	static QStringList tempCopies(const QString &dirPath) {
		return QDir(dirPath).entryList({QStringLiteral(".svedit-emacs-auto-*")},
			QDir::Files | QDir::Hidden);
	}

private slots:
	void findEmacsProgramHonorsEnvironmentOverride() {
		const QByteArray old = qgetenv("SVEDIT_EMACS");
		qputenv("SVEDIT_EMACS", "/tmp/svedit-test-emacs");
		QCOMPARE(auto_::findEmacsProgram(), QStringLiteral("/tmp/svedit-test-emacs"));
		if (old.isEmpty())
			qunsetenv("SVEDIT_EMACS");
		else
			qputenv("SVEDIT_EMACS", old);
		const QString found = auto_::findEmacsProgram();
		QVERIFY(found.isEmpty() || QFileInfo(found).isExecutable());
	}

	void runnerPassesExtraEnvironmentToEmacs() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString probe = dir.filePath(QStringLiteral("probe.txt"));
		const QString script = dir.filePath(QStringLiteral("fake-emacs.sh"));
		QFile file(script);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(QStringLiteral("#!/bin/sh\nprintf '%s' \"$SVEAUTO_PROBE\" > \"$SVEAUTO_OUT\"\n").toUtf8());
		file.close();
		QVERIFY(file.setPermissions(file.permissions() | QFileDevice::ExeOwner));
		const QString sourcePath = dir.filePath(QStringLiteral("m.v"));
		QVERIFY(writeText(sourcePath, QStringLiteral("module m; endmodule\n")));
		auto_::EmacsAutoRunner runner;
		QSignalSpy spy(&runner, &auto_::EmacsAutoRunner::finished);
		QVERIFY(runner.start(QStringLiteral("module m; endmodule\n"), sourcePath, script,
			{{QStringLiteral("SVEAUTO_PROBE"), QStringLiteral("proj-value")}}));
		QVERIFY(spy.wait(10000));
		const auto_::EmacsAutoResult result = runner.result();
		QVERIFY2(result.ok, qPrintable(result.error));
		QCOMPARE(result.text, QStringLiteral("proj-value"));
		QVERIFY(tempCopies(dir.path()).isEmpty());
	}

	void runnerRejectsMissingProgramAndUnsavedBuffer() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("top.v"));
		QVERIFY(writeText(path, topSource()));

		auto_::EmacsAutoRunner runner;
		QVERIFY(!runner.start(topSource(), path, QString()));
		QVERIFY(runner.result().error.contains(QStringLiteral("emacs")));
		QVERIFY(!runner.start(topSource(), QString(), QStringLiteral("emacs")));
		QVERIFY(runner.result().error.contains(QStringLiteral("保存")));
		QVERIFY(!runner.isRunning());
		QVERIFY(tempCopies(dir.path()).isEmpty());
	}

	void emacsBackendExpandsLispTemplateAndLeavesSourceUntouched() {
		const QString program = auto_::findEmacsProgram();
		if (program.isEmpty())
			QSKIP("未安装 emacs，跳过真实后端验证");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(writeText(dir.filePath(QStringLiteral("sub.v")), leafSource()));
		const QString topPath = dir.filePath(QStringLiteral("top.v"));
		const QString top = topSource();
		QVERIFY(writeText(topPath, top));

		auto_::EmacsAutoRunner runner;
		QSignalSpy spy(&runner, &auto_::EmacsAutoRunner::finished);
		QVERIFY(runner.start(top, topPath, program));
		QVERIFY(spy.wait(60000));
		QCOMPARE(spy.count(), 1);
		const auto_::EmacsAutoResult result = runner.result();
		QVERIFY2(result.ok, qPrintable(result.error + QLatin1Char('\n') + result.output));
		QVERIFY(result.text.contains(QStringLiteral("sys_clk")));
		QVERIFY(result.text.contains(QStringLiteral("bus_8")));
		QVERIFY(result.text.contains(QStringLiteral("DOUT")));
		QVERIFY(result.elapsedMs >= 0);
		QCOMPARE(readText(topPath), top);
		QVERIFY(tempCopies(dir.path()).isEmpty());
	}

	void emacsBackendDoesNotRunLocalVariablesEval() {
		const QString program = auto_::findEmacsProgram();
		if (program.isEmpty())
			QSKIP("未安装 emacs，跳过真实后端验证");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString marker = dir.filePath(QStringLiteral("executed.txt"));
		// verilog-mode 自带的 -f verilog-batch-auto 会执行这条 eval；本后端必须不执行。
		const QString source = QStringLiteral(
			"module evaltest (/*AUTOARG*/);\n"
			"   /*AUTOINPUT*/\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-library-directories:(\".\")\n"
			"// eval:(with-temp-file \"%1\" (insert \"executed\"))\n"
			"// End:\n").arg(marker);
		const QString path = dir.filePath(QStringLiteral("evaltest.v"));
		QVERIFY(writeText(path, source));

		auto_::EmacsAutoRunner runner;
		QSignalSpy spy(&runner, &auto_::EmacsAutoRunner::finished);
		QVERIFY(runner.start(source, path, program));
		QVERIFY(spy.wait(60000));
		QVERIFY2(runner.result().ok, qPrintable(runner.result().error));
		QVERIFY(!QFile::exists(marker));
		QCOMPARE(readText(path), source);
		QVERIFY(tempCopies(dir.path()).isEmpty());
	}

	void emacsBackendHonorsStarSaveForImplicitPortExpansions() {
		const QString program = auto_::findEmacsProgram();
		if (program.isEmpty())
			QSKIP("未安装 emacs，跳过真实后端验证");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(writeText(dir.filePath(QStringLiteral("sub.v")),
			QStringLiteral("module sub(input a, output b);\nendmodule\n")));
		const auto top = [](const QString &starSave) {
			return QStringLiteral(
				"module top;\n"
				"   sub u (.*);\n"
				"endmodule\n"
				"// Local Variables:\n"
				"// verilog-auto-star-expand: t\n"
				"// verilog-auto-star-save: %1\n"
				"// verilog-library-directories:(\".\")\n"
				"// End:\n").arg(starSave);
		};
		QString error;
		const auto expand = [&](const QString &source) -> QString {
			const QString path = dir.filePath(QStringLiteral("top.v"));
			if (!writeText(path, source))
				return QString();
			auto_::EmacsAutoRunner runner;
			QSignalSpy spy(&runner, &auto_::EmacsAutoRunner::finished);
			if (!runner.start(source, path, program)) {
				error = runner.result().error;
				return QString();
			}
			if (!spy.wait(60000) || !runner.result().ok) {
				error = runner.result().error + QLatin1Char('\n') + runner.result().output;
				return QString();
			}
			return runner.result().text;
		};
		// save=nil：`.*` 展开是临时的，写回文本里应保留 `.*`（emacs 24.3 走兜底删除）。
		const QString kept = expand(top(QStringLiteral("nil")));
		QVERIFY2(!kept.isEmpty(), qPrintable(error));
		QVERIFY2(kept.contains(QStringLiteral("(.*)")), qPrintable(kept));
		QVERIFY(!kept.contains(QStringLiteral("// Implicit .*")));
		// save=t：保留展开出的显式连接。
		const QString saved = expand(top(QStringLiteral("t")));
		QVERIFY2(!saved.isEmpty(), qPrintable(error));
		QVERIFY2(saved.contains(QStringLiteral(".a")) && saved.contains(QStringLiteral(".b")),
			qPrintable(saved));
		QVERIFY(saved.contains(QStringLiteral("// Implicit .*")));
		QVERIFY(tempCopies(dir.path()).isEmpty());
	}

	void emacsBackendFailureKeepsCommandLineOutput() {
		const QString program = auto_::findEmacsProgram();
		if (program.isEmpty())
			QSKIP("未安装 emacs，跳过真实后端验证");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString source = QStringLiteral(
			"module top;\n"
			"   missing_mod u (/*AUTOINST*/);\n"
			"endmodule\n"
			"// Local Variables:\n"
			"// verilog-library-directories:(\".\")\n"
			"// End:\n");
		const QString path = dir.filePath(QStringLiteral("top.v"));
		QVERIFY(writeText(path, source));

		auto_::EmacsAutoRunner runner;
		QSignalSpy spy(&runner, &auto_::EmacsAutoRunner::finished);
		QVERIFY(runner.start(source, path, program));
		QVERIFY(spy.wait(60000));
		const auto_::EmacsAutoResult result = runner.result();
		QVERIFY(!result.ok);
		QVERIFY(!result.error.isEmpty());
		QVERIFY2(result.output.contains(QStringLiteral("verilog-library-directories")),
			qPrintable(result.output));
		QVERIFY(result.text.isEmpty());
		QCOMPARE(readText(path), source);
		QVERIFY(tempCopies(dir.path()).isEmpty());
	}
};

QTEST_MAIN(TestEmacsAuto)
#include "tst_emacs_auto.moc"