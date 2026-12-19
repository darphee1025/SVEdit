// 运行日志视图：来源筛选、时间戳、自动滚动、清空/保存；与 IssuesPanel 共用输出坞。
#pragma once

#include "log/RunLog.h"

#include <QColor>
#include <QSet>
#include <QTextBlock>
#include <QVector>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QDockWidget;
class QLabel;
class QPlainTextEdit;
class QToolButton;

namespace svedit {

class CompactToolButton;
class DockPageTabs;
class PanelMenuButton;

class LogPanel : public QWidget {
	Q_OBJECT

public:
	explicit LogPanel(QWidget *parent = nullptr);

	/// 绑定所在 dock：头行出现「⋯」与固定关闭 ×，dock 标题栏被摘掉。
	void setPanelDock(QDockWidget *dock);

	/// 问题页当前筛选出的事故数，显示在“问题 N”切换按钮上。
	void setIssueCount(int count);

	/// 应用顶部 ⚙ 面板里的偏好（自动滚动 / 同源追加 / 问题高亮底色）。
	void applyPreferences(bool autoScroll, bool appendSameSource,
		const QString &highlightColorId);
	bool autoScrollEnabled() const { return m_autoScrollEnabled; }
	bool appendSameSource() const { return m_appendSameSourceEnabled; }
	QString highlightColorId() const { return m_highlightColorId; }
	QString shellOverride() const;
	/// 设置页/持久化推入的默认 shell（弹层关闭时也保留）。
	void applyShellOverride(const QString &shell);
	QString terminalBackend() const { return m_terminalBackend; }
	/// 设置页/持久化推入的内嵌终端后端（line/ghostty）。
	void applyTerminalBackend(const QString &backend);
	QString terminalOpenMode() const { return m_terminalOpenMode; }
	/// 终端多会话在你输出坞工具栏的显示方式（dropdown/capsules）。
	QString terminalTabsMode() const { return m_terminalTabsMode; }
	void applyTerminalTabsMode(const QString &mode);
	/// 会话标签是否跟随程序设置的标题（OSC 0/2）；默认开。
	/// 设置页/持久化推入的终端打开方式（external/embedded）。
	void applyTerminalOpenMode(const QString &mode);
	int terminalFontSize() const { return m_terminalFontSize; }
	/// 设置页/持久化推入的终端字号（0=跟随界面）。
	void applyTerminalFontSize(int pointSize);
	QString terminalFontFamily() const { return m_terminalFontFamily; }
	/// 设置页/持久化推入的终端字体（空=跟随系统等宽）。
	void applyTerminalFontFamily(const QString &family);
	/// 打开输出坞设置弹层；anchor 为空用日志页自己的 ⚙。
	void showSettingsPopup(QWidget *anchor = nullptr);

	void revealTraceHistory();

	/// 在日志里定位某个问题：先按来源精确筛选，再按消息前缀找原文；
	/// 找不到原文时退到该来源最近一次运行的头行。
	enum class LocateResult { Located, SourceMissing, TextMissing };
	LocateResult locate(const QString &source, const QString &needle);

	/// 主题切换后重建文本颜色。
	void refreshColors();

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

signals:
	void issuesRequested();
	/// 导航/定位失败等需要提示的文案。
	void notice(const QString &text);
	/// ⚙ 面板里的偏好变更；主窗口负责写入设置。
	void preferencesChanged();
	/// 请求切到同一输出坞里的终端页。
	void terminalRequested();
	void runningChanged(bool running);
	/// 点击日志里的“文件:行[:列]”链接；line/column 为 0 基。
	void locationActivated(const QString &file, int line, int column);

private:
	void appendRecord(const LogRecord &record);
	void rebuild();
	void appendFormatted(const LogRecord &record);
	/// 来源下拉：全部/分类 + 每个具体来源（Lint:tool 等）。
	void rebuildSourceFilter();
	void buildSettingsPopup();
	void updateSwatchSelection();
	/// “只保留最新”：同一来源只留最后一次运行；runStarted 时先清旧运行。
	void purgeSource(const QString &source);
	void keepLatestRuns();
	/// 运行时错误/警告行导航；direction 为 +1 下一处、-1 上一处，循环。
	void navigateProblem(int direction);
	void showProblemHighlight(const QTextBlock &block);
	void clearProblemHighlight();
	bool matches(const LogRecord &record) const;
	void updateStatus();
	void updateRunning();
	void saveLog();
	QColor severityColor(const QString &text) const;

	QVector<LogRecord> m_records;
	QSet<QString> m_activeSources;
	QString m_filter = QStringLiteral("all");
	int m_issueCount = 0;
	bool m_runningState = false;
	QDockWidget *m_dock = nullptr;

	DockPageTabs *m_tabs = nullptr;
	QComboBox *m_sourceFilter = nullptr;
	QCheckBox *m_autoScroll = nullptr;          ///< ⚙ 弹层内
	QCheckBox *m_appendSameSource = nullptr;    ///< ⚙ 弹层内（勾选=同源累积）
	QToolButton *m_settingsButton = nullptr;
	QWidget *m_settingsPopup = nullptr;
	QComboBox *m_shellCombo = nullptr;
	QComboBox *m_backendCombo = nullptr;
	QComboBox *m_openModeCombo = nullptr;
	QComboBox *m_tabsModeCombo = nullptr;
	QComboBox *m_fontFamilyCombo = nullptr;
	QComboBox *m_fontSizeCombo = nullptr;
	QVector<QToolButton *> m_swatchButtons;
	bool m_autoScrollEnabled = true;
	bool m_appendSameSourceEnabled = false;
	QString m_highlightColorId = QStringLiteral("mint");
	QString m_shellOverrideValue;
	QString m_terminalBackend = QStringLiteral("ghostty");
	QString m_terminalOpenMode = QStringLiteral("embedded");
	QString m_terminalTabsMode = QStringLiteral("dropdown");
	QString m_terminalFontFamily = QStringLiteral("svedit-bundled-mono");
	int m_terminalFontSize = 13;
	bool m_popupUpdating = false;
	QToolButton *m_prevProblem = nullptr;
	QToolButton *m_nextProblem = nullptr;
	QVector<int> m_problemBlocks;
	/// meta（命令/目录回显）行所在的块号：定位时优先跳过它们。
	QSet<int> m_metaBlocks;
	QLabel *m_runningLabel = nullptr;
	QLabel *m_status = nullptr;
	QPlainTextEdit *m_text = nullptr;
	CompactToolButton *m_clear = nullptr;
	CompactToolButton *m_save = nullptr;
	PanelMenuButton *m_panelMenu = nullptr;
	CompactToolButton *m_close = nullptr;
};

} // namespace svedit
