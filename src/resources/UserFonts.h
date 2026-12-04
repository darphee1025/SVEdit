// 用户自定义字体：放在可写目录里的 .ttf/.otf/.ttc，启动与打开设置时注册到 Qt 字体库。
// 不依赖系统 fontconfig，Qt5/CentOS 7 基线也能用。
#pragma once

#include <QString>
#include <QStringList>

namespace svedit {

class UserFonts {
public:
	/// 自定义字体目录；SVEDIT_FONT_DIR 可覆盖（测试/便携用），默认 ~/.local/share/svedit/fonts。
	static QString fontDirectory();

	/// 扫描目录并注册新字体，返回当前已注册的自定义字体家族。
	static QStringList rescan();

	/// 已注册的自定义字体家族；首次调用会扫描。
	static QStringList families();
};

} // namespace svedit
