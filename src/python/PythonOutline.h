// Python 大纲：按行首 def/class 与缩进层级生成树。
//
// 这是结构视图，不是 Python 解析器：不做求值，也不判断语句是否合法。
// 唯一需要正确跟踪的跨行状态是三引号字符串——文档字符串里的 "def" / "class"
// 不能变成大纲项。单行字符串与 # 注释里的同名文本同样不计入。
#pragma once

#include "outline/OutlineModel.h"

#include <QString>
#include <QStringList>

namespace svedit::python {

struct OutlineDocument {
	QVector<outline::Entry> entries;
	QStringList notes; ///< 解析提示（如三引号未闭合），供状态行展示
};

/// 解析整篇 Python 文本；行号 0 基，def 项带同一行括号内的参数表。
OutlineDocument parseOutline(const QString &text);

} // namespace svedit::python
