// 内置 Lint：不依赖外部工具的保守规则。只报语义上几乎无歧义的问题，
// 并支持 `// svedit lint_off [规则id]` / `// svedit lint_on [规则id]` 抑制。
#pragma once

#include "issues/Issues.h"

#include <QSet>
#include <QStringList>
#include <QVector>

namespace svedit::lint {

/// `// svedit lint_off [规则id]` / `// svedit lint_on [规则id]` 的逐行状态机。
/// 内置 Lint 与编辑器实时诊断共用同一套口径：指令对所在行及之后的行生效。
class Suppression {
public:
	void applyLine(const QString &line);
	bool suppressed(const QString &rule) const;

private:
	bool m_allOff = false;
	QSet<QString> m_offRules;
};

/// 「非注释代码行含非英文字符」规则 id。
QString nonAsciiRuleId();
/// 规则名后缀「（规则id）」；实时诊断与内置 Lint 都用它拼消息，
/// 保证两处文案逐字一致（Lint 结果按「位置 + 消息」去重）。
QString ruleSuffix(const QString &rule);
/// 非英文字符告警文案（不含规则名后缀）。
/// glyph 为该行首个非英文字符，count 为该行非英文字符个数。
QString nonAsciiMessage(const QString &glyph, int count);

/// 扫描一组 Verilog/SystemVerilog 文件；origin 通常为 "lint:builtin"。
/// 文件读不到或非 HDL 由调用方过滤，这里失败时静默跳过。
QVector<issues::Issue> scanBuiltinRules(const QStringList &files,
	const QString &origin = QStringLiteral("lint:builtin"));

} // namespace svedit::lint
