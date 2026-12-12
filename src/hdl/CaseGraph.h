// case 分支扫描与状态机推导：给右键「跳转到分支」与状态跳转图共用。
// 只做语法级识别（case 头、分支标签、state_n 赋值/三元/if-else），不做求值。
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::hdl {

struct CaseItem {
	QString label;        ///< 冒号前原文（行内标签整体）
	QStringList labels;   ///< 顶层逗号拆开的标签；default 为 "default"
	int line = 0;         ///< 标签首行（0 基）
	int column = 0;       ///< 标签首字符（0 基字符列）
	int colonColumn = -1; ///< 冒号位置（字符列）
	int endLine = 0;      ///< 本分支最后一行（含）；0 基
	bool isDefault = false;
};

struct CaseBlock {
	QString selector;   ///< case(...) 括号内原文（已去首尾空白）
	int headerLine = 0; ///< case 关键字所在行（0 基）
	int headerColumn = 0;
	int endLine = 0;    ///< endcase 所在行（0 基）
	QVector<CaseItem> items;
};

/// 行号 0 基。line 落在 case 头或 case 体内时返回最内层 case。
bool findCaseAt(const QString &text, int line, CaseBlock *block);

struct StateNode {
	QString name;
	int line = 0;
	QString tag; ///< "default" / "其他状态" / 空
	bool explicitItem = false;
};

struct StateEdge {
	int from = -1;
	int to = -1;
	QString condition; ///< 源码条件原文；无条件为空
	int line = 0;      ///< 赋值所在行（0 基）
};

struct StateGraph {
	QString selector;
	int headerLine = 0;
	QString signal; ///< 被赋值的 next-state 变量
	QVector<StateNode> nodes;
	QVector<StateEdge> edges;
};

/// 从 text 的 line（0 基）处最内层 case 推导状态跳转图。
bool buildStateGraph(const QString &text, int line, StateGraph *graph);

} // namespace svedit::hdl
