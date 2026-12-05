// 按钮焦点圈抑制的实现。
#include "app/ButtonFocusStyle.h"

#include <QApplication>
#include <QPushButton>
#include <QStyleOptionButton>
#include <QToolButton>

namespace svedit {
namespace {

/// 只对文字按钮动手：QPushButton（含 QCommandLinkButton 等子类）与 QToolButton。
bool isRingTarget(const QWidget *widget) {
	return qobject_cast<const QPushButton *>(widget) != nullptr
		|| qobject_cast<const QToolButton *>(widget) != nullptr;
}

} // namespace

ButtonFocusRingSuppressStyle::ButtonFocusRingSuppressStyle(QStyle *base)
	: QProxyStyle(base) {
}

void ButtonFocusRingSuppressStyle::drawPrimitive(PrimitiveElement element,
	const QStyleOption *option, QPainter *painter, const QWidget *widget) const {
	// 应用始终挂着样式表，QStyleSheetStyle 在最外层：它自己判断「有焦点就画圈」，
	// 然后把 PE_FrameFocusRect 交给基础样式画——基础样式不看 State_HasFocus，
	// 所以清标志位不够，只能在按钮上整个不画。
	if (element == PE_FrameFocusRect && isRingTarget(widget))
		return;
	QProxyStyle::drawPrimitive(element, option, painter, widget);
}

void ButtonFocusRingSuppressStyle::drawControl(ControlElement element,
	const QStyleOption *option, QPainter *painter, const QWidget *widget) const {
	// 没有样式表参与时，chameleon 在 CE_PushButtonBevel 里按 State_HasFocus 自己画圈。
	if ((element == CE_PushButton || element == CE_PushButtonBevel) && isRingTarget(widget)) {
		if (const auto *button = qstyleoption_cast<const QStyleOptionButton *>(option)) {
			QStyleOptionButton copy = *button;
			copy.state &= ~QStyle::State_HasFocus;
			QProxyStyle::drawControl(element, &copy, painter, widget);
			return;
		}
	}
	QProxyStyle::drawControl(element, option, painter, widget);
}

bool installButtonFocusRingSuppressStyle() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	if (QStyle *current = QApplication::style()) {
		// 这个类没有 Q_OBJECT（不需要信号槽），用 dynamic_cast 判断是否已装过。
		if (dynamic_cast<ButtonFocusRingSuppressStyle *>(current) == nullptr)
			QApplication::setStyle(new ButtonFocusRingSuppressStyle(current));
	}
	return true;
#else
	return false;
#endif
}

} // namespace svedit
