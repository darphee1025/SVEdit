// 剪贴板历史弹层：光标处浮层，滚轮/翻页浏览、Ctrl+P 固定、Enter 插入。
#pragma once

#include "clipboard/ClipboardHistory.h"
#include "settings/AppSettings.h"

#include <QWidget>

class QLineEdit;
class QSizeGrip;

namespace svedit::clipboard {

class ClipboardPopup : public QWidget {
	Q_OBJECT

public:
	explicit ClipboardPopup(ClipboardHistory *history, QWidget *parent = nullptr);

	void setSettings(const AppSettings &settings);
	/// 在 globalAnchor（通常是光标或按钮下方）弹出；放不下时向上翻。
	void showAt(const QPoint &globalAnchor);
	/// 历史变化时刷新（只影响可见时的内容）。
	void refreshFromHistory();

signals:
	void pasteRequested(const QString &text, bool copyOnly);

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	/// 未手动调整大小时，初始视口行数（再高就滚动）。
	static constexpr int kAutoRows = 6;
	static constexpr int kRowHeight = 44;
	static constexpr int kListTop = 76;
	static constexpr int kDividerHeight = 12;
	static constexpr int kFooterHeight = 78;

	int visibleRows() const;
	int pinnedInVisible() const;
	bool showDivider() const;
	int rowOffset(int visibleIndex) const;
	QRect rowRect(int visibleIndex) const;
	QRect starRect(int visibleIndex) const;
	int visibleIndexAt(const QPoint &pos) const;
	int currentHistoryIndex() const;
	void rebuildFilter();
	void ensureSelectionVisible();
	void moveSelection(int delta, bool page = false);
	void togglePin(int visibleIndex);
	void removeEntry(int visibleIndex);
	void activate(int visibleIndex, bool copyOnly);
	void handleKey(QKeyEvent *event);
	void syncGeometry();
	void layoutChildren();
	void applySearchStyle() const;

	ClipboardHistory *m_history = nullptr;
	QLineEdit *m_search = nullptr;
	QSizeGrip *m_grip = nullptr;
	AppSettings m_settings;
	QVector<int> m_visible;
	int m_selected = 0;
	int m_firstVisible = 0;
	int m_wheelAccum = 0;
	/// 用户拖过右下角尺寸手柄后不再按内容自动改窗高。
	bool m_userSized = false;
	/// 程序化改尺寸期间不要在 resizeEvent 里把 m_userSized 置真。
	bool m_autoSizing = false;
};

} // namespace svedit::clipboard