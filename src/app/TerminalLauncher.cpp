#include "app/TerminalLauncher.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QTextStream>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace svedit::terminal {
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

/// 单引号安全包裹；内部单引号按 sh 规则切成 '\'' 再拼回。
QString shellQuote(const QString &value) {
	QString out = QStringLiteral("'");
	for (const QChar ch : value) {
		if (ch == QLatin1Char('\''))
			out += QLatin1String("'\\''");
		else
			out += ch;
	}
	out += QLatin1Char('\'');
	return out;
}

bool isEnvName(const QString &name) {
	static const QRegularExpression pattern(
		QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
	return pattern.match(name).hasMatch();
}

/// 生成临时 sh 启动脚本：cd 到目录 → 导出变量 → exec 登录 shell 或指定命令。
/// 变量由 sh 导出后被 csh/tcsh/bash 一并继承，因此不需要按 shell 类型写 setenv。
QString writeLauncherScript(const QString &directory, const QMap<QString, QString> &extraEnv,
	const QStringList &initialCommand) {
	const QString dir = QDir(QDir::tempPath()).filePath(
		QStringLiteral("svedit-terminal-%1").arg(QCoreApplication::applicationPid()));
	QDir().mkpath(dir);
	static int counter = 0;
	const QString path = QDir(dir).filePath(QStringLiteral("open-%1.sh").arg(++counter));
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return QString();
	QTextStream out(&file);
	out << "#!/bin/sh\ncd " << shellQuote(directory) << " || exit 1\n";
	for (auto it = extraEnv.constBegin(); it != extraEnv.constEnd(); ++it) {
		if (!isEnvName(it.key()))
			continue;
		out << "export " << it.key() << "=" << shellQuote(it.value()) << "\n";
	}
	if (initialCommand.isEmpty()) {
		out << "exec \"${SHELL:-sh}\"\n";
	} else {
		out << "exec";
		for (const QString &argument : initialCommand)
			out << ' ' << shellQuote(argument);
		out << "\n";
	}
	out.flush();
	file.close();
	if (!file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner
		| QFileDevice::ExeOwner | QFileDevice::ReadGroup | QFileDevice::ExeGroup))
		return QString();
	return path;
}

QStringList genericArguments(const QString &directory,
	const QStringList &initialCommand = QStringList()) {
	// 目录作为位置参数传入，不拼进 shell 脚本，避免引号/空格注入。
	if (initialCommand.isEmpty()) {
		return { QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"),
			QStringLiteral("cd \"$1\" && exec \"$SHELL\""), QStringLiteral("sh"), directory };
	}
	QString command = QStringLiteral("cd \"$1\" && shift && exec");
	for (const QString &argument : initialCommand)
		command += QLatin1Char(' ') + shellQuote(argument);
	return { QStringLiteral("-e"), QStringLiteral("sh"), QStringLiteral("-c"),
		command, QStringLiteral("sh"), directory };
}

QStringList argumentsFor(const QString &program, const QString &directory,
	const QString &script, const QStringList &initialCommand) {
#ifdef Q_OS_MACOS
	if (program == QStringLiteral("/usr/bin/open"))
		return { QStringLiteral("-a"), QStringLiteral("Terminal"), script.isEmpty() ? directory : script };
#endif
	if (script.isEmpty() && !initialCommand.isEmpty())
		return genericArguments(directory, initialCommand);
	const QString base = QFileInfo(program).fileName().toLower();
	if (base.startsWith(QLatin1String("deepin-terminal")))
		return script.isEmpty() ? QStringList{ QStringLiteral("-w"), directory }
			: QStringList{ QStringLiteral("-w"), directory, QStringLiteral("-e"), script };
	if (base.startsWith(QLatin1String("gnome-terminal"))) {
		QStringList args{ QStringLiteral("--working-directory=") + directory };
		if (!script.isEmpty())
			args << QStringLiteral("--") << script;
		return args;
	}
	if (base.startsWith(QLatin1String("konsole"))) {
		QStringList args{ QStringLiteral("--workdir"), directory };
		if (!script.isEmpty())
			args << QStringLiteral("-e") << script;
		return args;
	}
	if (base.startsWith(QLatin1String("xfce4-terminal"))
		|| base.startsWith(QLatin1String("mate-terminal"))
		|| base.startsWith(QLatin1String("lxterminal"))) {
		QStringList args{ QStringLiteral("--working-directory=") + directory };
		if (!script.isEmpty())
			args << QStringLiteral("--command=") + script;
		return args;
	}
	if (base.startsWith(QLatin1String("qterminal")))
		return script.isEmpty() ? QStringList{ QStringLiteral("-w"), directory }
			: QStringList{ QStringLiteral("-w"), directory, QStringLiteral("-e"), script };
	if (base == QLatin1String("kitty")) {
		QStringList args{ QStringLiteral("--directory"), directory };
		if (!script.isEmpty())
			args << script;
		return args;
	}
	if (base == QLatin1String("alacritty"))
		return script.isEmpty()
			? QStringList{ QStringLiteral("--working-directory"), directory }
			: QStringList{ QStringLiteral("--working-directory"), directory,
				QStringLiteral("-e"), script };
	if (base == QLatin1String("wezterm")) {
		QStringList args{ QStringLiteral("start"), QStringLiteral("--cwd"), directory };
		if (!script.isEmpty())
			args << script;
		return args;
	}
	if (base.startsWith(QLatin1String("urxvt")) || base.startsWith(QLatin1String("rxvt")))
		return script.isEmpty() ? QStringList{ QStringLiteral("-cd"), directory }
			: QStringList{ QStringLiteral("-cd"), directory, QStringLiteral("-e"), script };
	if (!script.isEmpty())
		return { QStringLiteral("-e"), script };
	return genericArguments(directory);
}

QStringList desktopOrder() {
	QStringList order;
	const QString desktop = qEnvironmentVariable("XDG_CURRENT_DESKTOP").toLower();
	if (desktop.contains(QLatin1String("deepin")) || desktop.contains(QLatin1String("dde")))
		order << QStringLiteral("deepin-terminal");
	else if (desktop.contains(QLatin1String("gnome")) || desktop.contains(QLatin1String("unity")))
		order << QStringLiteral("gnome-terminal");
	else if (desktop.contains(QLatin1String("kde")))
		order << QStringLiteral("konsole");
	else if (desktop.contains(QLatin1String("xfce")))
		order << QStringLiteral("xfce4-terminal");
	else if (desktop.contains(QLatin1String("mate")))
		order << QStringLiteral("mate-terminal");
	else if (desktop.contains(QLatin1String("lxqt")))
		order << QStringLiteral("qterminal");
	else if (desktop.contains(QLatin1String("lxde")))
		order << QStringLiteral("lxterminal");
	return order;
}

} // namespace

QVector<LaunchSpec> buildCandidates(const QString &directory, const QString &overrideProgram,
	QStringList *notes, const QMap<QString, QString> &extraEnv,
	const QStringList &initialCommand) {
	QVector<LaunchSpec> candidates;
#ifdef Q_OS_WIN
	Q_UNUSED(directory);
	Q_UNUSED(extraEnv);
	Q_UNUSED(notes);
	if (!initialCommand.isEmpty()) {
		const auto program = resolveProgram(initialCommand.first());
		if (!program.isEmpty())
			candidates.append(LaunchSpec{program, initialCommand.mid(1)});
		return candidates;
	}
	const QDir system(qEnvironmentVariable("SystemRoot") + "/System32");
	const QStringList names = overrideProgram.isEmpty()
		? QStringList{system.filePath("WindowsPowerShell/v1.0/powershell.exe"), system.filePath("cmd.exe")}
		: QStringList{overrideProgram};
	for (const auto &name : names) {
		const auto program = resolveProgram(QDir::fromNativeSeparators(name));
		if (!program.isEmpty())
			candidates.append(LaunchSpec{program, {}});
	}
#else
	QSet<QString> seen;
	const QString script = (extraEnv.isEmpty() && initialCommand.isEmpty())
		? QString() : writeLauncherScript(directory, extraEnv, initialCommand);
	if (script.isEmpty() && !extraEnv.isEmpty() && notes) {
		// 脚本写不出来时退回“只设子进程环境”，常驻型终端可能拿不到变量。
		*notes << QStringLiteral("无法生成终端环境脚本，已退回进程环境变量");
	}
	auto add = [&](const QString &name) {
		const QString program = resolveProgram(name);
		if (program.isEmpty())
			return;
		const QString canonical = QFileInfo(program).canonicalFilePath();
		const QString key = canonical.isEmpty() ? program : canonical;
		if (seen.contains(key))
			return;
		seen.insert(key);
		candidates.append({ program, argumentsFor(program, directory, script, initialCommand) });
	};

	QString overrideName = overrideProgram.trimmed();
	if (overrideName.isEmpty())
		overrideName = qEnvironmentVariable("SVEDIT_TERMINAL").trimmed();
	if (!overrideName.isEmpty()) {
		const QString program = resolveProgram(overrideName);
		if (program.isEmpty()) {
			if (notes)
				*notes << QStringLiteral("SVEDIT_TERMINAL 不可执行：%1").arg(overrideName);
		} else {
			add(program);
		}
	}
	const QString envTerminal = qEnvironmentVariable("TERMINAL").trimmed();
	if (!envTerminal.isEmpty())
		add(envTerminal);

#ifdef Q_OS_MACOS
	if (!script.isEmpty() || (extraEnv.isEmpty() && initialCommand.isEmpty()))
		add(QStringLiteral("/usr/bin/open"));
#endif
	QStringList order = desktopOrder();
	order << QStringLiteral("deepin-terminal") << QStringLiteral("gnome-terminal")
		<< QStringLiteral("konsole") << QStringLiteral("xfce4-terminal")
		<< QStringLiteral("mate-terminal") << QStringLiteral("lxterminal")
		<< QStringLiteral("qterminal") << QStringLiteral("x-terminal-emulator")
		<< QStringLiteral("kitty") << QStringLiteral("alacritty")
		<< QStringLiteral("wezterm") << QStringLiteral("urxvt")
		<< QStringLiteral("xterm");
	for (const QString &name : order)
		add(name);
#endif
	return candidates;
}

LaunchResult launchAt(const QString &directory, const QString &overrideProgram,
	const QMap<QString, QString> &extraEnv, const QStringList &initialCommand) {
	LaunchResult result;
	const QFileInfo directoryInfo(directory);
	if (!directoryInfo.isDir()) {
		result.error = QStringLiteral("终端目录不存在：%1").arg(directory);
		return result;
	}
	QStringList notes;
	const QVector<LaunchSpec> candidates = buildCandidates(directoryInfo.absoluteFilePath(),
		overrideProgram, &notes, extraEnv, initialCommand);
	if (candidates.isEmpty()) {
		result.error = QStringLiteral("未找到可用终端程序");
		if (!notes.isEmpty())
			result.error += QStringLiteral("（%1）").arg(notes.join(QStringLiteral("；")));
		result.error += QStringLiteral("。可设置环境变量 SVEDIT_TERMINAL 指向终端程序");
		return result;
	}
	for (const LaunchSpec &candidate : candidates) {
		result.tried << QFileInfo(candidate.program).fileName();
		// 成员版 startDetached 会带上 setProcessEnvironment 的环境：
		// 无常驻进程的终端（xterm/urxvt/alacritty…）直接继承 P4* 变量。
		QProcess process;
		QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
		for (auto it = extraEnv.constBegin(); it != extraEnv.constEnd(); ++it) {
			if (isEnvName(it.key()))
				environment.insert(it.key(), it.value());
		}
#ifdef Q_OS_WIN
		// Pass argv directly to a new console. Never interpolate paths into shell code.
		QStringList args{QDir::toNativeSeparators(candidate.program)};
		args += candidate.arguments;
		for (QString &arg : args) {
			QString quoted = QStringLiteral("\"");
			int slashes = 0;
			for (QChar c : arg) {
				if (c == QLatin1Char('\\')) {
					++slashes;
					continue;
				}
				quoted += QString(c == QLatin1Char('"') ? 2 * slashes + 1 : slashes, QLatin1Char('\\'));
				quoted += c;
				slashes = 0;
			}
			arg = quoted + QString(2 * slashes, QLatin1Char('\\')) + QLatin1Char('"');
		}
		auto command = args.join(' ').toStdWString();
		auto block = environment.toStringList();
		block.sort(Qt::CaseInsensitive);
		auto env = (block.join(QChar(0)) + QChar(0)).toStdWString();
		STARTUPINFOW startup{};
		startup.cb = sizeof(startup);
		PROCESS_INFORMATION child{};
		if (CreateProcessW(QDir::toNativeSeparators(candidate.program).toStdWString().c_str(),
			command.data(), nullptr, nullptr, FALSE, CREATE_NEW_CONSOLE | CREATE_UNICODE_ENVIRONMENT,
			env.data(), QDir::toNativeSeparators(directory).toStdWString().c_str(),
			&startup, &child)) {
			CloseHandle(child.hThread);
			CloseHandle(child.hProcess);
#else
		process.setProcessEnvironment(environment);
		if (process.startDetached(candidate.program, candidate.arguments,
			directoryInfo.absoluteFilePath())) {
#endif
			result.started = true;
			result.program = candidate.program;
			return result;
		}
	}
	result.error = QStringLiteral("终端启动失败；已尝试：%1")
		.arg(result.tried.join(QStringLiteral(", ")));
	if (!notes.isEmpty())
		result.error += QStringLiteral("（%1）").arg(notes.join(QStringLiteral("；")));
	return result;
}

} // namespace svedit::terminal
