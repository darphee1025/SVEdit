#include "app/FontSettingsPage.h"

#include "app/FileManagerLauncher.h"
#include "resources/BundledFont.h"
#include "resources/FontPolicy.h"
#include "resources/SystemFonts.h"
#include "resources/UserFonts.h"

#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFontDatabase>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QVBoxLayout>

namespace svedit {
namespace {
// 0 表示自动，单步调整时跳过不支持的字号。
class PointSizeBox final : public QSpinBox {
public:
	PointSizeBox(QWidget *parent, int smallest) : QSpinBox(parent), first(smallest) {}
	void stepBy(int steps) override {
		if (minimum() == 0 && ((value() == 0 && steps > 0) || (value() == first && steps < 0)))
			steps += (steps > 0 ? 1 : -1) * (first - 1);
		QSpinBox::stepBy(steps);
	}
private:
	int first;
};

void selectFamily(QComboBox *box, const QString &family) {
	int index = box->findData(family);
	if (index < 0) {
		box->addItem(availableFamily(family).isEmpty() ? family + "（不可用）" : family, family);
		index = box->count() - 1;
	}
	box->setCurrentIndex(index);
}

QString displayName(const QString &name) {
	static const QMap<QString, QString> names{
		{"SVEdit Latin Mono","文楷等宽西文"}, {"SimSun","宋体"}, {"Songti SC","宋体-简"}, {"Songti TC","宋体-繁"},
		{"STSong","华文宋体"}, {"PingFang SC","苹方-简"}, {"PingFang TC","苹方-繁"},
		{"Kaiti SC","楷体-简"}, {"STFangsong","华文仿宋"}, {"Heiti SC","黑体-简"},
		{"Microsoft YaHei","微软雅黑"}, {"SimHei","黑体"}, {"KaiTi","楷体"},
		{"Noto Serif CJK SC","思源宋体"}, {"Noto Sans CJK SC","思源黑体"}};
	return names.contains(name) ? names.value(name) + " · " + name : name;
}

QComboBox *familyBox(QWidget *parent, const QString &id) {
	auto *box = new QComboBox(parent);
	box->setObjectName(id);
	box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	box->setMinimumContentsLength(6);
	box->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	box->setEditable(true);
	box->setInsertPolicy(QComboBox::NoInsert);
	box->completer()->setFilterMode(Qt::MatchContains);
	box->completer()->setCompletionMode(QCompleter::PopupCompletion);
	box->completer()->setCaseSensitivity(Qt::CaseInsensitive);
	QObject::connect(box->lineEdit(), &QLineEdit::editingFinished, box, [box] {
		// 搜索框不接受拼错的字体名，未选中时保留原值。
		box->setEditText(box->itemText(box->currentIndex()));
	});
	QObject::connect(box, &QComboBox::currentTextChanged, box, &QWidget::setToolTip);
	return box;
}
}

FontSettingsPage::FontSettingsPage(const AppSettings &settings, QWidget *parent) : QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(8, 8, 8, 8);
	auto *top = new QHBoxLayout;
	layout->addLayout(top);
	top->addWidget(new QLabel("基础字体", this));
	base = familyBox(this, "settingsFontCombo");
	base->addItem("随包：霞鹜文楷等宽", QString());
	top->addWidget(base, 1);
	auto *presets = new QComboBox(this);
	presets->setObjectName("fontPresets");
	presets->addItems({"快速搭配…","技术文档","现代办公","简洁阅读","经典编程","现代编程"});
	presets->setToolTip("前三项设置 Markdown 正文、标题及表格，后两项设置源码和 Markdown 代码");
	top->addWidget(presets);
	connect(presets, QOverload<int>::of(&QComboBox::activated), this, [this,presets](int index) {
		preset(index);
		presets->setCurrentIndex(0);
	});

	caption = new QLabel(this);
	caption->setWordWrap(true);
	layout->addWidget(caption);
	example = new QLabel("信号使能  Signal_EN  0x1A  012345  ≥ 3.3 V", this);
	example->setObjectName("fontPreview");
	example->setTextFormat(Qt::PlainText);
	example->setFrameStyle(QFrame::StyledPanel);
	example->setMargin(6);
	example->setMinimumHeight(42);
	example->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	layout->addWidget(example);

	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	layout->addWidget(scroll, 1);
	auto *page = new QWidget;
	scroll->setWidget(page);
	auto *grid = new QGridLayout(page);
	grid->setContentsMargins(1, 2, 4, 2);
	grid->setColumnStretch(1, 1);
	grid->setColumnStretch(2, 1);
	grid->setVerticalSpacing(6);
	grid->addWidget(new QLabel("显示区域"), 0, 0);
	grid->addWidget(new QLabel("中文字体"), 0, 1);
	grid->addWidget(new QLabel("英文与数字"), 0, 2);
	grid->addWidget(new QLabel("字号"), 0, 3);

	const auto &report = BundledFont::install();
	UserFonts::rescan();
	const auto systemMono = SystemFonts::registerMonoFonts();
	QFontDatabase db;
	QStringList all = db.families();
	all.append(systemMono);
	all.append(UserFonts::families());
	all.removeDuplicates();
	all.sort(Qt::CaseInsensitive);
	QStringList chinese, latin, mono;
	for (const auto &family : all) {
		if (family.startsWith('.') || family == report.chosenFamily)
			continue;
		const auto scripts = db.writingSystems(family);
		const bool cjk = scripts.contains(QFontDatabase::SimplifiedChinese)
			|| scripts.contains(QFontDatabase::TraditionalChinese);
		if (cjk)
			chinese << family;
		if (db.isFixedPitch(family) || systemMono.contains(family) || family == "SVEdit Latin Mono")
			mono << family;
		if (!cjk && (scripts.contains(QFontDatabase::Latin) || scripts.isEmpty()))
			latin << family;
	}
	for (const auto &entry : report.entries) {
		if (!entry.defaultFont && entry.family != "SVEdit Latin Mono")
			base->addItem("随包：" + entry.displayName, entry.family);
	}
	for (const auto &name : mono + UserFonts::families())
		if (name != "SVEdit Latin Mono" && base->findData(name) < 0)
			base->addItem(displayName(name), name);

	auto addRow = [&](QString key, QString title, QString inherit, int minimum, int maximum) {
		const int i = rows.size()+1;
		auto *zh = familyBox(page, key+"ChineseFont");
		auto *en = familyBox(page, key+"LatinFont");
		const int smallest = key == "terminal" ? 8 : 6;
		auto *size = new PointSizeBox(page, smallest);
		size->setObjectName(key+"FontSize");
		size->setRange(minimum, maximum);
		if (!minimum) {
			connect(size, &QSpinBox::editingFinished, size, [size, smallest] {
				if (size->value() && size->value() < smallest)
					size->setValue(smallest);
			});
		}
		size->setSuffix(" pt");
		if (!minimum)
			size->setSpecialValueText(key == "ui" ? "系统" : "自动");
		zh->addItem(inherit, QString());
		zh->addItem("霞鹜文楷等宽", report.chosenFamily);
		for (const auto &name : chinese)
			zh->addItem(displayName(name), name);
		if (key == "terminal") {
			en->addItem("随包：霞鹜文楷等宽", "svedit-bundled-mono");
			en->addItem("系统等宽", QString());
		} else {
			en->addItem(inherit, QString());
		}
		const bool fixed = key == "code" || key == "mdCode" || key == "terminal";
		if (fixed) {
			for (const auto &name : mono)
				if (latin.contains(name))
					en->addItem(displayName(name), name);
		}
		if (key != "terminal") {
			for (const auto &name : latin)
				if (!fixed || !mono.contains(name))
					en->addItem(displayName(name), name);
		}
		for (QWidget *widget : QList<QWidget *>{zh, en, size}) {
			widget->setProperty("fontArea", key);
			widget->installEventFilter(this);
		}
		const Row row{key,title,zh,en,size};
		rows.append(row);
		grid->addWidget(new QLabel(title), i, 0);
		grid->addWidget(zh, i, 1);
		grid->addWidget(en, i, 2);
		grid->addWidget(size, i, 3);
		auto *reset = new QPushButton("还原", page);
		reset->setAutoDefault(false);
		reset->setObjectName(key+"FontReset");
		reset->setToolTip("仅恢复此行的默认设置");
		reset->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
		grid->addWidget(reset, i, 4);
		connect(reset, &QPushButton::clicked, this, [this,row] {
			loading = true;
			restoreRow(row, AppSettings{});
			loading = false;
			preview(row.key);
		});
		for (auto *box : {zh,en})
			connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
				[this,key](int){ preview(key); });
		connect(size, QOverload<int>::of(&QSpinBox::valueChanged), this,
			[this,key](int){ preview(key); });
	};
	addRow("code","代码 / 源码","跟随基础",6,48);
	addRow("ui","菜单 / 界面","跟随基础",0,32);
	addRow("panel","文件树 / 面板","跟随界面",6,36);
	addRow("markdown","MD 正文","跟随界面",0,48);
	addRow("heading","MD 标题","跟随正文",0,48);
	addRow("mdCode","MD 代码","原有排版",0,48);
	addRow("sheet","Excel / CSV","跟随界面",0,48);
	addRow("output","日志 / 问题","跟随界面",0,48);
	addRow("terminal","终端","自动",0,32);
	addRow("diagram","模块图 / 状态图","跟随界面",0,48);
	int i = rows.size()+1;
	workbook = new QCheckBox("Excel 优先使用工作簿中的字体和字号（只读）",page);
	workbook->setObjectName("useWorkbookFonts");
	grid->addWidget(workbook, i++, 0, 1, 5);
	spacing = new QDoubleSpinBox(page);
	spacing->setRange(0.8,3.0);
	spacing->setSingleStep(0.05);
	grid->addWidget(new QLabel("代码行距倍数"),i,0);
	grid->addWidget(spacing,i++,1);
	auto *hint = new QLabel("字体框可输入名称搜索。代码优先选等宽字体，便于按列对齐。把 .ttf、.otf 或 .ttc 放入字体目录后重新打开设置。");
	hint->setWordWrap(true);
	hint->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
	grid->addWidget(hint,i++,0,1,5);
	auto *directory = new QLineEdit(QDir::toNativeSeparators(UserFonts::fontDirectory()));
	directory->setReadOnly(true);
	directory->setCursorPosition(0);
	auto *open = new QPushButton("打开字体目录");
	open->setAutoDefault(false);
	connect(open,&QPushButton::clicked,this,[]{
		const auto directory = UserFonts::fontDirectory();
		filemanager::reveal(directory, directory);
	});
	grid->addWidget(open,i,0);
	grid->addWidget(directory,i++,1,1,4);
	grid->setRowStretch(i,1);
	connect(base,QOverload<int>::of(&QComboBox::currentIndexChanged),this,[this](int){ preview("code"); });
	restore(settings);
}

bool FontSettingsPage::eventFilter(QObject *watched, QEvent *event) {
	if (event->type() == QEvent::FocusIn)
		preview(watched->property("fontArea").toString());
	return QWidget::eventFilter(watched, event);
}

void FontSettingsPage::restoreRow(const Row &row, const AppSettings &settings) {
	const auto choice = settings.fonts.value(row.key);
	selectFamily(row.chinese, choice.chinese);
	selectFamily(row.latin, row.key == "terminal" ? settings.terminalFontFamily : choice.latin);
	if (row.key == "code") row.size->setValue(settings.pointSize);
	else if (row.key == "ui") row.size->setValue(settings.uiPointSize);
	else if (row.key == "panel") row.size->setValue(settings.panelPointSize);
	else if (row.key == "terminal") row.size->setValue(settings.terminalFontSize);
	else row.size->setValue(choice.size);
}

void FontSettingsPage::restore(const AppSettings &settings) {
	loading = true;
	selectFamily(base,settings.fontFamily);
	for (const auto &row : rows)
		restoreRow(row,settings);
	spacing->setValue(settings.lineSpacing);
	workbook->setChecked(settings.useWorkbookFonts);
	loading = false;
	preview("code");
}

void FontSettingsPage::store(AppSettings &settings) const {
	settings.fontFamily = base->currentData().toString();
	settings.lineSpacing = spacing->value();
	settings.useWorkbookFonts = workbook->isChecked();
	for (const auto &row : rows) {
		FontChoice choice{row.latin->currentData().toString(),row.chinese->currentData().toString(),0};
		const int size = row.size->value();
		if (row.key == "code") settings.pointSize = size;
		else if (row.key == "ui") settings.uiPointSize = size;
		else if (row.key == "panel") settings.panelPointSize = size;
		else if (row.key == "terminal") {
			settings.terminalFontFamily = choice.latin;
			settings.terminalFontSize = size;
			choice.latin.clear();
		} else choice.size = size;
		if (choice.empty())
			settings.fonts.remove(row.key);
		else
			settings.fonts.insert(row.key,choice);
	}
}

void FontSettingsPage::preview(const QString &key) {
	if (loading)
		return;
	AppSettings settings;
	store(settings);
	auto font = uiFontForSettings(QApplication::font(),settings);
	if (key == "code" || key == "mdCode")
		font = codeFont(settings);
	if (key == "panel")
		font.setPointSize(settings.panelPointSize);
	if (key == "heading")
		font = areaFont(font,settings.fonts.value("markdown"));
	if (key == "terminal") {
		font = terminalFont(settings.terminalFontFamily);
		font.setPointSize(settings.terminalFontSize ? settings.terminalFontSize : qMax(8, font.pointSize() - 1));
	}
	if (key != "code" && key != "ui")
		font = areaFont(font,settings.fonts.value(key));
	example->setFont(font);
	for (const auto &row : rows)
		if (row.key == key)
			caption->setText(row.title + "  ·  " + font.families().join(" / ").replace("SVEdit Latin Mono", "文楷等宽西文"));
}

void FontSettingsPage::preset(int index) {
	if (!index)
		return;
	const QVector<QStringList> chinese{
		{}, {"SimSun","Songti SC","STSong","Noto Serif CJK SC"},
		{"Microsoft YaHei","PingFang SC","Noto Sans CJK SC"},
		{"PingFang SC","Noto Sans CJK SC"}, {}, {"Noto Sans Mono CJK SC"}};
	const QVector<QStringList> latin{
		{}, {"Times New Roman","Liberation Serif","Times","DejaVu Serif"},
		{"Calibri","Carlito","Helvetica Neue","Arial"}, {"Arial","Helvetica","Liberation Sans"},
		{"Consolas","Menlo","DejaVu Sans Mono"}, {"JetBrains Mono","Cascadia Mono","Menlo"}};
	auto choose = [](QComboBox *box, const QStringList &names, const QString &fallback) {
		for (const auto &name : names) {
			const int i = box->findData(name);
			if (i >= 0) {
				box->setCurrentIndex(i);
				return;
			}
		}
		selectFamily(box, fallback);
	};
	loading = true;
	for (const auto &row : rows) {
		const bool use = index <= 3 ? (row.key == "markdown" || row.key == "heading" || row.key == "sheet")
			: (row.key == "code" || row.key == "mdCode");
		if (!use)
			continue;
		choose(row.chinese, chinese.at(index), BundledFont::install().chosenFamily);
		choose(row.latin, latin.at(index), "Ubuntu Mono");
	}
	loading = false;
	preview(index <= 3 ? "markdown" : "code");
}
} // namespace svedit
