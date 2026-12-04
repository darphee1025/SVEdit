#include "search/SearchModel.h"

#include "compat/QtCompat.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace svedit {

namespace {

/// 扩展模式的反斜杠转义；未知转义按转义后的字面字符处理。
QString expandEscapes(const QString &text) {
	QString out;
	out.reserve(text.size());
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch != QLatin1Char('\\') || i + 1 >= text.size()) {
			out.append(ch);
			continue;
		}
		const QChar next = text.at(++i);
		switch (next.unicode()) {
		case 'n': out.append(QLatin1Char('\n')); break;
		case 'r': out.append(QLatin1Char('\r')); break;
		case 't': out.append(QLatin1Char('\t')); break;
		case '0': out.append(QChar(0)); break;
		case '\\': out.append(QLatin1Char('\\')); break;
		case 'x': {
			int value = 0;
			int digits = 0;
			while (digits < 2 && i + 1 < text.size()) {
				const QChar hex = text.at(i + 1);
				const int digit = hex.isDigit() ? hex.digitValue()
					: (hex.toLower() >= QLatin1Char('a') && hex.toLower() <= QLatin1Char('f')
						? hex.toLower().unicode() - 'a' + 10 : -1);
				if (digit < 0)
					break;
				value = value * 16 + digit;
				++digits;
				++i;
			}
			if (digits == 0)
				out.append(QStringLiteral("\\x"));
			else
				out.append(QChar(value));
			break;
		}
		default:
			out.append(next);
			break;
		}
	}
	return out;
}

/// 编译查询表达式；非法正则通过 out 参数返回原因，不抛异常。
QString buildPattern(const SearchOptions &options, bool *valid, QString *error) {
	const QString literal = options.useEscapes && !options.useRegex
		? expandEscapes(options.pattern) : options.pattern;
	const QString body = options.useRegex ? options.pattern : QRegularExpression::escape(literal);
	if (options.useRegex) {
		const QRegularExpression probe(options.pattern, QRegularExpression::UseUnicodePropertiesOption);
		if (!probe.isValid()) {
			if (valid)
				*valid = false;
			if (error)
				*error = QStringLiteral("正则表达式无效: %1").arg(probe.errorString());
			return QString();
		}
	}
	if (valid)
		*valid = true;
	// 用环视代替 \b：模式本身以标点开头/结尾（如 `--flag`）时 \b 无法成立，
	// 环视只约束命中两侧不是单词字符，与模式首字符类别无关。
	return options.wholeWord ? QStringLiteral("(?<!\\w)(?:%1)(?!\\w)").arg(body) : body;
}

QRegularExpression makeRegex(const SearchOptions &options, bool *valid, QString *error) {
	const QString pattern = buildPattern(options, valid, error);
	const auto flags = options.caseSensitive
		? QRegularExpression::UseUnicodePropertiesOption
		: (QRegularExpression::UseUnicodePropertiesOption | QRegularExpression::CaseInsensitiveOption);
	return QRegularExpression(pattern, flags);
}

int byteColumn(const QString &lineText, int charIndex) {
	return static_cast<int>(lineText.left(charIndex).toUtf8().size());
}

/// 展开替换模板中的 \1 与 $1 形式捕获组引用；字面量模式不走这里。
QString expandReplacement(const QRegularExpressionMatch &match, const QString &tpl) {
	QString out;
	for (int i = 0; i < tpl.size(); ++i) {
		const QChar ch = tpl.at(i);

		if ((ch == QLatin1Char('\\') || ch == QLatin1Char('$')) && i + 1 < tpl.size() && tpl.at(i + 1).isDigit()) {
			out += match.captured(tpl.at(i + 1).digitValue());
			++i;
			continue;
		}
		if (ch == QLatin1Char('\\') && i + 1 < tpl.size()) { // \\ 与 \n 等转义
			const QChar next = tpl.at(i + 1);
			if (next == QLatin1Char('\\'))
				out += QLatin1Char('\\');
			else if (next == QLatin1Char('n'))
				out += QLatin1Char('\n');
			else if (next == QLatin1Char('t'))
				out += QLatin1Char('\t');
			else
				out += next;
			++i;
			continue;
		}
		out += ch;
	}
	return out;
}

} // namespace

namespace {

/// 已经编译好正则的行内查找：调用方负责"一次扫描只编译一次"。
/// 早先每行都构造 QRegularExpression，万文件工程搜索会做数百万次编译（实测 46 秒量级）。
QVector<SearchMatch> findInLineCompiled(const QString &filePath, int lineIndex,
	const QString &lineText, const SearchOptions &options, const QRegularExpression &regex) {
	QVector<SearchMatch> found;
	if (options.pattern.isEmpty() || !regex.isValid())
		return found;

	int from = 0;
	while (from <= lineText.size()) {
		const QRegularExpressionMatch match = regex.match(lineText, from);
		if (!match.hasMatch())
			break;

		const int start = static_cast<int>(match.capturedStart());
		const int length = static_cast<int>(match.capturedLength());
		if (length <= 0) { // 零宽匹配必须前进一格，不能原地死循环
			from = start + 1;
			continue;
		}

		SearchMatch record;
		record.filePath = filePath;
		record.line = lineIndex;
		record.column = byteColumn(lineText, start);
		record.length = static_cast<int>(lineText.mid(start, length).toUtf8().size());
		record.lineText = lineText;
		found.append(record);
		if (found.size() >= options.maxMatches)
			break;

		from = start + length;
	}
	return found;
}

QString effectiveLiteral(const SearchOptions &options) {
	return options.useEscapes && !options.useRegex
		? expandEscapes(options.pattern) : options.pattern;
}

struct MultilineLayout {
	QStringList lines;
	QVector<int> lineStartChar;
	QVector<int> lineStartByte;

	explicit MultilineLayout(const QString &text) {
		lines = text.split(QLatin1Char('\n'));
		lineStartChar.reserve(lines.size());
		lineStartByte.reserve(lines.size());
		int charOffset = 0;
		int byteOffset = 0;
		for (const QString &line : lines) {
			lineStartChar.append(charOffset);
			lineStartByte.append(byteOffset);
			charOffset += line.size() + 1;
			byteOffset += line.toUtf8().size() + 1;
		}
	}

	int lineAt(int charPosition) const {
		const auto it = std::upper_bound(lineStartChar.begin(), lineStartChar.end(), charPosition);
		return qMax(0, static_cast<int>(it - lineStartChar.begin()) - 1);
	}
};

QRegularExpression multilineRegex(const QString &literal, const SearchOptions &options,
	bool *valid, QString *error) {
	// 扩展模式的多行字面量同时接受 LF 与 CRLF；逐行转义后用 \r?\n 连接。
	QString normalized = literal;
	normalized.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	const QStringList parts = normalized.split(QLatin1Char('\n'));
	QString body;
	for (int i = 0; i < parts.size(); ++i) {
		if (i > 0)
			body += QStringLiteral("\\r?\\n");
		body += QRegularExpression::escape(parts.at(i));
	}
	if (valid)
		*valid = true;
	if (error)
		error->clear();
	const QString pattern = options.wholeWord
		? QStringLiteral("(?<!\\w)(?:%1)(?!\\w)").arg(body) : body;
	const auto flags = options.caseSensitive
		? QRegularExpression::UseUnicodePropertiesOption
		: (QRegularExpression::UseUnicodePropertiesOption
			| QRegularExpression::CaseInsensitiveOption);
	QRegularExpression regex(pattern, flags);
	if (!regex.isValid()) {
		if (valid)
			*valid = false;
		if (error)
			*error = QStringLiteral("扩展模式查找式无效: %1").arg(regex.errorString());
	}
	return regex;
}

QVector<SearchMatch> findMultilineLiteral(const QString &filePath, const QString &text,
	const QString &literal, const SearchOptions &options, int rangeStartByte,
	int rangeEndByte, const std::atomic_bool *cancelRequested) {
	QVector<SearchMatch> found;
	bool valid = false;
	QString error;
	const QRegularExpression regex = multilineRegex(literal, options, &valid, &error);
	if (!valid)
		return found;
	const MultilineLayout layout(text);
	auto matches = regex.globalMatch(text);
	while (matches.hasNext() && found.size() < options.maxMatches) {
		if (cancelRequested && cancelRequested->load())
			return found;
		const QRegularExpressionMatch match = matches.next();
		const int start = static_cast<int>(match.capturedStart());
		const int length = static_cast<int>(match.capturedLength());
		if (length <= 0)
			continue;
		const int line = layout.lineAt(start);
		const int charColumn = start - layout.lineStartChar.at(line);
		const QString &lineText = layout.lines.at(line);
		const int columnBytes = lineText.left(charColumn).toUtf8().size();
		const int absStart = layout.lineStartByte.at(line) + columnBytes;
		const int matchBytes = text.mid(start, length).toUtf8().size();
		if (rangeStartByte >= 0 && (absStart < rangeStartByte
			|| absStart + matchBytes > rangeEndByte))
			continue;
		SearchMatch record;
		record.filePath = filePath;
		record.line = line;
		record.column = columnBytes;
		record.length = matchBytes;
		record.lineText = lineText;
		found.append(record);
	}
	return found;
}

ReplaceOutcome replaceMultilineLiteral(const QString &text, const QString &literal,
	const SearchOptions &options, const QString &replacement) {
	ReplaceOutcome outcome;
	bool valid = false;
	QString error;
	const QRegularExpression regex = multilineRegex(literal, options, &valid, &error);
	if (!valid) {
		outcome.error = error;
		return outcome;
	}
	const MultilineLayout layout(text);
	QString rebuilt;
	int lastEnd = 0;
	auto matches = regex.globalMatch(text);
	while (matches.hasNext()) {
		const QRegularExpressionMatch match = matches.next();
		const int start = static_cast<int>(match.capturedStart());
		const int length = static_cast<int>(match.capturedLength());
		if (length <= 0) {
			outcome.error = QStringLiteral("正则表达式匹配到空字符串（零宽），已取消替换以免破坏原文");
			outcome.newText = text;
			outcome.replaced = 0;
			outcome.edits.clear();
			return outcome;
		}
		const int line = layout.lineAt(start);
		const int charColumn = start - layout.lineStartChar.at(line);
		const QString &lineText = layout.lines.at(line);
		const int columnBytes = lineText.left(charColumn).toUtf8().size();
		SearchEdit edit;
		edit.line = line;
		edit.column = columnBytes;
		edit.length = text.mid(start, length).toUtf8().size();
		edit.text = replacement;
		outcome.edits.append(edit);
		++outcome.replaced;
		rebuilt += text.mid(lastEnd, start - lastEnd);
		rebuilt += replacement;
		lastEnd = start + length;
	}
	rebuilt += text.mid(lastEnd);
	outcome.newText = rebuilt;
	return outcome;
}

} // namespace

QVector<SearchMatch> SearchModel::findInLine(const QString &filePath, int lineIndex,
	const QString &lineText, const SearchOptions &options) {
	bool valid = false;
	QString patternError;
	const QRegularExpression regex = makeRegex(options, &valid, &patternError);
	if (!valid || !regex.isValid())
		return {};
	return findInLineCompiled(filePath, lineIndex, lineText, options, regex);
}

QVector<SearchMatch> SearchModel::findInText(const QString &filePath, const QString &text,
	const SearchOptions &options, int rangeStartByte, int rangeEndByte,
	const std::atomic_bool *cancelRequested) {
	QVector<SearchMatch> found;
	if (options.pattern.isEmpty())
		return found;

	const QString literal = effectiveLiteral(options);
	if (!options.useRegex && literal.contains(QLatin1Char('\n')))
		return findMultilineLiteral(filePath, text, literal, options, rangeStartByte,
			rangeEndByte, cancelRequested);

	bool valid = false;
	QString patternError;
	const QRegularExpression regex = makeRegex(options, &valid, &patternError);
	if (!valid || !regex.isValid())
		return found;

	if (rangeStartByte >= 0 && rangeEndByte >= 0 && rangeEndByte < rangeStartByte)
		std::swap(rangeStartByte, rangeEndByte);

	const QStringList lines = text.split(QLatin1Char('\n'));
	qint64 lineStartByte = 0;
	for (int i = 0; i < lines.size() && found.size() < options.maxMatches; ++i) {
		if (cancelRequested && cancelRequested->load())
			return found;
		const QString &line = lines.at(i);
		const QVector<SearchMatch> lineMatches = findInLineCompiled(filePath, i, line, options, regex);
		for (const SearchMatch &record : lineMatches) {
			if (found.size() >= options.maxMatches)
				break;
			if (rangeStartByte >= 0) {
				const qint64 absStart = lineStartByte + record.column;
				const qint64 absEnd = absStart + record.length;
				// 选区查找按"整段命中都在选区内"判定，跨出选区边界的命中不收
				if (absStart < rangeStartByte || absEnd > rangeEndByte)
					continue;
			}
			found.append(record);
		}
		lineStartByte += static_cast<qint64>(line.toUtf8().size()) + 1; // +1 为换行符
	}
	return found;
}

ReplaceOutcome SearchModel::replaceInText(const QString &text, const SearchOptions &options,
	const QString &replacement) {
	ReplaceOutcome outcome;
	if (options.pattern.isEmpty()) {
		outcome.error = QStringLiteral("搜索内容为空");
		return outcome;
	}

	const QString replacementText = options.useEscapes && !options.useRegex
		? expandEscapes(replacement) : replacement;
	const QString literal = effectiveLiteral(options);
	if (!options.useRegex && literal.contains(QLatin1Char('\n')))
		return replaceMultilineLiteral(text, literal, options, replacementText);

	bool valid = false;
	QString patternError;
	const QRegularExpression regex = makeRegex(options, &valid, &patternError);
	if (!valid || !regex.isValid()) {
		outcome.error = patternError.isEmpty() ? QStringLiteral("正则表达式无效") : patternError;
		return outcome;
	}

	const QStringList lines = text.split(QLatin1Char('\n'));
	QStringList rebuilt;
	rebuilt.reserve(lines.size());

	bool sawZeroWidth = false;
	for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
		const QString &line = lines.at(lineIndex);
		QString current;
		int from = 0;
		while (from <= line.size()) {
			const QRegularExpressionMatch match = regex.match(line, from);
			if (!match.hasMatch()) {
				current += line.mid(from);
				break;
			}

			const int start = static_cast<int>(match.capturedStart());
			const int length = static_cast<int>(match.capturedLength());
			if (length <= 0) {
				// 零宽匹配不产生编辑；记录并用相同原文拼回去，最终整段文本不变
				sawZeroWidth = true;
				current += line.mid(from, start - from + 1);
				from = start + 1;
				continue;
			}

			current += line.mid(from, start - from);
			const QString expanded = options.useRegex
				? expandReplacement(match, replacement) : replacementText;
			current += expanded;

			SearchEdit edit;
			edit.line = lineIndex;
			edit.column = byteColumn(line, start);
			edit.length = static_cast<int>(line.mid(start, length).toUtf8().size());
			edit.text = expanded;
			outcome.edits.append(edit);
			outcome.replaced += 1;

			from = start + length;
		}
		rebuilt.append(current);
	}

	outcome.newText = rebuilt.join(QLatin1Char('\n'));
	if (sawZeroWidth) {
		// 有零宽命中时按"宁可不改"处理：清空编辑、恢复原文并报告原因
		outcome.replaced = 0;
		outcome.edits.clear();
		outcome.newText = text;
		outcome.error = QStringLiteral("正则表达式匹配到空字符串（零宽），已取消替换以免破坏原文");
	}
	return outcome;
}

QVector<SearchEdit> SearchModel::filterEditsToScan(const QVector<SearchEdit> &edits,
	const QString &currentText, const QVector<SearchMatch> &scannedMatches) {
	QHash<int, QString> expectedLine;
	QHash<int, QSet<quint64>> expectedSpans;
	auto normalizeLine = [](QString line) {
		// 磁盘扫描保留 CRLF 的 '\r' 与 BOM，编辑器内存文本则已归一为 LF/无 BOM。
		if (line.startsWith(QChar(0xFEFF)))
			line.remove(0, 1);
		if (line.endsWith(QLatin1Char('\r')))
			line.chop(1);
		return line;
	};
	auto spanKey = [](int column, int length) {
		return (static_cast<quint64>(static_cast<quint32>(column)) << 32)
			| static_cast<quint32>(length);
	};
	for (const SearchMatch &match : scannedMatches) {
		expectedLine.insert(match.line, normalizeLine(match.lineText));
		// 磁盘首行的 UTF-8 BOM 会算进扫描列，编辑器加载时已剥掉；
		// 去掉这 3 字节后再与当前文档列位置比较。
		const bool bomShift = match.line == 0
			&& match.lineText.startsWith(QChar(0xFEFF)) && match.column >= 3;
		expectedSpans[match.line].insert(
			spanKey(bomShift ? match.column - 3 : match.column, match.length));
	}

	const QStringList currentLines = currentText.split(QLatin1Char('\n'));
	QVector<SearchEdit> filtered;
	for (const SearchEdit &edit : edits) {
		const auto lineIt = expectedLine.constFind(edit.line);
		if (lineIt == expectedLine.constEnd())
			continue;
		const QString currentLine = edit.line < currentLines.size()
			? normalizeLine(currentLines.at(edit.line)) : QString();
		if (currentLine != lineIt.value())
			continue; // 该行在扫描后被改动，整行命中都按未确认处理
		if (!expectedSpans.value(edit.line).contains(spanKey(edit.column, edit.length)))
			continue; // 同一行新增的命中不在扫描结果里
		filtered.append(edit);
	}
	return filtered;
}

bool SearchModel::matchesGlob(const QString &fileName, const QStringList &globs) {
	if (globs.isEmpty())
		return true;
	for (const QString &glob : globs) {
		// Qt 5.15 的 wildcardToRegularExpression 不锚定（Qt 6 默认锚定），
		// 手动加 \A(?:...)\z 保证两条基线都是整名匹配，`a.v.bak` 不命中 `*.v`。
		const QRegularExpression pattern(QStringLiteral("\\A(?:%1)\\z")
			.arg(QRegularExpression::wildcardToRegularExpression(glob)));
		if (pattern.isValid() && pattern.match(fileName).hasMatch())
			return true;
	}
	return false;
}

bool SearchModel::isInsideRoot(const QString &root, const QString &candidate) {
	// root 也做 canonical 解析：工作目录本身含符号链接分量时，
	// 非 canonical 前缀与 canonical 目标永远对不上，会导致整棵树被误判越界。
	const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
	const QString cleanRoot = canonicalRoot.isEmpty() ? QDir::cleanPath(root) : canonicalRoot;
	const QString resolved = QFileInfo(candidate).canonicalFilePath();
	const QString target = resolved.isEmpty() ? QDir::cleanPath(candidate) : resolved;
	if (cleanRoot.isEmpty() || target.isEmpty())
		return false;
	return target == cleanRoot || target.startsWith(cleanRoot + QLatin1Char('/'));
}

ScanReport SearchModel::scanFiles(const QStringList &files, const SearchOptions &options,
	const QHash<QString, QString> &openDocuments, const std::atomic_bool &cancelRequested) {
	ScanReport report;
	if (options.pattern.isEmpty()) {
		report.error = QStringLiteral("搜索内容为空");
		return report;
	}
	bool valid = false;
	QString patternError;
	makeRegex(options, &valid, &patternError);
	if (!valid) {
		report.error = patternError;
		return report;
	}

	QSet<QString> seen;
	for (const QString &path : files) {
		if (cancelRequested.load()) {
			report.cancelled = true;
			return report;
		}
		const QFileInfo info(path);
		if (!info.isFile()) {
			report.skipped.append(QStringLiteral("找不到文件: %1").arg(path));
			continue;
		}
		const QString canonical = info.canonicalFilePath().isEmpty()
			? info.absoluteFilePath() : info.canonicalFilePath();
		if (seen.contains(canonical))
			continue;
		seen.insert(canonical);

		QString content;
		bool fromMemory = false;
		if (openDocuments.contains(canonical)) {
			content = openDocuments.value(canonical);
			fromMemory = true;
		} else {
			QFile file(canonical);
			if (!file.open(QIODevice::ReadOnly)) {
				report.skipped.append(QStringLiteral("无法读取: %1").arg(canonical));
				continue;
			}
			const QByteArray raw = file.readAll();
			bool validUtf8 = false;
			content = compat::utf8Decode(raw, &validUtf8);
			if (!validUtf8) {
				report.skipped.append(QStringLiteral("非 UTF-8 文本，已跳过: %1").arg(canonical));
				continue;
			}
		}
		report.filesScanned += 1;
		report.bytesScanned += content.toUtf8().size();

		SearchOptions budgeted = options;
		budgeted.maxMatches = options.maxMatches - report.matches.size();
		QVector<SearchMatch> hits = findInText(canonical, content, budgeted, -1, -1,
			&cancelRequested);
		if (cancelRequested.load()) {
			report.cancelled = true;
			return report;
		}
		for (SearchMatch &hit : hits) {
			hit.fromMemory = fromMemory;
			report.matches.append(hit);
		}
		if (report.matches.size() >= options.maxMatches) {
			report.truncated = true;
			return report;
		}
	}
	return report;
}

ScanReport SearchModel::scanDirectory(const QString &root, const SearchOptions &options,
	const QHash<QString, QString> &openDocuments, const std::atomic_bool &cancelRequested) {
	ScanReport report;

	if (options.pattern.isEmpty()) {
		report.error = QStringLiteral("搜索内容为空");
		return report;
	}
	bool valid = false;
	QString patternError;
	makeRegex(options, &valid, &patternError);
	if (!valid) {
		report.error = patternError;
		return report;
	}

	const QString cleanRoot = QDir::cleanPath(root);
	QSet<QString> visitedDirs;
	QVector<QString> pending { cleanRoot };

	while (!pending.isEmpty()) {
		if (cancelRequested.load()) {
			report.cancelled = true;
			return report;
		}

		const QString dirPath = pending.takeLast();
		QDir dir(dirPath);
		if (!dir.exists())
			continue;

		const QString canonicalDir = QFileInfo(dirPath).canonicalFilePath();
		if (!canonicalDir.isEmpty() && visitedDirs.contains(canonicalDir))
			continue; // 循环链接
		// canonical 为空（扫描期间目录被并发删除/不可解析）时退回原始路径去重，
		// 不能把空串放进集合——否则所有解析失败的目录都会命中同一条记录被误跳过。
		visitedDirs.insert(canonicalDir.isEmpty() ? dirPath : canonicalDir);

		QDir::Filters filters = QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot;
		if (options.includeHidden)
			filters |= QDir::Hidden;
		const QFileInfoList entries = dir.entryInfoList(filters, QDir::NoSort);

		for (const QFileInfo &entry : entries) {
			if (cancelRequested.load()) {
				report.cancelled = true;
				return report;
			}

			if (entry.isDir()) {
				const QString name = entry.fileName();
				if (options.excludeDirs.contains(name))
					continue;
				if (!options.includeHidden && name.startsWith(QLatin1Char('.')))
					continue;
				if (!options.recursive)
					continue;
				if (!isInsideRoot(cleanRoot, entry.filePath())) {
					report.skipped.append(QStringLiteral("目录指向工作目录之外，已跳过: %1").arg(entry.filePath()));
					continue;
				}
				pending.append(entry.filePath());
				continue;
			}

			if (!matchesGlob(entry.fileName(), options.includeGlobs))
				continue;

			const QString canonicalFile = QFileInfo(entry).canonicalFilePath();
			if (canonicalFile.isEmpty() || !isInsideRoot(cleanRoot, canonicalFile)) {
				report.skipped.append(QStringLiteral("文件指向工作目录之外，已跳过: %1").arg(entry.filePath()));
				continue;
			}

			QString content;
			bool fromMemory = false;
			if (openDocuments.contains(canonicalFile)) {
				content = openDocuments.value(canonicalFile); // 已打开文档以内存内容为准
				fromMemory = true;
			} else {
				QFile file(entry.filePath());
				if (!file.open(QIODevice::ReadOnly)) {
					report.skipped.append(QStringLiteral("无法读取: %1").arg(entry.filePath()));
					continue;
				}
				const QByteArray raw = file.readAll();
				report.filesScanned += 1;
				report.bytesScanned += raw.size();

				bool validUtf8 = false;
				content = compat::utf8Decode(raw, &validUtf8);
				if (!validUtf8) {
					report.skipped.append(QStringLiteral("非 UTF-8 文本，已跳过: %1").arg(entry.filePath()));
					continue;
				}
			}

			SearchOptions budgeted = options;
			budgeted.maxMatches = options.maxMatches - report.matches.size();
			QVector<SearchMatch> hits = findInText(canonicalFile, content, budgeted, -1, -1,
				&cancelRequested);
			if (cancelRequested.load()) {
				report.cancelled = true;
				return report;
			}
			for (SearchMatch &hit : hits) {
				hit.fromMemory = fromMemory;
				report.matches.append(hit);
			}

			if (report.matches.size() >= options.maxMatches) {
				report.truncated = true;
				return report;
			}
		}
	}

	return report;
}

} // namespace svedit
