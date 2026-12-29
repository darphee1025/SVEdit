// 只读模块图窗口：端口、子实例与直接网络连接。
#pragma once

#include "diagram/ModuleGraph.h"
#include "settings/AppSettings.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <QWidget>

class QLabel;

namespace svedit::diagram {

struct DiagramViewState {
	QSet<QString> hidden;
	/// 用户额外要求显示的子模块端口，键为 "实例名|端口名"；拆线带出的端口另行自动显示。
	QSet<QString> shownPorts;
	/// 取消勾选的子模块实例（按实例名）；隐藏后其连线不参与成束、布局和路由。
	QSet<QString> hiddenBlocks;
};

class ModuleDiagramCanvas;
class ModuleSignalFilter;

class ModuleDiagramWindow : public QWidget {
	Q_OBJECT

public:
	explicit ModuleDiagramWindow(const ModuleGraph &graph, const AppSettings &settings,
		const QString &contextPath, QWidget *parent = nullptr);
	~ModuleDiagramWindow() override;

	QString moduleName() const { return m_graph.moduleName; }
	/// 供接线对话框取实例/端口数据（父模块视角的同一份图）。
	const ModuleGraph &moduleGraph() const { return m_graph; }
	QString file() const { return m_graph.file; }
	QString contextPath() const { return m_contextPath; }

	/// 从代码/大纲/面板加入一个信号；message 返回给调用方显示。
	bool addSignal(const QString &name, QString *message = nullptr);
	void refreshFilter();
	/// 触发“重新生成”（与工具栏按钮相同，供页签右键菜单使用）。
	void requestRegenerate();
	QSet<QString> hiddenSignals() const;
	/// 筛选/布局面板：由主窗口侧栏托管，窗口只持有指针。
	QWidget *filterWidget() const;
	void detachFilter();
	QSet<QString> shownPorts() const;
	QSet<QString> hiddenBlocks() const;
	void restoreSignals(const QSet<QString> &hidden,
		const QSet<QString> &shownPorts = {},
		const QSet<QString> &hiddenBlocks = {});
	/// 画布上不再显示摘要，信息通过状态栏“提示”按钮查看。
	QStringList summaryLines() const { return m_summaryLines; }
	/// 运行时切换主题：更新画布缓存色、侧栏与标题，不重排布局。
	void refreshFonts();
	void applyTheme(const QString &themeId);

signals:
	void locationActivated(const QString &file, int line);
	void moduleActivated(const QString &module, const QString &file, int line);
	void regenerateRequested();
	/// 侧栏选项变化：记住时写入应用设置（scheme/titleInside/adaptiveHeight/remember）。
	void layoutSettingsRequested(const QString &scheme, bool titleInside,
		bool adaptiveHeight, bool remember);
	/// 模块图渲染完成通知（模块、方案、选项、耗时）。
	void noticeRequested(const QString &message);
	void summaryChanged();
	/// 侧栏配色变化：主窗口负责持久化；画布已即时重绘。
	void colorSettingsRequested(const AppSettings &settings);
	/// 画布右键「接线到其他模块…」：block 是被右键的实例下标。
	void moduleWireRequested(int block);
	/// 画布端口右键「从此端口接线…」：block 是实例下标，port 是形式端口名。
	void portWireRequested(int block, const QString &port);

private:
	void updateSummary();

	ModuleGraph m_graph;
	AppSettings m_settings;
	AppSettings m_pendingSettings;
	QString m_contextPath;
	QString m_layoutNote;
	DiagramViewState m_state;
	ModuleDiagramCanvas *m_canvas = nullptr;
	ModuleSignalFilter *m_filter = nullptr;
	QLabel *m_title = nullptr;
	QLabel *m_path = nullptr;
	QStringList m_summaryLines;
};

} // namespace svedit::diagram
