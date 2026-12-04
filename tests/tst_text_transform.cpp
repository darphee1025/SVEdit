#include "editor/TextTransform.h"

#include <QtTest>

using svedit::tabsToSpaces;

class TestTextTransform : public QObject {
	Q_OBJECT

private slots:
	void expandsTabsAtStops() {
		QCOMPARE(tabsToSpaces(QStringLiteral("\tA\tB"), 4),
			QStringLiteral("    A   B"));
		QCOMPARE(tabsToSpaces(QStringLiteral("ab\tc"), 4),
			QStringLiteral("ab  c"));
		QCOMPARE(tabsToSpaces(QStringLiteral("abcd\te"), 4),
			QStringLiteral("abcd    e"));
	}

	void resetsColumnAtNewlineAndKeepsText() {
		QCOMPARE(tabsToSpaces(QStringLiteral("\t甲\n\t乙"), 4),
			QStringLiteral("    甲\n    乙"));
	}

	void clampsTabWidth() {
		QCOMPARE(tabsToSpaces(QStringLiteral("\t"), 0), QStringLiteral(" "));
	}
};

QTEST_MAIN(TestTextTransform)
#include "tst_text_transform.moc"
