// 应用图标：随包 resources/icons/ 下的多尺寸 PNG；窗口与桌面启动项共用。
#pragma once

#include <QIcon>
#include <QString>

namespace svedit {

class AppIcon {
public:
	/** 指定尺寸的图标文件；资源缺失时返回空字符串。 */
	static QString file(int size);
	/** 组合全部可用尺寸的 QIcon（16/24/32/48/64/128/256/512）。 */
	static QIcon icon();
};

} // namespace svedit
