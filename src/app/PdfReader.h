#pragma once

#include <QByteArray>
#include <QImage>
#include <QVector>

class QTreeWidget;

namespace svedit {

// All PDFium calls stay on the UI thread. Keep only the displayed page open.
class PdfReader {
public:
	PdfReader() = default;
	~PdfReader();
	Q_DISABLE_COPY(PdfReader)
	QString open(const QByteArray &data);
	void outline(QTreeWidget *tree) const;
	int count() const { return m_count; }
	bool showPage(int index);
	QSizeF size() const;
	QImage render(QSize pixels) const;
	struct Range { int start = 0, length = 0; };
	QVector<Range> find(int index, const QString &query) const;
	QVector<QRectF> rectangles(Range range) const;
	int character(QPointF point) const;
	QString text(Range range) const;

private:
	void closePage();
	QByteArray m_data;
	void *m_doc = nullptr;
	void *m_page = nullptr;
	void *m_text = nullptr;
	int m_count = 0;
};

} // namespace svedit
