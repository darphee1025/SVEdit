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

/// 注释差异的处理方式。
enum class CommentMode {
	Keep,       ///< 不忽略注释（默认）：注释文字照常参与比较
	HeaderOnly, ///< 仅忽略文件头的注释：第一段代码之前的注释不算差异
	All,        ///< 忽略全部注释：行尾、整行、块注释都不算差异，只比较代码
};

/// 注释的写法，按文件语言选择；决定「注释」从哪里开始、到哪里结束。
enum class CommentStyle {
	None,     ///< 不识别注释（纯文本、日志、结构体转储）
	Slash,    ///< // 与 /* */（Verilog、SystemVerilog、UVM）
	Hash,     ///< #（Shell、Python、YAML）
	Tcl,      ///< #，且只在命令起始位置才算注释
	FileList, ///< // 与 /* */，外加行首的 #
};

struct DiffHunk {
	int leftStart = 0;
	int leftCount = 0;
	int rightStart = 0;
	int rightCount = 0;
	/// 只含被注释模式忽略的差异：不计入处数、不参与跳转，但参与滚动对齐。
	bool ignored = false;
};

struct LineDiffResult {
	QVector<DiffLineKind> left;
	QVector<DiffLineKind> right;
	/// 仅注释、按注释模式不参与比较的行，以及与对侧注释行配对的纯空白行。
	/// 数量与 left/right 一致；注释模式为 Keep 时恒为 false。
	QVector<bool> leftSkipped;
	QVector<bool> rightSkipped;
	/// 与对侧代码相同、只是注释文字不同且已被注释模式忽略的行，
	/// 以及与对侧注释行配对的纯空白行（两边都只标「已忽略」，不算差异）。
	QVector<bool> leftIgnored;
	QVector<bool> rightIgnored;
	/// 按文档顺序的差异块（含 ignored 的块）。
	QVector<DiffHunk> hunks;
	int leftOnly = 0;
	int rightOnly = 0;
	/// leftIgnored / rightIgnored 为 true 的行数合计（注释文字不同 + 与注释行配对的空白行）。
	int ignoredLines = 0;
	bool limited = false; ///< 文件过大时退化为同位置比较
};

struct DiffOptions {
	/// 比较时忽略空格、制表符等空白字符（默认关；文件对比视图默认开）。
	bool ignoreWhitespace = false;
	CommentMode commentMode = CommentMode::Keep;
	CommentStyle commentStyle = CommentStyle::Slash;
};

LineDiffResult diffLines(const QString &leftText, const QString &rightText,
	const DiffOptions &options = {});

} // namespace svedit::analysis
