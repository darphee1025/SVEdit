// UVM 层次面板：组件树、选中组件的端口/FIFO 列表、过滤与双击/Enter 跳转。
#include "uvm/UvmHierarchyPanel.h"
#include "uvm/UvmIndex.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QHeaderView>
#include <QLineEdit>
#include <QMenu>
#include <QSignalSpy>
#include <QToolButton>
#include <QTemporaryDir>
#include <QTreeWidget>
#include <QtTest>

using namespace svedit;
using namespace svedit::uvm;

namespace {

void writeFile(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
}

project::ResolvedProject projectWithFiles(const QString &root, const QStringList &names) {
	project::ResolvedProject project;
	project.config.baseDir = root;
	project.config.workspaceRoot = root;
	project.config.name = QStringLiteral("uvm-panel");
	for (const QString &name : names)
		project.files.append(QDir(root).filePath(name));
	return project;
}

QTreeWidgetItem *childWithText(QTreeWidgetItem *parent, const QString &text) {
	if (!parent)
		return nullptr;
	for (int i = 0; i < parent->childCount(); ++i) {
		if (parent->child(i)->text(0).contains(text))
			return parent->child(i);
	}
	return nullptr;
}

// 屏幕上真正显示出来的行数：自身没被过滤隐藏，且每一层父行都展开。
// QTreeWidgetItem::isHidden() 不含“父行折叠”这一层含义，所以判更深是否铺开必须看祖先。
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

QTreeWidgetItem *memberRow(QTreeWidget *members, const QString &name) {
	if (!members)
		return nullptr;
	for (int i = 0; i < members->topLevelItemCount(); ++i) {
		QTreeWidgetItem *group = members->topLevelItem(i);
		for (int j = 0; j < group->childCount(); ++j) {
			if (group->child(j)->text(0) == name)
				return group->child(j);
		}
	}
	return nullptr;
}

} // namespace

class TestUvmPanel : public QObject {
	Q_OBJECT

private slots:
	void showsHierarchyAndSelectedComponentMembers() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString testFile = QDir(root).filePath(QStringLiteral("test.sv"));
		writeFile(QDir(root).filePath(QStringLiteral("tb.sv")), QStringLiteral(
			"module tb; initial run_test(\"tb_test\"); endmodule\n"));
		writeFile(testFile, QStringLiteral(
			"class tb_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"));
		const QString envFile = QDir(root).filePath(QStringLiteral("env.sv"));
		writeFile(envFile, QStringLiteral(
			"class my_env extends uvm_env;\n"
			"  uvm_analysis_port #(my_item) ap;\n"
			"  uvm_tlm_analysis_fifo #(my_item) fifo;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"endclass\n"));

		const project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv"), QStringLiteral("test.sv"), QStringLiteral("env.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.resize(460, 420);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setIndex(index);
		QCOMPARE(panel.rootItemCount(), 1);
		QCOMPARE(panel.selectedClassName(), QStringLiteral("tb_test"));
		QVERIFY(panel.memberItemCount() >= 1); // 根组件的 env 句柄

		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("uvmTree"));
		QTreeWidget *members = panel.findChild<QTreeWidget *>(QStringLiteral("uvmMembers"));
		QVERIFY(tree);
		QVERIFY(members);
		QTreeWidgetItem *rootItem = tree->topLevelItem(0);
		QCOMPARE(rootItem->text(0).contains(QStringLiteral("tb_test")), true);
		QTreeWidgetItem *envItem = childWithText(rootItem, QStringLiteral("env"));
		QVERIFY(envItem);

		QSignalSpy spy(&panel, &UvmHierarchyPanel::locationActivated);
		tree->setCurrentItem(envItem);
		QCoreApplication::processEvents();
		QCOMPARE(panel.selectedClassName(), QStringLiteral("my_env"));
		QCOMPARE(panel.memberItemCount(), 2);
		QTreeWidgetItem *ap = memberRow(members, QStringLiteral("ap"));
		QTreeWidgetItem *fifo = memberRow(members, QStringLiteral("fifo"));
		QVERIFY(ap);
		QVERIFY(fifo);
		QCOMPARE(ap->text(1), QStringLiteral("端口"));
		QCOMPARE(fifo->text(1), QStringLiteral("FIFO"));
		QCOMPARE(ap->text(2), QStringLiteral("uvm_analysis_port#(my_item)"));

		tree->setFocus();
		tree->setCurrentItem(envItem);
		QTest::keyClick(tree, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), testFile);
		QCOMPARE(spy.at(0).at(1).toInt(), 3);

		spy.clear();
		members->setFocus();
		members->setCurrentItem(ap);
		QTest::keyClick(members, Qt::Key_Return);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), envFile);
		QCOMPARE(spy.at(0).at(1).toInt(), 1);
	}

	void memberScopesFilterUserAndUvmParents() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(QDir(root).filePath(QStringLiteral("tb.sv")), QStringLiteral(
			"module tb; initial run_test(\"tb_test\"); endmodule\n"));
		writeFile(QDir(root).filePath(QStringLiteral("test.sv")), QStringLiteral(
			"class tb_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"));
		// 用户父类链：my_env → mid_env → base_env → uvm_component（库）。
		writeFile(QDir(root).filePath(QStringLiteral("env.sv")), QStringLiteral(
			"class base_env extends uvm_component;\n"
			"  uvm_analysis_port #(my_item) base_ap;\n"
			"endclass\n"
			"class mid_env extends base_env;\n"
			"  uvm_analysis_port #(my_item) mid_ap;\n"
			"endclass\n"
			"class my_env extends mid_env;\n"
			"  uvm_analysis_port #(my_item) own_ap;\n"
			"endclass\n"));
		const QString uvmHome = QDir(root).filePath(QStringLiteral("uvm-src"));
		writeFile(QDir(uvmHome).filePath(QStringLiteral("uvm_component.svh")), QStringLiteral(
			"class uvm_component;\n"
			"  uvm_phase m_phase;\n"
			"  int m_children;\n"
			"endclass\n"));

		project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv"), QStringLiteral("test.sv"), QStringLiteral("env.sv"),
				QStringLiteral("uvm-src/uvm_component.svh")});
		project.config.uvmEnabled = true;
		project.config.uvmHome = uvmHome;
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.resize(520, 460);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setIndex(index);
		QCOMPARE(panel.memberScope(), UvmHierarchyPanel::MemberScope::All);

		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("uvmTree"));
		QTreeWidget *members = panel.findChild<QTreeWidget *>(QStringLiteral("uvmMembers"));
		QVERIFY(tree && members);
		QTreeWidgetItem *envItem = childWithText(tree->topLevelItem(0), QStringLiteral("env"));
		QVERIFY(envItem);
		tree->setCurrentItem(envItem);
		QCoreApplication::processEvents();

		// 全部：自身 + 用户父类 + UVM 库成员。
		QCOMPARE(panel.memberItemCount(), 5);
		QTreeWidgetItem *uvmPhase = memberRow(members, QStringLiteral("m_phase"));
		QVERIFY(uvmPhase);
		QCOMPARE(uvmPhase->foreground(1).color(), currentTheme().editor.uvmBaseClass);
		QVERIFY2(uvmPhase->toolTip(0).contains(QStringLiteral("UVM 库")),
			qPrintable(uvmPhase->toolTip(0)));
		QTreeWidgetItem *userParent = memberRow(members, QStringLiteral("base_ap"));
		QVERIFY(userParent);
		QCOMPARE(userParent->foreground(1).color(), currentTheme().editor.className);

		// 用户父类（不含 UVM）：3 条，UVM 库成员消失。
		panel.setMemberScope(UvmHierarchyPanel::MemberScope::UserParents);
		QCOMPARE(panel.memberItemCount(), 3);
		QVERIFY(memberRow(members, QStringLiteral("base_ap")));
		QVERIFY(memberRow(members, QStringLiteral("mid_ap")));
		QVERIFY(memberRow(members, QStringLiteral("own_ap")));
		QVERIFY(memberRow(members, QStringLiteral("m_phase")) == nullptr);

		// 仅当前类：1 条。
		panel.setMemberScope(UvmHierarchyPanel::MemberScope::OwnOnly);
		QCOMPARE(panel.memberItemCount(), 1);
		QVERIFY(memberRow(members, QStringLiteral("own_ap")));
		QVERIFY(memberRow(members, QStringLiteral("base_ap")) == nullptr);
	}

	void memberColumnsResizeAndHideEmitState() {
		UvmHierarchyPanel panel;
		QTreeWidget *members = panel.findChild<QTreeWidget *>(QStringLiteral("uvmMembers"));
		QVERIFY(members);
		QSignalSpy spy(&panel, &UvmHierarchyPanel::memberColumnStateChanged);
		panel.setMemberColumnState({240, 180, 90}, {QStringLiteral("type")});
		QCOMPARE(panel.memberColumnWidths().at(0), 240);
		QVERIFY(members->isColumnHidden(2));
		QVERIFY(!members->isColumnHidden(1));
		members->header()->resizeSection(0, 260);
		QVERIFY(spy.count() >= 1);
		const QList<QVariant> args = spy.last();
		const QList<int> widths = args.at(0).value<QList<int>>();
		QCOMPARE(widths.at(0), 260);
		QVERIFY(args.at(1).toStringList().contains(QStringLiteral("type")));
	}
	void filterKeepsAncestorsVisible() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb.sv"), QStringLiteral(
			"class tb_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_env extends uvm_env; endclass\n"));
		const project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.resize(420, 360);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setIndex(index);
		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("uvmTree"));
		QVERIFY(tree);
		QTreeWidgetItem *rootItem = tree->topLevelItem(0);
		QTreeWidgetItem *envItem = childWithText(rootItem, QStringLiteral("env"));
		QVERIFY(envItem);

		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("uvmFilter"));
		QVERIFY(filter);
		filter->setText(QStringLiteral("my_env"));
		QCoreApplication::processEvents();
		QVERIFY(!rootItem->isHidden());
		QVERIFY(!envItem->isHidden());
		QVERIFY(rootItem->isExpanded());

		filter->setText(QStringLiteral("no-such-component"));
		QCoreApplication::processEvents();
		QVERIFY(rootItem->isHidden());
		filter->clear();
		QCoreApplication::processEvents();
		QVERIFY(!rootItem->isHidden());
	}

	void statusIsSingleLineAndDiagnosticsHoverJump() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString broken = QDir(root).filePath(QStringLiteral("broken.sv"));
		writeFile(broken, QStringLiteral(
			"class broken_test extends uvm_test;\n"
			"  int value;\n"));
		project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("broken.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.setIndex(index);
		panel.resize(700, 420);
		panel.show();
		QTest::qWait(20);
		QLabel *status = panel.findChild<QLabel *>(QStringLiteral("uvmStatus"));
		QVERIFY(status != nullptr);
		QVERIFY2(!status->wordWrap(), "UVM 底部状态应与项目层次一样保持单行");
		QCOMPARE(status->textFormat(), Qt::RichText);

		QMenu *menu = panel.diagnosticMenu();
		QVERIFY(menu != nullptr);
		QTest::mouseMove(status, status->rect().center());
		QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 1200);
		QSignalSpy spy(&panel, &UvmHierarchyPanel::locationActivated);
		QAction *warning = nullptr;
		for (QAction *action : menu->actions()) {
			if (action->isEnabled() && action->text().contains(QStringLiteral("endclass"))) {
				warning = action;
				break;
			}
		}
		QVERIFY2(warning != nullptr, "诊断菜单应列出可选的 endclass 警告");
		warning->trigger();
		QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 1, 500);
		QCOMPARE(spy.first().at(0).toString(), broken);
		QCOMPARE(spy.first().at(1).toInt(), 0);
		menu->hide();
	}

	// UVM 层次与项目层次同一默认口径：只展开一层（不再按节点数全展开）。
	void defaultExpansionShowsOnlyOneLevel() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(QDir(root).filePath(QStringLiteral("tb.sv")), QStringLiteral(
			"module tb; initial run_test(\"tb_test\"); endmodule\n"));
		writeFile(QDir(root).filePath(QStringLiteral("test.sv")), QStringLiteral(
			"class tb_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_env extends uvm_env;\n"
			"  my_agent agent0;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    agent0 = my_agent::type_id::create(\"agent0\", this);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_agent extends uvm_agent;\n"
			"  my_drv drv;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    drv = my_drv::type_id::create(\"drv\", this);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_drv extends uvm_driver;\n"
			"endclass\n"));
		const project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv"), QStringLiteral("test.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.resize(420, 360);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		panel.setIndex(index);

		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("uvmTree"));
		QVERIFY(tree);
		QCOMPARE(tree->topLevelItemCount(), 1);
		QTreeWidgetItem *testItem = tree->topLevelItem(0);
		QTreeWidgetItem *envItem = childWithText(testItem, QStringLiteral("env"));
		QTreeWidgetItem *agentItem = childWithText(envItem, QStringLiteral("agent0"));
		QTreeWidgetItem *drvItem = childWithText(agentItem, QStringLiteral("drv"));
		QVERIFY2(envItem && agentItem && drvItem, "tb_test→env→agent0→drv 四层组件树没建出来");
		// 四层树默认只铺开 2 行：tb_test 展开、env 可见，agent0/drv 藏在折叠的父行下
		QCOMPARE(visibleRowCount(tree), 2);
		QVERIFY(testItem->isExpanded());
		QVERIFY(!envItem->isExpanded());

		// 头部“折叠/展开”按钮仍是看全貌的出口：全折叠 1 行，全展开 4 行
		QToolButton *toggle = panel.findChild<QToolButton *>(
			QStringLiteral("uvmExpandCollapseButton"));
		QVERIFY(toggle);
		QCOMPARE(toggle->text(), QStringLiteral("折叠"));
		toggle->click();
		QCOMPARE(visibleRowCount(tree), 1);
		toggle->click();
		QCOMPARE(visibleRowCount(tree), 4);

		// 过滤命中枝干展开到匹配处；清空过滤回到用户留下的形状（此处已被“展开”按钮全展开）
		QLineEdit *filter = panel.findChild<QLineEdit *>(QStringLiteral("uvmFilter"));
		QVERIFY(filter);
		filter->setText(QStringLiteral("drv"));
		QCoreApplication::processEvents();
		QCOMPARE(visibleRowCount(tree), 4);
		filter->clear();
		QCoreApplication::processEvents();
		QCOMPARE(visibleRowCount(tree), 4);
		QVERIFY(!drvItem->isHidden());   // 节点没被过滤掉，只是父行折叠才看不见

		// 刷新走同一条 setIndex：保留用户留下的展开形状（此前一律折回一层）
		panel.setIndex(index);
		QCOMPARE(visibleRowCount(tree), 4);
	}

	void expandCollapseButtonFollowsTreeState() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(QDir(root).filePath(QStringLiteral("tb.sv")), QStringLiteral(
			"module tb; initial run_test(\"tb_test\"); endmodule\n"));
		writeFile(QDir(root).filePath(QStringLiteral("test.sv")), QStringLiteral(
			"class tb_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_env extends uvm_env;\n"
			"endclass\n"));
		const project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv"), QStringLiteral("test.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.setIndex(index);
		panel.resize(520, 360);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("uvmTree"));
		QToolButton *toggle = panel.findChild<QToolButton *>(
			QStringLiteral("uvmExpandCollapseButton"));
		QVERIFY(tree && toggle);
		QVERIFY(tree->topLevelItemCount() > 0);
		QVERIFY(tree->topLevelItem(0)->isExpanded());
		QCOMPARE(toggle->text(), QStringLiteral("折叠"));

		toggle->click();
		QVERIFY(!tree->topLevelItem(0)->isExpanded());
		QCOMPARE(toggle->text(), QStringLiteral("展开"));

		toggle->click();
		QVERIFY(tree->topLevelItem(0)->isExpanded());
		QCOMPARE(toggle->text(), QStringLiteral("折叠"));
	}

	void diagnosticHoverShowsAtMostTenEntries() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		QStringList files;
		for (int i = 0; i < 12; ++i) {
			const QString name = QStringLiteral("broken%1.sv").arg(i);
			writeFile(QDir(root).filePath(name), QStringLiteral(
				"class broken%1 extends uvm_test;\n  int value;\n").arg(i));
			files << name;
		}
		const project::ResolvedProject project = projectWithFiles(root, files);
		UvmIndex index;
		QVERIFY(index.build(project));
		QVERIFY(index.diagnostics().size() > 10);

		UvmHierarchyPanel panel;
		panel.setIndex(index);
		panel.resize(700, 400);
		panel.show();
		QVERIFY(QTest::qWaitForWindowExposed(&panel));
		QLabel *status = panel.findChild<QLabel *>(QStringLiteral("uvmStatus"));
		QVERIFY(status);
		QMenu *menu = panel.diagnosticMenu();
		QVERIFY(menu);
		QTest::mouseMove(status, status->rect().center());
		QTRY_VERIFY_WITH_TIMEOUT(menu->isVisible(), 1200);
		int listed = 0;
		bool more = false;
		for (QAction *action : menu->actions()) {
			if (!action->isEnabled())
				continue;
			if (action->text().startsWith(QStringLiteral("警告 ·"))
				|| action->text().startsWith(QStringLiteral("错误 ·")))
				++listed;
			if (action->text().contains(QStringLiteral("查看全部")))
				more = true;
		}
		QCOMPARE(listed, 10);
		QVERIFY2(more, "超过 10 条时应提供完整诊断窗口入口");
		menu->hide();
	}

	void fileModeListsUserClassesExcludingLibrarySources() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString userFile = QDir(root).filePath(QStringLiteral("my_env.sv"));
		writeFile(userFile, QStringLiteral("class my_env extends uvm_env; endclass\n"));
		const QString pkgFile = QDir(root).filePath(QStringLiteral("pkg_only.sv"));
		writeFile(pkgFile, QStringLiteral("package demo_pkg;\nendpackage\n"));
		const QString libFile = QDir(root).filePath(QStringLiteral("uvm/src/uvm_component.sv"));
		writeFile(libFile, QStringLiteral("class uvm_component; endclass\n"));
		const QString libPkgFile = QDir(root).filePath(QStringLiteral("uvm/src/uvm_pkg.sv"));
		writeFile(libPkgFile, QStringLiteral("package uvm_pkg;\nendpackage\n"));
		project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("my_env.sv"), QStringLiteral("pkg_only.sv"),
				QStringLiteral("uvm/src/uvm_component.sv"), QStringLiteral("uvm/src/uvm_pkg.sv")});
		project.config.uvmEnabled = true;
		project.config.uvmHome = QDir(root).filePath(QStringLiteral("uvm"));
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.setIndex(index);
		QToolButton *mode = panel.findChild<QToolButton *>(QStringLiteral("uvmModeButton"));
		QVERIFY(mode != nullptr);
		QVERIFY(mode->isEnabled());
		mode->click();
		QVERIFY(panel.filesMode());
		// 类文件 + 只有包装包的文件各一行；UVM 库源码（类与包）都不列。
		QCOMPARE(panel.fileItemCount(), 2);
		QTreeWidget *files = panel.findChild<QTreeWidget *>(QStringLiteral("uvmFiles"));
		QVERIFY(files != nullptr);
		QCOMPARE(files->topLevelItem(0)->text(0), QStringLiteral("my_env.sv"));
		QVERIFY(files->topLevelItem(0)->toolTip(0).contains(userFile));
		QVERIFY(!files->topLevelItem(0)->toolTip(0).contains(QStringLiteral("uvm_component.sv")));
		QTreeWidgetItem *pkgItem = files->topLevelItem(1);
		QVERIFY2(pkgItem->text(0).contains(QStringLiteral("包")),
			qPrintable(pkgItem->text(0)));
		QVERIFY2(pkgItem->toolTip(0).contains(QStringLiteral("包：demo_pkg")),
			qPrintable(pkgItem->toolTip(0)));
		QVERIFY(!pkgItem->toolTip(0).contains(QStringLiteral("uvm_pkg")));

		QSignalSpy spy(&panel, &UvmHierarchyPanel::locationActivated);
		files->setCurrentItem(files->topLevelItem(0));
		panel.activateCurrent();
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.first().at(0).toString(), userFile);

		// 包行单击跳到 package 声明行；过滤框按包名也能命中。
		files->setCurrentItem(pkgItem);
		panel.activateCurrent();
		QCOMPARE(spy.size(), 2);
		QCOMPARE(spy.last().at(0).toString(), pkgFile);
		QCOMPARE(spy.last().at(1).toInt(), 0);
		auto *filter = panel.findChild<QLineEdit *>(QStringLiteral("uvmFilter"));
		QVERIFY(filter != nullptr);
		filter->setText(QStringLiteral("demo_pkg"));
		QVERIFY(!pkgItem->isHidden());
		QVERIFY(files->topLevelItem(0)->isHidden());
		filter->clear();
	}

	// 文件模式过滤：默认只按文件名（含后缀）匹配，目录名不参与；关键字带路径分隔符才按路径命中。
	// 类名 / 包名不是路径，仍可按名字过滤。
	void fileModeFilterMatchesNameUnlessNeedleHasPath() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(QDir(root).filePath(QStringLiteral("code/my_env.sv")),
			QStringLiteral("class my_env extends uvm_env; endclass\n"));
		writeFile(QDir(root).filePath(QStringLiteral("code/pkg_only.sv")),
			QStringLiteral("package demo_pkg;\nendpackage\n"));
		project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("code/my_env.sv"), QStringLiteral("code/pkg_only.sv")});
		project.config.uvmEnabled = true;
		UvmIndex index;
		QVERIFY(index.build(project));

		UvmHierarchyPanel panel;
		panel.setIndex(index);
		QToolButton *mode = panel.findChild<QToolButton *>(QStringLiteral("uvmModeButton"));
		QVERIFY(mode != nullptr);
		mode->click();
		QVERIFY(panel.filesMode());
		QTreeWidget *files = panel.findChild<QTreeWidget *>(QStringLiteral("uvmFiles"));
		QVERIFY(files != nullptr);
		QCOMPARE(files->topLevelItemCount(), 2);
		QTreeWidgetItem *classItem = nullptr;
		QTreeWidgetItem *pkgItem = nullptr;
		for (int i = 0; i < files->topLevelItemCount(); ++i) {
			const QString text = files->topLevelItem(i)->text(0);
			if (text.contains(QStringLiteral("my_env.sv")))
				classItem = files->topLevelItem(i);
			else if (text.contains(QStringLiteral("pkg_only.sv")))
				pkgItem = files->topLevelItem(i);
		}
		QVERIFY(classItem && pkgItem);

		auto *filter = panel.findChild<QLineEdit *>(QStringLiteral("uvmFilter"));
		QVERIFY(filter != nullptr);

		// 目录名不参与默认匹配
		filter->setText(QStringLiteral("code"));
		QVERIFY2(classItem->isHidden(), "目录名不该参与默认匹配");
		QVERIFY(pkgItem->isHidden());

		// 文件名（含后缀）命中
		filter->setText(QStringLiteral("my_env.sv"));
		QVERIFY(!classItem->isHidden());
		QVERIFY(pkgItem->isHidden());

		// 显式写路径才按路径命中
		filter->setText(QStringLiteral("code/pkg_only"));
		QVERIFY(classItem->isHidden());
		QVERIFY(!pkgItem->isHidden());

		// 类名 / 包名不是路径，仍可按名字过滤
		filter->setText(QStringLiteral("demo_pkg"));
		QVERIFY(classItem->isHidden());
		QVERIFY(!pkgItem->isHidden());

		filter->clear();
		QVERIFY(!classItem->isHidden());
		QVERIFY(!pkgItem->isHidden());
	}

	void clearResetsPanel() {
		UvmHierarchyPanel panel;
		QVERIFY(panel.rootItemCount() == 0);
		QVERIFY(panel.memberItemCount() == 0);
		QVERIFY(panel.selectedClassName().isEmpty());
		QTreeWidget *tree = panel.findChild<QTreeWidget *>(QStringLiteral("uvmTree"));
		QVERIFY(tree);
		panel.clear();
		QCOMPARE(tree->topLevelItemCount(), 0);
	}
};

QTEST_MAIN(TestUvmPanel)
#include "tst_uvm_panel.moc"
