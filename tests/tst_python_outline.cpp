// Python 大纲解析：def/class 嵌套、签名提取、字符串/注释过滤与三引号提示。
#include "python/PythonOutline.h"

#include <QtTest>

using svedit::outline::Entry;

class TestPythonOutline : public QObject {
	Q_OBJECT

private slots:
	void nestsClassesFunctionsAndMethods() {
		const QString text = QStringLiteral(
			"import os\n"
			"\n"
			"class Runner(Base):\n"
			"    def __init__(self, cfg):\n"
			"        self.cfg = cfg\n"
			"\n"
			"    async def run(self, n=1):\n"
			"        def nested(x):\n"
			"            return x\n"
			"        return nested(n)\n"
			"\n"
			"def main(argv):\n"
			"    return Runner(argv)\n");
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(text);
		QVERIFY(document.notes.isEmpty());
		QCOMPARE(document.entries.size(), 2);
		const Entry &runner = document.entries.at(0);
		QCOMPARE(runner.text, QStringLiteral("class Runner"));
		QCOMPARE(runner.kind, QStringLiteral("class"));
		QCOMPARE(runner.name, QStringLiteral("Runner"));
		QCOMPARE(runner.line, 2);
		QCOMPARE(runner.tooltip, QStringLiteral("class Runner(Base):"));
		QCOMPARE(runner.children.size(), 2);
		QCOMPARE(runner.children.at(0).text, QStringLiteral("def __init__(self, cfg)"));
		QCOMPARE(runner.children.at(0).line, 3);
		QCOMPARE(runner.children.at(1).text, QStringLiteral("async def run(self, n=1)"));
		QCOMPARE(runner.children.at(1).children.size(), 1);
		QCOMPARE(runner.children.at(1).children.at(0).text, QStringLiteral("def nested(x)"));
		const Entry &main = document.entries.at(1);
		QCOMPARE(main.text, QStringLiteral("def main(argv)"));
		QCOMPARE(main.line, 11);
		QVERIFY(main.children.isEmpty());
	}

	void ignoresDefClassTextInStringsCommentsAndDocstrings() {
		const QString text = QStringLiteral(
			"# def fake_one():\n"
			"s = 'def fake_two():'\n"
			"class Real:\n"
			"    \"\"\"doc\n"
			"def fake_three():\n"
			"class Fake:\n"
			"    \"\"\"\n"
			"    def method(self):  # def fake_four():\n"
			"        pass\n");
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(text);
		QCOMPARE(document.entries.size(), 1);
		const Entry &real = document.entries.at(0);
		QCOMPARE(real.text, QStringLiteral("class Real"));
		QCOMPARE(real.line, 2);
		QCOMPARE(real.children.size(), 1);
		QCOMPARE(real.children.at(0).text, QStringLiteral("def method(self)"));
		QCOMPARE(real.children.at(0).line, 7);
	}

	void reportsUnclosedTripleQuote() {
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(
			QStringLiteral("def real():\n    \"\"\"open\n"));
		QCOMPARE(document.entries.size(), 1);
		QCOMPARE(document.entries.at(0).name, QStringLiteral("real"));
		QCOMPARE(document.notes.size(), 1);
		QVERIFY2(document.notes.first().contains(QStringLiteral("三引号")),
			qPrintable(document.notes.first()));
	}

	void decoratorLinesAreNotEntries() {
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(
			QStringLiteral("@app.route('/hello')\n"
				"def handler(request):\n"
				"    return request\n"));
		QCOMPARE(document.entries.size(), 1);
		QCOMPARE(document.entries.at(0).name, QStringLiteral("handler"));
		QCOMPARE(document.entries.at(0).line, 1);
		QCOMPARE(document.entries.at(0).tooltip, QStringLiteral("def handler(request):"));
	}

	void signatureHandlesNestedParensAndStrings() {
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(
			QStringLiteral("def call(cb=lambda x: (x, 1), sep=\"(,)\"):\n"
				"    pass\n"));
		QCOMPARE(document.entries.size(), 1);
		QCOMPARE(document.entries.at(0).text,
			QStringLiteral("def call(cb=lambda x: (x, 1), sep=\"(,)\")"));
	}

	void multilineSignatureShowsEllipsisPlaceholder() {
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(
			QStringLiteral("def wide(a,\n"
				"         b):\n"
				"    pass\n"));
		QCOMPARE(document.entries.size(), 1);
		QCOMPARE(document.entries.at(0).text, QStringLiteral("def wide(…)"));
		QCOMPARE(document.entries.at(0).tooltip, QStringLiteral("def wide(a,"));
	}

	void tabIndentNestsLikePython() {
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(
			QStringLiteral("class A:\n"
				"\tdef m(self):\n"
				"\t\tpass\n"));
		QCOMPARE(document.entries.size(), 1);
		QCOMPARE(document.entries.at(0).children.size(), 1);
		QCOMPARE(document.entries.at(0).children.at(0).name, QStringLiteral("m"));
	}

	void keywordPrefixedNamesAreNotStructure() {
		const svedit::python::OutlineDocument document = svedit::python::parseOutline(
			QStringLiteral("defx = 1\n"
				"classy = 2\n"
				"async = 3\n"
				"def ():\n"));
		QVERIFY(document.entries.isEmpty());
	}
};

QTEST_MAIN(TestPythonOutline)
#include "tst_python_outline.moc"
