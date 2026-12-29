#pragma once
#include <QColor>
#include <QHash>
#include <QRect>
#include <QStringList>

namespace svedit {
struct SheetStyle {
	QColor ink, fill;
	QString family;
	qreal pointSize = 0;
	bool bold = false, italic = false;
	int format = 0;
};
struct SheetCell {
	QString text, formula;
	int style = -1;
};
struct Sheet {
	QString name;
	int rows = 0, columns = 0;
	QHash<int, SheetCell> cells;
	QVector<QRect> spans;
	QHash<int, int> widths;
	static int key(int row, int col) { return row * 16384 + col; }
};
struct Workbook {
	QVector<Sheet> sheets;
	QVector<SheetStyle> styles;
	QString encoding;
	QString load(const QByteArray &bytes, bool csv);
	static QString columnName(int col);
};
}
