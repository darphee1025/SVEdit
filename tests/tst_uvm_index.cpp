// UVM 静态层次索引：跨文件类/继承/成员、type_id::create、run_test 与降级标注。
#include "uvm/UvmIndex.h"
#include "uvm/UvmReceiver.h"
#include "hdl/Preprocessor.h"
#include "project/ProjectIndex.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QTemporaryDir>
#include <QtTest>

#include <algorithm>

using namespace svedit::uvm;

namespace {

void writeFile(const QString &path, const QString &text) {
	QDir().mkpath(QFileInfo(path).absolutePath());
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path));
	file.write(text.toUtf8());
}

svedit::project::ResolvedProject projectWithFiles(const QString &root,
	const QStringList &names) {
	svedit::project::ResolvedProject project;
	project.config.filePath = root + QStringLiteral("/test.svedit-project");
	project.config.projectDir = root;
	project.config.baseDir = root;
	project.config.workspaceRoot = root;
	project.config.name = QStringLiteral("uvm-demo");
	for (const QString &name : names)
		project.files.append(QDir(root).filePath(name));
	return project;
}

const Node *childNamed(const Node &node, const QString &instanceName) {
	for (const Node &child : node.children) {
		if (child.instanceName == instanceName)
			return &child;
	}
	return nullptr;
}

const Member *memberNamed(const Node &node, const QString &name) {
	for (const Member &member : node.members) {
		if (member.name == name)
			return &member;
	}
	return nullptr;
}

} // namespace

class TestUvmIndex : public QObject {
	Q_OBJECT

private slots:
	void recordsOutOfClassMethodDefinitionsAcrossFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/driver.sv"), QStringLiteral(
			"class my_driver;\n"
			"  extern function void build();\n"
			"  extern task run();\n"
			"  pure virtual function void check();\n"
			"endclass\n"));
		const QString implPath = root + QStringLiteral("/driver_impl.sv");
		writeFile(implPath, QStringLiteral(
			"function void my_driver::build();\n"
			"endfunction\n"
			"\n"
			"task my_driver::run();\n"
			"endtask\n"));
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("driver.sv"), QStringLiteral("driver_impl.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		const UvmClass *cls = index.findClass(QStringLiteral("my_driver"));
		QVERIFY(cls);
		auto methodNamed = [&](const QString &name) -> const Method * {
			for (const Method &method : cls->methods) {
				if (method.name == name)
					return &method;
			}
			return nullptr;
		};
		const Method *build = methodNamed(QStringLiteral("build"));
		const Method *run = methodNamed(QStringLiteral("run"));
		const Method *check = methodNamed(QStringLiteral("check"));
		QVERIFY(build && run && check);
		QVERIFY(build->hasDefinition());
		QCOMPARE(QFileInfo(build->definitionFile).fileName(),
			QStringLiteral("driver_impl.sv"));
		QCOMPARE(build->definitionLine, 0);
		QVERIFY(run->hasDefinition());
		QCOMPARE(run->definitionLine, 3);
		QVERIFY(!check->hasDefinition());
		const MethodDefinitionHit hit = index.methodDefinitionAt(implPath, 3);
		QVERIFY(hit.owner);
		QCOMPARE(hit.owner->name, QStringLiteral("my_driver"));
		QVERIFY(hit.method);
		QCOMPARE(hit.method->name, QStringLiteral("run"));
	}

	void recordsMacroTypedInterfaceMember() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/drv.sv"), QStringLiteral(
			"class drv;\n"
			"  protected virtual `MY_IF dut_if;\n"
			"  task run();\n"
			"    dut_if.\n"
			"  endtask\n"
			"endclass\n"));
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("drv.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		const UvmClass *cls = index.findClass(QStringLiteral("drv"));
		QVERIFY(cls);
		const Member *member = nullptr;
		for (const Member &candidate : cls->members) {
			if (candidate.name == QStringLiteral("dut_if"))
				member = &candidate;
		}
		QVERIFY2(member != nullptr, "`MY_IF 类型的类成员应被索引");
		QCOMPARE(member->typeName, QStringLiteral("MY_IF"));
	}

	void buildsComponentHierarchyAcrossFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/top.sv"), QStringLiteral(
			"module tb_top;\n"
			"  initial run_test(\"soc_top_test\");\n"
			"endmodule\n"));
		writeFile(root + QStringLiteral("/test.sv"), QStringLiteral(
			"class soc_top_test extends uvm_test;\n"
			"  `uvm_component_utils(soc_top_test)\n"
			"  my_env env;\n"
			"  function new(string name, uvm_component parent);\n"
			"    super.new(name, parent);\n"
			"  endfunction\n"
			"  virtual function void build_phase(uvm_phase phase);\n"
			"    super.build_phase(phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/env.sv"), QStringLiteral(
			"class my_env extends uvm_env;\n"
			"  my_agent agent;\n"
			"  my_scoreboard scb;\n"
			"  uvm_analysis_port #(my_item) ap;\n"
			"  uvm_tlm_analysis_fifo #(my_item) fifo;\n"
			"  virtual function void build_phase(uvm_phase phase);\n"
			"    agent = my_agent::type_id::create(\"agent\", this);\n"
			"    scb = my_scoreboard::type_id::create(\"scb\", this);\n"
			"  endfunction\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/agent.sv"), QStringLiteral(
			"class my_agent extends uvm_agent;\n"
			"  my_driver drv;\n"
			"  my_monitor mon;\n"
			"  uvm_analysis_port#(my_item) ap;\n"
			"  virtual function void build_phase(uvm_phase phase);\n"
			"    drv = my_driver::type_id::create(\"drv\", this);\n"
			"    mon = my_monitor::type_id::create(\"mon\", this);\n"
			"  endfunction\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/components.sv"), QStringLiteral(
			"class my_driver extends uvm_driver #(my_item);\n"
			"  uvm_seq_item_pull_port #(my_item) seq_item_port;\n"
			"endclass\n"
			"class my_monitor extends uvm_monitor;\n"
			"  uvm_analysis_port #(my_item) ap;\n"
			"endclass\n"
			"class my_scoreboard extends uvm_scoreboard;\n"
			"  uvm_tlm_analysis_fifo #(my_item) fifo;\n"
			"endclass\n"
			"class my_item extends uvm_sequence_item;\n"
			"  rand bit [7:0] data;\n"
			"endclass\n"));

		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("top.sv"), QStringLiteral("test.sv"), QStringLiteral("env.sv"),
				QStringLiteral("agent.sv"), QStringLiteral("components.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.classCount(), 7);
		QCOMPARE(index.componentClassCount(), 6);
		QCOMPARE(index.testClassCount(), 1);
		QCOMPARE(index.runTestNames(), QStringList{QStringLiteral("soc_top_test")});
		QVERIFY(index.hasHierarchy());
		QCOMPARE(index.roots().size(), 1);
		QCOMPARE(index.instanceCount(), 6);

		const Node &rootNode = index.roots().first();
		QCOMPARE(rootNode.instanceName, QStringLiteral("soc_top_test"));
		QCOMPARE(rootNode.className, QStringLiteral("soc_top_test"));
		QVERIFY(rootNode.note.contains(QStringLiteral("run_test")));
		QCOMPARE(rootNode.definitionFile,
			QDir(root).filePath(QStringLiteral("test.sv")));
		QCOMPARE(rootNode.children.size(), 1);
		QCOMPARE(rootNode.members.size(), 1); // `uvm_component_utils 后面的 env 句柄不能漏
		const Member *rootEnv = memberNamed(rootNode, QStringLiteral("env"));
		QVERIFY(rootEnv);
		QCOMPARE(rootEnv->kind, MemberKind::Component);

		const Node *env = childNamed(rootNode, QStringLiteral("env"));
		QVERIFY(env);
		QCOMPARE(env->className, QStringLiteral("my_env"));
		QCOMPARE(env->createFile, QDir(root).filePath(QStringLiteral("test.sv")));
		QCOMPARE(env->createLine, 8);
		QCOMPARE(env->children.size(), 2);

		const Member *envAp = memberNamed(*env, QStringLiteral("ap"));
		QVERIFY(envAp);
		QCOMPARE(envAp->kind, MemberKind::Port);
		QCOMPARE(envAp->type, QStringLiteral("uvm_analysis_port#(my_item)"));
		QCOMPARE(envAp->line, 3);
		const Member *envFifo = memberNamed(*env, QStringLiteral("fifo"));
		QVERIFY(envFifo);
		QCOMPARE(envFifo->kind, MemberKind::Fifo);
		const Member *agentHandle = memberNamed(*env, QStringLiteral("agent"));
		QVERIFY(agentHandle);
		QCOMPARE(agentHandle->kind, MemberKind::Component);

		const Node *agent = childNamed(*env, QStringLiteral("agent"));
		QVERIFY(agent);
		QCOMPARE(agent->children.size(), 2);
		const Node *driver = childNamed(*agent, QStringLiteral("drv"));
		QVERIFY(driver);
		QCOMPARE(driver->className, QStringLiteral("my_driver"));
		QCOMPARE(driver->children.size(), 0);
		const Member *seqPort = memberNamed(*driver, QStringLiteral("seq_item_port"));
		QVERIFY(seqPort);
		QCOMPARE(seqPort->kind, MemberKind::Port);
		const Node *monitor = childNamed(*agent, QStringLiteral("mon"));
		QVERIFY(monitor);
		QCOMPARE(monitor->className, QStringLiteral("my_monitor"));
		QVERIFY(childNamed(*env, QStringLiteral("scb")));

		const auto itemIt = std::find_if(index.classes().begin(), index.classes().end(),
			[](const UvmClass &unit) { return unit.name == QStringLiteral("my_item"); });
		QVERIFY(itemIt != index.classes().end());
		QVERIFY(!itemIt->component);
		QVERIFY(!itemIt->test);
	}

	// 包装包只有 `include/import、没有 class：也要登记，供 UVM「文件」视图列出并跳转。
	void exposesPackagesEvenWithoutClassDeclarations() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/pkgs/demo_pkg.sv"), QStringLiteral(
			"package demo_pkg;\n"
			"  `include \"../cls.sv\"\n"
			"endpackage\n"));
		writeFile(root + QStringLiteral("/cls.sv"), QStringLiteral("class c; endclass\n"));
		writeFile(root + QStringLiteral("/uvm/src/uvm_pkg.sv"), QStringLiteral(
			"package uvm_pkg;\nendpackage\n"));
		svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("pkgs/demo_pkg.sv"), QStringLiteral("cls.sv"),
				QStringLiteral("uvm/src/uvm_pkg.sv")});
		project.config.uvmEnabled = true;
		project.config.uvmHome = QDir(root).filePath(QStringLiteral("uvm"));
		UvmIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.packages().size(), 2);
		bool demo = false;
		bool library = false;
		for (const UvmPackage &pkg : index.packages()) {
			if (pkg.name == QStringLiteral("demo_pkg")) {
				demo = pkg.line == 0 && !pkg.library
					&& pkg.file.endsWith(QStringLiteral("pkgs/demo_pkg.sv"));
			}
			if (pkg.name == QStringLiteral("uvm_pkg"))
				library = pkg.library;
		}
		QVERIFY2(demo, "用户包要记录文件与行号");
		QVERIFY2(library, "UVM 库里的包要标 library");
	}

	// 并行类扫描顺序与串行一致（类、包、run_test、告警）。
	void parallelBuildMatchesSequential() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		QStringList files;
		for (int i = 0; i < 24; ++i) {
			const QString name = QStringLiteral("c%1").arg(i);
			writeFile(root + QStringLiteral("/%1.sv").arg(name), QStringLiteral(
				"package p%1;\n"
				"class %1 extends uvm_object;\n"
				"  rand bit [7:0] data;\n"
				"endclass\n"
				"endpackage\n").arg(name));
			files << QStringLiteral("%1.sv").arg(name);
		}
		writeFile(root + QStringLiteral("/tb.sv"), QStringLiteral(
			"module tb;\n"
			"  initial run_test(\"c3_test\");\n"
			"endmodule\n"));
		files << QStringLiteral("tb.sv");
		const svedit::project::ResolvedProject project = projectWithFiles(root, files);

		UvmIndex sequential;
		QVERIFY(sequential.build(project, true, {}, 1));
		UvmIndex parallel;
		QVERIFY(parallel.build(project, true, {}, 8));
		QStringList sequentialClasses;
		for (const UvmClass &cls : sequential.classes())
			sequentialClasses << cls.name;
		QStringList parallelClasses;
		for (const UvmClass &cls : parallel.classes())
			parallelClasses << cls.name;
		QCOMPARE(parallelClasses, sequentialClasses);
		QCOMPARE(parallel.runTestNames(), sequential.runTestNames());
		QCOMPARE(parallel.warnings(), sequential.warnings());
		QStringList sequentialPackages;
		for (const UvmPackage &pkg : sequential.packages())
			sequentialPackages << pkg.name;
		QStringList parallelPackages;
		for (const UvmPackage &pkg : parallel.packages())
			parallelPackages << pkg.name;
		QCOMPARE(parallelPackages, sequentialPackages);
	}

	// 复用项目索引的影子与自行预处理等价（类/包/run_test 一致）；影子缺失时回退自解析。
	void reusesPreprocessedShadowWhenProvided() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString tb = QDir(root).filePath(QStringLiteral("tb.sv"));
		writeFile(tb, QStringLiteral(
			"`ifdef OFF\n"
			"class hidden; endclass\n"
			"`endif\n"
			"package demo_pkg;\n"
			"class shown extends uvm_object; endclass\n"
			"endpackage\n"
			"module tb;\n"
			"  initial run_test(\"demo_test\");\n"
			"endmodule\n"));
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv")});
		UvmIndex plain;
		QVERIFY(plain.build(project));

		svedit::hdl::PreprocessOptions options;
		options.evaluate = true;
		options.file = tb;
		options.followIncludes = true;
		QFile file(tb);
		QVERIFY(file.open(QIODevice::ReadOnly));
		const QString shadow = svedit::hdl::preprocess(QString::fromUtf8(file.readAll()),
			options).shadow;
		QHash<QString, QString> shadows;
		shadows.insert(tb, shadow);
		UvmIndex reused;
		QVERIFY(reused.build(project, true, {}, 1, &shadows));
		QCOMPARE(reused.classCount(), plain.classCount());
		QCOMPARE(reused.classNames(), plain.classNames());
		QCOMPARE(reused.runTestNames(), plain.runTestNames());
		QCOMPARE(reused.packages().size(), plain.packages().size());
		// 影子为空时回退读文件自解析。
		shadows.insert(tb, QString());
		UvmIndex fallback;
		QVERIFY(fallback.build(project, true, {}, 1, &shadows));
		QCOMPARE(fallback.classCount(), plain.classCount());
	}

	// UVM 索引与项目索引同源继承源文件宏：传入 macroSource 后，
	// 别的文件里 `define 的 SIM 激活 `ifdef SIM 下的 driver 类（无影子路径）。
	void inheritsSourceMacrosFromProjectIndex() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/defs.svh"), QStringLiteral("`define SIM\n"));
		writeFile(root + QStringLiteral("/drivers.sv"), QStringLiteral(
			"`ifdef SIM\n"
			"class gated_driver extends uvm_object; endclass\n"
			"`endif\n"));
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("defs.svh"), QStringLiteral("drivers.sv")});
		svedit::project::ProjectIndex macroSource;
		QVERIFY(macroSource.build(project, true));
		QVERIFY(macroSource.macroValuesByName().contains(QStringLiteral("SIM")));

		UvmIndex without;
		QVERIFY(without.build(project, true));
		QVERIFY2(!without.classNames().contains(QStringLiteral("gated_driver")),
			"未传 macroSource 时不继承源宏，gated 类不激活");

		UvmIndex with;
		QVERIFY(with.build(project, true, {}, 1, nullptr, &macroSource));
		QVERIFY2(with.classNames().contains(QStringLiteral("gated_driver")),
			"传入 macroSource 后同源继承源宏，激活 gated driver 类");
	}

	void indexesMethodsAndInheritanceForUvmSymbols() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/base.svh"), QStringLiteral(
			"class base_c;\n"
			"  string m_name;\n"
			"  extern virtual function void build_phase(uvm_phase phase);\n"
			"  virtual function string get_name();\n"
			"    return m_name;\n"
			"  endfunction\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/child.sv"), QStringLiteral(
			"class child_c extends base_c;\n"
			"  function void child_only();\n"
			"  endfunction\n"
			"endclass\n"));

		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("base.svh"), QStringLiteral("child.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		const UvmClass *child = index.findClass(QStringLiteral("child_c"),
			QDir(root).filePath(QStringLiteral("child.sv")));
		QVERIFY(child != nullptr);
		const QVector<const UvmClass *> chain = index.classChain(child);
		QCOMPARE(chain.size(), 2);
		QCOMPARE(chain.at(0)->name, QStringLiteral("child_c"));
		QCOMPARE(chain.at(1)->name, QStringLiteral("base_c"));
		QVERIFY(!child->methods.isEmpty());
		const UvmClass *base = chain.at(1);
		bool hasGetName = false;
		bool hasBuildPhase = false;
		for (const Method &method : base->methods) {
			if (method.name == QStringLiteral("get_name"))
				hasGetName = true;
			if (method.name == QStringLiteral("build_phase"))
				hasBuildPhase = true;
		}
		QVERIFY(hasGetName);
		QVERIFY(hasBuildPhase);
		QVERIFY(index.classNames().contains(QStringLiteral("base_c")));
	}

	void methodSignatureKeepsModifiersAndParameters() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/sig.sv"), QStringLiteral(
			"class sig_c;\n"
			"  protected virtual function void set_env();\n"
			"  endfunction\n"
			"  virtual function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"  virtual task run_phase(uvm_phase phase);\n"
			"  endtask\n"
			"endclass\n"));
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("sig.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		const UvmClass *cls = index.findClass(QStringLiteral("sig_c"),
			QDir(root).filePath(QStringLiteral("sig.sv")));
		QVERIFY(cls);
		auto signatureOf = [cls](const QString &name) {
			for (const Method &method : cls->methods) {
				if (method.name == name)
					return method.signature;
			}
			return QString();
		};
		QCOMPARE(signatureOf(QStringLiteral("set_env")),
			QStringLiteral("protected virtual function void set_env()"));
		QCOMPARE(signatureOf(QStringLiteral("build_phase")),
			QStringLiteral("virtual function void build_phase(uvm_phase phase)"));
		QCOMPARE(signatureOf(QStringLiteral("run_phase")),
			QStringLiteral("virtual task run_phase(uvm_phase phase)"));
	}

	void resolvesMethodOverridesByClassName() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/base.svh"), QStringLiteral(
			"class base_c;\n"
			"  virtual function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"  virtual task run_phase(uvm_phase phase);\n"
			"  endtask\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/mid.sv"), QStringLiteral(
			"class mid_c extends base_c;\n"
			"  virtual function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/child.sv"), QStringLiteral(
			"class child_c extends mid_c;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"  function void child_only();\n"
			"  endfunction\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/sibling.sv"), QStringLiteral(
			"class sibling_c extends base_c;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"endclass\n"));

		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("base.svh"), QStringLiteral("mid.sv"),
				QStringLiteral("child.sv"), QStringLiteral("sibling.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		const UvmClass *base = index.findClass(QStringLiteral("base_c"));
		const UvmClass *mid = index.findClass(QStringLiteral("mid_c"));
		const UvmClass *child = index.findClass(QStringLiteral("child_c"));
		const UvmClass *sibling = index.findClass(QStringLiteral("sibling_c"));
		QVERIFY(base && mid && child && sibling);

		const auto methodNamed = [](const UvmClass &cls, const QString &name) -> const Method * {
			for (const Method &method : cls.methods) {
				if (method.name == name)
					return &method;
			}
			return nullptr;
		};
		const Method *baseBuild = methodNamed(*base, QStringLiteral("build_phase"));
		QVERIFY(baseBuild);
		QCOMPARE(index.methodAtLine(*base, baseBuild->line), baseBuild);
		QVERIFY(index.methodAtLine(*base, baseBuild->line + 1) == nullptr);

		const QVector<MethodRef> childBases =
			index.overriddenMethods(*child, QStringLiteral("build_phase"));
		QCOMPARE(childBases.size(), 2);
		QCOMPARE(childBases.at(0).className, QStringLiteral("mid_c"));
		QCOMPARE(childBases.at(1).className, QStringLiteral("base_c"));
		QCOMPARE(childBases.at(1).methodName, QStringLiteral("build_phase"));
		QVERIFY(!childBases.at(1).file.isEmpty());
		QVERIFY(index.overriddenMethods(*base, QStringLiteral("build_phase")).isEmpty());

		const QVector<MethodRef> baseOverrides =
			index.overridingMethods(*base, QStringLiteral("build_phase"));
		QCOMPARE(baseOverrides.size(), 3);
		QCOMPARE(baseOverrides.at(0).className, QStringLiteral("child_c"));
		QCOMPARE(baseOverrides.at(1).className, QStringLiteral("mid_c"));
		QCOMPARE(baseOverrides.at(2).className, QStringLiteral("sibling_c"));
		for (const MethodRef &ref : baseOverrides)
			QCOMPARE(ref.methodName, QStringLiteral("build_phase"));

		const QVector<MethodRef> midOverrides =
			index.overridingMethods(*mid, QStringLiteral("build_phase"));
		QCOMPARE(midOverrides.size(), 1);
		QCOMPARE(midOverrides.first().className, QStringLiteral("child_c"));
		QVERIFY(index.overridingMethods(*child, QStringLiteral("build_phase")).isEmpty());
		// 查询只按方法名匹配：后代独有的方法也会被列出，调用方负责先确认当前位置是方法声明。
		const QVector<MethodRef> childOnly =
			index.overridingMethods(*base, QStringLiteral("child_only"));
		QCOMPARE(childOnly.size(), 1);
		QCOMPARE(childOnly.first().className, QStringLiteral("child_c"));
		// 子类未声明 run_phase 时不列出“重写”，但祖先查找仍可回到 base_c。
		QVERIFY(index.overridingMethods(*base, QStringLiteral("run_phase")).isEmpty());
		QCOMPARE(index.overriddenMethods(*child, QStringLiteral("run_phase")).size(), 1);
	}

	void infersReceiverTypesFromMembersAndMethodParameters() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/uvm.svh"), QStringLiteral(
			"class uvm_phase;\n"
			"  function void raise_objection();\n"
			"  endfunction\n"
			"endclass\n"
			"class my_agent;\n"
			"endclass\n"
			"class my_base;\n"
			"  function void base_method();\n"
			"  endfunction\n"
			"endclass\n"
			"class my_env;\n"
			"  my_agent agent;\n"
			"endclass\n"
			"class macro_class;\n"
			"  `uvm_component_utils(macro_class)\n"
			"endclass\n"));
		const QString tbText = QStringLiteral(
			"class my_test extends my_base;\n"
			"  my_env env;\n"
			"  function void run(uvm_phase phase);\n"
			"    phase.raise_objection();\n"
			"    env.agent;\n"
			"  endfunction\n"
			"endclass\n"
			"class my_holder;\n"
			"  my_env env;\n"
			"  my_agent agents[4];\n"
			"  function my_env get_env();\n"
			"  endfunction\n"
			"endclass\n");
		writeFile(root + QStringLiteral("/tb.sv"), tbText);
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("uvm.svh"), QStringLiteral("tb.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		const QString file = QDir(root).filePath(QStringLiteral("tb.sv"));
		const UvmClass *test = index.findClass(QStringLiteral("my_test"), file);
		QVERIFY(test != nullptr);

		ReceiverExpression phaseExpression = receiverBefore(QStringLiteral("    phase."),
			QStringLiteral("    phase.").toUtf8().size());
		QVERIFY(phaseExpression.found);
		QCOMPARE(phaseExpression.segments, QStringList{QStringLiteral("phase")});
		ReceiverResolution phase = resolveReceiver(index, tbText, 3, test,
			file, phaseExpression);
		QVERIFY(phase.resolved);
		QVERIFY(phase.type != nullptr);
		QCOMPARE(phase.typeName, QStringLiteral("uvm_phase"));
		QVERIFY(!apiFallback(phase.typeName).isEmpty());

		ReceiverExpression chainExpression = receiverBefore(QStringLiteral("    env.agent."),
			QStringLiteral("    env.agent.").toUtf8().size());
		QVERIFY(chainExpression.found);
		ReceiverResolution chain = resolveReceiver(index, tbText, 4, test,
			file, chainExpression);
		QVERIFY(chain.resolved);
		QCOMPARE(chain.typeName, QStringLiteral("my_agent"));

		ReceiverExpression thisExpression = receiverBefore(QStringLiteral("    this."),
			QStringLiteral("    this.").toUtf8().size());
		ReceiverResolution self = resolveReceiver(index, tbText, 4, test,
			file, thisExpression);
		QVERIFY(self.resolved);
		QCOMPARE(self.typeName, QStringLiteral("my_test"));

		ReceiverExpression superExpression = receiverBefore(QStringLiteral("    super."),
			QStringLiteral("    super.").toUtf8().size());
		ReceiverResolution base = resolveReceiver(index, tbText, 4, test,
			file, superExpression);
		QVERIFY(base.resolved);
		QCOMPARE(base.typeName, QStringLiteral("my_base"));

		const UvmClass *holder = index.findClass(QStringLiteral("my_holder"), file);
		QVERIFY(holder != nullptr);
		ReceiverExpression callExpression = receiverBefore(QStringLiteral("    get_env()."),
			QStringLiteral("    get_env().").toUtf8().size());
		QVERIFY(callExpression.found);
		ReceiverResolution call = resolveReceiver(index, tbText, 4, holder, file,
			callExpression);
		QVERIFY(call.resolved);
		QCOMPARE(call.typeName, QStringLiteral("my_env"));

		ReceiverExpression callChain = receiverBefore(QStringLiteral("    get_env().agent."),
			QStringLiteral("    get_env().agent.").toUtf8().size());
		ReceiverResolution callMember = resolveReceiver(index, tbText, 4, holder, file,
			callChain);
		QVERIFY(callMember.resolved);
		QCOMPARE(callMember.typeName, QStringLiteral("my_agent"));

		ReceiverExpression arrayExpression = receiverBefore(QStringLiteral("    agents[0]."),
			QStringLiteral("    agents[0].").toUtf8().size());
		ReceiverResolution array = resolveReceiver(index, tbText, 4, holder, file,
			arrayExpression);
		QVERIFY(array.resolved);
		QCOMPARE(array.typeName, QStringLiteral("my_agent"));

		const UvmClass *macro = index.findClass(QStringLiteral("macro_class"), file);
		QVERIFY(macro != nullptr);
		QVERIFY(macro->generatedMethods.contains(QStringLiteral("get_type_name")));
		QVERIFY(!apiFallback(QStringLiteral("uvm_phase")).isEmpty());
	}

	void ignoresSequenceCreatesAndCommentedOutCalls() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb.sv"), QStringLiteral(
			"module tb; initial run_test(\"my_test\"); endmodule\n"
			"class my_test extends uvm_test;\n"
			"  my_seq seq;\n"
			"  my_driver drv;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    drv = my_driver::type_id::create(\"drv\", this);\n"
			"    // drv = my_driver::type_id::create(\"commented\", this);\n"
			"  endfunction\n"
			"  task run_phase(uvm_phase phase);\n"
			"    seq = my_seq::type_id::create(\"seq\");\n"
			"  endtask\n"
			"endclass\n"
			"class my_driver extends uvm_component; endclass\n"
			"class my_seq extends uvm_sequence #(my_item); endclass\n"));

		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.roots().size(), 1);
		const Node &rootNode = index.roots().first();
		QCOMPARE(rootNode.children.size(), 1);
		QVERIFY(childNamed(rootNode, QStringLiteral("drv")));
		QVERIFY(!childNamed(rootNode, QStringLiteral("seq")));
		QVERIFY(!childNamed(rootNode, QStringLiteral("commented")));
	}

	void reportsUnresolvedAndForeignParent() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb.sv"), QStringLiteral(
			"class my_test extends uvm_test;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    vendor_env::type_id::create(\"venv\", this);\n"
			"    my_driver::type_id::create(\"drv\", some_parent);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_driver extends uvm_component; endclass\n"));

		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.roots().size(), 1);
		const Node &rootNode = index.roots().first();
		QCOMPARE(rootNode.children.size(), 1);
		QCOMPARE(rootNode.children.first().className, QStringLiteral("vendor_env"));
		QVERIFY(rootNode.children.first().unresolved);
		QCOMPARE(index.unresolvedCount(), 1);
		bool foreignParent = false;
		bool unresolvedWarning = false;
		for (const QString &warning : index.warnings()) {
			if (warning.contains(QStringLiteral("parent 不是 this")))
				foreignParent = true;
			if (warning.contains(QStringLiteral("未解析")))
				unresolvedWarning = true;
		}
		QVERIFY(foreignParent);
		QVERIFY(unresolvedWarning);
	}

	void usesRunTestToOrderRootsAndDetectsInheritance() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb.sv"), QStringLiteral(
			"module tb; initial run_test(\"child_test\"); endmodule\n"
			"class base_test extends uvm_test; endclass\n"
			"class child_test extends base_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_env extends uvm_env; endclass\n"));

		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.testClassCount(), 2);
		QCOMPARE(index.roots().size(), 2);
		QCOMPARE(index.roots().first().className, QStringLiteral("child_test"));
		QVERIFY(index.roots().first().note.contains(QStringLiteral("run_test")));
		QCOMPARE(index.roots().first().children.size(), 1);
		QCOMPARE(index.roots().first().children.first().className, QStringLiteral("my_env"));
	}

	void warnsAboutDuplicateClassAndUsesFirstDefinition() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb.sv"), QStringLiteral(
			"class my_test extends uvm_test;\n"
			"  my_env env;\n"
			"  function void build_phase(uvm_phase phase);\n"
			"    env = my_env::type_id::create(\"env\", this);\n"
			"  endfunction\n"
			"endclass\n"
			"class my_env extends uvm_env;\n"
			"  uvm_analysis_port #(my_item) ap;\n"
			"endclass\n"));
		writeFile(root + QStringLiteral("/dup.sv"), QStringLiteral(
			"class my_env extends uvm_env; endclass\n"));

		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv"), QStringLiteral("dup.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		QCOMPARE(index.roots().size(), 1);
		const Node &env = index.roots().first().children.first();
		QVERIFY(env.className == QStringLiteral("my_env"));
		QVERIFY(env.note.contains(QStringLiteral("重复")));
		QCOMPARE(env.definitionFile, QDir(root).filePath(QStringLiteral("tb.sv")));
		QVERIFY(memberNamed(env, QStringLiteral("ap")));
		bool duplicateWarning = false;
		for (const QString &warning : index.warnings()) {
			if (warning.contains(QStringLiteral("重复定义")))
				duplicateWarning = true;
		}
		QVERIFY(duplicateWarning);
	}

	void diagnosticsCarrySourceLocation() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		const QString broken = QDir(root).filePath(QStringLiteral("broken.sv"));
		writeFile(broken, QStringLiteral(
			"class broken_test extends uvm_test;\n"
			"  int value;\n"));
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("broken.sv")});
		UvmIndex index;
		QVERIFY(index.build(project));
		QVERIFY(!index.diagnostics().isEmpty());
		bool located = false;
		for (const UvmDiagnostic &diagnostic : index.diagnostics()) {
			if (diagnostic.message.contains(QStringLiteral("endclass"))
				&& diagnostic.file == broken) {
				QCOMPARE(diagnostic.line, 0);
				located = true;
			}
		}
		QVERIFY2(located, "结构警告应带源文件与行号");
	}

	void reportsProgressAndStopsWhenCancelled() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.path();
		writeFile(root + QStringLiteral("/tb.sv"), QStringLiteral(
			"class my_test extends uvm_test; endclass\n"));
		const svedit::project::ResolvedProject project = projectWithFiles(root,
			{QStringLiteral("tb.sv")});

		QStringList stages;
		UvmIndex index;
		QVERIFY(index.build(project, true,
			[&](const QString &stage, int, int) {
				stages << stage;
				return true;
			}));
		bool sawFile = false;
		bool sawHierarchy = false;
		for (const QString &stage : stages) {
			if (stage.contains(QStringLiteral("UVM：")))
				sawFile = true;
			if (stage.contains(QStringLiteral("组件层次")))
				sawHierarchy = true;
		}
		QVERIFY(sawFile);
		QVERIFY(sawHierarchy);

		int calls = 0;
		UvmIndex cancelled;
		QVERIFY(!cancelled.build(project, true,
			[&](const QString &, int, int) { return ++calls < 2; }));
		QCOMPARE(calls, 2);
	}
};

QTEST_MAIN(TestUvmIndex)
#include "tst_uvm_index.moc"
