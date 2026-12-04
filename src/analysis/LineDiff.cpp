#include "analysis/LineDiff.h"

#include <QStringList>

#include <algorithm>
#include <cstdint>
#include <vector>

namespace svedit::analysis {
namespace {

constexpr qint64 kMaxCells = 8'000'000;

QVector<DiffLineKind> allOf(DiffLineKind kind, int count) {
	QVector<DiffLineKind> lines;
	lines.fill(kind, count);
	return lines;
}

LineDiffResult fallback(const QStringList &left, const QStringList &right) {
	LineDiffResult result;
	const int common = std::min(left.size(), right.size());
	for (int i = 0; i < common; ++i) {
		if (left.at(i) == right.at(i)) {
			result.left.append(DiffLineKind::Unchanged);
			result.right.append(DiffLineKind::Unchanged);
		} else {
			result.left.append(DiffLineKind::LeftOnly);
			result.right.append(DiffLineKind::RightOnly);
			++result.leftOnly;
			++result.rightOnly;
		}
	}
	for (int i = common; i < left.size(); ++i) {
		result.left.append(DiffLineKind::LeftOnly);
		++result.leftOnly;
	}
	for (int i = common; i < right.size(); ++i) {
		result.right.append(DiffLineKind::RightOnly);
		++result.rightOnly;
	}
	result.limited = true;
	return result;
}

} // namespace

namespace {
/// 比较用的归一化：忽略空白时抹掉行内所有空白字符（缩进、对齐、行尾多余空格都算相等）。
QString comparableLine(const QString &line, bool ignoreWhitespace) {
	if (!ignoreWhitespace)
		return line;
	QString out;
	out.reserve(line.size());
	for (const QChar ch : line) {
		if (!ch.isSpace())
			out.append(ch);
	}
	return out;
}
} // namespace

LineDiffResult diffLines(const QString &leftText, const QString &rightText,
	const DiffOptions &options) {
	const QStringList left = leftText.split(QLatin1Char('\n'));
	const QStringList right = rightText.split(QLatin1Char('\n'));
	QStringList leftCompare = left;
	QStringList rightCompare = right;
	if (options.ignoreWhitespace) {
		for (QString &line : leftCompare)
			line = comparableLine(line, true);
		for (QString &line : rightCompare)
			line = comparableLine(line, true);
	}
	const int n = left.size();
	const int m = right.size();
	if (static_cast<qint64>(n) * static_cast<qint64>(m) > kMaxCells)
		return fallback(leftCompare, rightCompare);

	LineDiffResult result;
	result.left = allOf(DiffLineKind::Unchanged, n);
	result.right = allOf(DiffLineKind::Unchanged, m);

	std::vector<std::vector<uint16_t>> dp(static_cast<size_t>(n) + 1,
		std::vector<uint16_t>(static_cast<size_t>(m) + 1, 0));
	for (int i = n - 1; i >= 0; --i) {
		for (int j = m - 1; j >= 0; --j) {
			if (left.at(i) == right.at(j))
				dp[static_cast<size_t>(i)][static_cast<size_t>(j)] =
					static_cast<uint16_t>(dp[static_cast<size_t>(i + 1)][static_cast<size_t>(j + 1)] + 1);
			else
				dp[static_cast<size_t>(i)][static_cast<size_t>(j)] = static_cast<uint16_t>(
					std::max(dp[static_cast<size_t>(i + 1)][static_cast<size_t>(j)],
						dp[static_cast<size_t>(i)][static_cast<size_t>(j + 1)]));
		}
	}

	int i = 0;
	int j = 0;
	while (i < n && j < m) {
		if (leftCompare.at(i) == rightCompare.at(j)) {
			++i;
			++j;
			continue;
		}
		if (dp[static_cast<size_t>(i + 1)][static_cast<size_t>(j)]
			>= dp[static_cast<size_t>(i)][static_cast<size_t>(j + 1)]) {
			result.left[i] = DiffLineKind::LeftOnly;
			++result.leftOnly;
			++i;
		} else {
			result.right[j] = DiffLineKind::RightOnly;
			++result.rightOnly;
			++j;
		}
	}
	for (; i < n; ++i) {
		result.left[i] = DiffLineKind::LeftOnly;
		++result.leftOnly;
	}
	for (; j < m; ++j) {
		result.right[j] = DiffLineKind::RightOnly;
		++result.rightOnly;
	}
	return result;
}

} // namespace svedit::analysis
