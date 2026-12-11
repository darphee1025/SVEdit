#include "lint/BuiltinLint.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace svedit::lint {

namespace {

constexpr qint64 kMaxFileBytes = 8 * 1024 * 1024;

QString ruleCombNba() { return QStringLiteral("always-comb-nba"); }
QString ruleFfBlocking() { return QStringLiteral("always-ff-blocking"); }
QString ruleMultiDriver() { return QStringLiteral("multi-driver"); }
QString ruleCaseDefault() { return QStringLiteral("case-no-default"); }

QString stripCommentsAndStrings(const QString &line, bool *inBlockComment, bool *inString)
{
	QString out = line;
	for (int i = 0; i < line.size(); ++i) {
		if (*inBlockComment) {
			out[i] = QLatin1Char(' ');
			if (line.at(i) == QLatin1Char('*') && i + 1 < line.size()
				&& line.at(i + 1) == QLatin1Char('/')) {
				out[i + 1] = QLatin1Char(' ');
				++i;
				*inBlockComment = false;
			}
			continue;
		}
		if (*inString) {
			out[i] = QLatin1Char(' ');
			if (line.at(i) == QLatin1Char('\\') && i + 1 < line.size()) {
				out[i + 1] = QLatin1Char(' ');
				++i;
			} else if (line.at(i) == QLatin1Char('"')) {
				*inString = false;
			}
			continue;
		}
		if (line.at(i) == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('/')) {
			for (int j = i; j < out.size(); ++j)
				out[j] = QLatin1Char(' ');
			break;
		}
		if (line.at(i) == QLatin1Char('/') && i + 1 < line.size()
			&& line.at(i + 1) == QLatin1Char('*')) {
			out[i] = QLatin1Char(' ');
			out[i + 1] = QLatin1Char(' ');
			++i;
			*inBlockComment = true;
			continue;
		}
		if (line.at(i) == QLatin1Char('"')) {
			out[i] = QLatin1Char(' ');
			*inString = true;
		}
	}
	return out;
}

struct Word {
	int start = 0;
	int length = 0;
	QString text;
};

QVector<Word> wordsOf(const QString &code)
{
	static const QRegularExpression identifier(
		QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
	QVector<Word> words;
	auto it = identifier.globalMatch(code);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		Word word;
		word.start = static_cast<int>(match.capturedStart());
		word.length = static_cast<int>(match.capturedLength());
		word.text = match.captured();
		words.append(word);
	}
	return words;
}

bool isDeclarationHead(const QString &lhs)
{
	static const QRegularExpression declaration(QStringLiteral(
		"^\\s*(?:automatic\\s+|static\\s+|const\\s+|local\\s+|var\\s+)*"
		"(?:int|integer|logic|bit|byte|shortint|longint|real|realtime|time|string)\\b"));
	return declaration.match(lhs).hasMatch();
}

/// 从赋值左侧提取被驱动的简单信号名；位选/拼接/成员访问宁可不报。
QString simpleAssignedName(const QString &lhs)
{
	QString text = lhs.trimmed();
	if (text.isEmpty() || text.contains(QLatin1Char('{')) || text.contains(QLatin1Char('}'))
		|| text.contains(QLatin1Char('.')))
		return QString();
	const int bracket = text.indexOf(QLatin1Char('['));
	if (bracket >= 0)
		text = text.left(bracket).trimmed();
	static const QRegularExpression simple(
		QStringLiteral("^[A-Za-z_$][A-Za-z0-9_$]*$"));
	return simple.match(text).hasMatch() ? text : QString();
}

struct DriverSite {
	int line = -1;
	int column = 0;
};

struct AlwaysState {
	enum class Kind { None, Comb, Ff };
	Kind kind = Kind::None;
	int depth = 0;
	bool started = false;
	bool done = true;
};

struct FileContext {
	QString path;
	QVector<issues::Issue> issues;
	QHash<QString, DriverSite> assignDrivers;
	QHash<QString, DriverSite> alwaysDrivers;
	Suppression suppression;

	bool suppressed(const QString &rule) const
	{
		return suppression.suppressed(rule);
	}

	void add(const QString &rule, issues::Severity severity, int line, int column,
		const QString &message)
	{
		if (suppressed(rule))
			return;
		issues::Issue issue;
		issue.file = path;
		issue.line = line;
		issue.column = column;
		issue.severity = severity;
		issue.origin = QStringLiteral("lint:builtin");
		issue.message = message + ruleSuffix(rule);
		issues.append(issue);
	}
};

void processAssignments(FileContext &ctx, const QString &code, int lineIndex, int startHint,
	AlwaysState::Kind kind)
{
	if (kind == AlwaysState::Kind::None)
		return;
	int parenDepth = 0;
	int statementStart = startHint;
	bool opSeen = false;

	QVector<int> resetPositions;
	for (const Word &word : wordsOf(code)) {
		if (word.text == QLatin1String("begin") || word.text == QLatin1String("end"))
			resetPositions.append(word.start + word.length);
	}
	int resetIndex = 0;

	for (int i = 0; i < code.size(); ++i) {
		while (resetIndex < resetPositions.size() && i >= resetPositions.at(resetIndex)) {
			statementStart = resetPositions.at(resetIndex);
			opSeen = false;
			++resetIndex;
		}
		const QChar ch = code.at(i);
		if (ch == QLatin1Char('(')) {
			++parenDepth;
			continue;
		}
		if (ch == QLatin1Char(')')) {
			--parenDepth;
			continue;
		}
		if (parenDepth != 0)
			continue;
		if (ch == QLatin1Char(';')) {
			statementStart = i + 1;
			opSeen = false;
			continue;
		}
		if (opSeen)
			continue;

		const QChar next = i + 1 < code.size() ? code.at(i + 1) : QChar();
		bool assignment = false;
		bool nonBlocking = false;
		int opStart = i;
		if (ch == QLatin1Char('<') && next == QLatin1Char('=')
			&& (i == 0 || (code.at(i - 1) != QLatin1Char('<')
				&& code.at(i - 1) != QLatin1Char('>')
				&& code.at(i - 1) != QLatin1Char('!')
				&& code.at(i - 1) != QLatin1Char('=')))
			&& (i + 2 >= code.size() || code.at(i + 2) != QLatin1Char('='))) {
			assignment = true;
			nonBlocking = true;
		} else if (ch == QLatin1Char('=') && next != QLatin1Char('=')
			&& (i == 0 || (code.at(i - 1) != QLatin1Char('=')
				&& code.at(i - 1) != QLatin1Char('!')
				&& code.at(i - 1) != QLatin1Char('<')
				&& code.at(i - 1) != QLatin1Char('>')
				&& code.at(i - 1) != QLatin1Char('+')
				&& code.at(i - 1) != QLatin1Char('-')
				&& code.at(i - 1) != QLatin1Char('*')
				&& code.at(i - 1) != QLatin1Char('/')
				&& code.at(i - 1) != QLatin1Char('%')
				&& code.at(i - 1) != QLatin1Char('&')
				&& code.at(i - 1) != QLatin1Char('|')
				&& code.at(i - 1) != QLatin1Char('^')))) {
			assignment = true;
		} else if ((ch == QLatin1Char('+') || ch == QLatin1Char('-')
				|| ch == QLatin1Char('*') || ch == QLatin1Char('/')
				|| ch == QLatin1Char('%') || ch == QLatin1Char('&')
				|| ch == QLatin1Char('|') || ch == QLatin1Char('^'))
			&& next == QLatin1Char('=') && i + 2 < code.size()
			&& code.at(i + 2) != QLatin1Char('=')) {
			assignment = true;
		} else if (ch == QLatin1Char('<') && next == QLatin1Char('<')
			&& i + 2 < code.size() && code.at(i + 2) == QLatin1Char('=')) {
			assignment = true;
		} else if (ch == QLatin1Char('>') && next == QLatin1Char('>')
			&& i + 2 < code.size() && code.at(i + 2) == QLatin1Char('=')) {
			assignment = true;
		}
		if (!assignment)
			continue;

		opSeen = true;
		const QString lhs = code.mid(statementStart, opStart - statementStart).trimmed();
		if (lhs.isEmpty() || isDeclarationHead(lhs))
			continue;
		if (kind == AlwaysState::Kind::Comb && nonBlocking) {
			ctx.add(ruleCombNba(), issues::Severity::Warning, lineIndex, opStart,
				QStringLiteral("always_comb 内使用了非阻塞赋值"));
		} else if (kind == AlwaysState::Kind::Ff && !nonBlocking) {
			ctx.add(ruleFfBlocking(), issues::Severity::Warning, lineIndex, opStart,
				QStringLiteral("always_ff 内使用了阻塞赋值"));
		}
		const QString name = simpleAssignedName(lhs);
		if (!name.isEmpty() && !ctx.alwaysDrivers.contains(name))
			ctx.alwaysDrivers.insert(name, DriverSite{lineIndex, opStart});
	}
}

void scanFile(const QString &path, QVector<issues::Issue> &out)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly) || file.size() > kMaxFileBytes)
		return;
	const QString text = QString::fromUtf8(file.readAll());
	if (text.isEmpty())
		return;
	QStringList lines = text.split(QLatin1Char('\n'));
	FileContext ctx;
	ctx.path = QFileInfo(path).absoluteFilePath();

	bool inBlockComment = false;
	bool inString = false;
	AlwaysState always;
	QVector<QPair<int, bool>> caseStack; // line, hasDefault

	for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
		QString original = lines.at(lineIndex);
		if (original.endsWith(QLatin1Char('\r')))
			original.chop(1);
		ctx.suppression.applyLine(original);
		const QString code = stripCommentsAndStrings(original, &inBlockComment, &inString);
		const QVector<Word> words = wordsOf(code);

		// 非英文字符：只查代码区（注释与字符串已被抹成空格），一行报一条。
		// 列号给首个非英文字符的 UTF-8 字节列，与编辑器实时诊断的口径一致。
		int firstNonAscii = -1;
		int nonAsciiCount = 0;
		for (int i = 0; i < code.size(); ++i) {
			const QChar ch = code.at(i);
			if (ch.unicode() < 0x80)
				continue;
			if (firstNonAscii < 0)
				firstNonAscii = i;
			++nonAsciiCount;
			if (ch.isHighSurrogate() && i + 1 < code.size() && code.at(i + 1).isLowSurrogate())
				++i;
		}
		if (firstNonAscii >= 0) {
			const int glyphLength = (firstNonAscii + 1 < code.size()
				&& code.at(firstNonAscii).isHighSurrogate()
				&& code.at(firstNonAscii + 1).isLowSurrogate()) ? 2 : 1;
			ctx.add(nonAsciiRuleId(), issues::Severity::Warning, lineIndex,
				original.left(firstNonAscii).toUtf8().size(),
				nonAsciiMessage(code.mid(firstNonAscii, glyphLength), nonAsciiCount));
		}

		int headerEnd = -1;
		AlwaysState::Kind headerKind = AlwaysState::Kind::None;
		if (always.done) {
			for (const Word &word : words) {
				if (word.text == QLatin1String("always_comb")) {
					headerKind = AlwaysState::Kind::Comb;
				} else if (word.text == QLatin1String("always_ff")) {
					headerKind = AlwaysState::Kind::Ff;
				} else {
					continue;
				}
				headerEnd = word.start + word.length;
				break;
			}
			if (headerKind != AlwaysState::Kind::None) {
				always.kind = headerKind;
				always.depth = 0;
				always.started = false;
				always.done = false;
			}
		}

		if (!always.done) {
			processAssignments(ctx, code, lineIndex,
				headerEnd >= 0 ? headerEnd : 0, always.kind);
			for (const Word &word : words) {
				if (word.text == QLatin1String("begin")) {
					++always.depth;
					always.started = true;
				} else if (word.text == QLatin1String("end")) {
					if (always.started)
						always.depth = std::max(0, always.depth - 1);
					if (always.started && always.depth == 0)
						always.done = true;
				}
			}
			if (!always.started) {
				// 单语句体：行内出现顶层分号就结束；跨行体继续等到分号。
				bool paren = false;
				for (int i = 0; i < code.size(); ++i) {
					const QChar ch = code.at(i);
					if (ch == QLatin1Char('('))
						paren = true;
					else if (ch == QLatin1Char(')'))
						paren = false;
					else if (ch == QLatin1Char(';') && !paren) {
						always.done = true;
						break;
					}
				}
			}
			if (always.done) {
				always.kind = AlwaysState::Kind::None;
				always.depth = 0;
				always.started = false;
			}
		}

		// assign 驱动只统计 always 之外的连续赋值。
		if (always.done) {
			static const QRegularExpression assignRe(QStringLiteral("\\bassign\\b"));
			auto it = assignRe.globalMatch(code);
			while (it.hasNext()) {
				const QRegularExpressionMatch match = it.next();
				const int assignPos = static_cast<int>(match.capturedStart());
				const int eq = code.indexOf(QLatin1Char('='), assignPos + match.capturedLength());
				if (eq < 0)
					continue;
				const QString lhs = code.mid(assignPos + match.capturedLength(),
					eq - assignPos - match.capturedLength()).trimmed();
				const QString name = simpleAssignedName(lhs);
				if (!name.isEmpty() && !ctx.assignDrivers.contains(name))
					ctx.assignDrivers.insert(name, DriverSite{lineIndex, assignPos});
			}
		}

		// case 无 default：只看关键字，不尝试判断 case 是否在 always 内。
		for (const Word &word : words) {
			if (word.text == QLatin1String("case") || word.text == QLatin1String("casex")
				|| word.text == QLatin1String("casez")) {
				caseStack.append(QPair<int, bool>(lineIndex, false));
			} else if (word.text == QLatin1String("default")) {
				if (!caseStack.isEmpty())
					caseStack.last().second = true;
			} else if (word.text == QLatin1String("endcase")) {
				if (!caseStack.isEmpty()) {
					const auto entry = caseStack.takeLast();
					if (!entry.second)
						ctx.add(ruleCaseDefault(), issues::Severity::Notice, entry.first,
							word.start,
							QStringLiteral("case 分支没有 default"));
				}
			}
		}
	}

	for (auto it = ctx.alwaysDrivers.constBegin(); it != ctx.alwaysDrivers.constEnd(); ++it) {
		if (!ctx.assignDrivers.contains(it.key()))
			continue;
		const DriverSite site = it.value();
		ctx.add(ruleMultiDriver(), issues::Severity::Warning, site.line, site.column,
			QStringLiteral("信号 %1 同时被 assign 和 always 驱动").arg(it.key()));
	}

	out += ctx.issues;
}

bool isHdlFile(const QString &path)
{
	const QString suffix = QFileInfo(path).suffix().toLower();
	return suffix == QLatin1String("v") || suffix == QLatin1String("sv");
}

} // namespace

void Suppression::applyLine(const QString &original)
{
	const int slash = original.indexOf(QStringLiteral("//"));
	if (slash < 0)
		return;
	const QString comment = original.mid(slash + 2).trimmed().toLower();
	const int off = comment.indexOf(QStringLiteral("svedit lint_off"));
	const int on = comment.indexOf(QStringLiteral("svedit lint_on"));
	if (off < 0 && on < 0)
		return;
	const bool isOff = off >= 0 && (on < 0 || off < on);
	const QString directive = isOff ? QStringLiteral("svedit lint_off")
		: QStringLiteral("svedit lint_on");
	const int at = isOff ? off : on;
	QString rest = comment.mid(at + directive.size()).trimmed();
	if (!rest.isEmpty() && rest.at(0) == QLatin1Char('='))
		rest = rest.mid(1).trimmed();
	const int space = rest.indexOf(QRegularExpression(QStringLiteral("\\s")));
	const QString rule = (space < 0 ? rest : rest.left(space)).trimmed();
	if (isOff) {
		if (rule.isEmpty())
			m_allOff = true;
		else
			m_offRules.insert(rule);
	} else {
		if (rule.isEmpty()) {
			m_allOff = false;
			m_offRules.clear();
		} else {
			m_offRules.remove(rule);
		}
	}
}

bool Suppression::suppressed(const QString &rule) const
{
	return m_allOff || m_offRules.contains(rule);
}

QString nonAsciiRuleId()
{
	return QStringLiteral("non-ascii");
}

QString ruleSuffix(const QString &rule)
{
	return QStringLiteral("（%1）").arg(rule);
}

QString nonAsciiMessage(const QString &glyph, int count)
{
	const QString shown = glyph.isEmpty() ? QStringLiteral("?") : glyph;
	uint codePoint = shown.at(0).unicode();
	if (shown.size() >= 2 && shown.at(0).isHighSurrogate() && shown.at(1).isLowSurrogate())
		codePoint = QChar::surrogateToUcs4(shown.at(0), shown.at(1));
	const QString point = QStringLiteral("U+%1")
		.arg(QString::number(codePoint, 16).toUpper(), 4, QLatin1Char('0'));
	if (count > 1)
		return QStringLiteral("代码行包含 %1 处非英文字符，首个为“%2”（%3）")
			.arg(count).arg(shown, point);
	return QStringLiteral("代码行包含非英文字符“%1”（%2）").arg(shown, point);
}

QVector<issues::Issue> scanBuiltinRules(const QStringList &files, const QString &origin)
{
	QVector<issues::Issue> issues;
	for (const QString &file : files) {
		if (!isHdlFile(file))
			continue;
		const int before = issues.size();
		scanFile(file, issues);
		if (origin != QLatin1String("lint:builtin")) {
			for (int i = before; i < issues.size(); ++i)
				issues[i].origin = origin;
		}
	}
	std::sort(issues.begin(), issues.end(), issues::issueLessThan);
	return issues;
}

} // namespace svedit::lint
