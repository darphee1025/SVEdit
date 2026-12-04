// 兼容层测试：UTF-8 严格校验必须与 Qt 版本无关，且拒绝会破坏源文件的输入。
#include "compat/QtCompat.h"

#include <QByteArray>
#include <QString>
#include <QtTest>

using svedit::compat::isValidUtf8;
using svedit::compat::utf8Decode;

class TestQtCompat : public QObject {
	Q_OBJECT

private slots:
	void acceptsValidSequences() {
		QVERIFY(isValidUtf8(QByteArray()));
		QVERIFY(isValidUtf8(QByteArray("module fifo; // ascii")));
		QVERIFY(isValidUtf8(QString::fromUtf8("中文注释：复位后清零").toUtf8()));
		QVERIFY(isValidUtf8(QByteArray("\xE2\x82\xAC")));            // U+20AC €
		QVERIFY(isValidUtf8(QByteArray("\xF0\x9F\x98\x80")));         // U+1F600
		QVERIFY(isValidUtf8(QByteArray("\xF4\x8F\xBF\xBF")));         // U+10FFFF 上限
	}

	void rejectsOverlongEncodings() {
		QVERIFY(!isValidUtf8(QByteArray("\xC0\x80")));                // 过长 NUL
		QVERIFY(!isValidUtf8(QByteArray("\xC1\xBF")));                // 仍属过长
		QVERIFY(!isValidUtf8(QByteArray("\xE0\x80\x80")));
		QVERIFY(!isValidUtf8(QByteArray("\xF0\x80\x80\x80")));
	}

	void rejectsSurrogatesAndOutOfRange() {
		QVERIFY(!isValidUtf8(QByteArray("\xED\xA0\x80")));            // U+D800 代理区
		QVERIFY(!isValidUtf8(QByteArray("\xED\xBF\xBF")));            // U+DFFF
		QVERIFY(!isValidUtf8(QByteArray("\xF4\x90\x80\x80")));        // > U+10FFFF
		QVERIFY(!isValidUtf8(QByteArray("\xF5\x80\x80\x80")));
		QVERIFY(!isValidUtf8(QByteArray("\xFF")));
		QVERIFY(!isValidUtf8(QByteArray("\xFE\xFD")));
	}

	void rejectsStrayAndTruncatedSequences() {
		QVERIFY(!isValidUtf8(QByteArray("\x80")));                    // 孤立续字节
		QVERIFY(!isValidUtf8(QByteArray("\xBF")));
		QVERIFY(!isValidUtf8(QByteArray("abc\xE4\xB8")));             // 截断的三字节
		QVERIFY(!isValidUtf8(QByteArray("\xE4\xB8\x2F")));            // 第三字节不是续字节
		QVERIFY(!isValidUtf8(QByteArray("ok\xC2")));                  // 结尾缺少一字节
	}

	void decodeReportsValidity() {
		bool valid = false;
		const QString text = utf8Decode(QString::fromUtf8("你好 logic").toUtf8(), &valid);
		QCOMPARE(valid, true);
		QCOMPARE(text, QString::fromUtf8("你好 logic"));

		valid = true;
		const QString bad = utf8Decode(QByteArray("abc\xFF\xFE"), &valid);
		QCOMPARE(valid, false);
		QCOMPARE(bad.isEmpty(), true);
	}

	void qtMajorVersionMatchesBuild() {
		QCOMPARE(svedit::compat::qtMajorVersion(), QT_VERSION_MAJOR);
	}
};

QTEST_GUILESS_MAIN(TestQtCompat)
#include "tst_qt_compat.moc"
