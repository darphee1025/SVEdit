// UVM 接收者推断：把 `phase.` / `this.` / `super.` / `env.agent.` 左侧解析成类类型。
// 仍是词法近似：不展开宏、不执行 elaboration，只解析类成员与当前 function/task 的局部声明。
#pragma once

#include "uvm/UvmIndex.h"

#include <QStringList>
#include <QVector>

namespace svedit::uvm {

struct ReceiverExpression {
	bool found = false;
	QString expression;   ///< 点号左侧的完整表达式，如 env.agent、get_env().agent
	QStringList segments; ///< 简单标识符链（无调用/下标时），从左到右
};

struct ReceiverResolution {
	bool hasReceiver = false;
	bool resolved = false;
	const UvmClass *type = nullptr;
	QString typeName; ///< 解析出的类名；类不在索引中时仍可用于内置 API 表
};

struct ApiEntry {
	QString name;
	QString kind;
	QString detail;
};

/// lineText 不含换行；byteColumn 是 UTF-8 字节列。仅当光标前紧邻一个点号时返回 true。
ReceiverExpression receiverBefore(const QString &lineText, int byteColumn);

/// 结合类继承链、当前 function/task 参数和局部声明解析接收者类型。
ReceiverResolution resolveReceiver(const UvmIndex &index, const QString &text, int line,
	const UvmClass *currentClass, const QString &file, const ReceiverExpression &receiver);

/// 未加载 UVM 源码时，为常见 UVM 类型提供少量补全兜底。
QVector<ApiEntry> apiFallback(const QString &className);

} // namespace svedit::uvm
