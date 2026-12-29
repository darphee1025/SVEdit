#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#ifdef Q_OS_MACOS
#include <functional>
#include <QTemporaryDir>
#endif

namespace svedit::updates {

enum class Package { MacArm, Centos7, Deepin25, Deb, Windows, Unsupported };
struct Release {
	QString tag, notes, name, url, error;
	QByteArray sha256;
	qint64 size = 0;
	bool newer = false;
	bool available() const { return newer && error.isEmpty() && !sha256.isEmpty(); }
};

Package localPackage();
QString packageName(Package package, const QString &tag);
Release parseLatest(const QByteArray &json, const QString &current, Package package);
bool verifyFile(const QString &path, const Release &release);
QString entryPoint(Package package);
#ifdef Q_OS_MACOS
QString macInstallDirectory(const QString &runningDir, const QString &systemApps, const QString &userApps);
QString installMacApp(QTemporaryDir &stage, const std::function<bool(const QString &)> &start);
#endif
QString curlPath();
QStringList curlArguments(const QString &url, qint64 limit, bool metadata);

} // namespace svedit::updates
