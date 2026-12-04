// 系统输入法与内置输入之间的键盘路由（目标计划 R15）。
// 代码区和自有输入框必须用同一套机制，否则同一个开关在两类控件上语义不一致。
#pragma once

class QWidget;

namespace svedit {

/**
 * blocked=true：系统输入法对本控件让路，原始按键直达控件，由内置输入状态机处理；
 * blocked=false：把键盘交还系统输入法。
 */
void setSystemImeBlocked(QWidget *widget, bool blocked);

} // namespace svedit
