#include "hdl/CaseGraph.h"

#include <QHash>
#include <QMap>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace svedit::hdl {

namespace {

QString maskLine(const QString &line, bool *inBlockComment)
{
	QString masked = line;
	for (int i = 0; i < line.size();) {
		const QChar ch = line.at(i);
		if (*inBlockComment) {
			masked[i] = QLatin1Char(' ');
			if (ch == QLatin1Char('*') && i + 1 < line.size()
				&& line.at(i + 1) == QLatin1Char('/')) {
				masked[i + 1] = QLatin1Char(' ');
				*inBlockComment = false;
				i += 2;
			} else {
				++i;
			}
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('/')) {
			for (int k = i; k < line.size(); ++k)
				masked[k] = QLatin1Char(' ');
			break;
		}
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('*')) {
			masked[i] = QLatin1Char(' ');
			masked[i + 1] = QLatin1Char(' ');
			*inBlockComment = true;
			i += 2;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			masked[i] = QLatin1Char(' ');
			++i;
			while (i < line.size()) {
				const QChar inner = line.at(i);
				if (inner == QLatin1Char('\\') && i + 1 < line.size()) {
					masked[i] = QLatin1Char(' ');
					masked[i + 1] = QLatin1Char(' ');
					i += 2;
					continue;
				}
				masked[i] = QLatin1Char(' ');
				++i;
				if (inner == QLatin1Char('"'))
					break;
			}
			continue;
		}
		++i;
	}
	return masked;
}

QStringList maskDocument(const QString &text, QStringList *rawLines)
{
	QString normalized = text;
	normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	normalized.replace(QLatin1Char('\r'), QLatin1Char('\n'));
	*rawLines = normalized.split(QLatin1Char('\n'));
	QStringList code;
	code.reserve(rawLines->size());
	bool inBlock = false;
	for (const QString &line : *rawLines)
		code << maskLine(line, &inBlock);
	return code;
}

struct BlockScan {
	QVector<CaseBlock> blocks;
	QVector<int> parents;
};

QString firstWord(const QString &text)
{
	int i = 0;
	while (i < text.size() && text.at(i).isSpace())
		++i;
	int end = i;
	while (end < text.size() && (text.at(end).isLetterOrNumber()
		|| text.at(end) == QLatin1Char('_') || text.at(end) == QLatin1Char('$')))
		++end;
	return text.mid(i, end - i).toLower();
}

/// 从 code 的某个 '(' 起找到匹配的 ')'，跨行。返回 false 表示没闭合。
bool matchParenForward(const QStringList &code, int line, int column, int *endLine,
	int *endColumn)
{
	int depth = 0;
	bool inString = false;
	for (int l = line; l < code.size(); ++l) {
		const QString &text = code.at(l);
		for (int i = l == line ? column : 0; i < text.size(); ++i) {
			const QChar ch = text.at(i);
			if (inString) {
				if (ch == QLatin1Char('\\'))
					++i;
				else if (ch == QLatin1Char('"'))
					inString = false;
				continue;
			}
			if (ch == QLatin1Char('"')) {
				inString = true;
				continue;
			}
			if (ch == QLatin1Char('(')) {
				++depth;
			} else if (ch == QLatin1Char(')')) {
				if (--depth == 0) {
					*endLine = l;
					*endColumn = i;
					return true;
				}
			}
		}
	}
	return false;
}

BlockScan scanCases(const QStringList &codeLines, const QStringList &rawLines)
{
	BlockScan scan;
	QVector<int> stack;
	static const QRegularExpression keyword(QStringLiteral(
		"\\b(casex|casez|case|endcase)\\b"));
	for (int line = 0; line < codeLines.size(); ++line) {
		const QString &code = codeLines.at(line);
		QRegularExpressionMatchIterator it = keyword.globalMatch(code);
		while (it.hasNext()) {
			const QRegularExpressionMatch match = it.next();
			const QString word = match.captured(1);
			if (word == QLatin1String("endcase")) {
				if (!stack.isEmpty()) {
					const int index = stack.takeLast();
					scan.blocks[index].endLine = line;
				}
				continue;
			}
			CaseBlock block;
			block.headerLine = line;
			block.headerColumn = match.capturedStart(1);
			block.endLine = line;
			const int open = code.indexOf(QLatin1Char('('), match.capturedEnd(1));
			if (open >= 0) {
				int endLine = line;
				int endColumn = open;
				if (matchParenForward(codeLines, line, open, &endLine, &endColumn)) {
					QString selector;
					if (endLine == line)
						selector = rawLines.at(line).mid(open + 1, endColumn - open - 1);
					else {
						selector = rawLines.at(line).mid(open + 1);
						for (int l = line + 1; l < endLine; ++l)
							selector += QLatin1Char('\n') + rawLines.at(l);
						selector += QLatin1Char('\n') + rawLines.at(endLine).left(endColumn);
					}
					block.selector = selector.trimmed();
				}
			}
			const int parent = stack.isEmpty() ? -1 : stack.last();
			const int index = scan.blocks.size();
			scan.blocks.append(block);
			scan.parents.append(parent);
			stack.append(index);
		}
	}
	for (int index : stack)
		scan.blocks[index].endLine = std::max(scan.blocks[index].headerLine,
			static_cast<int>(codeLines.size()) - 1);
	return scan;
}

bool insideNestedCase(int line, int blockIndex, const BlockScan &scan)
{
	const CaseBlock &outer = scan.blocks.at(blockIndex);
	for (int i = 0; i < scan.blocks.size(); ++i) {
		if (i == blockIndex)
			continue;
		const CaseBlock &inner = scan.blocks.at(i);
		if (inner.headerLine > outer.headerLine && inner.endLine <= outer.endLine
			&& line >= inner.headerLine && line <= inner.endLine)
			return true;
	}
	return false;
}

bool isLabelKeyword(const QString &word)
{
	static const QSet<QString> words{
		QStringLiteral("begin"), QStringLiteral("end"), QStringLiteral("if"),
		QStringLiteral("else"), QStringLiteral("for"), QStringLiteral("foreach"),
		QStringLiteral("while"), QStringLiteral("repeat"), QStringLiteral("forever"),
		QStringLiteral("case"), QStringLiteral("casex"), QStringLiteral("casez"),
		QStringLiteral("endcase"), QStringLiteral("return"), QStringLiteral("assign"),
		QStringLiteral("always"), QStringLiteral("always_comb"), QStringLiteral("always_ff"),
		QStringLiteral("always_latch"), QStringLiteral("initial"), QStringLiteral("final"),
		QStringLiteral("task"), QStringLiteral("function")
	};
	return words.contains(word);
}

/// 行内顶层冒号：跳过 (? 三元)/赋值/分号；`::` 跳过。
bool labelColon(const QString &code, int *colon)
{
	int depth = 0;
	bool hasQuestion = false;
	for (int i = 0; i < code.size(); ++i) {
		const QChar ch = code.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
			continue;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			depth = std::max(0, depth - 1);
			continue;
		}
		if (depth != 0)
			continue;
		if (ch == QLatin1Char('?')) {
			hasQuestion = true;
			continue;
		}
		if (ch == QLatin1Char(';'))
			return false;
		if (ch == QLatin1Char(':')) {
			if (i + 1 < code.size() && code.at(i + 1) == QLatin1Char(':')) {
				++i;
				continue;
			}
			if (i > 0 && code.at(i - 1) == QLatin1Char(':'))
				continue;
			if (hasQuestion)
				return false;
			*colon = i;
			return true;
		}
		if (ch == QLatin1Char('=')) {
			const QChar prev = i > 0 ? code.at(i - 1) : QChar();
			const QChar next = i + 1 < code.size() ? code.at(i + 1) : QChar();
			if (next != QLatin1Char('=') && prev != QLatin1Char('!')
				&& prev != QLatin1Char('<') && prev != QLatin1Char('>')
				&& prev != QLatin1Char('='))
				return false;
		}
	}
	return false;
}

QStringList splitTopLevel(const QString &text)
{
	QStringList parts;
	int depth = 0;
	int start = 0;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']')
			|| ch == QLatin1Char('}'))
			depth = std::max(0, depth - 1);
		else if (ch == QLatin1Char(',') && depth == 0) {
			parts << text.mid(start, i - start).trimmed();
			start = i + 1;
		}
	}
	parts << text.mid(start).trimmed();
	parts.removeAll(QString());
	return parts;
}

void parseItems(const QStringList &codeLines, const QStringList &rawLines,
	int blockIndex, const BlockScan &scan, CaseBlock *block)
{
	const CaseBlock &header = scan.blocks.at(blockIndex);
	const int lastLine = header.endLine;
	for (int line = header.headerLine + 1; line < lastLine; ++line) {
		if (insideNestedCase(line, blockIndex, scan))
			continue;
		const QString &code = codeLines.at(line);
		const QString trimmed = code.trimmed();
		if (trimmed.isEmpty())
			continue;
		const QString word = firstWord(trimmed);
		if (isLabelKeyword(word))
			continue;
		int colon = -1;
		if (!labelColon(code, &colon))
			continue;
		const QString raw = rawLines.at(line);
		QString label = raw.left(colon).trimmed();
		if (label.isEmpty())
			continue;
		// "begin : label" / 其它带块的写法不是 case 项。
		if (label.endsWith(QLatin1String("begin")))
			continue;
		CaseItem item;
		item.label = label;
		item.labels = splitTopLevel(label);
		item.isDefault = !item.labels.isEmpty()
			&& item.labels.first().compare(QLatin1String("default"), Qt::CaseInsensitive) == 0;
		int first = 0;
		while (first < raw.size() && raw.at(first).isSpace())
			++first;
		item.line = line;
		item.column = first;
		item.colonColumn = colon;
		block->items.append(item);
	}
	for (int i = 0; i < block->items.size(); ++i) {
		block->items[i].endLine = i + 1 < block->items.size()
			? block->items.at(i + 1).line - 1 : std::max(block->items.at(i).line,
				lastLine - 1);
	}
}

struct Token {
	QString text;
	int start = 0;
	int end = 0;
	int line = 0;
	bool ident = false;
};

bool identStart(QChar ch)
{
	return ch.isLetter() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

bool identChar(QChar ch)
{
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

QVector<Token> tokenize(const QString &text, int baseLine)
{
	QVector<Token> tokens;
	int line = baseLine;
	for (int i = 0; i < text.size();) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('\n')) {
			++line;
			++i;
			continue;
		}
		if (ch.isSpace()) {
			++i;
			continue;
		}
		Token token;
		token.start = i;
		token.line = line;
		if (identStart(ch)) {
			int end = i + 1;
			while (end < text.size() && identChar(text.at(end)))
				++end;
			token.text = text.mid(i, end - i);
			token.ident = true;
			token.end = end;
			i = end;
		} else if (ch.isDigit() || ch == QLatin1Char('\'')) {
			int end = i + 1;
			while (end < text.size() && (identChar(text.at(end))
				|| text.at(end) == QLatin1Char('\'')))
				++end;
			token.text = text.mid(i, end - i);
			token.end = end;
			i = end;
		} else {
			int length = 1;
			const QString two = text.mid(i, 2);
			static const QSet<QString> ops{QStringLiteral("<="), QStringLiteral(">="),
				QStringLiteral("=="), QStringLiteral("!="), QStringLiteral("&&"),
				QStringLiteral("||"), QStringLiteral("<<"), QStringLiteral(">>"),
				QStringLiteral("->"), QStringLiteral("::"), QStringLiteral("+:"),
				QStringLiteral("-:"), QStringLiteral("+="), QStringLiteral("-="),
				QStringLiteral("*="), QStringLiteral("/="), QStringLiteral("&="),
				QStringLiteral("|="), QStringLiteral("^=")};
			if (two.size() == 2 && ops.contains(two))
				length = 2;
			token.text = text.mid(i, length);
			token.end = i + length;
			i += length;
		}
		tokens.append(token);
	}
	return tokens;
}

QString combine(const QString &left, const QString &right)
{
	if (left.isEmpty())
		return right;
	if (right.isEmpty())
		return left;
	return left + QStringLiteral(" & ") + right;
}

QString negate(const QString &condition)
{
	QString text = condition.trimmed();
	if (text.isEmpty())
		return text;
	bool simple = true;
	for (const QChar ch : text) {
		if (!(ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$'))) {
			simple = false;
			break;
		}
	}
	return simple ? QStringLiteral("!") + text : QStringLiteral("!(") + text + QLatin1Char(')');
}

class BodyParser {
public:
	BodyParser(QString body, int baseLine, QString variable, QVector<QPair<QString, QString>> *out,
		QVector<int> *lines)
		: m_body(std::move(body)), m_variable(std::move(variable)),
		  m_out(out), m_lines(lines), m_tokens(tokenize(m_body, baseLine)) {}

	void run()
	{
		parseStatements(QString());
	}

private:
	const Token &cur() const
	{
		static const Token empty;
		return m_pos < m_tokens.size() ? m_tokens.at(m_pos) : empty;
	}
	bool at(const char *text) const
	{
		return m_pos < m_tokens.size() && m_tokens.at(m_pos).text == QLatin1String(text);
	}
	void advance()
	{
		if (m_pos < m_tokens.size())
			++m_pos;
	}
	QString textBetween(int startToken, int endToken) const
	{
		if (startToken >= endToken || startToken < 0 || endToken > m_tokens.size())
			return QString();
		const int start = m_tokens.at(startToken).start;
		const int end = m_tokens.at(endToken - 1).end;
		return m_body.mid(start, end - start).simplified();
	}
	int matchingParen(int openPos) const
	{
		int depth = 0;
		for (int i = openPos; i < m_tokens.size(); ++i) {
			if (m_tokens.at(i).text == QLatin1String("("))
				++depth;
			else if (m_tokens.at(i).text == QLatin1String(")")
				&& --depth == 0)
				return i;
		}
		return -1;
	}
	QString readParens()
	{
		if (!at("("))
			return QString();
		const int close = matchingParen(m_pos);
		if (close < 0) {
			m_pos = m_tokens.size();
			return QString();
		}
		const QString inner = textBetween(m_pos + 1, close);
		m_pos = close + 1;
		return inner;
	}
	void parseStatements(const QString &condition)
	{
		while (m_pos < m_tokens.size()) {
			if (at("end") || at("endcase") || at("else"))
				return;
			parseStatement(condition);
		}
	}
	void parseStatement(const QString &condition)
	{
		if (at(";")) {
			advance();
			return;
		}
		if (at("begin")) {
			advance();
			parseStatements(condition);
			if (at("end"))
				advance();
			return;
		}
		if (at("if")) {
			parseIf(condition);
			return;
		}
		if (at("case") || at("casex") || at("casez")) {
			skipCase();
			return;
		}
		if (at("for") || at("while") || at("repeat") || at("forever")) {
			skipStatement();
			return;
		}
		parseSimple(condition);
	}
	void parseIf(const QString &condition)
	{
		advance(); // if
		const QString inner = readParens();
		parseStatement(combine(condition, inner));
		if (at("else")) {
			advance();
			const QString elseCondition = combine(condition, negate(inner));
			if (at("if"))
				parseIf(elseCondition);
			else
				parseStatement(elseCondition);
		}
	}
	void parseSimple(const QString &condition)
	{
		bool progressed = false;
		while (m_pos < m_tokens.size()) {
			if (at(";")) {
				advance();
				return;
			}
			if (at("begin") || at("end") || at("if") || at("else")
				|| at("case") || at("casex") || at("casez") || at("endcase")) {
				if (progressed)
					return;
				parseStatement(condition);
				return;
			}
			if (cur().ident && m_pos + 1 < m_tokens.size()
				&& (m_tokens.at(m_pos + 1).text == QLatin1String("=")
					|| m_tokens.at(m_pos + 1).text == QLatin1String("<="))) {
				const bool assigned = cur().text == m_variable;
				advance();
				advance();
				const int start = m_pos;
				int depth = 0;
				while (m_pos < m_tokens.size()) {
					const QString &text = cur().text;
					if (text == QLatin1String("(") || text == QLatin1String("[")
						|| text == QLatin1String("{"))
						++depth;
					else if (text == QLatin1String(")") || text == QLatin1String("]")
						|| text == QLatin1String("}"))
						depth = std::max(0, depth - 1);
					else if (text == QLatin1String(";") && depth == 0)
						break;
					advance();
				}
				if (assigned)
					collectExpr(start, m_pos, condition);
				if (at(";"))
					advance();
				return;
			}
			advance();
			progressed = true;
		}
	}
	void skipCase()
	{
		advance(); // case/casex/casez
		if (at("("))
			readParens();
		int depth = 1;
		while (m_pos < m_tokens.size()) {
			if (at("case") || at("casex") || at("casez"))
				++depth;
			else if (at("endcase") && --depth == 0) {
				advance();
				return;
			}
			advance();
		}
	}
	void skipStatement()
	{
		if (at("begin")) {
			advance();
			int depth = 1;
			while (m_pos < m_tokens.size() && depth > 0) {
				if (at("begin"))
					++depth;
				else if (at("end"))
					--depth;
				advance();
			}
			return;
		}
		if (at("if")) {
			advance();
			if (at("("))
				readParens();
			skipStatement();
			if (at("else"))
				skipStatement();
			return;
		}
		if (at("case") || at("casex") || at("casez")) {
			skipCase();
			return;
		}
		if (at("for") || at("while") || at("repeat") || at("forever")) {
			advance();
			if (at("("))
				readParens();
			skipStatement();
			return;
		}
		int depth = 0;
		while (m_pos < m_tokens.size()) {
			if (cur().text == QLatin1String("(") || cur().text == QLatin1String("["))
				++depth;
			else if (cur().text == QLatin1String(")") || cur().text == QLatin1String("]"))
				depth = std::max(0, depth - 1);
			else if (cur().text == QLatin1String(";") && depth == 0) {
				advance();
				return;
			}
			advance();
		}
	}
	bool wrapsParens(int start, int end) const
	{
		if (end - start < 2 || m_tokens.at(start).text != QLatin1String("(")
			|| m_tokens.at(end - 1).text != QLatin1String(")"))
			return false;
		int depth = 0;
		for (int i = start; i < end; ++i) {
			if (m_tokens.at(i).text == QLatin1String("("))
				++depth;
			else if (m_tokens.at(i).text == QLatin1String(")")
				&& --depth == 0)
				return i == end - 1;
		}
		return false;
	}
	void collectExpr(int start, int end, const QString &condition)
	{
		while (wrapsParens(start, end)) {
			++start;
			--end;
		}
		if (start >= end)
			return;
		int depth = 0;
		int question = -1;
		for (int i = start; i < end; ++i) {
			const QString &text = m_tokens.at(i).text;
			if (text == QLatin1String("(") || text == QLatin1String("[")
				|| text == QLatin1String("{"))
				++depth;
			else if (text == QLatin1String(")") || text == QLatin1String("]")
				|| text == QLatin1String("}"))
				depth = std::max(0, depth - 1);
			else if (text == QLatin1String("?") && depth == 0) {
				question = i;
				break;
			}
		}
		if (question >= 0) {
			depth = 0;
			int nested = 0;
			int colon = -1;
			for (int i = question + 1; i < end; ++i) {
				const QString &text = m_tokens.at(i).text;
				if (text == QLatin1String("(") || text == QLatin1String("[")
					|| text == QLatin1String("{"))
					++depth;
				else if (text == QLatin1String(")") || text == QLatin1String("]")
					|| text == QLatin1String("}"))
					depth = std::max(0, depth - 1);
				else if (text == QLatin1String("?") && depth == 0)
					++nested;
				else if (text == QLatin1String(":") && depth == 0) {
					if (nested > 0)
						--nested;
					else {
						colon = i;
						break;
					}
				}
			}
			if (colon < 0)
				return;
			const QString cond = textBetween(start, question);
			collectExpr(question + 1, colon, combine(condition, cond));
			collectExpr(colon + 1, end, combine(condition, negate(cond)));
			return;
		}
		if (end - start == 1 && m_tokens.at(start).ident) {
			m_out->append({m_tokens.at(start).text, condition});
			m_lines->append(m_tokens.at(start).line);
		}
	}

	QString m_body;
	QString m_variable;
	QVector<QPair<QString, QString>> *m_out = nullptr;
	QVector<int> *m_lines = nullptr;
	QVector<Token> m_tokens;
	int m_pos = 0;
};

QString itemBody(const QStringList &codeLines, const CaseItem &item)
{
	QString body;
	if (item.colonColumn >= 0 && item.colonColumn + 1 <= codeLines.at(item.line).size())
		body = codeLines.at(item.line).mid(item.colonColumn + 1);
	for (int line = item.line + 1; line <= item.endLine && line < codeLines.size(); ++line)
		body += QLatin1Char('\n') + codeLines.at(line);
	return body;
}

QString chooseStateVariable(const QStringList &codeLines, const CaseBlock &block)
{
	QHash<QString, int> counts;
	static const QRegularExpression assignment(QStringLiteral(
		"\\b([A-Za-z_$][A-Za-z0-9_$]*)\\s*(<=|=)(?![=>])\\s*"));
	for (const CaseItem &item : block.items) {
		for (int line = item.line; line <= item.endLine && line < codeLines.size(); ++line) {
			const QString &code = codeLines.at(line);
			QRegularExpressionMatchIterator it = assignment.globalMatch(code);
			while (it.hasNext()) {
				const QRegularExpressionMatch match = it.next();
				const int pos = match.capturedStart(1);
				int d = 0;
				for (int i = 0; i < pos; ++i) {
					const QChar ch = code.at(i);
					if (ch == QLatin1Char('(') || ch == QLatin1Char('[')
						|| ch == QLatin1Char('{'))
						++d;
					else if (ch == QLatin1Char(')') || ch == QLatin1Char(']')
						|| ch == QLatin1Char('}'))
						d = std::max(0, d - 1);
				}
				if (d != 0)
					continue;
				++counts[match.captured(1)];
			}
		}
	}
	const auto preferredName = [](const QString &name) {
		return name.endsWith(QLatin1String("_n"))
			|| name.endsWith(QLatin1String("_next")) || name.endsWith(QLatin1String("next"));
	};
	QStringList preferred;
	for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
		if (preferredName(it.key()))
			preferred << it.key();
	}
	QString best;
	int bestCount = 0;
	for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
		const QString &name = it.key();
		if (!preferred.isEmpty() && !preferred.contains(name))
			continue;
		if (it.value() > bestCount) {
			best = name;
			bestCount = it.value();
		}
	}
	if (best == block.selector && counts.size() > 1) {
		QString alternative;
		int alternativeCount = 0;
		for (auto it = counts.constBegin(); it != counts.constEnd(); ++it) {
			if (it.key() == block.selector)
				continue;
			if (it.value() > alternativeCount) {
				alternative = it.key();
				alternativeCount = it.value();
			}
		}
		if (!alternative.isEmpty())
			best = alternative;
	}
	return best;
}

} // namespace

bool findCaseAt(const QString &text, int line, CaseBlock *block)
{
	if (!block || line < 0)
		return false;
	QStringList rawLines;
	const QStringList codeLines = maskDocument(text, &rawLines);
	if (line >= codeLines.size())
		return false;
	const BlockScan scan = scanCases(codeLines, rawLines);
	int chosen = -1;
	for (int i = 0; i < scan.blocks.size(); ++i) {
		const CaseBlock &candidate = scan.blocks.at(i);
		if (line < candidate.headerLine || line > candidate.endLine)
			continue;
		if (chosen < 0 || candidate.headerLine > scan.blocks.at(chosen).headerLine)
			chosen = i;
	}
	if (chosen < 0)
		return false;
	*block = scan.blocks.at(chosen);
	block->items.clear();
	parseItems(codeLines, rawLines, chosen, scan, block);
	return true;
}

bool buildStateGraph(const QString &text, int line, StateGraph *graph)
{
	if (!graph)
		return false;
	CaseBlock block;
	if (!findCaseAt(text, line, &block) || block.items.isEmpty())
		return false;
	QStringList rawLines;
	const QStringList codeLines = maskDocument(text, &rawLines);
	const QString variable = chooseStateVariable(codeLines, block);
	if (variable.isEmpty())
		return false;

	struct ItemTransitions {
		QVector<QPair<QString, QString>> transitions;
		QVector<int> lines;
	};
	QVector<ItemTransitions> itemTransitions(block.items.size());
	for (int i = 0; i < block.items.size(); ++i) {
		const CaseItem &item = block.items.at(i);
		const QString body = itemBody(codeLines, item);
		BodyParser parser(body, item.line, variable,
			&itemTransitions[i].transitions, &itemTransitions[i].lines);
		parser.run();
	}

	QVector<StateNode> nodes;
	QMap<QString, int> nodeIndex;
	const auto addNode = [&nodes, &nodeIndex](const QString &name, int line,
		const QString &tag, bool explicitItem) {
		if (name.isEmpty())
			return -1;
		auto it = nodeIndex.constFind(name);
		if (it != nodeIndex.constEnd()) {
			if (explicitItem && !nodes[it.value()].explicitItem) {
				nodes[it.value()].line = line;
				nodes[it.value()].tag = tag;
				nodes[it.value()].explicitItem = true;
			}
			return it.value();
		}
		StateNode node;
		node.name = name;
		node.line = line;
		node.tag = tag;
		node.explicitItem = explicitItem;
		const int index = nodes.size();
		nodes.append(node);
		nodeIndex.insert(name, index);
		return index;
	};

	QStringList explicitNames;
	int defaultItem = -1;
	for (int i = 0; i < block.items.size(); ++i) {
		const CaseItem &item = block.items.at(i);
		if (item.isDefault) {
			defaultItem = i;
			continue;
		}
		for (const QString &label : item.labels) {
			explicitNames << label;
			addNode(label, item.line, QString(), true);
		}
	}

	QString defaultSource;
	QString defaultTag;
	if (defaultItem >= 0) {
		QSet<QString> candidates;
		for (const auto &transition : itemTransitions.at(defaultItem).transitions) {
			if (!explicitNames.contains(transition.first))
				candidates.insert(transition.first);
		}
		if (candidates.size() == 1) {
			defaultSource = *candidates.constBegin();
			defaultTag = QStringLiteral("default");
		} else {
			defaultSource = QStringLiteral("default");
			defaultTag = QStringLiteral("其他状态");
		}
		addNode(defaultSource, block.items.at(defaultItem).line, defaultTag, true);
	}

	QVector<StateEdge> edges;
	const auto addEdge = [&](int from, int to, const QString &condition, int line) {
		if (from < 0 || to < 0 || from == to)
			return;
		for (const StateEdge &edge : edges) {
			if (edge.from == from && edge.to == to && edge.condition == condition)
				return;
		}
		StateEdge edge;
		edge.from = from;
		edge.to = to;
		edge.condition = condition;
		edge.line = line;
		edges.append(edge);
	};
	for (int i = 0; i < block.items.size(); ++i) {
		const CaseItem &item = block.items.at(i);
		if (item.isDefault)
			continue;
		for (const QString &label : item.labels) {
			const int from = nodeIndex.value(label, -1);
			for (int t = 0; t < itemTransitions.at(i).transitions.size(); ++t) {
				const QString &target = itemTransitions.at(i).transitions.at(t).first;
				const QString &condition = itemTransitions.at(i).transitions.at(t).second;
				int to = nodeIndex.value(target, -1);
				if (to < 0)
					to = addNode(target, itemTransitions.at(i).lines.value(t, item.line),
						QString(), false);
				addEdge(from, to, condition, itemTransitions.at(i).lines.value(t, item.line));
			}
		}
	}
	if (defaultItem >= 0) {
		const int from = nodeIndex.value(defaultSource, -1);
		for (int t = 0; t < itemTransitions.at(defaultItem).transitions.size(); ++t) {
			const QString &target = itemTransitions.at(defaultItem).transitions.at(t).first;
			const QString &condition = itemTransitions.at(defaultItem).transitions.at(t).second;
			int to = nodeIndex.value(target, -1);
			if (to < 0)
				to = addNode(target, itemTransitions.at(defaultItem).lines.value(t,
					block.items.at(defaultItem).line), QString(), false);
			addEdge(from, to, condition,
				itemTransitions.at(defaultItem).lines.value(t, block.items.at(defaultItem).line));
		}
	}

	if (edges.isEmpty())
		return false;
	graph->selector = block.selector;
	graph->headerLine = block.headerLine;
	graph->signal = variable;
	graph->nodes = nodes;
	graph->edges = edges;
	return true;
}

} // namespace svedit::hdl
