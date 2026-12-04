#include "python/PythonOutline.h"

namespace svedit::python {

namespace {

bool isIdentifierChar(const QChar &ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_');
}

/// 跳过从 i 开始的单行字符串（i 指向引号，返回引号之后的位置）。
void skipStringLiteral(const QString &line, int &i, const QChar &quote) {
	const int size = line.size();
	++i;
	while (i < size) {
		const QChar ch = line.at(i);
		if (ch == QLatin1Char('\\')) {
			i += 2;
			continue;
		}
		if (ch == quote) {
			++i;
			return;
		}
		++i;
	}
}

/// 扫描一行并更新三引号状态；单行字符串与 # 注释里的引号不影响状态。
void scanLine(const QString &line, QChar &tripleQuote) {
	const int size = line.size();
	int i = 0;
	while (i < size) {
		const QChar ch = line.at(i);
		if (!tripleQuote.isNull()) {
			if (ch == QLatin1Char('\\')) {
				i += 2;
				continue;
			}
			if (ch == tripleQuote && i + 2 < size && line.at(i + 1) == tripleQuote
				&& line.at(i + 2) == tripleQuote) {
				tripleQuote = QChar();
				i += 3;
				continue;
			}
			++i;
			continue;
		}
		if (ch == QLatin1Char('#'))
			return;
		if (ch == QLatin1Char('\'') || ch == QLatin1Char('"')) {
			if (i + 2 < size && line.at(i + 1) == ch && line.at(i + 2) == ch) {
				tripleQuote = ch;
				i += 3;
				continue;
			}
			skipStringLiteral(line, i, ch);
			continue;
		}
		++i;
	}
}

/// 行首缩进列数；tab 按 8 列跳（与 Python 记号化的缩进口径一致）。
int indentationColumns(const QString &line, int &firstNonSpace) {
	const int size = line.size();
	int column = 0;
	int i = 0;
	while (i < size) {
		const QChar ch = line.at(i);
		if (ch == QLatin1Char(' ')) {
			++column;
		} else if (ch == QLatin1Char('\t')) {
			column = (column / 8 + 1) * 8;
		} else {
			break;
		}
		++i;
	}
	firstNonSpace = i;
	return column;
}

struct Header {
	bool valid = false;
	bool isAsync = false;
	QString kind;      ///< "def" 或 "class"
	QString name;
	QString signature; ///< def 的括号参数表，含最外层括号；跨行时为 "(…)"
};

/// 从 start 起识别 `[async] def name(...)` / `class name`；不是结构行时 valid=false。
Header parseHeader(const QString &line, int start) {
	Header header;
	const int size = line.size();
	int pos = start;
	auto skipSpaces = [&] {
		while (pos < size && (line.at(pos) == QLatin1Char(' ') || line.at(pos) == QLatin1Char('\t')))
			++pos;
	};
	auto matchWord = [&](const char *word) {
		const int length = static_cast<int>(QLatin1String(word).size());
		if (pos + length > size || line.mid(pos, length) != QLatin1String(word))
			return false;
		// Python 要求关键字与名字之间有空白；`classy`、`defx` 这类前缀不是结构行。
		const int after = pos + length;
		if (after >= size
			|| (line.at(after) != QLatin1Char(' ') && line.at(after) != QLatin1Char('\t')))
			return false;
		pos = after;
		return true;
	};

	if (matchWord("async")) {
		header.isAsync = true;
		skipSpaces();
	}
	if (matchWord("def")) {
		header.kind = QStringLiteral("def");
	} else if (matchWord("class")) {
		header.kind = QStringLiteral("class");
	} else {
		return header;
	}
	skipSpaces();
	const int nameStart = pos;
	while (pos < size && isIdentifierChar(line.at(pos)))
		++pos;
	if (pos == nameStart)
		return header;
	header.name = line.mid(nameStart, pos - nameStart);
	header.valid = true;

	if (header.kind != QLatin1String("def"))
		return header;
	skipSpaces();
	if (pos >= size || line.at(pos) != QLatin1Char('('))
		return header;
	const int open = pos;
	int depth = 0;
	bool closed = false;
	while (pos < size) {
		const QChar ch = line.at(pos);
		if (ch == QLatin1Char('#'))
			break;
		if (ch == QLatin1Char('\'') || ch == QLatin1Char('"')) {
			skipStringLiteral(line, pos, ch);
			continue;
		}
		if (ch == QLatin1Char('(')) {
			++depth;
		} else if (ch == QLatin1Char(')')) {
			--depth;
			++pos;
			if (depth == 0) {
				closed = true;
				break;
			}
			continue;
		}
		++pos;
	}
	if (!closed) {
		// 签名跨到下一行：只给省略占位，完整首行在工具提示里。
		header.signature = QStringLiteral("(…)");
		return header;
	}
	header.signature = line.mid(open, pos - open).simplified();
	return header;
}

struct Record {
	int indent = 0;
	outline::Entry entry;
};

} // namespace

OutlineDocument parseOutline(const QString &text) {
	OutlineDocument document;
	const QStringList lines = text.split(QLatin1Char('\n'));
	QVector<Record> records;
	QChar tripleQuote;
	for (int lineIndex = 0; lineIndex < lines.size(); ++lineIndex) {
		const QString &line = lines.at(lineIndex);
		if (tripleQuote.isNull()) {
			int firstNonSpace = 0;
			const int indent = indentationColumns(line, firstNonSpace);
			const Header header = parseHeader(line, firstNonSpace);
			if (header.valid) {
				outline::Entry entry;
				entry.kind = header.kind;
				entry.name = header.name;
				entry.line = lineIndex;
				entry.tooltip = line.trimmed();
				if (header.kind == QLatin1String("class")) {
					entry.text = QStringLiteral("class ") + header.name;
				} else {
					entry.text = (header.isAsync ? QStringLiteral("async def ")
						: QStringLiteral("def ")) + header.name + header.signature;
				}
				records.append({indent, entry});
			}
		}
		scanLine(line, tripleQuote);
	}
	if (!tripleQuote.isNull()) {
		document.notes << QStringLiteral(
			"文件结束时三引号字符串未闭合；它后面看起来像 def/class 的行未纳入大纲");
	}

	// 按缩进把记录挂成树：只比较 def/class 之间的缩进，普通语句不占层级。
	QVector<int> path;       // 当前父链：每层在兄弟中的下标
	QVector<int> pathIndent; // 与 path 对应的缩进列
	for (const Record &record : records) {
		while (!pathIndent.isEmpty() && pathIndent.last() >= record.indent) {
			pathIndent.removeLast();
			path.removeLast();
		}
		if (path.isEmpty()) {
			document.entries.append(record.entry);
			path.append(document.entries.size() - 1);
		} else {
			outline::Entry *parent = &document.entries[path.first()];
			for (int level = 1; level < path.size(); ++level)
				parent = &parent->children[path.at(level)];
			parent->children.append(record.entry);
			path.append(parent->children.size() - 1);
		}
		pathIndent.append(record.indent);
	}
	return document;
}

} // namespace svedit::python
