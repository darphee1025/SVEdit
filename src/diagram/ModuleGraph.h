// 模块图数据：一个模块定义的端口、子实例、直接网络连接与 assign 目录。
// 只做词法/结构级分析，不展开 assign、generate 或参数化。
#pragma once

#include "hdl/HdlStructure.h"
#include "project/ProjectIndex.h"

#include <QRectF>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::diagram {

struct PortInfo {
	QString name;
	QString direction; ///< input / output / inout / interface
	QString type;
	QString width;
	int line = 0;
	bool interfacePort = false;
};

struct BlockInfo {
	QString instanceName;
	QString moduleName;
	QString file;
	int line = 0;
	bool unresolved = false;
	QVector<PortInfo> ports;
};

struct ConnectionInfo {
	int block = -1;       ///< blocks 下标
	QString port;         ///< 子模块形式端口
	QString parentSignal; ///< 父层同名网络；表达式连接为空
	QString expression;   ///< 原始表达式
	QString net;          ///< 图上网络名/表达式（简单引用统一收敛到基名）
	/// 表达式里引用到的、父层声明过的信号名（简单引用就是基名，拼接/运算则是各操作数）。
	/// 用于筛选：全部被隐藏时这条连接也不画。
	QStringList referencedSignals;
	bool childInput = false;
	bool childOutput = false;
	QString file;
	int line = 0;
	int column = 0;
};

struct AssignRelation {
	QString text;
	QStringList lhs;
	QStringList rhs;
	int line = 0;
	int column = 0;
};

struct SignalInfo {
	QString name;
	QString kind; ///< port / declaration / assign / implicit
	QString direction;
	QString width;
	int line = 0;
	bool topPort = false;
	bool structural = false; ///< 已参与结构连接
	bool assignOnly = false;  ///< 只通过 assign 出现
	/// 隐式线网：只作为实例端口连接表达式出现、本模块从未声明。它确实驱动一根网络，
	/// 所以按结构信号参与显示与隐藏，但在筛选面板里单独成类（与大纲、源码标记同一来源）。
	bool implicitNet = false;
};

struct ModuleGraph {
	QString moduleName;
	QString file;
	int line = 0;
	QVector<PortInfo> topPorts;
	QVector<BlockInfo> blocks;
	QVector<ConnectionInfo> connections;
	QVector<AssignRelation> assigns;
	QVector<SignalInfo> signalList;
	QStringList warnings;
	QSet<QString> declaredSignals;
	QSet<QString> structuralSignals;
	/// 隐式线网名（本模块未声明、只作为实例连接表达式出现）：与 hdl::findImplicitNets() 同源。
	QSet<QString> implicitSignals;
};

/// 一束同方向网络：模块 A→模块 B，或顶层输入→模块、模块→顶层输出。
/// fromBlock=-1 表示顶层输入边界，toBlock=-1 表示顶层输出边界。
enum class BundleKind {
	ModuleToModule,
	TopInputToBlock,
	BlockToTopOutput,
	/// 画布合成：共享的顶层输入/输出总线（不是 buildBundles 的输出）。
	TopInputBus,
	TopOutputBus,
};

struct BundleInfo {
	BundleKind kind = BundleKind::ModuleToModule;
	int fromBlock = -1;
	int toBlock = -1;
	QStringList nets;
	/// 束在源端（fromBlock）与目标端（toBlock）涉及的形式端口名，与 nets 一一对应但不保证
	/// 同序；供画布端口方块反查「这个方块是哪个端口」。同一端口可能因多条网络重复出现，
	/// 由使用方去重。顶层边界端的端口名为空。
	QStringList fromPorts;
	QStringList toPorts;
};

/// 把可见的结构连接聚合成束：同一“模块对 + 方向”或顶层边界 + 方向，至少 minNets 根网络才成束。
/// split 中的网络、无法定位源端/目标端、以及成束后不足 minNets 根的网络写入 individualNets，
/// 由调用方按普通细线单独绘制。hidden 中的网络不参与任何输出。
/// ELK 画布传 minNets=1：单根网络也作为一条（单网）束参与布局，避免只有零散单线时画布为空。
QVector<BundleInfo> buildBundles(const ModuleGraph &graph, const QSet<QString> &hidden,
	const QSet<QString> &split, QSet<QString> *individualNets = nullptr,
	const QSet<QString> &hiddenBlocks = {}, int minNets = 2);

/// currentText 非空时优先用于当前模块的解析；子模块定义从项目索引取。
ModuleGraph buildModuleGraph(const QString &moduleName, const QString &file, int line,
	const project::ProjectIndex &index, const QString &currentText = QString());

} // namespace svedit::diagram
