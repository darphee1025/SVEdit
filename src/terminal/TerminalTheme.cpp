#include "terminal/TerminalTheme.h"

#include <algorithm>
#include <cmath>

namespace svedit {

namespace {

qreal linearChannel(qreal value)
{
	return value <= 0.03928 ? value / 12.92
		: std::pow((value + 0.055) / 1.055, 2.4);
}

qreal relativeLuminance(const QColor &color)
{
	return 0.2126 * linearChannel(color.redF())
		+ 0.7152 * linearChannel(color.greenF())
		+ 0.0722 * linearChannel(color.blueF());
}

qreal contrastRatio(const QColor &left, const QColor &right)
{
	const qreal a = relativeLuminance(left);
	const qreal b = relativeLuminance(right);
	return (std::max(a, b) + 0.05) / (std::min(a, b) + 0.05);
}

const QColor kLight[16] = {
	QColor(QStringLiteral("#3b3228")), QColor(QStringLiteral("#b3261e")),
	QColor(QStringLiteral("#2e7d32")), QColor(QStringLiteral("#9a6a00")),
	QColor(QStringLiteral("#1f5f8a")), QColor(QStringLiteral("#8a3f8a")),
	QColor(QStringLiteral("#00696b")), QColor(QStringLiteral("#8a7a63")),
	QColor(QStringLiteral("#6b5b45")), QColor(QStringLiteral("#cb4b16")),
	QColor(QStringLiteral("#5f7d3a")), QColor(QStringLiteral("#b8860b")),
	QColor(QStringLiteral("#3a7ca5")), QColor(QStringLiteral("#a0529a")),
	QColor(QStringLiteral("#2a9d8f")), QColor(QStringLiteral("#b7b1a2"))};

const QColor kDark[16] = {
	QColor(QStringLiteral("#d8d0c0")), QColor(QStringLiteral("#ff6b6b")),
	QColor(QStringLiteral("#7ec97e")), QColor(QStringLiteral("#e2c46a")),
	QColor(QStringLiteral("#6fa8dc")), QColor(QStringLiteral("#d98fd0")),
	QColor(QStringLiteral("#4ecdc4")), QColor(QStringLiteral("#cfc6b8")),
	QColor(QStringLiteral("#a89f8f")), QColor(QStringLiteral("#ff9b6b")),
	QColor(QStringLiteral("#a3e07a")), QColor(QStringLiteral("#f2d36a")),
	QColor(QStringLiteral("#8fc1e3")), QColor(QStringLiteral("#e3a5dd")),
	QColor(QStringLiteral("#7de0d4")), QColor(QStringLiteral("#efe7da"))};

} // namespace

QColor terminalAnsiColor(int index, bool darkBase)
{
	if (index < 0)
		return QColor();
	const int clamped = std::clamp(index, 0, 15);
	return darkBase ? kDark[clamped] : kLight[clamped];
}

QVector<QRgb> terminalAnsiPalette(bool darkBase)
{
	QVector<QRgb> colors;
	colors.reserve(16);
	for (int i = 0; i < 16; ++i)
		colors.append(terminalAnsiColor(i, darkBase).rgb());
	return colors;
}

QColor terminalReadableColor(const QColor &color, const QColor &background,
	qreal minContrast)
{
	if (!color.isValid() || !background.isValid()
		|| contrastRatio(color, background) >= minContrast)
		return color;

	// 朝与底色相反的方向混合：浅底压暗、深底提亮，保持色相不发生跳变。
	const QColor target = background.lightness() < 128
		? QColor(Qt::white) : QColor(Qt::black);
	qreal low = 0.0;
	qreal high = 1.0;
	QColor best = target;
	for (int i = 0; i < 20; ++i) {
		const qreal ratio = (low + high) / 2.0;
		const QColor candidate(
			qRound(color.red() + (target.red() - color.red()) * ratio),
			qRound(color.green() + (target.green() - color.green()) * ratio),
			qRound(color.blue() + (target.blue() - color.blue()) * ratio));
		if (contrastRatio(candidate, background) >= minContrast) {
			best = candidate;
			high = ratio;
		} else {
			low = ratio;
		}
	}
	return best;
}

} // namespace svedit