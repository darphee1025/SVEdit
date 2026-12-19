// 编辑器下方的路径条：文件路径或项目层次面包屑，含进入/向上/复制/模式切换。
#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>

class QEvent;
class QHBoxLayout;
class QMenu;
class QScrollBar;
class QToolButton;
class QWheelEvent;

namespace svedit {

class PathBar : public QWidget {
	Q_OBJECT

public:
	enum class Mode {
		File,
		Hierarchy,
	};
	Q_ENUM(Mode)

	explicit PathBar(QWidget *parent = nullptr);

	void setDriverSteps(const QStringList &labels, int index);
	void setFilePath(const QString &path);
	void setHierarchy(const QStringList &labels, const QStringList &tooltips, int activeIndex = -1);
	/// 同一文件有多条例化路径时显示“N 处”选择入口；count<=1 隐藏。
	void setHierarchyChoices(int count, int currentIndex);
	/// 当前文件内的子模块例化；主窗口据此提供“进入子模块”菜单。
	void setSubmodules(const QStringList &labels, const QStringList &tooltips);
	void setMode(Mode mode);
	Mode mode() const { return m_mode; }
	void setCopyText(const QString &text) { m_copyText = text; }
	QString copyText() const { return m_copyText; }
	void setNavigationEnabled(bool up, bool enter);

protected:
	void resizeEvent(QResizeEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;
	bool eventFilter(QObject *watched, QEvent *event) override;

signals:
	void driverStepRequested(int index);
	void directoryActivated(const QString &path);
	void fileActivated(const QString &path);
	void copyRequested();
	void modeChanged(svedit::PathBar::Mode mode);
	void upRequested();
	void enterRequested();
	void hierarchySegmentActivated(int index);
	void hierarchyChooserRequested();
	void submoduleActivated(int index);

private:
	void clearCrumbs();
	QToolButton *addCrumb(const QString &text, const QString &tooltip, bool clickable,
		const std::function<void()> &onClick, bool current);
	void rebuildFileCrumbs();
	void finishCrumbRebuild();
	void updateCrumbLayout(bool scrollToEnd);
	void updateNavigationTooltips();

	Mode m_mode = Mode::File;
	QString m_filePath;
	QStringList m_hierarchyLabels;
	QStringList m_hierarchyTooltips;
	int m_activeIndex = -1;
	QString m_copyText;

	QWidget *m_crumbView = nullptr;
	QWidget *m_crumbHost = nullptr;
	QHBoxLayout *m_crumbLayout = nullptr;
	QScrollBar *m_crumbBar = nullptr;
	QToolButton *m_previousStep = nullptr;
	QToolButton *m_nextStep = nullptr;
	QToolButton *m_steps = nullptr;
	int m_step = -1;
	QToolButton *m_up = nullptr;
	QToolButton *m_enter = nullptr;
	QToolButton *m_copy = nullptr;
	QToolButton *m_modeButton = nullptr;
	QToolButton *m_choice = nullptr;
	QStringList m_submoduleLabels;
	QStringList m_submoduleTooltips;
	int m_choiceCount = 0;
	int m_choiceIndex = -1;
};

} // namespace svedit
