#include "resources/AppIcon.h"

#include "resources/ResourcePaths.h"

#include <QDir>
#include <QFileInfo>

namespace svedit {

namespace {

const int kIconSizes[] = {16, 24, 32, 48, 64, 128, 256, 512};

} // namespace

QString AppIcon::file(int size) {
	const QString root = ResourcePaths::root();
	if (root.isEmpty() || size <= 0)
		return QString();
	const QString path = QDir(root).filePath(
		QStringLiteral("icons/svedit-%1.png").arg(size));
	return QFileInfo::exists(path) ? path : QString();
}

QIcon AppIcon::icon() {
	QIcon result;
	for (int size : kIconSizes) {
		const QString path = file(size);
		if (!path.isEmpty())
			result.addFile(path);
	}
	return result;
}

} // namespace svedit
