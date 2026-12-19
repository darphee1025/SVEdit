// 信号跳转落点计算（纯逻辑，不碰 UI）：「跳转到赋值」「向上一级」「进入子模块」。
// 落点口径与 SignalTracer 共用同一套连接匹配与标识符判定（instanceConnectionsForPort /
// connectionPort / declaredIdentifiers / containsIdentifier），避免两处对「连没连上」给出不同结论。
// 位置一律是 0 基行 + UTF-8 字节列；字符偏移（实例括号、端口名）只在本文件内部换算。
#pragma once

#include "analysis/SignalTrace.h"
#include "hdl/HdlStructure.h"

#include <QString>
#include <QVector>

namespace svedit::analysis {

enum class JumpKind {
	LocalAssignment,      ///< 本模块内被赋值（连续赋值 / 过程赋值 / 声明初始化）
	ChildConnection,      ///< 子模块实例上，本信号被该实例的输出端口接出（模块边界）
	ChildPortDeclaration, ///< 子模块里形式端口的 input/output 声明行
	ParentConnection,     ///< 父模块里例化本模块、该端口被连接的位置（模块边界）
	ParentInstance,       ///< 父模块里例化本模块的那一行
	LocalPortDeclaration, ///< 本模块端口的 input/output 声明行
	ChildModule,          ///< 子模块定义
};

struct JumpSite {
	bool valid = false;
	JumpKind kind = JumpKind::LocalAssignment;
	QString file;          ///< 空表示当前文件
	int line = 0;          ///< 0 基
	int column = -1;       ///< UTF-8 字节列；-1 表示只定位不选中
	int length = 0;        ///< 选中长度（UTF-8 字节）
	QString symbol;        ///< 落点处应选中的标识符
	QString module;        ///< 落点所属模块
	QString instanceName;  ///< 父/子实例名（边界落点）
	int instanceLine = -1; ///< 父/子实例所在行（0 基）
	QString detail;        ///< 状态栏说明
	QString nextModule;    ///< 连接另一端的模块和信号；表达式、常量不继续
	QString nextSignal;
};

QString jumpKindLabel(JumpKind kind);

/// 当前光标所在单元：文件 + 解析结果 + 原文（端口声明定位按原文词边界）。
struct JumpScope {
	QString file;
	QString text;
	hdl::HdlUnit unit;
};

/// 跳转可见的全部单元：原文按需取，实例位置上的 `define 宏模块名可展开。
struct JumpWorld {
	QVector<TraceUnit> units;
	TraceTextProvider textProvider;
	ModuleNameResolver moduleResolver;

	QString resolve(const QString &name) const;
	/// 按模块名取单元（宏名先展开；同名取第一个，与索引「第一个 wins」一致）。
	const TraceUnit *module(const QString &name) const;
	QString textOf(const QString &file) const;
};

/// 光标所在的实例连接上下文：例化行 / 连接内部 / 都不是。
struct ConnectionContext {
	bool onInstanceLine = false;
	bool inConnection = false;
	hdl::HdlInstance instance;
	hdl::HdlConnection connection;
};

/// 判断 (line, byteColumn) 是否落在 unit 里某个实例的端口连接表内，并定位到具体那一条连接：
/// 光标正落在形式端口名上时取那条命名连接，否则取起点不晚于光标的最后一条连接。
ConnectionContext connectionContextAt(const hdl::HdlUnit &unit, const QString &text, int line,
	int byteColumn);

/// 按追踪面板同一口径取驱动结果（本模块赋值 + 跨模块连接）。
TraceResult traceDrivers(const JumpWorld &world, const JumpScope &scope, const QString &symbol,
	int line);

/// 驱动结果里属于本模块赋值的位置（同一位置只留一处，按行序）。
QVector<JumpSite> localAssignmentSites(const TraceResult &drivers, const QString &scopeFile);

/// 子模块实例把 symbol 接出来的连接（形式端口为 output/inout），落点选在形式端口名上。
QVector<JumpSite> childDriverSites(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol);

/// 父模块里例化 scope 且连接了 portName 的位置（落点选在形式端口名上）。
QVector<JumpSite> parentConnectionSites(const JumpWorld &world, const JumpScope &scope,
	const QString &portName);

/// 父模块里例化 scope 的实例行（内部信号「向上」用）。
QVector<JumpSite> parentInstanceSites(const JumpWorld &world, const JumpScope &scope);

/// 单元里端口的 input/output 声明行落点；没有方向声明行时退回端口表行。
JumpSite portDeclarationSite(const hdl::HdlUnit &unit, const QString &file, const QString &text,
	const QString &portName);

/// 被例化模块的定义落点；工程里找不到该模块时 valid=false。
JumpSite childModuleSite(const JumpWorld &world, const hdl::HdlInstance &instance);

/// 「跳转到赋值」的落点：本模块赋值 + 子模块输出连接（模块边界），按行序。
QVector<JumpSite> assignmentSites(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol, int line);

/// 输入/双向端口被赋值的位置：父模块连接优先；没有父模块时退回本模块的 input 声明行。
QVector<JumpSite> inputPortAssignmentSites(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol);

/// 光标落在实例连接上时的续跳（跨模块边界需要再点一次）：
/// 形式端口是 output/inout → 进入子模块并落到该形式端口的 input/output 声明；
/// 形式端口是 input → 返回父层实际信号，由调用方在本层继续找它的赋值。
struct BoundaryContinuation {
	bool found = false;
	bool enterChild = false;
	QString signal;
	JumpSite site;
};

BoundaryContinuation boundaryContinuation(const JumpWorld &world, const JumpScope &scope,
	const ConnectionContext &context, const QString &symbol);

struct DriverPaths {
	QVector<QVector<JumpSite>> paths;
	bool truncated = false;
};

// 只穿过端口和简单连线，遇到赋值或表达式就停止。不同实例保留各自的路径。
DriverPaths driverPaths(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol, int line, const JumpSite &firstChild = {});

/// 「向上一级」的落点：端口 → 父模块连接（没有父模块时本模块端口声明行）；
/// 内部信号 → 父模块例化行。空表示没有可退回的位置。
QVector<JumpSite> upSites(const JumpWorld &world, const JumpScope &scope, const QString &symbol);

/// 「进入子模块」的落点：光标在连接里 → 子模块 + 被连接形式端口的声明行；
/// 光标在例化行 → 子模块定义。都不是则 valid=false（调用方弹子模块选择）。
JumpSite enterSite(const JumpWorld &world, const JumpScope &scope, const ConnectionContext &context);

/// 光标正落在哪个落点上（同一文件、同一行、列落在选中范围内）；不在返回 -1。
int siteIndexAt(const QVector<JumpSite> &sites, const QString &currentFile, int line, int column);

/// 连续点击时的下一个落点：光标正落在某个落点上 → 它的下一个（回绕）；
/// 否则取光标之后的第一个同文件落点；都没有则取第一个。空列表返回 -1。
int nextSiteIndex(const QVector<JumpSite> &sites, const QString &currentFile, int line, int column);

} // namespace svedit::analysis
