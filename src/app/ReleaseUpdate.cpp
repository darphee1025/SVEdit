#include "app/ReleaseUpdate.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSysInfo>
#ifdef Q_OS_MACOS
#include <QProcess>
#include <QTemporaryDir>
#include <stdio.h>
#endif

namespace svedit::updates {

Package localPackage() {
	const auto arch = QSysInfo::buildCpuArchitecture();
#ifdef Q_OS_MACOS
	if (arch == "arm64") return Package::MacArm;
#elif defined(Q_OS_WIN)
	if (arch == "x86_64") return Package::Windows;
#elif defined(Q_OS_LINUX)
	if (arch == "x86_64") {
		if (QCoreApplication::applicationDirPath() == "/usr/lib/svedit/bin")
			return Package::Deb;
		// Qt5 便携包可在多个发行版运行。按当前包基线匹配，不按宿主切换。
		if (QT_VERSION < QT_VERSION_CHECK(6, 0, 0)) return Package::Centos7;
		if (QSysInfo::productType() == "deepin" && QSysInfo::productVersion().section('.', 0, 0) == "25")
			return Package::Deepin25;
	}
#endif
	return Package::Unsupported;
}

QString packageName(Package package, const QString &tag) {
	switch (package) {
	case Package::MacArm: return "SVEdit-" + tag + "-macOS-arm64.zip";
	case Package::Centos7: return "svedit-centos7-" + tag + ".tar.gz";
	case Package::Deepin25: return "svedit-deepin25-" + tag + ".tar.gz";
	case Package::Deb: return "svedit-deepin25-" + tag + ".deb";
	case Package::Windows: return "SVEdit-Windows-x64-" + tag + ".zip";
	default: return {};
	}
}

QString entryPoint(Package package) {
	switch (package) {
	case Package::MacArm: return "SVEdit.app/Contents/MacOS/SVEdit";
	case Package::Centos7: return "svedit-centos7/svedit";
	case Package::Deepin25: return "svedit-deepin25/svedit";
	case Package::Windows: return "SVEdit/SVEdit.exe";
	default: return {};
	}
}

static qint64 versionKey(const QString &tag) {
	static const QRegularExpression pattern(R"(^v([0-9]{6})\.([0-9]{1,8})\z)");
	const auto m = pattern.match(tag);
	if (!m.hasMatch() || !QDate::fromString("20" + m.captured(1), "yyyyMMdd").isValid())
		return -1;
	return m.captured(1).toLongLong() * 100000000 + m.captured(2).toLongLong();
}

Release parseLatest(const QByteArray &json, const QString &current, Package package) {
	Release r;
	const auto obj = QJsonDocument::fromJson(json).object();
	r.tag = obj.value("tag_name").toString();
	if (obj.value("draft").toBool(true) || obj.value("prerelease").toBool(true)
		|| obj.value("published_at").toString().isEmpty() || versionKey(r.tag) < 0
		|| !obj.value("assets").isArray()) {
		r.tag.clear();
		r.error = "GitHub 返回的正式发布信息无效。";
		return r;
	}
	r.notes = obj.value("body").toString();
	if (versionKey(current) < 0) {
		r.error = "当前为未标记的开发版本，无法比较版本。";
		return r;
	}
	r.newer = versionKey(r.tag) > versionKey(current);
	if (!r.newer) return r;
	r.name = packageName(package, r.tag);
	if (r.name.isEmpty()) {
		r.error = "当前平台或安装方式暂不支持自动更新。";
		return r;
	}
	const QString expected = "https://github.com/darphee1025/SVEdit/releases/download/" + r.tag + "/" + r.name;
	r.error = "该版本未发布适用的安装包：" + r.name;
	for (const auto &value : obj.value("assets").toArray()) {
		const auto asset = value.toObject();
		if (asset.value("name").toString() != r.name) continue;
		const QString digest = asset.value("digest").toString();
		const double size = asset.value("size").toDouble();
		if (!r.url.isEmpty() || asset.value("state").toString() != "uploaded"
			|| asset.value("browser_download_url").toString() != expected
			|| size < 1 || size > 1024 * 1024 * 1024 || size != qint64(size)
			|| !QRegularExpression(R"(^sha256:[0-9a-fA-F]{64}\z)").match(digest).hasMatch()) {
			r.error = "附件重复或来源、大小、SHA-256 信息无效，已停止更新。";
			return r;
		}
		r.size = qint64(size);
		r.sha256 = QByteArray::fromHex(digest.mid(7).toLatin1());
		r.url = expected;
		r.error.clear();
	}
	return r;
}

bool verifyFile(const QString &path, const Release &r) {
	QFile file(path);
	if (!r.available() || !file.open(QIODevice::ReadOnly) || file.size() != r.size)
		return false;
	QCryptographicHash hash(QCryptographicHash::Sha256);
	return hash.addData(&file) && hash.result() == r.sha256;
}

#ifdef Q_OS_MACOS
QString macInstallDirectory(const QString &runningDir, const QString &systemApps, const QString &userApps) {
	// 已安装到个人应用目录的继续原位更新。旧版带日期目录、下载目录和磁盘映像
	// 均不是安装目标，也不从这里删除用户的旧副本。
	const auto userExeDir = QDir(userApps).filePath("SVEdit.app/Contents/MacOS");
	if (QDir::cleanPath(runningDir) == userExeDir)
		return userApps;
	if (QFileInfo::exists(QDir(systemApps).filePath("SVEdit.app")))
		return systemApps;
	if (QFileInfo::exists(QDir(userApps).filePath("SVEdit.app")))
		return userApps;
	return QFileInfo(systemApps).isWritable() ? systemApps : userApps;
}

static bool isMacApp(const QString &path) {
	const QFileInfo bundle(path);
	const QFileInfo exe(path + "/Contents/MacOS/SVEdit");
	const QFileInfo info(path + "/Contents/Info.plist");
	if (bundle.isSymLink() || !bundle.isDir() || !exe.isFile() || !exe.isExecutable()
			|| !info.isFile() || info.isSymLink() || exe.isSymLink()
			|| exe.canonicalFilePath() != bundle.canonicalFilePath() + "/Contents/MacOS/SVEdit"
			|| info.canonicalFilePath() != bundle.canonicalFilePath() + "/Contents/Info.plist")
		return false;
	QProcess readId;
	readId.start("/usr/bin/plutil", {"-extract", "CFBundleIdentifier", "raw", info.filePath()});
	return readId.waitForFinished(3000) && readId.exitStatus() == QProcess::NormalExit
		&& readId.exitCode() == 0 && readId.readAllStandardOutput().trimmed() == "org.svedit.editor";
}

QString installMacApp(QTemporaryDir &stage, const std::function<bool(const QString &)> &start) {
	if (!stage.isValid())
		return "更新临时目录不可用。";
	const auto incoming = stage.filePath("SVEdit.app");
	const auto target = QFileInfo(stage.path()).absoluteDir().filePath("SVEdit.app");
	if (!isMacApp(incoming))
		return "新版应用标识或启动程序不正确，已取消安装。";
	const QFileInfo existing(target);
	const bool replace = existing.exists();
	if (existing.isSymLink() || (replace && !isMacApp(target)))
		return "目标不是可替换的 SVEdit 应用，已保留原文件：" + target;
	// 同一卷内原子交换，旧版留在临时目录，启动失败时再换回。
	const auto src = QFile::encodeName(incoming);
	const auto dst = QFile::encodeName(target);
	const unsigned int mode = replace ? RENAME_SWAP : RENAME_EXCL;
	if (renamex_np(src.constData(), dst.constData(), mode) != 0)
		return "无法安装到 " + target + "，请检查应用目录权限。";
	if (start(target + "/Contents/MacOS/SVEdit"))
		return {};
	if (renamex_np(dst.constData(), src.constData(), mode) == 0)
		return "无法启动新版，已恢复更新前的状态。";
	stage.setAutoRemove(false);
	return "新版启动失败且无法自动回退，已保留更新目录：" + stage.path();
}
#endif

QString curlPath() {
#ifdef Q_OS_WIN
	return QDir(qEnvironmentVariable("SystemRoot")).filePath("System32/curl.exe");
#else
	return "/usr/bin/curl";
#endif
}

QStringList curlArguments(const QString &url, qint64 limit, bool metadata) {
	return {"-q", "--silent", "--show-error", "--fail", "--location", "--max-redirs", "5",
		"--proto", "=https", "--proto-redir", "=https", "--connect-timeout", "12",
		"--max-time", metadata ? "30" : "1800", "--max-filesize", QString::number(limit),
		"--user-agent", "SVEdit-Update", "--url", url};
}

} // namespace svedit::updates
