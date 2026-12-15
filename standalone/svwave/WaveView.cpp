#include "WaveView.h"
#include <QtWidgets>
#include <algorithm>
#include <cmath>
namespace svwave {
namespace {
constexpr int RowHeight = 38;
constexpr int Ruler = 34;
constexpr int PanSteps = 1000000;
QString baseName(QString path) {
	path = path.section('.', -1);
	return path.remove(QRegularExpression(R"(\[-?\d+(?::-?\d+)?\]$)"));
}
int exponent(const QString &unit) {
	static const QStringList units{"s", "ms", "µs", "ns", "ps", "fs", "as", "zs"};
	int i = units.indexOf(unit);
	return i < 0 ? 1 : -3 * i;
}
QString bitValue(const QString &raw, int bit) {
	if (bit < 0)
		return raw;
	return bit < raw.size() ? raw.mid(bit, 1) : QString("?");
}
QString bitName(QString name, int width, int bit) {
	static const QRegularExpression range(R"(\[(-?\d+):(-?\d+)\]$)");
	auto match = range.match(name);
	int index = width - 1 - bit;
	if (match.hasMatch()) {
		int first = match.captured(1).toInt(), last = match.captured(2).toInt();
		index = first + (first < last ? bit : -bit);
		name.truncate(match.capturedStart());
	}
	return name + "[" + QString::number(index) + "]";
}
} // namespace
class Canvas final : public QWidget {
	WaveView *v;
	bool dragging = false;
	int origin = 0;
	quint64 initial = 0;
	double x(quint64 tick) const {
		return (tick >= v->left ? double(tick - v->left) : -double(v->left - tick)) * width() / v->span;
	}
	quint64 tick(int px) const {
		return v->left + quint64((static_cast<long double>(v->span) * qBound(0, px, width())) / qMax(1, width()));
	}

  public:
	Canvas(WaveView *parent) : QWidget(parent), v(parent) {
		setMinimumWidth(120);
		setMouseTracking(true);
		setObjectName("waveCanvas");
		setToolTip("左键 A · 右键 B · 中键拖动平移 · 滚轮缩放");
	}
	void resizeEvent(QResizeEvent *) override { v->queue(); }
	void mousePressEvent(QMouseEvent *e) override {
		if (e->button() == Qt::MiddleButton) {
			dragging = true;
			origin = e->pos().x();
			initial = v->left;
			return;
		}
		if (e->button() == Qt::RightButton)
			v->b = tick(e->pos().x());
		else {
			v->a = tick(e->pos().x());
			v->cycle = {};
		}
		v->queue();
	}
	void mouseReleaseEvent(QMouseEvent *) override { dragging = false; }
	void mouseMoveEvent(QMouseEvent *e) override {
		if (dragging) {
			long double pos =
				initial + (origin - e->pos().x()) * static_cast<long double>(v->span) / qMax(1, width());
			v->setRange(quint64(qBound(0.L, pos, static_cast<long double>(v->total - v->span))), v->span);
		} else if (e->buttons() & (Qt::LeftButton | Qt::RightButton))
			mousePressEvent(e);
	}
	void wheelEvent(QWheelEvent *e) override {
		v->zoom(e->angleDelta().y() > 0 ? .5 : 2, e->position().x() / qMax(1, width()));
		e->accept();
	}
	void paintEvent(QPaintEvent *) override {
		QPainter p(this);
		const QColor bg(16, 26, 41), grid(43, 61, 80), ink(187, 205, 222), green(81, 222, 176), blue(97, 189, 255),
			amber(255, 199, 95);
		p.fillRect(rect(), bg);
		p.fillRect(0, 0, width(), Ruler, QColor(27, 42, 61));
		auto font = p.font();
		font.setPixelSize(12);
		p.setFont(font);
		double rough = double(v->span) / qMax(1, width() / 105);
		double mag = std::pow(10., std::floor(std::log10(rough)));
		double step = qMax(1., (rough / mag <= 1 ? 1 : rough / mag <= 2 ? 2 : rough / mag <= 5 ? 5 : 10) * mag);
		quint64 interval = quint64(qMin(step, 1.8e19)), offset = (interval - v->left % interval) % interval;
		while (offset <= v->span) {
			auto t = v->left + offset;
			int px = int(x(t));
			p.setPen(grid);
			p.drawLine(px, Ruler - 7, px, height());
			p.setPen(ink);
			p.drawText(px + 4, 19, v->timeLabel(t));
			if (interval > v->span - offset)
				break;
			offset += interval;
		}
		if (v->traces.isEmpty()) {
			p.setPen(ink);
			p.drawText(rect(), Qt::AlignCenter, v->loaded ? "双击左侧信号添加波形" : "打开 VCD / FST");
			return;
		}
		for (int row = v->list->verticalScrollBar()->value() / RowHeight; row < v->display.size(); ++row) {
			const auto &entry = v->display[row];
			const auto &trace = v->traces[entry.trace];
			int y = Ruler + row * RowHeight - v->list->verticalScrollBar()->value();
			if (y >= height())
				break;
			if (y + RowHeight < Ruler)
				continue;
			p.save();
			p.setClipRect(0, Ruler, width(), height() - Ruler);
			if (v->list->currentRow() == row)
				p.fillRect(0, y, width(), RowHeight, QColor(98, 180, 230, 22));
			p.setPen(grid);
			p.drawLine(0, y + RowHeight - 1, width(), y + RowHeight - 1);
			int prev = -1;
			auto &pts = trace.points;
			for (int j = 0; j < pts.size(); ++j) {
				auto point = pts.at(j).toArray();
				auto edge = [&](int k) {
					return k >= pts.size() ? width()
										   : int(qBound(-1., x(pts.at(k).toArray().at(0).toString().toULongLong()),
														double(width() + 1)));
				};
				int l = edge(j), r = edge(j + 1);
				auto raw = bitValue(point.at(1).toString(), entry.bit).toLower();
				if (r < 0 || l > width())
					continue;
				int top = y + 7, bot = y + RowHeight - 8, mid = y + RowHeight / 2;
				bool unknown = raw.contains('x') || raw == "?", highZ = raw.contains('z');
				QColor color = unknown ? QColor(255, 130, 145) : highZ ? amber : raw.size() > 1 ? blue : green;
				p.setPen(QPen(color, 1.4));
				if (point.size() > 2)
					p.drawLine(l, top, l, bot);
				if (raw == "1" || raw == "0" || raw == "z") {
					int h = raw == "1" ? top : raw == "0" ? bot : mid;
					if (prev >= 0)
						p.drawLine(l, prev, l, h);
					p.drawLine(l, h, r, h);
					prev = h;
				} else {
					int pad = qMin(4, (r - l) / 2);
					p.drawPolyline(
						QPolygon({QPoint(l, mid), QPoint(l + pad, top), QPoint(r - pad, top), QPoint(r, mid),
								  QPoint(r - pad, bot), QPoint(l + pad, bot), QPoint(l, mid)}));
					if (r - l > 18)
						p.drawText(
							QRect(l + 5, top, r - l - 10, bot - top), Qt::AlignCenter,
							p.fontMetrics().elidedText(v->format(raw, trace.radix), Qt::ElideRight, r - l - 10));
					prev = mid;
				}
			}
			p.restore();
		}
		auto cursor = [&](quint64 t, QString label, QColor color) {
			if (t < v->left || t > v->left + v->span)
				return;
			int pos = qMin(width() - 1, int(x(t)));
			p.setPen(color);
			p.drawLine(pos, 0, pos, height());
			p.fillRect(qMin(pos, width() - 17), 0, 17, 15, color);
			p.setPen(bg);
			p.drawText(qMin(pos, width() - 17) + 4, 12, label);
		};
		cursor(v->b, "B", amber);
		cursor(v->a, "A", QColor(102, 215, 255));
	}
};
WaveView::WaveView(QWidget *parent) : QWidget(parent) {
	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(3);
	auto bar = new QToolBar;
	layout->addWidget(bar);
	split = new QSplitter;
	split->setObjectName("waveColumns");
	layout->addWidget(split, 1);
	auto column = [](QSplitter *split) {
		auto host = new QWidget;
		split->addWidget(host);
		auto box = new QVBoxLayout(host);
		box->setContentsMargins(0, 0, 0, 0);
		box->setSpacing(0);
		return box;
	};
	auto scopes = column(split);
	search = new QLineEdit;
	search->setPlaceholderText("搜索层次或信号");
	search->setFixedHeight(Ruler);
	scopes->addWidget(search);
	tree = new QTreeWidget;
	tree->setObjectName("waveTree");
	tree->setHeaderHidden(true);
	tree->setUniformRowHeights(true);
	tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	scopes->addWidget(tree);
	auto namesCol = column(split);
	auto header = new QLabel("  信号   /   A 点数值");
	header->setFixedHeight(Ruler);
	namesCol->addWidget(header);
	list = new QListWidget;
	list->setObjectName("waveSignals");
	list->setFrameShape(QFrame::NoFrame);
	list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	list->setTextElideMode(Qt::ElideMiddle);
	namesCol->addWidget(list);
	auto body = column(split);
	timer = new QTimer(this);
	timer->setSingleShot(true);
	timer->setInterval(35);
	cursor = new QLabel;
	status = new QLabel;
	status->setTextFormat(Qt::PlainText);
	status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	pan = new QScrollBar(Qt::Horizontal);
	pan->setRange(0, PanSteps);
	canvas = new Canvas(this);
	body->addWidget(canvas, 1);
	split->setStretchFactor(2, 1);
	split->setSizes({215, 220, 690});
	layout->addWidget(pan);
	auto bottom = new QHBoxLayout;
	bottom->addWidget(status, 1);
	bottom->addWidget(cursor);
	layout->addLayout(bottom);
	radix = new QComboBox;
	radix->setObjectName("waveRadix");
	radix->addItems({"十六进制", "二进制", "无符号", "有符号", "八进制"});
	radix->setToolTip("当前信号的显示进制");
	projectAction = bar->addAction("项目波形", this, &WaveView::browseProject);
	projectAction->setVisible(false);
	bar->addAction("刷新", this, [this] {
		if (!file.isEmpty())
			open(file);
	});
	bar->addAction("＋信号", this, &WaveView::addSelected);
	tree->setDragEnabled(true);
	tree->setDefaultDropAction(Qt::CopyAction);
	tree->setDragDropMode(QAbstractItemView::DragOnly);
	for (QWidget *target : {list->viewport(), static_cast<QWidget *>(canvas)}) {
		target->setAcceptDrops(true);
		target->installEventFilter(this);
	}
	auto *expand = bar->addAction("展开 / 收起", this, [this] {
		int i = selectedTrace();
		if (i < 0 || widths.value(traces[i].name) < 2) {
			status->setText("请先选择多位总线");
			return;
		}
		traces[i].expanded = !traces[i].expanded;
		rebuildList();
		selectTrace(i);
	});
	expand->setObjectName("expandBus");
	bar->addAction("移除", this, [this] {
		int i = selectedTrace();
		if (i >= 0) {
			if (clockName == traces[i].name)
				clockName.clear();
			traces.removeAt(i);
			rebuildList();
			queue();
		}
	});
	for (int dir : {-1, 1})
		bar->addAction(dir < 0 ? "↑" : "↓", this, [this, dir] {
			int i = selectedTrace();
			if (i >= 0 && i + dir >= 0 && i + dir < traces.size()) {
				traces.move(i, i + dir);
				rebuildList();
				selectTrace(i + dir);
				queue();
			}
		});
	bar->addAction("分组", this, [this] {
		int row = selectedTrace();
		if (row < 0)
			return;
		bool ok;
		auto tag =
			QInputDialog::getText(this, "信号分组", "组名（留空取消）", QLineEdit::Normal, traces[row].group, &ok);
		if (ok) {
			traces[row].group = tag.trimmed();
			std::stable_sort(traces.begin(), traces.end(),
							 [](const Trace &a, const Trace &b) { return a.group < b.group; });
			rebuildList();
			queue();
		}
	});
	bar->addSeparator();
	bar->addWidget(radix);
	bar->addAction("−", this, [this] { zoom(2); });
	bar->addAction("+", this, [this] { zoom(.5); });
	bar->addAction("全图", this, &WaveView::resetRange);
	bar->addAction("放大 A–B", this, [this] {
		if (a != b)
			setRange(qMin(a, b), a > b ? a - b : b - a);
	});
	auto *paths = bar->addAction("完整路径");
	paths->setObjectName("waveFullPaths");
	paths->setCheckable(true);
	paths->setToolTip("信号名显示完整实例路径");
	connect(paths, &QAction::toggled, this, [this](bool full) {
		for (int i = 1; i < clockSource->count(); ++i) {
			const QString name = clockSource->itemData(i).toString();
			clockSource->setItemText(i, full ? name : name.section('.', -1));
		}
		redraw();
	});
	auto *hierarchy = bar->addAction("实例树");
	hierarchy->setCheckable(true);
	hierarchy->setChecked(true);
	connect(hierarchy, &QAction::toggled, split->widget(0), &QWidget::setVisible);
	hierarchy->setObjectName("waveHierarchy");
	bar->addAction("复位布局", this, [this, hierarchy] {
		hierarchy->setChecked(true);
		split->setSizes({215, 220, 690});
	});
	bar->addAction("存布局", this, &WaveView::saveLayout);
	bar->addAction("读布局", this, &WaveView::loadLayout);
	bar->addAction("nWave", this, [this] { launchNWave(this, file); });
	for (QString app : {"Surfer", "GTKWave"})
		bar->addAction(app, this, [this, app] { external(app.toLower()); });
	connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
		if (item->data(0, Qt::UserRole).isValid())
			addId(item->data(0, Qt::UserRole).toInt());
	});
	connect(list, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *item) {
		auto loc = locations.value(traces[display[list->row(item)].trace].name);
		emit locate(loc.first, loc.second);
	});
	connect(list->verticalScrollBar(), &QScrollBar::valueChanged, canvas, qOverload<>(&QWidget::update));
	auto *measureBar = new QHBoxLayout;
	measureBar->setContentsMargins(5, 0, 5, 0);
	units = new QComboBox;
	units->setObjectName("waveUnits");
	units->addItems({"原单位", "fs", "ps", "ns", "µs", "ms", "s"});
	clockSource = new QComboBox;
	clockSource->setObjectName("waveClock");
	clockSource->setMinimumContentsLength(10);
	clockSource->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	clockSource->setMaximumWidth(220);
	clockSource->addItem("跟随选中");
	measurement = new QLabel;
	measurement->setObjectName("waveMeasurement");
	measurement->setTextFormat(Qt::PlainText);
	measurement->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	measurement->setTextInteractionFlags(Qt::TextSelectableByMouse);
	measureBar->addWidget(new QLabel("时间"));
	measureBar->addWidget(units);
	measureBar->addSpacing(8);
	measureBar->addWidget(new QLabel("测量"));
	measureBar->addWidget(clockSource);
	measureBar->addWidget(measurement, 1);
	layout->insertLayout(1, measureBar);
	cursor->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
	cursor->setMinimumWidth(0);
	connect(units, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] { queue(); });
	connect(clockSource, qOverload<int>(&QComboBox::currentIndexChanged), this, [this] {
		clockName = clockSource->currentData().toString();
		cycle = {};
		queue();
	});
	connect(list, &QListWidget::currentRowChanged, this, [this] {
		int i = selectedTrace();
		QSignalBlocker block(radix);
		radix->setCurrentIndex(i < 0 ? 0 : traces[i].radix);
		if (clockName.isEmpty()) {
			cycle = {};
			queue();
		}
		canvas->update();
	});
	connect(timer, &QTimer::timeout, this, &WaveView::query);
	connect(radix, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int mode) {
		int i = selectedTrace();
		if (i >= 0)
			traces[i].radix = mode;
		redraw();
	});
	connect(pan, &QScrollBar::valueChanged, this, [this](int value) {
		setRange(quint64((total - span) * (static_cast<long double>(value) / PanSteps)), span);
	});
	auto filter = new QTimer(this);
	filter->setSingleShot(true);
	connect(search, &QLineEdit::textChanged, this, [filter] { filter->start(160); });
	connect(filter, &QTimer::timeout, this, &WaveView::fillTree);
	setFocusProxy(tree);
	status->setText("选择仿真文件");
}
WaveView::~WaveView() {
	stop();
}
void WaveView::stop() {
	loaded = busy = false;
	timer->stop();
	if (worker) {
		worker->disconnect(this);
		worker->kill();
		worker->waitForFinished(200);
		worker->deleteLater();
		worker = nullptr;
	}
}
void WaveView::open(const QString &path) {
	setProperty("restoreTrace", file == path ? selectedTrace() : -1);
	stop();
	if (file != path) {
		traces.clear();
		clockName.clear();
		pending.clear();
		locations.clear();
		requests.clear();
		left = a = b = 0;
		span = total = 1;
	}
	file = path;
	names.clear();
	byName.clear();
	widths.clear();
	display.clear();
	cycle = {};
	measurement->clear();
	tree->clear();
	list->clear();
	unit.clear();
	for (auto &t : traces) {
		t.points = {};
		t.value.clear();
	}
	canvas->update();
	cursor->clear();
	status->setText("正在建立波形索引…");
	worker = new QProcess(this);
	connect(worker, &QProcess::readyReadStandardOutput, this, &WaveView::consume);
	connect(worker, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
		if (error == QProcess::FailedToStart)
			status->setText("未找到 svwave-reader，可选择 Surfer 或 GTKWave");
	});
	connect(worker, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
			[this](int, QProcess::ExitStatus) {
				loaded = busy = false;
				status->setText("解析中止 " +
								QString::fromUtf8(worker->readAllStandardError()).trimmed().left(300));
			});
	QString exe = "svwave-reader";
#ifdef Q_OS_WIN
	exe += ".exe";
#endif
	auto reader = QCoreApplication::applicationDirPath() + "/" + exe;
	if (!QFileInfo(reader).isExecutable())
		reader = QStandardPaths::findExecutable(exe);
	if (reader.isEmpty()) {
		status->setText("未找到 svwave-reader，可选择 Surfer 或 GTKWave");
		return;
	}
	worker->start(reader, QStringList{file});
}
void WaveView::consume() {
	while (worker && worker->canReadLine()) {
		auto doc = QJsonDocument::fromJson(worker->readLine());
		if (doc.isArray()) {
			auto entry = doc.array();
			auto name = entry.at(0).toString() + entry.at(1).toString();
			if (!byName.contains(name))
				byName.insert(name, names.size());
			widths.insert(name, entry.at(2).toInt(1));
			names << name;
			continue;
		}
		auto obj = doc.object();
		if (obj.contains("unit")) {
			bool fresh = unit.isEmpty() && traces.isEmpty() && span == 1;
			unit = obj["unit"].toString();
			total = qMax<quint64>(1, obj["end"].toString().toULongLong());
			loaded = true;
			a = qMin(a, total);
			b = fresh ? total : qMin(b, total);
			setRange(left, fresh ? total : span);
			fillTree();
			rebuildList();
			selectTrace(property("restoreTrace").toInt());
			auto queued = pending;
			pending.clear();
			for (auto name : queued) {
				auto loc = requests.take(name);
				addSymbol(name, loc.first, loc.second);
			}
			emit initialized();
		} else {
			busy = false;
			if (serial != obj["seq"].toInt()) {
				timer->start(0);
				continue;
			}
			auto rows = obj["rows"].toArray();
			int i = 0;
			for (auto &t : traces) {
				if (!byName.contains(t.name))
					continue;
				auto row = rows.at(i++).toArray();
				if (row.size() != 2) {
					t.points = {};
					t.value = "?";
					continue;
				}
				t.value = row.at(0).toString();
				t.points = row.at(1).toArray();
			}
			redraw();
			cycle = obj["cycle"].toArray();
			updateMeasurement();
			emit updated();
		}
	}
}
void WaveView::fillTree() {
	tree->clear();
	if (!loaded)
		return;
	auto term = search->text().trimmed();
	QHash<QString, QTreeWidgetItem *> branches;
	int hits = 0;
	for (int i = 0; i < names.size(); ++i) {
		if (!names[i].contains(term, Qt::CaseInsensitive))
			continue;
		if (++hits > 12000)
			break;
		auto parts = names[i].split('.');
		QString leaf = parts.takeLast(), path;
		auto parent = tree->invisibleRootItem();
		for (const auto &part : parts) {
			path += part + '.';
			if (!branches.contains(path))
				branches.insert(path, new QTreeWidgetItem(parent, {part}));
			parent = branches.value(path);
		}
		auto item = new QTreeWidgetItem(parent, {leaf});
		item->setData(0, Qt::UserRole, i);
		item->setToolTip(0, names[i]);
	}
	if (term.isEmpty())
		tree->expandToDepth(0);
	else
		tree->expandAll();
	status->setText(QString("%1 个信号 · 文件精度 %2   %3")
						.arg(names.size())
						.arg(unit, hits > 12000 ? "仅列前 12000 项，请缩小搜索范围"
												: "左键 A · 右键 B · 滚轮缩放 · 中键拖动"));
}
bool WaveView::eventFilter(QObject *object, QEvent *event) {
	if (object == list->viewport() && event->type() == QEvent::MouseButtonPress) {
		auto *mouse = static_cast<QMouseEvent *>(event);
		const int row = list->indexAt(mouse->pos()).row();
		if (mouse->button() == Qt::LeftButton && mouse->pos().x() < 20 && row >= 0 && row < display.size() &&
			display[row].bit < 0 && widths.value(traces[display[row].trace].name) > 1) {
			list->setCurrentRow(row);
			findChild<QAction *>("expandBus")->trigger();
			return true;
		}
	}
	if (event->type() == QEvent::DragEnter || event->type() == QEvent::DragMove || event->type() == QEvent::Drop) {
		auto *drop = static_cast<QDropEvent *>(event);
		if (drop->source() == tree) {
			drop->setDropAction(Qt::CopyAction);
			drop->accept();
			if (event->type() == QEvent::Drop)
				addSelected();
			return true;
		}
	}
	return QWidget::eventFilter(object, event);
}
void WaveView::addSelected() {
	for (auto item : tree->selectedItems())
		if (item->data(0, Qt::UserRole).isValid())
			addId(item->data(0, Qt::UserRole).toInt());
}
void WaveView::focusSearch() {
	search->setFocus();
	search->selectAll();
}
QStringList WaveView::selectedNames() const {
	QStringList result;
	for (auto &t : traces)
		result << t.name;
	return result;
}
void WaveView::addId(int id) {
	if (id < 0 || id >= names.size())
		return;
	int i = selectedNames().indexOf(names[id]);
	if (i < 0) {
		i = traces.size();
		traces.append(Trace{names[id], {}, {}, {}});
		rebuildList();
		queue();
	}
	selectTrace(i);
}
void WaveView::enableProjectBrowser() {
	projectAction->setVisible(true);
}
int WaveView::selectedTrace() const {
	int i = list->currentRow();
	return i < 0 || i >= display.size() ? -1 : display[i].trace;
}
void WaveView::selectTrace(int i) {
	for (int row = 0; row < display.size(); ++row)
		if (display[row].trace == i) {
			list->setCurrentRow(row);
			list->scrollToItem(list->item(row));
			break;
		}
}
void WaveView::addSymbol(QString symbol, QString source, int line) {
	if (!loaded) {
		requests.insert(symbol, qMakePair(source, line));
		if (!pending.contains(symbol))
			pending << symbol;
		return;
	}
	QStringList matches;
	if (byName.contains(symbol))
		matches << symbol;
	else
		for (const auto &name : names) {
			if (baseName(name) == symbol || name.endsWith("." + symbol))
				matches << name;
		}
	if (matches.isEmpty()) {
		status->setText("波形中未找到 " + symbol);
		search->setText(symbol);
		return;
	}
	QString chosen = matches.first();
	if (matches.size() > 1)
		chosen = QInputDialog::getItem(this, "添加到波形", "选择仿真实例", matches, 0, false);
	if (!chosen.isEmpty()) {
		if (!source.isEmpty())
			locations.insert(chosen, qMakePair(source, line));
		addId(byName.value(chosen));
	}
}
void WaveView::queue() {
	++serial;
	timer->start();
	canvas->update();
	cursor->setText(" A  " + timeLabel(a) + "    B  " + timeLabel(b) + "    Δ  " +
					timeLabel(a > b ? a - b : b - a) + "  ");
	updateMeasurement();
}
void WaveView::query() {
	if (!loaded || busy)
		return;
	QJsonArray ids;
	for (auto &t : traces)
		if (byName.contains(t.name))
			ids.append(byName.value(t.name));
	QJsonObject req{{"ids", ids},
					{"pixels", canvas->width()},
					{"start", QString::number(left)},
					{"end", QString::number(left + span)},
					{"a", QString::number(a)},
					{"seq", serial}};
	const int selected = selectedTrace();
	const QString clock = clockName.isEmpty() && selected >= 0 ? traces[selected].name : clockName;
	if (widths.value(clock) == 1)
		req.insert("clock", byName.value(clock));
	busy = true;
	worker->write(QJsonDocument(req).toJson(QJsonDocument::Compact) + "\n");
}
void WaveView::resetRange() {
	setRange(0, total);
}
void WaveView::setRange(quint64 start, quint64 width) {
	span = qBound<quint64>(1, width, total);
	left = qMin(start, total - span);
	QSignalBlocker block(pan);
	pan->setEnabled(total > span);
	pan->setPageStep(qMax(1, int(double(span) / total * PanSteps)));
	pan->setValue(total == span ? 0 : int(double(left) / (total - span) * PanSteps));
	queue();
}
void WaveView::zoom(double factor, double anchor) {
	quint64 w = factor >= 1 ? (span > total / 2 ? total : span * 2) : qMax<quint64>(1, span / 2);
	auto start = static_cast<long double>(left) + (static_cast<long double>(span) - w) * anchor;
	setRange(quint64(qBound(0.L, start, static_cast<long double>(total - w))), w);
}
QString WaveView::timeLabel(quint64 t) const {
	auto factor = unit.section(' ', 0, 0).toUInt();
	if (!factor)
		return QString::number(t);
	const int from = exponent(unit.section(' ', 1));
	if (units->currentIndex() > 0 && from <= 0) {
		const auto dest = units->currentText();
		return QString::number(double(t) * factor * std::pow(10., from - exponent(dest)), 'g', 12) + " " + dest;
	}
	if (t > std::numeric_limits<quint64>::max() / factor)
		return QString::number(t) + " × " + unit;
	return QString::number(t * factor) + " " + unit.section(' ', 1);
}
void WaveView::updateMeasurement() {
	QString info = "选中单比特信号，或指定测量时钟";
	if (cycle.size() == 3) {
		quint64 rise = cycle.at(0).toString().toULongLong(), fall = cycle.at(1).toString().toULongLong(),
				end = cycle.at(2).toString().toULongLong();
		if (rise < fall && fall < end) {
			const quint64 period = end - rise;
			info = "T " + timeLabel(period);
			int exp = exponent(unit.section(' ', 1));
			double scale = unit.section(' ', 0, 0).toDouble();
			if (exp <= 0 && scale > 0) {
				double freq = 1. / (double(period) * scale * std::pow(10., exp));
				QStringList suffix{"Hz", "kHz", "MHz", "GHz", "THz"};
				int i = 0;
				while (freq >= 999.999999999 && i + 1 < suffix.size()) {
					freq /= 1000;
					++i;
				}
				info += "    " + QString::number(freq, 'g', 9) + " " + suffix[i];
			}
			info += "    占空比 " + QString::number(100. * double(fall - rise) / period, 'g', 5) + "%    ↑ " +
					timeLabel(rise) + " → " + timeLabel(end);
			info += "    Δ/T " + QString::number(double(a > b ? a - b : b - a) / period, 'g', 6);
		}
	} else if (!clockName.isEmpty() || selectedTrace() >= 0)
		info = "A 附近无完整周期，请选择有连续边沿的单比特信号";
	measurement->setText(info);
	measurement->setToolTip(info);
}
QString WaveView::format(const QString &raw, int mode) const {
	if (raw.size() < 2 || mode == 1)
		return raw;
	static const QRegularExpression bits("^[01zxZX]+$");
	if (!bits.match(raw).hasMatch())
		return raw;
	if (mode == 0 || mode == 4) {
		const int step = mode == 0 ? 4 : 3;
		QString out;
		for (int i = raw.size(); i > 0; i -= step) {
			auto nibble = raw.mid(qMax(0, i - step), qMin(step, i)).toLower();
			out.prepend(nibble.contains('x')   ? "X"
						: nibble.contains('z') ? "Z"
											   : QString::number(nibble.toUInt(nullptr, 2), 1 << step).toUpper());
		}
		return out;
	}
	bool ok;
	auto n = raw.toULongLong(&ok, 2);
	if (!ok || raw.size() > 64)
		return raw;
	if (mode == 3 && raw.startsWith('1')) {
		auto mag = raw.size() == 64 ? quint64(0) - n : (quint64(1) << raw.size()) - n;
		return "-" + QString::number(mag);
	}
	return QString::number(n);
}
void WaveView::rebuildList() {
	int previous = selectedTrace();
	QSignalBlocker block(clockSource);
	clockSource->clear();
	clockSource->addItem("跟随选中");
	list->clear();
	display.clear();
	for (int i = 0; i < traces.size(); ++i) {
		const auto &t = traces[i];
		int width = widths.value(t.name);
		if (width == 1) {
			clockSource->addItem(
				findChild<QAction *>("waveFullPaths")->isChecked() ? t.name : t.name.section('.', -1), t.name);
			clockSource->setItemData(clockSource->count() - 1, t.name, Qt::ToolTipRole);
		}
		int n = t.expanded && width > 1 ? width : 0;
		for (int bit = -1; bit < n; ++bit) {
			display.append(DisplayRow{i, bit});
			auto *item = new QListWidgetItem(list);
			item->setSizeHint({0, RowHeight});
		}
	}
	clockSource->setCurrentIndex(qMax(0, clockSource->findData(clockName)));
	clockName = clockSource->currentData().toString();
	redraw();
	if (!traces.isEmpty())
		selectTrace(qBound(0, previous, int(traces.size()) - 1));
}
void WaveView::redraw() {
	const bool full = findChild<QAction *>("waveFullPaths")->isChecked();
	for (int i = 0; i < display.size(); ++i) {
		const auto &row = display[i];
		const auto &t = traces[row.trace];
		const int width = widths.value(t.name);
		const QString prefix = width > 1 ? (t.expanded ? "▾ " : "▸ ") : "";
		const QString path = row.bit < 0 ? t.name : bitName(t.name, width, row.bit);
		const QString label =
			(row.bit < 0 ? prefix + (t.group.isEmpty() ? QString() : "[" + t.group + "] ") : "      ") +
			(full ? path : path.section('.', -1));
		auto *item = list->item(i);
		item->setText(label + "    " + (width ? format(bitValue(t.value, row.bit), t.radix) : "未找到"));
		item->setToolTip(path);
	}
	canvas->update();
}
void WaveView::saveLayout() {
	auto dest = QFileDialog::getSaveFileName(this, "保存布局", QFileInfo(file).completeBaseName() + ".svwave",
											 "SVWave (*.svwave)");
	if (dest.isEmpty())
		return;
	if (!dest.endsWith(".svwave", Qt::CaseInsensitive)) {
		status->setText("布局文件请使用 .svwave 后缀");
		return;
	}
	auto data = QJsonDocument(layoutData()).toJson();
	QSaveFile out(dest);
	if (!out.open(QIODevice::WriteOnly) || out.write(data) != data.size() || !out.commit())
		status->setText(out.errorString());
}
void WaveView::loadLayout() {
	if (!loaded)
		return;
	auto path = QFileDialog::getOpenFileName(this, "读取布局", {}, "SVWave (*.svwave)");
	if (path.isEmpty())
		return;
	QFile in(path);
	if (!in.open(QIODevice::ReadOnly) || in.size() > 4 * 1024 * 1024) {
		status->setText("布局不可读或超过 4 MiB");
		return;
	}
	if (!applyLayout(QJsonDocument::fromJson(in.readAll()).object()))
		status->setText("布局格式错误");
}
QJsonObject WaveView::layoutData() const {
	QJsonArray rows;
	for (const auto &t : traces)
		rows.append(QJsonArray{t.name, t.group, t.radix, t.expanded});
	return {{"rows", rows},
			{"clock", clockName},
			{"fullPaths", findChild<QAction *>("waveFullPaths")->isChecked()},
			{"units", units->currentText()},
			{"columns", QString::fromLatin1(split->saveState().toBase64())},
			{"hierarchy", !split->widget(0)->isHidden()},
			{"left", QString::number(left)},
			{"span", QString::number(span)},
			{"a", QString::number(a)},
			{"b", QString::number(b)}};
}
bool WaveView::applyLayout(const QJsonObject &o) {
	if (!loaded || !o["rows"].isArray())
		return false;
	QVector<Trace> next;
	QSet<QString> seen;
	for (auto row : o["rows"].toArray()) {
		auto pair = row.toArray();
		QString name = pair.at(0).toString();
		if ((pair.size() != 2 && pair.size() != 4) || name.isEmpty() || seen.contains(name))
			return false;
		seen.insert(name);
		int mode = pair.size() == 2 ? o["radix"].toInt() : pair.at(2).toInt();
		next.append(Trace{
			name, pair.at(1).toString(), {}, {}, qBound(0, mode, 4), pair.size() == 4 && pair.at(3).toBool()});
	}
	findChild<QAction *>("waveFullPaths")->setChecked(o["fullPaths"].toBool(false));
	traces = next;
	clockName = o["clock"].toString();
	cycle = {};
	units->setCurrentIndex(qMax(0, units->findText(o["units"].toString())));
	if (o.contains("columns"))
		split->restoreState(QByteArray::fromBase64(o["columns"].toString().toLatin1()));
	findChild<QAction *>("waveHierarchy")->setChecked(o["hierarchy"].toBool(true));
	a = qMin(total, o["a"].toString().toULongLong());
	b = qMin(total, o["b"].toString().toULongLong());
	rebuildList();
	setRange(o["left"].toString().toULongLong(), o["span"].toString().toULongLong());
	return true;
}
bool WaveView::launchNWave(QWidget *parent, const QString &path) {
	QString exe = qEnvironmentVariable("SVEDIT_NWAVE");
	if (exe.isEmpty())
		exe = QStandardPaths::findExecutable("nWave");
	if (exe.isEmpty())
		exe = QFileDialog::getOpenFileName(parent, "选择 nWave 可执行文件或启动脚本");
	if (exe.isEmpty())
		return false;
	QStringList args;
	if (!path.isEmpty())
		args << QFileInfo(path).absoluteFilePath();
	if (QProcess::startDetached(exe, args))
		return true;
	QMessageBox::warning(parent, "nWave", "启动失败，请将 SVEDIT_NWAVE 指向可执行文件或启动脚本。");
	return false;
}
void WaveView::external(QString app) {
	if (file.isEmpty())
		return;
	auto exe = QStandardPaths::findExecutable(app);
#ifdef Q_OS_MACOS
	if (exe.isEmpty())
		exe = QStandardPaths::findExecutable(app, {"/opt/homebrew/bin", "/usr/local/bin"});
#endif
	if (exe.isEmpty() || !QProcess::startDetached(exe, {QFileInfo(file).absoluteFilePath()}))
		status->setText("无法启动 " + app + "，请先安装并加入 PATH");
}
} // namespace svwave
