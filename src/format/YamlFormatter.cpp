#include "format/YamlFormatter.h"

#include "yaml/YamlChecker.h"

#include <QStringList>

#include <algorithm>

namespace svedit::format {

YamlFormatResult formatYaml(const QString &text, int spacesPerTab) {
	YamlFormatResult result;
	spacesPerTab = std::clamp(spacesPerTab, 1, 8);
	const QString spaces(spacesPerTab, QLatin1Char(' '));

	QString normalized = text;
	normalized.remove(QLatin1Char('\r'));
	const QStringList lines = normalized.split(QLatin1Char('\n'));

	QStringList output;
	output.reserve(lines.size());
	for (int i = 0; i < lines.size(); ++i) {
		QString line = lines.at(i);
		// 缩进中的制表符逐个换成空格：YAML 禁止制表符缩进。
		int contentStart = 0;
		while (contentStart < line.size()
			&& (line.at(contentStart) == QLatin1Char(' ')
				|| line.at(contentStart) == QLatin1Char('\t'))) {
			if (line.at(contentStart) == QLatin1Char('\t')) {
				line.replace(contentStart, 1, spaces);
				contentStart += spaces.size();
			} else {
				++contentStart;
			}
		}
		// 行尾空白：内容行（块标量/跨行引号内部）保留，其余去掉。
		if (!yaml::lineIsBlockContent(text, i)) {
			while (!line.isEmpty() && (line.endsWith(QLatin1Char(' '))
				|| line.endsWith(QLatin1Char('\t'))))
				line.chop(1);
		}
		if (line != lines.at(i))
			++result.changedLines;
		output << line;
	}

	QString joined = output.join(QLatin1Char('\n'));
	if (!joined.isEmpty() && !joined.endsWith(QLatin1Char('\n'))) {
		joined += QLatin1Char('\n');
		++result.changedLines;
	}

	// 保留原有的 CRLF 风格
	if (text.contains(QStringLiteral("\r\n")))
		result.text = QString(joined).replace(QLatin1Char('\n'), QStringLiteral("\r\n"));
	else
		result.text = joined;
	return result;
}

} // namespace svedit::format
