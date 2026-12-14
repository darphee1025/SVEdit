#include "Diagram.h"
#include <QDomDocument>
#include <QXmlStreamReader>
#include <QPainter>
#include <QBuffer>
#include <QImageReader>
#include <QSaveFile>
#include <QTextDocumentFragment>
#include <QRegularExpression>
#include <QUrl>
#include <QtEndian>
#include <zlib.h>
#include <cmath>

namespace svdiag {
QString writeFile(const QString &file, const QByteArray &data) {
	if (data.isEmpty())
		return "没有可导出的内容";
	QSaveFile f(file);
	if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit())
		return f.errorString();
	return {};
}
QByteArray compressed(const QByteArray &input) {
	auto z = qCompress(input, 6);
	return z.mid(6, z.size() - 10).toBase64();
}
static QByteArray inflate64(QByteArray raw, int limit) {
	auto buf = QByteArray::fromBase64(raw);
	z_stream z{};
	z.next_in = reinterpret_cast<Bytef *>(buf.data());
	z.avail_in = buf.size();
	if (inflateInit2(&z, -MAX_WBITS) != Z_OK)
		return {};
	QByteArray result;
	int status;
	do {
		char part[16384];
		z.next_out = reinterpret_cast<Bytef *>(part);
		z.avail_out = sizeof(part);
		status = inflate(&z, Z_NO_FLUSH);
		result.append(part, sizeof(part) - z.avail_out);
	} while (status == Z_OK && result.size() <= limit);
	inflateEnd(&z);
	if (status != Z_STREAM_END || result.size() > limit)
		return {};
	return result.trimmed().startsWith('<') ? result : QByteArray::fromPercentEncoding(result);
}
static bool parse(QDomDocument &doc, const QByteArray &bytes) {
	// Reject DTDs before building a DOM. Limit nesting even for compressed pages.
	QXmlStreamReader reader(bytes);
	int depth = 0, count = 0;
	while (!reader.atEnd()) {
		auto token = reader.readNext();
		if (token == QXmlStreamReader::DTD)
			return false;
		if (reader.isStartElement() && (++depth > 80 || ++count > 150000))
			return false;
		if (reader.isEndElement())
			--depth;
	}
	if (reader.hasError())
		return false;
	return bool(doc.setContent(bytes));
}
static double num(const QDomElement &e, const QString &name, double def = 0) {
	bool ok;
	double n = e.attribute(name).toDouble(&ok);
	return ok && std::isfinite(n) ? qBound(-1000000., n, 1000000.) : def;
}
static QPointF point(const QDomElement &e) {
	return {num(e, "x"), num(e, "y")};
}
using Style = QMap<QString, QString>;
static Style styleOf(const QString &s) {
	Style style;
	for (const auto &part : s.split(';', Qt::SkipEmptyParts)) {
		const int eq = part.indexOf('=');
		if (eq > 0)
			style[part.left(eq)] = part.mid(eq + 1);
		else if (eq < 0)
			style[part] = "1";
	}
	return style;
}
static QColor color(QString s, QColor def) {
	if (s == "none")
		return {};
	QColor c(s);
	return c.isValid() ? c : def;
}
static bool stencil(Shape &s, const QByteArray &src) {
	QDomDocument doc;
	if (!parse(doc, src))
		return false;
	auto el = doc.documentElement();
	double w = num(el, "w", 100), h = num(el, "h", 100);
	if (w < 0.001 || h < 0.001)
		return false;
	QPainterPath path;
	auto nodes = el.elementsByTagName("path");
	for (int i = 0; i < nodes.size(); ++i) {
		for (auto e = nodes.at(i).firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
			auto cmd = e.tagName();
			if (cmd == "move")
				path.moveTo(point(e));
			else if (cmd == "line")
				path.lineTo(point(e));
			else if (cmd == "curve")
				path.cubicTo(num(e, "x1"), num(e, "y1"), num(e, "x2"), num(e, "y2"), num(e, "x3"), num(e, "y3"));
			else if (cmd == "quad")
				path.quadTo(num(e, "x1"), num(e, "y1"), num(e, "x2"), num(e, "y2"));
			else if (cmd == "close")
				path.closeSubpath();
			else
				return false;
		}
	}
	if (path.isEmpty())
		return false;
	QTransform t;
	t.translate(s.rect.left(), s.rect.top());
	t.scale(s.rect.width() / w, s.rect.height() / h);
	s.path = t.map(path);
	if (!el.elementsByTagName("stroke").isEmpty() && el.elementsByTagName("fillstroke").isEmpty())
		s.fill = {};
	return true;
}
struct Cell {
	QDomElement xml, geo;
	QString parent, label, layer;
	QRectF rect;
	Style style;
	bool edge = false, visible = true;
	int state = 0;
};
static QPointF terminal(QRectF r, QPointF other, const Style &style, const QString &prefix) {
	if (style.contains(prefix + "X"))
		return {r.left() + style.value(prefix + "X").toDouble() * r.width(),
				r.top() + style.value(prefix + "Y").toDouble() * r.height()};
	auto delta = other - r.center();
	double k = qMax(std::abs(delta.x()) / qMax(1., r.width()), std::abs(delta.y()) / qMax(1., r.height()));
	return k > 0 ? r.center() + delta * (0.5 / k) : r.center();
}
static void warn(Page &page, const QString &text) {
	if (!page.warnings.contains(text))
		page.warnings.append(text);
}
static void arrow(Shape &s, QPointF p, QPointF tip) {
	QLineF l(p, tip);
	if (l.length() < 0.01)
		return;
	l.setLength(9);
	QPointF d = l.p2() - p, n(-d.y() / 2, d.x() / 2);
	s.path.moveTo(tip - d + n);
	s.path.lineTo(tip);
	s.path.lineTo(tip - d - n);
}
static bool pageOf(const QDomElement &model, Page &page, int &budget) {
	auto root = model.firstChildElement("root");
	if (root.isNull())
		return false;
	page.paper = color(model.attribute("background"), Qt::white);
	if (!page.paper.isValid())
		page.paper = Qt::white;
	QMap<QString, Cell> cells;
	QStringList ids;
	for (auto e = root.firstChildElement(); !e.isNull(); e = e.nextSiblingElement()) {
		Cell c;
		c.xml = e.tagName() == "mxCell" ? e : e.firstChildElement("mxCell");
		auto id = e.attribute("id", c.xml.attribute("id"));
		if (c.xml.isNull() || id.isEmpty())
			continue;
		if (cells.contains(id) || ids.size() > 40000)
			return false;
		c.parent = c.xml.attribute("parent");
		c.geo = c.xml.firstChildElement("mxGeometry");
		c.label = e.attribute("label", c.xml.attribute("value"));
		if (c.label.size() > 32768)
			return false;
		c.style = styleOf(c.xml.attribute("style"));
		if (c.style.value("html") == "1" && (c.label.contains('<') || c.label.contains('&')))
			c.label = QTextDocumentFragment::fromHtml(c.label).toPlainText();
		c.edge = c.xml.attribute("edge") == "1";
		c.visible = c.xml.attribute("visible") != "0";
		c.rect = QRectF(point(c.geo), QSizeF(num(c.geo, "width"), num(c.geo, "height")));
		if (c.parent == "0" && c.geo.isNull()) {
			c.layer = id;
			page.layers[id] = c.label.isEmpty() ? QString("图层 %1").arg(id) : c.label;
			if (!c.visible)
				page.hidden.insert(id);
			c.visible = true;
		}
		cells.insert(id, c);
		ids << id;
	}
	std::function<bool(Cell &, int)> resolve = [&](Cell &c, int depth) {
		if (c.state == 2)
			return true;
		if (c.state == 1 || depth > 64)
			return false;
		c.state = 1;
		if (cells.contains(c.parent)) {
			auto &par = cells[c.parent];
			if (!resolve(par, depth + 1))
				return false;
			if (c.layer.isEmpty())
				c.layer = par.layer;
			c.visible = c.visible && par.visible;
			if (!c.edge && !par.edge && c.geo.attribute("relative") == "1") {
				auto offset = point(c.geo.firstChildElement("mxPoint"));
				c.rect.moveTopLeft(
					{c.rect.x() * par.rect.width() + offset.x(), c.rect.y() * par.rect.height() + offset.y()});
			}
			c.rect.translate(par.rect.topLeft());
		}
		c.state = 2;
		return true;
	};
	for (const auto &id : ids)
		if (!resolve(cells[id], 0))
			return false;
	for (const auto &id : ids) {
		auto &c = cells[id];
		if (!c.visible || c.geo.isNull())
			continue;
		const Style &st = c.style;
		Shape s;
		s.label = c.label;
		s.rect = c.rect;
		s.layer = c.layer;
		auto r = c.rect;
		const QString kind = st.value("shape");
		bool plain = st.contains("text") || st.contains("group") || kind == "text" || kind == "image";
		s.ink = color(st.value("fontColor"), Qt::black);
		s.stroke = color(st.value("strokeColor"), plain ? QColor() : QColor(Qt::black));
		s.fill = color(st.value("fillColor"), plain || c.edge ? QColor() : QColor(Qt::white));
		s.width = qBound(0.1, st.value("strokeWidth", "1").toDouble(), 64.);
		s.dashed = st.value("dashed") == "1";
		s.rotation = st.value("rotation").toDouble();
		s.font.setPixelSize(qBound(5, int(st.value("fontSize", "12").toDouble()), 160));
		s.font.setBold(st.value("fontStyle").toInt() & 1);
		s.font.setItalic(st.value("fontStyle").toInt() & 2);
		auto align = st.value("align"), vert = st.value("verticalAlign");
		s.align = (align == "left"	  ? Qt::AlignLeft
				   : align == "right" ? Qt::AlignRight
									  : Qt::AlignHCenter) |
				  (vert == "top"	  ? Qt::AlignTop
				   : vert == "bottom" ? Qt::AlignBottom
									  : Qt::AlignVCenter);
		if (st.value("whiteSpace") == "wrap")
			s.align |= Qt::TextWordWrap;
		if (c.edge) {
			auto a = cells.value(c.xml.attribute("source")).rect, b = cells.value(c.xml.attribute("target")).rect;
			QPointF base = cells.value(c.parent).rect.topLeft(), start = a.center(), end = b.center();
			QVector<QPointF> pts;
			for (auto el = c.geo.firstChildElement(); !el.isNull(); el = el.nextSiblingElement()) {
				auto key = el.attribute("as");
				if (key == "sourcePoint" && a.isEmpty())
					start = base + point(el);
				if (key == "targetPoint" && b.isEmpty())
					end = base + point(el);
				if (key == "points")
					for (auto p = el.firstChildElement(); !p.isNull(); p = p.nextSiblingElement())
						pts << base + point(p);
			}
			if (!a.isEmpty())
				start = terminal(a, pts.isEmpty() ? end : pts.first(), st, "exit");
			if (!b.isEmpty())
				end = terminal(b, pts.isEmpty() ? start : pts.last(), st, "entry");
			if (pts.isEmpty() && st.value("edgeStyle").contains("orthogonal", Qt::CaseInsensitive) &&
				start.x() != end.x() && start.y() != end.y()) {
				double x = (start.x() + end.x()) / 2;
				pts << QPointF(x, start.y()) << QPointF(x, end.y());
			}
			pts.prepend(start);
			pts << end;
			s.path.moveTo(start);
			for (int i = 1; i < pts.size(); ++i)
				s.path.lineTo(pts[i]);
			auto mid = s.path.pointAtPercent(0.5);
			auto slope = s.path.pointAtPercent(.51) - s.path.pointAtPercent(.49);
			if (qAbs(slope.x()) >= qAbs(slope.y()))
				s.rect = QRectF(mid - QPointF(90, 30), QSizeF(180, 28));
			else {
				s.rect = QRectF(mid + QPointF(5, -14), QSizeF(180, 28));
				s.align = Qt::AlignLeft | Qt::AlignVCenter;
			}
			if (st.value("endArrow", "classic") != "none")
				arrow(s, pts[pts.size() - 2], end);
			if (st.value("startArrow", "none") != "none")
				arrow(s, pts[1], start);
		} else if (kind.startsWith("stencil(")) {
			auto bytes = inflate64(kind.mid(8, kind.size() - 9).toLatin1(), qMin(1024 * 1024, budget));
			budget -= bytes.size();
			if (budget < 0 || !stencil(s, bytes))
				warn(page, "部分自定义路径未识别");
		} else if (kind == "image") {
			auto uri = st.value("image");
			if (uri.startsWith("data:image/") && uri.contains(',')) {
				auto data = QByteArray::fromBase64(uri.section(',', 1).toLatin1());
				QBuffer buf(&data);
				buf.open(QIODevice::ReadOnly);
				QImageReader reader(&buf);
				auto size = reader.size();
				auto cost = qint64(size.width()) * size.height() * 4;
				if (size.isValid() && cost > 0 && cost <= budget) {
					budget -= cost;
					s.image = reader.read();
				}
			}
			if (s.image.isNull())
				warn(page, "部分图片未加载");
		} else if (st.contains("ellipse") || kind == "ellipse")
			s.path.addEllipse(r);
		else if (st.contains("rhombus") || kind == "rhombus") {
			s.path.moveTo(r.center().x(), r.top());
			s.path.lineTo(r.right(), r.center().y());
			s.path.lineTo(r.center().x(), r.bottom());
			s.path.lineTo(r.left(), r.center().y());
			s.path.closeSubpath();
		} else if (st.contains("triangle") || kind == "triangle") {
			s.path.moveTo(r.topLeft());
			s.path.lineTo(r.right(), r.center().y());
			s.path.lineTo(r.bottomLeft());
			s.path.closeSubpath();
		} else if (!plain) {
			if (!kind.isEmpty() && kind != "rectangle")
				warn(page, "部分图形用矩形近似");
			if (st.value("rounded") == "1")
				s.path.addRoundedRect(r, 8, 8);
			else
				s.path.addRect(r);
		}
		QRectF box = s.path.boundingRect();
		if (!s.label.isEmpty() || !s.image.isNull())
			box = box.united(s.rect);
		if (!s.path.isEmpty() || !box.isEmpty())
			page.bounds = page.bounds.united(box.adjusted(-3, -3, 3, 3));
		page.shapes.append(s);
	}
	page.bounds = page.bounds.isEmpty() ? QRectF(0, 0, 600, 360) : page.bounds.adjusted(-14, -14, 14, 14);
	return true;
}
QString readDiagram(const QByteArray &xml, QVector<Page> &pages) {
	pages.clear();
	QDomDocument doc;
	if (xml.size() > 24 * 1024 * 1024 || !parse(doc, xml))
		return "无法解析图纸 XML，或文件超过 24 MiB";
	auto root = doc.documentElement();
	int budget = 64 * 1024 * 1024;
	QVector<Page> result;
	bool single = root.tagName() == "mxGraphModel";
	for (auto e = single ? root : root.firstChildElement("diagram"); !e.isNull();
		 e = e.nextSiblingElement("diagram")) {
		Page page;
		page.name = e.attribute("name", QString("第 %1 页").arg(result.size() + 1));
		QDomDocument inner;
		auto model = single ? e : e.firstChildElement("mxGraphModel");
		if (model.isNull()) {
			auto bytes = inflate64(e.text().toLatin1(), budget);
			budget -= bytes.size();
			if (!parse(inner, bytes))
				return "压缩页面无效或超过解压限制";
			model = inner.documentElement();
		}
		if (result.size() >= 128 || model.tagName() != "mxGraphModel" || !pageOf(model, page, budget))
			return "图纸结构不支持或超出限制";
		result.append(page);
	}
	if (result.isEmpty())
		return "没有可显示的图纸页面";
	pages.swap(result);
	return {};
}
void Page::paint(QPainter &p, const QString &layer) const {
	p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing | QPainter::SmoothPixmapTransform);
	for (const auto &s : shapes) {
		if (hidden.contains(s.layer) || (!layer.isEmpty() && layer != s.layer))
			continue;
		p.save();
		if (s.rotation) {
			auto c = s.rect.center();
			p.translate(c);
			p.rotate(s.rotation);
			p.translate(-c);
		}
		if (!s.image.isNull())
			p.drawImage(s.rect, s.image);
		p.setPen(s.stroke.isValid() ? QPen(s.stroke, s.width, s.dashed ? Qt::DashLine : Qt::SolidLine)
									: QPen(Qt::NoPen));
		p.setBrush(s.fill.isValid() ? QBrush(s.fill) : QBrush(Qt::NoBrush));
		p.drawPath(s.path);
		if (!s.label.isEmpty()) {
			p.setFont(s.font);
			p.setPen(s.ink);
			p.drawText(s.rect.adjusted(2, 0, -2, 0), s.align | Qt::TextDontClip, s.label);
		}
		p.restore();
	}
}
QImage Page::raster(int w, int h) const {
	if (bounds.isEmpty())
		return {};
	double scale = qMin(2., qMin(w / bounds.width(), h / bounds.height()));
	QImage image(qMax(1, int(std::ceil(bounds.width() * scale))), qMax(1, int(std::ceil(bounds.height() * scale))),
				 QImage::Format_ARGB32_Premultiplied);
	image.fill(paper);
	QPainter p(&image);
	p.scale(scale, scale);
	p.translate(-bounds.topLeft());
	paint(p);
	p.end();
	return image;
}
static QString n(double value) {
	return QString::number(value, 'f', 2);
}
static QString col(QColor c) {
	return c.isValid() ? c.name() : QStringLiteral("none");
}
QByteArray Page::svg(const QByteArray &wave) const {
	QByteArray out;
	QXmlStreamWriter x(&out);
	x.writeStartElement("svg");
	x.writeDefaultNamespace("http://www.w3.org/2000/svg");
	x.writeAttribute("viewBox",
					 n(bounds.x()) + " " + n(bounds.y()) + " " + n(bounds.width()) + " " + n(bounds.height()));
	auto rect = [&](QRectF r) {
		x.writeAttribute("x", n(r.x()));
		x.writeAttribute("y", n(r.y()));
		x.writeAttribute("width", n(r.width()));
		x.writeAttribute("height", n(r.height()));
	};
	x.writeAttribute("width", n(bounds.width()));
	x.writeAttribute("height", n(bounds.height()));
	if (!wave.isEmpty()) {
		x.writeStartElement("metadata");
		x.writeAttribute("data-wavedrom", "1");
		x.writeCharacters(QString::fromLatin1(wave.toBase64()));
		x.writeEndElement();
	}
	x.writeEmptyElement("rect");
	rect(bounds);
	x.writeAttribute("fill", paper.name());
	for (const auto &s : shapes) {
		if (hidden.contains(s.layer))
			continue;
		x.writeStartElement("g");
		if (s.rotation)
			x.writeAttribute("transform", "rotate(" + n(s.rotation) + " " + n(s.rect.center().x()) + " " +
											  n(s.rect.center().y()) + ")");
		if (!s.path.isEmpty()) {
			QString d;
			for (int i = 0; i < s.path.elementCount(); ++i) {
				auto e = s.path.elementAt(i);
				d += (e.isMoveTo() ? "M" : e.isLineTo() ? "L" : e.isCurveTo() ? "C" : " ") + n(e.x) + " " + n(e.y);
			}
			x.writeEmptyElement("path");
			x.writeAttribute("d", d);
			x.writeAttribute("fill", col(s.fill));
			x.writeAttribute("stroke", col(s.stroke));
			x.writeAttribute("stroke-width", n(s.width));
			if (s.dashed)
				x.writeAttribute("stroke-dasharray", "5 4");
		}
		if (!s.image.isNull()) {
			x.writeEmptyElement("image");
			rect(s.rect);
			x.writeAttribute("href", "data:image/png;base64," + QString::fromLatin1(png(s.image, {}).toBase64()));
		}
		if (!s.label.isEmpty()) {
			const bool left = s.align & Qt::AlignLeft, right = s.align & Qt::AlignRight;
			auto lines = s.label.split('\n');
			double fs = s.font.pixelSize(), y = s.rect.center().y() + fs * (0.35 - (lines.size() - 1) * 0.6);
			for (auto line : lines) {
				x.writeStartElement("text");
				x.writeAttribute("x", n(left	? s.rect.left() + 2
										: right ? s.rect.right() - 2
												: s.rect.center().x()));
				x.writeAttribute("y", n(y));
				x.writeAttribute("text-anchor", left ? "start" : right ? "end" : "middle");
				x.writeAttribute("font-family", "sans-serif");
				x.writeAttribute("font-size", n(fs));
				x.writeAttribute("fill", col(s.ink));
				if (s.font.bold())
					x.writeAttribute("font-weight", "bold");
				x.writeCharacters(line);
				x.writeEndElement();
				y += fs * 1.2;
			}
		}
		x.writeEndElement();
	}
	x.writeEndElement();
	return out;
}
QByteArray png(const QImage &image, const QByteArray &wave) {
	QByteArray output;
	QBuffer buf(&output);
	buf.open(QIODevice::WriteOnly);
	if (!image.save(&buf, "PNG"))
		return {};
	buf.close();
	if (!wave.isEmpty()) {
		const auto data = QByteArray("iTXtWaveJSON\0\0\0\0\0", 17) + wave;
		quint32 len = qToBigEndian(quint32(data.size() - 4)),
				crc = qToBigEndian(
					quint32(crc32(0, reinterpret_cast<const Bytef *>(data.constData()), data.size())));
		output.insert(output.size() - 12, QByteArray(reinterpret_cast<char *>(&len), 4) + data +
											  QByteArray(reinterpret_cast<char *>(&crc), 4));
	}
	return output;
}
QByteArray embeddedWave(const QByteArray &input) {
	if (input.startsWith("\211PNG")) {
		for (int pos = 8; pos + 12 <= input.size();) {
			quint32 len = qFromBigEndian<quint32>(input.constData() + pos);
			if (len > quint32(input.size() - pos - 12))
				break;
			auto type = input.mid(pos + 4, 4), data = input.mid(pos + 8, len);
			if (data.startsWith(QByteArray("WaveJSON\0", 9))) {
				if (type == "tEXt")
					return data.mid(9);
				if (type == "iTXt" && data.size() > 13 && !data.at(9)) {
					int loc = data.indexOf('\0', 11);
					if (loc >= 0 && (loc = data.indexOf('\0', loc + 1)) >= 0)
						return data.mid(loc + 1);
				}
			}
			pos += len + 12;
		}
	} else {
		QXmlStreamReader x(input);
		while (!x.atEnd()) {
			if (x.readNext() == QXmlStreamReader::DTD)
				break;
			if (x.isStartElement() && x.name() == QLatin1String("metadata") &&
				x.attributes().hasAttribute("data-wavedrom"))
				return QByteArray::fromBase64(x.readElementText().toLatin1());
		}
	}
	return {};
}
} // namespace svdiag
