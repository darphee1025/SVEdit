#include "Diagram.h"
#include <QApplication>
#include <QFontDatabase>
#include <QCloseEvent>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QFileDialog>
#include <QTimer>
#include <QFileInfo>
#include <QDebug>
using namespace svdiag;
namespace {
#ifdef DRAWIO_ONLY
constexpr bool isWave = false;
#else
constexpr bool isWave = true;
#endif
class Window : public QMainWindow {
	WaveEditor *wave = nullptr;
	Viewer *viewer = nullptr;
	QString path;
	QByteArray baseline;

  public:
	Window() {
		resize(1100, 760);
		auto file = menuBar()->addMenu("文件");
		file->addAction(
			"打开…", this,
			[this] {
				auto f = QFileDialog::getOpenFileName(
					this, "打开", {},
					isWave ? "WaveJSON (*.wavejson *.wavedrom *.json *.png *.svg)" : "Draw.io (*.drawio *.xml)");
				if (!f.isEmpty() && confirm())
					open(f);
			},
			QKeySequence::Open);
		if (isWave) {
			wave = new WaveEditor;
			setCentralWidget(wave);
			file->addAction("保存", this, [this] { save(false); }, QKeySequence::Save);
			file->addAction("另存为…", this, [this] { save(true); }, QKeySequence::SaveAs);
			connect(wave, &WaveEditor::modified, this, [this] { setWindowModified(wave->dirty()); });
		} else {
			viewer = new Viewer;
			setCentralWidget(viewer);
			file->addAction(
				"刷新", this,
				[this] {
					if (!path.isEmpty())
						open(path);
				},
				QKeySequence::Refresh);
			file->addAction("查找", viewer, &Viewer::focusSearch, QKeySequence::Find);
			connect(viewer, &Viewer::locate, this,
					[this](QString s) { QMessageBox::information(this, "图元文字", s); });
		}
		title();
	}
	void title() {
		setWindowTitle((path.isEmpty() ? QString("未命名") : QFileInfo(path).fileName()) + "[*]  ·  " +
					   (isWave ? "WaveEditor" : "DrawioViewer"));
		setWindowModified(wave && wave->dirty());
	}
	bool open(QString f) {
		QFile input(f);
		if (!input.open(QIODevice::ReadOnly) || input.size() > 32 * 1024 * 1024)
			return false;
		auto data = input.readAll();
		bool embedded =
			isWave && (f.endsWith(".svg", Qt::CaseInsensitive) || f.endsWith(".png", Qt::CaseInsensitive));
		auto err = isWave ? wave->load(embedded ? embeddedWave(data) : data) : viewer->load(data);
		if (!err.isEmpty()) {
			qWarning().noquote() << err;
			return false;
		}
		path = embedded ? QString() : f;
		baseline = data;
		title();
		return true;
	}
	bool save(bool as) {
		if (!wave->apply())
			return false;
		auto f = path;
		if (f.isEmpty() || as)
			f = QFileDialog::getSaveFileName(this, "保存 WaveJSON", "timing.wavejson",
											 "WaveJSON (*.wavejson *.json *.wavedrom)");
		if (f.isEmpty())
			return false;
		if (!QStringList{"wavejson", "wavedrom", "json"}.contains(QFileInfo(f).suffix().toLower())) {
			QMessageBox::warning(this, "保存已取消", "请使用 .wavejson、.wavedrom 或 .json 后缀");
			return false;
		}
		if (f == path) {
			QFile current(f);
			if (!current.open(QIODevice::ReadOnly) || current.readAll() != baseline) {
				QMessageBox::warning(this, "保存已取消", "磁盘内容已变，请另存为其他文件。");
				return false;
			}
		}
		auto error = writeFile(f, wave->bytes());
		if (!error.isEmpty()) {
			QMessageBox::warning(this, "保存失败", error);
			return false;
		}
		path = f;
		baseline = wave->bytes();
		wave->markSaved();
		title();
		return true;
	}
	bool confirm() {
		if (!wave || !wave->dirty())
			return true;
		auto reply = QMessageBox::question(this, "未保存的时序图", "保存修改吗？",
										   QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
		return reply == QMessageBox::Discard || (reply == QMessageBox::Save && save(false));
	}
	void closeEvent(QCloseEvent *e) override {
		if (confirm())
			e->accept();
		else
			e->ignore();
	}
	bool convert(const QString &dest) {
		if (isWave)
			return wave->exportFile(dest).isEmpty();
		if (!dest.endsWith(".svg") && !dest.endsWith(".png"))
			return false;
		auto p = viewer->page();
		return p && writeFile(dest, dest.endsWith(".svg") ? p->svg() : png(p->raster(), {})).isEmpty();
	}
};
} // namespace
int main(int argc, char **argv) {
	QApplication a(argc, argv);
	auto fontId = QFontDatabase::addApplicationFont(a.applicationDirPath() +
													"/../share/svedit/fonts/LXGWWenKaiMono-Medium.ttf");
	if (fontId >= 0) {
		auto families = QFontDatabase::applicationFontFamilies(fontId);
		if (!families.isEmpty())
			a.setFont(QFont(families.first(), 11));
	}
	Window w;
	auto args = a.arguments();
	if (args.size() > 1 && args[1] != "--demo" && !w.open(args[1]))
		return 2;
	if (args.size() == 4 && args[2] == "--export")
		return w.convert(args[3]) ? 0 : 3;
	w.show();
	if (qEnvironmentVariableIsSet("SVEDIT_SNAPSHOT"))
		QTimer::singleShot(900, &w, [&] {
			w.grab().save(qEnvironmentVariable("SVEDIT_SNAPSHOT"));
			a.quit();
		});
	return a.exec();
}
