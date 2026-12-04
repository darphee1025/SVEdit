#include "auto/VerilogAuto.h"
#include "hdl/Preprocessor.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QScopedPointer>
#include <QSet>

#include <algorithm>

namespace svedit::auto_ {
namespace {

// ---------------------------------------------------------------------------
// 文本与 Local Variables
// ---------------------------------------------------------------------------

QString expandEnvironment(const QString &value) {
	static const QRegularExpression re(QStringLiteral(R"(\$\{?([A-Za-z_][A-Za-z0-9_]*)\}?)"));
	QString result;
	int last = 0;
	auto it = re.globalMatch(value);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		result += value.mid(last, match.capturedStart() - last);
		result += qEnvironmentVariable(match.captured(1).toUtf8());
		last = match.capturedEnd();
	}
	result += value.mid(last);
	return result;
}

QString resolvePath(const QString &raw, const QString &baseDir) {
	QString path = raw.trimmed();
	if (path.isEmpty())
		return QString();
	if (path == QLatin1String("~") || path.startsWith(QLatin1String("~/")))
		path = QDir::homePath() + path.mid(1);
	path = expandEnvironment(path);
	if (QFileInfo(path).isAbsolute())
		return QDir::cleanPath(path);
	return QDir::cleanPath(QDir(baseDir).absoluteFilePath(path));
}

QString unescapeLispString(const QString &value) {
	QString out;
	for (int i = 0; i < value.size(); ++i) {
		const QChar ch = value.at(i);
		if (ch == QLatin1Char('\\') && i + 1 < value.size()) {
			const QChar next = value.at(++i);
			switch (next.unicode()) {
			case 'n': out += QLatin1Char('\n'); break;
			case 't': out += QLatin1Char('\t'); break;
			case 'r': out += QLatin1Char('\r'); break;
			default: out += next; break;
			}
			continue;
		}
		out += ch;
	}
	return out;
}

QStringList lispStrings(const QString &valueText) {
	QStringList values;
	static const QRegularExpression quoted(QStringLiteral(R"re("((?:\\.|[^"\\])*)")re"));
	auto it = quoted.globalMatch(valueText);
	while (it.hasNext())
		values << unescapeLispString(it.next().captured(1));
	if (!values.isEmpty())
		return values;
	// 容错：没有引号的 Lisp 列表按空白切分，去掉括号与逗号。
	QString cleaned = valueText;
	cleaned.remove(QLatin1Char('('));
	cleaned.remove(QLatin1Char(')'));
	for (const QString &part : cleaned.split(QRegularExpression(QStringLiteral("\\s+")),
		Qt::SkipEmptyParts)) {
		QString token = part;
		token.remove(QLatin1Char('"'));
		if (!token.isEmpty())
			values << token;
	}
	return values;
}

QString lispValue(const QString &block, const QString &name) {
	int pos = block.indexOf(name);
	if (pos < 0)
		return QString();
	pos += name.size();
	const int colon = block.indexOf(QLatin1Char(':'), pos);
	if (colon < 0)
		return QString();
	int valueStart = colon + 1;
	while (valueStart < block.size() && block.at(valueStart).isSpace()
		&& block.at(valueStart) != QLatin1Char('\n'))
		++valueStart;
	if (valueStart >= block.size() || block.at(valueStart) != QLatin1Char('(')) {
		const int lineEnd = block.indexOf(QLatin1Char('\n'), colon + 1);
		return block.mid(colon + 1, (lineEnd < 0 ? block.size() : lineEnd) - colon - 1);
	}
	const int open = valueStart;
	int depth = 0;
	bool inString = false;
	bool escaped = false;
	for (int i = open; i < block.size(); ++i) {
		const QChar ch = block.at(i);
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
		if (ch == QLatin1Char('('))
			++depth;
		else if (ch == QLatin1Char(')') && --depth == 0)
			return block.mid(open + 1, i - open - 1);
	}
	return QString();
}

int lineStartOf(const QString &text, int position) {
	const int newline = text.lastIndexOf(QLatin1Char('\n'), std::max(0, position - 1));
	return newline < 0 ? 0 : newline + 1;
}

int lineEndOf(const QString &text, int position) {
	const int newline = text.indexOf(QLatin1Char('\n'), position);
	return newline < 0 ? text.size() : newline;
}

QString leadingWhitespace(const QString &text, int position) {
	const int start = lineStartOf(text, position);
	int end = start;
	while (end < text.size() && (text.at(end) == QLatin1Char(' ') || text.at(end) == QLatin1Char('\t')))
		++end;
	return text.mid(start, end - start);
}




struct SignalTerm {
	QString name;
	QString range;
};

struct IntegerExpression {
	QString text;
	int position = 0;
	bool ok = true;

	void skipSpaces() {
		while (position < text.size() && text.at(position).isSpace())
			++position;
	}

	qlonglong parseFactor() {
		skipSpaces();
		if (position >= text.size()) {
			ok = false;
			return 0;
		}
		const QChar ch = text.at(position);
		if (ch == QLatin1Char('-')) {
			++position;
			return -parseFactor();
		}
		if (ch == QLatin1Char('+')) {
			++position;
			return parseFactor();
		}
		if (ch == QLatin1Char('(')) {
			++position;
			const qlonglong value = parseSum();
			skipSpaces();
			if (position >= text.size() || text.at(position) != QLatin1Char(')')) {
				ok = false;
				return 0;
			}
			++position;
			return value;
		}
		if (!ch.isDigit()) {
			ok = false;
			return 0;
		}
		qlonglong value = 0;
		while (position < text.size() && text.at(position).isDigit()) {
			value = value * 10 + text.at(position).digitValue();
			++position;
		}
		return value;
	}

	qlonglong parseProduct() {
		qlonglong value = parseFactor();
		while (ok) {
			skipSpaces();
			if (position >= text.size())
				break;
			const QChar ch = text.at(position);
			if (ch != QLatin1Char('*') && ch != QLatin1Char('/') && ch != QLatin1Char('%'))
				break;
			++position;
			const qlonglong right = parseFactor();
			if (!ok)
				break;
			if ((ch == QLatin1Char('/') || ch == QLatin1Char('%')) && right == 0) {
				ok = false;
				break;
			}
			if (ch == QLatin1Char('*'))
				value *= right;
			else if (ch == QLatin1Char('/'))
				value /= right;
			else
				value %= right;
		}
		return value;
	}

	qlonglong parseSum() {
		qlonglong value = parseProduct();
		while (ok) {
			skipSpaces();
			if (position >= text.size())
				break;
			const QChar ch = text.at(position);
			if (ch != QLatin1Char('+') && ch != QLatin1Char('-'))
				break;
			++position;
			const qlonglong right = parseProduct();
			if (!ok)
				break;
			value = (ch == QLatin1Char('+')) ? value + right : value - right;
		}
		return value;
	}
};

QString simplifyIntegerBound(const QString &bound) {
	IntegerExpression expression;
	expression.text = bound;
	const qlonglong value = expression.parseSum();
	expression.skipSpaces();
	if (!expression.ok || expression.position != expression.text.size())
		return bound.trimmed();
	return QString::number(value);
}

QString simplifiedRange(const QString &range) {
	QString text = range.trimmed();
	if (!text.startsWith(QLatin1Char('[')) || !text.endsWith(QLatin1Char(']')))
		return range;
	const QString inner = text.mid(1, text.size() - 2);
	const QStringList bounds = inner.split(QLatin1Char(':'));
	QStringList result;
	for (const QString &bound : bounds)
		result << simplifyIntegerBound(bound);
	return QLatin1Char('[') + result.join(QLatin1Char(':')) + QLatin1Char(']');
}

bool numericRange(const QString &range, int *high, int *low) {
	static const QRegularExpression re(
		QStringLiteral(R"(^\[\s*(\d+)\s*(?::\s*(\d+)\s*)?\]$)"));
	const QRegularExpressionMatch match = re.match(range.trimmed());
	if (!match.hasMatch())
		return false;
	// 归一化为 [max:min]：`[0:7]` 与 `[7:0]` 是同一组位。
	const int first = match.captured(1).toInt();
	const int second = match.captured(2).isEmpty() ? first : match.captured(2).toInt();
	*high = std::max(first, second);
	*low = std::min(first, second);
	return true;
}

QString mergeRanges(const QString &first, const QString &second, bool *ok) {
	if (ok)
		*ok = true;
	if (first.trimmed().isEmpty())
		return simplifiedRange(second);
	if (second.trimmed().isEmpty())
		return simplifiedRange(first);
	const QString firstSimplified = simplifiedRange(first);
	const QString secondSimplified = simplifiedRange(second);
	if (firstSimplified == secondSimplified)
		return firstSimplified;
	int firstHigh = 0;
	int firstLow = 0;
	int secondHigh = 0;
	int secondLow = 0;
	if (numericRange(firstSimplified, &firstHigh, &firstLow)
		&& numericRange(secondSimplified, &secondHigh, &secondLow)) {
		return QStringLiteral("[%1:%2]").arg(std::max(firstHigh, secondHigh))
			.arg(std::min(firstLow, secondLow));
	}
	if (ok)
		*ok = false;
	return firstSimplified;
}

QStringList splitTopLevel(const QString &text, QChar separator) {
	QStringList parts;
	int depth = 0;
	int start = 0;
	bool inString = false;
	bool escaped = false;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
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
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			depth = std::max(0, depth - 1);
		else if (ch == separator && depth == 0) {
			parts << text.mid(start, i - start);
			start = i + 1;
		}
	}
	parts << text.mid(start);
	return parts;
}

QVector<SignalTerm> connectionSignalTerms(const QString &expression,
	const QString &fallbackWidth, bool allowFallback = true) {
	QVector<SignalTerm> terms;
	QString text = expression.trimmed();
	if (text.isEmpty())
		return terms;
	// 去掉整体外层括号
	while (text.startsWith(QLatin1Char('(')) && text.endsWith(QLatin1Char(')'))) {
		int depth = 0;
		bool wraps = true;
		for (int i = 0; i < text.size(); ++i) {
			if (text.at(i) == QLatin1Char('('))
				++depth;
			else if (text.at(i) == QLatin1Char(')') && --depth == 0) {
				if (i != text.size() - 1)
					wraps = false;
				break;
			}
		}
		if (!wraps)
			break;
		text = text.mid(1, text.size() - 2).trimmed();
	}
	if (text.startsWith(QLatin1Char('{')) && text.endsWith(QLatin1Char('}'))) {
		const QString inner = text.mid(1, text.size() - 2);
		for (const QString &part : splitTopLevel(inner, QLatin1Char(','))) {
			terms += connectionSignalTerms(part, QString(), false);
		}
		return terms;
	}
	static const QRegularExpression simple(
		QStringLiteral(R"(^([A-Za-z_][A-Za-z0-9_$]*)(\s*\[[^\]]*\])?$)"));
	const QRegularExpressionMatch match = simple.match(text);
	if (!match.hasMatch())
		return terms;
	SignalTerm term;
	term.name = match.captured(1);
	term.range = match.captured(2).trimmed();
	if (term.range.isEmpty() && allowFallback)
		term.range = fallbackWidth;
	terms << term;
	return terms;
}

QString lastIdentifier(const QString &text) {
	static const QRegularExpression re(QStringLiteral("[A-Za-z_][A-Za-z0-9_$]*"));
	QString last;
	auto it = re.globalMatch(text);
	while (it.hasNext())
		last = it.next().captured(0);
	return last;
}

QSet<QString> directionAndTypeWords() {
	static const QSet<QString> words{
		QStringLiteral("input"), QStringLiteral("output"), QStringLiteral("inout"),
		QStringLiteral("wire"), QStringLiteral("reg"), QStringLiteral("logic"),
		QStringLiteral("bit"), QStringLiteral("signed"), QStringLiteral("unsigned"),
		QStringLiteral("var"), QStringLiteral("integer"), QStringLiteral("genvar"),
		QStringLiteral("tri"), QStringLiteral("wand"), QStringLiteral("wor"),
		QStringLiteral("supply0"), QStringLiteral("supply1"), QStringLiteral("uwire"),
		QStringLiteral("real"), QStringLiteral("time"), QStringLiteral("realtime"),
		QStringLiteral("shortreal"), QStringLiteral("string"), QStringLiteral("event"),
		QStringLiteral("automatic"), QStringLiteral("static")
	};
	return words;
}

/// 端口表里显式列出的名字；用于 AUTOARG 不重复生成已有端口。
QStringList headerPortNames(const QString &clean, const hdl::HdlUnit &unit) {
	QStringList names;
	if (unit.portListOpenOffset < 0 || unit.portListCloseOffset <= unit.portListOpenOffset)
		return names;
	const QString header = clean.mid(unit.portListOpenOffset + 1,
		unit.portListCloseOffset - unit.portListOpenOffset - 1);
	QStringList segments;
	int depth = 0;
	int start = 0;
	for (int i = 0; i < header.size(); ++i) {
		const QChar ch = header.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			depth = std::max(0, depth - 1);
		else if (ch == QLatin1Char(',') && depth == 0) {
			segments << header.mid(start, i - start);
			start = i + 1;
		}
	}
	segments << header.mid(start);

	const QSet<QString> skip = directionAndTypeWords();
	for (const QString &segment : segments) {
		if (segment.trimmed().isEmpty())
			continue;
		if (!unit.ansiPorts) {
			const QString name = lastIdentifier(segment);
			if (!name.isEmpty())
				names << name;
			continue;
		}
		// ANSI：取顶层最后一个标识符，跳过位宽/数组方括号与方向/类型关键字。
		static const QRegularExpression identifier(QStringLiteral("[A-Za-z_][A-Za-z0-9_$]*"));
		QString name;
		int bracket = 0;
		int i = 0;
		while (i < segment.size()) {
			const QChar ch = segment.at(i);
			if (ch == QLatin1Char('=') && bracket == 0)
				break; // 默认值不参与端口名
			if (ch == QLatin1Char('['))
				++bracket;
			else if (ch == QLatin1Char(']'))
				bracket = std::max(0, bracket - 1);
			else if (bracket == 0 && (ch.isLetter() || ch == QLatin1Char('_')
				|| ch == QLatin1Char('$'))) {
				const int start = i;
				++i;
				while (i < segment.size() && (segment.at(i).isLetterOrNumber()
					|| segment.at(i) == QLatin1Char('_') || segment.at(i) == QLatin1Char('$')))
					++i;
				const QString token = segment.mid(start, i - start);
				if (!skip.contains(token.toLower()))
					name = token;
				continue;
			}
			++i;
		}
		if (!name.isEmpty())
			names << name;
	}
	return names;
}

QSet<QString> assignTargets(const QString &clean) {
	QSet<QString> targets;
	static const QRegularExpression re(
		QStringLiteral(R"(\bassign\s+(?:\[[^\]]*\]\s*)?([A-Za-z_][A-Za-z0-9_$]*))"));
	auto it = re.globalMatch(clean);
	while (it.hasNext())
		targets.insert(it.next().captured(1));
	return targets;
}

// ---------------------------------------------------------------------------
// 模块库（Local Variables）
// ---------------------------------------------------------------------------

class ModuleLibrary {
public:
	ModuleLibrary(QString baseDir, LocalVariables variables, AutoProjectContext project)
		: m_baseDir(std::move(baseDir)), m_variables(std::move(variables)),
		  m_project(std::move(project)) {
	}

	bool resolve(const QString &name, ModuleInfo *info, QStringList *warnings);

private:
	void ensureIndexed(QStringList *warnings);
	bool indexFile(const QString &path, QStringList *warnings);

	QString m_baseDir;
	LocalVariables m_variables;
	AutoProjectContext m_project;
	QHash<QString, ModuleInfo> m_modules;
	QSet<QString> m_indexedFiles;
	QSet<QString> m_warned;
	bool m_indexed = false;
};

void addWarning(QStringList *warnings, QSet<QString> *seen, const QString &message) {
	if (!warnings || !seen || seen->contains(message))
		return;
	seen->insert(message);
	warnings->append(message);
}

bool ModuleLibrary::indexFile(const QString &path, QStringList *warnings) {
	if (m_indexedFiles.contains(path))
		return true;
	m_indexedFiles.insert(path);
	const QFileInfo info(path);
	if (!info.isFile() || !info.isReadable())
		return false;
	if (info.size() > 8 * 1024 * 1024)
		return false;
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return false;
	const QString text = QString::fromUtf8(file.readAll());
	if (!text.contains(QLatin1String("module"), Qt::CaseInsensitive)
		&& !text.contains(QLatin1String("interface"), Qt::CaseInsensitive))
		return true;
	// 子模块端口集合要按项目配置选分支：与大纲/索引/模块图同一口径。
	hdl::PreprocessOptions options;
	options.predefined = m_project.macros;
	for (auto it = m_variables.defines.cbegin(); it != m_variables.defines.cend(); ++it)
		options.predefined.insert(it.key(), it.value()); // 文件内 Local Variables 覆盖项目宏
	options.evaluate = true;
	options.file = path;
	options.includeDirs = m_project.includeDirs;
	options.followIncludes = true;
	const hdl::PreprocessResult pre = hdl::preprocess(text, options);
	const hdl::HdlDocument document = hdl::parseHdl(
		pre.shadow.isEmpty() ? text : pre.shadow);
	for (const hdl::HdlUnit &unit : document.units) {
		if (unit.kind != QLatin1String("module") && unit.kind != QLatin1String("interface")
			&& unit.kind != QLatin1String("program"))
			continue;
		if (!m_modules.contains(unit.name))
			m_modules.insert(unit.name, moduleInfoFromUnit(unit, path));
	}
	return true;
}

void ModuleLibrary::ensureIndexed(QStringList *warnings) {
	if (m_indexed)
		return;
	m_indexed = true;
	QStringList files;
	QSet<QString> seen;
	auto addFile = [&](const QString &path) {
		const QString clean = QDir::cleanPath(path);
		if (!seen.contains(clean)) {
			seen.insert(clean);
			files << clean;
		}
	};
	for (const QString &path : m_variables.files)
		addFile(path);

	QStringList directories = m_variables.directories;
	if (!m_baseDir.isEmpty()) {
		const QString base = QDir::cleanPath(m_baseDir);
		bool hasBase = false;
		for (const QString &dir : directories) {
			if (QDir::cleanPath(dir) == base) {
				hasBase = true;
				break;
			}
		}
		if (!hasBase)
			directories.prepend(base);
	}
	int fileBudget = 800;
	qint64 byteBudget = 32LL * 1024 * 1024;
	QSet<QString> warned;
	for (const QString &directory : directories) {
		QDir dir(directory);
		if (!dir.exists()) {
			addWarning(warnings, &warned,
				QStringLiteral("Local Variables 库目录不存在：%1").arg(directory));
			continue;
		}
		QStringList suffixes = m_variables.extensions;
		if (suffixes.isEmpty())
			suffixes = QStringList{ QStringLiteral(".v"), QStringLiteral(".sv") };
		QStringList filters;
		for (const QString &suffix : suffixes)
			filters << QStringLiteral("*") + suffix;
		const QFileInfoList entries = dir.entryInfoList(filters, QDir::Files | QDir::Readable,
			QDir::Name);
		for (const QFileInfo &entry : entries) {
			if (fileBudget <= 0 || byteBudget <= 0) {
				addWarning(warnings, &warned,
					QStringLiteral("Local Variables 库文件过多，已扫描到上限；未解析的模块请在工程中打开"));
				break;
			}
			if (entry.size() > 4 * 1024 * 1024)
				continue;
			--fileBudget;
			byteBudget -= entry.size();
			addFile(entry.absoluteFilePath());
		}
	}
	for (const QString &path : files)
		indexFile(path, warnings);
}

bool ModuleLibrary::resolve(const QString &name, ModuleInfo *info, QStringList *warnings) {
	if (name.isEmpty())
		return false;
	const auto existing = m_modules.constFind(name);
	if (existing != m_modules.constEnd()) {
		if (info)
			*info = existing.value();
		return true;
	}
	ensureIndexed(warnings);
	const auto loaded = m_modules.constFind(name);
	if (loaded == m_modules.constEnd())
		return false;
	if (info)
		*info = loaded.value();
	return true;
}

// ---------------------------------------------------------------------------
// AUTO 标记
// ---------------------------------------------------------------------------

struct Marker {
	QString kind;
	QString args;
	int start = 0;
	int end = 0;
	int line = 0;
};

QVector<int> buildLineStarts(const QString &text) {
	QVector<int> starts{0};
	for (int i = 0; i < text.size(); ++i) {
		if (text.at(i) == QLatin1Char('\n'))
			starts << i + 1;
	}
	return starts;
}

int lineAt(const QVector<int> &starts, int offset) {
	return static_cast<int>(std::upper_bound(starts.begin(), starts.end(), offset)
		- starts.begin()) - 1;
}

bool insideLineComment(const QString &text, int position) {
	const int lineStart = text.lastIndexOf(QLatin1Char('\n'), std::max(0, position - 1)) + 1;
	const int slash = text.indexOf(QLatin1String("//"), lineStart);
	return slash >= 0 && slash < position;
}

QVector<Marker> findMarkers(const QString &text) {
	static const QRegularExpression re(QStringLiteral(
		R"(/\*\s*(AUTO(?:INSTPARAM|REGINPUT|OUTPUTEVERY|INOUTMODULE|INOUTPARAM|TIEOFF|RESET|SENSE|UNUSED|UNDEF|INOUT|OUTPUT|INPUT|WIRE|REG|INST|ARG)|AS)([\s\S]*?)\*/)"));
	const QVector<int> starts = buildLineStarts(text);
	QVector<Marker> markers;
	auto it = re.globalMatch(text);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		if (insideLineComment(text, match.capturedStart()))
			continue;
		// `AS` 是 `/*AS*/` 的精确别名；`/*ASCII*/` 等以 AS 开头的普通注释不是标记。
		if (match.captured(1) == QLatin1String("AS")
			&& !match.captured(2).trimmed().isEmpty())
			continue;
		Marker marker;
		marker.kind = match.captured(1);
		marker.args = match.captured(2).trimmed();
		marker.start = match.capturedStart();
		marker.end = match.capturedEnd();
		marker.line = lineAt(starts, marker.start);
		markers << marker;
	}
	return markers;
}

QString markerFilterExpression(const QString &args) {
	QString value = args.trimmed();
	if (value.startsWith(QLatin1Char('(')) && value.endsWith(QLatin1Char(')')))
		value = value.mid(1, value.size() - 2).trimmed();
	if (value.size() >= 2 && value.startsWith(QLatin1Char('"')) && value.endsWith(QLatin1Char('"')))
		value = value.mid(1, value.size() - 2);
	return value.trimmed();
}

bool matchesFilter(const QString &name, const QString &args, QStringList *warnings,
	QSet<QString> *warned) {
	const QString pattern = markerFilterExpression(args);
	if (pattern.isEmpty())
		return true;
	bool negate = pattern.startsWith(QLatin1String("?!"));
	QString body = negate ? pattern.mid(2) : pattern;
	if (body.isEmpty())
		return true;
	const QRegularExpression re(body);
	if (!re.isValid()) {
		addWarning(warnings, warned, QStringLiteral("AUTO 正则无效，已忽略：%1").arg(body));
		return true;
	}
	const bool matched = re.match(name).hasMatch();
	return negate ? !matched : matched;
}

QStringList markerArguments(const QString &args) {
	QString inner = args.trimmed();
	if (inner.startsWith(QLatin1Char('(')) && inner.endsWith(QLatin1Char(')')))
		inner = inner.mid(1, inner.size() - 2);
	QStringList result;
	QString current;
	bool inString = false;
	bool escaped = false;
	int depth = 0;
	auto flush = [&] {
		QString value = current.trimmed();
		if (value.size() >= 2 && value.startsWith(QLatin1Char('"'))
			&& value.endsWith(QLatin1Char('"')))
			value = value.mid(1, value.size() - 2);
		value.replace(QLatin1String("\\\""), QStringLiteral("\""));
		value.replace(QLatin1String("\\\\"), QStringLiteral("\\"));
		if (!value.isEmpty())
			result << value;
		current.clear();
	};
	for (const QChar ch : inner) {
		if (inString) {
			current += ch;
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
			current += ch;
			continue;
		}
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
			current += ch;
			continue;
		}
		if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			depth = std::max(0, depth - 1);
			current += ch;
			continue;
		}
		if (ch == QLatin1Char(',') && depth == 0) {
			flush();
			continue;
		}
		current += ch;
	}
	flush();
	return result;
}

bool stripGeneratedBlocks(QString *text, int *removed) {
	const QStringList lines = text->split(QLatin1Char('\n'), Qt::KeepEmptyParts);
	QStringList out;
	bool skipping = false;
	int count = 0;
	static const QRegularExpression beginRe(
		QStringLiteral(R"(^\s*// Beginning of automatic)"));
	for (int i = 0; i < lines.size(); ++i) {
		const QString &line = lines.at(i);
		if (skipping) {
			if (line.contains(QLatin1String("// End of automatics")))
				skipping = false;
			continue;
		}
		out << line;
		if (findMarkers(line).isEmpty())
			continue;
		if (i + 1 < lines.size() && beginRe.match(lines.at(i + 1)).hasMatch()) {
			skipping = true;
			++count;
		}
	}
	*text = out.join(QLatin1Char('\n'));
	if (removed)
		*removed += count;
	return count > 0;
}

/// AS/AUTOSENSE 标记所在的敏感表右括号；找不到返回 -1。
int sensitivityCloseAt(const QString &clean, int markerStart) {
	int at = clean.lastIndexOf(QLatin1Char('@'), std::max(0, markerStart - 1));
	if (at < 0)
		return -1;
	int open = clean.indexOf(QLatin1Char('('), at);
	if (open < 0 || open > markerStart)
		return -1;
	int depth = 0;
	for (int i = open; i < clean.size(); ++i) {
		if (clean.at(i) == QLatin1Char('('))
			++depth;
		else if (clean.at(i) == QLatin1Char(')') && --depth == 0)
			return i;
	}
	return -1;
}

/// AUTOARG/AUTOINST/AUTOINSTPARAM 的旧生成内容没有 Begin/End 包裹（verilog-mode 传统输出），
/// 在解析前整段清掉，避免把旧端口/连接误当成显式内容。
bool stripInlineAutoRegions(QString *text, int *removed) {
	const hdl::HdlDocument document = hdl::parseHdl(*text);
	const QVector<Marker> markers = findMarkers(*text);
	struct Region {
		int position = 0;
		int length = 0;
		QString replacement;
	};
	QVector<Region> regions;
	const QString clean = hdl::sanitizeHdl(*text);
	for (const Marker &marker : markers) {
		const bool isSense = marker.kind == QLatin1String("AS")
			|| marker.kind == QLatin1String("AUTOSENSE");
		if (!isSense && marker.kind != QLatin1String("AUTOARG")
			&& marker.kind != QLatin1String("AUTOINST")
			&& marker.kind != QLatin1String("AUTOINSTPARAM"))
			continue;
		const hdl::HdlUnit *unit = hdl::unitAtLine(document, marker.line);
		if (!unit)
			continue;
		int close = -1;
		if (isSense) {
			close = sensitivityCloseAt(clean, marker.start);
		} else if (marker.kind == QLatin1String("AUTOARG")) {
			if (marker.start > unit->portListOpenOffset
				&& marker.start < unit->portListCloseOffset)
				close = unit->portListCloseOffset;
		} else {
			for (const hdl::HdlInstance &instance : unit->instances) {
				if (marker.kind == QLatin1String("AUTOINST")
					&& marker.start > instance.connectionOpenOffset
					&& marker.start < instance.connectionCloseOffset) {
					close = instance.connectionCloseOffset;
					break;
				}
				if (marker.kind == QLatin1String("AUTOINSTPARAM")
					&& marker.start > instance.parameterOpenOffset
					&& marker.start < instance.parameterCloseOffset) {
					close = instance.parameterCloseOffset;
					break;
				}
			}
		}
		if (close <= marker.end)
			continue;
		const QString region = text->mid(marker.end, close - marker.end);
		if (region.trimmed().isEmpty())
			continue;
		// 区域内若还有 AUTO 标记，说明是用户嵌套写法，保留给后续逐条处理。
		if (!findMarkers(region).isEmpty())
			continue;
		Region edit;
		edit.position = marker.end;
		edit.length = region.size();
		edit.replacement = QLatin1Char('\n') + leadingWhitespace(*text, marker.start);
		regions << edit;
	}
	if (regions.isEmpty())
		return false;
	std::sort(regions.begin(), regions.end(), [](const Region &a, const Region &b) {
		return a.position > b.position;
	});
	for (const Region &region : regions)
		text->replace(region.position, region.length, region.replacement);
	if (removed)
		*removed += regions.size();
	return true;
}



QVector<Marker> findStarMarkers(const QString &text, const QString &clean,
	const hdl::HdlDocument &document, const QVector<Marker> &commentMarkers) {
	QVector<Marker> result;
	const QVector<int> starts = buildLineStarts(clean);
	static const QRegularExpression starRe(QStringLiteral(R"(\.\s*\*)"));
	for (const hdl::HdlUnit &unit : document.units) {
		for (const hdl::HdlInstance &instance : unit.instances) {
			if (instance.connectionOpenOffset < 0
				|| instance.connectionCloseOffset <= instance.connectionOpenOffset)
				continue;
			bool hasAutoInstComment = false;
			for (const Marker &marker : commentMarkers) {
				if ((marker.kind == QLatin1String("AUTOINST")
						|| marker.kind == QLatin1String("AUTOINSTPARAM"))
					&& marker.start > instance.connectionOpenOffset
					&& marker.start < instance.connectionCloseOffset) {
					hasAutoInstComment = true;
					break;
				}
			}
			if (hasAutoInstComment)
				continue;
			const QString content = clean.mid(instance.connectionOpenOffset,
				instance.connectionCloseOffset - instance.connectionOpenOffset);
			const QRegularExpressionMatch match = starRe.match(content);
			if (!match.hasMatch())
				continue;
			Marker marker;
			marker.kind = QStringLiteral("AUTOINSTSTAR");
			marker.start = instance.connectionOpenOffset + match.capturedStart();
			marker.end = instance.connectionOpenOffset + match.capturedEnd();
			marker.line = lineAt(starts, marker.start);
			result << marker;
		}
	}
	Q_UNUSED(text);
	return result;
}

/// 只删除本工具在 .* 后生成的 Begin/End 块，保留用户显式引脚与 .* 本身。
bool stripStarGeneratedBlocks(QString *text, int *removed) {
	const hdl::HdlDocument document = hdl::parseHdl(*text);
	const QString clean = hdl::sanitizeHdl(*text);
	const QVector<Marker> stars = findStarMarkers(*text, clean, document,
		findMarkers(*text));
	if (stars.isEmpty())
		return false;
	QSet<int> starLines;
	for (const Marker &marker : stars)
		starLines.insert(marker.line);
	const QStringList lines = text->split(QLatin1Char('\n'), Qt::KeepEmptyParts);
	QStringList out;
	bool skipping = false;
	int count = 0;
	static const QRegularExpression beginRe(
		QStringLiteral(R"(^\s*// Beginning of automatic AUTOINSTSTAR)"));
	for (int i = 0; i < lines.size(); ++i) {
		if (skipping) {
			if (lines.at(i).contains(QLatin1String("// End of automatics")))
				skipping = false;
			continue;
		}
		out << lines.at(i);
		if (starLines.contains(i) && i + 1 < lines.size()
			&& beginRe.match(lines.at(i + 1)).hasMatch()) {
			skipping = true;
			++count;
		}
	}
	*text = out.join(QLatin1Char('\n'));
	if (removed)
		*removed += count;
	return count > 0;
}

// ---------------------------------------------------------------------------
// AUTO_TEMPLATE
// ---------------------------------------------------------------------------

struct TemplateEntry {
	QString portPattern; ///< 字面端口名或 Emacs 风格正则
	QString expression;  ///< 连接表达式（可含 []、@、\1）
	bool noHookup = false;
	int line = 0;
};

struct TemplateBlock {
	QStringList modules;
	QHash<QString, QString> moduleRegexps; ///< 模块 -> @ 提取正则（可为空）
	QVector<TemplateEntry> entries;
	int startLine = 0;
	int endLine = 0;
};

/// Emacs 正则转 PCRE：\( \) \| 分组/择一，@ 可转成数字捕获组。
QString translateEmacsRegex(const QString &source, bool atToDigits) {
	QString out;
	for (int i = 0; i < source.size(); ++i) {
		const QChar ch = source.at(i);
		if (ch == QLatin1Char('\\') && i + 1 < source.size()) {
			const QChar next = source.at(i + 1);
			if (next == QLatin1Char('(') || next == QLatin1Char(')')
				|| next == QLatin1Char('|')) {
				out += next;
				++i;
				continue;
			}
			if (next == QLatin1Char('\\') && i + 2 < source.size()) {
				const QChar third = source.at(i + 2);
				if (third == QLatin1Char('(') || third == QLatin1Char(')')
					|| third == QLatin1Char('|')) {
					out += third;
					i += 2;
					continue;
				}
			}
			out += ch;
			continue;
		}
		out += ch;
	}
	if (atToDigits)
		out.replace(QLatin1Char('@'), QStringLiteral("([0-9]+)"));
	return out;
}

QString templateInstanceValue(const QString &instanceName, const QString &regexSource) {
	if (!regexSource.trimmed().isEmpty()) {
		const QString pattern = translateEmacsRegex(regexSource, false);
		const QRegularExpression re(pattern);
		if (re.isValid()) {
			const QRegularExpressionMatch match = re.match(instanceName);
			if (match.hasMatch())
				return match.captured(1);
			return QString();
		}
	}
	static const QRegularExpression digits(QStringLiteral("([0-9]+)"));
	const QRegularExpressionMatch match = digits.match(instanceName);
	return match.hasMatch() ? match.captured(1) : QString();
}

/// 模板条目里表达式的左括号；跳过正则中的 \( 与方括号内的字符。
int templateExpressionOpen(const QString &text, int from) {
	int bracketDepth = 0;
	for (int i = from; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('\\')) {
			++i;
			continue;
		}
		if (ch == QLatin1Char('[')) {
			++bracketDepth;
			continue;
		}
		if (ch == QLatin1Char(']')) {
			bracketDepth = std::max(0, bracketDepth - 1);
			continue;
		}
		if (ch == QLatin1Char('(') && bracketDepth == 0)
			return i;
		if (ch == QLatin1Char(';'))
			return -1;
	}
	return -1;
}

QVector<TemplateEntry> parseTemplateEntries(const QString &inner, int baseLine,
	QStringList *warnings) {
	QVector<TemplateEntry> entries;
	int i = 0;
	auto skipComment = [&](int *index) -> bool {
		if (inner.mid(*index, 2) == QLatin1String("//")) {
			const int nl = inner.indexOf(QLatin1Char('\n'), *index);
			*index = nl < 0 ? inner.size() : nl + 1;
			return true;
		}
		if (inner.mid(*index, 2) == QLatin1String("/*")) {
			const int end = inner.indexOf(QLatin1String("*/"), *index + 2);
			*index = end < 0 ? inner.size() : end + 2;
			return true;
		}
		return false;
	};
	while (i < inner.size()) {
		if (inner.at(i).isSpace()) {
			++i;
			continue;
		}
		if (skipComment(&i))
			continue;
		if (inner.at(i) != QLatin1Char('.')) {
			++i;
			continue;
		}
		const int entryStart = i;
		const int exprOpen = templateExpressionOpen(inner, i + 1);
		if (exprOpen < 0)
			break;
		const QString portPattern = inner.mid(i + 1, exprOpen - i - 1).trimmed();
		int depth = 1;
		bool inString = false;
		bool escaped = false;
		int j = exprOpen + 1;
		for (; j < inner.size(); ++j) {
			const QChar ch = inner.at(j);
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
			if (ch == QLatin1Char('\\')) {
				++j;
				continue;
			}
			if (ch == QLatin1Char('('))
				++depth;
			else if (ch == QLatin1Char(')') && --depth == 0)
				break;
		}
		if (j >= inner.size()) {
			if (warnings)
				*warnings << QStringLiteral("AUTO_TEMPLATE 条目括号未闭合（行 %1）")
					.arg(baseLine + inner.left(entryStart).count(QLatin1Char('\n')) + 1);
			break;
		}
		const QString expression = inner.mid(exprOpen + 1, j - exprOpen - 1).trimmed();
		const int entryLine = baseLine + inner.left(entryStart).count(QLatin1Char('\n'));
		// 从条目右括号扫到下一个条目的 '.'，期间可能出现 AUTONOHOOKUP 注释。
		int next = j + 1;
		QString tail;
		while (next < inner.size()) {
			if (inner.mid(next, 2) == QLatin1String("//")) {
				const int nl = inner.indexOf(QLatin1Char('\n'), next);
				const int stop = nl < 0 ? inner.size() : nl;
				tail += inner.mid(next, stop - next);
				next = stop;
				continue;
			}
			if (inner.mid(next, 2) == QLatin1String("/*")) {
				const int endComment = inner.indexOf(QLatin1String("*/"), next + 2);
				const int stop = endComment < 0 ? inner.size() : endComment + 2;
				tail += inner.mid(next, stop - next);
				next = stop;
				continue;
			}
			const QChar ch = inner.at(next);
			if (ch == QLatin1Char('.') || ch == QLatin1Char(';'))
				break;
			tail += ch;
			++next;
		}
		if (!portPattern.isEmpty()) {
			TemplateEntry entry;
			entry.portPattern = portPattern;
			entry.expression = expression;
			entry.noHookup = tail.contains(QLatin1String("AUTONOHOOKUP"));
			entry.line = entryLine;
			entries << entry;
		}
		i = next;
	}
	return entries;
}

QVector<TemplateBlock> parseAutoTemplates(const QString &text, QStringList *warnings) {
	QVector<TemplateBlock> blocks;
	const QVector<int> starts = buildLineStarts(text);
	int i = 0;
	while (i < text.size()) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('"')) {
			++i;
			while (i < text.size()) {
				if (text.at(i) == QLatin1Char('\\')) {
					i += 2;
					continue;
				}
				if (text.at(i++) == QLatin1Char('"'))
					break;
			}
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < text.size()
			&& text.at(i + 1) == QLatin1Char('/')) {
			const int nl = text.indexOf(QLatin1Char('\n'), i);
			i = nl < 0 ? text.size() : nl + 1;
			continue;
		}
		if (ch == QLatin1Char('/') && i + 1 < text.size()
			&& text.at(i + 1) == QLatin1Char('*')) {
			const int commentStart = i;
			const int end = text.indexOf(QLatin1String("*/"), i + 2);
			if (end < 0)
				break;
			const QString content = text.mid(i + 2, end - i - 2);
			i = end + 2;
			if (!content.contains(QLatin1String("AUTO_TEMPLATE")))
				continue;
			const int firstAuto = content.indexOf(QLatin1String("AUTO_TEMPLATE"));
			int open = -1;
			bool inString = false;
			bool escaped = false;
			for (int k = firstAuto; k < content.size(); ++k) {
				const QChar c = content.at(k);
				if (inString) {
					if (escaped)
						escaped = false;
					else if (c == QLatin1Char('\\'))
						escaped = true;
					else if (c == QLatin1Char('"'))
						inString = false;
					continue;
				}
				if (c == QLatin1Char('"')) {
					inString = true;
					continue;
				}
				if (c == QLatin1Char('(')) {
					open = k;
					break;
				}
			}
			if (open < 0)
				continue;
			static const QRegularExpression moduleRe(QStringLiteral(
				R"re(([A-Za-z_][A-Za-z0-9_$]*)\s+AUTO_TEMPLATE(?:\s+"((?:\\.|[^"])*)")?)re"));
			TemplateBlock block;
			auto it = moduleRe.globalMatch(content.left(open));
			while (it.hasNext()) {
				const QRegularExpressionMatch match = it.next();
				const QString module = match.captured(1);
				block.modules << module;
				block.moduleRegexps.insert(module, match.captured(2));
			}
			if (block.modules.isEmpty())
				continue;
			int depth = 1;
			inString = false;
			escaped = false;
			int close = -1;
			for (int k = open + 1; k < content.size(); ++k) {
				const QChar c = content.at(k);
				if (inString) {
					if (escaped)
						escaped = false;
					else if (c == QLatin1Char('\\'))
						escaped = true;
					else if (c == QLatin1Char('"'))
						inString = false;
					continue;
				}
				if (c == QLatin1Char('"')) {
					inString = true;
					continue;
				}
				if (c == QLatin1Char('\\')) {
					++k;
					continue;
				}
				if (c == QLatin1Char('('))
					++depth;
				else if (c == QLatin1Char(')') && --depth == 0) {
					close = k;
					break;
				}
			}
			if (close < 0) {
				if (warnings)
					*warnings << QStringLiteral("AUTO_TEMPLATE 未闭合（行 %1）")
						.arg(lineAt(starts, commentStart) + 1);
				continue;
			}
			const int innerStart = commentStart + 2 + open + 1;
			const int baseLine = lineAt(starts, innerStart);
			const QString inner = content.mid(open + 1, close - open - 1);
			block.entries = parseTemplateEntries(inner, baseLine, warnings);
			block.startLine = lineAt(starts, commentStart);
			block.endLine = lineAt(starts, end);
			blocks << block;
		} else {
			++i;
		}
	}
	return blocks;
}

const TemplateBlock *findTemplate(const QVector<TemplateBlock> &templates,
	const hdl::HdlUnit &unit, int instanceLine, const QString &moduleName) {
	const TemplateBlock *above = nullptr;
	const TemplateBlock *below = nullptr;
	for (const TemplateBlock &block : templates) {
		if (!block.modules.contains(moduleName))
			continue;
		if (block.startLine < unit.line)
			continue;
		if (unit.closed() && block.endLine > unit.endLine)
			continue;
		if (block.endLine < instanceLine) {
			if (!above || block.endLine > above->endLine)
				above = &block;
		} else if (block.startLine > instanceLine) {
			if (!below || block.startLine < below->startLine)
				below = &block;
		}
	}
	return above ? above : below;
}


QString lispAtom(const QString &text, int *position, const QString &atValue,
	const QMap<QString, QString> &macros, bool *ok);

QString lispNumeric(const QString &value, bool *ok) {
	bool numberOk = false;
	const qlonglong number = value.trimmed().toLongLong(&numberOk);
	*ok = numberOk;
	return numberOk ? QString::number(number) : QString();
}

QString lispAtom(const QString &text, int *position, const QString &atValue,
	const QMap<QString, QString> &macros, bool *ok) {
	if (ok)
		*ok = true;
	while (*position < text.size() && text.at(*position).isSpace())
		++*position;
	if (*position >= text.size()) {
		*ok = false;
		return QString();
	}
	const QChar ch = text.at(*position);
	if (ch == QLatin1Char('(')) {
		++*position;
		while (*position < text.size() && text.at(*position).isSpace())
			++*position;
		const int opStart = *position;
		while (*position < text.size() && (text.at(*position).isLetter()
			|| text.at(*position) == QLatin1Char('-') || text.at(*position) == QLatin1Char('+')
			|| text.at(*position) == QLatin1Char('*') || text.at(*position) == QLatin1Char('/')
			|| text.at(*position) == QLatin1Char('%')))
			++*position;
		const QString op = text.mid(opStart, *position - opStart);
		QVector<QString> arguments;
		while (true) {
			while (*position < text.size() && text.at(*position).isSpace())
				++*position;
			if (*position >= text.size()) {
				*ok = false;
				return QString();
			}
			if (text.at(*position) == QLatin1Char(')')) {
				++*position;
				break;
			}
			const QString value = lispAtom(text, position, atValue, macros, ok);
			if (!*ok)
				return QString();
			arguments << value;
		}
		if (op == QLatin1String("number-to-string")) {
			if (arguments.size() != 1) {
				*ok = false;
				return QString();
			}
			return arguments.first();
		}
		if (op == QLatin1String("string-to-number")) {
			if (arguments.size() != 1) {
				*ok = false;
				return QString();
			}
			return lispNumeric(arguments.first(), ok);
		}
		if (op == QLatin1String("concat")) {
			QString out;
			for (const QString &argument : arguments)
				out += argument;
			return out;
		}
		QVector<qlonglong> numbers;
		for (const QString &argument : arguments) {
			bool numberOk = false;
			const qlonglong number = argument.trimmed().toLongLong(&numberOk);
			if (!numberOk) {
				*ok = false;
				return QString();
			}
			numbers << number;
		}
		if (op == QLatin1String("-")) {
			if (numbers.isEmpty()) {
				*ok = false;
				return QString();
			}
			qlonglong value = numbers.first();
			if (numbers.size() == 1)
				return QString::number(-value);
			for (int i = 1; i < numbers.size(); ++i)
				value -= numbers.at(i);
			return QString::number(value);
		}
		qlonglong value = (op == QLatin1String("*")) ? 1 : 0;
		if (op == QLatin1String("+") || op == QLatin1String("*")) {
			for (qlonglong number : numbers)
				value = (op == QLatin1String("+")) ? value + number : value * number;
			return QString::number(value);
		}
		if (op == QLatin1String("/") || op == QLatin1String("%")) {
			if (numbers.isEmpty()) {
				*ok = false;
				return QString();
			}
			value = numbers.first();
			for (int i = 1; i < numbers.size(); ++i) {
				if (numbers.at(i) == 0) {
					*ok = false;
					return QString();
				}
				value = (op == QLatin1String("/")) ? value / numbers.at(i)
					: value % numbers.at(i);
			}
			return QString::number(value);
		}
		*ok = false;
		return QString();
	}
	if (ch == QLatin1Char('@')) {
		++*position;
		return atValue;
	}
	if (ch == QLatin1Char('"')) {
		++*position;
		QString value;
		while (*position < text.size()) {
			const QChar c = text.at(*position);
			if (c == QLatin1Char('\\\\') && *position + 1 < text.size()) {
				value += text.at(*position + 1);
				*position += 2;
				continue;
			}
			++*position;
			if (c == QLatin1Char('"'))
				return value;
			value += c;
		}
		*ok = false;
		return QString();
	}
	if (ch.isDigit() || (ch == QLatin1Char('-') && *position + 1 < text.size()
		&& text.at(*position + 1).isDigit())) {
		const int start = *position;
		if (text.at(*position) == QLatin1Char('-'))
			++*position;
		while (*position < text.size() && text.at(*position).isDigit())
			++*position;
		return text.mid(start, *position - start);
	}
	if (ch.isLetter() || ch == QLatin1Char('_')) {
		const int start = *position;
		while (*position < text.size() && (text.at(*position).isLetterOrNumber()
			|| text.at(*position) == QLatin1Char('_') || text.at(*position) == QLatin1Char('-')))
			++*position;
		const QString symbol = text.mid(start, *position - start);
		if (symbol.startsWith(QLatin1String("vh-"))) {
			QString value = macros.value(symbol.mid(3));
			if (value.startsWith(QLatin1Char('`')))
				value = value.mid(1);
			if (value.size() >= 2 && value.startsWith(QLatin1Char('"'))
				&& value.endsWith(QLatin1Char('"')))
				value = value.mid(1, value.size() - 2);
			return value.trimmed();
		}
		*ok = false;
		return QString();
	}
	*ok = false;
	return QString();
}

QString evalTemplateLisp(const QString &expression, const QString &atValue,
	const QMap<QString, QString> &macros, bool *ok) {
	int position = 0;
	*ok = true;
	const QString value = lispAtom(expression, &position, atValue, macros, ok);
	if (!*ok)
		return QString();
	while (position < expression.size() && expression.at(position).isSpace())
		++position;
	if (position != expression.size()) {
		*ok = false;
		return QString();
	}
	return value;
}

struct TemplateMatch {
	bool matched = false;
	QString expression;
	bool noHookup = false;
	bool lisp = false;
	QString warning;
};

TemplateMatch applyTemplate(const TemplateBlock &block, const QString &moduleName,
	const QString &instanceName, const ModulePort &port,
	const QMap<QString, QString> &macros) {
	TemplateMatch result;
	const TemplateEntry *entry = nullptr;
	QRegularExpressionMatch portMatch;
	for (const TemplateEntry &candidate : block.entries) {
		if (candidate.portPattern == port.name) {
			entry = &candidate;
			break;
		}
	}
	if (!entry) {
		for (const TemplateEntry &candidate : block.entries) {
			const QString pattern = translateEmacsRegex(candidate.portPattern, true);
			const QRegularExpression re(QStringLiteral("^%1$").arg(pattern));
			if (!re.isValid())
				continue;
			const QRegularExpressionMatch match = re.match(port.name);
			if (match.hasMatch()) {
				entry = &candidate;
				portMatch = match;
				break;
			}
		}
	}
	if (!entry)
		return result;
	result.matched = true;
	result.expression = entry->expression;
	result.noHookup = entry->noHookup;
	const QString regexSource = block.moduleRegexps.value(moduleName);
	const QString atValue = templateInstanceValue(instanceName, regexSource);
	QString expression = result.expression;
	int search = 0;
	while ((search = expression.indexOf(QLatin1String("@\""), search)) >= 0) {
		int end = search + 2;
		bool escaped = false;
		while (end < expression.size()) {
			if (escaped) {
				escaped = false;
			} else if (expression.at(end) == QLatin1Char('\\')) {
				escaped = true;
			} else if (expression.at(end) == QLatin1Char('"')) {
				++end;
				break;
			}
			++end;
		}
		if (end > expression.size() || !expression.mid(end - 1, 1).startsWith(QLatin1Char('"'))) {
			result.lisp = true;
			result.expression = port.name + port.width;
			result.warning = QStringLiteral(
				"AUTO_TEMPLATE 的 Lisp 表达式括号不完整，%1.%2 已退回同名连接")
				.arg(instanceName, port.name);
			return result;
		}
		const QString lisp = expression.mid(search + 2, end - search - 3);
		bool ok = false;
		const QString value = evalTemplateLisp(lisp, atValue, macros, &ok);
		if (!ok) {
			result.lisp = true;
			result.expression = port.name + port.width;
			result.warning = QStringLiteral(
				"AUTO_TEMPLATE 的 Lisp 表达式暂不支持，%1.%2 已退回同名连接")
				.arg(instanceName, port.name);
			return result;
		}
		expression.replace(search, end - search, value);
		search += value.size();
	}
	// [].[@]：多维数组取一个元素，宽度信息以注释保留（与 verilog-mode 输出一致）。
	static const QRegularExpression arrayIndex(
		QStringLiteral(R"(\[\]\.\[([^\]]*)\])"));
	const QRegularExpressionMatch arrayMatch = arrayIndex.match(expression);
	if (arrayMatch.hasMatch()) {
		QString index = arrayMatch.captured(1).trimmed();
		index.replace(QLatin1Char('@'), atValue);
		QString replacement = QLatin1Char('[') + index + QLatin1Char(']');
		if (!port.width.isEmpty())
			replacement += QStringLiteral("/*%1.[%2]*/").arg(port.width, index);
		expression.replace(arrayMatch.capturedStart(), arrayMatch.capturedLength(),
			replacement);
	}
	result.expression = expression;
	result.expression.replace(QLatin1Char('@'), atValue);
	for (int group = 1; group <= 9; ++group) {
		const QString backref = QStringLiteral("\\%1").arg(group);
		if (result.expression.contains(backref))
			result.expression.replace(backref, portMatch.captured(group));
	}
	int bracket = result.expression.indexOf(QStringLiteral("[]"));
	if (bracket >= 0) {
		result.expression.replace(bracket, 2, port.width);
		while ((bracket = result.expression.indexOf(QStringLiteral("[]"))) >= 0)
			result.expression.remove(bracket, 2);
	}
	return result;
}


// ---------------------------------------------------------------------------
// always 块与赋值分析
// ---------------------------------------------------------------------------

struct AutoToken {
	QString text;
	int offset = 0;
};

bool autoWordChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

QVector<AutoToken> autoTokens(const QString &text) {
	QVector<AutoToken> tokens;
	int i = 0;
	while (i < text.size()) {
		const QChar ch = text.at(i);
		if (ch.isSpace()) {
			++i;
			continue;
		}
		if (autoWordChar(ch)) {
			const int start = i;
			while (i < text.size() && autoWordChar(text.at(i)))
				++i;
			tokens.append({text.mid(start, i - start), start});
			continue;
		}
		if (ch.isDigit()) {
			const int start = i;
			while (i < text.size() && (autoWordChar(text.at(i)) || text.at(i) == QLatin1Char('\'')))
				++i;
			tokens.append({text.mid(start, i - start), start});
			continue;
		}
		tokens.append({QString(ch), i});
		++i;
	}
	return tokens;
}

int autoMatchBracket(const QVector<AutoToken> &tokens, int openIndex, const QString &open,
	const QString &close) {
	int depth = 0;
	for (int i = openIndex; i < tokens.size(); ++i) {
		if (tokens.at(i).text == open)
			++depth;
		else if (tokens.at(i).text == close && --depth == 0)
			return i;
	}
	return -1;
}

struct AlwaysBlock {
	QString keyword;
	bool hasSensitivity = false;
	int sensitivityOpen = -1;
	int sensitivityClose = -1;
	int bodyStart = -1;
	int bodyEnd = -1;
};

QVector<AlwaysBlock> findAlwaysBlocks(const QString &clean) {
	const QVector<AutoToken> tokens = autoTokens(clean);
	QVector<AlwaysBlock> blocks;
	for (int i = 0; i < tokens.size(); ++i) {
		const QString keyword = tokens.at(i).text.toLower();
		if (keyword != QLatin1String("always") && keyword != QLatin1String("always_comb")
			&& keyword != QLatin1String("always_ff") && keyword != QLatin1String("always_latch"))
			continue;
		int j = i + 1;
		AlwaysBlock block;
		block.keyword = keyword;
		if (j < tokens.size() && tokens.at(j).text == QLatin1String("@")) {
			++j;
			if (j < tokens.size() && tokens.at(j).text == QLatin1String("*"))
				++j;
			else if (j < tokens.size() && tokens.at(j).text == QLatin1String("(")) {
				const int close = autoMatchBracket(tokens, j, QStringLiteral("("),
					QStringLiteral(")"));
				if (close < 0)
					continue;
				block.hasSensitivity = true;
				block.sensitivityOpen = tokens.at(j).offset;
				block.sensitivityClose = tokens.at(close).offset;
				j = close + 1;
			}
		}
		if (j >= tokens.size())
			continue;
		block.bodyStart = tokens.at(j).offset;
		int depth = 0;
		bool opened = false;
		int endToken = -1;
		for (int k = j; k < tokens.size(); ++k) {
			const QString token = tokens.at(k).text.toLower();
			if (token == QLatin1String("begin") || token == QLatin1String("case")
				|| token == QLatin1String("casex") || token == QLatin1String("casez")
				|| token == QLatin1String("fork")) {
				++depth;
				opened = true;
			} else if (token == QLatin1String("end") || token == QLatin1String("endcase")
				|| token == QLatin1String("join") || token == QLatin1String("join_any")
				|| token == QLatin1String("join_none")) {
				--depth;
				if (opened && depth <= 0) {
					if (k + 1 < tokens.size()
						&& tokens.at(k + 1).text.compare(QLatin1String("else"),
							Qt::CaseInsensitive) == 0) {
						// if/else 链：else 分支仍属于同一条 always 语句。
						opened = false;
						continue;
					}
					endToken = k;
					break;
				}
			} else if (token == QLatin1String(";") && !opened && depth == 0) {
				if (k + 1 < tokens.size()
					&& tokens.at(k + 1).text.compare(QLatin1String("else"),
						Qt::CaseInsensitive) == 0)
					continue;
				endToken = k;
				break;
			}
		}
		if (endToken < 0)
			continue;
		block.bodyEnd = tokens.at(endToken).offset + tokens.at(endToken).text.size();
		blocks << block;
	}
	return blocks;
}

const AlwaysBlock *alwaysContaining(const QVector<AlwaysBlock> &blocks, int position,
	bool sensitivity) {
	for (const AlwaysBlock &block : blocks) {
		if (sensitivity) {
			if (block.hasSensitivity && position > block.sensitivityOpen
				&& position < block.sensitivityClose)
				return &block;
		} else if (position >= block.bodyStart && position < block.bodyEnd) {
			return &block;
		}
	}
	return nullptr;
}

QHash<QString, bool> assignedSignals(const QString &clean, int start, int end) {
	QHash<QString, bool> result;
	if (start < 0 || end <= start || end > clean.size())
		return result;
	static const QRegularExpression re(QStringLiteral(
		R"(([A-Za-z_][A-Za-z0-9_$]*)\s*(?:\[[^\]]*\]\s*)?(<=|=(?!=)))"));
	auto it = re.globalMatch(clean.mid(start, end - start));
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		const QString name = match.captured(1);
		const bool nonBlocking = match.captured(2) == QLatin1String("<=");
		if (!result.contains(name) || nonBlocking)
			result.insert(name, nonBlocking);
	}
	return result;
}

QSet<QString> identifiersIn(const QString &text, int start, int end) {
	QSet<QString> result;
	if (start < 0 || end <= start || end > text.size())
		return result;
	static const QRegularExpression re(QStringLiteral("[A-Za-z_][A-Za-z0-9_$]*"));
	auto it = re.globalMatch(text.mid(start, end - start));
	while (it.hasNext())
		result.insert(it.next().captured(0));
	return result;
}

QHash<QString, QString> signalWidths(const hdl::HdlUnit &unit) {
	QHash<QString, QString> widths;
	for (const hdl::HdlPort &port : unit.ports) {
		if (!port.name.isEmpty())
			widths.insert(port.name, simplifiedRange(port.width));
	}
	for (const hdl::HdlNamed &declaration : unit.declarations) {
		if (!declaration.name.isEmpty() && !declaration.width.isEmpty())
			widths.insert(declaration.name, simplifiedRange(declaration.width));
	}
	return widths;
}

QString zeroLiteral(const QString &width) {
	static const QRegularExpression numeric(
		QStringLiteral(R"(^\[\s*(\d+)\s*:\s*(\d+)\s*\]$)"));
	const QRegularExpressionMatch match = numeric.match(simplifiedRange(width));
	if (match.hasMatch()) {
		const int high = match.captured(1).toInt();
		const int low = match.captured(2).toInt();
		const int bits = std::abs(high - low) + 1;
		return QStringLiteral("%1'h0").arg(bits);
	}
	if (width.trimmed().isEmpty())
		return QStringLiteral("1'h0");
	return QStringLiteral("'0");
}


// ---------------------------------------------------------------------------
// 模块 AUTO 数据
// ---------------------------------------------------------------------------

struct SigUse {
	QString name;
	QString width;
	QString instance;
	QString module;
};

struct AutoDecl {
	QString name;
	QString width;
	QString direction; ///< input / output / inout / wire / reg / parameter
	QString source;
	QString type; ///< logic 等可保留的类型；wire/reg 由 direction 表达
};

QHash<QString, QString> instanceParameterValues(const hdl::HdlInstance &instance) {
	QHash<QString, QString> values;
	for (const hdl::HdlConnection &connection : instance.parameterConnections) {
		if (!connection.port.isEmpty() && !connection.expression.trimmed().isEmpty())
			values.insert(connection.port, connection.expression.trimmed());
	}
	return values;
}

QString substitutedWidth(const QString &width,
	const QHash<QString, QString> &parameterValues, bool enabled) {
	if (!enabled || width.trimmed().isEmpty())
		return width;
	QString inner = width.trimmed();
	if (inner.startsWith(QLatin1Char('[')) && inner.endsWith(QLatin1Char(']')))
		inner = inner.mid(1, inner.size() - 2);
	const QStringList bounds = splitTopLevel(inner, QLatin1Char(':'));
	QStringList replaced;
	for (QString bound : bounds) {
		for (auto it = parameterValues.constBegin(); it != parameterValues.constEnd(); ++it) {
			const QRegularExpression re(QStringLiteral("\\b%1\\b")
				.arg(QRegularExpression::escape(it.key())));
			bound.replace(re, it.value());
		}
		replaced << simplifyIntegerBound(bound);
	}
	return QLatin1Char('[') + replaced.join(QLatin1Char(':')) + QLatin1Char(']');
}

QString interfaceConnection(const ModulePort &port) {
	if (port.modport.isEmpty())
		return port.name;
	return port.name + QLatin1Char('.') + port.modport;
}

struct ModuleAutoData {
	QSet<QString> declared;
	QSet<QString> headerNames;
	QSet<QString> typed;
	QSet<QString> assignTargets;
	QSet<QString> portNames;
	QSet<QString> paramNames;
	QSet<QString> connectedInputs;
	QSet<QString> connectedInouts;
	QSet<QString> memoryNames;
	QVector<SigUse> subInputs;
	QVector<SigUse> subOutputs;
	QVector<SigUse> subInouts;
	QHash<QString, SigUse> inputByName;
	QHash<QString, SigUse> outputByName;
	QHash<QString, SigUse> inoutByName;
};

QString sourceSuffix(const SigUse &signal, bool from) {
	if (signal.instance.isEmpty())
		return QString();
	return QStringLiteral("  // %1 %2 of %3")
		.arg(from ? QStringLiteral("From") : QStringLiteral("To"), signal.instance, signal.module);
}

QString tieOffValue(const QString &name, const QString &width,
	const LocalVariables &settings) {
	QString value;
	if (settings.resetWidths == QLatin1String("nil"))
		value = QStringLiteral("0");
	else if (settings.resetWidths == QLatin1String("unbased"))
		value = QStringLiteral("'0");
	else
		value = zeroLiteral(width);
	if (!settings.activeLowRegexp.trimmed().isEmpty()) {
		const QRegularExpression re(settings.activeLowRegexp);
		if (re.isValid() && re.match(name).hasMatch())
			value.prepend(QLatin1Char('~'));
	}
	return value;
}

QString resetValue(const QString &name, const QString &width,
	const LocalVariables &settings) {
	QString value;
	if (settings.resetWidths == QLatin1String("nil"))
		value = QStringLiteral("0");
	else if (settings.resetWidths == QLatin1String("unbased"))
		value = QStringLiteral("'0");
	else
		value = zeroLiteral(width);
	if (!settings.activeLowRegexp.trimmed().isEmpty()) {
		const QRegularExpression re(settings.activeLowRegexp);
		if (re.isValid() && re.match(name).hasMatch())
			value.prepend(QLatin1Char('~'));
	}
	return value;
}

QString sourceSuffixLabeled(const SigUse &signal, const QString &label) {
	if (signal.instance.isEmpty())
		return QString();
	return QStringLiteral("  // %1 %2 of %3")
		.arg(label, signal.instance, signal.module);
}

QVector<AutoDecl> sortedDeclarations(QVector<AutoDecl> declarations) {
	std::sort(declarations.begin(), declarations.end(), [](const AutoDecl &a, const AutoDecl &b) {
		return a.name < b.name;
	});
	return declarations;
}

void addSigUse(QHash<QString, SigUse> *map, QVector<QString> *order,
	const SigUse &signal, bool *mergeOk = nullptr) {
	if (signal.name.isEmpty())
		return;
	const auto existing = map->constFind(signal.name);
	if (existing != map->constEnd()) {
		SigUse updated = existing.value();
		updated.width = mergeRanges(updated.width, signal.width, mergeOk);
		map->insert(signal.name, updated);
		return;
	}
	map->insert(signal.name, signal);
	order->append(signal.name);
}

struct ResolveContext {
	QHash<QString, ModuleInfo> sameFile;
	ModuleResolver project;
	QScopedPointer<ModuleLibrary> library;
	QHash<QString, ModuleInfo> resolved;
	QSet<QString> failed;
	QString baseDir;
	QStringList warnings;
	QSet<QString> warned;
	QMap<QString, QString> macros;
};

ModuleInfo resolveModule(ResolveContext *context, const QString &name) {
	if (name.isEmpty())
		return ModuleInfo();
	const auto cached = context->resolved.constFind(name);
	if (cached != context->resolved.constEnd())
		return cached.value();
	if (context->failed.contains(name))
		return ModuleInfo();
	ModuleInfo info;
	const auto same = context->sameFile.constFind(name);
	if (same != context->sameFile.constEnd()) {
		info = same.value();
	} else if (context->project && context->project(name, &info) && info.isValid()) {
		// 项目索引命中
	} else {
		if (context->library.isNull() || !context->library->resolve(name, &info,
			&context->warnings)) {
			context->failed.insert(name);
			return ModuleInfo();
		}
	}
	context->resolved.insert(name, info);
	return info;
}


ModuleAutoData computeModuleData(const QString &text, const QString &clean,
	const hdl::HdlUnit &unit, ResolveContext *context, const QVector<Marker> &markers,
	const QVector<TemplateBlock> &templates, const LocalVariables &variables) {
	ModuleAutoData data;
	for (const hdl::HdlPort &port : unit.ports) {
		if (!port.name.isEmpty()) {
			data.declared.insert(port.name);
			if (!port.direction.isEmpty())
				data.portNames.insert(port.name);
			if (!port.type.isEmpty())
				data.typed.insert(port.name);
		}
	}
	for (const hdl::HdlNamed &declaration : unit.declarations) {
		if (!declaration.name.isEmpty()) {
			data.declared.insert(declaration.name);
			data.typed.insert(declaration.name);
			if (!declaration.memory.isEmpty())
				data.memoryNames.insert(declaration.name);
		}
	}
	for (const hdl::HdlNamed &param : unit.params) {
		if (!param.name.isEmpty()) {
			data.declared.insert(param.name);
			data.paramNames.insert(param.name);
		}
	}
	const QSet<QString> assigns = assignTargets(clean);
	data.assignTargets = assigns;
	for (const QString &name : assigns)
		data.typed.insert(name);
	const QStringList explicitHeaderPorts = headerPortNames(clean, unit);
	for (const QString &name : explicitHeaderPorts)
		data.headerNames.insert(name);

	QHash<QString, SigUse> inputs;
	QHash<QString, SigUse> outputs;
	QHash<QString, SigUse> inouts;
	QVector<QString> inputOrder;
	QVector<QString> outputOrder;
	QVector<QString> inoutOrder;
	for (const hdl::HdlInstance &instance : unit.instances) {
		const ModuleInfo child = resolveModule(context, instance.moduleName);
		if (!child.isValid()) {
			addWarning(&context->warnings, &context->warned,
				QStringLiteral("模块 %1：无法解析子模块 %2（实例 %3）；AUTO 已跳过该实例")
					.arg(unit.name, instance.moduleName, instance.instanceName));
			continue;
		}
		bool autoInst = false;
		if (instance.connectionOpenOffset >= 0 && instance.connectionCloseOffset > instance.connectionOpenOffset) {
			const QString connectionText = text.mid(instance.connectionOpenOffset,
				instance.connectionCloseOffset - instance.connectionOpenOffset);
			const QString connectionClean = clean.mid(instance.connectionOpenOffset,
				instance.connectionCloseOffset - instance.connectionOpenOffset);
			static const QRegularExpression starRe(QStringLiteral(R"(\.\s*\*)"));
			autoInst = connectionText.contains(QLatin1String("AUTOINST"))
				|| starRe.match(connectionClean).hasMatch();
		}
		const TemplateBlock *instanceTemplate = findTemplate(templates, unit,
			instance.line, child.name);
		const QHash<QString, QString> parameterValues = instanceParameterValues(instance);
		QHash<QString, hdl::HdlConnection> explicitConnections;
		for (const hdl::HdlConnection &connection : instance.connections) {
			if (!connection.port.isEmpty())
				explicitConnections.insert(connection.port, connection);
		}
		for (const ModulePort &port : child.ports) {
			const QString direction = port.direction.toLower();
			if (direction != QLatin1String("input") && direction != QLatin1String("output")
				&& direction != QLatin1String("inout"))
				continue;
			ModulePort effective = port;
			effective.width = simplifiedRange(port.width);
			if (variables.instParamValue)
				effective.width = substitutedWidth(port.width, parameterValues, true);
			QString expression;
			bool hasExpression = false;
			bool noHookup = false;
			const auto explicitIt = explicitConnections.constFind(port.name);
			if (explicitIt != explicitConnections.constEnd()) {
				expression = explicitIt->expression;
				hasExpression = true;
			} else if (autoInst) {
				expression = effective.name + effective.width;
				hasExpression = true;
				if (instanceTemplate) {
					const TemplateMatch match = applyTemplate(*instanceTemplate, child.name,
						instance.instanceName, effective, context->macros);
					if (match.matched) {
						expression = match.expression;
						noHookup = match.noHookup;
						if (!match.warning.isEmpty())
							addWarning(&context->warnings, &context->warned, match.warning);
					}
				}
			}
			if (!hasExpression || noHookup)
				continue;
			const QVector<SignalTerm> terms = connectionSignalTerms(expression, effective.width);
			for (const SignalTerm &term : terms) {
				if (data.portNames.contains(term.name)) {
					if (direction == QLatin1String("input"))
						data.connectedInputs.insert(term.name);
					else if (direction == QLatin1String("inout"))
						data.connectedInouts.insert(term.name);
				}
				SigUse use;
				use.name = term.name;
				use.width = term.range;
				use.instance = instance.instanceName;
				use.module = child.name;
				bool mergeOk = true;
				if (direction == QLatin1String("input"))
					addSigUse(&inputs, &inputOrder, use, &mergeOk);
				else if (direction == QLatin1String("output"))
					addSigUse(&outputs, &outputOrder, use, &mergeOk);
				else
					addSigUse(&inouts, &inoutOrder, use, &mergeOk);
				if (!mergeOk) {
					addWarning(&context->warnings, &context->warned,
						QStringLiteral("信号 %1 的多个位宽无法安全合并，保留首个位宽")
							.arg(term.name));
				}
			}
		}
	}
	data.inputByName = inputs;
	data.outputByName = outputs;
	data.inoutByName = inouts;
	QSet<QString> inputNames;
	QSet<QString> outputNames;
	QSet<QString> inoutNames;
	for (const QString &name : inputOrder) {
		data.subInputs << inputs.value(name);
		inputNames.insert(name);
	}
	for (const QString &name : outputOrder) {
		data.subOutputs << outputs.value(name);
		outputNames.insert(name);
	}
	for (const QString &name : inoutOrder) {
		data.subInouts << inouts.value(name);
		inoutNames.insert(name);
	}
	Q_UNUSED(markers);
	return data;
}

// ---------------------------------------------------------------------------
// 生成内容
// ---------------------------------------------------------------------------

struct GeneratedContent {
	QStringList lines;
	int declarations = 0;
	int connections = 0;
	int entries = 0;
};

QString declarationLine(const QString &keyword, const QString &width, const QString &name,
	const QString &comment, bool inHeader, const QString &type = QString()) {
	QString line = keyword;
	if (!type.isEmpty())
		line += QLatin1Char(' ') + type;
	if (!width.isEmpty())
		line += QLatin1Char(' ') + width;
	line += QLatin1Char(' ') + name;
	line += inHeader ? QStringLiteral(",") : QStringLiteral(";");
	if (!comment.isEmpty())
		line += comment;
	return line;
}

QVector<AutoDecl> inputCandidates(const ModuleAutoData &data, const QString &args,
	QStringList *warnings, QSet<QString> *warned) {
	QVector<AutoDecl> result;
	for (const SigUse &signal : data.subInputs) {
		if (data.declared.contains(signal.name) || data.outputByName.contains(signal.name)
			|| data.inoutByName.contains(signal.name))
			continue;
		if (!matchesFilter(signal.name, args, warnings, warned))
			continue;
		result.append({signal.name, signal.width, QStringLiteral("input"),
			sourceSuffix(signal, false)});
	}
	return result;
}

QVector<AutoDecl> outputCandidates(const ModuleAutoData &data, const QString &args,
	QStringList *warnings, QSet<QString> *warned) {
	QVector<AutoDecl> result;
	for (const SigUse &signal : data.subOutputs) {
		if (data.declared.contains(signal.name) || data.inputByName.contains(signal.name)
			|| data.inoutByName.contains(signal.name))
			continue;
		if (!matchesFilter(signal.name, args, warnings, warned))
			continue;
		result.append({signal.name, signal.width, QStringLiteral("output"),
			sourceSuffix(signal, true)});
	}
	return result;
}

QVector<AutoDecl> wireCandidates(const ModuleAutoData &data, const QSet<QString> &virtualDeclared,
	const QString &args, QStringList *warnings, QSet<QString> *warned) {
	QVector<AutoDecl> result;
	auto add = [&](const QVector<SigUse> &items) {
		for (const SigUse &signal : items) {
			if (data.declared.contains(signal.name) || virtualDeclared.contains(signal.name))
				continue;
			if (!matchesFilter(signal.name, args, warnings, warned))
				continue;
			result.append({signal.name, signal.width, QStringLiteral("wire"),
				sourceSuffix(signal, true)});
		}
	};
	add(data.subOutputs);
	add(data.subInouts);
	return result;
}

QVector<AutoDecl> regCandidatesFor(const hdl::HdlUnit &unit, const ModuleAutoData &data) {
	QVector<AutoDecl> result;
	QSet<QString> seen;
	for (const hdl::HdlPort &port : unit.ports) {
		if (port.direction.toLower() != QLatin1String("output") || port.name.isEmpty())
			continue;
		if (data.typed.contains(port.name))
			continue;
		if (data.outputByName.contains(port.name) || data.inoutByName.contains(port.name))
			continue;
		// ANSI 头里的 output 不能再用单独的 reg 声明；只有体内方向声明才适用 AUTOREG。
		if (unit.ansiPorts && data.headerNames.contains(port.name))
			continue;
		if (seen.contains(port.name))
			continue;
		seen.insert(port.name);
		result.append({port.name, port.width, QStringLiteral("reg"), QString()});
	}
	return result;
}



QVector<AutoDecl> autoInoutCandidates(const ModuleAutoData &data, const QString &args,
	QStringList *warnings, QSet<QString> *warned) {
	QVector<AutoDecl> result;
	for (const SigUse &signal : data.subInouts) {
		if (data.declared.contains(signal.name) || data.inputByName.contains(signal.name)
			|| data.outputByName.contains(signal.name))
			continue;
		if (!matchesFilter(signal.name, args, warnings, warned))
			continue;
		result.append({signal.name, signal.width, QStringLiteral("inout"),
			sourceSuffixLabeled(signal, QStringLiteral("To/From"))});
	}
	return sortedDeclarations(result);
}

QVector<AutoDecl> autoRegInputCandidates(const ModuleAutoData &data) {
	QHash<QString, SigUse> merged;
	for (const SigUse &signal : data.subInputs)
		merged.insert(signal.name, signal);
	for (const SigUse &signal : data.subInouts)
		if (!merged.contains(signal.name))
			merged.insert(signal.name, signal);
	QVector<AutoDecl> result;
	for (auto it = merged.constBegin(); it != merged.constEnd(); ++it) {
		if (data.declared.contains(it.key()) || data.assignTargets.contains(it.key()))
			continue;
		result.append({it.key(), it.value().width, QStringLiteral("reg"),
			sourceSuffixLabeled(it.value(), QStringLiteral("To"))});
	}
	return sortedDeclarations(result);
}

bool rawNameMatches(const QString &name, const QString &pattern, QStringList *warnings,
	QSet<QString> *warned) {
	QString value = pattern.trimmed();
	if (value.isEmpty())
		return true;
	bool negate = value.startsWith(QLatin1String("?!"));
	if (negate)
		value = value.mid(2);
	QString body = value;
	if (body.size() >= 2 && body.startsWith(QLatin1Char('"')) && body.endsWith(QLatin1Char('"')))
		body = body.mid(1, body.size() - 2);
	if (body.isEmpty())
		return true;
	const QRegularExpression re(body);
	if (!re.isValid()) {
		addWarning(warnings, warned, QStringLiteral("AUTO 参数正则无效：%1").arg(body));
		return true;
	}
	const bool match = re.match(name).hasMatch();
	return negate ? !match : match;
}

QVector<AutoDecl> autoOutEveryCandidates(const hdl::HdlUnit &unit, const ModuleAutoData &data,
	const QString &args, QStringList *warnings, QSet<QString> *warned) {
	QVector<AutoDecl> result;
	QSet<QString> seen;
	for (const hdl::HdlNamed &declaration : unit.declarations) {
		if (declaration.name.isEmpty() || data.portNames.contains(declaration.name)
			|| seen.contains(declaration.name))
			continue;
		if (!matchesFilter(declaration.name, args, warnings, warned))
			continue;
		seen.insert(declaration.name);
		result.append({declaration.name, declaration.width, QStringLiteral("output"), QString()});
	}
	return result;
}

QVector<AutoDecl> tieOffCandidates(const hdl::HdlUnit &unit, const ModuleAutoData &data,
	const QString &ignoreRegexp = QString()) {
	const QHash<QString, QString> widths = signalWidths(unit);
	const QRegularExpression ignore(ignoreRegexp);
	QVector<AutoDecl> result;
	for (const hdl::HdlPort &port : unit.ports) {
		if (port.direction.toLower() != QLatin1String("output") || port.name.isEmpty())
			continue;
		if (data.typed.contains(port.name) || data.outputByName.contains(port.name)
			|| data.inoutByName.contains(port.name))
			continue;
		if (ignore.isValid() && !ignoreRegexp.trimmed().isEmpty()
			&& ignore.match(port.name).hasMatch())
			continue;
		const QString width = widths.value(port.name, port.width);
		result.append({port.name, width, QStringLiteral("wire"), QString()});
	}
	return sortedDeclarations(result);
}

QVector<AutoDecl> inoutModuleCandidates(const hdl::HdlUnit &unit,
	const ModuleAutoData &data, const ModuleInfo &child, const QStringList &args,
	QStringList *warnings, QSet<QString> *warned) {
	QVector<AutoDecl> result;
	const QString nameFilter = args.value(1);
	const QString directionFilter = args.value(2);
	const QString notFilter = args.value(3);
	QRegularExpression directionRe;
	if (!directionFilter.trimmed().isEmpty())
		directionRe = QRegularExpression(directionFilter);
	QRegularExpression notRe;
	if (!notFilter.trimmed().isEmpty())
		notRe = QRegularExpression(notFilter);
	auto addGroup = [&](const QString &direction) {
		for (const ModulePort &port : child.ports) {
			if (port.direction.toLower() != direction || data.portNames.contains(port.name))
				continue;
			if (!rawNameMatches(port.name, nameFilter, warnings, warned))
				continue;
			QString display = direction;
			if (!port.type.isEmpty())
				display += QLatin1Char(' ') + port.type;
			if (!port.width.isEmpty())
				display += QLatin1Char(' ') + port.width;
			if (!directionFilter.trimmed().isEmpty()
				&& (!directionRe.isValid() || !directionRe.match(display).hasMatch()))
				continue;
			if (!notFilter.trimmed().isEmpty() && notRe.isValid()
				&& notRe.match(display).hasMatch())
				continue;
			QString type;
			if (port.type.toLower() == QLatin1String("logic"))
				type = QStringLiteral("logic");
			result.append({port.name, port.width, direction, QString(), type});
		}
	};
	addGroup(QStringLiteral("output"));
	addGroup(QStringLiteral("inout"));
	addGroup(QStringLiteral("input"));
	return result;
}

QVector<AutoDecl> inoutParamCandidates(const ModuleAutoData &data, const ModuleInfo &child,
	const QStringList &args, QStringList *warnings, QSet<QString> *warned) {
	QVector<AutoDecl> result;
	const QString nameFilter = args.value(1);
	for (const ModuleParam &param : child.params) {
		if (param.kind.toLower() == QLatin1String("localparam")
			|| data.paramNames.contains(param.name))
			continue;
		if (!rawNameMatches(param.name, nameFilter, warnings, warned))
			continue;
		result.append({param.name, param.width, QStringLiteral("parameter"), QString()});
	}
	return result;
}

QStringList unusedCandidates(const hdl::HdlUnit &unit, const ModuleAutoData &data,
	const QString &ignoreRegexp = QString()) {
	QStringList result;
	const QRegularExpression ignore(ignoreRegexp);
	for (const hdl::HdlPort &port : unit.ports) {
		const QString direction = port.direction.toLower();
		if (direction != QLatin1String("input") && direction != QLatin1String("inout"))
			continue;
		if (data.inputByName.contains(port.name) || data.inoutByName.contains(port.name)
			|| data.connectedInputs.contains(port.name)
			|| data.connectedInouts.contains(port.name))
			continue;
		if (ignore.isValid() && !ignoreRegexp.trimmed().isEmpty()
			&& ignore.match(port.name).hasMatch())
			continue;
		result << port.name;
	}
	result.sort();
	result.removeDuplicates();
	return result;
}


GeneratedContent generateDeclarations(const QVector<AutoDecl> &declarations, bool inHeader,
	bool hasAfter) {
	GeneratedContent content;
	if (declarations.isEmpty())
		return content;
	for (const AutoDecl &declaration : declarations) {
		content.lines << declarationLine(declaration.direction, declaration.width,
			declaration.name, inHeader ? QString() : declaration.source, inHeader,
			declaration.type);
	}
	if (inHeader && !hasAfter) {
		QString &last = content.lines.last();
		if (last.endsWith(QLatin1Char(',')))
			last.chop(1);
	}
	content.declarations = declarations.size();
	content.entries = declarations.size();
	return content;
}

struct ConnectionEntry {
	QString port;
	QString expression;
	QString direction;
	bool templated = false;
};

GeneratedContent generateConnections(const QVector<ConnectionEntry> &entries, bool hasAfter) {
	GeneratedContent content;
	QString currentDirection;
	QVector<int> entryLines;
	for (const ConnectionEntry &entry : entries) {
		if (entry.direction != currentDirection) {
			currentDirection = entry.direction;
			QString title;
			if (currentDirection == QLatin1String("output"))
				title = QStringLiteral("// Outputs");
			else if (currentDirection == QLatin1String("input"))
				title = QStringLiteral("// Inputs");
			else if (currentDirection == QLatin1String("inout"))
				title = QStringLiteral("// Inouts");
			else if (currentDirection == QLatin1String("parameter"))
				title = QStringLiteral("// Parameters");
			else if (currentDirection == QLatin1String("interface"))
				title = QStringLiteral("// Interfaces");
			if (!title.isEmpty())
				content.lines << title;
		}
		QString line = QStringLiteral(".%1 (%2),").arg(entry.port, entry.expression);
		if (entry.templated)
			line += QStringLiteral(" // Templated");
		content.lines << line;
		entryLines << content.lines.size() - 1;
	}
	if (!entryLines.isEmpty()) {
		if (hasAfter) {
			// 已经有逗号，保留
		} else {
			QString &last = content.lines[entryLines.last()];
			const int comment = last.indexOf(QStringLiteral(" //"));
			const int comma = last.indexOf(QLatin1Char(','));
			if (comma >= 0 && (comment < 0 || comma < comment))
				last.remove(comma, 1);
			else if (last.endsWith(QLatin1Char(',')))
				last.chop(1);
		}
	}
	content.connections = entries.size();
	content.entries = entries.size();
	return content;
}

bool hasPositionalConnections(const QVector<hdl::HdlConnection> &connections) {
	for (const hdl::HdlConnection &connection : connections) {
		if (connection.position >= 0 && !connection.expression.trimmed().isEmpty())
			return true;
	}
	return false;
}


GeneratedContent tieOffContent(const QVector<AutoDecl> &declarations,
	const LocalVariables &settings) {
	GeneratedContent content;
	for (const AutoDecl &declaration : declarations) {
		QString line;
		if (settings.tieoffDeclaration == QLatin1String("assign")) {
			line = QStringLiteral("assign ") + declaration.name;
		} else {
			line = QStringLiteral("wire");
			if (!declaration.width.isEmpty())
				line += QLatin1Char(' ') + declaration.width;
			line += QLatin1Char(' ') + declaration.name;
		}
		line += QStringLiteral(" = ")
			+ tieOffValue(declaration.name, declaration.width, settings)
			+ QLatin1Char(';');
		content.lines << line;
	}
	content.declarations = declarations.size();
	content.entries = declarations.size();
	return content;
}

GeneratedContent resetContent(const hdl::HdlUnit &unit, const ModuleAutoData &data,
	const QString &clean, const AlwaysBlock &block, int markerStart,
	const LocalVariables &settings) {
	GeneratedContent content;
	const QHash<QString, QString> widths = signalWidths(unit);
	QSet<QString> assignable;
	for (const hdl::HdlPort &port : unit.ports) {
		const QString direction = port.direction.toLower();
		if (direction != QLatin1String("output") && direction != QLatin1String("inout"))
			continue;
		const QString type = port.type.toLower();
		if (!type.isEmpty() && type != QLatin1String("reg") && type != QLatin1String("logic")
			&& type != QLatin1String("bit"))
			continue; // wire、interface、用户自定义结构体等不做整体复位
		assignable.insert(port.name);
	}
	for (const hdl::HdlNamed &declaration : unit.declarations)
		assignable.insert(declaration.name);
	QSet<QString> params;
	for (const hdl::HdlNamed &param : unit.params)
		params.insert(param.name);

	const QHash<QString, bool> assigned = assignedSignals(clean, block.bodyStart,
		block.bodyEnd);
	int manualStart = block.bodyStart;
	const QString beforeMarker = clean.mid(block.bodyStart,
		std::max(0, markerStart - block.bodyStart));
	static const QRegularExpression boundary(
		QStringLiteral(R"(\b(begin|if|case[xz]?)\b)"));
	auto it = boundary.globalMatch(beforeMarker);
	while (it.hasNext())
		manualStart = block.bodyStart + it.next().capturedEnd();
	const QHash<QString, bool> manual = assignedSignals(clean, manualStart, markerStart);

	const bool hasNonblocking = std::any_of(assigned.constBegin(), assigned.constEnd(),
		[](bool nonBlocking) { return nonBlocking; });
	QStringList names;
	for (auto iter = assigned.constBegin(); iter != assigned.constEnd(); ++iter) {
		const QString name = iter.key();
		if (!assignable.contains(name) || params.contains(name) || manual.contains(name))
			continue;
		if (data.memoryNames.contains(name))
			continue;
		if (!iter.value() && hasNonblocking && !settings.resetBlockingInNon)
			continue; // 非阻塞块里的阻塞赋值按临时变量处理
		if (!widths.contains(name) && !data.declared.contains(name))
			continue;
		names << name;
	}
	names.sort();
	names.removeDuplicates();
	for (const QString &name : names) {
		const bool nonBlocking = assigned.value(name);
		QString op = nonBlocking ? QStringLiteral(" <= ") : QStringLiteral(" = ");
		QString delay;
		if (nonBlocking && !settings.assignmentDelay.isEmpty()) {
			delay = settings.assignmentDelay;
			if (!delay.endsWith(QLatin1Char(' ')))
				delay += QLatin1Char(' ');
		}
		const QString width = widths.value(name);
		content.lines << name + op + delay + resetValue(name, width, settings)
			+ QLatin1Char(';');
	}
	content.declarations = names.size();
	content.entries = names.size();
	return content;
}

GeneratedContent unusedContent(const QStringList &names) {
	GeneratedContent content;
	for (const QString &name : names)
		content.lines << name + QLatin1Char(',');
	content.entries = names.size();
	return content;
}

GeneratedContent undefContent(const QStringList &names) {
	GeneratedContent content;
	for (const QString &name : names)
		content.lines << QStringLiteral("`undef ") + name;
	content.entries = names.size();
	return content;
}

QStringList undefNames(const QString &clean, int start, int end, const QString &args,
	QStringList *warnings, QSet<QString> *warned) {
	QStringList names;
	QSet<QString> set;
	if (start < 0 || end <= start || end > clean.size())
		return names;
	static const QRegularExpression re(
		QStringLiteral(R"(`(define|undef)\s+([A-Za-z_][A-Za-z0-9_$]*))"));
	auto it = re.globalMatch(clean.mid(start, end - start));
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		const QString name = match.captured(2);
		if (match.captured(1) == QLatin1String("define")) {
			if (matchesFilter(name, args, warnings, warned))
				set.insert(name);
		} else {
			set.remove(name);
		}
	}
	names = QStringList(set.begin(), set.end());
	names.sort();
	return names;
}

QString senseReplacement(const hdl::HdlUnit &unit, const ModuleAutoData &data,
	const QString &clean, const QString &rawText, const AlwaysBlock &block, int markerStart,
	const QMap<QString, QString> &macros) {
	QSet<QString> params;
	for (const hdl::HdlNamed &param : unit.params)
		params.insert(param.name);
	const QHash<QString, bool> assigned = assignedSignals(clean, block.bodyStart,
		block.bodyEnd);
	const QSet<QString> identifiers = identifiersIn(clean, block.bodyStart, block.bodyEnd);
	QSet<QString> constants;
	static const QRegularExpression constantRe(
		QStringLiteral(R"(AUTO_CONSTANT\s*\(([^)]*)\))"));
	auto constantIt = constantRe.globalMatch(rawText);
	while (constantIt.hasNext()) {
		const QString text = constantIt.next().captured(1);
		for (const QString &name : identifiersIn(text, 0, text.size()))
			constants.insert(name);
	}
	const QSet<QString> explicitBefore = identifiersIn(clean,
		block.sensitivityOpen + 1, markerStart);
	QSet<QString> candidates;
	bool excludedMemory = false;
	std::function<void(const QString &, int)> addSignal;
	addSignal = [&](const QString &name, int depth) {
		if (name.isEmpty() || depth > 6 || candidates.contains(name))
			return;
		if (data.declared.contains(name)) {
			if (data.memoryNames.contains(name)) {
				excludedMemory = true;
				return;
			}
			if (!params.contains(name) && !assigned.contains(name)
				&& !constants.contains(name) && !explicitBefore.contains(name))
				candidates.insert(name);
			return;
		}
		const auto macro = macros.constFind(name);
		if (macro == macros.constEnd())
			return;
		QString value = macro.value();
		if (value.startsWith(QLatin1Char('`')))
			value = value.mid(1);
		for (const QString &inner : identifiersIn(value, 0, value.size()))
			addSignal(inner, depth + 1);
	};
	for (const QString &name : identifiers)
		addSignal(name, 0);
	QStringList names(candidates.begin(), candidates.end());
	names.sort();
	names.removeDuplicates();
	if (names.isEmpty())
		return QString();
	QString before = clean.mid(block.sensitivityOpen + 1,
		std::max(0, markerStart - block.sensitivityOpen - 1)).trimmed();
	QString prefix;
	if (!before.isEmpty() && !before.endsWith(QLatin1Char('('))) {
		static const QRegularExpression lastWord(QStringLiteral(R"(([A-Za-z_][A-Za-z0-9_$]*)\s*$)"));
		const QRegularExpressionMatch match = lastWord.match(before);
		if (!match.hasMatch() || match.captured(1).compare(QLatin1String("or"),
			Qt::CaseInsensitive) != 0)
			prefix = QStringLiteral(" or ");
	}
	if (excludedMemory)
		prefix += (prefix.isEmpty() ? QStringLiteral(" ") : QString())
			+ QStringLiteral("/*memory or*/ ");
	return prefix + names.join(QStringLiteral(" or "));
}

QVector<ConnectionEntry> instanceConnectionEntries(const ModuleInfo &child,
	const hdl::HdlInstance &instance, const QString &args, const TemplateBlock *tpl,
	const QMap<QString, QString> &macros, QStringList *warnings, QSet<QString> *warned,
	int markerStart, bool starOnly = false, bool interfacePorts = false,
	bool paramValue = false) {
	QVector<ConnectionEntry> entries;
	QSet<QString> explicitPorts;
	for (const hdl::HdlConnection &connection : instance.connections) {
		// 只有 AUTOINST 之前的显式连接是“例外”；之后的内容视为上次生成的结果。
		if (!connection.port.isEmpty() && connection.portOffset >= 0
			&& connection.portOffset < markerStart)
			explicitPorts.insert(connection.port);
	}
	const QHash<QString, QString> parameterValues = instanceParameterValues(instance);
	if (interfacePorts) {
		for (const ModulePort &port : child.ports) {
			if (!port.interfacePort || explicitPorts.contains(port.name))
				continue;
			if (!matchesFilter(port.name, args, warnings, warned))
				continue;
			QString expression = interfaceConnection(port);
			bool templated = false;
			if (tpl) {
				const TemplateMatch match = applyTemplate(*tpl, child.name,
					instance.instanceName, port, macros);
				if (match.matched) {
					expression = match.expression;
					templated = true;
					if (!match.warning.isEmpty())
						addWarning(warnings, warned, match.warning);
				}
			}
			if (starOnly && (!templated || expression == interfaceConnection(port)))
				continue;
			entries.append({port.name, expression, QStringLiteral("interface"), templated});
		}
	}
	auto appendDirection = [&](const QString &direction) {
		for (const ModulePort &port : child.ports) {
			if (port.direction.toLower() != direction || explicitPorts.contains(port.name))
				continue;
			if (!matchesFilter(port.name, args, warnings, warned))
				continue;
			ModulePort effective = port;
			effective.width = simplifiedRange(port.width);
			if (paramValue)
				effective.width = substitutedWidth(port.width, parameterValues, true);
			QString expression = effective.name + effective.width;
			bool templated = false;
			if (tpl) {
				const TemplateMatch match = applyTemplate(*tpl, child.name,
					instance.instanceName, effective, macros);
				if (match.matched) {
					expression = match.expression;
					templated = true;
					if (!match.warning.isEmpty())
						addWarning(warnings, warned, match.warning);
				}
			}
			if (starOnly && (!templated || expression == effective.name + effective.width))
				continue;
			entries.append({port.name, expression, direction, templated});
		}
	};
	appendDirection(QStringLiteral("output"));
	appendDirection(QStringLiteral("inout"));
	appendDirection(QStringLiteral("input"));
	return entries;
}

QVector<ConnectionEntry> instanceParamEntries(const ModuleInfo &child,
	const hdl::HdlInstance &instance, QStringList *warnings, QSet<QString> *warned,
	int markerStart) {
	Q_UNUSED(warnings);
	Q_UNUSED(warned);
	QSet<QString> explicitParams;
	for (const hdl::HdlConnection &connection : instance.parameterConnections) {
		if (!connection.port.isEmpty() && connection.portOffset >= 0
			&& connection.portOffset < markerStart)
			explicitParams.insert(connection.port);
	}
	QVector<ConnectionEntry> entries;
	for (const ModuleParam &param : child.params) {
		if (param.kind.toLower() == QLatin1String("localparam")
			|| explicitParams.contains(param.name))
			continue;
		entries.append({param.name, param.name, QStringLiteral("parameter")});
	}
	return entries;
}


QStringList splitFlagTokens(const QString &text) {
	QStringList tokens;
	QString current;
	bool inSingle = false;
	bool inDouble = false;
	bool escaped = false;
	auto flush = [&] {
		if (!current.isEmpty()) {
			tokens << current;
			current.clear();
		}
	};
	for (const QChar ch : text) {
		if (escaped) {
			current += ch;
			escaped = false;
			continue;
		}
		if (ch == QLatin1Char('\\') && !inSingle) {
			escaped = true;
			continue;
		}
		if (ch == QLatin1Char('\'') && !inDouble) {
			inSingle = !inSingle;
			continue;
		}
		if (ch == QLatin1Char('"') && !inSingle) {
			inDouble = !inDouble;
			continue;
		}
		if (ch.isSpace() && !inSingle && !inDouble) {
			flush();
			continue;
		}
		current += ch;
	}
	flush();
	return tokens;
}

void addDefine(LocalVariables *variables, const QString &definition) {
	const QString trimmed = definition.trimmed();
	if (trimmed.isEmpty())
		return;
	const int equals = trimmed.indexOf(QLatin1Char('='));
	const QString name = (equals < 0 ? trimmed : trimmed.left(equals)).trimmed();
	if (name.isEmpty())
		return;
	variables->defines.insert(name, equals < 0 ? QString() : trimmed.mid(equals + 1));
}

void applyLibraryFlags(const QStringList &tokens, const QString &baseDir,
	LocalVariables *variables, QSet<QString> *visited, int depth) {
	if (!variables || depth > 8)
		return;
	auto addDir = [&](const QString &value) {
		const QString path = resolvePath(value, baseDir);
		if (!path.isEmpty() && !variables->directories.contains(path))
			variables->directories << path;
	};
	auto addFile = [&](const QString &value) {
		const QString path = resolvePath(value, baseDir);
		if (!path.isEmpty() && !variables->files.contains(path))
			variables->files << path;
	};
	auto addExtensions = [&](const QString &value) {
		for (QString ext : value.split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
			ext = ext.trimmed();
			if (ext.isEmpty())
				continue;
			if (!ext.startsWith(QLatin1Char('.')))
				ext.prepend(QLatin1Char('.'));
			if (!variables->extensions.contains(ext))
				variables->extensions << ext;
		}
	};
	auto addDefines = [&](const QString &value) {
		for (const QString &definition : value.split(QLatin1Char('+'), Qt::SkipEmptyParts))
			addDefine(variables, definition);
	};
	auto readFlagsFile = [&](const QString &value) {
		const QString path = resolvePath(value, baseDir);
		if (path.isEmpty() || visited->contains(path))
			return;
		visited->insert(path);
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly))
			return;
		QString content = QString::fromUtf8(file.readAll());
		content.replace(QLatin1String("\\\n"), QStringLiteral(" "));
		applyLibraryFlags(splitFlagTokens(content), QFileInfo(path).absolutePath(),
			variables, visited, depth + 1);
	};
	for (int i = 0; i < tokens.size(); ++i) {
		const QString token = tokens.at(i);
		if (token.startsWith(QLatin1String("+incdir+"))) {
			for (const QString &dir : token.mid(8).split(QLatin1Char('+'), Qt::SkipEmptyParts))
				addDir(dir);
		} else if (token == QLatin1String("-I") || token == QLatin1String("-y")) {
			if (i + 1 < tokens.size())
				addDir(tokens.at(++i));
		} else if (token.startsWith(QLatin1String("-I")) && token.size() > 2) {
			addDir(token.mid(2));
		} else if (token.startsWith(QLatin1String("-y")) && token.size() > 2) {
			addDir(token.mid(2));
		} else if (token.startsWith(QLatin1String("+libext+"))) {
			addExtensions(token.mid(8));
		} else if (token == QLatin1String("-v")) {
			if (i + 1 < tokens.size())
				addFile(tokens.at(++i));
		} else if (token == QLatin1String("-f") || token == QLatin1String("-F")) {
			if (i + 1 < tokens.size())
				readFlagsFile(tokens.at(++i));
		} else if (token == QLatin1String("-D")) {
			if (i + 1 < tokens.size())
				addDefine(variables, tokens.at(++i));
		} else if (token.startsWith(QLatin1String("-D")) && token.size() > 2) {
			addDefine(variables, token.mid(2));
		} else if (token.startsWith(QLatin1String("+define+"))) {
			addDefines(token.mid(8));
		} else if (!token.startsWith(QLatin1Char('-')) && !token.startsWith(QLatin1Char('+'))) {
			addFile(token);
		}
	}
}

} // namespace

LocalVariables parseLocalVariables(const QString &text, const QString &filePath) {
	LocalVariables variables;
	const QString baseDir = filePath.isEmpty()
		? QDir::currentPath() : QFileInfo(filePath).absolutePath();
	QString block;
	const int start = text.indexOf(QLatin1String("Local Variables:"));
	if (start >= 0) {
		const int end = text.indexOf(QLatin1String("End:"), start);
		block = text.mid(start, (end < 0 ? text.size() : end) - start);
	}
	if (block.isEmpty())
		return variables;

	auto readList = [&](const QString &name, const QString &defaultSuffix) -> QStringList {
		const QString valueText = lispValue(block, name);
		if (valueText.isNull())
			return {};
		QStringList result;
		for (const QString &value : lispStrings(valueText)) {
			QString resolved = value;
			if (!defaultSuffix.isEmpty() && !resolved.startsWith(QLatin1Char('.')))
				resolved.prepend(QLatin1Char('.'));
			result << resolved;
		}
		return result;
	};

	const QStringList directories = readList(QStringLiteral("verilog-library-directories"), QString());
	for (const QString &dir : directories) {
		const QString resolved = resolvePath(dir, baseDir);
		if (!resolved.isEmpty())
			variables.directories << resolved;
	}
	const QStringList files = readList(QStringLiteral("verilog-library-files"), QString());
	for (const QString &file : files) {
		const QString resolved = resolvePath(file, baseDir);
		if (!resolved.isEmpty())
			variables.files << resolved;
	}
	const QStringList extensions = readList(QStringLiteral("verilog-library-extensions"), QString());
	if (!extensions.isEmpty())
		variables.extensions.clear();
	for (const QString &extension : extensions) {
		QString value = extension;
		if (!value.startsWith(QLatin1Char('.')))
			value.prepend(QLatin1Char('.'));
		variables.extensions << value;
	}
	variables.extensions.removeDuplicates();
	auto readSetting = [&](const QString &name) {
		const QString value = lispValue(block, name);
		if (value.isNull())
			return QString();
		const QStringList values = lispStrings(value);
		return values.isEmpty() ? value.trimmed() : values.first();
	};
	variables.unusedIgnoreRegexp = readSetting(
		QStringLiteral("verilog-auto-unused-ignore-regexp"));
	variables.tieoffIgnoreRegexp = readSetting(
		QStringLiteral("verilog-auto-tieoff-ignore-regexp"));
	const QString tieoff = readSetting(QStringLiteral("verilog-auto-tieoff-declaration"));
	if (!tieoff.isEmpty())
		variables.tieoffDeclaration = tieoff;
	variables.activeLowRegexp = readSetting(QStringLiteral("verilog-active-low-regexp"));
	auto settingBool = [](const QString &value, bool fallback) {
		if (value.trimmed().isEmpty())
			return fallback;
		const QString lower = value.trimmed().toLower();
		if (lower == QLatin1String("nil") || lower == QLatin1String("false")
			|| lower == QLatin1String("0"))
			return false;
		return true;
	};
	variables.instInterfacePorts = settingBool(readSetting(
		QStringLiteral("verilog-auto-inst-interfaced-ports")), false);
	variables.instParamValue = settingBool(readSetting(
		QStringLiteral("verilog-auto-inst-param-value")), false);
	variables.resetBlockingInNon = settingBool(readSetting(
		QStringLiteral("verilog-auto-reset-blocking-in-non")), true);
	const QString resetWidths = readSetting(QStringLiteral("verilog-auto-reset-widths"));
	if (resetWidths == QLatin1String("nil") || resetWidths == QLatin1String("unbased")
		|| resetWidths == QLatin1String("t"))
		variables.resetWidths = resetWidths;
	variables.assignmentDelay = readSetting(QStringLiteral("verilog-assignment-delay"));
	const QString flagsText = lispValue(block, QStringLiteral("verilog-library-flags"));
	if (!flagsText.isNull()) {
		QStringList tokens;
		for (const QString &entry : lispStrings(flagsText))
			tokens += splitFlagTokens(entry);
		QSet<QString> visited;
		applyLibraryFlags(tokens, baseDir, &variables, &visited, 0);
	}
	variables.found = !variables.directories.isEmpty() || !variables.files.isEmpty()
		|| !extensions.isEmpty() || !variables.defines.isEmpty();
	return variables;
}

ModuleInfo moduleInfoFromUnit(const hdl::HdlUnit &unit, const QString &file) {
	ModuleInfo info;
	info.name = unit.name;
	info.file = file;
	for (const hdl::HdlPort &port : unit.ports) {
		if (port.name.isEmpty())
			continue;
		info.ports.append({port.name, port.direction.toLower(), port.type, port.width,
			port.interfacePort, port.modport});
	}
	for (const hdl::HdlNamed &param : unit.params) {
		if (param.name.isEmpty())
			continue;
		info.params.append({param.name, param.kind.toLower(), param.width});
	}
	return info;
}


InjectResult injectAuto(const QString &text, const QString &filePath,
	const ModuleResolver &projectResolver) {
	Q_UNUSED(filePath);
	Q_UNUSED(projectResolver);
	InjectResult result;
	result.text = text;
	const hdl::HdlDocument document = hdl::parseHdl(text);
	const QString clean = hdl::sanitizeHdl(text);
	struct Edit {
		int position = 0;
		int length = 0;
		QString replacement;
	};
	QVector<Edit> edits;
	const QVector<int> starts = buildLineStarts(text);
	const QVector<AlwaysBlock> alwaysBlocks = findAlwaysBlocks(clean);

	// AUTOARG：非 ANSI 模块头，且尚未写 AUTOARG。
	for (const hdl::HdlUnit &unit : document.units) {
		if (unit.kind != QLatin1String("module") || unit.ansiPorts)
			continue;
		if (unit.portListOpenOffset < 0 || unit.portListCloseOffset <= unit.portListOpenOffset)
			continue;
		const QString header = text.mid(unit.portListOpenOffset,
			unit.portListCloseOffset - unit.portListOpenOffset);
		if (header.contains(QLatin1String("AUTOARG")))
			continue;
		Edit edit;
		edit.position = unit.portListCloseOffset;
		edit.replacement = QStringLiteral("/*AUTOARG*/");
		edits << edit;
		++result.argMarkers;
	}

	// AUTOINST：没有 AUTOINST/.* 的实例；删除同一行上的 .x(x) 冗余连接。
	for (const hdl::HdlUnit &unit : document.units) {
		for (const hdl::HdlInstance &instance : unit.instances) {
			if (instance.connectionOpenOffset < 0
				|| instance.connectionCloseOffset <= instance.connectionOpenOffset)
				continue;
			const QString content = text.mid(instance.connectionOpenOffset + 1,
				instance.connectionCloseOffset - instance.connectionOpenOffset - 1);
			if (content.contains(QLatin1String("AUTOINST"))
				|| QRegularExpression(QStringLiteral(R"(\.\s*\*)"))
					.match(hdl::sanitizeHdl(content)).hasMatch())
				continue;
			QStringList lines = content.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
			static const QRegularExpression identical(
				QStringLiteral(R"(^\s*\.\s*([A-Za-z_][A-Za-z0-9_$]*)\s*\(\s*\1\s*\)\s*,?\s*(//.*)?$)"));
			bool removed = false;
			for (int i = 0; i < lines.size(); ++i) {
				if (identical.match(lines.at(i)).hasMatch()) {
					lines[i] = QString();
					removed = true;
				}
			}
			QString kept = lines.join(QLatin1Char('\n'));
			if (removed) {
				kept.replace(QRegularExpression(QStringLiteral(R"(,\s*$)")), QString());
				kept.replace(QRegularExpression(QStringLiteral(R"(^\s*,)")), QString());
			}
			QString marker = QStringLiteral("/*AUTOINST*/");
			if (!kept.trimmed().isEmpty()) {
				marker = QLatin1Char('\n') + leadingWhitespace(text,
					instance.connectionOpenOffset) + QStringLiteral("  /*AUTOINST*/");
			}
			Edit edit;
			edit.position = instance.connectionOpenOffset + 1;
			edit.length = instance.connectionCloseOffset - instance.connectionOpenOffset - 1;
			edit.replacement = kept + marker;
			edits << edit;
			++result.instMarkers;
		}
	}

	// AUTOSENSE：已有组合敏感表与推导集合完全一致时，替换成 /*AS*/。
	for (const AlwaysBlock &block : alwaysBlocks) {
		if (!block.hasSensitivity || block.sensitivityOpen < 0)
			continue;
		const QString sensitivity = clean.mid(block.sensitivityOpen + 1,
			block.sensitivityClose - block.sensitivityOpen - 1);
		const QString sensitivityRaw = text.mid(block.sensitivityOpen + 1,
			block.sensitivityClose - block.sensitivityOpen - 1);
		if (sensitivity.contains(QLatin1Char('*'))
			|| sensitivity.contains(QLatin1String("posedge"), Qt::CaseInsensitive)
			|| sensitivity.contains(QLatin1String("negedge"), Qt::CaseInsensitive)
			|| sensitivityRaw.contains(QLatin1String("AUTOSENSE"))
			|| sensitivityRaw.contains(QLatin1String("/*AS*/")))
			continue;
		const int line = lineAt(starts, block.bodyStart);
		const hdl::HdlUnit *unit = hdl::unitAtLine(document, line);
		if (!unit)
			continue;
		QSet<QString> declared;
		for (const hdl::HdlPort &port : unit->ports)
			declared.insert(port.name);
		for (const hdl::HdlNamed &declaration : unit->declarations)
			declared.insert(declaration.name);
		QSet<QString> params;
		for (const hdl::HdlNamed &param : unit->params)
			params.insert(param.name);
		QSet<QString> existing;
		for (const QString &name : identifiersIn(clean, block.sensitivityOpen + 1,
			block.sensitivityClose))
			if (declared.contains(name))
				existing.insert(name);
		const QHash<QString, bool> assigned = assignedSignals(clean, block.bodyStart,
			block.bodyEnd);
		QSet<QString> computed;
		for (const QString &name : identifiersIn(clean, block.bodyStart, block.bodyEnd)) {
			if (declared.contains(name) && !params.contains(name) && !assigned.contains(name))
				computed.insert(name);
		}
		if (computed.isEmpty() || computed != existing)
			continue;
		Edit edit;
		edit.position = block.sensitivityOpen + 1;
		edit.length = block.sensitivityClose - block.sensitivityOpen - 1;
		edit.replacement = QStringLiteral("/*AS*/");
		edits << edit;
		++result.senseMarkers;
	}

	std::sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) {
		return a.position > b.position;
	});
	for (const Edit &edit : edits)
		result.text.replace(edit.position, edit.length, edit.replacement);
	result.changed = !edits.isEmpty();
	return result;
}

AutoResult deleteAuto(const QString &text) {
	AutoResult result;
	result.text = text;
	result.markersFound = !findMarkers(text).isEmpty();
	stripGeneratedBlocks(&result.text, &result.removed);
	stripInlineAutoRegions(&result.text, &result.removed);
	stripStarGeneratedBlocks(&result.text, &result.removed);
	return result;
}

AutoResult expandAuto(const QString &text, const QString &filePath,
	const ModuleResolver &projectResolver, const AutoProjectContext &project) {
	AutoResult result;
	if (text.isEmpty()) {
		result.text = text;
		return result;
	}
	QString working = text;
	stripGeneratedBlocks(&working, &result.removed);
	stripInlineAutoRegions(&working, &result.removed);
	stripStarGeneratedBlocks(&working, &result.removed);
	QVector<Marker> markers = findMarkers(working);
	result.markersFound = !markers.isEmpty();
	if (markers.isEmpty() && !working.contains(QLatin1String(".*"))) {
		result.text = working;
		return result;
	}
	const QString baseDir = filePath.isEmpty()
		? QDir::currentPath() : QFileInfo(filePath).absolutePath();
	LocalVariables variables = parseLocalVariables(working, filePath);
	// 展开口径：项目宏/包含目录 + 文件内 Local Variables（后者覆盖同名宏）；
	// include 目录两边都收，去重后项目在前。
	hdl::PreprocessOptions preprocessOptions;
	preprocessOptions.file = filePath;
	preprocessOptions.includeDirs = project.includeDirs;
	for (const QString &dir : variables.directories) {
		if (!dir.isEmpty() && !preprocessOptions.includeDirs.contains(dir))
			preprocessOptions.includeDirs << dir;
	}
	preprocessOptions.predefined = project.macros;
	for (auto it = variables.defines.cbegin(); it != variables.defines.cend(); ++it)
		preprocessOptions.predefined.insert(it.key(), it.value());
	preprocessOptions.followIncludes = true;
	const hdl::PreprocessResult preprocessed = hdl::preprocess(working, preprocessOptions);
	const QString analysisText = preprocessed.shadow.isEmpty() ? working : preprocessed.shadow;
	QString directiveText = working;
	if (!preprocessed.lines.isEmpty()) {
		int lineStart = 0;
		for (int line = 0; line < preprocessed.lines.size() && lineStart < directiveText.size();
			++line) {
			int lineEnd = directiveText.indexOf(QLatin1Char('\n'), lineStart);
			if (lineEnd < 0)
				lineEnd = directiveText.size();
			if (preprocessed.lines.at(line).kind == hdl::ConditionalLineKind::Inactive) {
				for (int i = lineStart; i < lineEnd; ++i)
					directiveText[i] = QLatin1Char(' ');
			}
			lineStart = lineEnd + 1;
		}
	}
	for (const QString &included : preprocessed.includedFiles) {
		if (included != filePath && !variables.files.contains(included))
			variables.files << included;
	}
	const hdl::HdlDocument document = hdl::parseHdl(analysisText);
	const QString clean = hdl::sanitizeHdl(analysisText);
	const QVector<Marker> starMarkers = findStarMarkers(working, clean, document, markers);
	markers += starMarkers;
	result.markersFound = !markers.isEmpty();
	if (markers.isEmpty()) {
		result.text = working;
		return result;
	}
	QStringList templateWarnings;
	QVector<TemplateBlock> templates = parseAutoTemplates(working, &templateWarnings);
	if (!preprocessed.lines.isEmpty()) {
		QVector<TemplateBlock> activeTemplates;
		for (const TemplateBlock &block : templates) {
			if (block.startLine < preprocessed.lines.size()
				&& preprocessed.lines.at(block.startLine).kind
					== hdl::ConditionalLineKind::Inactive)
				continue;
			activeTemplates << block;
		}
		templates = activeTemplates;
	}

	ResolveContext context;
	context.project = projectResolver;
	context.baseDir = baseDir;
	context.macros = preprocessed.finalMacros;
	for (const QString &warning : templateWarnings)
		addWarning(&context.warnings, &context.warned, warning);
	for (const QString &warning : preprocessed.warnings)
		addWarning(&context.warnings, &context.warned, warning);
	for (const hdl::HdlUnit &unit : document.units)
		context.sameFile.insert(unit.name, moduleInfoFromUnit(unit, filePath));
	context.library.reset(new ModuleLibrary(baseDir, variables, project));

	// 先计算每个模块的 AUTO 数据与 AUTOINPUT/AUTOOUTPUT 虚拟声明，供 AUTOARG/AUTOWIRE 使用。
	QHash<int, ModuleAutoData> dataByUnit;
	for (int i = 0; i < document.units.size(); ++i)
		dataByUnit.insert(i, computeModuleData(working, clean, document.units.at(i), &context,
			markers, templates, variables));
	const QVector<AlwaysBlock> alwaysBlocks = findAlwaysBlocks(clean);

	QSet<QString> &warned = context.warned;
	struct Edit {
		int position = 0;
		int length = 0;
		QString replacement;
		int discard = 0;
	};
	QVector<Edit> edits;

	for (const Marker &marker : markers) {
		if (marker.line >= 0 && marker.line < preprocessed.lines.size()
			&& preprocessed.lines.at(marker.line).kind
				== hdl::ConditionalLineKind::Inactive)
			continue;
		const hdl::HdlUnit *unit = hdl::unitAtLine(document, marker.line);
		if (!unit) {
			addWarning(&context.warnings, &warned,
				QStringLiteral("%1 不在任何 module 内，已跳过").arg(marker.kind));
			continue;
		}
		int unitIndex = -1;
		for (int i = 0; i < document.units.size(); ++i) {
			if (&document.units.at(i) == unit) {
				unitIndex = i;
				break;
			}
		}
		if (unitIndex < 0)
			continue;
		const ModuleAutoData &data = dataByUnit[unitIndex];

		int contextOpen = -1;
		int contextClose = -1;
		bool inHeader = false;
		const hdl::HdlInstance *instance = nullptr;
		for (const hdl::HdlInstance &candidate : unit->instances) {
			if (candidate.connectionOpenOffset >= 0
				&& marker.start > candidate.connectionOpenOffset
				&& marker.start < candidate.connectionCloseOffset) {
				instance = &candidate;
				contextOpen = candidate.connectionOpenOffset;
				contextClose = candidate.connectionCloseOffset;
				break;
			}
			if (candidate.parameterOpenOffset >= 0
				&& marker.start > candidate.parameterOpenOffset
				&& marker.start < candidate.parameterCloseOffset) {
				instance = &candidate;
				contextOpen = candidate.parameterOpenOffset;
				contextClose = candidate.parameterCloseOffset;
				break;
			}
		}
		if (marker.kind == QLatin1String("AUTOARG")) {
			if (unit->portListOpenOffset < 0) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("%1.%2 的模块头没有端口表，AUTOARG 已跳过")
						.arg(unit->name, QStringLiteral("AUTOARG")));
				continue;
			}
			contextOpen = unit->portListOpenOffset;
			contextClose = unit->portListCloseOffset;
			inHeader = true;
		} else if (marker.kind == QLatin1String("AUTOINST")
			|| marker.kind == QLatin1String("AUTOINSTPARAM")
			|| marker.kind == QLatin1String("AUTOINSTSTAR")) {
			if (!instance) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("%1 不在实例端口表内，已跳过").arg(marker.kind));
				continue;
			}
		} else if (marker.kind == QLatin1String("AUTOINPUT")
			|| marker.kind == QLatin1String("AUTOOUTPUT")
			|| marker.kind == QLatin1String("AUTOWIRE")
			|| marker.kind == QLatin1String("AUTOREG")
			|| marker.kind == QLatin1String("AUTOINOUT")
			|| marker.kind == QLatin1String("AUTOINOUTMODULE")
			|| marker.kind == QLatin1String("AUTOINOUTPARAM")
			|| marker.kind == QLatin1String("AUTOOUTPUTEVERY")) {
			if (unit->portListOpenOffset >= 0 && marker.start > unit->portListOpenOffset
				&& marker.start < unit->portListCloseOffset) {
				inHeader = true;
				contextOpen = unit->portListOpenOffset;
				contextClose = unit->portListCloseOffset;
			}
		}

		if (marker.kind == QLatin1String("AS")
			|| marker.kind == QLatin1String("AUTOSENSE")) {
			const AlwaysBlock *block = alwaysContaining(alwaysBlocks, marker.start, true);
			if (!block) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("AUTOSENSE 不在 always 敏感表内，已跳过"));
				continue;
			}
			const QString replacement = senseReplacement(*unit, data, clean, working, *block,
				marker.start, context.macros);
			Edit edit;
			edit.position = marker.end;
			edit.length = std::max(0, block->sensitivityClose - marker.end);
			edit.replacement = replacement;
			edits << edit;
			if (!replacement.isEmpty())
				++result.expanded;
			continue;
		}

		GeneratedContent content;
		if (marker.kind == QLatin1String("AUTOINST")) {
			if (!instance)
				continue;
			if (hasPositionalConnections(instance->connections)) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("实例 %1 使用位置端口连接，AUTOINST 已跳过")
						.arg(instance->instanceName));
				continue;
			}
			const ModuleInfo child = resolveModule(&context, instance->moduleName);
			if (!child.isValid())
				continue;
			const TemplateBlock *instanceTemplate = findTemplate(templates, *unit,
				instance->line, child.name);
			QVector<ConnectionEntry> entries = instanceConnectionEntries(child, *instance,
				marker.args, instanceTemplate, context.macros, &context.warnings, &warned,
				marker.start, false, variables.instInterfacePorts, variables.instParamValue);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			content = generateConnections(entries, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOINSTPARAM")) {
			if (!instance)
				continue;
			if (hasPositionalConnections(instance->parameterConnections)) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("实例 %1 使用位置参数覆盖，AUTOINSTPARAM 已跳过")
						.arg(instance->instanceName));
				continue;
			}
			const ModuleInfo child = resolveModule(&context, instance->moduleName);
			if (!child.isValid())
				continue;
			QVector<ConnectionEntry> entries = instanceParamEntries(child, *instance,
				&context.warnings, &warned, marker.start);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			content = generateConnections(entries, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOINSTSTAR")) {
			if (!instance)
				continue;
			const ModuleInfo child = resolveModule(&context, instance->moduleName);
			if (!child.isValid())
				continue;
			const TemplateBlock *instanceTemplate = findTemplate(templates, *unit,
				instance->line, child.name);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			QVector<ConnectionEntry> entries = instanceConnectionEntries(child, *instance,
				marker.args, instanceTemplate, context.macros, &context.warnings, &warned,
				contextClose, true, variables.instInterfacePorts, variables.instParamValue);
			content = generateConnections(entries, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOINPUT")) {
			QVector<AutoDecl> declarations = inputCandidates(data, marker.args,
				&context.warnings, &warned);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			content = generateDeclarations(declarations, inHeader, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOOUTPUT")) {
			QVector<AutoDecl> declarations = outputCandidates(data, marker.args,
				&context.warnings, &warned);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			content = generateDeclarations(declarations, inHeader, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOWIRE")) {
			QSet<QString> virtualDeclared;
			for (const Marker &other : markers) {
				if (hdl::unitAtLine(document, other.line) != unit)
					continue;
				if (other.kind != QLatin1String("AUTOINPUT")
					&& other.kind != QLatin1String("AUTOOUTPUT"))
					continue;
				if (other.kind == QLatin1String("AUTOINPUT")) {
					for (const AutoDecl &decl : inputCandidates(data, other.args,
						&context.warnings, &warned))
						virtualDeclared.insert(decl.name);
				} else {
					for (const AutoDecl &decl : outputCandidates(data, other.args,
						&context.warnings, &warned))
						virtualDeclared.insert(decl.name);
				}
			}
			QVector<AutoDecl> declarations = wireCandidates(data, virtualDeclared, marker.args,
				&context.warnings, &warned);
			content = generateDeclarations(declarations, false, false);
		} else if (marker.kind == QLatin1String("AUTOREG")) {
			QVector<AutoDecl> declarations = regCandidatesFor(*unit, data);
			content = generateDeclarations(declarations, false, false);
		} else if (marker.kind == QLatin1String("AUTOINOUT")) {
			QVector<AutoDecl> declarations = autoInoutCandidates(data, marker.args,
				&context.warnings, &warned);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			content = generateDeclarations(declarations, inHeader, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOINOUTMODULE")
			|| marker.kind == QLatin1String("AUTOINOUTPARAM")) {
			const QStringList arguments = markerArguments(marker.args);
			const QString moduleName = arguments.value(0);
			if (moduleName.isEmpty()) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("%1 缺少模块名参数").arg(marker.kind));
				continue;
			}
			const ModuleInfo child = resolveModule(&context, moduleName);
			if (!child.isValid()) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("%1 无法解析模块 %2").arg(marker.kind, moduleName));
				continue;
			}
			QVector<AutoDecl> declarations;
			if (marker.kind == QLatin1String("AUTOINOUTMODULE"))
				declarations = inoutModuleCandidates(*unit, data, child, arguments,
					&context.warnings, &warned);
			else
				declarations = inoutParamCandidates(data, child, arguments,
					&context.warnings, &warned);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			content = generateDeclarations(declarations, inHeader, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOOUTPUTEVERY")) {
			QVector<AutoDecl> declarations = autoOutEveryCandidates(*unit, data,
				marker.args, &context.warnings, &warned);
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			content = generateDeclarations(declarations, inHeader, hasAfter);
		} else if (marker.kind == QLatin1String("AUTOREGINPUT")) {
			content = generateDeclarations(autoRegInputCandidates(data), false, false);
		} else if (marker.kind == QLatin1String("AUTOTIEOFF")) {
			content = tieOffContent(tieOffCandidates(*unit, data,
				variables.tieoffIgnoreRegexp), variables);
		} else if (marker.kind == QLatin1String("AUTORESET")) {
			const AlwaysBlock *block = alwaysContaining(alwaysBlocks, marker.start, false);
			if (!block) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("AUTORESET 不在 always 块内，已跳过"));
				continue;
			}
			content = resetContent(*unit, data, clean, *block, marker.start, variables);
		} else if (marker.kind == QLatin1String("AUTOUNUSED")) {
			content = unusedContent(unusedCandidates(*unit, data,
				variables.unusedIgnoreRegexp));
		} else if (marker.kind == QLatin1String("AUTOUNDEF")) {
			int scanStart = 0;
			for (const Marker &previous : markers) {
				if (previous.kind == QLatin1String("AUTOUNDEF")
					&& previous.start < marker.start)
					scanStart = previous.end;
			}
			const QStringList names = undefNames(directiveText, scanStart, marker.start,
				marker.args, &context.warnings, &warned);
			content = undefContent(names);
		} else if (marker.kind == QLatin1String("AUTOARG")) {
			if (unit->ansiPorts) {
				addWarning(&context.warnings, &warned,
					QStringLiteral("模块 %1 使用 ANSI 端口表，AUTOARG 已跳过").arg(unit->name));
				continue;
			}
			QVector<AutoDecl> ports;
			QSet<QString> seen;
			for (const hdl::HdlPort &port : unit->ports) {
				if (port.name.isEmpty() || data.headerNames.contains(port.name)
					|| seen.contains(port.name))
					continue;
				seen.insert(port.name);
				ports.append({port.name, QString(), port.direction.toLower(), QString()});
			}
			// AUTOINPUT/AUTOOUTPUT 生成的端口也参与 AUTOARG。
			QVector<AutoDecl> virtualInputs;
			QVector<AutoDecl> virtualOutputs;
			for (const Marker &other : markers) {
				if (hdl::unitAtLine(document, other.line) != unit)
					continue;
				if (other.kind == QLatin1String("AUTOINPUT"))
					virtualInputs = inputCandidates(data, other.args, &context.warnings, &warned);
				else if (other.kind == QLatin1String("AUTOOUTPUT"))
					virtualOutputs = outputCandidates(data, other.args, &context.warnings, &warned);
			}
			for (const AutoDecl &decl : virtualOutputs) {
				if (seen.contains(decl.name))
					continue;
				seen.insert(decl.name);
				ports.append({decl.name, QString(), QStringLiteral("output"), QString()});
			}
			for (const AutoDecl &decl : virtualInputs) {
				if (seen.contains(decl.name))
					continue;
				seen.insert(decl.name);
				ports.append({decl.name, QString(), QStringLiteral("input"), QString()});
			}
			// AUTOINOUT/AUTOINOUTMODULE/AUTOOUTPUTEVERY 也会产生端口声明。
			for (const Marker &other : markers) {
				if (hdl::unitAtLine(document, other.line) != unit)
					continue;
				QVector<AutoDecl> extra;
				if (other.kind == QLatin1String("AUTOINOUT")) {
					extra = autoInoutCandidates(data, other.args, &context.warnings, &warned);
				} else if (other.kind == QLatin1String("AUTOINOUTMODULE")) {
					const QStringList arguments = markerArguments(other.args);
					const ModuleInfo child = resolveModule(&context, arguments.value(0));
					if (child.isValid())
						extra = inoutModuleCandidates(*unit, data, child, arguments,
							&context.warnings, &warned);
				} else if (other.kind == QLatin1String("AUTOOUTPUTEVERY")) {
					extra = autoOutEveryCandidates(*unit, data, other.args,
						&context.warnings, &warned);
				}
				for (const AutoDecl &decl : extra) {
					if (decl.direction.isEmpty() || seen.contains(decl.name))
						continue;
					seen.insert(decl.name);
					ports.append({decl.name, QString(), decl.direction, QString()});
				}
			}
			QVector<AutoDecl> ordered;
			for (const QString &direction : { QStringLiteral("output"), QStringLiteral("inout"),
				QStringLiteral("input") }) {
				for (const AutoDecl &port : ports) {
					if (port.direction == direction)
						ordered << port;
				}
			}
			const bool hasAfter = contextClose > marker.end
				&& !clean.mid(marker.end, contextClose - marker.end).trimmed().isEmpty();
			GeneratedContent argContent;
			QString section;
			QVector<int> entryLines;
			for (const AutoDecl &port : ordered) {
				if (port.direction != section) {
					section = port.direction;
					QString title = section == QLatin1String("output") ? QStringLiteral("// Outputs")
						: section == QLatin1String("inout") ? QStringLiteral("// Inouts")
						: QStringLiteral("// Inputs");
					argContent.lines << title;
				}
				argContent.lines << port.name + QLatin1Char(',');
				entryLines << argContent.lines.size() - 1;
			}
			if (!entryLines.isEmpty() && !hasAfter) {
				QString &last = argContent.lines[entryLines.last()];
				if (last.endsWith(QLatin1Char(',')))
					last.chop(1);
			}
			argContent.entries = ordered.size();
			content = argContent;
		}

		if (content.lines.isEmpty()) {
			// 旧生成内容被清掉后，显式项末尾可能留下孤立逗号。
			if (marker.kind != QLatin1String("AUTOINSTSTAR")
				&& contextOpen >= 0 && contextClose > contextOpen) {
				const QString before = clean.mid(contextOpen + 1, marker.start - contextOpen - 1);
				int lastNonSpace = -1;
				for (int i = before.size() - 1; i >= 0; --i) {
					if (!before.at(i).isSpace()) {
						lastNonSpace = i;
						break;
					}
				}
				if (lastNonSpace >= 0 && before.at(lastNonSpace) == QLatin1Char(',')) {
					Edit comma;
					comma.position = contextOpen + 1 + lastNonSpace;
					comma.length = 1;
					edits << comma;
				}
			}
			continue;
		}
		++result.expanded;
		result.declarations += content.declarations;
		result.connections += content.connections;

		// 前置逗号：AUTOARG/AUTOINST 前已有显式项但缺逗号时补上。
		bool needsLeadingComma = false;
		int commaPosition = -1;
		if (marker.kind != QLatin1String("AUTOINSTSTAR")
			&& contextOpen >= 0 && contextClose > contextOpen) {
			const QString before = clean.mid(contextOpen + 1, marker.start - contextOpen - 1);
			int lastNonSpace = -1;
			for (int i = before.size() - 1; i >= 0; --i) {
				if (!before.at(i).isSpace()) {
					lastNonSpace = i;
					break;
				}
			}
			if (lastNonSpace >= 0 && before.at(lastNonSpace) != QLatin1Char(',')
				&& before.at(lastNonSpace) != QLatin1Char('(')) {
				needsLeadingComma = true;
				commaPosition = contextOpen + 1 + lastNonSpace + 1;
			}
		}

		QString block;
		const QString baseIndent = leadingWhitespace(working, marker.start);
		const bool inlineMarker = inHeader || marker.kind == QLatin1String("AUTOARG")
			|| marker.kind == QLatin1String("AUTOINST")
			|| marker.kind == QLatin1String("AUTOINSTPARAM");
		const QString blockIndent = inlineMarker
			? baseIndent + QStringLiteral("    ") : baseIndent;
		QString label = marker.kind;
		if (marker.kind == QLatin1String("AUTOINPUT"))
			label = QStringLiteral("AUTOINPUT (from unused autoinst inputs)");
		else if (marker.kind == QLatin1String("AUTOOUTPUT"))
			label = QStringLiteral("AUTOOUTPUT (from unused autoinst outputs)");
		else if (marker.kind == QLatin1String("AUTOWIRE"))
			label = QStringLiteral("AUTOWIRE (for undeclared instantiated-module outputs)");
		else if (marker.kind == QLatin1String("AUTOREG"))
			label = QStringLiteral("AUTOREG (for this module's undeclared outputs)");
		else if (marker.kind == QLatin1String("AUTOINST"))
			label = QStringLiteral("AUTOINST");
		else if (marker.kind == QLatin1String("AUTOINSTPARAM"))
			label = QStringLiteral("AUTOINSTPARAM");
		else if (marker.kind == QLatin1String("AUTOARG"))
			label = QStringLiteral("AUTOARG");
		block = blockIndent + QStringLiteral("// Beginning of automatic ") + label;
		for (const QString &line : content.lines) {
			if (line.isEmpty())
				block += QLatin1Char('\n');
			else
				block += QLatin1Char('\n') + blockIndent + line;
		}
		block += QLatin1Char('\n') + blockIndent + QStringLiteral("// End of automatics");

		if (marker.kind == QLatin1String("AUTOINSTSTAR")) {
			const QString region = working.mid(marker.end, contextClose - marker.end);
			QString user = region.trimmed();
			if (user.startsWith(QLatin1Char(',')))
				user = user.mid(1).trimmed();
			Edit edit;
			edit.position = marker.end;
			edit.length = region.size();
			edit.replacement = QStringLiteral(",\n") + block + QLatin1Char('\n') + baseIndent;
			if (!user.isEmpty())
				edit.replacement += user;
			edits << edit;
			continue;
		}
		const int lineEnd = lineEndOf(working, marker.end);
		const QString suffix = working.mid(marker.end, lineEnd - marker.end);
		Edit edit;
		edit.position = marker.end;
		if (suffix.trimmed().isEmpty()) {
			edit.length = suffix.size();
			edit.replacement = QLatin1Char('\n') + block;
		} else {
			// 就地换行：保留标记后的原代码（可能还有下一个 AUTO），避免同一行多个标记的编辑互相覆盖。
			edit.length = 0;
			edit.replacement = QLatin1Char('\n') + block + QLatin1Char('\n') + baseIndent;
		}
		edits << edit;
		if (needsLeadingComma) {
			Edit comma;
			comma.position = commaPosition;
			comma.replacement = QStringLiteral(",");
			edits << comma;
		}
	}

	std::sort(edits.begin(), edits.end(), [](const Edit &a, const Edit &b) {
		if (a.position != b.position)
			return a.position > b.position;
		return a.length > b.length;
	});
	for (const Edit &edit : edits)
		working.replace(edit.position, edit.length, edit.replacement);

	result.text = working;
	result.warnings = context.warnings;
	return result;
}

} // namespace svedit::auto_
