#include "app/SheetView.h"
#include "app/Workbook.h"
#include "resources/FontPolicy.h"
#include "settings/AppSettings.h"
#include <QFontDatabase>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QTabBar>
#include <QTableView>
#include <QToolBar>
#include <QVBoxLayout>
#include <algorithm>
#include <numeric>

namespace svedit {
class SheetModel final : public QAbstractTableModel {
public:
	explicit SheetModel(QObject *parent) : QAbstractTableModel(parent) {}
	Workbook book;
	QFont baseFont;
	bool original = false;
	QVector<QFont> styleFonts;
	void rebuildFonts() {
		styleFonts.clear();
		QFontDatabase database;
		QSet<QString> installed;
		if (original) {
			for (const auto &family : database.families())
				installed.insert(family.toCaseFolded());
		}
		for (const auto &style : book.styles) {
			QFont font = baseFont;
			if (original && !style.family.isEmpty() && installed.contains(style.family.toCaseFolded()))
				font.setFamilies(QStringList{style.family} + baseFont.families());
			if (original && style.pointSize > 0)
				font.setPointSizeF(style.pointSize);
			font.setBold(style.bold);
			font.setItalic(style.italic);
			styleFonts.append(font);
		}
	}
	const Sheet *sheet = nullptr;
	QVector<int> rows;
	int rowCount(const QModelIndex & = {}) const override { return rows.size(); }
	int columnCount(const QModelIndex & = {}) const override { return sheet ? sheet->columns : 0; }

	QVariant headerData(int i, Qt::Orientation dir, int role) const override {
		if (role != Qt::DisplayRole)
			return {};
		return dir == Qt::Horizontal ? Workbook::columnName(i) : QString::number(rows.value(i)+1);
	}
	QVariant data(const QModelIndex &index, int role) const override {
		if (!sheet || !index.isValid() || index.row() >= rows.size())
			return {};
		auto it = sheet->cells.constFind(Sheet::key(rows.at(index.row()), index.column()));
		if (it == sheet->cells.cend())
			return {};
		if (role == Qt::DisplayRole)
			return it->text;
		if (role == Qt::ToolTipRole)
			return (it->formula.isEmpty() ? it->text : "="+it->formula).toHtmlEscaped();
		if (it->style >= 0 && it->style < book.styles.size()) {
			const auto &style = book.styles.at(it->style);
			if (role == Qt::FontRole && (original || style.bold || style.italic))
				return styleFonts.value(it->style, baseFont);
			if (role == Qt::BackgroundRole && style.fill.isValid())
				return style.fill;
			if (role == Qt::ForegroundRole && style.ink.isValid())
				return style.ink;
			if (role == Qt::ForegroundRole && style.fill.isValid())
				return style.fill.lightness() > 128 ? QColor(Qt::black) : QColor(Qt::white);
		}
		return {};
	}
	void select(const Sheet *current, const QString &needle = {}) {
		beginResetModel();
		sheet = current;
		rows.resize(sheet ? sheet->rows : 0);
		std::iota(rows.begin(), rows.end(), 0);
		if (sheet && !needle.isEmpty()) {
			QSet<int> keep{0};
			for (auto i=sheet->cells.cbegin(); i!=sheet->cells.cend(); ++i)
				if (i->text.contains(needle, Qt::CaseInsensitive))
					keep.insert(i.key()/16384);
			rows.erase(std::remove_if(rows.begin(),rows.end(),[&](int r){ return !keep.contains(r); }),rows.end());
		}
		endResetModel();
	}
	void sort(int column, Qt::SortOrder order) override {
		if (!sheet || !sheet->spans.isEmpty() || rows.size() < 3 || column < 0)
			return;
		beginResetModel();
		std::stable_sort(rows.begin()+1,rows.end(),[&](int a,int b) {
			auto x = sheet->cells.value(Sheet::key(a,column)).text;
			auto y = sheet->cells.value(Sheet::key(b,column)).text;
			bool left, right;
			double u = x.toDouble(&left), v = y.toDouble(&right);
			int cmp = left != right ? (left ? -1 : 1) : left ? int(u>v)-int(u<v) : x.compare(y,Qt::CaseInsensitive);
			return order == Qt::AscendingOrder ? cmp<0 : cmp>0;
		});
		endResetModel();
	}
};

SheetView::SheetView(QWidget *parent, QToolBar *bar) : QWidget(parent),
	model(new SheetModel(this)), table(new QTableView(this)), query(new QLineEdit(this)),
	status(new QLabel(this)), detail(new QLabel(this)), tabs(new QTabBar(this)) {
	auto layout = new QVBoxLayout(this);
	layout->setContentsMargins(0,0,0,0);
	table->setObjectName("sheetTable");
	model->baseFont = table->font();
	table->setModel(model);
	table->setSelectionMode(QAbstractItemView::ContiguousSelection);
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setAlternatingRowColors(true);
	table->horizontalHeader()->setDefaultSectionSize(140);
	table->verticalHeader()->setDefaultSectionSize(34);
	table->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
	table->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
	table->installEventFilter(this);
	table->viewport()->installEventFilter(this);
	setFocusProxy(table);
	query->setObjectName("sheetQuery");
	query->setClearButtonEnabled(true);
	query->setPlaceholderText("查找当前工作表，回车查找下一处");
	connect(query,&QLineEdit::returnPressed,this,&SheetView::search);
	auto line = new QHBoxLayout;
	line->addWidget(query,1);
	line->addWidget(status);
	layout->addLayout(line);
	detail->setTextFormat(Qt::PlainText);
	detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
	detail->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Fixed);
	detail->setMaximumHeight(48);
	status->setTextFormat(Qt::PlainText);
	layout->addWidget(detail);
	layout->addWidget(table,1);
	layout->insertWidget(0,tabs);
	tabs->setObjectName("sheetTabs");
	tabs->setExpanding(false);
	tabs->setElideMode(Qt::ElideRight);
	connect(tabs,&QTabBar::currentChanged,this,&SheetView::showSheet);
	connect(table->selectionModel(),&QItemSelectionModel::currentChanged,this,[this](const QModelIndex &i) {
		if (!i.isValid() || !model->sheet)
			return;
		int r = model->rows.at(i.row());
		auto cell = model->sheet->cells.value(Sheet::key(r,i.column()));
		detail->setText(Workbook::columnName(i.column()) + QString::number(r+1) + "   " +
			(cell.formula.isEmpty() ? cell.text : "="+cell.formula+"    缓存显示值："+cell.text));
	});
	bar->addAction("查找下一处",this,&SheetView::search);
	bar->addAction("复制",this,&SheetView::copy);
	filter = bar->addAction("筛选");
	filter->setCheckable(true);
	connect(filter,&QAction::toggled,this,&SheetView::updateRows);
	connect(query,&QLineEdit::textChanged,this,[this] {
		if (filter->isChecked())
			updateRows();
	});
	ascending = bar->addAction("升序",this,[this]{ model->sort(table->currentIndex().column(),Qt::AscendingOrder); });
	descending = bar->addAction("降序",this,[this]{ model->sort(table->currentIndex().column(),Qt::DescendingOrder); });
	for (auto action : {ascending,descending,filter})
		action->setToolTip("按首行表头保留原行，仅改变视图。含合并单元格的工作表不支持此操作。");
	pinRow = bar->addAction("冻结首行");
	pinCol = bar->addAction("冻结首列");
	for (auto action : {pinRow,pinCol}) {
		action->setCheckable(true);
		connect(action,&QAction::toggled,this,&SheetView::freeze);
	}
	auto wrap = bar->addAction("自动换行");
	wrap->setCheckable(true);
	connect(wrap,&QAction::toggled,this,[this](bool on) {
		table->setWordWrap(on);
		table->verticalHeader()->setSectionResizeMode(on ? QHeaderView::ResizeToContents : QHeaderView::Interactive);
		table->verticalHeader()->setResizeContentsPrecision(24);
	});
	table->setWordWrap(false);
	connect(table->horizontalHeader(),&QHeaderView::sectionResized,this,[this](int i,int,int size) {
		for (auto v : frozen)
			if (v)
				v->setColumnWidth(i,size);
		arrange();
	});
	connect(table->verticalHeader(),&QHeaderView::sectionResized,this,[this](int i,int,int size) {
		for (auto v : frozen)
			if (v)
				v->setRowHeight(i,size);
		arrange();
	});
}

void SheetView::applyFonts(const AppSettings &settings) {
	model->original = settings.useWorkbookFonts;
	model->baseFont = areaFont(QApplication::font(), settings.fonts.value("sheet"));
	model->rebuildFonts();
	applyFontToWidgetTree(table, model->baseFont);
	detail->setFont(model->baseFont);
	const int height = settings.fonts.value("sheet").empty()
		? 34 : std::max(34, table->fontMetrics().height() + 6);
	table->verticalHeader()->setDefaultSectionSize(height);
	for (auto v : frozen) {
		if (v) {
			v->setFont(model->baseFont);
			v->verticalHeader()->setDefaultSectionSize(table->verticalHeader()->defaultSectionSize());
			v->viewport()->update();
		}
	}
	table->viewport()->update();
	arrange();
}

void SheetView::load(const QByteArray &bytes, bool csv) {
	const int previous = tabs->currentIndex();
	model->select(nullptr);
	auto error = model->book.load(bytes,csv);
	model->rebuildFonts();
	QSignalBlocker guard(tabs);
	while (tabs->count())
		tabs->removeTab(0);
	for (const auto &s : model->book.sheets)
		tabs->addTab(QString(s.name).replace("&","&&"));
	tabs->setVisible(tabs->count()>1);
	tabs->setCurrentIndex(previous>=0 && previous<tabs->count() ? previous : 0);
	showSheet(tabs->currentIndex());
	if (!error.isEmpty())
		detail->setText(error);
}

void SheetView::showSheet(int index) {
	table->clearSpans();
	auto sheet = index >= 0 && index < model->book.sheets.size() ? &model->book.sheets.at(index) : nullptr;
	bool sortable = sheet && sheet->spans.isEmpty();
	for (auto a : {filter,ascending,descending})
		a->setEnabled(sortable);
	{
		QSignalBlocker guard(filter);
		filter->setChecked(false);
	}
	model->select(sheet);
	detail->clear();
	status->clear();
	if (!sheet) {
		freeze();
		return;
	}
	for (int i=0; i<sheet->columns; ++i)
		table->setColumnWidth(i,sheet->widths.value(i,140));
	for (const auto &r : sheet->spans)
		if (r.width()>1 || r.height()>1)
			table->setSpan(r.y(),r.x(),r.height(),r.width());
	table->scrollToTop();
	table->horizontalScrollBar()->setValue(0);
	updateRows();
}

void SheetView::updateRows() {
	if (!model->sheet)
		return;
	model->select(model->sheet,filter->isChecked() ? query->text() : QString());
	status->setText(QString("%1 行 × %2 列  %3").arg(model->rowCount()).arg(model->columnCount())
		.arg(model->book.encoding.isEmpty() ? "只读 · 公式不重算" : model->book.encoding));
	detail->clear();
	freeze();
}

void SheetView::focusSearch() {
	query->setFocus();
	query->selectAll();
}
bool SheetView::legacyCsv() const { return model->book.encoding.startsWith("GBK"); }

void SheetView::search() {
	if (query->text().isEmpty()) {
		focusSearch();
		return;
	}
	auto sheet = model->sheet;
	if (!sheet)
		return;
	QVector<int> position(sheet->rows,-1);
	for (int i=0; i<model->rows.size(); ++i)
		position[model->rows[i]] = i;
	auto current = table->currentIndex();
	int start = current.isValid() ? Sheet::key(current.row(),current.column()) : -1;
	int first = INT_MAX, next = INT_MAX;
	for (auto i=sheet->cells.cbegin(); i!=sheet->cells.cend(); ++i) {
		int r = position.at(i.key()/16384);
		if (r < 0 || !i->text.contains(query->text(),Qt::CaseInsensitive))
			continue;
		int key = Sheet::key(r,i.key()%16384);
		first = qMin(first,key);
		if (key>start)
			next = qMin(next,key);
	}
	if (first == INT_MAX) {
		detail->setText("当前工作表没有匹配项");
		return;
	}
	if (next == INT_MAX)
		next = first;
	auto index = model->index(next/16384,next%16384);
	table->setCurrentIndex(index);
	table->scrollTo(index,QAbstractItemView::PositionAtCenter);
}

void SheetView::copy() {
	auto ranges = table->selectionModel()->selection();
	if (ranges.isEmpty())
		return;
	const auto &rect = ranges.first();
	if (qint64(rect.width())*rect.height() > 500000) {
		detail->setText("选区过大，请缩小复制范围");
		return;
	}
	QString out;
	for (int r=rect.top(); r<=rect.bottom(); ++r) {
		if (r != rect.top())
			out += '\n';
		for (int c=rect.left(); c<=rect.right(); ++c) {
			if (c != rect.left())
				out += '\t';
			auto text = model->index(r,c).data().toString();
			if (text.contains('\t') || text.contains('\n') || text.contains('"'))
				text = "\"" + text.replace("\"","\"\"") + "\"";
			out += text;
			if (out.size() > 16000000) {
				detail->setText("复制内容过大");
				return;
			}
		}
	}
	QApplication::clipboard()->setText(out);
}

bool SheetView::eventFilter(QObject *obj,QEvent *event) {
	if (obj == table->viewport() && event->type() == QEvent::Resize)
		arrange();
	if (obj == table && (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)
		&& static_cast<QKeyEvent *>(event)->matches(QKeySequence::Copy)) {
		event->accept();
		if (event->type()==QEvent::KeyPress)
			copy();
		return true;
	}
	return false;
}

// Clipped child views share indexes and selection. Only the unfrozen axis scrolls.
void SheetView::freeze() {
	for (int i=0; i<3; ++i) {
		delete frozen[i];
		frozen[i] = nullptr;
		if (!model->rowCount() || !model->columnCount() || (i!=1 && !pinRow->isChecked()) || (i!=0 && !pinCol->isChecked()))
			continue;
		auto v = frozen[i] = new QTableView(table->viewport());
		v->setFont(model->baseFont);
		v->setModel(model);
		v->setSelectionModel(table->selectionModel());
		v->setEditTriggers(QAbstractItemView::NoEditTriggers);
		v->setFocusProxy(table);
		v->setFrameShape(QFrame::NoFrame);
		v->horizontalHeader()->hide();
		v->verticalHeader()->hide();
		v->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		v->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
		v->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
		v->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
		v->setAlternatingRowColors(true);
		v->verticalHeader()->setDefaultSectionSize(table->verticalHeader()->defaultSectionSize());
		for (int c=0; c<model->columnCount(); ++c)
			v->setColumnWidth(c,table->columnWidth(c));
		v->setRowHeight(0,table->rowHeight(0));
		for (const auto &r : model->sheet->spans)
			if (r.width()>1 || r.height()>1)
				v->setSpan(r.y(),r.x(),r.height(),r.width());
		v->show();
		if (i!=2) {
			auto src = i ? table->verticalScrollBar() : table->horizontalScrollBar();
			auto dst = i ? v->verticalScrollBar() : v->horizontalScrollBar();
			connect(src,&QScrollBar::valueChanged,dst,&QScrollBar::setValue);
			dst->setValue(src->value());
		}
	}
	arrange();
}
void SheetView::arrange() {
	for (int i=0; i<3; ++i)
		if (auto v = frozen[i])
			v->setGeometry(0,0,i==0 ? table->viewport()->width() : table->columnWidth(0),
				i==1 ? table->viewport()->height() : table->rowHeight(0));
}
}
