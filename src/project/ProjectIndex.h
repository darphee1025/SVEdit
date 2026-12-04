// 项目模块索引：解析文件列表中的源文件，按实例关系生成静态层次树。
// 不做 elaboration：generate/ifdef 条件、参数覆盖和重复定义都只做标注，不伪造精确结构。
#pragma once

#include "hdl/HdlStructure.h"
#include "project/ProjectFile.h"
#include "project/ProjectProgress.h"

#include <QHash>
#include <QSet>
#include <QMap>
#include <QStringList>
#include <QVector>

namespace svedit::project {

struct HierarchyNode {
	QString instanceName;   ///< 根节点为空
	QString moduleName;
	QString resolvedModule; ///< 非空表示 moduleName 其实是 `define 宏，真模块名是这个
	QString instanceFile;   ///< 实例所在的父文件；根节点为空
	int instanceLine = -1;  ///< 0 基
	QString definitionFile;
	int definitionLine = -1;
	int definitionEndLine = -1;
	bool unresolved = false;
	bool duplicateDefinition = false;
	bool inGenerate = false;
	bool arrayed = false;
	bool cycle = false;
	QString note;
	QVector<HierarchyNode> children;
};

class ProjectIndex {
public:
	struct Definition {
		QString file;
		int line = -1;
		int endLine = -1;
		int unitIndex = -1;
	};

	struct MacroDefinition {
		QString name;
		QString parameters; ///< 函数式宏参数原文
		QString value;
		QString file; ///< 空表示来自 +define+/ -define 选项而非源码
		int line = -1;
		bool functionLike = false;
	};

	struct ParsedUnit {
		QString file;
		hdl::HdlUnit unit;
	};

	/// 项目提示及其可定位的源文件（file 为空表示没有对应位置）。
	struct Warning {
		QString message;
		QString file;
		int line = -1;
		/// project = 工程索引自身；hdl = 单文件结构解析降级；preprocess = 条件/include 诊断。
		QString origin = QStringLiteral("project");
		QString code;
	};

	/// 项目级隐式线网：建索引时顺手算好，面板不必重新打开/解析全部文件。
	struct ImplicitNet {
		QString file;
		hdl::HdlImplicitNet net;
	};

	/// evaluateConditionals=false 时保留所有条件分支（调试/对照用）。
	/// progress 可在每个文件前更新界面并请求取消；为空时不产生额外开销。
	/// 单遍解析：显式文件按 .f 顺序串行预处理，前面文件（含其 include 链）的 `define
	/// 向后传给后面的文件，后面的定义不回溯；文档结构按文件分块并行。
	bool build(const ResolvedProject &project, bool evaluateConditionals = true,
		const ProgressCallback &progress = {}, int threads = 1,
		QHash<QString, QString> *fileShadows = nullptr);
	void clear();

	const QVector<HierarchyNode> &roots() const { return m_roots; }
	const QStringList &warnings() const { return m_warnings; }
	const QVector<Warning> &warningDetails() const { return m_warningDetails; }
	const QVector<ImplicitNet> &implicitNets() const { return m_implicitNets; }
	const QVector<ParsedUnit> &parsedUnits() const { return m_units; }
	/// 实际索引过的文件：项目显式文件 + 递归发现的 include 文件。
	const QStringList &indexedFiles() const { return m_indexedFiles; }
	/// `include 的一条直接边：子文件与指令所在行（0 基）。
	struct IncludeEdge {
		QString path;
		int line = 0;
	};
	/// 文件 → 它直接 `include 的文件（只含激活分支，按出现顺序去重）。
	const QHash<QString, QVector<IncludeEdge>> &includeChildren() const
	{
		return m_includeChildren;
	}
	int includedFileCount() const { return m_includedFileCount; }
	/// 全部模块名（按名称排序，供补全/追踪使用）。
	QStringList moduleNames() const;
	/// 全部宏名（按名称排序，供补全使用）。
	QStringList macroNames() const;
	/// 全项目 typedef enum 的枚举元素名（去重，按首次出现顺序），供补全使用。
	const QStringList &enumMembers() const { return m_enumMembers; }
	QVector<Definition> definitions(const QString &moduleName) const {
		return m_definitions.value(resolvedModuleName(moduleName));
	}
	QVector<MacroDefinition> macros(const QString &name) const {
		return m_macros.value(name);
	}
	/// 该宏是否在 file 自身里定义过（不查 include 链）。
	/// 用于把本文件的 define 留给预处理按源码顺序生效，避免 `ifndef 自守护被提前判为已定义。
	bool macroDefinedInFile(const QString &name, const QString &file) const;
	/// 全工程宏名 → 值；与 macros()/跳转同口径：同名优先取有源码位置的那条。
	/// 构建索引时一次算好，供编辑器条件编译直接读取，避免每次分析都重建。
	const QMap<QString, QString> &macroValuesByName() const { return m_macroValues; }
	/// 条件编译预处理初值（编辑器与索引同源）：项目 -define 宏优先，再注入索引里任何文件
	/// 定义过的宏；本文件自定义的宏不提前注入，留给预处理按源码顺序生效（保住 `ifndef 自守护）。
	QMap<QString, QString> conditionalPredefined(const QStringList &projectDefines,
		const QString &file) const;
	/// 同 conditionalPredefined，但基于已算好的初值 map 继续注入（供 UVM 索引复用同一口径）。
	QMap<QString, QString> inheritInto(QMap<QString, QString> base, const QString &file) const;
	/// 实例位置写的名字其实是 `define 宏（宏值为某模块名）时返回该模块名，否则原样返回。
	/// 所有按模块名查表的入口都先过这一步，层次/顶层/模块图/追踪口径一致。
	QString resolvedModuleName(const QString &name) const;
	/// 按模块名取索引**选定**的那条定义单元（宏名先展开，重复定义沿用「第一个 wins」约定）。
	/// 模块图、形式端口跳转、AUTOINST 等「这个名字是哪个单元」的查表都走这里，
	/// 避免各处按自己的扫描顺序挑，结果与层次树/跳转不一致。找不到返回 nullptr。
	const ParsedUnit *moduleUnit(const QString &moduleName) const;
	QString definitionFile(const QString &moduleName) const;
	/// 子模块端口的声明方向（input/output/inout）；未知返回空。
	QString portDirection(const QString &moduleName, const QString &portName) const;
	int definitionLine(const QString &moduleName) const;

	int fileCount() const { return m_fileCount; }
	int missingCount() const { return m_missingCount; }
	int parsedFileCount() const { return m_parsedFileCount; }
	int moduleCount() const { return m_definitions.size(); }
	int instanceCount() const { return m_instanceCount; }
	int unresolvedCount() const { return m_unresolvedCount; }
	int duplicateCount() const { return m_duplicateCount; }

private:
	HierarchyNode buildNode(const QString &moduleName, const QString &instanceName,
		const QString &instanceFile, int instanceLine, bool inGenerate, bool arrayed,
		QStringList &stack, int depth, int *nodeCount);
	void addDefinition(const QString &name, const Definition &definition);
	/// 全部文件与宏都收齐后，把「值为某模块名的对象宏」登记成该模块的别名。
	void buildModuleAliases();
	void addWarning(const QString &message, const QString &file = QString(), int line = -1,
		const QString &origin = QStringLiteral("project"), const QString &code = QString());
	/// 单遍解析：重置解析态→显式文件按 .f 顺序串行预处理（宏向后传递）并按块并行建结构→
	/// include 文件随后独立索引→收项目 -define 宏→算 m_macroValues。返回 false 表示被取消。
	bool runParsePass(const ResolvedProject &project, bool evaluateConditionals,
		const ProgressCallback &progress, int threads, QHash<QString, QString> *fileShadows,
		int baseWarningCount);

	QVector<ParsedUnit> m_units;
	QVector<ImplicitNet> m_implicitNets;
	QStringList m_indexedFiles;
	QHash<QString, QVector<IncludeEdge>> m_includeChildren;
	int m_includedFileCount = 0;
	QHash<QString, QVector<Definition>> m_definitions;
	QHash<QString, QVector<MacroDefinition>> m_macros;
	QMap<QString, QString> m_macroValues;
	QHash<QString, QString> m_moduleAliases; ///< 宏名 → 真模块名（只在字面名不是模块时建立）
	QHash<QString, QHash<QString, QString>> m_portDirections;
	QStringList m_enumMembers;   ///< 全项目枚举元素名（去重，首次出现顺序）
	QSet<QString> m_enumSeen;
	QStringList m_moduleOrder; ///< 按首次定义顺序，保证自动顶层稳定
	QVector<HierarchyNode> m_roots;
	QStringList m_warnings;
	QVector<Warning> m_warningDetails;
	int m_fileCount = 0;
	int m_missingCount = 0;
	int m_parsedFileCount = 0;
	int m_instanceCount = 0;
	int m_unresolvedCount = 0;
	int m_duplicateCount = 0;
	bool m_truncated = false;
};

} // namespace svedit::project
