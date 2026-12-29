// 完整终端后端（libghostty-vt）：pty + 自绘单元格网格。
// 与行式终端并列，由输出坞设置里的“终端后端”选择；默认仍是行式。
#pragma once

#include "terminal/TerminalPath.h"

#include <QByteArray>
#include <QPoint>
#include <QFont>
#include <QMap>
#include <QString>
#include <QWidget>

#include <functional>

class QInputMethodEvent;
class QKeyEvent;
class QMenu;
class QMouseEvent;
class QPaintEvent;
class QResizeEvent;
class QScrollBar;
class QSocketNotifier;
class QTimer;
class QWheelEvent;

namespace svedit {

class GhosttyTerminalEngine;

class GhosttyTerminalView : public QWidget {
	Q_OBJECT

public:
	explicit GhosttyTerminalView(QWidget *parent = nullptr);
	~GhosttyTerminalView() override;

	void startShell(const QString &directory,
		const QMap<QString, QString> &extraEnv = QMap<QString, QString>());
	void stopShell();
	bool running() const { return m_masterFd >= 0; }
	/// pty 子进程（shell）pid；未启动为 -1。用于读取当前工作目录。
	qint64 childPid() const { return m_childPid; }
	void sendBytes(const QByteArray &bytes);
	void setShellOverride(const QString &shell) { m_shellOverride = shell.trimmed(); }
	QString shellOverride() const { return m_shellOverride; }
	/// 终端字号（磅）；0 = 跟随界面默认。
	void setTerminalFontSize(int pointSize);
	/// 终端字体家族；空 = 跟随系统等宽。
	void setTerminalFontFamily(const QString &family, const QString &chinese = {});
	QString plainText() const;
	/// 程序用 OSC 0/2 设置的标题（已去掉控制字符与多余空白）；空串表示没有。
	QString title() const { return m_title; }
	/// 程序用 OSC 7/9/1337 报告的本地目录；远端 host 或非绝对路径一律视为空。
	QString workingDirectory() const { return m_workingDirectory; }
	/// OSC 标题清洗：控制字符换空格、折叠空白、限长（面板自定义标题也走这套）。
	static QString sanitizedTitle(const QString &raw);
	/// 显示用标题：本地 bash 的 `user@host: 路径` 只留路径，远端保留 `host: 路径`。
	static QString normalizedTitle(const QString &raw);
	/// OSC 7/9/1337 的目录值 → 本地绝对路径；远端 host 或看不懂的格式返回空。
	static QString localDirectoryFromPwd(const QString &raw);
	/// 主题/palette 变化后重设默认色与 16 色，并重算字体度量。
	void applyTheme();
	/// 路径解析上下文：终端 shell 的 cwd 与当前项目根（都可为空）。
	void setPathContext(std::function<QString()> cwd,
		std::function<QString()> projectRoot);
	/// 构造右键菜单（调用方负责显示与 deleteLater）；测试据此检查路径项。
	QMenu *createContextMenu(const QPoint &widgetPos);

signals:
	void runningChanged(bool running);
	/// 程序改了标题（OSC 0/2）；title 已清洗，空串表示清空。
	void titleChanged(const QString &title);
	/// 程序报告了本地目录（OSC 7/9/1337）；空串表示无法当本地目录用。
	void workingDirectoryChanged(const QString &path);
	/// 右键菜单里的“终端设置…”。
	void settingsRequested();
	/// Ctrl+点击/右键打开终端里的路径；directory 为 true 时 path 是目录。
	void pathActivated(const QString &path, int line, int column, bool directory);

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;
	void keyReleaseEvent(QKeyEvent *event) override;
	void inputMethodEvent(QInputMethodEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;
	void leaveEvent(QEvent *event) override;
	void focusInEvent(QFocusEvent *event) override;
	void focusOutEvent(QFocusEvent *event) override;
	bool focusNextPrevChild(bool next) override;

private:
	void startPty(const QString &directory,
		const QMap<QString, QString> &extraEnv);
	void drainOutput();
	void checkChild();
	void updateCellMetrics();
	void syncGridToSize(bool notifyPty);
	void updateScrollbar();
	void handleScrollbarMoved(int value);
	void scrollBySteps(int steps);
	void scheduleUpdate();
	QString effectiveShell() const;
	QString effectiveDirectory(const QString &directory) const;
	int viewportWidth() const;
	int viewportHeight() const;
	QPoint cellAt(const QPoint &pos) const;
	void copySelection();
	void publishPrimarySelection();
	void pasteClipboard();
	bool shouldForwardMouse(Qt::KeyboardModifiers mods) const;
	void sendMouseEvent(int action, Qt::MouseButton button, const QPoint &pos,
		Qt::KeyboardModifiers mods, bool anyButtonPressed, bool clearButton);
	void updateSelectionTo(const QPoint &pos);
	void updateAutoscroll(const QPoint &pos);
	void syncCtrlHeld(Qt::KeyboardModifiers modifiers);
	void updateCursorShape();
	void stopAutoscroll();
	void autoscrollTick();
	TerminalPathHit pathHitAt(const QPoint &pos) const;
	TerminalPathHit cellPathHitAt(const QPoint &pos) const;
	void scheduleHover(const QPoint &pos);
	void updateHover();
	void clearHover();
	void activateHit(const TerminalPathHit &hit);
	static bool pathInsideRoot(const QString &root, const QString &path);

	std::function<QString()> m_cwdProvider;
	std::function<QString()> m_projectRootProvider;
	QTimer *m_hoverTimer = nullptr;
	QPoint m_hoverCell;
	TerminalPathHit m_hoverHit;

	GhosttyTerminalEngine *m_engine = nullptr;
	QScrollBar *m_scrollBar = nullptr;
	QTimer *m_updateTimer = nullptr;
	QSocketNotifier *m_readNotifier = nullptr;
	QSocketNotifier *m_writeNotifier = nullptr;
	QTimer *m_childTimer = nullptr;
	QByteArray m_writeBuffer;
	int m_masterFd = -1;
	qint64 m_childPid = -1;
	QString m_lastDirectory;
	QString m_title;
	QString m_workingDirectory;
	QMap<QString, QString> m_lastEnv;
	QString m_shellOverride;
	QString m_fontFamilyOverride, m_chineseFamily;
	int m_fontPointOverride = 0;
	QFont m_font;
	QFont m_boldFont;
	QFont m_italicFont;
	int m_cellW = 8;
	int m_cellH = 16;
	int m_ascent = 12;
	int m_scrollBarWidth = 12;
	bool m_updatingScrollbar = false;
	bool m_selecting = false;
	bool m_dragged = false;
	bool m_rectangleSelection = false;
	bool m_forwardPress = false;
	/// 只有按住 Ctrl 时路径悬停才显示手形（点击需要 Ctrl，别让手形误导演示可点）。
	bool m_ctrlHeld = false;
	int m_anchorX = 0;
	quint32 m_anchorScreenY = 0;
	QPoint m_lastDragCell;
	QPoint m_lastMousePos;
	QTimer *m_autoscrollTimer = nullptr;
	int m_autoscrollDir = 0;
};

} // namespace svedit