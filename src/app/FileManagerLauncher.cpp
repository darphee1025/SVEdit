#include <QDesktopServices>
#include <QUrl>
#include "app/FileManagerLauncher.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>

namespace svedit::filemanager {
namespace {

QString resolveProgram(const QString &name) {
	const QString trimmed = name.trimmed();
	if (trimmed.isEmpty())
		return QString();
	if (trimmed.contains(QLatin1Char('/'))) {
		const QFileInfo info(trimmed);
		return info.isFile() && info.isExecutable() ? info.absoluteFilePath() : QString();
	}
	return QStandardPaths::findExecutable(trimmed);
}

QStringList desktopOrder() {
	const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
	QStringList order;
	if (desktop.contains(QLatin1String("deepin")) || desktop.contains(QLatin1String("dde")))
		order << QStringLiteral("dde-file-manager") << QStringLiteral("dolphin");
	else if (desktop.contains(QLatin1String("kde")))
		order << QStringLiteral("dolphin");
	else if (desktop.contains(QLatin1String("gnome")) || desktop.contains(QLatin1String("unity")))
		order << QStringLiteral("nautilus") << QStringLiteral("nemo");
	else if (desktop.contains(QLatin1String("xfce")))
		order << QStringLiteral("thunar");
	else if (desktop.contains(QLatin1String("mate")))
		order << QStringLiteral("caja") << QStringLiteral("mate-session");
	else if (desktop.contains(QLatin1String("lxqt")))
		order << QStringLiteral("pcmanfm-qt");
	else if (desktop.contains(QLatin1String("lxde")))
		order << QStringLiteral("pcmanfm");
	return order;
}

/// xdg-mime 查默认应用；最多等 300ms，查不到就交给后面的候选。
QString defaultDesktopFile() {
	const QString tool = QStandardPaths::findExecutable(QStringLiteral("xdg-mime"));
	if (tool.isEmpty())
		return QString();
	QProcess process;
	process.start(tool, { QStringLiteral("query"), QStringLiteral("default"),
		QStringLiteral("inode/directory") });
	if (!process.waitForStarted(300) || !process.waitForFinished(300))
		return QString();
	return QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
}

QStringList desktopSearchDirs() {
	QStringList dirs;
	const QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
	if (!dataHome.isEmpty())
		dirs << QDir(dataHome).filePath(QStringLiteral("applications"));
	const QString dataDirs = qEnvironmentVariable("XDG_DATA_DIRS");
	for (const QString &entry : dataDirs.split(QLatin1Char(':'), Qt::SkipEmptyParts))
		dirs << QDir(entry).filePath(QStringLiteral("applications"));
	dirs << QDir(QStringLiteral("/usr/share/applications")).path()
		<< QDir(QStringLiteral("/usr/local/share/applications")).path();
	return dirs;
}

/// 读取 .desktop 的 Exec 行；返回空表示没找到或没有可执行字段。
QString desktopExecLine(const QString &desktopFile) {
	if (desktopFile.isEmpty())
		return QString();
	QString fileName = desktopFile;
	if (!fileName.endsWith(QLatin1String(".desktop")))
		fileName += QStringLiteral(".desktop");
	for (const QString &dir : desktopSearchDirs()) {
		QFile file(QDir(dir).filePath(fileName));
		if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
			continue;
		QTextStream in(&file);
		bool inDesktopEntry = false;
		while (!in.atEnd()) {
			const QString line = in.readLine().trimmed();
			if (line.startsWith(QLatin1Char('['))) {
				inDesktopEntry = line == QLatin1String("[Desktop Entry]");
				continue;
			}
			if (!inDesktopEntry)
				continue;
			if (line.startsWith(QLatin1String("Hidden=true"))
				|| line.startsWith(QLatin1String("NoDisplay=true")))
				return QString();
			if (line.startsWith(QLatin1String("Exec=")))
				return line.mid(int(qstrlen("Exec=")));
		}
		return QString();
	}
	return QString();
}

/// 把 Exec 行拆成程序与固定参数（只处理 .desktop 允许的转义与引号）。
QStringList execArguments(const QString &exec, QString *program) {
	QStringList out;
	QString current;
	QChar quote;
	bool escaped = false;
	for (int i = 0; i < exec.size(); ++i) {
		const QChar ch = exec.at(i);
		if (escaped) {
			current.append(ch);
			escaped = false;
			continue;
		}
		if (!quote.isNull()) {
			if (ch == quote)
				quote = QChar();
			else
				current.append(ch);
			continue;
		}
		if (ch == QLatin1Char('\\')) {
			escaped = true;
			continue;
		}
		if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
			quote = ch;
			continue;
		}
		if (ch.isSpace()) {
			if (!current.isEmpty()) {
				out << current;
				current.clear();
			}
			continue;
		}
		current.append(ch);
	}
	if (!current.isEmpty())
		out << current;
	if (out.isEmpty())
		return {};
	*program = out.takeFirst();
	return out;
}

} // namespace

QString stripDesktopFieldCodes(const QString &exec) {
	QString out;
	for (int i = 0; i < exec.size(); ++i) {
		const QChar ch = exec.at(i);
		if (ch == QLatin1Char('%') && i + 1 < exec.size()) {
			static const QSet<QChar> codes{QLatin1Char('f'), QLatin1Char('F'),
				QLatin1Char('u'), QLatin1Char('U'), QLatin1Char('d'), QLatin1Char('D'),
				QLatin1Char('n'), QLatin1Char('N'), QLatin1Char('i'), QLatin1Char('c'),
				QLatin1Char('k'), QLatin1Char('v'), QLatin1Char('m')};
			const QChar next = exec.at(i + 1);
			if (codes.contains(next)) {
				++i;
				continue;
			}
			if (next == QLatin1Char('%')) {
				out += QLatin1Char('%');
				++i;
				continue;
			}
		}
		out += ch;
	}
	while (out.endsWith(QLatin1Char(' ')) || out.endsWith(QLatin1Char('\t')))
		out.chop(1);
	return out;
}

QStringList argumentsFor(const QString &program, const QString &directory) {
	const QString base = QFileInfo(program).fileName().toLower();
	// 统一把目录作为位置参数传入；这些程序都不需要 shell 拼接。
	if (base.startsWith(QLatin1String("dde-file-manager")))
		return { QStringLiteral("-n"), directory };
	if (base.startsWith(QLatin1String("nautilus")))
		return { directory };
	if (base == QLatin1String("xdg-open"))
		return { directory };
	return { directory };
}

QVector<LaunchSpec> buildCandidates(const QString &directory, QStringList *notes) {
	QVector<LaunchSpec> candidates;
	QSet<QString> seen;
	auto add = [&](const QString &name, const QStringList &extraArgs = {}) {
		const QString program = resolveProgram(name);
		if (program.isEmpty())
			return;
		const QString canonical = QFileInfo(program).canonicalFilePath();
		const QString key = canonical.isEmpty() ? program : canonical;
		if (seen.contains(key))
			return;
		seen.insert(key);
		candidates.append({ program, extraArgs + argumentsFor(program, directory) });
	};

	const QString overrideName = qEnvironmentVariable("SVEDIT_FILE_MANAGER").trimmed();
	if (!overrideName.isEmpty()) {
		if (overrideName.endsWith(QLatin1String(".desktop"))) {
			const QString exec = stripDesktopFieldCodes(desktopExecLine(overrideName));
			QString program;
			const QStringList extra = execArguments(exec, &program);
			if (!program.isEmpty())
				add(program, extra);
		}
		if (seen.isEmpty()) {
			if (resolveProgram(overrideName).isEmpty() && notes)
				*notes << QStringLiteral("SVEDIT_FILE_MANAGER 不可执行：%1").arg(overrideName);
			add(overrideName);
		}
	}

#ifdef Q_OS_MACOS
	add(QStringLiteral("/usr/bin/open"));
#endif
	const QString defaultDesktop = defaultDesktopFile();
	if (!defaultDesktop.isEmpty()) {
		const QString exec = stripDesktopFieldCodes(desktopExecLine(defaultDesktop));
		QString program;
		const QStringList extra = execArguments(exec, &program);
		if (!program.isEmpty())
			add(program, extra);
	}

	for (const QString &name : desktopOrder())
		add(name);
	for (const QString &name : { QStringLiteral("dolphin"), QStringLiteral("nautilus"),
		QStringLiteral("nemo"), QStringLiteral("caja"), QStringLiteral("thunar"),
		QStringLiteral("pcmanfm-qt"), QStringLiteral("pcmanfm"),
		QStringLiteral("dde-file-manager"), QStringLiteral("konqueror") })
		add(name);
	add(QStringLiteral("xdg-open"));
	return candidates;
}

bool reveal(const QString &directory, const QString &targetPath, QStringList *notes) {
	Q_UNUSED(targetPath);
	if (directory.isEmpty() || !QFileInfo(directory).isDir()) {
		if (notes)
			*notes << QStringLiteral("目录不存在：%1").arg(directory);
		return false;
	}
#ifdef Q_OS_WIN
	return QDesktopServices::openUrl(QUrl::fromLocalFile(directory));
#else
	for (const LaunchSpec &spec : buildCandidates(directory, notes)) {
		if (QProcess::startDetached(spec.program, spec.arguments))
			return true;
		if (notes)
			*notes << QStringLiteral("无法启动 %1").arg(spec.program);
	}
	return false;
#endif
}

} // namespace svedit::filemanager
