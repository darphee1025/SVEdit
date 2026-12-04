// YAML 格式化：保守策略，只做不会改变语义的整理。
//
// - 缩进中的制表符转换为空格（YAML 禁止用制表符缩进，这是最常见的解析失败原因）；
// - 非内容行去掉行尾空白（块标量与跨行引号内部的行尾空白属于内容，原样保留）；
// - 文件缺少结尾换行时补上。
// 不重排键、不调整缩进宽度、不对齐冒号——没有完整解析器时重排会破坏语义。
#pragma once

#include <QString>

namespace svedit::format {

struct YamlFormatResult {
	QString text;
	int changedLines = 0;
};

/// spacesPerTab：缩进制表符的替换宽度（YAML 惯例 2）。
YamlFormatResult formatYaml(const QString &text, int spacesPerTab);

} // namespace svedit::format
