#include "analysis/SignalNavigation.h"

#include "hdl/HdlStructure.h"

#include <QSet>
#include <QStringList>

#include <algorithm>
#include <limits>

namespace svedit::analysis {
namespace {

bool isIdentStart(QChar ch) {
	return ch.isLetter() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

bool isIdentChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

int byteColumn(const QString &line, int charIndex) {
	if (charIndex <= 0)
		return 0;
	return line.left(charIndex).toUtf8().size();
}

QStringList linesOf(const QString &text) {
	return text.split(QLatin1Char('\n'));
}

QVector<int> lineStartsOf(const QString &text) {
	QVector<int> starts{0};
	for (int i = 0; i < text.size(); ++i) {
		if (text.at(i) == QLatin1Char('\n'))
			starts.append(i + 1);
	}
	return starts;
}

int lineOf(const QVector<int> &starts, int offset) {
	const auto it = std::upper_bound(starts.begin(), starts.end(), offset);
	return std::max(0, static_cast<int>(it - starts.begin()) - 1);
}

bool identifierAt(const QString &text, int index, const QString &word) {
	if (index < 0 || index + word.size() > text.size())
		return false;
	if (text.mid(index, word.size()) != word)
		return false;
	const bool leftOk = index == 0 || !isIdentChar(text.at(index - 1));
	const int end = index + word.size();
	const bool rightOk = end >= text.size() || !isIdentChar(text.at(end));
	return leftOk && rightOk;
}

int findIdentifier(const QString &line, const QString &word, int from = 0) {
	if (word.isEmpty())
		return -1;
	for (int i = std::max(0, from); i + word.size() <= line.size(); ++i) {
		if (identifierAt(line, i, word))
			return i;
	}
	return -1;
}

QSet<QString> directionWords() {
	return {QStringLiteral("input"), QStringLiteral("output"), QStringLiteral("inout"),
		QStringLiteral("ref")};
}

bool hasDirectionWord(const QString &line) {
	static const QSet<QString> words = directionWords();
	int i = 0;
	while (i < line.size()) {
		if (!isIdentStart(line.at(i))) {
			++i;
			continue;
		}
		const int start = i;
		while (i < line.size() && isIdentChar(line.at(i)))
			++i;
		if (words.contains(line.mid(start, i - start)))
			return true;
	}
	return false;
}

int directionWordColumn(const QString &line) {
	static const QSet<QString> words = directionWords();
	int i = 0;
	while (i < line.size()) {
		if (!isIdentStart(line.at(i))) {
			++i;
			continue;
		}
		const int start = i;
		while (i < line.size() && isIdentChar(line.at(i)))
			++i;
		if (words.contains(line.mid(start, i - start)))
			return start;
	}
	return 0;
}

bool unitContains(const hdl::HdlUnit &unit, int line) {
	if (line < unit.line)
		return false;
	if (unit.endLine < 0)
		return true;
	return line <= unit.endLine;
}

const hdl::HdlUnit *unitFor(const hdl::HdlDocument &document, int line, const QString &symbol) {
	const hdl::HdlUnit *best = nullptr;
	int bestSpan = std::numeric_limits<int>::max();
	for (const hdl::HdlUnit &unit : document.units) {
		if (!unitContains(unit, line))
			continue;
		const int span = unit.endLine < 0 ? std::numeric_limits<int>::max() - unit.line
			: unit.endLine - unit.line;
		if (!best || span < bestSpan) {
			best = &unit;
			bestSpan = span;
		}
	}
	if (best)
		return best;
	for (const hdl::HdlUnit &unit : document.units) {
		bool named = unit.name == symbol;
		for (const hdl::HdlPort &port : unit.ports)
			named = named || port.name == symbol;
		for (const hdl::HdlNamed &declaration : unit.declarations)
			named = named || declaration.name == symbol;
		for (const hdl::HdlNamed &parameter : unit.params)
			named = named || parameter.name == symbol;
		if (named)
			return &unit;
	}
	return nullptr;
}

SignalStep makeStep(SignalStepKind kind, int line, int column, const QString &symbol) {
	SignalStep step;
	step.kind = kind;
	step.line = std::max(0, line);
	step.column = std::max(0, column);
	step.length = std::max(1, static_cast<int>(symbol.toUtf8().size()));
	return step;
}

SignalStep stepAtOffset(SignalStepKind kind, const QString &raw, const QVector<int> &starts,
	const QString &symbol, int offset) {
	const int line = lineOf(starts, offset);
	const int lineStart = starts.value(line, 0);
	const int lineEnd = raw.indexOf(QLatin1Char('\n'), lineStart);
	const QString rawLine = raw.mid(lineStart, (lineEnd < 0 ? raw.size() : lineEnd) - lineStart);
	return makeStep(kind, line, byteColumn(rawLine, offset - lineStart), symbol);
}

QVector<int> assignmentTargetOffsets(const QString &clean, int start, int end,
	const QString &symbol) {
	QVector<int> result;
	int stmtStart = start;
	bool seenAssignment = false;
	int paren = 0;
	int bracket = 0;
	int brace = 0;
	auto resetStatement = [&](int at) {
		stmtStart = at;
		seenAssignment = false;
	};
	auto wordAt = [&](int pos, const char *word, int length) {
		if (pos < start || pos + length > end)
			return false;
		if (QString::fromLatin1(word) != clean.mid(pos, length))
			return false;
		const bool leftOk = pos == start || !isIdentChar(clean.at(pos - 1));
		const bool rightOk = pos + length >= end || !isIdentChar(clean.at(pos + length));
		return leftOk && rightOk;
	};

	for (int i = start; i < end; ++i) {
		const QChar ch = clean.at(i);
		if (ch == QLatin1Char('(')) {
			++paren;
			continue;
		}
		if (ch == QLatin1Char(')')) {
			paren = std::max(0, paren - 1);
			if (paren == 0 && !seenAssignment)
				resetStatement(i + 1);
			continue;
		}
		if (ch == QLatin1Char('[')) {
			++bracket;
			continue;
		}
		if (ch == QLatin1Char(']')) {
			bracket = std::max(0, bracket - 1);
			continue;
		}
		if (ch == QLatin1Char('{')) {
			++brace;
			continue;
		}
		if (ch == QLatin1Char('}')) {
			brace = std::max(0, brace - 1);
			continue;
		}
		if (paren != 0 || bracket != 0 || brace != 0)
			continue;
		if (ch == QLatin1Char(';')) {
			resetStatement(i + 1);
			continue;
		}
		if (ch == QLatin1Char(':') && !seenAssignment) {
			resetStatement(i + 1);
			continue;
		}
		if (wordAt(i, "begin", 5) || wordAt(i, "else", 4)) {
			const int length = wordAt(i, "begin", 5) ? 5 : 4;
			i += length - 1;
			resetStatement(i + 1);
			continue;
		}
		if (wordAt(i, "end", 3)) {
			i += 2;
			resetStatement(i + 1);
			continue;
		}

		int opLength = 0;
		if (ch == QLatin1Char('<') && i + 1 < end && clean.at(i + 1) == QLatin1Char('=')
			&& !seenAssignment) {
			const QChar prev = i > start ? clean.at(i - 1) : QChar();
			const QChar after = i + 2 < end ? clean.at(i + 2) : QChar();
			if (prev != QLatin1Char('<') && after != QLatin1Char('='))
				opLength = 2;
		} else if (ch == QLatin1Char('=') && !seenAssignment) {
			const QChar prev = i > start ? clean.at(i - 1) : QChar();
			const QChar next = i + 1 < end ? clean.at(i + 1) : QChar();
			const QString blocked = QStringLiteral("=!<>+-*/%&|^~");
			if (!blocked.contains(prev) && next != QLatin1Char('=')
				&& next != QLatin1Char('>')) {
				opLength = 1;
			}
		}
		if (opLength == 0)
			continue;

		const int lhsStart = std::clamp(stmtStart, start, i);
		int lhsBracket = 0;
		for (int j = lhsStart; j < i; ++j) {
			const QChar lhsCh = clean.at(j);
			if (lhsCh == QLatin1Char('[')) {
				++lhsBracket;
				continue;
			}
			if (lhsCh == QLatin1Char(']')) {
				lhsBracket = std::max(0, lhsBracket - 1);
				continue;
			}
			if (lhsBracket != 0)
				continue;
			if (!identifierAt(clean, j, symbol))
				continue;
			const QChar prev = j > 0 ? clean.at(j - 1) : QChar();
			const QChar next = j + symbol.size() < clean.size() ? clean.at(j + symbol.size()) : QChar();
			if (prev == QLatin1Char('.') || next == QLatin1Char('.')
				|| (prev == QLatin1Char(':') && j > 1 && clean.at(j - 2) == QLatin1Char(':')))
				continue;
			result.append(j);
			j += symbol.size() - 1;
		}
		seenAssignment = true;
		i += opLength - 1;
	}
	std::sort(result.begin(), result.end());
	result.erase(std::unique(result.begin(), result.end()), result.end());
	return result;
}

bool startsWithDirectionWord(const QString &line) {
	static const QSet<QString> words = {QStringLiteral("input"), QStringLiteral("output"),
		QStringLiteral("inout")};
	int i = 0;
	while (i < line.size() && line.at(i).isSpace())
		++i;
	const int start = i;
	while (i < line.size() && isIdentChar(line.at(i)))
		++i;
	return i > start && words.contains(line.mid(start, i - start));
}

} // namespace

PortDefinition findPortDefinition(const QString &text, const QString &port, int hintLine) {
	PortDefinition result;
	if (port.isEmpty())
		return result;

	const QString clean = hdl::sanitizeHdl(text);
	const QStringList lines = linesOf(text);
	const QStringList cleanLines = linesOf(clean);
	if (lines.isEmpty())
		return result;

	const hdl::HdlDocument document = hdl::parseHdl(text);
	const hdl::HdlUnit *unit = unitFor(document, hintLine, port);
	int from = 0;
	int to = lines.size() - 1;
	if (unit) {
		from = std::max(0, unit->line);
		to = unit->endLine >= 0 ? std::min(unit->endLine, static_cast<int>(lines.size()) - 1)
			: lines.size() - 1;
		// 解析器认出这个端口就先信它记录的声明行，不再按「离光标更近」在带方向关键字的行里挑。
		// 跨行方向声明与非 ANSI 端口表（解析行上没有方向关键字）仍交给下面的文本扫描。
		for (const hdl::HdlPort &candidate : unit->ports) {
			if (candidate.name != port)
				continue;
			const QString &cleanLine = cleanLines.value(candidate.line);
			const int index = findIdentifier(cleanLine, port);
			if (index < 0 || !hasDirectionWord(cleanLine))
				break; // 跨行方向声明与非 ANSI 端口表，交给下面的文本扫描
			result.found = true;
			result.line = candidate.line;
			result.column = byteColumn(lines.value(candidate.line), index);
			result.length = std::max(1, static_cast<int>(port.toUtf8().size()));
			return result;
		}
	}

	int exactLine = -1;
	int exactDistance = std::numeric_limits<int>::max();
	for (int line = from; line <= to; ++line) {
		const QString &cleanLine = cleanLines.value(line);
		if (!hasDirectionWord(cleanLine) || findIdentifier(cleanLine, port) < 0)
			continue;
		const int distance = std::abs(line - hintLine);
		if (exactLine < 0 || distance < exactDistance) {
			exactLine = line;
			exactDistance = distance;
		}
	}
	if (exactLine >= 0) {
		const int index = findIdentifier(cleanLines.at(exactLine), port);
		result.found = true;
		result.line = exactLine;
		if (index >= 0) {
			result.column = byteColumn(lines.at(exactLine), index);
			result.length = std::max(1, static_cast<int>(port.toUtf8().size()));
		} else {
			const int direction = directionWordColumn(cleanLines.at(exactLine));
			result.column = byteColumn(lines.at(exactLine), direction);
			result.length = 0;
		}
		return result;
	}

	int nameLine = -1;
	int nameDistance = std::numeric_limits<int>::max();
	for (int line = from; line <= to; ++line) {
		if (findIdentifier(cleanLines.value(line), port) < 0)
			continue;
		const int distance = std::abs(line - hintLine);
		if (nameLine < 0 || distance < nameDistance) {
			nameLine = line;
			nameDistance = distance;
		}
	}
	if (nameLine < 0)
		return result;

	// 方向关键字可能在名字之前（ANSI 多行列表的继承项）或之后（方向单独一行）。
	int directionLine = -1;
	for (int line = nameLine; line >= from; --line) {
		if (hasDirectionWord(cleanLines.value(line))) {
			directionLine = line;
			break;
		}
	}
	if (directionLine < 0) {
		for (int line = nameLine + 1; line <= to && line <= nameLine + 4; ++line) {
			if (hasDirectionWord(cleanLines.value(line))) {
				directionLine = line;
				break;
			}
		}
	}
	const int targetLine = directionLine >= 0 ? directionLine : nameLine;
	const int index = findIdentifier(cleanLines.value(targetLine), port);
	result.found = true;
	result.line = targetLine;
	if (index >= 0) {
		result.column = byteColumn(lines.at(targetLine), index);
		result.length = std::max(1, static_cast<int>(port.toUtf8().size()));
	} else {
		const int direction = directionWordColumn(cleanLines.at(targetLine));
		result.column = byteColumn(lines.at(targetLine), direction);
		result.length = 0;
	}
	return result;
}

QVector<SignalStep> portDeclarationCandidates(const QString &text, const QString &port,
	int hintLine) {
	QVector<SignalStep> steps;
	if (port.isEmpty())
		return steps;

	const QString clean = hdl::sanitizeHdl(text);
	const QStringList lines = linesOf(text);
	const QStringList cleanLines = linesOf(clean);
	if (lines.isEmpty())
		return steps;

	const hdl::HdlDocument document = hdl::parseHdl(text);
	const hdl::HdlUnit *unit = unitFor(document, hintLine, port);
	int from = 0;
	int to = lines.size() - 1;
	if (unit) {
		from = std::max(0, unit->line);
		to = unit->endLine >= 0 ? std::min(unit->endLine, static_cast<int>(lines.size()) - 1)
			: lines.size() - 1;
	}

	// 模块头（参数表 + 端口表）到第一个分号为止；端口名在这里出现属于声明。
	int headerEnd = from;
	for (int line = from; line <= to; ++line) {
		headerEnd = line;
		if (cleanLines.value(line).contains(QLatin1Char(';')))
			break;
	}

	QSet<int> seen;
	const auto addLine = [&](int line) {
		if (seen.contains(line))
			return;
		const int index = findIdentifier(cleanLines.value(line), port);
		if (index < 0)
			return;
		seen.insert(line);
		steps.append(makeStep(SignalStepKind::Definition, line,
			byteColumn(lines.value(line), index), port));
	};

	for (int line = from; line <= headerEnd; ++line)
		addLine(line);
	// 体内方向声明：要求方向关键字是行首第一个词，`.input(sig)` 这类实例连接不算。
	for (int line = from; line <= to; ++line) {
		if (startsWithDirectionWord(cleanLines.value(line)))
			addLine(line);
	}

	std::sort(steps.begin(), steps.end(), [](const SignalStep &a, const SignalStep &b) {
		if (a.line != b.line)
			return a.line < b.line;
		return a.column < b.column;
	});
	return steps;
}

QVector<SignalStep> signalCycleSteps(const QString &text, const QString &symbol, int hintLine) {
	QVector<SignalStep> steps;
	if (symbol.isEmpty())
		return steps;

	const QString clean = hdl::sanitizeHdl(text);
	const QStringList lines = linesOf(text);
	const QStringList cleanLines = linesOf(clean);
	const QVector<int> starts = lineStartsOf(clean);
	if (lines.isEmpty())
		return steps;

	const hdl::HdlDocument document = hdl::parseHdl(text);
	const hdl::HdlUnit *unit = unitFor(document, hintLine, symbol);
	const int rangeStart = unit ? starts.value(std::max(0, unit->line), 0) : 0;
	const int rangeEnd = unit
		? (unit->endLine >= 0 ? starts.value(std::min(unit->endLine + 1, static_cast<int>(starts.size()) - 1), static_cast<int>(clean.size()))
			: clean.size())
		: clean.size();

	SignalStep definition;
	bool haveDefinition = false;
	int definitionOffset = -1;
	bool matchedPort = false;
	bool matchedParameter = false;

	if (unit) {
		for (const hdl::HdlPort &port : unit->ports) {
			if (port.name != symbol)
				continue;
			matchedPort = true;
			const PortDefinition found = findPortDefinition(text, symbol, hintLine);
			if (found.found) {
				definition = makeStep(SignalStepKind::Definition, found.line, found.column, symbol);
				haveDefinition = true;
				const int definitionChar = findIdentifier(cleanLines.value(found.line), symbol);
				if (definitionChar >= 0)
					definitionOffset = starts.value(found.line, 0) + definitionChar;
			}
			break;
		}
		if (!haveDefinition) {
			for (const hdl::HdlNamed &declaration : unit->declarations) {
				if (declaration.name != symbol)
					continue;
				for (int line = std::max(0, declaration.line); line < cleanLines.size(); ++line) {
					const int index = findIdentifier(cleanLines.at(line), symbol);
					if (index < 0)
						continue;
					definition = makeStep(SignalStepKind::Definition, line,
						byteColumn(lines.at(line), index), symbol);
					haveDefinition = true;
					definitionOffset = starts.value(line, 0) + index;
					break;
				}
				if (haveDefinition)
					break;
			}
		}
		if (!haveDefinition) {
			for (const hdl::HdlNamed &parameter : unit->params) {
				if (parameter.name != symbol)
					continue;
				matchedParameter = true;
				const int line = std::max(0, parameter.line);
				const int index = findIdentifier(cleanLines.value(line), symbol);
				if (index >= 0) {
					definition = makeStep(SignalStepKind::Definition, line,
						byteColumn(lines.value(line), index), symbol);
					haveDefinition = true;
					definitionOffset = starts.value(line, 0) + index;
				}
				break;
			}
		}
	}

	if (!haveDefinition) {
		for (int line = 0; line < cleanLines.size(); ++line) {
			const int index = findIdentifier(cleanLines.at(line), symbol);
			if (index < 0)
				continue;
			definition = makeStep(SignalStepKind::Definition, line,
				byteColumn(lines.at(line), index), symbol);
			haveDefinition = true;
			definitionOffset = starts.value(line, 0) + index;
			break;
		}
	}

	QSet<int> declarationOffsets;
	if (matchedPort && unit) {
		// 端口名在模块头（端口表/ANSI 声明）里的出现属于声明，不是使用。
		int headerEnd = rangeStart;
		const int semicolon = clean.indexOf(QLatin1Char(';'), rangeStart);
		if (semicolon >= 0 && semicolon < rangeEnd)
			headerEnd = semicolon + 1;
		for (int i = rangeStart; i + symbol.size() <= headerEnd; ++i) {
			if (identifierAt(clean, i, symbol))
				declarationOffsets.insert(i);
		}
		if (haveDefinition) {
			const int lineStart = starts.value(definition.line, rangeStart);
			const int lineEnd = definition.line + 1 < starts.size()
				? starts.at(definition.line + 1) : rangeEnd;
			for (int i = lineStart; i + symbol.size() <= lineEnd; ++i) {
				if (identifierAt(clean, i, symbol))
					declarationOffsets.insert(i);
			}
		}
	}

	const QVector<int> assignmentOffsets = matchedParameter
		? QVector<int>() : assignmentTargetOffsets(clean, rangeStart, rangeEnd, symbol);
	QVector<SignalStep> assignments;
	for (int offset : assignmentOffsets)
		assignments.append(stepAtOffset(SignalStepKind::Assignment, text, starts, symbol, offset));

	QSet<int> assigned;
	for (int offset : assignmentOffsets)
		assigned.insert(offset);
	QVector<SignalStep> uses;
	QSet<QString> seenUses;
	for (int i = rangeStart; i + symbol.size() <= rangeEnd; ++i) {
		if (!identifierAt(clean, i, symbol))
			continue;
		if (i == definitionOffset || assigned.contains(i) || declarationOffsets.contains(i))
			continue;
		const QChar prev = i > 0 ? clean.at(i - 1) : QChar();
		const QChar next = i + symbol.size() < clean.size() ? clean.at(i + symbol.size()) : QChar();
		if (prev == QLatin1Char('.') || next == QLatin1Char('.')
			|| prev == QLatin1Char('`')
			|| (prev == QLatin1Char(':') && i > 1 && clean.at(i - 2) == QLatin1Char(':'))) {
			continue;
		}
		const SignalStep step = stepAtOffset(SignalStepKind::Use, text, starts, symbol, i);
		const QString key = QStringLiteral("%1:%2").arg(step.line).arg(step.column);
		if (seenUses.contains(key))
			continue;
		seenUses.insert(key);
		uses.append(step);
	}

	if (haveDefinition)
		steps.append(definition);
	steps += assignments;
	steps += uses;
	return steps;
}

QString signalStepLabel(SignalStepKind kind) {
	switch (kind) {
	case SignalStepKind::Definition:
		return QStringLiteral("定义");
	case SignalStepKind::Assignment:
		return QStringLiteral("赋值");
	case SignalStepKind::Use:
		return QStringLiteral("使用");
	}
	return QStringLiteral("位置");
}

} // namespace svedit::analysis
