#include "terminal/TerminalPath.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QVector>

#include <algorithm>

namespace svedit {

namespace {

constexpr int kMaxScanChars = 4096;
constexpr int kMaxSuffixVariants = 4;

struct ColumnText {
	QString text;
	QVector<int> charToColumn; // 字符下标 → 单元格列
};

struct Token {
	int begin = 0; // 行内字符下标（含）
	int end = 0;   // 行内字符下标（不含）
	QString text;  // 去掉引号与反斜杠转义后的路径写法
};

struct Candidate {
	QString path;
	int line = 0;
	int column = 0;
};

ColumnText buildColumnText(const QStringList &cells)
{
	ColumnText out;
	for (int col = 0; col < cells.size(); ++col) {
		const QString &cell = cells.at(col);
		if (cell.isEmpty())
			continue;
		for (const QChar ch : cell) {
			out.text += ch;
			out.charToColumn.append(col);
		}
	}
	return out;
}

bool isTokenSeparator(QChar ch, bool splitAngleBrackets)
{
	return ch.isSpace() || ch == QLatin1Char('|') || ch == QLatin1Char('&')
		|| ch == QLatin1Char(';')
		|| (splitAngleBrackets
			&& (ch == QLatin1Char('<') || ch == QLatin1Char('>')));
}

/// 扫描 [from,to) 内的 token；引号内的空格属于 token，反斜杠转义下一个字符。
/// splitAngleBrackets=false 时把 `>` 留在 token 里，便于识别 `P>` 这类提示符。
void scanTokens(const QString &line, int from, int to, QVector<Token> &tokens,
	bool splitAngleBrackets = true)
{
	const int size = line.size();
	from = std::clamp(from, 0, size);
	to = std::clamp(to, from, size);
	int i = from;
	while (i < to) {
		const QChar first = line.at(i);
		if (isTokenSeparator(first, splitAngleBrackets)) {
			++i;
			continue;
		}
		const int start = i;
		QString value;
		if (first == QLatin1Char('"') || first == QLatin1Char('\'')) {
			const QChar quote = first;
			++i;
			while (i < to) {
				const QChar current = line.at(i);
				if (current == QLatin1Char('\\') && i + 1 < to) {
					value += line.at(i + 1);
					i += 2;
					continue;
				}
				++i;
				if (current == quote)
					break;
				value += current;
			}
			tokens.append(Token{start, i, value});
			continue;
		}
		while (i < to) {
			const QChar current = line.at(i);
			if (isTokenSeparator(current, splitAngleBrackets) || current == QLatin1Char('"')
				|| current == QLatin1Char('\''))
				break;
			if (current == QLatin1Char('\\') && i + 1 < to) {
				value += line.at(i + 1);
				i += 2;
				continue;
			}
			value += current;
			++i;
		}
		tokens.append(Token{start, i, value});
	}
}

bool looksLikeUrl(const QString &text)
{
	const QString lower = text.toLower();
	if (lower.startsWith(QLatin1String("file://")))
		return false;
	if (text.contains(QLatin1String("://")))
		return true;
	const int colon = lower.indexOf(QLatin1Char(':'));
	if (colon <= 0)
		return false;
	static const QStringList schemes = {
		QStringLiteral("http"), QStringLiteral("https"), QStringLiteral("ftp"),
		QStringLiteral("ftps"), QStringLiteral("mailto"), QStringLiteral("ssh"),
		QStringLiteral("git"), QStringLiteral("svn"), QStringLiteral("data"),
		QStringLiteral("tel"), QStringLiteral("news"), QStringLiteral("ws"),
		QStringLiteral("wss")};
	return schemes.contains(lower.left(colon));
}

QString expandHome(const QString &path)
{
	if (path == QLatin1String("~"))
		return QDir::homePath();
	if (path.startsWith(QLatin1String("~/")))
		return QDir::homePath() + path.mid(1);
	return path;
}

QString localPathOf(const QString &text)
{
	if (!text.startsWith(QLatin1String("file://"), Qt::CaseInsensitive))
		return text;
	const QUrl url(text);
	const QString host = url.host().toLower();
	if (!host.isEmpty() && host != QLatin1String("localhost"))
		return QString();
	return url.toLocalFile();
}

QString makeAbsolute(const QString &pathText, const QString &base)
{
	QString path = expandHome(pathText);
	if (path.isEmpty())
		return QString();
	if (QDir::isAbsolutePath(path))
		return QDir::cleanPath(path);
	if (base.isEmpty())
		return QString();
	return QDir::cleanPath(base + QLatin1Char('/') + path);
}

/// 去重后的候选取法：Token 原样 → 逐级去掉尾随标点；每个变体按
/// file(:line[:col]) → file(line,col) → file(line) → 字面路径 的顺序展开。
void appendCandidates(const QString &variant, QVector<Candidate> &out)
{
	static const QRegularExpression colonColumn(
		QStringLiteral("^(.+):(\\d+):(\\d+)$"));
	static const QRegularExpression colonLine(QStringLiteral("^(.+):(\\d+)$"));
	static const QRegularExpression parenColumn(
		QStringLiteral("^(.+)\\((\\d+),(\\d+)\\)$"));
	static const QRegularExpression parenLine(QStringLiteral("^(.+)\\((\\d+)\\)$"));
	const auto append = [&out](const QString &path, int line, int column) {
		if (path.isEmpty())
			return;
		for (const Candidate &existing : out) {
			if (existing.path == path && existing.line == line
				&& existing.column == column)
				return;
		}
		out.append(Candidate{path, line, column});
	};

	QRegularExpressionMatch match = colonColumn.match(variant);
	if (match.hasMatch()) {
		append(match.captured(1), match.captured(2).toInt(),
			match.captured(3).toInt());
	}
	match = colonLine.match(variant);
	if (match.hasMatch())
		append(match.captured(1), match.captured(2).toInt(), 0);
	match = parenColumn.match(variant);
	if (match.hasMatch()) {
		append(match.captured(1), match.captured(2).toInt(),
			match.captured(3).toInt());
	}
	match = parenLine.match(variant);
	if (match.hasMatch())
		append(match.captured(1), match.captured(2).toInt(), 0);
	append(variant, 0, 0);
}

QVector<Candidate> candidatesFor(const QString &tokenText)
{
	QVector<Candidate> candidates;
	QString variant = tokenText;
	for (int i = 0; i < kMaxSuffixVariants && !variant.isEmpty(); ++i) {
		appendCandidates(variant, candidates);
		const QChar last = variant.at(variant.size() - 1);
		if (QStringLiteral(",;:)]}.").contains(last))
			variant.chop(1);
		else
			break;
	}
	return candidates;
}

bool fillResolved(const QString &absolute, QString *canonical, bool *isDir)
{
	const QFileInfo info(absolute);
	if (!info.exists())
		return false;
	*canonical = info.canonicalFilePath();
	if (canonical->isEmpty())
		*canonical = info.absoluteFilePath();
	*isDir = info.isDir();
	return true;
}

TerminalPathHit makeHit(const Token &token, const QString &absolute,
	const QString &raw, const Candidate &candidate, bool isDir,
	const ColumnText *columns)
{
	TerminalPathHit hit;
	hit.raw = raw;
	hit.absolute = absolute;
	hit.line = isDir ? 0 : std::max(0, candidate.line);
	hit.column = isDir ? 0 : std::max(0, candidate.column);
	hit.kind = isDir ? TerminalPathKind::Directory : TerminalPathKind::File;
	hit.charStart = token.begin;
	hit.charEnd = token.end;
	if (columns && !columns->charToColumn.isEmpty()) {
		const int begin = std::clamp(token.begin, 0,
			static_cast<int>(columns->charToColumn.size()) - 1);
		const int end = std::clamp(token.end - 1, begin,
			static_cast<int>(columns->charToColumn.size()) - 1);
		hit.cellStart = columns->charToColumn.at(begin);
		hit.cellEnd = columns->charToColumn.at(end);
	}
	return hit;
}

/// 先 cwd（绝对路径亦然），再 `ls <目录>` 命令上下文，最后项目根兜底；
/// 后两级都必须唯一命中。命令上下文只用于没有目录成分的裸文件名。
TerminalPathHit resolveToken(const Token &token, const QString &cwd,
	const QString &projectRoot, const QStringList &commandBases,
	const ColumnText *columns)
{
	const QString &value = token.text;
	if (value.isEmpty() || value.size() > kMaxScanChars)
		return TerminalPathHit();
	if (value.startsWith(QLatin1Char('-')))
		return TerminalPathHit();
	static const QRegularExpression pureNumber(QStringLiteral("^\\d+$"));
	if (pureNumber.match(value).hasMatch())
		return TerminalPathHit();
	for (const QChar ch : value) {
		if (ch.unicode() < 0x20)
			return TerminalPathHit();
	}
	if (looksLikeUrl(value))
		return TerminalPathHit();

	const QVector<Candidate> candidates = candidatesFor(value);
	const auto resolvedFor = [&](const Candidate &candidate, const QString &base,
		QString *absolute, QString *rawText, bool *isDir) {
		const QString text = localPathOf(candidate.path);
		if (text.isEmpty())
			return false;
		if (looksLikeUrl(text))
			return false;
		const QString path = makeAbsolute(text, base);
		if (path.isEmpty())
			return false;
		QString canonical;
		if (!fillResolved(path, &canonical, isDir))
			return false;
		*absolute = canonical;
		*rawText = text;
		return true;
	};

	for (const Candidate &candidate : candidates) {
		QString absolute;
		QString rawText;
		bool isDir = false;
		if (resolvedFor(candidate, cwd, &absolute, &rawText, &isDir))
			return makeHit(token, absolute, rawText, candidate, isDir, columns);
	}

	// `ls <目录>` 列出的裸文件名：只对不带目录成分的相对写法生效。
	const QString expanded = expandHome(value);
	const bool bareName = !QDir::isAbsolutePath(expanded)
		&& !value.contains(QLatin1Char('/'))
		&& value != QLatin1String("~");
	if (bareName && !commandBases.isEmpty()) {
		QString contextAbsolute;
		QString contextRaw;
		bool contextIsDir = false;
		Candidate contextCandidate;
		QSet<QString> contextDistinct;
		for (const QString &base : commandBases) {
			if (base.isEmpty())
				continue;
			for (const Candidate &candidate : candidates) {
				QString absolute;
				QString rawText;
				bool isDir = false;
				if (!resolvedFor(candidate, base, &absolute, &rawText, &isDir))
					continue;
				contextDistinct.insert(absolute);
				if (contextAbsolute.isEmpty()) {
					contextAbsolute = absolute;
					contextRaw = rawText;
					contextIsDir = isDir;
					contextCandidate = candidate;
				}
			}
		}
		if (contextDistinct.size() == 1) {
			return makeHit(token, contextAbsolute, contextRaw, contextCandidate,
				contextIsDir, columns);
		}
		if (!contextDistinct.isEmpty())
			return TerminalPathHit(); // 多个 ls 目录都命中：不猜
	}

	if (projectRoot.isEmpty())
		return TerminalPathHit();
	QString fallbackAbsolute;
	QString fallbackRaw;
	bool fallbackIsDir = false;
	Candidate fallbackCandidate;
	QSet<QString> distinct;
	for (const Candidate &candidate : candidates) {
		const QString text = localPathOf(candidate.path);
		if (text.isEmpty() || QDir::isAbsolutePath(expandHome(text)))
			continue;
		QString absolute;
		QString rawText;
		bool isDir = false;
		if (!resolvedFor(candidate, projectRoot, &absolute, &rawText, &isDir))
			continue;
		distinct.insert(absolute);
		if (fallbackAbsolute.isEmpty()) {
			fallbackAbsolute = absolute;
			fallbackRaw = rawText;
			fallbackIsDir = isDir;
			fallbackCandidate = candidate;
		}
	}
	if (distinct.size() != 1)
		return TerminalPathHit();
	return makeHit(token, fallbackAbsolute, fallbackRaw, fallbackCandidate,
		fallbackIsDir, columns);
}

int charIndexAtColumn(const ColumnText &columns, int cellX)
{
	for (int i = 0; i < columns.charToColumn.size(); ++i) {
		if (columns.charToColumn.at(i) == cellX)
			return i;
	}
	return -1;
}

TerminalPathHit hyperlinkHit(const QStringList &cells, const QStringList &uris,
	int cellX)
{
	Q_UNUSED(cells)
	if (cellX < 0 || cellX >= uris.size())
		return TerminalPathHit();
	const QString uri = uris.at(cellX);
	if (uri.isEmpty())
		return TerminalPathHit();
	const QUrl url(uri);
	if (url.scheme().compare(QLatin1String("file"), Qt::CaseInsensitive) != 0)
		return TerminalPathHit();
	const QString host = url.host().toLower();
	if (!host.isEmpty() && host != QLatin1String("localhost"))
		return TerminalPathHit();
	const QString local = url.toLocalFile();
	if (local.isEmpty())
		return TerminalPathHit();
	const QFileInfo info(local);
	if (!info.exists())
		return TerminalPathHit();
	QString canonical = info.canonicalFilePath();
	if (canonical.isEmpty())
		canonical = info.absoluteFilePath();
	TerminalPathHit hit;
	hit.raw = canonical;
	hit.absolute = canonical;
	hit.kind = info.isDir() ? TerminalPathKind::Directory : TerminalPathKind::File;
	int start = cellX;
	int end = cellX;
	while (start > 0 && uris.at(start - 1) == uri)
		--start;
	while (end + 1 < uris.size() && uris.at(end + 1) == uri)
		++end;
	hit.cellStart = start;
	hit.cellEnd = end;
	return hit;
}

TerminalPathHit detectAtCharIndex(const QString &text, int charIndex,
	const QString &cwd, const QString &projectRoot,
	const QStringList &commandBases, ColumnText *columns)
{
	if (text.isEmpty() || text.size() > kMaxScanChars || charIndex < 0
		|| charIndex >= text.size())
		return TerminalPathHit();
	QVector<Token> tokens;
	scanTokens(text, 0, text.size(), tokens);
	for (const Token &token : tokens) {
		if (charIndex < token.begin || charIndex >= token.end)
			continue;
		return resolveToken(token, cwd, projectRoot, commandBases, columns);
	}
	return TerminalPathHit();
}

/// 提示符判定：`P> ls`、`user@host:/x$ ls`、行首 `ls` 都接受；`echo ls` 拒绝。
bool looksLikePromptToken(const QString &text)
{
	if (text.isEmpty())
		return false;
	const QChar last = text.at(text.size() - 1);
	return QStringLiteral("$#%>]").contains(last);
}

} // namespace

QStringList terminalPathCommandBases(const QString &lineText, const QString &cwd)
{
	if (lineText.isEmpty() || lineText.size() > kMaxScanChars)
		return QStringList();
	QVector<Token> tokens;
	scanTokens(lineText, 0, lineText.size(), tokens, false);
	int lsIndex = -1;
	for (int i = 0; i < tokens.size(); ++i) {
		if (tokens.at(i).text != QLatin1String("ls"))
			continue;
		if (i == 0 || looksLikePromptToken(tokens.at(i - 1).text)) {
			lsIndex = i;
			break;
		}
	}
	if (lsIndex < 0)
		return QStringList();
	QStringList bases;
	for (int i = lsIndex + 1; i < tokens.size(); ++i) {
		const QString &text = tokens.at(i).text;
		if (text.isEmpty() || text.startsWith(QLatin1Char('-'))
			|| looksLikeUrl(text)) {
			continue;
		}
		const QString path = localPathOf(text);
		if (path.isEmpty())
			continue;
		const QString absolute = makeAbsolute(path, cwd);
		if (absolute.isEmpty())
			continue;
		const QFileInfo info(absolute);
		if (!info.exists() || !info.isDir())
			continue;
		QString canonical = info.canonicalFilePath();
		if (canonical.isEmpty())
			canonical = info.absoluteFilePath();
		if (!bases.contains(canonical))
			bases.append(canonical);
	}
	return bases;
}

TerminalPathHit detectTerminalPath(const QStringList &cells,
	const QStringList &hyperlinkUris, int cellX, const QString &cwd,
	const QString &projectRoot, const QStringList &commandBases)
{
	// OSC 8 优先：指向本地且存在的文件才认。
	const TerminalPathHit link = hyperlinkHit(cells, hyperlinkUris, cellX);
	if (link.isValid())
		return link;
	if (cellX < 0 || cellX >= cells.size())
		return TerminalPathHit();
	const ColumnText columns = buildColumnText(cells);
	if (columns.text.isEmpty())
		return TerminalPathHit();
	const int charIndex = charIndexAtColumn(columns, cellX);
	if (charIndex < 0)
		return TerminalPathHit();

	ColumnText mutableColumns = columns;
	return detectAtCharIndex(columns.text, charIndex, cwd, projectRoot,
		commandBases, &mutableColumns);
}

TerminalPathHit detectTerminalPathAtText(const QString &lineText, int charIndex,
	const QString &cwd, const QString &projectRoot,
	const QStringList &commandBases)
{
	return detectAtCharIndex(lineText, charIndex, cwd, projectRoot,
		commandBases, nullptr);
}

TerminalPathHit detectTerminalPathInText(const QString &text, const QString &cwd,
	const QString &projectRoot)
{
	if (text.size() > kMaxScanChars)
		return TerminalPathHit();
	const QString trimmed = text.trimmed();
	if (trimmed.isEmpty())
		return TerminalPathHit();
	// 只接受单行选区；末尾换行会在 trim 时去掉，内部换行仍然拒绝。
	if (trimmed.contains(QLatin1Char('\n')) || trimmed.contains(QLatin1Char('\r')))
		return TerminalPathHit();
	const int offset = static_cast<int>(text.indexOf(trimmed));
	QVector<Token> tokens;
	scanTokens(text, offset, offset + trimmed.size(), tokens);
	TerminalPathHit found;
	QSet<QString> distinct;
	for (const Token &token : tokens) {
		const TerminalPathHit hit = resolveToken(token, cwd, projectRoot,
			QStringList(), nullptr);
		if (!hit.isValid())
			continue;
		distinct.insert(hit.absolute);
		if (!found.isValid())
			found = hit;
	}
	if (distinct.size() != 1)
		return TerminalPathHit();
	return found;
}

} // namespace svedit