#include "lint/LintParsers.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace svedit::lint {

namespace {

QString resolveFile(const QString &raw, const QString &baseDir)
{
	QString file = raw.trimmed();
	while (!file.isEmpty() && (file.startsWith(QLatin1Char('(')) || file.startsWith(QLatin1Char('"'))
		|| file.startsWith(QLatin1Char('\''))))
		file.remove(0, 1);
	while (!file.isEmpty() && (file.endsWith(QLatin1Char(')')) || file.endsWith(QLatin1Char('"'))
		|| file.endsWith(QLatin1Char('\'')) || file.endsWith(QLatin1Char(','))
		|| file.endsWith(QLatin1Char(';'))))
		file.chop(1);
	if (file.isEmpty())
		return QString();
	if (file.startsWith(QLatin1String("file://")))
		file = file.mid(7);
	if (QDir::isAbsolutePath(file))
		return QDir::cleanPath(file);
	return QDir::cleanPath(QDir(baseDir).absoluteFilePath(file));
}

issues::Severity severityFromWord(const QString &word, issues::Severity fallback)
{
	const QString lower = word.trimmed().toLower();
	if (lower == QLatin1String("error") || lower == QLatin1String("fatal")
		|| lower == QLatin1String("failure"))
		return issues::Severity::Error;
	if (lower == QLatin1String("warning") || lower == QLatin1String("warn"))
		return issues::Severity::Warning;
	if (lower == QLatin1String("note") || lower == QLatin1String("remark"))
		return issues::Severity::Notice;
	if (lower == QLatin1String("info") || lower == QLatin1String("information"))
		return issues::Severity::Info;
	return fallback;
}

struct Location {
	QString file;
	int line = -1; // 0 基
	int column = -1;
};

bool locationFromLine(const QString &line, Location *location)
{
	static const QRegularExpression pattern[] = {
		QRegularExpression(QStringLiteral(
			"(?<file>[A-Za-z0-9_./\\\\-]+\\.(?:sv|svh|v|vh|vlog|f))"
			"(?::|,|\\|)(?<line>\\d+)(?:(?:\\||:)(?<col>\\d+))?")),
		QRegularExpression(QStringLiteral(
			"\\((?<file>[^,()]+),(?<line>\\d+)\\|(?<col>\\d+)\\)")),
	};
	for (const QRegularExpression &regex : pattern) {
		const QRegularExpressionMatch match = regex.match(line);
		if (!match.hasMatch())
			continue;
		location->file = match.captured(QStringLiteral("file"));
		bool ok = false;
		const int lineNumber = match.captured(QStringLiteral("line")).toInt(&ok);
		if (!ok)
			continue;
		location->line = std::max(0, lineNumber - 1);
		const QString col = match.captured(QStringLiteral("col"));
		if (!col.isEmpty()) {
			bool colOk = false;
			const int column = col.toInt(&colOk);
			if (colOk)
				location->column = std::max(0, column - 1);
		}
		return true;
	}
	return false;
}

void appendUnique(QVector<issues::Issue> *issues, QSet<QString> *seen,
	const issues::Issue &issue)
{
	const QString key = issue.file + QLatin1Char('|') + QString::number(issue.line)
		+ QLatin1Char('|') + QString::number(issue.column) + QLatin1Char('|')
		+ QString::number(static_cast<int>(issue.severity)) + QLatin1Char('|')
		+ issue.message;
	if (seen->contains(key))
		return;
	seen->insert(key);
	issues->append(issue);
}

} // namespace

QVector<issues::Issue> parseSlangJsonFile(const QString &path, const QString &origin,
	const QString &baseDir, QString *error)
{
	QVector<issues::Issue> issues;
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		if (error)
			*error = QStringLiteral("找不到 slang 诊断文件：%1").arg(path);
		return issues;
	}
	QJsonParseError parseError;
	const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
	if (!document.isArray()) {
		if (error)
			*error = QStringLiteral("slang 诊断文件不是 JSON 数组：%1").arg(parseError.errorString());
		return issues;
	}
	QSet<QString> seen;
	for (const QJsonValue &value : document.array()) {
		const QJsonObject item = value.toObject();
		issues::Issue issue;
		issue.severity = severityFromWord(item.value(QStringLiteral("severity")).toString(),
			issues::Severity::Warning);
		const QString code = item.value(QStringLiteral("code")).toString();
		const QString message = item.value(QStringLiteral("message")).toString().trimmed();
		issue.message = code.isEmpty() ? message
			: QStringLiteral("[%1] %2").arg(code, message);

		const QJsonArray ranges = item.value(QStringLiteral("ranges")).toArray();
		if (!ranges.isEmpty()) {
			const QJsonObject start = ranges.first().toObject()
				.value(QStringLiteral("start")).toObject();
			issue.file = resolveFile(start.value(QStringLiteral("file")).toString(), baseDir);
			issue.line = start.value(QStringLiteral("line")).toInt(0) - 1;
			const int column = start.value(QStringLiteral("column")).toInt(0);
			issue.column = column > 0 ? column - 1 : -1;
			if (issue.line < 0)
				issue.line = -1;
		}
		if (issue.file.isEmpty()) {
			const QString location = item.value(QStringLiteral("location")).toString();
			static const QRegularExpression withColumn(
				QStringLiteral("^(.*):(\\d+):(\\d+)$"));
			static const QRegularExpression lineOnly(QStringLiteral("^(.*):(\\d+)$"));
			QRegularExpressionMatch match = withColumn.match(location);
			if (match.hasMatch()) {
				issue.file = resolveFile(match.captured(1), baseDir);
				issue.line = match.captured(2).toInt() - 1;
				issue.column = match.captured(3).toInt() - 1;
			} else if ((match = lineOnly.match(location)).hasMatch()) {
				issue.file = resolveFile(match.captured(1), baseDir);
				issue.line = match.captured(2).toInt() - 1;
			}
		}
		issue.origin = origin;
		appendUnique(&issues, &seen, issue);
	}
	return issues;
}

QVector<issues::Issue> parseVerilatorOutput(const QString &output, const QString &origin,
	const QString &baseDir)
{
	QVector<issues::Issue> issues;
	QSet<QString> seen;
	static const QRegularExpression head(
		QStringLiteral("^%(Error|Warning)(?:-([A-Za-z0-9_]+))?:\\s*(.*)$"));
	static const QRegularExpression located(
		QStringLiteral("^(.+?):(\\d+):(\\d+):\\s*(.*)$"));
	static const QRegularExpression locatedLineOnly(
		QStringLiteral("^(.+?\\.(?:sv|svh|v|vh|vlog|f)):(\\d+):\\s*(.*)$"),
		QRegularExpression::CaseInsensitiveOption);
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (QString line : lines) {
		line.remove(QLatin1Char('\r'));
		const QRegularExpressionMatch match = head.match(line.trimmed());
		if (!match.hasMatch())
			continue;
		const bool error = match.captured(1) == QLatin1String("Error");
		const QString code = match.captured(2);
		const QString rest = match.captured(3).trimmed();
		if (rest.startsWith(QLatin1String("Exiting due to")))
			continue;
		issues::Issue issue;
		issue.severity = error ? issues::Severity::Error : issues::Severity::Warning;
		QString message = rest;
		const QRegularExpressionMatch location = located.match(rest);
		const QRegularExpressionMatch lineOnly = location.hasMatch()
			? QRegularExpressionMatch() : locatedLineOnly.match(rest);
		if (location.hasMatch()) {
			issue.file = resolveFile(location.captured(1), baseDir);
			issue.line = location.captured(2).toInt() - 1;
			issue.column = location.captured(3).toInt() - 1;
			message = location.captured(4).trimmed();
		} else if (lineOnly.hasMatch()) {
			issue.file = resolveFile(lineOnly.captured(1), baseDir);
			issue.line = lineOnly.captured(2).toInt() - 1;
			message = lineOnly.captured(3).trimmed();
		}
		if (message.isEmpty())
			continue;
		issue.message = code.isEmpty() ? message
			: QStringLiteral("[%1] %2").arg(code, message);
		issue.origin = origin;
		appendUnique(&issues, &seen, issue);
	}
	return issues;
}

QVector<issues::Issue> parseKeywordOutput(const QString &output,
	const QVector<KeywordRule> &rules, const QString &origin, const QString &baseDir)
{
	QVector<issues::Issue> issues;
	QSet<QString> seen;
	QVector<QRegularExpression> expressions;
	expressions.reserve(rules.size());
	for (const KeywordRule &rule : rules) {
		QRegularExpression regex(rule.pattern);
		regex.optimize();
		expressions.append(regex);
	}
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (QString raw : lines) {
		raw.remove(QLatin1Char('\r'));
		if (raw.trimmed().isEmpty())
			continue;
		for (int i = 0; i < rules.size(); ++i) {
			const QRegularExpressionMatch match = expressions.at(i).match(raw);
			if (!match.hasMatch())
				continue;
			issues::Issue issue;
			issue.severity = rules.at(i).severity;
			const QString severity = match.captured(QStringLiteral("severity"));
			if (!severity.isEmpty())
				issue.severity = severityFromWord(severity, issue.severity);
			QString file = match.captured(QStringLiteral("file"));
			QString lineText = match.captured(QStringLiteral("line"));
			QString colText = match.captured(QStringLiteral("col"));
			QString message = match.captured(QStringLiteral("message")).trimmed();
			if (file.isEmpty() || lineText.isEmpty()) {
				Location location;
				if (locationFromLine(raw, &location)) {
					if (file.isEmpty())
						file = location.file;
					if (lineText.isEmpty())
						lineText = QString::number(location.line + 1);
					if (colText.isEmpty() && location.column >= 0)
						colText = QString::number(location.column + 1);
				}
			}
			issue.file = resolveFile(file, baseDir);
			bool ok = false;
			const int lineNumber = lineText.toInt(&ok);
			issue.line = ok ? std::max(0, lineNumber - 1) : -1;
			if (!colText.isEmpty()) {
				bool colOk = false;
				const int column = colText.toInt(&colOk);
				if (colOk)
					issue.column = std::max(0, column - 1);
			}
			if (message.isEmpty())
				message = raw.trimmed();
			issue.message = message;
			issue.origin = origin;
			appendUnique(&issues, &seen, issue);
			break;
		}
	}
	return issues;
}

QVector<issues::Issue> parseCompilerOutput(const QString &output, const QString &origin,
	const QString &baseDir)
{
	QVector<issues::Issue> issues;
	QSet<QString> seen;
	static const QRegularExpression located(QStringLiteral(
		"^(.*?):(\\d+)(?::(\\d+))?:\\s*(error|warning|note|fatal|info)\\b:?\\s*(.*)$"),
		QRegularExpression::CaseInsensitiveOption);
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (QString raw : lines) {
		raw.remove(QLatin1Char('\r'));
		const QRegularExpressionMatch match = located.match(raw.trimmed());
		if (!match.hasMatch())
			continue;
		issues::Issue issue;
		issue.file = resolveFile(match.captured(1), baseDir);
		issue.line = match.captured(2).toInt() - 1;
		if (!match.captured(3).isEmpty())
			issue.column = match.captured(3).toInt() - 1;
		issue.severity = severityFromWord(match.captured(4), issues::Severity::Warning);
		issue.message = match.captured(5).trimmed();
		issue.origin = origin;
		appendUnique(&issues, &seen, issue);
	}
	return issues;
}

} // namespace svedit::lint
