// 接线所需的结构数据：一个父模块 + 它的子实例 + 每个实例所属模块的端口表。
//
// 数据只来自**项目索引 + HDL 解析**（层次树与大纲用的就是这一份），不来自模块图窗口：
// 模块图是视图，接线不该为了拿几句端口信息先开一个页签、再把用户从编辑器切走。
//
// 大设计**按层懒加载**：先展开到预算内的深度，更深的子实例在树里被展开时才解析
// （childrenOf / resolvePath 都是按需逐层走，解析结果按文件缓存）。
#pragma once

#include "project/ProjectIndex.h"

#include <QString>
#include <QStringList>
#include <QVector>

#include <memory>

namespace svedit::diagram {

struct WireUpPort {
	QString name;
	QString direction; ///< input / output / inout / interface
	QString width;     ///< 例如 "[7:0]"；未写为空
};

struct WireUpInstance {
	/// 从父模块往下的实例名路径；直接子实例的长度为 1。
	QStringList path;
	QString instanceName;   ///< path.last()
	QString moduleName;
	/// 子模块定义文件：新建端口要写进这里；解析不到时为空。
	QString definitionFile;
	int instanceLine = 0;
	/// 从父模块名到本实例模块名的链路，用于认递归例化。
	QStringList moduleChain;
	/// 递归例化的停点：本实例本身可以选，但不再往下展开。
	bool recursionStop = false;
	QVector<WireUpPort> ports;

	int depth() const { return path.size(); }
	bool direct() const { return path.size() == 1; }
	QString pathText() const { return path.join(QLatin1Char('.')); }
	/// 上一层实例（depth 1 时为空）。
	QStringList parentPath() const { return path.mid(0, path.size() - 1); }
};

struct WireUpScopeContext;

struct WireUpScope {
	QString parentModule;
	/// 父模块定义文件：`wire` 与两侧连接都写在它里面。
	QString parentFile;
	/// 已经展开出来的实例（按深度优先排序，父在前子在后）；不保证是整棵树。
	QVector<WireUpInstance> instances;
	QStringList warnings;
	/// 因为「模块名已在当前链路里」而停止下钻的实例路径（递归例化）。
	mutable QStringList recursionStops;
	/// 已展开到的层数（1 = 只有直接子实例）。
	int loadedDepth = 0;
	/// 是否还有没展开的下一层（大设计懒加载时为 true）。
	bool hasLazyChildren = false;

	/// 解析该实例所在模块定义里的直接子实例（只解析一层，结果按文件缓存）。
	QVector<WireUpInstance> childrenOf(const WireUpInstance &instance) const;
	/// 按路径逐层解析出实例（没有预先展开到那一层也能解析）。
	bool resolvePath(const QStringList &path, WireUpInstance *out) const;

	bool isValid() const { return !parentModule.isEmpty() && !parentFile.isEmpty(); }
	/// 已经展开出来的实例里按实例名找直接子实例。
	int instanceIndex(const QString &instanceName) const;
	/// 已经展开出来的实例里按路径找。
	int indexForPath(const QStringList &path) const;
	/// 该路径前缀对应的实例（用于取上一层的模块定义文件）。
	int indexForParentOf(const WireUpInstance &instance) const;

	/// 内部：解析上下文（索引 + 当前编辑器原文 + 文件缓存）。
	std::shared_ptr<WireUpScopeContext> context;
};

/// 收集一个模块的接线范围。
/// currentFile/currentText 传入当前编辑器内容：未保存或尚未进索引的文件也要能接线。
/// eagerBudget 是**预先展开**的实例数上限：超过就停在完整的一层，更深的按需加载。
WireUpScope buildWireUpScope(const QString &parentModule,
	const project::ProjectIndex &index, const QString &currentFile, const QString &currentText,
	int eagerBudget = 300);

} // namespace svedit::diagram
