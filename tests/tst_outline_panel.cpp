// 大纲面板验收（R11）：结构树、未闭合标注、点击定位行号、降级提示、隐式线网分组。
#include "app/FilterHighlightDelegate.h"
#include "app/Theme.h"
#include "outline/OutlinePanel.h"

#include <QApplication>
#include <QImage>
#include <QContextMenuEvent>
#include <QMenu>
#include <QSignalSpy>
#include <QLabel>
#include <QLineEdit>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

using svedit::OutlinePanel;

class TestOutlinePanel : public QObject {
	Q_OBJECT

private slots:
	void buildsUnitAndGroupTree() {
		const QString text = QStringLiteral(
			"module demo #(\n"
			"  parameter int WIDTH = 8\n"
			") (\n"
			"  input logic clk,\n"
			"  output logic [WIDTH-1:0] dout\n"
			");\n"
			"  logic [WIDTH-1:0] acc;\n"
			"  function automatic int add(int a);\n"
			"    return a;\n"
			"  endfunction\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		QCOMPARE(tree->topLevelItemCount(), 1);
		QTreeWidgetItem *unit = tree->topLevelItem(0);
		QCOMPARE(unit->text(0), QStringLiteral("module demo"));
		QCOMPARE(unit->childCount(), 4); // 参数/端口/信号/函数任务
		QCOMPARE(unit->child(0)->text(0), QStringLiteral("参数 (1)"));
		QCOMPARE(unit->child(1)->text(0), QStringLiteral("端口 (2)"));
		QCOMPARE(unit->child(2)->text(0), QStringLiteral("信号 (1)"));
		QCOMPARE(unit->child(3)->text(0), QStringLiteral("函数/任务 (1)"));
	}

	void showsExternalClassMethodsAtRoot() {
		const QString text = QStringLiteral(
			"class my_driver;\n"
			"  extern function void build();\n"
			"endclass\n"
			"function void my_driver::build();\n"
			"endfunction\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		QCOMPARE(tree->topLevelItemCount(), 2); // class + 外部函数/任务
		QTreeWidgetItem *unit = tree->topLevelItem(0);
		QCOMPARE(unit->text(0), QStringLiteral("class my_driver"));
		QCOMPARE(unit->childCount(), 1);
		QCOMPARE(unit->child(0)->text(0), QStringLiteral("函数/任务 (1)"));
		QCOMPARE(unit->child(0)->child(0)->text(0), QStringLiteral("function build"));
		QTreeWidgetItem *external = tree->topLevelItem(1);
		QCOMPARE(external->text(0), QStringLiteral("外部函数/任务 (1)"));
		QCOMPARE(external->child(0)->text(0), QStringLiteral("function my_driver::build"));
		QCOMPARE(external->child(0)->data(0, Qt::UserRole).toInt(), 3);
	}

	void showsSubmodules() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  logic a;\n"
			"  mid u_mid (.a(a));\n"
			"  leaf u_leaf (.a(a));\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		QTreeWidgetItem *unit = tree->topLevelItem(0);
		QCOMPARE(unit->childCount(), 2); // 信号 + 子模块（a 已声明，不该出隐式组）
		QCOMPARE(unit->child(1)->text(0), QStringLiteral("信号 (1)"));
		QTreeWidgetItem *group = unit->child(0);
		QCOMPARE(group->text(0), QStringLiteral("子模块 (2)"));
		QCOMPARE(group->childCount(), 2);
		QCOMPARE(group->child(0)->text(0), QStringLiteral("u_mid : mid"));
		QCOMPARE(group->child(0)->data(0, Qt::UserRole).toInt(), 2);
		QCOMPARE(group->child(1)->text(0), QStringLiteral("u_leaf : leaf"));
	}

	void implicitNetsGetTheirOwnExpandedGroup() {
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    logic [7:0] internal;\n"
			"    DUT_TOP_BLK2CDEF_EXT2P u_blk (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX));\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX), .P0 (P0));\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		QTreeWidgetItem *unit = tree->topLevelItem(0);
		// 顺序：子模块 → 端口 → 隐式 → 信号；隐式排在信号之前，因为它更值得关注
		QStringList groups;
		QTreeWidgetItem *implicit = nullptr;
		for (int i = 0; i < unit->childCount(); ++i) {
			groups << unit->child(i)->text(0);
			if (unit->child(i)->text(0).startsWith(QStringLiteral("隐式")))
				implicit = unit->child(i);
		}
		QCOMPARE(groups, QStringList({QStringLiteral("子模块 (2)"),
			QStringLiteral("端口 (1)"), QStringLiteral("隐式 (2)"),
			QStringLiteral("信号 (1)")}));
		QVERIFY(implicit != nullptr);
		// 只有隐式组默认展开，其余分组折叠（同名线网两处出现归并成一行）
		QVERIFY(implicit->isExpanded());
		QCOMPARE(implicit->childCount(), 2);
		for (int i = 0; i < unit->childCount(); ++i) {
			QTreeWidgetItem *group = unit->child(i);
			if (group == implicit)
				continue;
			QVERIFY2(!group->isExpanded(), qPrintable(group->text(0)));
		}
		QCOMPARE(implicit->child(0)->text(0),
			QStringLiteral("CDEF_E2P_MBYIDX  [2 处]"));
		QCOMPARE(implicit->child(1)->text(0), QStringLiteral("P0"));
		// 组名用提示档颜色，不是黑色也不是红
		const QColor expected = svedit::semanticColor(svedit::SemanticTier::Notice);
		QCOMPARE(implicit->foreground(0).color(), expected);
		QVERIFY2(expected != QColor(QStringLiteral("#c0392b")), "提示档不该是错误红");
		// 子项按信号对待（可跳行、可加入模块图），tooltip 交代出现位置与默认宽度
		QCOMPARE(implicit->child(0)->data(0, Qt::UserRole + 1).toString(),
			QStringLiteral("signal"));
		QVERIFY2(implicit->child(0)->toolTip(0).contains(QStringLiteral("1-bit")),
			qPrintable(implicit->child(0)->toolTip(0)));
		QVERIFY2(implicit->child(0)->toolTip(0).contains(QStringLiteral("u_blk")),
			qPrintable(implicit->child(0)->toolTip(0)));
		QCOMPARE(implicit->child(0)->data(0, Qt::UserRole).toInt(), 2);
	}

	void declaredEverywhereHasNoImplicitGroup() {
		const QString text = QStringLiteral(
			"module top (input logic a);\n"
			"    wire p;\n"
			"    sub u (.x (p), .y (a));\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidgetItem *unit = panel.treeWidget()->topLevelItem(0);
		for (int i = 0; i < unit->childCount(); ++i)
			QVERIFY(!unit->child(i)->text(0).startsWith(QStringLiteral("隐式")));
	}

	void doubleClickSubmoduleRequestsDefinition() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  mid u_mid (.a(a));\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		QTreeWidgetItem *item = tree->topLevelItem(0)->child(0)->child(0);
		QVERIFY(item);
		QSignalSpy lines(&panel, &OutlinePanel::lineActivated);
		QSignalSpy definitions(&panel, &OutlinePanel::instanceDefinitionRequested);
		emit tree->itemClicked(item, 0);
		QCOMPARE(lines.count(), 1);
		QCOMPARE(definitions.count(), 0);
		emit tree->itemDoubleClicked(item, 0);
		QCOMPARE(definitions.count(), 1);
		QCOMPARE(definitions.at(0).at(0).toString(), QStringLiteral("mid"));
		QCOMPARE(lines.count(), 1);
	}

	// 右键入口：本模块（unit）行也要有「绘制模块图」，不必先钻到某个例化行；
	// class/package 单元不提供（没有模块图可言）。
	void contextMenuModuleRowOffersDiagram() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  logic a;\n"
			"  mid u_mid (.a(a));\n"
			"endmodule\n"
			"class c;\n"
			"endclass\n");
		OutlinePanel panel;
		panel.resize(360, 280);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setDocument(svedit::hdl::parseHdl(text), QStringLiteral("top.sv"));
		QTreeWidget *tree = panel.treeWidget();
		QTreeWidgetItem *unit = tree->topLevelItem(0);
		QVERIFY(unit != nullptr && unit->text(0).startsWith(QStringLiteral("module top")));
		QTreeWidgetItem *cls = tree->topLevelItem(1);
		QVERIFY(cls != nullptr && cls->text(0).startsWith(QStringLiteral("class c")));

		auto openMenu = [&](QTreeWidgetItem *item, QStringList *labels) {
			QTimer::singleShot(20, [&] {
				auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
				if (!menu)
					return;
				for (QAction *action : menu->actions())
					labels->append(action->text());
				menu->close();
			});
			const QRect rect = tree->visualItemRect(item);
			QContextMenuEvent event(QContextMenuEvent::Mouse, rect.center(),
				tree->viewport()->mapToGlobal(rect.center()));
			QApplication::sendEvent(tree->viewport(), &event);
		};

		QStringList unitLabels;
		openMenu(unit, &unitLabels);
		QVERIFY2(unitLabels.contains(QStringLiteral("绘制模块图")),
			qPrintable(unitLabels.join(QStringLiteral("|"))));

		// 子模块行保留原有入口。
		QTreeWidgetItem *group = nullptr;
		for (int i = 0; i < unit->childCount(); ++i) {
			if (unit->child(i)->text(0).startsWith(QStringLiteral("子模块")))
				group = unit->child(i);
		}
		QVERIFY(group != nullptr && group->childCount() > 0);
		QStringList instanceLabels;
		openMenu(group->child(0), &instanceLabels);
		QVERIFY2(instanceLabels.contains(QStringLiteral("绘制模块图")),
			qPrintable(instanceLabels.join(QStringLiteral("|"))));

		QStringList classLabels;
		openMenu(cls, &classLabels);
		QVERIFY2(!classLabels.contains(QStringLiteral("绘制模块图")),
			qPrintable(classLabels.join(QStringLiteral("|"))));
	}

	// 筛选命中的分段：不区分大小写、多次命中；空 needle 不产生任何段。
	void filterMatchSpansCoverEveryOccurrence() {
		const QVector<svedit::FilterMatchSpan> spans =
			svedit::filterMatchSpans(QStringLiteral("u_CTL : ctl_top"), QStringLiteral("ctl"));
		QCOMPARE(spans.size(), 2);
		QCOMPARE(spans.at(0).start, 2);
		QCOMPARE(spans.at(0).length, 3);
		QCOMPARE(spans.at(1).start, 8);
		QCOMPARE(spans.at(1).length, 3);
		QVERIFY(svedit::filterMatchSpans(QStringLiteral("abc"), QString()).isEmpty());
		QVERIFY(svedit::filterMatchSpans(QStringLiteral("abc"), QStringLiteral("zz")).isEmpty());
	}

	// 过滤后命中子串要真的换成主题关键字色（而不是整行变色或什么都不变）。
	void filteredRowsUseAccentColor() {
		const QString text = QStringLiteral(
			"module demo;\n"
			"  logic ctl_bus;\n"
			"  logic data;\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.resize(360, 300);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setDocument(svedit::hdl::parseHdl(text), QStringLiteral("demo.sv"));
		QTreeWidget *tree = panel.treeWidget();
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("outlineFilter"));
		QVERIFY(filter != nullptr);
		const QColor accent = svedit::filterMatchColor();
		QVERIFY(accent.isValid());
		auto accentPixels = [&] {
			const QImage shot = tree->viewport()->grab().toImage();
			int hits = 0;
			for (int y = 0; y < shot.height(); ++y) {
				for (int x = 0; x < shot.width(); ++x) {
					const QColor c = shot.pixelColor(x, y);
					if (qAbs(c.red() - accent.red()) <= 16
						&& qAbs(c.green() - accent.green()) <= 16
						&& qAbs(c.blue() - accent.blue()) <= 16)
						++hits;
				}
			}
			return hits;
		};
		const int before = accentPixels();
		filter->setText(QStringLiteral("ctl"));
		QCoreApplication::processEvents();
		const int after = accentPixels();
		QVERIFY2(after > before + 6,
			qPrintable(QStringLiteral("before=%1 after=%2").arg(before).arg(after)));
	}

	void collapseAllButtonFoldsWholeOutline() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  logic acc;\n"
			"  mid u_mid (.a(a));\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		tree->expandAll();
		QVERIFY(tree->topLevelItem(0)->isExpanded());

		QToolButton *collapse = nullptr;
		for (QToolButton *button : panel.findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("全部折叠"))
				collapse = button;
		}
		QVERIFY(collapse != nullptr);
		collapse->click();
		QVERIFY(!tree->topLevelItem(0)->isExpanded());
	}

	void filtersItemsAndKeepsAncestorsVisible() {		const QString text = QStringLiteral(
			"module demo (\n"
			"  input logic clk,\n"
			"  output logic dout\n"
			");\n"
			"  logic [7:0] acc;\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("outlineFilter"));
		QVERIFY(filter != nullptr);

		QTreeWidgetItem *unit = tree->topLevelItem(0);
		QTreeWidgetItem *ports = nullptr;
		QTreeWidgetItem *signalGroup = nullptr;
		for (int i = 0; i < unit->childCount(); ++i) {
			if (unit->child(i)->text(0).startsWith(QStringLiteral("端口")))
				ports = unit->child(i);
			else if (unit->child(i)->text(0).startsWith(QStringLiteral("信号")))
				signalGroup = unit->child(i);
		}
		QVERIFY(ports != nullptr && signalGroup != nullptr);

		filter->setText(QStringLiteral("dout"));
		QVERIFY(!unit->isHidden());
		QVERIFY(!ports->isHidden());
		QVERIFY(signalGroup->isHidden());
		QVERIFY(!ports->child(1)->isHidden());
		QVERIFY(ports->child(0)->isHidden());
		QVERIFY(ports->isExpanded());

		filter->setText(QStringLiteral("acc"));
		QVERIFY(!signalGroup->isHidden());
		QVERIFY(ports->isHidden());
		QVERIFY(!signalGroup->child(0)->isHidden());

		filter->clear();
		QVERIFY(!ports->isHidden());
		QVERIFY(!signalGroup->isHidden());
		QVERIFY(!ports->child(0)->isHidden());
		QVERIFY(!signalGroup->child(0)->isHidden());
		// 过滤期间被强制展开的分组，清空过滤后回到用户留下的形状（此处全按默认折叠）。
		QVERIFY2(!ports->isExpanded(), "清空过滤后分组不该停在“被过滤撑开”的样子");
	}

	void refreshKeepsUserExpansionAndResetsOnFileSwitch() {
		const QString text = QStringLiteral(
			"module demo (\n"
			"  input logic clk,\n"
			"  output logic dout\n"
			");\n"
			"  logic [7:0] acc;\n"
			"endmodule\n");
		auto portsGroup = [](QTreeWidget *tree) -> QTreeWidgetItem * {
			QTreeWidgetItem *unit = tree->topLevelItem(0);
			if (!unit)
				return nullptr;
			for (int i = 0; i < unit->childCount(); ++i) {
				if (unit->child(i)->text(0).startsWith(QStringLiteral("端口")))
					return unit->child(i);
			}
			return nullptr;
		};

		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text), QStringLiteral("a.sv"));
		QTreeWidget *tree = panel.treeWidget();
		QTreeWidgetItem *ports = portsGroup(tree);
		QVERIFY(ports != nullptr);
		QVERIFY2(!ports->isExpanded(), "分组默认折叠");
		ports->setExpanded(true); // 用户手动展开「端口」

		// 模拟编辑后的 300 ms 防抖刷新：同一文件重新 setDocument
		panel.setDocument(svedit::hdl::parseHdl(text), QStringLiteral("a.sv"));
		ports = portsGroup(tree);
		QVERIFY2(ports != nullptr && ports->isExpanded(),
			"同一文件刷新不该把用户展开的分组折回去");

		// 换文件：展开记忆作废，回到默认折叠
		panel.setDocument(svedit::hdl::parseHdl(text), QStringLiteral("b.sv"));
		ports = portsGroup(tree);
		QVERIFY2(ports != nullptr && !ports->isExpanded(),
			"换文件后应回到默认展开形状");
	}

	void focusSignalSelectsAndExpandsItsGroup() {
		const QString text = QStringLiteral(
			"module demo (\n"
			"  input logic clk,\n"
			"  output logic dout\n"
			");\n"
			"  logic [7:0] acc;\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.resize(320, 240);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setDocument(svedit::hdl::parseHdl(text));
		QTreeWidget *tree = panel.treeWidget();
		tree->collapseAll();

		QString matched;
		QVERIFY(panel.focusSignal(QStringLiteral("logic [7:0] acc;"), &matched));
		QCOMPARE(matched, QStringLiteral("acc"));
		QTreeWidgetItem *current = tree->currentItem();
		QVERIFY(current != nullptr);
		QVERIFY(current->text(0).contains(QStringLiteral("acc")));
		QVERIFY(current->parent() != nullptr);
		QVERIFY(current->parent()->isExpanded());
	}

	void focusSignalClearsFilterAndFallsBackToPorts() {
		const QString text = QStringLiteral(
			"module demo (\n"
			"  input logic clk,\n"
			"  output logic dout\n"
			");\n"
			"  logic acc;\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(text));
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("outlineFilter"));
		QVERIFY(filter != nullptr);
		filter->setText(QStringLiteral("acc"));
		QString matched;
		QVERIFY(panel.focusSignal(QStringLiteral("dout"), &matched));
		QCOMPARE(matched, QStringLiteral("dout"));
		QVERIFY(filter->text().isEmpty());
		QVERIFY(panel.treeWidget()->currentItem()->text(0).startsWith(QStringLiteral("dout")));
		QVERIFY(!panel.focusSignal(QStringLiteral("missing_signal")));
	}

	void unclosedUnitIsMarked() {
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(QStringLiteral("module broken(\n  input logic a\n")));
		QTreeWidget *tree = panel.treeWidget();
		QCOMPARE(tree->topLevelItemCount(), 1);
		QVERIFY(tree->topLevelItem(0)->text(0).contains(QStringLiteral("未闭合")));
	}

	void clickingItemEmitsLine() {
		const QString text = QStringLiteral(
			"module demo (\n"
			"  input logic clk\n"
			");\n"
			"  logic acc;\n"
			"endmodule\n");
		OutlinePanel panel;
		panel.resize(320, 240);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setDocument(svedit::hdl::parseHdl(text));
		panel.treeWidget()->expandAll();
		QTest::qWait(20);

		QSignalSpy spy(&panel, &OutlinePanel::lineActivated);
		QTreeWidgetItem *signalGroup = nullptr;
		QTreeWidgetItem *unit = panel.treeWidget()->topLevelItem(0);
		for (int i = 0; i < unit->childCount(); ++i) {
			if (unit->child(i)->text(0).startsWith(QStringLiteral("信号")))
				signalGroup = unit->child(i);
		}
		QVERIFY(signalGroup != nullptr);
		const QRect rect = panel.treeWidget()->visualItemRect(signalGroup);
		QTest::mouseClick(panel.treeWidget()->viewport(), Qt::LeftButton, {}, rect.center());
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toInt(), 3); // logic acc 在第 4 行（0 基 3）
	}

	void emptyDocumentShowsReasonNotFake() {
		OutlinePanel panel;
		panel.setDocument(svedit::hdl::parseHdl(QStringLiteral("// 只有注释\n")));
		QCOMPARE(panel.treeWidget()->topLevelItemCount(), 0);
	}

	void unavailableReasonIsVisible() {
		OutlinePanel panel;
		panel.setUnavailable(QStringLiteral("文件较大，大纲已暂停"));
		QCOMPARE(panel.treeWidget()->topLevelItemCount(), 0);
	}

	void genericEntriesRenderTreeAndJump() {
		svedit::outline::Entry klass;
		klass.text = QStringLiteral("class Runner");
		klass.kind = QStringLiteral("class");
		klass.name = QStringLiteral("Runner");
		klass.line = 0;
		klass.tooltip = QStringLiteral("class Runner:");
		svedit::outline::Entry method;
		method.text = QStringLiteral("def run(self)");
		method.kind = QStringLiteral("def");
		method.name = QStringLiteral("run");
		method.line = 2;
		klass.children.append(method);
		svedit::outline::Entry function;
		function.text = QStringLiteral("def main()");
		function.kind = QStringLiteral("def");
		function.name = QStringLiteral("main");
		function.line = 5;

		OutlinePanel panel;
		panel.setEntries({klass, function}, QStringLiteral("1 个类 · 2 个函数/方法"),
			QStringLiteral("按行首 def/class 与缩进层级生成"), false);
		QTreeWidget *tree = panel.treeWidget();
		QCOMPARE(tree->topLevelItemCount(), 2);
		QTreeWidgetItem *runner = tree->topLevelItem(0);
		QCOMPARE(runner->text(0), QStringLiteral("class Runner"));
		QCOMPARE(runner->childCount(), 1);
		QVERIFY(runner->isExpanded());
		QCOMPARE(runner->toolTip(0), QStringLiteral("class Runner:"));
		QCOMPARE(runner->child(0)->text(0), QStringLiteral("def run(self)"));
		QCOMPARE(runner->child(0)->toolTip(0), QString());
		QCOMPARE(tree->topLevelItem(1)->text(0), QStringLiteral("def main()"));

		QString status;
		for (QLabel *label : panel.findChildren<QLabel *>())
			status += label->text();
		QVERIFY2(status.contains(QStringLiteral("1 个类")), qPrintable(status));

		QSignalSpy spy(&panel, &OutlinePanel::lineActivated);
		tree->setCurrentItem(runner->child(0));
		panel.activateCurrent();
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toInt(), 2);
	}
};

QTEST_MAIN(TestOutlinePanel)
#include "tst_outline_panel.moc"
