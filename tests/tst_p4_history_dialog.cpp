// P4 版本历史窗口：filelog 展示、分支行与双版本选择。
#include "app/P4HistoryDialog.h"

#include <QPushButton>
#include <QTreeWidget>
#include <QtTest>

using namespace svedit;
using svedit::P4HistoryDialog;

namespace {

p4::FilelogResult sampleLog() {
	p4::FilelogResult log;
	log.ok = true;
	log.depotFile = QStringLiteral("//depot/proj/top.sv");
	for (int revision : {9, 8, 7}) {
		p4::FileRevision entry;
		entry.depotFile = log.depotFile;
		entry.revision = revision;
		entry.change = 190000 + revision;
		entry.action = QStringLiteral("edit");
		entry.date = QStringLiteral("2026/10/22");
		entry.time = QStringLiteral("13:36:11");
		entry.user = QStringLiteral("devA");
		entry.client = QStringLiteral("client");
		entry.description = QStringLiteral("change %1").arg(revision);
		if (revision == 9)
			entry.branchFrom = QStringLiteral("//depot/old/top.sv");
		log.revisions.append(entry);
	}
	return log;
}

} // namespace

class TestP4HistoryDialog : public QObject {
	Q_OBJECT

private slots:
	void showsRevisionsAndComparesTwoSelection() {
		const p4::FilelogResult log = sampleLog();
		P4HistoryDialog dialog(QStringLiteral("/work/proj/top.sv"), log);
		dialog.show();
		QVERIFY(QTest::qWaitForWindowExposed(&dialog));
		QTreeWidget *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("p4HistoryTree"));
		QPushButton *compare = dialog.findChild<QPushButton *>(
			QStringLiteral("p4HistoryCompareButton"));
		QVERIFY(tree != nullptr);
		QVERIFY(compare != nullptr);
		QCOMPARE(tree->topLevelItemCount(), 3);
		QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("#9"));
		QCOMPARE(tree->topLevelItem(0)->text(1), QStringLiteral("190009"));
		QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
		QVERIFY(tree->topLevelItem(0)->child(0)->text(0).contains(QStringLiteral("branch from")));
		QVERIFY(!compare->isEnabled());

		tree->topLevelItem(0)->setSelected(true);
		QVERIFY(!compare->isEnabled());
		tree->topLevelItem(1)->setSelected(true);
		QCoreApplication::processEvents();
		QVERIFY(compare->isEnabled());
		compare->click();
		QCOMPARE(dialog.result(), static_cast<int>(QDialog::Accepted));
		QCOMPARE(dialog.olderRevision(), 8);
		QCOMPARE(dialog.newerRevision(), 9);
		QCOMPARE(dialog.depotFile(), QStringLiteral("//depot/proj/top.sv"));
	}

	void moreThanTwoSelectionDisablesCompare() {
		const p4::FilelogResult log = sampleLog();
		P4HistoryDialog dialog(QStringLiteral("/work/proj/top.sv"), log);
		dialog.show();
		QVERIFY(QTest::qWaitForWindowExposed(&dialog));
		QTreeWidget *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("p4HistoryTree"));
		QPushButton *compare = dialog.findChild<QPushButton *>(
			QStringLiteral("p4HistoryCompareButton"));
		QVERIFY(tree && compare);
		for (int i = 0; i < 3; ++i)
			tree->topLevelItem(i)->setSelected(true);
		QCoreApplication::processEvents();
		QVERIFY(!compare->isEnabled());
	}

	void parsesFilelogFormatVariants() {
		// 常规短格式：描述在行尾单引号里。
		const QString shortForm = QStringLiteral(
			"//depot/proj/top.sv \n"
			"... #3 change 303 edit on 2026/10/08 17:36:04 by alice@alice_ws (text) 'fix fe0'\n"
			"... #2 change 202 integrate on 2026/06/01 09:00:00 by bob@bob_ws (text)\n");
		const QVector<p4::FileRevision> simple = p4::parseFilelog(shortForm);
		QCOMPARE(simple.size(), 2);
		if (simple.size() == 2) {
			QCOMPARE(simple.at(0).revision, 3);
			QCOMPARE(simple.at(0).action, QStringLiteral("edit"));
			QCOMPARE(simple.at(0).date, QStringLiteral("2026/10/08"));
			QCOMPARE(simple.at(0).user, QStringLiteral("alice"));
			QCOMPARE(simple.at(0).client, QStringLiteral("alice_ws"));
			QCOMPARE(simple.at(0).description, QStringLiteral("fix fe0"));
			QCOMPARE(simple.at(1).action, QStringLiteral("integrate"));
			QCOMPARE(simple.at(1).description, QString());
		}

		// 变体：动作前多一个字面 action，时间后带时区与 Unix 时间戳，类型是 binary+Fl。
		const QString oddForm = QStringLiteral(
			"//depot/proj/top.sv\n"
			"... #2 change 202 action edit on 2026-10-01 09:00:00 +0800 1759280400"
			" by bob@bob_ws (binary+Fl)\n");
		const QVector<p4::FileRevision> odd = p4::parseFilelog(oddForm);
		QCOMPARE(odd.size(), 1);
		if (!odd.isEmpty()) {
			QCOMPARE(odd.at(0).action, QStringLiteral("edit"));
			QCOMPARE(odd.at(0).time, QStringLiteral("09:00:00"));
			QCOMPARE(odd.at(0).user, QStringLiteral("bob"));
		}

		// 长格式（-l）：描述在 Change 头之后的缩进正文里；嵌套 branch 行不算独立版本。
		const QString longForm = QStringLiteral(
			"//depot/proj/new_top.sv \n"
			"... #2 change 202 integrate on 2026-10-01 09:00:00 by bob@bob_ws (text) \n"
			"... \tChange 202 by bob@bob_ws on 2026-10-01 09:00:00 \n"
			"... \n"
			"... \t\tfe0 cfg sync \n"
			"... ... #1 change 101 branch on 2026-09-01 08:00:00 by bob@bob_ws (text)"
			" from //depot/proj/top.sv#1 (text)\n");
		const QVector<p4::FileRevision> detailed = p4::parseFilelog(longForm);
		QCOMPARE(detailed.size(), 1);
		if (!detailed.isEmpty()) {
			QCOMPARE(detailed.at(0).description, QStringLiteral("fe0 cfg sync"));
			QCOMPARE(detailed.at(0).branchFrom, QStringLiteral("//depot/proj/top.sv#1"));
		}
	}
};

QTEST_MAIN(TestP4HistoryDialog)
#include "tst_p4_history_dialog.moc"
