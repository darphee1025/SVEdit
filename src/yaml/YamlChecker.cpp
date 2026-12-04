#include "yaml/YamlChecker.h"

#include <QSet>
#include <QStringList>

#include <algorithm>

namespace svedit::yaml {
namespace {

// 超过该大小跳过检查：编辑期诊断不能拖慢大文件的按键响应。
constexpr qsizetype kMaxCheckChars = 2 * 1024 * 1024;

struct ScanState {
	bool inSingleQuote = false;
	bool inDoubleQuote = false;
	int flowDepth = 0;
	int openQuoteLine = -1; ///< 跨行引号起始行（0 基）
	int flowOpenLine = -1;  ///< 最近一次 0→1 的流式开括号所在行
};

struct LineInfo {
	int indent = 0;          ///< 前导空格数
	QString content;         ///< 去掉注释后的整行 trimmed
	bool blank = false;
	bool comment = false;
	bool directive = false;
	bool dashLine = false;   ///< 以 “- ” 开头的序列项
	bool dashOnly = false;   ///< “-” 后没有内容
	int keyColumn = -1;      ///< 映射键首列（含序列项内联键）；-1 = 无键
	int colonColumn = -1;    ///< 顶层冒号列；-1 = 无
	bool colonNeedsSpace = false;
	QString keyText;
	bool valueEmpty = true;
	bool blockScalar = false;///< 值以 | 或 > 开头
};

/// 逐字符扫描一行：维护跨行引号与流式括号状态，识别注释、顶层冒号、键文本。
/// 值里的冒号（如 url: http://x）不会被当作键分隔符：只有后跟空白的第一个冒号
/// 才是键分隔符；键后无空格的冒号按“疑似漏空格”记录。
LineInfo scanLine(const QString &line, int lineIndex, ScanState *state) {
	LineInfo info;
	const int size = line.size();

	int i = 0;
	while (i < size && line.at(i) == QLatin1Char(' '))
		++i;
	info.indent = i;

	bool leading = true; // 尚未遇到非空白字符
	int dashColumn = -1;
	int keyStart = -1;
	int keyEnd = -1;
	int commentStart = -1;
	int topLevelColon = -1;
	bool colonNeedsSpace = false;

	for (int pos = 0; pos < size; ++pos) {
		const QChar ch = line.at(pos);

		if (state->inSingleQuote) {
			if (ch == QLatin1Char('\'')) {
				if (pos + 1 < size && line.at(pos + 1) == QLatin1Char('\''))
					++pos; // '' 是转义的单引号
				else
					state->inSingleQuote = false;
			}
			continue;
		}
		if (state->inDoubleQuote) {
			if (ch == QLatin1Char('\\')) {
				++pos;
				continue;
			}
			if (ch == QLatin1Char('"'))
				state->inDoubleQuote = false;
			continue;
		}
		if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t'))
			continue;

		const bool afterSpace = pos == 0 || line.at(pos - 1) == QLatin1Char(' ')
			|| line.at(pos - 1) == QLatin1Char('\t');
		if (ch == QLatin1Char('#') && afterSpace) {
			// # 前是空白或行首才是注释；a#b 里的 # 属于普通标量
			commentStart = pos;
			break;
		}
		leading = false;

		if (ch == QLatin1Char('\'')) {
			state->inSingleQuote = true;
			if (state->openQuoteLine < 0)
				state->openQuoteLine = lineIndex;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			state->inDoubleQuote = true;
			if (state->openQuoteLine < 0)
				state->openQuoteLine = lineIndex;
			continue;
		}
		if (ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			if (state->flowDepth == 0)
				state->flowOpenLine = lineIndex;
			++state->flowDepth;
			continue;
		}
		if (ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			--state->flowDepth;
			continue;
		}
		if (state->flowDepth > 0)
			continue; // 流式集合内部的冒号/横线不参与块结构判断

		if (ch == QLatin1Char(':')) {
			const bool nextIsSpace = pos + 1 >= size || line.at(pos + 1) == QLatin1Char(' ')
				|| line.at(pos + 1) == QLatin1Char('\t');
			if (topLevelColon < 0) {
				topLevelColon = pos;
				keyEnd = pos;
				colonNeedsSpace = !nextIsSpace && pos + 1 < size;
			}
			continue;
		}
		if (ch == QLatin1Char('-') && dashColumn < 0 && keyStart < 0
			&& topLevelColon < 0 && pos == info.indent) {
			// 只有行内第一个非空白字符是 - 且后随空白才是序列项；
			// `a - b` 这类普通标量里的 - 不算。
			const bool nextIsSpace = pos + 1 >= size || line.at(pos + 1) == QLatin1Char(' ');
			if (nextIsSpace)
				dashColumn = pos;
			continue;
		}
		if (keyStart < 0 && dashColumn >= 0 && topLevelColon < 0)
			keyStart = pos; // 序列项内联映射键的起始
	}
	(void)keyStart;

	info.dashLine = dashColumn >= 0;
	info.colonColumn = topLevelColon;
	info.colonNeedsSpace = colonNeedsSpace;
	if (topLevelColon >= 0) {
		info.keyColumn = info.dashLine ? std::max(keyStart, dashColumn + 1) : info.indent;
		info.keyText = line.mid(info.keyColumn, keyEnd - info.keyColumn).trimmed();
	}
	QString valuePart = topLevelColon >= 0 ? line.mid(topLevelColon + 1)
		: (info.dashLine ? line.mid(dashColumn + 1) : QString());
	const QString trimmedValue = valuePart.trimmed();
	info.valueEmpty = trimmedValue.isEmpty();
	info.blockScalar = trimmedValue.startsWith(QLatin1Char('|'))
		|| trimmedValue.startsWith(QLatin1Char('>'));
	info.dashOnly = info.dashLine && topLevelColon < 0 && info.valueEmpty;

	const QString beforeComment = commentStart >= 0 ? line.left(commentStart) : line;
	info.content = beforeComment.trimmed();
	info.blank = info.content.isEmpty();
	info.comment = !info.content.isEmpty() && info.content.startsWith(QLatin1Char('#'));
	info.directive = !info.blank && !info.comment && line.at(info.indent) == QLatin1Char('%');
	return info;
}

bool isSeparator(const QString &content) {
	return content == QLatin1String("---") || content == QLatin1String("...")
		|| content.startsWith(QLatin1String("--- "));
}

struct Level {
	int indent = 0;
	bool expectsChildren = false;
	bool sawMappingKey = false;
	bool openedBySequence = false;
	/// 上一个同级行是“带取值的映射键”（不是序列项、不是空键）：
	/// 只有这种情况下同级再出现序列项才是错误，连续序列项之间不适用。
	bool lastSiblingWasValuedKey = false;
	QSet<QString> keys;
};

} // namespace

QVector<Issue> checkYaml(const QString &text) {
	QVector<Issue> issues;
	if (text.size() > kMaxCheckChars)
		return issues;

	QString normalized = text;
	normalized.remove(QLatin1Char('\r'));
	const QStringList lines = normalized.split(QLatin1Char('\n'));

	ScanState state;
	QVector<Level> stack;
	int blockScalarParentIndent = -1;

	for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
		const QString &line = lines.at(lineIndex);
		const bool startedInFlow = state.flowDepth > 0;
		const LineInfo info = scanLine(line, lineIndex, &state);

		// 跨行引号：本行是引号内容，不参与结构判断
		if (state.inSingleQuote || state.inDoubleQuote) {
			if (lineIndex + 1 == lines.size()) {
				issues.append({ state.openQuoteLine, 0, Severity::Error,
					QStringLiteral("引号未闭合") });
				state.inSingleQuote = false;
				state.inDoubleQuote = false;
				state.openQuoteLine = -1;
			}
			continue;
		}
		// 流式集合跨行：内部行的缩进不受块规则约束
		if (startedInFlow && state.flowDepth >= 0) {
			if (state.flowDepth > 0 && lineIndex + 1 == lines.size())
				issues.append({ state.flowOpenLine, 0, Severity::Error,
					QStringLiteral("流式集合 [ 或 { 未闭合") });
			continue;
		}
		if (state.flowDepth < 0) {
			issues.append({ lineIndex, info.indent, Severity::Error,
				QStringLiteral("流式集合出现多余的 ] 或 }") });
			state.flowDepth = 0;
		}

		if (info.blank)
			continue;

		// 块标量内容：比父键更深的行都是内容（含看似注释/指令/分隔符的行）
		if (blockScalarParentIndent >= 0) {
			if (info.indent > blockScalarParentIndent)
				continue;
			blockScalarParentIndent = -1;
			if (info.comment)
				continue;
		}

		if (info.comment)
			continue;
		if (info.directive)
			continue;
		if (isSeparator(info.content)) {
			stack.clear();
			continue;
		}

		// ---- 制表符只允许出现在内容里，不允许出现在缩进里 ----
		const int firstTab = line.indexOf(QLatin1Char('\t'));
		if (firstTab >= 0) {
			bool beforeIsSpaceOnly = true;
			for (int k = 0; k < firstTab; ++k) {
				if (line.at(k) != QLatin1Char(' ')) {
					beforeIsSpaceOnly = false;
					break;
				}
			}
			if (beforeIsSpaceOnly)
				issues.append({ lineIndex, firstTab, Severity::Error,
					QStringLiteral("缩进中不允许使用制表符（YAML 只能用空格缩进）") });
		}

		// ---- 缩进层级 ----
		if (stack.isEmpty()) {
			Level level;
			level.indent = info.indent;
			level.openedBySequence = info.dashLine;
			stack.append(level);
		} else if (info.indent > stack.last().indent) {
			if (!stack.last().expectsChildren) {
				if (info.colonColumn >= 0) {
					// 取值行下方更深的缩进里出现新的键：普通标量续行不允许
					// 包含冒号，这一定是缩进错误（PyYAML: mapping values are
					// not allowed in this context）。
					issues.append({ lineIndex, info.indent, Severity::Error,
						QStringLiteral("缩进错误：上一行已有取值，此处不能再开始新的键") });
				} else {
					issues.append({ lineIndex, info.indent, Severity::Warning,
						QStringLiteral("缩进比上一行深：上一行已有取值，此处会被当作多行标量的延续，通常并非本意") });
				}
			}
			Level level;
			level.indent = info.indent;
			level.openedBySequence = info.dashLine;
			stack.append(level);
		} else {
			while (stack.size() > 1 && stack.last().indent > info.indent)
				stack.removeLast();
			if (stack.last().indent != info.indent) {
				// 回退到了从未出现过的缩进层级（含根层级更深的情况）
				issues.append({ lineIndex, info.indent, Severity::Error,
					QStringLiteral("缩进与任何外层都不对齐：应回到某个已有层级的缩进") });
				Level level;
				level.indent = info.indent;
				stack.append(level);
			}
		}

		Level &level = stack.last();

		// ---- 同级混用 ----
		if (info.dashLine) {
			if (level.sawMappingKey && level.lastSiblingWasValuedKey) {
				issues.append({ lineIndex, info.indent, Severity::Error,
					QStringLiteral("同级缩进下，序列项不能紧跟已有取值的映射键") });
			}
		} else if (level.openedBySequence) {
			issues.append({ lineIndex, info.indent, Severity::Error,
				QStringLiteral("此层级以序列开始，同级不能出现映射键（键应再缩进或加 \"- \"）") });
		}

		// ---- 冒号空格与重复键 ----
		if (info.colonColumn >= 0) {
			if (info.colonNeedsSpace) {
				issues.append({ lineIndex, info.colonColumn, Severity::Warning,
					QStringLiteral("冒号后应有空格：\"%1:\" 会被当作普通文本而不是键")
						.arg(info.keyText) });
			}
			if (!info.dashLine && !info.keyText.isEmpty()) {
				if (level.keys.contains(info.keyText))
					issues.append({ lineIndex, info.keyColumn, Severity::Warning,
						QStringLiteral("映射中重复的键：%1").arg(info.keyText) });
				level.keys.insert(info.keyText);
				level.sawMappingKey = true;
			}
			// `-name: x`（- 后无空格）会被当作以 - 开头的键名，按意图大概率是序列项笔误。
			if (!info.dashLine && info.keyText.startsWith(QLatin1Char('-'))) {
				issues.append({ lineIndex, info.indent, Severity::Warning,
					QStringLiteral("序列项的 - 后应有空格：\"%1\" 会被当作以 - 开头的键名")
						.arg(info.keyText) });
			}
		}

		level.expectsChildren = (info.colonColumn >= 0 && info.valueEmpty)
			|| info.dashOnly || info.blockScalar;
		level.lastSiblingWasValuedKey = !info.dashLine && info.colonColumn >= 0
			&& !info.valueEmpty;

		// 序列项内联映射（- key: value）为其键开一个虚拟层级：
		// 缩进到键列的后续行是同级键，而不是多行标量延续。
		if (info.dashLine && info.colonColumn >= 0 && info.keyColumn > info.indent) {
			Level inlineMapping;
			inlineMapping.indent = info.keyColumn;
			inlineMapping.expectsChildren = info.valueEmpty || info.blockScalar;
			inlineMapping.lastSiblingWasValuedKey = !info.valueEmpty;
			inlineMapping.sawMappingKey = true;
			if (!info.keyText.isEmpty())
				inlineMapping.keys.insert(info.keyText);
			stack.append(inlineMapping);
		}

		if (info.blockScalar)
			blockScalarParentIndent = info.keyColumn >= 0 ? info.keyColumn : info.indent;
	}

	if (state.flowDepth > 0)
		issues.append({ state.flowOpenLine, 0, Severity::Error,
			QStringLiteral("流式集合 [ 或 { 未闭合") });
	if (state.inSingleQuote || state.inDoubleQuote)
		issues.append({ state.openQuoteLine, 0, Severity::Error, QStringLiteral("引号未闭合") });

	std::sort(issues.begin(), issues.end(), [](const Issue &a, const Issue &b) {
		if (a.line != b.line)
			return a.line < b.line;
		return a.column < b.column;
	});
	return issues;
}

bool lineIsBlockContent(const QString &text, int lineIndex) {
	QString normalized = text;
	normalized.remove(QLatin1Char('\r'));
	const QStringList lines = normalized.split(QLatin1Char('\n'));
	if (lineIndex < 0 || lineIndex >= lines.size())
		return false;

	ScanState state;
	int blockScalarParentIndent = -1;
	for (int i = 0; i <= lineIndex; ++i) {
		const bool startedInQuote = state.inSingleQuote || state.inDoubleQuote;
		const LineInfo info = scanLine(lines.at(i), i, &state);
		if (state.inSingleQuote || state.inDoubleQuote)
			return startedInQuote; // 跨行引号内部
		if (info.blank)
			continue;
		if (blockScalarParentIndent >= 0) {
			if (info.indent > blockScalarParentIndent)
				return true;
			blockScalarParentIndent = -1;
			if (info.comment)
				continue;
		}
		if (info.comment || info.directive || isSeparator(info.content))
			continue;
		if (info.blockScalar)
			blockScalarParentIndent = info.keyColumn >= 0 ? info.keyColumn : info.indent;
	}
	return false;
}

} // namespace svedit::yaml
