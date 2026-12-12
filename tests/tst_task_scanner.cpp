// Tasks 注释扫描：标签识别、优先级、字符串隔离、自定义标签与块注释行号。
#include "tasks/TaskScanner.h"

#include <QtTest>

using namespace svedit;

class TestTaskScanner : public QObject {
	Q_OBJECT

private slots:
	void scansDefaultTagsAndPriorities() {
		const QString text = QStringLiteral(
			"// TODO: first task\n"
			"//FIXME urgent bug\n"
			"/* INFO block comment\n"
			" * todo: lower case tag\n"
			" * MARK marker\n"
			" */\n"
			"logic a; // TODO no colon text\n");
		const QVector<tasks::TaskItem> items = tasks::scanTasks(text,
			QStringLiteral("/tmp/a.sv"), defaultTaskTags());
		QCOMPARE(items.size(), 6);
		QCOMPARE(items.at(0).tag, QStringLiteral("TODO"));
		QCOMPARE(items.at(0).line, 0);
		QCOMPARE(items.at(0).text, QStringLiteral("first task"));
		QCOMPARE(items.at(0).priority, TaskPriority::Medium);
		// 列号（QChar，0 基）给编辑器上样式用：// 后、块注释第一行从 /* 之后起算。
		QCOMPARE(items.at(0).column, 3);
		QCOMPARE(items.at(1).tag, QStringLiteral("FIXME"));
		QCOMPARE(items.at(1).priority, TaskPriority::High);
		QCOMPARE(items.at(1).column, 2);
		QCOMPARE(items.at(2).line, 2);
		QCOMPARE(items.at(2).text, QStringLiteral("block comment"));
		QCOMPARE(items.at(2).column, 3);
		QCOMPARE(items.at(3).line, 3);
		QCOMPARE(items.at(3).tag, QStringLiteral("todo"));
		QCOMPARE(items.at(3).column, 3);
		QCOMPARE(items.at(4).line, 4);
		QCOMPARE(items.at(4).tag, QStringLiteral("MARK"));
		QCOMPARE(items.at(4).priority, TaskPriority::Low);
		QCOMPARE(items.at(4).column, 3);
		QCOMPARE(items.at(5).tag, QStringLiteral("TODO"));
		QCOMPARE(items.at(5).line, 6);
		QCOMPARE(items.at(5).column, 12);
		QCOMPARE(items.at(5).text, QStringLiteral("no colon text"));
	}

	void ignoresTagsInsideStrings() {
		const QString text = QStringLiteral(
			"string s = \"// TODO not a task\";\n"
			"// FIXME real\n");
		const QVector<tasks::TaskItem> items = tasks::scanTasks(text, QString(),
			defaultTaskTags());
		QCOMPARE(items.size(), 1);
		QCOMPARE(items.at(0).tag, QStringLiteral("FIXME"));
	}

	void supportsCustomTagsCaseInsensitively() {
		QVector<TaskTag> tags = defaultTaskTags();
		tags.append({ QStringLiteral("REVIEW"), TaskPriority::High });
		const QString text = QStringLiteral("// review: check this\n// TODO: normal\n");
		const QVector<tasks::TaskItem> items = tasks::scanTasks(text, QString(), tags);
		QCOMPARE(items.size(), 2);
		QCOMPARE(items.at(0).tag, QStringLiteral("review"));
		QCOMPARE(items.at(0).priority, TaskPriority::High);
	}

	void skipsUnknownTagsAndEmptyTagList() {
		const QString text = QStringLiteral("// NOTE: not configured\n// FIXME: yes\n");
		QVector<TaskTag> tags{ { QStringLiteral("TODO"), TaskPriority::Low } };
		QCOMPARE(tasks::scanTasks(text, QString(), tags).size(), 0);
		QCOMPARE(tasks::scanTasks(text, QString(), {}).size(), 0);
	}

	void acceptsSpaceBeforeColonAndCjkText() {
		// 2026-11-20 用户截图：`//TODO : codec_a需要64bit来比较c80`
		const QString text = QStringLiteral("//TODO : codec_a需要64bit来比较c80\n");
		const QVector<tasks::TaskItem> items = tasks::scanTasks(text,
			QStringLiteral("/tmp/a.c"), defaultTaskTags());
		QCOMPARE(items.size(), 1);
		QCOMPARE(items.at(0).tag, QStringLiteral("TODO"));
		QCOMPARE(items.at(0).line, 0);
		QVERIFY2(items.at(0).text.startsWith(QStringLiteral("codec_a")),
			qPrintable(items.at(0).text));
	}

	void reusableMatcherMatchesOneShotScanner() {
		const QString text = QStringLiteral(
			"// TODO: first\n"
			"/* FIXME: second\n"
			" * REVIEW third */\n"
			"string s = \"// MARK hidden\";\n");
		QVector<TaskTag> tags = defaultTaskTags();
		tags.append({ QStringLiteral("REVIEW"), TaskPriority::High });
		tasks::TaskMatcher matcher;
		matcher.setTags(tags);
		const QVector<tasks::TaskItem> reused = matcher.scan(text, QStringLiteral("/tmp/a.sv"));
		const QVector<tasks::TaskItem> oneShot = tasks::scanTasks(text,
			QStringLiteral("/tmp/a.sv"), tags);
		QCOMPARE(reused.size(), oneShot.size());
		for (int i = 0; i < reused.size(); ++i) {
			QCOMPARE(reused.at(i).file, oneShot.at(i).file);
			QCOMPARE(reused.at(i).line, oneShot.at(i).line);
			QCOMPARE(reused.at(i).tag, oneShot.at(i).tag);
			QCOMPARE(reused.at(i).text, oneShot.at(i).text);
			QCOMPARE(reused.at(i).priority, oneShot.at(i).priority);
		}
		matcher.setTags(tags);
		QCOMPARE(matcher.scan(text, QStringLiteral("/tmp/a.sv")).size(), reused.size());
		for (TaskTag &tag : tags)
			tag.priority = TaskPriority::Low;
		matcher.setTags(tags);
		QCOMPARE(matcher.scan(text, QStringLiteral("/tmp/a.sv")).first().priority,
			TaskPriority::Low);
		matcher.setTags({});
		QVERIFY(matcher.scan(text, QStringLiteral("/tmp/a.sv")).isEmpty());
	}

	void scansRealCheckpointFileWhenAvailable() {
		// 真实工程回归：私有工程路径不进仓库，按需在环境变量里给出。
		const QString path = qEnvironmentVariable("SVEDIT_REAL_TASK_FILE");
		QFile file(path);
		if (path.isEmpty() || !file.open(QIODevice::ReadOnly))
			QSKIP("未设置 SVEDIT_REAL_TASK_FILE，跳过真实工程样本");
		const QString text = QString::fromUtf8(file.readAll());
		const QVector<tasks::TaskItem> items = tasks::scanTasks(text, path,
			defaultTaskTags());
		bool found = false;
		for (const tasks::TaskItem &item : items) {
			if (item.line == 49 && item.tag == QStringLiteral("TODO")
				&& item.text == QStringLiteral("test"))
				found = true;
		}
		QVERIFY2(found, "第 50 行 //TODO test 必须被扫描到");
	}
};

QTEST_MAIN(TestTaskScanner)
#include "tst_task_scanner.moc"
