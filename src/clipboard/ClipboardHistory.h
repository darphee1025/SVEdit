// 剪贴板历史：最近区 FIFO + 固定区（置顶、不参与淘汰），固定项可跨会话保留。
#pragma once

#include <QDateTime>
#include <QString>
#include <QVector>

namespace svedit::clipboard {

struct Entry {
	QString text;
	QString file;   ///< 在 SVEdit 编辑器内复制时的来源文件；外部复制为空
	int line = -1;  ///< 0 基行号；-1 表示无
	QDateTime time;
	bool pinned = false;
	bool truncated = false; ///< 超出单项上限，只保留了前缀
};

class ClipboardHistory {
public:
	static constexpr int kMaxRecent = 50;
	static constexpr int kMaxPinned = 20;
	static constexpr int kMaxItemBytes = 256 * 1024;
	/// 固定项落盘时单条上限（超出只存前缀）。
	static constexpr int kMaxPinnedStoreBytes = 64 * 1024;
	/// 固定项落盘文件总上限。
	static constexpr int kMaxStoreBytes = 1024 * 1024;

	explicit ClipboardHistory(QString storePath = defaultStorePath());

	/// SVEDIT_STATE_DIR/clipboard-pins.json；未设置时用 AppConfigLocation。
	static QString defaultStorePath();

	/// 固定项在前（按固定先后），其后是最近区（新 → 旧）。
	const QVector<Entry> &entries() const { return m_entries; }
	/// 按文本包含过滤后的（历史下标）列表，固定项仍在前。
	QVector<int> filtered(const QString &needle) const;
	int pinnedCount() const;
	int recentCount() const;

	/// 读取固定项；文件不存在/损坏时保留空表并记录 lastError()。
	void load();
	/// 原子写固定项（QSaveFile）。没有固定项时删除文件。
	bool save();
	QString lastError() const { return m_lastError; }
	QString storePath() const { return m_storePath; }

	/// 新增一条：同文本去重（保留固定标记；新调用没带来源时沿用旧来源），
	/// 最近区超过 kMaxRecent 淘汰最旧未固定条目。
	/// 返回新增/移动后该条目的下标。
	int addText(const QString &text, const QString &file = {}, int line = -1);
	/// 固定/取消固定；固定已满（kMaxPinned）时返回 false。
	bool setPinned(int index, bool pinned);
	void remove(int index);
	/// 只清最近区，固定项保留。
	void clearRecent();

	/// 单测直接替换（不落盘、不规范化）。
	void setEntriesForTest(const QVector<Entry> &entries) { m_entries = entries; }

private:
	void normalize(); ///< 固定在前、最近在后；最近区按时间新→旧；超限淘汰
	int recentLimit() const { return kMaxRecent; }

	QVector<Entry> m_entries;
	QString m_storePath;
	QString m_lastError;
};

} // namespace svedit::clipboard
