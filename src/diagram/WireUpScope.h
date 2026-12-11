// 接线所需的结构数据：一个父模块 + 它的子实例 + 每个实例所属模块的端口表。
//
// 数据只来自**项目索引 + HDL 解析**（层次树与大纲用的就是这一份），不来自模块图窗口：
// 模块图是视图，接线不该为了拿几句端口信息先开一个页签、再把用户从编辑器切走。
#pragma once

#include "project/ProjectIndex.h"

#include <QString>
#include <QStringList>
#include <QVector>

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
	QVector<WireUpPort> ports;

	int depth() const { return path.size(); }
	bool direct() const { return path.size() == 1; }
	QString pathText() const { return path.join(QLatin1Char('.')); }
	/// 上一层实例（depth 1 时为空）。
	QStringList parentPath() const { return path.mid(0, path.size() - 1); }
};

struct WireUpScope {
	QString parentModule;
	/// 父模块定义文件：`wire` 与两侧连接都写在它里面。
	QString parentFile;
	QVector<WireUpInstance> instances;
	QStringList warnings;
	/// 因为「模块名已在当前链路里」而停止下钻的实例路径（递归例化）。
	QStringList recursionStops;

	bool isValid() const { return !parentModule.isEmpty() && !parentFile.isEmpty(); }
	/// 直接子实例里按实例名找（源实例只能选这一层）。
	int instanceIndex(const QString &instanceName) const;
	/// 任意层级实例按路径找。
	int indexForPath(const QStringList &path) const;
	/// 该路径前缀对应的实例（用于取上一层的模块定义文件）。
	int indexForParentOf(const WireUpInstance &instance) const;
};

/// 收集一个模块的接线范围。
/// currentFile/currentText 传入当前编辑器内容：未保存或尚未进索引的文件也要能接线。
WireUpScope buildWireUpScope(const QString &parentModule,
	const project::ProjectIndex &index, const QString &currentFile, const QString &currentText);

} // namespace svedit::diagram