// 剪贴板历史数据层：去重、固定豁免淘汰、上限、截断与跨会话持久化。
#include "clipboard/ClipboardHistory.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit;
using namespace svedit::clipboard;

class TestClipboardHistory : public QObject {
	Q_OBJECT

private slots:
	void newestFirstAndDedupesByText() {
		ClipboardHistory history(QStringLiteral("/nonexistent/clip.json"));
		history.addText(QStringLiteral("one"));
		history.addText(QStringLiteral("two"));
		history.addText(QStringLiteral("one"));
		QCOMPARE(history.entries().size(), 2);
		QCOMPARE(history.entries().at(0).text, QStringLiteral("one"));
		QCOMPARE(history.entries().at(1).text, QStringLiteral("two"));
	}

	void pinnedStayOnTopAndSurviveEviction() {
		ClipboardHistory history(QStringLiteral("/nonexistent/clip.json"));
		history.addText(QStringLiteral("keep-me"));
		QVERIFY(history.setPinned(0, true));
		for (int i = 0; i < ClipboardHistory::kMaxRecent + 10; ++i)
			history.addText(QStringLiteral("entry %1").arg(i));
		QCOMPARE(history.recentCount(), ClipboardHistory::kMaxRecent);
		QCOMPARE(history.pinnedCount(), 1);
		QCOMPARE(history.entries().first().text, QStringLiteral("keep-me"));
		QVERIFY(history.entries().first().pinned);
	}

	void pinCapRejectsTwentyFirst() {
		ClipboardHistory history(QStringLiteral("/nonexistent/clip.json"));
		for (int i = 0; i < ClipboardHistory::kMaxPinned; ++i)
			history.addText(QStringLiteral("pin %1").arg(i));
		// 每次都固定当前最上面的最近条目（固定后它会移出最近区最前）。
		for (int i = 0; i < ClipboardHistory::kMaxPinned; ++i)
			QVERIFY(history.setPinned(history.pinnedCount(), true));
		history.addText(QStringLiteral("extra"));
		QCOMPARE(history.pinnedCount(), ClipboardHistory::kMaxPinned);
		QVERIFY(!history.setPinned(history.pinnedCount(), true));
	}

	void longTextIsTruncated() {
		ClipboardHistory history(QStringLiteral("/nonexistent/clip.json"));
		const QString huge = QStringLiteral("x").repeated(ClipboardHistory::kMaxItemBytes + 1);
		history.addText(huge);
		QCOMPARE(history.entries().size(), 1);
		QVERIFY(history.entries().first().truncated);
		QVERIFY(history.entries().first().text.toUtf8().size()
			< ClipboardHistory::kMaxItemBytes + 8);
	}

	void sourceIsKeptWhenExternalCopyHasNoOrigin() {
		ClipboardHistory history(QStringLiteral("/nonexistent/clip.json"));
		history.addText(QStringLiteral("assign q = data;"), QStringLiteral("/tmp/top.sv"), 4);
		QCOMPARE(history.entries().first().file, QStringLiteral("/tmp/top.sv"));
		QCOMPARE(history.entries().first().line, 4);
		// 外部剪贴板监听带空来源再次收录同一文本：来源不丢。
		history.addText(QStringLiteral("assign q = data;"));
		QCOMPARE(history.entries().size(), 1);
		QCOMPARE(history.entries().first().file, QStringLiteral("/tmp/top.sv"));
		QCOMPARE(history.entries().first().line, 4);
	}

	void clearRecentKeepsPinned() {
		ClipboardHistory history(QStringLiteral("/nonexistent/clip.json"));
		history.addText(QStringLiteral("pin"));
		QVERIFY(history.setPinned(0, true));
		history.addText(QStringLiteral("recent"));
		history.clearRecent();
		QCOMPARE(history.entries().size(), 1);
		QCOMPARE(history.entries().first().text, QStringLiteral("pin"));
	}

	void pinsRoundTripAcrossSessions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString store = QDir(dir.path()).filePath(QStringLiteral("clipboard-pins.json"));
		{
			ClipboardHistory history(store);
			history.addText(QStringLiteral("first"), QStringLiteral("/tmp/a.sv"), 7);
			history.addText(QStringLiteral("second"));
			QVERIFY(history.setPinned(1, true));
			QVERIFY2(QFile::exists(store), qPrintable(history.lastError()));
		}
		ClipboardHistory restored(store);
		restored.load();
		QCOMPARE(restored.pinnedCount(), 1);
		QCOMPARE(restored.entries().first().text, QStringLiteral("first"));
		QCOMPARE(restored.entries().first().line, 7);
		QVERIFY(restored.entries().first().file.endsWith(QStringLiteral("a.sv")));
		// 最近区不落盘。
		QCOMPARE(restored.recentCount(), 0);
		// 取消固定后文件里没有条目，文件被删掉。
		QVERIFY(restored.setPinned(0, false));
		QVERIFY(!QFile::exists(store));
	}

	void corruptStoreIsIgnoredWithError() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString store = QDir(dir.path()).filePath(QStringLiteral("clipboard-pins.json"));
		QFile file(store);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write("{not json");
		file.close();
		ClipboardHistory history(store);
		history.load();
		QVERIFY(!history.lastError().isEmpty());
		QCOMPARE(history.entries().size(), 0);
	}
};

QTEST_GUILESS_MAIN(TestClipboardHistory)
#include "tst_clipboard_history.moc"