// TextCodecCompat.h
//
// 本地替代实现：Scintilla 的 Qt 端口 (qt/ScintillaEditBase) 在非 UTF-8 代码页路径上
// 使用 QTextCodec，该头文件属于 Qt6Core5Compat 模块。deepin 25 上只有该模块的运行库，
// 没有开发头；同时少一个 Qt 模块也有利于“目标系统免管理员、随包依赖闭合”的交付要求。
//
// 本实现只覆盖端口实际调用的子集，语义按项目边界收敛：
//   - 支持 UTF-8 与 ISO-8859-1/US-ASCII；
//   - 其它编码名称统一退化为 UTF-8（不返回空指针，避免调用点解引用崩溃）；
//   - 第一版文件处理本身按 UTF-8 设计，不做 GBK 等编码的自动猜测（见 docs/m0-环境盘点.md 第 4 节）。
//
// 上游升级时请复核 third_party/PATCHES.md 列出的 3 处 include 替换。
#pragma once

#include <QByteArray>
#include <QString>
#include <QtGlobal>

#include <cstring>

class QTextCodec {
public:
	enum Kind {
		Utf8,
		Latin1,
	};

	/// 端口只用名称查询；未知名称退化到 UTF-8，行为与本文件顶部说明一致。
	static QTextCodec *codecForName(const char *name) {
		static QTextCodec utf8Codec(Utf8);
		static QTextCodec latin1Codec(Latin1);
		if (!name)
			return &utf8Codec;
		if (std::strcmp(name, "ISO 8859-1") == 0
			|| std::strcmp(name, "ISO-8859-1") == 0
			|| std::strcmp(name, "US-ASCII") == 0
			|| std::strcmp(name, "ANSI_X3.4-1968") == 0
			|| std::strcmp(name, "ISO 8859-1:1987") == 0)
			return &latin1Codec;
		return &utf8Codec;
	}

	static QTextCodec *codecForName(const QByteArray &name) {
		return codecForName(name.constData());
	}

	static QTextCodec *codecForName(const QString &name) {
		return codecForName(name.toLatin1().constData());
	}

	QString toUnicode(const char *chars, int len) const {
		if (!chars || len <= 0)
			return QString();
		return (kind == Latin1) ? QString::fromLatin1(chars, len)
					: QString::fromUtf8(chars, len);
	}

	QString toUnicode(const char *chars) const {
		return toUnicode(chars, chars ? static_cast<int>(std::strlen(chars)) : 0);
	}

	QString toUnicode(const QByteArray &bytes) const {
		return toUnicode(bytes.constData(), static_cast<int>(bytes.size()));
	}

	QByteArray fromUnicode(const QString &text) const {
		return (kind == Latin1) ? text.toLatin1() : text.toUtf8();
	}

	bool canEncode(const QString &text) const {
		if (kind != Latin1)
			return true;
		for (const QChar ch : text) {
			if (ch.unicode() > 0xFF)
				return false;
		}
		return true;
	}

	Kind characterKind() const { return kind; }

private:
	explicit constexpr QTextCodec(Kind kind_) : kind(kind_) {}

	Kind kind;
};
