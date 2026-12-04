#include "hdl/HdlSymbols.h"

#include <QStringList>

#include <algorithm>
#include <limits>

namespace svedit::hdl {
namespace {

constexpr int kMaxDetailLength = 200;

QString lineText(const QStringList &lines, int line) {
	if (line < 0 || line >= lines.size())
		return QString();
	QString text = lines.at(line).trimmed();
	if (text.endsWith(QLatin1Char(',')) || text.endsWith(QLatin1Char(';')))
		text.chop(1);
	if (text.size() > kMaxDetailLength)
		text = text.left(kMaxDetailLength - 1) + QStringLiteral("…");
	return text;
}

int byteColumn(const QString &line, int charIndex) {
	if (charIndex <= 0)
		return 0;
	return line.left(charIndex).toUtf8().size();
}

bool containsIdentifier(const QString &line, const QString &word) {
	return indexOfIdentifier(line, word) >= 0;
}

/// 端口/参数表可能跨行且解析器只记录表格起始行；向下找到第一次真正出现名字的行。
int declarationLine(const QStringList &lines, const HdlUnit &unit, const QString &name,
	int fromLine) {
	const int lineCount = static_cast<int>(lines.size());
	const int last = unit.endLine >= 0 ? std::min(unit.endLine, lineCount - 1)
		: lineCount - 1;
	for (int line = std::max(0, fromLine); line <= last; ++line) {
		if (containsIdentifier(lines.at(line), name))
			return line;
	}
	return fromLine;
}

SymbolLocation makeLocation(SymbolKind kind, const QString &symbol, const QString &detail,
	const QStringList &lines, int line, int columnChar = -1) {
	SymbolLocation location;
	location.kind = kind;
	location.symbol = symbol;
	location.detail = detail;
	location.line = line;
	if (line >= 0 && line < lines.size())
		location.column = byteColumn(lines.at(line), columnChar);
	return location;
}

bool unitContains(const HdlUnit &unit, int line) {
	if (line < unit.line)
		return false;
	if (unit.endLine < 0)
		return true;
	return line <= unit.endLine;
}

} // namespace

int indexOfIdentifier(const QString &line, const QString &name, int from) {
	auto isWordChar = [](QChar ch) {
		return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
	};
	if (name.isEmpty())
		return -1;
	int start = std::max(0, from);
	while (start <= line.size() - name.size()) {
		const int index = line.indexOf(name, start);
		if (index < 0)
			return -1;
		const bool leftOk = index == 0 || !isWordChar(line.at(index - 1));
		const int end = index + name.size();
		const bool rightOk = end >= line.size() || !isWordChar(line.at(end));
		if (leftOk && rightOk)
			return index;
		start = index + name.size();
	}
	return -1;
}

QVector<MacroDecl> scanMacros(const QString &text) {
	QVector<MacroDecl> macros;
	const QString clean = sanitizeHdl(text);
	const QStringList rawLines = text.split(QLatin1Char('\n'));
	const QStringList cleanLines = clean.split(QLatin1Char('\n'));
	auto isIdentChar = [](QChar ch) {
		return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
	};
	for (int i = 0; i < rawLines.size() && i < cleanLines.size(); ++i) {
		const QString &cleanLine = cleanLines.at(i);
		const int start = cleanLine.indexOf(QLatin1String("`define"));
		if (start < 0)
			continue;
		if (!cleanLine.left(start).trimmed().isEmpty())
			continue;
		QString rest = rawLines.at(i).mid(start + 7);
		if (rest.isEmpty() || !rest.at(0).isSpace())
			continue;
		rest = rest.trimmed();
		// 先把反斜杠续行拼接完整再解析：参数表与宏体都可能跨行，
		// 逐段解析会把跨行参数表的宏整个丢掉（`ifdef 随后判为未定义）。
		int endLine = i;
		while (endLine + 1 < rawLines.size() && rest.endsWith(QLatin1Char('\\'))) {
			rest.chop(1);
			++endLine;
			rest += QLatin1Char(' ') + rawLines.at(endLine).trimmed();
		}
		int nameEnd = 0;
		while (nameEnd < rest.size() && isIdentChar(rest.at(nameEnd)))
			++nameEnd;
		if (nameEnd == 0)
			continue;
		MacroDecl macro;
		macro.name = rest.left(nameEnd);
		macro.line = i;
		macro.endLine = endLine;
		QString value;
		if (nameEnd < rest.size() && rest.at(nameEnd) == QLatin1Char('(')) {
			macro.functionLike = true;
			int depth = 0;
			int close = -1;
			for (int p = nameEnd; p < rest.size(); ++p) {
				if (rest.at(p) == QLatin1Char('('))
					++depth;
				else if (rest.at(p) == QLatin1Char(')') && --depth == 0) {
					close = p;
					break;
				}
			}
			if (close < 0)
				continue;
			macro.parameters = rest.mid(nameEnd + 1, close - nameEnd - 1).trimmed();
			value = rest.mid(close + 1).trimmed();
		} else {
			value = rest.mid(nameEnd).trimmed();
		}
		macro.value = value.trimmed();
		macros.append(macro);
	}
	return macros;
}

SymbolLocation resolveLocalSymbol(const QString &text, const QString &symbol, bool macro,
	int line) {
	if (symbol.isEmpty())
		return SymbolLocation();

	const QStringList lines = text.split(QLatin1Char('\n'));
	if (macro) {
		for (const MacroDecl &decl : scanMacros(text)) {
			if (decl.name != symbol)
				continue;
			QString detail = decl.value;
			if (decl.functionLike) {
				detail = QStringLiteral("`%1(%2)%3").arg(decl.name, decl.parameters,
					decl.value.isEmpty() ? QString()
						: QStringLiteral(" ") + decl.value);
			}
			SymbolLocation location = makeLocation(SymbolKind::Macro, symbol,
				detail, lines, decl.line);
			if (location.detail.isEmpty())
				location.detail = QStringLiteral("（空）");
			return location;
		}
	}

	const HdlDocument document = parseHdl(text);

	// 嵌套单元时取范围最小的那个，避免外层 module 抢走引用。
	const HdlUnit *unit = nullptr;
	int bestSpan = std::numeric_limits<int>::max();
	for (const HdlUnit &candidate : document.units) {
		if (!unitContains(candidate, line))
			continue;
		const int span = candidate.endLine < 0
			? std::numeric_limits<int>::max() - candidate.line
			: candidate.endLine - candidate.line;
		if (!unit || span < bestSpan) {
			unit = &candidate;
			bestSpan = span;
		}
	}

	if (unit) {
		for (const HdlPort &port : unit->ports) {
			if (port.name != symbol)
				continue;
			QString detail;
			if (!port.direction.isEmpty())
				detail += port.direction + QLatin1Char(' ');
			if (!port.type.isEmpty())
				detail += port.type + QLatin1Char(' ');
			if (!port.width.isEmpty())
				detail += port.width + QLatin1Char(' ');
			detail += port.name;
			const int portLine = declarationLine(lines, *unit, symbol, port.line);
			SymbolLocation location = makeLocation(SymbolKind::Port, symbol, detail,
				lines, portLine, indexOfIdentifier(lines.value(portLine), symbol));
			location.context = unit->name;
			return location;
		}
		for (const HdlNamed &parameter : unit->params) {
			if (parameter.name != symbol)
				continue;
			const int parameterLine = declarationLine(lines, *unit, symbol, parameter.line);
			SymbolLocation location = makeLocation(SymbolKind::Parameter, symbol,
				lineText(lines, parameterLine), lines, parameterLine,
				indexOfIdentifier(lines.value(parameterLine), symbol));
			location.context = unit->name;
			return location;
		}
		for (const HdlNamed &declaration : unit->declarations) {
			if (declaration.name != symbol)
				continue;
			const int declarationLineNumber = declarationLine(lines, *unit, symbol, declaration.line);
			SymbolLocation location = makeLocation(SymbolKind::Signal, symbol,
				lineText(lines, declarationLineNumber), lines, declarationLineNumber,
				indexOfIdentifier(lines.value(declarationLineNumber), symbol));
			location.context = unit->name;
			return location;
		}
		for (const HdlRoutine &routine : unit->routines) {
			if (routine.name != symbol)
				continue;
			const int routineLine = declarationLine(lines, *unit, symbol, routine.line);
			SymbolLocation location = makeLocation(SymbolKind::Routine, symbol,
				routine.signature.isEmpty() ? lineText(lines, routineLine) : routine.signature,
				lines, routineLine, indexOfIdentifier(lines.value(routineLine), symbol));
			location.context = unit->name;
			location.signature = routine.signature;
			location.returnType = routine.returnType;
			location.routineKind = routine.kind;
			return location;
		}
		for (const HdlInstance &instance : unit->instances) {
			if (instance.instanceName != symbol)
				continue;
			const int instanceLine = declarationLine(lines, *unit, symbol, instance.line);
			SymbolLocation location = makeLocation(SymbolKind::Instance, symbol,
				lineText(lines, instanceLine), lines, instanceLine,
				indexOfIdentifier(lines.value(instanceLine), symbol));
			location.context = instance.moduleName;
			return location;
		}
	}

	// 类外定义的 Class::method 与 $unit 作用域例程不在任何单元内，单独匹配。
	for (const HdlRoutine &routine : document.externalRoutines) {
		if (routine.name != symbol)
			continue;
		const int routineLine = routine.line;
		SymbolLocation location = makeLocation(SymbolKind::Routine, symbol,
			routine.signature.isEmpty() ? lineText(lines, routineLine) : routine.signature,
			lines, routineLine, indexOfIdentifier(lines.value(routineLine), symbol));
		location.context = routine.scope;
		location.signature = routine.signature;
		location.returnType = routine.returnType;
		location.routineKind = routine.kind;
		return location;
	}

	for (const HdlUnit &candidate : document.units) {
		if (candidate.name != symbol)
			continue;
		const int moduleLine = declarationLine(lines, candidate, symbol, candidate.line);
		SymbolLocation location = makeLocation(SymbolKind::Module, symbol,
			lineText(lines, moduleLine), lines, moduleLine,
			indexOfIdentifier(lines.value(moduleLine), symbol));
		return location;
	}

	return SymbolLocation();
}

QString symbolKindLabel(SymbolKind kind) {
	switch (kind) {
	case SymbolKind::Port:
		return QStringLiteral("端口");
	case SymbolKind::Signal:
		return QStringLiteral("信号");
	case SymbolKind::InterfaceSignal:
		return QStringLiteral("接口信号");
	case SymbolKind::Parameter:
		return QStringLiteral("参数");
	case SymbolKind::Routine:
		return QStringLiteral("例程");
	case SymbolKind::Instance:
		return QStringLiteral("实例");
	case SymbolKind::Module:
		return QStringLiteral("模块");
	case SymbolKind::Macro:
		return QStringLiteral("宏");
	case SymbolKind::UvmClass:
		return QStringLiteral("UVM 类");
	case SymbolKind::UvmMember:
		return QStringLiteral("UVM 成员");
	case SymbolKind::UvmMethod:
		return QStringLiteral("UVM 方法");
	case SymbolKind::None:
		break;
	}
	return QStringLiteral("符号");
}

} // namespace svedit::hdl
