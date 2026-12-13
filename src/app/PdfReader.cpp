#include "app/PdfReader.h"

#include <QCoreApplication>
#include <QLibrary>
#include <QSet>
#include <QTreeWidget>
#include <functional>

namespace svedit {
namespace {

// PDFium 151 C ABI (fpdfview, fpdf_doc, fpdf_text). Resolve only the bundled
// library, once, on first use. Never execute document actions or JavaScript.
using Handle = void *;
#define PDF_SYMBOLS(X) \
	X(void, FPDF_InitLibrary, ()) \
	X(void, FPDF_DestroyLibrary, ()) \
	X(Handle, FPDF_LoadMemDocument64, (const void *, size_t, const char *)) \
	X(void, FPDF_CloseDocument, (Handle)) \
	X(int, FPDF_GetPageCount, (Handle)) \
	X(Handle, FPDF_LoadPage, (Handle, int)) \
	X(void, FPDF_ClosePage, (Handle)) \
	X(float, FPDF_GetPageWidthF, (Handle)) \
	X(float, FPDF_GetPageHeightF, (Handle)) \
	X(Handle, FPDFBitmap_CreateEx, (int, int, int, void *, int)) \
	X(void, FPDFBitmap_Destroy, (Handle)) \
	X(void, FPDF_RenderPageBitmap, (Handle, Handle, int, int, int, int, int, int)) \
	X(int, FPDF_DeviceToPage, (Handle, int, int, int, int, int, int, int, double *, double *)) \
	X(int, FPDF_PageToDevice, (Handle, int, int, int, int, int, double, double, int *, int *)) \
	X(Handle, FPDFBookmark_GetFirstChild, (Handle, Handle)) \
	X(Handle, FPDFBookmark_GetNextSibling, (Handle, Handle)) \
	X(unsigned long, FPDFBookmark_GetTitle, (Handle, void *, unsigned long)) \
	X(Handle, FPDFBookmark_GetDest, (Handle, Handle)) \
	X(int, FPDFDest_GetDestPageIndex, (Handle, Handle)) \
	X(Handle, FPDFText_LoadPage, (Handle)) \
	X(void, FPDFText_ClosePage, (Handle)) \
	X(Handle, FPDFText_FindStart, (Handle, const ushort *, unsigned long, int)) \
	X(int, FPDFText_FindNext, (Handle)) \
	X(int, FPDFText_GetSchResultIndex, (Handle)) \
	X(int, FPDFText_GetSchCount, (Handle)) \
	X(void, FPDFText_FindClose, (Handle)) \
	X(int, FPDFText_GetText, (Handle, int, int, ushort *)) \
	X(int, FPDFText_GetCharIndexAtPos, (Handle, double, double, double, double)) \
	X(int, FPDFText_CountRects, (Handle, int, int)) \
	X(int, FPDFText_GetRect, (Handle, int, double *, double *, double *, double *))

struct Api {
	QLibrary library;
	bool ready = false;
#define DECLARE(result, name, args) result (*name) args = nullptr;
	PDF_SYMBOLS(DECLARE)
#undef DECLARE
	Api() {
		QString dir = QCoreApplication::applicationDirPath();
#ifdef Q_OS_MACOS
		if (dir.endsWith("/Contents/MacOS"))
			dir += "/../Frameworks";
		library.setFileName(dir + "/libpdfium.dylib");
#elif defined(Q_OS_WIN)
		library.setFileName(dir + "/pdfium.dll");
#else
		library.setFileName(dir + "/libpdfium.so");
#endif
#define RESOLVE(result, name, args) \
		name = reinterpret_cast<decltype(name)>(library.resolve(#name)); \
		if (!name) return;
		PDF_SYMBOLS(RESOLVE)
#undef RESOLVE
		FPDF_InitLibrary();
		ready = true;
	}
	~Api() {
		if (ready)
			FPDF_DestroyLibrary();
	}
};
#undef PDF_SYMBOLS

Api &api() {
	static Api instance;
	return instance;
}
} // namespace

PdfReader::~PdfReader() {
	closePage();
	if (m_doc)
		api().FPDF_CloseDocument(m_doc);
}

QString PdfReader::open(const QByteArray &data) {
	if (!api().ready)
		return QStringLiteral("无法加载随包 PDFium：") + api().library.errorString();
	m_data = data; // PDFium borrows the buffer until CloseDocument.
	m_doc = api().FPDF_LoadMemDocument64(m_data.constData(), m_data.size(), nullptr);
	m_count = m_doc ? api().FPDF_GetPageCount(m_doc) : 0;
	return m_count > 0 ? QString() : QStringLiteral("无法读取 PDF，请检查文件是否损坏或需要密码");
}

void PdfReader::closePage() {
	if (m_text)
		api().FPDFText_ClosePage(m_text);
	if (m_page)
		api().FPDF_ClosePage(m_page);
	m_text = m_page = nullptr;
}

bool PdfReader::showPage(int index) {
	closePage();
	m_page = api().FPDF_LoadPage(m_doc, index);
	if (m_page)
		m_text = api().FPDFText_LoadPage(m_page);
	return m_page != nullptr;
}

QSizeF PdfReader::size() const {
	if (!m_page)
		return {};
	return {api().FPDF_GetPageWidthF(m_page), api().FPDF_GetPageHeightF(m_page)};
}

QImage PdfReader::render(QSize pixels) const {
	QImage image(pixels, QImage::Format_RGB32);
	if (!m_page || image.isNull())
		return {};
	image.fill(Qt::white);
	auto bitmap = api().FPDFBitmap_CreateEx(image.width(), image.height(), 3 /* BGRx */,
		image.bits(), image.bytesPerLine());
	if (!bitmap)
		return {};
	api().FPDF_RenderPageBitmap(bitmap, m_page, 0, 0, image.width(), image.height(), 0, 1 /* annotations */);
	api().FPDFBitmap_Destroy(bitmap);
	return image;
}

void PdfReader::outline(QTreeWidget *tree) const {
	QSet<Handle> visited;
	std::function<void(Handle, QTreeWidgetItem *, int)> walk =
		[&](Handle parent, QTreeWidgetItem *root, int depth) {
		if (depth > 48)
			return;
		for (auto b = api().FPDFBookmark_GetFirstChild(m_doc, parent); b;
				b = api().FPDFBookmark_GetNextSibling(m_doc, b)) {
			if (visited.contains(b) || visited.size() >= 10000)
				break;
			visited.insert(b);
			const auto bytes = api().FPDFBookmark_GetTitle(b, nullptr, 0);
			if (bytes < 2 || bytes > 65536)
				continue;
			QString title(int(bytes / 2), QChar());
			api().FPDFBookmark_GetTitle(b, title.data(), title.size() * 2);
			title.chop(1);
			auto item = new QTreeWidgetItem(root, {title});
			auto dest = api().FPDFBookmark_GetDest(m_doc, b);
			item->setData(0, Qt::UserRole, dest ? api().FPDFDest_GetDestPageIndex(m_doc, dest) : -1);
			walk(b, item, depth + 1);
		}
	};
	walk(nullptr, tree->invisibleRootItem(), 0);
}

QVector<PdfReader::Range> PdfReader::find(int index, const QString &query) const {
	QVector<Range> hits;
	auto page = api().FPDF_LoadPage(m_doc, index);
	if (!page)
		return hits;
	if (auto text = api().FPDFText_LoadPage(page)) {
		if (auto search = api().FPDFText_FindStart(text, query.utf16(), 0, 0)) {
			while (hits.size() < 10000 && api().FPDFText_FindNext(search))
				hits.append(Range{api().FPDFText_GetSchResultIndex(search), api().FPDFText_GetSchCount(search)});
			api().FPDFText_FindClose(search);
		}
		api().FPDFText_ClosePage(text);
	}
	api().FPDF_ClosePage(page);
	return hits;
}

int PdfReader::character(QPointF point) const {
	double x, y;
	if (!m_text || !api().FPDF_DeviceToPage(m_page, 0, 0, 100000, 100000, 0,
			qRound(point.x()*100000), qRound(point.y()*100000), &x, &y))
		return -1;
	return api().FPDFText_GetCharIndexAtPos(m_text, x, y, 4, 4);
}

QString PdfReader::text(Range range) const {
	if (!m_text || range.length <= 0 || range.length > 1000000)
		return {};
	QVector<ushort> buffer(range.length + 1);
	int n = api().FPDFText_GetText(m_text, range.start, range.length, buffer.data());
	return n > 1 ? QString(reinterpret_cast<const QChar *>(buffer.constData()), n - 1) : QString();
}

QVector<QRectF> PdfReader::rectangles(Range range) const {
	QVector<QRectF> rects;
	if (!m_text || !range.length)
		return rects;
	auto point = [this](double x, double y) {
		int px = 0, py = 0;
		api().FPDF_PageToDevice(m_page, 0, 0, 100000, 100000, 0, x, y, &px, &py);
		return QPointF(px / 100000., py / 100000.);
	};
	const int n = api().FPDFText_CountRects(m_text, range.start, range.length);
	for (int i = 0; i < n; ++i) {
		double l, t, r, b;
		if (api().FPDFText_GetRect(m_text, i, &l, &t, &r, &b))
			rects.append(QRectF(point(l,t), point(r,b)).normalized());
	}
	return rects;
}
} // namespace svedit
