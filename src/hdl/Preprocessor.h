// 只读条件编译预处理：评估 `ifdef/`ifndef/`elsif/`else/`endif，生成保持行号的
// 影子文本供大纲/层次/追踪/UVM 使用。不拼接 `include，也不展开宏体。
#pragma once

#include "hdl/HdlSymbols.h"

#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::hdl {

enum class ConditionalLineKind {
	Active,
	Inactive,
};

struct ConditionalLine {
	ConditionalLineKind kind = ConditionalLineKind::Active;
	bool directive = false;      ///< 预处理指令行（ifdef/define/include 等）
	QString directiveName;       ///< ifdef/ifndef/elsif/else/endif/define/undef/include
	QString condition;           ///< 条件里的宏名
	bool conditionKnown = true;  ///< 宏是否在已知定义表中
	bool conditionTrue = false;  ///< 已定义（ifdef）或未定义（ifndef）的结果
	QString hint;                ///< 供编辑器画在指令行末尾的短提示
};

struct IncludeDirective {
	QString path;   ///< 原文路径（未解析）
	bool angled = false;
	int line = 0;   ///< 0 基
};

struct PreprocessOptions {
	/// 项目 -define/+define+ 预置宏；值可为空。
	QMap<QString, QString> predefined;
	/// false 时不做条件判定（所有行保留），用于“显示全部分支”。
	bool evaluate = true;
	/// 当前文件绝对路径；用于解析引号形式的相对 include。
	QString file;
	/// 项目 -incdir/+incdir+。
	QStringList includeDirs;
	/// 是否跟随 include 读取并传播其宏；正文仍不拼接。
	bool followIncludes = false;
	int maxIncludeDepth = 8;
};

/// 预处理问题的结构化位置；file 在 include 子文件中指向子文件本身。
struct PreprocessDiagnostic {
	QString file;
	int line = -1;
	int column = 0;       ///< UTF-8 字节列
	QString code;
	QString message;
};

struct PreprocessResult {
	QString shadow;                       ///< 与原文等长、行号不变的影子文本
	QVector<ConditionalLine> lines;       ///< 每行状态，大小与原文行数一致
	QVector<MacroDecl> defines;           ///< 启用分支中的源码宏
	QVector<IncludeDirective> includes;   ///< 启用分支中的 include
	QStringList warnings;                 ///< 旧字符串输出，与 diagnostics 同源
	QVector<PreprocessDiagnostic> diagnostics;
	QMap<QString, QString> finalMacros; ///< 处理完本文件（含 include 宏传播）后的宏表
	QStringList includedFiles;          ///< 跟随 include 时实际读取的文件（绝对路径，递归）
	int inactiveLines = 0;
	bool hasConditionals = false;
	bool hasInactive = false;
};

/// 预处理 HDL 文本；保留所有换行与字符偏移，未启用的内容替换为空格。
PreprocessResult preprocess(const QString &text, const PreprocessOptions &options = {});

QString resolveIncludePath(const IncludeDirective &include, const QString &fromFile,
	const QStringList &includeDirs);

/// 把项目 defines（"NAME" 或 "NAME=VALUE"）转成预置宏表。
QMap<QString, QString> projectMacros(const QStringList &defines);

} // namespace svedit::hdl
