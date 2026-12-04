// 内置 Lint：不依赖外部工具的保守规则。只报语义上几乎无歧义的问题，
// 并支持 `// svedit lint_off [规则id]` / `// svedit lint_on [规则id]` 抑制。
#pragma once

#include "issues/Issues.h"

#include <QStringList>
#include <QVector>

namespace svedit::lint {

/// 扫描一组 Verilog/SystemVerilog 文件；origin 通常为 "lint:builtin"。
/// 文件读不到或非 HDL 由调用方过滤，这里失败时静默跳过。
QVector<issues::Issue> scanBuiltinRules(const QStringList &files,
	const QString &origin = QStringLiteral("lint:builtin"));

} // namespace svedit::lint
