#pragma once

#include "issues/Issues.h"
#include "lint/LintTool.h"

#include <QString>
#include <QVector>

namespace svedit::lint {

/// slang --diag-json 的输出文件。error 非空时描述读取失败原因。
QVector<issues::Issue> parseSlangJsonFile(const QString &path, const QString &origin,
	const QString &baseDir, QString *error = nullptr);

/// Verilator 的 `%Error: file:line:col: ...` / `%Warning-CODE: ...` 输出。
QVector<issues::Issue> parseVerilatorOutput(const QString &output, const QString &origin,
	const QString &baseDir);

/// 用户自定义工具：逐行匹配关键字正则，优先取命名组 file/line/col/message/severity。
QVector<issues::Issue> parseKeywordOutput(const QString &output,
	const QVector<KeywordRule> &rules, const QString &origin, const QString &baseDir);

/// 兜底解析 `file:line[:col]: error|warning: message`（slang 非 JSON 错误、部分编译器）。
QVector<issues::Issue> parseCompilerOutput(const QString &output, const QString &origin,
	const QString &baseDir);

} // namespace svedit::lint
