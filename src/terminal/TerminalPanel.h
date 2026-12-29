// 内嵌终端：输出坞的第三个页面（问题/日志/终端）。
// 后端用 forkpty 起一个交互 shell，QSocketNotifier 读 master，前端是最小行式终端：
// 支持 SGR 前景色、回车覆盖、\b、EL(K)/ED(J) 与 C/D/G/H/P/X 光标操作；未换行的当前行
// （提示符、正在输入的回显）作为“活动行”实时重绘。不做多行光标定位与全屏 curses。
#pragma once

#include "app/Theme.h"
#include "terminal/TerminalPath.h"

#include <QByteArray>
#include <QHash>
#include <QMap>
#include <QPlainTextEdit>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>

class QContextMenuEvent;
class QDockWidget;
class QHBoxLayout;
class QInputMethodEvent;
class QKeyEvent;
class QLabel;
class QResizeEvent;
class QMenu;
class QMimeData;
class QSocketNotifier;
class QTextCursor;
class QTimer;
class QToolButton;
class QStackedWidget;

namespace svedit {

class DockPageTabs;
class GhosttyTerminalView;
class PanelMenuButton;

/// 最小屏幕模型：把 pty 字节流变成带颜色的行。
/// color 是 ANSI 索引（0-15，-1 表示默认色）；truecolor 用 0x1000000|(r<<16|g<<8|b) 编码。
/// 只解释 SGR(m) 序列，其余 CSI/OSC 整段丢弃。可独立单测。
class TerminalScreen {
public:
	struct Run {
		QString text;
		int color = -1;
	};
	void feed(const QByteArray &bytes);
	/// 取出自上次调用以来完整落下的行（行尾带 \n 的 run）。
	QVector<Run> takeCompleted();
	/// 未结束的当前行（提示符、正在输入的回显）。
	QVector<Run> currentLine() const;
	QString currentText() const { return m_line; }
	/// 自上次调用以来是否收到擦屏（ED 2/3）；面板据此清空显示文档。
	bool takeClearRequest();

private:
	void insertText(const QString &text);
	void finishLine();
	void handleCsi(char final);
	void handleSgr();
	static QVector<Run> runsOf(const QString &text, const QVector<int> &colors);

	enum class State { Plain, Escape, Csi, Osc };
	State m_state = State::Plain;
	QByteArray m_utf8;      // 未凑齐的多字节 UTF-8
	int m_utf8Remaining = 0;
	QByteArray m_csi;       // CSI 参数字节（不含 ESC [）
	bool m_csiPrivate = false;
	QString m_line;
	QVector<int> m_colors;  // 与 m_line 等长
	int m_col = 0;
	QVector<Run> m_completed;
	bool m_clearRequested = false;
	int m_color = -1;
	bool m_bold = false;
};

class TerminalView : public QPlainTextEdit {
public:
	friend class TerminalPanel;
	explicit TerminalView(QWidget *parent = nullptr);
	void setSendHandler(const std::function<void(const QByteArray &)> &handler)
	{
		m_send = handler;
	}
	/// 终端字号（磅）；0 = 跟随界面默认（固定字体 -1）。
	void setTerminalFontSize(int pointSize);
	/// 终端字体家族；空 = 跟随系统等宽字体。
	void setTerminalFontFamily(const QString &family, const QString &chinese = {});
	/// 路径解析上下文与打开回调（行式终端用）。
	void setPathContext(std::function<QString()> cwd,
		std::function<QString()> projectRoot);
	void setPathActivationHandler(
		std::function<void(const QString &, int, int, bool)> handler);

protected:
	void keyPressEvent(QKeyEvent *event) override;
	void keyReleaseEvent(QKeyEvent *event) override;
	void insertFromMimeData(const QMimeData *source) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	bool viewportEvent(QEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;
	void inputMethodEvent(QInputMethodEvent *event) override;
	void paintEvent(QPaintEvent *event) override;
	void focusInEvent(QFocusEvent *event) override;
	void focusOutEvent(QFocusEvent *event) override;
	bool focusNextPrevChild(bool next) override;

private:
	void blinkCursor();
	void applyTerminalFont();
	void pastePrimarySelection();
	void publishPrimarySelection();
	TerminalPathHit pathHitAtViewportPos(const QPoint &pos) const;
	bool handlePathClick(const QPoint &viewportPos);
	void schedulePathHover(const QPoint &viewportPos);
	void updatePathHover();
	void clearPathHover();
	void syncCtrlHeld(Qt::KeyboardModifiers modifiers);
	void refreshPathHoverCursor();

	std::function<void(const QByteArray &)> m_send;
	QTimer *m_cursorTimer = nullptr;
	bool m_cursorOn = true;
	QString m_fontFamily, m_chineseFamily;
	int m_fontPointSize = 0;
	std::function<QString()> m_pathCwd;
	std::function<QString()> m_pathRoot;
	std::function<void(const QString &, int, int, bool)> m_pathActivated;
	QTimer *m_pathHoverTimer = nullptr;
	QPoint m_pathHoverPos;
	bool m_pathHoverActive = false;
	/// 只有按住 Ctrl 时路径悬停才显示手形（点击需要 Ctrl）。
	bool m_ctrlHeld = false;
};

class TerminalPanel : public QWidget {
	Q_OBJECT

public:
	explicit TerminalPanel(QWidget *parent = nullptr);

	void setPanelDock(QDockWidget *dock);
	/// 在 directory 起 shell；已在运行时仅切回可见（并尝试 cd 到该目录）。
	/// extraEnv 用于注入 P4 client 变量等（P4PASSWD 不在其中）。
	void startShell(const QString &directory,
		const QMap<QString, QString> &extraEnv = QMap<QString, QString>());
	void stopShell();
	bool running() const;
	QString plainText() const;
	/// 向 shell 写入字节（测试与外部按钮用）。
	void sendBytes(const QByteArray &bytes);
	/// 设置页“终端 shell”覆盖项；空 = 登录 shell（$SHELL）。
	void setShellOverride(const QString &shell);
	/// 终端字号（磅）；0 = 跟随界面默认。两种后端共用。
	void setTerminalFontSize(int pointSize);
	/// 终端字体家族；空 = 跟随系统等宽。两种后端共用。
	void setTerminalFontFamily(const QString &family, const QString &chinese = {});
	QString terminalFontFamily() const { return m_terminalFontFamily; }
	/// 当前内嵌 shell 的工作目录（读 /proc/<child>/cwd）；不可用时回退启动目录/家目录。
	QString currentDirectory() const;
	QString shellOverride() const { return m_shellOverride; }
	/// 终端后端："line"（行式，默认）或 "ghostty"（libghostty-vt 完整终端）。
	void setBackend(const QString &backend);
	QString backend() const { return m_backend; }
	/// 多会话在输出坞工具栏的显示方式："dropdown"（当前会话下拉）/ "capsules"（会话胶囊）。
	void setTabsMode(const QString &mode);
	QString tabsMode() const { return m_tabsMode; }
	/// 会话标签是否跟随程序设置的标题（OSC 0/2）；关掉只显示“目录 · shell”。
	/// 标签标题模式：1 = 目录 · shell，2 = 智能（OSC 7 目录 → OSC 2 标题 → 目录 · shell）。
	int sessionTitleMode(int index) const;
	void setSessionTitleMode(int index, int mode);
	/// 自定义会话标题；空串 = 清除自定义标题。任何标题模式下都优先。
	void setSessionCustomTitle(int index, const QString &title);
	QString sessionCustomTitle(int index) const;
	/// 弹输入框改当前会话标题（右键胶囊“自定义标题…”）。
	void promptSessionCustomTitle(int index);
	int sessionCount() const { return m_sessions.size(); }
	int activeSession() const { return m_activeSession; }
	/// 新建一个完整终端会话（仅 ghostty 后端）；空目录 = 沿用当前会话目录。
	int newSession(const QString &directory = QString(),
		const QMap<QString, QString> &extraEnv = QMap<QString, QString>());
	void activateSession(int index);
	void closeSession(int index);
	/// 右键胶囊的菜单（调用方负责显示与 deleteLater）；供测试与实窗共用。
	QMenu *createSessionContextMenu(int index);
	/// 终端内容右键“终端设置…”的菜单（标签标题模式 / 重启 / 关闭）；供测试与实窗共用。
	QMenu *createTerminalSettingsMenu(int index);
	/// 主题变化后同步后端调色板与字体。
	void applyTheme();
	/// 终端路径打开的项目根兜底（通常接文件树根）；为空则只用 cwd。
	void setProjectRootProvider(std::function<QString()> provider);

protected:
	void resizeEvent(QResizeEvent *event) override;

signals:
	void issuesRequested();
	void logRequested();
	/// 终端页头行“独立窗口”：打开一次外部终端，不结束内嵌 shell、不改默认设置。
	void externalTerminalRequested();
	void runningChanged(bool running);
	/// 打开输出坞设置弹层（anchor 为被点击的 ⚙）。
	void dockSettingsRequested(QWidget *anchor);
	/// 终端里 Ctrl+点击/右键了一个存在的路径。
	void pathOpenRequested(const QString &path, int line, int column,
		bool directory);

private:
	void setupHeader();
	void restartShell();
	GhosttyTerminalView *activeGhostty() const;
	GhosttyTerminalView *sessionAt(int index) const;
	QString sessionDirectory(GhosttyTerminalView *view) const;
	QString sessionLabel(int index) const;
	void rebuildSessionBar();
	void updateSessionBarTexts();
	void updateRunningState();
	void showSessionMenu();
	void showTerminalSettingsMenu(GhosttyTerminalView *view);
	void closeSessionsAt(const QVector<int> &indices, GhosttyTerminalView *keep);
	void drainOutput();
	void renderScreen();
	void insertRuns(QTextCursor &cursor, const QVector<TerminalScreen::Run> &runs);
	void appendRuns(const QVector<TerminalScreen::Run> &runs);
	void checkChild();
	QString effectiveDirectory(const QString &directory) const;
	QString effectiveShell() const;
	QColor ansiColor(int color) const;

	QDockWidget *m_dock = nullptr;
	QStackedWidget *m_stack = nullptr;
	TerminalView *m_view = nullptr;
	QStackedWidget *m_sessionStack = nullptr;
	QLabel *m_emptyHint = nullptr;
	QVector<GhosttyTerminalView *> m_sessions;
	int m_activeSession = -1;
	QString m_tabsMode = QStringLiteral("dropdown");
	/// 会话 → 自定义标题；会话关闭时一并清掉（标题不落盘，pty 结束即失效）。
	QHash<GhosttyTerminalView *, QString> m_customTitles;
	QHash<GhosttyTerminalView *, int> m_titleModes;
	QString m_backend = QStringLiteral("ghostty");
	QString m_runningBackend;
	TerminalScreen m_screen;
	PanelMenuButton *m_panelMenu = nullptr;
	QToolButton *m_close = nullptr;
	DockPageTabs *m_tabs = nullptr;
	QToolButton *m_restart = nullptr;
	QToolButton *m_external = nullptr;
	QToolButton *m_settingsButton = nullptr;
	QWidget *m_sessionHost = nullptr;
	QHBoxLayout *m_sessionLayout = nullptr;
	QVector<QToolButton *> m_sessionButtons;
	QToolButton *m_newSessionButton = nullptr;
	QToolButton *m_overflowButton = nullptr;
	QToolButton *m_sessionChip = nullptr;
	QTimer *m_sessionTitleTimer = nullptr;
	QLabel *m_status = nullptr;
	QSocketNotifier *m_readNotifier = nullptr;
	QSocketNotifier *m_writeNotifier = nullptr;
	QTimer *m_childTimer = nullptr;
	QByteArray m_writeBuffer;
	int m_masterFd = -1;
	qint64 m_childPid = -1;
	QString m_lastDirectory;
	QMap<QString, QString> m_lastEnv;
	QString m_shellOverride;
	QString m_chineseFamily;
	QString m_terminalFontFamily = QStringLiteral("svedit-bundled-mono");
	int m_terminalFontSize = 13;
	int m_liveStart = 0;   // 活动行在文档中的起始位置（其后到文末都是活动行）
	QString m_liveText;
	bool m_atBottom = true;
	std::function<QString()> m_projectRootProvider;
};

} // namespace svedit
