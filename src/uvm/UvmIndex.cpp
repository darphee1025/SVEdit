#include "uvm/UvmIndex.h"

#include "hdl/HdlStructure.h"
#include "hdl/Preprocessor.h"
#include "project/ProjectIndex.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <atomic>
#include <functional>
#include <limits>
#include <thread>
#include <vector>

namespace svedit::uvm {

namespace {

constexpr int kMaxSourceBytes = 8 * 1024 * 1024;
constexpr int kMaxNodes = 5000;
constexpr int kMaxDepth = 32;

struct Token {
	QString text;
	int offset = 0;
};

struct ClassRange {
	int bodyStartToken = 0;
	int bodyEndToken = 0;
	int nameToken = -1;
};

bool isWordStart(QChar ch) {
	return ch.isLetter() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

bool isWordChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

bool isIdentifier(const Token &token) {
	return !token.text.isEmpty() && isWordStart(token.text.at(0));
}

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
		if (ch.isDigit() || ch == QLatin1Char('\'')) {
			const int start = i;
			++i;
			while (i < text.size() && (isWordChar(text.at(i)) || text.at(i) == QLatin1Char('\'')))
				++i;
			tokens.append({text.mid(start, i - start), start});
			continue;
		}
		if (ch == QLatin1Char(':') && i + 1 < text.size()
			&& text.at(i + 1) == QLatin1Char(':')) {
			tokens.append({QStringLiteral("::"), i});
			i += 2;
			continue;
		}
		tokens.append({QString(ch), i});
		++i;
	}
	return tokens;
}

QVector<int> buildLineStarts(const QString &text) {
	QVector<int> starts{0};
	for (int i = 0; i < text.size(); ++i) {
		if (text.at(i) == QLatin1Char('\n'))
			starts.append(i + 1);
	}
	return starts;
}

int lineAt(const QVector<int> &lineStarts, int offset) {
	const auto it = std::upper_bound(lineStarts.begin(), lineStarts.end(), offset);
	return static_cast<int>(it - lineStarts.begin()) - 1;
}

int byteColumnAt(const QString &text, const QVector<int> &lineStarts, int offset) {
	const int line = lineAt(lineStarts, offset);
	const int start = lineStarts.value(line, 0);
	return text.mid(start, std::max(0, offset - start)).toUtf8().size();
}

int matchTokenBracket(const QVector<Token> &tokens, int open, const QString &openText,
	const QString &closeText) {
	int depth = 0;
	for (int i = open; i < tokens.size(); ++i) {
		if (tokens.at(i).text == openText) {
			++depth;
		} else if (tokens.at(i).text == closeText) {
			--depth;
			if (depth == 0)
				return i;
		}
	}
	return -1;
}

int matchTokenBracketBackwards(const QVector<Token> &tokens, int close, const QString &openText,
	const QString &closeText) {
	int depth = 0;
	for (int i = close; i >= 0; --i) {
		if (tokens.at(i).text == closeText) {
			++depth;
		} else if (tokens.at(i).text == openText) {
			--depth;
			if (depth == 0)
				return i;
		}
	}
	return -1;
}

int findTopLevelSemicolon(const QVector<Token> &tokens, int from) {
	int depth = 0;
	for (int i = from; i < tokens.size(); ++i) {
		const QString &text = tokens.at(i).text;
		if (text == QLatin1String("(") || text == QLatin1String("[")
			|| text == QLatin1String("{")) {
			++depth;
		} else if (text == QLatin1String(")") || text == QLatin1String("]")
			|| text == QLatin1String("}")) {
			--depth;
		} else if (text == QLatin1String(";") && depth == 0) {
			return i;
		}
	}
	return -1;
}

const QSet<QString> &memberQualifiers() {
	static const QSet<QString> words{QStringLiteral("rand"), QStringLiteral("randc"),
		QStringLiteral("local"), QStringLiteral("protected"), QStringLiteral("static"),
		QStringLiteral("const"), QStringLiteral("var"), QStringLiteral("automatic"),
		QStringLiteral("signed"), QStringLiteral("unsigned"), QStringLiteral("virtual")};
	return words;
}

const QSet<QString> &builtinTypes() {
	static const QSet<QString> words{QStringLiteral("logic"), QStringLiteral("wire"),
		QStringLiteral("reg"), QStringLiteral("bit"), QStringLiteral("byte"),
		QStringLiteral("shortint"), QStringLiteral("int"), QStringLiteral("longint"),
		QStringLiteral("integer"), QStringLiteral("real"), QStringLiteral("realtime"),
		QStringLiteral("shortreal"), QStringLiteral("time"), QStringLiteral("string"),
		QStringLiteral("event"), QStringLiteral("chandle"), QStringLiteral("tri"),
		QStringLiteral("tri0"), QStringLiteral("tri1"), QStringLiteral("uwire"),
		QStringLiteral("wand"), QStringLiteral("wor")};
	return words;
}

const QSet<QString> &memberBlockedWords() {
	static const QSet<QString> words{
		QStringLiteral("function"), QStringLiteral("endfunction"), QStringLiteral("task"),
		QStringLiteral("endtask"), QStringLiteral("class"), QStringLiteral("endclass"),
		QStringLiteral("typedef"), QStringLiteral("import"), QStringLiteral("export"),
		QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("constraint"),
		QStringLiteral("covergroup"), QStringLiteral("endgroup"), QStringLiteral("property"),
		QStringLiteral("endproperty"), QStringLiteral("sequence"), QStringLiteral("endsequence"),
		QStringLiteral("return"), QStringLiteral("if"), QStringLiteral("else"),
		QStringLiteral("for"), QStringLiteral("foreach"), QStringLiteral("while"),
		QStringLiteral("do"), QStringLiteral("case"), QStringLiteral("casex"),
		QStringLiteral("casez"), QStringLiteral("endcase"), QStringLiteral("begin"),
		QStringLiteral("end"), QStringLiteral("assign"), QStringLiteral("initial"),
		QStringLiteral("final"), QStringLiteral("always"), QStringLiteral("always_ff"),
		QStringLiteral("always_comb"), QStringLiteral("always_latch"), QStringLiteral("generate"),
		QStringLiteral("endgenerate"), QStringLiteral("new"), QStringLiteral("super"),
		QStringLiteral("this"), QStringLiteral("null"), QStringLiteral("void"),
		QStringLiteral("clocking"), QStringLiteral("endclocking"), QStringLiteral("modport"),
		QStringLiteral("interface"), QStringLiteral("endinterface"), QStringLiteral("package"),
		QStringLiteral("endpackage"), QStringLiteral("program"), QStringLiteral("endprogram"),
		QStringLiteral("module"), QStringLiteral("endmodule"), QStringLiteral("assert"),
		QStringLiteral("assume"), QStringLiteral("cover"), QStringLiteral("expect"),
		QStringLiteral("wait"), QStringLiteral("disable"), QStringLiteral("fork"),
		QStringLiteral("join"), QStringLiteral("join_any"), QStringLiteral("join_none"),
		QStringLiteral("break"), QStringLiteral("continue"), QStringLiteral("randcase"),
		QStringLiteral("randsequence"), QStringLiteral("with"), QStringLiteral("inside"),
		QStringLiteral("dist"), QStringLiteral("type_id"), QStringLiteral("create"),
		QStringLiteral("create_component"), QStringLiteral("enum"), QStringLiteral("struct"),
		QStringLiteral("union"), QStringLiteral("packed"), QStringLiteral("parameter"),
		QStringLiteral("localparam"), QStringLiteral("default"), QStringLiteral("let")};
	return words;
}

const QSet<QString> &componentBases() {
	static const QSet<QString> words{QStringLiteral("uvm_component"),
		QStringLiteral("uvm_test"), QStringLiteral("uvm_env"), QStringLiteral("uvm_agent"),
		QStringLiteral("uvm_driver"), QStringLiteral("uvm_monitor"),
		QStringLiteral("uvm_scoreboard"), QStringLiteral("uvm_subscriber"),
		QStringLiteral("uvm_sequencer"), QStringLiteral("uvm_sequencer_base"),
		QStringLiteral("uvm_push_sequencer")};
	return words;
}

QString extendsBaseName(const QVector<Token> &tokens, int from, int to) {
	int depth = 0;
	for (int i = from; i < to; ++i) {
		const QString &text = tokens.at(i).text;
		if (text == QLatin1String("(") || text == QLatin1String("[")
			|| text == QLatin1String("{")) {
			++depth;
		} else if (text == QLatin1String(")") || text == QLatin1String("]")
			|| text == QLatin1String("}")) {
			--depth;
		} else if (depth == 0 && text.compare(QLatin1String("extends"), Qt::CaseInsensitive) == 0) {
			int k = i + 1;
			if (k >= to || !isIdentifier(tokens.at(k)))
				return QString();
			QString base = tokens.at(k).text;
			++k;
			while (k + 1 < to && tokens.at(k).text == QLatin1String("::")
				&& isIdentifier(tokens.at(k + 1))) {
				base = tokens.at(k + 1).text;
				k += 2;
			}
			return base;
		}
	}
	return QString();
}

void parseClassDeclarations(const QString &file, const QVector<Token> &tokens,
	const QVector<int> &lineStarts, QVector<UvmClass> &classes,
	QVector<ClassRange> &ranges) {
	struct OpenClass {
		int classIndex = -1;
	};
	QVector<OpenClass> stack;
	for (int i = 0; i < tokens.size(); ++i) {
		const QString lower = tokens.at(i).text.toLower();
		if (lower == QLatin1String("class")) {
			if (i > 0 && tokens.at(i - 1).text.compare(QLatin1String("typedef"),
				Qt::CaseInsensitive) == 0)
				continue;
			if (i + 1 >= tokens.size() || !isIdentifier(tokens.at(i + 1)))
				continue;
			const int semicolon = findTopLevelSemicolon(tokens, i + 2);
			if (semicolon < 0)
				continue;
			if (tokens.at(i + 1).text == QLatin1String("PREFIX"))
				continue;
			UvmClass unit;
			unit.name = tokens.at(i + 1).text;
			unit.line = lineAt(lineStarts, tokens.at(i + 1).offset);
			unit.file = file;
			unit.baseName = extendsBaseName(tokens, i + 2, semicolon);
			classes.append(unit);
			ClassRange range;
			range.bodyStartToken = semicolon + 1;
			range.bodyEndToken = static_cast<int>(tokens.size());
			range.nameToken = i + 1;
			ranges.append(range);
			OpenClass open;
			open.classIndex = static_cast<int>(classes.size()) - 1;
			stack.append(open);
			i = semicolon;
			continue;
		}
		if (lower == QLatin1String("endclass")) {
			if (!stack.isEmpty()) {
				const int classIndex = stack.takeLast().classIndex;
				classes[classIndex].endLine = lineAt(lineStarts, tokens.at(i).offset);
				ranges[classIndex].bodyEndToken = i;
			}
		}
	}
}

/// 收集 package 单位：包装包通常只有 `include/import、不声明类，
/// UVM「文件」视图仍要能列出它们并跳转到 package 行。
void parsePackageDeclarations(const QString &file, const QVector<Token> &tokens,
	const QVector<int> &lineStarts, QVector<UvmPackage> &packages) {
	for (int i = 0; i + 1 < tokens.size(); ++i) {
		if (tokens.at(i).text.compare(QLatin1String("package"), Qt::CaseInsensitive) != 0)
			continue;
		const Token &name = tokens.at(i + 1);
		if (!isIdentifier(name))
			continue;
		UvmPackage unit;
		unit.name = name.text;
		unit.file = file;
		unit.line = lineAt(lineStarts, name.offset);
		packages.append(unit);
		++i;
	}
}

bool isRoutinePrototype(const QVector<Token> &tokens, int index) {
	const int from = std::max(0, index - 4);
	for (int i = from; i < index; ++i) {
		const QString lower = tokens.at(i).text.toLower();
		if (lower == QLatin1String("extern") || lower == QLatin1String("pure"))
			return true;
	}
	return false;
}

int routineNameTokenAt(const QVector<Token> &tokens, int index) {
	int end = index + 1;
	int depth = 0;
	for (; end < tokens.size(); ++end) {
		const QString &text = tokens.at(end).text;
		if (text == QLatin1String("(") && depth == 0)
			break;
		if (text == QLatin1String(";") && depth == 0)
			break;
		if (text == QLatin1String("(") || text == QLatin1String("["))
			++depth;
		else if (text == QLatin1String(")") || text == QLatin1String("]"))
			--depth;
	}
	for (int i = end - 1; i > index; --i) {
		if (isIdentifier(tokens.at(i)))
			return i;
	}
	return -1;
}

QString routineNameAt(const QVector<Token> &tokens, int index) {
	const int nameIndex = routineNameTokenAt(tokens, index);
	return nameIndex >= 0 ? tokens.at(nameIndex).text : QString();
}

void appendMethod(UvmClass &unit, const QVector<Token> &tokens, int keywordIndex,
	const QString &clean, const QVector<int> &lineStarts) {
	const int nameIndex = routineNameTokenAt(tokens, keywordIndex);
	if (nameIndex < 0)
		return;
	Method method;
	method.name = tokens.at(nameIndex).text;
	method.kind = tokens.at(keywordIndex).text.toLower();
	if (method.kind == QLatin1String("function")) {
		static const QSet<QString> ignored{QStringLiteral("virtual"), QStringLiteral("static"),
			QStringLiteral("automatic"), QStringLiteral("local"), QStringLiteral("protected"),
			QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("const"),
			QStringLiteral("signed"), QStringLiteral("unsigned"), QStringLiteral("var")};
		QStringList parts;
		for (int i = keywordIndex + 1; i < nameIndex; ++i) {
			const QString lower = tokens.at(i).text.toLower();
			if (!ignored.contains(lower))
				parts << tokens.at(i).text;
		}
		method.returnType = parts.join(QString());
	}
	method.line = lineAt(lineStarts, tokens.at(nameIndex).offset);
	method.column = byteColumnAt(clean, lineStarts, tokens.at(nameIndex).offset);
	int detailStart = tokens.at(keywordIndex).offset;
	int detailEnd = tokens.at(nameIndex).offset + tokens.at(nameIndex).text.size();
	method.detail = clean.mid(detailStart, detailEnd - detailStart).simplified();
	if (method.detail.size() > 160)
		method.detail = method.detail.left(159) + QStringLiteral("…");

	// 完整签名：连同 function/task 前的修饰符（virtual/protected/static 等）一起取。
	int signatureStartToken = keywordIndex;
	static const QSet<QString> modifiers{QStringLiteral("virtual"), QStringLiteral("static"),
		QStringLiteral("protected"), QStringLiteral("local"), QStringLiteral("pure"),
		QStringLiteral("extern"), QStringLiteral("automatic")};
	while (signatureStartToken > 0
		&& modifiers.contains(tokens.at(signatureStartToken - 1).text.toLower())) {
		--signatureStartToken;
	}
	const int signatureStart = tokens.at(signatureStartToken).offset;
	int signatureEnd = detailEnd;
	for (int i = nameIndex + 1; i < tokens.size(); ++i) {
		const QString &text = tokens.at(i).text;
		if (text == QLatin1String(";")) {
			signatureEnd = tokens.at(i).offset;
			break;
		}
		if (text != QLatin1String("("))
			continue;
		int depth = 0;
		for (int j = i; j < tokens.size(); ++j) {
			const QString &inner = tokens.at(j).text;
			if (inner == QLatin1String("(")) {
				++depth;
			} else if (inner == QLatin1String(")")) {
				if (--depth == 0) {
					signatureEnd = tokens.at(j).offset + 1;
					break;
				}
			}
		}
		break;
	}
	if (signatureEnd > signatureStart) {
		method.signature = clean.mid(signatureStart, signatureEnd - signatureStart).simplified();
		if (method.signature.size() > 200)
			method.signature = method.signature.left(199) + QStringLiteral("…");
	}
	unit.methods.append(method);
}

int skipKeywordBlock(const QVector<Token> &tokens, int index, int endToken) {
	const QString lower = tokens.at(index).text.toLower();
	if (lower == QLatin1String("constraint")) {
		int open = -1;
		for (int i = index + 1; i < endToken; ++i) {
			if (tokens.at(i).text == QLatin1String("{")) {
				open = i;
				break;
			}
			if (tokens.at(i).text == QLatin1String(";"))
				return i;
		}
		if (open < 0)
			return -1;
		return matchTokenBracket(tokens, open, QStringLiteral("{"), QStringLiteral("}"));
	}
	QString endWord;
	if (lower == QLatin1String("covergroup"))
		endWord = QStringLiteral("endgroup");
	else if (lower == QLatin1String("property"))
		endWord = QStringLiteral("endproperty");
	else if (lower == QLatin1String("sequence"))
		endWord = QStringLiteral("endsequence");
	else if (lower == QLatin1String("clocking"))
		endWord = QStringLiteral("endclocking");
	if (endWord.isEmpty())
		return -1;
	for (int i = index + 1; i < endToken; ++i) {
		if (tokens.at(i).text.compare(endWord, Qt::CaseInsensitive) == 0)
			return i;
	}
	return -1;
}

void parseMemberStatement(UvmClass &unit, const QString &clean,
	const QVector<int> &lineStarts, int start, int end) {
	if (start < 0 || end <= start || end > clean.size())
		return;
	const QString statement = clean.mid(start, end - start);
	const QVector<Token> tokens = tokenize(statement);
	if (tokens.isEmpty())
		return;

	int p = 0;
	const int count = tokens.size();
	while (p < count && memberQualifiers().contains(tokens.at(p).text.toLower()))
		++p;
	if (p >= count)
		return;
	if (tokens.at(p).text.compare(QLatin1String("interface"), Qt::CaseInsensitive) == 0
		&& p + 1 < count && isIdentifier(tokens.at(p + 1)))
		++p;
	// 类型本身是宏（`BUS_if dut_if）：反引号是独立 token，跳过它并保留宏名前缀。
	QString typePrefix;
	if (p + 1 < count && tokens.at(p).text == QLatin1String("`")
		&& isIdentifier(tokens.at(p + 1))) {
		typePrefix = QStringLiteral("`");
		++p;
	}
	if (p >= count || !isIdentifier(tokens.at(p)))
		return;
	if (memberBlockedWords().contains(tokens.at(p).text.toLower()))
		return;

	const int typeStart = p;
	QString typeName = tokens.at(p).text;
	++p;
	while (p + 1 < count && tokens.at(p).text == QLatin1String("::")
		&& isIdentifier(tokens.at(p + 1))) {
		typeName = tokens.at(p + 1).text;
		p += 2;
	}
	int typeEnd = p - 1;
	if (p < count && tokens.at(p).text == QLatin1String("#")) {
		if (p + 1 >= count || tokens.at(p + 1).text != QLatin1String("("))
			return;
		const int close = matchTokenBracket(tokens, p + 1, QStringLiteral("("),
			QStringLiteral(")"));
		if (close < 0)
			return;
		p = close + 1;
		typeEnd = close;
	}
	while (p < count && memberQualifiers().contains(tokens.at(p).text.toLower()))
		++p;
	while (p < count && tokens.at(p).text == QLatin1String("[")) {
		const int close = matchTokenBracket(tokens, p, QStringLiteral("["), QStringLiteral("]"));
		if (close < 0)
			return;
		p = close + 1;
	}
	if (p >= count || !isIdentifier(tokens.at(p)))
		return;

	QString typeDisplay = typePrefix;
	for (int i = typeStart; i <= typeEnd && i < count; ++i)
		typeDisplay += tokens.at(i).text;

	while (p < count) {
		if (!isIdentifier(tokens.at(p)))
			return;
		Member member;
		member.name = tokens.at(p).text;
		member.type = typeDisplay;
		member.typeName = typeName;
		member.file = unit.file;
		const int absolute = start + tokens.at(p).offset;
		member.line = lineAt(lineStarts, absolute);
		member.column = byteColumnAt(clean, lineStarts, absolute);
		unit.members.append(member);
		++p;
		while (p < count && tokens.at(p).text == QLatin1String("[")) {
			const int close = matchTokenBracket(tokens, p, QStringLiteral("["),
				QStringLiteral("]"));
			if (close < 0)
				return;
			p = close + 1;
		}
		if (p < count && tokens.at(p).text == QLatin1String("=")) {
			int depth = 0;
			++p;
			while (p < count) {
				const QString &text = tokens.at(p).text;
				if (text == QLatin1String("(") || text == QLatin1String("[")
					|| text == QLatin1String("{")) {
					++depth;
				} else if (text == QLatin1String(")") || text == QLatin1String("]")
					|| text == QLatin1String("}")) {
					--depth;
				} else if (text == QLatin1String(",") && depth == 0) {
					break;
				}
				++p;
			}
		}
		if (p < count && tokens.at(p).text == QLatin1String(",")) {
			++p;
			continue;
		}
		break;
	}
}

void addGeneratedMethod(UvmClass &unit, const QString &name) {
	if (!unit.generatedMethods.contains(name))
		unit.generatedMethods.append(name);
}

void rememberMacroMethods(UvmClass &unit, const QString &macroName) {
	const QString lower = macroName.toLower();
	if (lower.startsWith(QLatin1String("uvm_component_utils"))
		|| lower.startsWith(QLatin1String("uvm_object_utils"))) {
		addGeneratedMethod(unit, QStringLiteral("get_type_name"));
		addGeneratedMethod(unit, QStringLiteral("get_type"));
		addGeneratedMethod(unit, QStringLiteral("get_object_type"));
		addGeneratedMethod(unit, QStringLiteral("create"));
	}
	if (lower == QLatin1String("uvm_type_name_decl"))
		addGeneratedMethod(unit, QStringLiteral("get_type_name"));
	if (lower.startsWith(QLatin1String("uvm_field_"))) {
		for (const QString &name : {QStringLiteral("do_copy"), QStringLiteral("do_compare"),
			QStringLiteral("do_print"), QStringLiteral("do_record"),
			QStringLiteral("do_pack"), QStringLiteral("do_unpack")})
			addGeneratedMethod(unit, name);
	}
}

void parseClassMembers(UvmClass &unit, const QVector<Token> &tokens, const ClassRange &range,
	const QString &clean, const QVector<int> &lineStarts) {
	if (range.bodyStartToken >= range.bodyEndToken || range.bodyStartToken >= tokens.size())
		return;
	int routineDepth = 0;
	int nestedClassDepth = 0;
	int statementStart = tokens.at(range.bodyStartToken).offset;
	for (int i = range.bodyStartToken; i < range.bodyEndToken && i < tokens.size(); ++i) {
		const QString lower = tokens.at(i).text.toLower();
		if (lower == QLatin1String("class")
			&& !(i > 0 && tokens.at(i - 1).text.compare(QLatin1String("typedef"),
				Qt::CaseInsensitive) == 0)) {
			++nestedClassDepth;
			continue;
		}
		if (nestedClassDepth > 0) {
			if (lower == QLatin1String("endclass")) {
				--nestedClassDepth;
				if (nestedClassDepth == 0)
					statementStart = tokens.at(i).offset + tokens.at(i).text.size();
			}
			continue;
		}
		// UVM 的 `uvm_component_utils(...) 等宏没有分号；若不在这里截断，
		// 宏后面的第一个成员会和宏拼成一条语句而被漏掉。
		// 例外：`protected virtual `MY_IF dut_if;` 里的反引号是**类型名宏**，
		// 宏名后紧跟成员名，不能整行当宏调用跳过。
		if (tokens.at(i).text == QLatin1String("`")) {
			bool qualifiersOnly = true;
			int qualifierCount = 0;
			for (int q = i - 1; q >= 0 && tokens.at(q).offset >= statementStart; --q) {
				if (!memberQualifiers().contains(tokens.at(q).text.toLower())) {
					qualifiersOnly = false;
					break;
				}
				++qualifierCount;
			}
			const bool macroType = qualifiersOnly && qualifierCount > 0
				&& i + 2 < range.bodyEndToken && isIdentifier(tokens.at(i + 2));
			if (!macroType) {
				if (i + 1 < range.bodyEndToken)
					rememberMacroMethods(unit, tokens.at(i + 1).text);
				int close = -1;
				if (i + 2 < range.bodyEndToken && tokens.at(i + 2).text == QLatin1String("(")) {
					close = matchTokenBracket(tokens, i + 2, QStringLiteral("("),
						QStringLiteral(")"));
				}
				if (close >= 0 && close < range.bodyEndToken) {
					i = close;
					statementStart = tokens.at(i).offset + tokens.at(i).text.size();
				} else {
					const int newline = clean.indexOf(QLatin1Char('\n'), tokens.at(i).offset);
					if (newline < 0)
						break;
					int last = i;
					while (last + 1 < range.bodyEndToken
						&& tokens.at(last + 1).offset < newline)
						++last;
					i = last;
					statementStart = newline + 1;
				}
				continue;
			}
		}
		if (routineDepth > 0) {
			if (lower == QLatin1String("function") || lower == QLatin1String("task")) {
				++routineDepth;
			} else if (lower == QLatin1String("endfunction") || lower == QLatin1String("endtask")) {
				--routineDepth;
				if (routineDepth == 0)
					statementStart = tokens.at(i).offset + tokens.at(i).text.size();
			}
			continue;
		}
		if (lower == QLatin1String("function") || lower == QLatin1String("task")) {
			if (isRoutinePrototype(tokens, i)) {
				appendMethod(unit, tokens, i, clean, lineStarts);
				const int semicolon = findTopLevelSemicolon(tokens, i + 1);
				if (semicolon < 0)
					break;
				i = semicolon;
				statementStart = tokens.at(i).offset + 1;
				continue;
			}
			appendMethod(unit, tokens, i, clean, lineStarts);
			++routineDepth;
			statementStart = tokens.at(i).offset + tokens.at(i).text.size();
			continue;
		}
		if (lower == QLatin1String("constraint") || lower == QLatin1String("covergroup")
			|| lower == QLatin1String("property") || lower == QLatin1String("sequence")
			|| lower == QLatin1String("clocking")) {
			const int end = skipKeywordBlock(tokens, i, range.bodyEndToken);
			if (end < 0)
				break;
			i = end;
			statementStart = tokens.at(i).offset + tokens.at(i).text.size();
			continue;
		}
		if (lower == QLatin1String("typedef")) {
			const int semicolon = findTopLevelSemicolon(tokens, i + 1);
			if (semicolon < 0)
				break;
			i = semicolon;
			statementStart = tokens.at(i).offset + 1;
			continue;
		}
		if (tokens.at(i).text == QLatin1String(";")) {
			parseMemberStatement(unit, clean, lineStarts, statementStart, tokens.at(i).offset);
			statementStart = tokens.at(i).offset + 1;
		}
	}
}

QString readStringLiteral(const QString &text, int position, int limit) {
	if (position < 0 || position >= text.size() || position >= limit
		|| text.at(position) != QLatin1Char('"'))
		return QString();
	QString value;
	bool escaped = false;
	for (int i = position + 1; i < text.size() && i < limit; ++i) {
		const QChar ch = text.at(i);
		if (escaped) {
			value += ch;
			escaped = false;
			continue;
		}
		if (ch == QLatin1Char('\\')) {
			escaped = true;
			continue;
		}
		if (ch == QLatin1Char('"'))
			return value;
		value += ch;
	}
	return QString();
}

int findTopLevelComma(const QVector<Token> &tokens, int from, int to) {
	int depth = 0;
	for (int i = from; i < to; ++i) {
		const QString &text = tokens.at(i).text;
		if (text == QLatin1String("(") || text == QLatin1String("[")
			|| text == QLatin1String("{")) {
			++depth;
		} else if (text == QLatin1String(")") || text == QLatin1String("]")
			|| text == QLatin1String("}")) {
			--depth;
		} else if (text == QLatin1String(",") && depth == 0) {
			return i;
		}
	}
	return -1;
}

void parseClassCreates(UvmClass &unit, const QVector<Token> &tokens, const ClassRange &range,
	const QString &text, const QString &clean, const QVector<int> &lineStarts) {
	if (range.bodyStartToken >= range.bodyEndToken || range.bodyStartToken >= tokens.size())
		return;
	int nestedClassDepth = 0;
	QStringList routines;
	for (int i = range.bodyStartToken; i < range.bodyEndToken && i < tokens.size(); ++i) {
		const QString lower = tokens.at(i).text.toLower();
		if (lower == QLatin1String("class")
			&& !(i > 0 && tokens.at(i - 1).text.compare(QLatin1String("typedef"),
				Qt::CaseInsensitive) == 0)) {
			++nestedClassDepth;
			continue;
		}
		if (nestedClassDepth > 0) {
			if (lower == QLatin1String("endclass"))
				--nestedClassDepth;
			continue;
		}
		if (lower == QLatin1String("function") || lower == QLatin1String("task")) {
			if (isRoutinePrototype(tokens, i)) {
				const int semicolon = findTopLevelSemicolon(tokens, i + 1);
				if (semicolon < 0)
					break;
				i = semicolon;
				continue;
			}
			routines.append(routineNameAt(tokens, i));
			continue;
		}
		if (lower == QLatin1String("endfunction") || lower == QLatin1String("endtask")) {
			if (!routines.isEmpty())
				routines.removeLast();
			continue;
		}

		QString typeName;
		int callToken = i;
		if (lower == QLatin1String("create") && i + 1 < tokens.size()
			&& tokens.at(i + 1).text == QLatin1String("(") && i >= 4
			&& tokens.at(i - 1).text == QLatin1String("::")
			&& tokens.at(i - 2).text == QLatin1String("type_id")
			&& tokens.at(i - 3).text == QLatin1String("::")) {
			const int typeToken = i - 4;
			if (isIdentifier(tokens.at(typeToken))) {
				typeName = tokens.at(typeToken).text;
			} else if (tokens.at(typeToken).text == QLatin1String(")")) {
				const int open = matchTokenBracketBackwards(tokens, typeToken,
					QStringLiteral("("), QStringLiteral(")"));
				if (open > 1 && tokens.at(open - 1).text == QLatin1String("#")
					&& isIdentifier(tokens.at(open - 2)))
					typeName = tokens.at(open - 2).text;
			}
		} else if (lower == QLatin1String("create_component") && i + 1 < tokens.size()
			&& tokens.at(i + 1).text == QLatin1String("(")) {
			// OVM/UVM 旧式宏；类型从等号左侧句柄的声明推断。
		} else {
			continue;
		}

		const int open = i + 1;
		const int close = matchTokenBracket(tokens, open, QStringLiteral("("),
			QStringLiteral(")"));
		if (close < 0 || close >= range.bodyEndToken)
			continue;

		QString instanceName;
		int namePosition = tokens.at(open).offset + 1;
		while (namePosition < tokens.at(close).offset && text.at(namePosition).isSpace())
			++namePosition;
		if (namePosition < text.size())
			instanceName = readStringLiteral(text, namePosition, tokens.at(close).offset);

		QString receiver;
		int back = callToken - 1;
		int depth = 0;
		while (back > range.bodyStartToken) {
			const QString &token = tokens.at(back).text;
			if (token == QLatin1String(")") || token == QLatin1String("]")
				|| token == QLatin1String("}")) {
				++depth;
			} else if (token == QLatin1String("(") || token == QLatin1String("[")
				|| token == QLatin1String("{")) {
				if (depth == 0)
					break;
				--depth;
			} else if (depth == 0 && token == QLatin1String(";")) {
				break;
			} else if (depth == 0 && token == QLatin1String("=")) {
				if (back - 1 > range.bodyStartToken && isIdentifier(tokens.at(back - 1)))
					receiver = tokens.at(back - 1).text;
				break;
			}
			--back;
		}

		QString parentExpression;
		const int comma = findTopLevelComma(tokens, open + 1, close);
		if (comma >= 0 && comma + 1 < close) {
			if (comma + 2 == close
				&& tokens.at(comma + 1).text.compare(QLatin1String("this"),
					Qt::CaseInsensitive) == 0) {
				parentExpression = QStringLiteral("this");
			} else {
				const int start = tokens.at(comma + 1).offset;
				const int end = tokens.at(close - 1).offset
					+ tokens.at(close - 1).text.size();
				parentExpression = clean.mid(start, end - start).simplified();
			}
		}

		CreateSite site;
		site.instanceName = instanceName;
		site.typeName = typeName;
		site.parentExpression = parentExpression;
		site.receiver = receiver;
		site.method = routines.isEmpty() ? QString() : routines.last();
		site.file = unit.file;
		site.line = lineAt(lineStarts, tokens.at(i).offset);
		site.column = byteColumnAt(clean, lineStarts, tokens.at(i).offset);
		unit.creates.append(site);
		i = close;
	}
}

void scanRunTests(const QString &text, const QVector<Token> &tokens, QStringList &names) {
	for (int i = 0; i + 1 < tokens.size(); ++i) {
		if (tokens.at(i).text.compare(QLatin1String("run_test"), Qt::CaseInsensitive) != 0
			|| tokens.at(i + 1).text != QLatin1String("("))
			continue;
		int position = tokens.at(i + 1).offset + 1;
		while (position < text.size() && text.at(position).isSpace())
			++position;
		const QString name = readStringLiteral(text, position, text.size());
		if (!name.isEmpty() && !names.contains(name))
			names.append(name);
	}
}

MemberKind classifyType(const QString &typeName, const QHash<QString, bool> &knownClasses,
	const QHash<QString, bool> &componentClasses) {
	const QString lower = typeName.toLower();
	if (lower.contains(QLatin1String("fifo"))
		&& (lower.startsWith(QLatin1String("uvm_")) || lower.endsWith(QLatin1String("fifo"))))
		return MemberKind::Fifo;
	if (lower.endsWith(QLatin1String("port")) || lower.endsWith(QLatin1String("export"))
		|| lower.endsWith(QLatin1String("imp"))
		|| (lower.startsWith(QLatin1String("uvm_")) && lower.contains(QLatin1String("port"))))
		return MemberKind::Port;
	if (knownClasses.contains(typeName))
		return componentClasses.value(typeName) ? MemberKind::Component : MemberKind::Object;
	if (builtinTypes().contains(lower))
		return MemberKind::Data;
	if (lower.startsWith(QLatin1String("uvm_")))
		return MemberKind::Object;
	return MemberKind::Object;
}

/// 单文件 UVM 解析（并行安全）：读文件 → 预处理 → 扫描 run_test / 类 / package。
/// 只做纯计算；告警与重复判定按文件顺序在主循环合并。
struct MethodDefinition {
	QString className;
	QString methodName;
	QString kind;
	QString file;
	int line = 0;
	int column = 0;
};

/// 收集类外定义：`function/task 类名::方法(...)`（$unit 或 package 作用域）。
/// 与 HdlStructure 的文件级扫描同口径：跳过 typedef/import/export 与宏行里的 function 文本。
void scanMethodDefinitions(const QString &file, const QVector<Token> &tokens,
	const QVector<int> &lineStarts, const QString &clean, const QVector<ClassRange> &ranges,
	QVector<MethodDefinition> &out) {
	int statementStart = 0;
	int routineDepth = 0;
	for (int i = 0; i < tokens.size(); ++i) {
		bool inClass = false;
		for (const ClassRange &range : ranges) {
			if (i >= range.bodyStartToken && i <= range.bodyEndToken) {
				inClass = true;
				break;
			}
		}
		if (inClass)
			continue;
		const QString lower = tokens.at(i).text.toLower();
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
		const int keywordLine = lineAt(lineStarts, tokens.at(i).offset);
		int cursor = lineStarts.value(keywordLine);
		while (cursor < clean.size() && clean.at(cursor) != QLatin1Char('\n')
			&& clean.at(cursor).isSpace())
			++cursor;
		if (cursor < clean.size() && clean.at(cursor) == QLatin1Char('`'))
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
		routineDepth = 1; // 不管有没有类名作用域，先跳过函数体
		int nameIndex = close - 1;
		while (nameIndex > i && !isIdentifier(tokens.at(nameIndex)))
			--nameIndex;
		// 必须是 类名::方法（本分词器把 :: 合成一个 token）。
		if (nameIndex <= i || nameIndex - 2 <= i
			|| tokens.at(nameIndex - 1).text != QLatin1String("::")
			|| !isIdentifier(tokens.at(nameIndex - 2)))
			continue;
		MethodDefinition def;
		def.className = tokens.at(nameIndex - 2).text;
		def.methodName = tokens.at(nameIndex).text;
		def.kind = lower;
		def.file = file;
		def.line = lineAt(lineStarts, tokens.at(nameIndex).offset);
		def.column = byteColumnAt(clean, lineStarts, tokens.at(nameIndex).offset);
		out.append(def);
	}
}

struct UvmFileParse {
	bool readable = false;
	bool missing = false;
	bool tooLarge = false;
	QString readError;
	hdl::PreprocessResult pre;
	QVector<UvmClass> classes;
	QVector<UvmPackage> packages;
	QVector<MethodDefinition> definitions;
	QStringList runTests;
	QVector<QPair<QString, int>> unterminated; // 类名与行号
};

UvmFileParse parseUvmFile(const QString &file, const hdl::PreprocessOptions &baseOptions,
	const QStringList &includeDirs, const QHash<QString, QString> *fileShadows,
	const project::ProjectIndex *macroSource) {
	UvmFileParse out;
	// 复用项目索引算出的影子：跳过读文件与预处理（影子由同一组宏/include 求值，
	// 行号与原文一致）；预处理告警已在项目提示里，UVM 诊断不再重复。
	bool haveShadow = false;
	if (fileShadows) {
		const auto shadow = fileShadows->constFind(file);
		if (shadow != fileShadows->constEnd() && !shadow.value().isEmpty()) {
			out.readable = true;
			out.pre.shadow = shadow.value();
			haveShadow = true;
		}
	}
	if (!haveShadow) {
		if (!QFileInfo(file).isFile()) {
			out.missing = true;
			return out;
		}
		QFile input(file);
		if (!input.open(QIODevice::ReadOnly)) {
			out.readError = input.errorString();
			return out;
		}
		const QByteArray data = input.readAll();
		if (data.size() > kMaxSourceBytes) {
			out.tooLarge = true;
			return out;
		}
		out.readable = true;
		hdl::PreprocessOptions options = baseOptions;
		options.file = file;
		options.includeDirs = includeDirs;
		options.followIncludes = true;
		if (macroSource)
			options.predefined = macroSource->inheritInto(options.predefined, file);
		out.pre = hdl::preprocess(QString::fromUtf8(data), options);
	}
	const QString analyzed = out.pre.shadow;
	const QString clean = hdl::sanitizeHdl(analyzed);
	const QVector<Token> tokens = tokenize(clean);
	const QVector<int> lineStarts = buildLineStarts(clean);
	scanRunTests(analyzed, tokens, out.runTests);
	QVector<ClassRange> ranges;
	parseClassDeclarations(file, tokens, lineStarts, out.classes, ranges);
	parsePackageDeclarations(file, tokens, lineStarts, out.packages);
	for (int i = 0; i < out.classes.size(); ++i) {
		parseClassMembers(out.classes[i], tokens, ranges.at(i), clean, lineStarts);
		parseClassCreates(out.classes[i], tokens, ranges.at(i), analyzed, clean,
			lineStarts);
		if (out.classes.at(i).endLine < 0)
			out.unterminated.append({out.classes.at(i).name, out.classes.at(i).line});
	}
	scanMethodDefinitions(file, tokens, lineStarts, clean, ranges, out.definitions);
	return out;
}

} // namespace

QString memberKindLabel(MemberKind kind) {
	switch (kind) {
	case MemberKind::Port:
		return QStringLiteral("端口");
	case MemberKind::Fifo:
		return QStringLiteral("FIFO");
	case MemberKind::Component:
		return QStringLiteral("子组件");
	case MemberKind::Object:
		return QStringLiteral("对象/句柄");
	case MemberKind::Data:
		return QStringLiteral("数据");
	case MemberKind::Other:
		break;
	}
	return QStringLiteral("其他");
}

void UvmIndex::clear() {
	m_classes.clear();
	m_packages.clear();
	m_roots.clear();
	m_runTests.clear();
	m_warnings.clear();
	m_diagnostics.clear();
	m_warningSet.clear();
	m_firstClass.clear();
	m_componentClassCount = 0;
	m_testClassCount = 0;
	m_nodeCount = 0;
	m_unresolvedCount = 0;
	m_truncated = false;
}

void UvmIndex::addWarning(const QString &warning) {
	addDiagnostic(UvmDiagnostic::Severity::Warning, warning, QString(), -1, 0);
}

void UvmIndex::addWarning(const QString &warning, const QString &file, int line, int column) {
	addDiagnostic(UvmDiagnostic::Severity::Warning, warning, file, line, column);
}

void UvmIndex::addError(const QString &message, const QString &file, int line, int column) {
	addDiagnostic(UvmDiagnostic::Severity::Error, message, file, line, column);
}

void UvmIndex::addDiagnostic(UvmDiagnostic::Severity severity, const QString &message,
	const QString &file, int line, int column) {
	if (message.isEmpty() || m_warningSet.contains(message))
		return;
	m_warningSet.insert(message);
	m_warnings.append(message);
	UvmDiagnostic diagnostic;
	diagnostic.severity = severity;
	diagnostic.message = message;
	diagnostic.file = file;
	diagnostic.line = line;
	diagnostic.column = column;
	m_diagnostics.append(diagnostic);
}

bool UvmIndex::build(const project::ResolvedProject &project, bool evaluateConditionals,
	const project::ProgressCallback &progress, int threads,
	const QHash<QString, QString> *fileShadows,
	const project::ProjectIndex *macroSource) {
	clear();
	QSet<QString> missing;
	for (const QString &path : project.missingFiles)
		missing.insert(path);

	hdl::PreprocessOptions preprocessOptions;
	preprocessOptions.predefined = hdl::projectMacros(project.defines);
	preprocessOptions.evaluate = evaluateConditionals;
	QVector<MethodDefinition> methodDefinitions;

	const int threadCount = std::max(1, threads);
	const int chunkSize = std::max(16, threadCount * 4);
	const int fileCount = project.files.size();
	for (int start = 0; start < fileCount; start += chunkSize) {
		const int count = std::min(chunkSize, fileCount - start);
		if (progress
			&& !progress(QStringLiteral("正在分析 UVM：%1")
				.arg(QFileInfo(project.files.at(start)).fileName()), start, fileCount))
			return false;
		QVector<UvmFileParse> results(count);
		if (threadCount <= 1 || count == 1) {
			for (int i = 0; i < count; ++i) {
				results[i] = parseUvmFile(project.files.at(start + i), preprocessOptions,
					project.includeDirs, fileShadows, macroSource);
			}
		} else {
			std::atomic<int> next{0};
			const int workers = std::min(threadCount, count);
			std::vector<std::thread> pool;
			pool.reserve(workers);
			for (int worker = 0; worker < workers; ++worker) {
				pool.emplace_back([&] {
					for (;;) {
						const int index = next.fetch_add(1);
						if (index >= count)
							return;
						results[index] = parseUvmFile(project.files.at(start + index),
							preprocessOptions, project.includeDirs, fileShadows, macroSource);
					}
				});
			}
			for (std::thread &thread : pool)
				thread.join();
		}
		for (int i = 0; i < count; ++i) {
			const QString &file = project.files.at(start + i);
			const UvmFileParse &parsed = results.at(i);
			if (parsed.missing)
				continue;
			if (!parsed.readable) {
				if (parsed.tooLarge) {
					addError(QStringLiteral("源文件超过 %1 MiB，已跳过 UVM 解析：%2")
						.arg(kMaxSourceBytes / (1024 * 1024)).arg(file), file, -1);
				} else {
					addError(QStringLiteral("无法读取 UVM 源文件 %1：%2")
						.arg(file, parsed.readError), file, -1);
				}
				continue;
			}
			const hdl::PreprocessResult &pre = parsed.pre;
			for (const QString &warning : pre.warnings) {
				int warningLine = -1;
				static const QRegularExpression linePrefix(
					QStringLiteral("^第\\s*(\\d+)\\s*行\\s*[：:]"));
				const QRegularExpressionMatch match = linePrefix.match(warning);
				if (match.hasMatch())
					warningLine = std::max(0, match.captured(1).toInt() - 1);
				addWarning(QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(), warning),
					file, warningLine);
			}
			for (const UvmClass &unit : parsed.classes)
				m_classes.append(unit);
			for (const UvmPackage &pkg : parsed.packages)
				m_packages.append(pkg);
			for (const QString &name : parsed.runTests) {
				if (!m_runTests.contains(name))
					m_runTests.append(name);
			}
			for (const QPair<QString, int> &unterminated : parsed.unterminated) {
				addWarning(QStringLiteral("class %1 未找到 endclass（结构不完整）")
					.arg(unterminated.first), file, unterminated.second);
			}
			for (const MethodDefinition &def : parsed.definitions)
				methodDefinitions.append(def);
		}
	}

	if (progress && !progress(QStringLiteral("正在整理 UVM 类关系…"),
		project.files.size(), project.files.size()))
		return false;

	const QString uvmRoot = project.config.uvmEnabled && !project.config.uvmHome.isEmpty()
		? QDir(project.config.uvmHome).absolutePath() : QString();
	if (!uvmRoot.isEmpty()) {
		const QString prefix = uvmRoot.endsWith(QLatin1Char('/')) ? uvmRoot : uvmRoot + QLatin1Char('/');
		for (UvmClass &unit : m_classes) {
			if (QFileInfo(unit.file).absoluteFilePath().startsWith(prefix))
				unit.library = true;
		}
		for (UvmPackage &unit : m_packages) {
			if (QFileInfo(unit.file).absoluteFilePath().startsWith(prefix))
				unit.library = true;
		}
	}

	QHash<QString, int> firstClass;
	for (int i = 0; i < m_classes.size(); ++i) {
		const QString &name = m_classes.at(i).name;
		if (!firstClass.contains(name)) {
			firstClass.insert(name, i);
		} else {
			m_classes[i].duplicate = true;
			const int first = firstClass.value(name);
			m_classes[first].duplicate = true;
			if (!(m_classes.at(first).library && m_classes.at(i).library)) {
				addWarning(QStringLiteral("UVM 类 %1 重复定义：%2:%3 与 %4:%5；层次使用第一个")
					.arg(name)
					.arg(QFileInfo(m_classes.at(first).file).fileName())
					.arg(m_classes.at(first).line + 1)
					.arg(QFileInfo(m_classes.at(i).file).fileName())
					.arg(m_classes.at(i).line + 1),
					m_classes.at(i).file, m_classes.at(i).line);
			}
		}
	}

	m_firstClass = firstClass;

	// 类外定义按 类名+方法名 挂回声明；非库类优先、同文件优先，只取第一条定义。
	for (const MethodDefinition &def : methodDefinitions) {
		UvmClass *owner = nullptr;
		for (UvmClass &unit : m_classes) {
			if (unit.name != def.className || unit.library)
				continue;
			if (!owner)
				owner = &unit;
			if (QFileInfo(unit.file).absoluteFilePath()
				== QFileInfo(def.file).absoluteFilePath()) {
				owner = &unit;
				break;
			}
		}
		if (!owner) {
			for (UvmClass &unit : m_classes) {
				if (unit.name == def.className) {
					owner = &unit;
					break;
				}
			}
		}
		if (!owner)
			continue;
		// UVM 库类只读：用户文件里的同名定义不往库类上挂。
		const bool definitionIsLibrary = !uvmRoot.isEmpty()
			&& QFileInfo(def.file).absoluteFilePath().startsWith(
				uvmRoot.endsWith(QLatin1Char('/')) ? uvmRoot
					: uvmRoot + QLatin1Char('/'));
		if (owner->library && !definitionIsLibrary)
			continue;
		Method *target = nullptr;
		for (Method &method : owner->methods) {
			if (method.name != def.methodName)
				continue;
			if (!target)
				target = &method;
			if (method.kind == def.kind) {
				target = &method;
				break;
			}
		}
		if (!target || target->hasDefinition())
			continue;
		target->definitionFile = def.file;
		target->definitionLine = def.line;
		target->definitionColumn = def.column;
	}

	QHash<QString, bool> componentClasses;
	QHash<QString, bool> knownClasses;
	for (int i = 0; i < m_classes.size(); ++i) {
		UvmClass &unit = m_classes[i];
		QSet<QString> seen;
		QString base = unit.baseName;
		bool component = false;
		bool test = false;
		while (!base.isEmpty() && !seen.contains(base)) {
			seen.insert(base);
			if (base == QLatin1String("uvm_test"))
				test = true;
			if (componentBases().contains(base))
				component = true;
			const auto it = firstClass.constFind(base);
			if (it == firstClass.constEnd())
				break;
			base = m_classes.at(it.value()).baseName;
		}
		unit.component = component;
		unit.test = test;
		if (component)
			++m_componentClassCount;
		if (test)
			++m_testClassCount;
		if (!knownClasses.contains(unit.name))
			knownClasses.insert(unit.name, true);
		if (!componentClasses.contains(unit.name))
			componentClasses.insert(unit.name, component);
	}

	for (UvmClass &unit : m_classes) {
		for (CreateSite &site : unit.creates) {
			if (!site.typeName.isEmpty() || site.receiver.isEmpty())
				continue;
			for (const Member &member : unit.members) {
				if (member.name == site.receiver) {
					site.typeName = member.typeName;
					break;
				}
			}
		}
	}
	for (UvmClass &unit : m_classes) {
		for (Member &member : unit.members)
			member.kind = classifyType(member.typeName, knownClasses, componentClasses);
	}

	QSet<QString> createdTypes;
	QSet<QString> baseNames;
	for (const UvmClass &unit : m_classes) {
		if (!unit.baseName.isEmpty())
			baseNames.insert(unit.baseName);
		for (const CreateSite &site : unit.creates) {
			if (!site.typeName.isEmpty())
				createdTypes.insert(site.typeName);
		}
	}

	QVector<int> candidates;
	for (int i = 0; i < m_classes.size(); ++i) {
		if (m_classes.at(i).test && !m_classes.at(i).library)
			candidates.append(i);
	}
	if (candidates.isEmpty()) {
		for (int i = 0; i < m_classes.size(); ++i) {
			const UvmClass &unit = m_classes.at(i);
			if (!unit.library && unit.component && !createdTypes.contains(unit.name)
				&& !baseNames.contains(unit.name))
				candidates.append(i);
		}
	}
	if (candidates.isEmpty()) {
		for (int i = 0; i < m_classes.size(); ++i) {
			if (!m_classes.at(i).library && m_classes.at(i).component)
				candidates.append(i);
		}
	}
	if (candidates.isEmpty()) {
		bool hasUserClass = false;
		for (const UvmClass &unit : m_classes) {
			if (!unit.library) {
				hasUserClass = true;
				break;
			}
		}
		if (hasUserClass)
			addWarning(QStringLiteral("没有识别到用户 UVM 组件根：需要 class … extends uvm_test / uvm_component"));
		return true;
	}
	if (progress && !progress(QStringLiteral("正在构建 UVM 组件层次…"),
		project.files.size(), project.files.size()))
		return false;
	std::stable_sort(candidates.begin(), candidates.end(), [this](int a, int b) {
		const bool runA = m_runTests.contains(m_classes.at(a).name);
		const bool runB = m_runTests.contains(m_classes.at(b).name);
		if (runA != runB)
			return runA;
		return a < b;
	});

	QHash<QString, int> classIndexByName;
	for (int i = 0; i < m_classes.size(); ++i) {
		if (!classIndexByName.contains(m_classes.at(i).name))
			classIndexByName.insert(m_classes.at(i).name, i);
	}

	int externalParentCount = 0;
	QSet<QString> unresolvedInTree;

	std::function<void(int, const QString &, const CreateSite *, QStringList &, int, Node &)>
		buildNode;
	buildNode = [&](int classIndex, const QString &instanceName, const CreateSite *site,
		QStringList &stack, int depth, Node &out) {
		if (m_nodeCount >= kMaxNodes) {
			out.truncated = true;
			m_truncated = true;
			out.note = QStringLiteral("UVM 层次节点数达到上限，已停止展开");
			return;
		}
		++m_nodeCount;
		const UvmClass &unit = m_classes.at(classIndex);
		out.instanceName = instanceName;
		out.className = unit.name;
		out.baseName = unit.baseName;
		out.definitionFile = unit.file;
		out.definitionLine = unit.line;
		out.members = unit.members;
		if (site) {
			out.createFile = site->file;
			out.createLine = site->line;
			out.createColumn = site->column;
		}
		if (unit.duplicate)
			out.note = QStringLiteral("类定义重复，使用第一个定义");
		if (depth >= kMaxDepth) {
			if (!out.note.isEmpty())
				out.note += QStringLiteral("；");
			out.note += QStringLiteral("层次超过 %1 层，已停止展开").arg(kMaxDepth);
			out.truncated = true;
			m_truncated = true;
			return;
		}

		stack.append(unit.name);
		for (const CreateSite &create : unit.creates) {
			if (!create.parentExpression.isEmpty()
				&& create.parentExpression != QLatin1String("this")) {
				++externalParentCount;
				continue;
			}
			QString typeName = create.typeName;
			if (typeName.isEmpty())
				continue;
			const auto found = classIndexByName.constFind(typeName);
			if (found == classIndexByName.constEnd()) {
				const bool likelyComponent = create.method.isEmpty()
					|| create.method.contains(QLatin1String("build"))
					|| create.method == QLatin1String("new");
				if (!likelyComponent)
					continue;
				if (m_nodeCount >= kMaxNodes) {
					m_truncated = true;
					continue;
				}
				Node child;
				child.instanceName = create.instanceName.isEmpty()
					? (create.receiver.isEmpty() ? typeName : create.receiver)
					: create.instanceName;
				child.className = typeName;
				child.createFile = create.file;
				child.createLine = create.line;
				child.createColumn = create.column;
				child.unresolved = true;
				child.note = QStringLiteral("未找到类 %1 的定义").arg(typeName);
				if (!create.method.isEmpty()) {
					child.note += QStringLiteral("（创建于 %1）").arg(create.method);
				}
				out.children.append(child);
				++m_nodeCount;
				++m_unresolvedCount;
				unresolvedInTree.insert(typeName);
				continue;
			}
			const int childIndex = found.value();
			if (!m_classes.at(childIndex).component)
				continue;
			Node child;
			if (stack.contains(typeName)) {
				++m_nodeCount;
				child.instanceName = create.instanceName.isEmpty() ? typeName
					: create.instanceName;
				child.className = typeName;
				child.createFile = create.file;
				child.createLine = create.line;
				child.createColumn = create.column;
				child.definitionFile = m_classes.at(childIndex).file;
				child.definitionLine = m_classes.at(childIndex).line;
				child.cycle = true;
				child.note = QStringLiteral("组件创建关系出现环，已停止展开");
				out.children.append(child);
				continue;
			}
			const QString childName = create.instanceName.isEmpty()
				? (create.receiver.isEmpty() ? typeName : create.receiver)
				: create.instanceName;
			buildNode(childIndex, childName, &create, stack, depth + 1, child);
			out.children.append(child);
		}
		stack.removeLast();
	};

	for (const int classIndex : candidates) {
		Node root;
		QStringList stack;
		QString instanceName = m_classes.at(classIndex).name;
		QString rootNote;
		for (const QString &runTest : m_runTests) {
			if (runTest == m_classes.at(classIndex).name) {
				instanceName = runTest;
				rootNote = QStringLiteral("run_test 入口");
				break;
			}
		}
		buildNode(classIndex, instanceName, nullptr, stack, 0, root);
		if (!rootNote.isEmpty()) {
			if (!root.note.isEmpty())
				root.note = rootNote + QStringLiteral("；") + root.note;
			else
				root.note = rootNote;
		}
		m_roots.append(root);
	}

	if (externalParentCount > 0) {
		addWarning(QStringLiteral("%1 处 create 的 parent 不是 this，未纳入静态层次")
			.arg(externalParentCount));
	}
	if (!unresolvedInTree.isEmpty()) {
		QStringList names = unresolvedInTree.values();
		names.sort(Qt::CaseInsensitive);
		addWarning(QStringLiteral("UVM 层次中有未解析的类：%1")
			.arg(names.join(QStringLiteral(", "))));
	}
	if (m_truncated) {
		addWarning(QStringLiteral("UVM 层次节点超过 %1 个，已截断").arg(kMaxNodes));
	}
	return true;
}

const UvmClass *UvmIndex::findClass(const QString &name, const QString &preferredFile) const {
	if (name.isEmpty())
		return nullptr;
	const QString preferred = preferredFile.isEmpty() ? QString()
		: QFileInfo(preferredFile).absoluteFilePath();
	const UvmClass *fallback = nullptr;
	for (const UvmClass &unit : m_classes) {
		if (unit.name != name)
			continue;
		if (!fallback)
			fallback = &unit;
		if (!preferred.isEmpty() && QFileInfo(unit.file).absoluteFilePath() == preferred)
			return &unit;
	}
	return fallback;
}

QVector<const UvmClass *> UvmIndex::classChain(const UvmClass *cls) const {
	QVector<const UvmClass *> chain;
	QSet<QString> seen;
	const UvmClass *current = cls;
	while (current && !seen.contains(current->name) && chain.size() < 64) {
		chain.append(current);
		seen.insert(current->name);
		if (current->baseName.isEmpty())
			break;
		current = findClass(current->baseName, current->file);
	}
	return chain;
}

const Method *UvmIndex::methodAtLine(const UvmClass &cls, int line) const {
	for (const Method &method : cls.methods) {
		if (method.line == line)
			return &method;
	}
	return nullptr;
}

MethodDefinitionHit UvmIndex::methodDefinitionAt(const QString &file, int line) const {
	if (file.isEmpty() || line < 0)
		return {};
	const QString target = QFileInfo(file).absoluteFilePath();
	for (const UvmClass &unit : m_classes) {
		for (const Method &method : unit.methods) {
			if (!method.hasDefinition() || method.definitionLine != line)
				continue;
			if (QFileInfo(method.definitionFile).absoluteFilePath() != target)
				continue;
			MethodDefinitionHit hit;
			hit.owner = &unit;
			hit.method = &method;
			return hit;
		}
	}
	return {};
}

namespace {

MethodRef methodRefFor(const UvmClass &cls, const Method &method) {
	MethodRef ref;
	ref.className = cls.name;
	ref.methodName = method.name;
	ref.kind = method.kind;
	ref.file = cls.file;
	ref.line = method.line;
	ref.column = method.column;
	ref.library = cls.library;
	return ref;
}

void appendMethodsNamed(const UvmClass &cls, const QString &methodName,
	QVector<MethodRef> *out, QSet<QString> *seenSites) {
	for (const Method &method : cls.methods) {
		if (method.name != methodName)
			continue;
		const QString site = QStringLiteral("%1\n%2\n%3")
			.arg(cls.name).arg(method.line).arg(method.column);
		if (seenSites && seenSites->contains(site))
			continue;
		if (seenSites)
			seenSites->insert(site);
		out->append(methodRefFor(cls, method));
	}
}

} // namespace

QVector<MethodRef> UvmIndex::overriddenMethods(const UvmClass &cls,
	const QString &methodName) const {
	QVector<MethodRef> result;
	if (methodName.isEmpty())
		return result;
	QSet<QString> seenClasses{cls.name};
	QSet<QString> seenSites;
	QString baseName = cls.baseName;
	QString preferredFile = cls.file;
	while (!baseName.isEmpty() && !seenClasses.contains(baseName)
		&& seenClasses.size() < 64) {
		seenClasses.insert(baseName);
		const UvmClass *parent = findClass(baseName, preferredFile);
		if (!parent)
			break;
		appendMethodsNamed(*parent, methodName, &result, &seenSites);
		preferredFile = parent->file;
		baseName = parent->baseName;
	}
	return result;
}

QVector<MethodRef> UvmIndex::overridingMethods(const UvmClass &cls,
	const QString &methodName) const {
	QVector<MethodRef> result;
	if (methodName.isEmpty())
		return result;
	QSet<QString> seenClasses{cls.name};
	QSet<QString> seenSites;
	for (const UvmClass &candidate : m_classes) {
		if (candidate.name == cls.name || seenClasses.contains(candidate.name))
			continue;
		bool declares = false;
		for (const Method &method : candidate.methods) {
			if (method.name == methodName) {
				declares = true;
				break;
			}
		}
		if (!declares)
			continue;

		QSet<QString> visited{candidate.name};
		QString baseName = candidate.baseName;
		QString preferredFile = candidate.file;
		bool derived = false;
		while (!baseName.isEmpty() && !visited.contains(baseName)
			&& visited.size() < 64) {
			if (baseName == cls.name) {
				derived = true;
				break;
			}
			visited.insert(baseName);
			const UvmClass *parent = findClass(baseName, preferredFile);
			if (!parent)
				break;
			preferredFile = parent->file;
			baseName = parent->baseName;
		}
		if (!derived)
			continue;
		seenClasses.insert(candidate.name);
		appendMethodsNamed(candidate, methodName, &result, &seenSites);
	}
	std::sort(result.begin(), result.end(), [](const MethodRef &a, const MethodRef &b) {
		const int byClass = QString::compare(a.className, b.className, Qt::CaseInsensitive);
		if (byClass != 0)
			return byClass < 0;
		if (a.line != b.line)
			return a.line < b.line;
		return a.column < b.column;
	});
	return result;
}

QStringList UvmIndex::classNames() const {
	QSet<QString> names;
	for (const UvmClass &unit : m_classes)
		names.insert(unit.name);
	QStringList result = names.values();
	result.sort(Qt::CaseInsensitive);
	return result;
}

} // namespace svedit::uvm
