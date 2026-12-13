#include "format/VerilogFormatter.h"

#include <QPair>
#include <QRegularExpression>
#include <QSet>
#include <QStringList>
#include <QVector>

#include <algorithm>

namespace svedit::format {
namespace {

bool isWordChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

/// 去掉注释与字符串，保留关键字、括号和分号；块注释状态跨行维护。
/// delimiters 非空时按出现顺序记录代码部分括号与下标的字符下标（用于续行对齐）。
QStringList tokenizeCode(const QString &line, bool *inBlockComment,
	QVector<QPair<int, QChar>> *delimiters = nullptr) {
	QStringList tokens;
	QString word;
	bool inString = false;
	bool escaped = false;
	auto flush = [&] {
		if (!word.isEmpty()) {
			tokens << word;
			word.clear();
		}
	};
	for (int i = 0; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		if (*inBlockComment) {
			if (ch == QLatin1Char('*') && i + 1 < line.size()
				&& line.at(i + 1) == QLatin1Char('/')) {
				*inBlockComment = false;
				++i;
			}
			continue;
		}
		if (inString) {
			if (escaped)
				escaped = false;
			else if (ch == QLatin1Char('\\'))
				escaped = true;
			else if (ch == QLatin1Char('"'))
				inString = false;
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('/'))
			break;
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('*')) {
			flush();
			*inBlockComment = true;
			++i;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			flush();
			inString = true;
			continue;
		}
		if (isWordChar(ch)) {
			word += ch;
			continue;
		}
		flush();
		if (ch == QLatin1Char('(') || ch == QLatin1Char(')')
			|| ch == QLatin1Char('{') || ch == QLatin1Char('}')
			|| ch == QLatin1Char('[') || ch == QLatin1Char(']')
			|| ch == QLatin1Char(';')) {
			tokens << QString(ch);
			if (delimiters && ch != QLatin1Char(';'))
				delimiters->append({i, ch});
		}
	}
	flush();
	return tokens;
}

const QSet<QString> &headerKeywords() {
	static const QSet<QString> words{
		QStringLiteral("module"), QStringLiteral("macromodule"), QStringLiteral("interface"),
		QStringLiteral("program"), QStringLiteral("package"), QStringLiteral("class"),
		QStringLiteral("function"), QStringLiteral("task"), QStringLiteral("covergroup"),
		QStringLiteral("property"), QStringLiteral("sequence"), QStringLiteral("clocking"),
		QStringLiteral("checker")
	};
	return words;
}

const QSet<QString> &blockOpeners() {
	static const QSet<QString> words{
		QStringLiteral("begin"), QStringLiteral("fork"), QStringLiteral("generate"),
		QStringLiteral("case"), QStringLiteral("casex"), QStringLiteral("casez"),
		QStringLiteral("randcase")
	};
	return words;
}

const QSet<QString> &structuralClosers() {
	static const QSet<QString> words{
		QStringLiteral("end"), QStringLiteral("join"), QStringLiteral("join_any"),
		QStringLiteral("join_none"), QStringLiteral("endgenerate"), QStringLiteral("endcase"),
		QStringLiteral("endmodule"), QStringLiteral("endinterface"), QStringLiteral("endprogram"),
		QStringLiteral("endpackage"), QStringLiteral("endclass"), QStringLiteral("endfunction"),
		QStringLiteral("endtask"), QStringLiteral("endgroup"), QStringLiteral("endproperty"),
		QStringLiteral("endsequence"), QStringLiteral("endclocking"), QStringLiteral("endchecker")
	};
	return words;
}

const QSet<QString> &skippedHeaderPrefixes() {
	static const QSet<QString> words{
		QStringLiteral("typedef"), QStringLiteral("extern"), QStringLiteral("import"),
		QStringLiteral("export"), QStringLiteral("pure")
	};
	return words;
}

const QSet<QString> &headerModifiers() {
	static const QSet<QString> words{
		QStringLiteral("virtual"), QStringLiteral("static"), QStringLiteral("automatic"),
		QStringLiteral("local"), QStringLiteral("protected")
	};
	return words;
}

bool isCloserToken(const QString &token) {
	return structuralClosers().contains(token.toLower());
}

bool hasTopLevelSemicolon(const QStringList &tokens, int startingDepth) {
	int depth = startingDepth;
	for (const QString &token : tokens) {
		if (token == QLatin1String("(") || token == QLatin1String("{"))
			++depth;
		else if (token == QLatin1String(")") || token == QLatin1String("}"))
			depth = std::max(0, depth - 1);
		else if (token == QLatin1String(";") && depth == 0)
			return true;
	}
	return false;
}

int delimiterDelta(const QStringList &tokens) {
	int delta = 0;
	for (const QString &token : tokens) {
		if (token == QLatin1String("(") || token == QLatin1String("{"))
			++delta;
		else if (token == QLatin1String(")") || token == QLatin1String("}"))
			--delta;
	}
	return delta;
}

int leadingDelimiterClosers(const QStringList &tokens) {
	int count = 0;
	for (const QString &token : tokens) {
		if (token == QLatin1String(")") || token == QLatin1String("}"))
			++count;
		else
			break;
	}
	return count;
}

int leadingStructuralClosers(const QStringList &tokens) {
	int count = 0;
	for (const QString &token : tokens) {
		if (token == QLatin1String(":") || token == QLatin1String(";"))
			break;
		if (isCloserToken(token))
			++count;
		else
			break;
	}
	return count;
}

QString indentText(int level, int indentWidth, bool useTabs) {
	if (level <= 0)
		return QString();
	if (useTabs)
		return QString(level, QLatin1Char('\t'));
	return QString(level * std::max(1, indentWidth), QLatin1Char(' '));
}

/// 提取行首宏名（不含反引号）；普通预处理指令或非宏行返回空。
QString directiveMacroName(const QString &trimmed) {
	if (!trimmed.startsWith(QLatin1Char('`')))
		return QString();
	int end = 1;
	while (end < trimmed.size()
		&& (trimmed.at(end).isLetterOrNumber() || trimmed.at(end) == QLatin1Char('_')))
		++end;
	return end > 1 ? trimmed.mid(1, end - 1).toLower() : QString();
}

/// 文件级编译开关/属性：始终顶格（IEEE 1800 中作用于整个编译单元的一类）。
bool isFileLevelDirective(const QString &macro) {
	static const QSet<QString> words{
		QStringLiteral("begin_keywords"), QStringLiteral("celldefine"),
		QStringLiteral("default_nettype"), QStringLiteral("end_keywords"),
		QStringLiteral("endcelldefine"), QStringLiteral("line"),
		QStringLiteral("nounconnected_drive"), QStringLiteral("pragma"),
		QStringLiteral("resetall"), QStringLiteral("timescale"),
		QStringLiteral("unconnected_drive")
	};
	return words.contains(macro);
}

/// 条件编译、宏定义与 include：跟随当前结构层级缩进，而非顶格。
bool isStructureDirective(const QString &macro) {
	static const QSet<QString> words{
		QStringLiteral("define"), QStringLiteral("else"), QStringLiteral("elsif"),
		QStringLiteral("endif"), QStringLiteral("ifdef"), QStringLiteral("ifndef"),
		QStringLiteral("include"), QStringLiteral("undef"), QStringLiteral("undefineall")
	};
	return words.contains(macro);
}

bool isUvmRegistrationBegin(const QString &macro) {
	return macro == QLatin1String("uvm_object_utils_begin")
		|| macro == QLatin1String("uvm_component_utils_begin")
		|| macro == QLatin1String("uvm_object_param_utils_begin")
		|| macro == QLatin1String("uvm_component_param_utils_begin");
}

bool isUvmRegistrationEnd(const QString &macro) {
	return macro == QLatin1String("uvm_object_utils_end")
		|| macro == QLatin1String("uvm_component_utils_end")
		|| macro == QLatin1String("uvm_object_param_utils_end")
		|| macro == QLatin1String("uvm_component_param_utils_end");
}

bool isUvmFieldMacro(const QString &macro) {
	return macro.startsWith(QLatin1String("uvm_field_"));
}

/// 控制语句头（不含 begin 的单语句体）：if/else/for/while/repeat/foreach/forever、
/// always* / initial / final。只认行首的完整头部，供“下一行是语句体”的缩进使用。
struct ControlHeader {
	bool isElse = false;
	bool isIf = false;
	bool headerOnly = false; ///< 头部之后本行没有 begin/语句，体在下一行
};

int matchingParenToken(const QStringList &tokens, int open) {
	if (open < 0 || open >= tokens.size() || tokens.at(open) != QLatin1String("("))
		return -1;
	int depth = 0;
	for (int i = open; i < tokens.size(); ++i) {
		if (tokens.at(i) == QLatin1String("("))
			++depth;
		else if (tokens.at(i) == QLatin1String(")") && --depth == 0)
			return i;
	}
	return -1;
}

int firstHeaderToken(const QStringList &tokens) {
	int index = 0;
	while (index < tokens.size()) {
		const QString word = tokens.at(index).toLower();
		if (word != QLatin1String("unique") && word != QLatin1String("unique0")
			&& word != QLatin1String("priority"))
			break;
		++index;
	}
	return index;
}

ControlHeader parseControlHeader(const QStringList &tokens) {
	ControlHeader result;
	const int start = firstHeaderToken(tokens);
	if (start >= tokens.size())
		return result;
	const QString word = tokens.at(start).toLower();
	const auto endsWithCloseParen = [&](int open) {
		const int close = matchingParenToken(tokens, open);
		return close >= 0 && close == tokens.size() - 1;
	};
	if (word == QLatin1String("else")) {
		result.isElse = true;
		if (start + 1 >= tokens.size()) {
			result.headerOnly = true;
			return result;
		}
		if (tokens.at(start + 1).toLower() == QLatin1String("if")) {
			result.isIf = true;
			const int open = tokens.indexOf(QLatin1String("("), start + 2);
			result.headerOnly = endsWithCloseParen(open);
			return result;
		}
		return result;
	}
	if (word == QLatin1String("if") || word == QLatin1String("for")
		|| word == QLatin1String("foreach") || word == QLatin1String("while")
		|| word == QLatin1String("repeat")) {
		result.isIf = word == QLatin1String("if");
		const int open = tokens.indexOf(QLatin1String("("), start + 1);
		result.headerOnly = endsWithCloseParen(open);
		return result;
	}
	if (word == QLatin1String("forever") || word == QLatin1String("initial")
		|| word == QLatin1String("final")) {
		result.headerOnly = start + 1 == tokens.size();
		return result;
	}
	if (word == QLatin1String("always") || word == QLatin1String("always_ff")
		|| word == QLatin1String("always_comb") || word == QLatin1String("always_latch")) {
		// always 后可能跟 @(...)、@* 或延时控制；本行没有 begin/语句才算体在下一行。
		result.headerOnly = start + 1 == tokens.size()
			|| (tokens.last() == QLatin1String(")") && tokens.count() > 1);
		return result;
	}
	return result;
}

bool hasBlockOpenerToken(const QStringList &tokens) {
	for (int i = 0; i < tokens.size(); ++i) {
		const QString token = tokens.at(i).toLower();
		if (!blockOpeners().contains(token))
			continue;
		// disable fork; / wait fork; 不是块开始。
		if (token == QLatin1String("fork") && i > 0
			&& (tokens.at(i - 1).compare(QLatin1String("disable"), Qt::CaseInsensitive) == 0
				|| tokens.at(i - 1).compare(QLatin1String("wait"),
					Qt::CaseInsensitive) == 0))
			continue;
		return true;
	}
	return false;
}

/// 对齐用的视觉列：制表符前进到下一个制表位；其余字符各占 1 列。
int visualColumn(const QString &line, int charIndex, int tabWidth) {
	int column = 0;
	for (int i = 0; i < charIndex && i < line.size(); ++i)
		column = line.at(i) == QLatin1Char('\t')
			? (column / tabWidth + 1) * tabWidth : column + 1;
	return column;
}

/// 对齐到第 column 列（0 基）：空格模式铺空格；Tab 模式先按层级铺 Tab 再用空格补齐。
QString alignmentPrefix(int column, int level, int indentWidth, bool useTabs) {
	if (column <= 0)
		return QString();
	if (!useTabs)
		return QString(column, QLatin1Char(' '));
	const QString base = indentText(level, indentWidth, useTabs);
	const int width = visualColumn(base, base.size(), indentWidth);
	if (width <= column)
		return base + QString(column - width, QLatin1Char(' '));
	return QString(column, QLatin1Char(' '));
}

/// 模块例化起始行：`类型 实例 (`、`类型 #(...) 实例 (`、`类型 #(`。
/// 关键字开头的声明/控制语句不算。
bool looksLikeInstanceStart(const QStringList &tokens, const QString &trimmed) {
	if (trimmed.isEmpty())
		return false;
	QString head;
	for (const QChar ch : trimmed) {
		if (!(ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$')))
			break;
		head += ch;
	}
	head = head.toLower();
	static const QSet<QString> nonInstanceHeads{
		QStringLiteral("always"), QStringLiteral("always_comb"), QStringLiteral("always_ff"),
		QStringLiteral("always_latch"), QStringLiteral("assign"), QStringLiteral("case"),
		QStringLiteral("casex"), QStringLiteral("casez"), QStringLiteral("class"),
		QStringLiteral("constraint"), QStringLiteral("covergroup"), QStringLiteral("else"),
		QStringLiteral("for"), QStringLiteral("foreach"), QStringLiteral("function"),
		QStringLiteral("generate"), QStringLiteral("if"), QStringLiteral("initial"),
		QStringLiteral("inout"), QStringLiteral("input"), QStringLiteral("interface"),
		QStringLiteral("localparam"), QStringLiteral("logic"), QStringLiteral("module"),
		QStringLiteral("output"), QStringLiteral("package"), QStringLiteral("parameter"),
		QStringLiteral("program"), QStringLiteral("property"), QStringLiteral("repeat"),
		QStringLiteral("return"), QStringLiteral("sequence"), QStringLiteral("task"),
		QStringLiteral("typedef"), QStringLiteral("virtual"), QStringLiteral("while"),
		QStringLiteral("wire"), QStringLiteral("reg")
	};
	if (nonInstanceHeads.contains(head) || headerKeywords().contains(head))
		return false;
	const auto ident = [](const QString &token) {
		return !token.isEmpty() && (token.at(0).isLetter() || token.at(0) == QLatin1Char('_')
			|| token.at(0) == QLatin1Char('$'));
	};
	if (tokens.size() >= 3 && ident(tokens.at(0))) {
		if (tokens.at(1) == QLatin1String("#"))
			return true;
		if (ident(tokens.at(1)) && tokens.at(2) == QLatin1String("(")) {
			// tokenizer 会丢掉 `=` 等运算符：`r=$sscanf(` 的 tokens 也是 `r $sscanf (`。
			// 实例化要求「类型 实例 (」之间只有空白，有运算符就不是实例起始行。
			const int open = trimmed.indexOf(QLatin1Char('('));
			const QStringList words = (open > 0 ? trimmed.left(open) : trimmed)
				.split(QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
			if (words.size() == 2)
				return true;
		}
	}
	// tokenizer 丢掉 '#'：`类型 #(` 用原文判断（函数调用没有紧邻括号的 #）。
	int open = trimmed.indexOf(QLatin1Char('('));
	if (open <= 0)
		return false;
	int before = open - 1;
	while (before >= 0 && trimmed.at(before).isSpace())
		--before;
	if (before < 1 || trimmed.at(before) != QLatin1Char('#'))
		return false;
	int type = before - 1;
	while (type >= 0 && trimmed.at(type).isSpace())
		--type;
	return type >= 0 && (trimmed.at(type).isLetterOrNumber()
		|| trimmed.at(type) == QLatin1Char('_') || trimmed.at(type) == QLatin1Char('$'));
}

bool isIdentifierToken(const QString &token) {
	return !token.isEmpty() && (token.at(0).isLetter() || token.at(0) == QLatin1Char('_')
		|| token.at(0) == QLatin1Char('$'));
}

/// `{` 是表达式列表（拼接、复制、赋值模式、内联数组）而不是语句块。
/// 块：constraint / coverpoint / cross / struct / with 之后，或前一个字符是 `)`。
/// 行首的 `{` 由调用方按外层对齐帧判断（列表续行）。
bool braceOpensList(const QString &line, int braceIndex, const QString &head) {
	static const QSet<QString> blockWords{
		QStringLiteral("with"), QStringLiteral("struct"), QStringLiteral("union"),
		QStringLiteral("packed"), QStringLiteral("else"), QStringLiteral("constraint"),
		QStringLiteral("coverpoint"), QStringLiteral("cross")
	};
	static const QSet<QString> blockHeads{
		QStringLiteral("constraint"), QStringLiteral("coverpoint"), QStringLiteral("cross"),
		QStringLiteral("typedef"), QStringLiteral("struct"), QStringLiteral("union"),
		QStringLiteral("class"), QStringLiteral("interface"), QStringLiteral("package"),
		QStringLiteral("program"), QStringLiteral("covergroup"), QStringLiteral("property"),
		QStringLiteral("sequence")
	};
	if (blockHeads.contains(head))
		return false;
	int p = braceIndex - 1;
	while (p >= 0 && line.at(p).isSpace())
		--p;
	if (p < 0)
		return true; // 行首：调用方只在已有对齐帧时采用
	if (line.at(p) == QLatin1Char(')'))
		return false;
	const int wordEnd = p + 1;
	while (p >= 0 && isWordChar(line.at(p)))
		--p;
	if (wordEnd > p + 1) {
		const QString word = line.mid(p + 1, wordEnd - p - 1).toLower();
		if (blockWords.contains(word))
			return false;
	}
	return true;
}

/// 例化起始行是否已经打开端口表：`类型 实例 (`，或 `类型 #(...) 实例 (`。
/// `类型 #(` 且参数块跨行时返回 false——实例名与端口表在后面的行。
bool instancePortListOpenedOnLine(const QString &trimmed) {
	const int open = trimmed.indexOf(QLatin1Char('('));
	if (open < 0)
		return false;
	int before = open - 1;
	while (before >= 0 && trimmed.at(before).isSpace())
		--before;
	if (before < 0 || trimmed.at(before) != QLatin1Char('#'))
		return true;
	int depth = 0;
	for (int i = open; i < trimmed.size(); ++i) {
		const QChar ch = trimmed.at(i);
		if (ch == QLatin1Char('('))
			++depth;
		else if (ch == QLatin1Char(')') && --depth == 0)
			return trimmed.indexOf(QLatin1Char('('), i + 1) >= 0;
	}
	return false;
}

/// 实例连接表里的一行 `.port (value),`：只处理单行完整连接。
struct InstancePortRow {
	int lineIndex = 0;
	int leadingChars = 0;
	QString name;   ///< 含前导点，如 `.clk`
	QString value;  ///< 括号内内容（已去首尾空白，Tab 由调用方展开）
	QString suffix; ///< 配对右括号之后到行尾注释之前的部分：`,`、`);`
	QString comment; ///< 行尾 `//…`；没有则为空
	int openChar = 0;
	int closeChar = 0;
	int commentChar = -1;
};

bool parseInstancePortRow(const QString &line, InstancePortRow *row) {
	int index = 0;
	while (index < line.size() && line.at(index).isSpace())
		++index;
	if (index >= line.size() || line.at(index) != QLatin1Char('.'))
		return false;
	const auto wordChar = [](QChar ch) {
		return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
	};
	int end = index + 1;
	if (end >= line.size() || !wordChar(line.at(end)))
		return false; // `.*` 没有括号，不参与列对齐
	while (end < line.size() && wordChar(line.at(end)))
		++end;
	int open = end;
	while (open < line.size() && line.at(open).isSpace())
		++open;
	if (open >= line.size() || line.at(open) != QLatin1Char('('))
		return false;
	int depth = 0;
	int close = -1;
	bool inString = false;
	for (int i = open; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		if (inString) {
			if (ch == QLatin1Char('"'))
				inString = false;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			inString = true;
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < line.size() && line.at(i + 1) == QLatin1Char('*')) {
			// 值里的块注释可能含括号（如 `{/*TL*/ a, b}`），跳过而不是当成结构括号。
			const int endComment = line.indexOf(QStringLiteral("*/"), i + 2);
			if (endComment < 0)
				return false;
			i = endComment + 1;
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < line.size() && line.at(i + 1) == QLatin1Char('/'))
			return false; // 值里出现注释就不动这一行
		if (ch == QLatin1Char('('))
			++depth;
		else if (ch == QLatin1Char(')') && --depth == 0) {
			close = i;
			break;
		}
	}
	if (close < 0)
		return false; // 值跨行，交给行首缩进逻辑
	row->leadingChars = index;
	row->name = line.mid(index, end - index);
	row->value = line.mid(open + 1, close - open - 1).trimmed();
	const QString suffix = line.mid(close + 1);
	const int commentPos = suffix.indexOf(QStringLiteral("//"));
	row->suffix = (commentPos < 0 ? suffix : suffix.left(commentPos)).trimmed();
	row->comment = commentPos < 0 ? QString() : suffix.mid(commentPos).trimmed();
	row->commentChar = commentPos < 0 ? -1 : close + 1 + commentPos;
	row->openChar = open;
	row->closeChar = close;
	return true;
}

/// 把同一实例（同一组括号）内的端口连接行排成两列：`(` 一列、`)` 一列。
/// 已经是统一列的块原样保留（emacs verilog-mode 生成的对齐不再被改写）。
void alignInstancePortColumns(QStringList &lines, int indentWidth) {
	QVector<InstancePortRow> rows;
	bool inBlockComment = false;
	int depth = 0;
	bool inInstance = false;
	// `类型 #(...)` 的参数块先闭合，实例名与端口表在后面的行：参数块收尾时不能退出实例。
	bool inInstancePortList = true;
	const auto repair = [&lines, &rows, indentWidth] {
		if (rows.size() < 2) {
			rows.clear();
			return;
		}
		const QString &first = lines.at(rows.first().lineIndex);
		const int baseIndent = visualColumn(first, rows.first().leadingChars, indentWidth);
		const int openColumn = visualColumn(first, rows.first().openChar, indentWidth);
		const int closeColumn = visualColumn(first, rows.first().closeChar, indentWidth);
		bool parenUniform = true;
		for (const InstancePortRow &row : rows) {
			const QString &line = lines.at(row.lineIndex);
			if (visualColumn(line, row.openChar, indentWidth) != openColumn
				|| visualColumn(line, row.closeChar, indentWidth) != closeColumn) {
				parenUniform = false;
				break;
			}
		}
		int existingCommentColumn = -1;
		bool commentUniform = true;
		for (const InstancePortRow &row : rows) {
			if (row.commentChar < 0)
				continue;
			const int column = visualColumn(lines.at(row.lineIndex), row.commentChar, indentWidth);
			if (existingCommentColumn < 0)
				existingCommentColumn = column;
			else if (column != existingCommentColumn)
				commentUniform = false;
		}
		if (parenUniform && commentUniform) {
			rows.clear();
			return;
		}
		if (parenUniform) {
			// 括号列已经是统一列（如 emacs verilog-mode）：只把行尾注释补到同一列。
			QVector<QString> codes;
			QVector<int> widths;
			int targetComment = 0;
			for (const InstancePortRow &row : rows) {
				QString code = row.commentChar < 0
					? lines.at(row.lineIndex) : lines.at(row.lineIndex).left(row.commentChar);
				while (!code.isEmpty() && code.back().isSpace())
					code.chop(1);
				const int width = visualColumn(code, code.size(), indentWidth);
				codes << code;
				widths << width;
				targetComment = std::max(targetComment, width);
			}
			++targetComment;
			for (int i = 0; i < rows.size(); ++i) {
				if (rows.at(i).comment.isEmpty())
					continue;
				lines[rows.at(i).lineIndex] = codes.at(i)
					+ QString(static_cast<int>(targetComment - widths.at(i)), QLatin1Char(' '))
					+ rows.at(i).comment;
			}
			rows.clear();
			return;
		}
		int maxName = 0;
		for (const InstancePortRow &row : rows)
			maxName = std::max(maxName, static_cast<int>(row.name.size()));
		const int targetOpen = baseIndent + maxName + 1;
		QVector<QString> values;
		values.reserve(rows.size());
		int maxValue = 0;
		for (const InstancePortRow &row : rows) {
			QString expanded;
			int column = targetOpen + 1;
			for (const QChar ch : row.value) {
				if (ch == QLatin1Char('\t')) {
					const int spaces = indentWidth - (column % indentWidth);
					expanded += QString(spaces, QLatin1Char(' '));
					column += spaces;
				} else {
					expanded += ch;
					++column;
				}
			}
			values << expanded;
			maxValue = std::max(maxValue, static_cast<int>(expanded.size()));
		}
		const int targetClose = targetOpen + 1 + maxValue;
		int targetComment = 0;
		for (int i = 0; i < rows.size(); ++i)
			targetComment = std::max(targetComment, targetClose + 1
				+ static_cast<int>(rows.at(i).suffix.size()));
		++targetComment;
		for (int i = 0; i < rows.size(); ++i) {
			const InstancePortRow &row = rows.at(i);
			QString &line = lines[row.lineIndex];
			QString code = line.left(row.leadingChars) + row.name
				+ QString(static_cast<int>(targetOpen - baseIndent - row.name.size()),
					QLatin1Char(' '))
				+ QLatin1Char('(') + values.at(i)
				+ QString(static_cast<int>(targetClose - targetOpen - 1
						- values.at(i).size()), QLatin1Char(' '))
				+ QLatin1Char(')') + row.suffix;
			if (!row.comment.isEmpty())
				code += QString(static_cast<int>(targetComment - targetClose - 1
						- static_cast<int>(row.suffix.size())), QLatin1Char(' '))
					+ row.comment;
			line = code;
		}
		rows.clear();
	};
	for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
		const QString &line = lines.at(lineIndex);
		const bool startedInBlockComment = inBlockComment;
		QVector<QPair<int, QChar>> delimiters;
		const QStringList tokens = tokenizeCode(line, &inBlockComment, &delimiters);
		const bool startedInstance = depth == 0
			&& looksLikeInstanceStart(tokens, line.trimmed());
		if (startedInstance) {
			inInstance = true;
			inInstancePortList = instancePortListOpenedOnLine(line.trimmed());
		} else if (inInstance && !inInstancePortList && depth == 0
			&& ((tokens.size() >= 2 && isIdentifierToken(tokens.at(0))
					&& tokens.at(1) == QLatin1String("("))
				|| (tokens.size() > 1 && tokens.first() == QLatin1String(")")
					&& tokens.contains(QLatin1String("("))))) {
			// 参数块之后的实例名行：`i_div_cal_stepx (` 或 `) u (`
			// （后者是参数收尾行直接带端口表），端口表从这里开始。
			inInstancePortList = true;
		}
		// 组结束：行首右括号（例如 `) u (` 或 `);`）先结算上一组连接行。
		if (inInstance && !tokens.isEmpty() && tokens.first() == QLatin1String(")"))
			repair();
		if (inInstance && !startedInBlockComment) {
			InstancePortRow row;
			if (parseInstancePortRow(line, &row)) {
				row.lineIndex = lineIndex;
				rows.append(row);
			}
		}
		for (const QPair<int, QChar> &delimiter : delimiters) {
			const QChar ch = delimiter.second;
			if (ch == QLatin1Char(')') || ch == QLatin1Char('}')
				|| ch == QLatin1Char(']'))
				depth = std::max(0, depth - 1);
			else
				++depth;
		}
		if (inInstance && depth == 0) {
			repair();
			// 只闭合了参数块（收尾 `)` 或参数块与类型同行）：继续等实例名行；
			// 其余情况实例结束。
			const bool awaitingName = !inInstancePortList
				&& (startedInstance || (!tokens.isEmpty()
					&& tokens.first() == QLatin1String(")")));
			if (!awaitingName) {
				inInstance = false;
				inInstancePortList = true;
			}
		}
	}
	repair();
}

/// 连续声明行：网络/变量声明（`wire [位宽] 名字;`）或端口声明（`input/output/inout … ,`）。
/// 按空行、独立注释行、非声明行、缩进或类别变化分组。
struct SignalDeclRow {
	int lineIndex = 0;
	int indentChars = 0;
	int nameChar = 0;
	int commentChar = -1;
	bool port = false;
	QString indent;
	QString head;       ///< 方向/类型关键字 + 可选 signed/unsigned + 可选位宽（内部空白已归一）
	QString declarator; ///< 名字（终止符之前）
	QString suffix;     ///< `;`、`,`、`)`、`);`；端口行没有终止符时为空
	QString comment;    ///< `//…`；没有则为空
};

bool parseDeclarationLine(const QString &line, SignalDeclRow *row) {
	static const QSet<QString> portDirs{
		QStringLiteral("inout"), QStringLiteral("input"), QStringLiteral("output")
	};
	static const QSet<QString> declTypes{
		QStringLiteral("logic"), QStringLiteral("reg"), QStringLiteral("supply0"),
		QStringLiteral("supply1"), QStringLiteral("tri"), QStringLiteral("tri0"),
		QStringLiteral("tri1"), QStringLiteral("triand"), QStringLiteral("trior"),
		QStringLiteral("trireg"), QStringLiteral("uwire"), QStringLiteral("wand"),
		QStringLiteral("wire"), QStringLiteral("wor"),
		// SystemVerilog 变量类型（class 成员与模块内声明同样按列对齐）。
		QStringLiteral("bit"), QStringLiteral("byte"), QStringLiteral("shortint"),
		QStringLiteral("int"), QStringLiteral("longint"), QStringLiteral("integer"),
		QStringLiteral("time"), QStringLiteral("real"), QStringLiteral("realtime"),
		QStringLiteral("shortreal"), QStringLiteral("string"), QStringLiteral("chandle"),
		QStringLiteral("event"), QStringLiteral("genvar")
	};
	// class 成员的可见性/随机化/生命周期限定词，写在类型之前，作为表头的一部分。
	static const QSet<QString> declQualifiers{
		QStringLiteral("rand"), QStringLiteral("randc"), QStringLiteral("local"),
		QStringLiteral("protected"), QStringLiteral("static"), QStringLiteral("const"),
		QStringLiteral("var")
	};
	static const QSet<QString> typeWords{
		QStringLiteral("logic"), QStringLiteral("reg"), QStringLiteral("signed"),
		QStringLiteral("supply0"), QStringLiteral("supply1"), QStringLiteral("tri"),
		QStringLiteral("tri0"), QStringLiteral("tri1"), QStringLiteral("triand"),
		QStringLiteral("trior"), QStringLiteral("trireg"), QStringLiteral("unsigned"),
		QStringLiteral("uwire"), QStringLiteral("wand"), QStringLiteral("wire"),
		QStringLiteral("wor"), QStringLiteral("bit"), QStringLiteral("byte"),
		QStringLiteral("shortint"), QStringLiteral("int"), QStringLiteral("longint"),
		QStringLiteral("integer"), QStringLiteral("time"), QStringLiteral("real"),
		QStringLiteral("realtime"), QStringLiteral("shortreal"), QStringLiteral("string"),
		QStringLiteral("chandle"), QStringLiteral("event")
	};
	int index = 0;
	while (index < line.size() && line.at(index).isSpace())
		++index;
	if (index >= line.size() || !(line.at(index).isLetter() || line.at(index) == QLatin1Char('_')))
		return false;
	int wordStart = index;
	int end = index;
	while (end < line.size() && isWordChar(line.at(end)))
		++end;
	QString keyword = line.mid(wordStart, end - wordStart).toLower();
	QString qualifiers;
	while (declQualifiers.contains(keyword)) {
		if (!qualifiers.isEmpty())
			qualifiers += QLatin1Char(' ');
		qualifiers += keyword;
		int next = end;
		while (next < line.size() && line.at(next).isSpace())
			++next;
		if (next >= line.size())
			return false;
		wordStart = next;
		end = next;
		while (end < line.size() && isWordChar(line.at(end)))
			++end;
		if (end == wordStart)
			return false;
		keyword = line.mid(wordStart, end - wordStart).toLower();
	}
	const bool port = portDirs.contains(keyword);
	if (!port && !declTypes.contains(keyword))
		return false;
	QString head = qualifiers.isEmpty()
		? keyword : qualifiers + QLatin1Char(' ') + keyword;
	if (port) {
		// `output wire signed …`：方向后的网络/变量类型与 signed/unsigned 至多三个词并入表头。
		for (int words = 0; words < 3; ++words) {
			int probe = end;
			while (probe < line.size() && line.at(probe).isSpace())
				++probe;
			int wordEnd = probe;
			while (wordEnd < line.size() && isWordChar(line.at(wordEnd)))
				++wordEnd;
			const QString type = line.mid(probe, wordEnd - probe).toLower();
			if (!typeWords.contains(type))
				break;
			head += QLatin1Char(' ') + type;
			end = wordEnd;
		}
	} else {
		// 可选 signed/unsigned
		int probe = end;
		while (probe < line.size() && line.at(probe).isSpace())
			++probe;
		int wordEnd = probe;
		while (wordEnd < line.size() && isWordChar(line.at(wordEnd)))
			++wordEnd;
		const QString qualifier = line.mid(probe, wordEnd - probe).toLower();
		if (qualifier == QLatin1String("signed") || qualifier == QLatin1String("unsigned")) {
			head += QLatin1Char(' ') + qualifier;
			end = wordEnd;
		}
	}
	// 可选位宽
	int probe = end;
	while (probe < line.size() && line.at(probe).isSpace())
		++probe;
	if (probe < line.size() && line.at(probe) == QLatin1Char('[')) {
		int depth = 0;
		int close = -1;
		for (int i = probe; i < line.size(); ++i) {
			if (line.at(i) == QLatin1Char('"'))
				return false;
			if (line.at(i) == QLatin1Char('['))
				++depth;
			else if (line.at(i) == QLatin1Char(']') && --depth == 0) {
				close = i;
				break;
			}
		}
		if (close < 0)
			return false;
		head += QLatin1Char(' ') + line.mid(probe, close - probe + 1).simplified();
		end = close + 1;
	}
	int nameStart = end;
	while (nameStart < line.size() && line.at(nameStart).isSpace())
		++nameStart;
	if (nameStart >= line.size())
		return false;
	int declaratorEnd = -1;
	QString suffix;
	int after = -1;
	int commentStart = -1;
	if (port) {
		for (int i = nameStart; i < line.size(); ++i) {
			const QChar ch = line.at(i);
			if (ch == QLatin1Char('"'))
				return false;
			if (ch == QLatin1Char('/') && i + 1 < line.size()
				&& line.at(i + 1) == QLatin1Char('*'))
				return false;
			if (ch == QLatin1Char('/') && i + 1 < line.size()
				&& line.at(i + 1) == QLatin1Char('/')) {
				declaratorEnd = i;
				after = i;
				commentStart = i;
				break;
			}
			if (ch == QLatin1Char(',') || ch == QLatin1Char(';')
				|| ch == QLatin1Char(')')) {
				declaratorEnd = i;
				suffix = QString(ch);
				after = i + 1;
				if (ch == QLatin1Char(')')) {
					int rest = after;
					while (rest < line.size() && line.at(rest).isSpace())
						++rest;
					if (rest < line.size() && line.at(rest) == QLatin1Char(';')) {
						suffix = QStringLiteral(");");
						after = rest + 1;
					}
				}
				break;
			}
		}
		if (declaratorEnd < 0) {
			declaratorEnd = line.size(); // 最后一个端口可以没有逗号，收尾 `);` 在下一行
			after = line.size();
		}
	} else {
		for (int i = nameStart; i < line.size(); ++i) {
			const QChar ch = line.at(i);
			if (ch == QLatin1Char('"'))
				return false;
			if (ch == QLatin1Char('/') && i + 1 < line.size()
				&& (line.at(i + 1) == QLatin1Char('/') || line.at(i + 1) == QLatin1Char('*')))
				return false;
			if (ch == QLatin1Char(';')) {
				declaratorEnd = i;
				suffix = QStringLiteral(";");
				after = i + 1;
				break;
			}
		}
		if (declaratorEnd < 0)
			return false;
	}
	const QString declarator = line.mid(nameStart, declaratorEnd - nameStart).trimmed();
	if (declarator.isEmpty() || declarator.contains(QLatin1Char('\t')))
		return false;
	if (commentStart < 0) {
		const QString tail = line.mid(after).trimmed();
		if (!tail.isEmpty() && !tail.startsWith(QLatin1String("//")))
			return false;
		if (!tail.isEmpty())
			commentStart = after + line.mid(after).indexOf(QLatin1String("//"));
	}
	row->indentChars = index;
	row->nameChar = nameStart;
	row->commentChar = commentStart;
	row->port = port;
	row->indent = line.left(index);
	row->head = head;
	row->declarator = declarator;
	row->suffix = suffix;
	row->comment = commentStart < 0 ? QString() : line.mid(commentStart).trimmed();
	return true;
}

/// 端口声明组里不带方向/类型的续行（`input a,` 后面的 `b,`），名字继承上一行。
/// 只接受「名字 + 可选解包维度 + ,/;/EOL」；带赋值、调用、字符串或多段内容的行放弃。
bool parsePortContinuationLine(const QString &line, SignalDeclRow *row) {
	int i = 0;
	while (i < line.size() && line.at(i).isSpace())
		++i;
	if (i >= line.size())
		return false;
	const QChar first = line.at(i);
	if (!(first.isLetter() || first == QLatin1Char('_')))
		return false;
	{
		int wordStop = i;
		while (wordStop < line.size() && isWordChar(line.at(wordStop)))
			++wordStop;
		static const QSet<QString> blockedHeads{
			QStringLiteral("begin"), QStringLiteral("end"), QStringLiteral("endmodule"),
			QStringLiteral("endfunction"), QStringLiteral("endtask"), QStringLiteral("endclass"),
			QStringLiteral("endinterface"), QStringLiteral("endpackage"),
			QStringLiteral("endprogram"), QStringLiteral("endcase"),
			QStringLiteral("endgenerate"), QStringLiteral("else"), QStringLiteral("assign"),
			QStringLiteral("always"), QStringLiteral("always_comb"),
			QStringLiteral("always_ff"), QStringLiteral("always_latch"),
			QStringLiteral("initial"), QStringLiteral("final"), QStringLiteral("if"),
			QStringLiteral("for"), QStringLiteral("foreach"), QStringLiteral("while"),
			QStringLiteral("case"), QStringLiteral("generate"), QStringLiteral("task"),
			QStringLiteral("function"), QStringLiteral("module"), QStringLiteral("class"),
			QStringLiteral("interface"), QStringLiteral("package"), QStringLiteral("program"),
			QStringLiteral("input"), QStringLiteral("output"), QStringLiteral("inout"),
			QStringLiteral("ref"), QStringLiteral("wire"), QStringLiteral("reg"),
			QStringLiteral("logic"), QStringLiteral("bit"), QStringLiteral("int"),
			QStringLiteral("integer"), QStringLiteral("parameter"), QStringLiteral("localparam")
		};
		if (blockedHeads.contains(line.mid(i, wordStop - i).toLower()))
			return false;
	}
	int depth = 0;
	int term = -1;
	QChar termChar;
	int commentStart = -1;
	for (int k = i; k < line.size(); ++k) {
		const QChar ch = line.at(k);
		if (ch == QLatin1Char('/') && k + 1 < line.size()
			&& line.at(k + 1) == QLatin1Char('/')) {
			commentStart = k;
			break;
		}
		if (ch == QLatin1Char('/') && k + 1 < line.size()
			&& line.at(k + 1) == QLatin1Char('*'))
			return false;
		if (ch == QLatin1Char('"') || ch == QLatin1Char('\t') || ch == QLatin1Char('=')
			|| ch == QLatin1Char('(') || ch == QLatin1Char('{') || ch == QLatin1Char('}'))
			return false;
		if (ch == QLatin1Char('[')) {
			++depth;
			continue;
		}
		if (ch == QLatin1Char(']')) {
			if (--depth < 0)
				return false;
			continue;
		}
		if (depth == 0 && (ch == QLatin1Char(',') || ch == QLatin1Char(';')
			|| ch == QLatin1Char(')'))) {
			term = k;
			termChar = ch;
			break;
		}
	}
	if (depth != 0)
		return false;
	int declaratorEnd = term >= 0 ? term : line.size();
	QString suffix;
	int after = term >= 0 ? term + 1 : line.size();
	if (term >= 0) {
		if (termChar == QLatin1Char(')')) {
			suffix = QStringLiteral(")");
			int rest = term + 1;
			while (rest < line.size() && line.at(rest).isSpace())
				++rest;
			if (rest < line.size() && line.at(rest) == QLatin1Char(';')) {
				suffix = QStringLiteral(");");
				after = rest + 1;
			}
		} else {
			suffix = QString(termChar);
		}
	}
	// 终止符之后只允许行尾注释；`)` 收尾已在上面并成 `);`。
	if (commentStart < 0) {
		const QString tail = line.mid(after).trimmed();
		if (!tail.isEmpty() && !tail.startsWith(QLatin1String("//")))
			return false;
		if (!tail.isEmpty())
			commentStart = after + line.mid(after).indexOf(QLatin1String("//"));
	}
	const QString declarator = line.mid(i, declaratorEnd - i).trimmed();
	if (declarator.isEmpty())
		return false;
	row->indentChars = i;
	row->nameChar = i;
	row->commentChar = commentStart;
	row->port = true;
	row->indent = line.left(i);
	row->head = QString();
	row->declarator = declarator;
	row->suffix = suffix;
	row->comment = commentStart < 0 ? QString() : line.mid(commentStart).trimmed();
	return true;
}
void alignDeclarationColumns(QStringList &lines, int indentWidth) {
	QVector<SignalDeclRow> rows;
	int groupIndent = -1;
	bool inBlockComment = false;
	const auto repair = [&lines, &rows, indentWidth] {
		if (rows.size() < 2) {
			rows.clear();
			return;
		}
		int nameColumn = -1;
		int commentColumn = -1;
		bool uniform = true;
		for (const SignalDeclRow &row : rows) {
			const QString &line = lines.at(row.lineIndex);
			const int name = visualColumn(line, row.nameChar, indentWidth);
			if (nameColumn < 0)
				nameColumn = name;
			else if (name != nameColumn)
				uniform = false;
			if (row.commentChar >= 0) {
				const int comment = visualColumn(line, row.commentChar, indentWidth);
				if (commentColumn < 0)
					commentColumn = comment;
				else if (comment != commentColumn)
					uniform = false;
			}
		}
		if (uniform) {
			// 名字列/注释列已经齐，但位宽内部还可能留着旧工具右对齐的大段空白
			// （如 `input  [          5:0]`）：这种行必须按归一后的表头重建，
			// 否则“先压连续空格再格式化”与直接格式化的结果不一致。
			// 只检查方括号内部——emacs 生成的文件允许关键字与 `[` 之间有多个空格/列填充，
			// 那种情况保持逐字节不变。
			for (const SignalDeclRow &row : rows) {
				const QString &line = lines.at(row.lineIndex);
				const QString headText = line.mid(row.indentChars,
					row.nameChar - row.indentChars);
				const int open = headText.indexOf(QLatin1Char('['));
				if (open < 0)
					continue;
				const int close = headText.indexOf(QLatin1Char(']'), open);
				if (close < 0)
					continue;
				const QString range = headText.mid(open, close - open + 1);
				if (range != range.simplified()) {
					uniform = false;
					break;
				}
			}
		}
		if (uniform) {
			rows.clear();
			return;
		}
		int targetName = 0;
		QVector<QString> prefixes;
		prefixes.reserve(rows.size());
		for (const SignalDeclRow &row : rows) {
			const QString prefix = row.indent + row.head;
			prefixes << prefix;
			targetName = std::max(targetName, visualColumn(prefix, prefix.size(), indentWidth));
		}
		++targetName;
		int targetComment = 0;
		for (int i = 0; i < rows.size(); ++i)
			targetComment = std::max(targetComment,
				targetName + static_cast<int>(rows.at(i).declarator.size())
					+ static_cast<int>(rows.at(i).suffix.size()));
		++targetComment;
		for (int i = 0; i < rows.size(); ++i) {
			const SignalDeclRow &row = rows.at(i);
			const int prefixWidth = visualColumn(prefixes.at(i), prefixes.at(i).size(), indentWidth);
			QString code = prefixes.at(i)
				+ QString(static_cast<int>(targetName - prefixWidth), QLatin1Char(' '))
				+ row.declarator + row.suffix;
			if (!row.comment.isEmpty())
				code += QString(static_cast<int>(targetComment - targetName
						- static_cast<int>(row.declarator.size())
						- static_cast<int>(row.suffix.size())), QLatin1Char(' '))
					+ row.comment;
			lines[row.lineIndex] = code;
		}
		rows.clear();
	};
	for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
		const QString &line = lines.at(lineIndex);
		const bool startedInBlockComment = inBlockComment;
		tokenizeCode(line, &inBlockComment);
		if (line.trimmed().isEmpty()) {
			repair();
			groupIndent = -1;
			continue;
		}
		SignalDeclRow row;
		bool parsed = false;
		if (!startedInBlockComment) {
			parsed = parseDeclarationLine(line, &row);
			// 端口组里不带方向/类型的续行：`input a,` 后面的 `b,` 按名字列跟随。
			if (!parsed && !rows.isEmpty() && rows.last().port
				&& rows.last().suffix == QStringLiteral(",")) {
				SignalDeclRow continuation;
				if (parsePortContinuationLine(line, &continuation)
					&& visualColumn(line, continuation.indentChars, indentWidth)
						== groupIndent) {
					row = continuation;
					parsed = true;
				}
			}
		}
		if (parsed) {
			const int indent = visualColumn(line, row.indentChars, indentWidth);
			if (!rows.isEmpty() && (indent != groupIndent || row.port != rows.last().port)) {
				repair();
			}
			if (rows.isEmpty())
				groupIndent = indent;
			row.lineIndex = lineIndex;
			rows.append(row);
		} else {
			repair();
			groupIndent = -1;
		}
	}
	repair();
}

/// 参数块里的一项：`.NAME (值)` 归一成 `.NAME(值)`（值内部空白不动，只去首尾）；
/// 位置参数或认不出的写法原样保留（调用方已去首尾空白）。
QString normalizeParameterPiece(const QString &piece) {
	if (!piece.startsWith(QLatin1Char('.')))
		return piece;
	int nameEnd = 1;
	while (nameEnd < piece.size() && isWordChar(piece.at(nameEnd)))
		++nameEnd;
	if (nameEnd == 1)
		return piece;
	int open = nameEnd;
	while (open < piece.size() && piece.at(open).isSpace())
		++open;
	if (open >= piece.size() || piece.at(open) != QLatin1Char('(')
		|| !piece.endsWith(QLatin1Char(')')))
		return piece;
	// 值里可能有括号/字符串：只有当 `(` 正好配平到末尾时才归一。
	int depth = 0;
	bool inString = false;
	bool escaped = false;
	for (int i = open; i < piece.size(); ++i) {
		const QChar ch = piece.at(i);
		if (inString) {
			if (escaped)
				escaped = false;
			else if (ch == QLatin1Char('\\'))
				escaped = true;
			else if (ch == QLatin1Char('"'))
				inString = false;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			inString = true;
			continue;
		}
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
			continue;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			if (--depth != 0)
				continue;
			if (ch != QLatin1Char(')') || i != piece.size() - 1)
				return piece;
			return piece.left(nameEnd) + QLatin1Char('(')
				+ piece.mid(open + 1, piece.size() - open - 2).trimmed()
				+ QLatin1Char(')');
		}
	}
	return piece;
}

/// 例化行里单行 `#( … )` 参数块的空白归一：`#(` 后不留空、`.PARAM (值)` 的名字与括号贴紧、
/// 参数之间统一成 `, `、`)` 前不留空。参数块跨行、块内含注释、有空项或括号不配平时整行不动
/// ——跨行参数块有既有的列对齐规则，不能被这里改写。
void compactInstanceParameterBlocks(QStringList &lines) {
	bool inBlockComment = false;
	bool macroContinuation = false;
	for (QString &line : lines) {
		const bool startedInBlockComment = inBlockComment;
		const QStringList tokens = tokenizeCode(line, &inBlockComment);
		const QString trimmed = line.trimmed();
		// 指令与宏续行由主循环原样保留文本，这里不能改它们。
		const bool skip = startedInBlockComment || macroContinuation
			|| trimmed.startsWith(QLatin1Char('`'));
		macroContinuation = trimmed.endsWith(QLatin1Char('\\'));
		if (skip)
			continue;
		if (!looksLikeInstanceStart(tokens, trimmed))
			continue;

		// 找深度 0 的第一个 `#(`：`##`（序列延时）与 `#1` 延时都不是参数块。
		int hash = -1;
		int open = -1;
		int depth = 0;
		bool inString = false;
		bool escaped = false;
		for (int i = 0; i < line.size() && hash < 0; ++i) {
			const QChar ch = line.at(i);
			if (inString) {
				if (escaped)
					escaped = false;
				else if (ch == QLatin1Char('\\'))
					escaped = true;
				else if (ch == QLatin1Char('"'))
					inString = false;
				continue;
			}
			if (ch == QLatin1Char('"')) {
				inString = true;
				continue;
			}
			if (ch == QLatin1Char('/') && i + 1 < line.size()
				&& (line.at(i + 1) == QLatin1Char('/') || line.at(i + 1) == QLatin1Char('*')))
				break; // 注释里不会有参数块。
			if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
				++depth;
				continue;
			}
			if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
				depth = std::max(0, depth - 1);
				continue;
			}
			if (ch != QLatin1Char('#') || depth != 0)
				continue;
			if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char('#'))
				continue;
			int next = i + 1;
			while (next < line.size() && line.at(next).isSpace())
				++next;
			if (next < line.size() && line.at(next) == QLatin1Char('(')) {
				hash = i;
				open = next;
			}
		}
		if (hash < 0)
			continue;

		// 配对右括号必须落在同一行；块内出现注释就整行不动。
		int close = -1;
		int inner = 0;
		bool bail = false;
		inString = false;
		escaped = false;
		for (int i = open; i < line.size(); ++i) {
			const QChar ch = line.at(i);
			if (inString) {
				if (escaped)
					escaped = false;
				else if (ch == QLatin1Char('\\'))
					escaped = true;
				else if (ch == QLatin1Char('"'))
					inString = false;
				continue;
			}
			if (ch == QLatin1Char('"')) {
				inString = true;
				continue;
			}
			if (ch == QLatin1Char('/') && i + 1 < line.size()
				&& (line.at(i + 1) == QLatin1Char('/') || line.at(i + 1) == QLatin1Char('*'))) {
				bail = true;
				break;
			}
			if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
				++inner;
				continue;
			}
			if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
				if (--inner != 0)
					continue;
				if (ch == QLatin1Char(')'))
					close = i;
				else
					bail = true;
				break;
			}
		}
		if (bail || close < 0 || inString)
			continue;

		const QString body = line.mid(open + 1, close - open - 1);
		QStringList pieces;
		int pieceStart = 0;
		int pieceDepth = 0;
		inString = false;
		escaped = false;
		for (int i = 0; i < body.size(); ++i) {
			const QChar ch = body.at(i);
			if (inString) {
				if (escaped)
					escaped = false;
				else if (ch == QLatin1Char('\\'))
					escaped = true;
				else if (ch == QLatin1Char('"'))
					inString = false;
				continue;
			}
			if (ch == QLatin1Char('"')) {
				inString = true;
				continue;
			}
			if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
				++pieceDepth;
				continue;
			}
			if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
				--pieceDepth;
				continue;
			}
			if (ch == QLatin1Char(',') && pieceDepth == 0) {
				pieces << body.mid(pieceStart, i - pieceStart);
				pieceStart = i + 1;
			}
		}
		pieces << body.mid(pieceStart);
		if (inString || pieceDepth != 0)
			continue;

		QStringList normalized;
		bool usable = true;
		for (const QString &piece : pieces) {
			const QString trimmedPiece = piece.trimmed();
			if (trimmedPiece.isEmpty()) {
				usable = false; // 空项（尾随逗号之类）不猜怎么补。
				break;
			}
			normalized << normalizeParameterPiece(trimmedPiece);
		}
		if (!usable)
			continue;

		const QString rebuilt = line.left(hash) + QStringLiteral("#(")
			+ normalized.join(QStringLiteral(", ")) + QLatin1Char(')')
			+ line.mid(close + 1);
		if (rebuilt != line)
			line = rebuilt;
	}
}

/// 不会作为「赋值语句起点」的行首词：控制/结构头、声明列表、头部与端口方向、
/// 断言/约束/覆盖。它们里面的 `=` 属于头部或条件，续行另有对齐规则。
const QSet<QString> &nonAssignmentHeads() {
	static const QSet<QString> words{
		QStringLiteral("always"), QStringLiteral("always_comb"), QStringLiteral("always_ff"),
		QStringLiteral("always_latch"), QStringLiteral("initial"), QStringLiteral("final"),
		QStringLiteral("if"), QStringLiteral("else"), QStringLiteral("for"),
		QStringLiteral("foreach"), QStringLiteral("while"), QStringLiteral("repeat"),
		QStringLiteral("forever"), QStringLiteral("do"), QStringLiteral("case"),
		QStringLiteral("casex"), QStringLiteral("casez"), QStringLiteral("randcase"),
		QStringLiteral("begin"), QStringLiteral("fork"), QStringLiteral("join"),
		QStringLiteral("join_any"), QStringLiteral("join_none"), QStringLiteral("generate"),
		QStringLiteral("end"), QStringLiteral("endcase"), QStringLiteral("endmodule"),
		QStringLiteral("endinterface"), QStringLiteral("endprogram"), QStringLiteral("endpackage"),
		QStringLiteral("endclass"), QStringLiteral("endfunction"), QStringLiteral("endtask"),
		QStringLiteral("endgroup"), QStringLiteral("endproperty"), QStringLiteral("endsequence"),
		QStringLiteral("endgenerate"), QStringLiteral("endclocking"), QStringLiteral("endchecker"),
		QStringLiteral("endprimitive"), QStringLiteral("endtable"), QStringLiteral("endspecify"),
		QStringLiteral("endconfig"),
		QStringLiteral("parameter"), QStringLiteral("localparam"), QStringLiteral("typedef"),
		QStringLiteral("defparam"), QStringLiteral("genvar"),
		QStringLiteral("module"), QStringLiteral("macromodule"), QStringLiteral("interface"),
		QStringLiteral("program"), QStringLiteral("package"), QStringLiteral("class"),
		QStringLiteral("function"), QStringLiteral("task"), QStringLiteral("covergroup"),
		QStringLiteral("property"), QStringLiteral("sequence"), QStringLiteral("clocking"),
		QStringLiteral("checker"), QStringLiteral("primitive"), QStringLiteral("table"),
		QStringLiteral("specify"), QStringLiteral("config"), QStringLiteral("library"),
		QStringLiteral("input"), QStringLiteral("output"), QStringLiteral("inout"),
		QStringLiteral("ref"), QStringLiteral("import"), QStringLiteral("export"),
		QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("virtual"),
		QStringLiteral("static"), QStringLiteral("automatic"), QStringLiteral("local"),
		QStringLiteral("protected"),
		QStringLiteral("assert"), QStringLiteral("assume"), QStringLiteral("cover"),
		QStringLiteral("restrict"), QStringLiteral("expect"), QStringLiteral("constraint"),
		QStringLiteral("solve"), QStringLiteral("before"), QStringLiteral("rand"),
		QStringLiteral("randc"), QStringLiteral("coverpoint"), QStringLiteral("cross"),
		QStringLiteral("bins"), QStringLiteral("ignore_bins"), QStringLiteral("illegal_bins"),
		QStringLiteral("option"), QStringLiteral("type_option"),
		QStringLiteral("return"), QStringLiteral("break"), QStringLiteral("continue"),
		QStringLiteral("disable"), QStringLiteral("wait"), QStringLiteral("force"),
		QStringLiteral("release"), QStringLiteral("deassign")
	};
	return words;
}

/// 续行里出现这些行首词，说明上一条语句没写分号或根本不是同一条语句：放弃对齐。
const QSet<QString> &continuationBlockers() {
	static const QSet<QString> words = [] {
		QSet<QString> set = nonAssignmentHeads();
		set << QStringLiteral("wire") << QStringLiteral("reg") << QStringLiteral("logic")
			<< QStringLiteral("bit") << QStringLiteral("byte") << QStringLiteral("shortint")
			<< QStringLiteral("int") << QStringLiteral("longint") << QStringLiteral("integer")
			<< QStringLiteral("time") << QStringLiteral("real") << QStringLiteral("realtime")
			<< QStringLiteral("string") << QStringLiteral("var") << QStringLiteral("enum")
			<< QStringLiteral("struct") << QStringLiteral("union") << QStringLiteral("supply0")
			<< QStringLiteral("supply1") << QStringLiteral("tri") << QStringLiteral("trireg")
			<< QStringLiteral("wand") << QStringLiteral("wor") << QStringLiteral("triand")
			<< QStringLiteral("trior") << QStringLiteral("tri0") << QStringLiteral("tri1")
			<< QStringLiteral("assign");
		return set;
	}();
	return words;
}

/// 行内扫描：深度 0 的首个赋值运算符、深度 0 的分号、括号净变化与行首词。
struct AssignmentScan {
	int opIndex = -1;
	bool topSemicolon = false;
	int delta = 0;
	bool commentOnly = false;
	QString head;
};

AssignmentScan scanAssignmentLine(const QString &line, int startDepth, bool *inBlockComment) {
	AssignmentScan scan;
	int depth = startDepth;
	bool inString = false;
	bool escaped = false;
	bool headTaken = false;
	bool sawCode = false;
	QString word;
	const auto flush = [&] {
		if (word.isEmpty())
			return;
		if (!headTaken) {
			scan.head = word.toLower();
			headTaken = true;
		}
		word.clear();
	};
	for (int i = 0; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		if (*inBlockComment) {
			if (ch == QLatin1Char('*') && i + 1 < line.size()
				&& line.at(i + 1) == QLatin1Char('/')) {
				*inBlockComment = false;
				++i;
			}
			continue;
		}
		if (inString) {
			sawCode = true;
			if (escaped)
				escaped = false;
			else if (ch == QLatin1Char('\\'))
				escaped = true;
			else if (ch == QLatin1Char('"'))
				inString = false;
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('/'))
			break;
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('*')) {
			flush();
			*inBlockComment = true;
			++i;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			flush();
			sawCode = true;
			inString = true;
			continue;
		}
		if (!ch.isSpace())
			sawCode = true;
		if (isWordChar(ch)) {
			word += ch;
			continue;
		}
		flush();
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
			++scan.delta;
			continue;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			depth = std::max(0, depth - 1);
			--scan.delta;
			continue;
		}
		if (ch == QLatin1Char(';')) {
			if (depth == 0)
				scan.topSemicolon = true;
			continue;
		}
		if (ch != QLatin1Char('=') || depth != 0 || scan.opIndex >= 0)
			continue;
		const QChar next = i + 1 < line.size() ? line.at(i + 1) : QChar();
		const QChar prev = i > 0 ? line.at(i - 1) : QChar();
		const QChar prev2 = i > 1 ? line.at(i - 2) : QChar();
		if (next == QLatin1Char('=') || next == QLatin1Char('>'))
			continue; // `==` / `===` / `==?` / `=>`
		if (prev == QLatin1Char('=') || prev == QLatin1Char('!'))
			continue; // 比较运算的第二个等号
		if (prev == QLatin1Char('>') && prev2 != QLatin1Char('>'))
			continue; // `>=`；`>>=` / `>>>=` 仍是赋值
		scan.opIndex = i; // `=`、`<=`、`+=` 之类都算赋值
	}
	flush();
	scan.commentOnly = !sawCode;
	return scan;
}

/// 赋值语句被拆成多行时，续行首列对齐到首行赋值符号右侧那一列（= 列 + 2）。
/// 只重排已有续行的行首空白，不重新折行；括号内的续行（端口表、参数块、跨行表达式）
/// 仍按既有的括号列对齐。assign 连续赋值、声明初始化、过程赋值 `=` 与非阻塞 `<=`
/// 走同一规则。
void alignAssignmentContinuations(QStringList &lines, int indentWidth, bool useTabs) {
	bool inBlockComment = false;
	bool inStatement = false;
	bool macroContinuation = false;
	int targetColumn = 0;
	int statementLevel = 0;
	int depth = 0;
	for (int i = 0; i < lines.size(); ++i) {
		QString &line = lines[i];
		const bool startedInBlockComment = inBlockComment;
		const int startDepth = depth;
		const AssignmentScan scan = scanAssignmentLine(line, startDepth, &inBlockComment);
		depth = std::max(0, startDepth + scan.delta);
		const QString trimmed = line.trimmed();
		const bool endsMacro = trimmed.endsWith(QLatin1Char('\\'));

		if (startedInBlockComment || macroContinuation) {
			inStatement = false;
			macroContinuation = endsMacro;
			continue;
		}
		macroContinuation = endsMacro;
		if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('`'))) {
			inStatement = false;
			continue;
		}

		if (inStatement) {
			const bool closer = isCloserToken(scan.head)
				|| trimmed.startsWith(QLatin1Char(')')) || trimmed.startsWith(QLatin1Char('}'))
				|| trimmed.startsWith(QLatin1Char(']'));
			if (closer || continuationBlockers().contains(scan.head)
				|| (startDepth == 0 && scan.opIndex >= 0 && !scan.commentOnly)) {
				// 上一条语句没写分号 / 这里已经是另一条语句：放弃，不动这一行。
				inStatement = false;
				continue;
			}
			if (startDepth == 0 && !scan.commentOnly) {
				int leading = 0;
				while (leading < line.size() && line.at(leading).isSpace())
					++leading;
				if (visualColumn(line, leading, indentWidth) != targetColumn) {
					line = alignmentPrefix(targetColumn, statementLevel, indentWidth, useTabs)
						+ line.mid(leading);
				}
			}
			if (scan.topSemicolon)
				inStatement = false;
			continue;
		}

		if (startDepth != 0 || scan.commentOnly || scan.opIndex < 0 || scan.topSemicolon)
			continue;
		if (nonAssignmentHeads().contains(scan.head))
			continue;
		targetColumn = visualColumn(line, scan.opIndex, indentWidth) + 2;
		int leading = 0;
		while (leading < line.size() && line.at(leading).isSpace())
			++leading;
		statementLevel = visualColumn(line, leading, indentWidth) / std::max(1, indentWidth);
		inStatement = true;
	}
}

/// case 项标签（标签行冒号后没有语句）：用于「标签单独占行时，语句体再缩进一级」。
/// 返回 false 表示不是 case 标签；bodyOnSameLine 表示冒号后同一行还有语句。
bool caseItemLabelLine(const QString &line, bool *bodyOnSameLine)
{
	static const QSet<QString> rejectedHeads{
		QStringLiteral("begin"), QStringLiteral("end"), QStringLiteral("if"),
		QStringLiteral("else"), QStringLiteral("for"), QStringLiteral("foreach"),
		QStringLiteral("while"), QStringLiteral("repeat"), QStringLiteral("forever"),
		QStringLiteral("case"), QStringLiteral("casex"), QStringLiteral("casez"),
		QStringLiteral("endcase"), QStringLiteral("return"), QStringLiteral("assign"),
		QStringLiteral("always"), QStringLiteral("always_comb"), QStringLiteral("always_ff"),
		QStringLiteral("always_latch"), QStringLiteral("initial"), QStringLiteral("final"),
		QStringLiteral("task"), QStringLiteral("function"), QStringLiteral("module"),
		QStringLiteral("class"), QStringLiteral("interface"), QStringLiteral("package"),
		QStringLiteral("program"), QStringLiteral("generate")
	};
	int depth = 0;
	bool question = false;
	bool inString = false;
	bool escaped = false;
	int colon = -1;
	for (int i = 0; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		if (inString) {
			if (escaped)
				escaped = false;
			else if (ch == QLatin1Char('\\'))
				escaped = true;
			else if (ch == QLatin1Char('"'))
				inString = false;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			inString = true;
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('/'))
			break;
		if (ch == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('*')) {
			const int end = line.indexOf(QStringLiteral("*/"), i + 2);
			if (end < 0)
				break;
			i = end + 1;
			continue;
		}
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
		if (ch == QLatin1Char('?'))
			question = true;
		if (ch == QLatin1Char(';'))
			return false;
		if (ch == QLatin1Char(':')) {
			if (i + 1 < line.size() && line.at(i + 1) == QLatin1Char(':')) {
				++i;
				continue;
			}
			if (i > 0 && line.at(i - 1) == QLatin1Char(':'))
				continue;
			if (question)
				return false;
			colon = i;
			break;
		}
		if (ch == QLatin1Char('=')) {
			const QChar prev = i > 0 ? line.at(i - 1) : QChar();
			const QChar next = i + 1 < line.size() ? line.at(i + 1) : QChar();
			if (next != QLatin1Char('=') && prev != QLatin1Char('!')
				&& prev != QLatin1Char('<') && prev != QLatin1Char('>')
				&& prev != QLatin1Char('='))
				return false;
		}
	}
	if (colon < 0)
		return false;
	int first = 0;
	while (first < colon && line.at(first).isSpace())
		++first;
	if (first >= colon)
		return false;
	int wordEnd = first;
	while (wordEnd < colon && isWordChar(line.at(wordEnd)))
		++wordEnd;
	if (wordEnd == first)
		return false;
	const QString head = line.mid(first, wordEnd - first).toLower();
	if (rejectedHeads.contains(head))
		return false;
	int after = colon + 1;
	while (after < line.size() && line.at(after).isSpace())
		++after;
	if (after >= line.size()) {
		*bodyOnSameLine = false;
		return true;
	}
	for (;;) {
		if (line.at(after) == QLatin1Char('/') && after + 1 < line.size()
			&& line.at(after + 1) == QLatin1Char('/')) {
			*bodyOnSameLine = false;
			return true;
		}
		if (line.at(after) == QLatin1Char('/') && after + 1 < line.size()
			&& line.at(after + 1) == QLatin1Char('*')) {
			const int end = line.indexOf(QStringLiteral("*/"), after + 2);
			if (end < 0) {
				*bodyOnSameLine = false;
				return true;
			}
			after = end + 2;
			while (after < line.size() && line.at(after).isSpace())
				++after;
			if (after >= line.size()) {
				*bodyOnSameLine = false;
				return true;
			}
			continue;
		}
		break;
	}
	*bodyOnSameLine = true;
	return true;
}

/// 多行 parameter/localparam 声明块的一行：名字、`=`、值、终止符与行尾注释。
struct ParamBlockRow {
	int lineIndex = -1;
	int indentChars = 0;
	QString indent;
	QString head;   ///< 首行：关键字 + 类型 + 位宽（空白归一）；续行为空
	QString name;
	QString value;
	QString suffix; ///< "," 或 ";"
	QString comment;
	int nameChar = -1;
	int eqChar = -1;
	int commentChar = -1;
};

/// 头部归一：关键字 + 可选类型词 + 可选位宽，单空格连接；首词必须是 parameter/localparam。
QString normalizedParamHead(const QString &text) {
	QStringList parts;
	int i = 0;
	while (i < text.size()) {
		const QChar ch = text.at(i);
		if (ch.isSpace()) {
			++i;
			continue;
		}
		if (ch == QLatin1Char('[')) {
			int depth = 0;
			int close = -1;
			for (int k = i; k < text.size(); ++k) {
				if (text.at(k) == QLatin1Char('['))
					++depth;
				else if (text.at(k) == QLatin1Char(']') && --depth == 0) {
					close = k;
					break;
				}
			}
			if (close < 0)
				return QString();
			parts << text.mid(i, close - i + 1).simplified();
			i = close + 1;
			continue;
		}
		if (!isWordChar(ch))
			return QString();
		const int start = i;
		while (i < text.size() && isWordChar(text.at(i)))
			++i;
		parts << text.mid(start, i - start);
	}
	if (parts.isEmpty())
		return QString();
	const QString keyword = parts.first().toLower();
	if (keyword != QLatin1String("parameter") && keyword != QLatin1String("localparam"))
		return QString();
	return parts.join(QLatin1Char(' '));
}

/// 解析声明块里的一行：名字取 `=`（或终止符）前最后一个标识符，值取 `=` 与终止符之间。
/// 终止符只认深度 0 的 `,`/`;`；`)` 收尾（模块头/例化参数块）、值跨行、一行多个声明都放弃。
bool parseParamBlockRow(const QString &line, bool first, bool startedInBlockComment,
	ParamBlockRow *row) {
	if (startedInBlockComment)
		return false;
	int i = 0;
	while (i < line.size() && line.at(i).isSpace())
		++i;
	if (i >= line.size())
		return false;
	int depth = 0;
	int eq = -1;
	int term = -1;
	QChar termChar;
	int commentStart = -1;
	bool inString = false;
	bool escaped = false;
	for (int k = i; k < line.size(); ++k) {
		const QChar ch = line.at(k);
		if (inString) {
			if (escaped)
				escaped = false;
			else if (ch == QLatin1Char('\\'))
				escaped = true;
			else if (ch == QLatin1Char('"'))
				inString = false;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			inString = true;
			continue;
		}
		if (ch == QLatin1Char('/') && k + 1 < line.size() && line.at(k + 1) == QLatin1Char('/')) {
			commentStart = k;
			break;
		}
		if (ch == QLatin1Char('/') && k + 1 < line.size() && line.at(k + 1) == QLatin1Char('*')) {
			const int end = line.indexOf(QStringLiteral("*/"), k + 2);
			if (end < 0)
				return false; // 块注释未闭合：整块放弃
			k = end + 1;
			continue;
		}
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
			continue;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			if (depth == 0) {
				term = k;
				termChar = ch;
				break;
			}
			--depth;
			continue;
		}
		if (depth == 0 && ch == QLatin1Char('=')) {
			const QChar prev = k > i ? line.at(k - 1) : QChar();
			const QChar next = k + 1 < line.size() ? line.at(k + 1) : QChar();
			// `==`/`!=`/`<=`/`>=` 不是赋值。
			if (eq < 0 && prev != QLatin1Char('=') && prev != QLatin1Char('!')
				&& prev != QLatin1Char('<') && prev != QLatin1Char('>')
				&& next != QLatin1Char('='))
				eq = k;
			continue;
		}
		if (depth == 0 && (ch == QLatin1Char(',') || ch == QLatin1Char(';'))) {
			term = k;
			termChar = ch;
			break;
		}
	}
	if (inString || depth != 0 || term < 0)
		return false;
	if (termChar != QLatin1Char(',') && termChar != QLatin1Char(';'))
		return false;
	// 终止符之后只允许空白与行尾注释：循环在终止符处就停了，这里补扫一次注释起点。
	if (commentStart < 0) {
		for (int k = term + 1; k < line.size(); ++k) {
			const QChar ch = line.at(k);
			if (ch == QLatin1Char('/') && k + 1 < line.size()
				&& line.at(k + 1) == QLatin1Char('/')) {
				commentStart = k;
				break;
			}
			if (ch == QLatin1Char('/') && k + 1 < line.size()
				&& line.at(k + 1) == QLatin1Char('*')) {
				const int end = line.indexOf(QStringLiteral("*/"), k + 2);
				if (end < 0)
					return false;
				k = end + 1;
			}
		}
	}
	const int codeEnd = commentStart >= 0 ? commentStart : line.size();
	if (!line.mid(term + 1, codeEnd - term - 1).trimmed().isEmpty())
		return false; // 终止符后面还有代码：一行里写了多个声明，不动
	const int leftEnd = eq >= 0 ? eq : term;
	const QString left = line.mid(i, leftEnd - i);
	static const QRegularExpression identRe(QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
	QString name;
	int nameOffset = -1;
	QRegularExpressionMatchIterator it = identRe.globalMatch(left);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		name = match.captured(0);
		nameOffset = match.capturedStart();
	}
	if (name.isEmpty())
		return false;
	if (first) {
		row->head = normalizedParamHead(left.left(nameOffset));
		if (row->head.isEmpty())
			return false;
	} else {
		if (left.trimmed() != name)
			return false; // 续行只能是一个名字（带类型/位宽的续行不动）
		row->head.clear();
	}
	if (eq >= 0) {
		row->value = line.mid(eq + 1, term - eq - 1).trimmed();
		if (row->value.isEmpty())
			return false;
	}
	row->indentChars = i;
	row->indent = line.left(i);
	row->name = name;
	row->nameChar = i + nameOffset;
	row->eqChar = eq;
	row->suffix = QString(termChar);
	row->comment = commentStart >= 0 ? line.mid(commentStart).trimmed() : QString();
	row->commentChar = commentStart;
	return true;
}

/// 多行 parameter/localparam 声明块：名字列与 `=` 列对齐，续行缩进到首行名字所在列，
/// 行尾注释补到同一列。已经是统一列的块原样保留（emacs verilog-mode 生成的对齐不再被改写）。
void alignParameterBlockColumns(QStringList &lines, int indentWidth, bool useTabs) {
	bool inBlockComment = false;
	int i = 0;
	while (i < lines.size()) {
		const bool startedInBlockComment = inBlockComment;
		if (!startedInBlockComment) {
			QVector<ParamBlockRow> rows;
			bool ok = true;
			int j = i;
			for (; j < lines.size(); ++j) {
				ParamBlockRow row;
				row.lineIndex = j;
				if (!parseParamBlockRow(lines.at(j), rows.isEmpty(), false, &row)) {
					ok = false;
					break;
				}
				rows.append(row);
				if (row.suffix == QLatin1String(";"))
					break;
			}
			if (ok && rows.size() >= 2 && rows.last().suffix == QLatin1String(";")) {
				const ParamBlockRow &first = rows.first();
				const QString &firstLine = lines.at(first.lineIndex);
				int nameColumn = -1;
				int eqColumn = -1;
				int commentColumn = -1;
				bool uniform = true;
				for (const ParamBlockRow &row : rows) {
					const QString &line = lines.at(row.lineIndex);
					const int name = visualColumn(line, row.nameChar, indentWidth);
					if (nameColumn < 0)
						nameColumn = name;
					else if (name != nameColumn)
						uniform = false;
					if (row.eqChar >= 0) {
						const int eq = visualColumn(line, row.eqChar, indentWidth);
						if (eqColumn < 0)
							eqColumn = eq;
						else if (eq != eqColumn)
							uniform = false;
					}
					if (row.commentChar >= 0) {
						const int comment = visualColumn(line, row.commentChar, indentWidth);
						if (commentColumn < 0)
							commentColumn = comment;
						else if (comment != commentColumn)
							uniform = false;
					}
				}
				if (!uniform) {
					const int baseIndent = visualColumn(firstLine, first.indentChars, indentWidth);
					const int headWidth = visualColumn(first.head, first.head.size(), indentWidth);
					const int targetName = baseIndent + headWidth + 1;
					int maxName = 0;
					bool anyComment = false;
					for (const ParamBlockRow &row : rows) {
						maxName = std::max(maxName,
							visualColumn(row.name, row.name.size(), indentWidth));
						anyComment = anyComment || !row.comment.isEmpty();
					}
					const int targetEq = targetName + maxName + 1;
					// 注释列取各行代码末尾之后一列：`=` 右侧的值与终止符长度各不相同。
					int maxCodeEnd = 0;
					for (const ParamBlockRow &row : rows) {
						const int nameWidth = visualColumn(row.name, row.name.size(), indentWidth);
						const int valueWidth = visualColumn(row.value, row.value.size(), indentWidth);
						const int end = row.eqChar >= 0
							? targetEq + 2 + valueWidth + int(row.suffix.size())
							: targetName + nameWidth + int(row.suffix.size());
						maxCodeEnd = std::max(maxCodeEnd, end);
					}
					const int targetComment = maxCodeEnd + 1;
					const int level = baseIndent / std::max(1, indentWidth);
					for (const ParamBlockRow &row : rows) {
						QString code = row.lineIndex == first.lineIndex
							? row.indent + row.head + QLatin1Char(' ') + row.name
							: alignmentPrefix(targetName, level, indentWidth, useTabs) + row.name;
						if (row.eqChar >= 0) {
							const int width = visualColumn(code, code.size(), indentWidth);
							code += QString(std::max(1, targetEq - width), QLatin1Char(' '));
							code += QLatin1String("= ") + row.value;
						}
						code += row.suffix;
						if (anyComment && !row.comment.isEmpty()) {
							const int width = visualColumn(code, code.size(), indentWidth);
							code += QString(std::max(1, targetComment - width), QLatin1Char(' '))
								+ row.comment;
						}
						lines[row.lineIndex] = code;
					}
				}
				// 块内解析成功即没有未闭合块注释，注释状态不变。
				i = j + 1;
				continue;
			}
		}
		tokenizeCode(lines.at(i), &inBlockComment);
		++i;
	}
}

} // namespace

FormatResult formatVerilog(const QString &text, int indentWidth, bool useTabs) {
	FormatResult result;
	indentWidth = std::clamp(indentWidth, 1, 16);
	const QStringList lines = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
	const QString lineSeparator = text.contains(QStringLiteral("\r\n"))
		? QStringLiteral("\r\n") : QStringLiteral("\n");
	// 例化行里单行 `#( … )` 参数块的空白归一要在主循环之前做：端口表续行按主循环算出的
	// 括号列对齐，参数块变短后那一列也要跟着变。改动行数仍按原始输入统计。
	QStringList working = lines;
	compactInstanceParameterBlocks(working);
	QStringList output;
	output.reserve(lines.size());

	int depth = 0;
	int delimiterDepth = 0;
	int uvmMacroDepth = 0;
	bool inBlockComment = false;
	bool inDirective = false;
	int directiveIndent = 0;
	bool pendingHeader = false;
	int pendingHeaderOpeners = 0;

	// 括号对齐：续行对齐到就地开括号后一列，收尾 `);`/`},` 对齐到开括号。
	// `(` 覆盖模块头、例化端口/参数表与跨行实参/条件；`{` 只对表达式列表开放，
	// constraint/struct/coverpoint 的语句块仍按层级缩进。
	struct AlignFrame {
		bool aligning = false;
		int openerColumn = 0;
		/// 收尾行专用列；`) 实例名 (` 的参数块风格里端口表和收尾 `);` 共用参数列。
		int closerColumn = -1;
	};
	QVector<AlignFrame> alignFrames;
	// case 项标签单独占行时，它的语句体再缩进一级；嵌套 case 各压一帧。
	struct CaseItemFrame {
		int bodyDepth = 0; ///< case 体所在结构层级（depth）
		bool extra = false; ///< 当前分支标签单独占行，语句体 +1
	};
	QVector<CaseItemFrame> caseItemFrames;
	bool instanceStatement = false;
	// `类型 #(...)` 的参数块先闭合，实例名与端口表在后面的行：参数块收尾时不能退出实例。
	bool instancePortListSeen = true;
	/// 实例带跨行参数块时，参数表的续行列（`#(` 后一列）；`u (` 与端口表共用这一列。
	int instanceParameterColumn = -1;

	// 无 begin/end 的控制语句体：每条头都压一帧，体行比头多缩一级；
	// bodyDone 后若紧跟 else 则复用该帧，否则回退并继续弹出外层。
	struct SingleBodyFrame {
		int level = 0;       ///< 头部所在层级（else 行也对齐到这里）
		bool isIf = false;   ///< if / else-if：体结束后可被 else 复用
		bool hasElse = false;
		bool bodyStarted = false;
		bool bodyDone = false;
		bool inBlock = false; ///< 体是 begin/fork/case 块，完成时机由块闭合决定
		/// 块是否另起一行（`if (a)` 换行 `begin`）：只有这种情况才额外加一级；
		/// `else begin`/`else if (...) begin` 的 begin 与头同行，层级由块本身负责。
		bool blockAddsIndent = true;
		bool macroContinuation = false; ///< 体是跨行宏调用，等括号配平
	};
	QVector<SingleBodyFrame> singleFrames;
	/// 与 begin/fork/generate/case 等块一一对应的帧下标；-1 表示该块不是单语句体。
	QVector<int> blockOwners;

	const auto bodyExtra = [&singleFrames] {
		int extra = 0;
		for (const SingleBodyFrame &frame : singleFrames) {
			if (frame.bodyDone)
				continue;
			if (frame.inBlock && !frame.blockAddsIndent)
				continue;
			++extra;
		}
		return extra;
	};
	const auto settleFrames = [&singleFrames](bool incomingElse) {
		while (!singleFrames.isEmpty() && singleFrames.last().bodyDone) {
			// else 属于最近的 if：留给本行复用，不再往上弹。
			if (incomingElse && singleFrames.last().isIf && !singleFrames.last().hasElse)
				break;
			singleFrames.removeLast();
			// 刚结束的语句就是外层的体；块体由块闭合单独标记，不在此连坐。
			if (!singleFrames.isEmpty() && !singleFrames.last().inBlock) {
				singleFrames.last().bodyDone = true;
				singleFrames.last().bodyStarted = true;
			}
		}
	};

	for (const QString &original : working) {
		const QString trimmedRight = original.trimmed();
		if (trimmedRight.isEmpty()) {
			output << QString();
			continue;
		}

		const bool startedInBlockComment = inBlockComment;
		QVector<QPair<int, QChar>> delimiters;
		const QStringList tokens = tokenizeCode(original, &inBlockComment, &delimiters);
		int leadingChars = 0;
		while (leadingChars < original.size() && original.at(leadingChars).isSpace())
			++leadingChars;

		if (startedInBlockComment) {
			// 块注释内部（可能是 ASCII 图）保留原有相对缩进，只去掉行尾空白。
			QString kept = original;
			while (!kept.isEmpty() && kept.back().isSpace())
				kept.chop(1);
			output << kept;
			continue;
		}

		if (inDirective) {
			// 宏续行保持文本，只按起始指令的层级缩进。
			output << indentText(directiveIndent, indentWidth, useTabs) + trimmedRight;
			if (!trimmedRight.endsWith(QLatin1Char('\\')))
				inDirective = false;
			continue;
		}
		const QString macroName = directiveMacroName(trimmedRight);
		const ControlHeader control = parseControlHeader(tokens);
		const bool commentOnly = tokens.isEmpty();
		if (!commentOnly)
			settleFrames(control.isElse);
		const int extra = bodyExtra();
		const bool uvmBegin = isUvmRegistrationBegin(macroName);
		const bool uvmEnd = isUvmRegistrationEnd(macroName);
		const bool uvmField = isUvmFieldMacro(macroName);
		if (uvmBegin || uvmEnd || ((uvmMacroDepth > 0 || uvmField) && !macroName.isEmpty())) {
			// UVM field 注册块参与结构缩进：begin 后内容深入一级，end 回到类体层级。
			// 块内的 field 宏、条件指令和其他 uvm_* 宏都跟随当前结构层级。
			const int level = std::max(0, depth - (uvmEnd ? 1 : 0)) + extra;
			QString formatted = indentText(level, indentWidth, useTabs) + trimmedRight;
			output << formatted;
			if (uvmBegin) {
				++depth;
				++uvmMacroDepth;
			} else if (uvmEnd) {
				depth = std::max(0, depth - 1);
				uvmMacroDepth = std::max(0, uvmMacroDepth - 1);
			} else if (!singleFrames.isEmpty()) {
				// `if (...) 下一行 `uvm_field_*：宏调用无分号，按一条完整语句收尾。
				SingleBodyFrame &top = singleFrames.last();
				if (!top.bodyDone && !top.inBlock) {
					top.bodyStarted = true;
					top.bodyDone = true;
				}
			}
			inDirective = trimmedRight.endsWith(QLatin1Char('\\'));
			directiveIndent = level;
			QString comparable = original;
			if (comparable.endsWith(QLatin1Char('\r')))
				comparable.chop(1);
			if (formatted != comparable)
				++result.changedLines;
			continue;
		}
		if (isFileLevelDirective(macroName) || isStructureDirective(macroName)) {
			// 文件级开关顶格；条件编译/宏定义/include 跟随当前结构层级（含单语句体）。
			const int level = isFileLevelDirective(macroName) ? 0 : std::max(0, depth) + extra;
			const QString formatted = indentText(level, indentWidth, useTabs) + trimmedRight;
			output << formatted;
			inDirective = trimmedRight.endsWith(QLatin1Char('\\'));
			directiveIndent = level;
			QString comparable = original;
			if (comparable.endsWith(QLatin1Char('\r')))
				comparable.chop(1);
			if (formatted != comparable)
				++result.changedLines;
			continue;
		}

		const int startDepth = depth;
		const int startDelimiterDepth = delimiterDepth;
		const int leadingStruct = leadingStructuralClosers(tokens);
		const int leadingDelims = leadingDelimiterClosers(tokens);
		const bool closesPendingHeader = pendingHeader
			&& hasTopLevelSemicolon(tokens, startDelimiterDepth);
		int caseOpens = 0;
		int closeExisting = 0;
		int sameLineCases = 0;
		for (const QString &token : tokens) {
			const QString lower = token.toLower();
			if (lower == QLatin1String("case") || lower == QLatin1String("casex")
				|| lower == QLatin1String("casez")) {
				++caseOpens;
				++sameLineCases;
			} else if (lower == QLatin1String("endcase")) {
				if (sameLineCases > 0)
					--sameLineCases;
				else
					++closeExisting;
			}
		}
		bool labelLine = false;
		bool labelOwnLine = false;
		if (!caseItemFrames.isEmpty() && caseOpens == 0 && closeExisting == 0
			&& startDelimiterDepth == 0
			&& startDepth == caseItemFrames.last().bodyDepth) {
			bool bodyOnSameLine = false;
			if (caseItemLabelLine(original, &bodyOnSameLine)) {
				labelLine = true;
				labelOwnLine = !bodyOnSameLine;
				caseItemFrames.last().extra = false;
			}
		}
		int caseExtra = 0;
		for (int i = 0; i < caseItemFrames.size(); ++i) {
			if (i >= caseItemFrames.size() - closeExisting)
				continue;
			if (caseItemFrames.at(i).extra)
				++caseExtra;
		}
		int level = std::max(0, depth - leadingStruct);
		if (startDelimiterDepth > 0)
			level += std::max(0, startDelimiterDepth - leadingDelims);
		else if (pendingHeader && !(closesPendingHeader
			&& tokens.size() == 1 && tokens.first() == QLatin1String(";")))
			// 只有真正孤立的 `;` 行（如 `module foo\n;`）不额外缩进；
			// `; assign ...` 这类同一行还有内容的，仍按语句缩进。
			level += 1;
		level += extra;
		level += caseExtra;

		// 本行是否是某个单语句帧的第一行体；带 begin 的体把块归属到该帧。
		bool bodyStartLine = false;
		int lineBlockOwner = -1;
		int elseFrame = -1;
		bool lineBlockClosedInline = false;
		const bool lineHasBlock = hasBlockOpenerToken(tokens);
		if (!commentOnly && leadingStruct == 0 && startDelimiterDepth == 0) {
			if (control.isElse) {
				if (!singleFrames.isEmpty() && singleFrames.last().bodyDone
					&& singleFrames.last().isIf && !singleFrames.last().hasElse)
					elseFrame = singleFrames.size() - 1;
				else
					elseFrame = singleFrames.size(); // 行尾新建；else 语句本身仍按当前层级
				if (lineHasBlock)
					lineBlockOwner = elseFrame;
			} else if (!singleFrames.isEmpty()) {
				SingleBodyFrame &top = singleFrames.last();
				if (!top.bodyDone && !top.inBlock && !top.bodyStarted) {
					bodyStartLine = true;
					if (lineHasBlock)
						lineBlockOwner = singleFrames.size() - 1;
				}
			}
		}

		int openers = 0;
		int closers = 0;
		int blockOwnerToAssign = lineBlockOwner;
		for (int i = 0; i < tokens.size(); ++i) {
			const QString token = tokens.at(i).toLower();
			if (structuralClosers().contains(token)) {
				++closers;
				// 块体闭合：标记归属它的单语句帧已经完成。
				if (!blockOwners.isEmpty()) {
					const int owner = blockOwners.takeLast();
					if (owner >= 0 && owner == lineBlockOwner)
						lineBlockClosedInline = true;
					if (owner >= 0 && owner < singleFrames.size()) {
						singleFrames[owner].bodyDone = true;
						singleFrames[owner].bodyStarted = true;
						singleFrames[owner].inBlock = false;
					}
				}
				continue;
			}
			if (blockOpeners().contains(token)) {
				// disable fork; / wait fork; 中的 fork 不是块开始。
				if (token == QLatin1String("fork") && i > 0
					&& (tokens.at(i - 1).compare(QLatin1String("disable"),
						Qt::CaseInsensitive) == 0
						|| tokens.at(i - 1).compare(QLatin1String("wait"),
							Qt::CaseInsensitive) == 0))
					continue;
				++openers;
				blockOwners.append(blockOwnerToAssign);
				blockOwnerToAssign = -1;
			}
		}

		bool headerOpener = false;
		bool headerClosedOnLine = false;
		if (!tokens.isEmpty() && !skippedHeaderPrefixes().contains(tokens.first().toLower())) {
			int index = 0;
			while (index < tokens.size()
				&& headerModifiers().contains(tokens.at(index).toLower()))
				++index;
			QString head = index < tokens.size() ? tokens.at(index).toLower() : QString();
			// virtual interface foo vif; 是变量声明，不是 interface 块。
			if (head == QLatin1String("interface") && index > 0)
				head.clear();
			// interface class 由 endclass 收尾，按 class 计一层。
			if (head == QLatin1String("interface") && index + 1 < tokens.size()
				&& tokens.at(index + 1).compare(QLatin1String("class"),
					Qt::CaseInsensitive) == 0)
				head = QStringLiteral("class");
			if (headerKeywords().contains(head)) {
				headerOpener = true;
				headerClosedOnLine = hasTopLevelSemicolon(tokens, startDelimiterDepth);
			}
		}

		if (headerOpener) {
			if (headerClosedOnLine) {
				++openers;
			} else if (!pendingHeader) {
				pendingHeader = true;
				++pendingHeaderOpeners;
			}
		}

		const bool instanceStart = startDelimiterDepth == 0 && !headerOpener
			&& looksLikeInstanceStart(tokens, trimmedRight);

		int newDepth = depth - closers + openers;
		if (closesPendingHeader) {
			newDepth += pendingHeaderOpeners;
			pendingHeader = false;
			pendingHeaderOpeners = 0;
		}
		depth = std::max(0, newDepth);
		delimiterDepth = std::max(0, startDelimiterDepth + delimiterDelta(tokens));
		if (instanceStart) {
			instanceStatement = true;
			instancePortListSeen = instancePortListOpenedOnLine(trimmedRight);
			instanceParameterColumn = -1;
		}
		if (instanceStatement && !instanceStart) {
			if (!instancePortListSeen && startDelimiterDepth == 0
				&& tokens.size() >= 2 && isIdentifierToken(tokens.at(0))
				&& tokens.at(1) == QLatin1String("(")) {
				// 参数块之后的实例名行：`i_div_cal_stepx (`，端口表从这里开始。
				instancePortListSeen = true;
			} else if (!instancePortListSeen && startDelimiterDepth == 0 && !commentOnly) {
				// 参数块已闭合却没等到实例名行：不把实例对齐语境带给后面的普通语句。
				instanceStatement = false;
				instancePortListSeen = true;
			}
		}
		// `) 实例名 (`：参数块收尾行带着端口表，用户偏好的紧凑风格把端口表缩进到
		// 参数列（不是端口括号后一列），参数收尾行本身保持实例语句的缩进。
		const bool paramCloserWithName = instanceStatement && !instancePortListSeen
			&& instanceParameterColumn > 0 && tokens.size() > 1
			&& tokens.first() == QLatin1String(")")
			&& tokens.contains(QLatin1String("("));
		if (instanceStatement && delimiterDepth == 0
			&& (instancePortListSeen || paramCloserWithName)) {
			instanceStatement = false;
			instancePortListSeen = true;
			instanceParameterColumn = -1;
		}
		QString prefix = indentText(level, indentWidth, useTabs);
		if (!alignFrames.isEmpty() && alignFrames.last().aligning && !paramCloserWithName) {
			// 续行对齐到开括号后一列；`);`/`},` 这类收尾行对齐到开括号本身。
			// 收尾判定看原文本首字符（字符串字面量被 tokenizer 丢掉后，
			// `"%s"},` 的 tokens 会以 `}` 开头，不能据此误判为收尾行）。
			const QChar firstChar = trimmedRight.isEmpty() ? QChar() : trimmedRight.at(0);
			const bool startsWithCloser = firstChar == QLatin1Char(')')
				|| firstChar == QLatin1Char('}') || firstChar == QLatin1Char(']');
			const int closerTarget = alignFrames.last().closerColumn >= 0
				? alignFrames.last().closerColumn : alignFrames.last().openerColumn;
			prefix = alignmentPrefix(startsWithCloser
				? closerTarget : alignFrames.last().openerColumn + 1,
				level, indentWidth, useTabs);
		}
		QString formatted = prefix + trimmedRight;
		// 维护对齐栈：按行内括号顺序入栈/出栈；非括号下标只起隔断作用。
		const int shift = prefix.size() - leadingChars;
		bool portOpenerPending = paramCloserWithName;
		for (const QPair<int, QChar> &delimiter : delimiters) {
			const QChar ch = delimiter.second;
			if (ch == QLatin1Char(')') || ch == QLatin1Char('}')
				|| ch == QLatin1Char(']')) {
				if (!alignFrames.isEmpty())
					alignFrames.removeLast();
				continue;
			}
			AlignFrame frame;
			if (portOpenerPending && ch == QLatin1Char('(')) {
				// 端口表与参数表共用续行列：行首右括号所在的参数列。
				frame.aligning = true;
				frame.openerColumn = instanceParameterColumn - 1;
				frame.closerColumn = instanceParameterColumn;
				portOpenerPending = false;
				instancePortListSeen = true;
				alignFrames.append(frame);
				continue;
			}
			frame.openerColumn = visualColumn(formatted, delimiter.first + shift, indentWidth);
			if (ch == QLatin1Char('(')) {
				// 跨行实参/条件对齐到左括号后一列（与端口表同一条列对齐规则）。
				frame.aligning = true;
			} else if (ch == QLatin1Char('{')) {
				// 拼接/复制/赋值模式等表达式列表按花括号列对齐；
				// constraint/struct/coverpoint 的语句块不参与，行首 `{` 只在列表续行里继承外层。
				const bool atLineStart = original.left(delimiter.first).trimmed().isEmpty();
				const bool outerAligning = !alignFrames.isEmpty()
					&& alignFrames.last().aligning;
				const QString head = tokens.isEmpty() ? QString() : tokens.first().toLower();
				frame.aligning = atLineStart ? outerAligning
					: braceOpensList(original, delimiter.first, head);
			}
			if (instanceStart && !instancePortListSeen && instanceParameterColumn < 0
				&& ch == QLatin1Char('('))
				instanceParameterColumn = frame.openerColumn + 1;
			alignFrames.append(frame);
		}
		// 与括号深度保持同步：注释/指令行不参与入栈时也不会留下过期对齐帧。
		while (alignFrames.size() > delimiterDepth)
			alignFrames.removeLast();
		// 允许行首是注释：trimmedRight 已去掉原缩进，只保留内容。
		output << formatted;
		QString comparable = original;
		if (comparable.endsWith(QLatin1Char('\r')))
			comparable.chop(1);
		if (formatted != comparable)
			++result.changedLines;

		if (commentOnly)
			continue;
		const bool balanced = startDelimiterDepth + delimiterDelta(tokens) == 0;
		// 宏调用（如 `uvm_info(...)）常不带分号，括号配平即视为语句结束。
		const bool completed = hasTopLevelSemicolon(tokens, startDelimiterDepth)
			|| (!macroName.isEmpty() && balanced);
		if (control.isElse) {
			if (elseFrame == singleFrames.size()) {
				SingleBodyFrame frame;
				frame.level = level;
				singleFrames.append(frame);
			}
			SingleBodyFrame &frame = singleFrames[elseFrame];
			frame.level = level;
			frame.isIf = control.isIf;
			frame.hasElse = !control.isIf;
			frame.bodyDone = false;
			frame.macroContinuation = false;
			frame.blockAddsIndent = !lineHasBlock;
			if (lineHasBlock) {
				frame.bodyStarted = true;
				frame.inBlock = !lineBlockClosedInline;
				if (lineBlockClosedInline)
					frame.bodyDone = true;
			} else if (!control.headerOnly) {
				frame.bodyStarted = true;
				frame.bodyDone = completed;
			} else {
				frame.bodyStarted = false;
				frame.inBlock = false;
			}
		} else if (control.headerOnly) {
			if (bodyStartLine && !singleFrames.isEmpty())
				singleFrames.last().bodyStarted = true;
			SingleBodyFrame frame;
			frame.level = level;
			frame.isIf = control.isIf;
			singleFrames.append(frame);
		} else if (bodyStartLine) {
			SingleBodyFrame &top = singleFrames.last();
			top.bodyStarted = true;
			if (lineHasBlock) {
				top.blockAddsIndent = true;
				if (!top.bodyDone)
					top.inBlock = true;
			} else if (!macroName.isEmpty() && !balanced) {
				top.macroContinuation = true;
			} else {
				top.bodyDone = completed;
			}
		} else if (!singleFrames.isEmpty()) {
			SingleBodyFrame &top = singleFrames.last();
			if (top.bodyStarted && !top.inBlock && !top.bodyDone) {
				if (top.macroContinuation) {
					if (balanced) {
						top.macroContinuation = false;
						top.bodyDone = true;
					}
				} else if (completed) {
					top.bodyDone = true;
				}
			}
		}
		if (labelLine && !caseItemFrames.isEmpty())
			caseItemFrames.last().extra = labelOwnLine;
		for (int i = 0; i < closeExisting && !caseItemFrames.isEmpty(); ++i)
			caseItemFrames.removeLast();
		for (int i = 0; i < sameLineCases; ++i) {
			CaseItemFrame frame;
			frame.bodyDepth = depth - (sameLineCases - 1 - i);
			caseItemFrames.append(frame);
		}
	}

	alignInstancePortColumns(output, indentWidth);
	alignDeclarationColumns(output, indentWidth);
	alignAssignmentContinuations(output, indentWidth, useTabs);
	alignParameterBlockColumns(output, indentWidth, useTabs);
	// 列对齐是行内后处理、不增删行；改动行数按最终文本重算。
	result.changedLines = 0;
	for (int i = 0; i < lines.size() && i < output.size(); ++i) {
		QString comparable = lines.at(i);
		if (comparable.endsWith(QLatin1Char('\r')))
			comparable.chop(1);
		if (comparable != output.at(i))
			++result.changedLines;
	}

	result.text = output.join(lineSeparator);
	return result;
}

} // namespace svedit::format
