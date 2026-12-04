// HDL 结构解析（R10/R11 共用）：词法级、容错，不做 elaboration。
// 明确支持的子集：
//   - module / interface / package / class / program 及其 end* 配对（按栈配对，缺 end 不卡死）
//   - ANSI 端口（input/output/inout + 类型 + 位宽 + 名字）与非 ANSI 端口（端口表列名 + 体内方向声明）
//   - parameter / localparam；logic/wire/reg 等常见信号声明
//   - function / task 及其名字
// 注释与字符串在解析前被抹成空格，不影响结构判断。
#pragma once

#include <QString>
#include <QStringList>
#include <QSet>
#include <QVector>

namespace svedit::hdl {

struct HdlPort {
	QString name;
	QString direction; ///< input / output / inout；未知为空
	QString type;      ///< logic / wire / reg …；未写为空
	QString width;     ///< 例如 "[7:0]"；未写为空
	int line = 0;      ///< 0 基
	/// interface 端口（例如 my_if bus、my_if.master bus）；direction 记作 interface。
	bool interfacePort = false;
	QString modport;
};

struct HdlNamed {
	QString name;
	QString kind;   ///< parameter / localparam / logic / wire / reg …
	QString width;
	QString memory;  ///< 未打包数组维度，例如 "[0:15]"
	int line = 0;
};

struct HdlRoutine {
	QString kind; ///< function / task
	QString name;
	QString scope; ///< 类外定义时的类名（foo::bar 的 foo）；单元内为空
	QString signature;  ///< 声明头（含参数表），空白已归一化，供补全/悬停显示
	QString returnType; ///< function 的返回类型；task、void 与构造函数为空
	int line = 0;
};

struct HdlConnection {
	QString port;       ///< 命名连接 .port(expr)；位置连接与 .* 为空
	int position = -1;  ///< 位置连接序号；命名连接为 -1
	QString expression; ///< 括号内原文（已去首尾空白）
	bool wildcard = false; ///< .* 隐式同名连接：端口名要按子模块端口展开才知道
	/// 通配连接的命名基址：`.*base` 里的 `base`（端口名按它的成员匹配，不是本层同名信号）。
	/// 只有 wildcard 为真时才可能非空；单个 .* 恒为一个连接，基址不再另记一条。
	QString wildcardBase;
	int line = 0;       ///< 表达式起始行（0 基）
	int column = 0;     ///< 表达式起始 UTF-8 字节列
	int portLine = -1;  ///< 命名连接的形式端口名所在行（0 基）
	int portColumn = 0; ///< 形式端口名的 UTF-8 字节列
	int portOffset = -1; ///< 形式端口名在原文中的字符偏移；AUTO 判断显式连接先后用
};

struct HdlInstance {
	QString moduleName;   ///< 被例化的模块/接口名
	QString instanceName; ///< 实例名
	int line = 0;         ///< 实例名所在行（0 基）
	bool inGenerate = false;
	bool arrayed = false; ///< u[3:0] 形式
	QVector<HdlConnection> connections;
	/// 参数覆盖 #(...)；AUTOINSTPARAM 与语法分析用。
	QVector<HdlConnection> parameterConnections;
	int parameterOpenOffset = -1;   ///< #( 的左括号字节偏移
	int parameterCloseOffset = -1;  ///< 参数表右括号字节偏移
	int connectionOpenOffset = -1;  ///< 端口连接表左括号字节偏移
	int connectionCloseOffset = -1; ///< 端口连接表右括号字节偏移
};

struct HdlUnit {
	QString kind; ///< module / interface / package / class / program
	QString name;
	int line = 0;
	int endLine = -1; ///< -1 表示没找到 end*（未闭合）
	int endOffset = -1; ///< end* token 的字节偏移；闭合单元体内扫描的上界
	QVector<HdlPort> ports;
	QVector<HdlNamed> params;
	QVector<HdlNamed> declarations;
	QVector<HdlRoutine> routines;
	QVector<HdlInstance> instances;
	/// typedef enum {...} 里列出的枚举元素名（词法级收集，供补全；不区分作用域）。
	QStringList enumMembers;
	/// 头部端口表是否使用 ANSI 风格（端口表内直接写 input/output）。
	bool ansiPorts = false;
	int portListOpenOffset = -1;   ///< 头部端口表左括号字节偏移
	int portListCloseOffset = -1;  ///< 头部端口表右括号字节偏移

	bool closed() const { return endLine >= 0; }
	bool hasBody() const { return kind == QLatin1String("module") || kind == QLatin1String("interface"); }
};

/// 隐式线网的一次出现：只作为实例端口连接表达式出现、本单元从未声明的标识符。
struct HdlImplicitNet {
	QString name;      ///< 标识符本身
	int line = 0;      ///< 0 基
	int column = 0;    ///< UTF-8 字节列（与 HdlConnection 同一口径）
	int length = 1;    ///< 字符数
	QString port;      ///< 所在连接的形式端口名；位置连接为空
	QString instance;  ///< 所在实例名
	/// 引用它的那条例化语句的起始行（0 基）。补声明必须插在**这一行之前**，
	/// 而不是连接行——连接行在 `( ... )` 里面，往里插 `wire` 会得到非法 Verilog。
	int instanceLine = -1;
	int offset = -1;   ///< 表达式内字符偏移，供逐条画标记时复核
};

/// 可直接定位到当前文件的结构问题；位置按原文 0 基行、UTF-8 字节列记录。
struct HdlDiagnostic {
	int offset = -1;
	int line = -1;
	int column = 0;
	QString code;
	QString message;
};

struct HdlDocument {
	QVector<HdlUnit> units;
	/// 类外定义的 Class::method 与 $unit 作用域的 function/task（不属于任何单元）。
	QVector<HdlRoutine> externalRoutines;
	QStringList notes; ///< 降级原因（未闭合、端口表无法解析等），供大纲原样展示
	/// 与 notes 同源的实时诊断；notes 继续兼容大纲/索引消费者。
	QVector<HdlDiagnostic> diagnostics;
	/// 文件级抑制集：隐式线网判定用（词法级，不做跨文件解析）。
	QSet<QString> macroNames; ///< `define 定义过的宏名，连接里出现不算隐式线网
	QSet<QString> loopNames;  ///< genvar / for 循环变量，不作完整声明跟踪
	bool defaultNetTypeNone = false; ///< `default_nettype none 生效时不产生隐式线网
};

HdlDocument parseHdl(const QString &text);

/// 单一检测源：本单元里只出现在实例端口连接表达式、却从未声明的标识符。
/// 大纲「隐式」分组、模块图筛选分类、编辑器标记与修复动作都读它，不各算各的。
/// 判定是词法级 + 文件内的：不知道其他文件里有没有同名 package 常量，因此宁可少报——
/// 抑制清单（宏名、循环变量、层次成员、作用域解析、字面量的一部分、`default_nettype none`）
/// 见实现；边界与理由同步记录在 docs/行为契约.md。
QVector<HdlImplicitNet> findImplicitNets(const HdlUnit &unit, const HdlDocument &document);

/// 注释与字符串替换为空格、保留长度与换行；补全与信号追踪共用同一扫描基线。
QString sanitizeHdl(const QString &text);

/// 取包含指定 0 基行的最小单元；没有则返回 nullptr。
const HdlUnit *unitAtLine(const HdlDocument &document, int line);

/// 生成命名连接 + 参数覆盖骨架（不猜测外部信号：右侧一律与左侧同名）。
QString generateInstance(const HdlUnit &unit, const QString &instanceName);

} // namespace svedit::hdl
