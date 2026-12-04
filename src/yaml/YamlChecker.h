// YAML 结构检查：面向编辑期的常见格式错误提醒，不是完整 YAML 解析器。
//
// 覆盖高频错误：缩进中的制表符、缩进层级不匹配（悬空 dedent / 无父块的过深缩进）、
// 同级映射键缩进不对齐、`key:value` 冒号后缺空格、同一映射内的重复键、
// 流式集合括号不闭合、引号未闭合。块标量（| 与 >）与跨行引号内部按内容处理，
// 不做结构判断。能正确渲染的合法 YAML 可能因罕见构造被误报时，一律降为警告。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::yaml {

enum class Severity {
	Error,
	Warning,
};

struct Issue {
	int line = 0;      ///< 0 基行号
	int column = 0;    ///< 0 基字符列
	Severity severity = Severity::Error;
	QString message;
};

/// 检查整篇文本；返回按行号升序的问题列表（可能为空）。
QVector<Issue> checkYaml(const QString &text);

/// 单行行尾是否属于内容（块标量/跨行引号内部），供格式化器决定能否去尾随空白。
/// 会从文本开头重新跟踪状态；对大文件建议直接用 checkYaml 的内部状态一次完成。
bool lineIsBlockContent(const QString &text, int lineIndex);

} // namespace svedit::yaml
