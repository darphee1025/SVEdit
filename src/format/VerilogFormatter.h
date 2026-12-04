// Verilog/SystemVerilog 缩进格式化：只调整行首缩进与行尾空白，不重排行内内容。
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
