#include "Diagram.h"
#include <QJsonDocument>
#include <QXmlStreamWriter>
#include <QRegularExpression>
#include <cmath>

namespace svdiag {
QStringList Row::labels() const {
	auto v = fields.value("data");
	if (v.isString())
		return v.toString().split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
	QStringList labels;
	for (auto label : v.toArray())
		labels << label.toVariant().toString();
	return labels;
}
int Wave::columns() const {
	int n = 1;
	for (const auto &r : rows)
		n = qMax(n, int(r.wave().size()));
	return n;
}
QString Wave::parse(const QByteArray &data) {
	if (data.size() > 2 * 1024 * 1024)
		return "WaveJSON 超过 2 MiB";
	QJsonParseError err;
	auto doc = QJsonDocument::fromJson(data, &err);
	if (err.error != QJsonParseError::NoError)
		return QString("JSON 字节 %1：%2").arg(err.offset).arg(err.errorString());
	Wave next;
	next.root = doc.object();
	int total = 0;
	std::function<bool(QJsonArray, QString)> flatten = [&](QJsonArray array, QString group) {
		for (auto v : array) {
			if (v.isArray()) {
				auto g = v.toArray();
				if (g.size() < 2 || !g.first().isString() || group.size() > 256)
					return false;
				auto name = g.takeAt(0).toString();
				if (name.size() > 256)
					return false;
				if (name.isEmpty() || !flatten(g, group.isEmpty() ? name : group + " / " + name))
					return false;
			} else if (v.isObject()) {
				Row row{group, v.toObject()};
				if (row.fields.contains("wave") && !row.fields.value("wave").isString())
					return false;
				if (row.fields.value("node").toString().size() > 512)
					return false;
				if (row.fields.contains("assign") || row.fields.contains("reg"))
					return false;
				double period = row.fields.value("period").toDouble(1);
				if (period < 0.05 || period > 64 || std::abs(row.fields.value("phase").toDouble()) > 1024)
					return false;
				total += row.wave().size();
				if (total > 12000 || row.wave().size() > 512 || next.rows.size() >= 128 || row.name().size() > 256)
					return false;
				next.rows.append(row);
			} else
				return false;
		}
		return true;
	};
	if (!flatten(next.root.value("signal").toArray(), {}) || next.rows.isEmpty())
		return "需要 WaveJSON signal 数组，最多 128 行、512 拍、12000 个波形格，period 为 0.05 至 64";
	if (next.root.value("edge").toArray().size() > 512)
		return "箭头超过 512 条";
	*this = next;
	return {};
}
QByteArray Wave::json() const {
	auto out = root;
	std::function<QJsonArray(int &, QString)> build = [&](int &i, QString prefix) {
		QJsonArray arr;
		while (i < rows.size()) {
			const auto &row = rows[i];
			if (row.group == prefix) {
				arr.append(row.fields);
				++i;
				continue;
			}
			QString base = prefix.isEmpty() ? QString() : prefix + " / ";
			if (!row.group.startsWith(base))
				break;
			auto name = row.group.mid(base.size()).section(" / ", 0, 0);
			if (name.isEmpty()) {
				arr.append(row.fields);
				++i;
				continue;
			}
			auto children = build(i, base + name);
			children.prepend(name);
			arr.append(children);
		}
		return arr;
	};
	int i = 0;
	out["signal"] = build(i, {});
	return QJsonDocument(out).toJson();
}
namespace {
QString f(double d) {
	return QString::number(d, 'f', 2);
}
struct Drawing {
	QByteArray xml;
	QXmlStreamWriter x{&xml};
	int id = 1;
	Drawing() {
		x.writeStartElement("mxfile");
		x.writeAttribute("host", "SVEdit");
		x.writeStartElement("diagram");
		x.writeAttribute("name", "Timing");
		x.writeStartElement("mxGraphModel");
		x.writeAttribute("grid", "0");
		x.writeAttribute("page", "0");
		x.writeStartElement("root");
		x.writeEmptyElement("mxCell");
		x.writeAttribute("id", "0");
		x.writeEmptyElement("mxCell");
		x.writeAttribute("id", "1");
		x.writeAttribute("parent", "0");
	}
	void cell(QRectF r, QString style, QString text = {}) {
		x.writeStartElement("mxCell");
		x.writeAttribute("id", QString::number(++id));
		x.writeAttribute("value", text);
		x.writeAttribute("parent", "1");
		x.writeAttribute("vertex", "1");
		x.writeAttribute("style", style + ";html=0;");
		x.writeEmptyElement("mxGeometry");
		x.writeAttribute("as", "geometry");
		x.writeAttribute("x", f(r.x()));
		x.writeAttribute("y", f(r.y()));
		x.writeAttribute("width", f(r.width()));
		x.writeAttribute("height", f(r.height()));
		x.writeEndElement();
	}
	void text(double x, double y, double w, QString value, QString align = "center", QString color = "#193752",
			  int size = 13) {
		if (!value.isEmpty())
			cell({x, y - 12, w, 24},
				 "text;align=" + align + ";verticalAlign=middle;fontSize=" + QString::number(size) +
					 ";fontColor=" + color,
				 value);
	}
	void line(QPointF a, QPointF b, QString color, double width = 1, QString arrows = "none",
			  QString start = "none") {
		x.writeStartElement("mxCell");
		x.writeAttribute("id", QString::number(++id));
		x.writeAttribute("parent", "1");
		x.writeAttribute("edge", "1");
		x.writeAttribute("style", "endArrow=" + arrows + ";startArrow=" + start + ";strokeColor=" + color +
									  ";strokeWidth=" + f(width) + ";html=0;");
		x.writeStartElement("mxGeometry");
		x.writeAttribute("as", "geometry");
		x.writeAttribute("relative", "1");
		for (const auto &name : QStringList{"sourcePoint", "targetPoint"}) {
			auto p = name == "sourcePoint" ? a : b;
			x.writeEmptyElement("mxPoint");
			x.writeAttribute("as", name);
			x.writeAttribute("x", f(p.x()));
			x.writeAttribute("y", f(p.y()));
		}
		x.writeEndElement();
		x.writeEndElement();
	}
	void path(QVector<QPointF> points, QString color, QString fill = "none") {
		if (points.size() < 2)
			return;
		auto box = QPolygonF(points).boundingRect().adjusted(-1, -1, 1, 1);
		QByteArray d;
		QXmlStreamWriter w(&d);
		w.writeStartElement("shape");
		w.writeAttribute("w", f(box.width()));
		w.writeAttribute("h", f(box.height()));
		w.writeAttribute("strokewidth", "inherit");
		w.writeStartElement("background");
		w.writeStartElement("path");
		for (int i = 0; i < points.size(); ++i) {
			w.writeEmptyElement(i ? "line" : "move");
			w.writeAttribute("x", f(points[i].x() - box.left()));
			w.writeAttribute("y", f(points[i].y() - box.top()));
		}
		if (fill != "none")
			w.writeEmptyElement("close");
		w.writeEndElement();
		w.writeEndElement();
		w.writeStartElement("foreground");
		w.writeEmptyElement(fill == "none" ? "stroke" : "fillstroke");
		w.writeEndElement();
		w.writeEndElement();
		cell(box, "shape=stencil(" + QString::fromLatin1(compressed(d)) +
					  ");strokeWidth=1.6;strokeColor=" + color + ";fillColor=" + fill);
	}
};
} // namespace
QByteArray Wave::drawio() const {
	Drawing d;
	const double pitch = 54 * qBound(0.25, root.value("config").toObject().value("hscale").toDouble(1), 8.);
	double left = 154, end = left + pitch * columns(), top = 60;
	for (auto &r : rows) {
		auto o = r.fields;
		end = qMax(end,
				   left + pitch * (r.wave().size() * o.value("period").toDouble(1) - o.value("phase").toDouble()));
	}
	const auto head = root.value("head").toObject();
	d.text(8, 15, end, head.value("text").toString(), "left", "#12385B", 16);
	qint64 tick = head.value("tick").toInt();
	double y = top;
	QString group;
	for (auto &r : rows) {
		if (group != r.group && !r.group.isEmpty())
			y += 25;
		group = r.group;
		y += 43;
	}
	for (int j = 0; j <= qMin(2048, int((end - left) / pitch + 0.01)); ++j) {
		const double x = left + j * pitch;
		d.line({x, 42}, {x, y - 20}, "#D6E1EA");
		if (x < end - 1)
			d.text(x, 32, pitch, QString::number(tick + j), "center", "#64798E", 11);
	}
	group.clear();
	y = top;
	QMap<QChar, QPointF> nodes;
	const QStringList fills = {"#D4E9FF", "#FFE7A8", "#C5F0DA", "#FBD0D8",
							   "#DDDBFF", "#FFE1C4", "#D6F4F7", "#E7EAF1"};
	for (const auto &row : rows) {
		if (row.group != group && !row.group.isEmpty()) {
			d.text(6, y - 4, left - 6, row.group, "left", "#087F72", 12);
			y += 25;
		}
		group = row.group;
		auto wave = row.wave(), node = row.fields.value("node").toString();
		auto labels = row.labels();
		const double step = pitch * row.fields.value("period").toDouble(1);
		const double origin = left - pitch * row.fields.value("phase").toDouble();
		auto color = QColor(row.fields.value("color").toString());
		const QString ink = color.isValid() ? color.name() : QString("#145D86");
		d.text(0, y, left - 14, row.name(), "right", ink, 14);
		int label = 0;
		double prev = 0;
		for (int i = 0; i < wave.size();) {
			int j = i + 1;
			while (j < wave.size() && (wave[j] == '.' || wave[j] == '|'))
				++j;
			auto kind = wave.at(i);
			const double a = origin + i * step, b = origin + j * step;
			const double high = y - 11, low = y + 11;
			if (QString("pPnN").contains(kind)) {
				bool pos = kind.toLower() == 'p';
				double h = pos ? high : low, l = pos ? low : high;
				if (i && prev != l)
					d.line({a, prev}, {a, l}, ink, 1.6);
				for (int k = i; k < j; ++k) {
					double x = origin + k * step;
					d.path({{x, l}, {x, h}, {x + step / 2, h}, {x + step / 2, l}, {x + step, l}}, ink);
					if (kind.isUpper())
						d.line({x, l}, {x, h}, ink, 1.5, "classic");
				}
				prev = l;
			} else if (QString("01lLhHud").contains(kind)) {
				double v = QString("1hHu").contains(kind) ? high : low;
				if (i && prev != v)
					d.line({a, prev}, {a, v}, ink, 1.7, kind.isUpper() ? "classic" : "none");
				d.line({a, v}, {b, v}, ink, 1.7);
				prev = v;
			} else if (kind == 'z') {
				if (i)
					d.line({a, prev}, {a, y}, ink, 1.4);
				d.line({a, y}, {b, y}, "#8B5BA7", 1.8);
				prev = y;
			} else {
				double pad = qMin(6., (b - a) * 0.24);
				bool data = QString("=23456789").contains(kind);
				QString fill = data ? fills.value(kind == '=' ? 0 : kind.digitValue() - 2) : QString("#E4EAF0");
				d.path({{a, y}, {a + pad, high}, {b - pad, high}, {b, y}, {b - pad, low}, {a + pad, low}}, ink,
					   fill);
				d.text(a, y, b - a, data ? labels.value(label++) : QString("X"), "center",
					   data ? "#1B334A" : "#687F92");
				prev = y;
			}
			for (int k = i; k < j; ++k) {
				double x = origin + k * step;
				if (wave[k] == '|') {
					d.path({{x - 4, y + 15}, {x + 3, y - 15}}, "#798899");
					d.path({{x + 1, y + 15}, {x + 8, y - 15}}, "#798899");
				}
				if (k < node.size() && node[k] != '.') {
					nodes[node[k]] = {x, y};
					if (!node[k].isUpper())
						d.text(x - 9, y + 17, 18, QString(node[k]), "center", "#88508C", 10);
				}
			}
			i = j;
		}
		y += 43;
	}
	for (auto item : root.value("edge").toArray()) {
		auto edge = item.toString().trimmed(), spec = edge.section(' ', 0, 0);
		if (spec.size() < 2 || !nodes.contains(spec.front()) || !nodes.contains(spec.back()))
			continue;
		QPointF a = nodes[spec.front()], b = nodes[spec.back()], center = (a + b) * 0.5;
		QString arrow = spec.contains('>') ? "classic" : "none", start = spec.contains('<') ? "classic" : "none";
		if (spec.contains('|')) {
			d.line(a, {center.x(), a.y()}, "#BB5032", 1.3, "none", start);
			d.line({center.x(), a.y()}, {center.x(), b.y()}, "#BB5032", 1.3);
			d.line({center.x(), b.y()}, b, "#BB5032", 1.3, arrow);
		} else
			d.line(a, b, "#BB5032", 1.3, arrow, start);
		d.text(center.x() - 75, center.y() - 10, 150, edge.section(' ', 1), "center", "#AB4123", 12);
	}
	d.text(8, y, end, root.value("foot").toObject().value("text").toString(), "left");
	d.x.writeEndDocument();
	return d.xml;
}
QMap<QString, QByteArray> Wave::examples() {
	QMap<QString, QByteArray> examples;
	auto add = [&](QString name, QStringList lines) {
		Wave w;
		for (auto line : lines) {
			auto a = line.split(' ');
			QJsonObject f{{"name", a[0]}, {"wave", a[1]}};
			if (a.size() > 2)
				f["data"] = QJsonArray::fromStringList(a.mid(2));
			w.rows.append(Row{{}, f});
		}
		int n = w.columns();
		for (auto &r : w.rows)
			r.fields["wave"] = r.wave().leftJustified(n, '.');
		w.root["head"] = QJsonObject{{"text", name}, {"tick", 0}};
		examples[name] = w.json();
	};
	add("握手 · Ready / Valid",
		{"clk p.......", "rst_n 0.1.....", "valid 0..1..0.", "ready 0...1..0", "data[7:0] x..3..x. 0x55"});
	add("时钟与复位", {"clk P.......", "rst_n 0..1....", "enable 0....1.."});
	add("Setup & Hold", {"clk 0..1..0.", "D x.3..x.. Data", "Q x..4.... Data"});
	auto setup = QJsonDocument::fromJson(examples["Setup & Hold"]).object();
	auto sig = setup["signal"].toArray();
	auto c = sig[0].toObject();
	c["node"] = "...B....";
	sig[0] = c;
	c = sig[1].toObject();
	c["node"] = "..A..C..";
	sig[1] = c;
	setup["signal"] = sig;
	setup["edge"] = QJsonArray{"A<->B Setup", "B<->C Hold"};
	examples["Setup & Hold"] = QJsonDocument(setup).toJson();
	add("单脉冲", {"clk p.......", "pulse 0..10..."});
	for (int m = 0; m < 4; m++) {
		QString idle = m < 2 ? "0" : "1", clock = m < 2 ? "p" : "n";
		add("SPI Mode " + QString::number(m),
			{"CS_N 10........1", "SCLK " + idle + "." + clock + "......." + idle,
			 (m % 2 ? "MOSI x.34343434x" : "MOSI x34343434x.") + QString(" D7 D6 D5 D4 D3 D2 D1 D0"),
			 "MISO z.3.......z RX"});
	}
	add("I2C", {"SCL 1.0p.......01", "SDA 10.3......0.1 ADDR"});
	add("UART", {"TX 10343434341 D0 D1 D2 D3 D4 D5 D6 D7"});
	add("APB", {"PCLK p.......", "PSEL 01.0....", "PENABLE 0.10....", "PREADY 1.......", "PADDR x3.x.... ADDR",
				"PWDATA x4.x.... DATA"});
	add("AXI-Lite · 写", {"ACLK p.......", "AWVALID 010.....", "AWREADY 1.......", "WVALID 0.10....",
						  "WREADY 1.......", "BVALID 0...10..", "BREADY 1......."});
	add("寄存器读", {"clk p.......", "rd_en 010.....", "addr x3x..... ADDR", "rdata x.4.x... DATA"});
	add("寄存器写", {"clk p.......", "wr_en 010.....", "addr x3x..... ADDR", "wdata x4x..... DATA"});
	add("W1C", {"clk p.......", "status 1..0....", "write 0.10....", "wdata x.4x.... 1"});
	add("OTP · Read", {"clk p.......", "read 010.....", "busy 01..0...", "valid 0...10..", "data x...3x.. DATA"});
	add("OTP · Program", {"clk p.......", "request 010.....", "busy 01....0.", "done 0.....10"});
	add("OTP · Reload", {"clk p.......", "reload 010.....", "valid 0....1.."});
	add("Power On", {"power_good 0.1.....", "rst_n 0...1...", "ready 0.....1."});
	add("状态跳转", {"clk p.......", "state 2.3..4.2 IDLE BUSY DONE IDLE"});
	return examples;
}
QByteArray Wave::fromRtl(const QString &src) {
	Wave w;
	static const QRegularExpression decl(
		R"(\b(input|output|inout|wire|logic|reg)\s+(?:(?:logic|reg|wire|signed|unsigned)\s+)*(\[[^\]\n]+\])?\s*([A-Za-z_]\w*))");
	auto matches = decl.globalMatch(src);
	QSet<QString> names;
	while (matches.hasNext() && w.rows.size() < 128) {
		auto m = matches.next();
		auto name = m.captured(3);
		if (names.contains(name))
			continue;
		names.insert(name);
		w.rows.append(Row{m.captured(1), QJsonObject{{"name", name + m.captured(2)}, {"wave", "x......."}}});
	}
	return w.rows.isEmpty() ? QByteArray() : w.json();
}
} // namespace svdiag
