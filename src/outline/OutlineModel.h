// 通用大纲模型：语言侧解析结果 → OutlinePanel 渲染。
// HDL 仍走 hdl::HdlDocument（带端口/隐式线网等语义动作）；非 HDL 语言（当前是 Python）
// 用本结构表达纯「名称 + 行号 + 嵌套」，面板只做跳行，不提供 HDL 的信号动作。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::outline {

struct Entry {
	QString text;    ///< 树里显示的名称（如 "class Runner" / "def run(self, cfg)"）
	int line = -1;   ///< 0 基行号；负数表示不可跳转
	QString kind;    ///< "class"/"def" 等；面板不认识的 kind 一律按跳行处理
	QString name;    ///< 标识符，供过滤/测试取用
	QString tooltip; ///< 可选：完整源码行
	QVector<Entry> children;
};

} // namespace svedit::outline
