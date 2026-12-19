#include "Diagram.h"
#include <QMessageBox>
#include "../../standalone/svwave/WaveView.h"
#include "app/MediaPreview.h"
#include "doc/DocumentService.h"
#include "app/SheetView.h"
#include "editor/EditorView.h"
#include "resources/ResourcePaths.h"
#include <lunasvg.h>

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QClipboard>
#include <QFileInfo>
#include <QFile>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <cmath>

namespace svedit {

MediaPreview::MediaPreview(EditorView *editor) : QWidget(editor), m_editor(editor),
	m_scroll(new QScrollArea(this)), m_canvas(new QLabel), m_scale(new QLabel(this)),
	m_status(new QLabel(this)), m_resize(new QTimer(this)), m_scan(new QTimer(this)) {
	setObjectName("mediaPreview");
	setAutoFillBackground(true);
	setGeometry(editor->rect());
	editor->installEventFilter(this);
	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	auto bar = new QToolBar(this);
	layout->addWidget(bar);
	auto split = new QSplitter(this);
	layout->addWidget(split, 1);
	const QString ext = QFileInfo(editor->filePath()).suffix().toLower();
	if (DocumentService::waveformPath(editor->filePath())) {
		delete split;
		bar->hide();
		m_scroll->hide();
		m_scroll->setWidget(m_canvas);
		m_scale->hide();
		m_status->hide();
		// Keep the cursor readout clear of Scintilla's scroll bars.
		editor->viewport()->installEventFilter(this);
		setGeometry(editor->viewport()->geometry());
		m_sim = new svwave::WaveView(this);
		layout->addWidget(m_sim, 1);
		for (auto *child : m_sim->findChildren<QWidget *>())
			child->installEventFilter(this);
		editor->setFocusProxy(m_sim);
		return;
	}
	m_wave = ext == "wavejson" || ext == "wavedrom" || ext == "json";
	if (m_wave || ext == "drawio" || ext == "xml") {
		delete split;
		m_scroll->hide();
		m_scroll->setWidget(m_canvas);
		m_scale->hide();
		m_status->setTextFormat(Qt::PlainText);
		m_status->hide();
		layout->addWidget(m_status);
		m_drawing = new svdiag::Viewer(this);
		layout->addWidget(m_drawing, 1);
		connect(m_drawing, &svdiag::Viewer::locate, this, &MediaPreview::locate);
		if (m_wave) {
			bar->addAction("编辑时序图…", this, [this] {
				const auto before = m_editor->documentText().toUtf8();
				auto data = before;
				if (m_editor->writeProtected()) {
					QMessageBox::information(this, "时序图", "文档只读");
					return;
				}
				if (!svdiag::editWave(this, data) || data == before)
					return;
				if (m_editor->documentText().toUtf8() != before ||
					!m_editor->replaceRangeWithText(0, before.size(), QString::fromUtf8(data)))
					QMessageBox::warning(this, "时序图", "文档已变化或不可写，未应用修改");
				else
					load(data);
			})->setObjectName("editTiming");
			bar->addAction("源码", this, &MediaPreview::toggleSource);
			m_resize->setSingleShot(true);
			connect(editor, &EditorView::textModified, this, [this] {
				if (!isHidden()) m_resize->start(150);
			});
			connect(m_resize, &QTimer::timeout, this, [this] { load(m_editor->documentText().toUtf8()); });
		} else {
			bar->hide();
		}
		for (auto child : findChildren<QWidget *>())
			child->installEventFilter(this);
		editor->setFocusProxy(m_drawing);
		return;
	}
	m_csv = ext == "csv";
	if (m_csv || ext == "xlsx") {
		delete split;
		m_scroll->hide();
		m_scroll->setWidget(m_canvas);
		m_status->hide();
		m_scale->hide();
		if (m_csv)
			bar->addAction("源码", this, &MediaPreview::toggleSource);
		m_sheet = new SheetView(this,bar);
		layout->addWidget(m_sheet,1);
		for (auto child : findChildren<QWidget *>())
			child->installEventFilter(this);
		editor->setFocusProxy(m_sheet);
		return;
	}
	if (ext == "svg")
		bar->addAction("源码", this, &MediaPreview::toggleSource);
	if (ext == "pdf") {
		m_outline = new QTreeWidget(split);
		m_outline->setObjectName("pdfOutline");
		m_outline->setHeaderHidden(true);
		m_outline->setMinimumWidth(0);
		m_outline->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
		connect(m_outline, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
			int index = item->data(0, Qt::UserRole).toInt();
			if (index >= 0)
				m_number->setValue(index + 1);
		});
		bar->addAction("目录", this, [this] { m_outline->setVisible(m_outline->isHidden()); });
		m_number = new QSpinBox(this);
		m_number->setObjectName("pdfPage");
		m_number->setKeyboardTracking(false);
		bar->addAction("上一页", m_number, &QSpinBox::stepDown);
		bar->addWidget(m_number);
		bar->addAction("下一页", m_number, &QSpinBox::stepUp);
		connect(m_number, qOverload<int>(&QSpinBox::valueChanged), this, &MediaPreview::page);
		auto find = new QHBoxLayout;
		layout->insertLayout(1, find);
		m_query = new QLineEdit(this);
		m_query->setObjectName("pdfSearch");
		m_query->setClearButtonEnabled(true);
		m_query->setPlaceholderText("全文搜索，回车查找下一处");
		m_results = new QLabel(this);
		find->addWidget(m_query, 1);
		find->addWidget(m_results);
		connect(m_query, &QLineEdit::textChanged, this, &MediaPreview::search);
		connect(m_query, &QLineEdit::returnPressed, this, [this] { selectHit(1); });
		connect(m_scan, &QTimer::timeout, this, &MediaPreview::scanPage);
	}
	bar->addAction("−", this, [this] { zoom(m_zoom / 1.25); });
	bar->addWidget(m_scale);
	bar->addAction("+", this, [this] { zoom(m_zoom * 1.25); });
	bar->addAction("100%", this, [this] { zoom(1); });
	bar->addAction("适应窗口", this, [this] { m_fit = true; render(); });
	if (m_query) {
		m_select = bar->addAction("选取文字");
		m_select->setCheckable(true);
		connect(m_select, &QAction::toggled, this, [this](bool enabled) {
			m_canvas->setCursor(enabled ? Qt::IBeamCursor : Qt::OpenHandCursor);
		});
		bar->addAction("复制", this, &MediaPreview::copy);
		bar->addAction("上一处", this, [this] { selectHit(-1); });
		bar->addAction("下一处", this, [this] { selectHit(1); });
	}
	split->addWidget(m_scroll);
	if (m_outline)
		split->setSizes({180, 720});
	m_scroll->setWidget(m_canvas);
	m_scroll->setAlignment(Qt::AlignCenter);
	m_scroll->setFocusPolicy(Qt::StrongFocus);
	m_canvas->setObjectName("mediaCanvas");
	m_canvas->setAutoFillBackground(true);
	m_canvas->setCursor(Qt::OpenHandCursor);
	m_status->setWordWrap(true);
	m_status->setTextFormat(Qt::PlainText);
	m_status->hide();
	layout->insertWidget(1, m_status);
	m_resize->setSingleShot(true);
	connect(m_resize, &QTimer::timeout, this, &MediaPreview::render);
	for (auto child : findChildren<QWidget *>())
		child->installEventFilter(this);
	editor->setFocusProxy(m_scroll);
}

MediaPreview::~MediaPreview() = default;

void MediaPreview::error(const QString &message) {
	m_original = {};
	m_canvas->clear();
	m_canvas->resize(0, 0);
	m_status->setText(message);
	m_status->show();
	m_scale->clear();
}

void MediaPreview::load(const QByteArray &bytes) {
	if (m_sim) { m_sim->open(m_editor->filePath()); return; }
	if (m_drawing) {
		if (!m_wave) {
			m_drawing->load(bytes);
			return;
		}
		svdiag::Wave wave;
		const auto error = wave.parse(bytes);
		m_status->setText(error + "  请切换到源码修改。");
		m_status->setVisible(!error.isEmpty());
		m_drawing->setVisible(error.isEmpty());
		if (error.isEmpty()) m_drawing->load(wave.drawio());
		return;
	}
	if (m_sheet) {
		m_sheet->load(bytes,m_csv);
		return;
	}
	m_status->hide();
	m_hits.clear();
	m_size = {};
	m_marks.clear();
	m_selection = {};
	m_anchor = -1;
	if (m_number) {
		m_scan->stop();
		m_outline->clear();
		m_results->clear();
		m_number->setEnabled(false);
		m_pdf.reset(new PdfReader);
		QString reason = m_pdf->open(bytes);
		if (!reason.isEmpty()) {
			m_pdf.reset();
			error(reason);
			return;
		}
		m_pdf->outline(m_outline);
		m_outline->setVisible(m_outline->topLevelItemCount() > 0 && width() > 600);
		m_number->setEnabled(true);
		QSignalBlocker block(m_number);
		m_number->setRange(1, m_pdf->count());
		m_number->setSuffix(QString(" / %1").arg(m_pdf->count()));
		page(m_number->value());
		search();
		return;
	}
	if (QFileInfo(m_editor->filePath()).suffix().toLower() == "svg") {
		static const bool font = [] {
			const auto path = QFile::encodeName(ResourcePaths::bundledMonoFontFile());
#ifdef Q_OS_LINUX
			return lunasvg_add_font_face_from_file("DejaVu Sans", false, false, path.constData());
#else
			return lunasvg_add_font_face_from_file("Arial", false, false, path.constData());
#endif
		}();
		Q_UNUSED(font);
		m_svg = lunasvg::Document::loadFromData(bytes.constData(), bytes.size());
		if (m_svg)
			m_size = QSizeF(m_svg->width(), m_svg->height());
		if (bytes.contains("foreignObject")) {
			m_status->setText("SVG 含嵌入式 HTML，部分标签可能无法显示");
			m_status->show();
		}
	} else {
		QBuffer buffer;
		buffer.setData(bytes);
		buffer.open(QIODevice::ReadOnly);
		QImageReader reader(&buffer, "png");
		reader.setAutoDetectImageFormat(false);
		const QSize size = reader.size();
		if (!size.isValid() || qint64(size.width()) * size.height() > 64000000) {
			error("PNG 无效或超过 6400 万像素");
			return;
		}
		m_png = reader.read();
		m_size = m_png.size();
	}
	render();
}

void MediaPreview::toggleSource() {
	if (isHidden()) {
		show();
		if (!m_sheet || !m_sheet->legacyCsv())
			load(m_editor->documentText().toUtf8());
		raise();
		QWidget *target = m_drawing ? static_cast<QWidget *>(m_drawing) : m_sheet ? static_cast<QWidget *>(m_sheet) : m_scroll;
		m_editor->setFocusProxy(target);
		target->setFocus();
	} else {
		m_editor->setFocusProxy(nullptr);
		hide();
		m_editor->setFocus();
	}
}

int MediaPreview::pageIndex() const {
	return m_pdf ? m_number->value() - 1 : 0;
}

void MediaPreview::restorePage(int index) {
	if (m_pdf)
		m_number->setValue(qBound(0, index, m_pdf->count() - 1) + 1);
}

void MediaPreview::page(int number) {
	if (!m_pdf)
		return;
	m_selection = {};
	m_marks.clear();
	m_anchor = -1;
	m_pdf->showPage(number - 1);
	m_size = m_pdf->size();
	m_scroll->verticalScrollBar()->setValue(0);
	m_status->hide();
	render();
}

void MediaPreview::showEvent(QShowEvent *) {
	if (m_sim) return;
	if (!m_drawing) {
		m_resize->start(0);
	} else {
		// The startup docks finish sizing after the initial scene is loaded.
		QTimer::singleShot(150, m_drawing, &svdiag::Viewer::fit);
	}
}

void MediaPreview::zoom(double factor) {
	m_fit = false;
	m_zoom = qBound(0.01, factor, 16.);
	render();
}

void MediaPreview::render() {
	if (m_sheet || m_drawing)
		return;
	if (m_size.isEmpty() || !std::isfinite(m_size.width()) || !std::isfinite(m_size.height())) {
		if (m_status->isHidden() || m_svg)
			error("无法显示此页或图片，请检查文件内容");
		return;
	}
	if (!isVisible())
		return;
	if (m_fit) {
		const auto space = m_scroll->size() - QSize(8, 8);
		if (space.isEmpty())
			return;
		m_zoom = qMin(space.width() / m_size.width(), space.height() / m_size.height());
	}
	// Bound both the logical canvas and the high-DPI raster, even for a
	// malformed MediaBox. Render vector content again at every zoom level.
	m_zoom = qMin(m_zoom, 100000. / qMax(m_size.width(), m_size.height()));
	QSize logical = (m_size * m_zoom).toSize().expandedTo(QSize(1, 1));
	const double ratio = qMin(devicePixelRatioF(), qMin(16384. / qMax(logical.width(), logical.height()),
		std::sqrt(16000000. / logical.width() / logical.height())));
	const QSize pixels = (logical * ratio).expandedTo(QSize(1, 1));
	QImage image;
	if (m_pdf) {
		image = m_pdf->render(pixels);
	} else if (m_svg) {
		auto bitmap = m_svg->renderToBitmap(pixels.width(), pixels.height());
		if (bitmap.data())
			image = QImage(bitmap.data(), pixels.width(), pixels.height(), bitmap.stride(),
				QImage::Format_ARGB32_Premultiplied).copy();
	} else {
		image = m_png;
	}
	if (image.isNull()) {
		error("渲染失败");
		return;
	}
	m_original = QPixmap::fromImage(image);
	m_canvas->update();
	m_canvas->resize(logical);
	m_scale->setText(QString::number(qRound(m_zoom * 100)) + "%");
}

bool MediaPreview::focusSearch() {
	if (m_sim) { m_sim->focusSearch(); return true; }
	if (m_drawing) {
		m_drawing->focusSearch();
		return true;
	}
	if (m_sheet) {
		m_sheet->focusSearch();
		return true;
	}
	if (!m_query)
		return false;
	m_query->setFocus();
	m_query->selectAll();
	return true;
}

void MediaPreview::search() {
	m_scan->stop();
	m_next = 0;
	m_hits.clear();
	m_hit = -1;
	highlight({});
	m_results->clear();
	if (m_pdf && !m_query->text().isEmpty()) {
		m_results->setText("搜索中…");
		m_scan->start(150);
	}
}

void MediaPreview::scanPage() {
	// Yield between pages; changing the query cancels the previous scan.
	if (m_scan->interval() != 1)
		m_scan->setInterval(1);
	for (const auto &range : m_pdf->find(m_next, m_query->text())) {
		m_hits.append(Hit{m_next + 1, range});
		if (m_hits.size() >= 10000)
			break;
	}
	if (++m_next >= m_pdf->count() || m_hits.size() >= 10000)
		m_scan->stop();
	if (m_hit < 0 && !m_hits.isEmpty())
		selectHit(1);
	else
		m_results->setText(QString("%1 / %2%3").arg(m_hit + 1).arg(m_hits.size())
			.arg(m_scan->isActive() ? "…" : (m_hits.size() >= 10000 ? "+" : "")));
}

void MediaPreview::selectHit(int step) {
	if (m_hits.isEmpty())
		return;
	m_hit = (m_hit + step + m_hits.size()) % m_hits.size();
	const Hit &hit = m_hits.at(m_hit);
	m_number->setValue(hit.page);
	highlight(hit.range);
	if (!m_marks.isEmpty()) {
		auto center = m_marks.first().center();
		m_scroll->ensureVisible(int(center.x()*m_canvas->width()), int(center.y()*m_canvas->height()));
	}
	m_results->setText(QString("%1 / %2").arg(m_hit + 1).arg(m_hits.size()));
}

void MediaPreview::highlight(PdfReader::Range range) {
	m_selection = range;
	m_marks = m_pdf ? m_pdf->rectangles(range) : QVector<QRectF>();
	m_canvas->update();
}

void MediaPreview::copy() {
	if (!m_pdf)
		return;
	auto text = m_pdf->text(m_selection);
	if (!text.isEmpty())
		QApplication::clipboard()->setText(text);
}

bool MediaPreview::eventFilter(QObject *object, QEvent *event) {
	if (object == m_editor || (m_sim && object == m_editor->viewport())) {
		if (event->type() == QEvent::Resize || event->type() == QEvent::Show || event->type() == QEvent::Move) {
			setGeometry(m_sim ? m_editor->viewport()->geometry() : m_editor->rect());
			raise();
		}
		return false;
	}
	if (event->type() == QEvent::FocusIn || event->type() == QEvent::MouseButtonPress)
		emit activated();
	if (object == m_scroll && event->type() == QEvent::Resize && m_fit)
		m_resize->start(60);
	if (object == m_canvas && event->type() == QEvent::Paint && !m_original.isNull()) {
		QPainter painter(m_canvas);
		painter.setRenderHint(QPainter::SmoothPixmapTransform);
		painter.drawPixmap(m_canvas->rect(), m_original);
		auto color = palette().highlight().color();
		color.setAlpha(100);
		painter.scale(m_canvas->width(), m_canvas->height());
		for (auto r : m_marks)
			painter.fillRect(r, color);
		return true;
	}
	if (object == m_scroll && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
		auto key = static_cast<QKeyEvent *>(event);
		const bool prev = key->key() == Qt::Key_PageUp;
		if (m_pdf && (key->matches(QKeySequence::Copy) || prev || key->key() == Qt::Key_PageDown)) {
			event->accept();
			if (event->type() == QEvent::KeyPress) {
				if (key->matches(QKeySequence::Copy))
					copy();
				else
					m_number->stepBy(prev ? -1 : 1);
			}
			return true;
		}
	}
	if (object != m_scroll->viewport() && object != m_canvas)
		return false;
	if (event->type() == QEvent::Wheel) {
		auto wheel = static_cast<QWheelEvent *>(event);
		const int delta = wheel->angleDelta().y();
		if (delta && (wheel->modifiers() & Qt::ControlModifier)) {
			zoom(m_zoom * (delta > 0 ? 1.25 : 0.8));
			return true;
		}
		if (delta && m_pdf && !m_scroll->verticalScrollBar()->maximum()) {
			m_number->stepBy(delta > 0 ? -1 : 1);
			return true;
		}
	}
	if (object != m_canvas)
		return false;
	if (event->type() == QEvent::MouseButtonRelease) {
		m_panning = false;
		m_anchor = -1;
	} else if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseMove) {
		auto mouse = static_cast<QMouseEvent *>(event);
		if (!(mouse->buttons() & Qt::LeftButton))
			return false;
		auto x = m_scroll->horizontalScrollBar();
		auto y = m_scroll->verticalScrollBar();
		const bool press = event->type() == QEvent::MouseButtonPress;
		if (press)
			m_scroll->setFocus();
		if (m_pdf && m_select->isChecked()) {
			int c = m_pdf->character({double(mouse->pos().x()) / m_canvas->width(),
				double(mouse->pos().y()) / m_canvas->height()});
			if (press)
				m_anchor = c;
			if (m_anchor >= 0 && c >= 0)
				highlight({qMin(m_anchor, c), qAbs(m_anchor - c) + 1});
		} else if (press) {
			m_panning = true;
			m_origin = mouse->globalPos();
			m_offset = {x->value(), y->value()};
		} else if (m_panning) {
			auto pos = m_offset + m_origin - mouse->globalPos();
			x->setValue(pos.x());
			y->setValue(pos.y());
		}
		return true;
	}
	return false;
}
} // namespace svedit
