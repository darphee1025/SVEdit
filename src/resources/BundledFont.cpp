#include "resources/BundledFont.h"

#include "resources/ResourcePaths.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontInfo>
#include <QTextStream>

namespace svedit {

namespace {

QByteArray fileSha256(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return QByteArray();

	QCryptographicHash hash(QCryptographicHash::Sha256);
	if (!hash.addData(&file))
		return QByteArray();

	return hash.result().toHex();
}

} // namespace

const BundledFontReport &BundledFont::install() {
	static BundledFontReport report;
	static bool attempted = false;
	if (attempted)
		return report;
	attempted = true;

	report.path = ResourcePaths::bundledMonoFontFile();
	if (report.path.isEmpty()) {
		report.failureReason = QStringLiteral("随包字体文件缺失（未找到 resources/fonts/LXGWWenKaiMono-Medium.ttf）");
		return report;
	}

	const QFileInfo info(report.path);
	report.fileSizeBytes = info.size();

	const int id = QFontDatabase::addApplicationFont(report.path);
	if (id < 0) {
		report.failureReason = QStringLiteral("addApplicationFont 返回 %1，文件可能损坏或格式不支持").arg(id);
		return report;
	}

	report.registered = true;
	report.fontId = id;
	report.families = QFontDatabase::applicationFontFamilies(id);
	if (!report.families.isEmpty())
		report.chosenFamily = report.families.first();
	else
		report.failureReason = QStringLiteral("字体已注册但家族名为空");

	if (!report.chosenFamily.isEmpty()) {
		BundledFontEntry entry;
		entry.displayName = QStringLiteral("霞鹜文楷等宽");
		entry.family = report.chosenFamily;
		entry.path = report.path;
		entry.defaultFont = true;
		report.entries.append(entry);
	}

	// 附加随包字体：每个文件都注册，族名去重后提供给设置页选择。
	for (const QString &fontPath : ResourcePaths::bundledFontFiles()) {
		if (fontPath == report.path)
			continue;
		const int extraId = QFontDatabase::addApplicationFont(fontPath);
		if (extraId < 0) {
			report.additionalFailures.append(QStringLiteral("%1（addApplicationFont 返回 %2）")
				.arg(QFileInfo(fontPath).fileName()).arg(extraId));
			continue;
		}
		const QStringList extraFamilies = QFontDatabase::applicationFontFamilies(extraId);
		for (const QString &family : extraFamilies) {
			bool alreadyListed = false;
			for (const BundledFontEntry &entry : report.entries) {
				if (entry.family.compare(family, Qt::CaseInsensitive) == 0) {
					alreadyListed = true;
					break;
				}
			}
			if (alreadyListed)
				continue;
			const QString base = QFileInfo(fontPath).completeBaseName();
			const QString display = base.startsWith(QLatin1String("UbuntuMono"))
				? QStringLiteral("Ubuntu Mono") : family;
			BundledFontEntry entry;
			entry.displayName = display;
			entry.family = family;
			entry.path = fontPath;
			report.entries.append(entry);
		}
	}

	return report;
}

bool BundledFont::isAvailable() {
	return install().registered;
}

QFont BundledFont::codeFont(qreal pointSize) {
	const BundledFontReport &report = install();

	QFont font;
	if (report.registered && !report.chosenFamily.isEmpty()) {
		font.setFamily(report.chosenFamily);
	} else {
		font.setFamilies({QStringLiteral("Monospace"), QStringLiteral("DejaVu Sans Mono"),
			QStringLiteral("Liberation Mono")});
	}

	font.setPointSizeF(pointSize);
	font.setFixedPitch(true);
	font.setStyleStrategy(QFont::PreferAntialias);
	font.setKerning(false);
	return font;
}

QString BundledFont::resolvedFamily(qreal pointSize) {
	return QFontInfo(codeFont(pointSize)).family();
}

QString BundledFont::diagnosticsText(qreal pointSize) {
	const BundledFontReport &report = install();
	QStringList lines;

	lines << QStringLiteral("资源搜索顺序（[x] 为实际命中目录）:");
	lines << ResourcePaths::describeSearchOrder();
	lines << QString();
	lines << QStringLiteral("字体文件: %1").arg(report.path.isEmpty() ? QStringLiteral("(未找到)") : report.path);
	lines << QStringLiteral("文件大小: %1 字节").arg(report.fileSizeBytes);
	lines << QStringLiteral("SHA-256: %1").arg(QString::fromLatin1(fileSha256(report.path)));
	lines << QStringLiteral("注册结果: %1 (fontId=%2)").arg(report.registered ? QStringLiteral("成功") : QStringLiteral("失败")).arg(report.fontId);
	if (!report.failureReason.isEmpty())
		lines << QStringLiteral("失败原因: %1").arg(report.failureReason);
	lines << QStringLiteral("字体内家族: %1").arg(report.families.join(QStringLiteral(", ")));
	lines << QStringLiteral("选用家族: %1").arg(report.chosenFamily);
	lines << QStringLiteral("解析家族(QFontInfo): %1").arg(resolvedFamily(pointSize));
	lines << QStringLiteral("全部随包字体:");
	for (const BundledFontEntry &entry : report.entries) {
		lines << QStringLiteral("  %1%2 → %3 (%4)")
			.arg(entry.defaultFont ? QStringLiteral("[默认] ") : QString(),
				entry.displayName, entry.family, QFileInfo(entry.path).fileName());
	}
	for (const QString &failure : report.additionalFailures)
		lines << QStringLiteral("附加字体失败: %1").arg(failure);
	lines << QStringLiteral("注: 仅家族名一致不足以证明使用了随包文件，需在未安装该字体的环境对照。");

	return lines.join(QLatin1Char('\n'));
}

} // namespace svedit
