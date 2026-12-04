// 驱动/负载纵向追踪树弹窗：序号圆点 + 连接线 + 可点击行，F2 固定。
#pragma once

#include <QColor>
#include <QFrame>
#include <QHash>
#include <QPointer>
#include <QVector>

class QLabel;
class QTimer;
class QResizeEvent;
class QToolButton;
class QScrollArea;
class QVBoxLayout;

namespace svedit {

struct TracePopupRow {
	QString stepText;  ///< 圆点内文字：3 或 2.1
	QColor dotColor;   ///< 圆点颜色（位置类别）
	QString connector; ///< 前缀连接线，如 "│  ├─"
	QString where;     ///< 文件:行
	QString signal;    ///< 该步关联的信号（裸名，接在 where 后以 :: 分隔）
	QString detail;    ///< 代码 / 目标
	QString tag;       ///< 类别
	bool enabled = true;
	bool header = false;    ///< 模块分组标题：可折叠但不跳转
	bool more = false;      ///< “还有更多”行：点击加载下一批
	int depth = 0;          ///< 树深度，0 为根
	bool hasChildren = false; ///< 是否显示折叠按钮
};

class TracePopup : public QFrame {
	Q_OBJECT

public:
	explicit TracePopup(QWidget *parent = nullptr);

	/// 计算追踪步骤号：全局 1,2,3 或层级 1/1.1/2。
	static QString nextStepText(bool hierarchical, int depth, QVector<int> *counters,
		int *globalStep);

	void showRows(const QVector<TracePopupRow> &rows, const QString &title,
		const QColor &background, const QColor &border, const QColor &text,
		const QColor &muted, const QPoint &globalPos, bool expandAllRows = true,
		const QColor &signalColor = QColor());
	/// 替换行内容但保留窗口位置/大小（用于“还有更多”增量加载）。
	void updateRows(const QVector<TracePopupRow> &rows, const QColor &text,
		const QColor &muted, const QColor &signalColor = QColor());
	bool pinned() const { return m_pinned; }
	void dismiss();

signals:
	void rowActivated(int index);
	void moreRequested();
	/// 在信号路径图中打开当前追踪结果。
	void graphRequested();
	void pinnedChanged(bool pinned);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private:
public:
	/// 未固定时的默认宽度（像素）；固定后由用户拖动决定。
	void setDefaultWidth(int width);

private:
	void setPinned(bool pinned);
	void toggleRow(int index);
	void setAllExpanded(bool expanded);
	void updateExpandCollapseButton();
	void updateRowVisibility();
	void updateGripPosition();
	void applyPopupWidth(int width);
	void rebuildContent(const QVector<TracePopupRow> &rows, const QColor &text,
		const QColor &muted);
	void applyColors(const QColor &background, const QColor &border, const QColor &text,
		const QColor &muted);

	QLabel *m_title = nullptr;
	QLabel *m_hint = nullptr;
	QLabel *m_rowTip = nullptr;
	QTimer *m_rowTipTimer = nullptr;
	QString m_rowTipText;
	QToolButton *m_expandCollapse = nullptr;
	QToolButton *m_graphButton = nullptr;
	QWidget *m_header = nullptr;
	QScrollArea *m_scroll = nullptr;
	QWidget *m_content = nullptr;
	QLabel *m_sizeGrip = nullptr;
	QVBoxLayout *m_rowsLayout = nullptr;
	QHash<QObject *, int> m_rowIndex;
	QVector<bool> m_rowEnabled;
	QVector<bool> m_rowHeader;
	QVector<bool> m_rowMore;
	QVector<QWidget *> m_rowWidgets;
	QVector<QToolButton *> m_rowExpanders;
	QVector<bool> m_rowExpanded;
	QVector<bool> m_rowHasChildren;
	QVector<int> m_rowDepths;
	QPointer<QWidget> m_previousFocus;
	bool m_pinned = false;
	bool m_filterInstalled = false;
	bool m_switchingFlags = false;
	bool m_resizing = false;
	bool m_moving = false;
	bool m_initialExpanded = true;
	int m_resizeStartX = 0;
	int m_resizeStartY = 0;
	int m_resizeStartWidth = 0;
	int m_resizeStartHeight = 0;
	QPoint m_moveStart;
	QPoint m_moveOrigin;
	int m_userWidth = 0;
	int m_defaultWidth = 864;
	QColor m_backgroundColor;
	QColor m_signalColor;
};

} // namespace svedit
