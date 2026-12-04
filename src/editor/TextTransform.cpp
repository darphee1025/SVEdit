#include "editor/TextTransform.h"

#include <algorithm>

namespace svedit {

QString tabsToSpaces(const QString &text, int tabWidth) {
	const int width = std::clamp(tabWidth, 1, 32);
	QString result;
	result.reserve(text.size() + text.count(QLatin1Char('\t')) * width);
	int column = 0;
	for (const QChar ch : text) {
		if (ch == QLatin1Char('\n')) {
			result.append(ch);
			column = 0;
			continue;
		}
		if (ch == QLatin1Char('\t')) {
			const int spaces = width - (column % width);
			result.append(QString(spaces, QLatin1Char(' ')));
			column += spaces;
			continue;
		}
		result.append(ch);
		++column;
	}
	return result;
}

} // namespace svedit
