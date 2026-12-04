// 悬停信息窗：默认穿透鼠标（不影响编辑），按 F2 固定后可选中复制、滚动长注释。
#pragma once

#include <QColor>
#include <QFrame>
#include <QPointer>
#include <QUrl>

class QLabel;
class QTextBrowser;

namespace svedit {

class HoverTooltip : public QFrame {
	Q_OBJECT

public:
	explicit HoverTooltip(QWidget *parent = nullptr);

	/// 显示内容；已固定时忽略新的悬停内容。forcePinned=true 用于单击固定/更新：
	/// 未固定则立即转为固定，已固定则原地换内容（切到另一个数据单元时）。
	void showHtml(const QString &html, const QPoint &globalPos, const QColor &background,
		const QColor &border, const QColor &text, const QColor &muted,
		bool forcePinned = false);
	/// 原地更新内容（… 展开完整列表），保持位置与固定状态。
	void updateHtml(const QString &html);
	bool pinned() const { return m_pinned; }
	void dismiss();

signals:
	void pinnedChanged(bool pinned);
	/// 提示窗内的链接被点击（固定前后都可点）。
	void linkActivated(const QUrl &url);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void hideEvent(QHideEvent *event) override;

private:
	void setContent(const QString &html);
	void setPinned(bool pinned);
	void applyColors(const QColor &background, const QColor &border, const QColor &text,
		const QColor &muted);

	QTextBrowser *m_browser = nullptr;
	QLabel *m_hint = nullptr;
	QPointer<QWidget> m_previousFocus;
	bool m_pinned = false;
	bool m_filterInstalled = false;
	bool m_switchingFlags = false;
};

} // namespace svedit
