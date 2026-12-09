// 项目层次面板：模块树/文件列表填充、双击跳转信号（实例位置与文件）。
#include "hierarchy/HierarchyPanel.h"
#include "project/ProjectFile.h"
#include "project/ProjectIndex.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QSignalSpy>
#include <QStackedWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QtTest>

using namespace svedit;
using namespace svedit::project;

namespace {

void writeFile(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
}

QTreeWidget *hierarchyTree(HierarchyPanel &panel) {
	for (QTreeWidget *tree : panel.findChildren<QTreeWidget *>()) {
		if (tree->topLevelItemCount() > 0
			&& tree->topLevelItem(0)->text(0).contains(QStringLiteral("顶层")))
			return tree;
	}
	return nullptr;
}

// 屏幕上真正显示出来的行数：自身没被过滤隐藏，且每一层父行都处于展开态。
// 注意 QTreeWidgetItem::isHidden() 只记录过滤隐藏，父行折叠不会置它，
// 所以判断“更深没铺开”必须看祖先的展开状态，这里统一收进一个计数。
int visibleRowCount(QTreeWidgetItem *item) {
	if (!item || item->isHidden())
		return 0;
	for (QTreeWidgetItem *parent = item->parent(); parent; parent = parent->parent()) {
		if (!parent->isExpanded())
			return 0;
	}
	int count = 1;
	for (int i = 0; i < item->childCount(); ++i)
		count += visibleRowCount(item->child(i));
	return count;
}

int visibleRowCount(QTreeWidget *tree) {
	int count = 0;
	if (!tree)
		return 0;
	for (int i = 0; i < tree->topLevelItemCount(); ++i)
		count += visibleRowCount(tree->topLevelItem(i));
	return count;
}

} // namespace

class TestHierarchyPanel : public QObject {
	Q_OBJECT

private slots:
	void contextMenuFocusesModuleAndTopRestores() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  mid u_mid ();\n"
			"endmodule\n"));
		const QString midFile = QDir(root).filePath(QStringLiteral("mid.sv"));
		writeFile(midFile, QStringLiteral(
			"module mid;\n"
			"  leaf u_leaf ();\n"
			"endmodule\n"));
		const QString leafFile = QDir(root).filePath(QStringLiteral("leaf.sv"));
		writeFile(leafFile, QStringLiteral("module leaf; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile, midFile, leafFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(420, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);
		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("hierarchyTree"));
		QVERIFY(tree != nullptr);
		QTreeWidgetItem *midItem = tree->topLevelItem(0)->child(0);
		QVERIFY(midItem != nullptr);
		QVERIFY(midItem->text(0).contains(QStringLiteral("mid")));
		QToolButton *top = panel.findChild<QToolButton *>(QStringLiteral("hierarchyTopButton"));
		QVERIFY(top != nullptr);
		QVERIFY(!top->isEnabled());

		bool sawFocusAction = false;
		QTimer::singleShot(20, [&] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text() == QStringLiteral("聚焦此模块"))
					sawFocusAction = true;
			}
			menu->close();
		});
		const QRect rect = tree->visualItemRect(midItem);
		QContextMenuEvent event(QContextMenuEvent::Mouse, rect.center(),
			tree->viewport()->mapToGlobal(rect.center()));
		QApplication::sendEvent(tree->viewport(), &event);
		QVERIFY2(sawFocusAction, "模块右键菜单缺少“聚焦此模块”");

		QVERIFY(panel.focusModule(QStringLiteral("mid")));
		QVERIFY(panel.moduleFocused());
		QVERIFY(top->isEnabled());
		QCOMPARE(tree->topLevelItemCount(), 1);
		QVERIFY(tree->topLevelItem(0)->text(0).startsWith(QStringLiteral("mid")));
		QVERIFY(!tree->topLevelItem(0)->text(0).contains(QStringLiteral("[顶层]")));
		QCOMPARE(tree->topLevelItem(0)->childCount(), 1);
		QVERIFY(tree->topLevelItem(0)->child(0)->text(0).contains(QStringLiteral("leaf")));

		top->click();
		QVERIFY(!panel.moduleFocused());
		QVERIFY(!top->isEnabled());
		QCOMPARE(tree->topLevelItemCount(), 1);
		QVERIFY(tree->topLevelItem(0)->text(0).contains(QStringLiteral("[顶层]")));
		QVERIFY(!panel.focusModule(QStringLiteral("missing_module")));
		QVERIFY(!panel.moduleFocused());
	}

	// 默认展开口径：加载、聚焦子树、清除聚焦、清空过滤都只展开一层；
	// 但用户手动展开/折叠过的形状会在刷新后保持（此前一律折回一层）。
	void defaultExpansionShowsOnlyOneLevel() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		const QString midFile = QDir(root).filePath(QStringLiteral("mid.sv"));
		const QString leafFile = QDir(root).filePath(QStringLiteral("leaf.sv"));
		const QString deepFile = QDir(root).filePath(QStringLiteral("deep.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  mid u_mid ();\n"
			"endmodule\n"));
		writeFile(midFile, QStringLiteral(
			"module mid;\n"
			"  leaf u_leaf ();\n"
			"endmodule\n"));
		writeFile(leafFile, QStringLiteral(
			"module leaf;\n"
			"  deep u_deep ();\n"
			"endmodule\n"));
		writeFile(deepFile, QStringLiteral("module deep; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile, midFile, leafFile, deepFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(420, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);

		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("hierarchyTree"));
		QVERIFY(tree != nullptr);
		QCOMPARE(tree->topLevelItemCount(), 1);
		QTreeWidgetItem *topItem = tree->topLevelItem(0);
		QTreeWidgetItem *midItem = topItem->child(0);
		QTreeWidgetItem *leafItem = midItem ? midItem->child(0) : nullptr;
		QVERIFY2(leafItem && leafItem->childCount() == 1, "top→mid→leaf→deep 四层树没建出来");
		// 四层树默认只铺开 2 行：top 展开、u_mid 可见，u_leaf/u_deep 藏在折叠的父行下
		QCOMPARE(visibleRowCount(tree), 2);
		QVERIFY(topItem->isExpanded());
		QVERIFY(!midItem->isExpanded());

		QToolButton *expandAll = nullptr;
		QToolButton *collapseAll = nullptr;
		for (QToolButton *button : panel.findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("全展开"))
				expandAll = button;
			else if (button->text() == QStringLiteral("全折叠"))
				collapseAll = button;
		}
		QVERIFY(expandAll && collapseAll);
		expandAll->click();
		QCOMPARE(visibleRowCount(tree), 4);
		collapseAll->click();
		QCOMPARE(visibleRowCount(tree), 1);

		// 刷新/重新加载保留用户留下的形状：刚全折叠，刷新后仍全折叠；
		// 再全展开刷新，仍全展开（此前一律回到一层）。
		panel.setProject(project, index);
		QCOMPARE(visibleRowCount(tree), 1);
		expandAll->click();
		panel.setProject(project, index);
		QCOMPARE(visibleRowCount(tree), 4);

		// 聚焦子树同一口径：聚焦行展开、其直接子行可见、更深不显示
		QVERIFY(panel.focusModule(QStringLiteral("top")));
		QCOMPARE(tree->topLevelItemCount(), 1);
		QVERIFY(tree->topLevelItem(0)->text(0).startsWith(QStringLiteral("top")));
		QCOMPARE(visibleRowCount(tree), 2);

		// 过滤命中枝干仍展开到匹配处（否则看不到匹配项），清空过滤回到一层
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("hierarchyFilter"));
		QVERIFY(filter);
		filter->setText(QStringLiteral("deep"));
		QCoreApplication::processEvents();
		QCOMPARE(visibleRowCount(tree), 4);
		filter->clear();
		QCoreApplication::processEvents();
		QCOMPARE(visibleRowCount(tree), 2);
		QVERIFY(!tree->topLevelItem(0)->child(0)->child(0)->isHidden());
		// 上面这句说明深层节点没被过滤掉，只是父行折叠才看不见

		// 清除聚焦也走同一默认
		panel.clearModuleFocus();
		QVERIFY(!panel.moduleFocused());
		QCOMPARE(visibleRowCount(tree), 2);
	}

	void macroAliasedInstanceShowsMacroTag() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  `RAM u_ram ();\n"
			"endmodule\n"));
		const QString ramFile = QDir(root).filePath(QStringLiteral("ram.sv"));
		writeFile(ramFile, QStringLiteral("module ram_cell;\n  leaf u_leaf ();\n endmodule\n"));
		writeFile(QDir(root).filePath(QStringLiteral("leaf.sv")),
			QStringLiteral("module leaf; endmodule\n"));
		const QString defsFile = QDir(root).filePath(QStringLiteral("defs.sv"));
		writeFile(defsFile, QStringLiteral("`define RAM ram_cell\nmodule defs; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile, ramFile,
			QDir(root).filePath(QStringLiteral("leaf.sv")), defsFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.setProject(project, index);
		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("hierarchyTree"));
		QVERIFY(tree != nullptr);
		QTreeWidgetItem *ram = tree->topLevelItem(0)->child(0);
		QVERIFY(ram != nullptr);
		// 树里仍写宏名，另加 [宏] 标记；子层按展开后的模块继续展开
		QVERIFY2(ram->text(0).contains(QStringLiteral("u_ram : RAM")), qPrintable(ram->text(0)));
		QVERIFY2(ram->text(0).contains(QStringLiteral("[宏]")), qPrintable(ram->text(0)));
		QVERIFY(!ram->text(0).contains(QStringLiteral("[未解析]")));
		QVERIFY2(ram->toolTip(0).contains(QStringLiteral("宏展开：RAM = ram_cell")),
			qPrintable(ram->toolTip(0)));
		QCOMPARE(ram->childCount(), 1);
		QVERIFY(ram->child(0)->text(0).contains(QStringLiteral("leaf")));
	}

	void filterShowsMatchingNodesAndAncestors() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  leaf u_leaf ();\n"
			"  other u_other ();\n"
			"endmodule\n"));
		const QString leafFile = QDir(root).filePath(QStringLiteral("leaf.sv"));
		writeFile(leafFile, QStringLiteral("module leaf; endmodule\n"));
		const QString otherFile = QDir(root).filePath(QStringLiteral("other.sv"));
		writeFile(otherFile, QStringLiteral("module other; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile, leafFile, otherFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(420, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);
		QTreeWidget *tree = hierarchyTree(panel);
		QVERIFY(tree);
		QTreeWidgetItem *rootItem = tree->topLevelItem(0);
		QVERIFY(rootItem);
		QVERIFY(rootItem->childCount() >= 2);
		QTreeWidgetItem *leafItem = nullptr;
		QTreeWidgetItem *otherItem = nullptr;
		for (int i = 0; i < rootItem->childCount(); ++i) {
			if (rootItem->child(i)->text(0).contains(QStringLiteral("u_leaf")))
				leafItem = rootItem->child(i);
			if (rootItem->child(i)->text(0).contains(QStringLiteral("u_other")))
				otherItem = rootItem->child(i);
		}
		QVERIFY(leafItem);
		QVERIFY(otherItem);
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("hierarchyFilter"));
		QVERIFY(filter);
		filter->setText(QStringLiteral("leaf"));
		QCoreApplication::processEvents();
		QVERIFY(!rootItem->isHidden());
		QVERIFY(!leafItem->isHidden());
		QVERIFY(otherItem->isHidden());
		QVERIFY(rootItem->isExpanded());
		filter->clear();
		QCoreApplication::processEvents();
		QVERIFY(!otherItem->isHidden());
	}

	// 命中链铺开：只显示命中行与它的祖先，并且只展开「后代里有命中」的枝干。
	// 模块树按行上看得见的名字匹配——子行的 tooltip 里带源文件路径，父行一命中，
	// 整棵子树的路径都跟着命中，看上去就像过滤时默认全展开。
	void filterExpandsHitChainOnlyNotWholeSubtree() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  mid u_mid ();\n"
			"endmodule\n"));
		const QString midFile = QDir(root).filePath(QStringLiteral("mid.sv"));
		writeFile(midFile, QStringLiteral(
			"module mid;\n"
			"  leaf u_leaf ();\n"
			"endmodule\n"));
		writeFile(QDir(root).filePath(QStringLiteral("leaf.sv")),
			QStringLiteral("module leaf; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile, midFile,
			QDir(root).filePath(QStringLiteral("leaf.sv"))};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(420, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);
		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("hierarchyTree"));
		QVERIFY(tree);
		QTreeWidgetItem *rootItem = tree->topLevelItem(0);
		QVERIFY(rootItem);
		QTreeWidgetItem *midItem = rootItem->child(0);
		QVERIFY(midItem);
		QTreeWidgetItem *leafItem = midItem->child(0);
		QVERIFY(leafItem);
		// u_mid 的例化行在 top.sv 里：tooltip 带路径，过滤 top 时它不该因此显示
		QVERIFY2(midItem->toolTip(0).contains(QStringLiteral("top.sv")),
			qPrintable(midItem->toolTip(0)));

		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("hierarchyFilter"));
		QVERIFY(filter);

		// 只命中顶层行：子行全隐藏（顶层行按默认一层本来就是展开的，不受影响）
		filter->setText(QStringLiteral("top"));
		QCoreApplication::processEvents();
		QVERIFY(!rootItem->isHidden());
		QVERIFY2(midItem->isHidden(), "子行只在 tooltip 路径里命中时不该显示");
		QVERIFY(leafItem->isHidden());
		QCOMPARE(visibleRowCount(tree), 1);

		// 命中中间行：祖先铺开到命中处，命中行自己保持折叠（子行没有命中）
		filter->setText(QStringLiteral("mid"));
		QCoreApplication::processEvents();
		QVERIFY(!rootItem->isHidden());
		QVERIFY(!midItem->isHidden());
		QVERIFY(leafItem->isHidden());
		QVERIFY(rootItem->isExpanded());
		QVERIFY2(!midItem->isExpanded(), "只自身命中的行不该被强制展开");
		QCOMPARE(visibleRowCount(tree), 2);

		// 命中最深行：整条命中链铺开
		filter->setText(QStringLiteral("leaf"));
		QCoreApplication::processEvents();
		QVERIFY(!rootItem->isHidden());
		QVERIFY(!midItem->isHidden());
		QVERIFY(!leafItem->isHidden());
		QVERIFY(rootItem->isExpanded());
		QVERIFY(midItem->isExpanded());
		QCOMPARE(visibleRowCount(tree), 3);

		// 清空过滤：全部节点回来，展开形状回到用户留下的默认一层
		filter->clear();
		QCoreApplication::processEvents();
		QVERIFY(!midItem->isHidden());
		QVERIFY(!leafItem->isHidden());
		QCOMPARE(visibleRowCount(tree), 2);
	}

	void fileModeShowsBaseNamesAndFullPathTooltip() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("rtl/top.sv"));
		writeFile(topFile, QStringLiteral("module top; endmodule\n"));
		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.setProject(project, index);
		QTreeWidget *files = panel.findChild<QTreeWidget *>(QStringLiteral("hierarchyFiles"));
		QVERIFY(files != nullptr);
		QCOMPARE(files->topLevelItemCount(), 1);
		QCOMPARE(files->topLevelItem(0)->text(0), QStringLiteral("top.sv"));
		QCOMPARE(files->topLevelItem(0)->toolTip(0), topFile);

		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("hierarchyFilter"));
		QVERIFY(filter != nullptr);
		filter->setText(QStringLiteral("rtl/"));
		QCoreApplication::processEvents();
		QVERIFY(!files->topLevelItem(0)->isHidden());

		// 默认只按文件名（含后缀）匹配：目录名不参与。
		filter->setText(QStringLiteral("rtl"));
		QCoreApplication::processEvents();
		QVERIFY2(files->topLevelItem(0)->isHidden(), "目录名不该参与默认匹配");
		// 显式写路径才按整条路径命中。
		filter->setText(QStringLiteral("rtl/top"));
		QCoreApplication::processEvents();
		QVERIFY(!files->topLevelItem(0)->isHidden());
		// 文件名（含后缀）照旧命中。
		filter->setText(QStringLiteral("top.sv"));
		QCoreApplication::processEvents();
		QVERIFY(!files->topLevelItem(0)->isHidden());
		filter->clear();
		QCoreApplication::processEvents();
		QVERIFY(!files->topLevelItem(0)->isHidden());
	}

	// 文件视图按配置项与 include 关系建树：.f 可嵌套、文件可下钻、默认只展开一层。
	void fileModeBuildsConfigAndIncludeTree() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/main.f"), QStringLiteral(
			"top.v\n"
			"-f sub.f\n"));
		writeFile(root + QStringLiteral("/sub.f"), QStringLiteral("leaf.v\n"));
		const QString topFile = QDir(root).filePath(QStringLiteral("top.v"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"`include \"inc.svh\"\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/inc.svh"), QStringLiteral("`define X 1\n"));
		const QString leafFile = QDir(root).filePath(QStringLiteral("leaf.v"));
		writeFile(leafFile, QStringLiteral("module leaf; endmodule\n"));
		writeFile(root + QStringLiteral("/demo.svedit-project"), QStringLiteral(
			"-name demo\n"
			"-f main.f\n"
			"-top top\n"));
		QString error;
		const ResolvedProject project = loadProject(
			root + QStringLiteral("/demo.svedit-project"), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.config.entries.size(), 1);
		ProjectIndex index;
		QVERIFY2(index.build(project), qPrintable(index.warnings().join(QLatin1Char('|'))));

		HierarchyPanel panel;
		panel.setProject(project, index);
		QToolButton *mode = panel.findChild<QToolButton *>(QStringLiteral("hierarchyModeButton"));
		QVERIFY(mode != nullptr);
		// 唯一文件数：top.v + inc.svh + leaf.v。
		QCOMPARE(mode->text(), QStringLiteral("文件 (3)"));
		mode->click();
		QVERIFY(panel.filesMode());
		QTreeWidget *files = panel.findChild<QTreeWidget *>(QStringLiteral("hierarchyFiles"));
		QVERIFY(files != nullptr);
		QCOMPARE(files->topLevelItemCount(), 1);
		QTreeWidgetItem *mainList = files->topLevelItem(0);
		QCOMPARE(mainList->text(0), QStringLiteral("main.f"));
		QVERIFY2(mainList->font(0).bold(), "文件列表节点用粗体区分");
		QVERIFY2(mainList->isExpanded(), "默认展开一层：顶层文件列表展开");
		QCOMPARE(mainList->childCount(), 2);
		QTreeWidgetItem *topItem = mainList->child(0);
		QCOMPARE(topItem->text(0), QStringLiteral("top.v"));
		QVERIFY2(!topItem->isExpanded(), "更深一层保持折叠");
		QCOMPARE(topItem->childCount(), 1);
		QTreeWidgetItem *incItem = topItem->child(0);
		QCOMPARE(incItem->text(0), QStringLiteral("inc.svh"));
		QVERIFY2(incItem->toolTip(0).contains(QStringLiteral("被 top.v `include（第 2 行）")),
			qPrintable(incItem->toolTip(0)));
		QTreeWidgetItem *subList = mainList->child(1);
		QCOMPARE(subList->text(0), QStringLiteral("sub.f"));
		QCOMPARE(subList->childCount(), 1);
		QCOMPARE(subList->child(0)->text(0), QStringLiteral("leaf.v"));

		// 单击文件跳转；单击文件列表切换展开；双击文件列表打开 .f。
		QSignalSpy spy(&panel, &HierarchyPanel::locationActivated);
		files->setCurrentItem(topItem);
		panel.activateCurrent();
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.first().at(0).toString(), topFile);
		QVERIFY(!subList->isExpanded());
		files->setCurrentItem(subList);
		panel.activateCurrent();
		QVERIFY(subList->isExpanded());
		QVERIFY(spy.size() == 1);
		emit files->itemDoubleClicked(subList, 0);
		QCOMPARE(spy.size(), 2);
		QCOMPARE(spy.last().at(0).toString(), QDir(root).filePath(QStringLiteral("sub.f")));

		// 过滤按名字命中 include 到的文件时保留祖先并展开到命中处。
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("hierarchyFilter"));
		QVERIFY(filter != nullptr);
		filter->setText(QStringLiteral("inc.svh"));
		QCoreApplication::processEvents();
		QVERIFY(!mainList->isHidden());
		QVERIFY(!topItem->isHidden());
		QVERIFY(topItem->isExpanded());
		QVERIFY(!incItem->isHidden());
		QVERIFY(subList->isHidden());
		filter->clear();
		QCoreApplication::processEvents();
		// 清空过滤：过滤强制展开的 top.v 折回默认，用户点开过的 sub.f 保持展开。
		QVERIFY2(subList->isExpanded(), "用户展开的 .f 在清空过滤后应保持展开");
		QVERIFY2(!topItem->isExpanded(), "没人展开过的文件行应回到默认折叠");

		// 刷新项目：文件视图也按用户留下的形状还原
		panel.setProject(project, index);
		files = panel.findChild<QTreeWidget *>(QStringLiteral("hierarchyFiles"));
		QVERIFY(files != nullptr);
		QTreeWidgetItem *mainAfter = files->topLevelItem(0);
		QVERIFY(mainAfter != nullptr);
		QVERIFY2(mainAfter->isExpanded(), "顶层文件列表默认展开");
		QVERIFY2(mainAfter->child(1)->isExpanded(), "刷新后用户展开的 sub.f 不该被折回去");
		QVERIFY2(!mainAfter->child(0)->isExpanded(), "没人展开的 top.v 应保持默认折叠");
	}

	void doubleClickAndEnterOpenModuleDefinition() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  leaf u_leaf (.a(a));\n"
			"endmodule\n"));
		const QString leafFile = QDir(root).filePath(QStringLiteral("leaf.sv"));
		writeFile(leafFile, QStringLiteral("module leaf; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.name = QStringLiteral("demo");
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile, leafFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(420, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);
		QCOMPARE(panel.rootItemCount(), 1);
		QCOMPARE(panel.fileItemCount(), 2);

		QTreeWidget *tree = hierarchyTree(panel);
		QVERIFY(tree != nullptr);
		QTreeWidgetItem *rootItem = tree->topLevelItem(0);
		QVERIFY(rootItem->childCount() > 0);
		QTreeWidgetItem *instanceItem = rootItem->child(0);
		tree->expandAll();
		QTest::qWait(20);

		QSignalSpy spy(&panel, &HierarchyPanel::locationActivated);
		tree->setCurrentItem(instanceItem);
		tree->setFocus();
		QTest::keyClick(tree, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		// Enter / 双击：打开模块定义（leaf.sv 第 1 行），而不是父模块里的例化处。
		QCOMPARE(spy.at(0).at(0).toString(), leafFile);
		QCOMPARE(spy.at(0).at(1).toInt(), 0);

		spy.clear();
		emit tree->itemDoubleClicked(instanceItem, 0);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), leafFile);
		QCOMPARE(spy.at(0).at(1).toInt(), 0);
	}

	void singleClickActivatesInstanceAndButtonsCollapseTree() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  leaf u_leaf (.a(a));\n"
			"endmodule\n"));
		const QString leafFile = QDir(root).filePath(QStringLiteral("leaf.sv"));
		writeFile(leafFile, QStringLiteral("module leaf; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.files = QStringList{topFile, leafFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(420, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);

		QTreeWidget *tree = hierarchyTree(panel);
		QVERIFY(tree != nullptr);
		QTreeWidgetItem *instanceItem = tree->topLevelItem(0)->child(0);
		QVERIFY(instanceItem != nullptr);

		QSignalSpy spy(&panel, &HierarchyPanel::locationActivated);
		const QRect rect = tree->visualItemRect(instanceItem);
		QTest::mouseClick(tree->viewport(), Qt::LeftButton, Qt::NoModifier, rect.center());
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), topFile);
		QCOMPARE(spy.at(0).at(1).toInt(), 1);

		QToolButton *expand = nullptr;
		QToolButton *collapse = nullptr;
		for (QToolButton *button : panel.findChildren<QToolButton *>()) {
			if (button->text() == QStringLiteral("全展开"))
				expand = button;
			else if (button->text() == QStringLiteral("全折叠"))
				collapse = button;
		}
		QVERIFY(expand != nullptr);
		QVERIFY(collapse != nullptr);
		expand->click();
		QVERIFY(tree->topLevelItem(0)->isExpanded());
		collapse->click();
		QVERIFY(!tree->topLevelItem(0)->isExpanded());
	}

	void statusHoverShowsProjectInfoAndTopTenWarnings() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		QString topText = QStringLiteral("module top;\n");
		for (int i = 0; i < 12; ++i)
			topText += QStringLiteral("  missing_%1 u_%1 ();\n").arg(i);
		topText += QStringLiteral("endmodule\n");
		writeFile(topFile, topText);

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile};
		ProjectIndex index;
		QVERIFY(index.build(project));
		QVERIFY(index.warnings().size() > 10);

		HierarchyPanel panel;
		panel.resize(520, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);

		QLabel *status = panel.findChild<QLabel *>(QStringLiteral("hierarchyStatus"));
		QVERIFY(status != nullptr);
		QVERIFY2(!status->wordWrap(), "项目层次底部状态应保持单行");
		QCOMPARE(status->textFormat(), Qt::RichText);
		QMenu *menu = panel.infoMenu();
		QVERIFY(menu != nullptr);
		QTest::mouseMove(status, status->rect().center());
		QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 1200);
		int listed = 0;
		bool more = false;
		for (QAction *action : menu->actions()) {
			if (action->text().startsWith(QStringLiteral("提示 ·")))
				++listed;
			if (action->text().contains(QStringLiteral("查看全部")))
				more = true;
		}
		QCOMPARE(listed, 10);
		QVERIFY2(more, "超过 10 条项目提示时应提供完整信息窗口入口");

		QSignalSpy jumpSpy(&panel, &HierarchyPanel::locationActivated);
		QAction *firstWarning = nullptr;
		for (QAction *action : menu->actions()) {
			if (action->text().startsWith(QStringLiteral("提示 ·"))) {
				firstWarning = action;
				break;
			}
		}
		QVERIFY(firstWarning != nullptr);
		QVERIFY2(firstWarning->isEnabled(), "带源文件位置的提示应可点击");
		QVERIFY(firstWarning->text().endsWith(QStringLiteral("→")));
		firstWarning->trigger();
		QCOMPARE(jumpSpy.count(), 1);
		QCOMPARE(jumpSpy.at(0).at(0).toString(), topFile);
		const int jumpedLine = jumpSpy.at(0).at(1).toInt();
		QVERIFY2(jumpedLine >= 1 && jumpedLine < 13, qPrintable(QString::number(jumpedLine)));
		menu->hide();
	}

	void projectInfoDialogDoubleClickJumpsToLocation() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  ghost u_ghost ();\n"
			"endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.config.tops = QStringList{QStringLiteral("top")};
		project.files = QStringList{topFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(520, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);

		QSignalSpy jumpSpy(&panel, &HierarchyPanel::locationActivated);
		QTimer::singleShot(100, this, [&] {
			QDialog *dialog = nullptr;
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *candidate = qobject_cast<QDialog *>(widget);
				if (candidate && candidate->objectName() == QStringLiteral("hierarchyInfoDialog")
					&& candidate->isVisible()) {
					dialog = candidate;
					break;
				}
			}
			QVERIFY(dialog != nullptr);
			auto *tree = dialog->findChild<QTreeWidget *>(
				QStringLiteral("hierarchyInfoTree"));
			QVERIFY(tree != nullptr);
			QTreeWidgetItem *target = nullptr;
			for (int i = 0; i < tree->topLevelItemCount(); ++i) {
				QTreeWidgetItem *item = tree->topLevelItem(i);
				if (!item->data(0, Qt::UserRole).toString().isEmpty()) {
					target = item;
					break;
				}
			}
			QVERIFY(target != nullptr);
			tree->setCurrentItem(target);
			// 直接触发信号，避免 offscreen 平台下合成鼠标双击的时序差异。
			tree->itemDoubleClicked(target, 0);
		});
		QVERIFY(QMetaObject::invokeMethod(&panel, "showProjectInfoDialog"));
		QCOMPARE(jumpSpy.count(), 1);
		QCOMPARE(jumpSpy.at(0).at(0).toString(), topFile);
		QCOMPARE(jumpSpy.at(0).at(1).toInt(), 1);
	}

	void projectInfoLocatesUndefinedEnvWarningsInFileList() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString listPath = QDir(root).filePath(QStringLiteral("list.f"));
		writeFile(listPath, QStringLiteral("$UNDEF_TOKEN/a.sv\n"));
		writeFile(QDir(root).filePath(QStringLiteral("a.sv")),
			QStringLiteral("module a; endmodule\n"));
		const QString projectPath = QDir(root).filePath(QStringLiteral("p.svedit-project"));
		writeFile(projectPath, QStringLiteral("-file a.sv\n-f list.f\n"));

		QString error;
		const ResolvedProject project = loadProject(projectPath, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(520, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);

		QSignalSpy jumpSpy(&panel, &HierarchyPanel::locationActivated);
		QTimer::singleShot(100, this, [&] {
			QDialog *dialog = nullptr;
			for (QWidget *widget : QApplication::topLevelWidgets()) {
				auto *candidate = qobject_cast<QDialog *>(widget);
				if (candidate && candidate->objectName() == QStringLiteral("hierarchyInfoDialog")
					&& candidate->isVisible()) {
					dialog = candidate;
					break;
				}
			}
			QVERIFY(dialog != nullptr);
			auto *tree = dialog->findChild<QTreeWidget *>(
				QStringLiteral("hierarchyInfoTree"));
			QVERIFY(tree != nullptr);
			QTreeWidgetItem *target = nullptr;
			for (int i = 0; i < tree->topLevelItemCount(); ++i) {
				QTreeWidgetItem *item = tree->topLevelItem(i);
				if (item->text(1).contains(QStringLiteral("未定义环境变量"))) {
					target = item;
					break;
				}
			}
			QVERIFY2(target != nullptr, "项目信息窗口应列出未定义环境变量");
			QCOMPARE(target->text(2), QStringLiteral("list.f:1"));
			tree->itemDoubleClicked(target, 0);
		});
		QVERIFY(QMetaObject::invokeMethod(&panel, "showProjectInfoDialog"));
		QCOMPARE(jumpSpy.count(), 1);
		QCOMPARE(jumpSpy.at(0).at(0).toString(), listPath);
		QCOMPARE(jumpSpy.at(0).at(1).toInt(), 0);
	}

	void fileListDoubleClickEmitsFile() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(topFile, QStringLiteral("module top; endmodule\n"));

		ResolvedProject project;
		project.config.baseDir = root;
		project.config.workspaceRoot = root;
		project.files = QStringList{topFile};
		ProjectIndex index;
		QVERIFY(index.build(project));

		HierarchyPanel panel;
		panel.resize(420, 320);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setProject(project, index);

		QTreeWidget *files = nullptr;
		for (QTreeWidget *tree : panel.findChildren<QTreeWidget *>()) {
			if (tree->topLevelItemCount() == 1 && tree->topLevelItem(0)->text(0).contains(QStringLiteral("top.sv")))
				files = tree;
		}
		QVERIFY(files != nullptr);
		QToolButton *mode = panel.findChild<QToolButton *>(
			QStringLiteral("hierarchyModeButton"));
		QVERIFY(mode != nullptr);
		auto *expandButton = panel.findChild<QToolButton *>(
			QStringLiteral("hierarchyExpandAll"));
		auto *filter = panel.findChild<QLineEdit *>(QStringLiteral("hierarchyFilter"));
		QVERIFY(expandButton != nullptr);
		QVERIFY(filter != nullptr);
		// 模式切换与展开/折叠/刷新在同一行，过滤框在第二行。
		QCOMPARE(mode->y(), expandButton->y());
		QVERIFY(filter->y() > mode->y());
		QVERIFY(mode->width() < mode->fontMetrics().horizontalAdvance(mode->text()) + 30);
		// 按钮显示即将切换到的模式：当前层次 → 显示“文件 (N)”。
		QCOMPARE(mode->text(), QStringLiteral("文件 (1)"));
		mode->click();
		QCOMPARE(mode->text(), QStringLiteral("模块层次"));
		QTest::qWait(10);
		QSignalSpy spy(&panel, &HierarchyPanel::locationActivated);
		QTreeWidgetItem *item = files->topLevelItem(0);
		files->setCurrentItem(item);
		files->setFocus();
		QTest::keyClick(files, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), topFile);
		QCOMPARE(spy.at(0).at(1).toInt(), 0);
		mode->click();
		QCOMPARE(mode->text(), QStringLiteral("文件 (1)"));
	}
};

QTEST_MAIN(TestHierarchyPanel)
#include "tst_hierarchy_panel.moc"
