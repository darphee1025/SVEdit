#include "input/ImeRouting.h"

#include <QGuiApplication>
#include <QInputMethod>
#include <QWidget>

namespace svedit {

void setSystemImeBlocked(QWidget *widget, bool blocked) {
	if (!widget)
		return;

	// 实测（deepin 25 / X11 / QT_IM_MODULE=ibus，由 fcitx5 提供 IBus 适配 + 搜狗）：
	// 只置 WA_InputMethodEnabled=false 时输入法仍吃掉按键，控件收不到任何键入；
	// 真正让输入法让路的是 ImhHiddenText（它把 IM 侧的能力降级为"不组合"），
	// 此时原始按键直达控件，且控件回显模式不受影响，文本照常可见。
	Qt::InputMethodHints hints = widget->inputMethodHints();
	if (blocked)
		hints |= Qt::ImhHiddenText;
	else
		hints &= ~Qt::ImhHiddenText;
	widget->setInputMethodHints(hints);
	widget->setAttribute(Qt::WA_InputMethodEnabled, !blocked);

	// 运行时切换必须让 IM 重新查询能力，否则输入法保持旧状态。
	if (QInputMethod *im = QGuiApplication::inputMethod())
		im->update(Qt::ImHints);
}

} // namespace svedit
