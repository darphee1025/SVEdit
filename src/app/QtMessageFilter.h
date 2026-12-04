// Qt5 的 POSIX collation 后端不支持 QFileSystemModel 使用的区域/大小写/数字排序选项，
// 每次创建文件树模型都会稳定打印三条固定警告。它们不影响排序结果，只是 Qt5 未编入 ICU 的
// 后端提示；这里只过滤这三条原文，其余消息仍按 Qt 默认格式输出到 stderr。
#pragma once

#include <QByteArray>
#include <QDebug>
#include <QLatin1String>
#include <QString>

#include <cstdio>
#include <cstdlib>

namespace svedit {

inline bool isQtPosixCollationWarning(QtMsgType type, const QString &message)
{
	if (type != QtWarningMsg)
		return false;
	static const char *const prefixes[] = {
		"Only C and default locale supported with the posix collation implementation",
		"Case insensitive sorting unsupported in the posix collation implementation",
		"Numeric mode unsupported in the posix collation implementation",
	};
	for (const char *prefix : prefixes) {
		if (message.startsWith(QLatin1String(prefix)))
			return true;
	}
	return false;
}

inline void installQtMessageFilter()
{
	qInstallMessageHandler([](QtMsgType type, const QMessageLogContext &context,
							   const QString &message) {
		if (isQtPosixCollationWarning(type, message))
			return;
		const QByteArray line = qFormatLogMessage(type, context, message).toLocal8Bit();
		std::fwrite(line.constData(), 1, static_cast<size_t>(line.size()), stderr);
		std::fputc('\n', stderr);
		std::fflush(stderr);
		if (type == QtFatalMsg)
			std::abort();
	});
}

} // namespace svedit
