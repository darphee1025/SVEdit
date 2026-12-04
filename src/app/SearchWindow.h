// 浮动搜索窗口：独立非模态窗口；用户调整的尺寸/位置会持久化，但始终被限制在屏幕内。
#pragma once

#include <QWidget>

namespace svedit {

class SearchPanel;

class SearchWindow : public QWidget {
	Q_OBJECT

public:
	explicit SearchWindow(QWidget *parent = nullptr);

	SearchPanel *panel() const { return m_panel; }

	/// 尝试恢复持久化几何；失败则保持“尚未应用默认尺寸”状态。
	bool restoreSavedGeometry(const QByteArray &savedGeometry);
	/// 首次显示且没有用户几何记录时计算自适应尺寸。
	void applyDefaultGeometry();
	/// 把窗口整体（含标题栏 frameGeometry）调整到当前屏幕可用区域内。
	void enforceOnScreen();
	bool hasUserGeometry() const { return m_hasUserGeometry; }

signals:
	/// 用户交互产生的几何变化；主窗口负责防抖持久化。
	void geometryChanged();

public slots:
	void showSearchPanel();

protected:
	void showEvent(QShowEvent *event) override;
	void moveEvent(QMoveEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void closeEvent(QCloseEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	QRect targetAvailableGeometry() const;
	void scheduleClamp();
	void fitToContent();

	SearchPanel *m_panel = nullptr;
	bool m_defaultApplied = false;
	bool m_hasUserGeometry = false;
	bool m_userAdjusted = false;
	bool m_adjustingGeometry = false;
	bool m_suppressGeometryNotification = false;
	bool m_clampScheduled = false;
};

} // namespace svedit
