// 跨模块接线：纯逻辑层。给定“一个父模块里的两个实例端口要连起来”的请求，算出每个文件里
// 要改的精确插入点与文本。不碰控件、不碰项目索引，可单独单测。
//
// 语义（这是最容易写错的地方）：
//   接线发生在**父模块**里：父模块声明一个 net，把源实例的端口与目标实例的端口都接到它上面。
//   如果某一侧的模块还没有该端口，就先在该模块定义里加端口，再在父模块里连上。
//   所以一次接线最多写三个文件：父文件（两条连接 + 一个 wire）、源模块定义、目标模块定义。
//
// 边界与理由见 跨模块接线方案.md §4/§10；对话框见 src/diagram/WireUpDialog。
#pragma once

#include "hdl/HdlStructure.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::diagram {

class WireUpScope;

/// 一次「起 → 止」接线。
struct WireHop {
	// ---- 父模块（两侧实例所在的那个模块）----
	QString parentFile;          ///< 父模块定义文件
	QString parentModule;        ///< 父模块名（用于 wire 声明缩进与报错）
	QString netName;             ///< 连接用的父层网名（空 = 用端口名）

	// ---- 源端实例 ----
	/// 父模块里的实例名；**空表示源端是父模块自己的端口**（跨层接线的中间跳）。
	QString fromInstance;
	QString fromPort;            ///< 该实例上的形式端口名；空表示要新建
	QString fromModule;          ///< 源实例的模块类型名
	QString fromModuleFile;      ///< 源模块定义文件（新建端口时写这里）
	hdl::HdlPort newFromPort;    ///< fromPort 为空时用：要加到源模块定义里的端口

	// ---- 目标端实例 ----
	QString toInstance;
	QString toPort;
	QString toModule;
	QString toModuleFile;
	hdl::HdlPort newToPort;

	/// 是否允许省略 wire 声明（父模块尚无任何声明时，Verilog 隐式线网也能跑；
	/// 默认 false：显式声明，避免 `default_nettype none 下编译失败）。
	bool skipWireDeclaration = false;
};

/// 一处文本插入：在 file 的 offset 处插入 text。
struct WireEdit {
	QString file;
	int offset = 0;          ///< 字符偏移（0 基，UTF-8 解码后的字符计）
	QString text;
	QString label;           ///< 预览列表显示，例如 "端口表 +1"、"u_srcx 增连"
	int line = 0;            ///< 对应源文件 0 基行，供预览定位
	/// 同一文件里多处插入：从后往前应用，避免偏移漂移；同 offset 时用 order 决定先后。
	int order = 0;
};

struct WirePlan {
	QVector<WireEdit> edits;     ///< 已按文件 → 偏移降序排好，可直接逐条应用
	QStringList warnings;        ///< 方向冲突、隐式线网、条件编译等提示
	QStringList errors;          ///< 无法安全写回的错误（有错误时不得应用）
	QStringList touchedFiles;    ///< 去重后的文件列表，按首次出现顺序
	/// 本计划里已经安排过的「文件|端口」→ 方向：多阶接线时后一阶会引用前一阶新建的
	/// 端口，既不能重复插入端口声明，也要能认出它已经有方向。只在本进程内使用。
	QHash<QString, QString> pendingPorts;
};

/// 为一个 hop 计算插入位置与文本。三份原文分别是父模块、源模块、目标模块的定义文本。
/// 返回 false 表示该 hop 无法写回（错误写进 plan.errors）。
bool planHop(const WireHop &hop, const QString &parentText, const QString &fromModuleText,
	const QString &toModuleText, WirePlan *plan);

/// 把多条 hop 合成一份计划：按文件合并，offset 降序排序。
WirePlan buildWirePlan(const QVector<WireHop> &hops,
	const QHash<QString, QString> &textByFile);

/// 把「源实例端口 → 任意层级目标端口」展开成逐跳 hop。
/// 目标深 n 层就产生 n 跳：第 i 跳在 path[0..i-1] 那个模块体里，往 path[i] 上接；
/// 非最后一跳的 toPort 是**该中间模块新建的端口**，方向沿用目标端口方向（信号穿过的
/// 每一级都要一个能收发的端口）。
/// 找不到目标、目标不在 scope 里、或源实例不存在时返回空表并把原因写进 error。
QVector<WireHop> buildWireHops(const WireUpScope &scope, const QString &fromInstance,
	const QString &fromPort, const QStringList &toPath, const QString &toPort,
	const QString &newPortName, const QString &newSourcePortDirection,
	QString *error = nullptr);

} // namespace svedit::diagram