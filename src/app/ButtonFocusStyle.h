// 按钮焦点圈抑制：Qt6 + deepin chameleon 会把焦点圈画到按钮文字上，见 .cpp 顶部说明。
#pragma once

#include <QProxyStyle>

class QPainter;
class QStyleOption;
class QWidget;

namespace svedit {

/// 抑制 QPushButton / QToolButton 上的焦点圈。
///
/// deepin 的 chameleon（DTK `DStyle`）把焦点圈画在按钮的**内容矩形**上而不是整只按钮，
/// 应用又给 `QPushButton` / `QToolButton` 挂了带 padding 的样式表，内容矩形就贴到文字边上；
/// 按钮宽度只刚好够文字时（文件夹对比的「比较」就是），胶囊两端的圆弧正压在首尾两个字上，
/// 看起来像文字被截断。这里在按钮上整个不画 `PE_FrameFocusRect`，并把
/// `CE_PushButton` / `CE_PushButtonBevel` 的 `State_HasFocus` 清掉，圈就不再出现。
///
/// 只针对按钮：复选/单选的圈只包住指示器、下拉与输入框的圈包住整个控件，都不压文字，
/// 保持平台原样。
class ButtonFocusRingSuppressStyle : public QProxyStyle {
public:
	/// 接管 base 的所有权（QProxyStyle 的既有约定）。
	explicit ButtonFocusRingSuppressStyle(QStyle *base);

	void drawPrimitive(PrimitiveElement element, const QStyleOption *option,
		QPainter *painter, const QWidget *widget) const override;
	void drawControl(ControlElement element, const QStyleOption *option,
		QPainter *painter, const QWidget *widget) const override;
};

/// 把抑制样式装成应用样式；只在 Qt6 上装（用户报告的范围），Qt5 基线保持平台原样。
/// 重复调用不会套两层。返回是否装了。
bool installButtonFocusRingSuppressStyle();

} // namespace svedit
