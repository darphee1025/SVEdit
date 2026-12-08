// 编辑器标签栏：右键菜单入口与自定义拖动（跨栏移动 / 拖到边缘分栏）。
#pragma once

#include <QList>
#include <QPoint>
#include <QTabBar>
#include <QTabWidget>
#include <QUrl>

class QContextMenuEvent;
class QDragEnterEvent;
class QDragMoveEvent;
class QDropEvent;
class QMouseEvent;
class QResizeEvent;
class QShowEvent;
class QToolButton;
namespace svedit {

inline const char *editorTabMimeType() {
	return "application/x-svedit-editor-tab";
}

class EditorTabBar;

/// QTabWidget::setTabBar 是 protected；用这个薄子类把自定义标签栏装进去。
class EditorTabWidget : public QTabWidget {
	Q_OBJECT

public:
	explicit EditorTabWidget(QWidget *parent = nullptr);
	void installTabBar(EditorTabBar *bar);
};

class EditorTabBar : public QTabBar {
	Q_OBJECT

public:
	explicit EditorTabBar(QTabWidget *group, QWidget *parent = nullptr);

	QTabWidget *group() const { return m_group; }
	/// 关闭按钮在标签栏坐标系内的矩形；按钮尚未布局时为空。
	QRect closeButtonRect(int index) const;
	/// 标签内容、图标与关闭按钮共同决定的自然宽度；不会被溢出折叠压缩。
	QSize naturalTabSizeHint(int index) const { return QTabBar::tabSizeHint(index); }
	/// 标签文字/图标变化后重算自然宽度与溢出项。
	void refreshOverflow();

signals:
	void contextMenuRequested(int index, const QPoint &globalPos);
	/// edge 为 0 表示普通插入；否则是 Qt::TopEdge/LeftEdge/RightEdge/BottomEdge。
	void transferRequested(QTabBar *source, int sourceIndex, QTabBar *target,
		int targetIndex, int edge);
	void closeRequested(int index);
	/// 从溢出列表激活原始标签索引（索引不会被隐藏/折叠重排）。
	void overflowTabActivated(int index);
	/// 标签被拖到本窗口之外释放：请求独立成窗口（index 为源页）。
	void detachRequested(int index);
	/// 外部文件拖到标签栏：交接给主窗口按“打开文件”处理。
	/// 标签栏自己只接收内部标签拖动，不能让外部 URL 拖放被忽略掉。
	void externalUrlsDropped(const QList<QUrl> &urls);

protected:
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void leaveEvent(QEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragMoveEvent(QDragMoveEvent *event) override;
	void dropEvent(QDropEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;
	void tabInserted(int index) override;
	void tabRemoved(int index) override;
	void resizeEvent(QResizeEvent *event) override;
	void showEvent(QShowEvent *event) override;
	void tabLayoutChange() override;
	void changeEvent(QEvent *event) override;
	QSize tabSizeHint(int index) const override;
	QSize minimumTabSizeHint(int index) const override;
	QSize minimumSizeHint() const override;

private:
	int edgeAt(const QPoint &pos) const;
	int overflowButtonWidth() const;
	void ensureCloseButton(int index);
	void updateCloseButtons();
	void updateOverflow();
	void scheduleOverflowUpdate();
	void showOverflowPopup();

	QTabWidget *m_group = nullptr;
	QToolButton *m_overflowButton = nullptr;
	QPoint m_pressPos;
	int m_pressIndex = -1;
	int m_hoveredTab = -1;
	bool m_updatingVisibility = false;
	bool m_overflowUpdateScheduled = false;
};

} // namespace svedit

