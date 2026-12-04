#include "uvm/UvmReceiver.h"

#include "hdl/HdlStructure.h"

#include <QHash>
#include <QRegularExpression>

#include <algorithm>

namespace svedit::uvm {
namespace {

bool isIdentifierChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

QString stripTypeName(QString type) {
	type = type.trimmed();
	const int hash = type.indexOf(QLatin1Char('#'));
	if (hash >= 0)
		type = type.left(hash).trimmed();
	const int scope = type.lastIndexOf(QLatin1String("::"));
	if (scope >= 0)
		type = type.mid(scope + 2).trimmed();
	return type;
}

QString firstWord(const QString &text) {
	int end = 0;
	while (end < text.size() && !text.at(end).isSpace())
		++end;
	return text.left(end);
}

const QSet<QString> &declarationQualifiers() {
	static const QSet<QString> words{QStringLiteral("rand"), QStringLiteral("randc"),
		QStringLiteral("local"), QStringLiteral("protected"), QStringLiteral("static"),
		QStringLiteral("const"), QStringLiteral("var"), QStringLiteral("automatic"),
		QStringLiteral("signed"), QStringLiteral("unsigned"), QStringLiteral("virtual"),
		QStringLiteral("ref"), QStringLiteral("input"), QStringLiteral("output"),
		QStringLiteral("inout")};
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

int matchParen(const QString &text, int open) {
	int depth = 0;
	for (int i = open; i < text.size(); ++i) {
		if (text.at(i) == QLatin1Char('('))
			++depth;
		else if (text.at(i) == QLatin1Char(')')) {
			--depth;
			if (depth == 0)
				return i;
		}
	}
	return -1;
}

QStringList splitTopLevel(const QString &text) {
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

void addParameter(QHash<QString, QString> *locals, const QString &part) {
	QString text = part;
	const int eq = text.indexOf(QLatin1Char('='));
	if (eq >= 0)
		text = text.left(eq);
	QStringList words;
	static const QRegularExpression word(QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
	QRegularExpressionMatchIterator it = word.globalMatch(text);
	while (it.hasNext()) {
		const QString value = it.next().captured(0);
		if (!declarationQualifiers().contains(value.toLower()))
			words.append(value);
	}
	if (words.size() < 2)
		return;
	locals->insert(words.last(), words.first());
}

void addLocalDeclaration(QHash<QString, QString> *locals, const QString &line) {
	QString text = line.trimmed();
	while (!text.isEmpty()) {
		const QString word = firstWord(text);
		if (!declarationQualifiers().contains(word.toLower()))
			break;
		text = text.mid(word.size()).trimmed();
	}
	if (text.isEmpty())
		return;
	const QString first = firstWord(text);
	if (blockedStatementWords().contains(first.toLower()))
		return;
	static const QRegularExpression declaration(QStringLiteral(
		"^([A-Za-z_$][A-Za-z0-9_$]*)(?:\\s*#\\s*\\([^;]*?\\))?"
		"(?:\\s*\\[[^\\]]*\\])*\\s+([A-Za-z_$][A-Za-z0-9_$]*)"));
	const QRegularExpressionMatch match = declaration.match(text);
	if (!match.hasMatch())
		return;
	const QString type = match.captured(1);
	const QString name = match.captured(2);
	if (!declarationQualifiers().contains(type.toLower())
		&& !blockedStatementWords().contains(type.toLower()))
		locals->insert(name, type);
}

QString localVariableType(const QString &text, int line, const QString &name) {
	const QString clean = hdl::sanitizeHdl(text);
	const QStringList lines = clean.split(QLatin1Char('\n'));
	if (line < 0 || line >= lines.size())
		return QString();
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
		return QString();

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

	QHash<QString, QString> locals;
	const QRegularExpressionMatch functionMatch = functionRe.match(header);
	const int functionAt = functionMatch.hasMatch() ? functionMatch.capturedStart() : 0;
	int open = -1;
	for (int i = functionAt; i < header.size(); ++i) {
		if (header.at(i) == QLatin1Char('#') && i + 1 < header.size()
			&& header.at(i + 1) == QLatin1Char('(')) {
			const int close = matchParen(header, i + 1);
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
		const int close = matchParen(header, open);
		if (close > open) {
			for (const QString &part : splitTopLevel(header.mid(open + 1, close - open - 1)))
				addParameter(&locals, part);
		}
	}
	for (int i = headerEndLine + 1; i <= line; ++i)
		addLocalDeclaration(&locals, lines.at(i));
	return locals.value(name);
}

int matchBackward(const QString &text, int close, QChar openChar, QChar closeChar) {
	int depth = 0;
	for (int i = close; i >= 0; --i) {
		if (text.at(i) == closeChar)
			++depth;
		else if (text.at(i) == openChar) {
			--depth;
			if (depth == 0)
				return i;
		}
	}
	return -1;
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

QString readIdentifier(const QString &text, int *position) {
	while (*position < text.size() && text.at(*position).isSpace())
		++*position;
	if (*position >= text.size() || !isIdentifierChar(text.at(*position))
		|| text.at(*position).isDigit())
		return QString();
	const int start = *position;
	while (*position < text.size() && isIdentifierChar(text.at(*position)))
		++*position;
	return text.mid(start, *position - start);
}

const Member *memberInHierarchy(const UvmIndex &index, const UvmClass *type,
	const QString &name) {
	if (!type)
		return nullptr;
	for (const UvmClass *owner : index.classChain(type)) {
		for (const Member &member : owner->members) {
			if (member.name == name)
				return &member;
		}
	}
	return nullptr;
}

const Method *methodInHierarchy(const UvmIndex &index, const UvmClass *type,
	const QString &name) {
	if (!type)
		return nullptr;
	for (const UvmClass *owner : index.classChain(type)) {
		for (const Method &method : owner->methods) {
			if (method.name == name)
				return &method;
		}
	}
	return nullptr;
}

} // namespace

ReceiverExpression receiverBefore(const QString &lineText, int byteColumn) {
	ReceiverExpression result;
	const QByteArray bytes = lineText.toUtf8();
	const int column = std::max(0, std::min(byteColumn, static_cast<int>(bytes.size())));
	QString before = QString::fromUtf8(bytes.constData(), column);
	while (before.endsWith(QLatin1Char(' ')) || before.endsWith(QLatin1Char('\t')))
		before.chop(1);
	if (!before.endsWith(QLatin1Char('.')))
		return result;
	before.chop(1);

	int position = before.size();
	while (position > 0) {
		const QChar ch = before.at(position - 1);
		if (ch.isSpace()) {
			int next = position - 1;
			while (next > 0 && before.at(next - 1).isSpace())
				--next;
			if (next > 0 && (before.at(next - 1) == QLatin1Char('.')
				|| before.at(next - 1) == QLatin1Char('(')
				|| before.at(next - 1) == QLatin1Char('['))) {
				position = next;
				continue;
			}
			break;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']')) {
			const int open = matchBackward(before, position - 1,
				ch == QLatin1Char(')') ? QLatin1Char('(') : QLatin1Char('['),
				ch);
			if (open < 0)
				break;
			position = open;
			continue;
		}
		if (isIdentifierChar(ch) || ch == QLatin1Char('.')) {
			--position;
			continue;
		}
		break;
	}
	const QString expression = before.mid(position).trimmed();
	if (expression.isEmpty())
		return result;
	result.found = true;
	result.expression = expression;
	if (!expression.contains(QLatin1Char('(')) && !expression.contains(QLatin1Char('['))) {
		const QStringList parts = expression.split(QLatin1Char('.'));
		for (const QString &part : parts) {
			const QString trimmed = part.trimmed();
			if (trimmed.isEmpty())
				continue;
			bool identifier = true;
			for (const QChar ch : trimmed) {
				if (!isIdentifierChar(ch))
					identifier = false;
			}
			if (!identifier) {
				result.segments.clear();
				return result;
			}
			result.segments.append(trimmed);
		}
	}
	return result;
}

ReceiverResolution resolveReceiver(const UvmIndex &index, const QString &text, int line,
	const UvmClass *currentClass, const QString &file, const ReceiverExpression &receiver) {
	ReceiverResolution result;
	result.hasReceiver = receiver.found;
	if (!receiver.found)
		return result;
	const QString expression = receiver.expression.isEmpty()
		? receiver.segments.join(QLatin1Char('.')) : receiver.expression;
	if (expression.isEmpty())
		return result;

	const auto resolveType = [&](const QString &name) {
		return index.findClass(stripTypeName(name), file);
	};
	const auto variableType = [&](const QString &name, const UvmClass *scope,
		QString *typeName) -> const UvmClass * {
		QString local = localVariableType(text, line, name);
		if (local.isEmpty() && scope) {
			const Member *member = memberInHierarchy(index, scope, name);
			if (member)
				local = member->typeName;
		}
		if (typeName)
			*typeName = local;
		return resolveType(local);
	};

	struct State {
		bool ok = false;
		const UvmClass *type = nullptr;
		QString typeName;
	};
	State state;
	const auto methodType = [&](const UvmClass *scope, const QString &name) -> State {
		const Method *method = methodInHierarchy(index, scope, name);
		if (!method || method->returnType.isEmpty()
			|| method->returnType.compare(QLatin1String("void"), Qt::CaseInsensitive) == 0)
			return State();
		State next;
		next.ok = true;
		next.typeName = stripTypeName(method->returnType);
		next.type = resolveType(next.typeName);
		return next;
	};

	int position = 0;
	const QString first = readIdentifier(expression, &position);
	if (first.isEmpty())
		return result;
	while (position < expression.size() && expression.at(position).isSpace())
		++position;
	if (position < expression.size() && expression.at(position) == QLatin1Char('(')) {
		const int close = matchForward(expression, position, QLatin1Char('('), QLatin1Char(')'));
		if (close < 0)
			return result;
		state = methodType(currentClass, first);
		position = close + 1;
	} else {
		state.ok = true;
		if (first == QLatin1String("this")) {
			state.type = currentClass;
			state.typeName = currentClass ? currentClass->name : QString();
		} else if (first == QLatin1String("super")) {
			if (currentClass) {
				state.typeName = currentClass->baseName;
				state.type = resolveType(state.typeName);
			}
		} else {
			state.type = variableType(first, currentClass, &state.typeName);
		}
	}

	while (state.ok) {
		while (position < expression.size() && expression.at(position).isSpace())
			++position;
		if (position >= expression.size())
			break;
		const QChar ch = expression.at(position);
		if (ch == QLatin1Char('[')) {
			const int close = matchForward(expression, position, QLatin1Char('['), QLatin1Char(']'));
			if (close < 0) {
				state.ok = false;
				break;
			}
			position = close + 1; // 数组/队列元素保留元素类型（类句柄数组）
			continue;
		}
		if (ch != QLatin1Char('.')) {
			state.ok = false;
			break;
		}
		++position;
		const QString name = readIdentifier(expression, &position);
		if (name.isEmpty()) {
			state.ok = false;
			break;
		}
		while (position < expression.size() && expression.at(position).isSpace())
			++position;
		if (position < expression.size() && expression.at(position) == QLatin1Char('(')) {
			const int close = matchForward(expression, position, QLatin1Char('('), QLatin1Char(')'));
			if (close < 0 || !state.type) {
				state.ok = false;
				break;
			}
			state = methodType(state.type, name);
			position = close + 1;
			continue;
		}
		if (!state.type) {
			state.ok = false;
			break;
		}
		const Member *member = memberInHierarchy(index, state.type, name);
		if (!member) {
			state.ok = false;
			break;
		}
		state.typeName = member->typeName;
		state.type = resolveType(state.typeName);
	}
	if (!state.ok)
		return result;
	result.type = state.type;
	result.typeName = state.type ? state.type->name : stripTypeName(state.typeName);
	result.resolved = state.type != nullptr;
	return result;
}

QVector<ApiEntry> apiFallback(const QString &className) {
	static const QHash<QString, QVector<ApiEntry>> table = [] {
		QHash<QString, QVector<ApiEntry>> result;
		auto add = [&result](const QString &type, const QStringList &names) {
			QVector<ApiEntry> entries;
			for (const QString &name : names)
				entries.append({name, QStringLiteral("UVM 方法"),
					QStringLiteral("内置 UVM API（未加载源码）")});
			result.insert(type, entries);
		};
		add(QStringLiteral("uvm_phase"), {QStringLiteral("raise_objection"),
			QStringLiteral("drop_objection"), QStringLiteral("get_name"),
			QStringLiteral("get_full_name"), QStringLiteral("get_state"),
			QStringLiteral("get_phase_type"), QStringLiteral("get_objection_total"),
			QStringLiteral("get_objection_count")});
		add(QStringLiteral("uvm_component"), {QStringLiteral("get_name"),
			QStringLiteral("get_full_name"), QStringLiteral("get_parent"),
			QStringLiteral("get_children"), QStringLiteral("get_child"),
			QStringLiteral("build_phase"), QStringLiteral("connect_phase"),
			QStringLiteral("end_of_elaboration_phase"), QStringLiteral("start_of_simulation_phase"),
			QStringLiteral("run_phase"), QStringLiteral("extract_phase"),
			QStringLiteral("check_phase"), QStringLiteral("report_phase"),
			QStringLiteral("final_phase")});
		add(QStringLiteral("uvm_object"), {QStringLiteral("get_name"),
			QStringLiteral("get_full_name"), QStringLiteral("set_name"),
			QStringLiteral("print"), QStringLiteral("sprint"), QStringLiteral("clone"),
			QStringLiteral("copy"), QStringLiteral("compare"), QStringLiteral("pack"),
			QStringLiteral("unpack")});
		add(QStringLiteral("uvm_sequence"), {QStringLiteral("start"),
			QStringLiteral("finish_item"), QStringLiteral("get_sequence_id"),
			QStringLiteral("set_priority"), QStringLiteral("get_priority")});
		add(QStringLiteral("uvm_sequence_item"), {QStringLiteral("get_name"),
			QStringLiteral("get_full_name")});
		add(QStringLiteral("uvm_analysis_port"), {QStringLiteral("write"),
			QStringLiteral("connect")});
		add(QStringLiteral("uvm_tlm_analysis_fifo"), {QStringLiteral("get"),
			QStringLiteral("try_get"), QStringLiteral("put"), QStringLiteral("try_put")});
		add(QStringLiteral("uvm_config_db"), {QStringLiteral("get"), QStringLiteral("set"),
			QStringLiteral("exists")});
		add(QStringLiteral("uvm_factory"), {QStringLiteral("create_component_by_name"),
			QStringLiteral("create_object_by_name")});
		return result;
	}();
	return table.value(stripTypeName(className));
}

} // namespace svedit::uvm
