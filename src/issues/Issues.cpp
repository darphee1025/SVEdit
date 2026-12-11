#include "issues/Issues.h"

#include <QFileInfo>

namespace svedit::issues {

namespace {

QString normalizedPath(const QString &path) {
	if (path.isEmpty())
		return QString();
	return QFileInfo(path).absoluteFilePath();
}

} // namespace

QString originTitle(const QString &origin) {
	if (origin == QLatin1String("implicit"))
		return QStringLiteral("隐式线网");
	if (origin == QLatin1String("syntax"))
		return QStringLiteral("语法");
	if (origin == QLatin1String("hdl"))
		return QStringLiteral("HDL 结构");
	if (origin == QLatin1String("preprocess"))
		return QStringLiteral("预处理");
	if (origin == QLatin1String("yaml"))
		return QStringLiteral("YAML");
	if (origin == QLatin1String("env"))
		return QStringLiteral("环境变量");
	if (origin == QLatin1String("uvm"))
		return QStringLiteral("UVM");
	if (origin == QLatin1String("project"))
		return QStringLiteral("工程索引");
	if (origin == QLatin1String("charset"))
		return QStringLiteral("非英文字符");
	return origin;
}

QStringList builtinOrigins() {
	return {QStringLiteral("implicit"), QStringLiteral("syntax"), QStringLiteral("hdl"),
		QStringLiteral("preprocess"), QStringLiteral("yaml"), QStringLiteral("env"),
		QStringLiteral("uvm"), QStringLiteral("project"), QStringLiteral("charset")};
}

QString implicitNetMessage(const QString &name, const QString &instance, const QString &port) {
	if (port.isEmpty())
		return QStringLiteral("隐式线网 %1（位置连接）").arg(name);
	return QStringLiteral("隐式线网 %1（实例 %2 的 .%3）").arg(name, instance, port);
}

QString severityTitle(Severity severity) {
	switch (severity) {
	case Severity::Error:
		return QStringLiteral("错误");
	case Severity::Warning:
		return QStringLiteral("警告");
	case Severity::Notice:
		return QStringLiteral("提示");
	case Severity::Info:
		return QStringLiteral("信息");
	}
	return QStringLiteral("信息");
}

QChar severityGlyph(Severity severity) {
	switch (severity) {
	case Severity::Error:
		return QChar(static_cast<ushort>(0x2717)); // ✗
	case Severity::Warning:
		return QLatin1Char('!');
	case Severity::Notice:
		return QChar(static_cast<ushort>(0x25CE)); // ◎
	case Severity::Info:
		return QChar();
	}
	return QChar();
}

bool issueLessThan(const Issue &a, const Issue &b) {
	if (a.severity != b.severity)
		return static_cast<int>(a.severity) < static_cast<int>(b.severity);
	// 没有源码位置的条目排在可跳转的后面。
	if (a.file.isEmpty() != b.file.isEmpty())
		return !a.file.isEmpty();
	const int fileCompare = normalizedPath(a.file).compare(normalizedPath(b.file),
		Qt::CaseInsensitive);
	if (fileCompare != 0)
		return fileCompare < 0;
	if (a.line != b.line)
		return a.line < b.line;
	if (a.column != b.column)
		return a.column < b.column;
	if (a.origin != b.origin)
		return a.origin < b.origin;
	if (a.code != b.code)
		return a.code < b.code;
	return a.message < b.message;
}

} // namespace svedit::issues
