#include "Diagram.h"
#include <QComboBox>
#include <QGraphicsView>
#include <QGraphicsScene>
#include <QGraphicsItem>
#include <QLineEdit>
#include <QLabel>
#include <QMenu>
#include <QToolBar>
#include <QFileDialog>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QTimer>

namespace svdiag {
namespace {
class Sheet : public QGraphicsItem {
	const Page *p;

  public:
	explicit Sheet(const Page *page) : p(page) {}
	QRectF boundingRect() const override { return p->bounds; }
	void paint(QPainter *painter, const QStyleOptionGraphicsItem *, QWidget *) override {
		painter->fillRect(p->bounds, p->paper);
		p->paint(*painter);
	}
};
class PaperView : public QGraphicsView {
  public:
	using QGraphicsView::QGraphicsView;
	void zoom(double z) {
		double k = transform().m11() * z;
		if (k > 0.003 && k <= 16)
			scale(z, z);
	}
	void wheelEvent(QWheelEvent *e) override {
		if (e->modifiers() & Qt::ControlModifier) {
			zoom(e->angleDelta().y() > 0 ? 1.2 : 1 / 1.2);
			e->accept();
		} else
			QGraphicsView::wheelEvent(e);
	}
};
} // namespace
Viewer::Viewer(QWidget *parent)
	: QWidget(parent), scene(new QGraphicsScene(this)), view(new PaperView(scene, this)), tabs(new QComboBox),
	  query(new QLineEdit), status(new QLabel), layers(new QMenu(this)) {
	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	auto bar = new QToolBar;
	layout->addWidget(bar);
	layout->addWidget(view, 1);
	layout->addWidget(status);
	status->setTextFormat(Qt::PlainText);
	status->setWordWrap(true);
	tabs->setObjectName("diagramPages");
	tabs->setMinimumContentsLength(6);
	tabs->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	bar->addWidget(tabs);
	bar->addAction("图层")->setMenu(layers);
	connect(bar->actions().last(), &QAction::triggered, this, [this] { layers->popup(QCursor::pos()); });
	bar->addAction("−", this, [this] { static_cast<PaperView *>(view)->zoom(0.8); });
	bar->addAction("+", this, [this] { static_cast<PaperView *>(view)->zoom(1.25); });
	bar->addAction("100%", view, &QGraphicsView::resetTransform);
	bar->addAction("适应", this, &Viewer::fit);
	query->setObjectName("diagramQuery");
	query->setPlaceholderText("查找文字 ↵");
	query->setClearButtonEnabled(true);
	query->setMaximumWidth(230);
	bar->addWidget(query);
	connect(query, &QLineEdit::textChanged, this, [this] { hit = -1; });
	connect(query, &QLineEdit::returnPressed, this, &Viewer::search);
	bar->addAction("下一处", this, &Viewer::search);
	bar->addAction("导出本页", this, [this] {
		if (!page())
			return;
		auto file = QFileDialog::getSaveFileName(this, "导出当前页", "diagram.png", "PNG (*.png);;SVG (*.svg)");
		if (file.isEmpty())
			return;
		if (!file.endsWith(".svg", Qt::CaseInsensitive) && !file.endsWith(".png", Qt::CaseInsensitive)) {
			status->setText("导出仅支持 .png 或 .svg");
			return;
		}
		status->setText(writeFile(file, file.endsWith(".svg", Qt::CaseInsensitive) ? page()->svg()
																				   : png(page()->raster(), {})));
	});
	view->setObjectName("drawing");
	view->setDragMode(QGraphicsView::ScrollHandDrag);
	view->setTransformationAnchor(QGraphicsView::AnchorUnderMouse);
	view->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(view, &QWidget::customContextMenuRequested, this, [this](QPoint pos) {
		if (!page())
			return;
		auto at = view->mapToScene(pos);
		for (const auto &s : page()->shapes)
			if (!page()->hidden.contains(s.layer) && !s.label.isEmpty() && s.rect.contains(at)) {
				QMenu menu;
				auto action = menu.addAction("定位模块 " + s.label.left(60));
				auto name = s.label;
				if (menu.exec(view->viewport()->mapToGlobal(pos)) == action)
					emit locate(name);
				return;
			}
	});
	connect(tabs, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { render(); });
	setFocusProxy(view);
}
QString Viewer::load(const QByteArray &data) {
	scene->clear();
	const auto err = readDiagram(data, pages);
	QSignalBlocker guard(tabs);
	int old = tabs->currentIndex();
	tabs->clear();
	for (auto &p : pages)
		tabs->addItem(p.name);
	if (old >= 0 && old < tabs->count())
		tabs->setCurrentIndex(old);
	render();
	if (!err.isEmpty())
		status->setText(err);
	return err;
}
const Page *Viewer::page() const {
	int i = tabs->currentIndex();
	return i >= 0 && i < pages.size() ? &pages.at(i) : nullptr;
}
void Viewer::render() {
	scene->clear();
	layers->clear();
	hit = -1;
	auto p = page();
	if (!p)
		return;
	for (auto it = p->layers.cbegin(); it != p->layers.cend(); ++it) {
		auto a = layers->addAction(it.value());
		a->setCheckable(true);
		a->setChecked(!p->hidden.contains(it.key()));
		connect(a, &QAction::toggled, this, [this, key = it.key()](bool visible) {
			auto &page = pages[tabs->currentIndex()];
			if (visible)
				page.hidden.remove(key);
			else
				page.hidden.insert(key);
			scene->update();
			hit = -1;
		});
	}
	scene->addItem(new Sheet(p));
	scene->setSceneRect(p->bounds);
	status->setText(QString("%1 / %2   ·   %3 个图元    ")
						.arg(tabs->currentIndex() + 1)
						.arg(pages.size())
						.arg(p->shapes.size()) +
					p->warnings.join("，"));
	QTimer::singleShot(0, this, &Viewer::fit);
}
void Viewer::fit() {
	if (page()) {
		view->fitInView(scene->sceneRect(), Qt::KeepAspectRatio);
		if (view->transform().m11() > 1.5)
			view->resetTransform();
	}
}
void Viewer::focusSearch() {
	query->setFocus();
	query->selectAll();
}
void Viewer::search() {
	auto p = page();
	if (!p || query->text().isEmpty())
		return;
	for (int i = 0; i < p->shapes.size(); ++i) {
		hit = (hit + 1) % p->shapes.size();
		auto &s = p->shapes[hit];
		if (p->hidden.contains(s.layer) || !s.label.contains(query->text(), Qt::CaseInsensitive))
			continue;
		if (view->transform().m11() < 0.7)
			view->resetTransform();
		view->centerOn(s.rect.center());
		for (auto item : scene->items())
			if (item->data(0).toBool())
				delete item;
		scene->addRect(s.rect, QPen(palette().highlight(), 3))->setData(0, true);
		status->setText(s.label.left(160));
		return;
	}
	status->setText("当前页没有匹配文字");
}
} // namespace svdiag
