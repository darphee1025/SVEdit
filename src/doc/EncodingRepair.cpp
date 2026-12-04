#include "doc/EncodingRepair.h"

#include "compat/QtCompat.h"

#include <QStringList>

#include <algorithm>

namespace svedit {
namespace {

bool isContinuation(unsigned char byte) {
	return (byte & 0xC0u) == 0x80u;
}

int sequenceLength(unsigned char lead) {
	if (lead >= 0xC2 && lead <= 0xDF)
		return 2;
	if (lead >= 0xE0 && lead <= 0xEF)
		return 3;
	if (lead >= 0xF0 && lead <= 0xF4)
		return 4;
	return 0;
}

bool continuationFits(unsigned char lead, unsigned char first) {
	// 与严格校验一致：E0 后必须是 A0..BF，ED 后必须是 80..9F，F0 后 90..BF，F4 后 80..8F。
	if (lead == 0xE0)
		return first >= 0xA0 && first <= 0xBF;
	if (lead == 0xED)
		return first >= 0x80 && first <= 0x9F;
	if (lead == 0xF0)
		return first >= 0x90 && first <= 0xBF;
	if (lead == 0xF4)
		return first >= 0x80 && first <= 0x8F;
	return true;
}

QString hexBytes(const QByteArray &bytes) {
	QStringList parts;
	parts.reserve(bytes.size());
	for (char byte : bytes) {
		parts.append(QStringLiteral("0x%1").arg(
			QString::number(static_cast<unsigned char>(byte), 16)
				.rightJustified(2, QLatin1Char('0')).toUpper()));
	}
	return parts.join(QLatin1Char(' '));
}

QString contextFor(const QByteArray &data, int lineStart, int lineEnd, int offset, int length) {
	const QByteArray line = data.mid(lineStart, lineEnd - lineStart);
	const int rel = offset - lineStart;
	QString before = QString::fromUtf8(line.left(rel));
	QString after = QString::fromUtf8(line.mid(rel + length));
	const bool cutBefore = before.size() > 60;
	const bool cutAfter = after.size() > 60;
	if (cutBefore)
		before = before.right(60);
	if (cutAfter)
		after = after.left(60);
	return QStringLiteral("%1%2[%3]%4%5")
		.arg(cutBefore ? QStringLiteral("…") : QString(), before,
			hexBytes(data.mid(offset, length)), after,
			cutAfter ? QStringLiteral("…") : QString());
}

} // namespace

QVector<EncodingIssue> scanInvalidUtf8(const QByteArray &data, bool *truncated,
	int maxIssues) {
	if (truncated)
		*truncated = false;
	QVector<EncodingIssue> issues;
	const qsizetype size = data.size();
	int line = 1;
	int lineStart = 0;
	qsizetype i = 0;
	while (i < size) {
		const unsigned char lead = static_cast<unsigned char>(data.at(i));
		if (lead < 0x80) {
			const char c = static_cast<char>(lead);
			if (c == '\n') {
				++line;
				lineStart = static_cast<int>(i) + 1;
			} else if (c == '\r') {
				const bool crlf = i + 1 < size && data.at(i + 1) == '\n';
				if (!crlf) {
					++line;
					lineStart = static_cast<int>(i) + 1;
				}
			}
			++i;
			continue;
		}

		const int sequence = sequenceLength(lead);
		int consumed = 1;
		bool valid = sequence > 0;
		if (valid) {
			for (int k = 1; k < sequence; ++k) {
				if (i + k >= size)
					break;
				const unsigned char byte = static_cast<unsigned char>(data.at(i + k));
				if (!isContinuation(byte))
					break;
				if (k == 1 && !continuationFits(lead, byte))
					break;
				++consumed;
			}
			if (consumed != sequence)
				valid = false;
			else {
				unsigned int codePoint = 0;
				if (sequence == 2)
					codePoint = lead & 0x1Fu;
				else if (sequence == 3)
					codePoint = lead & 0x0Fu;
				else
					codePoint = lead & 0x07u;
				for (int k = 1; k < sequence; ++k)
					codePoint = (codePoint << 6)
						| (static_cast<unsigned char>(data.at(i + k)) & 0x3Fu);
				if ((sequence == 2 && codePoint < 0x80u)
					|| (sequence == 3 && (codePoint < 0x800u
						|| (codePoint >= 0xD800u && codePoint <= 0xDFFFu)))
					|| (sequence == 4 && (codePoint < 0x10000u || codePoint > 0x10FFFFu))) {
					valid = false;
				}
			}
		}

		if (valid) {
			i += sequence;
			continue;
		}

		if (issues.size() >= maxIssues) {
			if (truncated)
				*truncated = true;
			break;
		}

		// 最大子部分：非法起始字节本身，或起始字节 + 其后合法续字节。
		const int offset = static_cast<int>(i);
		int lineEnd = offset;
		while (lineEnd < size && data.at(lineEnd) != '\n' && data.at(lineEnd) != '\r')
			++lineEnd;
		EncodingIssue issue;
		issue.byteOffset = offset;
		issue.byteLength = consumed;
		issue.line = line;
		issue.column = offset - lineStart + 1;
		issue.bytes = data.mid(offset, consumed);
		issue.context = contextFor(data, lineStart, lineEnd, offset, consumed);
		issues.append(issue);
		i += consumed;
	}
	return issues;
}

EncodingRepairResult repairInvalidUtf8(const QByteArray &data,
	const QVector<EncodingRepairEdit> &edits) {
	EncodingRepairResult result;
	if (edits.isEmpty()) {
		result.error = QStringLiteral("没有需要修复的字节");
		return result;
	}

	const QVector<EncodingIssue> issues = scanInvalidUtf8(data);
	QVector<bool> used(issues.size(), false);
	QVector<EncodingRepairEdit> ordered = edits;
	std::sort(ordered.begin(), ordered.end(),
		[](const EncodingRepairEdit &a, const EncodingRepairEdit &b) {
			return a.byteOffset < b.byteOffset;
		});

	QByteArray out;
	out.reserve(data.size());
	int cursor = 0;
	for (const EncodingRepairEdit &edit : ordered) {
		if (edit.replacement.contains(QChar(0))) {
			result.error = QStringLiteral("替换文本不能包含 NUL");
			return result;
		}
		if (edit.byteLength <= 0 || edit.byteOffset < cursor
			|| edit.byteOffset + edit.byteLength > data.size()) {
			result.error = QStringLiteral("修复位置越界或相互重叠");
			return result;
		}
		bool matched = false;
		for (int i = 0; i < issues.size(); ++i) {
			if (used.at(i))
				continue;
			if (issues.at(i).byteOffset == edit.byteOffset
				&& issues.at(i).byteLength == edit.byteLength) {
				used[i] = true;
				matched = true;
				break;
			}
		}
		if (!matched) {
			result.error = QStringLiteral("修复位置与当前文件中的非法字节不一致");
			return result;
		}
		out += data.mid(cursor, edit.byteOffset - cursor);
		out += edit.replacement.toUtf8();
		cursor = edit.byteOffset + edit.byteLength;
	}
	out += data.mid(cursor);

	bool valid = false;
	compat::utf8Decode(out, &valid);
	if (!valid) {
		result.error = QStringLiteral("修复结果仍不是有效的 UTF-8");
		return result;
	}
	result.ok = true;
	result.bytes = out;
	return result;
}

} // namespace svedit
