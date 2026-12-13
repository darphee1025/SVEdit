// 状态跳转图：弹窗/标签页两种形态，模块图配色，布局支持环路/简单，条件支持具体/序号/智能三档。
#pragma once

#include <QColor>
#include <QPointF>
#include <QPointer>
#include <QWidget>

#include "hdl/CaseGraph.h"

class QComboBox;
class QFrame;
class QLabel;
class QSizeGrip;
class QToolButton;

namespace svedit::diagram {

class StateGraphCanvas;

class StateGraphView : public QWidget {
	Q_OBJECT

public:
	enum ConditionMode {
		FullConditions = 0,
		Indexed = 1,
		Smart = 2,
	};

	enum LayoutMode {
		SimpleLayout = 0,
		LoopLayout = 1,
	};

	StateGraphView(const hdl::StateGraph &graph, const QString &filePath,
		const QString &themeId, QWidget *parent = nullptr);
	~StateGraphView() override;

	/// 弹窗 → 标签页：隐藏固定/放大/关闭按钮，去掉外部点击关闭。
	void setTabMode(bool tabMode);
	bool tabMode() const { return m_tabMode; }
	void applyTheme(const QString &themeId);

	int conditionMode() const;
	void setConditionMode(int mode);

	int layoutMode() const;
	void setLayoutMode(int mode);
	bool loopLayoutActive() const;
	int simpleLayoutCrossingCount() const;
	int simpleLayoutBridgeCount() const;
	QColor edgeColor(int edgeIndex) const;
	int focusedNode() const;
	int focusStep() const;
	void focusStateNode(int node);
	void clearNodeFocus();
	QPointF badgeCenter(int edgeIndex) const;
	qreal badgeOwnLineDistance(int edgeIndex) const;
	qreal badgeOtherLineClearance(int edgeIndex) const;

	void showAt(const QPoint &globalPos);
	bool pinned() const { return m_pinned; }
	void setPinned(bool pinned);

	/// 程序化选中某条边（信息窗显示实际条件）；测试与键盘导航用。
	void selectEdge(int index);
	int edgeCount() const;
	QString infoText() const;
	QString selector() const { return m_graph.selector; }
	QString filePath() const { return m_filePath; }
	int headerLine() const { return m_graph.headerLine; }

signals:
	void branchActivated(int line);
	void expandRequested();
	void closeRequested();

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void closeEvent(QCloseEvent *event) override;

private:
	void buildUi();
	void updateColors();
	void updateTitle();
	void updatePinButton();
	void setInfoText(const QString &text);
	void rebuildInfoForEdge(int index);
	void installDismissFilter(bool install);

	hdl::StateGraph m_graph;
	QString m_filePath;
	QString m_themeId;
	bool m_tabMode = false;
	bool m_pinned = false;
	bool m_dismissFilter = false;
	bool m_dragging = false;
	QPoint m_dragOffset;

	QFrame *m_header = nullptr;
	QWidget *m_titleRow = nullptr;
	QWidget *m_metaRow = nullptr;
	QLabel *m_title = nullptr;
	QLabel *m_subtitle = nullptr;
	QComboBox *m_layoutCombo = nullptr;
	QComboBox *m_modeCombo = nullptr;
	QToolButton *m_pinButton = nullptr;
	QToolButton *m_expandButton = nullptr;
	QToolButton *m_closeButton = nullptr;
	QFrame *m_infoFrame = nullptr;
	QLabel *m_infoLabel = nullptr;
	StateGraphCanvas *m_canvas = nullptr;
	QSizeGrip *m_sizeGrip = nullptr;
};

} // namespace svedit::diagram
