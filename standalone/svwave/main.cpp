#include "WaveView.h"
#include <QApplication>
#include <QMainWindow>
#include <QFileDialog>
#include <QMenuBar>
#include <QTimer>
#include <QFontDatabase>
int main(int argc, char **argv) {
	QApplication app(argc, argv);
	auto id = QFontDatabase::addApplicationFont(app.applicationDirPath() +
												"/../share/svedit/fonts/LXGWWenKaiMono-Medium.ttf");
	if (id >= 0)
		app.setFont(QFont(QFontDatabase::applicationFontFamilies(id).value(0), 11));
	QMainWindow win;
	win.resize(1180, 700);
	win.setWindowTitle("SVWave");
	auto view = new svwave::WaveView;
	win.setCentralWidget(view);
	auto menu = win.menuBar()->addMenu("文件");
	auto open = [&](QString path) {
		if (!path.isEmpty()) {
			win.setWindowTitle(QFileInfo(path).fileName() + " · SVWave");
			view->open(path);
		}
	};
	menu->addAction(
		"打开波形…", &win,
		[&] { open(QFileDialog::getOpenFileName(&win, "打开波形", {}, "VCD / FST (*.vcd *.VCD *.fst *.FST)")); },
		QKeySequence::Open);
	menu->addAction("搜索信号", view, &svwave::WaveView::focusSearch, QKeySequence::Find);
	win.show();
	auto args = app.arguments();
	if (args.size() > 1)
		open(args[1]);
	for (int i = 2; i < args.size(); ++i)
		view->addSymbol(args[i]);
	if (qEnvironmentVariableIsSet("SVEDIT_SNAPSHOT"))
		QTimer::singleShot(2000, &win, [&] {
			win.grab().save(qEnvironmentVariable("SVEDIT_SNAPSHOT"));
			app.quit();
		});
	return app.exec();
}
