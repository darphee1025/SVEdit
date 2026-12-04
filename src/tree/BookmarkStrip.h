#ifndef SVEDIT_BOOKMARKSTRIP_H
#define SVEDIT_BOOKMARKSTRIP_H

#include "settings/AppSettings.h"

#include <QWidget>

class QToolButton;

namespace svedit {

/// 文件树的目录书签芯片条（头行下方）。
///
/// 布局规则：一行时不换行，超出宽度用滚轮左右滑，两端出现渐隐小三角；
/// 行数调高到 2–5 后改为按宽度换行，仍装不下的收进末尾「＋N ▾」溢出芯片。
/// 实际显示行数 = min(用户上限, 装完所有书签需要的行数)，所以删书签会自动减行；
/// 没有书签时整个条隐藏（由 FileTreePanel 控制）。
///
/// 交互：原地点击芯片 = 跳转；按下并移动超过 startDragDistance = 排序；
/// 右键芯片 = 重命名 / 删除；右键空白处 = 显示行数；「＋」= 添加当前目录。
class BookmarkStrip : public QWidget {
	Q_OBJECT

public:
	explicit BookmarkStrip(QWidget *parent = nullptr);

	void setBookmarks(const QVector<DirectoryBookmark> &bookmarks);
	QVector<DirectoryBookmark> bookmarks() const { return m_bookmarks; }
	/// 用户设定的行数上限（1–5）；实际行数由内容决定，见 usedRows()。
	void setMaxRows(int rows);
	int maxRows() const { return m_maxRows; }
	int usedRows() const { return m_usedRows; }
	/// 装不进当前行数、收进「＋N ▾」的条数。
	int hiddenCount() const { return m_hiddenCount; }
	/// 标记无效目录（不存在）：灰显但保留，不自动删除。
	void setInvalid(const QStringList &paths);

Q_SIGNALS:
	void bookmarkClicked(const QString &path);
	void addRequested();
	void renameRequested(const QString &path);
	void removeRequested(const QString &path);
	void reorderRequested(const QString &path, int toIndex);
	void maxRowsRequested(int rows);
	void overflowClicked(const QPoint &globalPos);

protected:
	void resizeEvent(QResizeEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	/// 芯片自己会吃掉鼠标事件，排序拖拽要装在芯片上做事件过滤
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	struct Chip {
		QToolButton *button = nullptr;
		QString path;
		QRect rect;
	};

	void relayout();
	void rebuildChips();
	int chipIndexAt(const QPoint &pos) const;
	void updateFadeArrows();
	int singleRowContentWidth() const;
	/// 芯片宽度按字体算（QSS 的 padding/边框不计入 sizeHint，用 sizeHint 会排挤重叠）
	int chipWidthFor(const QString &text) const;

	QVector<DirectoryBookmark> m_bookmarks;
	QVector<Chip> m_chips;
	QToolButton *m_addButton = nullptr;
	QToolButton *m_overflowButton = nullptr;
	QToolButton *m_fadeLeft = nullptr;
	QToolButton *m_fadeRight = nullptr;
	QStringList m_invalid;
	int m_maxRows = 1;
	int m_usedRows = 1;
	int m_hiddenCount = 0;
	int m_scrollX = 0;
	int m_dragIndex = -1;
	QPoint m_dragStart;
	bool m_dragging = false;
};

} // namespace svedit

#endif // SVEDIT_BOOKMARKSTRIP_H
