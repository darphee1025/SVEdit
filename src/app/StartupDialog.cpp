#include "app/StartupDialog.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFont>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QSpinBox>

#include <algorithm>
#include <QStyle>
#include <QVBoxLayout>

namespace svedit {

namespace {

constexpr int kMaxShortcuts = 8;

QString lastOpenedText(qint64 ms) {
	if (ms <= 0)
		return QStringLiteral("未知");
	return QDateTime::fromMSecsSinceEpoch(ms)
		.toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

QString shortcutText(const QString &path, bool project) {
	const QFileInfo info(path);
	QString name = info.fileName();
	if (project && name.endsWith(QLatin1String(".svedit-project"), Qt::CaseInsensitive))
		name.chop(QStringLiteral(".svedit-project").size());
	QString directory = QDir::toNativeSeparators(info.absolutePath());
	if (directory.size() > 58)
		directory = QStringLiteral("…") + directory.right(57);
	return QStringLiteral("%1    %2").arg(name, directory);
}

QListWidget *createList(QWidget *parent, const QString &objectName) {
	auto *list = new QListWidget(parent);
	list->setObjectName(objectName);
	list->setSelectionMode(QAbstractItemView::SingleSelection);
	list->setAlternatingRowColors(true);
	list->setMinimumHeight(200);
	list->setUniformItemSizes(true);
	list->setTextElideMode(Qt::ElideRight);
	list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	return list;
}

void addEmptyItem(QListWidget *list, const QString &text) {
	auto *item = new QListWidgetItem(text, list);
	item->setFlags(Qt::NoItemFlags);
}

} // namespace

StartupDialog::StartupDialog(const QVector<ProjectHistoryEntry> &recentProjects,
	const QVector<RecentFileEntry> &recentFiles, int sessionFileCount,
	int projectRestoreFileLimit, QWidget *parent)
	: QDialog(parent) {
	setObjectName(QStringLiteral("startupDialog"));
	setWindowTitle(QStringLiteral("SVEdit — 开始"));
	setModal(true);
	setSizeGripEnabled(true);
	// 顶层对话框在部分平台会重新套用系统深色主题，显式跟随主窗口的当前主题。
	if (parent) {
		setPalette(parent->palette());
		setFont(parent->font());
	}
	// 部分桌面主题只给顶层窗口套用 palette，分组框/按钮仍按系统深色绘制；
	// 用颜色角色显式绑定，保证浅色主题下不会出现黑底黑字。
	setStyleSheet(QStringLiteral(
		"QDialog, QGroupBox { background: palette(window); color: palette(window-text); }"
		"QLabel { background: transparent; color: palette(window-text); }"
		"QPushButton { background: palette(button); color: palette(button-text);"
		" border: 1px solid palette(mid); border-radius: 4px; padding: 5px 12px; }"
		"QPushButton:hover { background: palette(midlight); }"
		"QPushButton:default { border: 1px solid palette(highlight); }"
		"QListWidget { background: palette(base); color: palette(text);"
		" border: 1px solid palette(mid); }"));

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(20, 18, 20, 14);
	layout->setSpacing(12);

	auto *title = new QLabel(QStringLiteral("SVEdit"), this);
	QFont titleFont = title->font();
	titleFont.setPointSizeF(titleFont.pointSizeF() + 8);
	titleFont.setBold(true);
	title->setFont(titleFont);
	layout->addWidget(title);
	auto *tagline = new QLabel(QStringLiteral("RTL 设计与验证工作台"), this);
	tagline->setObjectName(QStringLiteral("startupTagline"));
	layout->addWidget(tagline);

	auto *subtitleRow = new QHBoxLayout();
	subtitleRow->setSpacing(8);
	auto *subtitle = new QLabel(
		QStringLiteral("打开最近的项目、文件"),
		this);
	subtitle->setWordWrap(true);
	subtitle->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
	subtitleRow->addWidget(subtitle, 1);
	auto *restoreLabel = new QLabel(QStringLiteral("打开项目时恢复："), this);
	restoreLabel->setFont(subtitle->font());
	m_restoreLimit = new QSpinBox(this);
	m_restoreLimit->setObjectName(QStringLiteral("startupRestoreFileLimit"));
	m_restoreLimit->setFont(subtitle->font());
	m_restoreLimit->setRange(0, 20);
	m_restoreLimit->setValue(std::clamp(projectRestoreFileLimit, 0, 20));
	m_restoreLimit->setToolTip(QStringLiteral(
		"打开项目时询问恢复的最近文件数；0 = 不恢复文件。"));
	m_restoreLimit->setButtonSymbols(QAbstractSpinBox::UpDownArrows);
	m_restoreLimit->setAlignment(Qt::AlignHCenter);
	// 不写死高度：Qt6 的大字号下固定高度会把数字裁掉。显式给出文字色与底色，
	// 避免系统深色样式把数字画成和底色一样（只剩上下箭头）。
	const QFontMetrics limitMetrics(m_restoreLimit->font());
	// 最大 20：按两位数字算宽度，左右只留 2px，避免“17 两边一大片空白还被裁”。
	m_restoreLimit->setFixedHeight(limitMetrics.height() + 10);
	m_restoreLimit->setFixedWidth(
		limitMetrics.horizontalAdvance(QStringLiteral("20")) + 56);
	m_restoreLimit->setStyleSheet(QStringLiteral(
		"QSpinBox { background: palette(base); color: palette(text);"
		" border: 1px solid palette(mid); border-radius: 3px; }"
		"QSpinBox::up-button, QSpinBox::down-button { width: 14px; }"));
	subtitleRow->addWidget(restoreLabel);
	subtitleRow->addWidget(m_restoreLimit);
	layout->addLayout(subtitleRow);

	auto *columns = new QHBoxLayout();
	columns->setSpacing(12);

	auto *projectBox = new QGroupBox(QStringLiteral("项目"), this);
	auto *projectLayout = new QVBoxLayout(projectBox);
	m_projectList = createList(projectBox, QStringLiteral("startupProjectList"));
	m_projectList->setToolTip(QStringLiteral("最近打开的项目；双击直接打开"));
	projectLayout->addWidget(m_projectList, 1);
	auto *projectButtons = new QHBoxLayout();
	projectButtons->setSpacing(6);
	m_openProject = new QPushButton(QStringLiteral("新建项目…"), projectBox);
	m_openProject->setObjectName(QStringLiteral("startupNewProjectButton"));
	m_openProject->setToolTip(QStringLiteral("创建新的 .svedit-project"));
	projectButtons->addWidget(m_openProject);
	m_browseProject = new QPushButton(QStringLiteral("打开其他项目…"), projectBox);
	m_browseProject->setObjectName(QStringLiteral("startupOpenProjectButton"));
	m_browseProject->setToolTip(QStringLiteral("选择一个不在最近列表中的 .svedit-project 或 .f"));
	projectButtons->addWidget(m_browseProject);
	projectLayout->addLayout(projectButtons);
	columns->addWidget(projectBox, 1);

	auto *fileBox = new QGroupBox(QStringLiteral("文件"), this);
	auto *fileLayout = new QVBoxLayout(fileBox);
	m_fileList = createList(fileBox, QStringLiteral("startupFileList"));
	m_fileList->setToolTip(QStringLiteral("最近打开的文件；双击直接打开"));
	fileLayout->addWidget(m_fileList, 1);
	m_openFile = new QPushButton(QStringLiteral("打开文件…"), fileBox);
	m_openFile->setObjectName(QStringLiteral("startupOpenFileButton"));
	fileLayout->addWidget(m_openFile);
	columns->addWidget(fileBox, 1);

	layout->addLayout(columns, 1);

	// 提示单独一行：与按钮挤在同一行时，Qt5 的字体度量会把提示折成三行，
	// 反过来压缩列表高度（CentOS 7 实测）。
	auto *hint = new QLabel(QStringLiteral("双击最近条目直接打开；Esc 进入空白编辑器"), this);
	hint->setWordWrap(true);
	layout->addWidget(hint);

	auto *bottom = new QHBoxLayout();
	bottom->setSpacing(10);
	if (sessionFileCount > 0) {
		m_resumeButton = new QPushButton(
			QStringLiteral("恢复上次会话（%1 个文件）").arg(sessionFileCount), this);
		m_resumeButton->setObjectName(QStringLiteral("startupResumeButton"));
		m_resumeButton->setToolTip(QStringLiteral("重新打开上次退出时的文件与光标位置"));
		bottom->addWidget(m_resumeButton);
	}
	bottom->addStretch(1);
	m_blankButton = new QPushButton(QStringLiteral("空白编辑器"), this);
	m_blankButton->setObjectName(QStringLiteral("startupBlankButton"));
	m_blankButton->setDefault(true);
	m_blankButton->setToolTip(QStringLiteral("不打开项目或文件，直接开始编辑"));
	bottom->addWidget(m_blankButton);
	layout->addLayout(bottom);

	populateProjects(recentProjects);
	populateFiles(recentFiles);
	// Qt5/CentOS 7 的字体度量会让内容最小高度超过 520：显式让布局约束窗口最小尺寸，
	// 避免列表被按钮压住或内容被裁切。
	layout->setSizeConstraint(QLayout::SetMinimumSize);
	resize(880, 600);

	connect(m_openProject, &QPushButton::clicked, this,
		[this] { choose(Choice::NewProject); });
	connect(m_browseProject, &QPushButton::clicked, this,
		[this] { choose(Choice::Project); });
	connect(m_openFile, &QPushButton::clicked, this,
		[this] { choose(Choice::File); });
	connect(m_blankButton, &QPushButton::clicked, this, &QDialog::reject);
	if (m_resumeButton) {
		connect(m_resumeButton, &QPushButton::clicked, this,
			[this] { choose(Choice::ResumeSession); });
	}
	connect(m_projectList, &QListWidget::itemActivated, this,
		[this](QListWidgetItem *) { openListSelection(m_projectList, Choice::Project); });
	connect(m_projectList, &QListWidget::itemDoubleClicked, this,
		[this](QListWidgetItem *) { openListSelection(m_projectList, Choice::Project); });
	connect(m_fileList, &QListWidget::itemActivated, this,
		[this](QListWidgetItem *) { openListSelection(m_fileList, Choice::File); });
	connect(m_fileList, &QListWidget::itemDoubleClicked, this,
		[this](QListWidgetItem *) { openListSelection(m_fileList, Choice::File); });

	const bool hasProject = m_projectList->count() > 0
		&& (m_projectList->item(0)->flags() & Qt::ItemIsEnabled);
	const bool hasFile = m_fileList->count() > 0
		&& (m_fileList->item(0)->flags() & Qt::ItemIsEnabled);
	if (hasProject) {
		m_projectList->setCurrentRow(0);
		m_projectList->setFocus();
	} else if (hasFile) {
		m_fileList->setCurrentRow(0);
		m_fileList->setFocus();
	} else {
		m_blankButton->setFocus();
	}
}

void StartupDialog::populateProjects(const QVector<ProjectHistoryEntry> &entries) {
	const QVector<ProjectHistoryEntry> sorted = project::sanitizeRecentProjects(entries, 50);
	int shown = 0;
	for (const ProjectHistoryEntry &entry : sorted) {
		if (shown >= kMaxShortcuts)
			break;
		if (!QFileInfo(entry.path).isFile())
			continue;
		auto *item = new QListWidgetItem(shortcutText(entry.path, true), m_projectList);
		item->setData(Qt::UserRole, entry.path);
		item->setIcon(style()->standardIcon(entry.kind == QLatin1String("filelist")
			? QStyle::SP_FileIcon : QStyle::SP_DirIcon));
		QString tooltip = entry.path;
		tooltip += QStringLiteral("\n最近打开：%1").arg(lastOpenedText(entry.lastOpenedMs));
		tooltip += entry.kind == QLatin1String("filelist")
			? QStringLiteral("\n类型：文件列表（.f）")
			: QStringLiteral("\n类型：SVEdit 项目");
		item->setToolTip(tooltip);
		++shown;
	}
	if (shown == 0)
		addEmptyItem(m_projectList, QStringLiteral("暂无最近项目"));
}

void StartupDialog::populateFiles(const QVector<RecentFileEntry> &entries) {
	const QVector<RecentFileEntry> sorted = recent_files::existingRecentFiles(entries,
		kMaxShortcuts);
	for (const RecentFileEntry &entry : sorted) {
		auto *item = new QListWidgetItem(shortcutText(entry.path, false), m_fileList);
		item->setData(Qt::UserRole, entry.path);
		item->setIcon(style()->standardIcon(QStyle::SP_FileIcon));
		item->setToolTip(QStringLiteral("%1\n最近打开：%2")
			.arg(entry.path, lastOpenedText(entry.lastOpenedMs)));
	}
	if (sorted.isEmpty())
		addEmptyItem(m_fileList, QStringLiteral("暂无最近文件"));
}

void StartupDialog::openListSelection(QListWidget *list, Choice choice) {
	if (!list)
		return;
	const QListWidgetItem *item = list->currentItem();
	if (!item)
		return;
	const QString path = item->data(Qt::UserRole).toString();
	if (!path.isEmpty())
		choose(choice, path);
}

void StartupDialog::choose(Choice choice, const QString &path) {
	m_choice = choice;
	m_path = path;
	accept();
}

int StartupDialog::projectRestoreFileLimit() const
{
	return m_restoreLimit ? m_restoreLimit->value() : 8;
}

} // namespace svedit
