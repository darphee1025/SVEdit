#include "issues/IssueStore.h"

#include <QFileInfo>

#include <algorithm>

namespace svedit::issues {

namespace {

QString fileKey(const QString &path) {
	if (path.isEmpty())
		return QString();
	return QFileInfo(path).absoluteFilePath();
}

} // namespace

void IssueStore::setLive(const QString &file, const QSet<QString> &origins,
	const QVector<Issue> &issues) {
	const QString key = fileKey(file);
	if (key.isEmpty())
		return;
	LiveEntry entry;
	entry.origins = origins;
	entry.issues = issues;
	m_live.insert(key, entry);
}

void IssueStore::replaceLive(const QHash<QString, LiveEntry> &entries) {
	m_live.clear();
	for (auto it = entries.constBegin(); it != entries.constEnd(); ++it) {
		const QString key = fileKey(it.key());
		if (!key.isEmpty())
			m_live.insert(key, it.value());
	}
}

void IssueStore::removeLive(const QString &file) {
	const QString key = fileKey(file);
	if (!key.isEmpty())
		m_live.remove(key);
}

void IssueStore::clearLive() {
	m_live.clear();
}

void IssueStore::setProject(const QVector<Issue> &issues) {
	m_projectByFile.clear();
	m_projectWithoutFile.clear();
	for (const Issue &issue : issues) {
		const QString key = fileKey(issue.file);
		if (key.isEmpty())
			m_projectWithoutFile.append(issue);
		else
			m_projectByFile[key].append(issue);
	}
}

void IssueStore::clearProject() {
	m_projectByFile.clear();
	m_projectWithoutFile.clear();
}

void IssueStore::clear() {
	clearLive();
	clearProject();
}

QVector<Issue> IssueStore::issues() const {
	QVector<Issue> merged;
	merged.reserve(m_projectWithoutFile.size());
	merged += m_projectWithoutFile;
	for (auto it = m_projectByFile.constBegin(); it != m_projectByFile.constEnd(); ++it) {
		const auto live = m_live.constFind(it.key());
		const bool hasLive = live != m_live.constEnd();
		for (const Issue &issue : it.value()) {
			if (hasLive && live->origins.contains(issue.origin))
				continue;
			merged.append(issue);
		}
	}
	for (const LiveEntry &live : m_live)
		merged += live.issues;
	std::sort(merged.begin(), merged.end(), issueLessThan);
	return merged;
}

} // namespace svedit::issues
