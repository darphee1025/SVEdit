#include "project/ProjectHistory.h"

#include <QDir>
#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace svedit {
namespace project {

QString canonicalHistoryPath(const QString &path) {
	QString expanded = path.trimmed();
	if (expanded.isEmpty())
		return QString();
	if (expanded.startsWith(QLatin1String("~/")))
		expanded = QDir::homePath() + expanded.mid(1);
	QFileInfo info(expanded);
	const QString canonical = info.canonicalFilePath();
	if (!canonical.isEmpty())
		return canonical;
	return QDir::cleanPath(info.absoluteFilePath());
}

QString historyKindForPath(const QString &path) {
	const QString lowered = path.toLower();
	if (lowered.endsWith(QLatin1String(".svedit-project")))
		return QStringLiteral("project");
	if (lowered.endsWith(QLatin1String(".f")))
		return QStringLiteral("filelist");
	return QStringLiteral("project");
}

void recordRecentProject(QVector<ProjectHistoryEntry> &entries, const QString &path,
	const QString &kind, qint64 nowMs, int maxEntries) {
	const QString canonical = canonicalHistoryPath(path);
	if (canonical.isEmpty() || maxEntries <= 0)
		return;
	for (int i = entries.size() - 1; i >= 0; --i) {
		if (canonicalHistoryPath(entries.at(i).path) == canonical)
			entries.removeAt(i);
	}
	ProjectHistoryEntry entry;
	entry.path = canonical;
	entry.kind = kind.isEmpty() ? historyKindForPath(canonical) : kind;
	entry.lastOpenedMs = nowMs > 0 ? nowMs : 1;
	entries.prepend(entry);
	entries = sanitizeRecentProjects(entries, maxEntries);
}

QVector<ProjectHistoryEntry> sanitizeRecentProjects(const QVector<ProjectHistoryEntry> &input,
	int maxEntries) {
	QVector<ProjectHistoryEntry> result;
	QSet<QString> seen;
	for (const ProjectHistoryEntry &source : input) {
		const QString canonical = canonicalHistoryPath(source.path);
		if (canonical.isEmpty() || seen.contains(canonical))
			continue;
		seen.insert(canonical);
		ProjectHistoryEntry entry = source;
		entry.path = canonical;
		if (entry.kind.isEmpty())
			entry.kind = historyKindForPath(canonical);
		result.append(entry);
	}
	std::stable_sort(result.begin(), result.end(), [](const ProjectHistoryEntry &a,
		const ProjectHistoryEntry &b) {
		if (a.lastOpenedMs != b.lastOpenedMs)
			return a.lastOpenedMs > b.lastOpenedMs;
		return a.path.compare(b.path, Qt::CaseInsensitive) < 0;
	});
	if (maxEntries > 0 && result.size() > maxEntries)
		result.resize(maxEntries);
	return result;
}

QVector<ProjectHistoryEntry> topRecentProjects(const QVector<ProjectHistoryEntry> &entries,
	int count) {
	QVector<ProjectHistoryEntry> result = sanitizeRecentProjects(entries, 0);
	if (count > 0 && result.size() > count)
		result.resize(count);
	return result;
}

QVector<ProjectHistoryEntry> filterRecentProjects(const QVector<ProjectHistoryEntry> &entries,
	const QString &query) {
	const QVector<ProjectHistoryEntry> sorted = sanitizeRecentProjects(entries, 0);
	const QString needle = query.trimmed();
	if (needle.isEmpty())
		return sorted;
	QVector<ProjectHistoryEntry> result;
	for (const ProjectHistoryEntry &entry : sorted) {
		const QString fileName = QFileInfo(entry.path).fileName();
		if (fileName.contains(needle, Qt::CaseInsensitive)
			|| entry.path.contains(needle, Qt::CaseInsensitive))
			result.append(entry);
	}
	return result;
}

void removeRecentProject(QVector<ProjectHistoryEntry> &entries, const QString &path) {
	const QString canonical = canonicalHistoryPath(path);
	for (int i = entries.size() - 1; i >= 0; --i) {
		if (canonicalHistoryPath(entries.at(i).path) == canonical)
			entries.removeAt(i);
	}
}

} // namespace project
} // namespace svedit
