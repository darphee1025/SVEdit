#include "tasks/TaskScanner.h"

#include <QHash>
#include <QRegularExpression>

#include <algorithm>

namespace svedit::tasks {

namespace {

QString cleanedTaskText(const QString &line, int from)
{
	QString text = line.mid(from);
	text.remove(QLatin1Char('\r'));
	int start = 0;
	while (start < text.size()) {
		const QChar ch = text.at(start);
		if (!ch.isSpace() && ch != QLatin1Char(':') && ch != QLatin1Char('-')
			&& ch != QChar(0x2014)) {
			break;
		}
		++start;
	}
	text = text.mid(start).trimmed();
	if (text.endsWith(QLatin1String("*/")))
		text.chop(2);
	return text.trimmed();
}

} // namespace

void TaskMatcher::setTags(const QVector<TaskTag> &tags) {
	if (m_tags == tags)
		return;
	m_tags = tags;
	m_byLower.clear();
	QStringList names;
	for (const TaskTag &tag : tags) {
		const QString name = tag.name.trimmed();
		if (name.isEmpty())
			continue;
		const QString lower = name.toLower();
		if (m_byLower.contains(lower))
			continue;
		m_byLower.insert(lower, tag);
		names << QRegularExpression::escape(name);
	}
	if (names.isEmpty()) {
		m_pattern = QRegularExpression();
		return;
	}
	// 长标签优先，避免 FIX 抢先匹配 FIXME 一类前缀。
	std::sort(names.begin(), names.end(), [](const QString &a, const QString &b) {
		return a.size() > b.size();
	});
	// 标签必须位于注释内容的开头（允许 * 和空白），描述里再次出现标签名不重复计任务。
	m_pattern = QRegularExpression(
		QStringLiteral("^\\s*\\*?\\s*(%1)\\b").arg(names.join(QLatin1Char('|'))),
		QRegularExpression::CaseInsensitiveOption);
}

QVector<TaskItem> TaskMatcher::scan(const QString &text, const QString &filePath) const {
	QVector<TaskItem> result;
	if (m_byLower.isEmpty() || text.isEmpty())
		return result;

	int line = 0;
	int lineStart = 0;
	int i = 0;
	while (i < text.size()) {
		const QChar ch = text.at(i);
		const QChar next = i + 1 < text.size() ? text.at(i + 1) : QChar();
		if (ch == QLatin1Char('\n')) {
			++line;
			++i;
			lineStart = i;
			continue;
		}
		if (ch == QLatin1Char('"')) {
			++i;
			while (i < text.size()) {
				if (text.at(i) == QLatin1Char('\\')) {
					i += 2;
					continue;
				}
				if (text.at(i) == QLatin1Char('"')) {
					++i;
					break;
				}
				if (text.at(i) == QLatin1Char('\n'))
					break; // 未闭合字符串在行尾结束
				++i;
			}
			continue;
		}
		if (ch == QLatin1Char('/') && next == QLatin1Char('/')) {
			const int start = i + 2;
			int end = text.indexOf(QLatin1Char('\n'), start);
			if (end < 0)
				end = text.size();
			const QString comment = text.mid(start, end - start);
			const QRegularExpressionMatch match = m_pattern.match(comment);
			if (match.hasMatch()) {
				const QString name = match.captured(1);
				const TaskTag tag = m_byLower.value(name.toLower());
				TaskItem item;
				item.file = filePath;
				item.line = line;
				item.tag = name;
				item.text = cleanedTaskText(comment, match.capturedEnd(0));
				item.priority = tag.priority;
				item.column = (start - lineStart) + match.capturedStart(1);
				result.append(item);
			}
			i = end;
			continue;
		}
		if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
			const int start = i + 2;
			int end = text.indexOf(QStringLiteral("*/"), start);
			if (end < 0)
				end = text.size();
			const QString comment = text.mid(start, end - start);
			const QStringList lines = comment.split(QLatin1Char('\n'));
			const int commentColumn = start - lineStart;
			for (int local = 0; local < lines.size(); ++local) {
				const QRegularExpressionMatch match = m_pattern.match(lines.at(local));
				if (!match.hasMatch())
					continue;
				const QString name = match.captured(1);
				const TaskTag tag = m_byLower.value(name.toLower());
				TaskItem item;
				item.file = filePath;
				item.line = line + local;
				item.tag = name;
				item.text = cleanedTaskText(lines.at(local), match.capturedEnd(0));
				item.priority = tag.priority;
				// 块注释第一行从 /* 之后起算；之后的行从行首起算。
				item.column = (local == 0 ? commentColumn : 0) + match.capturedStart(1);
				result.append(item);
			}
			line += comment.count(QLatin1Char('\n'));
			i = end < text.size() ? end + 2 : end;
			continue;
		}
		++i;
	}
	return result;
}

QVector<TaskItem> scanTasks(const QString &text, const QString &filePath,
	const QVector<TaskTag> &tags) {
	TaskMatcher matcher;
	matcher.setTags(tags);
	return matcher.scan(text, filePath);
}

} // namespace svedit::tasks
