#include "compat/QtCompat.h"

#include <QDir>
#include <QGuiApplication>
#include <QScreen>
#include <QtGlobal>

namespace svedit {
namespace compat {

bool isValidUtf8(const QByteArray &data) {
	// qsizetype 遍历：>2GiB 数据截断成 int 会得负数，循环体一次都不执行，
	// 把非法数据误判为合法 UTF-8。
	const qsizetype size = data.size();
	qsizetype i = 0;

	while (i < size) {
		const unsigned char lead = static_cast<unsigned char>(data.at(i));

		if (lead < 0x80) { // ASCII
			++i;
			continue;
		}

		int extra = 0;
		unsigned int codePoint = 0;
		if (lead >= 0xC2 && lead <= 0xDF) { // 0xC0/0xC1 只会产生过长编码
			extra = 1;
			codePoint = lead & 0x1Fu;
		} else if (lead >= 0xE0 && lead <= 0xEF) {
			extra = 2;
			codePoint = lead & 0x0Fu;
		} else if (lead >= 0xF0 && lead <= 0xF4) { // 0xF5 以上超出 Unicode 范围
			extra = 3;
			codePoint = lead & 0x07u;
		} else {
			return false;
		}

		if (i + extra >= size)
			return false; // 截断序列

		for (int k = 1; k <= extra; ++k) {
			const unsigned char byte = static_cast<unsigned char>(data.at(i + k));
			if ((byte & 0xC0u) != 0x80u)
				return false; // 续字节不合法
			codePoint = (codePoint << 6) | (byte & 0x3Fu);
		}

		if (extra == 1 && codePoint < 0x80u)
			return false; // 过长编码
		if (extra == 2) {
			if (codePoint < 0x800u)
				return false; // 过长编码
			if (codePoint >= 0xD800u && codePoint <= 0xDFFFu)
				return false; // UTF-16 代理区不得出现在 UTF-8 中
		}
		if (extra == 3 && (codePoint < 0x10000u || codePoint > 0x10FFFFu))
			return false;

		i += extra + 1;
	}

	return true;
}

QString utf8Decode(const QByteArray &data, bool *valid) {
	const bool ok = isValidUtf8(data);
	if (valid)
		*valid = ok;
	return ok ? QString::fromUtf8(data) : QString();
}

QString stateLocation() {
	const QString fromEnv = qEnvironmentVariable("XDG_STATE_HOME");
	if (!fromEnv.isEmpty() && QDir::isAbsolutePath(fromEnv))
		return fromEnv;
	return QDir::homePath() + QStringLiteral("/.local/state");
}

QScreen *screenAtOrPrimary(const QPoint &globalPos) {
	if (QScreen *screen = QGuiApplication::screenAt(globalPos))
		return screen;
	return QGuiApplication::primaryScreen();
}

int qtMajorVersion() {
	return QT_VERSION_MAJOR;
}

} // namespace compat
} // namespace svedit
