#include "dump/DumpStructure.h"

#include <QRegularExpression>

#include <algorithm>

namespace svedit::dump {
namespace {

const QRegularExpression &structLinePattern() {
	static const QRegularExpression pattern(QStringLiteral(
		"^(\\s*)(//)(\\s*)(Struct)(\\s*:\\s*)(\\S+)\\s*$"));
	return pattern;
}

const QRegularExpression &fieldLinePattern() {
	static const QRegularExpression pattern(QStringLiteral(
		"^(\\s*)(//)(\\s*)(Union\\s+)?([Ff]ield)(\\s+)(\\d+)(\\s*:\\s*)(.*\\S)\\s*$"));
	return pattern;
}

const QRegularExpression &leafRestPattern() {
	static const QRegularExpression pattern(QStringLiteral(
		"^(.*?)\\s*:\\s*(H+)\\s*\\((\\d+)-bits?\\)\\s*$"));
	return pattern;
}

const QRegularExpression &containerRestPattern() {
	static const QRegularExpression pattern(QStringLiteral("^(.*?)\\s*:\\s*$"));
	return pattern;
}

const QRegularExpression &nameTypePattern() {
	static const QRegularExpression pattern(QStringLiteral("^(.*?)(?:\\s+\\(([^()]*)\\))?$"));
	return pattern;
}

struct Node {
	QString name;
	QString typeHint;
	int bits = 0;
	int hexDigits = 0;
	bool container = false;
	int indent = 0;
	int line = -1;
	int parent = -1;
	QString text; ///< 去掉 // 前缀后的原文
	QVector<int> children;
};

/// 递归收集某容器下的叶子；chain 为该容器之前的显示名链。
void collectLeaves(const QVector<Node> &nodes, int index, const QStringList &chain,
	QVector<Leaf> *leaves, QVector<HeaderEntry> *entries) {
	const Node &node = nodes.at(index);
	QStringList selfChain = chain;
	selfChain << node.name;
	HeaderEntry entry;
	entry.line = node.line;
	entry.container = node.container;
	entry.name = node.name;
	entry.typeHint = node.typeHint;
	entry.path = selfChain.join(QStringLiteral(" › "));
	entry.bits = node.bits;
	entry.text = node.text;
	if (entries)
		entries->append(entry);
	for (int childIndex : node.children) {
		const Node &child = nodes.at(childIndex);
		if (child.container) {
			collectLeaves(nodes, childIndex, selfChain, leaves, entries);
		} else if (leaves) {
			Leaf leaf;
			leaf.name = child.name;
			leaf.path = selfChain.join(QStringLiteral(" › "))
				+ QStringLiteral(" › ") + child.name;
			leaf.bits = child.bits;
			leaf.hexDigits = child.hexDigits;
			leaf.headerLine = child.line;
			leaves->append(leaf);
		}
	}
}

int commandLeafIndex(const Layout &layout) {
	static const QRegularExpression pattern(QStringLiteral("^cmd(_?type)?$"),
		QRegularExpression::CaseInsensitiveOption);
	for (int i = 0; i < layout.leaves.size(); ++i) {
		if (pattern.match(layout.leaves.at(i).name).hasMatch())
			return i;
	}
	return -1;
}

void finishLayout(Layout *layout) {
	int bit = 0;
	for (Leaf &leaf : layout->leaves) {
		leaf.bitStart = bit;
		bit += leaf.bits;
	}
	layout->cmdLeaf = commandLeafIndex(*layout);
}

/// 注解里的 "Key: Value" 分段：返回键/值在行内的区间（行内偏移）。
struct AnnotationPair {
	int keyStart = -1;
	int keyLength = 0;
	int valueStart = -1;
	int valueLength = 0;
};

QVector<AnnotationPair> annotationPairs(const QString &line, const Row &row) {
	QVector<AnnotationPair> pairs;
	if (!row.hasAddr || row.annotationStart < 0)
		return pairs;
	int pos = row.annotationStart;
	const int end = line.size();
	while (pos < end) {
		int comma = line.indexOf(QLatin1Char(','), pos);
		int semi = line.indexOf(QLatin1Char(';'), pos);
		int stop = end;
		if (comma >= 0 && comma < stop)
			stop = comma;
		if (semi >= 0 && semi < stop)
			stop = semi;
		const QString segment = line.mid(pos, stop - pos);
		const int colon = segment.indexOf(QLatin1Char(':'));
		if (colon >= 0) {
			const QString rawKey = segment.left(colon);
			const QString keyText = rawKey.trimmed();
			AnnotationPair pair;
			pair.keyStart = pos + rawKey.indexOf(keyText);
			pair.keyLength = keyText.size();
			// 值的区间：跳过冒号后的空白。
			int valueStart = pos + colon + 1;
			while (valueStart < stop && line.at(valueStart).isSpace())
				++valueStart;
			int valueEnd = stop;
			while (valueEnd > valueStart && line.at(valueEnd - 1).isSpace())
				--valueEnd;
			pair.valueStart = valueStart;
			pair.valueLength = std::max(0, valueEnd - valueStart);
			pairs.append(pair);
		}
		if (stop >= end)
			break;
		pos = stop + 1;
	}
	return pairs;
}

} // namespace

bool looksLikeDump(const QString &text) {
	QString first = text;
	if (!first.isEmpty() && first.at(0) == QChar(0xFEFF))
		first.remove(0, 1);
	const int newline = first.indexOf(QLatin1Char('\n'));
	if (newline >= 0)
		first.truncate(newline);
	static const QRegularExpression pattern(QStringLiteral("^\\s*//\\s*Struct\\s*:"));
	return pattern.match(first).hasMatch();
}

Structure parseStructure(const QString &text) {
	Structure structure;
	const QStringList lines = text.split(QLatin1Char('\n'));
	if (lines.isEmpty())
		return structure;

	// 首行：// Struct : 名字
	QString firstLine = lines.first();
	if (!firstLine.isEmpty() && firstLine.at(0) == QChar(0xFEFF))
		firstLine.remove(0, 1);
	const QRegularExpressionMatch structMatch = structLinePattern().match(firstLine);
	if (!structMatch.hasMatch())
		return structure;
	structure.name = structMatch.captured(6);

	QVector<Node> nodes;
	QVector<int> stack; // 未闭合容器在 nodes 中的下标
	int lineIndex = 1;
	for (; lineIndex < lines.size(); ++lineIndex) {
		const QString &line = lines.at(lineIndex);
		const QString trimmed = line.trimmed();
		if (!trimmed.startsWith(QLatin1String("//")))
			break;
		structure.headerEndLine = lineIndex;
		const QRegularExpressionMatch match = fieldLinePattern().match(line);
		if (!match.hasMatch())
			continue; // 普通注释行只算头部范围，不建节点
		const QString rest = match.captured(9);
		Node node;
		node.line = lineIndex;
		node.indent = match.captured(3).size();
		node.text = trimmed.mid(2).trimmed();
		const QRegularExpressionMatch leafMatch = leafRestPattern().match(rest);
		if (leafMatch.hasMatch()) {
			QString namePart = leafMatch.captured(1).trimmed();
			const QRegularExpressionMatch nameType = nameTypePattern().match(namePart);
			node.name = nameType.captured(1).trimmed();
			node.typeHint = nameType.captured(2).trimmed();
			node.bits = leafMatch.captured(3).toInt();
			node.hexDigits = leafMatch.capturedLength(2);
			node.container = false;
		} else {
			const QRegularExpressionMatch containerMatch = containerRestPattern().match(rest);
			if (!containerMatch.hasMatch())
				continue;
			QString namePart = containerMatch.captured(1).trimmed();
			const QRegularExpressionMatch nameType = nameTypePattern().match(namePart);
			node.name = nameType.captured(1).trimmed();
			node.typeHint = nameType.captured(2).trimmed();
			node.container = true;
		}
		if (node.name.isEmpty())
			continue;
		while (!stack.isEmpty() && nodes.at(stack.last()).indent >= node.indent)
			stack.removeLast();
		node.parent = stack.isEmpty() ? -1 : stack.last();
		const int index = nodes.size();
		nodes.append(node);
		if (!stack.isEmpty())
			nodes[stack.last()].children.append(index);
		if (node.container)
			stack.append(index);
	}

	// 顶层 union：找第一个 typeHint 为 union 的容器。
	int unionIndex = -1;
	QVector<int> topLevel;
	for (int i = 0; i < nodes.size(); ++i) {
		bool hasParent = false;
		for (int p = 0; p < nodes.size() && !hasParent; ++p)
			hasParent = nodes.at(p).children.contains(i);
		if (!hasParent)
			topLevel.append(i);
		if (unionIndex < 0 && nodes.at(i).container
			&& nodes.at(i).typeHint.compare(QLatin1String("union"),
				Qt::CaseInsensitive) == 0)
			unionIndex = i;
	}

	auto collectFrom = [&](int nodeIndex, QVector<Leaf> *leaves) {
		collectLeaves(nodes, nodeIndex, QStringList(), leaves, nullptr);
	};

	if (unionIndex >= 0 && !nodes.at(unionIndex).children.isEmpty()) {
		structure.hasUnion = true;
		structure.unionField = nodes.at(unionIndex).name;
		// 数据行 = 外层字段 + 分支叶子：外层字段按文档顺序分成前缀与后缀，
		// 拼到每个分支布局前后（PACK 行首的 Cmdtype 就来自这里）。
		QVector<Leaf> prefixLeaves;
		QVector<Leaf> suffixLeaves;
		bool afterUnion = false;
		for (int index : topLevel) {
			if (index == unionIndex) {
				afterUnion = true;
				continue;
			}
			const Node &node = nodes.at(index);
			QVector<Leaf> collected;
			if (node.container) {
				collectFrom(index, &collected);
			} else {
				Leaf leaf;
				leaf.name = node.name;
				leaf.path = node.name;
				leaf.bits = node.bits;
				leaf.hexDigits = node.hexDigits;
				leaf.headerLine = node.line;
				collected.append(leaf);
			}
			if (afterUnion)
				suffixLeaves += collected;
			else
				prefixLeaves += collected;
		}
		for (int childIndex : nodes.at(unionIndex).children) {
			const Node &child = nodes.at(childIndex);
			if (!child.container)
				continue;
			Layout layout;
			layout.branch = child.name;
			layout.branchType = child.typeHint;
			layout.leaves = prefixLeaves;
			collectFrom(childIndex, &layout.leaves);
			layout.leaves += suffixLeaves;
			finishLayout(&layout);
			structure.layouts.append(layout);
		}
	}
	if (structure.layouts.isEmpty()) {
		Layout layout;
		for (int index : topLevel) {
			if (nodes.at(index).container)
				collectFrom(index, &layout.leaves);
			else {
				Leaf leaf;
				leaf.name = nodes.at(index).name;
				leaf.path = leaf.name;
				leaf.bits = nodes.at(index).bits;
				leaf.hexDigits = nodes.at(index).hexDigits;
				leaf.headerLine = nodes.at(index).line;
				layout.leaves.append(leaf);
			}
		}
		finishLayout(&layout);
		structure.layouts.append(layout);
	}

	// 头部声明清单（供悬停）：路径按父链重建，保留行号/位宽/容器标记。
	for (int i = 0; i < nodes.size(); ++i) {
		const Node &node = nodes.at(i);
		HeaderEntry entry;
		entry.line = node.line;
		entry.container = node.container;
		entry.name = node.name;
		entry.typeHint = node.typeHint;
		entry.bits = node.bits;
		entry.text = node.text;
		QStringList chain;
		for (int parent = i; parent >= 0; parent = nodes.at(parent).parent)
			chain.prepend(nodes.at(parent).name);
		entry.path = chain.join(QStringLiteral(" › "));
		structure.headerEntries.append(entry);
	}
	return structure;
}

Row parseRow(const QString &line) {
	Row row;
	int index = 0;
	const int size = line.size();
	while (index < size) {
		while (index < size && line.at(index).isSpace())
			++index;
		if (index >= size)
			break;
		const int start = index;
		while (index < size && !line.at(index).isSpace())
			++index;
		RowToken token;
		token.text = line.mid(start, index - start);
		token.start = start;
		token.length = index - start;
		if (!row.hasAddr && token.text.startsWith(QLatin1Char('@'))) {
			row.hasAddr = true;
			row.addr = token;
			int annotation = index;
			while (annotation < size && line.at(annotation).isSpace())
				++annotation;
			if (annotation < size) {
				row.annotation = line.mid(annotation).trimmed();
				row.annotationStart = annotation;
			}
		} else if (!row.hasAddr) {
			row.values.append(token);
		}
	}
	row.valid = !row.values.isEmpty() || row.hasAddr;
	return row;
}

Row parseRowAt(const QString &text, int line) {
	if (line < 0)
		return Row();
	int lineStart = 0;
	for (int i = 0; i < line; ++i) {
		const int newline = text.indexOf(QLatin1Char('\n'), lineStart);
		if (newline < 0)
			return Row();
		lineStart = newline + 1;
	}
	int lineEnd = text.indexOf(QLatin1Char('\n'), lineStart);
	if (lineEnd < 0)
		lineEnd = text.size();
	Row row = parseRow(text.mid(lineStart, lineEnd - lineStart));
	row.line = line;
	return row;
}

namespace {

QVector<int> candidateLayouts(const Structure &structure, const Row &row) {
	QVector<int> byCount;
	QVector<int> byWidth;
	for (int i = 0; i < structure.layouts.size(); ++i) {
		const Layout &layout = structure.layouts.at(i);
		if (layout.leaves.size() != row.values.size())
			continue;
		byCount.append(i);
		bool fits = true;
		for (int k = 0; k < layout.leaves.size() && fits; ++k) {
			const int expected = layout.leaves.at(k).hexDigits;
			if (expected > 0 && row.values.at(k).length != expected)
				fits = false;
		}
		if (fits)
			byWidth.append(i);
	}
	// 宽度全部对不上（可能的零填充差异）时退回按叶子数匹配。
	return byWidth.isEmpty() ? byCount : byWidth;
}

} // namespace

Resolution resolveLayout(const Structure &structure, const Row &row,
	const QMap<QString, QString> &cmdToBranch) {
	Resolution resolution;
	if (!structure.valid() || !row.valid)
		return resolution;
	QVector<int> candidates = candidateLayouts(structure, row);
	if (candidates.size() == 1) {
		resolution.layoutIndex = candidates.first();
		resolution.matched = true;
		return resolution;
	}
	if (candidates.isEmpty())
		return resolution;
	const Layout &first = structure.layouts.at(candidates.first());
	if (first.cmdLeaf >= 0 && first.cmdLeaf < row.values.size()) {
		resolution.cmdName = first.leaves.at(first.cmdLeaf).name;
		resolution.cmdValue = row.values.at(first.cmdLeaf).text;
		const QString mapped = cmdToBranch.value(resolution.cmdValue);
		if (!mapped.isEmpty()) {
			for (int candidate : candidates) {
				if (structure.layouts.at(candidate).branch == mapped) {
					resolution.layoutIndex = candidate;
					resolution.matched = true;
					return resolution;
				}
			}
		}
	}
	resolution.ambiguous = true;
	for (int candidate : candidates)
		resolution.candidates.append(structure.layouts.at(candidate).branch);
	return resolution;
}

QMap<QString, QString> learnCmdBranches(const Structure &structure, const QString &text) {
	QMap<QString, QString> learned;
	if (!structure.valid() || !structure.hasUnion)
		return learned;
	const QStringList lines = text.split(QLatin1Char('\n'));
	for (int line = structure.headerEndLine + 1; line < lines.size(); ++line) {
		const Row row = parseRow(lines.at(line));
		if (!row.valid)
			continue;
		const QVector<int> candidates = candidateLayouts(structure, row);
		if (candidates.size() != 1)
			continue;
		const Layout &layout = structure.layouts.at(candidates.first());
		if (layout.cmdLeaf < 0 || layout.cmdLeaf >= row.values.size() || layout.branch.isEmpty())
			continue;
		const QString value = row.values.at(layout.cmdLeaf).text;
		if (!learned.contains(value))
			learned.insert(value, layout.branch);
	}
	return learned;
}

Description describe(const QString &text, const Structure &structure, int charPosition,
	const QMap<QString, QString> &cmdToBranch) {
	Description description;
	if (!structure.valid() || charPosition < 0 || charPosition > text.size())
		return description;
	int line = 0;
	int lineStart = 0;
	for (int i = 0; i < text.size() && i < charPosition; ++i) {
		if (text.at(i) == QLatin1Char('\n')) {
			++line;
			lineStart = i + 1;
		}
	}
	description.line = line;
	description.structName = structure.name;
	const QStringList lines = text.split(QLatin1Char('\n'));
	if (line >= lines.size())
		return description;
	const QString &lineText = lines.at(line);

	if (line <= structure.headerEndLine && lineText.trimmed().startsWith(QLatin1String("//"))) {
		for (const HeaderEntry &entry : structure.headerEntries) {
			if (entry.line != line)
				continue;
			description.valid = true;
			description.kind = Description::HeaderField;
			description.path = entry.path;
			description.bits = entry.bits;
			description.container = entry.container;
			description.declText = entry.text;
			return description;
		}
		return description;
	}

	const Row row = parseRow(lineText);
	if (!row.valid)
		return description;
	const int offset = charPosition - lineStart;
	if (row.hasAddr && offset >= row.addr.start && offset < row.addr.start + row.addr.length) {
		description.valid = true;
		description.kind = Description::DataAddr;
		description.addr = row.addr.text;
		description.annotation = row.annotation;
		return description;
	}
	if (row.hasAddr && row.annotationStart >= 0 && offset >= row.annotationStart) {
		description.valid = true;
		description.kind = Description::DataAnnotation;
		description.addr = row.addr.text;
		description.annotation = row.annotation;
		const QVector<AnnotationPair> pairs = annotationPairs(lineText, row);
		for (const AnnotationPair &pair : pairs) {
			if (offset >= pair.keyStart && offset < pair.keyStart + pair.keyLength) {
				description.path = lineText.mid(pair.keyStart, pair.keyLength);
				description.rawValue = lineText.mid(pair.valueStart, pair.valueLength);
				return description;
			}
			if (offset >= pair.valueStart && offset < pair.valueStart + pair.valueLength) {
				description.path = lineText.mid(pair.keyStart, pair.keyLength);
				description.rawValue = lineText.mid(pair.valueStart, pair.valueLength);
				return description;
			}
		}
		return description;
	}
	for (int k = 0; k < row.values.size(); ++k) {
		const RowToken &token = row.values.at(k);
		if (offset < token.start || offset >= token.start + token.length)
			continue;
		description.valid = true;
		description.kind = Description::DataValue;
		description.column = k + 1;
		description.rawValue = token.text;
		description.addr = row.addr.text;
		description.annotation = row.annotation;
		const Resolution resolution = resolveLayout(structure, row, cmdToBranch);
		if (resolution.matched) {
			const Layout &layout = structure.layouts.at(resolution.layoutIndex);
			if (k < layout.leaves.size()) {
				const Leaf &leaf = layout.leaves.at(k);
				description.branch = layout.branch;
				description.path = leaf.path;
				description.bits = leaf.bits;
				description.bitStart = leaf.bitStart;
				description.bitEnd = leaf.bits > 0 ? leaf.bitStart + leaf.bits - 1 : -1;
			}
		} else if (resolution.ambiguous) {
			description.ambiguous = true;
			description.candidateBranches = resolution.candidates;
			description.cmdName = resolution.cmdName;
			description.cmdValue = resolution.cmdValue;
		}
		return description;
	}
	return description;
}

QVector<Span> highlight(const QString &text, const Structure &structure) {
	QVector<Span> spans;
	const QStringList lines = text.split(QLatin1Char('\n'));
	int lineStart = 0;
	for (int line = 0; line < lines.size(); ++line) {
		const QString &lineText = lines.at(line);
		if (line <= structure.headerEndLine
			&& lineText.trimmed().startsWith(QLatin1String("//"))) {
			const QRegularExpressionMatch structMatch = structLinePattern().match(lineText);
			if (structMatch.hasMatch()) {
				const int keyword = structMatch.capturedStart(4);
				spans.append({lineStart + static_cast<int>(keyword),
					static_cast<int>(structMatch.capturedLength(4)), StyleFieldKeyword});
				const int name = structMatch.capturedStart(6);
				spans.append({lineStart + static_cast<int>(name),
					static_cast<int>(structMatch.capturedLength(6)), StyleStructName});
			} else {
				const QRegularExpressionMatch fieldMatch = fieldLinePattern().match(lineText);
				if (fieldMatch.hasMatch()) {
					const int keywordStart = fieldMatch.capturedStart(4) >= 0
						? fieldMatch.capturedStart(4) : fieldMatch.capturedStart(5);
					const int keywordLength = fieldMatch.capturedStart(4) >= 0
						? fieldMatch.capturedStart(5) + fieldMatch.capturedLength(5) - keywordStart
						: fieldMatch.capturedLength(5);
					spans.append({lineStart + keywordStart, static_cast<int>(keywordLength),
						StyleFieldKeyword});
					spans.append({lineStart + static_cast<int>(fieldMatch.capturedStart(7)),
						static_cast<int>(fieldMatch.capturedLength(7)), StyleFieldIndex});
					const QString rest = fieldMatch.captured(9);
					const int restStart = fieldMatch.capturedStart(9);
					const QRegularExpressionMatch leafMatch = leafRestPattern().match(rest);
					if (leafMatch.hasMatch()) {
						spans.append({lineStart + restStart
								+ static_cast<int>(leafMatch.capturedStart(1)),
							static_cast<int>(leafMatch.capturedLength(1)), StyleFieldName});
						spans.append({lineStart + restStart
								+ static_cast<int>(leafMatch.capturedStart(2)),
							static_cast<int>(leafMatch.capturedLength(2)), StyleBitToken});
						// (N-bits) 连同括号一起着色。
						const int digitsEnd = restStart
							+ static_cast<int>(leafMatch.capturedEnd(3));
						const int bitsOpen = digitsEnd - leafMatch.capturedLength(3) - 1;
						const int bitsClose = restStart
							+ static_cast<int>(rest.indexOf(QLatin1Char(')'), static_cast<int>(leafMatch.capturedEnd(3)))) + 1;
						spans.append({lineStart + std::max(0, bitsOpen),
							bitsClose - std::max(0, bitsOpen), StyleBitWidth});
					} else {
						const QRegularExpressionMatch containerMatch
							= containerRestPattern().match(rest);
						if (containerMatch.hasMatch()) {
							const QString namePart = containerMatch.captured(1);
							const QRegularExpressionMatch nameType
								= nameTypePattern().match(namePart);
							const int nameStart = restStart
								+ static_cast<int>(nameType.capturedStart(1));
							spans.append({lineStart + nameStart,
								static_cast<int>(nameType.capturedLength(1)), StyleFieldName});
							if (nameType.capturedStart(2) >= 0) {
								const int typeStart = restStart
									+ static_cast<int>(nameType.capturedStart(2));
								spans.append({lineStart + std::max(0, typeStart - 1),
									static_cast<int>(nameType.capturedLength(2)) + 2,
									StyleTypeHint});
							}
						}
					}
				} else {
					int first = 0;
					while (first < lineText.size() && lineText.at(first).isSpace())
						++first;
					if (first < lineText.size())
						spans.append({lineStart + first,
							static_cast<int>(lineText.size()) - first, StyleComment});
				}
			}
		} else if (!lineText.trimmed().isEmpty()) {
			const Row row = parseRow(lineText);
			if (row.valid) {
				for (int k = 0; k < row.values.size(); ++k) {
					const RowToken &token = row.values.at(k);
					bool unknown = !token.text.isEmpty();
					for (const QChar ch : token.text) {
						if (ch != QLatin1Char('x') && ch != QLatin1Char('X')) {
							unknown = false;
							break;
						}
					}
					const int style = unknown
						? (k % 2 == 0 ? StyleUnknownEven : StyleUnknownOdd)
						: (k % 2 == 0 ? StyleTokenEven : StyleTokenOdd);
					spans.append({lineStart + token.start, token.length, style});
				}
				if (row.hasAddr) {
					spans.append({lineStart + row.addr.start, row.addr.length, StyleAddr});
				}
				for (const AnnotationPair &pair : annotationPairs(lineText, row)) {
					if (pair.keyLength > 0)
						spans.append({lineStart + pair.keyStart, pair.keyLength,
							StyleAnnoKey});
					if (pair.valueLength > 0)
						spans.append({lineStart + pair.valueStart, pair.valueLength,
							StyleAnnoValue});
				}
			} else if (lineText.trimmed().startsWith(QLatin1String("//"))) {
				int first = 0;
				while (first < lineText.size() && lineText.at(first).isSpace())
					++first;
				spans.append({lineStart + first,
					static_cast<int>(lineText.size()) - first, StyleComment});
			}
		}
		lineStart += lineText.size() + 1;
	}
	return spans;
}

} // namespace svedit::dump
