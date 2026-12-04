// 在指定目录启动系统终端；支持常见桌面终端与 SVEDIT_TERMINAL/TERMINAL 覆盖。
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::terminal {

struct LaunchSpec {
	QString program;
	QStringList arguments;
};

/// 按“环境覆盖 → 当前桌面 → 通用顺序”生成候选；只保留可执行文件。
/// extraEnv 非空时生成一个临时 sh 脚本，让终端在启动登录 shell 前导出这些变量
/// （gnome-terminal/deepin-terminal/konsole 这类有常驻进程的终端不会继承我们的环境）。
QVector<LaunchSpec> buildCandidates(const QString &directory,
	const QString &overrideProgram = QString(), QStringList *notes = nullptr,
	const QMap<QString, QString> &extraEnv = QMap<QString, QString>(),
	const QStringList &initialCommand = QStringList());

struct LaunchResult {
	bool started = false;
	QString program;
	QString error;
	QStringList tried;
};

/// 依次尝试候选终端；directory 必须存在。
/// initialCommand 非空时在终端里执行它（argv 形式，自动单引号包裹），
/// 而不是启动登录 shell；用于“在终端 vim 中打开”等场景。
LaunchResult launchAt(const QString &directory,
	const QString &overrideProgram = QString(),
	const QMap<QString, QString> &extraEnv = QMap<QString, QString>(),
	const QStringList &initialCommand = QStringList());

} // namespace svedit::terminal
