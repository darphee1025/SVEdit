#include "app/Workbook.h"
#include "compat/QtCompat.h"
#include <QDate>
#include <QDir>
#include <QtEndian>
#include <QXmlStreamReader>
#include <zlib.h>
#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <iconv.h>
#endif

namespace svedit {
namespace {
constexpr int MaxRows = 100000, MaxColumns = 2048, MaxCells = 500000;
const QString limit = QStringLiteral("表格过大：最多 10 万行、2048 列、50 万个单元格，解压内容最多 64 MiB");
const QString invalid = QStringLiteral("无法读取 XLSX，请检查工作簿是否损坏、加密或格式不受支持");

QString decodeGbk(const QByteArray &data) {
#ifdef Q_OS_WIN
	int count = MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, data.data(), data.size(), nullptr, 0);
	std::wstring text(count, 0);
	if (count)
		MultiByteToWideChar(936, MB_ERR_INVALID_CHARS, data.data(), data.size(), text.data(), count);
	return QString::fromStdWString(text);
#else
	auto codec = iconv_open("UTF-8", "GBK");
	if (codec == (iconv_t)-1)
		return {};
	QByteArray output(data.size() * 3, 0);
	size_t left = data.size(), free = output.size();
	char *from = const_cast<char *>(data.constData()), *to = output.data();
	const auto result = iconv(codec, &from, &left, &to, &free);
	iconv_close(codec);
	return result == size_t(-1) ? QString() : QString::fromUtf8(output.constData(), output.size() - free);
#endif
}

QString parseCsv(Workbook &book, const QByteArray &bytes) {
	bool valid = false;
	QString text = compat::utf8Decode(bytes, &valid);
	book.encoding = "UTF-8";
	if (!valid) {
		text = decodeGbk(bytes);
		book.encoding = "GBK · 只读";
		if (text.isEmpty())
			return "CSV 编码无法识别，请转换为 UTF-8";
	}
	if (text.startsWith(QChar(0xfeff)))
		text.remove(0, 1);
	Sheet sheet;
	sheet.name = "CSV";
	int col = 0;
	bool quoted = false, closed = false;
	QString field;
	for (int i = 0; i <= text.size(); ++i) {
		bool eof = i == text.size();
		QChar c = eof ? QChar('\n') : text.at(i);
		if (quoted) {
			if (eof)
				return "CSV 中的双引号未闭合";
			if (c != '"')
				field += c;
			else if (i+1 < text.size() && text.at(i+1) == '"') {
				++i;
				field += '"';
			} else {
				quoted = false;
				closed = true;
			}
		} else if (c == ',' || c == '\r' || c == '\n') {
			if (eof && !col && field.isEmpty() && !closed)
				break;
			if (col >= MaxColumns || sheet.rows >= MaxRows || sheet.cells.size() >= MaxCells)
				return limit;
			if (!field.isEmpty())
				sheet.cells.insert(Sheet::key(sheet.rows, col), SheetCell{field, {}, -1});
			field.clear();
			closed = false;
			sheet.columns = qMax(sheet.columns, ++col);
			if (c != ',') {
				if (c == '\r' && i+1 < text.size() && text.at(i+1) == '\n')
					++i;
				++sheet.rows;
				col = 0;
			}
		} else if (closed)
			return QStringLiteral("CSV 第 %1 条记录的引号后存在多余字符").arg(sheet.rows+1);
		else if (c == '"' && field.isEmpty())
			quoted = true;
		else
			field += c;
	}
	book.sheets.append(sheet);
	return {};
}

// Read named XML parts only, never extract paths or follow external relationships.
// ZIP64, encryption and unsupported compression methods fail closed.
class Parts {
	const QByteArray &data;
	QHash<QString, int> index;
	int remaining = 64 * 1024 * 1024;
	quint32 u32(int at) const { return qFromLittleEndian<quint32>(data.constData()+at); }
	quint16 u16(int at) const { return qFromLittleEndian<quint16>(data.constData()+at); }
public:
	explicit Parts(const QByteArray &bytes) : data(bytes) {}
	bool open() {
		int end = data.lastIndexOf("PK\005\006");
		if (end < 0 || end > data.size()-22 || u16(end+4) || u16(end+6))
			return false;
		qint64 p = u32(end+16);
		int count = u16(end+10);
		if (count > 4096)
			return false;
		for (int i=0; i<count; ++i) {
			if (p+46 > end || u32(p) != 0x02014b50)
				return false;
			const int n = u16(p+28), size = 46+n+u16(p+30)+u16(p+32);
			if (p+size > end || n > 1024)
				return false;
			index.insert(QString::fromUtf8(data.constData()+p+46, n), p);
			p += size;
		}
		return true;
	}
	bool contains(const QString &name) const { return index.contains(name); }
	QByteArray read(const QString &name) {
		int p = index.value(name, -1);
		if (p < 0 || (u16(p+8)&1))
			return {};
		qint64 local = u32(p+42), size = u32(p+24), compressed = u32(p+20);
		if (local+30 > data.size() || u32(local) != 0x04034b50 || !size || size > remaining)
			return {};
		qint64 start = local + 30 + u16(local+26) + u16(local+28);
		if (start+compressed > data.size())
			return {};
		remaining -= size;
		QByteArray xml;
		if (u16(p+10) == 0 && size == compressed)
			xml = data.mid(start, size);
		else if (u16(p+10) == 8) {
			xml.resize(size);
			z_stream z{};
			z.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data.constData()+start));
			z.avail_in = compressed;
			z.next_out = reinterpret_cast<Bytef *>(xml.data());
			z.avail_out = size;
			if (inflateInit2(&z, -MAX_WBITS) != Z_OK)
				return {};
			const int status = inflate(&z, Z_FINISH);
			inflateEnd(&z);
			if (status != Z_STREAM_END || z.total_out != size)
				return {};
		} else
			return {};
		if (crc32(0, reinterpret_cast<const Bytef *>(xml.constData()), xml.size()) != u32(p+16))
			return {};
		return xml;
	}
};

QPoint address(const QString &ref) {
	int col = 0, i = 0;
	while (i < ref.size() && ref.at(i) >= 'A' && ref.at(i) <= 'Z') {
		col = col*26 + ref.at(i++).unicode()-'A'+1;
		if (col > MaxColumns)
			return {-1,-1};
	}
	int row = ref.mid(i).toInt();
	if (!col || row < 1 || row > MaxRows)
		return {-1,-1};
	return {col-1, row-1};
}

QString attr(const QXmlStreamReader &xml, const char *name) {
	return xml.attributes().value(QLatin1String(name)).toString();
}

template<class Fn>
bool walk(const QByteArray &bytes, Fn fn) {
	QXmlStreamReader xml(bytes);
	while (!xml.atEnd()) {
		if (xml.readNext() == QXmlStreamReader::DTD)
			return false;
		if (xml.isStartElement() && !fn(xml))
			return false;
	}
	return !xml.hasError();
}

bool loadStyles(const QByteArray &bytes, Workbook &book) {
	QVector<SheetStyle> fonts;
	QVector<QColor> fills;
	QString section;
	return walk(bytes, [&](QXmlStreamReader &xml) {
		const auto tag = xml.name();
		if (tag == QLatin1String("font")) {
			SheetStyle style;
			while (xml.readNextStartElement()) {
				if (xml.name() == QLatin1String("name"))
					style.family = attr(xml,"val").trimmed();
				if (xml.name() == QLatin1String("sz")) {
					const auto size = attr(xml,"val").toDouble();
					if (size >= 1 && size <= 96)
						style.pointSize = size;
				}
				if (xml.name() == QLatin1String("b"))
					style.bold = attr(xml,"val") != "0";
				if (xml.name() == QLatin1String("i"))
					style.italic = attr(xml,"val") != "0";
				if (xml.name() == QLatin1String("color") && !attr(xml,"rgb").isEmpty())
					style.ink = QColor("#" + attr(xml,"rgb").right(6));
				xml.skipCurrentElement();
			}
			fonts.append(style);
		} else if (tag == QLatin1String("fill"))
			fills.append(QColor());
		else if (tag == QLatin1String("fgColor") && !fills.isEmpty() && !attr(xml,"rgb").isEmpty())
			fills.last() = QColor("#" + attr(xml,"rgb").right(6));
		else if (tag == QLatin1String("cellXfs") || tag == QLatin1String("cellStyleXfs"))
			section = tag.toString();
		else if (tag == QLatin1String("xf") && section == "cellXfs") {
			auto style = fonts.value(attr(xml,"fontId").toInt());
			style.fill = fills.value(attr(xml,"fillId").toInt());
			style.format = attr(xml,"numFmtId").toInt();
			book.styles.append(style);
		}
		return book.styles.size() <= 65536 && fonts.size() <= 65536 && fills.size() <= 65536;
	});
}

QString loadXlsx(Workbook &book, Parts &parts) {
	if (!parts.open())
		return invalid;
	QHash<QString,QString> paths;
	if (!walk(parts.read("xl/_rels/workbook.xml.rels"), [&](QXmlStreamReader &xml) {
		if (xml.name() == QLatin1String("Relationship") && attr(xml,"TargetMode") != "External"
			&& attr(xml,"Type").endsWith("/worksheet")) {
			QString path = attr(xml,"Target");
			paths.insert(attr(xml,"Id"), QDir::cleanPath(path.startsWith('/') ? path.mid(1) : "xl/"+path));
		}
		return paths.size() <= 512;
	}))
		return invalid;
	QStringList files;
	bool epoch1904 = false;
	if (!walk(parts.read("xl/workbook.xml"), [&](QXmlStreamReader &xml) {
		if (xml.name() == QLatin1String("workbookPr"))
			epoch1904 = attr(xml,"date1904") == "1" || attr(xml,"date1904") == "true";
		if (xml.name() == QLatin1String("sheet") && !attr(xml,"state").contains("hidden", Qt::CaseInsensitive)) {
			for (const auto &a : xml.attributes()) {
				if (a.name() != QLatin1String("id") || !paths.contains(a.value().toString()))
					continue;
				Sheet sheet;
				sheet.name = attr(xml,"name");
				book.sheets.append(sheet);
				files.append(paths.value(a.value().toString()));
			}
		}
		return files.size() <= 128;
	}) || files.isEmpty())
		return invalid;
	QStringList shared;
	if (parts.contains("xl/sharedStrings.xml") && !walk(parts.read("xl/sharedStrings.xml"), [&](QXmlStreamReader &xml) {
		if (xml.name() == QLatin1String("si"))
			shared.append(QString());
		else if (xml.name() == QLatin1String("t") && !shared.isEmpty())
			shared.last() += xml.readElementText();
		return shared.size() <= MaxCells;
	}))
		return invalid;
	if (parts.contains("xl/styles.xml") && !loadStyles(parts.read("xl/styles.xml"), book))
		return invalid;
	int count = 0;
	for (int i=0; i<files.size(); ++i) {
		auto &sheet = book.sheets[i];
		auto bytes = parts.read(files[i]);
		if (bytes.isEmpty())
			return invalid;
		int row = 0, col = 0, spanArea = 0;
		bool tooLarge = false;
		if (!walk(bytes, [&](QXmlStreamReader &xml) {
			const auto name = xml.name().toString();
			if (name == "row") {
				row = attr(xml,"r").toInt();
				col = 0;
			} else if (name == "col") {
				int first = attr(xml,"min").toInt(), last = qMin(MaxColumns,attr(xml,"max").toInt());
				int width = qBound(40.0,attr(xml,"width").toDouble()*8,800.0);
				if (first >= 1)
					for (int c=first; c<=last; ++c)
						sheet.widths[c-1] = width;
			} else if (name == "mergeCell") {
				const auto refs = attr(xml,"ref").split(':');
				QRect rect(address(refs.value(0)), address(refs.value(1)));
				if (rect.left()<0 || rect.top()<0 || !rect.isValid())
					return false;
				spanArea += rect.width()*rect.height();
				if (spanArea > MaxCells || sheet.spans.size() >= 10000) {
					tooLarge = true;
					return false;
				}
				sheet.spans.append(rect);
				sheet.rows = qMax(sheet.rows, rect.bottom()+1);
				sheet.columns = qMax(sheet.columns, rect.right()+1);
			} else if (name == "c") {
				const auto ref = attr(xml,"r");
				QPoint pos = ref.isEmpty() ? QPoint(col, row-1) : address(ref);
				if (pos.x()<0 || pos.y()<0 || pos.x()>=MaxColumns || pos.y()>=MaxRows || ++count > MaxCells) {
					tooLarge = true;
					return false;
				}
				col = pos.x()+1;
				const auto type = attr(xml,"t");
				SheetCell cell;
				cell.style = attr(xml,"s").toInt();
				while (xml.readNextStartElement()) {
					auto tag = xml.name().toString();
					if (tag == "f")
						cell.formula = xml.readElementText();
					else if (tag == "v")
						cell.text = xml.readElementText();
					else if (tag == "is")
						cell.text = xml.readElementText(QXmlStreamReader::IncludeChildElements);
					else
						xml.skipCurrentElement();
				}
				if (type == "s") {
					bool ok;
					int index = cell.text.toInt(&ok);
					if (!ok || index < 0 || index >= shared.size())
						return false;
					cell.text = shared.at(index);
				} else if (cell.text.isEmpty() && !cell.formula.isEmpty())
					cell.text = "=" + cell.formula;
				else if (type == "b")
					cell.text = cell.text == "1" ? "TRUE" : "FALSE";
				else if (type.isEmpty() || type == "n") {
					bool ok;
					double value = cell.text.toDouble(&ok);
					int format = book.styles.value(cell.style).format;
					if (ok && format >= 14 && format <= 17 && value >= 0 && value < 2958466)
						cell.text = (epoch1904 ? QDate(1904,1,1) : QDate(1899,12,value<60 ? 31 : 30))
							.addDays(qint64(value)).toString(Qt::ISODate);
					if (ok && (format == 9 || format == 10))
						cell.text = QString::number(value*100,'f',format==9 ? 0 : 2)+"%";
				}
				sheet.cells.insert(Sheet::key(pos.y(), pos.x()),cell);
				sheet.rows = qMax(sheet.rows,pos.y()+1);
				sheet.columns = qMax(sheet.columns,col);
			}
			return true;
		}))
			return tooLarge ? limit : invalid;
	}
	return {};
}
}
QString Workbook::columnName(int col) {
	QString result;
	for (++col; col > 0; col=(col-1)/26)
		result.prepend(QChar('A'+(col-1)%26));
	return result;
}
QString Workbook::load(const QByteArray &bytes, bool csv) {
	*this = {};
	if (bytes.size() > 32*1024*1024)
		return "表格文件超过 32 MiB 查看上限";
	Parts parts(bytes);
	QString error = csv ? parseCsv(*this,bytes) : loadXlsx(*this,parts);
	if (!error.isEmpty())
		*this = {};
	return error;
}
}
