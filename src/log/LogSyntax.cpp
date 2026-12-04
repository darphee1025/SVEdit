#include "log/LogSyntax.h"

#include <QRegularExpression>

namespace svedit::log {

namespace {

void addSpan(QVector<Span> *spans, int lineOffset, int start, int length, int style)
{
	if (length <= 0)
		return;
	spans->append({ lineOffset + start, length, style });
}

const QRegularExpression &uvmLineRe()
{
	static const QRegularExpression re(
		QStringLiteral("^(UVM_INFO|UVM_WARNING|UVM_ERROR|UVM_FATAL)\\b"));
	return re;
}

const QRegularExpression &timeRe()
{
	// UVM 报告器时间：@ 46.10、@ 0.00 ns。
	static const QRegularExpression re(QStringLiteral("@\\s*\\d+(?:\\.\\d+)?(?:\\s*(?:fs|ps|ns|us|ms|s))?"),
		QRegularExpression::CaseInsensitiveOption);
	return re;
}

const QRegularExpression &idRe()
{
	static const QRegularExpression re(QStringLiteral("\\[[^\\]\\s]+\\]"));
	return re;
}

const QRegularExpression &dottedPathRe()
{
	// 层次路径与点分信号名；单段标识符不算。
	static const QRegularExpression re(
		QStringLiteral("[A-Za-z_$][\\w$]*(?:\\.[A-Za-z_$][\\w$]*)+"));
	return re;
}

const QRegularExpression &passedRe()
{
	static const QRegularExpression re(QStringLiteral("\\bpassed!?"),
		QRegularExpression::CaseInsensitiveOption);
	return re;
}

/// UVM_INFO 行：前缀、时间、[ID]，消息里的点分路径与 passed 另行上色。
void highlightUvmLine(const QString &line, int lineOffset, QVector<Span> *spans)
{
	const QRegularExpressionMatch match = uvmLineRe().match(line);
	if (!match.hasMatch())
		return;
	const QString severity = match.captured(1);
	const int severityEnd = match.capturedEnd(1);
	const bool error = severity.endsWith(QLatin1String("ERROR"))
		|| severity.endsWith(QLatin1String("FATAL"));
	const bool warning = severity.endsWith(QLatin1String("WARNING"));

	if (severity == QLatin1String("UVM_INFO")) {
		addSpan(spans, lineOffset, 0, severityEnd, InfoPrefixStyle);
	} else {
		// UVM_WARNING/UVM_ERROR 整行先铺基色，再叠时间与路径；[ID] 继承基色。
		const int baseStyle = error ? ErrorStyle : WarningStyle;
		const int boldStyle = error ? ErrorBoldStyle : WarningBoldStyle;
		addSpan(spans, lineOffset, 0, line.size(), baseStyle);
		addSpan(spans, lineOffset, 0, severityEnd, boldStyle);
	}

	int cursor = severityEnd;
	while (cursor < line.size() && line.at(cursor).isSpace())
		++cursor;
	if (cursor < line.size() && line.at(cursor) == QLatin1Char('@')) {
		const QRegularExpressionMatch time = timeRe().match(line, cursor);
		if (time.hasMatch() && time.capturedStart() == cursor) {
			addSpan(spans, lineOffset, time.capturedStart(), time.capturedLength(), TimeStyle);
			cursor = time.capturedEnd();
		}
	}
	if (severity == QLatin1String("UVM_INFO")) {
		const QRegularExpressionMatch id = idRe().match(line, cursor);
		if (id.hasMatch())
			addSpan(spans, lineOffset, id.capturedStart(), id.capturedLength(), IdStyle);
	}

	// 消息正文里的点分路径与 passed!：C 方案把“信号名”和“通过”也点亮。
	auto paths = dottedPathRe().globalMatch(line, cursor);
	while (paths.hasNext()) {
		const QRegularExpressionMatch path = paths.next();
		addSpan(spans, lineOffset, path.capturedStart(), path.capturedLength(), PathStyle);
	}
	if (!error && !warning) {
		auto passed = passedRe().globalMatch(line, cursor);
		while (passed.hasNext()) {
			const QRegularExpressionMatch word = passed.next();
			addSpan(spans, lineOffset, word.capturedStart(), word.capturedLength(), SuccessStyle);
		}
	}
}

} // namespace

int severityTier(const QString &line)
{
	const QString lower = line.toLower();
	const QString trimmed = lower.trimmed();
	// 结论行：HANG/FAIL 归错误，PASS 不算 tier（输出坞只分普通/警告/错误）。
	if (trimmed.startsWith(QLatin1String("test case hang"))
		|| trimmed.startsWith(QLatin1String("test failed"))
		|| trimmed.startsWith(QLatin1String("test case fail")))
		return 2;
	// 输出坞既有子串规则（保持行为不变）。
	if (lower.contains(QLatin1String("uvm_error")) || lower.contains(QLatin1String("uvm_fatal"))
		|| lower.contains(QLatin1String("*e,")) || lower.contains(QLatin1String(" error:"))
		|| lower.contains(QLatin1String("fatal:")))
		return 2;
	if (lower.contains(QLatin1String("uvm_warning")) || lower.contains(QLatin1String("*w,"))
		|| lower.contains(QLatin1String(" warning:")))
		return 1;
	// 行首锚定：ERROR:/WARNING:、VCS Error-[、Questa # ** Error。
	if (lower.startsWith(QLatin1String("error:")) || lower.startsWith(QLatin1String("fatal:"))
		|| lower.startsWith(QLatin1String("error-[")) || lower.startsWith(QLatin1String("fatal-["))
		|| lower.startsWith(QLatin1String("# ** error")) || lower.startsWith(QLatin1String("#** error"))
		|| lower.startsWith(QLatin1String("# ** fatal")) || lower.startsWith(QLatin1String("#** fatal")))
		return 2;
	if (lower.startsWith(QLatin1String("warning:")) || lower.startsWith(QLatin1String("warning-["))
		|| lower.startsWith(QLatin1String("# ** warning")) || lower.startsWith(QLatin1String("#** warning")))
		return 1;
	return 0;
}

QVector<Span> highlight(const QString &text)
{
	QVector<Span> spans;

	// 分节线：全是 - = # * 的行（表格横线、#### 头、***** 横幅）。
	static const QRegularExpression ruleRe(QStringLiteral("^[ \\t]*([-=#*])\\1{3,}[ \\t]*$"));
	// 结论行。
	static const QRegularExpression verdictErrorRe(
		QStringLiteral("^(TEST\\s+CASE\\s+HANG|TEST\\s+CASE\\s+FAIL(?:ED)?|TEST\\s+FAIL(?:ED)?)$"),
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression verdictSuccessRe(
		QStringLiteral("^(TEST\\s+CASE\\s+PASS(?:ED)?|TEST\\s+PASS(?:ED)?)$"),
		QRegularExpression::CaseInsensitiveOption);
	// 报告汇总计数：UVM_ERROR :    0。
	static const QRegularExpression countRe(
		QStringLiteral("^\\s*(UVM_INFO|UVM_WARNING|UVM_ERROR|UVM_FATAL)\\s*:\\s*(\\d+)\\s*$"));
	// VCS / Questa 常见前缀。
	static const QRegularExpression vcsRe(
		QStringLiteral("^\\s*(Error|Warning|Note)-\\[[^\\]]*\\]"));
	static const QRegularExpression questaRe(
		QStringLiteral("^\\s*#\\s*\\*\\*\\s*(Error|Warning|Note|Fatal)"),
		QRegularExpression::CaseInsensitiveOption);
	// xmsim / xmelab 等工具消息：*W,CODE: / *E,CODE:。
	static const QRegularExpression toolRe(
		QStringLiteral("^(xmsim|xmelab|xmvlog|xrun\\(64\\)|xcelium)\\s*:"),
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression toolCodeRe(QStringLiteral("\\*[EWF],[A-Za-z0-9_]+:?"));
	// 老式 WARNING:/ERROR:/FATAL: 行。
	static const QRegularExpression legacyRe(
		QStringLiteral("^(WARNING|ERROR|FATAL)\\s*:"),
		QRegularExpression::CaseInsensitiveOption);
	// 交互式控制台提示符：xcelium> / simvision>。
	static const QRegularExpression promptRe(QStringLiteral("^\\s*[A-Za-z][\\w.-]*>"));
	// 启动参数转储行：tab 缩进 + -选项/+选项。
	static const QRegularExpression optionRe(QStringLiteral("^([ \\t]+)([-+]\\S+)"));
	// 绝对路径参数：独立参数（前置空白）与 +VAR=/path 的内嵌值（前置 =）都算。
	static const QRegularExpression argPathRe(QStringLiteral("(?:^|[\\s=])(/[^\\s]+)"));
	// 报告 by-id 汇总：[TB]    34。
	static const QRegularExpression idCountRe(
		QStringLiteral("^\\s*(\\[[^\\]\\s]+\\])\\s+(\\d+)\\s*$"));
	static const QRegularExpression sysTaskRe(
		QStringLiteral("\\$[A-Za-z_][\\w$]*(?:\\([^)]*\\))?"));
	static const QRegularExpression atTimeRe(
		QStringLiteral("at\\s+time\\s+(\\d+(?:\\.\\d+)?(?:\\s*(?:fs|ps|ns|us|ms|s))?(?:\\s*\\+\\s*\\d+)?)"),
		QRegularExpression::CaseInsensitiveOption);

	int lineStart = 0;
	while (lineStart <= text.size()) {
		int lineEnd = text.indexOf(QLatin1Char('\n'), lineStart);
		if (lineEnd < 0)
			lineEnd = text.size();
		int contentEnd = lineEnd;
		if (contentEnd > lineStart && text.at(contentEnd - 1) == QLatin1Char('\r'))
			--contentEnd;
		const QString line = text.mid(lineStart, contentEnd - lineStart);
		const int n = line.size();
		const QString trimmed = line.trimmed();
		bool handled = false;

		if (n > 0) {
			const QRegularExpressionMatch rule = ruleRe.match(line);
			if (rule.hasMatch()) {
				addSpan(&spans, lineStart, 0, n, RuleStyle);
				handled = true;
			} else if (trimmed.startsWith(QLatin1String("####"))) {
				// "#### Factory Configuration (*)"：整行当分节标题。
				addSpan(&spans, lineStart, 0, n, RuleStyle);
				handled = true;
			}
		}

		if (!handled && !trimmed.isEmpty()) {
			if (verdictErrorRe.match(trimmed).hasMatch()) {
				const int start = line.indexOf(trimmed);
				addSpan(&spans, lineStart, start, trimmed.size(), ErrorBoldStyle);
				handled = true;
			} else if (verdictSuccessRe.match(trimmed).hasMatch()) {
				const int start = line.indexOf(trimmed);
				addSpan(&spans, lineStart, start, trimmed.size(), SuccessBoldStyle);
				handled = true;
			}
		}

		if (!handled) {
			const QRegularExpressionMatch count = countRe.match(line);
			if (count.hasMatch()) {
				// 计数行：标签按档位色，非零计数用时间色；0 保持正文色，避免“0 个错误”看起来像错误。
				const QString severity = count.captured(1);
				const int labelStyle = severity == QLatin1String("UVM_INFO") ? InfoPrefixStyle
					: (severity == QLatin1String("UVM_WARNING") ? WarningStyle : ErrorStyle);
				addSpan(&spans, lineStart, count.capturedStart(1), count.capturedLength(1), labelStyle);
				if (count.captured(2).toLongLong() > 0)
					addSpan(&spans, lineStart, count.capturedStart(2), count.capturedLength(2), TimeStyle);
				handled = true;
			}
		}

		if (!handled && uvmLineRe().match(line).hasMatch()) {
			highlightUvmLine(line, lineStart, &spans);
			handled = true;
		}

		if (!handled) {
			const QRegularExpressionMatch vcs = vcsRe.match(line);
			if (vcs.hasMatch()) {
				const QString severity = vcs.captured(1).toLower();
				const int style = severity == QLatin1String("error") ? ErrorStyle
					: (severity == QLatin1String("warning") ? WarningStyle : InfoPrefixStyle);
				addSpan(&spans, lineStart, 0, n, style);
				handled = true;
			} else {
				const QRegularExpressionMatch questa = questaRe.match(line);
				if (questa.hasMatch()) {
					const QString severity = questa.captured(1).toLower();
					const int style = severity == QLatin1String("error") || severity == QLatin1String("fatal")
						? ErrorStyle
						: (severity == QLatin1String("warning") ? WarningStyle : InfoPrefixStyle);
					addSpan(&spans, lineStart, 0, n, style);
					handled = true;
				}
			}
		}

		if (!handled) {
			const QRegularExpressionMatch tool = toolRe.match(line);
			if (tool.hasMatch()) {
				addSpan(&spans, lineStart, tool.capturedStart(), tool.capturedLength(), InfoPrefixStyle);
				const QRegularExpressionMatch code = toolCodeRe.match(line, tool.capturedEnd());
				if (code.hasMatch()) {
					const int style = code.captured(0).startsWith(QLatin1String("*W"))
						? WarningStyle : ErrorStyle;
					addSpan(&spans, lineStart, code.capturedStart(), code.capturedLength(), style);
				}
				handled = true;
			}
		}

		if (!handled) {
			const QRegularExpressionMatch legacy = legacyRe.match(line);
			if (legacy.hasMatch()) {
				const QString severity = legacy.captured(1).toLower();
				const int style = severity == QLatin1String("warning") ? WarningBoldStyle
					: ErrorBoldStyle;
				addSpan(&spans, lineStart, 0, legacy.capturedEnd(), style);
				// 路径锚：WARNING: tb_top.u_dut...: 消息。
				auto paths = dottedPathRe().globalMatch(line, legacy.capturedEnd());
				while (paths.hasNext()) {
					const QRegularExpressionMatch path = paths.next();
					addSpan(&spans, lineStart, path.capturedStart(), path.capturedLength(), PathStyle);
				}
				handled = true;
			}
		}

		if (!handled) {
			const QRegularExpressionMatch prompt = promptRe.match(line);
			if (prompt.hasMatch()) {
				addSpan(&spans, lineStart, prompt.capturedStart(), prompt.capturedLength(), PromptStyle);
				handled = true;
			}
		}

		if (!handled) {
			const QRegularExpressionMatch option = optionRe.match(line);
			if (option.hasMatch()) {
				const QString token = option.captured(2);
				const int tokenStart = option.capturedStart(2);
				const int equal = token.indexOf(QLatin1Char('='));
				if (equal > 0 && token.left(equal) != QLatin1String("+")
					&& token.left(equal) != QLatin1String("-")) {
					addSpan(&spans, lineStart, tokenStart, equal, OptionStyle);
				} else {
					addSpan(&spans, lineStart, tokenStart, token.size(), OptionStyle);
				}
				auto paths = argPathRe.globalMatch(line, option.capturedStart(2));
				while (paths.hasNext()) {
					const QRegularExpressionMatch path = paths.next();
					addSpan(&spans, lineStart, path.capturedStart(1), path.capturedLength(1),
						ArgPathStyle);
				}
				handled = true;
			}
		}

		if (!handled) {
			const QRegularExpressionMatch idCount = idCountRe.match(line);
			if (idCount.hasMatch()) {
				addSpan(&spans, lineStart, idCount.capturedStart(1), idCount.capturedLength(1),
					IdStyle);
				addSpan(&spans, lineStart, idCount.capturedStart(2), idCount.capturedLength(2),
					TimeStyle);
				handled = true;
			}
		}

		if (!handled && line.contains(QLatin1Char('$'))) {
			auto tasks = sysTaskRe.globalMatch(line);
			while (tasks.hasNext()) {
				const QRegularExpressionMatch task = tasks.next();
				addSpan(&spans, lineStart, task.capturedStart(), task.capturedLength(), KeywordStyle);
			}
			const QRegularExpressionMatch atTime = atTimeRe.match(line);
			if (atTime.hasMatch())
				addSpan(&spans, lineStart, atTime.capturedStart(1), atTime.capturedLength(1),
					TimeStyle);
		}

		if (lineEnd >= text.size())
			break;
		lineStart = lineEnd + 1;
	}
	return spans;
}

} // namespace svedit::log
