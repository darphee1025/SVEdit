// Verilog 数字字面量解析与四进制格式化。
#include "editor/NumberLiteral.h"

#include <QtTest>

using namespace svedit::num;

class TestNumberLiteral : public QObject {
	Q_OBJECT

private slots:
	void parsesUnsizedBasedNumbers() {
		const NumberInfo hex = parseVerilogNumber(QStringLiteral("'h56"));
		QVERIFY(hex.valid);
		QCOMPARE(hex.originalBase, 16);
		QCOMPARE(static_cast<unsigned long long>(hex.value), 0x56ULL);
		const NumberInfo oct = parseVerilogNumber(QStringLiteral("'o56"));
		QVERIFY(oct.valid);
		QCOMPARE(oct.originalBase, 8);
		QCOMPARE(static_cast<unsigned long long>(oct.value), 46ULL);
		const NumberInfo bin = parseVerilogNumber(QStringLiteral("'b10"));
		QVERIFY(bin.valid);
		QCOMPARE(bin.originalBase, 2);
		QCOMPARE(static_cast<unsigned long long>(bin.value), 2ULL);
		const NumberInfo dec = parseVerilogNumber(QStringLiteral("56"));
		QVERIFY(dec.valid);
		QCOMPARE(dec.originalBase, 10);
		QCOMPARE(static_cast<unsigned long long>(dec.value), 56ULL);
	}

	void parsesWidthSignAndUnderscores() {
		const NumberInfo sized = parseVerilogNumber(QStringLiteral("8'hA5"));
		QVERIFY(sized.valid);
		QCOMPARE(sized.width, 8);
		QCOMPARE(static_cast<unsigned long long>(sized.value), 0xA5ULL);
		const NumberInfo signedNumber = parseVerilogNumber(QStringLiteral("16'sd255"));
		QVERIFY(signedNumber.valid);
		QVERIFY(signedNumber.signedLiteral);
		QCOMPARE(signedNumber.width, 16);
		const NumberInfo grouped = parseVerilogNumber(QStringLiteral("12'b1010_1010"));
		QVERIFY(grouped.valid);
		QCOMPARE(grouped.width, 12);
		QCOMPARE(static_cast<unsigned long long>(grouped.value), 0xAAULL);
	}

	void marksUnknownAndTooLargeValues() {
		const NumberInfo unknown = parseVerilogNumber(QStringLiteral("'h5x"));
		QVERIFY(unknown.valid);
		QVERIFY(unknown.hasUnknown);
		const NumberInfo tooLarge = parseVerilogNumber(
			QStringLiteral("'h") + QString(40, QLatin1Char('F')));
		QVERIFY(tooLarge.valid);
		QVERIFY(tooLarge.tooLarge);
	}

	void rejectsMalformedLiterals() {
		for (const QString &text : { QStringLiteral("8'hGG"), QStringLiteral("foo"),
			QStringLiteral("'q12"), QStringLiteral("8'"), QStringLiteral("8'h"),
			QStringLiteral("1x") }) {
			QVERIFY2(!parseVerilogNumber(text).valid, qPrintable(text));
		}
	}

	void formatsRequestedBases() {
		const NumberInfo hex = parseVerilogNumber(QStringLiteral("'h56"));
		QCOMPARE(formatUnsigned(hex.value, 2), QStringLiteral("1010110"));
		QCOMPARE(formatUnsigned(hex.value, 8), QStringLiteral("126"));
		QCOMPARE(formatUnsigned(hex.value, 10), QStringLiteral("86"));
		QCOMPARE(formatUnsigned(hex.value, 16), QStringLiteral("56"));
		QCOMPARE(formatBinaryGrouped(QStringLiteral("1010110")), QStringLiteral("101 0110"));
		QCOMPARE(baseLabel(16), QStringLiteral("十六进制"));
	}
};

QTEST_MAIN(TestNumberLiteral)
#include "tst_number_literal.moc"
