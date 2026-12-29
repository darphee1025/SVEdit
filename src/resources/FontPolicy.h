// UI/面板/代码共用的字体回退策略：所选字体优先，缺字时回退随包霞鹜文楷等宽。
#pragma once

#include <QFont>
#include <QString>
#include <QStringList>

class QWidget;

namespace svedit {

struct FontChoice;
struct AppSettings;
QFont areaFont(QFont base, const FontChoice &choice);
QFont codeFont(const AppSettings &settings);
QFont uiFontForSettings(QFont base, const AppSettings &settings);
QString availableFamily(const QString &name);
QFont diagramFont(const QFont &base);
void setDiagramFontChoice(const FontChoice &choice);
QFont terminalFont(const QString &family);

/// 返回用于 QFont::setFamilies 的列表：选中的字体在前，随包中文字体在后。
/// selectedFamily 为空时只返回随包字体；随包字体不可用时退回系统通用字体。
QStringList fontFallbackFamilies(const QString &selectedFamily);

/// 将 source 的家族列表、字号应用到 root 及其全部子控件，保留 bold/italic 等样式位。
void applyFontToWidgetTree(QWidget *root, const QFont &source);

} // namespace svedit
