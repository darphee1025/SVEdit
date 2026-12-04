// Qt5/CentOS 7 基线未启用 fontconfig 时，QFontDatabase 只能看到应用字体。
// 这里在应用层扫描标准字体目录中的等宽字体并注册，作为平台字体库的回退。
#pragma once

#include <QString>
#include <QStringList>

namespace svedit::SystemFonts {

/// 标准系统字体目录；SVEDIT_SYSTEM_FONT_DIRS（路径分隔符分隔）可整体覆盖，供测试/便携使用。
QStringList searchDirectories();

/// 递归查找 .ttf/.otf/.ttc，且文件名含 Mono/Courier 的字体文件。
QStringList monoFontFiles();

/// 扫描并注册 Qt 尚未知道的等宽字体家族；返回本次新注册的家族。
QStringList registerMonoFonts();

/// 若指定家族尚不可见则触发一次扫描；用于启动时恢复用户保存的系统字体。
void ensureFamilyRegistered(const QString &family);

} // namespace svedit::SystemFonts
