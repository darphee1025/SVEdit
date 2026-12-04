// 文件管理器启动：自己解析 .desktop 的 Exec 并按已知程序拼参数，
// 避免 xdg-open 把 %i/%c/%u 占位符原样传给 dolphin（会多开一个不存在的 %1 标签页）。
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::filemanager {

struct LaunchSpec {
	QString program;
	QStringList arguments;
};

/// 去掉 .desktop Exec 里的字段码（%f %U %c %i 等），保留固定参数。
QString stripDesktopFieldCodes(const QString &exec);

/// 按程序名决定参数：统一传目录路径，不做 shell 拼接。
QStringList argumentsFor(const QString &program, const QString &directory);

/// 候选启动命令：环境变量 → 系统默认应用 → 桌面环境 → 已知文件管理器。
QVector<LaunchSpec> buildCandidates(const QString &directory, QStringList *notes = nullptr);

/// 打开 directory（targetPath 仅用于提示与后续扩展）；返回是否成功启动某个进程。
bool reveal(const QString &directory, const QString &targetPath, QStringList *notes = nullptr);

} // namespace svedit::filemanager
