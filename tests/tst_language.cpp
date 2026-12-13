// 语言注册表测试：内置后缀、用户自定义后缀、无后缀文件与语言键校验。
#include "editor/Language.h"

#include <QMap>
#include <QtTest>

using namespace svedit;

class TestLanguage : public QObject {
	Q_OBJECT

private slots:
	void registryCoversRequestedLanguages() {
		const QStringList expected{ QStringLiteral("plain"), QStringLiteral("verilog"),
			QStringLiteral("systemverilog"), QStringLiteral("uvm"), QStringLiteral("python"),
			QStringLiteral("tcl"), QStringLiteral("shell"), QStringLiteral("yaml"),
			QStringLiteral("log"), QStringLiteral("dumpstruct"),
			QStringLiteral("svedit-project"), QStringLiteral("filelist"), QStringLiteral("markdown") };
		QStringList keys;
		for (const lang::Language &language : lang::languages())
			keys << language.key;
		QCOMPARE(keys, expected);
		QCOMPARE(lang::languageTitle(QStringLiteral("systemverilog")),
			QStringLiteral("SystemVerilog"));
		QCOMPARE(lang::languageTitle(QStringLiteral("uvm")), QStringLiteral("UVM"));
		QVERIFY(lang::languageByKey(QStringLiteral("python")).lexer == QLatin1String("python"));
		QVERIFY(lang::languageByKey(QStringLiteral("tcl")).lexer == QLatin1String("tcl"));
		QVERIFY(lang::languageByKey(QStringLiteral("shell")).lexer == QLatin1String("bash"));
		QVERIFY(lang::languageByKey(QStringLiteral("plain")).lexer.isEmpty());
		// 配置类语言没有 Lexilla 词法器，由 SVEdit 自行着色。
		QVERIFY(lang::languageByKey(QStringLiteral("svedit-project")).lexer.isEmpty());
		QVERIFY(lang::isConfigStyled(QStringLiteral("svedit-project")));
		QVERIFY(lang::isConfigStyled(QStringLiteral("filelist")));
		QVERIFY(!lang::isConfigStyled(QStringLiteral("yaml")));
		// 日志同样没有 Lexilla 词法器，由 log::highlight 分段。
		QVERIFY(lang::languageByKey(QStringLiteral("log")).lexer.isEmpty());
		QVERIFY(lang::isLogStyled(QStringLiteral("log")));
		QVERIFY(!lang::isLogStyled(QStringLiteral("yaml")));
		QCOMPARE(lang::languageTitle(QStringLiteral("log")), QStringLiteral("日志"));
		// 结构体转储同样自绘：无词法器，末尾的关键字/数据列由 dump::highlight 分段。
		QVERIFY(lang::languageByKey(QStringLiteral("dumpstruct")).lexer.isEmpty());
		QVERIFY(lang::isDumpStyled(QStringLiteral("dumpstruct")));
		QVERIFY(!lang::isDumpStyled(QStringLiteral("log")));
		QCOMPARE(lang::languageTitle(QStringLiteral("dumpstruct")), QStringLiteral("结构体转储"));
	}

	void unknownLanguageKeyFallsBackToPlain() {
		QCOMPARE(lang::languageByKey(QStringLiteral("cobol")).key, QStringLiteral("plain"));
		QCOMPARE(lang::languageByKey(QString()).key, QStringLiteral("plain"));
	}

	void isHdlOnlyCoversHdlLanguages() {
		QVERIFY(lang::isHdl(QStringLiteral("verilog")));
		QVERIFY(lang::isHdl(QStringLiteral("systemverilog")));
		QVERIFY(lang::isHdl(QStringLiteral("uvm")));
		QVERIFY(!lang::isHdl(QStringLiteral("python")));
		QVERIFY(!lang::isHdl(QStringLiteral("tcl")));
		QVERIFY(!lang::isHdl(QStringLiteral("shell")));
		QVERIFY(!lang::isHdl(QStringLiteral("plain")));
	}

	void defaultSuffixMapCoversRequestedExtensions() {
		const QMap<QString, QString> suffixes = lang::defaultSuffixMap();
		QCOMPARE(suffixes.value(QStringLiteral(".v")), QStringLiteral("verilog"));
		QCOMPARE(suffixes.value(QStringLiteral(".sv")), QStringLiteral("systemverilog"));
		QCOMPARE(suffixes.value(QStringLiteral(".svh")), QStringLiteral("systemverilog"));
		QCOMPARE(suffixes.value(QStringLiteral(".uvm")), QStringLiteral("uvm"));
		QCOMPARE(suffixes.value(QStringLiteral(".py")), QStringLiteral("python"));
		QCOMPARE(suffixes.value(QStringLiteral(".tcl")), QStringLiteral("tcl"));
		QCOMPARE(suffixes.value(QStringLiteral(".sdc")), QStringLiteral("tcl"));
		QCOMPARE(suffixes.value(QStringLiteral(".sh")), QStringLiteral("shell"));
		QCOMPARE(suffixes.value(QStringLiteral(".svedit-project")),
			QStringLiteral("svedit-project"));
		QCOMPARE(suffixes.value(QStringLiteral(".f")), QStringLiteral("filelist"));
		QCOMPARE(suffixes.value(QStringLiteral(".lst")), QStringLiteral("filelist"));
		QCOMPARE(suffixes.value(QStringLiteral(".log")), QStringLiteral("log"));
		QVERIFY(!suffixes.contains(QStringLiteral(".myv")));
	}

	void normalizeSuffixAcceptsCommonForms() {
		QCOMPARE(lang::normalizeSuffix(QStringLiteral(" .MyV ")), QStringLiteral(".myv"));
		QCOMPARE(lang::normalizeSuffix(QStringLiteral("sv")), QStringLiteral(".sv"));
		QCOMPARE(lang::normalizeSuffix(QStringLiteral(".")), QString());
		QCOMPARE(lang::normalizeSuffix(QString()), QString());
		QCOMPARE(lang::normalizeSuffix(QStringLiteral(".two words")), QString());
	}

	void detectsBuiltInAndCustomSuffixes() {
		const QMap<QString, QString> defaults = lang::defaultSuffixMap();
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/tmp/top.SV"), defaults),
			QStringLiteral("systemverilog"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/tmp/run.sh"), defaults),
			QStringLiteral("shell"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/tmp/noext"), defaults),
			QStringLiteral("plain"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/tmp/notes.txt"), defaults),
			QStringLiteral("plain"));

		QMap<QString, QString> custom = defaults;
		custom.insert(QStringLiteral(".myv"), QStringLiteral("verilog"));
		custom.insert(QStringLiteral(".flow"), QStringLiteral("tcl"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/tmp/custom.myv"), custom),
			QStringLiteral("verilog"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/tmp/flow.FLOW"), custom),
			QStringLiteral("tcl"));
	}

	void customSuffixOverridesDefault() {
		QMap<QString, QString> custom = lang::defaultSuffixMap();
		custom.insert(QStringLiteral(".v"), QStringLiteral("python"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/tmp/top.v"), custom),
			QStringLiteral("python"));
	}

	void logFilesAreDetectedAsLog() {
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/sim/irun.log"), lang::defaultSuffixMap()),
			QStringLiteral("log"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/sim/xrun.LOG"), lang::defaultSuffixMap()),
			QStringLiteral("log"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/sim/run.log.gz"),
			lang::defaultSuffixMap()), QStringLiteral("plain"));
	}

	void yamlSuffixesAreDetected() {
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/ci/config.yaml"), lang::defaultSuffixMap()),
			QStringLiteral("yaml"));
		QCOMPARE(lang::detectLanguageKey(QStringLiteral("/ci/config.yml"), lang::defaultSuffixMap()),
			QStringLiteral("yaml"));
		bool registered = false;
		for (const lang::Language &language : lang::languages())
			registered = registered || language.key == QLatin1String("yaml");
		QVERIFY(registered);
	}

	void dumpMagicRequiresNoSuffixConvention() {
		const QMap<QString, QString> suffixes = lang::defaultSuffixMap();
		const QString magic = QStringLiteral("// Struct : Dump.PRJ_TOP\n//   Field 1 : A : 00 (8-bits)\n");
		QCOMPARE(lang::detectLanguageKeyForText(QStringLiteral("/data/dump.bin"), magic, suffixes),
			QStringLiteral("dumpstruct"));
		// 后缀有约定时不按内容抢判：.log 仍是日志。
		QCOMPARE(lang::detectLanguageKeyForText(QStringLiteral("/data/sim.log"), magic, suffixes),
			QStringLiteral("log"));
		// 显式映射为纯文本也不能被内容嗅探覆盖。
		QMap<QString, QString> custom = suffixes;
		custom.insert(QStringLiteral(".bin"), QStringLiteral("plain"));
		QCOMPARE(lang::detectLanguageKeyForText(QStringLiteral("/data/dump.bin"), magic, custom),
			QStringLiteral("plain"));
		// 不是魔数首行 → 纯文本。
		QCOMPARE(lang::detectLanguageKeyForText(QStringLiteral("/data/dump.dat"),
				QStringLiteral("// something else\n"), suffixes),
			QStringLiteral("plain"));
	}
};

QTEST_MAIN(TestLanguage)
#include "tst_language.moc"
