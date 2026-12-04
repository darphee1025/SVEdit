// 项目配置 / 文件列表的高亮分段：纯文本分析，不依赖编辑器，便于单测。
#pragma once

#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::config {

enum Style {
	DefaultStyle = 0,
	CommentStyle,
	OptionStyle,
	UnknownOptionStyle,
	VariableStyle,
	StringStyle,
	ValueStyle,
	UnknownVariableStyle,
};

struct Span {
	int start = 0;
	int length = 0;
	int style = DefaultStyle;
};

/// 未定义的 $NAME / ${NAME}：start、length 与 Span 同为字符下标（UTF-16）。
struct UnknownVariable {
	int start = 0;
	int length = 0;
	QString name;
};

/// 本文件内声明的变量名：项目配置的 -env NAME=…，文件列表的 # svedit-env NAME=…。
QStringList declaredVariableNames(const QString &text, bool fileList);

/// fileList=false 按 .svedit-project 规则；true 按 .f/.lst 规则。
/// knownNames 为空指针时所有 $变量 一视同仁；给出集合时，集合外的改用
/// UnknownVariableStyle 着色，并按出现顺序写入 unknown（可为空指针）。
QVector<Span> highlight(const QString &text, bool fileList,
	const QSet<QString> *knownNames = nullptr, QVector<UnknownVariable> *unknown = nullptr);

} // namespace svedit::config
