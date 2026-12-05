// 文件夹对比：按相对路径并排列出两个目录里的文件，标出不同 / 仅左侧 / 仅右侧。只读，不改任何文件。
#pragma once

#include "app/CompareRules.h"
#include "app/Theme.h"
#include "settings/AppSettings.h"

#include <QDateTime>
#include <QDialog>
#include <QHash>
#include <QPersistentModelIndex>
#include <QVector>

class QCheckBox;
class QComboBox;
class QEvent;
class QLabel;
class QLineEdit;
class QPushButton;
class QStandardItemModel;
class QToolButton;
class QTreeView;

namespace svedit {

enum class FolderEntryKind {
	Same,      ///< 两侧都有且内容一致
	Different, ///< 两侧都有但内容不同（文件夹：内部含差异）
	LeftOnly,  ///< 只在左侧存在
	RightOnly, ///< 只在右侧存在
};

class StatusChip;

class FolderCompare : public QDialog {
	Q_OBJECT

public:
	explicit FolderCompare(QWidget *parent = nullptr);
	void setSettings(const AppSettings &settings);
	/// 预填两侧路径；run 为真且两侧都有时立即比较（命令行入口）。
	void setFolders(const QString &left, const QString &right, bool run);
	void setRules(const CompareRules &rules);
	CompareRules rules() const { return m_rules; }
	void setFilter(const QString &text);
	void setRecursive(bool recursive);
	/// 汇总行的开关片：某一类显示 / 隐藏在结果树里。
	void setChipChecked(FolderEntryKind kind, bool checked);

	// 供测试与外部查询（路径都是相对路径，'/' 分隔）。
	void runCompare();
	int fileCount() const { return m_fileCount; }
	int countOf(FolderEntryKind kind) const;
	QString statusOf(const QString &relativePath) const;
	QString diffColumnOf(const QString &relativePath) const;
	/// 左侧 / 右侧数据列的单元格文字（「大小 · 时间」；缺一侧为「—」）。
	QString sideColumnOf(const QString &relativePath, bool left) const;
	bool isRowHidden(const QString &relativePath) const;
	QString summaryText() const;
	/// 与双击结果行同一个动作。
	void activate(const QString &relativePath);

signals:
	/// 双击两侧都有的文件：请主窗口打开文件对比，并带上这里的比较规则。
	void compareFilesRequested(const QString &leftPath, const QString &rightPath,
		const CompareRules &rules);
	/// 双击只在一侧存在的文件：在编辑器里打开它。
	void openFileRequested(const QString &path);
	void locateRequested(const QString &path);

protected:
	/// 窗口管理器改了窗口状态（标题栏双击、快捷键）时按钮文字要跟着变。
	void changeEvent(QEvent *event) override;

private:
	struct Entry {
		QString path;        ///< 相对路径
		QString name;
		bool folder = false;
		FolderEntryKind kind = FolderEntryKind::Same;
		QString leftPath;    ///< 该侧没有则为空
		QString rightPath;
		qint64 leftSize = -1;
		qint64 rightSize = -1;
		QDateTime leftTime;
		QDateTime rightTime;
		/// 文件：未忽略的差异块数（不是文本时为 -1，读不了的符号链接为 -2）；
		/// 文件夹：内部有差异的文件数（不敢跟进去的符号链接目录为 -2）。
		int differences = 0;
		/// 文件夹：内部含「没法比的链接目录」（它们不计入 differences）。
		bool linksInside = false;
		/// 文件夹：内部含只在一侧存在的子目录（同样不计入 differences）。
		bool leftOnlyInside = false;
		bool rightOnlyInside = false;
		bool leftLink = false;  ///< 左侧条目本身是符号链接
		bool rightLink = false;
	};
	int entryIndex(const QString &relativePath) const;
	/// 「差异」列的文字：文件给“N 处”，文件夹给“N 个文件”“含符号链接”或“含单侧目录”。
	static QString diffText(const Entry &entry);
	/// 左侧 / 右侧两列的单元格文字。
	static QString sideCellText(const Entry &entry, bool left);
	/// 按当前字体的实测文字宽度放宽数据列（只放宽、不收窄），避免 Qt5 下中文标签被截断。
	void fitColumns();
	void rebuildTree();
	void applyVisibility();
	void updateSummary();
	void applyTheme();
	/// 「最大化 / 还原」切换：窗口内按钮与标题栏最大化按钮走同一条路。
	void toggleMaximized();
	void updateMaximizeButton();
	void showContextMenu(const QPoint &pos);
	const Entry *entryAt(const QModelIndex &index) const;
	/// force 为假且输入与上一次完整比较完全相同时直接跳过（过滤框回车会重复触发两次）。
	void runCompareImpl(bool force);
	void runCompareIfChanged() { runCompareImpl(false); }

	AppSettings m_settings;
	CompareRules m_rules;
	bool m_updatingUi = false;
	/// 正在比较：进度条期间处理事件会让选项开关再次触发重算，这里挡住重入。
	bool m_running = false;
	/// 上一次完整比较的输入签名（路径 + 过滤 + 递归 + 规则）；空串表示没有可复用的结果。
	QString m_lastSignature;
	QString m_cacheRoots; ///< 结论缓存对应的两侧根目录，换目录时清空
	struct CachedVerdict {
		qint64 leftSize = -1;
		qint64 rightSize = -1;
		QDateTime leftTime;
		QDateTime rightTime;
		FolderEntryKind kind = FolderEntryKind::Same;
		int differences = 0;
	};
	/// 按「两侧路径 + 规则」缓存上一次的结论；大小与时间都没变时直接复用。
	QHash<QString, CachedVerdict> m_verdicts;
	QVector<Entry> m_entries;
	QHash<QString, QPersistentModelIndex> m_rowOf;
	int m_fileCount = 0;
	int m_counts[4] = {0, 0, 0, 0};
	/// 汇总位置的一句话说明（尚未比较的提示 / 路径错误）；空串表示已有结果。
	QString m_message;
	SemanticTier m_messageTier = SemanticTier::Info;
	QStandardItemModel *m_model = nullptr;
	QTreeView *m_tree = nullptr;
	QLineEdit *m_leftPath = nullptr;
	QLineEdit *m_rightPath = nullptr;
	QComboBox *m_filter = nullptr;
	QCheckBox *m_recursive = nullptr;
	QCheckBox *m_ignoreWhitespace = nullptr;
	QComboBox *m_commentMode = nullptr;
	QLabel *m_summaryLead = nullptr;
	QPushButton *m_maximize = nullptr;
	QVector<StatusChip *> m_chips; ///< 下标即 FolderEntryKind
};

} // namespace svedit
