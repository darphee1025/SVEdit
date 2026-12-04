// 符号定位（右键“跳转到定义”与悬停提示共用）：仅在当前文件内做词法级解析。
// 跨文件的模块定义由 ProjectIndex 补充；这里不猜类型，找不到就返回 None。
#pragma once

#include "hdl/HdlStructure.h"

#include <QString>
#include <QVector>

namespace svedit::hdl {

enum class SymbolKind {
	None,
	Port,
	Signal,
	/// 虚拟接口句柄（`dut_if.`）另一个接口里的端口/体内信号：声明在该 interface 单元。
	InterfaceSignal,
	Parameter,
	Routine,
	Instance,
	Module,
	Macro,
	UvmClass,
	UvmMember,
	UvmMethod,
};

struct SymbolLocation {
	SymbolKind kind = SymbolKind::None;
	QString symbol;
	QString detail;  ///< 声明原文（宏为值）
	QString context; ///< 端口所属模块 / 实例的模块类型 / 例程所属类
	QString signature;  ///< 例程声明头（含参数表）；其他符号为空
	QString returnType; ///< function 返回类型；task 为空
	QString routineKind; ///< function / task；其他符号为空
	QString file;    ///< 空表示当前文件
	int line = -1;   ///< 0 基
	int column = -1; ///< UTF-8 字节列

	bool found() const { return kind != SymbolKind::None; }
};

struct MacroDecl {
	QString name;
	QString parameters; ///< 函数式宏括号内原文；空表示对象式宏
	QString value;      ///< 已拼接续行、去掉末尾反斜杠的值/宏体
	bool functionLike = false;
	int line = 0;       ///< 指令首行（0 基）
	int endLine = 0;    ///< 多行宏的最后一行（0 基）
};

/// 扫描 `define NAME[(params)] value（含函数式宏与多行续行）；供当前文件与项目索引共用。
QVector<MacroDecl> scanMacros(const QString &text);

/// 在 text 内定位 symbol 的声明；line 是引用所在行（0 基），用于选择所属单元。
SymbolLocation resolveLocalSymbol(const QString &text, const QString &symbol, bool macro, int line);

/// 在行内按词边界定位标识符，返回字符下标（找不到返回 -1）。
/// 直接用 `QString::indexOf(name)` 会命中前缀名——`clk` 落在 `clk_en` 里，选中范围就跑偏。
int indexOfIdentifier(const QString &line, const QString &name, int from = 0);

QString symbolKindLabel(SymbolKind kind);

} // namespace svedit::hdl
