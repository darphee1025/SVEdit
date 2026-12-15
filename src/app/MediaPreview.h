#pragma once

#include "app/PdfReader.h"
#include <QWidget>
#include <memory>

class QAction;
class QLabel;
class QLineEdit;
class QScrollArea;
class QSpinBox;
class QTimer;
class QTreeWidget;
namespace svwave { class WaveView; }
namespace svdiag { class Viewer; }
namespace lunasvg { class Document; }

namespace svedit {
class EditorView;
class SheetView;

class MediaPreview final : public QWidget {
	Q_OBJECT
public:
	explicit MediaPreview(EditorView *editor);
	~MediaPreview() override;
	void load(const QByteArray &bytes);
	void toggleSource();
	bool focusSearch();
	int pageIndex() const;
	void restorePage(int index);

signals:
	void activated();
	void locate(const QString &label);

protected:
	bool eventFilter(QObject *object, QEvent *event) override;
	void showEvent(QShowEvent *) override;

private:
	void render();
	void zoom(double factor);
	void page(int number);
	void search();
	void scanPage();
	void selectHit(int step);
	void highlight(PdfReader::Range range);
	void copy();
	void error(const QString &message);

	EditorView *m_editor;
	SheetView *m_sheet = nullptr;
	svwave::WaveView *m_sim = nullptr;
	svdiag::Viewer *m_drawing = nullptr;
	bool m_wave = false;
	bool m_csv = false;
	QScrollArea *m_scroll;
	QLabel *m_canvas, *m_scale, *m_status;
	QTimer *m_resize, *m_scan;
	QTreeWidget *m_outline = nullptr;
	QSpinBox *m_number = nullptr;
	QLineEdit *m_query = nullptr;
	QLabel *m_results = nullptr;
	QAction *m_select = nullptr;
	std::unique_ptr<PdfReader> m_pdf;
	std::unique_ptr<lunasvg::Document> m_svg;
	QImage m_png;
	QPixmap m_original;
	QSizeF m_size;
	bool m_fit = true;
	double m_zoom = 1;
	QPoint m_origin, m_offset;
	bool m_panning = false;
	int m_anchor = -1;
	PdfReader::Range m_selection;
	QVector<QRectF> m_marks;
	struct Hit { int page; PdfReader::Range range; };
	QVector<Hit> m_hits;
	int m_hit = -1, m_next = 0;
};
} // namespace svedit
