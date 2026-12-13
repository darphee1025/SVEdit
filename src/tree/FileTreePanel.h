// 文件树面板（目标计划 R01）：目录展开、新建文件/文件夹、重命名、外部变化自动刷新。
// 所有文件系统操作都限制在工作区根目录内：既比较 canonical 路径（挡软链接逃逸），
// 也拒绝含路径分隔符或 .. 的名字。删除为直接删除，界面只确认一次。
#pragma once

#include "perforce/P4OpenedScanner.h"
#include "perforce/P4StatusScanner.h"
#include "perforce/Perforce.h"
#include "settings/AppSettings.h"

#include <QColor>
#include <QDir>
#include <QElapsedTimer>
#include <QHash>
#include <QMap>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QWidget>

class QDockWidget;
class QAbstractItemView;
class QEvent;
class QFileSystemModel;
class QLabel;
class QListView;
class QMenu;
class QModelIndex;
class QSortFilterProxyModel;
class QStackedWidget;
class QStandardItemModel;
class QTimer;
class QToolButton;
class QTreeView;

namespace svedit {

class PanelMenuButton;
class BookmarkStrip;

class TextInputController;
class TextInputEdit;
class FileBadgeDelegate;

class FileTreePanel : public QWidget {
	Q_OBJECT

public:
	explicit FileTreePanel(QWidget *parent = nullptr);
	/// 绑定所在 dock：头行末尾出现「⋯」面板菜单，dock 的标题栏被摘掉。
	/// 传 nullptr（例如大纲嵌入项目层次时）按钮隐藏。
	void setPanelDock(QDockWidget *dock);

	/// 设置工作区根目录；不是目录或无法规范化时返回 false 并保持原状。
	bool setRootDirectory(const QString &directory);
	QString rootDirectory() const { return m_root; }

	/// 临时把文件树切到工作区外的目录（如模板目录），不改变项目/搜索根；
	/// 顶部显示“返回项目”，调用 switchToWorkspace() 恢复原工作区。
	bool switchToExternalDirectory(const QString &directory, const QString &label,
		QString *error = nullptr);
	bool externalMode() const { return m_externalMode; }

	/// 由主窗口同步：这些路径正在标签里打开，重命名要拒绝（否则文档指向消失的文件）。
	void setOpenFiles(const QStringList &paths);
	/// 当前是否有项目；有项目时右键菜单才显示“添加到 svedit-project”。
	void setProjectAvailable(bool available);

	/// 名称输入框与搜索框共用同一套输入路由（目标计划 5.3：自有名称输入框也要覆盖）。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

	/// 测试与键盘操作用：激活当前项。目录不触发 fileActivated。
	void activateCurrent();
	/// 在树中定位并展开到指定文件；成功返回 true。
	void revealDocument(const QString &path);
	bool selectPath(const QString &path);
	/// 供测试/状态查询：当前选中的文件或目录路径。
	QString selectedPath() const { return currentTargetPath(); }
	/// 工作区前进/后退按钮可用状态由主窗口同步。
	void setHistoryNavigationEnabled(bool back, bool forward);

	/// 重新枚举工作目录：换一个新的 QFileSystemModel 重读屏上所有层级
	/// （setRootPath 只重读当前根，已展开子目录会留在旧缓存里）。
	void refresh();

	/// 后缀->语言映射，用于图标右下角徽标；空表示使用内置映射。
	void setLanguageSuffixes(const QMap<QString, QString> &suffixes);
	/// Perforce 映射与是否在图标右上角显示状态点缀。
	void setP4Settings(const QVector<P4Client> &clients, bool showBadges);
	/// 由 P4 状态查询/演示数据填充；键为文件绝对路径。
	void setP4StatusMap(const QHash<QString, p4::FileStatus> &statuses);
	/// 重新查询 P4 状态（提交/签出后由主窗口调用）。
	void refreshP4Status();
	p4::FileStatus p4StatusForPath(const QString &path) const;

	/// 仅显示 P4 已签出（edit/add/conflict）文件；按钮与测试共用。
	void setP4FilterActive(bool active);
	bool p4FilterActive() const { return m_p4FilterActive; }
	int p4OpenedCount() const { return m_p4OpenedCount; }
	int p4ChangelistCount() const { return m_p4ChangelistCount; }
	/// 测试/离线渲染用：直接注入 p4 opened 快照（不启动 p4）。
	void setP4OpenedSnapshot(const p4::OpenedSnapshot &snapshot);
	/// 右键提交目标：分组/子项/空白处分别解析为 changelist 与待预选 depot 路径。
	bool p4SubmitTargetForIndex(const QModelIndex &index, QStringList *depotPaths,
		QString *change) const;
	/// 折叠全部目录（筛选行右侧「折叠」）。
	void collapseAllDirectories();
	/// 有筛选时展开到命中；无筛选时只展开两层（工作区根的子目录展开、孙代可见），
	/// 大工程不至于一次把整棵树拉满。
	void expandAllDirectories();

	/// 文件树列表 / 图标网格模式；P4 分组视图始终使用树。
	void setIconMode(bool icon);
	bool iconMode() const { return m_iconMode; }
	/// 列表视图隐藏的列：`size` / `modified`。名称列不可隐藏，类型列本来就常隐。
	/// 只在普通文件树模型上生效；P4 分组视图的列由面板宽度自动收放。
	void setHiddenColumns(const QStringList &columns);
	QStringList hiddenColumns() const { return m_hiddenColumns; }

	/// 目录书签：芯片条与头行「书签 ▾」共用这一份数据，由主窗口从设置里推进来。
	void setBookmarks(const QVector<DirectoryBookmark> &bookmarks);
	QVector<DirectoryBookmark> bookmarks() const { return m_bookmarks; }
	/// 芯片条是否显示（用户偏好）。没有书签时仍会强制隐藏，见 bookmarkStripVisible()。
	void setBookmarkStripPreferred(bool preferred);
	bool bookmarkStripPreferred() const { return m_bookmarkStripPreferred; }
	/// 芯片条行数上限 1–5；实际行数由内容决定。
	void setBookmarkMaxRows(int rows);
	int bookmarkMaxRows() const { return m_bookmarkMaxRows; }
	/// 供测试：芯片条当前是否真的显示出来。
	bool bookmarkStripVisible() const;
	/// 是否在文件树中显示隐藏文件（点文件）。
	void setShowHidden(bool show);
	bool showHidden() const { return m_showHidden; }

	/// 回收站视图：显示当前用户主目录回收站；可清空或返回工作区。
	bool switchToTrash(QString *error = nullptr);
	void switchToWorkspace();
	bool clearTrash(QString *error = nullptr);
	bool trashMode() const { return m_trashMode; }
	int trashItemCount() const;

	/// 文件大小显示：按 1024 进制简写为 B/K/M/G/T，例如 1536 -> "1.5 K"。
	static QString formatFileSize(qint64 bytes);

	/// P4 角标底色：只有 Clean（服务器最新且未签出）使用绿色，其余状态不得使用绿色。
	static QColor p4BadgeColor(p4::FileStatus status);

	/// 文件系统操作（不含 UI）：校验 + 执行，失败时 error 给出可读原因。
	/// 拆出来是为了能直接测越界/覆盖/已打开等规则，不必驱动模态对话框。
	bool createFileNamed(const QString &directory, const QString &name, QString *error,
		const QString &content = QString());
	bool createDirectoryNamed(const QString &directory, const QString &name, QString *error);
	bool renameTo(const QString &oldPath, const QString &newName, QString *error);
	/// 在工作区内移动文件或目录；不覆盖目标、不移动打开中的文件/P4 管理文件。
	bool moveEntryTo(const QString &sourcePath, const QString &targetDirectory, QString *error);
	/// 直接删除文件/目录；拒绝工作区根、工作区外、标签中已打开的文件/目录以及 P4 管理文件。
	bool deletePath(const QString &path, QString *error);
	/// 批量删除（多选）：逐个走同一套校验，失败项写入 *failedPaths 并继续删其余项，
	/// 全部处理完只重读一次目录。返回成功删除的数量。
	int deletePaths(const QStringList &paths, QStringList *failedPaths, QString *firstError);
	/// 把文件/目录复制到工作区内目录；目标已存在时不覆盖，目录递归复制。
	bool copyEntryTo(const QString &sourcePath, const QString &targetDirectory, QString *error);
	/// 粘贴系统剪贴板中的本地文件 URL 到工作区内目录。
	bool pasteFromClipboard(const QString &targetDirectory, QString *error);

	// 供主窗口/测试复用的越界判定：path 必须位于 root 之内（允许 root 本身）。
	static bool isInsideRoot(const QString &root, const QString &path);

signals:
	void fileActivated(const QString &path);
	/// 请求把工作目录切到当前目录的上一级。
	void upRequested();
	void backRequested();
	void forwardRequested();
	/// 用户点“打开”且没有选中目录：由主窗口弹目录选择并统一改工作区。
	void openFolderRequested();
	/// 文件树选中了目录时点“打开目录…”：直接切换工作区到该目录。
	void openSelectedDirectoryRequested(const QString &path);
	/// P4 edit/add/delete/revert 等改变了文件状态，主窗口需刷新只读/路径条。
	void p4StateChanged();
	/// 请求主窗口用统一 CompareView 比较服务器最新版与工作区。
	/// 同步到最新版；force=true 时要求强制覆盖工作区。
	void p4SyncRequested(const QString &path, bool force);
	/// 文件树多选对比：paths 为两个选中文件。
	void compareFilesRequested(const QStringList &paths);
	/// 用选中的文件与当前激活文档对比（激活文档可为未保存内容）。
	void compareWithActiveFileRequested(const QString &path);
	/// 请求主窗口打开文件夹对比：选中两个文件夹时直接比，单个文件夹时由用户再选另一侧。
	void compareFoldersRequested(const QStringList &paths);
	void compareFolderWithOtherRequested(const QString &path);
	/// 同步到指定版本/CL（对话框由主窗口负责）。
	void p4SyncRevisionRequested(const QString &path);
	/// 用外部 gvim 打开文件。
	void gvimRequested(const QString &path);
	void p4DiffRequested(const QString &path);
	/// 请求主窗口打开 Perforce 版本历史。
	void p4HistoryRequested(const QString &path);
	/// P4 分组模式右键提交：change 为 "default" 或编号；paths 为待预选的 depot 文件。
	void p4SubmitRequested(const QStringList &depotPaths, const QString &change);
	void addToProjectRequested(const QString &path);
	/// 在指定目录打开系统终端。
	void terminalRequested(const QString &directory);
	/// 进入/离开回收站视图；主窗口据此更新返回箭头与路径状态。
	void trashModeChanged(bool trash);
	void externalModeChanged(bool external);
	void iconModeChanged(bool icon);
	/// 表头右键菜单改过列显隐；主窗口据此写回设置并保存。
	void columnVisibilityChanged(const QStringList &hidden);
	/// 书签增删改排序后回写设置。
	void bookmarksChanged(const QVector<DirectoryBookmark> &bookmarks);
	void bookmarkStripPreferredChanged(bool preferred);
	void bookmarkMaxRowsChanged(int rows);
	void notice(const QString &message);

protected:
	void resizeEvent(QResizeEvent *event) override;
	void showEvent(QShowEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	PanelMenuButton *m_panelMenu = nullptr;
	void rebuild(const QString &directory);
	void updateRootLabel();
	void applyFileFilter();
	QDir::Filters fileFilterFlags() const;
	/// 新建一个只读 rootPath 的 QFileSystemModel 顶掉旧的（旧的下一次事件循环销毁）。
	void installModel(const QString &rootPath);
	void onDirectoryLoaded(const QString &path);
	/// 用新模型替换 m_model 并把视图指回去；同时恢复展开目录与当前项。
	void reloadVisibleTree();
	/// 视图里当前处于展开状态的目录路径（只走看得见的分支）。
	QStringList expandedDirPaths() const;
	void collectExpandedDirs(QTreeView *tree, const QModelIndex &parent, bool rootLevel,
		QStringList *paths) const;
	/// 目录逐个加载完成后补齐待恢复的展开项；没补齐的留到下一次回调。
	void restoreExpandedDirs();
	/// 窗口重新激活时的静默重读：距上次重读不足节流窗口就跳过。
	void maybeAutoReloadOnActivate();
	void showContextMenu(QAbstractItemView *view, const QPoint &pos);
	/// 表头右键：勾选「大小 / 修改时间」控制列显隐；名称列锁定不可隐藏。
	void showColumnHeaderMenu(const QPoint &pos);
	/// 书签动作（芯片条与头行「书签 ▾」都走这里）
	void installBookmark(const QString &directory);
	void openBookmark(const QString &path);
	void renameBookmark(const QString &path);
	void removeBookmark(const QString &path);
	void reorderBookmark(const QString &path, int toIndex);
	void updateBookmarkStrip();
	void showBookmarkOverflowMenu(const QPoint &globalPos);
	BookmarkStrip *m_bookmarkStrip = nullptr;
	QToolButton *m_bookmarkMenuButton = nullptr;
	QVector<DirectoryBookmark> m_bookmarks;
	bool m_bookmarkStripPreferred = true;
	int m_bookmarkMaxRows = 1;
	QAbstractItemView *activeView() const;
	QModelIndex activeIndex() const;
	void addP4Actions(QMenu *menu, const QString &path, const QStringList &selectedFiles = {},
		bool flat = false);
	void showP4ContextMenu(QAbstractItemView *view, const QModelIndex &index,
		const QString &targetPath, const QPoint &pos);
	p4::FileStatus effectiveP4Status(const QString &path) const;
	void runP4Action(const QString &action, const QString &path);
	/// p4 add 支持整份文件选择；按 client 分组后每条命令带全部绝对路径。
	void runP4Add(const QStringList &paths);
	p4::FileStatus statusForPath(const QString &path) const;
	void createFile();
	void createDirectory();
	/// 校验并删除单个目标，不触发重读（批量删除只在结束时重读一次）。
	bool removePathOnce(const QString &path, QString *error);
	void renameCurrent();
	void moveCurrent();
	void showProperties(const QString &path);
	QString currentTargetPath() const;
	QString targetDirectoryFor(const QModelIndex &index) const;
	/// 整份选中项的路径（保序去重）；右键菜单与键盘共用，避免动作只落在"右键那一项"上。
	QStringList selectionPaths(QAbstractItemView *view) const;
	/// 可删除的选中项：剔除工作区根与已消失的项，多项时按名称排序保持稳定顺序。
	QStringList deletablePaths(QAbstractItemView *view, const QModelIndex &preferred) const;
	/// 树/图标视图上的 Del、Ctrl+C、Ctrl+V；只处理投递到视图本身的按键，
	/// 因此不会抢编辑器或筛选框的同名快捷键。返回 true 表示已消费。
	bool handleTreeKeyPress(QAbstractItemView *view, QKeyEvent *key);
	void copyPathsToClipboard(const QStringList &paths);
	void pasteIntoDirectory(const QString &directory);
	void confirmAndDeletePaths(const QStringList &targets);
	bool validateName(const QString &name, const QString &what);
	QString elidedRoot() const;
	void refreshP4Statuses();
	void refreshP4FilterModel();
	void refreshP4Opened();
	void rebuildP4Groups();
	/// 重建会清空模型，视图里的展开位/当前项/滚动位置随之丢失：重建前记下来、
	/// 重建后按 change 编号还原，用户手动展开的 changelist 不会因为一次刷新被折叠。
	void captureP4GroupState();
	void applyP4GroupState();
	void showOpenedModel(bool show);
	void configureFileTreeColumns();
	void configureP4Columns(const QVector<int> &widths = {});
	void fitFileColumnsToViewport();
	void fitP4ColumnsToViewport();
	void updateP4FilterButton();
	void applyViewRoot();
	QString currentRootPath() const;
	QString trashDirectory(const QString &subdir) const;
	bool clearDirectoryContents(const QString &path, QString *error);
	QModelIndex sourceIndexFor(const QModelIndex &proxyIndex) const;
	QString pathForIndex(const QModelIndex &proxyIndex) const;
	bool isDirIndex(const QModelIndex &proxyIndex) const;

	TextInputController *m_input = nullptr;
	bool m_builtinInput = false;
	QFileSystemModel *m_model = nullptr;
	QSortFilterProxyModel *m_filterProxy = nullptr;
	QStandardItemModel *m_openedModel = nullptr;
	QStackedWidget *m_viewStack = nullptr;
	QTreeView *m_view = nullptr;
	QListView *m_iconView = nullptr;
	QToolButton *m_viewModeButton = nullptr;
	FileBadgeDelegate *m_delegate = nullptr;
	QLabel *m_rootLabel = nullptr;
	QToolButton *m_historyBack = nullptr;
	QToolButton *m_historyForward = nullptr;
	QToolButton *m_p4FilterButton = nullptr;
	QToolButton *m_collapseButton = nullptr;
	QToolButton *m_expandButton = nullptr;
	QToolButton *m_externalBack = nullptr;
	TextInputEdit *m_quickFilter = nullptr;
	QString m_root;
	/// 有筛选时命中链可能要跨多级懒加载：按轮补走 expandAll（有界）。
	void scheduleFilterExpansionRetry(int remaining);
	/// 无筛选「展开两层」遇到目录懒加载：pending 深度在 directoryLoaded 后补走，
	/// 静默 400 ms 后作废，避免以后新出现的目录被无故展开。
	int m_expandDepthPending = -1;
	QTimer *m_expandTimer = nullptr;
	QSet<QString> m_openFiles;
	QHash<QString, p4::FileStatus> m_p4Statuses;
	p4::StatusScanner *m_p4Scanner = nullptr;
	p4::OpenedScanner *m_openedScanner = nullptr;
	p4::OpenedSnapshot m_openedSnapshot;
	QString m_lastP4Error;
	QString m_lastOpenedError;
	QVector<P4Client> m_p4Clients;
	bool m_showP4Badges = false;
	bool m_projectAvailable = false;
	bool m_iconMode = false;
	/// 列表视图隐藏的列（`size` / `modified`），由表头右键菜单改并回写设置。
	QStringList m_hiddenColumns;
	bool m_showHidden = false;
	bool m_trashMode = false;
	bool m_externalMode = false;
	bool m_p4FilterActive = false;
	bool m_openedLoading = false;
	QString m_savedRoot;      ///< 进入外部目录前的项目工作区
	QString m_externalLabel;  ///< 外部目录的显示名（如“模板目录”）
	QSet<QString> m_pendingExpand;   ///< 重建模型后待恢复的已展开目录
	QString m_pendingCurrentPath;    ///< 重建模型后待恢复的当前项
	QElapsedTimer m_lastReload;      ///< 上次重读时刻，用于激活自动重读的节流
	QPointer<QWidget> m_activateWindow; ///< 已挂激活监听的顶层窗口（停靠/浮动会换）
	int m_p4OpenedCount = 0;
	int m_p4ChangelistCount = 0;
	QVector<int> m_fileColumnWidths; ///< 切到 P4 分组视图前的普通树列宽
	QVector<int> m_p4ColumnWidths;   ///< P4 分组视图列宽，刷新分组时保留
	/// P4 分组视图的展开状态（按 change 编号记），跨重建保留；首次填充前未知。
	QSet<QString> m_p4ExpandedChanges;
	bool m_p4ExpansionKnown = false;
	QString m_p4CurrentChange;  ///< 重建前当前项所在 change（空表示无当前项）
	QString m_p4CurrentDepot;   ///< 重建前当前项的 depot 路径（当前项是分组行时为空）
	int m_p4ScrollValue = 0;    ///< 重建前竖直滚动位置
};

} // namespace svedit
