#include "compat/StateDirectory.h"
#include "resources/UserFonts.h"

#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QSet>
#include <QStandardPaths>

namespace svedit {

namespace {

QStringList g_families;
QSet<QString> g_registeredFiles;
bool g_scanned = false;

bool isFontFile(const QFileInfo &info) {
	const QString suffix = info.suffix().toLower();
	return suffix == QLatin1String("ttf") || suffix == QLatin1String("otf")
		|| suffix == QLatin1String("ttc");
}

} // namespace

QString UserFonts::fontDirectory() {
	const QString override = qEnvironmentVariable("SVEDIT_FONT_DIR").trimmed();
	QString path = override;
#ifdef Q_OS_WIN
	if (path.isEmpty())
		path = QDir(stateDirectoryOverride()).filePath(QStringLiteral("fonts"));
#endif
	if (path.isEmpty()) {
		const QString data = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
		path = QDir(data).filePath(QStringLiteral("svedit/fonts"));
	}
	const QDir dir(path);
	if (!dir.exists())
		QDir().mkpath(dir.absolutePath());
	return dir.absolutePath();
}

QStringList UserFonts::rescan() {
	g_scanned = true;
	const QDir dir(fontDirectory());
	const QFileInfoList files = dir.entryInfoList(QDir::Files | QDir::Readable, QDir::Name);
	for (const QFileInfo &info : files) {
		if (!isFontFile(info))
			continue;
		const QString path = info.canonicalFilePath();
		if (path.isEmpty() || g_registeredFiles.contains(path))
			continue;
		const int id = QFontDatabase::addApplicationFont(path);
		if (id < 0)
			continue;
		g_registeredFiles.insert(path);
		for (const QString &family : QFontDatabase::applicationFontFamilies(id)) {
			if (!family.isEmpty() && !g_families.contains(family))
				g_families.append(family);
		}
	}
	g_families.sort(Qt::CaseInsensitive);
	return g_families;
}

QStringList UserFonts::families() {
	if (!g_scanned)
		return rescan();
	return g_families;
}

} // namespace svedit
