#include "Diagram.h"
#include <QActionGroup>
#include <QJsonDocument>
#include <QDialog>
#include <QFileInfo>
#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QSplitter>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUndoStack>
#include <QVBoxLayout>
#include <QRegularExpression>
namespace svdiag {
namespace {
class Command : public QUndoCommand {
	std::function<void(bool)> fn;

  public:
	explicit Command(std::function<void(bool)> run) : fn(std::move(run)) {}
	void undo() override { fn(false); }
	void redo() override { fn(true); }
};
bool bus(QChar c) {
	return QStringLiteral("=23456789").contains(c);
}
void setSymbol(Row &r, int col, QChar value, QString label = {}) {
	QString w = r.wave().leftJustified(col + 1, '.');
	int n = 0;
	for (int i = 0; i < col; ++i)
		if (bus(w[i]))
			++n;
	if (bus(w[col]) || bus(value)) {
		auto labels = r.labels();
		while (labels.size() <= n)
			labels << QString();
		if (bus(w.at(col)) && !bus(value))
			labels.removeAt(n);
		else if (!bus(w.at(col)))
			labels.insert(n, label);
		else if (!label.isNull())
			labels[n] = label;
		r.fields["data"] = QJsonArray::fromStringList(labels);
	}
	w[col] = value;
	r.fields["wave"] = w;
}
class Glyph : public QStyledItemDelegate {
  public:
	using QStyledItemDelegate::QStyledItemDelegate;
	void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &i) const override {
		p->save();
		p->setClipRect(opt.rect);
		p->setRenderHint(QPainter::Antialiasing);
		bool selected = opt.state & QStyle::State_Selected;
		p->fillRect(opt.rect, selected		? opt.palette.highlight()
							  : i.row() % 2 ? opt.palette.alternateBase()
											: opt.palette.base());
		auto color = selected ? opt.palette.highlightedText().color() : opt.palette.text().color();
		p->setPen(QPen(color, 1.6));
		QRect box = opt.rect;
		int l = box.left(), r = box.right() + 1, m = (l + r) / 2, t = box.top() + 10, b = box.bottom() - 10,
			y = (t + b) / 2;
		QString v = i.data().toString(), raw = i.data(Qt::UserRole).toString();
		auto level = [](QChar ch) { return QString("1hHuNn").contains(ch); };
		if (!v.isEmpty()) {
			auto ch = v.at(0);
			if (QString("pPnN").contains(ch)) {
				int h = level(ch) ? b : t, g = h == b ? t : b;
				p->drawPolyline(
					QPolygon({QPoint(l + 1, g), QPoint(l + 1, h), QPoint(m, h), QPoint(m, g), QPoint(r, g)}));
			} else if (QString("10hHlLud").contains(ch)) {
				int h = level(ch) ? t : b;
				p->drawLine(l, h, r, h);
				if (i.column() && i.sibling(i.row(), i.column() - 1).data() != v)
					p->drawLine(l + 1, t, l + 1, b);
			} else if (ch == 'z')
				p->drawLine(l, y, r, y);
			else {
				p->drawPolyline(QPolygon({QPoint(l, y), QPoint(l + 5, t), QPoint(r - 5, t), QPoint(r, y),
										  QPoint(r - 5, b), QPoint(l + 5, b), QPoint(l, y)}));
				p->drawText(box, Qt::AlignCenter, i.data(Qt::UserRole + 1).toString().left(10));
			}
		}
		auto font = opt.font;
		font.setPixelSize(10);
		p->setFont(font);
		p->drawText(box.adjusted(4, 0, -4, 0), Qt::AlignTop | Qt::AlignRight, raw);
		p->restore();
	}
};
} // namespace
WaveEditor::WaveEditor(QWidget *parent)
	: QWidget(parent), grid(new QTableWidget), preview(new Viewer), code(new QPlainTextEdit), status(new QLabel),
	  undo(new QUndoStack(this)) {
	undo->setUndoLimit(80);
	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(3);
	auto tools = new QToolBar;
	auto pens = new QToolBar;
	layout->addWidget(tools);
	layout->addWidget(pens);
	auto split = new QSplitter(Qt::Vertical);
	layout->addWidget(split, 1);
	split->addWidget(grid);
	auto tabs = new QTabWidget;
	split->addWidget(tabs);
	tabs->addTab(preview, "时序预览");
	auto source = new QWidget;
	auto form = new QVBoxLayout(source);
	form->setContentsMargins(0, 0, 0, 0);
	auto applyBar = new QToolBar;
	form->addWidget(applyBar);
	applyBar->addAction("应用 WaveJSON", this, [this] { apply(); });
	applyBar->addAction("还原为图表内容", this, [this] { showData(); });
	form->addWidget(code);
	tabs->addTab(source, "WaveJSON");
	code->setObjectName("waveCode");
	code->setLineWrapMode(QPlainTextEdit::NoWrap);
	status->setTextFormat(Qt::PlainText);
	status->setWordWrap(true);
	layout->addWidget(status);
	split->setStretchFactor(0, 4);
	split->setStretchFactor(1, 5);
	grid->setObjectName("waveGrid");
	grid->setItemDelegate(new Glyph(grid));
	grid->horizontalHeader()->setDefaultSectionSize(70);
	grid->verticalHeader()->setDefaultSectionSize(40);
	grid->verticalHeader()->setSectionsMovable(true);
	grid->verticalHeader()->setSectionsClickable(true);
	grid->setEditTriggers(QAbstractItemView::NoEditTriggers);
	grid->setSelectionMode(QAbstractItemView::ContiguousSelection);
	grid->viewport()->installEventFilter(this);
	grid->installEventFilter(this);
	connect(grid->verticalHeader(), &QHeaderView::sectionDoubleClicked, this, &WaveEditor::editRow);
	connect(grid->verticalHeader(), &QHeaderView::sectionMoved, this, [this](int, int from, int to) {
		if (updating || from == to)
			return;
		QSignalBlocker block(grid->verticalHeader());
		grid->verticalHeader()->moveSection(to, from);
		auto w = wave;
		w.rows.move(from, to);
		change(w);
	});
	auto templates = new QToolButton;
	templates->setText("模板 ▾");
	templates->setPopupMode(QToolButton::InstantPopup);
	auto menu = new QMenu(templates);
	templates->setMenu(menu);
	tools->addWidget(templates);
	auto examples = Wave::examples();
	for (auto it = examples.cbegin(); it != examples.cend(); ++it)
		menu->addAction(it.key(), this, [this, data = it.value()] {
			Wave w;
			if (w.parse(data).isEmpty())
				change(w);
		});
	tools->addAction("导入", this, [this] {
		auto path = QFileDialog::getOpenFileName(this, "导入时序图", {},
												 "WaveJSON (*.wavejson *.wavedrom *.json *.svg *.png)");
		if (path.isEmpty())
			return;
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly) || file.size() > 32 * 1024 * 1024) {
			status->setText("无法读取文件或超过 32 MiB");
			return;
		}
		auto data = file.readAll();
		if (path.endsWith(".svg", Qt::CaseInsensitive) || path.endsWith(".png", Qt::CaseInsensitive))
			data = embeddedWave(data);
		Wave w;
		auto err = w.parse(data);
		if (!err.isEmpty())
			status->setText(data.isEmpty() ? "没有内嵌 WaveJSON" : err);
		else
			change(w);
	});
	tools->addAction("导出", this, [this] {
		QString filter;
		QString name = QFileDialog::getSaveFileName(
			this, "导出时序图", "timing", "Draw.io (*.drawio);;SVG (*.svg);;PNG (*.png);;WaveJSON (*.wavejson)",
			&filter);
		if (name.isEmpty())
			return;
		if (QFileInfo(name).suffix().isEmpty()) {
			name += filter.section('*', 1).section(')', 0, 0);
			if (QFileInfo::exists(name)) {
				status->setText("文件已存在，请指定完整文件名确认覆盖");
				return;
			}
		}
		auto err = exportFile(name);
		status->setText(err.isEmpty() ? "已导出 " + name : err);
	});
	tools->addSeparator();
	tools->addAction("撤销", this, [this] {
		if (!code->document()->isModified())
			undo->undo();
	});
	tools->addAction("重做", this, [this] {
		if (!code->document()->isModified())
			undo->redo();
	});
	tools->addAction("复制", this, [this] { editBlock(false); });
	tools->addAction("粘贴", this, [this] { editBlock(true); });
	tools->addSeparator();
	tools->addAction("＋信号", this, [this] { editRow(-1); });
	tools->addAction("属性", this, [this] { editRow(grid->currentRow()); });
	tools->addAction("删信号", this, [this] {
		int i = grid->currentRow();
		if (i < 0 || wave.rows.size() <= 1)
			return;
		auto w = wave;
		w.rows.removeAt(i);
		change(w);
	});
	tools->addAction("插入拍", this, [this] { cycles(true); });
	tools->addAction("删除拍", this, [this] { cycles(false); });
	tools->addAction("＋拍", this, [this] {
		auto w = wave;
		int n = w.columns();
		for (auto &r : w.rows)
			r.fields["wave"] = r.wave().leftJustified(n + 1, '.');
		change(w);
	});
	tools->addAction("箭头", this, [this] {
		QStringList a;
		for (auto e : wave.root["edge"].toArray())
			a << e.toString();
		bool ok = false;
		QString text = QInputDialog::getMultiLineText(
			this, "时序标注", "先在信号属性填写 node，如 ..A..B..，每行一条箭头，如 A<->B Hold", a.join("\n"),
			&ok);
		if (ok) {
			auto w = wave;
			w.root["edge"] = QJsonArray::fromStringList(text.split('\n', Qt::SkipEmptyParts));
			change(w);
		}
	});
	auto group = new QActionGroup(this);
	for (auto label : QStringList{"1 高", "0 低", "x 未知", "z 高阻", "p 正时钟", "n 反时钟", "P ↑", "N ↓",
								  "= 总线", "3", "4", "5", ". 延续", "| 断点"}) {
		auto a = pens->addAction(label);
		a->setCheckable(true);
		group->addAction(a);
		a->setChecked(label[0] == brush);
		connect(a, &QAction::triggered, this, [this, label] { brush = label[0]; });
	}
	pens->addSeparator();
	for (int factor : {-1, 1})
		pens->addAction(factor == 1 ? "放大" : "缩小", this, [this, factor] {
			auto h = grid->horizontalHeader();
			h->setDefaultSectionSize(qBound(32, h->defaultSectionSize() + factor * 10, 240));
		});
	connect(code, &QPlainTextEdit::textChanged, this, [this] {
		if (updating)
			return;
		status->setText("源码有改动，请应用后再绘图");
		emit modified();
	});
	connect(tabs, &QTabWidget::currentChanged, this, [this, tabs](int i) {
		if (i == 0) {
			if (!apply())
				tabs->setCurrentIndex(1);
			else
				preview->fit();
		}
	});
	setFocusProxy(grid);
	load(examples.value("握手 · Ready / Valid"));
}
bool editWave(QWidget *parent, QByteArray &data) {
	QDialog dialog(parent);
	dialog.setWindowTitle("时序图编辑器");
	dialog.resize(1100, 780);
	auto layout = new QVBoxLayout(&dialog);
	auto editor = new WaveEditor(&dialog);
	layout->addWidget(editor);
	if (!data.isEmpty() && !editor->load(data).isEmpty())
		return false;
	auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	layout->addWidget(buttons);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
		if (editor->apply())
			dialog.accept();
	});
	QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (dialog.exec() != QDialog::Accepted)
		return false;
	data = editor->bytes();
	return true;
}
QByteArray WaveEditor::bytes() const {
	return code->toPlainText().toUtf8();
}
bool WaveEditor::dirty() const {
	return original != bytes();
}
void WaveEditor::markSaved() {
	original = bytes();
}
QString WaveEditor::load(const QByteArray &data) {
	Wave parsed;
	auto err = parsed.parse(data);
	if (!err.isEmpty()) {
		status->setText(err);
		return err;
	}
	undo->clear();
	wave = parsed;
	showData();
	updating = true;
	code->setPlainText(QString::fromUtf8(data));
	code->document()->setModified(false);
	updating = false;
	markSaved();
	return {};
}
bool WaveEditor::apply() {
	if (!code->document()->isModified())
		return true;
	Wave parsed;
	auto err = parsed.parse(bytes());
	if (!err.isEmpty()) {
		status->setText(err);
		return false;
	}
	code->document()->setModified(false);
	change(parsed);
	return true;
}
void WaveEditor::change(Wave next) {
	if (code->document()->isModified()) {
		status->setText("请先应用 WaveJSON 修改");
		return;
	}
	Wave checked;
	auto error = checked.parse(next.json());
	if (!error.isEmpty()) {
		status->setText(error);
		return;
	}
	auto old = wave;
	undo->push(new Command([this, old, next](bool forward) {
		const auto &w = forward ? next : old;
		wave = w;
		showData();
		emit modified();
	}));
}
void WaveEditor::showData() {
	updating = true;
	grid->setRowCount(wave.rows.size());
	grid->setColumnCount(wave.columns());
	for (int j = 0; j < grid->columnCount(); ++j)
		grid->setHorizontalHeaderItem(j, new QTableWidgetItem(QString::number(j)));
	for (int i = 0; i < wave.rows.size(); ++i) {
		const auto &r = wave.rows[i];
		auto item = new QTableWidgetItem((r.group.isEmpty() ? QString() : r.group + "  ·  ") + r.name());
		item->setToolTip("双击编辑属性，拖动调整顺序");
		grid->setVerticalHeaderItem(i, item);
		auto w = r.wave();
		auto labels = r.labels();
		int pos = 0;
		QString last, txt;
		for (int j = 0; j < grid->columnCount(); ++j) {
			auto raw = w.mid(j, 1);
			if (raw != "." && raw != "|") {
				last = raw;
				txt = raw == "x" ? "X" : !raw.isEmpty() && bus(raw.front()) ? labels.value(pos++) : QString();
			}
			auto cell = new QTableWidgetItem(last);
			cell->setData(Qt::UserRole, raw);
			cell->setData(Qt::UserRole + 1, txt);
			cell->setToolTip(r.name() + " [" + QString::number(j) + "]  " + txt);
			grid->setItem(i, j, cell);
		}
	}
	code->setPlainText(QString::fromUtf8(wave.json()));
	code->document()->setModified(false);
	updating = false;
	status->setText(QString("%1 条信号  ·  %2 拍     单击或拖动绘制，Shift 框选，双击编辑总线，双击行名设置属性")
						.arg(grid->rowCount())
						.arg(grid->columnCount()));
	drawPreview();
}
void WaveEditor::drawPreview() {
	preview->load(wave.drawio());
}
void WaveEditor::paintCell(int r, int c) {
	if (r < 0 || c < 0 || r >= draft.rows.size())
		return;
	int from = lastColumn < 0 ? c : lastColumn;
	for (int j = qMin(from, c); j <= qMax(from, c); ++j)
		setSymbol(draft.rows[r], j, brush);
	lastColumn = c;
	grid->setRangeSelected(QTableWidgetSelectionRange(r, qMin(from, c), r, qMax(from, c)), true);
}
bool WaveEditor::eventFilter(QObject *obj, QEvent *event) {
	if (obj == grid && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress)) {
		auto k = static_cast<QKeyEvent *>(event);
		if (k->matches(QKeySequence::Copy) || k->matches(QKeySequence::Paste) || k->matches(QKeySequence::Undo) ||
			k->matches(QKeySequence::Redo)) {
			event->accept();
			if (event->type() == QEvent::KeyPress && !code->document()->isModified()) {
				if (k->matches(QKeySequence::Undo))
					undo->undo();
				else if (k->matches(QKeySequence::Redo))
					undo->redo();
				else
					editBlock(k->matches(QKeySequence::Paste));
			}
			return true;
		}
	}
	if (obj != grid->viewport())
		return false;
	if (event->type() == QEvent::MouseButtonRelease && painting) {
		painting = false;
		if (draft.json() != wave.json())
			change(draft);
		return true;
	}
	if (event->type() != QEvent::MouseButtonPress && event->type() != QEvent::MouseButtonDblClick &&
		event->type() != QEvent::MouseMove)
		return false;
	auto m = static_cast<QMouseEvent *>(event);
	auto i = grid->indexAt(m->pos());
	if (!i.isValid() || !(m->buttons() & Qt::LeftButton))
		return false;
	if (i.row() >= wave.rows.size())
		return true;
	if (event->type() == QEvent::MouseButtonDblClick) {
		painting = false;
		auto w = wave;
		auto &r = w.rows[i.row()];
		bool ok;
		auto label = QInputDialog::getText(this, "总线数据", "数值或文字", QLineEdit::Normal,
										   i.data(Qt::UserRole + 1).toString(), &ok);
		if (ok) {
			setSymbol(r, i.column(), bus(brush) ? brush : QChar('='), label);
			change(w);
		}
		return true;
	}
	if (event->type() == QEvent::MouseButtonPress) {
		if (m->modifiers() & Qt::ShiftModifier)
			return false;
		if (code->document()->isModified()) {
			apply();
			return true;
		}
		grid->setFocus();
		grid->setCurrentIndex(i);
		grid->clearSelection();
		draft = wave;
		painting = true;
		lastColumn = -1;
	}
	if (painting) {
		paintCell(i.row(), i.column());
		return true;
	}
	return false;
}
void WaveEditor::cycles(bool insert) {
	auto w = wave;
	int at = qMax(0, grid->currentColumn());
	if (!insert && w.columns() <= 1)
		return;
	int size = w.columns();
	for (auto &r : w.rows) {
		auto waveText = r.wave().leftJustified(size, '.');
		if (insert)
			waveText.insert(at, at ? '.' : 'x');
		else {
			setSymbol(r, at, '.');
			waveText.remove(at, 1);
		}
		r.fields["wave"] = waveText;
		if (r.fields.contains("node")) {
			auto nodes = r.fields["node"].toString().leftJustified(size, '.');
			if (insert)
				nodes.insert(at, '.');
			else
				nodes.remove(at, 1);
			r.fields["node"] = nodes;
		}
	}
	change(w);
}
void WaveEditor::editBlock(bool paste) {
	auto clipboard = QApplication::clipboard();
	if (paste) {
		int row = grid->currentRow(), col = grid->currentColumn();
		if (row < 0 || col < 0 || clipboard->text().size() > 1000000)
			return;
		auto block = QJsonDocument::fromJson(clipboard->text().toUtf8()).array();
		auto w = wave;
		for (auto item : block) {
			if (row >= w.rows.size())
				break;
			auto &r = w.rows[row++];
			auto a = item.toArray();
			int c = col;
			for (auto v : a) {
				auto cell = v.toArray();
				if (cell.size() != 2 || cell[0].toString().size() != 1 || c >= 512)
					return;
				setSymbol(r, c++, cell[0].toString().front(), cell[1].toString());
			}
		}
		if (!block.isEmpty())
			change(w);
		return;
	}
	auto ranges = grid->selectedRanges();
	if (ranges.isEmpty())
		return;
	auto rect = ranges.first();
	QJsonArray block;
	for (int r = rect.topRow(); r <= rect.bottomRow(); ++r) {
		QJsonArray line;
		for (int c = rect.leftColumn(); c <= rect.rightColumn(); ++c) {
			auto item = grid->item(r, c);
			line.append(QJsonArray{item->data(Qt::UserRole).toString().leftJustified(1, '.'),
								   item->data(Qt::UserRole + 1).toString()});
		}
		block.append(line);
	}
	clipboard->setText(QString::fromUtf8(QJsonDocument(block).toJson(QJsonDocument::Compact)));
}
void WaveEditor::editRow(int i) {
	Row row = i < 0 ? Row{{},
						  QJsonObject{{"name", "sig" + QString::number(wave.rows.size())},
									  {"wave", QString("0").leftJustified(wave.columns(), '.')}}}
					: wave.rows[i];
	QDialog dialog(this);
	dialog.setWindowTitle("信号属性");
	auto form = new QFormLayout(&dialog);
	auto field = [&](QString label, QString value) {
		auto e = new QLineEdit(value);
		form->addRow(label, e);
		return e;
	};
	auto name = field("信号", row.name()), group = field("分组", row.group);
	auto symbols = field("波形", row.wave()), data = field("数据（逗号分隔）", row.labels().join(","));
	auto nodes = field("node", row.fields["node"].toString());
	auto color = field("颜色", row.fields.value("color").toString());
	QDoubleSpinBox period, phase;
	period.setRange(0.05, 64);
	phase.setRange(-1024, 1024);
	period.setValue(row.fields.value("period").toDouble(1));
	phase.setValue(row.fields.value("phase").toDouble());
	form->addRow("Period", &period);
	form->addRow("Phase", &phase);
	auto buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	form->addWidget(buttons);
	connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	if (!dialog.exec())
		return;
	row.group = group->text().trimmed();
	row.fields["name"] = name->text();
	row.fields["wave"] = symbols->text();
	row.fields["period"] = period.value();
	row.fields["phase"] = phase.value();
	if (nodes->text().isEmpty())
		row.fields.remove("node");
	else
		row.fields["node"] = nodes->text();
	if (data->text().isEmpty())
		row.fields.remove("data");
	else
		row.fields["data"] = QJsonArray::fromStringList(data->text().split(','));
	if (color->text().isEmpty())
		row.fields.remove("color");
	else
		row.fields["color"] = color->text();
	auto w = wave;
	if (i < 0)
		w.rows.append(row);
	else
		w.rows[i] = row;
	change(w);
}
QString WaveEditor::exportFile(const QString &path) {
	if (!apply())
		return "请先修正 WaveJSON";
	auto ext = QFileInfo(path).suffix().toLower();
	if (ext == "drawio")
		return writeFile(path, wave.drawio());
	if (ext == "json" || ext == "wavejson" || ext == "wavedrom")
		return writeFile(path, bytes());
	auto p = preview->page();
	if (!p)
		return "没有时序图";
	if (ext == "png")
		return writeFile(path, png(p->raster(), bytes()));
	if (ext == "svg")
		return writeFile(path, p->svg(bytes()));
	return "不支持该导出格式";
}
} // namespace svdiag
