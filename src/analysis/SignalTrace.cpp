#include "analysis/SignalTrace.h"

#include "hdl/HdlKeywordSets.h"

#include <QHash>
#include <QSet>
#include <QStringList>

#include <algorithm>
#include <limits>

namespace svedit::analysis {
namespace {

constexpr int kMaxHits = 500;
constexpr int kSnippetLength = 220;

bool isIdentStart(QChar ch) {
	return ch.isLetter() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

bool isIdentChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

QString snippet(QString text) {
	text = text.trimmed();
	if (text.size() > kSnippetLength)
		text = text.left(kSnippetLength - 1) + QStringLiteral("…");
	return text;
}

QVector<int> lineStarts(const QString &text) {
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

const QSet<QString> &hdlWords() {
	static const QSet<QString> words = [] {
		QSet<QString> set;
		auto add = [&set](const char *table) {
			for (const QString &word : QString::fromLatin1(table).split(QLatin1Char(' '),
				Qt::SkipEmptyParts)) {
				set.insert(word);
			}
		};
		add(hdl::kVerilogKeywords);
		add(hdl::kSystemVerilogKeywords);
		add(hdl::kSystemTasks);
		add(hdl::kUvmMacros);
		add(hdl::kUvmFunctions);
		set.insert(QStringLiteral("always_ff"));
		set.insert(QStringLiteral("always_comb"));
		set.insert(QStringLiteral("always_latch"));
		return set;
	}();
	return words;
}

int declaredLine(const hdl::HdlUnit &unit, const QString &name) {
	for (const hdl::HdlPort &port : unit.ports) {
		if (port.name == name)
			return port.line;
	}
	for (const hdl::HdlNamed &declaration : unit.declarations) {
		if (declaration.name == name)
			return declaration.line;
	}
	for (const hdl::HdlNamed &parameter : unit.params) {
		if (parameter.name == name)
			return parameter.line;
	}
	return unit.line;
}

QString directionOf(const hdl::HdlUnit &unit, const QString &signal, QString *kind,
	int *line, int *column, const QVector<int> &starts, const QString &text) {
	*line = unit.line;
	*column = 0;
	for (const hdl::HdlPort &port : unit.ports) {
		if (port.name != signal)
			continue;
		*kind = QStringLiteral("端口");
		*line = port.line;
		QString detail;
		if (!port.direction.isEmpty())
			detail = port.direction;
		if (!port.type.isEmpty())
			detail += (detail.isEmpty() ? QString() : QStringLiteral(" ")) + port.type;
		if (!port.width.isEmpty())
			detail += (detail.isEmpty() ? QString() : QStringLiteral(" ")) + port.width;
		if (!detail.isEmpty())
			*kind = detail;
		return port.direction.isEmpty() ? QStringLiteral("未知") : port.direction;
	}
	for (const hdl::HdlNamed &declaration : unit.declarations) {
		if (declaration.name != signal)
			continue;
		*kind = declaration.kind;
		*line = declaration.line;
		return declaration.kind;
	}
	for (const hdl::HdlNamed &parameter : unit.params) {
		if (parameter.name != signal)
			continue;
		*kind = parameter.kind;
		*line = parameter.line;
		return parameter.kind;
	}
	*kind = QStringLiteral("信号");
	// 未找到声明时，把发起位置作为定位点
	if (line && *line < 0)
		*line = 0;
	(void)starts;
	(void)text;
	return QStringLiteral("未知");
}

struct Assignment {
	int lhsStart = 0; // 相对 statement 文本
	int lhsEnd = 0;
	int op = 0;
	int opLength = 1;
};

bool findTopLevelAssignment(const QString &text, int from, Assignment *assignment) {
	int depth = 0;
	for (int i = std::max(0, from); i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
			continue;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			--depth;
			continue;
		}
		if (depth != 0)
			continue;
		const QChar next = i + 1 < text.size() ? text.at(i + 1) : QChar();
		if (ch == QLatin1Char('<') && next == QLatin1Char('=')) {
			assignment->op = i;
			assignment->opLength = 2;
			return true;
		}
		if (ch != QLatin1Char('=') || next == QLatin1Char('='))
			continue;
		const QChar prev = i > 0 ? text.at(i - 1) : QChar();
		if (prev == QLatin1Char('=') || prev == QLatin1Char('!') || prev == QLatin1Char('<')
			|| prev == QLatin1Char('>') || prev == QLatin1Char('+') || prev == QLatin1Char('-')
			|| prev == QLatin1Char('*') || prev == QLatin1Char('/') || prev == QLatin1Char('%')
			|| prev == QLatin1Char('&') || prev == QLatin1Char('|') || prev == QLatin1Char('^'))
			continue;
		assignment->op = i;
		assignment->opLength = 1;
		return true;
	}
	return false;
}

int lastControlSeparator(const QString &lhs) {
	int cut = -1;
	int depth = 0;
	for (int i = 0; i < lhs.size(); ++i) {
		const QChar ch = lhs.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
			continue;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			if (depth > 0) {
				--depth;
				// 顶层右括号也是控制头/条件表达式的结束位置：
				// always_ff @(posedge clk) data <= … / if (en) data <= … 的 LHS
				// 必须从这里之后开始，否则 clk/en 会被误当成赋值目标。
				if (depth == 0 && ch == QLatin1Char(')'))
					cut = i;
				continue;
			}
			if (ch == QLatin1Char(')'))
				cut = i;
			continue;
		}
		if (depth != 0)
			continue;
		if (ch == QLatin1Char(':') || ch == QLatin1Char(';'))
			cut = i;
	}
	return cut;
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

QString firstWord(const QString &text) {
	int end = 0;
	while (end < text.size() && !text.at(end).isSpace())
		++end;
	return text.left(end).toLower();
}

QStringList identifiers(const QString &text) {
	QStringList result;
	int i = 0;
	while (i < text.size()) {
		if (!isIdentStart(text.at(i))) {
			++i;
			continue;
		}
		const int start = i;
		while (i < text.size() && isIdentChar(text.at(i)))
			++i;
		int prev = start - 1;
		while (prev >= 0 && text.at(prev).isSpace())
			--prev;
		int next = i;
		while (next < text.size() && text.at(next).isSpace())
			++next;
		// 跳过层次名 u.sig / pkg::CONST 的左右两段，避免把成员名当成本层信号。
		if (prev >= 0 && (text.at(prev) == QLatin1Char('.')
				|| (text.at(prev) == QLatin1Char(':') && prev > 0
					&& text.at(prev - 1) == QLatin1Char(':'))))
			continue;
		if (next < text.size() && text.at(next) == QLatin1Char('.'))
			continue;
		const QString name = text.mid(start, i - start);
		if (!hdlWords().contains(name))
			result.append(name);
	}
	return result;
}

QString hitKey(const TraceHit &hit) {
	return QStringLiteral("%1|%2|%3|%4|%5")
		.arg(hit.file).arg(hit.line).arg(hit.column).arg(hit.kind).arg(hit.relatedSignal);
}

void addHit(TraceResult *result, QSet<QString> *keys, const TraceHit &hit) {
	if (result->hits.size() >= kMaxHits)
		return;
	const QString key = hitKey(hit);
	if (keys->contains(key))
		return;
	keys->insert(key);
	result->hits.append(hit);
}

struct StatementSlice {
	QString text;
	int offset = 0;   ///< 相对单元文本起点
};

bool isPreprocessorDirectiveAt(const QString &clean, int index) {
	// 只在行首（前面只有空白）认指令；表达式里的 `FF_DLY 这类宏调用不能当边界。
	for (int i = index - 1; i >= 0; --i) {
		const QChar ch = clean.at(i);
		if (ch == QLatin1Char('\n'))
			break;
		if (!ch.isSpace())
			return false;
	}
	int wordEnd = index + 1;
	while (wordEnd < clean.size() && isIdentChar(clean.at(wordEnd)))
		++wordEnd;
	static const QSet<QString> directives{
		QStringLiteral("ifdef"), QStringLiteral("ifndef"), QStringLiteral("elsif"),
		QStringLiteral("else"), QStringLiteral("endif"), QStringLiteral("define"),
		QStringLiteral("undef"), QStringLiteral("include"), QStringLiteral("timescale"),
		QStringLiteral("default_nettype"), QStringLiteral("resetall"),
		QStringLiteral("celldefine"), QStringLiteral("endcelldefine"),
		QStringLiteral("unconnected_drive"), QStringLiteral("nounconnected_drive"),
		QStringLiteral("line"), QStringLiteral("pragma"), QStringLiteral("begin_keywords"),
		QStringLiteral("end_keywords")};
	return directives.contains(clean.mid(index + 1, wordEnd - index - 1).toLower());
}

/// 返回指令之后的位置（跳过行尾与 \ 续行）。
int skipPreprocessorDirective(const QString &clean, int index, int endOffset) {
	int i = index;
	while (i < endOffset && i < clean.size()) {
		const int newline = clean.indexOf(QLatin1Char('\n'), i);
		if (newline < 0 || newline >= endOffset)
			return endOffset;
		int last = newline - 1;
		while (last >= 0 && clean.at(last).isSpace() && clean.at(last) != QLatin1Char('\n'))
			--last;
		if (last >= 0 && clean.at(last) == QLatin1Char('\\')) {
			i = newline + 1;
			continue;
		}
		return newline + 1;
	}
	return endOffset;
}

QVector<StatementSlice> statementsIn(const QString &clean, int startOffset, int endOffset) {
	QVector<StatementSlice> statements;
	static const QSet<QString> blockEnders{
		QStringLiteral("end"), QStringLiteral("endmodule"), QStringLiteral("endinterface"),
		QStringLiteral("endpackage"), QStringLiteral("endclass"), QStringLiteral("endprogram"),
		QStringLiteral("endfunction"), QStringLiteral("endtask"), QStringLiteral("endgenerate"),
		QStringLiteral("endcase"), QStringLiteral("endcasex"), QStringLiteral("endcasez"),
		QStringLiteral("join"), QStringLiteral("join_any"), QStringLiteral("join_none")};
	int statementStart = -1;
	int depth = 0;
	for (int i = startOffset; i < endOffset && i < clean.size(); ++i) {
		const QChar ch = clean.at(i);
		if (statementStart < 0) {
			if (ch.isSpace())
				continue;
			if (ch == QLatin1Char('`') && isPreprocessorDirectiveAt(clean, i)) {
				// 指令没有分号：留进语句会和后面的 assign 粘成一条，产生一条
				// 位置和片段都指向指令行的假“过程赋值”。
				i = skipPreprocessorDirective(clean, i, endOffset) - 1;
				continue;
			}
			statementStart = i;
		}
		if (depth == 0 && isIdentStart(ch)) {
			int wordEnd = i + 1;
			while (wordEnd < endOffset && wordEnd < clean.size()
				&& isIdentChar(clean.at(wordEnd)))
				++wordEnd;
			const QString word = clean.mid(i, wordEnd - i).toLower();
			if (blockEnders.contains(word)) {
				// end/endcase 等没有分号，必须在此截断，避免和后续 assign 粘成一条。
				statementStart = -1;
			}
			i = wordEnd - 1;
			continue;
		}
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
		} else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			depth = std::max(0, depth - 1);
		} else if (ch == QLatin1Char(';') && depth == 0) {
			StatementSlice statement;
			statement.text = clean.mid(statementStart, i - statementStart);
			statement.offset = statementStart;
			statements.append(statement);
			statementStart = -1;
		}
	}
	return statements;
}

struct UnitScan {
	QString clean;
	QString raw;
	QVector<int> starts;
	QVector<int> rawStarts;
	int bodyStart = 0;
	int bodyEnd = 0;
	QVector<StatementSlice> statements;
};

UnitScan scanUnit(const QString &raw, const hdl::HdlUnit &unit) {
	UnitScan scan;
	scan.raw = raw;
	scan.clean = hdl::sanitizeHdl(raw);
	scan.starts = lineStarts(scan.clean);
	scan.rawStarts = lineStarts(raw);
	const int headerLineStart = scan.starts.value(std::max(0, unit.line), 0);
	const int headerSemicolon = scan.clean.indexOf(QLatin1Char(';'), headerLineStart);
	scan.bodyStart = headerSemicolon >= 0 ? headerSemicolon + 1 : headerLineStart;
	scan.bodyEnd = unit.endOffset >= 0 ? unit.endOffset : scan.clean.size();
	scan.statements = statementsIn(scan.clean, scan.bodyStart, scan.bodyEnd);
	return scan;
}

QString rawSnippet(const UnitScan &scan, int offset) {
	const int line = lineOf(scan.rawStarts, offset);
	const int start = scan.rawStarts.value(line, 0);
	const int end = scan.raw.indexOf(QLatin1Char('\n'), start);
	return snippet(scan.raw.mid(start, (end < 0 ? scan.raw.size() : end) - start));
}

TraceHit makeHit(const UnitScan &scan, const QString &file, const QString &kind,
	int offset, const QString &detail, bool heuristic = false) {
	TraceHit hit;
	hit.kind = kind;
	hit.file = file;
	const int cleanSize = static_cast<int>(scan.clean.size());
	offset = std::clamp(offset, 0, cleanSize);
	hit.line = lineOf(scan.starts, offset);
	const int lineStart = scan.starts.value(hit.line, 0);
	hit.column = scan.clean.mid(lineStart, std::max(0, offset - lineStart)).toUtf8().size();
	hit.detail = detail.isEmpty() ? rawSnippet(scan, offset) : detail;
	hit.heuristic = heuristic;
	return hit;
}

struct PortRef {
	const hdl::HdlPort *port = nullptr;
	int index = -1;
};

PortRef resolveConnectionPort(const hdl::HdlUnit &unit, const hdl::HdlConnection &connection) {
	PortRef ref;
	if (!connection.port.isEmpty()) {
		for (int i = 0; i < unit.ports.size(); ++i) {
			if (unit.ports.at(i).name == connection.port) {
				ref.port = &unit.ports.at(i);
				ref.index = i;
				return ref;
			}
		}
		return ref;
	}
	if (connection.position >= 0 && connection.position < unit.ports.size()) {
		ref.index = connection.position;
		ref.port = &unit.ports.at(connection.position);
	}
	return ref;
}

/// 实例的端口表里有没有可按同名展开的 .*（先判这个，避免每个实例都拷贝一次连接表）。
/// 带命名基址的 .*base 不算：它按基址的成员匹配，不是本层同名信号。
bool usesStarConnection(const hdl::HdlInstance &instance) {
	for (const hdl::HdlConnection &connection : instance.connections) {
		if (connection.wildcard && connection.wildcardBase.isEmpty())
			return true;
	}
	return false;
}

/// 把实例上的 .* 展开成一条 .port(name) 隐式连接：通配写法里没有端口名，
/// 不展开就跨不过这一层。显式写过同名端口的不重复补。
bool starConnectionFor(const hdl::HdlInstance &instance, const QString &port,
	hdl::HdlConnection *out) {
	if (port.isEmpty() || !out)
		return false;
	const hdl::HdlConnection *star = nullptr;
	for (const hdl::HdlConnection &connection : instance.connections) {
		if (connection.wildcard && connection.wildcardBase.isEmpty()) {
			star = &connection;
			break;
		}
	}
	if (!star)
		return false;
	for (const hdl::HdlConnection &connection : instance.connections) {
		if (!connection.wildcard && connection.port == port)
			return false;
	}
	hdl::HdlConnection expanded = *star;
	expanded.port = port;
	expanded.expression = port;
	expanded.wildcard = false;
	*out = expanded;
	return true;
}

void addRelatedHits(TraceResult *result, QSet<QString> *keys, const TraceHit &base,
	const QStringList &related, const QString &module, const QString &file,
	const hdl::HdlUnit &unit, bool includeSelf = false) {
	QStringList unique;
	for (const QString &name : related) {
		// 跨模块父连接里同名信号是合法的新一层（如 .CLK(CLK)），不能按“自引用”过滤；
		// 同模块赋值才需要排除自身，避免 assign a = a 之类的自环。
		if ((includeSelf || name != result->signal) && !unique.contains(name))
			unique.append(name);
	}
	if (unique.isEmpty()) {
		TraceHit hit = base;
		addHit(result, keys, hit);
		return;
	}
	for (const QString &name : unique) {
		TraceHit hit = base;
		hit.relatedSignal = name;
		hit.relatedModule = module;
		hit.relatedFile = file;
		hit.relatedLine = declaredLine(unit, name);
		hit.detail = base.detail;
		addHit(result, keys, hit);
	}
}

} // namespace

bool containsIdentifier(const QString &text, const QString &name, int *position) {
	if (name.isEmpty())
		return false;
	int from = 0;
	while (from + name.size() <= text.size()) {
		const int index = text.indexOf(name, from);
		if (index < 0)
			break;
		const bool leftOk = index == 0 || !isIdentChar(text.at(index - 1));
		const int end = index + name.size();
		const bool rightOk = end >= text.size() || !isIdentChar(text.at(end));
		if (leftOk && rightOk) {
			if (position)
				*position = index;
			return true;
		}
		from = index + name.size();
	}
	return false;
}

bool isDeclaredSignal(const hdl::HdlUnit &scope, const QString &name) {
	for (const hdl::HdlPort &port : scope.ports) {
		if (port.name == name)
			return true;
	}
	for (const hdl::HdlNamed &declaration : scope.declarations) {
		if (declaration.name == name)
			return true;
	}
	return false;
}

const hdl::HdlPort *connectionPort(const hdl::HdlUnit &child, const hdl::HdlConnection &connection) {
	return resolveConnectionPort(child, connection).port;
}

int portIndexOf(const hdl::HdlUnit &unit, const QString &portName) {
	for (int i = 0; i < unit.ports.size(); ++i) {
		if (unit.ports.at(i).name == portName)
			return i;
	}
	return -1;
}

QStringList declaredIdentifiers(const hdl::HdlUnit &scope, const QString &expression) {
	QStringList result;
	for (const QString &name : identifiers(expression)) {
		if (isDeclaredSignal(scope, name) && !result.contains(name))
			result.append(name);
	}
	return result;
}

QVector<hdl::HdlConnection> instanceConnectionsForPort(const hdl::HdlInstance &instance,
	const hdl::HdlUnit &child, const QString &portName, int portIndex, bool allowStar) {
	QVector<hdl::HdlConnection> result;
	const int index = portIndex >= 0 ? portIndex : portIndexOf(child, portName);
	for (const hdl::HdlConnection &connection : instance.connections) {
		const bool matches = !connection.port.isEmpty()
			? connection.port == portName
			: (index >= 0 && connection.position == index);
		if (matches)
			result.append(connection);
	}
	hdl::HdlConnection expanded;
	if (allowStar && starConnectionFor(instance, portName, &expanded))
		result.append(expanded);
	return result;
}

SignalTracer::SignalTracer(QVector<TraceUnit> units, TraceTextProvider provider,
	ModuleNameResolver resolver)
	: m_units(std::move(units)), m_text(std::move(provider)), m_resolver(std::move(resolver)) {
}

QString SignalTracer::resolveName(const QString &moduleName) const {
	return m_resolver ? m_resolver(moduleName) : moduleName;
}

QString traceModeLabel(TraceMode mode) {
	return mode == TraceMode::Drivers ? QStringLiteral("驱动") : QStringLiteral("负载");
}

QString SignalTracer::unitText(const TraceUnit &unit) const {
	if (m_text) {
		const QString text = m_text(unit.file);
		if (!text.isEmpty())
			return text;
	}
	return QString();
}

const TraceUnit *SignalTracer::findUnit(const QString &module, const QString &file,
	int line) const {
	if (!module.isEmpty()) {
		for (const TraceUnit &unit : m_units) {
			if (unit.unit.name == module && (file.isEmpty() || unit.file == file))
				return &unit;
		}
	}
	const TraceUnit *best = nullptr;
	int bestSpan = std::numeric_limits<int>::max();
	for (const TraceUnit &unit : m_units) {
		if (!file.isEmpty() && unit.file != file)
			continue;
		if (line < unit.unit.line)
			continue;
		if (unit.unit.endLine >= 0 && line > unit.unit.endLine)
			continue;
		const int span = unit.unit.endLine < 0
			? std::numeric_limits<int>::max() - unit.unit.line
			: unit.unit.endLine - unit.unit.line;
		if (!best || span < bestSpan) {
			best = &unit;
			bestSpan = span;
		}
	}
	return best;
}

const TraceUnit *SignalTracer::findModule(const QString &module) const {
	for (const TraceUnit &unit : m_units) {
		if (unit.unit.name == module)
			return &unit;
	}
	return nullptr;
}

TraceResult SignalTracer::trace(const QString &signal, const QString &module,
	const QString &file, int line, TraceMode mode) const {
	TraceResult result;
	result.signal = signal;
	result.file = file;
	result.line = std::max(0, line);
	result.mode = mode;
	result.direction = QStringLiteral("未知");
	result.hits.clear();

	const TraceUnit *unit = findUnit(module, file, line);
	const hdl::HdlUnit emptyUnit;
	const hdl::HdlUnit &scope = unit ? unit->unit : emptyUnit;
	const QString scopeFile = unit ? unit->file : file;
	result.module = scope.name;
	result.file = scopeFile;
	const QString text = unit ? unitText(*unit) : QString();
	if (text.isEmpty()) {
		result.notes.append(QStringLiteral("无法读取源文件；请保存后重试"));
		return result;
	}
	const UnitScan scan = scanUnit(text, scope);
	if (!unit)
		result.notes.append(QStringLiteral("未在项目索引中定位到模块；按整份文件做词法扫描"));
	if (m_units.size() <= 1)
		result.notes.append(QStringLiteral("当前未加载工程：只分析当前文件"));

	QString kind;
	int declarationLineValue = -1;
	int declarationColumn = 0;
	result.direction = directionOf(scope, signal, &kind, &declarationLineValue,
		&declarationColumn, scan.starts, scan.clean);
	result.line = declarationLineValue >= 0 ? declarationLineValue : result.line;
	result.column = declarationColumn;

	// 端口声明或信号声明的名字本身不是负载。
	int declarationOccurrenceOffset = -1;
	if (declarationLineValue >= 0 && declarationLineValue < scan.rawStarts.size()) {
		const int start = scan.rawStarts.value(declarationLineValue, 0);
		const int end = scan.raw.indexOf(QLatin1Char('\n'), start);
		const QString declarationLine = scan.raw.mid(start, (end < 0 ? scan.raw.size() : end) - start);
		int index = -1;
		if (containsIdentifier(declarationLine, signal, &index))
			declarationOccurrenceOffset = start + index;
	}

	QSet<QString> keys;
	QVector<QPair<int, int>> lhsRanges;
	QSet<int> instanceConnectionLines;
	QSet<QString> unknownDirectionModules;

	// 1) 本模块实例端口连接。
	QHash<QString, const TraceUnit *> modules;
	for (const TraceUnit &candidate : m_units) {
		if (!modules.contains(candidate.unit.name))
			modules.insert(candidate.unit.name, &candidate);
	}
	for (const hdl::HdlInstance &instance : scope.instances) {
		// 实例位置写的可能是 `define 宏：按索引展开成真实模块名再查，否则这一跳直接丢掉。
		const auto childIt = modules.constFind(resolveName(instance.moduleName));
		if (childIt == modules.constEnd()) {
			result.notes.append(QStringLiteral("子模块 %1 未在工程索引中，端口方向未知")
				.arg(instance.moduleName));
			continue;
		}
		const hdl::HdlUnit &child = childIt.value()->unit;
		// .* 没有写出端口名：按子模块声明的端口展开成同名连接，否则整层跨模块跳转会断在这里。
		QVector<hdl::HdlConnection> connections = instance.connections;
		if (usesStarConnection(instance)) {
			for (const hdl::HdlPort &port : child.ports) {
				hdl::HdlConnection expanded;
				if (starConnectionFor(instance, port.name, &expanded))
					connections.append(expanded);
			}
		}
		// 子模块形式端口名与当前作用域里的信号同名（如外层 input BLK_RAM0 与子模块
		// 的 .BLK_RAM0(...)）时，按端口名匹配会把子模块的内部连线当成外层信号的驱动。
		// 只有端口名不在作用域里声明（用户选中的确实是形式端口本身）才走端口名匹配。
		const bool signalDeclaredInScope = isDeclaredSignal(scope, signal);
		for (const hdl::HdlConnection &connection : connections) {
			const bool expressionMatches = !connection.expression.isEmpty()
				&& containsIdentifier(connection.expression, signal);
			// 选中实例连接里的形式端口（.y(...) 的 y）时，端口本身不在父层声明；
			// 输出端口应进入子模块继续追踪，输入端口则应回到父层实际信号。
			const bool portMatches = !signalDeclaredInScope && !connection.port.isEmpty()
				&& connection.port == signal;
			if (!expressionMatches && !portMatches)
				continue;
			instanceConnectionLines.insert(connection.line);
			const hdl::HdlPort *port = connectionPort(child, connection);
			if (!port || port->direction.isEmpty()) {
				unknownDirectionModules.insert(instance.moduleName);
				continue;
			}
			const bool input = port->direction == QLatin1String("input")
				|| port->direction == QLatin1String("inout");
			const bool output = port->direction == QLatin1String("output")
				|| port->direction == QLatin1String("inout");
			if (expressionMatches) {
				const bool wanted = mode == TraceMode::Loads ? input : output;
				if (!wanted)
					continue;
				TraceHit hit;
				hit.kind = mode == TraceMode::Loads
					? QStringLiteral("实例输入连接") : QStringLiteral("实例输出连接");
				hit.file = scopeFile;
				hit.line = connection.line;
				hit.column = connection.column;
				hit.detail = QStringLiteral("%1 %2 · .%3(%4)").arg(instance.moduleName,
					instance.instanceName, connection.port.isEmpty() ? QStringLiteral("#%1").arg(connection.position + 1)
						: connection.port, connection.expression);
				hit.relatedSignal = port->name;
				hit.relatedModule = child.name;
				hit.relatedFile = childIt.value()->file;
				hit.relatedLine = port->line;
				addHit(&result, &keys, hit);
				continue;
			}
			// 输出端口在驱动模式、输入端口在负载模式下，下一跳在子模块内部。
			if ((mode == TraceMode::Drivers && output)
				|| (mode == TraceMode::Loads && input)) {
				TraceHit hit;
				hit.kind = mode == TraceMode::Drivers
					? QStringLiteral("实例输出端口") : QStringLiteral("实例输入端口");
				hit.file = scopeFile;
				hit.line = connection.line;
				hit.column = connection.column;
				hit.detail = QStringLiteral("%1 %2 · 端口 %3 进入模块 %4").arg(
					instance.moduleName, instance.instanceName, port->name, child.name);
				hit.relatedSignal = port->name;
				hit.relatedModule = child.name;
				hit.relatedFile = childIt.value()->file;
				hit.relatedLine = port->line;
				hit.moduleHop = true;
				addHit(&result, &keys, hit);
			}
			// 输入端口在驱动模式、输出端口在负载模式下，另一跳是父层实际信号。
			if ((mode == TraceMode::Drivers && input)
				|| (mode == TraceMode::Loads && output)) {
				const QStringList related = declaredIdentifiers(scope, connection.expression);
				TraceHit hit;
				hit.kind = mode == TraceMode::Drivers
					? QStringLiteral("实例输入连接") : QStringLiteral("实例输出连接");
				hit.file = scopeFile;
				hit.line = connection.line;
				hit.column = connection.column;
				hit.detail = QStringLiteral("%1 %2 · .%3(%4)").arg(instance.moduleName,
					instance.instanceName, port->name, connection.expression);
				addRelatedHits(&result, &keys, hit, related, scope.name, scopeFile, scope);
			}
		}
	}
	if (!unknownDirectionModules.isEmpty()) {
		QStringList names;
		for (const QString &name : unknownDirectionModules)
			names.append(name);
		names.sort(Qt::CaseInsensitive);
		result.notes.append(QStringLiteral("部分子模块端口方向未知，已跳过：%1")
			.arg(names.join(QStringLiteral(", "))));
	}

	// 2) 本模块内的赋值驱动与引用负载。
	for (const StatementSlice &statement : scan.statements) {
		const QString trimmed = statement.text.trimmed();
		if (trimmed.isEmpty())
			continue;
		const QString word = firstWord(trimmed);
		if (word == QLatin1String("parameter") || word == QLatin1String("localparam")
			|| word == QLatin1String("typedef") || word == QLatin1String("function")
			|| word == QLatin1String("task") || word == QLatin1String("module")
			|| word == QLatin1String("endmodule"))
			continue;

		const bool continuous = word == QLatin1String("assign");
		const QString body = continuous ? trimmed.mid(6).trimmed() : trimmed;
		const int bodyOffset = statement.offset + (statement.text.indexOf(body) >= 0
			? statement.text.indexOf(body) : 0);
		const QStringList assignments = continuous
			? splitTopLevelCommas(body) : QStringList{body};
		for (const QString &assignmentText : assignments) {
			Assignment assignment;
			if (!findTopLevelAssignment(assignmentText, 0, &assignment)) {
				continue;
			}
			const int cut = lastControlSeparator(assignmentText.left(assignment.op));
			const int lhsStart = cut + 1;
			const QString lhsRegion = assignmentText.mid(lhsStart,
				assignment.op - lhsStart);
			const QString lhs = lhsRegion.trimmed();
			const bool inLhs = containsIdentifier(lhs, signal);
			const int lhsAbsolute = bodyOffset + lhsStart
				+ std::max(0, static_cast<int>(lhsRegion.indexOf(lhs)));
			if (inLhs)
				lhsRanges.append({lhsAbsolute, lhsAbsolute + lhs.toUtf8().size()});
			const QString rhs = assignmentText.mid(assignment.op + assignment.opLength);
			const bool inRhs = containsIdentifier(rhs, signal);

			if (mode == TraceMode::Drivers) {
				if (!inLhs)
					continue;
				int occurrence = -1;
				if (containsIdentifier(lhs, signal, &occurrence))
					occurrence = lhsAbsolute + occurrence;
				const int location = occurrence >= 0 ? occurrence : statement.offset;
				const QStringList sources = declaredIdentifiers(scope, rhs);
				TraceHit hit = makeHit(scan, scopeFile,
					continuous ? QStringLiteral("连续赋值")
						: (word == QLatin1String("logic") || word == QLatin1String("wire")
								|| word == QLatin1String("reg") || word == QLatin1String("bit")
							? QStringLiteral("声明初始化") : QStringLiteral("过程赋值")),
					location, snippet(trimmed));
				// 端口连接已单独处理，避免在同一实例连接行重复列一次普通赋值。
				if (instanceConnectionLines.contains(hit.line))
					continue;
				addRelatedHits(&result, &keys, hit, sources, scope.name, scopeFile, scope);
				continue;
			}

			// 负载：signal 在 RHS 被读取，真正接收它的是 LHS 目标信号。
			// 为每个 LHS 目标生成可跳转/可继续的“赋值目标”，而不是只标 RHS 的引用位置。
			if (!inRhs)
				continue;
			for (const QString &destination : identifiers(lhs)) {
				if (destination == signal || !isDeclaredSignal(scope, destination))
					continue;
				int occurrence = -1;
				if (!containsIdentifier(lhsRegion, destination, &occurrence))
					continue;
				TraceHit target = makeHit(scan, scopeFile,
					continuous ? QStringLiteral("连续赋值目标")
						: QStringLiteral("过程赋值目标"),
					bodyOffset + lhsStart + occurrence, snippet(trimmed));
				if (instanceConnectionLines.contains(target.line))
					continue;
				target.relatedSignal = destination;
				target.relatedModule = scope.name;
				target.relatedFile = scopeFile;
				target.relatedLine = declaredLine(scope, destination);
				target.locationIsRelated = true;
				addHit(&result, &keys, target);
			}
		}
	}

	// 3) 父模块实例连接：端口在父层的驱动/负载。
	if (!scope.name.isEmpty()) {
		int portIndex = -1;
		bool inputPort = false;
		bool outputPort = false;
		for (int i = 0; i < scope.ports.size(); ++i) {
			if (scope.ports.at(i).name != signal)
				continue;
			portIndex = i;
			inputPort = scope.ports.at(i).direction == QLatin1String("input")
				|| scope.ports.at(i).direction == QLatin1String("inout");
			outputPort = scope.ports.at(i).direction == QLatin1String("output")
				|| scope.ports.at(i).direction == QLatin1String("inout");
			break;
		}
		if (portIndex >= 0 && ((mode == TraceMode::Drivers && inputPort)
				|| (mode == TraceMode::Loads && outputPort))) {
			for (const TraceUnit &parent : m_units) {
				if (&parent == unit)
					continue;
				for (const hdl::HdlInstance &instance : parent.unit.instances) {
					// 父层可能用宏名例化本模块：展开后再比对，否则回不到父层实际信号。
					if (resolveName(instance.moduleName) != scope.name)
						continue;
					// 父层用 .* 隐式连本端口时，父层要有同名信号才算连上。
					const QVector<hdl::HdlConnection> connections = instanceConnectionsForPort(
						instance, scope, signal, portIndex, isDeclaredSignal(parent.unit, signal));
					for (const hdl::HdlConnection &connection : connections) {
						const QStringList related = declaredIdentifiers(parent.unit,
							connection.expression);
						TraceHit hit;
						hit.kind = mode == TraceMode::Drivers
							? QStringLiteral("父模块输入连接")
							: QStringLiteral("父模块输出连接");
						hit.file = parent.file;
						hit.line = connection.line;
						hit.column = connection.column;
						hit.detail = QStringLiteral("%1 %2 · .%3(%4)").arg(scope.name,
							instance.instanceName, signal, connection.expression);
						addRelatedHits(&result, &keys, hit, related, parent.unit.name,
							parent.file, parent.unit, true);
					}
				}
			}
		}
	}

	// 4) 普通引用（负载）：注释/字符串已抹除，跳过声明名与赋值左侧。
	if (mode == TraceMode::Loads) {
		const QStringList lines = scan.clean.split(QLatin1Char('\n'));
		const int firstLine = std::max(0, scope.line);
		const int lastLine = scope.endLine >= 0 ? scope.endLine : lines.size() - 1;
		for (int lineNumber = firstLine; lineNumber <= lastLine && lineNumber < lines.size();
			++lineNumber) {
			const QString &line = lines.at(lineNumber);
			int from = 0;
			while (from < line.size()) {
				int position = -1;
				if (!containsIdentifier(line.mid(from), signal, &position))
					break;
				position += from;
				from = position + signal.size();
				const int offset = scan.starts.value(lineNumber, 0) + position;
				if (offset == declarationOccurrenceOffset)
					continue;
				bool inLhs = false;
				for (const auto &range : lhsRanges) {
					if (offset >= range.first && offset < range.second) {
						inLhs = true;
						break;
					}
				}
				if (inLhs)
					continue;
				if (instanceConnectionLines.contains(lineNumber))
					continue;
				const QChar prev = position > 0 ? line.at(position - 1) : QChar();
				int next = position + signal.size();
				while (next < line.size() && line.at(next).isSpace())
					++next;
				if (prev == QLatin1Char('.') && next < line.size() && line.at(next) == QLatin1Char('('))
					continue;

				QString kindLabel = QStringLiteral("引用");
				for (const StatementSlice &statement : scan.statements) {
					if (offset < statement.offset || offset >= statement.offset + statement.text.size())
						continue;
					const QString trimmed = statement.text.trimmed();
					const QString word = firstWord(trimmed);
					if (word == QLatin1String("if") || word == QLatin1String("case")
						|| word == QLatin1String("casex") || word == QLatin1String("casez")
						|| word == QLatin1String("while") || word == QLatin1String("for")
						|| word == QLatin1String("assert") || word == QLatin1String("assume")
						|| word == QLatin1String("cover") || word == QLatin1String("wait")) {
						kindLabel = QStringLiteral("条件/控制");
					} else {
						Assignment assignment;
						if (findTopLevelAssignment(statement.text, 0, &assignment)
							&& offset > statement.offset + assignment.op) {
							kindLabel = QStringLiteral("赋值右值");
						} else if (word == QLatin1String("logic") || word == QLatin1String("wire")
							|| word == QLatin1String("reg") || word == QLatin1String("bit")) {
							kindLabel = QStringLiteral("声明初值");
						}
					}
					break;
				}
				TraceHit hit = makeHit(scan, scopeFile, kindLabel, offset, QString());
				addHit(&result, &keys, hit);
			}
		}
	}

	std::sort(result.hits.begin(), result.hits.end(), [](const TraceHit &a, const TraceHit &b) {
		if (a.file != b.file)
			return a.file < b.file;
		if (a.line != b.line)
			return a.line < b.line;
		return a.column < b.column;
	});
	result.notes.append(QStringLiteral("词法级结果：不展开 generate/参数化；端口方向按工程内同名模块判断，"
		"宏名实例按项目索引展开，.* 按子模块端口名展开成同名连接，.*base 要按基址成员匹配、不展开。"));
	return result;
}

} // namespace svedit::analysis
