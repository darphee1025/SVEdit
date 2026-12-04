// 只依赖 QtCore 的版本兼容 helper；独立拼音索引生成器也使用这一份实现。
#pragma once

#include <QCryptographicHash>
#include <QTextStream>
#include <QtGlobal>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QByteArrayView>
#endif

namespace svedit {
namespace compat {

inline void setUtf8(QTextStream &stream) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	stream.setEncoding(QStringConverter::Utf8);
#else
	stream.setCodec("UTF-8");
#endif
}

inline void addHashData(QCryptographicHash &hash, const char *data, qsizetype length) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
	hash.addData(QByteArrayView(data, length));
#else
	hash.addData(data, int(length));
#endif
}

} // namespace compat
} // namespace svedit
