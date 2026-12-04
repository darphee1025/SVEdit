// 通知中心验收：保留策略（条数/天数）、未读与全部已读/清空、状态栏单行显示与通知按钮。
#include "app/MainWindow.h"
#include "app/NotificationDialog.h"
#include "app/NotificationStore.h"

#include <QDir>
#include <QFile>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSignalSpy>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QToolButton>
#include <QtTest>

using namespace svedit;

class TestNotificationCenter : public QObject {
	Q_OBJECT

private slots:
	void storeDefaultsToThirtySixEntriesAndThreeDays() {
		NotificationStore store;
		QCOMPARE(store.maxCount(), 36);
		QCOMPARE(store.maxAgeDays(), 3);
		QVERIFY(store.entries().isEmpty());
	}

	void addCountsUnreadAndPrunesByCount() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		NotificationStore store(dir.filePath(QStringLiteral("notifications.json")));
		store.setLimits(3, 3);
		const QDateTime now = QDateTime::currentDateTime();
		for (int i = 0; i < 5; ++i)
			store.add(QStringLiteral("notice %1").arg(i), now.addSecs(i));
		QCOMPARE(store.entries().size(), 3);
		QCOMPARE(store.entries().first().text, QStringLiteral("notice 2"));
		QCOMPARE(store.entries().last().text, QStringLiteral("notice 4"));
		QCOMPARE(store.unreadCount(), 3);
		QVERIFY(QFile::exists(store.path()));
	}

	void pruneDropsEntriesOlderThanMaxAge() {
		NotificationStore store;
		store.setLimits(36, 3);
		const QDateTime now = QDateTime::currentDateTime();
		store.add(QStringLiteral("stale"), now.addDays(-4));
		store.add(QStringLiteral("edge"), now.addDays(-3));
		store.add(QStringLiteral("fresh"), now.addSecs(-10));
		QCOMPARE(store.entries().size(), 2);
		QCOMPARE(store.entries().first().text, QStringLiteral("edge"));
		QCOMPARE(store.entries().last().text, QStringLiteral("fresh"));
	}

	void markAllReadAndClearPersist() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("notifications.json"));
		const QDateTime now = QDateTime::currentDateTime();
		{
			NotificationStore store(path);
			store.add(QStringLiteral("a"), now.addSecs(-2));
			store.add(QStringLiteral("b"), now.addSecs(-1));
			QCOMPARE(store.unreadCount(), 2);
			store.markAllRead();
			QCOMPARE(store.unreadCount(), 0);
		}
		{
			NotificationStore store(path);
			store.setLimits(36, 3);
			QVERIFY(store.load());
			QCOMPARE(store.entries().size(), 2);
			QCOMPARE(store.unreadCount(), 0);
			QCOMPARE(store.newestFirst().first().text, QStringLiteral("b"));
			store.clear();
			QVERIFY(store.entries().isEmpty());
		}
		NotificationStore empty(path);
		QVERIFY(empty.load());
		QVERIFY(empty.entries().isEmpty());
	}

	void loadSortsNewestLastAndAppliesLimits() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("notifications.json"));
		const QDateTime now = QDateTime::currentDateTime();
		const QString stamp = QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzz");
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		file.write(QStringLiteral(R"({"version":1,"entries":[
			{"text":"new","time":"%1","read":false},
			{"text":"old","time":"%2","read":true},
			{"text":"middle","time":"%3","read":false}]})")
			.arg(now.addSecs(-10).toString(stamp),
				now.addSecs(-60).toString(stamp),
				now.addSecs(-30).toString(stamp))
			.toUtf8());
		file.close();

		NotificationStore store(path);
		store.setLimits(2, 30);
		QVERIFY(store.load());
		QCOMPARE(store.entries().size(), 2);
		QCOMPARE(store.entries().first().text, QStringLiteral("middle"));
		QCOMPARE(store.entries().last().text, QStringLiteral("new"));
	}

	void dialogListsEntriesAndHandlesActions() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		NotificationStore store(dir.filePath(QStringLiteral("notifications.json")));
		const QDateTime now = QDateTime::currentDateTime();
		store.add(QStringLiteral("第一条\n多行内容"), now.addSecs(-5));
		store.add(QStringLiteral("第二条"), now.addSecs(-1));

		NotificationDialog dialog(&store);
		auto *list = dialog.findChild<QListWidget *>(QStringLiteral("notificationList"));
		auto *empty = dialog.findChild<QLabel *>(QStringLiteral("notificationEmpty"));
		auto *markRead = dialog.findChild<QPushButton *>(QStringLiteral("notificationMarkAllRead"));
		auto *clear = dialog.findChild<QPushButton *>(QStringLiteral("notificationClearAll"));
		QVERIFY(list && empty && markRead && clear);
		QCOMPARE(list->count(), 2);
		QVERIFY(list->item(0)->text().contains(QStringLiteral("第二条")));
		QVERIFY(list->item(1)->text().contains(QStringLiteral("多行内容")));
		QVERIFY(list->item(1)->font().bold());
		QVERIFY(empty->isHidden());
		QVERIFY(markRead->isEnabled());
		QVERIFY(clear->isEnabled());

		QSignalSpy spy(&dialog, &NotificationDialog::changed);
		markRead->click();
		QCOMPARE(store.unreadCount(), 0);
		QCOMPARE(spy.count(), 1);
		QVERIFY(!markRead->isEnabled());
		QVERIFY(!list->item(0)->font().bold());

		clear->click();
		QCOMPARE(spy.count(), 2);
		QVERIFY(store.entries().isEmpty());
		QCOMPARE(list->count(), 0);
		QVERIFY(!empty->isHidden());
		QVERIFY(!markRead->isEnabled());
		QVERIFY(!clear->isEnabled());
	}

	void statusBarKeepsNoticeSingleLineAndTracksUnread() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QCoreApplication::processEvents();

		auto *label = window.findChild<QLabel *>(QStringLiteral("noticeLabel"));
		auto *button = window.findChild<QToolButton *>(QStringLiteral("notificationButton"));
		QVERIFY(label && button);
		QVERIFY(window.statusBar()->isAncestorOf(label));
		QVERIFY(window.statusBar()->isAncestorOf(button));

		const QString message = QStringLiteral("第一行通知\n第二行通知\n第三行通知");
		QVERIFY(QMetaObject::invokeMethod(&window, "onNotice", Qt::DirectConnection,
			Q_ARG(QString, message)));
		QCoreApplication::processEvents();

		QVERIFY2(!label->text().contains(QLatin1Char('\n')),
			qPrintable(QStringLiteral("label=%1").arg(label->text())));
		QVERIFY(label->text().startsWith(QStringLiteral("第一行通知")));
		QCOMPARE(label->toolTip(), message);

		// 构造期间也可能产生通知（字体/词库/工作目录），因此按未读总数比较。
		QVERIFY2(button->text().contains(QStringLiteral("通知")), qPrintable(button->text()));
		QVERIFY2(button->font().bold(), "有未读通知时按钮应加粗");
		window.close();
	}
};

QTEST_MAIN(TestNotificationCenter)
#include "tst_notification_center.moc"
