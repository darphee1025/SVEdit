#include "app/FolderCompare.h"

#include "analysis/LineDiff.h"
#include "app/Theme.h"
#include "doc/DocumentService.h"
#include "editor/Language.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QClipboard>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPolygonF>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QToolButton>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace svedit {
namespace {

constexpr int kIndexRole = Qt::UserRole + 1;  ///< m_entries 的下标（第 0 列）
constexpr int kKindRole = Qt::UserRole + 2;   ///< FolderEntryKind（第 1 列）
constexpr int kFolderRole = Qt::UserRole + 3; ///< 是否文件夹（第 0 列）

/// 两个文件都按 1MB 分块读到 EOF 为止，避免大文件整体进内存。
bool fileBytesEqual(const QString &leftPath, const QString &rightPath) {
	QFile left(leftPath);
	QFile right(rightPath);
	if (!left.open(QIODevice::ReadOnly) || !right.open(QIODevice::ReadOnly))
		return false;
	const qint64 chunk = 1 << 20;
	while (true) {
		const QByteArray leftBytes = left.read(chunk);
		const QByteArray rightBytes = right.read(chunk);
		if (leftBytes != rightBytes)
			return false;
		if (leftBytes.isEmpty())
			return true;
	}
}

QString firstLineOf(const QString &text) {
	const int newline = text.indexOf(QLatin1Char('\n'));
	return newline < 0 ? text : text.left(newline);
}

QString formatSize(qint64 bytes) {
	if (bytes < 1024)
		return QStringLiteral("%1 B").arg(bytes);
	if (bytes < 1024 * 1024)
		return QStringLiteral("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
	if (bytes < 1024 * 1024 * 1024)
		return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024), 0, 'f', 1);
	return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024 * 1024), 0, 'f', 2);
}

/// 今年的文件只显示「月-日 时:分」，更早的带年份。
QString formatTime(const QDateTime &time) {
	const QString pattern = time.date().year() == QDate::currentDate().year()
		? QStringLiteral("MM-dd HH:mm") : QStringLiteral("yyyy-MM-dd");
	return time.toString(pattern);
}

QStringList filterPresets() {
	return {QStringLiteral("全部文件"),
		QStringLiteral("HDL 源文件 (*.v *.vh *.sv *.svh *.svi *.svp *.uvm)"),
		QStringLiteral("脚本与列表 (*.f *.lst *.tcl *.do *.sdc *.xdc *.sh *.csh *.py)"),
		QStringLiteral("文档与日志 (*.txt *.md *.log *.yaml *.yml)")};
}

/// 过滤框的文字 → 文件名通配模式。「HDL 源文件 (*.v *.sv)」取括号里的部分；
/// 「全部文件」或空串表示不过滤；自己输入时多个模式用分号、逗号或空格分隔。
QStringList filterPatterns(const QString &text) {
	QString cleaned = text.simplified();
	if (cleaned.isEmpty() || cleaned == QStringLiteral("全部文件"))
		return {};
	const int open = cleaned.lastIndexOf(QLatin1Char('('));
	const int close = cleaned.lastIndexOf(QLatin1Char(')'));
	if (open >= 0 && close > open)
		cleaned = cleaned.mid(open + 1, close - open - 1);
	return cleaned.split(QRegularExpression(QStringLiteral("[\\s;,]+")), Qt::SkipEmptyParts);
}

struct StatusColors {
	QColor mark[4]; ///< 图形：标记口径
	QColor text[4]; ///< 文字：按主题底色推导
};

StatusColors statusColors(const QString &themeId, const QColor &base) {
	const Theme &theme = themeById(themeId);
	const bool dark = theme.editor.background.lightness() < 128;
	StatusColors colors;
	colors.mark[int(FolderEntryKind::Different)] = semanticMarkColor(SemanticTier::Warning);
	colors.text[int(FolderEntryKind::Different)] = semanticColor(theme, SemanticTier::Warning);
	colors.mark[int(FolderEntryKind::Same)] = semanticMarkColor(SemanticTier::Info);
	colors.text[int(FolderEntryKind::Same)] = semanticColor(theme, SemanticTier::Info);
	// 仅左侧 / 仅右侧是方向色（左红右绿），沿用文件对比那一对，不进语义档位。
	colors.mark[int(FolderEntryKind::LeftOnly)] = compareSideColor(true, dark);
	colors.text[int(FolderEntryKind::LeftOnly)] = compareSideColor(true, dark, base);
	colors.mark[int(FolderEntryKind::RightOnly)] = compareSideColor(false, dark);
	colors.text[int(FolderEntryKind::RightOnly)] = compareSideColor(false, dark, base);
	return colors;
}

/// 状态图形：形状自己画，不依赖字体里有没有 ◀ ▶ 字形。
/// 仅左侧 = 左向三角、仅右侧 = 右向三角、不同 = 左右两个三角、相同 = 等号。
void drawStatusShape(QPainter *painter, FolderEntryKind kind, int x, int cy, const QColor &color) {
	painter->setPen(Qt::NoPen);
	painter->setBrush(color);
	QPolygonF triangle;
	switch (kind) {
	case FolderEntryKind::LeftOnly:
		triangle << QPointF(x + 10, cy - 6) << QPointF(x + 10, cy + 6) << QPointF(x, cy);
		painter->drawPolygon(triangle);
		break;
	case FolderEntryKind::RightOnly:
		triangle << QPointF(x, cy - 6) << QPointF(x, cy + 6) << QPointF(x + 10, cy);
		painter->drawPolygon(triangle);
		break;
	case FolderEntryKind::Different:
		triangle << QPointF(x + 5, cy - 6) << QPointF(x + 5, cy + 6) << QPointF(x, cy);
		painter->drawPolygon(triangle);
		triangle.clear();
		triangle << QPointF(x + 7, cy - 6) << QPointF(x + 7, cy + 6) << QPointF(x + 12, cy);
		painter->drawPolygon(triangle);
		break;
	case FolderEntryKind::Same:
		painter->drawRect(QRect(x, cy - 5, 11, 2));
		painter->drawRect(QRect(x, cy + 2, 11, 2));
		break;
	}
}

QString statusText(bool folder, FolderEntryKind kind) {
	switch (kind) {
	case FolderEntryKind::LeftOnly:
		return QStringLiteral("仅左侧");
	case FolderEntryKind::RightOnly:
		return QStringLiteral("仅右侧");
	case FolderEntryKind::Different:
		return folder ? QStringLiteral("含差异") : QStringLiteral("不同");
	case FolderEntryKind::Same:
		return QStringLiteral("相同");
	}
	return QString();
}

/// 状态列：形状 + 文字都由委托绘制。
class StatusDelegate : public QStyledItemDelegate {
public:
	using QStyledItemDelegate::QStyledItemDelegate;

	void setColors(const StatusColors &colors) {
		m_colors = colors;
	}

	QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
		QSize size = QStyledItemDelegate::sizeHint(option, index);
		size.setHeight(std::max(size.height(), 32));
		return size;
	}

	void paint(QPainter *painter, const QStyleOptionViewItem &option,
		const QModelIndex &index) const override {
		QStyleOptionViewItem opt(option);
		initStyleOption(&opt, index);
		const QString text = opt.text;
		opt.text.clear();
		const QWidget *widget = opt.widget;
		QStyle *style = widget ? widget->style() : QApplication::style();
		style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);

		const int kind = index.data(kKindRole).toInt();
		// 选中行整体用高亮前景色，保证在选中底色上可读。
		QColor shape = m_colors.mark[kind];
		QColor color = m_colors.text[kind];
		if (option.state & QStyle::State_Selected) {
			color = opt.palette.color(QPalette::HighlightedText);
			shape = color;
		}
		const QRect r = opt.rect;
		painter->save();
		painter->setRenderHint(QPainter::Antialiasing, true);
		drawStatusShape(painter, FolderEntryKind(kind), r.left() + 10, r.center().y(), shape);
		painter->setBrush(Qt::NoBrush);
		painter->setPen(color);
		painter->setFont(opt.font);
		const QRect textRect(r.left() + 30, r.top(), r.width() - 34, r.height());
		painter->drawText(textRect, Qt::AlignVCenter | Qt::AlignLeft, text);
		painter->restore();
	}

private:
	StatusColors m_colors;
};

/// 名称列：图标 22px，行高抬到 32px；绘制仍走默认委托。
class NameDelegate : public QStyledItemDelegate {
public:
	using QStyledItemDelegate::QStyledItemDelegate;

	QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override {
		QSize size = QStyledItemDelegate::sizeHint(option, index);
		size.setHeight(std::max(size.height(), 32));
		return size;
	}
};

QFrame *vSeparator(QWidget *parent) {
	auto *line = new QFrame(parent);
	line->setObjectName(QStringLiteral("folderCompareSeparator"));
	line->setFrameShape(QFrame::VLine);
	line->setFrameShadow(QFrame::Sunken);
	return line;
}

struct SideInfo {
	QString absolute;
	qint64 size = -1;
	QDateTime time;
};
using SideMap = QHash<QString, SideInfo>;

/// 递归列出 root 下的文件与文件夹。以 . 开头的条目（.git、.svn 等）不参与；
/// 指向目录的符号链接当作文件，不跟着走，避免绕圈。
void scanSide(const QFileInfo &root, bool recursive,
	const std::function<bool(const QString &)> &matches,
	SideMap *files, SideMap *folders) {
	std::function<void(const QString &absolute, const QString &prefix)> walk =
		[&](const QString &absolute, const QString &prefix) {
			const QFileInfoList infos = QDir(absolute).entryInfoList(
				QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
			for (const QFileInfo &info : infos) {
				const QString name = info.fileName();
				if (name.startsWith(QLatin1Char('.')))
					continue;
				const QString relative = prefix.isEmpty() ? name : prefix + QLatin1Char('/') + name;
				if (info.isDir() && !info.isSymLink()) {
					folders->insert(relative, {info.absoluteFilePath(), -1, QDateTime()});
					if (recursive)
						walk(info.absoluteFilePath(), relative);
				} else if (matches(name)) {
					files->insert(relative, {info.absoluteFilePath(), info.size(), info.lastModified()});
				}
			}
		};
	walk(root.absoluteFilePath(), QString());
}

} // namespace

/// 汇总行里的一个开关片：状态图形 + 「N 个状态」。选中 = 这一类显示在结果树里。
class StatusChip : public QToolButton {
public:
	StatusChip(FolderEntryKind kind, QWidget *parent)
		: QToolButton(parent), m_kind(kind) {
		setCheckable(true);
		setFocusPolicy(Qt::TabFocus);
		setCursor(Qt::PointingHandCursor);
		setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	}

	void setColors(const QColor &mark, const QColor &text) {
		m_mark = mark;
		m_text = text;
		update();
	}

	void setChipText(const QString &text) {
		m_textLabel = text;
		updateGeometry();
		update();
	}

	QSize sizeHint() const override {
		const QFontMetrics metrics(font());
		return QSize(kPad * 2 + 18 + metrics.horizontalAdvance(m_textLabel), metrics.height() + 10);
	}

protected:
	void paintEvent(QPaintEvent *) override {
		QPainter painter(this);
		painter.setRenderHint(QPainter::Antialiasing, true);
		const QRectF pill = QRectF(rect()).adjusted(1, 1, -1, -1);
		const bool on = isChecked();
		if ((on || underMouse()) && isEnabled()) {
			QColor fill = m_mark;
			fill.setAlpha(on ? 46 : 22);
			painter.setPen(Qt::NoPen);
			painter.setBrush(fill);
			painter.drawRoundedRect(pill, pill.height() / 2, pill.height() / 2);
		}
		const QColor muted = mutedTextColor(palette());
		drawStatusShape(&painter, m_kind, kPad, height() / 2, on ? m_mark : muted);
		painter.setBrush(Qt::NoBrush);
		painter.setPen(on ? m_text : muted);
		painter.drawText(QRect(kPad + 18, 0, width() - kPad - 18, height()),
			Qt::AlignVCenter | Qt::AlignLeft, m_textLabel);
	}

private:
	static constexpr int kPad = 12;
	FolderEntryKind m_kind;
	QString m_textLabel;
	QColor m_mark;
	QColor m_text;
};

FolderCompare::FolderCompare(QWidget *parent)
	: QDialog(parent) {
	setWindowTitle(QStringLiteral("文件夹对比"));
	setModal(false);
	setSizeGripEnabled(true);
	resize(1180, 720);
	m_message = QStringLiteral("选择左右两个文件夹，然后点“比较”");

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(6, 6, 6, 6);
	layout->setSpacing(6);

	auto *header = new QHBoxLayout;
	auto *title = new QLabel(QStringLiteral("文件夹对比"), this);
	QFont titleFont = title->font();
	titleFont.setBold(true);
	title->setFont(titleFont);
	header->addWidget(title);
	header->addStretch();
	auto *close = new QPushButton(QStringLiteral("关闭"), this);
	close->setObjectName(QStringLiteral("folderCompareClose"));
	connect(close, &QPushButton::clicked, this, &QDialog::reject);
	header->addWidget(close);
	layout->addLayout(header);

	auto *paths = new QHBoxLayout;
	paths->addWidget(new QLabel(QStringLiteral("左侧："), this));
	m_leftPath = new QLineEdit(this);
	m_leftPath->setObjectName(QStringLiteral("folderCompareLeftPath"));
	m_leftPath->setClearButtonEnabled(true);
	paths->addWidget(m_leftPath, 1);
	auto *browseLeft = new QPushButton(QStringLiteral("浏览…"), this);
	browseLeft->setObjectName(QStringLiteral("folderCompareBrowseLeft"));
	paths->addWidget(browseLeft);
	auto *swap = new QToolButton(this);
	swap->setObjectName(QStringLiteral("folderCompareSwap"));
	swap->setText(QStringLiteral("交换"));
	swap->setToolTip(QStringLiteral("交换左右两侧文件夹"));
	paths->addWidget(swap);
	paths->addWidget(new QLabel(QStringLiteral("右侧："), this));
	m_rightPath = new QLineEdit(this);
	m_rightPath->setObjectName(QStringLiteral("folderCompareRightPath"));
	m_rightPath->setClearButtonEnabled(true);
	paths->addWidget(m_rightPath, 1);
	auto *browseRight = new QPushButton(QStringLiteral("浏览…"), this);
	browseRight->setObjectName(QStringLiteral("folderCompareBrowseRight"));
	paths->addWidget(browseRight);
	auto *run = new QPushButton(QStringLiteral("比较"), this);
	run->setObjectName(QStringLiteral("folderCompareRun"));
	run->setDefault(true);
	paths->addWidget(run);
	layout->addLayout(paths);

	// 选项行：左半是过滤与递归（决定哪些文件参与比较），竖线右边是与文件对比同一套的比较规则。
	auto *options = new QHBoxLayout;
	options->addWidget(new QLabel(QStringLiteral("过滤："), this));
	m_filter = new QComboBox(this);
	m_filter->setObjectName(QStringLiteral("folderCompareFilter"));
	m_filter->setEditable(true);
	m_filter->setMinimumWidth(220);
	m_filter->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	m_filter->addItems(filterPresets());
	m_filter->setToolTip(QStringLiteral(
		"只比较文件名匹配的文件；可自己输入，多个模式用分号或空格分隔，例如 *.v;*.sv;*.svh。\n"
		"以 . 开头的文件和文件夹始终不参与。"));
	options->addWidget(m_filter, 1);
	m_recursive = new QCheckBox(QStringLiteral("包含子目录"), this);
	m_recursive->setObjectName(QStringLiteral("folderCompareRecursive"));
	m_recursive->setChecked(true);
	options->addWidget(m_recursive);
	options->addWidget(vSeparator(this));
	m_ignoreWhitespace = new QCheckBox(QStringLiteral("忽略空白"), this);
	m_ignoreWhitespace->setObjectName(QStringLiteral("folderCompareIgnoreWhitespace"));
	m_ignoreWhitespace->setChecked(m_rules.ignoreWhitespace);
	m_ignoreWhitespace->setToolTip(QStringLiteral(
		"比较时忽略空格、制表符等空白字符的差异（默认开）；关闭后缩进与行内空格的改动也计入差异。"));
	options->addWidget(m_ignoreWhitespace);
	m_commentMode = new QComboBox(this);
	m_commentMode->setObjectName(QStringLiteral("folderCompareCommentMode"));
	m_commentMode->addItems(commentModeLabels());
	m_commentMode->setCurrentIndex(static_cast<int>(m_rules.commentMode));
	m_commentMode->setToolTip(commentModeToolTip());
	options->addWidget(m_commentMode);
	options->addStretch();
	layout->addLayout(options);

	m_model = new QStandardItemModel(0, 5, this);
	m_model->setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("状态"),
		QStringLiteral("左侧（大小 · 时间）"), QStringLiteral("右侧（大小 · 时间）"),
		QStringLiteral("差异")});
	m_tree = new QTreeView(this);
	m_tree->setObjectName(QStringLiteral("folderCompareTree"));
	m_tree->setModel(m_model);
	m_tree->setUniformRowHeights(true);
	m_tree->setRootIsDecorated(true);
	m_tree->setIndentation(18);
	m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->setAllColumnsShowFocus(true);
	m_tree->setIconSize(QSize(22, 22));
	m_tree->header()->setStretchLastSection(false);
	m_tree->header()->setSectionResizeMode(QHeaderView::Interactive);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_tree->header()->resizeSection(1, 118);
	m_tree->header()->resizeSection(2, 262);
	m_tree->header()->resizeSection(3, 262);
	m_tree->header()->resizeSection(4, 124);
	m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
	m_tree->setItemDelegateForColumn(1, new StatusDelegate(m_tree));
	m_tree->setItemDelegateForColumn(0, new NameDelegate(m_tree));
	m_tree->setToolTip(QStringLiteral(
		"双击两侧都有的文件打开文件对比（带上这里的比较规则）；只在一侧存在的文件双击直接打开。\n"
		"只读：不修改、不复制任何文件。"));
	layout->addWidget(m_tree, 1);

	// 汇总行：每类状态一个开关片，点一下隐藏或显示这一类。
	auto *status = new QHBoxLayout;
	status->setSpacing(4);
	m_summaryLead = new QLabel(this);
	m_summaryLead->setObjectName(QStringLiteral("folderCompareSummary"));
	m_summaryLead->setTextFormat(Qt::RichText);
	m_summaryLead->setTextInteractionFlags(Qt::TextSelectableByMouse);
	status->addWidget(m_summaryLead);
	m_chips.resize(4);
	const struct {
		FolderEntryKind kind;
		const char *name;
		const char *tip;
	} chipSpecs[] = {
		{FolderEntryKind::Different, "Different", "点击隐藏或显示“不同”的文件"},
		{FolderEntryKind::LeftOnly, "LeftOnly", "点击隐藏或显示“仅左侧”的文件"},
		{FolderEntryKind::RightOnly, "RightOnly", "点击隐藏或显示“仅右侧”的文件"},
		{FolderEntryKind::Same, "Same", "点击隐藏或显示“相同”的文件"},
	};
	for (const auto &spec : chipSpecs) {
		auto *chip = new StatusChip(spec.kind, this);
		chip->setObjectName(QStringLiteral("folderCompareChip") + QLatin1String(spec.name));
		chip->setToolTip(QString::fromUtf8(spec.tip));
		chip->setChecked(spec.kind != FolderEntryKind::Same); // 默认隐藏「相同」
		m_chips[int(spec.kind)] = chip;
		connect(chip, &QToolButton::toggled, this, [this] { applyVisibility(); });
		status->addWidget(chip);
	}
	status->addStretch();
	layout->addLayout(status);

	const auto browse = [this](QLineEdit *target) {
		const QString current = target->text().trimmed();
		const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("选择文件夹"),
			current.isEmpty() ? QDir::homePath() : current);
		if (!dir.isEmpty())
			target->setText(dir);
	};
	connect(browseLeft, &QPushButton::clicked, this, [this, browse] { browse(m_leftPath); });
	connect(browseRight, &QPushButton::clicked, this, [this, browse] { browse(m_rightPath); });
	connect(swap, &QToolButton::clicked, this, [this] {
		const QString left = m_leftPath->text();
		m_leftPath->setText(m_rightPath->text());
		m_rightPath->setText(left);
		if (!m_leftPath->text().trimmed().isEmpty() && !m_rightPath->text().trimmed().isEmpty())
			runCompare();
	});
	connect(run, &QPushButton::clicked, this, &FolderCompare::runCompare);
	connect(m_leftPath, &QLineEdit::returnPressed, this, &FolderCompare::runCompare);
	connect(m_rightPath, &QLineEdit::returnPressed, this, &FolderCompare::runCompare);
	// 过滤框：选预设或按回车才重新比较，逐字输入时不打断。
	connect(m_filter, qOverload<int>(&QComboBox::activated), this, [this](int) { runCompare(); });
	connect(m_recursive, &QCheckBox::toggled, this, [this](bool) { runCompare(); });
	connect(m_ignoreWhitespace, &QCheckBox::toggled, this, [this](bool checked) {
		if (m_updatingUi)
			return;
		m_rules.ignoreWhitespace = checked;
		runCompare();
	});
	connect(m_commentMode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
		if (m_updatingUi)
			return;
		m_rules.commentMode = static_cast<analysis::CommentMode>(index);
		runCompare();
	});
	connect(m_tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
		const Entry *entry = entryAt(index);
		if (entry)
			activate(entry->path);
	});
	connect(m_tree, &QTreeView::customContextMenuRequested, this, &FolderCompare::showContextMenu);

	applyTheme();
	updateSummary();
}

void FolderCompare::setSettings(const AppSettings &settings) {
	m_settings = settings;
	applyTheme();
}

void FolderCompare::setFolders(const QString &left, const QString &right, bool run) {
	if (!left.isEmpty())
		m_leftPath->setText(QDir::cleanPath(left));
	if (!right.isEmpty())
		m_rightPath->setText(QDir::cleanPath(right));
	if (run)
		runCompare();
}

void FolderCompare::setRules(const CompareRules &rules) {
	m_rules = rules;
	m_updatingUi = true;
	m_ignoreWhitespace->setChecked(rules.ignoreWhitespace);
	m_commentMode->setCurrentIndex(static_cast<int>(rules.commentMode));
	m_updatingUi = false;
}

void FolderCompare::setFilter(const QString &text) {
	m_filter->setCurrentText(text);
	runCompare();
}

void FolderCompare::setRecursive(bool recursive) {
	m_recursive->setChecked(recursive);
}

void FolderCompare::setChipChecked(FolderEntryKind kind, bool checked) {
	if (StatusChip *chip = m_chips.value(int(kind)))
		chip->setChecked(checked);
}

void FolderCompare::runCompare() {
	const QString leftRoot = QDir::cleanPath(m_leftPath->text().trimmed());
	const QString rightRoot = QDir::cleanPath(m_rightPath->text().trimmed());
	auto fail = [this](const QString &message) {
		m_message = message;
		m_messageTier = SemanticTier::Warning;
		m_entries.clear();
		m_rowOf.clear();
		m_fileCount = 0;
		for (int &count : m_counts)
			count = 0;
		rebuildTree();
		updateSummary();
	};
	if (leftRoot.isEmpty() || rightRoot.isEmpty()) {
		fail(QStringLiteral("请选择左右两个文件夹"));
		return;
	}
	const QFileInfo leftInfo(leftRoot);
	const QFileInfo rightInfo(rightRoot);
	if (!leftInfo.isDir()) {
		fail(QStringLiteral("左侧不是文件夹：%1").arg(leftRoot));
		return;
	}
	if (!rightInfo.isDir()) {
		fail(QStringLiteral("右侧不是文件夹：%1").arg(rightRoot));
		return;
	}

	QApplication::setOverrideCursor(Qt::WaitCursor);
	// QDir::match 用通配符匹配文件名，不区分大小写。
	const QStringList patterns = filterPatterns(m_filter->currentText());
	const auto matches = [&patterns](const QString &name) {
		return patterns.isEmpty() || QDir::match(patterns, name);
	};
	SideMap leftFiles;
	SideMap leftFolders;
	SideMap rightFiles;
	SideMap rightFolders;
	scanSide(leftInfo, m_recursive->isChecked(), matches, &leftFiles, &leftFolders);
	scanSide(rightInfo, m_recursive->isChecked(), matches, &rightFiles, &rightFolders);

	// 两侧路径取并集；按路径排序后父文件夹一定排在子项前面。
	QSet<QString> paths;
	for (const QString &path : leftFiles.keys() + leftFolders.keys() + rightFiles.keys()
			+ rightFolders.keys()) {
		paths.insert(path);
	}
	QStringList ordered(paths.cbegin(), paths.cend());
	std::sort(ordered.begin(), ordered.end(), [](const QString &a, const QString &b) {
		return QString::compare(a, b, Qt::CaseInsensitive) < 0;
	});

	const QMap<QString, QString> suffixes = m_settings.languageSuffixes.isEmpty()
		? lang::defaultSuffixMap() : m_settings.languageSuffixes;
	analysis::DiffOptions diffOptions;
	diffOptions.ignoreWhitespace = m_rules.ignoreWhitespace;
	diffOptions.commentMode = m_rules.commentMode;
	DocumentService leftDocument;
	DocumentService rightDocument;

	m_entries.clear();
	m_entries.reserve(ordered.size());
	for (const QString &path : ordered) {
		Entry entry;
		entry.path = path;
		entry.name = QFileInfo(path).fileName();
		const bool leftDir = leftFolders.contains(path);
		const bool rightDir = rightFolders.contains(path);
		const SideInfo leftFile = leftFiles.value(path);
		const SideInfo rightFile = rightFiles.value(path);
		entry.folder = leftDir || rightDir;
		entry.leftPath = leftDir ? leftFolders.value(path).absolute : leftFile.absolute;
		entry.rightPath = rightDir ? rightFolders.value(path).absolute : rightFile.absolute;
		if (!leftDir) {
			entry.leftSize = leftFile.size;
			entry.leftTime = leftFile.time;
		}
		if (!rightDir) {
			entry.rightSize = rightFile.size;
			entry.rightTime = rightFile.time;
		}
		if (entry.folder) {
			// 是否含差异在下面按子文件汇总；一侧是文件夹、另一侧是同名文件时直接算不同。
			if (entry.leftPath.isEmpty())
				entry.kind = FolderEntryKind::RightOnly;
			else if (entry.rightPath.isEmpty())
				entry.kind = FolderEntryKind::LeftOnly;
			else
				entry.kind = FolderEntryKind::Same;
			if (!entry.leftPath.isEmpty() && !entry.rightPath.isEmpty() && leftDir != rightDir) {
				entry.kind = FolderEntryKind::Different;
				entry.differences = 1;
			}
		} else if (!entry.leftPath.isEmpty() && !entry.rightPath.isEmpty()) {
			QString leftText;
			QString rightText;
			const LoadReport leftReport = leftDocument.load(entry.leftPath, &leftText);
			const LoadReport rightReport = rightDocument.load(entry.rightPath, &rightText);
			if (leftReport.ok && rightReport.ok) {
				if (leftText == rightText) {
					entry.kind = FolderEntryKind::Same;
				} else {
					analysis::DiffOptions options = diffOptions;
					// 两侧语言的注释写法不同时没有统一的规则，按不识别注释处理。
					const analysis::CommentStyle leftStyle = commentStyleForFile(
						entry.leftPath, firstLineOf(leftText), suffixes);
					const analysis::CommentStyle rightStyle = commentStyleForFile(
						entry.rightPath, firstLineOf(rightText), suffixes);
					options.commentStyle = leftStyle == rightStyle ? leftStyle
						: analysis::CommentStyle::None;
					const analysis::LineDiffResult result = analysis::diffLines(leftText, rightText, options);
					int hunks = 0;
					for (const analysis::DiffHunk &hunk : result.hunks)
						hunks += !hunk.ignored;
					entry.differences = hunks;
					entry.kind = result.leftOnly == 0 && result.rightOnly == 0
						? FolderEntryKind::Same : FolderEntryKind::Different;
				}
			} else {
				// 不是可解码的文本（二进制或其它编码）：按字节比较，没有「处数」。
				const bool same = entry.leftSize == entry.rightSize
					&& fileBytesEqual(entry.leftPath, entry.rightPath);
				entry.kind = same ? FolderEntryKind::Same : FolderEntryKind::Different;
				entry.differences = -1;
			}
		} else {
			entry.kind = entry.leftPath.isEmpty() ? FolderEntryKind::RightOnly
				: FolderEntryKind::LeftOnly;
		}
		m_entries.append(entry);
	}

	m_fileCount = 0;
	for (int &count : m_counts)
		count = 0;
	QHash<QString, int> differingInside;
	for (const Entry &entry : m_entries) {
		if (entry.folder)
			continue;
		++m_fileCount;
		++m_counts[int(entry.kind)];
		if (entry.kind == FolderEntryKind::Same)
			continue;
		for (int slash = entry.path.indexOf(QLatin1Char('/')); slash >= 0;
			slash = entry.path.indexOf(QLatin1Char('/'), slash + 1)) {
			++differingInside[entry.path.left(slash)];
		}
	}
	for (Entry &entry : m_entries) {
		if (!entry.folder || entry.differences > 0)
			continue;
		entry.differences = differingInside.value(entry.path);
		if (!entry.leftPath.isEmpty() && !entry.rightPath.isEmpty())
			entry.kind = entry.differences > 0 ? FolderEntryKind::Different : FolderEntryKind::Same;
	}

	m_message.clear();
	QApplication::restoreOverrideCursor();
	rebuildTree();
	updateSummary();
	applyVisibility();
	// 默认选中第一处差异，省得在很大的结果里找。状态存在第 1 列（kKindRole），
	// 第 0 列的 item 上没有这个角色。
	for (int row = 0; row < m_model->rowCount(); ++row) {
		const QModelIndex index = m_model->index(row, 0);
		if (index.siblingAtColumn(1).data(kKindRole).toInt() != int(FolderEntryKind::Same)) {
			m_tree->setCurrentIndex(index);
			m_tree->scrollTo(index);
			break;
		}
	}
}

QString FolderCompare::diffText(const Entry &entry) {
	if (entry.folder)
		return entry.differences > 0 ? QStringLiteral("%1 个文件").arg(entry.differences) : QString();
	if (entry.kind != FolderEntryKind::Different)
		return QString();
	return entry.differences >= 0 ? QStringLiteral("%1 处").arg(entry.differences)
		: QStringLiteral("二进制");
}

void FolderCompare::rebuildTree() {
	m_model->removeRows(0, m_model->rowCount());
	m_rowOf.clear();
	QHash<QString, QStandardItem *> parents;
	QFileIconProvider provider;
	const QColor muted = mutedTextColor(m_tree->palette());
	for (int i = 0; i < m_entries.size(); ++i) {
		const Entry &entry = m_entries.at(i);
		auto *name = new QStandardItem(entry.name);
		name->setEditable(false);
		name->setData(i, kIndexRole);
		name->setData(entry.folder, kFolderRole);
		name->setToolTip(entry.path);
		const QIcon icon = entry.folder
			? provider.icon(QFileIconProvider::Folder)
			: provider.icon(QFileInfo(!entry.rightPath.isEmpty() ? entry.rightPath : entry.leftPath));
		if (!icon.isNull())
			name->setIcon(icon);

		auto *status = new QStandardItem(statusText(entry.folder, entry.kind));
		status->setEditable(false);
		status->setData(static_cast<int>(entry.kind), kKindRole);

		auto makeSide = [&](bool left) {
			const bool present = left ? !entry.leftPath.isEmpty() : !entry.rightPath.isEmpty();
			const QString text = entry.folder ? QString()
				: present ? QStringLiteral("%1 · %2").arg(
					formatSize(left ? entry.leftSize : entry.rightSize),
					formatTime(left ? entry.leftTime : entry.rightTime))
				: QStringLiteral("—");
			auto *cell = new QStandardItem(text);
			cell->setEditable(false);
			if (!present)
				cell->setForeground(muted);
			return cell;
		};

		auto *diff = new QStandardItem(diffText(entry));
		diff->setEditable(false);

		const int slash = entry.path.lastIndexOf(QLatin1Char('/'));
		QStandardItem *parent = slash > 0 ? parents.value(entry.path.left(slash)) : nullptr;
		(parent ? parent : m_model->invisibleRootItem())->appendRow(
			{name, status, makeSide(true), makeSide(false), diff});
		m_rowOf.insert(entry.path, QPersistentModelIndex(name->index()));
		if (entry.folder)
			parents.insert(entry.path, name);
	}
	m_tree->expandAll();
}

void FolderCompare::applyVisibility() {
	// 某一类被关掉时，这一类的文件不显示；文件夹里没有任何可见文件时整个文件夹也不显示。
	std::function<bool(const QModelIndex &)> visit = [&](const QModelIndex &parent) -> bool {
		bool any = false;
		for (int row = 0; row < m_model->rowCount(parent); ++row) {
			const QModelIndex index = m_model->index(row, 0, parent);
			bool visible;
			const Entry *entry = entryAt(index);
			if (!entry)
				visible = true;
			else if (entry->folder)
				visible = visit(index);
			else
				visible = m_chips.value(int(entry->kind)) && m_chips.at(int(entry->kind))->isChecked();
			m_tree->setRowHidden(row, parent, !visible);
			any = any || visible;
		}
		return any;
	};
	visit(QModelIndex());
}

void FolderCompare::updateSummary() {
	if (!m_message.isEmpty()) {
		m_summaryLead->setText(QStringLiteral("%1 %2")
			.arg(statusIconHtml(m_messageTier), m_message.toHtmlEscaped()));
		for (StatusChip *chip : m_chips)
			chip->setVisible(false);
		return;
	}
	for (StatusChip *chip : m_chips)
		chip->setVisible(true);
	const int issues = m_counts[int(FolderEntryKind::Different)] + m_counts[int(FolderEntryKind::LeftOnly)]
		+ m_counts[int(FolderEntryKind::RightOnly)];
	const QString icon = m_fileCount == 0 ? QString()
		: issues > 0 ? statusIconHtml(SemanticTier::Warning) : statusIconHtml(SemanticTier::Success);
	m_summaryLead->setText(QStringLiteral("%1 共 <b>%2</b> 个文件：").arg(icon).arg(m_fileCount));
	static const char *const kLabels[4] = {"个相同", "个不同", "个仅左侧", "个仅右侧"};
	for (int kind = 0; kind < m_chips.size(); ++kind) {
		m_chips[kind]->setChipText(QStringLiteral("%1 %2").arg(m_counts[kind]).arg(
			QString::fromUtf8(kLabels[kind])));
	}
}

void FolderCompare::applyTheme() {
	const QPalette palette = m_tree->palette();
	const StatusColors colors = statusColors(m_settings.theme, palette.color(QPalette::Base));
	if (auto *delegate = static_cast<StatusDelegate *>(m_tree->itemDelegateForColumn(1)))
		delegate->setColors(colors);
	for (int kind = 0; kind < m_chips.size(); ++kind) {
		if (m_chips[kind])
			m_chips[kind]->setColors(colors.mark[kind], colors.text[kind]);
	}
	// 缺失一侧的「—」占位用弱化色（随主题变）。
	const QColor muted = mutedTextColor(palette);
	std::function<void(const QModelIndex &)> tint = [&](const QModelIndex &parent) {
		for (int row = 0; row < m_model->rowCount(parent); ++row) {
			for (int column = 2; column < 4; ++column) {
				QStandardItem *item = m_model->itemFromIndex(m_model->index(row, column, parent));
				if (item && item->text() == QStringLiteral("—"))
					item->setForeground(muted);
			}
			tint(m_model->index(row, 0, parent));
		}
	};
	tint(QModelIndex());
	updateSummary();
	m_tree->viewport()->update();
}

int FolderCompare::entryIndex(const QString &relativePath) const {
	for (int i = 0; i < m_entries.size(); ++i) {
		if (m_entries.at(i).path == relativePath)
			return i;
	}
	return -1;
}

const FolderCompare::Entry *FolderCompare::entryAt(const QModelIndex &index) const {
	const QModelIndex source = index.siblingAtColumn(0);
	if (!source.isValid())
		return nullptr;
	const int i = source.data(kIndexRole).toInt();
	return i >= 0 && i < m_entries.size() ? &m_entries.at(i) : nullptr;
}

int FolderCompare::countOf(FolderEntryKind kind) const {
	return m_counts[int(kind)];
}

QString FolderCompare::statusOf(const QString &relativePath) const {
	const int i = entryIndex(relativePath);
	return i < 0 ? QString() : statusText(m_entries.at(i).folder, m_entries.at(i).kind);
}

QString FolderCompare::diffColumnOf(const QString &relativePath) const {
	const int i = entryIndex(relativePath);
	return i < 0 ? QString() : diffText(m_entries.at(i));
}

bool FolderCompare::isRowHidden(const QString &relativePath) const {
	const QPersistentModelIndex index = m_rowOf.value(relativePath);
	return index.isValid() && m_tree->isRowHidden(index.row(), index.parent());
}

QString FolderCompare::summaryText() const {
	return m_summaryLead->text();
}

void FolderCompare::activate(const QString &relativePath) {
	const int i = entryIndex(relativePath);
	if (i < 0)
		return;
	const Entry &entry = m_entries.at(i);
	if (entry.folder)
		return;
	if (!entry.leftPath.isEmpty() && !entry.rightPath.isEmpty())
		emit compareFilesRequested(entry.leftPath, entry.rightPath, m_rules);
	else
		emit openFileRequested(!entry.leftPath.isEmpty() ? entry.leftPath : entry.rightPath);
}

void FolderCompare::showContextMenu(const QPoint &pos) {
	const QModelIndex index = m_tree->indexAt(pos);
	const Entry *entry = entryAt(index);
	QMenu menu(this);
	QAction *compare = menu.addAction(QStringLiteral("对比左右文件…"));
	QAction *openLeft = menu.addAction(QStringLiteral("打开左侧文件"));
	QAction *openRight = menu.addAction(QStringLiteral("打开右侧文件"));
	menu.addSeparator();
	QAction *copyPath = menu.addAction(QStringLiteral("复制相对路径"));
	QAction *locate = menu.addAction(QStringLiteral("在文件树中定位"));
	const bool file = entry && !entry->folder;
	const bool both = file && !entry->leftPath.isEmpty() && !entry->rightPath.isEmpty();
	compare->setEnabled(both);
	openLeft->setEnabled(file && !entry->leftPath.isEmpty());
	openRight->setEnabled(file && !entry->rightPath.isEmpty());
	copyPath->setEnabled(entry != nullptr);
	locate->setEnabled(file && (!entry->leftPath.isEmpty() || !entry->rightPath.isEmpty()));
	const QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
	if (!entry)
		return;
	if (chosen == compare) {
		emit compareFilesRequested(entry->leftPath, entry->rightPath, m_rules);
	} else if (chosen == openLeft) {
		emit openFileRequested(entry->leftPath);
	} else if (chosen == openRight) {
		emit openFileRequested(entry->rightPath);
	} else if (chosen == copyPath) {
		QApplication::clipboard()->setText(entry->path);
	} else if (chosen == locate) {
		emit locateRequested(!entry->rightPath.isEmpty() ? entry->rightPath : entry->leftPath);
	}
}

} // namespace svedit
