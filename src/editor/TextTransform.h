// 保存前的文本变换：目前只有 Tab 转空格。
#pragma once

#include <QString>

namespace svedit {

/// 按显示列把每个 Tab 展开到下一个 tab stop；保留换行与非 Tab 字符。
QString tabsToSpaces(const QString &text, int tabWidth);

} // namespace svedit
