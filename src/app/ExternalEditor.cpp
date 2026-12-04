#include "app/ExternalEditor.h"

#include <QFileInfo>
#include <QStandardPaths>

namespace svedit::external {

QString gvimProgram(const QString &configured) {
	const auto executable = [](const QString &value) {
		const QFileInfo info(value.trimmed());
		return info.isFile() && info.isExecutable() ? info.absoluteFilePath() : QString();
	};
	const QString env = qEnvironmentVariable("SVEDIT_GVIM").trimmed();
	if (!env.isEmpty())
		return executable(env);
	if (!configured.trimmed().isEmpty())
		return executable(configured);
	return QStandardPaths::findExecutable(QStringLiteral("gvim"));
}

QStringList gvimArguments(const QString &filePath, int oneBasedLine) {
	QStringList arguments{
		QStringLiteral("--servername"), QStringLiteral("SVEDIT"),
		QStringLiteral("--remote-tab-silent"),
	};
	if (oneBasedLine > 0)
		arguments << QStringLiteral("+%1").arg(oneBasedLine);
	arguments << filePath;
	return arguments;
}

} // namespace svedit::external
