#include "editor/ConfigSyntax.h"

#include <QRegularExpression>
#include <QSet>
#include <QStringList>

namespace svedit::config {
namespace {

/// 变量判定上下文：known=nullptr 表示不做未定义判定。
struct Ctx {
	const QSet<QString> *known = nullptr;
	QVector<UnknownVariable> *unknown = nullptr;
};

const QSet<QString> &projectOptions() {
	static const QSet<QString> values{
		QStringLiteral("-name"), QStringLiteral("-base"), QStringLiteral("-basedir"),
		QStringLiteral("-workspace"), QStringLiteral("-workspaceroot"),
		QStringLiteral("-env"), QStringLiteral("-include"), QStringLiteral("-incdir"),
		QStringLiteral("-define"), QStringLiteral("-file"), QStringLiteral("-src"),
		QStringLiteral("-f"), QStringLiteral("-filelist"), QStringLiteral("-top"),
		QStringLiteral("-uvm"), QStringLiteral("-uvm_home"),
		QStringLiteral("-doubleclickdrive"), QStringLiteral("-filelistbase")
	};
	return values;
}

const QSet<QString> &fileListDirectives() {
	static const QSet<QString> values{QStringLiteral("ifdef"), QStringLiteral("ifndef"),
		QStringLiteral("elsif"), QStringLiteral("else"), QStringLiteral("endif"),
		QStringLiteral("define"), QStringLiteral("undef"), QStringLiteral("svedit-env")};
	return values;
}

int skipSpaces(const QString &line, int from) {
	while (from < line.size() && line.at(from).isSpace())
		++from;
	return from;
}

void append(QVector<Span> *spans, int start, int end, int style) {
	if (end <= start || style == DefaultStyle)
		return;
	Span span;
	span.start = start;
	span.length = end - start;
	span.style = style;
	spans->append(span);
}

/// $NAME 与 ${NAME}：解析器会在引号内也展开变量，所以字符串内部同样着色。
/// $$ 是字面量美元符（与 EnvExpander 一致），不能当成变量起点。
void appendVariables(const QString &line, int from, int to, QVector<Span> *spans, const Ctx &ctx) {
	int i = from;
	while (i < to) {
		if (line.at(i) != QLatin1Char('$')) {
			++i;
			continue;
		}
		if (i + 1 < to && line.at(i + 1) == QLatin1Char('$')) {
			i += 2;
			continue;
		}
		int end = i + 1;
		int nameStart = i + 1;
		int nameEnd = i + 1;
		if (end < to && line.at(end) == QLatin1Char('{')) {
			const int close = line.indexOf(QLatin1Char('}'), end);
			end = close >= 0 && close < to ? close + 1 : to;
			nameStart = i + 2;
			nameEnd = close >= 0 && close < to ? close : end;
		} else {
			while (end < to
				&& (line.at(end).isLetterOrNumber() || line.at(end) == QLatin1Char('_')))
				++end;
			nameEnd = end;
		}
		const QString name = line.mid(nameStart, nameEnd - nameStart);
		const bool known = !ctx.known || name.isEmpty() || ctx.known->contains(name);
		append(spans, i, end, known ? VariableStyle : UnknownVariableStyle);
		if (!known && ctx.unknown) {
			UnknownVariable reference;
			reference.start = i;
			reference.length = end - i;
			reference.name = name;
			ctx.unknown->append(reference);
		}
		i = end > i ? end : i + 1;
	}
}

/// 值区域先整体着色，再覆盖字符串，最后覆盖 $变量（后写入的样式生效）。
void appendValue(const QString &line, int from, int to, QVector<Span> *spans, const Ctx &ctx) {
	append(spans, from, to, ValueStyle);
	int i = from;
	while (i < to) {
		const QChar ch = line.at(i);
		if (ch != QLatin1Char('"') && ch != QLatin1Char('\'')) {
			++i;
			continue;
		}
		int end = i + 1;
		while (end < to && line.at(end) != ch)
			++end;
		append(spans, i, qMin(end + 1, to), StringStyle);
		i = end + 1;
	}
	appendVariables(line, from, to, spans, ctx);
}

/// 引号外的 # 或 // 起注释（与 ProjectFile 的解析规则一致）。
int projectCommentStart(const QString &line) {
	bool inQuotes = false;
	QChar quote;
	for (int i = 0; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		const QChar next = (i + 1 < line.size()) ? line.at(i + 1) : QChar();
		if (inQuotes) {
			if (ch == quote)
				inQuotes = false;
			continue;
		}
		if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
			inQuotes = true;
			quote = ch;
			continue;
		}
		if (ch == QLatin1Char('#') || (ch == QLatin1Char('/') && next == QLatin1Char('/')))
			return i;
	}
	return -1;
}

void highlightProjectLine(const QString &line, QVector<Span> *spans, const Ctx &ctx) {
	const int commentAt = projectCommentStart(line);
	const int valueEnd = commentAt >= 0 ? commentAt : line.size();
	const int start = skipSpaces(line, 0);
	if (start >= valueEnd) {
		if (commentAt >= 0)
			append(spans, commentAt, line.size(), CommentStyle);
		return;
	}
	if (line.at(start) == QLatin1Char('-')) {
		int end = start;
		while (end < valueEnd && !line.at(end).isSpace())
			++end;
		const QString option = line.mid(start, end - start).toLower();
		append(spans, start, end,
			projectOptions().contains(option) ? OptionStyle : UnknownOptionStyle);
		const int valueStart = skipSpaces(line, end);
		if (valueStart < valueEnd)
			appendValue(line, valueStart, valueEnd, spans, ctx);
	} else {
		// EDA 风格：不带选项名的整行就是源文件路径。
		appendValue(line, start, valueEnd, spans, ctx);
	}
	if (commentAt >= 0)
		append(spans, commentAt, line.size(), CommentStyle);
}

void highlightFileListLine(const QString &line, bool *inBlockComment, QVector<Span> *spans,
	const Ctx &ctx) {
	int i = 0;
	if (*inBlockComment) {
		const int end = line.indexOf(QLatin1String("*/"));
		if (end < 0) {
			append(spans, 0, line.size(), CommentStyle);
			return;
		}
		append(spans, 0, end + 2, CommentStyle);
		*inBlockComment = false;
		i = end + 2;
	}
	i = skipSpaces(line, i);
	if (i >= line.size())
		return;
	if (line.at(i) == QLatin1Char('#')) {
		const int bodyStart = skipSpaces(line, i + 1);
		int end = bodyStart;
		while (end < line.size() && !line.at(end).isSpace())
			++end;
		const QString word = line.mid(bodyStart, end - bodyStart).toLower();
		if (fileListDirectives().contains(word)) {
			append(spans, i, end, OptionStyle);
			const int valueStart = skipSpaces(line, end);
			const int commentOffset = word == QLatin1String("svedit-env") ? -1
				: projectCommentStart(line.mid(end));
			const int valueEnd = commentOffset < 0 ? line.size() : end + commentOffset;
			appendValue(line, valueStart, valueEnd, spans, ctx);
			append(spans, valueEnd, line.size(), CommentStyle);
			return;
		}
		append(spans, i, line.size(), CommentStyle);
		return;
	}
	while (i < line.size()) {
		if (line.at(i) == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('*')) {
			const int end = line.indexOf(QLatin1String("*/"), i + 2);
			if (end < 0) {
				append(spans, i, line.size(), CommentStyle);
				*inBlockComment = true;
				return;
			}
			append(spans, i, end + 2, CommentStyle);
			i = skipSpaces(line, end + 2);
			continue;
		}
		const QChar ch = line.at(i);
		if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
			int end = i + 1;
			while (end < line.size() && line.at(end) != ch)
				++end;
			const int stop = qMin(end + 1, line.size());
			append(spans, i, stop, StringStyle);
			appendVariables(line, i, stop, spans, ctx);
			i = skipSpaces(line, stop);
			continue;
		}
		int end = i;
		while (end < line.size() && !line.at(end).isSpace())
			++end;
		append(spans, i, end, (ch == QLatin1Char('+') || ch == QLatin1Char('-'))
			? OptionStyle : ValueStyle);
		if (ch != QLatin1Char('+') && ch != QLatin1Char('-'))
			appendVariables(line, i, end, spans, ctx);
		i = skipSpaces(line, end);
	}
}

} // namespace

QStringList declaredVariableNames(const QString &text, bool fileList) {
	// 文件列表的 # svedit-env 既支持块内逐行赋值，也支持 start NAME=VALUE 一行式。
	static const QRegularExpression projectEnv(
		QStringLiteral(R"(^\s*-env\s+([A-Za-z_][A-Za-z0-9_]*)\s*=)"),
		QRegularExpression::CaseInsensitiveOption);
	static const QRegularExpression fileListEnv(
		QStringLiteral(R"(^\s*#\s*svedit-env\s+(?:start\s+)?([A-Za-z_][A-Za-z0-9_]*)\s*=)"),
		QRegularExpression::CaseInsensitiveOption);
	QStringList names;
	const QRegularExpression &pattern = fileList ? fileListEnv : projectEnv;
	for (const QString &line : text.split(QLatin1Char('\n'))) {
		const auto match = pattern.match(line);
		if (match.hasMatch() && !names.contains(match.captured(1)))
			names << match.captured(1);
	}
	return names;
}

QVector<Span> highlight(const QString &text, bool fileList,
	const QSet<QString> *knownNames, QVector<UnknownVariable> *unknown) {
	Ctx ctx;
	ctx.known = knownNames;
	ctx.unknown = unknown;
	QVector<Span> spans;
	const QStringList lines = text.split(QLatin1Char('\n'));
	bool inBlockComment = false;
	int offset = 0;
	for (const QString &rawLine : lines) {
		const QString line = rawLine.endsWith(QLatin1Char('\r'))
			? rawLine.left(rawLine.size() - 1) : rawLine;
		QVector<Span> local;
		QVector<UnknownVariable> localUnknown;
		if (ctx.unknown)
			ctx.unknown = &localUnknown;
		if (fileList)
			highlightFileListLine(line, &inBlockComment, &local, ctx);
		else
			highlightProjectLine(line, &local, ctx);
		for (Span span : local) {
			span.start += offset;
			spans.append(span);
		}
		for (UnknownVariable reference : localUnknown) {
			reference.start += offset;
			if (unknown)
				unknown->append(reference);
		}
		offset += rawLine.size() + 1;
	}
	return spans;
}

} // namespace svedit::config
