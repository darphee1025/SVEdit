#pragma once
#include <QImage>
namespace svedit {
QImage renderFormula(const QString &tex, bool display, QColor ink, QString &error);
}
