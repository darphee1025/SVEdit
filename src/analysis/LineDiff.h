// 行级 diff：供文件对比视图标色；不做语义合并。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::analysis {

enum class DiffLineKind {
	Unchanged,
	LeftOnly,
	RightOnly,
};

struct LineDiffResult {
	QVector<DiffLineKind> left;
	QVector<DiffLineKind> right;
	int leftOnly = 0;
	int rightOnly = 0;
	bool limited = false; ///< 文件过大时退化为同位置比较
};

struct DiffOptions {
	/// 比较时忽略空格、制表符等空白字符（默认关；文件对比视图默认开）。
	bool ignoreWhitespace = false;
};

LineDiffResult diffLines(const QString &leftText, const QString &rightText,
	const DiffOptions &options = {});

} // namespace svedit::analysis
