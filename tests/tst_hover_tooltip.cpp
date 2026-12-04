// 悬停信息窗：F2 固定、Esc/外部点击关闭、固定后忽略新的悬停内容。
#include "app/HoverTooltip.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTextBrowser>
#include <QtTest>

using svedit::HoverTooltip;

class TestHoverTooltip : public QObject {
	Q_OBJECT

private:
	static QColor color(const char *hex) { return QColor(QString::fromLatin1(hex)); }

	static void show(HoverTooltip &tip, const QString &html, const QPoint &pos) {
		tip.showHtml(html, pos, color("#fdf6e3"), color("#d9d2c2"), color("#3b3228"),
			color("#728383"));
	}

	static void sendKey(QWidget *target, int key) {
		QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
		QApplication::sendEvent(target, &event);
	}

private slots:
	void pinsOnF2AndDismissesOnEscape() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		host.activateWindow();
		HoverTooltip tip;
		show(tip, QStringLiteral("<b>SOC_VCP_PPCNT_MB</b> · 端口"), QPoint(40, 40));
		QVERIFY(tip.isVisible());
		QVERIFY(!tip.pinned());
		QVERIFY(tip.testAttribute(Qt::WA_ShowWithoutActivating));

		sendKey(&host, Qt::Key_F2);
		QVERIFY(tip.pinned());
		QVERIFY(!tip.testAttribute(Qt::WA_ShowWithoutActivating));

		sendKey(&host, Qt::Key_Escape);
		QVERIFY(!tip.isVisible());
		QVERIFY(!tip.pinned());
	}

	void pinnedTooltipIgnoresNewContent() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		HoverTooltip tip;
		show(tip, QStringLiteral("old content"), QPoint(40, 40));
		sendKey(&host, Qt::Key_F2);
		QVERIFY(tip.pinned());
		show(tip, QStringLiteral("new content"), QPoint(80, 80));
		auto *browser = tip.findChild<QTextBrowser *>(QStringLiteral("hoverTooltipBrowser"));
		QVERIFY(browser);
		QVERIFY2(browser->toPlainText().contains(QStringLiteral("old content")),
			qPrintable(browser->toPlainText()));
		QVERIFY(!browser->toPlainText().contains(QStringLiteral("new content")));
	}

	void longContentIsScrollable() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		HoverTooltip tip;
		QStringList rows;
		for (int i = 0; i < 60; ++i)
			rows << QStringLiteral("line %1").arg(i);
		show(tip, rows.join(QStringLiteral("<br/>")), QPoint(40, 40));
		auto *browser = tip.findChild<QTextBrowser *>(QStringLiteral("hoverTooltipBrowser"));
		QVERIFY(browser);
		QVERIFY(browser->verticalScrollBar()->maximum() > 0);
		QVERIFY(tip.height() < 420);
	}

	void clickInsidePinnedTooltipKeepsItOpen() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		HoverTooltip tip;
		show(tip, QStringLiteral("pinned content"), QPoint(40, 40));
		sendKey(&host, Qt::Key_F2);
		QVERIFY(tip.pinned());
		const QPoint center = tip.rect().center();
		QMouseEvent press(QEvent::MouseButtonPress, QPointF(center),
			QPointF(tip.mapToGlobal(center)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(&host, &press);
		QVERIFY(tip.isVisible());
		QVERIFY(tip.pinned());
	}

	void clickInsideUnpinnedTooltipIsDeliveredNotSwallowed() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		HoverTooltip tip;
		show(tip, QStringLiteral("content"), QPoint(40, 40));
		QVERIFY(tip.isVisible());
		const QPoint center = tip.rect().center();
		QMouseEvent press(QEvent::MouseButtonPress, QPointF(center),
			QPointF(tip.mapToGlobal(center)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(&host, &press);
		// 窗内点击交给文本浏览框（链接/选择），既不穿透到编辑器也不收起提示。
		QVERIFY(tip.isVisible());
	}

	void anchorClickEmitsLinkActivated() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		HoverTooltip tip;
		show(tip, QStringLiteral("<a href=\"svedit-method:0\">parent()</a>"),
			QPoint(40, 40));
		auto *browser = tip.findChild<QTextBrowser *>(QStringLiteral("hoverTooltipBrowser"));
		QVERIFY(browser);
		QSignalSpy spy(&tip, &HoverTooltip::linkActivated);
		browser->anchorClicked(QUrl(QStringLiteral("svedit-method:0")));
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toUrl().scheme(), QStringLiteral("svedit-method"));
		QCOMPARE(spy.at(0).at(0).toUrl().path(), QStringLiteral("0"));
	}

	void outsideClickDismissesPinnedTooltip() {
		QWidget host;
		host.resize(320, 200);
		host.show();
		HoverTooltip tip;
		show(tip, QStringLiteral("pinned content"), QPoint(200, 200));
		sendKey(&host, Qt::Key_F2);
		QVERIFY(tip.pinned());
		QMouseEvent press(QEvent::MouseButtonPress, QPointF(5, 5), QPointF(5, 5),
			Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
		QApplication::sendEvent(&host, &press);
		QVERIFY(!tip.isVisible());
		QVERIFY(!tip.pinned());
	}
};

QTEST_MAIN(TestHoverTooltip)
#include "tst_hover_tooltip.moc"
