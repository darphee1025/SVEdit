// Tasks 面板：高优先级叹号、按优先级/文件排序、标签过滤与点击信号。
#include "tasks/TasksPanel.h"

#include <QAction>
#include <QColor>
#include <QMenu>
#include <QSignalSpy>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

using namespace svedit;

class TestTasksPanel : public QObject {
	Q_OBJECT

private slots:
	void showsHighPriorityMarkerAndSorts() {
		TasksPanel panel;
		panel.setTags(defaultTaskTags());
		QVector<tasks::TaskItem> items{
			{ QStringLiteral("/p/b.sv"), 2, QStringLiteral("FIXME"), QStringLiteral("urgent"),
				TaskPriority::High },
			{ QStringLiteral("/p/a.sv"), 1, QStringLiteral("TODO"), QStringLiteral("later"),
				TaskPriority::Medium },
			{ QStringLiteral("/p/a.sv"), 0, QStringLiteral("INFO"), QStringLiteral("note"),
				TaskPriority::Low },
		};
		panel.setTasks(items);
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("taskTree"));
		auto *sort = panel.findChild<QToolButton *>(QStringLiteral("taskSort"));
		auto *filter = panel.findChild<QToolButton *>(QStringLiteral("taskTagFilter"));
		auto *scope = panel.findChild<QToolButton *>(QStringLiteral("taskScope"));
		QVERIFY(tree);
		QVERIFY(sort);
		QVERIFY(filter);
		QVERIFY(scope);
		QCOMPARE(scope->text(), QStringLiteral("项目"));
		QVERIFY(panel.projectScope());
		QVERIFY(scope->sizeHint().width()
			< scope->fontMetrics().horizontalAdvance(scope->text()) + 30);
		// 首列只有优先级叹号，应保持极窄。
		QVERIFY(tree->columnWidth(0) <= 18);
		QVERIFY(sort->menu() != nullptr);
		QVERIFY(filter->menu() != nullptr);
		QCOMPARE(tree->topLevelItemCount(), 3);
		QCOMPARE(tree->topLevelItem(0)->text(1), QStringLiteral("FIXME"));
		QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("!"));
		QCOMPARE(tree->topLevelItem(0)->foreground(0).color(), QColor(0xd3, 0x2f, 0x2f));

		for (QAction *action : sort->menu()->actions()) {
			if (action->text() == QStringLiteral("按文件"))
				action->trigger();
		}
		QCOMPARE(sort->text(), QStringLiteral("按文件"));
		QCOMPARE(tree->topLevelItem(0)->text(1), QStringLiteral("INFO"));
		QCOMPARE(tree->topLevelItem(1)->text(1), QStringLiteral("TODO"));
		QCOMPARE(tree->topLevelItem(2)->text(1), QStringLiteral("FIXME"));

		QAction *todoAction = nullptr;
		for (QAction *action : filter->menu()->actions()) {
			if (action->data().toString() == QStringLiteral("todo"))
				todoAction = action;
		}
		QVERIFY(todoAction != nullptr);
		todoAction->trigger();
		QCOMPARE(filter->text(), QStringLiteral("TODO"));
		QCOMPARE(tree->topLevelItemCount(), 1);
		QCOMPARE(tree->topLevelItem(0)->text(1), QStringLiteral("TODO"));
	}

	void projectScopeBecomesDefaultWhenProjectArrives() {
		TasksPanel panel;
		auto *scope = panel.findChild<QToolButton *>(QStringLiteral("taskScope"));
		QVERIFY(scope);
		QCOMPARE(scope->text(), QStringLiteral("项目"));
		panel.setProjectAvailable(false);
		QCOMPARE(scope->text(), QStringLiteral("当前"));
		QVERIFY(!panel.projectScope());
		QSignalSpy spy(&panel, &TasksPanel::scopeChanged);
		panel.setProjectAvailable(true);
		QCOMPARE(scope->text(), QStringLiteral("项目"));
		QVERIFY(panel.projectScope());
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toBool(), true);

		// 用户手动改回“当前”后，重新打开项目不再强行切回项目。
		for (QAction *action : scope->menu()->actions()) {
			if (action->text() == QStringLiteral("当前"))
				action->trigger();
		}
		QCOMPARE(scope->text(), QStringLiteral("当前"));
		panel.setProjectAvailable(false);
		panel.setProjectAvailable(true);
		QCOMPARE(scope->text(), QStringLiteral("当前"));
	}

	void clickingTaskEmitsLocation() {
		TasksPanel panel;
		panel.setTags(defaultTaskTags());
		panel.setTasks({ { QStringLiteral("/p/a.sv"), 7, QStringLiteral("TODO"),
			QStringLiteral("jump"), TaskPriority::Medium } });
		auto *tree = panel.findChild<QTreeWidget *>(QStringLiteral("taskTree"));
		QVERIFY(tree);
		QVERIFY(tree->topLevelItemCount() == 1);
		QSignalSpy spy(&panel, &TasksPanel::taskActivated);
		tree->setCurrentItem(tree->topLevelItem(0));
		tree->setFocus();
		QTest::keyClick(tree, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("/p/a.sv"));
		QCOMPARE(spy.at(0).at(1).toInt(), 7);
	}
};

QTEST_MAIN(TestTasksPanel)
#include "tst_tasks_panel.moc"
