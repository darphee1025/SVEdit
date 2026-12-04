#include "hdl/CodeCompletion.h"

#include "hdl/BuiltinMethods.h"
#include "hdl/HdlKeywordSets.h"
#include "hdl/HdlStructure.h"
#include "hdl/HdlTemplates.h"
#include "hdl/SystemRoutines.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <cctype>

namespace svedit::hdl {
namespace {

QStringList wordsFrom(const char *table) {
	return QString::fromLatin1(table).split(QLatin1Char(' '), Qt::SkipEmptyParts);
}

int kindRank(const QString &kind) {
	if (kind == QStringLiteral("端口"))
		return 0;
	if (kind == QStringLiteral("信号"))
		return 1;
	if (kind == QStringLiteral("参数"))
		return 2;
	if (kind == QStringLiteral("实例"))
		return 3;
	if (kind == QStringLiteral("例程"))
		return 4;
	if (kind == QStringLiteral("模块"))
		return 5;
	if (kind == QStringLiteral("关键字"))
		return 7;
	if (kind == QStringLiteral("系统任务") || kind == QStringLiteral("系统函数"))
		return 8;
	return 6;
}

QString portDetail(const HdlPort &port) {
	QStringList parts;
	if (!port.direction.isEmpty())
		parts << port.direction;
	if (!port.type.isEmpty())
		parts << port.type;
	if (!port.width.isEmpty())
		parts << port.width;
	return parts.join(QLatin1Char(' '));
}

bool isIdentifierChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

QString firstWordOf(const QString &text) {
	int end = 0;
	while (end < text.size() && !text.at(end).isSpace())
		++end;
	return text.left(end);
}

const QSet<QString> &declarationQualifiers() {
	static const QSet<QString> words{QStringLiteral("rand"), QStringLiteral("randc"),
		QStringLiteral("local"), QStringLiteral("protected"), QStringLiteral("static"),
		QStringLiteral("const"), QStringLiteral("var"), QStringLiteral("automatic"),
		QStringLiteral("virtual"), QStringLiteral("ref"), QStringLiteral("input"),
		QStringLiteral("output"), QStringLiteral("inout")};
	return words;
}

/// 类型与变量名之间还能出现的词（`int unsigned a`、`logic signed [3:0] b`）。
const QSet<QString> &inlineTypeQualifiers() {
	static const QSet<QString> words{QStringLiteral("signed"), QStringLiteral("unsigned"),
		QStringLiteral("var"), QStringLiteral("automatic"), QStringLiteral("static"),
		QStringLiteral("const")};
	return words;
}

const QSet<QString> &blockedStatementWords() {
	static const QSet<QString> words{QStringLiteral("if"), QStringLiteral("else"),
		QStringLiteral("for"), QStringLiteral("foreach"), QStringLiteral("while"),
		QStringLiteral("do"), QStringLiteral("case"), QStringLiteral("begin"),
		QStringLiteral("end"), QStringLiteral("return"), QStringLiteral("break"),
		QStringLiteral("continue"), QStringLiteral("function"), QStringLiteral("task"),
		QStringLiteral("endfunction"), QStringLiteral("endtask"), QStringLiteral("assign"),
		QStringLiteral("initial"), QStringLiteral("final"), QStringLiteral("always"),
		QStringLiteral("always_ff"), QStringLiteral("always_comb"), QStringLiteral("always_latch"),
		QStringLiteral("typedef"), QStringLiteral("import"), QStringLiteral("export"),
		QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("assert"),
		QStringLiteral("assume"), QStringLiteral("cover"), QStringLiteral("new"),
		QStringLiteral("super"), QStringLiteral("this"), QStringLiteral("void"),
		QStringLiteral("join"), QStringLiteral("join_any"), QStringLiteral("join_none"),
		QStringLiteral("fork")};
	return words;
}

int matchForward(const QString &text, int open, QChar openChar, QChar closeChar) {
	int depth = 0;
	for (int i = open; i < text.size(); ++i) {
		if (text.at(i) == openChar)
			++depth;
		else if (text.at(i) == closeChar) {
			--depth;
			if (depth == 0)
				return i;
		}
	}
	return -1;
}

QStringList splitTopLevelCommas(const QString &text) {
	QStringList parts;
	int depth = 0;
	int start = 0;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			--depth;
		else if (ch == QLatin1Char(',') && depth == 0) {
			parts.append(text.mid(start, i - start));
			start = i + 1;
		}
	}
	parts.append(text.mid(start));
	return parts;
}

struct LocalDeclaration {
	QString type;
	QString memory;
};

/// 去掉初始化、#(...) 参数化与前置限定符，留下类型/名字部分。
QString prepareDeclaration(const QString &part) {
	QString text = part;
	const int eq = text.indexOf(QLatin1Char('='));
	if (eq >= 0)
		text = text.left(eq);
	const int hash = text.indexOf(QLatin1Char('#'));
	if (hash >= 0) {
		int paren = hash + 1;
		while (paren < text.size() && text.at(paren).isSpace())
			++paren;
		if (paren < text.size() && text.at(paren) == QLatin1Char('(')) {
			const int close = matchForward(text, paren, QLatin1Char('('), QLatin1Char(')'));
			if (close > paren)
				text = text.left(hash) + text.mid(close + 1);
		}
	}
	QString trimmed = text.trimmed();
	for (;;) {
		const QString word = firstWordOf(trimmed);
		if (!declarationQualifiers().contains(word.toLower()))
			break;
		trimmed = trimmed.mid(word.size()).trimmed();
	}
	return trimmed;
}

/// 一条声明里的类型词；语句开头（for/if/return…）或函数调用返回空。
QString declarationTypeOf(const QString &part) {
	const QString trimmed = prepareDeclaration(part);
	if (trimmed.isEmpty())
		return QString();
	const QString word = firstWordOf(trimmed);
	if (blockedStatementWords().contains(word.toLower())
		|| !isIdentifierChar(word.at(0)) || word.at(0).isDigit())
		return QString();
	// 类型后面必须还能接上变量名；`f(a)`、`s.substr` 这种直接放弃。
	static const QRegularExpression declaration(QStringLiteral(
		"^((?:[A-Za-z_$][A-Za-z0-9_$]*)(?:\\s*::\\s*[A-Za-z_$][A-Za-z0-9_$]*)*)"
		"\\s*(?:(?:signed|unsigned|var|static|const|automatic)\\s+)*"
		"(?:\\[[^\\]]*\\]\\s*)*[A-Za-z_$][A-Za-z0-9_$]*"));
	const QRegularExpressionMatch match = declaration.match(trimmed);
	if (!match.hasMatch())
		return QString();
	return match.captured(1).simplified();
}

/// 解析一条声明（参数或局部变量）：取类型词、变量名和名字之后的 unpacked 维度。
void addDeclarationPart(QHash<QString, LocalDeclaration> *locals, const QString &part,
	const QString &fallbackType) {
	const QString trimmed = prepareDeclaration(part);
	if (trimmed.isEmpty())
		return;
	if (fallbackType.isEmpty()
		&& blockedStatementWords().contains(firstWordOf(trimmed).toLower()))
		return;

	// 逐词扫描：类型词 →（跳过 signed/unsigned 与 packed 维度）→ 名字 → unpacked 维度。
	// 类型与名字之间出现 `.` / `(` 说明这是调用或成员访问，不是声明；直接放弃。
	QString type = fallbackType;
	QString name;
	QString memory;
	bool sawType = !fallbackType.isEmpty();
	for (int i = 0; i < trimmed.size();) {
		const QChar ch = trimmed.at(i);
		if (ch.isSpace()) {
			++i;
			continue;
		}
		// 类型名本身是宏（`MY_IF vif）：反引号与宏名整体作为类型。
		if (ch == QLatin1Char('`') && !sawType && name.isEmpty()) {
			int end = i + 1;
			while (end < trimmed.size() && isIdentifierChar(trimmed.at(end)))
				++end;
			if (end == i + 1)
				return;
			type = trimmed.mid(i, end - i);
			sawType = true;
			i = end;
			continue;
		}
		if (ch == QLatin1Char('[')) {
			const int close = matchForward(trimmed, i, QLatin1Char('['), QLatin1Char(']'));
			if (close < 0)
				return;
			if (!name.isEmpty())
				memory += trimmed.mid(i, close - i + 1);
			i = close + 1;
			continue;
		}
		if (ch == QLatin1Char(':') && i + 1 < trimmed.size()
			&& trimmed.at(i + 1) == QLatin1Char(':')) {
			if (!sawType || !name.isEmpty())
				return;
			i += 2;
			while (i < trimmed.size() && trimmed.at(i).isSpace())
				++i;
			int end = i;
			while (end < trimmed.size() && isIdentifierChar(trimmed.at(end)))
				++end;
			if (end == i)
				return;
			type += QLatin1String("::") + trimmed.mid(i, end - i);
			i = end;
			continue;
		}
		if (!isIdentifierChar(ch) || ch.isDigit()) {
			if (name.isEmpty())
				return;
			break; // 名字后出现符号：初始化或调用，声明部分已取到
		}
		int end = i;
		while (end < trimmed.size() && isIdentifierChar(trimmed.at(end)))
			++end;
		const QString token = trimmed.mid(i, end - i);
		i = end;
		if (!sawType) {
			type = token;
			sawType = true;
			continue;
		}
		if (name.isEmpty()) {
			if (inlineTypeQualifiers().contains(token.toLower()))
				continue;
			name = token;
			continue;
		}
		break;
	}
	if (name.isEmpty() || type.isEmpty())
		return;
	LocalDeclaration declaration;
	declaration.type = type;
	declaration.memory = memory;
	locals->insert(name, declaration);
}

bool findLocalVariable(const QString &text, int line, const QString &name,
	LocalDeclaration *out) {
	const QString clean = sanitizeHdl(text);
	const QStringList lines = clean.split(QLatin1Char('\n'));
	if (line < 0 || line >= lines.size())
		return false;
	static const QRegularExpression functionRe(QStringLiteral("\\b(function|task)\\b"));
	static const QRegularExpression endRe(QStringLiteral("\\b(endfunction|endtask)\\b"));
	static const QRegularExpression prototypeRe(QStringLiteral("\\b(extern|pure)\\b"));
	int routineStart = -1;
	for (int i = 0; i <= line; ++i) {
		if (endRe.match(lines.at(i)).hasMatch()) {
			routineStart = -1;
			continue;
		}
		if (functionRe.match(lines.at(i)).hasMatch()
			&& !prototypeRe.match(lines.at(i)).hasMatch())
			routineStart = i;
	}
	if (routineStart < 0)
		return false;

	QString header;
	int headerEndLine = routineStart;
	const int limit = std::min(static_cast<int>(lines.size()) - 1, routineStart + 40);
	for (int i = routineStart; i <= limit; ++i) {
		header += lines.at(i);
		header += QLatin1Char('\n');
		const int semicolon = header.indexOf(QLatin1Char(';'));
		if (semicolon >= 0) {
			headerEndLine = i;
			header = header.left(semicolon);
			break;
		}
	}

	QHash<QString, LocalDeclaration> locals;
	const QRegularExpressionMatch functionMatch = functionRe.match(header);
	const int functionAt = functionMatch.hasMatch() ? functionMatch.capturedStart() : 0;
	// 跳过 function 名后可能出现的 #(...)，再取真正的参数表。
	int open = -1;
	for (int i = functionAt; i < header.size(); ++i) {
		if (header.at(i) == QLatin1Char('#') && i + 1 < header.size()
			&& header.at(i + 1) == QLatin1Char('(')) {
			const int close = matchForward(header, i + 1, QLatin1Char('('), QLatin1Char(')'));
			if (close < 0)
				break;
			i = close;
			continue;
		}
		if (header.at(i) == QLatin1Char('(')) {
			open = i;
			break;
		}
	}
	if (open >= 0) {
		const int close = matchForward(header, open, QLatin1Char('('), QLatin1Char(')'));
		if (close > open) {
			// ANSI 参数表允许省略后续参数的类型（`(string a, b)`），沿用上一个参数的类型。
			QString inheritedType;
			for (const QString &part : splitTopLevelCommas(header.mid(open + 1, close - open - 1))) {
				const QString type = declarationTypeOf(part);
				if (type.isEmpty() && !inheritedType.isEmpty()) {
					addDeclarationPart(&locals, part, inheritedType);
					continue;
				}
				addDeclarationPart(&locals, part, QString());
				if (!type.isEmpty())
					inheritedType = type;
			}
		}
	}
	for (int i = headerEndLine + 1; i <= line; ++i) {
		const QStringList parts = splitTopLevelCommas(lines.at(i));
		if (parts.isEmpty())
			continue;
		const QString firstType = declarationTypeOf(parts.value(0));
		addDeclarationPart(&locals, parts.value(0), QString());
		if (firstType.isEmpty())
			continue;
		for (int part = 1; part < parts.size(); ++part)
			addDeclarationPart(&locals, parts.at(part), firstType);
	}
	const auto it = locals.constFind(name);
	if (it == locals.constEnd())
		return false;
	if (out)
		*out = it.value();
	return true;
}

QString dropOuterDimension(const QString &memory) {
	const int open = memory.indexOf(QLatin1Char('['));
	if (open < 0)
		return QString();
	const int close = memory.indexOf(QLatin1Char(']'), open);
	if (close < 0)
		return QString();
	return memory.mid(close + 1).trimmed();
}

int dimensionCount(const QString &memory) {
	static const QRegularExpression bracket(QStringLiteral("\\[[^\\]]*\\]"));
	int count = 0;
	QRegularExpressionMatchIterator it = bracket.globalMatch(memory);
	while (it.hasNext()) {
		it.next();
		++count;
	}
	return count;
}

bool isAssociativeIndex(const QString &content) {
	static const QSet<QString> keyTypes{QStringLiteral("int"), QStringLiteral("integer"),
		QStringLiteral("string"), QStringLiteral("bit"), QStringLiteral("logic"),
		QStringLiteral("byte"), QStringLiteral("shortint"), QStringLiteral("longint"),
		QStringLiteral("time"), QStringLiteral("real")};
	// `[bit [3:0]]`、`[int unsigned]` 仍是索引类型；取第一个词判断。
	const QStringList words = content.trimmed().split(
		QRegularExpression(QStringLiteral("\\s+")), Qt::SkipEmptyParts);
	return !words.isEmpty() && keyTypes.contains(words.first().toLower());
}

/// 端口名之后的 unpacked 维度。HdlPort 只记录头部第一个位宽，端口写成
/// `input int a[4]` 时那其实是名字后的数组维度；按名字位置从原文里补取。
QString portMemory(const QString &text, const HdlPort &port) {
	const QStringList lines = text.split(QLatin1Char('\n'));
	if (port.line < 0 || port.line >= lines.size() || port.name.isEmpty())
		return QString();
	const QString line = lines.at(port.line);
	int position = 0;
	for (;;) {
		position = line.indexOf(port.name, position);
		if (position < 0)
			return QString();
		const bool leftOk = position == 0 || !isIdentifierChar(line.at(position - 1));
		const int end = position + port.name.size();
		const bool rightOk = end >= line.size() || !isIdentifierChar(line.at(end));
		if (leftOk && rightOk)
			break;
		position = end;
	}
	QString memory;
	int i = position + port.name.size();
	while (i < line.size()) {
		const QChar ch = line.at(i);
		if (ch == QLatin1Char('[')) {
			const int close = matchForward(line, i, QLatin1Char('['), QLatin1Char(']'));
			if (close < 0)
				break;
			memory += line.mid(i, close - i + 1);
			i = close + 1;
			continue;
		}
		if (ch == QLatin1Char(',') || ch == QLatin1Char(')') || ch == QLatin1Char(';')
			|| ch == QLatin1Char('='))
			break;
		++i;
	}
	return memory;
}

QString receiverKind(const QString &type, const QString &memory) {
	QString base = type.trimmed();
	const int scope = base.lastIndexOf(QLatin1String("::"));
	if (scope >= 0)
		base = base.mid(scope + 2);
	base = base.toLower();
	if (!memory.trimmed().isEmpty()) {
		static const QRegularExpression bracket(QStringLiteral("\\[([^\\]]*)\\]"));
		const QRegularExpressionMatch outer = bracket.match(memory);
		if (outer.hasMatch()) {
			const QString index = outer.captured(1).trimmed();
			if (index.contains(QLatin1Char('$')))
				return QStringLiteral("queue");
			if (isAssociativeIndex(index))
				return QStringLiteral("associative");
			return QStringLiteral("array");
		}
	}
	if (base == QLatin1String("string"))
		return QStringLiteral("string");
	if (base == QLatin1String("mailbox"))
		return QStringLiteral("mailbox");
	if (base == QLatin1String("semaphore"))
		return QStringLiteral("semaphore");
	if (base == QLatin1String("event"))
		return QStringLiteral("event");
	if (base == QLatin1String("process"))
		return QStringLiteral("process");
	if (base == QLatin1String("covergroup"))
		return QStringLiteral("covergroup");
	return QString();
}

QString receiverLabel(const QString &kind) {
	if (kind == QLatin1String("string"))
		return QStringLiteral("字符串");
	if (kind == QLatin1String("array"))
		return QStringLiteral("数组");
	if (kind == QLatin1String("queue"))
		return QStringLiteral("队列");
	if (kind == QLatin1String("associative"))
		return QStringLiteral("关联数组");
	if (kind == QLatin1String("mailbox"))
		return QStringLiteral("邮箱");
	if (kind == QLatin1String("semaphore"))
		return QStringLiteral("信号量");
	if (kind == QLatin1String("event"))
		return QStringLiteral("事件");
	if (kind == QLatin1String("process"))
		return QStringLiteral("进程");
	if (kind == QLatin1String("covergroup"))
		return QStringLiteral("覆盖组");
	return QStringLiteral("内建");
}

QString returnTypeLabel(const QString &returnType) {
	if (returnType.isEmpty())
		return QString();
	if (returnType == QLatin1String("element"))
		return QStringLiteral("元素类型");
	if (returnType == QLatin1String("enum/int"))
		return QStringLiteral("枚举值/下标");
	if (returnType == QLatin1String("class handle"))
		return QStringLiteral("类句柄");
	return returnType;
}

} // namespace

ReceiverTypeInfo inferReceiverType(const QString &text, int line, const QString &expression) {
	ReceiverTypeInfo result;
	QString expr = expression.trimmed();
	if (expr.isEmpty())
		return result;

	bool classScope = false;
	if (expr.startsWith(QLatin1String("this."))) {
		expr = expr.mid(5).trimmed();
		classScope = true;
	} else if (expr.startsWith(QLatin1String("super."))) {
		// 基类成员由 UVM 索引解析；这里不猜继承关系。
		return result;
	}

	static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_$][A-Za-z0-9_$]*"));
	const QRegularExpressionMatch head = identifier.match(expr);
	if (!head.hasMatch())
		return result;
	const QString name = head.captured(0);
	int position = head.capturedEnd();
	int selections = 0;
	while (position < expr.size()) {
		while (position < expr.size() && expr.at(position).isSpace())
			++position;
		if (position >= expr.size())
			break;
		if (expr.at(position) != QLatin1Char('['))
			return result; // 方法调用 / 成员链留给 UVM 解析
		const int close = matchForward(expr, position, QLatin1Char('['), QLatin1Char(']'));
		if (close < 0)
			return result;
		position = close + 1;
		++selections;
	}

	LocalDeclaration local;
	if (!classScope && findLocalVariable(text, line, name, &local)) {
		result.found = true;
		result.type = local.type;
		result.memory = local.memory;
	} else {
		const HdlDocument document = parseHdl(text);
		const HdlUnit *unit = unitAtLine(document, std::max(0, line));
		if (!unit)
			return result;
		for (const HdlPort &port : unit->ports) {
			if (port.name != name)
				continue;
			if (port.type.isEmpty())
				return result;
			result.found = true;
			result.type = port.type;
			result.memory = port.interfacePort ? QString() : portMemory(text, port);
			break;
		}
		if (!result.found) {
			for (const HdlNamed &declaration : unit->declarations) {
				if (declaration.name != name)
					continue;
				result.found = true;
				result.type = declaration.kind;
				result.memory = declaration.memory;
				break;
			}
		}
		// module/interface 实例名：`bus_top_if.BUS_R0Type` 的接收者类型是实例的
		// moduleName；上层据此查 interface 单元（补全、悬停与 F3 共用）。
		if (!result.found) {
			for (const HdlInstance &instance : unit->instances) {
				if (instance.instanceName != name)
					continue;
				result.found = true;
				result.type = instance.moduleName;
				result.memory.clear();
				break;
			}
		}
	}
	if (!result.found)
		return result;
	// `a[i].` 取元素类型：外层维度逐个剥掉；没有维度可剥说明是标量下标，不猜。
	if (selections > dimensionCount(result.memory)) {
		result.found = false;
		return result;
	}
	for (int i = 0; i < selections; ++i)
		result.memory = dropOuterDimension(result.memory);
	return result;
}

QVector<CompletionEntry> builtinMethodCandidates(const QString &type, const QString &memory) {
	QVector<CompletionEntry> entries;
	const QString kind = receiverKind(type, memory);
	if (kind.isEmpty())
		return entries;
	const QString label = receiverLabel(kind) + QStringLiteral("方法");
	for (const BuiltinMethod &method : builtinMethods()) {
		bool matches = false;
		for (const QString &token : method.receiver.split(QLatin1Char('/'))) {
			if (token == kind) {
				matches = true;
				break;
			}
		}
		if (!matches)
			continue;
		QString detail = method.signature;
		const QString returns = returnTypeLabel(method.returnType);
		if (!returns.isEmpty())
			detail += QStringLiteral(" → ") + returns;
		entries.append({method.name, detail, label});
	}
	return entries;
}

QVector<CompletionEntry> completionCandidates(const QString &text, int line,
	const QStringList &projectModules, bool systemVerilog) {
	QVector<CompletionEntry> entries;
	auto add = [&entries](const QString &name, const QString &kind, const QString &detail) {
		if (name.isEmpty())
			return;
		entries.append({name, detail, kind});
	};

	const HdlDocument document = parseHdl(text);
	const HdlUnit *unit = unitAtLine(document, std::max(0, line));
	if (unit) {
		for (const HdlPort &port : unit->ports) {
			QString detail = portDetail(port);
			if (!detail.isEmpty())
				detail = QStringLiteral("%1 · %2").arg(unit->name, detail);
			add(port.name, QStringLiteral("端口"), detail);
		}
		for (const HdlNamed &declaration : unit->declarations)
			add(declaration.name, QStringLiteral("信号"),
				QStringLiteral("%1 · %2").arg(unit->name, declaration.kind));
		for (const HdlNamed &parameter : unit->params)
			add(parameter.name, QStringLiteral("参数"),
				QStringLiteral("%1 · %2").arg(unit->name, parameter.kind));
		for (const HdlInstance &instance : unit->instances) {
			add(instance.instanceName, QStringLiteral("实例"),
				QStringLiteral("%1 · %2").arg(unit->name, instance.moduleName));
		}
		for (const HdlRoutine &routine : unit->routines)
			add(routine.name, QStringLiteral("例程"), QStringLiteral("%1 · %2").arg(unit->name, routine.kind));
		add(unit->name, QStringLiteral("模块"), QStringLiteral("当前模块"));
	}

	for (const QString &module : projectModules)
		add(module, QStringLiteral("模块"), QStringLiteral("项目模块"));

	for (const QString &keyword : wordsFrom(kVerilogKeywords))
		add(keyword, QStringLiteral("关键字"), QStringLiteral("Verilog"));
	if (systemVerilog) {
		for (const QString &keyword : wordsFrom(kSystemVerilogKeywords))
			add(keyword, QStringLiteral("关键字"), QStringLiteral("SystemVerilog"));
	}
	QSet<QString> systemNames;
	for (const SystemRoutine &routine : systemRoutines()) {
		systemNames.insert(routine.name);
		add(routine.name, routine.kind == QLatin1String("function")
				? QStringLiteral("系统函数") : QStringLiteral("系统任务"),
			routine.signature);
	}
	// 词法器表里还有表外名字（如 $root）：保留补全，只是没有参数明细。
	for (const QString &task : wordsFrom(kSystemTasks)) {
		if (!systemNames.contains(task))
			add(task, QStringLiteral("系统任务"), QStringLiteral("SystemVerilog"));
	}

	// 同名符号只保留优先级最高的一条（端口的说明比关键字有用）。
	QSet<QString> seen;
	QVector<CompletionEntry> unique;
	unique.reserve(entries.size());
	for (const CompletionEntry &entry : entries) {
		if (seen.contains(entry.text))
			continue;
		seen.insert(entry.text);
		unique.append(entry);
	}
	// 只按类别排序，同类保持收集顺序：Verilog 关键字表在前，begin 会排在 SV 的 before 前；
	// 当前模块符号保持声明顺序，工程模块已按名称排序。
	std::stable_sort(unique.begin(), unique.end(), [](const CompletionEntry &a,
		const CompletionEntry &b) {
		return kindRank(a.kind) < kindRank(b.kind);
	});
	return unique;
}

QVector<CompletionEntry> snippetCandidates(bool systemVerilog) {
	// 模板约定：`\n` 分行；行首每个 `>` 在基缩进上再加一级；`${name}` 是 Tab 停靠点，
	// 展开后 name 作为默认文本并被选中。语言限定在 builtinSnippets() 里统一维护。
	QVector<CompletionEntry> out;
	for (const BuiltinSnippet &entry : builtinSnippets()) {
		if (!snippetMatchesLanguage(entry.language, systemVerilog))
			continue;
		out.append({entry.trigger, entry.title, QStringLiteral("代码块"), entry.text});
	}
	return out;
}

QVector<CompletionEntry> autoCommentCandidates() {
	QVector<CompletionEntry> out;
	const auto add = [&out](const QString &name, const QString &detail,
		const QString &snippet = QString()) {
		out.append({name, detail, QStringLiteral("AUTO"),
			snippet.isEmpty() ? name + QStringLiteral("*/") : snippet});
	};
	add(QStringLiteral("AUTOARG"), QStringLiteral("模块头端口列表"));
	add(QStringLiteral("AUTOINPUT"), QStringLiteral("模块体 input 声明"));
	add(QStringLiteral("AUTOOUTPUT"), QStringLiteral("模块体 output 声明"));
	add(QStringLiteral("AUTOINOUT"), QStringLiteral("模块体 inout 声明"));
	add(QStringLiteral("AUTOWIRE"), QStringLiteral("模块体 wire 声明"));
	add(QStringLiteral("AUTOREG"), QStringLiteral("模块体 reg 声明"));
	add(QStringLiteral("AUTOREGINPUT"), QStringLiteral("模块体 reg 与 input"));
	add(QStringLiteral("AUTOINST"), QStringLiteral("实例端口连接"));
	add(QStringLiteral("AUTOINSTPARAM"), QStringLiteral("实例参数连接"));
	add(QStringLiteral("AUTOSENSE"), QStringLiteral("always 敏感表"));
	add(QStringLiteral("AUTOTIEOFF"), QStringLiteral("未驱动线网 tieoff"));
	add(QStringLiteral("AUTORESET"), QStringLiteral("复位逻辑"));
	add(QStringLiteral("AUTOUNUSED"), QStringLiteral("未使用信号"));
	add(QStringLiteral("AUTOUNDEF"), QStringLiteral("未定义信号"));
	add(QStringLiteral("AUTOOUTPUTEVERY"), QStringLiteral("每个输出都生成 output"));
	add(QStringLiteral("AUTOINOUTMODULE"), QStringLiteral("按模块名生成 inout"),
		QStringLiteral("AUTOINOUTMODULE(\"${module}\")*/"));
	add(QStringLiteral("AUTOINOUTPARAM"), QStringLiteral("按模块名生成 inout 参数"),
		QStringLiteral("AUTOINOUTPARAM(\"${module}\")*/"));
	return out;
}

QVector<CompletionEntry> libraryCompletionCandidates(bool systemVerilog,
	bool hideBuiltinDuplicates) {
	QVector<CompletionEntry> out;
	QSet<QString> userTriggers;
	for (const HdlSnippet &snippet : userSnippets()) {
		if (snippet.trigger.isEmpty()
			|| !snippetMatchesLanguage(snippet.language, systemVerilog))
			continue;
		userTriggers.insert(snippet.trigger);
		out.append({snippet.trigger, QStringLiteral("%1 · 用户片段").arg(snippet.group),
			QStringLiteral("代码块"), snippet.text, QString()});
	}
	for (const HdlTemplate &entry : templates()) {
		if (!entry.id.startsWith(QLatin1String("user:")))
			continue;
		const QString trigger = templateTrigger(entry);
		if (trigger.isEmpty())
			continue;
		userTriggers.insert(trigger);
		out.append({trigger, QStringLiteral("%1 · %2 · 用户模板")
			.arg(entry.group, entry.title), QStringLiteral("模板"), QString(), entry.id});
	}
	for (const CompletionEntry &entry : snippetCandidates(systemVerilog)) {
		if (hideBuiltinDuplicates && userTriggers.contains(entry.text))
			continue;
		out.append(entry);
	}
	for (const HdlTemplate &entry : templates()) {
		if (entry.id.startsWith(QLatin1String("user:")))
			continue;
		const QString trigger = templateTrigger(entry);
		if (trigger.isEmpty())
			continue;
		if (hideBuiltinDuplicates && userTriggers.contains(trigger))
			continue;
		out.append({trigger, QStringLiteral("%1 · %2 · 内置模板")
			.arg(entry.group, entry.title), QStringLiteral("模板"), QString(), entry.id});
	}
	return out;
}

QString completionPrefix(const QString &text, int caretByte, int *startByte) {
	const QByteArray bytes = text.toUtf8();
	const int caret = std::clamp(caretByte, 0, static_cast<int>(bytes.size()));
	auto isWordChar = [](char ch) {
		const unsigned char uch = static_cast<unsigned char>(ch);
		return std::isalnum(uch) || ch == '_' || ch == '$';
	};
	int start = caret;
	while (start > 0 && isWordChar(bytes.at(start - 1)))
		--start;
	if (startByte)
		*startByte = start;
	return QString::fromUtf8(bytes.constData() + start, caret - start);
}

} // namespace svedit::hdl
