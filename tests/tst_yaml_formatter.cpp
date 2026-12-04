// YAML 格式化测试：制表符缩进转空格、尾随空白、结尾换行；内容行不动。
#include "format/YamlFormatter.h"

#include <QFile>
#include <QtTest>

using svedit::format::formatYaml;

class TestYamlFormatter : public QObject {
	Q_OBJECT

private slots:
	void convertsIndentTabsToSpaces() {
		const QString input = QStringLiteral("a:\n\tb: 1\n\t\tc: 2\n");
		const svedit::format::YamlFormatResult result = formatYaml(input, 2);
		QCOMPARE(result.text, QStringLiteral("a:\n  b: 1\n    c: 2\n"));
		QCOMPARE(result.changedLines, 2); // 两行缩进被替换
	}

	void stripsTrailingWhitespaceOutsideBlockScalars() {
		const QString input = QStringLiteral("a: 1   \nb: 2\t\n");
		const svedit::format::YamlFormatResult result = formatYaml(input, 2);
		QCOMPARE(result.text, QStringLiteral("a: 1\nb: 2\n"));
	}

	void preservesBlockScalarContent() {
		// 块标量内部的行（含行尾空白与更深缩进）属于内容，原样保留
		const QString input = QStringLiteral("script: |\n  echo a   \n      deep\n");
		const svedit::format::YamlFormatResult result = formatYaml(input, 2);
		QCOMPARE(result.text, input);
	}

	void addsMissingFinalNewline() {
		const svedit::format::YamlFormatResult result = formatYaml(QStringLiteral("a: 1"), 2);
		QCOMPARE(result.text, QStringLiteral("a: 1\n"));
	}

	void preservesCrlfStyle() {
		const QString input = QStringLiteral("a: 1\r\nb: 2\r\n");
		const svedit::format::YamlFormatResult result = formatYaml(input, 2);
		QCOMPARE(result.text, QStringLiteral("a: 1\r\nb: 2\r\n"));
	}

	void alreadyFormattedTextIsIdempotent() {
		const QString input = QStringLiteral("a:\n  b: 1\nc:\n  - x\n  - y\n");
		const svedit::format::YamlFormatResult result = formatYaml(input, 2);
		QCOMPARE(result.text, input);
		QCOMPARE(result.changedLines, 0);
	}

	void exampleFileIsAlreadyFormatted() {
		QFile file(QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR) + QStringLiteral("/yaml_demo.yml"));
		QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.fileName()));
		const QString input = QString::fromUtf8(file.readAll());
		const svedit::format::YamlFormatResult result = formatYaml(input, 2);
		QCOMPARE(result.text, input);
		QCOMPARE(result.changedLines, 0);
	}
};

QTEST_GUILESS_MAIN(TestYamlFormatter)
#include "tst_yaml_formatter.moc"
