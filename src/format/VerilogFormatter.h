// Verilog/SystemVerilog 缩进格式化：调整行首缩进、行尾空白与列对齐；行内只做
// 单行 `#( … )` 参数块空白归一与多行赋值续行缩进，其余行内内容不重排。
#pragma once

#include <QString>

namespace svedit::format {

struct FormatResult {
	QString text;
	int changedLines = 0;
};

/// indentWidth 为每级空格数；useTabs=true 时每级一个制表符。
FormatResult formatVerilog(const QString &text, int indentWidth, bool useTabs);

} // namespace svedit::format
