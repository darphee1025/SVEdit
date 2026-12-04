#include "settings/RecentFiles.h"

#include "project/ProjectHistory.h"

#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace svedit {
namespace recent_files {

void recordRecentFile(QVector<RecentFileEntry> &entries, const QString &path,
	qint64 nowMs, int maxEntries) {
	const QString canonical = project::canonicalHistoryPath(path);
	if (canonical.isEmpty() || maxEntries <= 0 || !QFileInfo(canonical).isFile())
		return;
	for (int i = entries.size() - 1; i >= 0; --i) {
		if (project::canonicalHistoryPath(entries.at(i).path) == canonical)
			entries.removeAt(i);
	}
	RecentFileEntry entry;
	entry.path = canonical;
	entry.lastOpenedMs = nowMs > 0 ? nowMs : 1;
	entries.prepend(entry);
	entries = sanitizeRecentFiles(entries, maxEntries);
}

QVector<RecentFileEntry> sanitizeRecentFiles(const QVector<RecentFileEntry> &input,
	int maxEntries) {
	QVector<RecentFileEntry> result;
	QSet<QString> seen;
	for (const RecentFileEntry &source : input) {
		const QString canonical = project::canonicalHistoryPath(source.path);
		if (canonical.isEmpty() || seen.contains(canonical))
			continue;
		seen.insert(canonical);
		RecentFileEntry entry = source;
		entry.path = canonical;
		result.append(entry);
	}
	std::stable_sort(result.begin(), result.end(), [](const RecentFileEntry &a,
		const RecentFileEntry &b) {
		if (a.lastOpenedMs != b.lastOpenedMs)
			return a.lastOpenedMs > b.lastOpenedMs;
		return a.path.compare(b.path, Qt::CaseInsensitive) < 0;
	});
	if (maxEntries > 0 && result.size() > maxEntries)
		result.resize(maxEntries);
	return result;
}

QVector<RecentFileEntry> topRecentFiles(const QVector<RecentFileEntry> &entries, int count) {
	QVector<RecentFileEntry> result = sanitizeRecentFiles(entries, 0);
	if (count > 0 && result.size() > count)
		result.resize(count);
	return result;
}

QVector<RecentFileEntry> existingRecentFiles(const QVector<RecentFileEntry> &entries,
	int maxEntries) {
	QVector<RecentFileEntry> result;
	const QVector<RecentFileEntry> sorted = sanitizeRecentFiles(entries, 0);
	for (const RecentFileEntry &entry : sorted) {
		if (!QFileInfo(entry.path).isFile())
			continue;
		result.append(entry);
		if (maxEntries > 0 && result.size() >= maxEntries)
			break;
	}
	return result;
}

void removeRecentFile(QVector<RecentFileEntry> &entries, const QString &path) {
	const QString canonical = project::canonicalHistoryPath(path);
	for (int i = entries.size() - 1; i >= 0; --i) {
		if (project::canonicalHistoryPath(entries.at(i).path) == canonical)
			entries.removeAt(i);
	}
}

} // namespace recent_files
} // namespace svedit
