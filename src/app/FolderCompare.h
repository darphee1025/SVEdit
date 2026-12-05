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
class QLabel;
class QLineEdit;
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
		/// 文件：未忽略的差异块数（不是文本时为 -1）；文件夹：内部有差异的文件数。
		int differences = 0;
	};
	int entryIndex(const QString &relativePath) const;
	/// 「差异」列的文字：文件给“N 处”，文件夹给“N 个文件”。
	static QString diffText(const Entry &entry);
	void rebuildTree();
	void applyVisibility();
	void updateSummary();
	void applyTheme();
	void showContextMenu(const QPoint &pos);
	const Entry *entryAt(const QModelIndex &index) const;

	AppSettings m_settings;
	CompareRules m_rules;
	bool m_updatingUi = false;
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
	QVector<StatusChip *> m_chips; ///< 下标即 FolderEntryKind
};

} // namespace svedit
