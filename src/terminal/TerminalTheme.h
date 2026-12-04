// 终端 ANSI 16 色：行式终端与 libghostty 后端共用，按主题明暗自适应。
#pragma once

#include <QColor>
#include <QVector>

namespace svedit {

QColor terminalAnsiColor(int index, bool darkBase);
QVector<QRgb> terminalAnsiPalette(bool darkBase);
/// 保证终端前景色在给定底色上至少达到 minContrast（WCAG 相对亮度口径）。
/// 只调整对比度不足的颜色：浅底压暗、深底提亮；已经达标时原样返回。
/// 当前用于 libghostty-vt 的 256 色表（`ls` 的 LS_COLORS 常用 38;5;51 这类
/// 高亮青色，在米色底上几乎看不见），不改变 24bit 真彩色。
QColor terminalReadableColor(const QColor &color, const QColor &background,
	qreal minContrast = 3.0);

} // namespace svedit