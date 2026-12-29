#include "resources/ResourcePaths.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QStringList>

namespace svedit {

namespace {

const char *kMonoFontFileName = "LXGWWenKaiMono-Medium.ttf";
const char *kAdditionalFontFileNames[] = {
	"SVEditLatinMono-Regular.ttf",
	"UbuntuMono-Regular.ttf",
	"UbuntuMono-Bold.ttf",
	"UbuntuMono-Italic.ttf",
	"UbuntuMono-BoldItalic.ttf",
};
// 正式词库优先；缺失时回退到原型词库，保证任何包都能用拼音（只是候选少）。
const char *kPinyinDictName = "data/pinyin_full.tsv";
const char *kElkBundleName = "elk/elk.bundled.js";
const char *kPinyinDictFallbackName = "data/pinyin_prototype.tsv";

QStringList candidateRoots() {
	QStringList roots;

	const QByteArray fromEnv = qgetenv("SVEDIT_RESOURCE_DIR");
	if (!fromEnv.isEmpty())
		roots << QString::fromLocal8Bit(fromEnv);

	const QDir appDir(QCoreApplication::applicationDirPath());
	roots << appDir.absolutePath();
	roots << appDir.filePath("resources");
#ifdef Q_OS_MACOS
	roots << appDir.absoluteFilePath("../Resources");
#else
	roots << appDir.absoluteFilePath("../resources");
#endif
	roots << appDir.absoluteFilePath("../share/svedit");

#ifdef SVEDIT_SOURCE_RESOURCE_DIR
	roots << QStringLiteral(SVEDIT_SOURCE_RESOURCE_DIR);
#endif

	roots.removeDuplicates();
	return roots;
}

bool looksLikeResourceRoot(const QString &path) {
	if (path.isEmpty())
		return false;
	const QDir dir(path);
	return dir.exists() && QFileInfo(dir.filePath(QStringLiteral("fonts"))).isDir();
}

} // namespace

QString ResourcePaths::root() {
	static QString cached;
	if (!cached.isEmpty())
		return cached;

	for (const QString &candidate : candidateRoots()) {
		const QDir dir(candidate);
		if (looksLikeResourceRoot(dir.absolutePath())) {
			cached = dir.absolutePath();
			return cached;
		}
	}
	return QString();
}

QString ResourcePaths::fontDirectory() {
	const QString r = root();
	return r.isEmpty() ? QString() : QDir(r).filePath(QStringLiteral("fonts"));
}

QString ResourcePaths::dataDirectory() {
	const QString r = root();
	return r.isEmpty() ? QString() : QDir(r).filePath(QStringLiteral("data"));
}

QString ResourcePaths::bundledMonoFontFile() {
	const QString dir = fontDirectory();
	if (dir.isEmpty())
		return QString();
	const QString path = QDir(dir).filePath(QString::fromLatin1(kMonoFontFileName));
	return QFileInfo::exists(path) ? path : QString();
}

QStringList ResourcePaths::bundledFontFiles() {
	const QString dir = fontDirectory();
	if (dir.isEmpty())
		return {};
	QStringList result;
	const QString defaultPath = QDir(dir).filePath(QString::fromLatin1(kMonoFontFileName));
	if (QFileInfo::exists(defaultPath))
		result.append(defaultPath);
	for (const char *name : kAdditionalFontFileNames) {
		const QString path = QDir(dir).filePath(QString::fromLatin1(name));
		if (QFileInfo::exists(path))
			result.append(path);
	}
	return result;
}

QString ResourcePaths::pinyinDictionaryFile() {
	const QString r = root();
	if (r.isEmpty())
		return QString();
	const QString path = QDir(r).filePath(QString::fromLatin1(kPinyinDictName));
	if (QFileInfo::exists(path))
		return path;
	const QString fallback = QDir(r).filePath(QString::fromLatin1(kPinyinDictFallbackName));
	return QFileInfo::exists(fallback) ? fallback : QString();
}

QString ResourcePaths::pinyinIndexFile() {
	const QString dictionary = pinyinDictionaryFile();
	if (dictionary.isEmpty())
		return QString();
	const QFileInfo info(dictionary);
	const QString adjacent = QDir(info.absolutePath()).filePath(info.completeBaseName() + QStringLiteral(".index"));
#ifdef SVEDIT_SOURCE_RESOURCE_DIR
	// 开发构建的缓存由 CMake 生成在 build/resources/data，不能把设置页操作指回源码目录。
	if (QDir::cleanPath(QFileInfo(dictionary).absolutePath())
		== QDir::cleanPath(QDir(QStringLiteral(SVEDIT_SOURCE_RESOURCE_DIR))
			.filePath(QStringLiteral("data")))) {
		return QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(
			QStringLiteral("../resources/data/") + info.completeBaseName() + QStringLiteral(".index"));
	}
#endif
	return adjacent;
}

QString ResourcePaths::pinyinIndexGeneratorFile() {
	const QString path = QDir(QCoreApplication::applicationDirPath())
		.filePath(QStringLiteral("svedit_pinyin_index"));
	return QFileInfo(path).isFile() ? path : QString();
}

QString ResourcePaths::elkBundleFile() {
	const QString r = root();
	if (r.isEmpty())
		return QString();
	const QString path = QDir(r).filePath(QString::fromLatin1(kElkBundleName));
	return QFileInfo::exists(path) ? path : QString();
}

QString ResourcePaths::usageGuideFile() {
	QStringList candidates;
	const QByteArray fromEnv = qgetenv("SVEDIT_USAGE_GUIDE_FILE");
	if (!fromEnv.isEmpty())
		candidates << QString::fromLocal8Bit(fromEnv);

#ifdef Q_OS_MACOS
	candidates << QDir(QCoreApplication::applicationDirPath())
		.absoluteFilePath(QStringLiteral("../Resources/usage-guide.html"));
#endif
#ifdef SVEDIT_GENERATED_RESOURCE_DIR
	candidates << QDir(QStringLiteral(SVEDIT_GENERATED_RESOURCE_DIR))
		.filePath(QStringLiteral("usage-guide.html"));
#endif

	for (const QString &candidate : candidateRoots()) {
#ifdef SVEDIT_SOURCE_RESOURCE_DIR
		// 源码 resources/ 只供其他随包资源开发回退；F1 禁止回退到旧的手工 HTML。
		if (QDir::cleanPath(candidate)
			== QDir::cleanPath(QStringLiteral(SVEDIT_SOURCE_RESOURCE_DIR))) {
			continue;
		}
#endif
		candidates << QDir(candidate).filePath(QStringLiteral("usage-guide.html"));
	}
	candidates.removeDuplicates();
	for (const QString &candidate : candidates) {
		const QFileInfo info(candidate);
		if (info.isFile())
			return info.absoluteFilePath();
	}
	return QString();
}

QString ResourcePaths::describeSearchOrder() {
	QStringList lines;
	const QString used = root();
	for (const QString &candidate : candidateRoots()) {
		const QDir dir(QDir::cleanPath(candidate));
		lines << (dir.absolutePath() == used ? QStringLiteral("[x] ") : QStringLiteral("[ ] "))
			+ dir.absolutePath();
	}
	return lines.join(QLatin1Char('\n'));
}

} // namespace svedit
