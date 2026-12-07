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
#include <QEvent>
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
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollBar>
#include <QSplitter>
#include <QStackedWidget>
#include <QSet>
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

/// Entry::differences 的特殊值：-1 是「二进制」，-2 是读不了或不敢跟进去的符号链接。
constexpr int kLinkDifferences = -2;
/// 条目数达到这个量才弹进度条（带取消）；小目录直接算完，不打扰。
constexpr int kProgressThreshold = 200;
/// 进度条期间每处理这么多条刷新一次并处理事件。
constexpr int kProgressStep = 16;
/// 数据列的固定下限（第 0 列「名称」是拉伸列）：Qt6 上按渲染图定稿的宽度。
constexpr int kColumnBase[5] = {0, 118, 262, 262, 124};
/// 单元格左右留白（实测 Qt5 下 124px 的列只放得下约 107px 文字）。
constexpr int kCellPadding = 18;
constexpr int kHeaderPadding = 18;
/// 状态列文字前面还有一个状态图标。
constexpr int kStatusIconWidth = 26;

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
	bool symlink = false;
};
using SideMap = QHash<QString, SideInfo>;

/// 递归列出 root 下的文件与文件夹。以 . 开头的条目（.git、.svn 等）不参与；
/// 指向目录的符号链接照样跟进去比较，但沿路记录规范路径，成环的目录不再进入
/// （记进 unwalkable，由调用方在「差异」列明说是符号链接）。只读，不改任何文件。
void scanSide(const QFileInfo &root, bool recursive,
	const std::function<bool(const QString &)> &matches,
	SideMap *files, SideMap *folders, QSet<QString> *unwalkable) {
	std::function<void(const QString &absolute, const QString &prefix, QSet<QString> chain)> walk =
		[&](const QString &absolute, const QString &prefix, QSet<QString> chain) {
			const QFileInfoList infos = QDir(absolute).entryInfoList(
				QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden | QDir::System, QDir::Name);
			for (const QFileInfo &info : infos) {
				const QString name = info.fileName();
				if (name.startsWith(QLatin1Char('.')))
					continue;
				const QString relative = prefix.isEmpty() ? name : prefix + QLatin1Char('/') + name;
				const bool link = info.isSymLink();
				if (info.isDir()) {
					folders->insert(relative, {info.absoluteFilePath(), -1, QDateTime(), link});
					if (!recursive)
						continue;
					const QString canonical = info.canonicalFilePath();
					if (canonical.isEmpty() || chain.contains(canonical)) {
						unwalkable->insert(relative);
						continue;
					}
					chain.insert(canonical);
					walk(info.absoluteFilePath(), relative, chain);
					chain.remove(canonical);
				} else if (matches(name)) {
					files->insert(relative, {info.absoluteFilePath(), info.size(), info.lastModified(), link});
				}
			}
		};
	QSet<QString> chain;
	const QString rootCanonical = root.canonicalFilePath();
	if (!rootCanonical.isEmpty())
		chain.insert(rootCanonical);
	walk(root.absoluteFilePath(), QString(), chain);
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
	// QDialog 默认不带最大化按钮：补上窗口管理器要的这个提示，标题栏与窗口内的
	// 「最大化 / 还原」按钮才都能生效。
	setWindowFlags(windowFlags() | Qt::WindowMaximizeButtonHint);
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
	// 视图：单栏 / 双栏。放在标题行右侧（紧邻最大化），选项行保持原有宽度：
	// 选项行在 Qt5 大字下已接近窗口最小宽度，视图再挤进去会让过滤框被压窄。
	header->addWidget(new QLabel(QStringLiteral("视图："), this));
	m_viewCombo = new QComboBox(this);
	m_viewCombo->setObjectName(QStringLiteral("folderCompareView"));
	m_viewCombo->addItems({QStringLiteral("单栏"), QStringLiteral("双栏")});
	m_viewCombo->setToolTip(QStringLiteral(
		"单栏：一棵结果树，状态与左右大小在同一行。\n"
		"双栏：左右各一棵树、中间一列差异，按相对路径逐行对齐、滚动同步。\n"
		"切换只改呈现，不重新比较。"));
	header->addWidget(m_viewCombo);
	header->addStretch();
	m_maximize = new QPushButton(QStringLiteral("最大化"), this);
	m_maximize->setObjectName(QStringLiteral("folderCompareMaximize"));
	header->addWidget(m_maximize);
	auto *close = new QPushButton(QStringLiteral("关闭"), this);
	close->setObjectName(QStringLiteral("folderCompareClose"));
	connect(close, &QPushButton::clicked, this, &QDialog::reject);
	connect(m_maximize, &QPushButton::clicked, this, &FolderCompare::toggleMaximized);
	updateMaximizeButton();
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
	// 自己输入的过滤文字不进下拉列表：否则每敲一个模式就往预设里追加一条。
	m_filter->setInsertPolicy(QComboBox::NoInsert);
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

	// 双栏页：左树 | 中缝 | 右树。左右各两列（名称 / 大小 · 时间），中缝一列（差异）。
	// 三棵树按同一顺序 append 同一批条目，所以行号天然一致，滚动只需互相跟随。
	m_stack = new QStackedWidget(this);
	m_stack->setObjectName(QStringLiteral("folderCompareStack"));
	m_leftModel = new QStandardItemModel(0, 2, this);
	m_leftModel->setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("大小 · 时间")});
	m_rightModel = new QStandardItemModel(0, 2, this);
	m_rightModel->setHorizontalHeaderLabels({QStringLiteral("名称"), QStringLiteral("大小 · 时间")});
	m_gutterModel = new QStandardItemModel(0, 1, this);
	m_gutterModel->setHorizontalHeaderLabels({QStringLiteral("差异")});
	m_leftTree = new QTreeView(this);
	m_leftTree->setObjectName(QStringLiteral("folderCompareLeftTree"));
	m_rightTree = new QTreeView(this);
	m_rightTree->setObjectName(QStringLiteral("folderCompareRightTree"));
	for (QTreeView *pane : {m_leftTree, m_rightTree}) {
		pane->setModel(pane == m_leftTree ? m_leftModel : m_rightModel);
		pane->setUniformRowHeights(true);
		pane->setRootIsDecorated(true);
		pane->setIndentation(18);
		pane->setEditTriggers(QAbstractItemView::NoEditTriggers);
		pane->setSelectionBehavior(QAbstractItemView::SelectRows);
		pane->setSelectionMode(QAbstractItemView::SingleSelection);
		pane->setAllColumnsShowFocus(true);
		pane->setIconSize(QSize(22, 22));
		pane->header()->setStretchLastSection(false);
		pane->header()->setSectionResizeMode(QHeaderView::Interactive);
		pane->header()->setSectionResizeMode(0, QHeaderView::Stretch);
		pane->header()->resizeSection(1, 168);
		pane->setContextMenuPolicy(Qt::CustomContextMenu);
		pane->setItemDelegateForColumn(0, new NameDelegate(pane));
		connect(pane, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
			const Entry *entry = paneEntryAt(index);
			if (entry)
				activate(entry->path);
		});
		connect(pane, &QTreeView::customContextMenuRequested, this, [this](const QPoint &pos) {
			// 菜单归属发起的那棵树：记下来，菜单项按该树的行取条目。
			m_menuSource = qobject_cast<QTreeView *>(sender());
			showPaneContextMenu(pos);
		});
	}
	m_gutterTree = new QTreeView(this);
	m_gutterTree->setObjectName(QStringLiteral("folderCompareGutter"));
	m_gutterTree->setModel(m_gutterModel);
	m_gutterTree->setUniformRowHeights(true);
	m_gutterTree->setRootIsDecorated(false);
	m_gutterTree->setIndentation(0);
	m_gutterTree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_gutterTree->setSelectionMode(QAbstractItemView::NoSelection);
	m_gutterTree->setFocusPolicy(Qt::NoFocus);
	m_gutterTree->setAllColumnsShowFocus(false);
	m_gutterTree->setFrameShape(QFrame::NoFrame);
	m_gutterTree->header()->setStretchLastSection(true);
	m_gutterTree->header()->setSectionResizeMode(QHeaderView::Stretch);
	m_gutterTree->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_gutterTree->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	m_gutterTree->setItemDelegate(new StatusDelegate(m_gutterTree));
	// 左树不显示滚动条：三棵树共用右树那一条，避免两列滚动条挤在窗口中间。
	m_leftTree->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);

	m_splitter = new QSplitter(Qt::Horizontal, this);
	m_splitter->setChildrenCollapsible(false);
	m_splitter->addWidget(m_leftTree);
	m_splitter->addWidget(m_gutterTree);
	m_splitter->addWidget(m_rightTree);
	m_splitter->setStretchFactor(0, 1);
	m_splitter->setStretchFactor(1, 0);
	m_splitter->setStretchFactor(2, 1);
	m_splitter->setSizes({468, 140, 468});
	for (QTreeView *pane : {m_leftTree, m_rightTree})
		connect(pane->verticalScrollBar(), &QScrollBar::valueChanged, this,
			[this](int value) { syncPaneScroll(); Q_UNUSED(value) });

	m_stack->addWidget(m_tree);
	m_stack->addWidget(m_splitter);
	layout->addWidget(m_stack, 1);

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
			runCompareIfChanged();
	});
	connect(run, &QPushButton::clicked, this, &FolderCompare::runCompare);
	connect(m_leftPath, &QLineEdit::returnPressed, this, &FolderCompare::runCompare);
	connect(m_rightPath, &QLineEdit::returnPressed, this, &FolderCompare::runCompare);
	// 过滤框：选预设或按回车才重新比较，逐字输入时不打断。
	// 输入没变的重算直接跳过——在过滤框里按回车会让 activated 发出两次。
	connect(m_filter, qOverload<int>(&QComboBox::activated), this, [this](int) {
		runCompareIfChanged();
	});
	connect(m_recursive, &QCheckBox::toggled, this, [this](bool) { runCompareIfChanged(); });
	connect(m_ignoreWhitespace, &QCheckBox::toggled, this, [this](bool checked) {
		if (m_updatingUi)
			return;
		m_rules.ignoreWhitespace = checked;
		runCompareIfChanged();
	});
	connect(m_commentMode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
		if (m_updatingUi)
			return;
		m_rules.commentMode = static_cast<analysis::CommentMode>(index);
		runCompareIfChanged();
	});
	connect(m_tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &index) {
		const Entry *entry = entryAt(index);
		if (entry)
			activate(entry->path);
	});
	connect(m_tree, &QTreeView::customContextMenuRequested, this, &FolderCompare::showContextMenu);
	connect(m_viewCombo, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int index) {
		if (m_updatingUi)
			return;
		// 切换视图只换呈现：不重新扫描、不重新比较，结果与滚动位置都保留。
		m_view = index == 1 ? FolderCompareView::Dual : FolderCompareView::Single;
		applyView();
	});

	applyTheme();
	updateSummary();
}

void FolderCompare::setSettings(const AppSettings &settings) {
	m_settings = settings;
	applyTheme();
}

void FolderCompare::setFolders(const QString &left, const QString &right, bool run) {
	// 两侧都无条件覆盖：留空的一侧要真的清掉，否则窗口里还留着上一对文件夹的路径与结果。
	if (!left.isEmpty())
		m_leftPath->setText(QDir::cleanPath(left));
	else
		m_leftPath->clear();
	if (!right.isEmpty())
		m_rightPath->setText(QDir::cleanPath(right));
	else
		m_rightPath->clear();
	if (run || m_leftPath->text().trimmed().isEmpty() || m_rightPath->text().trimmed().isEmpty())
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
	runCompareImpl(true);
}

void FolderCompare::runCompareImpl(bool force) {
	if (m_running)
		return; // 进度条期间处理过事件，选项开关可能又触发了一次重算
	const QString leftRoot = QDir::cleanPath(m_leftPath->text().trimmed());
	const QString rightRoot = QDir::cleanPath(m_rightPath->text().trimmed());
	const QString filterText = m_filter->currentText();
	const bool recursive = m_recursive->isChecked();
	const QString signature = leftRoot + QLatin1Char('\x1f') + rightRoot + QLatin1Char('\x1f')
		+ filterText + QLatin1Char('\x1f') + (recursive ? QLatin1Char('1') : QLatin1Char('0'))
		+ QLatin1Char('\x1f') + (m_rules.ignoreWhitespace ? QLatin1Char('1') : QLatin1Char('0'))
		+ QLatin1Char(static_cast<char>('0' + int(m_rules.commentMode)));
	if (!force && signature == m_lastSignature)
		return; // 输入与上一次完整比较完全相同：那份结果仍然有效
	auto fail = [this](const QString &message) {
		m_message = message;
		m_messageTier = SemanticTier::Warning;
		m_entries.clear();
		m_rowOf.clear();
		m_lastSignature.clear();
		m_fileCount = 0;
		for (int &count : m_counts)
			count = 0;
		rebuildTree();
		rebuildPanes();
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

	m_running = true;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	// QDir::match 用通配符匹配文件名，不区分大小写。
	const QStringList patterns = filterPatterns(filterText);
	const auto matches = [&patterns](const QString &name) {
		return patterns.isEmpty() || QDir::match(patterns, name);
	};
	SideMap leftFiles;
	SideMap leftFolders;
	SideMap rightFiles;
	SideMap rightFolders;
	QSet<QString> leftUnwalkable;
	QSet<QString> rightUnwalkable;
	scanSide(leftInfo, recursive, matches, &leftFiles, &leftFolders, &leftUnwalkable);
	scanSide(rightInfo, recursive, matches, &rightFiles, &rightFolders, &rightUnwalkable);

	// 两侧路径取并集；按路径排序后父文件夹一定排在子项前面。
	QSet<QString> paths;
	for (const QString &path : leftFiles.keys() + leftFolders.keys() + rightFiles.keys()
			+ rightFolders.keys()) {
		paths.insert(path);
	}
	QStringList ordered(paths.cbegin(), paths.cend());
	// 先按不区分大小写、再按区分大小写排：QSet 的遍历顺序每次进程都不同，
	// 只用前一个比较时「只差大小写」的两个路径谁先谁后不确定，结果树会漂。
	std::sort(ordered.begin(), ordered.end(), [](const QString &a, const QString &b) {
		const int insensitive = QString::compare(a, b, Qt::CaseInsensitive);
		if (insensitive != 0)
			return insensitive < 0;
		return QString::compare(a, b, Qt::CaseSensitive) < 0;
	});

	const QString roots = leftRoot + QLatin1Char('\n') + rightRoot;
	// 显式比较一律重算全部文件；自动重算才沿用「大小与时间都没变」的结论。
	if (force || roots != m_cacheRoots) {
		m_verdicts.clear();
		m_cacheRoots = roots;
	}
	const QMap<QString, QString> suffixes = m_settings.languageSuffixes.isEmpty()
		? lang::defaultSuffixMap() : m_settings.languageSuffixes;
	analysis::DiffOptions diffOptions;
	diffOptions.ignoreWhitespace = m_rules.ignoreWhitespace;
	diffOptions.commentMode = m_rules.commentMode;
	DocumentService leftDocument;
	DocumentService rightDocument;

	// 条目多时给进度条和取消：逐条读盘 + diff，目录一大就要等很久。
	const bool showProgress = ordered.size() >= kProgressThreshold;
	QProgressDialog progress(QStringLiteral("正在比较文件…"), QStringLiteral("取消"),
		0, ordered.size(), this);
	progress.setWindowTitle(QStringLiteral("文件夹对比"));
	progress.setWindowModality(Qt::WindowModal);
	progress.setMinimumDuration(400);
	progress.setAutoClose(false);
	progress.setAutoReset(false);

	m_entries.clear();
	m_entries.reserve(ordered.size());
	int done = 0;
	bool canceled = false;
	for (const QString &path : ordered) {
		if (showProgress && done % kProgressStep == 0) {
			progress.setValue(done);
			QApplication::processEvents();
			if (progress.wasCanceled()) {
				canceled = true;
				break;
			}
		}
		++done;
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
		entry.leftLink = leftDir ? leftFolders.value(path).symlink : leftFile.symlink;
		entry.rightLink = rightDir ? rightFolders.value(path).symlink : rightFile.symlink;
		if (!leftDir) {
			entry.leftSize = leftFile.size;
			entry.leftTime = leftFile.time;
		}
		if (!rightDir) {
			entry.rightSize = rightFile.size;
			entry.rightTime = rightFile.time;
		}
		const bool bothSides = !entry.leftPath.isEmpty() && !entry.rightPath.isEmpty();
		if (entry.folder) {
			// 是否含差异在下面按子文件汇总；一侧是文件夹、另一侧是同名文件时直接算不同。
			if (entry.leftPath.isEmpty())
				entry.kind = FolderEntryKind::RightOnly;
			else if (entry.rightPath.isEmpty())
				entry.kind = FolderEntryKind::LeftOnly;
			else
				entry.kind = FolderEntryKind::Same;
			if (bothSides && leftDir != rightDir) {
				entry.kind = FolderEntryKind::Different;
				entry.differences = 1;
			}
			// 至少一侧是指向目录的符号链接、且成环没敢跟进去：内容没法比，明说是符号链接。
			if (bothSides && (leftUnwalkable.contains(path) || rightUnwalkable.contains(path))) {
				entry.kind = FolderEntryKind::Different;
				entry.differences = kLinkDifferences;
			}
		} else if (bothSides) {
			// 大小与时间都没变的文件对直接沿用上一次的结论（改过滤、改递归时不必重算全量）。
			const QString key = entry.leftPath + QLatin1Char('\n') + entry.rightPath
				+ QLatin1Char('\n') + (m_rules.ignoreWhitespace ? QLatin1Char('1') : QLatin1Char('0'))
				+ QLatin1Char(static_cast<char>('0' + int(m_rules.commentMode)));
			const auto cached = m_verdicts.constFind(key);
			if (cached != m_verdicts.constEnd() && cached->leftSize == entry.leftSize
				&& cached->rightSize == entry.rightSize && cached->leftTime == entry.leftTime
				&& cached->rightTime == entry.rightTime) {
				entry.kind = cached->kind;
				entry.differences = cached->differences;
				m_entries.append(entry);
				continue;
			}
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
			} else if ((entry.leftLink || entry.rightLink)
				&& (!QFileInfo(entry.leftPath).exists() || !QFileInfo(entry.rightPath).exists())) {
				// 悬空的符号链接读不出内容：它不是二进制文件，明说是符号链接。
				entry.kind = FolderEntryKind::Different;
				entry.differences = kLinkDifferences;
			} else {
				// 不是可解码的文本（二进制或其它编码）：按字节比较，没有「处数」。
				const bool same = entry.leftSize == entry.rightSize
					&& fileBytesEqual(entry.leftPath, entry.rightPath);
				entry.kind = same ? FolderEntryKind::Same : FolderEntryKind::Different;
				entry.differences = -1;
			}
			m_verdicts.insert(key, {entry.leftSize, entry.rightSize, entry.leftTime,
				entry.rightTime, entry.kind, entry.differences});
		} else {
			entry.kind = entry.leftPath.isEmpty() ? FolderEntryKind::RightOnly
				: FolderEntryKind::LeftOnly;
		}
		m_entries.append(entry);
	}
	if (showProgress)
		progress.setValue(ordered.size());
	if (canceled) {
		m_running = false;
		QApplication::restoreOverrideCursor();
		fail(QStringLiteral("已取消比较，未生成结果"));
		return;
	}

	m_fileCount = 0;
	for (int &count : m_counts)
		count = 0;
	QHash<QString, int> differingInside;
	QSet<QString> linkInside;
	QSet<QString> leftOnlyInside;
	QSet<QString> rightOnlyInside;
	for (const Entry &entry : m_entries) {
		if (entry.folder) {
			// 文件夹自己就是一条结论、又不是可数的文件：没法比的链接目录、只在一侧存在的子目录
			// 都要让父目录跟着算「含差异」，否则父目录会被汇总成相同。它们不计入「N 个文件」。
			QSet<QString> *target = nullptr;
			if (entry.differences == kLinkDifferences)
				target = &linkInside;
			else if (entry.kind == FolderEntryKind::LeftOnly)
				target = &leftOnlyInside;
			else if (entry.kind == FolderEntryKind::RightOnly)
				target = &rightOnlyInside;
			if (!target)
				continue;
			for (int slash = entry.path.indexOf(QLatin1Char('/')); slash >= 0;
				slash = entry.path.indexOf(QLatin1Char('/'), slash + 1)) {
				target->insert(entry.path.left(slash));
			}
			continue;
		}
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
		// kLinkDifferences 是「没法比」的结论，不能被子文件汇总覆盖。
		if (!entry.folder || entry.differences > 0 || entry.differences == kLinkDifferences)
			continue;
		entry.differences = differingInside.value(entry.path);
		entry.linksInside = linkInside.contains(entry.path);
		entry.leftOnlyInside = leftOnlyInside.contains(entry.path);
		entry.rightOnlyInside = rightOnlyInside.contains(entry.path);
		const bool folderConclusion = entry.linksInside || entry.leftOnlyInside
			|| entry.rightOnlyInside;
		if (!entry.leftPath.isEmpty() && !entry.rightPath.isEmpty())
			entry.kind = (entry.differences > 0 || folderConclusion)
				? FolderEntryKind::Different : FolderEntryKind::Same;
	}

	m_message.clear();
	m_lastSignature = signature;
	m_running = false;
	QApplication::restoreOverrideCursor();
	rebuildTree();
	rebuildPanes();
	updateSummary();
	applyVisibility();
	applyView();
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
	if (entry.differences == kLinkDifferences)
		return QStringLiteral("符号链接");
	if (entry.folder) {
		if (entry.differences > 0)
			return QStringLiteral("%1 个文件").arg(entry.differences);
		// 里面没有可数的差异文件，只有「不是文件」的结论：说清楚是哪一类，不报「0 个文件」。
		// 具体是哪一侧由子目录那一行给（仅左侧 / 仅右侧），这里不重复，免得把列撑得太宽。
		if (entry.linksInside)
			return QStringLiteral("含符号链接");
		if (entry.leftOnlyInside || entry.rightOnlyInside)
			return QStringLiteral("含单侧目录");
		return QString();
	}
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
			auto *cell = new QStandardItem(sideCellText(entry, left));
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
	fitColumns();
}

/// 左侧 / 右侧两列的单元格文字：文件夹留空，缺一侧写「—」。
QString FolderCompare::sideCellText(const Entry &entry, bool left) {
	if (entry.folder)
		return QString();
	const bool present = left ? !entry.leftPath.isEmpty() : !entry.rightPath.isEmpty();
	if (!present)
		return QStringLiteral("—");
	const QString size = formatSize(left ? entry.leftSize : entry.rightSize);
	// 断链的符号链接取不到修改时间：只写大小，别留一个悬空的「·」。
	const QDateTime &time = left ? entry.leftTime : entry.rightTime;
	if (!time.isValid())
		return size;
	return QStringLiteral("%1 · %2").arg(size, formatTime(time));
}

/// 列宽按当前字体的实测文字宽度放宽：固定宽度是在 Qt6 上定的，Qt5（1× 缩放、容器里更大的字体）
/// 会把「大小 · 时间」和「含符号链接」这类中文标签截成省略号。只放宽、不收窄，手工拖宽的列也保留。
void FolderCompare::fitColumns() {
	if (!m_tree || m_entries.isEmpty())
		return;
	const QFontMetrics metrics = m_tree->fontMetrics();
	QHeaderView *header = m_tree->header();
	for (int column = 1; column <= 4; ++column) {
		int needed = metrics.horizontalAdvance(
			m_model->headerData(column, Qt::Horizontal).toString()) + kHeaderPadding;
		for (const Entry &entry : m_entries) {
			QString text;
			switch (column) {
			case 1: text = statusText(entry.folder, entry.kind); break;
			case 2: text = sideCellText(entry, true); break;
			case 3: text = sideCellText(entry, false); break;
			default: text = diffText(entry); break;
			}
			// 状态列前面还有一个状态图标。
			needed = qMax(needed, metrics.horizontalAdvance(text)
				+ kCellPadding + (column == 1 ? kStatusIconWidth : 0));
		}
		const int width = qMax(kColumnBase[column], needed);
		if (header->sectionSize(column) < width)
			header->resizeSection(column, width);
	}
}

/// 双栏的左树 / 右树：各两列（名称、大小 · 时间），单侧存在的那一侧写「—」占位。
/// 三棵树按同一顺序 append 同一批条目，行号一致，滚动位置才能直接对抄。
void FolderCompare::rebuildPanes() {
	m_leftModel->removeRows(0, m_leftModel->rowCount());
	m_rightModel->removeRows(0, m_rightModel->rowCount());
	m_gutterModel->removeRows(0, m_gutterModel->rowCount());
	m_leftRowOf.clear();
	m_rightRowOf.clear();
	m_gutterRowOf.clear();
	QHash<QString, QStandardItem *> leftParents;
	QHash<QString, QStandardItem *> rightParents;
	QFileIconProvider provider;
	const QColor muted = mutedTextColor(m_tree->palette());
	for (int i = 0; i < m_entries.size(); ++i) {
		const Entry &entry = m_entries.at(i);
		const QIcon icon = entry.folder
			? provider.icon(QFileIconProvider::Folder)
			: provider.icon(QFileInfo(!entry.rightPath.isEmpty() ? entry.rightPath : entry.leftPath));
		const auto makePane = [&](bool left, QStandardItemModel *model,
					  QHash<QString, QStandardItem *> &parents) {
			auto *name = new QStandardItem(entry.name);
			name->setEditable(false);
			name->setData(i, kIndexRole);
			name->setData(entry.folder, kFolderRole);
			name->setToolTip(entry.path);
			if (!icon.isNull())
				name->setIcon(icon);
			const bool present = left ? !entry.leftPath.isEmpty() : !entry.rightPath.isEmpty();
			// 文件夹在大小列留空（与单栏一致）；只有文件才有大小与时间。
			auto *size = new QStandardItem(entry.folder ? QString() : sideCellText(entry, left));
			size->setEditable(false);
			if (!entry.folder && !present)
				size->setForeground(muted);
			const int slash = entry.path.lastIndexOf(QLatin1Char('/'));
			QStandardItem *parent = slash > 0 ? parents.value(entry.path.left(slash)) : nullptr;
			(parent ? parent : model->invisibleRootItem())->appendRow({name, size});
			if (entry.folder)
				parents.insert(entry.path, name);
			return name;
		};
		QStandardItem *leftName = makePane(true, m_leftModel, leftParents);
		QStandardItem *rightName = makePane(false, m_rightModel, rightParents);
		// 中缝：状态图形 + 差异文字，行号必须与左右两侧一致，因此跟着同一个循环 append。
		auto *cell = new QStandardItem(diffText(entry));
		cell->setEditable(false);
		cell->setData(static_cast<int>(entry.kind), kKindRole);
		m_gutterModel->invisibleRootItem()->appendRow(cell);
		m_leftRowOf.insert(entry.path, QPersistentModelIndex(leftName->index()));
		m_rightRowOf.insert(entry.path, QPersistentModelIndex(rightName->index()));
		m_gutterRowOf.insert(entry.path, QPersistentModelIndex(cell->index()));
	}
	for (QTreeView *pane : {m_leftTree, m_rightTree, m_gutterTree})
		pane->expandAll();
	fitColumns();
	fitPaneColumns();
}

/// 双栏滚动同步：三棵树的垂直位置永远一致（行高都是 32，行号一致）。
/// 用 m_applyingScroll 挡住回环——setValue 会再发一次 valueChanged。
void FolderCompare::syncPaneScroll() {
	if (m_applyingScroll)
		return;
	QTreeView *source = nullptr;
	for (QTreeView *pane : {m_leftTree, m_rightTree}) {
		if (pane->verticalScrollBar()->underMouse() || pane->verticalScrollBar()->isSliderDown()) {
			source = pane;
			break;
		}
	}
	const int value = source ? source->verticalScrollBar()->value()
		: m_leftTree->verticalScrollBar()->value();
	m_applyingScroll = true;
	for (QTreeView *pane : {m_leftTree, m_rightTree, m_gutterTree}) {
		if (pane != source && pane->verticalScrollBar()->value() != value) {
			pane->verticalScrollBar()->setValue(value);
			pane->viewport()->update();
		}
	}
	m_applyingScroll = false;
}

/// 切换结果区页面。切换后把单栏 / 双栏的当前行带过去，并且两边的第一个可见行对齐。
void FolderCompare::applyView() {
	if (!m_stack)
		return;
	m_stack->setCurrentIndex(m_view == FolderCompareView::Dual ? 1 : 0);
	if (m_viewCombo && m_viewCombo->currentIndex() != int(m_view))
		m_viewCombo->setCurrentIndex(int(m_view));
	if (m_view == FolderCompareView::Dual) {
		syncPaneScroll();
		m_rightTree->verticalScrollBar()->setValue(m_leftTree->verticalScrollBar()->value());
	} else {
		m_tree->viewport()->update();
	}
}

void FolderCompare::setView(FolderCompareView view) {
	if (m_view == view)
		return;
	m_view = view;
	m_updatingUi = true;
	if (m_viewCombo)
		m_viewCombo->setCurrentIndex(int(view));
	m_updatingUi = false;
	applyView();
}

/// 双栏：从左 / 右两棵树的模型下标取条目。两棵树第 0 列都带 kIndexRole。
const FolderCompare::Entry *FolderCompare::paneEntryAt(const QModelIndex &index) const {
	const QModelIndex source = index.siblingAtColumn(0);
	if (!source.isValid())
		return nullptr;
	const int i = source.data(kIndexRole).toInt();
	return i >= 0 && i < m_entries.size() ? &m_entries.at(i) : nullptr;
}

/// 双栏右键菜单：与单栏同一批动作、同一套「不适用的不出现」规则，
/// 只是从发起的那棵树取行（两棵树的第 0 列同构）。
void FolderCompare::showPaneContextMenu(const QPoint &pos) {
	QTreeView *source = m_menuSource ? m_menuSource : m_leftTree;
	const Entry *entry = paneEntryAt(source->indexAt(pos));
	if (!entry)
		return;
	const QPoint global = source->viewport()->mapToGlobal(pos);
	const QString path = entry->path;
	const QString leftPath = entry->leftPath;
	const QString rightPath = entry->rightPath;
	const bool file = !entry->folder;
	QMenu menu(this);
	QAction *compare = nullptr;
	QAction *openLeft = nullptr;
	QAction *openRight = nullptr;
	if (file && !entry->leftPath.isEmpty() && !entry->rightPath.isEmpty())
		compare = menu.addAction(QStringLiteral("对比左右文件…"));
	if (file && !leftPath.isEmpty())
		openLeft = menu.addAction(QStringLiteral("打开左侧文件"));
	if (file && !rightPath.isEmpty())
		openRight = menu.addAction(QStringLiteral("打开右侧文件"));
	if (compare || openLeft || openRight)
		menu.addSeparator();
	QAction *copyPath = menu.addAction(QStringLiteral("复制相对路径"));
	QAction *locate = nullptr;
	if (!leftPath.isEmpty() || !rightPath.isEmpty())
		locate = menu.addAction(QStringLiteral("在文件树中定位"));
	const QAction *chosen = menu.exec(global);
	if (!chosen)
		return;
	if (chosen == compare)
		emit compareFilesRequested(leftPath, rightPath, m_rules);
	else if (chosen == openLeft)
		emit openFileRequested(leftPath);
	else if (chosen == openRight)
		emit openFileRequested(rightPath);
	else if (chosen == copyPath)
		QApplication::clipboard()->setText(path);
	else if (chosen == locate)
		emit locateRequested(!rightPath.isEmpty() ? rightPath : leftPath);
}

/// 双栏的列宽：与单栏同一个口径（实测文字 + 留白，只放宽）。
/// Qt5 在 Xft.dpi 高的 X 上字更宽，「大小 · 时间」和「2 个文件」会被截成省略号。
void FolderCompare::fitPaneColumns() {
	if (!m_leftTree || !m_rightTree || m_entries.isEmpty())
		return;
	const QFontMetrics metrics = m_leftTree->fontMetrics();
	// 左右两棵树的「大小 · 时间」列：表头是「大小 · 时间」，内容是同一批字符串。
	int sizeWidth = metrics.horizontalAdvance(QStringLiteral("大小 · 时间")) + kHeaderPadding;
	for (const Entry &entry : m_entries) {
		if (entry.folder)
			continue;
		sizeWidth = qMax(sizeWidth, metrics.horizontalAdvance(sideCellText(entry, true))
			+ kCellPadding);
		sizeWidth = qMax(sizeWidth, metrics.horizontalAdvance(sideCellText(entry, false))
			+ kCellPadding);
	}
	const int sizeBase = 168;
	const int width = qMax(sizeBase, sizeWidth);
	for (QTreeView *pane : {m_leftTree, m_rightTree}) {
		if (pane->header()->sectionSize(1) < width)
			pane->header()->resizeSection(1, width);
	}
	// 中缝：「差异」列头 + 状态图标 + 最长差异文字（「2 个文件」「含符号链接」…）。
	int gutterWidth = metrics.horizontalAdvance(QStringLiteral("差异")) + kHeaderPadding;
	for (const Entry &entry : m_entries) {
		gutterWidth = qMax(gutterWidth, metrics.horizontalAdvance(diffText(entry))
			+ kCellPadding + kStatusIconWidth);
	}
	if (m_splitter) {
		const QList<int> sizes = m_splitter->sizes();
		if (sizes.size() == 3 && sizes.at(1) < gutterWidth) {
			// 只放宽中缝：把多出来的宽度从两棵树的等分里各扣一半，窗口总宽不变。
			const int extra = gutterWidth - sizes.at(1);
			const int half = extra / 2;
			m_splitter->setSizes({sizes.at(0) - half, gutterWidth, sizes.at(2) - (extra - half)});
		}
	}
}

void FolderCompare::applyVisibility() {
	// 某一类被关掉时，这一类的文件不显示；文件夹里没有任何可见文件时整个文件夹也不显示——
	// 只在一侧存在的文件夹例外：它自己那一类的开关片开着就显示，否则用户看不到这边多了个目录。
	std::function<bool(const QModelIndex &)> visit = [&](const QModelIndex &parent) -> bool {
		bool any = false;
		for (int row = 0; row < m_model->rowCount(parent); ++row) {
			const QModelIndex index = m_model->index(row, 0, parent);
			bool visible;
			const Entry *entry = entryAt(index);
			if (!entry)
				visible = true;
			else if (entry->folder) {
				visible = visit(index);
				if (!visible && (entry->kind == FolderEntryKind::LeftOnly
						|| entry->kind == FolderEntryKind::RightOnly)) {
					const StatusChip *chip = m_chips.value(int(entry->kind));
					visible = chip && chip->isChecked();
				}
				// 没法比的链接目录：它自己那一行就是结论（差异列写「符号链接」），
				// 里面没有可见文件也要显示，否则用户永远看不到这个环。
				if (!visible && entry->differences == kLinkDifferences) {
					const StatusChip *chip = m_chips.value(int(entry->kind));
					visible = chip && chip->isChecked();
				}
			} else
				visible = m_chips.value(int(entry->kind)) && m_chips.at(int(entry->kind))->isChecked();
			m_tree->setRowHidden(row, parent, !visible);
			// 双栏三棵树行号一致：同一个相对路径在左 / 右 / 中缝里同步隐藏。
			if (entry) {
				// 左右是分层树、中缝是平铺列：各自拿自己的持久下标隐藏，行号不能互相假设。
				for (QTreeView *pane : {m_leftTree, m_rightTree, m_gutterTree}) {
					const QHash<QString, QPersistentModelIndex> &rows =
						pane == m_leftTree ? m_leftRowOf
						: pane == m_rightTree ? m_rightRowOf : m_gutterRowOf;
					const QPersistentModelIndex index = rows.value(entry->path);
					if (index.isValid())
						pane->setRowHidden(index.row(), index.parent(), !visible);
				}
			}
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

void FolderCompare::toggleMaximized() {
	// 被嵌进别的容器时不是顶层窗口，没有「最大化」可言。
	if (!isWindow())
		return;
	if (isMaximized())
		showNormal();
	else
		showMaximized();
	updateMaximizeButton();
}

void FolderCompare::updateMaximizeButton() {
	if (!m_maximize)
		return;
	const bool maximized = isMaximized();
	m_maximize->setText(maximized ? QStringLiteral("还原") : QStringLiteral("最大化"));
	m_maximize->setToolTip(maximized
		? QStringLiteral("恢复窗口原来的大小")
		: QStringLiteral("窗口占满屏幕；再点一次还原"));
}

void FolderCompare::changeEvent(QEvent *event) {
	QDialog::changeEvent(event);
	if (event->type() == QEvent::WindowStateChange)
		updateMaximizeButton();
}

void FolderCompare::applyTheme() {
	const QPalette palette = m_tree->palette();
	const StatusColors colors = statusColors(m_settings.theme, palette.color(QPalette::Base));
	if (auto *delegate = static_cast<StatusDelegate *>(m_tree->itemDelegateForColumn(1)))
		delegate->setColors(colors);
	// 双栏：中缝也用同一套状态色（它是整列的 StatusDelegate）。
	if (m_gutterTree) {
		if (auto *delegate = static_cast<StatusDelegate *>(m_gutterTree->itemDelegate()))
			delegate->setColors(colors);
	}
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
	fitColumns();
	fitPaneColumns();
	m_tree->viewport()->update();
	if (m_leftTree && m_rightTree) {
		for (QStandardItemModel *model : {m_leftModel, m_rightModel}) {
			const std::function<void(const QModelIndex &)> tintPane = [&](const QModelIndex &parent) {
				for (int row = 0; row < model->rowCount(parent); ++row) {
					QStandardItem *item = model->itemFromIndex(model->index(row, 1, parent));
					if (item && item->text() == QStringLiteral("—"))
						item->setForeground(muted);
					tintPane(model->index(row, 0, parent));
				}
			};
			tintPane(QModelIndex());
		}
		m_leftTree->viewport()->update();
		m_rightTree->viewport()->update();
		m_gutterTree->viewport()->update();
	}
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

QString FolderCompare::sideColumnOf(const QString &relativePath, bool left) const {
	const int i = entryIndex(relativePath);
	return i < 0 ? QString() : sideCellText(m_entries.at(i), left);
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
	const Entry *entry = entryAt(m_tree->indexAt(pos));
	if (!entry)
		return; // 空白处不弹菜单
	// 菜单弹出期间可能重新比较（结果行会重建），先把需要的字段取出来。
	const QString path = entry->path;
	const bool folder = entry->folder;
	const QString leftPath = entry->leftPath;
	const QString rightPath = entry->rightPath;
	const bool file = !folder;
	QMenu menu(this);
	// 不适用的动作直接不放进菜单，而不是留一条灰的。
	QAction *compare = nullptr;
	QAction *openLeft = nullptr;
	QAction *openRight = nullptr;
	if (file && !leftPath.isEmpty() && !rightPath.isEmpty())
		compare = menu.addAction(QStringLiteral("对比左右文件…"));
	if (file && !leftPath.isEmpty())
		openLeft = menu.addAction(QStringLiteral("打开左侧文件"));
	if (file && !rightPath.isEmpty())
		openRight = menu.addAction(QStringLiteral("打开右侧文件"));
	if (compare || openLeft || openRight)
		menu.addSeparator();
	QAction *copyPath = menu.addAction(QStringLiteral("复制相对路径"));
	QAction *locate = nullptr;
	if (!leftPath.isEmpty() || !rightPath.isEmpty())
		locate = menu.addAction(QStringLiteral("在文件树中定位"));
	const QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
	if (!chosen)
		return;
	if (chosen == compare) {
		emit compareFilesRequested(leftPath, rightPath, m_rules);
	} else if (chosen == openLeft) {
		emit openFileRequested(leftPath);
	} else if (chosen == openRight) {
		emit openFileRequested(rightPath);
	} else if (chosen == copyPath) {
		QApplication::clipboard()->setText(path);
	} else if (chosen == locate) {
		emit locateRequested(!rightPath.isEmpty() ? rightPath : leftPath);
	}
}

} // namespace svedit
