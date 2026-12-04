// 项目层次索引：跨文件模块解析、tops/自动顶层、缺模块、重复定义与环。
#include "project/ProjectIndex.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit::project;

namespace {

void writeFile(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
}

ResolvedProject projectWithFiles(const QString &root, const QStringList &names,
	const QStringList &tops) {
	ResolvedProject project;
	project.config.filePath = root + QStringLiteral("/test.svedit-project");
	project.config.projectDir = root;
	project.config.baseDir = root;
	project.config.workspaceRoot = root;
	project.config.name = QStringLiteral("test");
	project.config.tops = tops;
	for (const QString &name : names)
		project.files.append(QDir(root).filePath(name));
	return project;
}

const HierarchyNode *childNamed(const HierarchyNode &parent, const QString &instanceName) {
	for (const HierarchyNode &child : parent.children) {
		if (child.instanceName == instanceName)
			return &child;
	}
	return nullptr;
}

} // namespace

class TestProjectIndex : public QObject {
	Q_OBJECT

private slots:
	void buildsHierarchyAcrossFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top;\n"
			"  mid u_mid (.a(a));\n"
			"  leaf u_leaf (.a(a));\n"
			"  missing_mod u_missing (.a(a));\n"
			"  cyc_a u_cyc (.a(a));\n"
			"  dup u_dup (.a(a));\n"
			"  generate if (1) begin : g\n"
			"    leaf u_gen (.a(a));\n"
			"  end endgenerate\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/mid.sv"), QStringLiteral(
			"module mid;\n"
			"  leaf u_leaf1 (.a(a));\n"
			"  leaf #(.W(8)) u_leaf2 (.a(a)), u_leaf3 (.a(a));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral("module leaf; endmodule\n"));
		writeFile(root + QStringLiteral("/cyc_a.sv"), QStringLiteral(
			"module cyc_a; cyc_b u_b (.a(a)); endmodule\n"));
		writeFile(root + QStringLiteral("/cyc_b.sv"), QStringLiteral(
			"module cyc_b; cyc_a u_a (.a(a)); endmodule\n"));
		writeFile(root + QStringLiteral("/dup1.sv"), QStringLiteral("module dup; endmodule\n"));
		writeFile(root + QStringLiteral("/dup2.sv"), QStringLiteral("module dup; endmodule\n"));

		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("mid.sv"), QStringLiteral("leaf.sv"),
				QStringLiteral("cyc_a.sv"), QStringLiteral("cyc_b.sv"),
				QStringLiteral("dup1.sv"), QStringLiteral("dup2.sv")},
			{QStringLiteral("top")});
		ProjectIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.fileCount(), 7);
		QCOMPARE(index.parsedFileCount(), 7);
		QCOMPARE(index.moduleCount(), 6); // top/mid/leaf/cyc_a/cyc_b/dup
		QCOMPARE(index.duplicateCount(), 1);
		QCOMPARE(index.roots().size(), 1);

		const HierarchyNode &top = index.roots().first();
		QCOMPARE(top.moduleName, QStringLiteral("top"));
		QCOMPARE(top.definitionFile, QDir(root).filePath(QStringLiteral("top.sv")));
		QCOMPARE(top.children.size(), 6);

		const HierarchyNode *mid = childNamed(top, QStringLiteral("u_mid"));
		QVERIFY(mid != nullptr);
		QCOMPARE(mid->moduleName, QStringLiteral("mid"));
		QCOMPARE(mid->instanceFile, QDir(root).filePath(QStringLiteral("top.sv")));
		QCOMPARE(mid->instanceLine, 1);
		QCOMPARE(mid->definitionFile, QDir(root).filePath(QStringLiteral("mid.sv")));
		QCOMPARE(mid->children.size(), 3);

		const HierarchyNode *missing = childNamed(top, QStringLiteral("u_missing"));
		QVERIFY(missing != nullptr);
		QVERIFY(missing->unresolved);
		QVERIFY(missing->definitionFile.isEmpty());

		const HierarchyNode *cycle = childNamed(top, QStringLiteral("u_cyc"));
		QVERIFY(cycle != nullptr);
		QVERIFY(childNamed(*cycle, QStringLiteral("u_b")) != nullptr);
		const HierarchyNode *cycleBack = childNamed(*childNamed(*cycle, QStringLiteral("u_b")),
			QStringLiteral("u_a"));
		QVERIFY(cycleBack != nullptr);
		QVERIFY(cycleBack->cycle);

		const HierarchyNode *dup = childNamed(top, QStringLiteral("u_dup"));
		QVERIFY(dup != nullptr);
		QVERIFY(dup->duplicateDefinition);
		QCOMPARE(dup->definitionFile, QDir(root).filePath(QStringLiteral("dup1.sv")));

		const HierarchyNode *generated = childNamed(top, QStringLiteral("u_gen"));
		QVERIFY(generated != nullptr);
		QVERIFY(generated->inGenerate);
		QCOMPARE(index.unresolvedCount(), 1);
		QCOMPARE(index.instanceCount(), 11);
	}

	void autoTopUsesModulesThatAreNotInstantiated() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top; leaf u_leaf (.a(a)); endmodule\n"));
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral("module leaf; endmodule\n"));
		writeFile(root + QStringLiteral("/spare.sv"), QStringLiteral("module spare; endmodule\n"));

		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("leaf.sv"), QStringLiteral("spare.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.roots().size(), 2);
		QStringList roots;
		for (const HierarchyNode &node : index.roots())
			roots << node.moduleName;
		QCOMPARE(roots, QStringList({QStringLiteral("top"), QStringLiteral("spare")}));
	}

	void realProjectFileListIfAvailable() {
		// 本机真实工程回归：私有工程路径不进仓库，按需在环境变量里给出。
		const QString fileList = qEnvironmentVariable("SVEDIT_REAL_FILELIST");
		const QString top = qEnvironmentVariable("SVEDIT_REAL_TOP");
		if (fileList.isEmpty() || top.isEmpty() || !QFile::exists(fileList))
			QSKIP("未设置 SVEDIT_REAL_FILELIST / SVEDIT_REAL_TOP，跳过真实工程用例");
		const QString baseDir = qEnvironmentVariable("SVEDIT_REAL_BASEDIR",
			QFileInfo(fileList).absolutePath());
		QString error;
		ResolvedProject project = loadFileListProject(fileList, baseDir, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(project.files.size(), 38);
		QCOMPARE(project.missingFiles.size(), 0);
		project.config.tops = QStringList{top};

		ProjectIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.moduleCount(), 38);
		QCOMPARE(index.roots().size(), 1);
		QCOMPARE(index.roots().first().moduleName, top);
		QCOMPARE(index.roots().first().children.size(), 11);
		QCOMPARE(index.unresolvedCount(), 0);
		QVERIFY(index.instanceCount() > 300);
	}

	// 全项目枚举元素汇总（含 package），供补全使用。
	void aggregatesEnumMembersAcrossUnits() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb_base.sv"), QStringLiteral(
			"package tb_base;\n"
			"  typedef enum {L_NORMAL, L_FRMBG, L_BERST} ck_lineMode_e;\n"
			"endpackage\n"));
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top;\n"
			"  typedef enum {A_STATE, B_STATE} mode_e;\n"
			"endmodule\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb_base.sv"), QStringLiteral("top.sv")}, {QStringLiteral("top")});
		ProjectIndex index;
		QVERIFY(index.build(project));
		const QStringList &members = index.enumMembers();
		QVERIFY2(members.contains(QStringLiteral("L_FRMBG")), "package 枚举元素应汇总");
		QVERIFY(members.contains(QStringLiteral("A_STATE")));
		QVERIFY(members.contains(QStringLiteral("B_STATE")));
	}

	void indexesSourceMacrosAndCommandLineDefines() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/defs.sv"), QStringLiteral(
			"`define WIDTH 16\n"
			"`define NOPARAM\n"
			"module defs; endmodule\n"));
		ResolvedProject project = projectWithFiles(root, {QStringLiteral("defs.sv")},
			{QStringLiteral("defs")});
		project.defines = QStringList{QStringLiteral("SIM=1"), QStringLiteral("EXTRA")};

		ProjectIndex index;
		QVERIFY(index.build(project));

		const QVector<ProjectIndex::MacroDefinition> width = index.macros(QStringLiteral("WIDTH"));
		QCOMPARE(width.size(), 1);
		QCOMPARE(width.first().value, QStringLiteral("16"));
		QCOMPARE(width.first().line, 0);
		QVERIFY(width.first().file.endsWith(QStringLiteral("defs.sv")));

		QCOMPARE(index.macros(QStringLiteral("NOPARAM")).size(), 1);
		QVERIFY(index.macros(QStringLiteral("NOPARAM")).first().value.isEmpty());

		const QVector<ProjectIndex::MacroDefinition> sim = index.macros(QStringLiteral("SIM"));
		QCOMPARE(sim.size(), 1);
		QCOMPARE(sim.first().value, QStringLiteral("1"));
		QVERIFY(sim.first().file.isEmpty());
		QCOMPARE(sim.first().line, -1);

		QCOMPARE(index.macros(QStringLiteral("EXTRA")).size(), 1);
		QVERIFY(index.macros(QStringLiteral("EXTRA")).first().value.isEmpty());
	}

	// 实例位置写的是 `define 宏（宏值才是模块名）：层次要按展开名解析，但树里仍显示宏名。
	void resolvesMacroAliasedModuleInstances() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		// 宏定义文件排在最后：别名归一发生在全部文件索引完之后，不该依赖文件顺序。
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top;\n"
			"  `SOC_BLK_RAM u_ram (.a(a));\n"
			"  `CHAIN_A u_chain (.a(a));\n"
			"  `SHADOW u_lit (.a(a));\n"
			"  `WIDE u_wide (.a(a));\n"
			"  `GOTO u_gone (.a(a));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/bf1ram.sv"), QStringLiteral(
			"module bf1ram(input clk, input [3:0] d);\n"
			"  leaf u_cell (.a(a));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral("module leaf; endmodule\n"));
		writeFile(root + QStringLiteral("/shadow.sv"), QStringLiteral(
			"module SHADOW; leaf u_from_literal (.a(a)); endmodule\n"
			"module shadow; spare u_from_macro (.a(a)); endmodule\n"));
		writeFile(root + QStringLiteral("/spare.sv"), QStringLiteral("module spare; endmodule\n"));
		writeFile(root + QStringLiteral("/defs.sv"), QStringLiteral(
			"`define SOC_BLK_RAM bf1ram\n"
			"`define CHAIN_A CHAIN_B\n"
			"`define CHAIN_B leaf\n"
			"`define SHADOW shadow\n"
			"`define FUNC(x) leaf\n"
			"`define WIDE leaf [3:0]\n"
			"`define GOTO ghost_mod\n"
			"module defs; endmodule\n"));

		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("bf1ram.sv"), QStringLiteral("leaf.sv"),
				QStringLiteral("shadow.sv"), QStringLiteral("spare.sv"), QStringLiteral("defs.sv")},
			{QStringLiteral("top")});
		ProjectIndex index;
		QVERIFY(index.build(project));

		const HierarchyNode &top = index.roots().first();
		QCOMPARE(top.children.size(), 5);

		// 宏名实例：按 bf1ram 解析，显示名仍是宏名，子层继续展开
		const HierarchyNode *ram = childNamed(top, QStringLiteral("u_ram"));
		QVERIFY(ram);
		QVERIFY2(!ram->unresolved, qPrintable(ram->note));
		QCOMPARE(ram->moduleName, QStringLiteral("SOC_BLK_RAM"));
		QCOMPARE(ram->resolvedModule, QStringLiteral("bf1ram"));
		QVERIFY(ram->definitionFile.endsWith(QStringLiteral("bf1ram.sv")));
		QVERIFY(childNamed(*ram, QStringLiteral("u_cell")));
		// 按宏名查定义/端口方向的入口一并走展开名（模块图与追踪共用这些访问器）
		QCOMPARE(index.definitions(QStringLiteral("SOC_BLK_RAM")).size(), 1);
		QCOMPARE(index.portDirection(QStringLiteral("SOC_BLK_RAM"), QStringLiteral("clk")),
			QStringLiteral("input"));
		// moduleUnit：宏名与真模块名取到同一条选定定义（模块图子块、AUTOINST 用它）
		const ProjectIndex::ParsedUnit *byMacro = index.moduleUnit(QStringLiteral("SOC_BLK_RAM"));
		QVERIFY(byMacro != nullptr);
		QCOMPARE(byMacro->unit.name, QStringLiteral("bf1ram"));
		QVERIFY2(byMacro->file.endsWith(QStringLiteral("bf1ram.sv")), qPrintable(byMacro->file));
		QCOMPARE(index.moduleUnit(QStringLiteral("bf1ram"))->unit.name,
			QStringLiteral("bf1ram"));
		// 宏体不是单个标识符 / 名字根本不是模块：不给单元，交由调用方按「未解析」处理
		QVERIFY(index.moduleUnit(QStringLiteral("WIDE")) == nullptr);
		QVERIFY(index.moduleUnit(QStringLiteral("ghost_mod")) == nullptr);

		// 链式宏：A→B→leaf
		const HierarchyNode *chain = childNamed(top, QStringLiteral("u_chain"));
		QVERIFY(chain);
		QVERIFY2(!chain->unresolved, qPrintable(chain->note));
		QCOMPARE(chain->resolvedModule, QStringLiteral("leaf"));

		// 宏名本身也是真模块名：按字面走，不抢真模块
		const HierarchyNode *lit = childNamed(top, QStringLiteral("u_lit"));
		QVERIFY(lit);
		QVERIFY2(!lit->unresolved, qPrintable(lit->note));
		QCOMPARE(lit->moduleName, QStringLiteral("SHADOW"));
		QVERIFY2(lit->resolvedModule.isEmpty(), qPrintable(lit->resolvedModule));
		QVERIFY(childNamed(*lit, QStringLiteral("u_from_literal")));

		// 宏体不是单个标识符：宁可不展开，保持未解析
		const HierarchyNode *wide = childNamed(top, QStringLiteral("u_wide"));
		QVERIFY(wide);
		QVERIFY(wide->unresolved);
		QVERIFY(wide->resolvedModule.isEmpty());

		// 宏展开出的模块也不在工程里：警告要同时点名宏名与展开名
		const HierarchyNode *gone = childNamed(top, QStringLiteral("u_gone"));
		QVERIFY(gone);
		QVERIFY(gone->unresolved);
		QVERIFY2(gone->note == QStringLiteral("未找到模块 GOTO 的定义（宏展开为 ghost_mod）"),
			qPrintable(gone->note));
		QVERIFY2(index.warnings().join(QLatin1Char('|')).contains(
			QStringLiteral("未找到模块 GOTO 的定义（宏展开为 ghost_mod）")),
			qPrintable(index.warnings().join(QLatin1Char('|'))));
		QCOMPARE(index.unresolvedCount(), 2);
		// 函数式宏不做别名
		QCOMPARE(index.resolvedModuleName(QStringLiteral("FUNC")), QStringLiteral("FUNC"));
	}

	// 同名模块重复定义：所有「这个名字指哪个单元」的查表都指向索引选定的那一条。
	void moduleUnitPicksTheChosenDuplicateDefinition() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top;\n"
			"  dup u_dup (.a(a));\n"
			"endmodule\n"));
		// 两份同名定义，端口不同：第一份是被选定的一条（与层次树/跳转/模块图同一约定）。
		writeFile(root + QStringLiteral("/dup_first.sv"), QStringLiteral(
			"module dup(input a, output p_first);\nendmodule\n"));
		writeFile(root + QStringLiteral("/dup_second.sv"), QStringLiteral(
			"module dup(input a, output p_second);\nendmodule\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("dup_first.sv"),
				QStringLiteral("dup_second.sv")},
			{QStringLiteral("top")});
		ProjectIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.definitions(QStringLiteral("dup")).size(), 2);

		const ProjectIndex::ParsedUnit *unit = index.moduleUnit(QStringLiteral("dup"));
		QVERIFY(unit != nullptr);
		QCOMPARE(unit->unit.ports.size(), 2);
		const QString portNames = unit->unit.ports.at(0).name + QLatin1Char(',')
			+ unit->unit.ports.at(1).name;
		QVERIFY2(portNames.contains(QStringLiteral("p_first")), qPrintable(portNames));
		QVERIFY2(!portNames.contains(QStringLiteral("p_second")),
			"moduleUnit 必须返回 definitions().first() 那条单元");
		QCOMPARE(unit->file, index.definitionFile(QStringLiteral("dup")));
		QCOMPARE(unit->unit.line, index.definitionLine(QStringLiteral("dup")));
		// 端口方向表也来自同一条定义
		QCOMPARE(index.portDirection(QStringLiteral("dup"), QStringLiteral("p_first")),
			QStringLiteral("output"));
		QVERIFY(index.portDirection(QStringLiteral("dup"), QStringLiteral("p_second")).isEmpty());
		QCOMPARE(index.duplicateCount(), 1);
	}

	// 只被宏名实例化过的模块，不能再冒成额外顶层。
	void macroInstantiatedModuleIsNotATop() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"`define RAM ram_cell\n"
			"module top; `RAM u_ram (.a(a)); endmodule\n"));
		writeFile(root + QStringLiteral("/ram.sv"), QStringLiteral("module ram_cell; endmodule\n"));

		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("ram.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(project));
		QStringList roots;
		for (const HierarchyNode &node : index.roots())
			roots << node.moduleName;
		QCOMPARE(roots, QStringList{QStringLiteral("top")});
	}

	void missingTopIsReported() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/leaf.sv"), QStringLiteral("module leaf; endmodule\n"));
		const ResolvedProject project = projectWithFiles(root, {QStringLiteral("leaf.sv")},
			{QStringLiteral("not_there")});
		ProjectIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.roots().size(), 1);
		QVERIFY(index.roots().first().unresolved);
		QCOMPARE(index.unresolvedCount(), 1);
		QVERIFY(index.warnings().join(QLatin1Char('|')).contains(QStringLiteral("not_there")));
	}
	void warningsCarrySourceLocation() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = root + QStringLiteral("/top.sv");
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  ghost u_ghost ();\n"
			"  `include \"missing.svh\"\n"
			"endmodule\n"));
		const ResolvedProject project = projectWithFiles(root, {QStringLiteral("top.sv")},
			{QStringLiteral("top")});
		ProjectIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.warningDetails().size(), index.warnings().size());
		bool foundInstance = false;
		bool foundInclude = false;
		for (const ProjectIndex::Warning &warning : index.warningDetails()) {
			if (warning.message.contains(QStringLiteral("ghost"))) {
				foundInstance = true;
				QCOMPARE(warning.file, topFile);
				QCOMPARE(warning.line, 1);
			}
			if (warning.message.contains(QStringLiteral("include 未找到"))) {
				foundInclude = true;
				QCOMPARE(warning.file, topFile);
				QCOMPARE(warning.line, 2);
				QCOMPARE(warning.origin, QStringLiteral("preprocess"));
				QCOMPARE(warning.code, QStringLiteral("preprocess.include-missing"));
			}
		}
		QVERIFY2(foundInstance, "未找到模块的提示应携带实例所在文件与行");
		QVERIFY2(foundInclude, "include 提示应保留结构化文件与行号");
	}

	void includeWarningsBelongToIncludedFile() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString topFile = root + QStringLiteral("/top.sv");
		const QString incFile = root + QStringLiteral("/inc.svh");
		writeFile(topFile, QStringLiteral(
			"module top;\n"
			"  `include \"inc.svh\"\n"
			"endmodule\n"));
		writeFile(incFile, QStringLiteral(
			"`include \"missing_deep.svh\"\n"));
		const ResolvedProject project = projectWithFiles(root, {QStringLiteral("top.sv")},
			{QStringLiteral("top")});
		ProjectIndex index;
		QVERIFY(index.build(project));
		bool found = false;
		int matches = 0;
		for (const ProjectIndex::Warning &warning : index.warningDetails()) {
			if (!warning.message.contains(QStringLiteral("missing_deep")))
				continue;
			++matches;
			found = true;
			QCOMPARE(warning.file, incFile);
			QCOMPARE(warning.line, 0);
			QCOMPARE(warning.origin, QStringLiteral("preprocess"));
			QCOMPARE(warning.code, QStringLiteral("preprocess.include-missing"));
			QCOMPARE(warning.message,
				QStringLiteral("inc.svh: 第 1 行：include 未找到：missing_deep.svh"));
		}
		QCOMPARE(matches, 1);
		QVERIFY2(found, "被 include 文件的提示应归属到该 include 文件");
	}

	void evaluatesConditionalBranches() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"`define USE_B\n"
			"module top;\n"
			"`ifdef USE_B\n"
			"  mod_b u_b ();\n"
			"`else\n"
			"  mod_a u_a ();\n"
			"`endif\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/mod_a.sv"), QStringLiteral("module mod_a; endmodule\n"));
		writeFile(root + QStringLiteral("/mod_b.sv"), QStringLiteral("module mod_b; endmodule\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("mod_a.sv"), QStringLiteral("mod_b.sv")}, {});

		ProjectIndex enabled;
		QVERIFY(enabled.build(project, true));
		const svedit::hdl::HdlUnit *top = nullptr;
		for (const ProjectIndex::ParsedUnit &unit : enabled.parsedUnits()) {
			if (unit.unit.name == QStringLiteral("top"))
				top = &unit.unit;
		}
		QVERIFY(top != nullptr);
		QCOMPARE(top->instances.size(), 1);
		QCOMPARE(top->instances.first().instanceName, QStringLiteral("u_b"));

		ProjectIndex disabled;
		QVERIFY(disabled.build(project, false));
		for (const ProjectIndex::ParsedUnit &unit : disabled.parsedUnits()) {
			if (unit.unit.name == QStringLiteral("top"))
				top = &unit.unit;
		}
		QVERIFY(top != nullptr);
		QCOMPARE(top->instances.size(), 2);
	}

	// 跨文件源宏按 .f 顺序向后继承（与仿真器一致）：defs.v 在 gated.sv 之前时
	// `ifdef SIM 激活；反过来（gated.sv 在前）不回溯激活。
	void inheritsSourceDefineFromEarlierFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/defs.v"), QStringLiteral("`define SIM\n"));
		writeFile(root + QStringLiteral("/gated.sv"), QStringLiteral(
			"`ifdef SIM\n"
			"module gated; endmodule\n"
			"`endif\n"));

		const ResolvedProject forward = projectWithFiles(root,
			{QStringLiteral("defs.v"), QStringLiteral("gated.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(forward, true));
		QVERIFY2(index.macroValuesByName().contains(QStringLiteral("SIM")),
			"源文件宏应进入全工程宏表");
		QVERIFY2(!index.definitions(QStringLiteral("gated")).isEmpty(),
			"前面文件的 `define 应激活后面文件的 `ifdef 分支");

		const ResolvedProject backward = projectWithFiles(root,
			{QStringLiteral("gated.sv"), QStringLiteral("defs.v")}, {});
		ProjectIndex reversed;
		QVERIFY(reversed.build(backward, true));
		QVERIFY(reversed.macroValuesByName().contains(QStringLiteral("SIM")));
		QVERIFY2(reversed.definitions(QStringLiteral("gated")).isEmpty(),
			"后面文件的 `define 不回溯激活前面的文件");
	}

	// 条件 include 与显式文件共用同一条编译流：前面文件的宏能让后面文件里的
	// `ifdef 展开 include，被包含文件随即进入索引（xact 这类工程结构）。
	void conditionalIncludeFollowsEarlierSourceDefine() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/defs.v"), QStringLiteral("`define SIM\n"));
		writeFile(root + QStringLiteral("/outer.sv"), QStringLiteral(
			"`ifdef SIM\n"
			"`include \"gated.sv\"\n"
			"`endif\n"));
		writeFile(root + QStringLiteral("/gated.sv"), QStringLiteral(
			"module gated; endmodule\n"));

		const ResolvedProject forward = projectWithFiles(root,
			{QStringLiteral("defs.v"), QStringLiteral("outer.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(forward, true));
		QVERIFY2(!index.definitions(QStringLiteral("gated")).isEmpty(),
			"前面文件的宏应激活后面文件里的条件 include");
		QVERIFY(index.indexedFiles().contains(QDir(root).filePath(
			QStringLiteral("gated.sv"))));

		const ResolvedProject backward = projectWithFiles(root,
			{QStringLiteral("outer.sv"), QStringLiteral("defs.v")}, {});
		ProjectIndex reversed;
		QVERIFY(reversed.build(backward, true));
		QVERIFY2(reversed.definitions(QStringLiteral("gated")).isEmpty(),
			"宏定义在 include 所在文件之后时不该激活");
	}

	// 多跳宏链在主流程一遍内按 .f 顺序传播：A 定义 M1 → B 在 `ifdef M1 下定义 M2 → C 激活。
	void propagatesMacroChainInFileOrder() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/a.sv"), QStringLiteral("`define M1\n"));
		writeFile(root + QStringLiteral("/b.sv"), QStringLiteral(
			"`ifdef M1\n"
			"`define M2\n"
			"`endif\n"));
		writeFile(root + QStringLiteral("/c.sv"), QStringLiteral(
			"`ifdef M2\n"
			"module chained; endmodule\n"
			"`endif\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("a.sv"), QStringLiteral("b.sv"), QStringLiteral("c.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(project, true));
		QVERIFY(index.macroValuesByName().contains(QStringLiteral("M2")));
		QVERIFY2(!index.definitions(QStringLiteral("chained")).isEmpty(),
			"顺序排列的宏链应在一遍内激活末端模块");
	}

	// 同源 helper：本文件自己定义的宏不预注入（保留 `ifndef 自守护的源码顺序），
	// 其它文件则继承该宏。conditionalPredefined 与索引/UVM 共用同一口径。
	void conditionalPredefinedExcludesOwnFileMacros() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/defs.svh"), QStringLiteral(
			"`define GUARD_SVH\n"
			"`define WIDTH 8\n"));
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral("module top; endmodule\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("defs.svh"), QStringLiteral("top.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(project, true));
		const QString defsFile = QDir(root).filePath(QStringLiteral("defs.svh"));
		const QString topFile = QDir(root).filePath(QStringLiteral("top.sv"));
		const QMap<QString, QString> own = index.conditionalPredefined({}, defsFile);
		QVERIFY2(!own.contains(QStringLiteral("GUARD_SVH")),
			"本文件宏不预注入，`ifndef 自守护才能按源码顺序生效");
		QVERIFY2(!own.contains(QStringLiteral("WIDTH")), "本文件宏一律不预注入");
		const QMap<QString, QString> other = index.conditionalPredefined({}, topFile);
		QVERIFY2(other.contains(QStringLiteral("GUARD_SVH")), "其它文件继承源宏");
		QCOMPARE(other.value(QStringLiteral("WIDTH")), QStringLiteral("8"));
		// 项目 -define 优先于源宏，且不被本文件排除规则影响。
		const QMap<QString, QString> withDefine = index.conditionalPredefined(
			{QStringLiteral("WIDTH=16")}, defsFile);
		QCOMPARE(withDefine.value(QStringLiteral("WIDTH")), QStringLiteral("16"));
	}

	void indexesIncludedFilesWithoutSplicing() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"`include \"defs.svh\"\n"
			"module top;\n"
			"  helper u_h ();\n"
			"`ifdef WIDTH\n"
			"  helper u_wide ();\n"
			"`endif\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/defs.svh"), QStringLiteral(
			"`define WIDTH 8\n"
			"module helper; endmodule\n"));
		const ResolvedProject project = projectWithFiles(root, {QStringLiteral("top.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(project, true));
		QCOMPARE(index.includedFileCount(), 1);
		QVERIFY(index.indexedFiles().size() >= 2);
		QVERIFY(!index.definitions(QStringLiteral("helper")).isEmpty());
		for (const ProjectIndex::ParsedUnit &unit : index.parsedUnits()) {
			if (unit.unit.name == QStringLiteral("top"))
				QCOMPARE(unit.unit.instances.size(), 2);
		}
		const QVector<ProjectIndex::MacroDefinition> macros = index.macros(QStringLiteral("WIDTH"));
		QVERIFY(!macros.isEmpty());
		QVERIFY(macros.first().file.endsWith(QStringLiteral("defs.svh")));
		for (const QString &warning : index.warnings()) {
			QVERIFY2(!warning.contains(QStringLiteral("include 未找到")), qPrintable(warning));
		}
	}

	void portDriverExampleKeepsExpectedHierarchy() {
		const QString root = QStringLiteral(SVEDIT_SOURCE_EXAMPLES_DIR "/port_driver");
		const QString projectFile = root + QStringLiteral("/port_driver.svedit-project");
		if (!QFileInfo(projectFile).isFile())
			QSKIP("port_driver 示例不在源码树中");
		QString error;
		const ResolvedProject project = loadProject(projectFile, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		ProjectIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.moduleCount(), 4);
		QCOMPARE(index.instanceCount(), 3);
		QCOMPARE(index.roots().size(), 1);
		const HierarchyNode &top = index.roots().first();
		QCOMPARE(top.moduleName, QStringLiteral("top"));
		QCOMPARE(top.children.size(), 2);
		const HierarchyNode *a = nullptr;
		const HierarchyNode *b = nullptr;
		for (const HierarchyNode &child : top.children) {
			if (child.moduleName == QStringLiteral("A"))
				a = &child;
			else if (child.moduleName == QStringLiteral("B"))
				b = &child;
		}
		QVERIFY(a != nullptr);
		QVERIFY(b != nullptr);
		QCOMPARE(a->children.size(), 1);
		QCOMPARE(a->children.first().moduleName, QStringLiteral("C"));
		QCOMPARE(index.portDirection(QStringLiteral("A"), QStringLiteral("c_out")),
			QStringLiteral("output"));
		QCOMPARE(index.portDirection(QStringLiteral("B"), QStringLiteral("din")),
			QStringLiteral("input"));
		QCOMPARE(index.portDirection(QStringLiteral("C"), QStringLiteral("dout")),
			QStringLiteral("output"));
	}

	void reportsMissingIncludeAndStopsCycles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"`include \"missing.svh\"\n"
			"`include \"a.svh\"\n"
			"module top; endmodule\n"));
		writeFile(root + QStringLiteral("/a.svh"), QStringLiteral(
			"`include \"b.svh\"\n"
			"`define A 1\n"));
		writeFile(root + QStringLiteral("/b.svh"), QStringLiteral(
			"`include \"a.svh\"\n"
			"`define B 1\n"));
		const ResolvedProject project = projectWithFiles(root, {QStringLiteral("top.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(project, true));
		QCOMPARE(index.includedFileCount(), 2);
		QVERIFY(!index.macros(QStringLiteral("A")).isEmpty());
		QVERIFY(!index.macros(QStringLiteral("B")).isEmpty());
		bool missingWarning = false;
		for (const QString &warning : index.warnings()) {
			if (warning.contains(QStringLiteral("include 未找到：missing.svh")))
				missingWarning = true;
		}
		QVERIFY(missingWarning);
	}

	void reportsProgressAndCanCancel() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top; mid u_mid (.a(a)); endmodule\n"));
		writeFile(root + QStringLiteral("/mid.sv"),
			QStringLiteral("module mid; endmodule\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("mid.sv")}, {});

		QStringList stages;
		QVector<int> currents;
		QVector<int> totals;
		ProjectIndex index;
		QVERIFY(index.build(project, true,
			[&](const QString &stage, int current, int total) {
				stages << stage;
				currents << current;
				totals << total;
				return true;
			}));
		QVERIFY(stages.size() >= project.files.size() + 3);
		bool sawFile = false;
		bool sawHierarchy = false;
		for (int i = 0; i < stages.size(); ++i) {
			if (stages.at(i).contains(QStringLiteral("RTL：")))
				sawFile = true;
			if (stages.at(i).contains(QStringLiteral("构建模块层次")))
				sawHierarchy = true;
			QVERIFY(currents.at(i) >= 0);
			QVERIFY(totals.at(i) >= 0);
		}
		QVERIFY(sawFile);
		QVERIFY(sawHierarchy);

		int calls = 0;
		ProjectIndex cancelled;
		QVERIFY(!cancelled.build(project, true,
			[&](const QString &, int, int) { return ++calls < 2; }));
		QCOMPARE(calls, 2);
	}

	// 直接 include 边：父文件 → 子文件 + 指令行号；孙代由子文件自己的边给出，不拉平。
	void recordsDirectIncludeEdgesWithLines() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/a.sv"), QStringLiteral(
			"module a;\n"
			"`include \"b.svh\"\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/b.svh"), QStringLiteral(
			"`include \"c.svh\"\n"
			"`define B 1\n"));
		writeFile(root + QStringLiteral("/c.svh"), QStringLiteral("`define C 1\n"));
		ResolvedProject project = projectWithFiles(root, {QStringLiteral("a.sv")}, {});
		project.includeDirs = QStringList{root};
		ProjectIndex index;
		QVERIFY(index.build(project));
		const auto &edges = index.includeChildren();
		const QString a = QFileInfo(root + QStringLiteral("/a.sv")).absoluteFilePath();
		const QString b = QFileInfo(root + QStringLiteral("/b.svh")).absoluteFilePath();
		const QString c = QFileInfo(root + QStringLiteral("/c.svh")).absoluteFilePath();
		QVERIFY(edges.contains(a));
		QCOMPARE(edges.value(a).size(), 1);
		QCOMPARE(edges.value(a).first().path, b);
		QCOMPARE(edges.value(a).first().line, 1);
		QVERIFY(edges.contains(b));
		QCOMPARE(edges.value(b).first().path, c);
		QCOMPARE(edges.value(b).first().line, 0);
		// a 只记直接包含的 b，不把孙代 c 拉平进来。
		for (const ProjectIndex::IncludeEdge &edge : edges.value(a))
			QVERIFY(edge.path != c);
	}

	// 并行解析必须与串行等价：文件顺序、模块定义顺序、告警与层次根都不变。
	void parallelBuildMatchesSequential() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/common.svh"), QStringLiteral("`define W 8\n"));
		QStringList files;
		QString topText = QStringLiteral("module top;\n");
		for (int i = 0; i < 40; ++i) {
			const QString name = QStringLiteral("m%1").arg(i);
			writeFile(root + QStringLiteral("/%1.sv").arg(name), QStringLiteral(
				"`include \"common.svh\"\n"
				"module %1 #(parameter P = `W) (input [P-1:0] a, output [P-1:0] y);\n"
				"  assign y = a;\n"
				"endmodule\n").arg(name));
			files << QStringLiteral("%1.sv").arg(name);
			topText += QStringLiteral("  %1 u_%1 (.a(a), .y(y));\n").arg(name);
		}
		topText += QStringLiteral("endmodule\n");
		writeFile(root + QStringLiteral("/top.sv"), topText);
		files.prepend(QStringLiteral("top.sv"));
		const ResolvedProject project = projectWithFiles(root, files,
			{QStringLiteral("top")});

		ProjectIndex sequential;
		QVERIFY(sequential.build(project, true, {}, 1));
		ProjectIndex parallel;
		QVERIFY(parallel.build(project, true, {}, 8));
		QCOMPARE(parallel.indexedFiles(), sequential.indexedFiles());
		QCOMPARE(parallel.warnings(), sequential.warnings());
		QCOMPARE(parallel.moduleCount(), sequential.moduleCount());
		QCOMPARE(parallel.instanceCount(), sequential.instanceCount());
		QCOMPARE(parallel.duplicateCount(), sequential.duplicateCount());
		QStringList sequentialUnits;
		for (const ProjectIndex::ParsedUnit &unit : sequential.parsedUnits())
			sequentialUnits << unit.unit.name;
		QStringList parallelUnits;
		for (const ProjectIndex::ParsedUnit &unit : parallel.parsedUnits())
			parallelUnits << unit.unit.name;
		QCOMPARE(parallelUnits, sequentialUnits);
		QStringList sequentialRoots;
		for (const HierarchyNode &root : sequential.roots())
			sequentialRoots << root.moduleName;
		QStringList parallelRoots;
		for (const HierarchyNode &root : parallel.roots())
			parallelRoots << root.moduleName;
		QCOMPARE(parallelRoots, sequentialRoots);
	}

	// 收集影子：key 覆盖所有成功解析的文件；未激活分支在影子里已抹成空格。
	void collectsFileShadowsOnRequest() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString top = QDir(root).filePath(QStringLiteral("top.sv"));
		writeFile(top, QStringLiteral(
			"module top;\n"
			"`ifdef OFF\n"
			"  wire hidden;\n"
			"`endif\n"
			"  wire shown;\n"
			"endmodule\n"));
		const ResolvedProject project = projectWithFiles(root, {QStringLiteral("top.sv")}, {});
		QHash<QString, QString> shadows;
		ProjectIndex index;
		QVERIFY(index.build(project, true, {}, 1, &shadows));
		QCOMPARE(shadows.size(), index.parsedFileCount());
		const QString shadow = shadows.value(top);
		QVERIFY(!shadow.isEmpty());
		QVERIFY2(!shadow.contains(QStringLiteral("wire hidden")),
			"未激活分支应被抹空");
		QVERIFY2(shadow.contains(QStringLiteral("wire shown")), qPrintable(shadow));
		// 不请求时不留影子。
		ProjectIndex plain;
		QVERIFY(plain.build(project));
	}

	void collectsImplicitNetsForEveryProjectFile() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module top;\n"
			"  child u_c (.a(never_declared), .b(other_missing));\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/child.sv"), QStringLiteral(
			"module child (input logic b);\n"
			"endmodule\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("child.sv")}, {QStringLiteral("top")});
		ProjectIndex index;
		QVERIFY(index.build(project));

		QStringList names;
		QStringList files;
		for (const ProjectIndex::ImplicitNet &entry : index.implicitNets()) {
			names << entry.net.name;
			files << QFileInfo(entry.file).fileName();
			QCOMPARE(entry.net.line, 1);
		}
		names.sort();
		QCOMPARE(names, QStringList({QStringLiteral("never_declared"),
			QStringLiteral("other_missing")}));
		QCOMPARE(files.size(), 2);
		QVERIFY(files.first() == QStringLiteral("top.sv"));
		QVERIFY(files.last() == QStringLiteral("top.sv"));
	}

	void documentNotesAreTaggedAsHdlWarnings() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/broken.sv"), QStringLiteral(
			"module broken (input logic a);\n"));
		const ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("broken.sv")}, {});
		ProjectIndex index;
		QVERIFY(index.build(project));
		bool sawHdl = false;
		for (const ProjectIndex::Warning &warning : index.warningDetails()) {
			if (warning.origin != QLatin1String("hdl"))
				continue;
			sawHdl = true;
			QCOMPARE(warning.file, root + QStringLiteral("/broken.sv"));
			QCOMPARE(warning.line, 0);
			QCOMPARE(warning.code, QStringLiteral("hdl.unclosed-unit"));
		}
		QVERIFY(sawHdl);
	}

};

QTEST_MAIN(TestProjectIndex)
#include "tst_project_index.moc"
