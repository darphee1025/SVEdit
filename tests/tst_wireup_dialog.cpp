// 接线对话框：目标列表、新建/同名选项、请求内容与方向选择。纯控件级，用 offscreen 平台。
#include "diagram/WireUpDialog.h"

#include "project/ProjectIndex.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <QComboBox>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QTreeWidget>
#include <QtTest>

using namespace svedit;
using namespace svedit::diagram;

namespace {

WireUpScope sampleScope() {
	WireUpScope scope;
	scope.parentModule = QStringLiteral("top");
	scope.parentFile = QStringLiteral("/tmp/top.sv");

	WireUpInstance a;
	a.path = QStringList{QStringLiteral("u_a")};
	a.instanceName = QStringLiteral("u_a");
	a.moduleName = QStringLiteral("m_a");
	a.definitionFile = QStringLiteral("/tmp/a.sv");
	WireUpPort aOut;
	aOut.name = QStringLiteral("dout");
	aOut.direction = QStringLiteral("output");
	aOut.width = QStringLiteral("[7:0]");
	a.ports.append(aOut);
	scope.instances.append(a);

	WireUpInstance b;
	b.path = QStringList{QStringLiteral("u_b")};
	b.instanceName = QStringLiteral("u_b");
	b.moduleName = QStringLiteral("m_b");
	b.definitionFile = QStringLiteral("/tmp/b.sv");
	WireUpPort bIn;
	bIn.name = QStringLiteral("din");
	bIn.direction = QStringLiteral("input");
	b.ports.append(bIn);
	WireUpPort bSame;
	bSame.name = QStringLiteral("dout");
	bSame.direction = QStringLiteral("input");
	b.ports.append(bSame);
	scope.instances.append(b);

	WireUpInstance c;
	c.path = QStringList{QStringLiteral("u_c")};
	c.instanceName = QStringLiteral("u_c");
	c.moduleName = QStringLiteral("m_c");
	c.definitionFile = QStringLiteral("/tmp/c.sv");
	scope.instances.append(c);

	// 孙级：u_c 里还例化了 m_d 的 u_d —— 目标要能选到这一层
	WireUpInstance d;
	d.path = QStringList{QStringLiteral("u_c"), QStringLiteral("u_d")};
	d.instanceName = QStringLiteral("u_d");
	d.moduleName = QStringLiteral("m_d");
	d.definitionFile = QStringLiteral("/tmp/d.sv");
	WireUpPort dIn;
	dIn.name = QStringLiteral("flag");
	dIn.direction = QStringLiteral("input");
	d.ports.append(dIn);
	scope.instances.append(d);

	return scope;
}

AppSettings settings() {
	AppSettings value;
	value.theme = QStringLiteral("light");
	return value;
}

} // namespace

class TestWireUpDialog : public QObject {
	Q_OBJECT
private slots:
	// 目标下拉列出除源以外的全部实例
	void targetListsOtherBlocks() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QStringLiteral("dout"), settings());
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("wireTargetTree"));
		QVERIFY(tree);
		// 顶层只剩 u_b / u_c（源 u_a 被排除），u_c 下面挂着孙级 u_d
		QCOMPARE(tree->topLevelItemCount(), 2);
		QTreeWidgetItem *uC = tree->topLevelItem(1);
		QCOMPARE(uC->text(0), QStringLiteral("u_c（m_c）"));
		QVERIFY2(uC->childCount() == 1, "孙级实例要出现在树里");
		QCOMPARE(uC->child(0)->text(0), QStringLiteral("u_d（m_d）"));
	}

	// 端口列表第一行是「新建」，其后是已有端口，并标出同名
	void portListStartsWithCreateAndMarksSameName() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QStringLiteral("dout"), settings());
		auto *list = dialog.findChild<QListWidget *>(QStringLiteral("wireTargetPorts"));
		QVERIFY(list);
		QCOMPARE(list->count(), 3); // 新建 + din + dout
		QVERIFY(list->item(0)->text().startsWith(QStringLiteral("＋")));
		bool marked = false;
		for (int i = 1; i < list->count(); ++i) {
			if (list->item(i)->text().contains(QStringLiteral("同名已存在")))
				marked = true;
		}
		QVERIFY2(marked, "同名端口应被标出来");
	}

	// 选「新建」时 toPort 为空、带新端口名；选已有端口时 toPort 就是它
	void requestReflectsSelection() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QStringLiteral("dout"), settings());
		auto *list = dialog.findChild<QListWidget *>(QStringLiteral("wireTargetPorts"));
		QVERIFY(list);
		list->setCurrentRow(0);
		dialog.confirmForTest();
		QVector<WireUpRequest> requests = dialog.requests();
		QCOMPARE(requests.size(), 1);
		QVERIFY(requests.first().toPort.isEmpty());
		QCOMPARE(requests.first().newPortName, QStringLiteral("dout"));
	}

	// 已有端口：toPort 等于所选端口名，newPortName 为空
	void existingPortRequest() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QStringLiteral("dout"), settings());
		auto *list = dialog.findChild<QListWidget *>(QStringLiteral("wireTargetPorts"));
		QVERIFY(list);
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("wireTargetTree"));
		QVERIFY(tree);
		tree->setCurrentItem(tree->topLevelItem(0)); // u_b
		// 找到 din 那一行
		int row = -1;
		for (int i = 1; i < list->count(); ++i) {
			if (list->item(i)->data(Qt::UserRole).toString() == QStringLiteral("din"))
				row = i;
		}
		QVERIFY(row > 0);
		list->setCurrentRow(row);
		dialog.confirmForTest();
		const QVector<WireUpRequest> requests = dialog.requests();
		QCOMPARE(requests.size(), 1);
		QCOMPARE(requests.first().toPort, QStringLiteral("din"));
		QVERIFY(requests.first().newPortName.isEmpty());
	}

	// 模块级接线：出现方向下拉，默认输出侧
	void moduleLevelHasDirectionChoice() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QString(), settings());
		QCOMPARE(dialog.newSourcePortDirectionForTest(), QStringLiteral("output"));
		dialog.confirmForTest();
		const QVector<WireUpRequest> requests = dialog.requests();
		QCOMPARE(requests.size(), 1);
		QVERIFY(requests.first().fromPort.isEmpty());
		QCOMPARE(requests.first().newSourcePortDirection, QStringLiteral("output"));
	}

	// 未预填起点（大纲模块名/代码模块名入口）：源实例可选，选完能得到请求
	void unpinnedSourceLetsUserPick() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, -1, QString(), settings());
		auto *source = dialog.findChild<QComboBox *>(QStringLiteral("wireSourceInstance"));
		auto *sourcePorts = dialog.findChild<QListWidget *>(QStringLiteral("wireSourcePorts"));
		QVERIFY(source);
		QVERIFY(sourcePorts);
		QVERIFY2(source->isEnabled(), "未预填起点时源实例必须可选");
		QCOMPARE(source->count(), 3);
		// 选 u_a 当起点，源端口列表应列出 dout + 新建项
		source->setCurrentIndex(source->findData(0));
		QCOMPARE(sourcePorts->count(), 2); // 新建 + dout
		int doutRow = -1;
		for (int i = 1; i < sourcePorts->count(); ++i) {
			if (sourcePorts->item(i)->data(Qt::UserRole).toString() == QStringLiteral("dout"))
				doutRow = i;
		}
		QVERIFY(doutRow > 0);
		sourcePorts->setCurrentRow(doutRow);
		dialog.confirmForTest();
		const QVector<WireUpRequest> requests = dialog.requests();
		QCOMPARE(requests.size(), 1);
		QCOMPARE(requests.first().fromBlock, 0);
		QCOMPARE(requests.first().fromPort, QStringLiteral("dout"));
	}

	// 预填起点时源实例锁定，源端口列表禁用（画布/层次右键入口）
	void pinnedSourceIsLocked() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QStringLiteral("dout"), settings());
		auto *source = dialog.findChild<QComboBox *>(QStringLiteral("wireSourceInstance"));
		auto *sourcePorts = dialog.findChild<QListWidget *>(QStringLiteral("wireSourcePorts"));
		QVERIFY(source);
		QVERIFY(sourcePorts);
		QVERIFY2(!source->isEnabled(), "预填起点后源实例应锁定");
		QVERIFY2(!sourcePorts->isEnabled(), "预填端口后源端口应锁定");
		QCOMPARE(sourcePorts->currentItem()->data(Qt::UserRole).toString(),
			QStringLiteral("dout"));
	}

	// 「新端口方向」只管源端新建的端口：源端口已存在时整行收起，别留个点了没用的下拉
	// （实窗里它原来挂在「目标」组，看着像在设目标端新端口的方向，实际被忽略）。
	void newPortDirectionRowOnlyForNewSourcePort() {
		const WireUpScope scope = sampleScope();

		WireUpDialog newSource(scope, 0, QString(), settings());
		auto *direction = newSource.findChild<QComboBox *>(
			QStringLiteral("wireNewPortDirection"));
		QVERIFY(direction);
		QVERIFY2(direction->isVisibleTo(&newSource),
			"源端口是「＋ 新建端口」时必须能选方向");
		QCOMPARE(direction->currentData().toString(), QStringLiteral("output"));

		WireUpDialog existingPort(scope, 0, QStringLiteral("dout"), settings());
		auto *hidden = existingPort.findChild<QComboBox *>(
			QStringLiteral("wireNewPortDirection"));
		QVERIFY(hidden);
		QVERIFY2(!hidden->isVisibleTo(&existingPort),
			"源端口已存在时不应出现「新端口方向」");
	}

	// 实例多时靠搜索收窄：命中模块名时保留该节点与祖先，计数同步
	void targetSearchNarrowsTree() {
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QStringLiteral("dout"), settings());
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("wireTargetTree"));
		auto *search = dialog.findChild<QLineEdit *>(QStringLiteral("wireTargetSearch"));
		auto *count = dialog.findChild<QLabel *>(QStringLiteral("wireTargetCount"));
		QVERIFY(tree && search && count);
		// u_a 当源：目标树里有 u_b、u_c、u_c.u_d 三个
		QVERIFY(count->text().contains(QStringLiteral("3")));

		// 搜索有 150ms 防抖：等它真的过滤完
		search->setText(QStringLiteral("m_d"));
		QTRY_VERIFY_WITH_TIMEOUT(tree->topLevelItem(0)->isHidden(), 2000);
		QVERIFY2(!tree->topLevelItem(1)->isHidden(), "命中项所在的祖先要保留");
		QVERIFY2(!tree->topLevelItem(1)->child(0)->isHidden(), "命中的孙级节点要显示");
		QVERIFY(count->text().contains(QStringLiteral("1")));

		search->clear();
		QTRY_VERIFY_WITH_TIMEOUT(!tree->topLevelItem(0)->isHidden()
			&& !tree->topLevelItem(1)->isHidden(), 2000);
	}

	// 大设计：先只给第一层，展开节点时按需加载下一层（懒加载）
	void lazyChildrenLoadOnExpand() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		auto write = [](const QString &path, const QString &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
				return false;
			return file.write(text.toUtf8()) >= 0;
		};
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		const QString cFile = QDir(dir.path()).filePath(QStringLiteral("c.sv"));
		const QString dFile = QDir(dir.path()).filePath(QStringLiteral("d.sv"));
		const QString aFile = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		QVERIFY(write(aFile, QStringLiteral(
			"module m_a(input logic clk);\nendmodule\n")));
		QVERIFY(write(topFile, QStringLiteral(
			"module top(input logic clk);\n"
			"  m_a u_a (.clk(clk));\n  m_c u_c (.clk(clk));\nendmodule\n")));
		QVERIFY(write(cFile, QStringLiteral(
			"module m_c(input logic clk);\n"
			"  m_d u_d (.clk(clk));\n  m_d u_e (.clk(clk));\nendmodule\n")));
		QVERIFY(write(dFile, QStringLiteral(
			"module m_d(input logic clk, input logic flag);\nendmodule\n")));

		project::ResolvedProject resolved;
		resolved.config.baseDir = dir.path();
		resolved.config.workspaceRoot = dir.path();
		resolved.config.tops = QStringList{QStringLiteral("top")};
		resolved.files = QStringList{topFile, aFile, cFile, dFile};
		project::ProjectIndex index;
		QVERIFY(index.build(resolved));

		// 预算 1：只展开第一层，第二层交给懒加载
		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			QString(), QString(), 1);
		QVERIFY(scope.isValid());
		QVERIFY(scope.hasLazyChildren);
		QCOMPARE(scope.instances.size(), 2); // 只有第一层（u_a、u_c）

		WireUpDialog dialog(scope, 0, QString(), settings());
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("wireTargetTree"));
		QVERIFY(tree);
		// 源 u_a 被排除，只剩 u_c；它此刻带着占位子行，展开后换成真正的两个子实例
		QCOMPARE(tree->topLevelItemCount(), 1);
		QTreeWidgetItem *node = tree->topLevelItem(0);
		QVERIFY(node->text(0).contains(QStringLiteral("u_c")));
		QCOMPARE(node->childCount(), 1);
		node->setExpanded(true);
		QTRY_COMPARE(node->childCount(), 2);
		QVERIFY(node->child(0)->text(0).contains(QStringLiteral("u_d")));
	}

	// 懒加载 + 搜索：已加载的部分没命中时，自动补加载一层再找
	void searchLoadsOneMoreLevelWhenNothingMatches() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		auto write = [](const QString &path, const QString &text) {
			QFile file(path);
			if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
				return false;
			return file.write(text.toUtf8()) >= 0;
		};
		const QString topFile = QDir(dir.path()).filePath(QStringLiteral("top.sv"));
		const QString aFile = QDir(dir.path()).filePath(QStringLiteral("a.sv"));
		const QString cFile = QDir(dir.path()).filePath(QStringLiteral("c.sv"));
		const QString dFile = QDir(dir.path()).filePath(QStringLiteral("d.sv"));
		QVERIFY(write(aFile, QStringLiteral("module m_a(input logic clk);\nendmodule\n")));
		QVERIFY(write(topFile, QStringLiteral(
			"module top(input logic clk);\n"
			"  m_a u_a (.clk(clk));\n  m_c u_c (.clk(clk));\nendmodule\n")));
		QVERIFY(write(cFile, QStringLiteral(
			"module m_c(input logic clk);\n  m_d u_deep (.clk(clk));\nendmodule\n")));
		QVERIFY(write(dFile, QStringLiteral(
			"module m_d(input logic clk, input logic flag);\nendmodule\n")));

		project::ResolvedProject resolved;
		resolved.config.baseDir = dir.path();
		resolved.config.workspaceRoot = dir.path();
		resolved.config.tops = QStringList{QStringLiteral("top")};
		resolved.files = QStringList{topFile, aFile, cFile, dFile};
		project::ProjectIndex index;
		QVERIFY(index.build(resolved));

		const WireUpScope scope = buildWireUpScope(QStringLiteral("top"), index,
			QString(), QString(), 1);
		QVERIFY(scope.hasLazyChildren);
		WireUpDialog dialog(scope, 0, QString(), settings());
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("wireTargetTree"));
		auto *search = dialog.findChild<QLineEdit *>(QStringLiteral("wireTargetSearch"));
		QVERIFY(tree && search);
		QTreeWidgetItem *node = tree->topLevelItem(0);
		QVERIFY(node->text(0).contains(QStringLiteral("u_c")));

		// u_deep 还没加载；搜索命中不了，过滤器会补加载一层把它带出来
		search->setText(QStringLiteral("u_deep"));
		// 一开始只有一个占位子行；等过滤器补加载后，子项才是真的 u_deep
		QTRY_VERIFY_WITH_TIMEOUT(node->childCount() == 1
			&& node->child(0)->text(0).contains(QStringLiteral("u_deep")), 3000);
		QVERIFY(!node->isHidden());
		QVERIFY(!node->child(0)->isHidden());
		QVERIFY(node->child(0)->text(0).contains(QStringLiteral("u_deep")));
	}

	// 截图（SVEDIT_WIREUP_PNG 指定路径时才写），供人工核对
	void renderScreenshot() {
		const QString path = qEnvironmentVariable("SVEDIT_WIREUP_PNG");
		if (path.isEmpty())
			QSKIP("未指定 SVEDIT_WIREUP_PNG");
		const WireUpScope scope = sampleScope();
		WireUpDialog dialog(scope, 0, QStringLiteral("dout"), settings());
		dialog.show();
		QTest::qWait(120);
		auto *label = dialog.findChild<QLabel *>(QStringLiteral("wireSource"));
		QVERIFY(label);
		// 起点标签必须完整可见（曾被布局压扁）
		QVERIFY2(label->geometry().top() >= 0 && label->height() >= 14,
			qPrintable(QStringLiteral("起点标签被压扁：%1x%2@%3")
				.arg(label->width()).arg(label->height()).arg(label->geometry().top())));
		const QPixmap shot = dialog.grab();
		QVERIFY(!shot.isNull());
		QVERIFY2(shot.save(path), qPrintable(path));
	}
};

QTEST_MAIN(TestWireUpDialog)
#include "tst_wireup_dialog.moc"
