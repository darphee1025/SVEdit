// 接线对话框：在一个模块里把两个子实例的端口连起来。
//
// 四处入口（画布右键 / 大纲 / 项目层次 / 代码）都落到同一个对话框：
//   * 画布/大纲/层次/代码右键时能确定起点，就预填；
//   * 定不了起点时（例如在大纲模块名上右键），对话框里让用户自己选源实例；
//   * 数据来自 WireUpScope（项目索引 + HDL 解析），不依赖模块图窗口是否打开。
// 目标没有该端口时由用户决定新建还是改接同名端口；多跳用「＋ 再接一阶」串起来。
//
// 只负责收集用户意图；写回由 WireUpPlan + MainWindow 完成。
#pragma once

#include "diagram/WireUpScope.h"
#include "settings/AppSettings.h"

#include <QDialog>
#include <QString>
#include <QVector>

class QComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QTimer;
class QPushButton;

namespace svedit::diagram {

class WireSchematic;

/// 一次接线请求（对话框的输出）。下标都是 WireUpScope::instances 的下标。
struct WireUpRequest {
	int fromBlock = -1;
	/// 源形式端口名；空 = 在源模块新建端口（模块级接线）。
	QString fromPort;
	int toBlock = -1;
	QString toPort;
	/// 目标的层次路径（父模块以下）；长度为 1 就是同层兄弟。
	QStringList toPath;
	/// 新建端口用的名字（fromPort 或 toPort 为空时有效）。
	QString newPortName;
	/// 模块级接线时新源端口的方向；端口级为空。
	QString newSourcePortDirection;
};

class WireUpDialog : public QDialog {
	Q_OBJECT

public:
	/// sourceBlock/sourcePort 可以留空（-1 / 空串）：对话框里让用户选起点。
	WireUpDialog(const WireUpScope &scope, int sourceBlock, const QString &sourcePort,
		const AppSettings &settings, QWidget *parent = nullptr);

	/// 已确认的请求列表（单跳时长度为 1）。
	QVector<WireUpRequest> requests() const { return m_requests; }
	/// 模块级接线时，用户为新端口选的方向（input / output）；端口级返回空。
	QString newSourcePortDirection() const;
	/// 测试用：等价于点「预览并应用」的校验+接受流程。
	void confirmForTest();
	/// 测试用：方向下拉当前值。
	QString newSourcePortDirectionForTest() const { return newSourcePortDirection(); }

private:
	void rebuildSourcePorts();
	/// 目标实例下拉：永远排除当前源实例（否则会选到自己）。
	void rebuildTargetInstances();
	void rebuildTargetPorts();
	void updateSchematic();
	void updateWarning();
	void appendHop();
	bool validate(QString *message) const;
	WireUpRequest currentRequest() const;
	QString sourceDirection() const;
	QString targetDirection(const QString &port) const;
	QString newPortNameText() const;
	int sourceBlockIndex() const;
	QString sourcePortName() const;
	/// 目标树里当前选中的实例下标（scope.instances 的下标）；没选为 -1。
	int targetIndex() const;
	/// 按关键字过滤目标树：命中路径或模块名的节点保留（祖先一起保留）。
	void filterTargetTree(const QString &needle);
	/// 统计目标树里的实例数（含已加载的各层，占位行不计）。
	int targetNodeCount() const;
	/// 目标树里被展开时按需加载下一层（大设计懒加载）。
	void loadTargetChildren(QTreeWidgetItem *item);
	/// 把所有「还没加载」的节点各加载一层；有加载返回 true。
	bool loadNextLevel();
	/// 搜索防抖：输入停下再过滤（避免每敲一个键就做一次全树扫描/加载）。
	void armFilter(const QString &needle);
	/// 取目标实例（先查已展开列表，没展开就按路径解析）。
	bool targetInstance(WireUpInstance *out) const;
	QStringList targetPath() const;

	const WireUpScope &m_scope;
	AppSettings m_settings;
	int m_pinnedSourceBlock = -1;
	QString m_pinnedSourcePort;
	QVector<WireUpRequest> m_requests;

	WireSchematic *m_schematic = nullptr;
	QLabel *m_sourceLabel = nullptr;
	QComboBox *m_source = nullptr;
	QListWidget *m_sourcePorts = nullptr;
	QTreeWidget *m_target = nullptr;
	QLineEdit *m_targetSearch = nullptr;
	QLabel *m_targetCount = nullptr;
	QTimer *m_filterTimer = nullptr;
	bool m_filtering = false;
	QListWidget *m_ports = nullptr;
	QLineEdit *m_newPortName = nullptr;
	QComboBox *m_newPortDirection = nullptr;
	QFormLayout *m_sourceLayout = nullptr;
	QLabel *m_warning = nullptr;
	QListWidget *m_hops = nullptr;
	QPushButton *m_addHop = nullptr;
	QLabel *m_summary = nullptr;
};

} // namespace svedit::diagram
