#include "resources/SystemFonts.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHash>
#include <QRawFont>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace svedit::SystemFonts {
namespace {

QStringList overrideDirectories() {
	QStringList result;
	const QString value = qEnvironmentVariable("SVEDIT_SYSTEM_FONT_DIRS");
	if (value.trimmed().isEmpty())
		return result;
	for (const QString &part : value.split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
		const QString dir = QDir::cleanPath(part.trimmed());
		if (!dir.isEmpty())
			result.append(dir);
	}
	return result;
}

bool isFontExtension(const QString &path) {
	const QString suffix = QFileInfo(path).suffix().toLower();
	return suffix == QLatin1String("ttf") || suffix == QLatin1String("otf")
		|| suffix == QLatin1String("ttc");
}

bool looksMonospaced(const QString &path) {
	const QString name = QFileInfo(path).fileName().toLower();
	return name.contains(QLatin1String("mono")) || name.contains(QLatin1String("courier"));
}

QHash<QString, QStringList> filesByFamily(const QStringList &directories) {
	QHash<QString, QStringList> grouped;
	QSet<QString> seenFiles;
	for (const QString &directory : directories) {
		QDir root(directory);
		if (!root.exists())
			continue;
		QDirIterator it(directory, QDir::Files | QDir::Readable,
			QDirIterator::Subdirectories);
		while (it.hasNext()) {
			const QString path = it.next();
			if (!looksMonospaced(path) || !isFontExtension(path))
				continue;
			const QString canonical = QFileInfo(path).canonicalFilePath();
			const QString key = canonical.isEmpty() ? QFileInfo(path).absoluteFilePath() : canonical;
			if (seenFiles.contains(key))
				continue;
			seenFiles.insert(key);
			QRawFont raw(path, 12);
			if (!raw.isValid())
				continue;
			const QString family = raw.familyName().trimmed();
			if (family.isEmpty())
				continue;
			grouped[family].append(key);
		}
	}
	for (auto it = grouped.begin(); it != grouped.end(); ++it)
		std::sort(it.value().begin(), it.value().end());
	return grouped;
}

bool containsFamily(const QStringList &families, const QString &family) {
	for (const QString &item : families) {
		if (item.compare(family, Qt::CaseInsensitive) == 0)
			return true;
	}
	return false;
}

QStringList g_registeredFamilies;
bool g_attempted = false;

QStringList scanAndRegister(const QStringList &directories, bool force) {
	const QHash<QString, QStringList> grouped = filesByFamily(directories);
	QFontDatabase database;
	QStringList known = database.families();
	QStringList added;
	for (auto it = grouped.constBegin(); it != grouped.constEnd(); ++it) {
		const QString family = it.key();
		if (!force && containsFamily(known, family))
			continue;
		bool any = false;
		for (const QString &path : it.value()) {
			if (QFontDatabase::addApplicationFont(path) >= 0)
				any = true;
		}
		if (any) {
			added.append(family);
			known.append(family);
		}
	}
	std::sort(added.begin(), added.end(), [](const QString &a, const QString &b) {
		return a.compare(b, Qt::CaseInsensitive) < 0;
	});
	return added;
}

} // namespace

QStringList searchDirectories() {
	const QStringList overrides = overrideDirectories();
	if (!overrides.isEmpty())
		return overrides;

	QStringList dirs;
#ifdef Q_OS_MACOS
	dirs << QStringLiteral("/System/Library/Fonts") << QStringLiteral("/Library/Fonts")
		<< QDir::homePath() + QStringLiteral("/Library/Fonts");
#endif
	dirs << QStringLiteral("/usr/share/fonts") << QStringLiteral("/usr/local/share/fonts");
	const QString dataHome = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
	if (!dataHome.isEmpty())
		dirs << QDir(dataHome).filePath(QStringLiteral("fonts"));
	dirs << QDir::homePath() + QStringLiteral("/.fonts");

	QStringList existing;
	QSet<QString> seen;
	for (const QString &dir : dirs) {
		const QString clean = QDir::cleanPath(dir);
		if (!QFileInfo(clean).isDir() || seen.contains(clean))
			continue;
		seen.insert(clean);
		existing.append(clean);
	}
	return existing;
}

QStringList monoFontFiles() {
	const QHash<QString, QStringList> grouped = filesByFamily(searchDirectories());
	QStringList files;
	for (auto it = grouped.constBegin(); it != grouped.constEnd(); ++it)
		files.append(it.value());
	std::sort(files.begin(), files.end(), [](const QString &a, const QString &b) {
		return a.compare(b, Qt::CaseInsensitive) < 0;
	});
	return files;
}

QStringList registerMonoFonts() {
	const bool explicitDirectories = !overrideDirectories().isEmpty();
	if (!explicitDirectories && g_attempted)
		return g_registeredFamilies;

	const QStringList added = scanAndRegister(searchDirectories(), explicitDirectories);
	if (!explicitDirectories) {
		g_attempted = true;
		g_registeredFamilies = added;
	}
	return added;
}

void ensureFamilyRegistered(const QString &family) {
	if (family.isEmpty())
		return;
	QFontDatabase database;
	if (containsFamily(database.families(), family))
		return;
	registerMonoFonts();
}

} // namespace svedit::SystemFonts
