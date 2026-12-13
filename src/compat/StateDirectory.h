#pragma once
#include <QCoreApplication>
#include <QDir>

namespace svedit {
inline QString stateDirectoryOverride() {
	const QString path = qEnvironmentVariable("SVEDIT_STATE_DIR");
#ifdef Q_OS_WIN
	if (path.isEmpty())
		return QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("data"));
#endif
	return path;
}
}
