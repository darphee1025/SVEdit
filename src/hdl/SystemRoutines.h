// SystemVerilog 系统任务/函数：补全明细与悬停提示共用一张表。
// 只收录 IEEE 1800 里常见的一批；调用点仍然是普通标识符，这里不参与词法。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::hdl {

struct SystemRoutine {
	QString name;       ///< 带 $ 前缀
	QString kind;       ///< task / function
	QString signature;  ///< 调用形式（形参方向与默认值）
	QString returnType; ///< function 返回类型；task 为空
	QString summary;    ///< 一句话说明（功能用途）
	QString returnNote; ///< 各返回值的含义；返回含义直接由类型可知时为空
};

const QVector<SystemRoutine> &systemRoutines();
const SystemRoutine *findSystemRoutine(const QString &name);

} // namespace svedit::hdl
