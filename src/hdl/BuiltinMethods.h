// SystemVerilog 内建方法：字符串、数组/队列/关联数组的成员函数。
// 它们没有源码声明，悬停时按「接收者.方法」查表给出参数与返回类型。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::hdl {

struct BuiltinMethod {
	QString name;
	QString receiver;   ///< string / array / queue / associative
	QString signature;  ///< 方法名与参数表，例如 substr(input int i, input int j)
	QString returnType; ///< 返回类型；无返回值为空
	QString summary;    ///< 一句话说明
};

const QVector<BuiltinMethod> &builtinMethods();
const BuiltinMethod *findBuiltinMethod(const QString &name);

} // namespace svedit::hdl
