// 代码补全列表：不抢占键盘焦点，按键由 EditorView 转发；点击可直接插入。
#pragma once

#include "hdl/CodeCompletion.h"

#include <QRect>
#include <QVector>
#include <QWidget>

class QMouseEvent;
class QPaintEvent;

namespace svedit {

class CompletionPopup : public QWidget {
	Q_OBJECT

public:
	explicit CompletionPopup(QWidget *parent = nullptr);

	/// 按 prefix 做大小写不敏感的前缀过滤；entries 为当前上下文的全部候选。
	void setEntries(const QVector<hdl::CompletionEntry> &entries, const QString &prefix);
	void clear();
	bool isActive() const { return isVisible(); }

	int count() const { return m_visible.size(); }
	int selectedIndex() const { return m_selected; }
	QString selectedText() const;
	/// 当前选中项的完整条目（含 snippet 模板）；越界返回空条目。
	hdl::CompletionEntry selectedEntry() const;
	void moveSelection(int delta);
	void movePage(int direction);

	/// caretRectGlobal 为全局坐标；窗口贴在光标下方并限制在 available 内。
	void placeNear(const QRect &caretRectGlobal, const QRect &available);

signals:
	void entryActivated(int index);

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void leaveEvent(QEvent *event) override;

private:
	static constexpr int kMaxVisibleRows = 10;
	static constexpr int kRowHeight = 22;
	static constexpr int kHeaderHeight = 26;
	static constexpr int kFooterHeight = 18;
	// 明细栏要放得下系统任务/函数的调用签名（形参方向与常用默认值）。
	static constexpr int kWidth = 620;

	int rowAt(const QPoint &point) const;
	void ensureSelectionVisible();

	QVector<hdl::CompletionEntry> m_visible;
	QString m_prefix;
	int m_selected = 0;
	int m_first = 0;
	int m_hoverRow = -1;
};

} // namespace svedit
