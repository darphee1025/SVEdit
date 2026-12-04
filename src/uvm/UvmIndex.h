// UVM 静态层次索引：词法级近似，不做 elaboration / factory 覆盖解析。
// 识别的子集：
//   - class ... extends ...（含跨文件继承链，判断 uvm_component / uvm_test）
//   - 类成员声明（TLM 端口、FIFO、组件句柄、普通对象与数据成员）
//   - Type::type_id::create("name", this) 与 create_component("name")
//   - run_test("...") 入口（只用于排序/标注测试根）
// 条件编译、factory override、循环/动态创建都只做标注，不伪造精确结构。
#pragma once

#include "project/ProjectFile.h"
#include "project/ProjectProgress.h"

#include <QHash>
#include <QSet>
#include <QStringList>
#include <QVector>

namespace svedit::project { class ProjectIndex; }

namespace svedit::uvm {

struct UvmClass;

enum class MemberKind {
	Port,
	Fifo,
	Component,
	Object,
	Data,
	Other
};

QString memberKindLabel(MemberKind kind);

struct Member {
	QString name;
	QString type;     ///< 完整声明类型，例如 uvm_analysis_port#(my_item)
	QString typeName; ///< 基础类型名（去掉 #(...) 与包前缀）
	MemberKind kind = MemberKind::Other;
	QString file;
	int line = 0;
	int column = 0;
};

struct Method {
	QString name;
	QString kind;       ///< function / task
	QString returnType; ///< 返回类型（task 为空）
	QString detail;     ///< 声明头部（到方法名，截断）
	QString signature;  ///< 完整声明头（含修饰符、返回类型与参数表，截断）
	int line = 0;
	int column = 0;
	QString definitionFile; ///< 类外定义的实现位置；无实现（pure virtual/未定义）为空
	int definitionLine = -1;
	int definitionColumn = -1;
	bool hasDefinition() const { return !definitionFile.isEmpty() && definitionLine >= 0; }
};

/// 光标落在类外方法定义行时的反查结果。
struct MethodDefinitionHit {
	const UvmClass *owner = nullptr;
	const Method *method = nullptr;
};

struct CreateSite {
	QString instanceName;
	QString typeName;
	QString parentExpression; ///< this / 空 / 其他表达式
	QString receiver;         ///< 等号左侧的句柄名
	QString method;           ///< 所在的 function/task（build_phase 等）
	QString file;
	int line = 0;
	int column = 0;
};

/// 方法重写导航用的轻量引用（按名称匹配，不展开参数列表与 factory 覆盖）。
struct MethodRef {
	QString className;
	QString methodName;
	QString kind;  ///< function / task
	QString file;
	int line = 0;
	int column = 0;
	bool library = false; ///< 来自 -uvm_home 的 UVM 源码
};

struct UvmDiagnostic {
	enum class Severity { Warning, Error };
	Severity severity = Severity::Warning;
	QString message;
	QString file;   ///< 可定位时尽量给出源文件
	int line = -1;  ///< 0 基；-1 表示没有具体行
	int column = 0;
};

struct UvmClass {
	QString name;
	QString baseName;
	QString file;
	int line = 0;
	int endLine = -1;
	QVector<Member> members;
	QVector<Method> methods;
	QStringList generatedMethods; ///< 常见 UVM utility/field 宏生成的方法名（无源码位置）
	QVector<CreateSite> creates;
	bool component = false;
	bool test = false;
	bool duplicate = false;
	bool library = false; ///< 来自 -uvm_home 的 UVM 源码
};

/// 已索引文件里的 package 单位。包装包通常只有 `include/import、不声明类，
/// UVM「文件」视图也需要能把它们列出来并跳转到 package 行。
struct UvmPackage {
	QString name;
	QString file;
	int line = 0;
	bool library = false; ///< 来自 -uvm_home 的 UVM 源码
};

struct Node {
	QString instanceName;
	QString className;
	QString baseName; ///< extends 的基类（词法名）
	QString createFile;
	int createLine = -1;
	int createColumn = 0;
	QString definitionFile;
	int definitionLine = -1;
	bool unresolved = false;
	bool cycle = false;
	bool truncated = false;
	QString note;
	QVector<Member> members;
	QVector<Node> children;
};

class UvmIndex {
public:
	/// evaluateConditionals=false 时保留所有条件分支。
	/// threads>1 时按文件分块并行预处理/解析（块间顺序归并，结果与串行一致）。
	/// macroSource 非空时，未复用影子的文件按项目索引同源继承源文件宏再做条件编译，
	/// 保证与工程索引/编辑器对同一分支的激活判定一致。
	bool build(const project::ResolvedProject &project, bool evaluateConditionals = true,
		const project::ProgressCallback &progress = {}, int threads = 1,
		const QHash<QString, QString> *fileShadows = nullptr,
		const project::ProjectIndex *macroSource = nullptr);
	void clear();

	const QVector<Node> &roots() const { return m_roots; }
	const QStringList &warnings() const { return m_warnings; }
	const QVector<UvmDiagnostic> &diagnostics() const { return m_diagnostics; }
	const QVector<UvmClass> &classes() const { return m_classes; }
	const QVector<UvmPackage> &packages() const { return m_packages; }
	const QStringList &runTestNames() const { return m_runTests; }

	/// 按类名查找；同一文件优先，其次取第一个定义。
	const UvmClass *findClass(const QString &name,
		const QString &preferredFile = QString()) const;
	/// 当前类及全部基类（自身在前），用于继承成员补全/跳转。
	QVector<const UvmClass *> classChain(const UvmClass *cls) const;
	/// 去重并排序的全部类名（含 UVM 源码库）。
	QStringList classNames() const;

	/// 类内直接声明且方法名位于 line（0 基）的方法；用于右键定位方法声明。
	const Method *methodAtLine(const UvmClass &cls, int line) const;
	/// 光标落在类外方法定义行（file:line）时，反查其所属类与声明。
	MethodDefinitionHit methodDefinitionAt(const QString &file, int line) const;
	/// cls 的祖先中直接声明同名方法的类（近→远）。按名称匹配，不比较参数列表。
	QVector<MethodRef> overriddenMethods(const UvmClass &cls, const QString &methodName) const;
	/// 继承自 cls（可隔代）且直接声明同名方法的子类方法，按类名排序。
	QVector<MethodRef> overridingMethods(const UvmClass &cls, const QString &methodName) const;

	bool hasHierarchy() const { return !m_roots.isEmpty(); }
	int classCount() const { return static_cast<int>(m_classes.size()); }
	int componentClassCount() const { return m_componentClassCount; }
	int testClassCount() const { return m_testClassCount; }
	int instanceCount() const { return m_nodeCount; }
	int unresolvedCount() const { return m_unresolvedCount; }
	bool truncated() const { return m_truncated; }

private:
	void addWarning(const QString &warning);
	void addWarning(const QString &warning, const QString &file, int line, int column = 0);
	void addError(const QString &message, const QString &file, int line, int column = 0);
	void addDiagnostic(UvmDiagnostic::Severity severity, const QString &message,
		const QString &file, int line, int column);

	QVector<UvmClass> m_classes;
	QVector<UvmPackage> m_packages;
	QVector<Node> m_roots;
	QStringList m_runTests;
	QStringList m_warnings;
	QVector<UvmDiagnostic> m_diagnostics;
	QSet<QString> m_warningSet;
	QHash<QString, int> m_firstClass;
	int m_componentClassCount = 0;
	int m_testClassCount = 0;
	int m_nodeCount = 0;
	int m_unresolvedCount = 0;
	bool m_truncated = false;
};

} // namespace svedit::uvm
