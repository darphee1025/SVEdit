// 代码补全候选：HDL 关键字、当前模块端口/参数/信号、项目模块名。
// 词法级收集，不做语义解析；过滤与插入由编辑器完成。
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::hdl {

struct CompletionEntry {
	QString text;
	QString detail;
	QString kind;
	/// 非空表示这是一个代码块片段：提交时按模板展开并建立 Tab 停靠点，
	/// 而不是插入 text 字面量。模板约定见 snippetCandidates 实现。
	QString snippet;
	/// 非空表示这是一个插入模板：选中后交给主窗口走现有命名/展开流程，
	/// 不直接插入 text。
	QString templateId;
};

/// `a.` / `a[i].` / `this.a.` 左侧接收者的词法类型（不展开方法调用链）。
struct ReceiverTypeInfo {
	bool found = false;
	QString type;   ///< string / mailbox / int / pkg::cls …
	QString memory; ///< 名字后的 unpacked 维度，例如 []、[$]、[string]
};

/// 在当前行上下文里推断接收者的声明类型：先找 function/task 参数与局部声明，
/// 再找所在 module/class 的端口与成员；元素选择会剥掉一层维度。
/// 找不到（或接收者是方法调用链）返回 found=false，交给 UVM 索引继续解析。
ReceiverTypeInfo inferReceiverType(const QString &text, int line, const QString &expression);

/// 按接收者类型返回内建方法补全项（`string`、数组/队列/关联数组、mailbox 等）。
QVector<CompletionEntry> builtinMethodCandidates(const QString &type, const QString &memory);

/// 收集 line 所在模块的符号、项目模块与关键字；projectModules 可为空。
QVector<CompletionEntry> completionCandidates(const QString &text, int line,
	const QStringList &projectModules, bool systemVerilog);

/// 常用代码块片段候选（case/for/while/if/forever/initial/task/function 等）。
/// 模板约定：`\n` 分行；行首每个 `>` 表示在基缩进上再加一级；`${name}` 是 Tab 停靠点，
/// 展开后 `name` 作为该停靠点的默认文本并被选中。text 是触发词，kind 固定「代码块」。
QVector<CompletionEntry> snippetCandidates(bool systemVerilog);

/// 内置片段 + 用户片段 + 模板库的补全候选。
/// 用户项排在前面；hideBuiltinDuplicates 为真时，用户已占用的触发词不再列内置项。
QVector<CompletionEntry> libraryCompletionCandidates(bool systemVerilog,
	bool hideBuiltinDuplicates);

/// `/*AUTO` 注释里的 verilog-mode 指令补全；text 是指令名，snippet 是含结尾 `*/` 的插入文本。
/// 由 requestCompletion 在“行内前缀位于 /* 之后”时单独使用，不混入普通 HDL 补全。
QVector<CompletionEntry> autoCommentCandidates();

/// 从 UTF-8 文本的字节光标处取标识符前缀；startByte 返回前缀起点。
QString completionPrefix(const QString &text, int caretByte, int *startByte);

} // namespace svedit::hdl
