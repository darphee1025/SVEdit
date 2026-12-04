// Verilog 数字字面量解析：'h/'o/'b/'d、可选位宽与 s，供悬停进制提示。
#pragma once

#include <QString>

namespace svedit::num {

struct NumberInfo {
	bool valid = false;
	QString token;
	int originalBase = 10; ///< 2/8/10/16
	int width = -1;        ///< 显式位宽；-1 表示未写
	bool signedLiteral = false;
	bool hasUnknown = false;   ///< 含 x/z/?
	bool tooLarge = false;     ///< 超过 128 位
	unsigned __int128 value = 0;
};

NumberInfo parseVerilogNumber(const QString &token);

QString baseLabel(int base);
QString formatUnsigned(unsigned __int128 value, int base);
QString formatBinaryGrouped(const QString &binary);

} // namespace svedit::num
