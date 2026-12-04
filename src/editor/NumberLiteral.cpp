#include "editor/NumberLiteral.h"

#include <algorithm>

namespace svedit::num {

namespace {

using U128 = unsigned __int128;
constexpr U128 kMaxU128 = ~static_cast<U128>(0);

int digitValue(QChar ch) {
	if (ch >= QLatin1Char('0') && ch <= QLatin1Char('9'))
		return ch.unicode() - '0';
	const QChar lower = ch.toLower();
	if (lower >= QLatin1Char('a') && lower <= QLatin1Char('f'))
		return 10 + lower.unicode() - 'a';
	return -1;
}

bool isUnknownDigit(QChar ch) {
	const QChar lower = ch.toLower();
	return lower == QLatin1Char('x') || lower == QLatin1Char('z') || ch == QLatin1Char('?');
}

bool validDigit(QChar ch, int base) {
	if (isUnknownDigit(ch))
		return base != 10;
	const int d = digitValue(ch);
	return d >= 0 && d < base;
}

} // namespace

NumberInfo parseVerilogNumber(const QString &token) {
	NumberInfo info;
	info.token = token.trimmed();
	if (info.token.isEmpty())
		return info;
	QString text = info.token;
	info.originalBase = 10;
	QString digits;

	const int apostrophe = text.indexOf(QLatin1Char('\''));
	if (apostrophe >= 0) {
		QString sizePart = text.left(apostrophe);
		sizePart.remove(QLatin1Char('_'));
		if (!sizePart.isEmpty()) {
			bool ok = false;
			info.width = sizePart.toInt(&ok);
			if (!ok || info.width < 0)
				return info;
		}
		QString rest = text.mid(apostrophe + 1);
		if (!rest.isEmpty() && (rest.at(0) == QLatin1Char('s') || rest.at(0) == QLatin1Char('S'))) {
			info.signedLiteral = true;
			rest.remove(0, 1);
		}
		if (rest.isEmpty())
			return info;
		switch (rest.at(0).toLower().unicode()) {
		case 'h':
			info.originalBase = 16;
			break;
		case 'o':
			info.originalBase = 8;
			break;
		case 'b':
			info.originalBase = 2;
			break;
		case 'd':
			info.originalBase = 10;
			break;
		default:
			return info;
		}
		digits = rest.mid(1);
		digits.remove(QLatin1Char('_'));
		if (digits.isEmpty())
			return info;
	} else {
		digits = text;
		digits.remove(QLatin1Char('_'));
		if (digits.isEmpty())
			return info;
	}

	for (const QChar ch : digits) {
		if (isUnknownDigit(ch)) {
			if (info.originalBase == 10)
				return info;
			info.hasUnknown = true;
			continue;
		}
		if (!validDigit(ch, info.originalBase))
			return info;
	}
	info.valid = true;
	if (info.hasUnknown)
		return info;

	const int bitsPerDigit = info.originalBase == 16 ? 4
		: info.originalBase == 8 ? 3 : info.originalBase == 2 ? 1 : 0;
	U128 value = 0;
	if (bitsPerDigit > 0) {
		for (const QChar ch : digits) {
			const U128 digit = static_cast<U128>(digitValue(ch));
			if (value > (kMaxU128 >> bitsPerDigit)) {
				info.tooLarge = true;
				return info;
			}
			value = (value << bitsPerDigit) | digit;
		}
	} else {
		for (const QChar ch : digits) {
			const U128 digit = static_cast<U128>(digitValue(ch));
			if (value > (kMaxU128 - digit) / 10) {
				info.tooLarge = true;
				return info;
			}
			value = value * 10 + digit;
		}
	}
	info.value = value;
	return info;
}

QString baseLabel(int base) {
	switch (base) {
	case 2:
		return QStringLiteral("二进制");
	case 8:
		return QStringLiteral("八进制");
	case 10:
		return QStringLiteral("十进制");
	case 16:
		return QStringLiteral("十六进制");
	}
	return QStringLiteral("未知进制");
}

QString formatUnsigned(unsigned __int128 value, int base) {
	if (base < 2 || base > 16)
		return QString();
	if (value == 0)
		return QStringLiteral("0");
	const char *alphabet = "0123456789ABCDEF";
	if (base == 2 || base == 8 || base == 16) {
		const int bits = base == 2 ? 1 : base == 8 ? 3 : 4;
		QString out;
		while (value > 0) {
			const int digit = static_cast<int>(value & ((static_cast<U128>(1) << bits) - 1));
			out.prepend(QLatin1Char(alphabet[digit]));
			value >>= bits;
		}
		return out;
	}
	QString out;
	while (value > 0) {
		const int digit = static_cast<int>(value % 10);
		out.prepend(QLatin1Char('0' + digit));
		value /= 10;
	}
	return out;
}

QString formatBinaryGrouped(const QString &binary) {
	QString out;
	int count = 0;
	for (int i = binary.size() - 1; i >= 0; --i) {
		out.prepend(binary.at(i));
		if (++count % 4 == 0 && i > 0)
			out.prepend(QLatin1Char(' '));
	}
	return out;
}

} // namespace svedit::num
