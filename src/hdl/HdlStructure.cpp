#include "hdl/HdlStructure.h"

#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <limits>

namespace svedit::hdl {

namespace {

struct Token {
	QString text;
	int offset = 0;
};

bool isWordStart(QChar ch) {
	return ch.isLetter() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

bool isWordChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

} // namespace

/// 注释与字符串抹成空格，保留长度与换行：后续偏移与行号都按原文本计算。
QString sanitizeHdl(const QString &text) {
	QString out = text;
	bool blockComment = false;
	bool lineComment = false;
	bool inString = false;
	for (int i = 0; i < out.size(); ++i) {
		const QChar ch = out.at(i);
		const QChar next = (i + 1 < out.size()) ? out.at(i + 1) : QChar();
		if (ch == QLatin1Char('\n')) {
			lineComment = false;
			if (!inString)
				continue;
			// 未闭合的字符串在行尾结束（HDL 字符串通常不跨行）
			inString = false;
			continue;
		}
		if (lineComment) {
			out[i] = QLatin1Char(' ');
			continue;
		}
		if (blockComment) {
			if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
				out[i] = QLatin1Char(' ');
				out[i + 1] = QLatin1Char(' ');
				++i;
				blockComment = false;
			} else {
				out[i] = QLatin1Char(' ');
			}
			continue;
		}
		if (inString) {
			out[i] = QLatin1Char(' ');
			if (ch == QLatin1Char('\\'))
				out[i + 1 < out.size() ? ++i : i] = QLatin1Char(' ');
			else if (ch == QLatin1Char('"'))
				inString = false;
			continue;
		}
		if (ch == QLatin1Char('/') && next == QLatin1Char('/')) {
			out[i] = QLatin1Char(' ');
			out[i + 1] = QLatin1Char(' ');
			++i;
			lineComment = true;
			continue;
		}
		if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
			out[i] = QLatin1Char(' ');
			out[i + 1] = QLatin1Char(' ');
			++i;
			blockComment = true;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			out[i] = QLatin1Char(' ');
			inString = true;
			continue;
		}
	}
	return out;
}

namespace {

QVector<Token> tokenize(const QString &text) {
	QVector<Token> tokens;
	int i = 0;
	while (i < text.size()) {
		const QChar ch = text.at(i);
		if (ch.isSpace()) {
			++i;
			continue;
		}
		if (isWordStart(ch)) {
			const int start = i;
			while (i < text.size() && isWordChar(text.at(i)))
				++i;
			tokens.append({text.mid(start, i - start), start});
			continue;
		}
		if (ch.isDigit() || ch == QLatin1Char('\'')) { // 数字与 1'b0 之类的字面量整体跳过
			const int start = i;
			++i;
			while (i < text.size() && (isWordChar(text.at(i)) || text.at(i) == QLatin1Char('\'')))
				++i;
			tokens.append({text.mid(start, i - start), start});
			continue;
		}
		tokens.append({QString(ch), i});
		++i;
	}
	return tokens;
}

int lineAt(const QVector<int> &lineStarts, int offset) {
	const auto it = std::upper_bound(lineStarts.begin(), lineStarts.end(), offset);
	return static_cast<int>(it - lineStarts.begin()) - 1;
}

QVector<int> buildLineStarts(const QString &text) {
	QVector<int> starts{0};
	for (int i = 0; i < text.size(); ++i) {
		if (text.at(i) == QLatin1Char('\n'))
			starts.append(i + 1);
	}
	return starts;
}

/// 从 open 位置的 '('/'['/'{' 开始找配对位置；找不到返回 -1。
int matchBracket(const QString &text, int open) {
	const QChar o = text.at(open);
	QChar c;
	if (o == QLatin1Char('('))
		c = QLatin1Char(')');
	else if (o == QLatin1Char('['))
		c = QLatin1Char(']');
	else
		c = QLatin1Char('}');
	int depth = 0;
	for (int i = open; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == o) {
			++depth;
		} else if (ch == c) {
			--depth;
			if (depth == 0)
				return i;
		}
	}
	return -1;
}

int findTopLevelSemicolon(const QString &text, int from) {
	int depth = 0;
	for (int i = from; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			--depth;
		else if (ch == QLatin1Char(';') && depth == 0)
			return i;
	}
	return -1;
}

QStringList splitTopLevel(const QString &text, QChar separator) {
	QStringList parts;
	int depth = 0;
	int start = 0;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			--depth;
		else if (ch == separator && depth == 0) {
			parts.append(text.mid(start, i - start));
			start = i + 1;
		}
	}
	parts.append(text.mid(start));
	return parts;
}

const QSet<QString> &directionWords() {
	static const QSet<QString> words{QStringLiteral("input"), QStringLiteral("output"),
		QStringLiteral("inout"), QStringLiteral("ref")};
	return words;
}

const QSet<QString> &typeWords() {
	static const QSet<QString> words{QStringLiteral("logic"), QStringLiteral("wire"),
		QStringLiteral("reg"), QStringLiteral("bit"), QStringLiteral("byte"),
		QStringLiteral("int"), QStringLiteral("integer"), QStringLiteral("real"),
		QStringLiteral("time"), QStringLiteral("tri"), QStringLiteral("wand"), QStringLiteral("wor"),
		// 这些类型也是可声明的变量类型；接收者补全要靠它们出现在 declarations 里。
		QStringLiteral("string"), QStringLiteral("event"), QStringLiteral("mailbox"),
		QStringLiteral("semaphore"), QStringLiteral("process"), QStringLiteral("chandle"),
		QStringLiteral("shortreal"), QStringLiteral("realtime")};
	return words;
}

const QSet<QString> &qualifierWords() {
	static const QSet<QString> words{QStringLiteral("signed"), QStringLiteral("unsigned"),
		QStringLiteral("var"), QStringLiteral("automatic"), QStringLiteral("static"),
		QStringLiteral("const")};
	return words;
}

QString firstWidth(const QString &text) {
	const QRegularExpression re(QStringLiteral("\\[[^\\]]*\\]"));
	const QRegularExpressionMatch m = re.match(text);
	return m.hasMatch() ? m.captured(0) : QString();
}

QString lastIdentifier(const QString &text) {
	static const QRegularExpression re(QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
	QString name;
	QRegularExpressionMatchIterator it = re.globalMatch(text);
	while (it.hasNext()) {
		const QRegularExpressionMatch m = it.next();
		name = m.captured(0);
	}
	return name;
}

/// 声明头单行化：空白压成单空格，括号/逗号/分号两侧不留空格，去掉末尾分号。
QString normalizedDeclaration(const QString &text) {
	QString out;
	out.reserve(text.size());
	bool pendingSpace = false;
	for (const QChar ch : text) {
		if (ch.isSpace()) {
			pendingSpace = true;
			continue;
		}
		if (pendingSpace && !out.isEmpty()) {
			const QChar prev = out.at(out.size() - 1);
			const bool tight = prev == QLatin1Char('(') || prev == QLatin1Char('[')
				|| ch == QLatin1Char(')') || ch == QLatin1Char(']')
				|| ch == QLatin1Char(',') || ch == QLatin1Char('(')
				|| ch == QLatin1Char(';');
			if (!tight)
				out += QLatin1Char(' ');
		}
		pendingSpace = false;
		out += ch;
	}
	while (out.endsWith(QLatin1Char(';')))
		out.chop(1);
	return out.trimmed();
}

/// 例程声明头：从 function/task（含前置限定符）到参数表右括号。
QString routineHeader(const QString &statement, const QString &kind) {
	static const QSet<QString> qualifiers{
		QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("virtual"),
		QStringLiteral("static"), QStringLiteral("local"), QStringLiteral("protected"),
		QStringLiteral("automatic"), QStringLiteral("const")
	};
	const QString text = statement.trimmed();
	const int keyword = text.toLower().indexOf(kind);
	if (keyword < 0)
		return normalizedDeclaration(text);

	int start = keyword;
	const QStringList prefix = text.left(keyword).split(
		QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
	bool allQualifiers = !prefix.isEmpty();
	for (const QString &word : prefix)
		allQualifiers = allQualifiers && qualifiers.contains(word.toLower());
	if (allQualifiers)
		start = 0;

	const int open = text.indexOf(QLatin1Char('('), keyword + kind.size());
	int depth = 0;
	int close = -1;
	for (int i = open; open >= 0 && i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('('))
			++depth;
		else if (ch == QLatin1Char(')') && --depth == 0) {
			close = i;
			break;
		}
	}
	const int end = close >= 0 ? close + 1 : text.size();
	return normalizedDeclaration(text.mid(start, end - start));
}

/// function 的返回类型：关键字与名字之间的词，去掉限定符；task/void/构造函数为空。
QString routineReturnType(const QString &kind, const QString &name, const QString &header) {
	if (kind != QLatin1String("function") || name.isEmpty())
		return QString();
	static const QSet<QString> ignored{
		QStringLiteral("function"), QStringLiteral("automatic"), QStringLiteral("static"),
		QStringLiteral("virtual"), QStringLiteral("pure"), QStringLiteral("extern"),
		QStringLiteral("local"), QStringLiteral("protected"), QStringLiteral("const")
	};
	const int open = header.indexOf(QLatin1Char('('));
	const int nameIndex = header.lastIndexOf(name, open < 0 ? header.size() - 1 : open);
	const QString beforeName = nameIndex > 0 ? header.left(nameIndex) : QString();
	QStringList words;
	for (const QString &word : beforeName.split(QRegularExpression(QStringLiteral("\\s+")),
			Qt::SkipEmptyParts)) {
		if (!ignored.contains(word.toLower()))
			words << word;
	}
	// 类外定义 `function cls::foo` 的 `cls::` 是作用域，不是返回类型。
	while (!words.isEmpty() && words.last().endsWith(QLatin1String("::")))
		words.removeLast();
	const QString type = words.join(QLatin1Char(' ')).trimmed();
	if (type.isEmpty() || type.compare(QLatin1String("void"), Qt::CaseInsensitive) == 0)
		return QString();
	return type;
}

/// 解析 ANSI 端口表里的 interface 端口：my_if bus / my_if.master bus。
bool parseInterfacePort(const QString &raw, HdlPort *port) {
	if (!port)
		return false;
	QString text = raw.trimmed();
	const int eq = text.indexOf(QLatin1Char('='));
	if (eq >= 0)
		text = text.left(eq).trimmed();
	if (text.isEmpty())
		return false;
	const QStringList words = text.split(QRegularExpression(QStringLiteral("\\s+")),
		Qt::SkipEmptyParts);
	if (words.size() != 2)
		return false;
	const QString type = words.at(0);
	const QString name = words.at(1);
	const QString typeLower = type.toLower();
	if (directionWords().contains(typeLower) || typeWords().contains(typeLower)
		|| qualifierWords().contains(typeLower))
		return false;
	if (!QRegularExpression(QStringLiteral("^[A-Za-z_][A-Za-z0-9_$]*(\\.[A-Za-z_][A-Za-z0-9_$]*)?$"))
		.match(type).hasMatch())
		return false;
	if (!QRegularExpression(QStringLiteral("^[A-Za-z_][A-Za-z0-9_$]*$")).match(name).hasMatch())
		return false;
	const int dot = type.indexOf(QLatin1Char('.'));
	port->interfacePort = true;
	port->direction = QStringLiteral("interface");
	port->type = dot < 0 ? type : type.left(dot);
	port->modport = dot < 0 ? QString() : type.mid(dot + 1);
	port->name = name;
	return true;
}

/// 解析一条端口声明；direction 为空表示不是 ANSI 端口声明。
HdlPort parsePortDeclaration(const QString &raw, int line) {
	HdlPort port;
	port.line = line;
	QString text = raw;
	// 去掉默认值（input int a = 0）
	const int eq = text.indexOf(QLatin1Char('='));
	if (eq >= 0)
		text = text.left(eq);

	const QVector<Token> tokens = tokenize(text);
	QString name;
	QString type;
	for (const Token &token : tokens) {
		const QString t = token.text.toLower();
		if (directionWords().contains(t)) {
			port.direction = t;
		} else if (typeWords().contains(t)) {
			if (type.isEmpty())
				type = token.text;
		}
	}
	port.type = type;
	port.width = firstWidth(text);

	// 名字取最后一个标识符，但排除方向/类型/修饰词
	QString candidate;
	for (const Token &token : tokens) {
		const QString lower = token.text.toLower();
		if (!isWordStart(token.text.at(0)))
			continue;
		if (directionWords().contains(lower) || typeWords().contains(lower)
			|| qualifierWords().contains(lower))
			continue;
		candidate = token.text;
	}
	name = candidate;
	port.name = name;
	if (port.type.isEmpty()) {
		QVector<QString> identifiers;
		for (const Token &token : tokens) {
			const QString lower = token.text.toLower();
			if (!isWordStart(token.text.at(0)))
				continue;
			if (directionWords().contains(lower) || typeWords().contains(lower)
				|| qualifierWords().contains(lower))
				continue;
			// 位宽里的标识符不是类型名
			const int open = text.lastIndexOf(QLatin1Char('['), std::max(0, token.offset - 1));
			const int close = open >= 0 ? text.indexOf(QLatin1Char(']'), open) : -1;
			if (open >= 0 && close > token.offset)
				continue;
			identifiers << token.text;
		}
		if (identifiers.size() >= 2)
			port.type = identifiers.at(identifiers.size() - 2);
	}
	return port;
}

/// 解析 "parameter int W = 8, D = 16" 这类声明，返回若干名字（含位宽）。
QVector<HdlNamed> parseParamDeclaration(const QString &raw, const QString &kind, int line) {
	QVector<HdlNamed> result;
	QString text = raw;
	const int kw = text.indexOf(kind, 0, Qt::CaseInsensitive);
	if (kw >= 0)
		text = text.mid(kw + kind.size());
	const QString width = firstWidth(text);
	const QStringList parts = splitTopLevel(text, QLatin1Char(','));
	for (const QString &part : parts) {
		QString chunk = part;
		const int eq = chunk.indexOf(QLatin1Char('='));
		if (eq >= 0)
			chunk = chunk.left(eq);
		QString name;
		static const QRegularExpression re(QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
		QRegularExpressionMatchIterator it = re.globalMatch(chunk);
		while (it.hasNext()) {
			const QString candidate = it.next().captured(0);
			const QString lower = candidate.toLower();
			if (typeWords().contains(lower) || qualifierWords().contains(lower))
				continue;
			name = candidate;
		}
		if (name.isEmpty())
			continue;
		HdlNamed named;
		named.name = name;
		named.kind = kind;
		named.width = width;
		named.line = line;
		result.append(named);
	}
	return result;
}

// typedef enum [base] { A, B = 2, C } name;  → 词法级收集 A/B/C（不判作用域，供补全）。
QStringList parseEnumMembers(const QString &stmt) {
	QStringList members;
	const QVector<Token> tokens = tokenize(stmt);
	if (tokens.isEmpty() || tokens.first().text.toLower() != QLatin1String("typedef"))
		return members;
	const int braceOpen = stmt.indexOf(QLatin1Char('{'));
	if (braceOpen < 0)
		return members;
	if (!stmt.left(braceOpen).toLower().contains(QLatin1String("enum")))
		return members;
	int depth = 0;
	int braceClose = -1;
	for (int i = braceOpen; i < stmt.size(); ++i) {
		if (stmt.at(i) == QLatin1Char('{'))
			++depth;
		else if (stmt.at(i) == QLatin1Char('}') && --depth == 0) {
			braceClose = i;
			break;
		}
	}
	if (braceClose <= braceOpen)
		return members;
	const QString body = stmt.mid(braceOpen + 1, braceClose - braceOpen - 1);
	for (const QString &part : splitTopLevel(body, QLatin1Char(','))) {
		QString text = part;
		const int eq = text.indexOf(QLatin1Char('='));
		if (eq >= 0)
			text = text.left(eq);
		for (const Token &t : tokenize(text)) {
			if (t.text.isEmpty() || !isWordStart(t.text.at(0)))
				continue;
			const QString lower = t.text.toLower();
			if (typeWords().contains(lower) || qualifierWords().contains(lower))
				continue;
			members.append(t.text);
			break;
		}
	}
	return members;
}

QVector<HdlNamed> parseSignalDeclaration(const QString &raw, int line) {
	QVector<HdlNamed> result;
	const QVector<Token> tokens = tokenize(raw);
	if (tokens.isEmpty())
		return result;
	static const QSet<QString> nonDeclHeads{
		QStringLiteral("typedef"), QStringLiteral("struct"), QStringLiteral("union"),
		QStringLiteral("enum"), QStringLiteral("class"), QStringLiteral("interface"),
		QStringLiteral("package"), QStringLiteral("module"), QStringLiteral("import"),
		QStringLiteral("export"), QStringLiteral("function"), QStringLiteral("task"),
		QStringLiteral("assign"), QStringLiteral("always"), QStringLiteral("always_ff"),
		QStringLiteral("always_comb"), QStringLiteral("always_latch"), QStringLiteral("initial"),
		QStringLiteral("final"), QStringLiteral("generate"), QStringLiteral("for"),
		QStringLiteral("if"), QStringLiteral("else"), QStringLiteral("case"),
		QStringLiteral("return"), QStringLiteral("constraint"), QStringLiteral("covergroup"),
		QStringLiteral("property"), QStringLiteral("sequence")
	};
	if (nonDeclHeads.contains(tokens.first().text.toLower()))
		return result;
	// 跳过 local/protected/rand/static/const 等前置限定符后，紧跟的必须是类型词。
	// 不能在后文里随便找：`my_class #(int) c;` 的参数类型不是 c 的类型。
	static const QSet<QString> declQualifiers{QStringLiteral("local"),
		QStringLiteral("protected"), QStringLiteral("rand"), QStringLiteral("randc"),
		QStringLiteral("static"), QStringLiteral("const"), QStringLiteral("var")};
	int typeIndex = 0;
	while (typeIndex < tokens.size()
		&& declQualifiers.contains(tokens.at(typeIndex).text.toLower()))
		++typeIndex;
	if (typeIndex >= tokens.size()
		|| !typeWords().contains(tokens.at(typeIndex).text.toLower()))
		return result;
	const QString kind = tokens.at(typeIndex).text.toLower();
	QString text = raw;
	const int eq = text.indexOf(QLatin1Char('='));
	if (eq >= 0)
		text = text.left(eq);

	QVector<Token> names;
	for (int i = typeIndex + 1; i < tokens.size(); ++i) {
		const Token &token = tokens.at(i);
		if (eq >= 0 && token.offset >= eq)
			continue; // 初始化表达式里的标识符不是声明名
		const QString lower = token.text.toLower();
		if (!isWordStart(token.text.at(0)))
			continue;
		if (qualifierWords().contains(lower) || typeWords().contains(lower))
			continue;
		// 跳过位宽里的内容：找 token 前面最近的 '['，只有它的配对 ']' 在 token 之后才算在括号内。
		const int open = text.lastIndexOf(QLatin1Char('['), std::max(0, token.offset - 1));
		const int close = open >= 0 ? text.indexOf(QLatin1Char(']'), open) : -1;
		if (open >= 0 && close > token.offset) {
			// 形如 [7:0]：冒号两侧的数字/标识符都在位宽内
			continue;
		}
		names.append(token);
	}
	const QString width = names.isEmpty() ? QString()
		: firstWidth(text.left(names.first().offset));
	static const QRegularExpression memoryRe(QStringLiteral("\\[[^\\]]+\\]"));
	for (const Token &token : names) {
		HdlNamed named;
		named.name = token.text;
		named.kind = kind;
		named.width = width;
		named.line = line;
		const int nameEnd = token.offset + token.text.size();
		int stop = text.indexOf(QLatin1Char(','), nameEnd);
		if (stop < 0)
			stop = text.size();
		const QString suffix = text.mid(nameEnd, stop - nameEnd);
		QString memory;
		auto it = memoryRe.globalMatch(suffix);
		while (it.hasNext())
			memory += it.next().captured(0);
		named.memory = memory;
		result.append(named);
	}
	return result;
}

HdlPort *findPort(QVector<HdlPort> &ports, const QString &name) {
	for (HdlPort &port : ports) {
		if (port.name == name)
			return &port;
	}
	return nullptr;
}

bool isIdentifierToken(const Token &token) {
	return !token.text.isEmpty() && isWordStart(token.text.at(0));
}

int matchTokenBracket(const QVector<Token> &tokens, int open, const QString &openText,
	const QString &closeText) {
	int depth = 0;
	for (int i = open; i < tokens.size(); ++i) {
		if (tokens.at(i).text == openText)
			++depth;
		else if (tokens.at(i).text == closeText) {
			--depth;
			if (depth == 0)
				return i;
		}
	}
	return -1;
}

int byteColumnAt(const QString &text, const QVector<int> &lineStarts, int offset) {
	const int line = lineAt(lineStarts, offset);
	const int start = lineStarts.value(line, 0);
	return text.mid(start, std::max(0, offset - start)).toUtf8().size();
}

/// 解析实例端口表：命名连接 .p(expr)、简写 .p 与位置连接都保留原文。
QVector<HdlConnection> parseConnectionList(const QString &text, const QVector<Token> &tokens,
	int openIndex, int closeIndex, const QVector<int> &lineStarts) {
	QVector<HdlConnection> connections;
	auto addSegment = [&](int fromToken, int toToken, const QString &port, int position) {
		HdlConnection connection;
		connection.port = port;
		connection.position = position;
		if (fromToken <= toToken && fromToken > openIndex && toToken < closeIndex) {
			int start = tokens.at(fromToken).offset;
			int end = tokens.at(toToken).offset + tokens.at(toToken).text.size();
			while (start < end && text.at(start).isSpace())
				++start;
			while (end > start && text.at(end - 1).isSpace())
				--end;
			connection.expression = text.mid(start, end - start);
			connection.line = lineAt(lineStarts, start);
			connection.column = byteColumnAt(text, lineStarts, start);
		} else {
			// 空连接：位置取右括号附近，双击仍能定位到端口表
			const int anchor = tokens.at(std::min(closeIndex,
				static_cast<int>(tokens.size()) - 1)).offset;
			connection.line = lineAt(lineStarts, anchor);
			connection.column = byteColumnAt(text, lineStarts, anchor);
		}
		connections.append(connection);
	};

	int positional = 0;
	int i = openIndex + 1;
	while (i < closeIndex) {
		if (tokens.at(i).text == QLatin1String(",")) {
			++i;
			continue;
		}
		// 预处理指令行（`ifdef/`else/`endif …）不参与端口表语法。裸文本解析
		// （没开项目预处理时）要整行跳过，否则指令后的宏名会被当成位置连接表达式。
		if (tokens.at(i).text == QLatin1String("`")) {
			const int lineStart = text.lastIndexOf(QLatin1Char('\n'), tokens.at(i).offset - 1) + 1;
			bool onlySpace = true;
			for (int p = lineStart; p < tokens.at(i).offset; ++p) {
				if (!text.at(p).isSpace()) {
					onlySpace = false;
					break;
				}
			}
			if (onlySpace) {
				int lineEnd = text.indexOf(QLatin1Char('\n'), tokens.at(i).offset);
				if (lineEnd < 0)
					lineEnd = text.size();
				while (i < closeIndex && tokens.at(i).offset < lineEnd)
					++i;
				continue;
			}
		}
		if (tokens.at(i).text == QLatin1String(".") && i + 1 < closeIndex) {
			const QString port = tokens.at(i + 1).text;
			if (port == QLatin1String("*")) {
				// .* 不是「名为 * 的端口」，而是按名字隐式连接：只记通配标志，
				// 具体连了哪些端口要由使用方按子模块端口表展开，否则图上多出一个假引脚。
				HdlConnection connection;
				connection.wildcard = true;
				connection.portLine = lineAt(lineStarts, tokens.at(i).offset);
				connection.portColumn = byteColumnAt(text, lineStarts, tokens.at(i).offset);
				connection.portOffset = tokens.at(i).offset;
				connection.line = connection.portLine;
				connection.column = connection.portColumn;
				int next = i + 2;
				// .*base：紧跟的标识符是命名基址（按 base 的成员匹配端口名），
				// 是同一条通配连接的属性。必须在这里吃掉，否则它会掉进位置连接分支，
				// 变成「多一条位置连接」——图上多个假引脚、追踪多段假链路。
				if (next < closeIndex && isWordStart(tokens.at(next).text.at(0))) {
					connection.wildcardBase = tokens.at(next).text;
					++next;
					// .*base.member：继续把后面的 .成员 链吃进基址，避免残链被当成裸 .name 连接。
					while (next + 1 < closeIndex && tokens.at(next).text == QLatin1String(".")
						&& isWordStart(tokens.at(next + 1).text.at(0))) {
						connection.wildcardBase += QLatin1String(".")
							+ tokens.at(next + 1).text;
						next += 2;
					}
				}
				connections.append(connection);
				i = next;
				continue;
			}
			if (i + 2 < closeIndex && tokens.at(i + 2).text == QLatin1String("(")) {
				const int close = matchTokenBracket(tokens, i + 2, QStringLiteral("("),
					QStringLiteral(")"));
				if (close < 0 || close > closeIndex)
					break;
				addSegment(i + 3, close - 1, port, -1);
				connections.last().portLine = lineAt(lineStarts, tokens.at(i + 1).offset);
				connections.last().portColumn = byteColumnAt(text, lineStarts,
					tokens.at(i + 1).offset);
				connections.last().portOffset = tokens.at(i + 1).offset;
				i = close + 1;
			} else {
				HdlConnection connection;
				connection.port = port;
				connection.expression = port;
				connection.line = lineAt(lineStarts, tokens.at(i + 1).offset);
				connection.column = byteColumnAt(text, lineStarts, tokens.at(i + 1).offset);
				connection.portLine = connection.line;
				connection.portColumn = connection.column;
				connections.append(connection);
				i += 2;
			}
			continue;
		}

		int depth = 0;
		int j = i;
		while (j < closeIndex) {
			const QString token = tokens.at(j).text;
			if (token == QLatin1String("(") || token == QLatin1String("[")
				|| token == QLatin1String("{")) {
				++depth;
			} else if (token == QLatin1String(")") || token == QLatin1String("]")
				|| token == QLatin1String("}")) {
				--depth;
			} else if (token == QLatin1String(",") && depth == 0) {
				break;
			}
			++j;
		}
		addSegment(i, j - 1, QString(), positional++);
		i = (j < closeIndex) ? j + 1 : closeIndex;
	}
	return connections;
}

const QSet<QString> &instanceBlockedWords() {
	static const QSet<QString> words{
		QStringLiteral("module"), QStringLiteral("endmodule"), QStringLiteral("interface"),
		QStringLiteral("endinterface"), QStringLiteral("program"), QStringLiteral("endprogram"),
		QStringLiteral("package"), QStringLiteral("endpackage"), QStringLiteral("class"),
		QStringLiteral("endclass"), QStringLiteral("function"), QStringLiteral("endfunction"),
		QStringLiteral("task"), QStringLiteral("endtask"), QStringLiteral("begin"),
		QStringLiteral("end"), QStringLiteral("generate"), QStringLiteral("endgenerate"),
		QStringLiteral("if"), QStringLiteral("else"), QStringLiteral("for"),
		QStringLiteral("while"), QStringLiteral("do"), QStringLiteral("case"),
		QStringLiteral("casex"), QStringLiteral("casez"), QStringLiteral("endcase"),
		QStringLiteral("always"), QStringLiteral("always_ff"), QStringLiteral("always_comb"),
		QStringLiteral("always_latch"), QStringLiteral("initial"), QStringLiteral("final"),
		QStringLiteral("assign"), QStringLiteral("parameter"), QStringLiteral("localparam"),
		QStringLiteral("input"), QStringLiteral("output"), QStringLiteral("inout"),
		QStringLiteral("ref"), QStringLiteral("logic"), QStringLiteral("wire"),
		QStringLiteral("reg"), QStringLiteral("bit"), QStringLiteral("byte"),
		QStringLiteral("shortint"), QStringLiteral("int"), QStringLiteral("longint"),
		QStringLiteral("integer"), QStringLiteral("real"), QStringLiteral("realtime"),
		QStringLiteral("shortreal"), QStringLiteral("time"), QStringLiteral("signed"),
		QStringLiteral("unsigned"), QStringLiteral("var"), QStringLiteral("typedef"),
		QStringLiteral("import"), QStringLiteral("export"), QStringLiteral("virtual"),
		QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("static"),
		QStringLiteral("automatic"), QStringLiteral("const"), QStringLiteral("return"),
		QStringLiteral("break"), QStringLiteral("continue"), QStringLiteral("fork"),
		QStringLiteral("join"), QStringLiteral("join_any"), QStringLiteral("join_none"),
		QStringLiteral("disable"), QStringLiteral("wait"), QStringLiteral("assert"),
		QStringLiteral("assume"), QStringLiteral("cover"), QStringLiteral("property"),
		QStringLiteral("sequence"), QStringLiteral("covergroup"), QStringLiteral("rand"),
		QStringLiteral("randc"), QStringLiteral("new"), QStringLiteral("this"),
		QStringLiteral("super"), QStringLiteral("bind"), QStringLiteral("defparam"),
		QStringLiteral("genvar"), QStringLiteral("unique"), QStringLiteral("priority"),
		QStringLiteral("inside"), QStringLiteral("type"), QStringLiteral("struct"),
		QStringLiteral("union"), QStringLiteral("enum"), QStringLiteral("packed"),
		QStringLiteral("void"), QStringLiteral("string"), QStringLiteral("event"),
		QStringLiteral("and"), QStringLiteral("or"), QStringLiteral("nand"),
		QStringLiteral("nor"), QStringLiteral("xor"), QStringLiteral("xnor"),
		QStringLiteral("buf"), QStringLiteral("not"), QStringLiteral("bufif0"),
		QStringLiteral("bufif1"), QStringLiteral("notif0"), QStringLiteral("notif1"),
		QStringLiteral("pullup"), QStringLiteral("pulldown"), QStringLiteral("tran"),
		QStringLiteral("tranif0"), QStringLiteral("tranif1"), QStringLiteral("cmos"),
		QStringLiteral("nmos"), QStringLiteral("pmos"), QStringLiteral("rcmos"),
		QStringLiteral("rnmos"), QStringLiteral("rpmos")};
	return words;
}

/// 从模块体 token 中提取模块例化；只做词法近似，不展开 generate/参数。
void parseInstances(HdlUnit &unit, const QString &clean, const QVector<Token> &tokens,
	const QVector<int> &lineStarts, int bodyStart, int bodyLimit) {
	int i = 0;
	while (i < tokens.size() && tokens.at(i).offset < bodyStart)
		++i;

	int generateDepth = 0;
	int routineDepth = 0;
	int proceduralDepth = 0;
	int proceduralBlocks = 0;
	bool waitingProceduralBody = false;
	while (i < tokens.size() && tokens.at(i).offset < bodyLimit) {
		const QString lower = tokens.at(i).text.toLower();
		if (proceduralDepth > 0) {
			if (waitingProceduralBody) {
				if (lower == QLatin1String("begin") || lower == QLatin1String("fork")) {
					waitingProceduralBody = false;
					proceduralBlocks = 1;
				} else if (tokens.at(i).text == QLatin1String(";")) {
					proceduralDepth = 0;
				}
				++i;
				continue;
			}
			if (lower == QLatin1String("begin") || lower == QLatin1String("fork")) {
				++proceduralBlocks;
			} else if (lower == QLatin1String("end") || lower == QLatin1String("join")
				|| lower == QLatin1String("join_any") || lower == QLatin1String("join_none")) {
				--proceduralBlocks;
				if (proceduralBlocks <= 0)
					proceduralDepth = 0;
			}
			++i;
			continue;
		}
		if (lower == QLatin1String("initial") || lower == QLatin1String("final")
			|| lower == QLatin1String("always") || lower == QLatin1String("always_ff")
			|| lower == QLatin1String("always_comb") || lower == QLatin1String("always_latch")) {
			proceduralDepth = 1;
			waitingProceduralBody = true;
			++i;
			continue;
		}
		if (lower == QLatin1String("generate")) {
			++generateDepth;
			++i;
			continue;
		}
		if (lower == QLatin1String("endgenerate")) {
			generateDepth = std::max(0, generateDepth - 1);
			++i;
			continue;
		}
		if (lower == QLatin1String("function") || lower == QLatin1String("task")) {
			++routineDepth;
			++i;
			continue;
		}
		if (lower == QLatin1String("endfunction") || lower == QLatin1String("endtask")) {
			routineDepth = std::max(0, routineDepth - 1);
			++i;
			continue;
		}
		if (routineDepth > 0 || !isIdentifierToken(tokens.at(i))
			|| instanceBlockedWords().contains(lower)) {
			++i;
			continue;
		}

		const QString previous = i > 0 ? tokens.at(i - 1).text : QString();
		if (previous == QLatin1String(".") || previous == QLatin1String("::")
			|| previous == QLatin1String("#") || previous == QLatin1String("'")) {
			++i;
			continue;
		}

		int j = i + 1;
		QVector<HdlConnection> parameterConnections;
		int parameterOpen = -1;
		int parameterClose = -1;
		if (j < tokens.size() && tokens.at(j).text == QLatin1String("#")) {
			if (j + 1 >= tokens.size() || tokens.at(j + 1).text != QLatin1String("(")) {
				++i;
				continue;
			}
			const int close = matchTokenBracket(tokens, j + 1, QStringLiteral("("), QStringLiteral(")"));
			if (close < 0) {
				++i;
				continue;
			}
			parameterOpen = tokens.at(j + 1).offset;
			parameterClose = tokens.at(close).offset;
			parameterConnections = parseConnectionList(clean, tokens, j + 1, close, lineStarts);
			j = close + 1;
		}
		if (j >= tokens.size() || !isIdentifierToken(tokens.at(j))
			|| instanceBlockedWords().contains(tokens.at(j).text.toLower())) {
			++i;
			continue;
		}

		QVector<QPair<QString, int>> names;
		names.append({tokens.at(j).text, lineAt(lineStarts, tokens.at(j).offset)});
		++j;
		bool arrayed = false;
		while (j < tokens.size() && tokens.at(j).text == QLatin1String("[")) {
			const int close = matchTokenBracket(tokens, j, QStringLiteral("["), QStringLiteral("]"));
			if (close < 0)
				break;
			arrayed = true;
			j = close + 1;
		}
		if (j >= tokens.size() || tokens.at(j).text != QLatin1String("(")) {
			++i;
			continue;
		}
		int close = matchTokenBracket(tokens, j, QStringLiteral("("), QStringLiteral(")"));
		if (close < 0) {
			++i;
			continue;
		}
		const int connectionOpen = tokens.at(j).offset;
		const int connectionClose = tokens.at(close).offset;
		const QVector<HdlConnection> connections = parseConnectionList(clean, tokens, j, close,
			lineStarts);
		int k = close + 1;
		bool ok = true;
		while (k < tokens.size() && tokens.at(k).text == QLatin1String(",")) {
			++k;
			if (k >= tokens.size() || !isIdentifierToken(tokens.at(k))
				|| instanceBlockedWords().contains(tokens.at(k).text.toLower())) {
				ok = false;
				break;
			}
			names.append({tokens.at(k).text, lineAt(lineStarts, tokens.at(k).offset)});
			++k;
			while (k < tokens.size() && tokens.at(k).text == QLatin1String("[")) {
				const int bracket = matchTokenBracket(tokens, k, QStringLiteral("["), QStringLiteral("]"));
				if (bracket < 0)
					break;
				arrayed = true;
				k = bracket + 1;
			}
			if (k >= tokens.size() || tokens.at(k).text != QLatin1String("(")) {
				ok = false;
				break;
			}
			close = matchTokenBracket(tokens, k, QStringLiteral("("), QStringLiteral(")"));
			if (close < 0) {
				ok = false;
				break;
			}
			k = close + 1;
		}
		if (!ok || k >= tokens.size() || tokens.at(k).text != QLatin1String(";")) {
			++i;
			continue;
		}

		for (const auto &entry : names) {
			HdlInstance instance;
			instance.moduleName = tokens.at(i).text;
			instance.instanceName = entry.first;
			instance.line = entry.second;
			instance.inGenerate = generateDepth > 0;
			instance.arrayed = arrayed;
			instance.connections = connections;
			instance.parameterConnections = parameterConnections;
			instance.parameterOpenOffset = parameterOpen;
			instance.parameterCloseOffset = parameterClose;
			instance.connectionOpenOffset = connectionOpen;
			instance.connectionCloseOffset = connectionClose;
			unit.instances.append(instance);
		}
		i = k + 1;
	}
}

/// 收集隐式线网判定需要的文件级抑制集（在抹掉注释/字符串的文本上扫）。
void collectFileLevelSuppressions(const QString &clean, HdlDocument *document) {
	static const QRegularExpression defineRe(
		QStringLiteral("`define\\s+([A-Za-z_][A-Za-z0-9_]*)"));
	static const QRegularExpression netTypeRe(
		QStringLiteral("`default_nettype\\s+([A-Za-z_][A-Za-z0-9_]*)"));
	static const QRegularExpression genvarRe(
		QStringLiteral("\\bgenvar\\s+([^;\\n]+)"));
	static const QRegularExpression forRe(
		QStringLiteral("\\bfor\\s*\\(\\s*(?:int|integer|genvar|bit|logic|reg|byte|shortint"
			"|int unsigned)?\\s*([A-Za-z_$][A-Za-z0-9_$]*)\\s*="));
	QRegularExpressionMatchIterator it = defineRe.globalMatch(clean);
	while (it.hasNext())
		document->macroNames.insert(it.next().capturedTexts().value(1));
	// 最后一次 `default_nettype 生效；条件编译分支里的写法不做判定，宁可少报。
	QRegularExpressionMatchIterator types = netTypeRe.globalMatch(clean);
	QString lastNetType;
	while (types.hasNext())
		lastNetType = types.next().capturedTexts().value(1);
	document->defaultNetTypeNone = lastNetType.compare(QLatin1String("none"),
		Qt::CaseInsensitive) == 0;
	QRegularExpressionMatchIterator genvars = genvarRe.globalMatch(clean);
	while (genvars.hasNext()) {
		const QStringList parts = genvars.next().capturedTexts().value(1)
			.split(QLatin1Char(','), Qt::SkipEmptyParts);
		for (const QString &part : parts) {
			const QString name = part.trimmed();
			if (QRegularExpression(QStringLiteral("^[A-Za-z_][A-Za-z0-9_$]*$"))
				.match(name).hasMatch())
				document->loopNames.insert(name);
		}
	}
	QRegularExpressionMatchIterator fors = forRe.globalMatch(clean);
	while (fors.hasNext())
		document->loopNames.insert(fors.next().capturedTexts().value(1));
}

void addStructureNote(HdlDocument &document, const QString &text,
	const QVector<int> &lineStarts, int offset, const QString &code, const QString &message) {
	document.notes.append(message);
	const int line = lineAt(lineStarts, offset);
	const int column = text.mid(lineStarts.at(line), offset - lineStarts.at(line)).toUtf8().size();
	document.diagnostics.append({offset, line, column, code, message});
}

} // namespace

HdlDocument parseHdl(const QString &text) {
	HdlDocument document;
	const QString clean = sanitizeHdl(text);
	const QVector<int> lineStarts = buildLineStarts(clean);
	const QVector<Token> tokens = tokenize(clean);

	static const QSet<QString> starters{QStringLiteral("module"), QStringLiteral("interface"),
		QStringLiteral("package"), QStringLiteral("class"), QStringLiteral("program")};
	static const QSet<QString> enders{QStringLiteral("endmodule"), QStringLiteral("endinterface"),
		QStringLiteral("endpackage"), QStringLiteral("endclass"), QStringLiteral("endprogram")};

	struct OpenUnit {
		int index;
		QString kind;
		QString name;
		int headerEnd;
		int offset;
	};
	QVector<OpenUnit> stack;
	int routineDepth = 0;

	for (int i = 0; i < tokens.size(); ++i) {
		const Token &token = tokens.at(i);
		const QString lower = token.text.toLower();

		if (starters.contains(lower) && i + 1 < tokens.size()) {
			const Token &nameToken = tokens.at(i + 1);
			if (!isWordStart(nameToken.text.at(0)))
				continue;
			// typedef class foo; 是前向声明，不是 class body；UVM 大量使用。
			if (lower == QLatin1String("class") && i > 0
				&& tokens.at(i - 1).text.compare(QLatin1String("typedef"),
					Qt::CaseInsensitive) == 0)
				continue;
			// UVM 宏模板里的 class PREFIX``...`` 不是可导航的实际类。
			if (lower == QLatin1String("class") && nameToken.text == QLatin1String("PREFIX"))
				continue;
			// virtual interface tb_if vif; 是字段/端口类型，不是 interface 定义；
			// 否则会多压入一个永远等不到 endinterface 的单元，把后面的 endclass 配错。
			if (lower == QLatin1String("interface") && i > 0
				&& tokens.at(i - 1).text.compare(QLatin1String("virtual"),
					Qt::CaseInsensitive) == 0)
				continue;
			HdlUnit unit;
			unit.kind = lower;
			unit.name = nameToken.text;
			unit.line = lineAt(lineStarts, token.offset);
			document.units.append(unit);
			stack.append({static_cast<int>(document.units.size()) - 1, lower,
				nameToken.text, -1, token.offset});
			continue;
		}

		if (enders.contains(lower)) {
			if (!stack.isEmpty()) {
				const OpenUnit open = stack.takeLast();
				HdlUnit &unit = document.units[open.index];
				unit.endLine = lineAt(lineStarts, token.offset);
				unit.endOffset = token.offset;
			}
			continue;
		}

		if (lower == QLatin1String("function") || lower == QLatin1String("task")) {
			++routineDepth;
			continue;
		}
		if (lower == QLatin1String("endfunction") || lower == QLatin1String("endtask")) {
			routineDepth = std::max(0, routineDepth - 1);
			continue;
		}
	}
	// 未闭合的单元保持 endLine=-1，并在 notes 里说明：大纲要如实降级而不是伪造结构
	for (const OpenUnit &open : stack) {
		addStructureNote(document, text, lineStarts, open.offset,
			QStringLiteral("hdl.unclosed-unit"),
			QStringLiteral("%1 %2 未找到对应的 end（结构不完整）")
				.arg(open.kind, open.name));
	}

	// 第二遍：逐单元解析头部端口/参数与体内声明
	for (OpenUnit &open : stack)
		open.headerEnd = -1;

	for (HdlUnit &unit : document.units) {
		// 找到单元头：从 unit.line 对应的 token 开始；用名字定位更稳
		int nameIndex = -1;
		for (int i = 0; i < tokens.size(); ++i) {
			if (tokens.at(i).text == unit.name
				&& lineAt(lineStarts, tokens.at(i).offset) == unit.line) {
				nameIndex = i;
				break;
			}
		}
		if (nameIndex < 0)
			continue;
		const int headerStart = tokens.at(nameIndex).offset + unit.name.size();
		const int semicolon = findTopLevelSemicolon(clean, headerStart);
		if (semicolon < 0) {
			addStructureNote(document, text, lineStarts, headerStart,
				QStringLiteral("hdl.header-missing-semicolon"),
				QStringLiteral("%1 %2 的头部没有结束分号").arg(unit.kind, unit.name));
			continue;
		}
		const QString header = clean.mid(headerStart, semicolon - headerStart);
		const int headerLine = unit.line;

		// 参数表 #( ... )
		int searchFrom = 0;
		const int hash = header.indexOf(QLatin1Char('#'));
		if (hash >= 0) {
			const int paren = header.indexOf(QLatin1Char('('), hash);
			if (paren >= 0) {
				const int close = matchBracket(header, paren);
				if (close > paren) {
					const QString paramText = header.mid(paren + 1, close - paren - 1);
					for (const QString &part : splitTopLevel(paramText, QLatin1Char(','))) {
						QString kind = QStringLiteral("parameter");
						if (part.contains(QLatin1String("localparam")))
							kind = QStringLiteral("localparam");
						const QVector<HdlNamed> named = parseParamDeclaration(part, kind,
							lineAt(lineStarts, tokens.at(nameIndex).offset));
						unit.params.append(named);
					}
					searchFrom = close + 1;
				}
			}
		}

		// 端口表：头部里第一个顶层 (...)（在参数表之后）
		const int portOpenRel = header.indexOf(QLatin1Char('('), searchFrom);
		bool ansi = false;
		if (portOpenRel >= 0) {
			const int close = matchBracket(header, portOpenRel);
			if (close > portOpenRel) {
				unit.portListOpenOffset = headerStart + portOpenRel;
				unit.portListCloseOffset = headerStart + close;
				const QString portText = header.mid(portOpenRel + 1, close - portOpenRel - 1);
				const QStringList parts = splitTopLevel(portText, QLatin1Char(','));
				HdlPort inherited;
				int partOffset = 0;
				for (const QString &part : parts) {
					const int partStart = headerStart + portOpenRel + 1 + partOffset;
					partOffset += part.size() + 1;
					if (part.trimmed().isEmpty())
						continue;
					int lead = 0;
					while (lead < part.size() && part.at(lead).isSpace())
						++lead;
					HdlPort port;
					if (parseInterfacePort(part, &port)) {
						port.line = lineAt(lineStarts, partStart + lead);
						unit.ports.append(port);
						inherited = HdlPort();
						ansi = true;
						continue;
					}
					port = parsePortDeclaration(part,
						lineAt(lineStarts, partStart + lead));
					if (!port.direction.isEmpty()) {
						ansi = true;
						inherited = port;
					} else if (ansi) {
						// ANSI 端口列表：output reg [79:0] a, b, c; 后续名字继承方向/类型/位宽。
						// 自己没有写类型或位宽时沿用上一项，写了则以本项为准（如 a, [3:0] b）。
						port.direction = inherited.direction;
						if (port.type.isEmpty())
							port.type = inherited.type;
						if (port.width.isEmpty())
							port.width = inherited.width;
						inherited = port;
					} else {
						// 非 ANSI：只有名字
						port.name = lastIdentifier(part);
					}
					if (!port.name.isEmpty())
						unit.ports.append(port);
				}
			}
		}

		// 兼容 Verilog-Mode 测试中常见的省略头部分号的非 ANSI 写法：
		// module m (a, b)
		//   input a;
		// 端口表右括号后没有分号时，体从右括号后开始，而不是吞掉第一条声明。
		int headerEnd = semicolon + 1;
		if (unit.portListCloseOffset > 0) {
			int after = unit.portListCloseOffset + 1;
			while (after < clean.size() && clean.at(after).isSpace())
				++after;
			if (after < clean.size() && clean.at(after) != QLatin1Char(';'))
				headerEnd = after;
		}
		const int bodyStart = headerEnd;
		const int bodyLimit = (unit.closed() && unit.endOffset >= 0) ? unit.endOffset : clean.size();
		if (bodyLimit <= bodyStart)
			continue;

		// 逐语句扫描体内：方向声明（非 ANSI）、parameter/localparam、信号、函数/任务。
		// 不能只用 ';' 切语句：endfunction/endtask 自带结束作用，后面紧跟的声明没有独立分号。
		int routineNesting = 0;
		auto processStatement = [&](const QString &statement, int startOffset) {
			// 行号按首个非空白字符算：语句起点常常还停在上一条语句的分号行
			int lead = 0;
			while (lead < statement.size() && statement.at(lead).isSpace())
				++lead;
			const int stmtLine = lineAt(lineStarts, startOffset + lead);
			const QString trimmed = statement.trimmed();
			if (trimmed.isEmpty())
				return;
			int wordEnd = 0;
			while (wordEnd < trimmed.size() && !trimmed.at(wordEnd).isSpace())
				++wordEnd;
			QString firstWord = trimmed.left(wordEnd).toLower();

			// 块结束词（end/endcase）与预处理指令（`ifdef/`endif …）不带分号，
			// 会和后面的声明挤进同一条“语句”，此时首词不是声明关键字。
			// 取语句内最后一行以声明/函数关键字开头的文本再判一次：
			// 「endcase end reg [14:0] A, B;」里的声明不能丢。
			const auto isDeclHead = [](const QString &word) {
				return word == QLatin1String("function") || word == QLatin1String("task")
					|| typeWords().contains(word) || directionWords().contains(word)
					|| word == QLatin1String("parameter")
					|| word == QLatin1String("localparam");
			};
			auto wordOf = [](const QString &line) {
				const QString text = line.trimmed();
				int end = 0;
				while (end < text.size() && !text.at(end).isSpace())
					++end;
				return text.left(end).toLower();
			};
			int productiveLine = stmtLine;
			QString productive = trimmed;
			// 只在“语句被块结束词或指令行挡住”时才做这个回退：否则 typedef 结构体成员、
			// 过程块里的局部声明也会被当成模块级声明收进来（那是块作用域，不该抑制隐式线网）。
			// join/join_any/join_none 与 end* 一样不带分号；漏掉它们时
			// 「join_none end task foo();」会被当成一条语句，后面的 task 收不到。
			const bool blockedPrefix = firstWord.startsWith(QLatin1String("end"))
				|| firstWord == QLatin1String("join")
				|| firstWord == QLatin1String("join_any")
				|| firstWord == QLatin1String("join_none")
				|| firstWord == QLatin1String("else")
				|| firstWord.startsWith(QLatin1Char('`'));
			if (blockedPrefix && !isDeclHead(firstWord)) {
				const QStringList lines = statement.split(QLatin1Char('\n'));
				int lineOffset = 0;
				int bestOffset = -1;
				for (const QString &line : lines) {
					const QString text = line.trimmed();
					if (!text.isEmpty() && isDeclHead(wordOf(text)))
						bestOffset = lineOffset + int(line.indexOf(text));
					lineOffset += line.size() + 1;
				}
				if (bestOffset < 0)
					return;
				// 声明可以跨行（`localparam A = 1,\n B = 2;`、`reg [14:0] A,\n B;`）：
				// 从声明首行取到语句结尾。只取首行会把续行里的名字整段丢掉——
				// 参数名因此不高亮，非 ANSI 端口/信号声明也会少收后半截。
				productive = statement.mid(bestOffset);
				productiveLine = lineAt(lineStarts, startOffset + bestOffset);
				firstWord = wordOf(productive);
			}
			const int stmtLineUsed = productiveLine;
			const QString &stmt = productive;

			// 方法声明可能带限定符：extern / pure virtual / static / local / protected / automatic。
			static const QSet<QString> routineQualifiers{
				QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("virtual"),
				QStringLiteral("static"), QStringLiteral("local"), QStringLiteral("protected"),
				QStringLiteral("automatic"), QStringLiteral("const")
			};
			const auto routineKindOf = [](const QString &statement) {
				int pos = 0;
				while (pos < statement.size()) {
					while (pos < statement.size() && statement.at(pos).isSpace())
						++pos;
					int end = pos;
					while (end < statement.size() && !statement.at(end).isSpace())
						++end;
					const QString word = statement.mid(pos, end - pos).toLower();
					if (word == QLatin1String("function") || word == QLatin1String("task"))
						return word;
					if (!routineQualifiers.contains(word))
						return QString();
					pos = end;
				}
				return QString();
			};
			const QString routineKind = routineKindOf(productive);
			if (!routineKind.isEmpty()) {
				HdlRoutine routine;
				routine.kind = routineKind;
				QString head = stmt;
				const int paren = head.indexOf(QLatin1Char('('));
				if (paren >= 0)
					head = head.left(paren);
				routine.name = lastIdentifier(head);
				routine.signature = routineHeader(stmt, routineKind);
				routine.returnType = routineReturnType(routine.kind, routine.name,
					routine.signature);
				routine.line = stmtLineUsed;
				if (!routine.name.isEmpty())
					unit.routines.append(routine);
				++routineNesting;
				return;
			}
			if (routineNesting > 0)
				return;

			if (directionWords().contains(firstWord)) {
				// 非 ANSI：input clk, rst_n; 第一个分句带方向/类型/位宽，其余只有名字
				const QStringList parts = splitTopLevel(stmt, QLatin1Char(','));
				HdlPort base = parsePortDeclaration(parts.value(0), stmtLineUsed);
				for (int pi = 0; pi < parts.size(); ++pi) {
					HdlPort port = base;
					if (pi > 0)
						port.name = lastIdentifier(parts.at(pi));
					if (port.name.isEmpty())
						continue;
					if (HdlPort *existing = findPort(unit.ports, port.name)) {
						existing->direction = port.direction;
						existing->type = port.type;
						existing->width = port.width;
					} else {
						port.line = stmtLineUsed;
						unit.ports.append(port);
					}
				}
				return;
			}
			if (firstWord == QLatin1String("parameter") || firstWord == QLatin1String("localparam")) {
				unit.params.append(parseParamDeclaration(stmt, firstWord, stmtLineUsed));
				return;
			}
			if (firstWord == QLatin1String("typedef")) {
				for (const QString &member : parseEnumMembers(stmt))
					unit.enumMembers.append(member);
				return;
			}
			unit.declarations.append(parseSignalDeclaration(stmt, stmtLineUsed));
		};

		int stmtStart = bodyStart;
		for (const Token &token : tokens) {
			if (token.offset < bodyStart)
				continue;
			if (token.offset >= bodyLimit)
				break;
			const QString lower = token.text.toLower();
			if (token.text == QLatin1String(";")) {
				processStatement(clean.mid(stmtStart, token.offset - stmtStart), stmtStart);
				stmtStart = token.offset + 1;
			} else if (lower == QLatin1String("endfunction") || lower == QLatin1String("endtask")) {
				processStatement(clean.mid(stmtStart, token.offset - stmtStart), stmtStart);
				routineNesting = std::max(0, routineNesting - 1);
				stmtStart = token.offset + token.text.size();
			}
		}

		unit.ansiPorts = ansi;

		if (unit.kind == QLatin1String("module") || unit.kind == QLatin1String("interface")
			|| unit.kind == QLatin1String("program")) {
			parseInstances(unit, clean, tokens, lineStarts, bodyStart, bodyLimit);
			// 过程块/任务调用误识别成例化时，模块名会与本源文件的 task/function 同名；
			// 这种“例化”不可能指向外部模块，直接剔除，避免项目层次出现不可解析子模块。
			QSet<QString> routineNames;
			for (const HdlRoutine &routine : unit.routines)
				routineNames.insert(routine.name);
			if (!routineNames.isEmpty()) {
				QVector<HdlInstance> filtered;
				for (const HdlInstance &instance : unit.instances) {
					if (!routineNames.contains(instance.moduleName))
						filtered.append(instance);
				}
				unit.instances = filtered;
			}
		}
	}

	// 文件级函数/任务：类外定义的 ClassName::method(...) 与 $unit 作用域的 function/task。
	// 它们不属于任何 module/class 单元，单独收集供大纲显示。
	{
		int unitDepth = 0;
		int routineDepth = 0;
		int statementStart = 0;
		for (int i = 0; i < tokens.size(); ++i) {
			const QString lower = tokens.at(i).text.toLower();
			if (starters.contains(lower)) {
				++unitDepth;
				continue;
			}
			if (enders.contains(lower)) {
				if (unitDepth > 0) {
					--unitDepth;
					if (unitDepth == 0)
						statementStart = i + 1;
				}
				continue;
			}
			if (unitDepth > 0)
				continue;
			if (routineDepth > 0) {
				if (lower == QLatin1String("endfunction") || lower == QLatin1String("endtask")) {
					--routineDepth;
					if (routineDepth == 0)
						statementStart = i + 1;
				}
				continue;
			}
			if (tokens.at(i).text == QLatin1String(";")) {
				statementStart = i + 1;
				continue;
			}
			if (lower != QLatin1String("function") && lower != QLatin1String("task"))
				continue;
			// 宏定义/宏调用行里的 function 文本不是文件级定义。
			const int keywordLine = lineAt(lineStarts, tokens.at(i).offset);
			int lineCursor = lineStarts.value(keywordLine);
			while (lineCursor < clean.size() && clean.at(lineCursor) != QLatin1Char('\n')
				&& clean.at(lineCursor).isSpace())
				++lineCursor;
			if (lineCursor < clean.size() && clean.at(lineCursor) == QLatin1Char('`'))
				continue;
			const QString first = tokens.value(statementStart).text.toLower();
			if (first == QLatin1String("typedef") || first == QLatin1String("import")
				|| first == QLatin1String("export") || first == QLatin1String("extern")
				|| first == QLatin1String("pure") || first == QLatin1String("`"))
				continue;
			int close = i + 1;
			while (close < tokens.size() && tokens.at(close).text != QLatin1String("(")
				&& tokens.at(close).text != QLatin1String(";"))
				++close;
			if (close >= tokens.size() || tokens.at(close).text != QLatin1String("("))
				continue;
			int nameIndex = close - 1;
			while (nameIndex > i && !isIdentifierToken(tokens.at(nameIndex)))
				--nameIndex;
			if (nameIndex <= i)
				continue;
			HdlRoutine routine;
			routine.kind = lower;
			routine.name = tokens.at(nameIndex).text;
			routine.line = lineAt(lineStarts, tokens.at(i).offset);
			// 分词器把 :: 拆成两个 ':' token。
			if (nameIndex - 3 > i && tokens.at(nameIndex - 1).text == QLatin1String(":")
				&& tokens.at(nameIndex - 2).text == QLatin1String(":")
				&& isIdentifierToken(tokens.at(nameIndex - 3)))
				routine.scope = tokens.at(nameIndex - 3).text;
			int parenClose = close;
			int parenDepth = 0;
			for (int p = close; p < tokens.size(); ++p) {
				if (tokens.at(p).text == QLatin1String("("))
					++parenDepth;
				else if (tokens.at(p).text == QLatin1String(")") && --parenDepth == 0) {
					parenClose = p;
					break;
				}
			}
			const int headerEnd = tokens.at(parenClose).offset + tokens.at(parenClose).text.size();
			routine.signature = normalizedDeclaration(
				clean.mid(tokens.at(i).offset, headerEnd - tokens.at(i).offset));
			routine.returnType = routineReturnType(routine.kind, routine.name,
				routine.signature);
			document.externalRoutines.append(routine);
			routineDepth = 1;
		}
	}

	collectFileLevelSuppressions(clean, &document);
	return document;
}

namespace {

/// 连接表达式里不是线网的关键字/类型名/系统函数前缀（词法级，够用即可）。
const QSet<QString> &expressionKeywords() {
	static const QSet<QString> words{
		QStringLiteral("and"), QStringLiteral("nand"), QStringLiteral("or"),
		QStringLiteral("nor"), QStringLiteral("xor"), QStringLiteral("xnor"),
		QStringLiteral("buf"), QStringLiteral("not"), QStringLiteral("posedge"),
		QStringLiteral("negedge"), QStringLiteral("edge"), QStringLiteral("unsigned"),
		QStringLiteral("signed"), QStringLiteral("input"), QStringLiteral("output"),
		QStringLiteral("inout"), QStringLiteral("begin"), QStringLiteral("end"),
		QStringLiteral("case"), QStringLiteral("casex"), QStringLiteral("casez"),
		QStringLiteral("default"), QStringLiteral("else"), QStringLiteral("if"),
		QStringLiteral("randcase"), QStringLiteral("inside"), QStringLiteral("dist"),
		QStringLiteral("with"), QStringLiteral("within"), QStringLiteral("new"),
		QStringLiteral("null"), QStringLiteral("void"), QStringLiteral("string"),
		QStringLiteral("integer"), QStringLiteral("int"), QStringLiteral("bit"),
		QStringLiteral("logic"), QStringLiteral("reg"), QStringLiteral("wire"),
		QStringLiteral("real"), QStringLiteral("realtime"), QStringLiteral("time"),
		QStringLiteral("byte"), QStringLiteral("shortint"), QStringLiteral("genvar"),
		QStringLiteral("localparam"), QStringLiteral("parameter"), QStringLiteral("this"),
		QStringLiteral("super"), QStringLiteral("unique"), QStringLiteral("priority"),
		QStringLiteral("always"), QStringLiteral("always_ff"), QStringLiteral("always_comb"),
		QStringLiteral("always_latch"), QStringLiteral("initial"), QStringLiteral("final"),
		QStringLiteral("function"), QStringLiteral("task"), QStringLiteral("endfunction"),
		QStringLiteral("endtask"), QStringLiteral("return"), QStringLiteral("for"),
		QStringLiteral("foreach"), QStringLiteral("while"), QStringLiteral("do"),
		QStringLiteral("repeat"), QStringLiteral("forever"), QStringLiteral("wait")};
	return words;
}

/// 名字是否属于「本单元里已经有出处」的一类。
QSet<QString> declaredNamesInUnit(const HdlUnit &unit) {
	QSet<QString> declared;
	for (const HdlPort &port : unit.ports)
		declared.insert(port.name);
	for (const HdlNamed &param : unit.params)
		declared.insert(param.name);
	for (const HdlNamed &declaration : unit.declarations)
		declared.insert(declaration.name);
	for (const HdlRoutine &routine : unit.routines)
		declared.insert(routine.name);
	for (const HdlInstance &instance : unit.instances) {
		// 实例名是层次引用的根；模块名出现在表达式里说明是别的东西，一并抑制。
		declared.insert(instance.instanceName);
		declared.insert(instance.moduleName);
	}
	if (!unit.name.isEmpty())
		declared.insert(unit.name);
	return declared;
}

} // namespace

QVector<HdlImplicitNet> findImplicitNets(const HdlUnit &unit, const HdlDocument &document) {
	QVector<HdlImplicitNet> found;
	// `default_nettype none 下未声明标识符是错误而不是隐式线网；package/class 没有端口连接语义。
	if (document.defaultNetTypeNone || !unit.hasBody())
		return found;
	static const QRegularExpression identifierRe(QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
	const QSet<QString> declared = declaredNamesInUnit(unit);
	for (const HdlInstance &instance : unit.instances) {
		for (const HdlConnection &connection : instance.connections) {
			// .* 与 .*base 要按子模块端口展开才知道名字，这里不猜；位置连接同样要判。
			if (connection.wildcard || connection.expression.isEmpty())
				continue;
			const QString &expression = connection.expression;
			// 最后一个非空白字符的下标（用于回看 "::"）；没有非空白则返回 -1。
			auto lastNonSpaceBefore = [&expression](int pos) {
				for (int p = pos - 1; p >= 0; --p)
					if (!expression.at(p).isSpace())
						return p;
				return -1;
			};
			QRegularExpressionMatchIterator it = identifierRe.globalMatch(expression);
			while (it.hasNext()) {
				const QRegularExpressionMatch match = it.next();
				const int start = match.capturedStart();
				const QString name = match.captured(0);
				const QChar before = start > 0 ? expression.at(start - 1) : QChar();
				// 字面量的一部分（1'b0 / 8'hFF / 3'bx）、层次引用的成员（u_cdef.q）
				// 都不是本层名字；**反引号后面是宏名**（`ORG_XXX_W-1:0 这类位宽宏），
				// 它按文本被匹配成标识符，但既不是线网、也不需要在本文件里找定义。
				if (before == QLatin1Char('\'') || before == QLatin1Char('`')
					|| before == QLatin1Char('.') || before.isDigit())
					continue;
				if (name.startsWith(QLatin1Char('$')))
					continue; // 系统函数/系统变量
				const int tail = lastNonSpaceBefore(start);
				if (tail >= 1 && expression.at(tail) == QLatin1Char(':')
					&& expression.at(tail - 1) == QLatin1Char(':'))
					continue; // pkg::NAME：:: 右侧是包/类里的东西，不是本层线网
				int next = start + name.length();
				while (next < expression.size() && expression.at(next).isSpace())
					++next;
				if (next + 1 < expression.size() && expression.at(next) == QLatin1Char(':')
					&& expression.at(next + 1) == QLatin1Char(':'))
					continue; // 作用域限定符本身
				if (expressionKeywords().contains(name)
					|| declared.contains(name)
					|| document.macroNames.contains(name)
					|| document.loopNames.contains(name))
					continue;
				HdlImplicitNet net;
				net.name = name;
				net.line = connection.line;
				net.length = name.length();
				net.instanceLine = instance.line;
				// 列是 UTF-8 字节列：标识符本身是 ASCII，但前缀里可能有全角空格等，按字节累加。
				net.column = connection.column
					+ expression.left(start).toUtf8().length();
				net.port = connection.port;
				net.instance = instance.instanceName;
				net.offset = start;
				found.append(net);
			}
		}
	}
	return found;
}

QString generateInstance(const HdlUnit &unit, const QString &instanceName) {
	QString out;
	const QString name = instanceName.isEmpty() ? QStringLiteral("u_") + unit.name : instanceName;
	// 只有 parameter 可以被例化覆盖；localparam 是模块内部常量，放进覆盖列表是错的
	QVector<HdlNamed> overridable;
	for (const HdlNamed &param : unit.params) {
		if (param.kind != QLatin1String("localparam"))
			overridable.append(param);
	}
	if (!overridable.isEmpty()) {
		out += QStringLiteral("%1 #(\n").arg(unit.name);
		for (int i = 0; i < overridable.size(); ++i) {
			const bool last = (i == overridable.size() - 1);
			out += QStringLiteral("    .%1 (%1)%2\n")
				.arg(overridable.at(i).name, last ? QString() : QStringLiteral(","));
		}
		out += QStringLiteral(") %1 (\n").arg(name);
	} else {
		out += QStringLiteral("%1 %2 (\n").arg(unit.name, name);
	}
	for (int i = 0; i < unit.ports.size(); ++i) {
		const bool last = (i == unit.ports.size() - 1);
		out += QStringLiteral("    .%1 (%1)%2\n")
			.arg(unit.ports.at(i).name, last ? QString() : QStringLiteral(","));
	}
	out += QStringLiteral(");\n");
	return out;
}

const HdlUnit *unitAtLine(const HdlDocument &document, int line) {
	const HdlUnit *best = nullptr;
	int bestSpan = std::numeric_limits<int>::max();
	for (const HdlUnit &unit : document.units) {
		if (line < unit.line)
			continue;
		if (unit.endLine >= 0 && line > unit.endLine)
			continue;
		const int span = unit.endLine < 0 ? std::numeric_limits<int>::max() - unit.line
			: unit.endLine - unit.line;
		if (!best || span < bestSpan) {
			best = &unit;
			bestSpan = span;
		}
	}
	return best;
}

} // namespace svedit::hdl
