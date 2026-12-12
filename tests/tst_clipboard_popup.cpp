// 剪贴板弹层：筛选、滚轮/翻页选择、固定、删除与粘贴信号。
#include "clipboard/ClipboardHistory.h"
#include "clipboard/ClipboardPopup.h"
#include "resources/BundledFont.h"
#include "settings/AppSettings.h"

#include <QApplication>
#include <QFile>
#include <QUuid>
#include <QLineEdit>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <QtTest>

using namespace svedit;
using namespace svedit::clipboard;

class TestClipboardPopup : public QObject {
	Q_OBJECT

private:
	QTemporaryDir m_dir;
	QString m_store;
	ClipboardHistory *m_history = nullptr;
	ClipboardPopup *m_popup = nullptr;
	QLineEdit *m_search = nullptr;

	static void addThree(ClipboardHistory *history) {
		history->addText(QStringLiteral("one"));
		history->addText(QStringLiteral("two"));
		history->addText(QStringLiteral("three"));
	}

private slots:
	void initTestCase() {
		svedit::BundledFont::install();
	}

	void init() {
		QVERIFY(m_dir.isValid());
		m_store = m_dir.filePath(QStringLiteral("clipboard-pins-%1.json")
			.arg(QUuid::createUuid().toString(QUuid::WithoutBraces)));
		m_history = new ClipboardHistory(m_store);
		addThree(m_history);
		m_popup = new ClipboardPopup(m_history);
		m_popup->setSettings(AppSettings());
		m_popup->showAt(QPoint(120, 120));
		m_search = m_popup->findChild<QLineEdit *>(QStringLiteral("clipboardSearch"));
		QVERIFY(m_search != nullptr);
	}

	void cleanup() {
		delete m_popup;
		m_popup = nullptr;
		delete m_history;
		m_history = nullptr;
	}

	void enterPastesNewestFirst() {
		QSignalSpy spy(m_popup, &ClipboardPopup::pasteRequested);
		QTest::keyClick(m_search, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("three"));
		QCOMPARE(spy.at(0).at(1).toBool(), false);
		QVERIFY(!m_popup->isVisible());
	}

	void ctrlEnterCopiesOnly() {
		QSignalSpy spy(m_popup, &ClipboardPopup::pasteRequested);
		QTest::keyClick(m_search, Qt::Key_Return, Qt::ControlModifier);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(1).toBool(), true);
	}

	void wheelMovesSelectionAndKeepsItVisible() {
		QSignalSpy spy(m_popup, &ClipboardPopup::pasteRequested);
		// Qt5/Qt6 都接受 QPoint 版本的重载（Qt6 会隐式转 QPointF）。
		QWheelEvent wheel(QPoint(60, 120), m_popup->mapToGlobal(QPoint(60, 120)),
			QPoint(), QPoint(0, -120), Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase,
			false);
		QApplication::sendEvent(m_popup, &wheel);
		QTest::keyClick(m_search, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("two"));
	}

	void pageDownJumpsByViewport() {
		for (int i = 0; i < 10; ++i)
			m_history->addText(QStringLiteral("extra %1").arg(i));
		m_popup->refreshFromHistory();
		QSignalSpy spy(m_popup, &ClipboardPopup::pasteRequested);
		QTest::keyClick(m_search, Qt::Key_PageDown);
		QTest::keyClick(m_search, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("extra 3"));
	}

	void ctrlPPinsAndPersists() {
		QTest::keyClick(m_search, Qt::Key_P, Qt::ControlModifier);
		QCOMPARE(m_history->pinnedCount(), 1);
		QCOMPARE(m_history->entries().first().text, QStringLiteral("three"));
		QVERIFY(QFile::exists(m_store));
		ClipboardHistory restored(m_store);
		restored.load();
		QCOMPARE(restored.pinnedCount(), 1);
		QCOMPARE(restored.entries().first().text, QStringLiteral("three"));
	}

	void f2TogglesPin() {
		QTest::keyClick(m_search, Qt::Key_F2);
		QCOMPARE(m_history->pinnedCount(), 1);
		QVERIFY(m_history->entries().first().pinned);
		QVERIFY(QFile::exists(m_store));
		QTest::keyClick(m_search, Qt::Key_F2);
		QCOMPARE(m_history->pinnedCount(), 0);
	}

	void manualResizeIsKeptAcrossRefresh() {
		QCOMPARE(m_popup->width(), 480);
		m_popup->resize(600, 520);
		QCoreApplication::processEvents();
		QVERIFY(m_popup->width() >= 600);
		auto *search = m_popup->findChild<QLineEdit *>(QStringLiteral("clipboardSearch"));
		QVERIFY(search != nullptr);
		QCOMPARE(search->width(), 600 - 24 - 186);
		m_popup->refreshFromHistory();
		QCoreApplication::processEvents();
		QCOMPARE(m_popup->width(), 600);
		QCOMPARE(m_popup->height(), 520);
		// 最小尺寸兜底。
		m_popup->resize(100, 80);
		QCoreApplication::processEvents();
		QVERIFY(m_popup->width() >= 360);
		QVERIFY(m_popup->height() >= 76 + 44 + 78);
	}

	void deleteRemovesSelected() {
		const int before = m_history->entries().size();
		QTest::keyClick(m_search, Qt::Key_Delete);
		QCOMPARE(m_history->entries().size(), before - 1);
		QVERIFY(!m_history->entries().isEmpty());
		QCOMPARE(m_history->entries().first().text, QStringLiteral("two"));
	}

	void filterNarrowsAndEnterPastesMatch() {
		m_search->setText(QStringLiteral("one"));
		QSignalSpy spy(m_popup, &ClipboardPopup::pasteRequested);
		QTest::keyClick(m_search, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("one"));
	}

	void escapeClosesWithoutPaste() {
		QSignalSpy spy(m_popup, &ClipboardPopup::pasteRequested);
		QTest::keyClick(m_search, Qt::Key_Escape);
		QCOMPARE(spy.count(), 0);
		QVERIFY(!m_popup->isVisible());
	}
};

QTEST_MAIN(TestClipboardPopup)
#include "tst_clipboard_popup.moc"
