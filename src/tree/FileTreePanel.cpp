#include "tree/FileTreePanel.h"
#include "tree/BookmarkStrip.h"

#include "app/FileManagerLauncher.h"
#include "app/FilterHighlightDelegate.h"
#include "app/PanelMenuButton.h"
#include "app/Theme.h"

#include "editor/Language.h"
#include "hdl/HdlTemplates.h"
#include "input/TextInputController.h"
#include "input/TextInputEdit.h"
#include "perforce/Perforce.h"

#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QFileDialog>
#include <QFormLayout>
#include <QDialogButtonBox>
#include <QDockWidget>
#include <QDir>
#include <QFile>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QHelpEvent>
#include <QListView>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QMouseEvent>
#include <QPainter>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QKeyEvent>
#include <QKeySequence>
#include <QStandardPaths>
#include <QSortFilterProxyModel>
#include <QStackedWidget>
#include <QStandardItem>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QToolTip>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace svedit {

class FileBadgeDelegate : public QStyledItemDelegate {
public:
	explicit FileBadgeDelegate(QObject *parent = nullptr)
		: QStyledItemDelegate(parent) {
	}

	void setSuffixes(const QMap<QString, QString> &suffixes) {
		m_suffixes = suffixes.isEmpty() ? lang::defaultSuffixMap() : suffixes;
	}

	void setP4Settings(const QVector<P4Client> &clients, bool showBadges) {
		m_p4Clients = clients;
		m_showP4 = showBadges;
	}

	void setP4StatusMap(const QHash<QString, p4::FileStatus> &statuses) {
		m_p4Statuses = statuses;
	}

	/// 筛选框的当前关键字；非空时名称列命中的子串加粗换强调色。
	void setQuickFilterNeedle(const QString &needle) {
		m_needle = needle;
	}

	void paint(QPainter *painter, const QStyleOptionViewItem &option,
		const QModelIndex &index) const override {
		// 大小/时间列复用同一个 delegate：不走筛选高亮，按默认绘制。
		if (index.column() != 0) {
			QStyledItemDelegate::paint(painter, option, index);
			return;
		}
		// 名称列：底色/图标/焦点先按空文本走一遍默认绘制，文字交给筛选高亮分段画。
		QStyleOptionViewItem opt(option);
		initStyleOption(&opt, index);
		const QString text = opt.text;
		opt.text.clear();
		QStyle *style = opt.widget ? opt.widget->style() : QApplication::style();
		style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, opt.widget);
		if (!text.isEmpty())
			paintFilterHighlightedText(painter, opt, text, m_needle);
		QModelIndex source = index;
		if (const auto *proxy = qobject_cast<const QSortFilterProxyModel *>(index.model()))
			source = proxy->mapToSource(index);
		QString path;
		QString openedAction;
		const QModelIndex nameIndex = source.sibling(source.row(), 0);
		if (const auto *model = qobject_cast<const QFileSystemModel *>(source.model())) {
			if (model->isDir(source))
				return;
			path = model->filePath(source);
		} else {
			// P4 分组使用 QStandardItemModel，路径/动作在名称列的自定义角色里。
			path = nameIndex.data(Qt::UserRole + 1).toString();
			openedAction = nameIndex.data(Qt::UserRole + 5).toString();
			if (path.isEmpty())
				return;
		}
		const QString name = QFileInfo(path).fileName();
		const int dot = name.lastIndexOf(QLatin1Char('.'));
		const QString suffix = (dot >= 0 && dot < name.size() - 1) ? name.mid(dot).toLower() : QString();
		const QString languageKey = lang::detectLanguageKey(path, m_suffixes);
		QString badge = suffix.mid(1).toUpper();
		// 过长的后缀（如 .svedit-project）塞不进图标角标，也不便于辨认，直接省略。
		if (badge.size() > 4)
			badge.clear();

		QRect iconRect = style->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, opt.widget);
		if (!iconRect.isValid() || iconRect.width() < 6)
			iconRect = QRect(opt.rect.left() + 2, opt.rect.top() + 2, 16, 16);

		QFont font = opt.font;
		font.setPointSizeF(std::max(6.0, font.pointSizeF() - 3.0));
		font.setBold(true);
		const QFontMetrics fm(font);

		// 图标网格已有文件名和系统图标，后缀角标在下方文字旁容易看成额外字符。
		if (!badge.isEmpty() && opt.decorationPosition != QStyleOptionViewItem::Top) {
			const int badgeWidth = fm.horizontalAdvance(badge) + 4;
			const int badgeHeight = std::max(9, fm.height() - 2);
			QRect badgeRect(iconRect.right() - badgeWidth + 4,
				iconRect.bottom() - badgeHeight + 4, badgeWidth, badgeHeight);
			// 角标必须完全落在本行内：Qt 选中某行时通常只重绘该行，
			// 跨到相邻行的角标会被下一次局部重绘擦掉（P4 圆点曾因此间歇消失）。
			badgeRect.moveLeft(std::clamp(badgeRect.left(), opt.rect.left() + 1,
				std::max(opt.rect.left() + 1, opt.rect.right() - badgeWidth - 1)));
			badgeRect.moveTop(std::clamp(badgeRect.top(), opt.rect.top() + 1,
				std::max(opt.rect.top() + 1, opt.rect.bottom() - badgeHeight - 1)));
			QColor color(0x6b, 0x72, 0x80);
			if (lang::isHdl(languageKey))
				color = QColor(0x2b, 0x6c, 0xb0);
			else if (languageKey == QLatin1String("python"))
				color = QColor(0x35, 0x72, 0xa5);
			else if (languageKey == QLatin1String("tcl"))
				color = QColor(0x8a, 0x4f, 0x9e);
			else if (languageKey == QLatin1String("shell"))
				color = QColor(0x2f, 0x7d, 0x32);

			painter->save();
			painter->setRenderHint(QPainter::Antialiasing, true);
			painter->setPen(Qt::NoPen);
			painter->setBrush(color);
			painter->drawRoundedRect(badgeRect, 2.5, 2.5);
			painter->setPen(Qt::white);
			painter->setFont(font);
			painter->drawText(badgeRect, Qt::AlignCenter, badge);
			painter->restore();
		}

		p4::FileStatus status = m_p4Statuses.value(
			QFileInfo(path).absoluteFilePath(), p4::FileStatus::NotManaged);
		if (status == p4::FileStatus::NotManaged && !openedAction.isEmpty()) {
			const QString action = openedAction.toLower();
			if (action == QLatin1String("add") || action == QLatin1String("move/add"))
				status = p4::FileStatus::Added;
			else if (action == QLatin1String("edit") || action == QLatin1String("delete")
				|| action == QLatin1String("move/delete"))
				status = p4::FileStatus::Edited;
		}
		const bool p4GroupMode = !openedAction.isEmpty();
		if ((m_showP4 && p4::matchClient(m_p4Clients, path)) || p4GroupMode) {
			if (status == p4::FileStatus::NotManaged)
				return;
			QString glyph;
			switch (status) {
			case p4::FileStatus::Added:
				glyph = QStringLiteral("+");
				break;
			case p4::FileStatus::Edited:
				glyph = QStringLiteral("E");
				break;
			case p4::FileStatus::Clean:
				glyph = QStringLiteral("✓");
				break;
			case p4::FileStatus::Differs:
				glyph = QStringLiteral("≠");
				break;
			case p4::FileStatus::Conflict:
				glyph = QStringLiteral("!");
				break;
			case p4::FileStatus::NotManaged:
				return;
			}
			const QColor color = FileTreePanel::p4BadgeColor(status);
			if (!color.isValid())
				return;
			const int d = 12;
			// P4 圆点放在文件图标左侧、行内垂直居中；不能跨出 opt.rect。
			QRectF p4Rect(iconRect.left() - d - 1.0,
				iconRect.center().y() - d / 2.0, d, d);
			const qreal minX = opt.rect.left() + 1.0;
			const qreal maxX = std::max(minX, opt.rect.right() - d - 1.0);
			const qreal minY = opt.rect.top() + 1.0;
			const qreal maxY = std::max(minY, opt.rect.bottom() - d - 1.0);
			p4Rect.moveLeft(std::clamp(p4Rect.left(), minX, maxX));
			p4Rect.moveTop(std::clamp(p4Rect.top(), minY, maxY));
			painter->save();
			painter->setRenderHint(QPainter::Antialiasing, true);
			painter->setPen(QPen(QColor(255, 255, 255, 210), 1));
			painter->setBrush(color);
			painter->drawEllipse(p4Rect);
			QFont symbolFont = opt.font;
			symbolFont.setBold(true);
			symbolFont.setPixelSize(9);
			painter->setFont(symbolFont);
			painter->setPen(Qt::white);
			painter->drawText(p4Rect, Qt::AlignCenter, glyph);
			painter->restore();
		}
	}

private:
	QMap<QString, QString> m_suffixes = lang::defaultSuffixMap();
	QVector<P4Client> m_p4Clients;
	QHash<QString, p4::FileStatus> m_p4Statuses;
	QString m_needle;
	bool m_showP4 = false;
};

namespace {

/// 文件树排序：目录永远优先，再按名称（忽略大小写，稳定回退到大小写比较）。
class FileTreeProxyModel : public QSortFilterProxyModel {
public:
	using QSortFilterProxyModel::QSortFilterProxyModel;
	void setQuickFilter(const QString &text) {
		if (m_quickFilter == text)
			return;
		m_quickFilter = text;
		invalidateFilter();
	}

	QVariant headerData(int section, Qt::Orientation orientation, int role) const override {
		if (orientation == Qt::Horizontal && role == Qt::DisplayRole) {
			switch (section) {
			case 0:
				return QStringLiteral("名称");
			case 1:
				return QStringLiteral("大小");
			case 2:
				return QStringLiteral("类型");
			case 3:
				return QStringLiteral("修改时间");
			default:
				break;
			}
		}
		if (orientation == Qt::Horizontal && section == 1 && role == Qt::TextAlignmentRole)
			return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
		return QSortFilterProxyModel::headerData(section, orientation, role);
	}

	QVariant data(const QModelIndex &index, int role) const override {
		const auto *fs = qobject_cast<const QFileSystemModel *>(sourceModel());
		if (!fs)
			return QSortFilterProxyModel::data(index, role);
		const QModelIndex source = mapToSource(index);
		if (index.column() == 1) {
			if (fs->isDir(source.sibling(source.row(), 0)))
				return role == Qt::DisplayRole ? QVariant() : QSortFilterProxyModel::data(index, role);
			if (role == Qt::DisplayRole)
				return FileTreePanel::formatFileSize(fs->size(source));
			if (role == Qt::TextAlignmentRole)
				return static_cast<int>(Qt::AlignRight | Qt::AlignVCenter);
			if (role == Qt::ToolTipRole)
				return QStringLiteral("%1 字节").arg(fs->size(source));
		} else if (index.column() == 3) {
			// 默认本地化日期在窄 dock 里会被省略成只剩日期；这里用紧凑格式，
			// 悬停仍给出秒级完整时间。
			const QDateTime modified = fs->lastModified(source);
			if (!modified.isValid())
				return QSortFilterProxyModel::data(index, role);
			if (role == Qt::DisplayRole) {
				const QString format = modified.date().year() == QDate::currentDate().year()
					? QStringLiteral("MM-dd HH:mm") : QStringLiteral("yyyy-MM-dd");
				return modified.toString(format);
			}
			if (role == Qt::ToolTipRole)
				return modified.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
		}
		return QSortFilterProxyModel::data(index, role);
	}

protected:
	bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override {
		if (m_quickFilter.isEmpty())
			return true;
		const auto *fs = qobject_cast<const QFileSystemModel *>(sourceModel());
		if (!fs)
			return true;
		const QModelIndex index = fs->index(sourceRow, 0, sourceParent);
		// 目录始终保留，便于展开后继续筛选文件；默认只筛文件名（含后缀），
		// 关键字里写了路径分隔符（`code/top`）才按整条路径命中。不递归读盘。
		if (fs->isDir(index))
			return true;
		return filterMatchesFileRow(fs->fileName(index), fs->filePath(index), m_quickFilter);
	}

	bool lessThan(const QModelIndex &left, const QModelIndex &right) const override {
		const auto *fs = qobject_cast<const QFileSystemModel *>(sourceModel());
		if (!fs)
			return QSortFilterProxyModel::lessThan(left, right);
		// QSortFilterProxyModel::lessThan 收到的是 source model 的索引，不能再 mapToSource。
		const bool aDir = fs->isDir(left);
		const bool bDir = fs->isDir(right);
		if (aDir != bDir)
			return aDir;
		const QString aName = fs->fileName(left);
		const QString bName = fs->fileName(right);
		int byName = QString::compare(aName, bName, Qt::CaseInsensitive);
		if (byName == 0)
			byName = QString::compare(aName, bName, Qt::CaseSensitive);
		return byName < 0;
	}

private:
	QString m_quickFilter;
};

/// 单击整行切换目录展开，双击交给 activated 打开。
/// 分支箭头区域必须跳过：QTreeView 已经处理了那里的单击，否则会来回切换抵消。
class FileTreeView : public QTreeView {
public:
	explicit FileTreeView(QWidget *parent = nullptr)
		: QTreeView(parent) {}

	std::function<void(const QModelIndex &, bool)> rowClicked;

protected:
	void mousePressEvent(QMouseEvent *event) override {
		m_pressIndex = indexAt(event->pos());
		m_pressPos = event->pos();
		m_pressButton = event->button();
		QTreeView::mousePressEvent(event);
	}

	void mouseDoubleClickEvent(QMouseEvent *event) override {
		m_skipNextRelease = true;
		QTreeView::mouseDoubleClickEvent(event);
	}

	void mouseReleaseEvent(QMouseEvent *event) override {
		const QModelIndex index = indexAt(event->pos());
		bool onBranch = false;
		if (index.isValid() && event->button() == Qt::LeftButton)
			onBranch = event->pos().x() < visualRect(index).left();
		const bool samePress = event->button() == Qt::LeftButton
			&& m_pressButton == Qt::LeftButton && index == m_pressIndex
			&& (event->pos() - m_pressPos).manhattanLength() < QApplication::startDragDistance();
		QTreeView::mouseReleaseEvent(event);
		if (m_skipNextRelease) {
			m_skipNextRelease = false;
			return;
		}
		if (samePress && index.isValid() && rowClicked)
			rowClicked(index, onBranch);
	}

private:
	QPersistentModelIndex m_pressIndex;
	QPoint m_pressPos;
	Qt::MouseButton m_pressButton = Qt::NoButton;
	bool m_skipNextRelease = false;
};

/// 名称输入用应用自有输入框：系统输入法在 ssh -X / 无守护进程环境下会吞键（R15）。
class NameDialog : public QDialog {
public:
	NameDialog(TextInputController *input, bool builtin, const QString &title,
		const QString &label, const QString &initial, QWidget *parent,
		const QVector<hdl::HdlTemplate> &templates = {})
		: QDialog(parent) {
		setWindowTitle(title);
		setModal(true);
		auto *layout = new QVBoxLayout(this);
		layout->addWidget(new QLabel(label, this));

		m_edit = new TextInputEdit(this);
		m_edit->setInputController(input);
		m_edit->setBuiltinInputEnabled(builtin);
		m_edit->setText(initial);
		m_edit->selectAll();
		layout->addWidget(m_edit);
		if (!templates.isEmpty()) {
			layout->addWidget(new QLabel(QStringLiteral("新建模板："), this));
			m_template = new QComboBox(this);
			m_template->setObjectName(QStringLiteral("fileTreeNewTemplate"));
			m_template->addItem(QStringLiteral("空白文件"), -1);
			for (int i = 0; i < templates.size(); ++i)
				m_template->addItem(QStringLiteral("%1 · %2")
					.arg(templates.at(i).group, templates.at(i).title), i);
			layout->addWidget(m_template);
		}

		auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
		layout->addWidget(buttons);
		connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
		connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
		resize(360, sizeHint().height());
	}

	QString value() const { return m_edit->text().trimmed(); }
	int templateIndex() const { return m_template ? m_template->currentData().toInt() : -1; }

protected:
	void showEvent(QShowEvent *event) override {
		QDialog::showEvent(event);
		m_edit->setFocus();
	}

private:
	TextInputEdit *m_edit = nullptr;
	QComboBox *m_template = nullptr;
};

bool copyDirectoryContents(const QString &source, const QString &target, QString *error) {
	if (!QDir().mkpath(target)) {
		if (error)
			*error = QStringLiteral("无法创建目录：%1").arg(target);
		return false;
	}
	const QFileInfoList entries = QDir(source).entryInfoList(
		QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDir::Name);
	for (const QFileInfo &entry : entries) {
		if (entry.isSymLink()) {
			if (error)
				*error = QStringLiteral("暂不复制符号链接：%1").arg(entry.fileName());
			return false;
		}
		const QString destination = QDir(target).filePath(entry.fileName());
		if (entry.isDir()) {
			if (!copyDirectoryContents(entry.absoluteFilePath(), destination, error))
				return false;
		} else if (!QFile::copy(entry.absoluteFilePath(), destination)) {
			if (error)
				*error = QStringLiteral("无法复制文件：%1").arg(entry.fileName());
			return false;
		}
	}
	return true;
}

bool clipboardHasLocalFiles() {
	const QMimeData *mime = QApplication::clipboard()->mimeData();
	if (!mime)
		return false;
	for (const QUrl &url : mime->urls()) {
		if (url.isLocalFile() && QFileInfo::exists(url.toLocalFile()))
			return true;
	}
	return false;
}

/// 窗口重新激活时的静默重读节流：距上次重读不足这个时间就不再重读，
/// 避免连续 alt-tab 或菜单开合反复重建模型。
constexpr int kAutoReloadIntervalMs = 2000;

} // namespace

FileTreePanel::FileTreePanel(QWidget *parent)
	: QWidget(parent) {
	m_filterProxy = new FileTreeProxyModel(this);
	installModel(currentRootPath());

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(4);

	auto *header = new QHBoxLayout();
	header->setSpacing(3);
	// 头行只放动作按钮，路径不再占一整段：根路径标签保留在控件树里（文本仍由
	// updateRootLabel() 维护，面板 tooltip 与「⋯」菜单顶部都取它），但不进头行布局。
	m_rootLabel = new QLabel(this);
	m_rootLabel->setObjectName(QStringLiteral("fileTreeRootLabel"));
	m_rootLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_rootLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	m_rootLabel->hide();

	m_viewModeButton = new CompactToolButton(this);
	m_viewModeButton->setObjectName(QStringLiteral("fileTreeIconModeButton"));
	m_viewModeButton->setText(QStringLiteral("图标"));
	m_viewModeButton->setToolTip(QStringLiteral("切换图标网格 / 列表视图"));
	stylePanelHeaderButton(m_viewModeButton);
	connect(m_viewModeButton, &QToolButton::clicked, this,
		[this] { setIconMode(!m_iconMode); });
	// 视图切换改走右键菜单（那里本来就有「切换为图标视图」项），按钮不再占头行。
	m_viewModeButton->hide();

	m_p4FilterButton = new CompactToolButton(this);
	m_p4FilterButton->setObjectName(QStringLiteral("fileTreeP4FilterButton"));
	m_p4FilterButton->setText(QStringLiteral("P4"));
	m_p4FilterButton->setCheckable(true);
	m_p4FilterButton->setToolTip(QStringLiteral("仅显示 Perforce 已签出文件（edit/add/待解决）"));
	m_p4FilterButton->setVisible(false);
	stylePanelHeaderButton(m_p4FilterButton);
	connect(m_p4FilterButton, &QToolButton::toggled, this,
		[this](bool active) { setP4FilterActive(active); });
	header->addWidget(m_p4FilterButton);

	m_externalBack = new CompactToolButton(this);
	m_externalBack->setObjectName(QStringLiteral("fileTreeExternalBackButton"));
	m_externalBack->setText(QStringLiteral("返回项目"));
	m_externalBack->setToolTip(QStringLiteral("离开临时目录，回到项目工作区"));
	stylePanelHeaderButton(m_externalBack);
	connect(m_externalBack, &QToolButton::clicked, this, &FileTreePanel::switchToWorkspace);
	m_externalBack->hide();
	header->addWidget(m_externalBack);

	m_historyBack = new CompactToolButton(this);
	m_historyBack->setObjectName(QStringLiteral("fileTreeBackButton"));
	m_historyBack->setText(QStringLiteral("←"));
	m_historyBack->setToolTip(QStringLiteral("回到上一个文件树工作目录"));
	m_historyBack->setEnabled(false);
	stylePanelHeaderButton(m_historyBack);
	connect(m_historyBack, &QToolButton::clicked, this, &FileTreePanel::backRequested);
	header->addWidget(m_historyBack);

	m_historyForward = new CompactToolButton(this);
	m_historyForward->setObjectName(QStringLiteral("fileTreeForwardButton"));
	m_historyForward->setText(QStringLiteral("→"));
	m_historyForward->setToolTip(QStringLiteral("前进到下一个文件树工作目录"));
	m_historyForward->setEnabled(false);
	stylePanelHeaderButton(m_historyForward);
	connect(m_historyForward, &QToolButton::clicked, this, &FileTreePanel::forwardRequested);
	header->addWidget(m_historyForward);

	auto *upButton = new CompactToolButton(this);
	upButton->setObjectName(QStringLiteral("fileTreeUpButton"));
	upButton->setText(QStringLiteral("向上"));
	upButton->setToolTip(QStringLiteral("打开当前工作目录的上一级目录"));
	stylePanelHeaderButton(upButton);
	connect(upButton, &QToolButton::clicked, this, &FileTreePanel::upRequested);
	header->addWidget(upButton);

	// 「打开」按钮已撤：选中目录时右键菜单就有「打开目录」，
	// 未选中时走 文件 → 打开目录…（Ctrl+Shift+O），两条路都比按钮更明确。

	auto *refreshButton = new CompactToolButton(this);
	refreshButton->setText(QStringLiteral("刷新"));
	refreshButton->setToolTip(QStringLiteral(
		"重新读取当前目录与已展开的子目录；本机改动会自动刷新，"
		"跨机/NFS 写入需按这里或切回本窗口"));
	stylePanelHeaderButton(refreshButton);
	connect(refreshButton, &QToolButton::clicked, this, &FileTreePanel::refresh);
	header->addWidget(refreshButton);
	// 书签：头行「书签 ▾」负责抵达与开关芯片条，头行下方的芯片条负责常驻直达 + 管理
	m_bookmarkMenuButton = new CompactToolButton(this);
	m_bookmarkMenuButton->setObjectName(QStringLiteral("fileTreeBookmarkMenuButton"));
	m_bookmarkMenuButton->setText(QStringLiteral("书签 ▾"));
	m_bookmarkMenuButton->setToolTip(QStringLiteral(
		"目录书签：跳到已收藏的目录，或显示/隐藏书签芯片条"));
	styleMenuButton(m_bookmarkMenuButton);
	m_bookmarkMenuButton->setPopupMode(QToolButton::InstantPopup);
	m_bookmarkMenuButton->setMenu(new QMenu(m_bookmarkMenuButton));
	connect(m_bookmarkMenuButton->menu(), &QMenu::aboutToShow, this, [this] {
		QMenu *menu = m_bookmarkMenuButton->menu();
		menu->clear();
		if (m_bookmarks.isEmpty()) {
			QAction *empty = menu->addAction(QStringLiteral("还没有书签"));
			empty->setEnabled(false);
		}
		for (const DirectoryBookmark &bookmark : m_bookmarks) {
			const bool exists = QFileInfo(bookmark.path).isDir();
			QAction *action = menu->addAction(QStringLiteral("★ %1 — %2")
				.arg(bookmark.name, exists ? bookmark.path
					: QStringLiteral("%1（目录不存在）").arg(bookmark.path)));
			action->setEnabled(exists);
			const QString path = bookmark.path;
			connect(action, &QAction::triggered, this, [this, path] { openBookmark(path); });
		}
		if (!m_bookmarks.isEmpty())
			menu->addSeparator();
		QAction *add = menu->addAction(QStringLiteral("添加当前目录到书签…"));
		connect(add, &QAction::triggered, this, [this] { installBookmark(m_root); });
		QAction *toggle = menu->addAction(QStringLiteral("显示书签芯片条"));
		toggle->setCheckable(true);
		toggle->setChecked(m_bookmarkStripPreferred);
		// 没有书签时芯片条本来就不显示，开关也就无从谈起
		toggle->setEnabled(!m_bookmarks.isEmpty());
		connect(toggle, &QAction::toggled, this, [this](bool preferred) {
			if (m_bookmarkStripPreferred == preferred)
				return;
			m_bookmarkStripPreferred = preferred;
			updateBookmarkStrip();
			emit bookmarkStripPreferredChanged(preferred);
		});
		QAction *manage = menu->addAction(QStringLiteral("管理书签…（打开芯片条）"));
		manage->setEnabled(!m_bookmarks.isEmpty() && !m_bookmarkStripPreferred);
		connect(manage, &QAction::triggered, this, [this] {
			m_bookmarkStripPreferred = true;
			updateBookmarkStrip();
			emit bookmarkStripPreferredChanged(true);
		});
	});
	header->addWidget(m_bookmarkMenuButton);
	// 面板菜单：替代 dock 标题栏的浮动/关闭两颗按钮（绑定 dock 后才出现）
	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	layout->addLayout(header);

	m_bookmarkStrip = new BookmarkStrip(this);
	m_bookmarkStrip->setObjectName(QStringLiteral("bookmarkStrip"));
	layout->insertWidget(1, m_bookmarkStrip);
	connect(m_bookmarkStrip, &BookmarkStrip::bookmarkClicked, this, &FileTreePanel::openBookmark);
	connect(m_bookmarkStrip, &BookmarkStrip::addRequested, this,
		[this] { installBookmark(m_root); });
	connect(m_bookmarkStrip, &BookmarkStrip::renameRequested, this, &FileTreePanel::renameBookmark);
	connect(m_bookmarkStrip, &BookmarkStrip::removeRequested, this, &FileTreePanel::removeBookmark);
	connect(m_bookmarkStrip, &BookmarkStrip::reorderRequested, this,
		[this](const QString &path, int toIndex) { reorderBookmark(path, toIndex); });
	connect(m_bookmarkStrip, &BookmarkStrip::maxRowsRequested, this, [this](int rows) {
		setBookmarkMaxRows(rows);
		emit bookmarkMaxRowsChanged(m_bookmarkMaxRows);
	});
	connect(m_bookmarkStrip, &BookmarkStrip::overflowClicked, this,
		[this](const QPoint &globalPos) { showBookmarkOverflowMenu(globalPos); });
	m_bookmarkStrip->setVisible(false);

	auto *filterRow = new QHBoxLayout();
	filterRow->setSpacing(4);
	auto *filterLabel = new QLabel(QStringLiteral("筛选："), this);
	m_quickFilter = new TextInputEdit(this);
	m_quickFilter->setObjectName(QStringLiteral("fileTreeFilter"));
	m_quickFilter->setPlaceholderText(QStringLiteral("筛选当前目录文件…"));
	m_quickFilter->setClearButtonEnabled(true);
	filterLabel->setBuddy(m_quickFilter);
	filterRow->addWidget(filterLabel);
	filterRow->addWidget(m_quickFilter, 1);
	// 折叠/展开在筛选行右侧：和筛选结果一起用，不必回到头行找。
	m_collapseButton = new CompactToolButton(this);
	m_collapseButton->setObjectName(QStringLiteral("fileTreeCollapseButton"));
	m_collapseButton->setText(QStringLiteral("折叠"));
	m_collapseButton->setToolTip(QStringLiteral("折叠所有目录"));
	stylePanelHeaderButton(m_collapseButton);
	connect(m_collapseButton, &QToolButton::clicked,
		this, &FileTreePanel::collapseAllDirectories);
	filterRow->addWidget(m_collapseButton);
	m_expandButton = new CompactToolButton(this);
	m_expandButton->setObjectName(QStringLiteral("fileTreeExpandButton"));
	m_expandButton->setText(QStringLiteral("展开"));
	m_expandButton->setToolTip(QStringLiteral(
		"有筛选时展开到命中；无筛选时只展开两层（根的子目录展开、孙代可见）"));
	stylePanelHeaderButton(m_expandButton);
	connect(m_expandButton, &QToolButton::clicked,
		this, &FileTreePanel::expandAllDirectories);
	filterRow->addWidget(m_expandButton);
	layout->addLayout(filterRow);
	connect(m_quickFilter, &QLineEdit::textChanged, this, [this](const QString &text) {
		if (m_filterProxy)
			static_cast<FileTreeProxyModel *>(m_filterProxy)->setQuickFilter(text.trimmed());
		if (m_delegate)
			m_delegate->setQuickFilterNeedle(text.trimmed());
		if (m_view)
			m_view->viewport()->update();
		if (m_iconView)
			m_iconView->viewport()->update();
	});

	m_openedModel = new QStandardItemModel(this);
	m_openedModel->setColumnCount(4);
	m_openedModel->setHorizontalHeaderLabels({QStringLiteral("文件 / Changelist"),
		QStringLiteral("大小"), QStringLiteral("修改时间"), QStringLiteral("操作")});
	m_view = new FileTreeView(this);
	m_view->setObjectName(QStringLiteral("fileTreeView"));
	m_view->setModel(m_filterProxy);
	m_view->setHeaderHidden(false);
	m_view->setTextElideMode(Qt::ElideRight);
	m_view->setUniformRowHeights(true);
	m_view->setAnimated(false);
	// 排序由代理固定为“目录优先，再按名称”；列头只负责调宽/缩放。
	m_view->setSortingEnabled(false);
	m_filterProxy->sort(0, Qt::AscendingOrder);
	m_view->setExpandsOnDoubleClick(false);
	m_view->setEditTriggers(QAbstractItemView::NoEditTriggers);
	QHeaderView *treeHeader = m_view->header();
	treeHeader->setStretchLastSection(false);
	treeHeader->setMinimumSectionSize(44);
	// 表头右键：勾选要显示的列（名称列锁定）。用事件过滤器而不是
	// CustomContextMenu，否则离屏测试里表头收不到 context menu 事件。
	treeHeader->installEventFilter(this);
	m_view->setContextMenuPolicy(Qt::CustomContextMenu);
	m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_delegate = new FileBadgeDelegate(this);
	m_view->setItemDelegate(m_delegate);
	// 「展开两层」要等目录懒加载：每有目录取完就按 pending 深度补走一遍，
	// 静默 400 ms 后作废（用户已走开/又点了折叠），不影响以后新出现的目录。
	m_expandTimer = new QTimer(this);
	m_expandTimer->setSingleShot(true);
	m_expandTimer->setInterval(400);
	connect(m_expandTimer, &QTimer::timeout, this, [this] { m_expandDepthPending = -1; });
	m_iconView = new QListView(this);
	m_iconView->setObjectName(QStringLiteral("fileTreeIconView"));
	m_iconView->setViewMode(QListView::IconMode);
	m_iconView->setResizeMode(QListView::Adjust);
	m_iconView->setMovement(QListView::Static);
	m_iconView->setIconSize(QSize(36, 36));
	m_iconView->setGridSize(QSize(104, 78));
	m_iconView->setWordWrap(true);
	m_iconView->setUniformItemSizes(true);
	m_iconView->setTextElideMode(Qt::ElideRight);
	m_iconView->setModel(m_filterProxy);
	m_iconView->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_iconView->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_iconView->setContextMenuPolicy(Qt::CustomContextMenu);
	m_iconView->setItemDelegate(m_delegate);
	m_iconView->viewport()->installEventFilter(this);
	m_iconView->installEventFilter(this);
	connect(m_iconView, &QListView::activated, this, [this](const QModelIndex &index) {
		if (m_trashMode || !index.isValid())
			return;
		const QString path = pathForIndex(index);
		if (path.isEmpty())
			return;
		if (isDirIndex(index))
			emit openSelectedDirectoryRequested(path);
		else
			emit fileActivated(path);
	});
	connect(m_iconView, &QWidget::customContextMenuRequested, this,
		[this](const QPoint &pos) { showContextMenu(m_iconView, pos); });
	m_viewStack = new QStackedWidget(this);
	m_viewStack->addWidget(m_view);
	m_viewStack->addWidget(m_iconView);
	m_viewStack->setCurrentWidget(m_view);
	m_p4Scanner = new p4::StatusScanner(this);
	connect(m_p4Scanner, &p4::StatusScanner::statusesReady, this,
		&FileTreePanel::setP4StatusMap);
	m_openedScanner = new p4::OpenedScanner(this);
	connect(m_openedScanner, &p4::OpenedScanner::snapshotReady, this,
		&FileTreePanel::setP4OpenedSnapshot);
	connect(m_openedScanner, &p4::OpenedScanner::scanFailed, this,
		[this](const QString &message) {
			m_openedLoading = false;
			m_openedSnapshot.ok = false;
			m_openedSnapshot.error = message;
			m_p4OpenedCount = 0;
			m_p4ChangelistCount = 0;
			if (m_p4FilterActive)
				rebuildP4Groups();
			if (message != m_lastOpenedError) {
				m_lastOpenedError = message;
				emit notice(QStringLiteral("P4 未提交文件读取失败：%1").arg(message));
			}
		});
	connect(m_p4Scanner, &p4::StatusScanner::scanFailed, this, [this](const QString &message) {
		setP4StatusMap({});
		if (message == m_lastP4Error)
			return;
		m_lastP4Error = message;
		emit notice(QStringLiteral("P4 状态查询失败：%1").arg(message));
	});
	m_view->viewport()->installEventFilter(this);
	m_view->installEventFilter(this);
	configureFileTreeColumns();

	// 目录单击展开/折叠，双击与工具栏“打开”一致：目录切换工作区，文件打开。
	auto *treeView = static_cast<FileTreeView *>(m_view);
	treeView->rowClicked = [this](const QModelIndex &index, bool onBranch) {
		if (!m_view || !index.isValid() || onBranch)
			return;
		if (m_view->model() == m_openedModel) {
			if (!index.parent().isValid() && m_openedModel->rowCount(index) > 0)
				m_view->setExpanded(index, !m_view->isExpanded(index));
			return;
		}
		if (isDirIndex(index))
			m_view->setExpanded(index, !m_view->isExpanded(index));
	};
	connect(m_view, &QTreeView::activated, this, [this](const QModelIndex &index) {
		if (m_trashMode || !index.isValid())
			return;
		const QString path = pathForIndex(index);
		if (path.isEmpty())
			return;
		if (isDirIndex(index))
			emit openSelectedDirectoryRequested(path);
		else
			emit fileActivated(path);
	});
	connect(m_view, &QWidget::customContextMenuRequested, this,
		[this](const QPoint &pos) { showContextMenu(m_view, pos); });
	layout->addWidget(m_viewStack, 1);

	m_rootLabel->setText(QStringLiteral("（未选择工作目录）"));
	m_lastReload.start(); // 构造即视为"刚重读过"，避免首次激活立刻再来一次
}

void FileTreePanel::installModel(const QString &rootPath) {
	auto *model = new QFileSystemModel(this);
	model->setFilter(fileFilterFlags());
	if (!rootPath.isEmpty())
		model->setRootPath(rootPath);
	connect(model, &QFileSystemModel::directoryLoaded, this, &FileTreePanel::onDirectoryLoaded);
	m_filterProxy->setSourceModel(model);
	QFileSystemModel *previous = m_model;
	m_model = model;
	if (previous)
		previous->deleteLater(); // 旧模型还可能被视图持有，延后销毁
}

void FileTreePanel::onDirectoryLoaded(const QString &path) {
	const QString rootPath = currentRootPath();
	if (!rootPath.isEmpty() && QDir::cleanPath(path) == QDir::cleanPath(rootPath))
		applyViewRoot();
	if (!m_pendingExpand.isEmpty())
		restoreExpandedDirs();
	// 「展开两层」等懒加载：每有目录取完就按 pending 深度补走一遍；静默 400 ms 作废。
	if (m_expandDepthPending >= 0 && m_view && !m_p4FilterActive) {
		m_view->expandToDepth(m_expandDepthPending);
		if (m_expandTimer)
			m_expandTimer->start();
	}
}

bool FileTreePanel::setRootDirectory(const QString &directory) {
	const QFileInfo info(directory);
	if (directory.isEmpty() || !info.isDir())
		return false;
	const QString canonical = info.canonicalFilePath();
	if (canonical.isEmpty())
		return false;

	const bool wasTrash = m_trashMode;
	const bool wasExternal = m_externalMode;
	m_root = canonical;
	m_trashMode = false;
	m_externalMode = false;
	m_savedRoot.clear();
	if (m_externalBack)
		m_externalBack->hide();
	// 新工作区可能不在任何 client 下；先丢掉旧工作区的未提交快照。
	m_openedSnapshot = p4::OpenedSnapshot();
	m_p4OpenedCount = 0;
	m_p4ChangelistCount = 0;
	m_lastOpenedError.clear();
	if (m_historyBack)
		m_historyBack->setToolTip(QStringLiteral("回到上一个文件树工作目录"));
	m_model->setRootPath(m_root);
	applyViewRoot();
	QTimer::singleShot(0, this, [this] { applyViewRoot(); });
	refreshP4Statuses();
	if (m_p4FilterActive)
		refreshP4Opened();
	updateRootLabel();
	if (wasTrash)
		emit trashModeChanged(false);
	if (wasExternal)
		emit externalModeChanged(false);
	return true;
}

void FileTreePanel::setHistoryNavigationEnabled(bool back, bool forward) {
	if (m_historyBack)
		m_historyBack->setEnabled(back);
	if (m_historyForward)
		m_historyForward->setEnabled(forward);
}

void FileTreePanel::setLanguageSuffixes(const QMap<QString, QString> &suffixes) {
	if (!m_delegate)
		return;
	m_delegate->setSuffixes(suffixes);
	m_view->viewport()->update();
	if (m_iconView)
		m_iconView->viewport()->update();
}

void FileTreePanel::setP4Settings(const QVector<P4Client> &clients, bool showBadges) {
	m_p4Clients = clients;
	m_showP4Badges = showBadges;
	if (!m_delegate)
		return;
	m_delegate->setP4Settings(clients, showBadges);
	if (m_p4Scanner)
		m_p4Scanner->setClients(clients);
	m_openedSnapshot = p4::OpenedSnapshot();
	m_lastOpenedError.clear();
	refreshP4Statuses();
	if (m_p4FilterActive)
		refreshP4Opened();
	updateP4FilterButton();
	m_view->viewport()->update();
	if (m_iconView)
		m_iconView->viewport()->update();
}

void FileTreePanel::setP4StatusMap(const QHash<QString, p4::FileStatus> &statuses) {
	m_p4Statuses = statuses;
	if (m_delegate)
		m_delegate->setP4StatusMap(statuses);
	refreshP4FilterModel();
	if (!m_p4FilterActive)
		applyViewRoot();
	updateP4FilterButton();
	if (m_view)
		m_view->viewport()->update();
	if (m_iconView)
		m_iconView->viewport()->update();
}

bool FileTreePanel::eventFilter(QObject *watched, QEvent *event) {
	if (m_activateWindow && watched == m_activateWindow
		&& event->type() == QEvent::WindowActivate) {
		maybeAutoReloadOnActivate();
		return false;
	}
	if (m_view && watched == m_view->header() && event->type() == QEvent::ContextMenu) {
		showColumnHeaderMenu(static_cast<QContextMenuEvent *>(event)->pos());
		return true;
	}
	if (event->type() == QEvent::KeyPress) {
		QAbstractItemView *keyView = nullptr;
		if (watched == m_view)
			keyView = m_view;
		else if (watched == m_iconView)
			keyView = m_iconView;
		if (keyView && handleTreeKeyPress(keyView, static_cast<QKeyEvent *>(event)))
			return true;
	}
	if (m_view && watched == m_view->viewport() && event->type() == QEvent::Resize) {
		// 停靠面板布局完成前 viewport 宽度还不可用，列宽自适应要等真正拿到宽度。
		if (m_view->model() == m_openedModel)
			fitP4ColumnsToViewport();
		else
			fitFileColumnsToViewport();
		return QWidget::eventFilter(watched, event);
	}
	QAbstractItemView *toolView = nullptr;
	if (m_view && watched == m_view->viewport())
		toolView = m_view;
	else if (m_iconView && watched == m_iconView->viewport())
		toolView = m_iconView;
	if (toolView && event->type() == QEvent::ToolTip) {
		auto *help = static_cast<QHelpEvent *>(event);
		const QModelIndex index = toolView->indexAt(help->pos());
		// 大小/修改时间列保留模型的精确字节数/完整时间 tooltip。
		if (!index.isValid() || index.column() != 0 || isDirIndex(index))
			return false;
		const QString path = pathForIndex(index);
		const P4Client *client = p4::matchClient(m_p4Clients, path);
		if (!client)
			return false; // 非 P4 client 目录不显示任何 Perforce 信息
		const p4::FileStatus status = m_p4Statuses.value(
			QFileInfo(path).absoluteFilePath(), p4::FileStatus::NotManaged);
		QString text = QStringLiteral("Perforce：%1").arg(p4::fileStatusTitle(status));
		text += QStringLiteral("\nClient：%1").arg(client->client);
		QToolTip::showText(help->globalPos(), text, toolView);
		return true;
	}
	return QWidget::eventFilter(watched, event);
}

void FileTreePanel::refreshP4Statuses() {
	m_lastP4Error.clear();
	if (m_trashMode || m_externalMode) {
		if (m_p4Scanner)
			m_p4Scanner->cancel();
		if (m_externalMode)
			setP4StatusMap({});
		return;
	}
	if (!m_p4Scanner) {
		setP4StatusMap({});
		return;
	}
	if (m_root.isEmpty() || m_p4Clients.isEmpty()) {
		m_p4Scanner->cancel();
		setP4StatusMap({});
		return;
	}
	m_p4Scanner->scan(m_root);
}

void FileTreePanel::refreshP4FilterModel() {
	m_p4OpenedCount = 0;
	for (auto it = m_p4Statuses.cbegin(); it != m_p4Statuses.cend(); ++it) {
		const p4::FileStatus status = it.value();
		if (status == p4::FileStatus::Edited || status == p4::FileStatus::Added
			|| status == p4::FileStatus::Conflict)
			++m_p4OpenedCount;
	}
}

void FileTreePanel::updateP4FilterButton() {
	if (!m_p4FilterButton)
		return;
	const bool rootManaged = !m_root.isEmpty()
		&& p4::matchClient(m_p4Clients, m_root) != nullptr;
	const bool hasP4Data = !m_p4Statuses.isEmpty() || m_openedSnapshot.ok || m_openedLoading;
	const bool available = !m_trashMode && !m_externalMode && (rootManaged || hasP4Data);
	if (!available && m_p4FilterActive)
		setP4FilterActive(false);
	m_p4FilterButton->setVisible(available);
	m_p4FilterButton->setToolTip(m_p4FilterActive
		? QStringLiteral("当前按 changelist 显示 P4 未提交文件（%1 个文件 / %2 个 change）；"
			"再次点击恢复完整文件树").arg(m_p4OpenedCount).arg(m_p4ChangelistCount)
		: QStringLiteral("仅显示 Perforce 未提交文件并按 changelist 分组：%1 项")
			.arg(m_p4OpenedCount));
	updateRootLabel();
}

void FileTreePanel::setP4FilterActive(bool active) {
	if ((m_trashMode || m_externalMode) && active) {
		if (m_p4FilterButton) {
			const QSignalBlocker blocker(m_p4FilterButton);
			m_p4FilterButton->setChecked(false);
		}
		return;
	}
	if (m_p4FilterActive == active) {
		if (m_p4FilterButton && m_p4FilterButton->isChecked() != active) {
			const QSignalBlocker blocker(m_p4FilterButton);
			m_p4FilterButton->setChecked(active);
		}
		return;
	}
	m_p4FilterActive = active;
	if (m_viewModeButton)
		m_viewModeButton->setEnabled(!active);
	if (m_p4FilterButton && m_p4FilterButton->isChecked() != active) {
		const QSignalBlocker blocker(m_p4FilterButton);
		m_p4FilterButton->setChecked(active);
	}
	if (m_view) {
		if (m_view->selectionModel())
			m_view->selectionModel()->clearSelection();
		m_view->setCurrentIndex(QModelIndex());
		m_view->collapseAll();
	}
	if (active) {
		// 重新进入 P4 模式：展开状态重新开始（首次填充全部展开）。这里只清记忆，
		// 不清模型——QStandardItemModel::clear() 会把列数也归零，随后
		// configureP4Columns() 在 Qt5 的 QHeaderView 上越界（2026-12-09 实机复现）。
		m_p4ExpansionKnown = false;
		m_p4ExpandedChanges.clear();
		m_p4CurrentChange.clear();
		m_p4CurrentDepot.clear();
		m_p4ScrollValue = 0;
		showOpenedModel(true);
		refreshP4Opened();
		if (m_view) {
			m_view->expandAll();
			m_view->scrollToTop();
		}
	} else {
		if (m_openedScanner)
			m_openedScanner->cancel();
		m_openedLoading = false;
		refreshP4FilterModel();
		showOpenedModel(false);
		applyViewRoot();
	}
	updateP4FilterButton();
}

void FileTreePanel::showOpenedModel(bool show) {
	if (!m_view)
		return;
	if (m_quickFilter)
		m_quickFilter->setEnabled(!show);
	if (m_view->selectionModel())
		m_view->selectionModel()->clearSelection();
	m_view->setCurrentIndex(QModelIndex());
	if (show) {
		// 记住普通树的列宽，退出 P4 分组时原样恢复。
		if (m_view->model() == m_filterProxy && m_filterProxy->columnCount() >= 4) {
			m_fileColumnWidths.clear();
			for (int column = 0; column < 4; ++column)
				m_fileColumnWidths.append(m_view->header()->sectionSize(column));
		}
		m_view->setSortingEnabled(false);
		m_view->setModel(m_openedModel);
		// P4 分组视图不走普通筛选：临时关掉高亮 needle，退出时按筛选框恢复。
		if (m_delegate)
			m_delegate->setQuickFilterNeedle(QString());
		m_view->setRootIndex(QModelIndex());
		configureP4Columns(m_p4ColumnWidths);
		if (m_viewStack)
			m_viewStack->setCurrentWidget(m_view);
		if (m_viewModeButton)
			m_viewModeButton->setEnabled(false);
	} else {
		m_view->setModel(m_filterProxy);
		if (m_delegate && m_quickFilter)
			m_delegate->setQuickFilterNeedle(m_quickFilter->text().trimmed());
		m_view->setSortingEnabled(false);
		m_filterProxy->sort(0, Qt::AscendingOrder);
		configureFileTreeColumns();
		if (m_viewStack)
			m_viewStack->setCurrentWidget(m_iconMode ? static_cast<QWidget *>(m_iconView)
				: static_cast<QWidget *>(m_view));
		if (m_viewModeButton)
			m_viewModeButton->setEnabled(true);
		applyViewRoot();
	}
	m_view->viewport()->update();
	if (m_iconView)
		m_iconView->viewport()->update();
}

void FileTreePanel::configureFileTreeColumns() {
	if (!m_view || m_view->model() != m_filterProxy)
		return;
	QHeaderView *header = m_view->header();
	m_view->showColumn(0);
	m_view->showColumn(1);
	m_view->hideColumn(2); // 类型由图标/后缀徽标区分
	m_view->showColumn(3);
	// 名称列不可隐藏；「大小」「修改时间」按表头右键菜单的勾选收起。
	m_view->setColumnHidden(1, m_hiddenColumns.contains(QStringLiteral("size")));
	m_view->setColumnHidden(3, m_hiddenColumns.contains(QStringLiteral("modified")));
	header->setStretchLastSection(false);
	for (int column = 0; column < 4; ++column)
		header->setSectionResizeMode(column, QHeaderView::Interactive);
	static const int defaults[] = {200, 56, 82, 124};
	for (int column = 0; column < 4; ++column) {
		const int width = m_fileColumnWidths.size() > column
			? m_fileColumnWidths.at(column) : defaults[column];
		header->resizeSection(column, width > 0 ? width : defaults[column]);
	}
	fitFileColumnsToViewport();
}

void FileTreePanel::setHiddenColumns(const QStringList &columns) {
	QStringList hidden;
	for (const QString &column : columns) {
		if ((column == QLatin1String("size") || column == QLatin1String("modified"))
			&& !hidden.contains(column))
			hidden.append(column);
	}
	if (hidden == m_hiddenColumns)
		return;
	m_hiddenColumns = hidden;
	configureFileTreeColumns();
}

/// 表头右键：只勾「大小 / 修改时间」，名称列锁定（隐藏后文件树没法读）。
/// 图标网格模式没有表头，P4 分组视图的列由面板宽度自动收放，两者都不给这个菜单。
void FileTreePanel::showColumnHeaderMenu(const QPoint &pos) {
	if (!m_view || m_view->model() != m_filterProxy || m_iconMode)
		return;
	QMenu menu(this);
	QAction *name = menu.addAction(QStringLiteral("名称"));
	name->setCheckable(true);
	name->setChecked(true);
	name->setEnabled(false);
	name->setToolTip(QStringLiteral("名称列不能隐藏，否则文件名没地方显示"));
	QAction *size = menu.addAction(QStringLiteral("大小"));
	size->setCheckable(true);
	size->setChecked(!m_hiddenColumns.contains(QStringLiteral("size")));
	QAction *modified = menu.addAction(QStringLiteral("修改时间"));
	modified->setCheckable(true);
	modified->setChecked(!m_hiddenColumns.contains(QStringLiteral("modified")));
	QAction *chosen = menu.exec(m_view->header()->mapToGlobal(pos));
	if (!chosen || chosen == name)
		return;
	const QString column = chosen == size
		? QStringLiteral("size") : QStringLiteral("modified");
	if (chosen->isChecked())
		m_hiddenColumns.removeAll(column);
	else if (!m_hiddenColumns.contains(column))
		m_hiddenColumns.append(column);
	configureFileTreeColumns();
	emit columnVisibilityChanged(m_hiddenColumns);
}

/// 名称列吸收剩余宽度：文件树 docks 默认较窄，若沿用固定 200px，
/// 大小/修改时间会被挤到水平滚动区外，看起来像没有这两列。
/// 被隐藏的列不参与分配，省下来的宽度全部归名称列。
void FileTreePanel::fitFileColumnsToViewport() {
	if (!m_view || m_view->model() != m_filterProxy)
		return;
	QHeaderView *header = m_view->header();
	int others = 0;
	if (!m_view->isColumnHidden(1))
		others += std::max(44, header->sectionSize(1));
	if (!m_view->isColumnHidden(3))
		others += std::max(64, header->sectionSize(3));
	const int available = m_view->viewport()->width() - others - 2;
	const int nameWidth = std::max(60, available);
	if (available > 0 && header->sectionSize(0) != nameWidth)
		header->resizeSection(0, nameWidth);
}

void FileTreePanel::configureP4Columns(const QVector<int> &widths) {
	if (!m_view || m_view->model() != m_openedModel)
		return;
	// 模型列数不足时（clear() 会把列数归零）不能按列设置表头：Qt5 的
	// QHeaderView::setSectionResizeMode 越界直接崩，Qt6 只是静默。
	if (m_openedModel->columnCount() < 4)
		return;
	QHeaderView *header = m_view->header();
	for (int column = 0; column < 4; ++column)
		m_view->showColumn(column);
	header->setStretchLastSection(false);
	for (int column = 0; column < 4; ++column)
		header->setSectionResizeMode(column, QHeaderView::Interactive);
	static const int defaults[] = {240, 58, 108, 62};
	for (int column = 0; column < 4; ++column) {
		const int width = widths.size() > column ? widths.at(column) : defaults[column];
		header->resizeSection(column, width > 0 ? width : defaults[column]);
	}
	fitP4ColumnsToViewport();
	m_p4ColumnWidths.clear();
	for (int column = 0; column < 4; ++column)
		m_p4ColumnWidths.append(header->sectionSize(column));
}

void FileTreePanel::fitP4ColumnsToViewport() {
	if (!m_view || m_view->model() != m_openedModel)
		return;
	QHeaderView *header = m_view->header();
	const int width = m_view->viewport()->width();
	// 文件树 dock 通常很窄：空间不足时先收起修改时间、再收起大小，
	// 保证文件名和“操作”列始终可见；加宽 dock 后自动恢复。
	const bool showSize = width >= 360;
	const bool showModified = width >= 500;
	m_view->setColumnHidden(1, !showSize);
	m_view->setColumnHidden(2, !showModified);
	m_view->setColumnHidden(3, false);
	int others = std::max(44, header->sectionSize(3));
	if (showSize)
		others += std::max(44, header->sectionSize(1));
	if (showModified)
		others += std::max(64, header->sectionSize(2));
	const int available = width - others - 2;
	const int nameWidth = std::max(120, available);
	if (available > 0 && header->sectionSize(0) != nameWidth)
		header->resizeSection(0, nameWidth);
}

QColor FileTreePanel::p4BadgeColor(p4::FileStatus status) {
	switch (status) {
	case p4::FileStatus::Clean:
		// 只有“服务器最新且未签出”用绿色，其他状态刻意避开绿色色相。
		return QColor(0x2e, 0x7d, 0x32);
	case p4::FileStatus::Added:
		return QColor(0x15, 0x65, 0xc0); // 蓝：add 未提交
	case p4::FileStatus::Edited:
		return QColor(0xd3, 0x2f, 0x2f); // 红：已签出 edit
	case p4::FileStatus::Differs:
		return QColor(0xb2, 0x6a, 0x00); // 琥珀：已提交但工作区不同
	case p4::FileStatus::Conflict:
		return QColor(0xc6, 0x28, 0x28); // 深红：需要 resolve
	case p4::FileStatus::NotManaged:
		break;
	}
	return QColor();
}

QString FileTreePanel::formatFileSize(qint64 bytes) {
	if (bytes < 0)
		return QString();
	if (bytes < 1024)
		return QStringLiteral("%1 B").arg(bytes);
	static const char *units[] = {"K", "M", "G", "T"};
	double value = static_cast<double>(bytes);
	int unit = -1;
	do {
		value /= 1024.0;
		++unit;
	} while (value >= 1024.0 && unit < 3);
	// 1023.99 K 这类临界值按下一个单位显示，避免出现 “1024 K”。
	if (value >= 1023.95 && unit < 3) {
		value /= 1024.0;
		++unit;
	}
	QString number = QString::number(value, 'f', value < 9.95 ? 1 : 0);
	if (number.contains(QLatin1Char('.'))) {
		while (number.endsWith(QLatin1Char('0')))
			number.chop(1);
		if (number.endsWith(QLatin1Char('.')))
			number.chop(1);
	}
	return QStringLiteral("%1 %2").arg(number, QLatin1String(units[unit]));
}

void FileTreePanel::refreshP4Opened() {
	if (!m_p4FilterActive || m_externalMode)
		return;
	m_lastOpenedError.clear();
	const P4Client *client = m_root.isEmpty() ? nullptr
		: p4::matchClient(m_p4Clients, m_root);
	if (client && !client->client.trimmed().isEmpty() && m_openedScanner) {
		m_openedLoading = true;
		m_openedScanner->scan(*client, m_root);
		rebuildP4Groups();
		return;
	}
	m_openedLoading = false;
	if (!m_openedSnapshot.ok) {
		m_openedSnapshot.error = m_p4Clients.isEmpty()
			? QStringLiteral("未配置 Perforce client")
			: QStringLiteral("当前工作区没有匹配的 Perforce client");
	}
	rebuildP4Groups();
}

void FileTreePanel::setP4OpenedSnapshot(const p4::OpenedSnapshot &snapshot) {
	m_openedSnapshot = snapshot;
	m_openedLoading = false;
	if (snapshot.ok)
		m_lastOpenedError.clear();
	if (m_p4FilterActive)
		rebuildP4Groups();
	updateP4FilterButton();
}

void FileTreePanel::rebuildP4Groups() {
	if (!m_openedModel)
		return;
	// 先把展开/当前项/滚动位置记下来：clear() 之后视图里的展开位全部作废。
	captureP4GroupState();
	QVector<int> widths = m_p4ColumnWidths;
	if (m_view && m_view->model() == m_openedModel && m_openedModel->columnCount() == 4) {
		widths.clear();
		for (int column = 0; column < 4; ++column)
			widths.append(m_view->header()->sectionSize(column));
	}
	m_openedModel->clear();
	m_openedModel->setColumnCount(4);
	m_openedModel->setHorizontalHeaderLabels({QStringLiteral("文件 / Changelist"),
		QStringLiteral("大小"), QStringLiteral("修改时间"), QStringLiteral("操作")});
	configureP4Columns(widths);
	m_p4ChangelistCount = 0;
	if (!m_p4FilterActive) {
		updateRootLabel();
		return;
	}
	const auto addPlaceholder = [this](const QString &text, const QString &tooltip) {
		auto *item = new QStandardItem(text);
		item->setFlags(Qt::NoItemFlags);
		item->setToolTip(tooltip);
		QFont font = item->font();
		font.setItalic(true);
		item->setFont(font);
		m_openedModel->appendRow(item);
	};
	if (m_openedLoading && !m_openedSnapshot.ok) {
		m_p4OpenedCount = 0;
		m_p4ChangelistCount = 0;
		addPlaceholder(QStringLiteral("正在读取 P4 changelist…"),
			QStringLiteral("p4 opened / changes / fstat"));
		updateRootLabel();
		return;
	}
	if (!m_openedSnapshot.ok) {
		m_p4OpenedCount = 0;
		m_p4ChangelistCount = 0;
		addPlaceholder(QStringLiteral("无法读取 P4 未提交文件"),
			m_openedSnapshot.error);
		updateRootLabel();
		return;
	}

	struct Entry {
		QString localPath;
		QString depotPath;
		QString action;
		QString display;   ///< 名称列只显示文件名，窄 dock 下也能看清
		QString sortKey;   ///< 仍按完整路径排序，同名文件不会挤在一起
		QString tooltip;   ///< 完整路径与 depot 路径
		bool outside = false;
	};
	QHash<QString, QVector<Entry>> grouped;
	int included = 0;
	for (const p4::OpenedFile &file : m_openedSnapshot.files) {
		const QString local = m_openedSnapshot.localByDepot.value(file.depotPath);
		Entry entry;
		entry.localPath = local;
		entry.depotPath = file.depotPath;
		entry.action = file.action;
		QStringList tooltip;
		if (!local.isEmpty()) {
			const QString relative = QDir(m_root).relativeFilePath(local);
			entry.outside = relative.startsWith(QStringLiteral(".."));
			entry.sortKey = entry.outside ? local : relative;
			entry.display = QFileInfo(local).fileName();
			tooltip << (entry.outside
				? QStringLiteral("路径（client 外）：%1").arg(local)
				: QStringLiteral("路径：%1").arg(local));
			if (!entry.outside)
				tooltip << QStringLiteral("工作区相对路径：%1").arg(relative);
		} else {
			entry.sortKey = file.depotPath;
			entry.display = file.depotPath.section(QLatin1Char('/'), -1);
			tooltip << QStringLiteral("本地路径未知（仅 depot 记录）");
		}
		tooltip << QStringLiteral("Depot：%1").arg(file.depotPath);
		entry.tooltip = tooltip.join(QLatin1Char('\n'));
		grouped[file.change].append(entry);
		++included;
	}
	m_p4OpenedCount = included;

	QHash<QString, const p4::PendingChange *> descriptions;
	for (const p4::PendingChange &change : m_openedSnapshot.changes)
		descriptions.insert(change.change, &change);

	QStringList changes = grouped.keys();
	std::sort(changes.begin(), changes.end(), [](const QString &a, const QString &b) {
		if (a == QLatin1String("default"))
			return false;
		if (b == QLatin1String("default"))
			return true;
		bool aOk = false;
		bool bOk = false;
		const int aNumber = a.toInt(&aOk);
		const int bNumber = b.toInt(&bOk);
		if (aOk && bOk)
			return aNumber > bNumber;
		return a > b;
	});
	if (changes.isEmpty()) {
		addPlaceholder(QStringLiteral("没有 P4 未提交文件"),
			QStringLiteral("工作区内的 p4 opened 列表为空"));
		updateRootLabel();
		return;
	}

	for (const QString &change : changes) {
		QVector<Entry> entries = grouped.value(change);
		std::sort(entries.begin(), entries.end(), [](const Entry &a, const Entry &b) {
			return QString::compare(a.sortKey, b.sortKey, Qt::CaseInsensitive) < 0;
		});
		const bool isDefault = change == QLatin1String("default");
		const p4::PendingChange *info = descriptions.value(change, nullptr);
		QString description = info ? info->description.simplified() : QString();
		if (description.isEmpty())
			description = isDefault ? QStringLiteral("未指定 changelist")
				: QStringLiteral("未填写描述");
		if (description.size() > 80)
			description = description.left(79) + QStringLiteral("…");
		QString title = isDefault
			? QStringLiteral("default · %1 个文件 · %2").arg(entries.size()).arg(description)
			: QStringLiteral("Change %1 · %2 个文件 · %3")
				.arg(change).arg(entries.size()).arg(description);
		QStringList tooltip;
		tooltip << (isDefault ? QStringLiteral("默认 changelist（default）")
			: QStringLiteral("Change %1").arg(change));
		if (info && !info->user.isEmpty())
			tooltip << QStringLiteral("用户：%1").arg(info->user);
		if (info && !info->client.isEmpty())
			tooltip << QStringLiteral("Client：%1").arg(info->client);
		tooltip << QStringLiteral("描述：%1").arg(description);
		tooltip << QStringLiteral("文件：%1（当前 client 的 opened 范围）").arg(entries.size());
		auto *group = new QStandardItem(title);
		group->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
		group->setToolTip(tooltip.join(QLatin1Char('\n')));
		group->setData(change, Qt::UserRole + 4);
		QFont groupFont = group->font();
		groupFont.setBold(true);
		group->setFont(groupFont);
		for (const Entry &entry : entries) {
			auto *child = new QStandardItem(entry.display);
			child->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
			child->setToolTip(entry.tooltip);
			QIcon entryIcon;
			if (!entry.localPath.isEmpty() && m_model && m_model->iconProvider())
				entryIcon = m_model->iconProvider()->icon(QFileInfo(entry.localPath));
			if (entryIcon.isNull() && m_view)
				entryIcon = m_view->style()->standardIcon(QStyle::SP_FileIcon);
			child->setIcon(entryIcon);
			const QFileInfo localInfo(entry.localPath);
			const bool localFile = !entry.localPath.isEmpty() && localInfo.isFile();
			auto *sizeItem = new QStandardItem(localFile
				? formatFileSize(localInfo.size()) : QString());
			sizeItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
			sizeItem->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
			const QDateTime localModified = localInfo.lastModified();
			const QString modifiedFormat = localModified.date().year()
					== QDate::currentDate().year()
				? QStringLiteral("MM-dd HH:mm") : QStringLiteral("yyyy-MM-dd");
			auto *modifiedItem = new QStandardItem(localFile
				? localModified.toString(modifiedFormat) : QString());
			modifiedItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
			auto *actionItem = new QStandardItem(entry.action);
			actionItem->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
			group->appendRow({ child, sizeItem, modifiedItem, actionItem });
			child->setData(entry.localPath, Qt::UserRole + 1);
			child->setData(entry.depotPath, Qt::UserRole + 2);
			child->setData(change, Qt::UserRole + 3);
			child->setData(entry.action, Qt::UserRole + 5);
			QStringList childTooltip;
			if (!entry.localPath.isEmpty())
				childTooltip << entry.localPath;
			else
				childTooltip << QStringLiteral("（未映射到本地路径）");
			childTooltip << entry.depotPath;
			childTooltip << QStringLiteral("%1 · %2").arg(
				entry.action, isDefault ? QStringLiteral("default")
					: QStringLiteral("Change %1").arg(change));
			if (entry.outside)
				childTooltip << QStringLiteral("（工作区外）");
			if (localFile) {
				childTooltip << QStringLiteral("大小：%1（%2 字节）")
					.arg(formatFileSize(localInfo.size())).arg(localInfo.size());
				childTooltip << QStringLiteral("修改：%1")
					.arg(localInfo.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
			}
			child->setToolTip(childTooltip.join(QLatin1Char('\n')));
			sizeItem->setToolTip(child->toolTip());
			modifiedItem->setToolTip(child->toolTip());
			actionItem->setToolTip(child->toolTip());
		}
		m_openedModel->appendRow(group);
	}
	m_p4ChangelistCount = changes.size();
	applyP4GroupState();
	updateRootLabel();
}

void FileTreePanel::captureP4GroupState() {
	if (!m_view || !m_openedModel || m_view->model() != m_openedModel)
		return;
	// 刚进入 P4 模式（记忆作废）时树里还是上一次会话的形状，不能当成用户当前意图记下来。
	if (!m_p4ExpansionKnown)
		return;
	const int rows = m_openedModel->rowCount();
	if (rows == 0)
		return;
	QSet<QString> expanded;
	bool sawGroup = false;
	for (int row = 0; row < rows; ++row) {
		const QModelIndex group = m_openedModel->index(row, 0);
		const QString change = group.data(Qt::UserRole + 4).toString();
		if (change.isEmpty())
			continue; // 占位行（读取中 / 读取失败 / 没有未提交文件）不是真实分组
		sawGroup = true;
		if (m_view->isExpanded(group))
			expanded.insert(change);
	}
	if (!sawGroup)
		return; // 正在读 p4：旧状态还留在成员里，等真实数据回来再还原
	m_p4ExpandedChanges = expanded;
	m_p4ExpansionKnown = true;
	m_p4CurrentChange.clear();
	m_p4CurrentDepot.clear();
	const QModelIndex current = m_view->currentIndex();
	if (current.isValid()) {
		const QModelIndex group = current.parent().isValid() ? current.parent() : current;
		m_p4CurrentChange = group.data(Qt::UserRole + 4).toString();
		if (current.parent().isValid())
			m_p4CurrentDepot = current.sibling(current.row(), 0)
				.data(Qt::UserRole + 2).toString();
	}
	m_p4ScrollValue = m_view->verticalScrollBar() ? m_view->verticalScrollBar()->value() : 0;
}

void FileTreePanel::applyP4GroupState() {
	if (!m_view || !m_openedModel || m_view->model() != m_openedModel)
		return;
	const int rows = m_openedModel->rowCount();
	QModelIndex restored;
	bool sawGroup = false;
	for (int row = 0; row < rows; ++row) {
		const QModelIndex group = m_openedModel->index(row, 0);
		const QString change = group.data(Qt::UserRole + 4).toString();
		if (change.isEmpty())
			continue;
		sawGroup = true;
		// 首次填充（还没见过任何分组）沿用进入 P4 模式时"全部展开"的本意；
		// 之后一律按用户上次留下的展开/折叠状态还原，新出现的 change 默认折叠。
		m_view->setExpanded(group, m_p4ExpansionKnown
			? m_p4ExpandedChanges.contains(change) : true);
		if (m_p4CurrentChange.isEmpty() || change != m_p4CurrentChange)
			continue;
		if (m_p4CurrentDepot.isEmpty()) {
			restored = group;
			continue;
		}
		for (int childRow = 0; childRow < m_openedModel->rowCount(group); ++childRow) {
			const QModelIndex child = m_openedModel->index(childRow, 0, group);
			if (child.data(Qt::UserRole + 2).toString() == m_p4CurrentDepot) {
				restored = child;
				break;
			}
		}
	}
	if (!sawGroup)
		return;
	// 真正铺出过分组之后，下一次重建才有"用户留下的形状"可记。
	m_p4ExpansionKnown = true;
	if (restored.isValid())
		m_view->setCurrentIndex(restored);
	if (m_p4ScrollValue <= 0)
		return;
	const int scroll = m_p4ScrollValue;
	// 重建后滚动条范围要等布局完成才准，延到下一轮事件循环再还原。
	QTimer::singleShot(0, this, [this, scroll] {
		if (m_view && m_view->verticalScrollBar())
			m_view->verticalScrollBar()->setValue(scroll);
	});
}

QString FileTreePanel::trashDirectory(const QString &subdir) const {
	// This view uses the freedesktop Trash layout, including an explicit XDG data root.
	QString base = qEnvironmentVariable("XDG_DATA_HOME");
	if (!QDir::isAbsolutePath(base))
		base = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
	if (base.isEmpty())
		base = QDir::homePath() + QStringLiteral("/.local/share");
	return QDir(base).filePath(QStringLiteral("Trash/%1").arg(subdir));
}

QString FileTreePanel::currentRootPath() const {
	return m_trashMode ? trashDirectory(QStringLiteral("files")) : m_root;
}

int FileTreePanel::trashItemCount() const {
	const QDir dir(trashDirectory(QStringLiteral("files")));
	if (!dir.exists())
		return 0;
	return dir.entryList(QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot,
		QDir::Name).size();
}

bool FileTreePanel::switchToExternalDirectory(const QString &directory, const QString &label,
	QString *error) {
	const QFileInfo info(directory);
	const QString canonical = info.isDir() ? info.canonicalFilePath() : QString();
	if (canonical.isEmpty()) {
		if (error)
			*error = QStringLiteral("目录不存在或无法解析：%1").arg(directory);
		return false;
	}
	if (m_trashMode)
		switchToWorkspace();
	const bool wasExternal = m_externalMode;
	if (!wasExternal)
		m_savedRoot = m_root;
	m_externalMode = true;
	m_externalLabel = label.isEmpty() ? QStringLiteral("临时目录") : label;
	m_trashMode = false;
	m_root = canonical;
	if (m_p4FilterActive)
		setP4FilterActive(false);
	m_model->setRootPath(m_root);
	if (m_view && m_view->selectionModel())
		m_view->selectionModel()->clearSelection();
	if (m_view)
		m_view->setCurrentIndex(QModelIndex());
	applyViewRoot();
	QTimer::singleShot(0, this, [this] { applyViewRoot(); });
	if (m_externalBack)
		m_externalBack->show();
	updateP4FilterButton();
	updateRootLabel();
	if (!wasExternal)
		emit externalModeChanged(true);
	return true;
}

bool FileTreePanel::switchToTrash(QString *error) {
	if (m_externalMode)
		switchToWorkspace();
	const QString files = trashDirectory(QStringLiteral("files"));
	const QString info = trashDirectory(QStringLiteral("info"));
	if (!QDir().mkpath(files) || !QDir().mkpath(info)) {
		if (error)
			*error = QStringLiteral("无法创建回收站目录：%1").arg(QFileInfo(files).absolutePath());
		return false;
	}
	if (m_p4FilterActive)
		setP4FilterActive(false);
	const bool wasTrash = m_trashMode;
	m_trashMode = true;
	if (m_historyBack)
		m_historyBack->setToolTip(QStringLiteral("返回工作区"));
	m_model->setRootPath(files);
	if (m_view && m_view->selectionModel())
		m_view->selectionModel()->clearSelection();
	if (m_view)
		m_view->setCurrentIndex(QModelIndex());
	applyViewRoot();
	QTimer::singleShot(0, this, [this] { applyViewRoot(); });
	updateP4FilterButton();
	updateRootLabel();
	if (!wasTrash)
		emit trashModeChanged(true);
	return true;
}

void FileTreePanel::switchToWorkspace() {
	const bool wasTrash = m_trashMode;
	const bool wasExternal = m_externalMode;
	if (!wasTrash && !wasExternal)
		return;
	m_trashMode = false;
	m_externalMode = false;
	if (wasExternal) {
		if (!m_savedRoot.isEmpty())
			m_root = m_savedRoot;
		m_savedRoot.clear();
		if (m_externalBack)
			m_externalBack->hide();
	}
	if (m_historyBack)
		m_historyBack->setToolTip(QStringLiteral("回到上一个文件树工作目录"));
	if (!m_root.isEmpty()) {
		m_model->setRootPath(m_root);
		applyViewRoot();
		QTimer::singleShot(0, this, [this] { applyViewRoot(); });
	} else {
		// 没有工作区时返回空树，不能把回收站/外部目录内容留在视图里。
		m_model->setRootPath(QString());
		if (m_view)
			m_view->setRootIndex(QModelIndex());
		if (m_iconView)
			m_iconView->setRootIndex(QModelIndex());
	}
	refreshP4Statuses();
	updateP4FilterButton();
	updateRootLabel();
	if (wasTrash)
		emit trashModeChanged(false);
	if (wasExternal)
		emit externalModeChanged(false);
}

bool FileTreePanel::clearDirectoryContents(const QString &path, QString *error) {
	QDir dir(path);
	if (!dir.exists())
		return true;
	const QFileInfoList entries = dir.entryInfoList(
		QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
		QDir::NoSort);
	bool ok = true;
	QStringList failures;
	for (const QFileInfo &entry : entries) {
		bool removed = false;
		if (entry.isSymLink() || entry.isFile())
			removed = QFile::remove(entry.absoluteFilePath());
		else if (entry.isDir())
			removed = QDir(entry.absoluteFilePath()).removeRecursively();
		if (!removed) {
			ok = false;
			failures << entry.absoluteFilePath();
		}
	}
	if (error && !failures.isEmpty())
		*error = QStringLiteral("以下项目无法删除：%1").arg(failures.join(QStringLiteral("；")));
	return ok;
}

bool FileTreePanel::clearTrash(QString *error) {
	QString firstError;
	bool ok = clearDirectoryContents(trashDirectory(QStringLiteral("files")), &firstError);
	if (!clearDirectoryContents(trashDirectory(QStringLiteral("info")), &firstError))
		ok = false;
	if (!ok && error)
		*error = firstError;
	refresh();
	updateRootLabel();
	return ok;
}

void FileTreePanel::setShowHidden(bool show) {
	if (m_showHidden == show)
		return;
	m_showHidden = show;
	applyFileFilter();
	// QFileSystemModel::setFilter 会重置根索引；重新定位工作区，避免树退回到文件系统根。
	if (!m_root.isEmpty() && !m_trashMode) {
		m_model->setRootPath(m_root);
		applyViewRoot();
		QTimer::singleShot(0, this, [this] { applyViewRoot(); });
	}
	emit notice(show ? QStringLiteral("已显示隐藏文件") : QStringLiteral("已隐藏点文件"));
}

void FileTreePanel::applyFileFilter() {
	if (!m_model)
		return;
	m_model->setFilter(fileFilterFlags());
}

QDir::Filters FileTreePanel::fileFilterFlags() const {
	QDir::Filters filters = QDir::AllDirs | QDir::Files | QDir::NoDotAndDotDot;
	if (m_showHidden)
		filters |= QDir::Hidden;
	return filters;
}

void FileTreePanel::setIconMode(bool icon) {
	if (m_viewModeButton) {
		m_viewModeButton->setText(icon ? QStringLiteral("列表") : QStringLiteral("图标"));
		m_viewModeButton->setToolTip(icon
			? QStringLiteral("切换回列表视图")
			: QStringLiteral("切换为图标网格视图"));
	}
	if (m_iconMode == icon)
		return;
	m_iconMode = icon;
	if (!m_p4FilterActive && m_viewStack) {
		m_viewStack->setCurrentWidget(icon ? static_cast<QWidget *>(m_iconView)
			: static_cast<QWidget *>(m_view));
	}
	if (m_viewModeButton)
		m_viewModeButton->setEnabled(!m_p4FilterActive);
	applyViewRoot();
	if (icon && m_iconView)
		m_iconView->setFocus();
	else if (m_view)
		m_view->setFocus();
	emit iconModeChanged(icon);
}

QAbstractItemView *FileTreePanel::activeView() const {
	if (m_p4FilterActive)
		return m_view;
	return m_iconMode && m_iconView ? static_cast<QAbstractItemView *>(m_iconView)
		: static_cast<QAbstractItemView *>(m_view);
}

QModelIndex FileTreePanel::activeIndex() const {
	QAbstractItemView *view = activeView();
	return view ? view->currentIndex() : QModelIndex();
}

void FileTreePanel::collapseAllDirectories() {
	m_expandDepthPending = -1;
	if (m_expandTimer)
		m_expandTimer->stop();
	if (m_view)
		m_view->collapseAll();
}

void FileTreePanel::expandAllDirectories() {
	if (!m_view)
		return;
	if (m_p4FilterActive) {
		// P4 分组视图只有几条 change 行，没有懒加载目录，直接全展开；
		// 随后的重建仍按用户留下的展开记忆还原。
		m_view->expandAll();
		return;
	}
	const bool filtering = m_quickFilter && !m_quickFilter->text().trimmed().isEmpty();
	if (!filtering) {
		// 无筛选：只展开两层（顶层目录与其子目录展开，孙代可见但不展开）。
		// 目录是懒加载的：先按当前已取到行展开，pending 深度在 directoryLoaded 里补走。
		m_expandDepthPending = 1;
		m_view->expandToDepth(m_expandDepthPending);
		if (m_expandTimer)
			m_expandTimer->start();
		return;
	}
	m_expandDepthPending = -1;
	// 有筛选：目标是命中链全部铺开。目录是懒加载的，第一波只展开已经取到行的目录；
	// 随后模型会插入新行，按轮补走（有界 3 轮），不做无休止递归。
	m_view->expandAll();
	scheduleFilterExpansionRetry(3);
}

void FileTreePanel::scheduleFilterExpansionRetry(int remaining) {
	if (remaining <= 0)
		return;
	QTimer::singleShot(80, this, [this, remaining] {
		if (!m_view || m_p4FilterActive || !m_quickFilter
			|| m_quickFilter->text().trimmed().isEmpty())
			return;
		m_view->expandAll();
		scheduleFilterExpansionRetry(remaining - 1);
	});
}

void FileTreePanel::applyViewRoot() {
	const QString rootPath = currentRootPath();
	if (!m_filterProxy || rootPath.isEmpty() || m_p4FilterActive)
		return;
	const QModelIndex source = m_model->index(rootPath);
	const QModelIndex proxy = m_filterProxy->mapFromSource(source);
	if (!proxy.isValid())
		return;
	if (m_view && m_view->model() == m_filterProxy)
		m_view->setRootIndex(proxy);
	if (m_iconView)
		m_iconView->setRootIndex(proxy);
}

QModelIndex FileTreePanel::sourceIndexFor(const QModelIndex &proxyIndex) const {
	if (!proxyIndex.isValid() || !m_filterProxy)
		return QModelIndex();
	if (proxyIndex.model() == m_openedModel)
		return QModelIndex();
	return m_filterProxy->mapToSource(proxyIndex);
}

QString FileTreePanel::pathForIndex(const QModelIndex &proxyIndex) const {
	if (!proxyIndex.isValid())
		return QString();
	if (proxyIndex.model() == m_openedModel) {
		// 大小/修改时间/操作列共享同一行的路径数据，右键任意列都能找到文件。
		return proxyIndex.sibling(proxyIndex.row(), 0)
			.data(Qt::UserRole + 1).toString();
	}
	const QModelIndex source = sourceIndexFor(proxyIndex);
	return source.isValid() ? m_model->filePath(source) : QString();
}

bool FileTreePanel::isDirIndex(const QModelIndex &proxyIndex) const {
	if (!proxyIndex.isValid())
		return false;
	if (proxyIndex.model() == m_openedModel)
		return !proxyIndex.parent().isValid(); // changelist 分组行
	const QModelIndex source = sourceIndexFor(proxyIndex);
	return source.isValid() && m_model->isDir(source);
}

void FileTreePanel::setProjectAvailable(bool available) {
	m_projectAvailable = available;
}

void FileTreePanel::setOpenFiles(const QStringList &paths) {
	m_openFiles.clear();
	for (const QString &path : paths) {
		const QString canonical = QFileInfo(path).canonicalFilePath();
		m_openFiles.insert(canonical.isEmpty() ? path : canonical);
	}
}

void FileTreePanel::setInputController(TextInputController *controller) {
	m_input = controller;
	if (m_quickFilter)
		m_quickFilter->setInputController(controller);
}

void FileTreePanel::setBuiltinInputEnabled(bool enabled) {
	m_builtinInput = enabled;
	if (m_quickFilter)
		m_quickFilter->setBuiltinInputEnabled(enabled);
}

bool FileTreePanel::isInsideRoot(const QString &root, const QString &path) {
	const QString canonRoot = QFileInfo(root).canonicalFilePath();
	if (canonRoot.isEmpty())
		return false;

	const QString canonPath = QFileInfo(path).canonicalFilePath();
	QString effective;
	if (!canonPath.isEmpty()) {
		effective = canonPath;
	} else {
		// 目标尚不存在：用父目录的 canonical 路径拼文件名，这样能挡住
		// "符号链接指向工作区外 + 再在链接下新建" 的逃逸。
		const QFileInfo info(path);
		const QString parent = info.dir().canonicalPath();
		if (parent.isEmpty())
			return false;
		effective = QDir(parent).filePath(info.fileName());
	}
	if (effective == canonRoot)
		return true;
	return effective.startsWith(canonRoot + QLatin1Char('/'));
}

void FileTreePanel::activateCurrent() {
	if (m_trashMode)
		return;
	const QModelIndex index = activeIndex();
	if (!index.isValid())
		return;
	const QString path = pathForIndex(index);
	if (isDirIndex(index)) {
		if (m_iconMode && !m_p4FilterActive)
			emit openSelectedDirectoryRequested(path);
		return;
	}
	emit fileActivated(path);
}

void FileTreePanel::resizeEvent(QResizeEvent *event) {
	QWidget::resizeEvent(event);
	updateRootLabel();
	if (m_view && m_view->model() == m_openedModel)
		fitP4ColumnsToViewport();
	else
		fitFileColumnsToViewport();
}

void FileTreePanel::showEvent(QShowEvent *event) {
	QWidget::showEvent(event);
	// 停靠/浮动切换会换顶层窗口：激活监听要跟着重挂，否则切回窗口不再重读。
	QWidget *top = window();
	if (top != m_activateWindow) {
		if (m_activateWindow)
			m_activateWindow->removeEventFilter(this);
		m_activateWindow = top;
		if (top)
			top->installEventFilter(this);
	}
	maybeAutoReloadOnActivate();
}

void FileTreePanel::updateRootLabel() {
	if (m_trashMode) {
		const int count = trashItemCount();
		m_rootLabel->setText(count > 0
			? QStringLiteral("回收站（%1 项）").arg(count) : QStringLiteral("回收站（空）"));
		m_rootLabel->setToolTip(QStringLiteral(
			"当前显示用户主目录回收站。右键可清空回收站或返回工作区。"));
		return;
	}
	if (m_externalMode) {
		const QFontMetrics fm(m_rootLabel->font());
		m_rootLabel->setText(QStringLiteral("%1 · %2").arg(m_externalLabel,
			fm.elidedText(m_root, Qt::ElideMiddle, std::max(80, m_rootLabel->width() - 80))));
		m_rootLabel->setToolTip(QStringLiteral("%1\n%2\n点顶部“返回项目”回到工作区。")
			.arg(m_externalLabel, m_root));
		return;
	}
	if (m_root.isEmpty()) {
		m_rootLabel->setText(QStringLiteral("（未选择工作目录）"));
		m_rootLabel->setToolTip(QString());
		return;
	}
	const QFontMetrics fm(m_rootLabel->font());
	QString text;
	if (m_p4FilterActive) {
		QString prefix;
		if (m_openedLoading && !m_openedSnapshot.ok)
			prefix = QStringLiteral("P4 未提交 · 正在读取 · ");
		else if (!m_openedSnapshot.ok && !m_openedSnapshot.error.isEmpty())
			prefix = QStringLiteral("P4 未提交 · 读取失败 · ");
		else
			prefix = QStringLiteral("P4 未提交 %1 · %2 个 change · ")
				.arg(m_p4OpenedCount).arg(m_p4ChangelistCount);
		const int available = std::max(20,
			m_rootLabel->width() - fm.horizontalAdvance(prefix) - 2);
		text = prefix + fm.elidedText(m_root, Qt::ElideMiddle, available);
	} else {
		text = fm.elidedText(m_root, Qt::ElideMiddle, std::max(80, m_rootLabel->width()));
	}
	m_rootLabel->setText(text);
	QString tooltip = m_root;
	if (m_p4FilterActive) {
		if (m_openedLoading && !m_openedSnapshot.ok)
			tooltip += QStringLiteral("\nP4 未提交：正在读取 changelist…");
		else if (!m_openedSnapshot.ok && !m_openedSnapshot.error.isEmpty())
			tooltip += QStringLiteral("\nP4 未提交：读取失败（%1）")
				.arg(m_openedSnapshot.error);
		else
			tooltip += QStringLiteral("\nP4 未提交：%1 个文件，%2 个 changelist（按 changelist 分组）")
				.arg(m_p4OpenedCount).arg(m_p4ChangelistCount);
	}
	m_rootLabel->setToolTip(tooltip);
}

QString FileTreePanel::currentTargetPath() const {
	const QModelIndex index = activeIndex();
	return index.isValid() ? pathForIndex(index) : QString();
}

QString FileTreePanel::targetDirectoryFor(const QModelIndex &index) const {
	if (index.isValid()) {
		const QString path = pathForIndex(index);
		return isDirIndex(index) ? path : QFileInfo(path).absolutePath();
	}
	return m_root;
}

QStringList FileTreePanel::selectionPaths(QAbstractItemView *view) const {
	QStringList paths;
	if (!view || !view->selectionModel())
		return paths;
	for (const QModelIndex &row : view->selectionModel()->selectedRows(0)) {
		const QString path = pathForIndex(row);
		if (!path.isEmpty() && !paths.contains(path))
			paths.append(path);
	}
	return paths;
}

QStringList FileTreePanel::deletablePaths(QAbstractItemView *view,
	const QModelIndex &preferred) const {
	QStringList targets = selectionPaths(view);
	if (targets.isEmpty() && preferred.isValid()) {
		const QString path = pathForIndex(preferred);
		if (!path.isEmpty())
			targets.append(path);
	}
	const QString root = m_root;
	for (int row = targets.size() - 1; row >= 0; --row) {
		const QString canonical = QFileInfo(targets.at(row)).canonicalFilePath();
		if (canonical.isEmpty() || canonical == root)
			targets.removeAt(row); // 工作区根与已消失的项不可删
	}
	if (targets.size() > 1)
		std::sort(targets.begin(), targets.end());
	return targets;
}

void FileTreePanel::copyPathsToClipboard(const QStringList &paths) {
	if (paths.isEmpty())
		return;
	auto *mime = new QMimeData;
	QList<QUrl> urls;
	for (const QString &path : paths)
		urls.append(QUrl::fromLocalFile(path));
	mime->setUrls(urls);
	mime->setText(paths.join(QLatin1Char('\n')));
	QApplication::clipboard()->setMimeData(mime);
	emit notice(paths.size() > 1
		? QStringLiteral("已复制 %1 项").arg(paths.size())
		: QStringLiteral("已复制：%1").arg(QFileInfo(paths.first()).fileName()));
}

void FileTreePanel::pasteIntoDirectory(const QString &directory) {
	QString error;
	if (!pasteFromClipboard(directory, &error))
		QMessageBox::warning(this, QStringLiteral("粘贴失败"), error);
	else
		emit notice(QStringLiteral("已粘贴到：%1").arg(QDir::toNativeSeparators(directory)));
}

void FileTreePanel::confirmAndDeletePaths(const QStringList &targets) {
	if (targets.isEmpty())
		return;
	QStringList names;
	for (const QString &target : targets)
		names << QFileInfo(target).fileName();
	QString question;
	if (targets.size() > 1) {
		QString listed = names.mid(0, 8).join(QStringLiteral("、"));
		if (names.size() > 8)
			listed += QStringLiteral(" 等 %1 项").arg(names.size());
		question = QStringLiteral("确定直接删除选中的 %1 项？此操作不可恢复。\n%2")
				.arg(targets.size()).arg(listed);
	} else {
		question = QStringLiteral("确定直接删除“%1”？此操作不可恢复。").arg(names.first());
	}
	if (QMessageBox::question(this, QStringLiteral("直接删除"), question,
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
		return;
	}
	QStringList failed;
	QString firstError;
	const int removed = deletePaths(targets, &failed, &firstError);
	if (failed.isEmpty()) {
		emit notice(removed > 1 ? QStringLiteral("已删除 %1 项").arg(removed)
			: QStringLiteral("已删除：%1").arg(names.first()));
	} else {
		QStringList failedNames;
		for (const QString &path : failed)
			failedNames << QFileInfo(path).fileName();
		QString text = removed > 1
			? QStringLiteral("已删除 %1 项，%2 项未删除：%3")
					.arg(removed).arg(failed.size()).arg(failedNames.join(QStringLiteral("、")))
			: QStringLiteral("%1 项未删除：%2")
					.arg(failed.size()).arg(failedNames.join(QStringLiteral("、")));
		if (!firstError.isEmpty())
			text += QStringLiteral("\n%1").arg(firstError);
		QMessageBox::warning(this, QStringLiteral("删除未完成"), text);
	}
}

/// Del / Ctrl+C / Ctrl+V 只认投递到树视图本身的按键：焦点在编辑器、筛选框或子控件时不截获。
bool FileTreePanel::handleTreeKeyPress(QAbstractItemView *view, QKeyEvent *key) {
	if (!view || !key)
		return false;
	const bool copyKey = key->matches(QKeySequence::Copy);
	const bool pasteKey = key->matches(QKeySequence::Paste);
	// Delete 单独判：StandardKey::Delete 在个别平台上是 Backspace，这里只认 Del。
	const bool deleteKey = key->key() == Qt::Key_Delete && key->modifiers() == Qt::NoModifier;
	if (!copyKey && !pasteKey && !deleteKey)
		return false;
	// 回收站与 P4 分组视图的右键菜单本来就没有这三项，键盘也不能绕过各自的护栏。
	if (m_trashMode || m_p4FilterActive || currentRootPath().isEmpty())
		return true;
	if (copyKey) {
		QStringList paths = selectionPaths(view);
		if (paths.isEmpty()) {
			const QModelIndex index = view->currentIndex();
			const QString path = index.isValid() ? pathForIndex(index) : QString();
			if (!path.isEmpty() && QFileInfo(path).canonicalFilePath() != m_root)
				paths.append(path);
		}
		copyPathsToClipboard(paths);
		return true;
	}
	if (pasteKey) {
		const QString directory = targetDirectoryFor(view->currentIndex());
		if (directory.isEmpty() || !QFileInfo(directory).isDir()
			|| m_root.isEmpty() || !isInsideRoot(m_root, directory)) {
			return true;
		}
		if (!clipboardHasLocalFiles()) {
			emit notice(QStringLiteral("剪贴板里没有本地文件（先在文件树里按 Ctrl+C 复制）"));
			return true;
		}
		pasteIntoDirectory(directory);
		return true;
	}
	confirmAndDeletePaths(deletablePaths(view, view->currentIndex()));
	return true;
}

bool FileTreePanel::validateName(const QString &name, const QString &what) {
	if (name.isEmpty()) {
		emit notice(QStringLiteral("%1不能为空").arg(what));
		return false;
	}
	if (name == QStringLiteral(".") || name == QStringLiteral("..")
		|| name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\'))) {
		emit notice(QStringLiteral("%1不能包含路径分隔符或 ..").arg(what));
		return false;
	}
	return true;
}

bool FileTreePanel::p4SubmitTargetForIndex(const QModelIndex &index,
	QStringList *depotPaths, QString *change) const {
	if (depotPaths)
		depotPaths->clear();
	if (change)
		change->clear();
	if (!m_p4FilterActive || !m_openedModel || !m_view
		|| m_view->model() != m_openedModel)
		return false;
	auto collectGroup = [this](const QModelIndex &group, QStringList *out) {
		for (int row = 0; row < m_openedModel->rowCount(group); ++row) {
			const QString depot = m_openedModel->index(row, 0, group)
				.data(Qt::UserRole + 2).toString();
			if (!depot.isEmpty())
				out->append(depot);
		}
	};
	if (index.isValid() && !index.parent().isValid()) {
		const QModelIndex group = index.sibling(index.row(), 0);
		if (change)
			*change = group.data(Qt::UserRole + 4).toString();
		if (depotPaths)
			collectGroup(group, depotPaths);
		return change && !change->isEmpty();
	}
	if (index.isValid()) {
		const QModelIndex child = index.sibling(index.row(), 0);
		const QString currentChange = child.data(Qt::UserRole + 3).toString();
		if (change)
			*change = currentChange;
		if (depotPaths) {
			if (!currentChange.isEmpty() && currentChange != QLatin1String("default")
				&& index.parent().isValid()) {
				// 编号 changelist 只能整单提交，子项右键也展示/统计整组文件。
				collectGroup(index.parent().sibling(index.parent().row(), 0), depotPaths);
			} else {
				const QString depot = child.data(Qt::UserRole + 2).toString();
				if (!depot.isEmpty())
					depotPaths->append(depot);
			}
		}
		return change && !change->isEmpty();
	}
	// 空白处右键：默认 changelist。
	if (change)
		*change = QStringLiteral("default");
	if (depotPaths) {
		for (int row = 0; row < m_openedModel->rowCount(); ++row) {
			const QModelIndex group = m_openedModel->index(row, 0);
			if (group.data(Qt::UserRole + 4).toString() == QLatin1String("default"))
				collectGroup(group, depotPaths);
		}
	}
	return true;
}

void FileTreePanel::showP4ContextMenu(QAbstractItemView *view, const QModelIndex &index,
	const QString &targetPath, const QPoint &pos) {
	if (!view)
		return;
	QMenu menu(this);
	QAction *open = nullptr;
	const bool directory = index.isValid() && isDirIndex(index);
	if (!directory && !targetPath.isEmpty()) {
		open = menu.addAction(QStringLiteral("打开文件"));
		menu.addSeparator();
	}
	QStringList selectedFiles;
	for (const QString &selected : selectionPaths(view)) {
		if (!QFileInfo(selected).isDir() && !selectedFiles.contains(selected))
			selectedFiles.append(selected);
	}
	if (!targetPath.isEmpty())
		addP4Actions(&menu, targetPath, selectedFiles, true);

	QAction *submit = nullptr;
	QStringList submitPaths;
	QString submitChange;
	if (directory && p4SubmitTargetForIndex(index, &submitPaths, &submitChange)
		&& !submitChange.isEmpty()) {
		const QString label = submitChange == QLatin1String("default")
			? QStringLiteral("提交默认 changelist…")
			: QStringLiteral("提交 changelist %1…").arg(submitChange);
		submit = menu.addAction(label);
	}
	if (menu.actions().isEmpty())
		menu.addAction(QStringLiteral("没有可用的 P4 操作"))->setEnabled(false);
	menu.addSeparator();
	QAction *refresh = menu.addAction(QStringLiteral("刷新 P4 状态"));
	const QAction *chosen = menu.exec(view->viewport()->mapToGlobal(pos));
	if (!chosen)
		return;
	if (chosen == open)
		emit fileActivated(targetPath);
	else if (chosen == submit)
		emit p4SubmitRequested(submitPaths, submitChange);
	else if (chosen == refresh) {
		refreshP4Status();
		emit notice(QStringLiteral("P4 状态已刷新"));
	}
}

void FileTreePanel::showContextMenu(QAbstractItemView *view, const QPoint &pos) {
	if (!view)
		return;
	if (m_trashMode) {
		QMenu menu(this);
		const int count = trashItemCount();
		QAction *empty = menu.addAction(QStringLiteral("清空回收站…"));
		empty->setEnabled(count > 0);
		QAction *terminal = menu.addAction(QStringLiteral("在这里打开终端"));
		QAction *back = menu.addAction(QStringLiteral("返回工作区"));
		QAction *viewMode = menu.addAction(m_iconMode
			? QStringLiteral("切换为列表视图") : QStringLiteral("切换为图标视图"));
		menu.addSeparator();
		QAction *refreshAction = menu.addAction(QStringLiteral("刷新"));
		QAction *chosen = menu.exec(view->viewport()->mapToGlobal(pos));
		if (chosen == empty) {
			if (QMessageBox::question(this, QStringLiteral("清空回收站"),
				QStringLiteral("确定永久删除回收站中的 %1 项？此操作不可恢复。").arg(count),
				QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
				return;
			}
			QString error;
			if (!clearTrash(&error))
				QMessageBox::warning(this, QStringLiteral("清空回收站失败"), error);
			else
				emit notice(QStringLiteral("回收站已清空"));
		} else if (chosen == terminal) {
			emit terminalRequested(currentRootPath());
		} else if (chosen == back) {
			switchToWorkspace();
		} else if (chosen == viewMode) {
			setIconMode(!m_iconMode);
		} else if (chosen == refreshAction) {
			refresh();
		}
		return;
	}
	const QModelIndex index = view->indexAt(pos);
	const bool indexSelected = index.isValid() && view->selectionModel()
		&& view->selectionModel()->isSelected(index);
	// 右键点在已选中的项上时保留多选；点在未选中项上才切换当前项。
	if (index.isValid() && !indexSelected)
		view->setCurrentIndex(index);
	QStringList selectedFiles;
	if (view->selectionModel()) {
		for (const QModelIndex &row : view->selectionModel()->selectedRows(0)) {
			const QString selectedPathValue = pathForIndex(row);
			if (!selectedPathValue.isEmpty() && !isDirIndex(row)
				&& !selectedFiles.contains(selectedPathValue))
				selectedFiles.append(selectedPathValue);
		}
	}
	QStringList selectedDirs;
	if (view->selectionModel()) {
		QModelIndexList dirIndexes;
		for (const QModelIndex &row : view->selectionModel()->selectedRows(0)) {
			const QString selectedPathValue = pathForIndex(row);
			if (!selectedPathValue.isEmpty() && isDirIndex(row)
				&& !selectedDirs.contains(selectedPathValue)) {
				selectedDirs.append(selectedPathValue);
				dirIndexes.append(row);
			}
		}
		// 选择顺序由点击决定（先点的在后点左边），文件夹对比的左右按结果树里的上下顺序：
		// 上面的在左。同一父目录下的兄弟自然成立，跨层级按逐级行号比较。
		std::sort(dirIndexes.begin(), dirIndexes.end(), [](QModelIndex a, QModelIndex b) {
			QVector<int> rowsA;
			QVector<int> rowsB;
			for (QModelIndex index = a; index.isValid(); index = index.parent())
				rowsA.prepend(index.row());
			for (QModelIndex index = b; index.isValid(); index = index.parent())
				rowsB.prepend(index.row());
			const int count = std::min(rowsA.size(), rowsB.size());
			for (int i = 0; i < count; ++i) {
				if (rowsA.at(i) != rowsB.at(i))
					return rowsA.at(i) < rowsB.at(i);
			}
			return rowsA.size() < rowsB.size();
		});
		selectedDirs.clear();
		for (const QModelIndex &index : dirIndexes)
			selectedDirs.append(pathForIndex(index));
	}
	const QString targetPath = index.isValid() ? pathForIndex(index) : QString();
	const QString path = index.isValid() && !isDirIndex(index) ? targetPath : QString();
	// 删除按整份选中走：只删"右键那一项"会让多选看起来失效。
	const QStringList deleteTargets = deletablePaths(view, index);
	if (m_p4FilterActive) {
		showP4ContextMenu(view, index, targetPath, pos);
		return;
	}
	QString contextDirectory;
	if (index.isValid() && isDirIndex(index))
		contextDirectory = targetPath;
	else if (!path.isEmpty())
		contextDirectory = QFileInfo(path).absolutePath();
	if (contextDirectory.isEmpty() || !QFileInfo(contextDirectory).isDir())
		contextDirectory = currentRootPath();
	const QString terminalDirectory = QFileInfo(contextDirectory).isDir()
		? contextDirectory : QDir::homePath();

	QMenu menu(this);
	// 顶部固定「向上」，与头行的向上按钮走同一个 upRequested
	QAction *upEntry = menu.addAction(QStringLiteral("向上（到上一级目录）"));
	upEntry->setToolTip(QStringLiteral("把文件树切到当前目录的上一级"));
	connect(upEntry, &QAction::triggered, this, &FileTreePanel::upRequested);
	menu.addSeparator();
	QAction *submitAction = nullptr;
	QStringList submitPaths;
	QString submitChange;
	if (p4SubmitTargetForIndex(index, &submitPaths, &submitChange)
		&& !submitChange.isEmpty()) {
		const QString label = submitChange == QLatin1String("default")
			? QStringLiteral("提交默认 changelist…")
			: QStringLiteral("提交 changelist %1…").arg(submitChange);
		submitAction = menu.addAction(label);
		menu.addSeparator();
	}

	QAction *openEntry = menu.addAction(index.isValid() && isDirIndex(index)
		? QStringLiteral("打开目录") : QStringLiteral("打开"));
	openEntry->setEnabled(index.isValid() && !targetPath.isEmpty() && !m_trashMode);
	openEntry->setToolTip(QStringLiteral("打开文件，或把文件树切换到该目录"));

	QAction *comparePair = nullptr;
	QAction *compareActive = nullptr;
	if (!selectedFiles.isEmpty()) {
		comparePair = menu.addAction(QStringLiteral("对比选中的两个文件"));
		comparePair->setEnabled(selectedFiles.size() == 2);
		compareActive = menu.addAction(QStringLiteral("与当前激活文件对比"));
		compareActive->setEnabled(selectedFiles.size() == 1);
		menu.addSeparator();
	}

	QAction *compareFolderPair = nullptr;
	QAction *compareFolderOther = nullptr;
	if (!selectedDirs.isEmpty()) {
		compareFolderPair = menu.addAction(QStringLiteral("对比选中的两个文件夹"));
		compareFolderPair->setEnabled(selectedDirs.size() == 2);
		compareFolderOther = menu.addAction(QStringLiteral("与另一个文件夹对比…"));
		compareFolderOther->setEnabled(selectedDirs.size() == 1);
		menu.addSeparator();
	}

	QAction *viewMode = menu.addAction(m_iconMode
		? QStringLiteral("切换为列表视图") : QStringLiteral("切换为图标视图"));
	viewMode->setEnabled(!m_p4FilterActive);
	QAction *showHidden = menu.addAction(QStringLiteral("显示隐藏文件"));
	showHidden->setCheckable(true);
	showHidden->setChecked(m_showHidden);
	showHidden->setEnabled(!m_p4FilterActive && !m_trashMode);
	menu.addSeparator();

	QAction *newFile = menu.addAction(QStringLiteral("新建文件…"));
	QAction *newDir = menu.addAction(QStringLiteral("新建文件夹…"));
	menu.addSeparator();
	QAction *terminal = menu.addAction(QStringLiteral("在这里打开终端"));
	QAction *rename = menu.addAction(QStringLiteral("重命名…"));
	rename->setEnabled(index.isValid() && !targetPath.isEmpty()
		&& QFileInfo(targetPath).absoluteFilePath() != QFileInfo(m_root).absoluteFilePath());
	QAction *addToProject = menu.addAction(QStringLiteral("添加到 svedit-project"));
	addToProject->setEnabled(m_projectAvailable && !m_externalMode && !targetPath.isEmpty()
		&& !targetPath.endsWith(QLatin1String(".svedit-project"), Qt::CaseInsensitive));
	addToProject->setToolTip(QStringLiteral(
		"源文件/文件列表加入项目；目录加入 include 搜索路径"));
	// 书签收藏入口：右键目录就收藏该目录，右键文件则收藏它所在的目录
	const QString bookmarkDirectory = (index.isValid() && isDirIndex(index) && !targetPath.isEmpty())
		? targetPath : contextDirectory;
	QAction *addBookmark = menu.addAction(QStringLiteral("加入书签「%1」")
		.arg(QFileInfo(bookmarkDirectory).fileName()));
	addBookmark->setEnabled(!bookmarkDirectory.isEmpty() && QFileInfo(bookmarkDirectory).isDir());
	addBookmark->setToolTip(QStringLiteral(
		"把该目录加入文件树书签（芯片条末尾的「＋」收藏当前目录）"));
	QAction *copyEntry = menu.addAction(QStringLiteral("复制"));
	const QString canonicalTarget = targetPath.isEmpty() ? QString()
		: QFileInfo(targetPath).canonicalFilePath();
	// 复制同样按整份选中走：多选时把全部选中项放进剪贴板。
	QStringList copyTargets = selectionPaths(view);
	if (copyTargets.isEmpty() && !targetPath.isEmpty() && !canonicalTarget.isEmpty())
		copyTargets.append(targetPath);
	copyEntry->setEnabled(!copyTargets.isEmpty());
	copyEntry->setToolTip(copyTargets.size() > 1
		? QStringLiteral("把选中的 %1 项复制到系统剪贴板（Ctrl+C）").arg(copyTargets.size())
		: QStringLiteral("复制文件或目录到系统剪贴板（Ctrl+C）"));
	QAction *pasteEntry = menu.addAction(QStringLiteral("粘贴"));
	pasteEntry->setEnabled(!m_trashMode && !contextDirectory.isEmpty()
		&& QFileInfo(contextDirectory).isDir() && clipboardHasLocalFiles()
		&& !m_root.isEmpty() && isInsideRoot(m_root, contextDirectory));
	pasteEntry->setToolTip(QStringLiteral("把剪贴板中的文件/目录粘贴到当前目录，不覆盖同名项（Ctrl+V）"));
	QAction *moveAction = menu.addAction(QStringLiteral("移动到…"));
	moveAction->setEnabled(!targetPath.isEmpty() && canonicalTarget != m_root
		&& !m_trashMode);
	QAction *deleteAction = menu.addAction(deleteTargets.size() > 1
		? QStringLiteral("删除 %1 项…").arg(deleteTargets.size()) : QStringLiteral("删除…"));
	deleteAction->setEnabled(!deleteTargets.isEmpty());
	deleteAction->setToolTip(deleteTargets.size() > 1
		? QStringLiteral("直接删除选中的 %1 项，不进入回收站（Del）").arg(deleteTargets.size())
		: QStringLiteral("直接删除，不进入回收站（Del）"));
	QAction *properties = menu.addAction(QStringLiteral("属性…"));
	properties->setEnabled(!targetPath.isEmpty());
	QAction *copyPath = menu.addAction(QStringLiteral("复制路径"));
	copyPath->setEnabled(!targetPath.isEmpty());
	const QString revealPath = !path.isEmpty() ? path
		: (!targetPath.isEmpty() && isDirIndex(index) ? targetPath : contextDirectory);
	QAction *reveal = menu.addAction(QStringLiteral("在文件管理器中显示"));
	reveal->setEnabled(!revealPath.isEmpty());
	QAction *openGvim = menu.addAction(QStringLiteral("在 gvim 中打开"));
	openGvim->setEnabled(!path.isEmpty());
	openGvim->setToolTip(QStringLiteral("用外部 gvim 打开此文件（粘贴当前行号）"));
	if (!targetPath.isEmpty()) {
		menu.addSeparator();
		addP4Actions(&menu, targetPath, selectedFiles);
	}
	menu.addSeparator();
	QAction *trashView = menu.addAction(QStringLiteral("切换到回收站"));
	QAction *refreshAction = menu.addAction(QStringLiteral("刷新"));

	QAction *chosen = menu.exec(view->viewport()->mapToGlobal(pos));
	if (submitAction && chosen == submitAction)
		emit p4SubmitRequested(submitPaths, submitChange);
	else if (chosen == openEntry) {
		if (isDirIndex(index))
			emit openSelectedDirectoryRequested(targetPath);
		else
			emit fileActivated(path);
	} else if (comparePair && chosen == comparePair && selectedFiles.size() == 2) {
		emit compareFilesRequested({selectedFiles.at(0), selectedFiles.at(1)});
	} else if (compareActive && chosen == compareActive && selectedFiles.size() == 1) {
		emit compareWithActiveFileRequested(selectedFiles.first());
	} else if (compareFolderPair && chosen == compareFolderPair && selectedDirs.size() == 2) {
		emit compareFoldersRequested({selectedDirs.at(0), selectedDirs.at(1)});
	} else if (compareFolderOther && chosen == compareFolderOther && selectedDirs.size() == 1) {
		emit compareFolderWithOtherRequested(selectedDirs.first());
	} else if (chosen == viewMode)
		setIconMode(!m_iconMode);
	else if (chosen == showHidden)
		setShowHidden(showHidden->isChecked());
	else if (chosen == newFile)
		createFile();
	else if (chosen == newDir)
		createDirectory();
	else if (chosen == terminal)
		emit terminalRequested(terminalDirectory);
	else if (chosen == rename)
		renameCurrent();
	else if (chosen == addToProject)
		emit addToProjectRequested(targetPath);
	else if (chosen == addBookmark)
		installBookmark(bookmarkDirectory);
	else if (chosen == copyEntry) {
		copyPathsToClipboard(copyTargets);
	} else if (chosen == pasteEntry) {
		pasteIntoDirectory(contextDirectory);
	} else if (chosen == copyPath) {
		QApplication::clipboard()->setText(targetPath);
		emit notice(QStringLiteral("已复制路径：%1").arg(targetPath));
	} else if (chosen == openGvim) {
		emit gvimRequested(path);
	} else if (chosen == reveal) {
		const QFileInfo info(revealPath);
		const QString directory = info.isDir() ? info.absoluteFilePath() : info.absolutePath();
		QStringList notes;
		if (!filemanager::reveal(directory, revealPath, &notes)) {
			emit notice(notes.isEmpty()
				? QStringLiteral("没有可用的文件管理器：%1").arg(directory)
				: QStringLiteral("打开文件管理器失败：%1").arg(notes.join(QStringLiteral("；"))));
		}
	} else if (chosen == moveAction) {
		moveCurrent();
	} else if (chosen == properties) {
		showProperties(targetPath);
	} else if (chosen == deleteAction) {
		confirmAndDeletePaths(deleteTargets);
	} else if (chosen == trashView) {
		QString error;
		if (!switchToTrash(&error))
			QMessageBox::warning(this, QStringLiteral("打开回收站失败"), error);
	} else if (chosen == refreshAction) {
		refresh();
	}
}

p4::FileStatus FileTreePanel::statusForPath(const QString &path) const {
	return m_p4Statuses.value(QFileInfo(path).absoluteFilePath(), p4::FileStatus::NotManaged);
}

p4::FileStatus FileTreePanel::effectiveP4Status(const QString &path) const {
	const QString absolute = QFileInfo(path).absoluteFilePath();
	const p4::FileStatus scanned = statusForPath(absolute);
	if (scanned != p4::FileStatus::NotManaged)
		return scanned;
	// p4 opened 列表本身就是“已纳管”的证据；状态扫描尚未返回时据此补足操作可用性。
	for (const p4::OpenedFile &file : m_openedSnapshot.files) {
		const QString local = m_openedSnapshot.localByDepot.value(file.depotPath);
		if (local.isEmpty() || QFileInfo(local).absoluteFilePath() != absolute)
			continue;
		const QString action = file.action.toLower();
		if (action == QLatin1String("add") || action == QLatin1String("move/add"))
			return p4::FileStatus::Added;
		return p4::FileStatus::Edited;
	}
	return p4::FileStatus::NotManaged;
}

void FileTreePanel::refreshP4Status() {
	refreshP4Statuses();
	if (m_p4FilterActive)
		refreshP4Opened();
	emit p4StateChanged();
	if (m_view)
		m_view->viewport()->update();
}

p4::FileStatus FileTreePanel::p4StatusForPath(const QString &path) const {
	return statusForPath(path);
}

void FileTreePanel::addP4Actions(QMenu *menu, const QString &path,
	const QStringList &selectedFiles, bool flat) {
	if (m_externalMode)
		return;
	const P4Client *client = p4::matchClient(m_p4Clients, path);
	if (!client || !menu)
		return;
	const bool directory = QFileInfo(path).isDir();
	const p4::FileStatus status = effectiveP4Status(path);
	QStringList addTargets;
	if (!directory) {
		for (const QString &selected : selectedFiles) {
			if (QFileInfo(selected).isDir()
				|| !p4::matchClient(m_p4Clients, selected)
				|| effectiveP4Status(selected) != p4::FileStatus::NotManaged
				|| addTargets.contains(QFileInfo(selected).absoluteFilePath()))
				continue;
			addTargets.append(QFileInfo(selected).absoluteFilePath());
		}
		if (addTargets.isEmpty() && status == p4::FileStatus::NotManaged)
			addTargets.append(QFileInfo(path).absoluteFilePath());
	}
	QMenu *p4Menu = flat ? menu : menu->addMenu(QStringLiteral("Perforce"));
	if (directory) {
		QAction *info = p4Menu->addAction(QStringLiteral("目录：%1（同步整个子树）")
			.arg(QFileInfo(path).fileName()));
		info->setEnabled(false);
		info->setToolTip(QStringLiteral("Client：%1").arg(client->client));
	} else {
		QAction *info = p4Menu->addAction(QStringLiteral("状态：%1")
			.arg(p4::fileStatusTitle(status)));
		info->setEnabled(false);
		info->setToolTip(QStringLiteral("Client：%1").arg(client->client));
	}
	p4Menu->addSeparator();

	// 同步是否可行交给 p4 判断：状态扫描可能尚未完成或失败，
	// 不应因此把同步菜单锁死；未纳管/新增文件会由 p4 返回明确原因。
	QAction *syncLatest = p4Menu->addAction(QStringLiteral("同步到最新版本（p4 sync）"));
	syncLatest->setToolTip(
		QStringLiteral("用服务器最新版更新工作区；编辑器缓冲区的未保存修改不受影响"));
	connect(syncLatest, &QAction::triggered, this, [this, path] {
		emit p4SyncRequested(path, false);
	});
	QAction *syncRevision = p4Menu->addAction(QStringLiteral("同步到指定版本/CL…"));
	syncRevision->setToolTip(directory
		? QStringLiteral("目录按 @Changelist 同步到该 CL 时的子树状态")
		: QStringLiteral("文件可按 #版本号 或 @Changelist 同步"));
	connect(syncRevision, &QAction::triggered, this, [this, path] {
		emit p4SyncRevisionRequested(path);
	});

	if (!directory) {
		QAction *edit = p4Menu->addAction(QStringLiteral("签出编辑（p4 edit）"));
		edit->setEnabled(status == p4::FileStatus::Clean || status == p4::FileStatus::Differs);
		connect(edit, &QAction::triggered, this,
			[this, path] { runP4Action(QStringLiteral("edit"), path); });

		QAction *add = p4Menu->addAction(addTargets.size() > 1
			? QStringLiteral("添加 %1 个文件到 Perforce（p4 add）").arg(addTargets.size())
			: QStringLiteral("添加到 Perforce（p4 add）"));
		add->setEnabled(!addTargets.isEmpty());
		add->setToolTip(addTargets.size() > 1
			? QStringLiteral("一次添加整份选择中的 %1 个未纳管文件").arg(addTargets.size())
			: QStringLiteral("把此未纳管文件加入 Perforce"));
		connect(add, &QAction::triggered, this,
			[this, addTargets] { runP4Add(addTargets); });

		QAction *remove = p4Menu->addAction(QStringLiteral("删除并签出（p4 delete）"));
		remove->setEnabled(status != p4::FileStatus::NotManaged
			&& status != p4::FileStatus::Added);
		connect(remove, &QAction::triggered, this,
			[this, path] { runP4Action(QStringLiteral("delete"), path); });

		QAction *revert = p4Menu->addAction(QStringLiteral("撤销打开/还原（p4 revert）"));
		revert->setEnabled(status == p4::FileStatus::Added || status == p4::FileStatus::Edited
			|| status == p4::FileStatus::Conflict);
		connect(revert, &QAction::triggered, this,
			[this, path] { runP4Action(QStringLiteral("revert"), path); });
	}

	// 提交范围：目录按整棵子树；文件按「整份选中 + 右键那一项」。
	// 只看右键那一项会让多选提交退化成最后被点中的那个文件。
	const QString submitPath = QFileInfo(path).absoluteFilePath();
	QStringList submitTargets;
	if (directory) {
		submitTargets.append(submitPath);
	} else {
		for (const QString &selected : selectedFiles) {
			if (QFileInfo(selected).isDir())
				continue;
			const QString absolute = QFileInfo(selected).absoluteFilePath();
			if (!submitTargets.contains(absolute))
				submitTargets.append(absolute);
		}
		if (!submitTargets.contains(submitPath))
			submitTargets.append(submitPath);
	}
	QStringList submitDepots;
	QSet<QString> submitChanges;
	for (const p4::OpenedFile &file : m_openedSnapshot.files) {
		const QString localPath = m_openedSnapshot.localByDepot.value(file.depotPath);
		if (localPath.isEmpty())
			continue;
		const QString local = QFileInfo(localPath).absoluteFilePath();
		const bool matches = directory
			? (local == submitPath || local.startsWith(submitPath + QLatin1Char('/')))
			: submitTargets.contains(local);
		if (!matches)
			continue;
		submitDepots.append(file.depotPath);
		submitChanges.insert(file.change);
	}
	const QString submitChange = submitChanges.size() == 1 ? *submitChanges.cbegin() : QString();
	QAction *submit = p4Menu->addAction(directory
		? QStringLiteral("提交此目录已打开文件…")
		: (submitDepots.size() > 1
			? QStringLiteral("提交所选 %1 个文件…").arg(int(submitDepots.size()))
			: QStringLiteral("提交…")));
	const bool submitEnabled = !submitDepots.isEmpty()
		&& (!directory || submitChanges.size() == 1);
	submit->setEnabled(submitEnabled);
	submit->setToolTip(submitDepots.isEmpty()
		? QStringLiteral("没有 p4 opened 文件需要提交")
		: (submitChanges.size() > 1
			? (directory
				? QStringLiteral("目录内有多个 changelist，请分别在文件或 changelist 上提交")
				: QStringLiteral("所选文件分布在多个 changelist：提交对话框里只能勾选 default changelist 的文件"))
			: QStringLiteral("提交 %1 个文件（%2）").arg(int(submitDepots.size()))
				.arg(submitChange == QLatin1String("default") ? QStringLiteral("default")
					: QStringLiteral("Change %1").arg(submitChange))));
	connect(submit, &QAction::triggered, this, [this, submitDepots, submitChange] {
		if (!submitDepots.isEmpty())
			emit p4SubmitRequested(submitDepots, submitChange);
	});

	p4Menu->addSeparator();
	QAction *forceSync = p4Menu->addAction(QStringLiteral("强制同步到最新版本（-f）…"));
	forceSync->setToolTip(
		QStringLiteral("用服务器版本覆盖工作区文件，未提交的本地修改会丢失"));
	connect(forceSync, &QAction::triggered, this, [this, path] {
		emit p4SyncRequested(path, true);
	});

	if (!directory) {
		p4Menu->addSeparator();
		QAction *diff = p4Menu->addAction(QStringLiteral("与服务器最新版比较（双栏）"));
		diff->setEnabled(status != p4::FileStatus::NotManaged);
		connect(diff, &QAction::triggered, this, [this, path] { emit p4DiffRequested(path); });
		QAction *history = p4Menu->addAction(QStringLiteral("版本历史…"));
		history->setEnabled(status != p4::FileStatus::NotManaged);
		connect(history, &QAction::triggered, this, [this, path] { emit p4HistoryRequested(path); });
	}
}

void FileTreePanel::runP4Add(const QStringList &paths) {
	QMap<const P4Client *, QStringList> grouped;
	for (const QString &path : paths) {
		const P4Client *client = p4::matchClient(m_p4Clients, path);
		if (!client || !QFileInfo(path).isFile())
			continue;
		QStringList &targets = grouped[client];
		const QString absolute = QFileInfo(path).absoluteFilePath();
		if (!targets.contains(absolute))
			targets.append(absolute);
	}
	if (grouped.isEmpty())
		return;

	QStringList successes;
	QStringList failures;
	int addedCount = 0;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	for (auto it = grouped.cbegin(); it != grouped.cend(); ++it) {
		QStringList arguments{QStringLiteral("add")};
		arguments.append(it.value());
		const p4::CommandResult result = p4::runCommand(*it.key(), arguments,
			QFileInfo(it.value().first()).absolutePath());
		if (result.ok) {
			addedCount += it.value().size();
			successes.append(result.output);
		} else {
			failures.append(result.output.isEmpty()
				? QStringLiteral("p4 add 失败（未返回错误详情）") : result.output);
		}
	}
	QApplication::restoreOverrideCursor();
	// 多 client 分组时可能部分成功；无论整单是否成功都要刷新已变化的 P4 状态。
	refreshP4Statuses();
	emit p4StateChanged();
	if (m_view)
		m_view->viewport()->update();
	if (!failures.isEmpty()) {
		QStringList details;
		if (addedCount > 0)
			details.append(QStringLiteral("已添加 %1 个文件，其余失败：").arg(addedCount));
		details.append(failures);
		QMessageBox::warning(this, QStringLiteral("Perforce 失败"), details.join(QLatin1Char('\n')));
		return;
	}
	emit notice(QStringLiteral("p4 add 成功：%1 个文件%2")
		.arg(addedCount).arg(successes.isEmpty() ? QString() : QStringLiteral("\n%1").arg(successes.join(QLatin1Char('\n')))));
}

void FileTreePanel::runP4Action(const QString &action, const QString &path) {
	const P4Client *client = p4::matchClient(m_p4Clients, path);
	if (!client)
		return;
	if (action == QLatin1String("delete") || action == QLatin1String("revert")) {
		const QString question = action == QLatin1String("delete")
			? QStringLiteral("确定将 %1 标记为删除（p4 delete）？").arg(QFileInfo(path).fileName())
			: QStringLiteral("确定撤销 %1 的打开/修改（p4 revert）？未提交内容会丢失。")
				.arg(QFileInfo(path).fileName());
		if (QMessageBox::question(this, QStringLiteral("Perforce"), question,
			QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes) {
			return;
		}
	}
	const QString absolute = QFileInfo(path).absoluteFilePath();
	p4::CommandResult result;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	if (action == QLatin1String("edit")) {
		const p4::EditResult edit = p4::edit(*client, absolute);
		result.ok = edit.ok;
		result.output = edit.output;
	} else {
		result = p4::runCommand(*client, { action, absolute }, QFileInfo(path).absolutePath());
	}
	QApplication::restoreOverrideCursor();
	if (!result.ok) {
		QMessageBox::warning(this, QStringLiteral("Perforce 失败"), result.output);
		return;
	}
	emit notice(QStringLiteral("p4 %1 成功：%2").arg(action, result.output));
	refreshP4Statuses();
	emit p4StateChanged();
	m_view->viewport()->update();
}

void FileTreePanel::createFile() {
	if (m_root.isEmpty()) {
		emit notice(QStringLiteral("请先选择工作目录"));
		return;
	}
	const QString directory = targetDirectoryFor(activeIndex());
	if (!isInsideRoot(m_root, directory)) {
		emit notice(QStringLiteral("目标目录不在工作区内，已拒绝"));
		return;
	}

	hdl::reloadUserTemplates(hdl::defaultUserTemplateDirectory());
	QVector<hdl::HdlTemplate> templates;
	for (const hdl::HdlTemplate &entry : hdl::templates()) {
		// 片段依赖上下文，不作为整个新文件的初始内容。
		if (entry.group != QStringLiteral("片段"))
			templates.append(entry);
	}
	NameDialog dialog(m_input, m_builtinInput, QStringLiteral("新建文件"),
		QStringLiteral("文件名（相对 %1）：").arg(QDir(m_root).relativeFilePath(directory)),
		QString(), this, templates);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const QString name = dialog.value();
	if (!validateName(name, QStringLiteral("文件名")))
		return;

	QString content;
	const int templateIndex = dialog.templateIndex();
	if (templateIndex >= 0 && templateIndex < templates.size()) {
		content = hdl::expandTemplate(templates.at(templateIndex),
			QFileInfo(name).completeBaseName());
	}

	QString error;
	if (!createFileNamed(directory, name, &error, content))
		emit notice(error);
	else
		emit notice(QStringLiteral("已新建文件 %1").arg(name));
}

void FileTreePanel::createDirectory() {
	if (m_root.isEmpty()) {
		emit notice(QStringLiteral("请先选择工作目录"));
		return;
	}
	const QString directory = targetDirectoryFor(activeIndex());
	if (!isInsideRoot(m_root, directory)) {
		emit notice(QStringLiteral("目标目录不在工作区内，已拒绝"));
		return;
	}

	NameDialog dialog(m_input, m_builtinInput, QStringLiteral("新建文件夹"),
		QStringLiteral("文件夹名（相对 %1）：").arg(QDir(m_root).relativeFilePath(directory)),
		QString(), this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const QString name = dialog.value();
	if (!validateName(name, QStringLiteral("文件夹名")))
		return;

	QString error;
	if (!createDirectoryNamed(directory, name, &error))
		emit notice(error);
	else
		emit notice(QStringLiteral("已新建文件夹 %1").arg(name));
}

void FileTreePanel::moveCurrent() {
	const QModelIndex index = activeIndex();
	const QString path = pathForIndex(index);
	if (path.isEmpty() || m_root.isEmpty())
		return;
	const QString destination = QFileDialog::getExistingDirectory(this,
		QStringLiteral("移动“%1”到目录").arg(QFileInfo(path).fileName()),
		QFileInfo(path).absolutePath());
	if (destination.isEmpty())
		return;
	QString error;
	if (!moveEntryTo(path, destination, &error))
		QMessageBox::warning(this, QStringLiteral("移动失败"), error);
	else
		emit notice(QStringLiteral("已移动：%1").arg(QFileInfo(path).fileName()));
}

bool FileTreePanel::moveEntryTo(const QString &sourcePath, const QString &targetDirectory,
	QString *error) {
	if (m_trashMode) {
		if (error) *error = QStringLiteral("回收站视图不支持该操作");
		return false;
	}
	const QFileInfo sourceInfo(sourcePath);
	if (!sourceInfo.exists() || sourceInfo.isSymLink()) {
		if (error) *error = QStringLiteral("源文件不存在或为符号链接");
		return false;
	}
	const QString source = sourceInfo.canonicalFilePath();
	const QFileInfo targetInfo(targetDirectory);
	const QString targetDir = targetInfo.canonicalFilePath();
	if (source.isEmpty() || targetDir.isEmpty() || !targetInfo.isDir()) {
		if (error) *error = QStringLiteral("源或目标目录无效");
		return false;
	}
	if (!isInsideRoot(m_root, source) || !isInsideRoot(m_root, targetDir)) {
		if (error) *error = QStringLiteral("只能在文件树工作区内移动");
		return false;
	}
	if (source == m_root) {
		if (error) *error = QStringLiteral("不能移动文件树工作区根目录");
		return false;
	}
	if (sourceInfo.isDir() && (targetDir == source
		|| targetDir.startsWith(source + QLatin1Char('/')))) {
		if (error) *error = QStringLiteral("不能把目录移动到自身或其子目录");
		return false;
	}
	if (QFileInfo(source).absolutePath() == targetDir) {
		if (error) *error = QStringLiteral("目标目录与当前目录相同");
		return false;
	}
	for (const QString &openFile : m_openFiles) {
		if (openFile == source
			|| (sourceInfo.isDir() && openFile.startsWith(source + QLatin1Char('/')))) {
			if (error) *error = QStringLiteral("源文件或目录内有标签中已打开的文件，请先关闭");
			return false;
		}
	}
	for (auto it = m_p4Statuses.cbegin(); it != m_p4Statuses.cend(); ++it) {
		if (it.value() == p4::FileStatus::NotManaged)
			continue;
		const QFileInfo managed(it.key());
		const QString managedPath = managed.canonicalFilePath().isEmpty()
			? managed.absoluteFilePath() : managed.canonicalFilePath();
		if (managedPath == source
			|| (sourceInfo.isDir() && managedPath.startsWith(source + QLatin1Char('/')))) {
			if (error) *error = QStringLiteral("源仍在 Perforce 管理下，请使用 p4 move");
			return false;
		}
	}
	const QString targetPath = QDir(targetDir).filePath(sourceInfo.fileName());
	if (QFileInfo::exists(targetPath)) {
		if (error) *error = QStringLiteral("目标已存在：%1").arg(targetPath);
		return false;
	}
	if (!QFile::rename(source, targetPath)) {
		if (error) *error = QStringLiteral("移动失败（可能跨文件系统或无权限）：%1").arg(targetPath);
		return false;
	}
	refresh();
	return true;
}

void FileTreePanel::showProperties(const QString &path) {
	const QFileInfo info(path);
	if (!info.exists() && !info.isSymLink())
		return;
	QDialog dialog(this);
	dialog.setWindowTitle(QStringLiteral("属性 - %1").arg(info.fileName()));
	dialog.setModal(true);
	dialog.resize(460, 260);
	auto *layout = new QVBoxLayout(&dialog);
	auto *form = new QFormLayout();
	auto makeValue = [&dialog](const QString &text) {
		auto *label = new QLabel(text, &dialog);
		label->setTextInteractionFlags(Qt::TextSelectableByMouse);
		label->setWordWrap(true);
		return label;
	};
	form->addRow(QStringLiteral("路径："), makeValue(info.absoluteFilePath()));
	QString type = info.isSymLink() ? QStringLiteral("符号链接")
		: (info.isDir() ? QStringLiteral("目录") : QStringLiteral("文件"));
	form->addRow(QStringLiteral("类型："), makeValue(type));
	form->addRow(QStringLiteral("大小："), makeValue(info.isDir()
		? QStringLiteral("目录（不递归统计）")
		: QStringLiteral("%1（%2 字节）").arg(FileTreePanel::formatFileSize(info.size()))
			.arg(info.size())));
	form->addRow(QStringLiteral("修改时间："), makeValue(
		info.lastModified().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))));
	const QFile::Permissions permissions = info.permissions();
	QString rwx;
	const QFile::Permission bits[] = {
		QFile::ReadOwner, QFile::WriteOwner, QFile::ExeOwner,
		QFile::ReadGroup, QFile::WriteGroup, QFile::ExeGroup,
		QFile::ReadOther, QFile::WriteOther, QFile::ExeOther};
	const char letters[] = "rwxrwxrwx";
	for (int i = 0; i < 9; ++i)
		rwx += permissions.testFlag(bits[i]) ? QLatin1Char(letters[i]) : QLatin1Char('-');
	const QString octal = QString::number(int(permissions) & 0777, 8).rightJustified(3, QLatin1Char('0'));
	form->addRow(QStringLiteral("权限："), makeValue(QStringLiteral("%1 (%2)").arg(rwx, octal)));
	layout->addLayout(form);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	dialog.exec();
}

void FileTreePanel::renameCurrent() {
	const QModelIndex index = activeIndex();
	if (!index.isValid() || m_root.isEmpty())
		return;
	const QString oldPath = pathForIndex(index);
	if (oldPath.isEmpty())
		return;
	const QString oldName = QFileInfo(oldPath).fileName();
	NameDialog dialog(m_input, m_builtinInput, QStringLiteral("重命名"),
		QStringLiteral("新名称："), oldName, this);
	if (dialog.exec() != QDialog::Accepted)
		return;
	const QString name = dialog.value();
	if (name == oldName)
		return;
	QString error;
	if (!renameTo(oldPath, name, &error))
		emit notice(error);
	else
		emit notice(QStringLiteral("已重命名为 %1").arg(name));
}

bool FileTreePanel::createFileNamed(const QString &directory, const QString &name, QString *error,
	const QString &content) {
	if (!validateName(name, QStringLiteral("文件名"))) {
		if (error) *error = QStringLiteral("文件名不能为空，且不能包含路径分隔符或 ..");
		return false;
	}
	if (!isInsideRoot(m_root, directory)) {
		if (error) *error = QStringLiteral("目标目录不在工作区内，已拒绝");
		return false;
	}
	const QString path = QDir(directory).filePath(name);
	if (!isInsideRoot(m_root, path)) {
		if (error) *error = QStringLiteral("目标路径越出工作区，已拒绝");
		return false;
	}
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
		if (error) *error = file.exists() ? QStringLiteral("同名文件已存在：%1").arg(name)
			: QStringLiteral("创建失败：%1").arg(file.errorString());
		return false;
	}
	if (!content.isEmpty() && file.write(content.toUtf8()) < 0) {
		if (error) *error = QStringLiteral("写入模板内容失败：%1").arg(file.errorString());
		file.close();
		file.remove();
		return false;
	}
	file.close();
	// 新建后直接打开，避免用户再在树里找一次刚创建的空文件。
	emit fileActivated(path);
	return true;
}

bool FileTreePanel::createDirectoryNamed(const QString &directory, const QString &name, QString *error) {
	if (!validateName(name, QStringLiteral("文件夹名"))) {
		if (error) *error = QStringLiteral("文件夹名不能为空，且不能包含路径分隔符或 ..");
		return false;
	}
	if (!isInsideRoot(m_root, directory)) {
		if (error) *error = QStringLiteral("目标目录不在工作区内，已拒绝");
		return false;
	}
	const QString path = QDir(directory).filePath(name);
	if (!isInsideRoot(m_root, path)) {
		if (error) *error = QStringLiteral("目标路径越出工作区，已拒绝");
		return false;
	}
	if (!QDir().mkdir(path)) {
		if (error) *error = QDir(path).exists() ? QStringLiteral("同名文件夹已存在：%1").arg(name)
			: QStringLiteral("创建文件夹失败");
		return false;
	}
	return true;
}

bool FileTreePanel::renameTo(const QString &oldPath, const QString &newName, QString *error) {
	if (!validateName(newName, QStringLiteral("名称"))) {
		if (error) *error = QStringLiteral("名称不能为空，且不能包含路径分隔符或 ..");
		return false;
	}
	if (!isInsideRoot(m_root, oldPath)) {
		if (error) *error = QStringLiteral("该项不在工作区内，已拒绝");
		return false;
	}
	if (m_openFiles.contains(QFileInfo(oldPath).canonicalFilePath())) {
		if (error) *error = QStringLiteral("该文件已在标签中打开，请先关闭再重命名");
		return false;
	}
	const QString newPath = QFileInfo(oldPath).dir().filePath(newName);
	if (!isInsideRoot(m_root, newPath)) {
		if (error) *error = QStringLiteral("目标路径越出工作区，已拒绝");
		return false;
	}
	if (QFileInfo::exists(newPath)) {
		if (error) *error = QStringLiteral("目标已存在：%1").arg(newName);
		return false;
	}
	if (!QFile::rename(oldPath, newPath)) {
		if (error) *error = QStringLiteral("重命名失败：%1").arg(QFileInfo(oldPath).fileName());
		return false;
	}
	return true;
}

bool FileTreePanel::removePathOnce(const QString &path, QString *error) {
	if (m_trashMode) {
		if (error) *error = QStringLiteral("回收站视图不支持该操作，请返回工作区");
		return false;
	}
	const QFileInfo info(path);
	if (!info.exists() && !info.isSymLink()) {
		if (error) *error = QStringLiteral("目标不存在：%1").arg(path);
		return false;
	}
	const QString canonical = info.canonicalFilePath();
	if (canonical.isEmpty()) {
		if (error) *error = QStringLiteral("无法解析目标路径：%1").arg(path);
		return false;
	}
	if (!isInsideRoot(m_root, canonical)) {
		if (error) *error = QStringLiteral("目标不在工作区内，已拒绝");
		return false;
	}
	if (canonical == m_root) {
		if (error) *error = QStringLiteral("不能删除文件树工作区根目录");
		return false;
	}
	if (info.isSymLink()) {
		if (error) *error = QStringLiteral("符号链接请在系统文件管理器中删除");
		return false;
	}
	for (const QString &openFile : m_openFiles) {
		if (openFile == canonical
			|| (info.isDir() && openFile.startsWith(canonical + QLatin1Char('/')))) {
			if (error) {
				*error = info.isDir()
					? QStringLiteral("目录内有标签中已打开的文件，请先关闭后再删除")
					: QStringLiteral("该文件已在标签中打开，请先关闭后再删除");
			}
			return false;
		}
	}
	for (auto it = m_p4Statuses.cbegin(); it != m_p4Statuses.cend(); ++it) {
		if (it.value() == p4::FileStatus::NotManaged)
			continue;
		const QFileInfo managed(it.key());
		const QString managedPath = managed.canonicalFilePath().isEmpty()
			? managed.absoluteFilePath() : managed.canonicalFilePath();
		if (managedPath == canonical
			|| (info.isDir() && managedPath.startsWith(canonical + QLatin1Char('/')))) {
			if (error) *error = QStringLiteral(
				"目标仍在 Perforce 管理下，请用 Perforce 菜单“删除并签出”（p4 delete），"
				"不要直接删除本地文件");
			return false;
		}
	}
	const bool removed = info.isDir()
		? QDir(info.absoluteFilePath()).removeRecursively()
		: QFile::remove(info.absoluteFilePath());
	if (!removed) {
		if (error) *error = QStringLiteral("无法删除：%1（请检查文件权限或是否被其他程序占用）")
			.arg(info.absoluteFilePath());
		return false;
	}
	return true;
}

bool FileTreePanel::deletePath(const QString &path, QString *error) {
	if (!removePathOnce(path, error))
		return false;
	refresh();
	return true;
}

int FileTreePanel::deletePaths(const QStringList &paths, QStringList *failedPaths,
	QString *firstError) {
	// 父目录会连带删掉子项：先按"已被前面的目录覆盖"筛掉，避免把成功报成失败。
	QStringList targets;
	for (const QString &candidate : paths) {
		bool covered = false;
		for (const QString &kept : targets) {
			if (kept != candidate && QFileInfo(kept).isDir()
				&& isInsideRoot(kept, candidate)) {
				covered = true;
				break;
			}
		}
		if (!covered)
			targets.append(candidate);
	}
	int removed = 0;
	for (const QString &path : targets) {
		QString error;
		if (removePathOnce(path, &error)) {
			++removed;
			continue;
		}
		if (failedPaths)
			failedPaths->append(path);
		if (firstError && firstError->isEmpty())
			*firstError = error;
	}
	if (removed > 0)
		refresh();
	return removed;
}

bool FileTreePanel::copyEntryTo(const QString &sourcePath, const QString &targetDirectory,
	QString *error) {
	if (m_trashMode) {
		if (error) *error = QStringLiteral("回收站视图不支持该操作，请返回工作区");
		return false;
	}
	if (m_root.isEmpty()) {
		if (error) *error = QStringLiteral("请先选择工作区目录");
		return false;
	}
	const QFileInfo sourceInfo(sourcePath);
	if (!sourceInfo.exists() || sourceInfo.isSymLink()) {
		if (error) *error = QStringLiteral("源文件不存在或为符号链接：%1").arg(sourcePath);
		return false;
	}
	const QString source = sourceInfo.canonicalFilePath();
	const QFileInfo targetInfo(targetDirectory);
	const QString targetDir = targetInfo.canonicalFilePath();
	if (source.isEmpty() || targetDir.isEmpty() || !targetInfo.isDir()) {
		if (error) *error = QStringLiteral("源或目标目录无效");
		return false;
	}
	if (!isInsideRoot(m_root, targetDir)) {
		if (error) *error = QStringLiteral("目标目录不在工作区内，已拒绝");
		return false;
	}
	if (sourceInfo.isDir() && (targetDir == source
		|| targetDir.startsWith(source + QLatin1Char('/')))) {
		if (error) *error = QStringLiteral("不能把目录复制到自身或其子目录");
		return false;
	}
	const QString targetPath = QDir(targetDir).filePath(sourceInfo.fileName());
	if (targetPath.isEmpty() || QFileInfo::exists(targetPath)) {
		if (error) *error = QStringLiteral("目标已存在，未覆盖：%1").arg(targetPath);
		return false;
	}
	bool ok = false;
	if (sourceInfo.isDir()) {
		if (!QDir().mkdir(targetPath)) {
			if (error) *error = QStringLiteral("无法创建目标目录：%1").arg(targetPath);
			return false;
		}
		ok = copyDirectoryContents(source, targetPath, error);
		if (!ok)
			QDir(targetPath).removeRecursively();
	} else {
		ok = QFile::copy(source, targetPath);
		if (!ok && error)
			*error = QStringLiteral("无法复制文件：%1").arg(sourceInfo.fileName());
	}
	if (ok)
		refresh();
	return ok;
}

bool FileTreePanel::pasteFromClipboard(const QString &targetDirectory, QString *error) {
	if (m_trashMode) {
		if (error) *error = QStringLiteral("回收站视图不支持该操作，请返回工作区");
		return false;
	}
	const QMimeData *mime = QApplication::clipboard()->mimeData();
	QStringList sources;
	if (mime) {
		for (const QUrl &url : mime->urls()) {
			if (!url.isLocalFile())
				continue;
			const QString path = url.toLocalFile();
			if (QFileInfo::exists(path))
				sources.append(path);
		}
	}
	if (sources.isEmpty()) {
		if (error) *error = QStringLiteral("剪贴板中没有可粘贴的本地文件");
		return false;
	}
	const QFileInfo targetInfo(targetDirectory);
	const QString targetDir = targetInfo.canonicalFilePath();
	if (targetDir.isEmpty() || !targetInfo.isDir()) {
		if (error) *error = QStringLiteral("目标目录无效：%1").arg(targetDirectory);
		return false;
	}
	if (m_root.isEmpty() || !isInsideRoot(m_root, targetDir)) {
		if (error) *error = QStringLiteral("目标目录不在工作区内，已拒绝");
		return false;
	}
	QSet<QString> names;
	for (const QString &sourcePath : sources) {
		const QFileInfo info(sourcePath);
		if (!info.exists() || info.isSymLink()) {
			if (error) *error = QStringLiteral("源文件不存在或为符号链接：%1").arg(sourcePath);
			return false;
		}
		const QString canonical = info.canonicalFilePath();
		if (info.isDir() && (targetDir == canonical
			|| targetDir.startsWith(canonical + QLatin1Char('/')))) {
			if (error) *error = QStringLiteral("不能把目录粘贴到自身或其子目录");
			return false;
		}
		if (names.contains(info.fileName())) {
			if (error) *error = QStringLiteral("剪贴板中有同名项目：%1").arg(info.fileName());
			return false;
		}
		names.insert(info.fileName());
		if (QFileInfo::exists(QDir(targetDir).filePath(info.fileName()))) {
			if (error) *error = QStringLiteral("目标已存在，未覆盖：%1").arg(info.fileName());
			return false;
		}
	}
	for (const QString &sourcePath : sources) {
		if (!copyEntryTo(sourcePath, targetDir, error))
			return false;
	}
	return true;
}

void FileTreePanel::revealDocument(const QString &path) {
	if (m_iconMode || m_trashMode || m_externalMode || m_view->model() != m_filterProxy
		|| (m_quickFilter && !m_quickFilter->text().isEmpty()) || path.isEmpty())
		return;
	selectPath(path);
}

bool FileTreePanel::selectPath(const QString &path) {
	if (m_root.isEmpty() || !isInsideRoot(m_root, path))
		return false;
	const QString absolute = QFileInfo(path).absoluteFilePath();
	if (m_view && m_view->model() == m_openedModel) {
		for (int row = 0; row < m_openedModel->rowCount(); ++row) {
			const QModelIndex group = m_openedModel->index(row, 0);
			for (int childRow = 0; childRow < m_openedModel->rowCount(group); ++childRow) {
				const QModelIndex child = m_openedModel->index(childRow, 0, group);
				const QString candidate = child.data(Qt::UserRole + 1).toString();
				if (!candidate.isEmpty()
					&& QFileInfo(candidate).absoluteFilePath() == absolute) {
					m_view->expand(group);
					m_view->setCurrentIndex(child);
					m_view->scrollTo(child);
					return true;
				}
			}
		}
		return false;
	}
	// 隐藏文件的可见性只由「显示隐藏文件」决定，不能依赖 QFileSystemModel 的过滤：
	// 目录尚未填充时 index() 会按需建节点，对被过滤的隐藏文件也返回有效索引
	// （同一份代码在不同加载时序下结果不一致；v261203.1 的 CI 因此让隐藏文件定位“成功”）。
	// 树里显示不出来的目标一律判失败，让调用方走重试/提示的既有路径。
	if (!m_showHidden && QFileInfo(absolute).isHidden())
		return false;
	const QModelIndex source = m_model->index(path);
	QModelIndex index = m_filterProxy->mapFromSource(source);
	if (!index.isValid() && m_quickFilter && !m_quickFilter->text().isEmpty()) {
		// 显式定位应跳过快速筛选，否则被筛掉的文件永远“定位不到”。
		m_quickFilter->clear();
		index = m_filterProxy->mapFromSource(source);
	}
	if (!index.isValid())
		return false;
	QAbstractItemView *view = activeView();
	if (!view)
		return false;
	if (view == m_view) {
		QList<QModelIndex> chain;
		for (QModelIndex parent = index.parent(); parent.isValid(); parent = parent.parent())
			chain.prepend(parent);
		for (const QModelIndex &parent : chain)
			m_view->expand(parent);
	}
	view->setCurrentIndex(index);
	view->scrollTo(index);
	return true;
}

void FileTreePanel::refresh() {
	reloadVisibleTree();
}

void FileTreePanel::reloadVisibleTree() {
	const QString keep = currentRootPath();
	if (keep.isEmpty())
		return;
	// QFileSystemModel::setRootPath 只把"上一个根"标脏，已展开的子目录仍吃旧缓存；
	// 跨机/NFS 写入又收不到 inotify。要重读屏上所有层级只能换一个新模型。
	const QStringList expanded = expandedDirPaths();
	const QString current = currentTargetPath();
	installModel(keep);
	m_pendingExpand = QSet<QString>(expanded.begin(), expanded.end());
	m_pendingCurrentPath = QFileInfo::exists(current) ? current : QString();
	applyViewRoot();
	QTimer::singleShot(0, this, [this] { applyViewRoot(); });
	restoreExpandedDirs();
	if (!m_trashMode)
		refreshP4Statuses();
	if (m_p4FilterActive)
		refreshP4Opened();
	updateRootLabel();
	m_lastReload.restart();
}

QStringList FileTreePanel::expandedDirPaths() const {
	QStringList paths;
	if (!m_view || !m_filterProxy || m_p4FilterActive || m_view->model() != m_filterProxy)
		return paths;
	collectExpandedDirs(m_view, m_view->rootIndex(), true, &paths);
	return paths;
}

void FileTreePanel::collectExpandedDirs(QTreeView *tree, const QModelIndex &parent,
	bool rootLevel, QStringList *paths) const {
	if (!rootLevel && !tree->isExpanded(parent))
		return; // 折叠分支不在屏上，不必恢复
	const int rows = m_filterProxy->rowCount(parent);
	for (int row = 0; row < rows; ++row) {
		const QModelIndex child = m_filterProxy->index(row, 0, parent);
		if (!child.isValid() || !isDirIndex(child))
			continue;
		const QString path = pathForIndex(child);
		if (path.isEmpty() || !tree->isExpanded(child))
			continue;
		paths->append(path);
		collectExpandedDirs(tree, child, false, paths);
	}
}

void FileTreePanel::restoreExpandedDirs() {
	if (!m_view || !m_model || !m_filterProxy)
		return;
	const QString root = currentRootPath();
	if (!m_pendingExpand.isEmpty()) {
		QStringList paths = m_pendingExpand.values();
		// 浅层先展开：父目录没展开时深层 index 还映射不到
		std::sort(paths.begin(), paths.end(), [](const QString &a, const QString &b) {
			return a.count(QLatin1Char('/')) < b.count(QLatin1Char('/'));
		});
		for (const QString &path : paths) {
			if (!root.isEmpty() && !isInsideRoot(root, path)) {
				m_pendingExpand.remove(path); // 切了工作区，旧目录不再恢复
				continue;
			}
			if (!QFileInfo(path).isDir()) {
				m_pendingExpand.remove(path); // 目录已不存在
				continue;
			}
			const QModelIndex source = m_model->index(path);
			const QModelIndex proxy = m_filterProxy->mapFromSource(source);
			if (!proxy.isValid())
				continue; // 还没加载完，等下一次 directoryLoaded
			m_view->expand(proxy);
			m_pendingExpand.remove(path);
		}
	}
	if (m_pendingCurrentPath.isEmpty())
		return;
	if (!QFileInfo::exists(m_pendingCurrentPath)
		|| (!root.isEmpty() && !isInsideRoot(root, m_pendingCurrentPath))) {
		m_pendingCurrentPath.clear();
		return;
	}
	const QModelIndex source = m_model->index(m_pendingCurrentPath);
	const QModelIndex proxy = m_filterProxy->mapFromSource(source);
	if (!proxy.isValid())
		return;
	QAbstractItemView *view = activeView();
	if (view) {
		view->setCurrentIndex(proxy);
		if (view == m_view)
			m_view->scrollTo(proxy);
	}
	m_pendingCurrentPath.clear();
}

void FileTreePanel::maybeAutoReloadOnActivate() {
	if (!isVisible() || currentRootPath().isEmpty())
		return;
	if (!m_lastReload.isValid() || m_lastReload.elapsed() < kAutoReloadIntervalMs)
		return;
	reloadVisibleTree();
}

void FileTreePanel::setBookmarks(const QVector<DirectoryBookmark> &bookmarks) {
	if (bookmarks == m_bookmarks)
		return;
	m_bookmarks = bookmarks;
	// 目录不存在的书签灰显但保留：换机器/NFS 没挂上时不该悄悄吃掉用户的收藏
	QStringList invalid;
	for (const DirectoryBookmark &bookmark : m_bookmarks) {
		if (!QFileInfo(bookmark.path).isDir())
			invalid.append(bookmark.path);
	}
	m_bookmarkStrip->setBookmarks(m_bookmarks);
	m_bookmarkStrip->setInvalid(invalid);
	updateBookmarkStrip();
}

void FileTreePanel::setBookmarkStripPreferred(bool preferred) {
	if (m_bookmarkStripPreferred == preferred)
		return;
	m_bookmarkStripPreferred = preferred;
	updateBookmarkStrip();
}

void FileTreePanel::setBookmarkMaxRows(int rows) {
	const int clamped = qBound(1, rows, 5);
	if (clamped == m_bookmarkMaxRows)
		return;
	m_bookmarkMaxRows = clamped;
	m_bookmarkStrip->setMaxRows(clamped);
}

bool FileTreePanel::bookmarkStripVisible() const {
	return m_bookmarkStrip && m_bookmarkStrip->isVisible();
}

/// 显示规则：芯片条只在「用户想显示」且「有书签」时出现；
/// 空书签时的强制隐藏不写回偏好，加回书签就恢复用户原来的选择。
void FileTreePanel::updateBookmarkStrip() {
	if (!m_bookmarkStrip)
		return;
	m_bookmarkStrip->setMaxRows(m_bookmarkMaxRows);
	m_bookmarkStrip->setVisible(m_bookmarkStripPreferred && !m_bookmarks.isEmpty());
}

void FileTreePanel::installBookmark(const QString &directory) {
	const QString canonical = QFileInfo(directory).canonicalFilePath();
	if (canonical.isEmpty() || !QFileInfo(canonical).isDir()) {
		emit notice(QStringLiteral("目录不存在，未加书签：%1").arg(directory));
		return;
	}
	for (const DirectoryBookmark &bookmark : m_bookmarks) {
		if (bookmark.path == canonical) {
			emit notice(QStringLiteral("该目录已在书签里：%1").arg(canonical));
			return;
		}
	}
	if (m_bookmarks.size() >= 24) {
		emit notice(QStringLiteral("书签最多 24 条，先在芯片条上删掉不用的再加"));
		return;
	}
	DirectoryBookmark bookmark;
	bookmark.name = QFileInfo(canonical).fileName();
	// 默认名取文件夹名；重名时带上父目录限定，避免两颗芯片长得一样
	for (const DirectoryBookmark &other : m_bookmarks) {
		if (other.name != bookmark.name)
			continue;
		bookmark.name = QStringLiteral("%1 (%2)").arg(bookmark.name,
			QFileInfo(QFileInfo(canonical).dir().path()).fileName());
		break;
	}
	bookmark.path = canonical;
	QVector<DirectoryBookmark> next = m_bookmarks;
	next.append(bookmark);
	setBookmarks(next);
	emit bookmarksChanged(next);
	emit notice(QStringLiteral("已加书签：%1").arg(bookmark.name));
}

void FileTreePanel::openBookmark(const QString &path) {
	const QString canonical = QFileInfo(path).canonicalFilePath();
	if (canonical.isEmpty() || !QFileInfo(canonical).isDir()) {
		emit notice(QStringLiteral("书签目录不存在：%1").arg(path));
		return;
	}
	if (m_externalMode) {
		// 外部浏览态：留在外部目录里，「返回项目」照常可用
		QString label;
		for (const DirectoryBookmark &bookmark : m_bookmarks) {
			if (bookmark.path == path)
				label = bookmark.name;
		}
		QString error;
		if (!switchToExternalDirectory(canonical, label, &error))
			emit notice(error);
		return;
	}
	// 工作区内：与右键「打开目录」走同一条信号，由主窗口决定是否切换工作区
	emit openSelectedDirectoryRequested(canonical);
}

void FileTreePanel::renameBookmark(const QString &path) {
	for (int i = 0; i < m_bookmarks.size(); ++i) {
		if (m_bookmarks.at(i).path != path)
			continue;
		NameDialog dialog(m_input, m_builtinInput, QStringLiteral("重命名书签"),
			QStringLiteral("书签名称："), m_bookmarks.at(i).name, this);
		if (dialog.exec() != QDialog::Accepted)
			return;
		const QString name = dialog.value().trimmed();
		if (name.isEmpty() || name == m_bookmarks.at(i).name)
			return;
		QVector<DirectoryBookmark> next = m_bookmarks;
		next[i].name = name;
		setBookmarks(next);
		emit bookmarksChanged(next);
		return;
	}
}

/// 删除不弹确认也不做撤销：书签是可无损重建的东西，弹窗只会变啰嗦。
void FileTreePanel::removeBookmark(const QString &path) {
	for (int i = 0; i < m_bookmarks.size(); ++i) {
		if (m_bookmarks.at(i).path != path)
			continue;
		const QString name = m_bookmarks.at(i).name;
		QVector<DirectoryBookmark> next = m_bookmarks;
		next.removeAt(i);
		setBookmarks(next);
		emit bookmarksChanged(next);
		emit notice(QStringLiteral("已移除书签：%1").arg(name));
		return;
	}
}

void FileTreePanel::reorderBookmark(const QString &path, int toIndex) {
	int from = -1;
	for (int i = 0; i < m_bookmarks.size(); ++i) {
		if (m_bookmarks.at(i).path == path) {
			from = i;
			break;
		}
	}
	if (from < 0 || toIndex < 0 || toIndex >= m_bookmarks.size() || from == toIndex)
		return;
	QVector<DirectoryBookmark> next = m_bookmarks;
	next.move(from, toIndex);
	setBookmarks(next);
	emit bookmarksChanged(next);
}

/// 行数装不下的书签收进「＋N ▾」；芯片是按顺序排的，所以溢出就是尾部 N 条。
void FileTreePanel::showBookmarkOverflowMenu(const QPoint &globalPos) {
	const int hidden = m_bookmarkStrip ? m_bookmarkStrip->hiddenCount() : 0;
	if (hidden <= 0)
		return;
	QMenu menu(this);
	for (int i = m_bookmarks.size() - hidden; i < m_bookmarks.size(); ++i) {
		const DirectoryBookmark &bookmark = m_bookmarks.at(i);
		const bool exists = QFileInfo(bookmark.path).isDir();
		QAction *action = menu.addAction(QStringLiteral("★ %1 — %2")
			.arg(bookmark.name, exists ? bookmark.path
				: QStringLiteral("%1（目录不存在）").arg(bookmark.path)));
		action->setEnabled(exists);
		const QString path = bookmark.path;
		connect(action, &QAction::triggered, this, [this, path] { openBookmark(path); });
	}
	menu.exec(globalPos);
}

void FileTreePanel::setPanelDock(QDockWidget *dock) {
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
}

} // namespace svedit
