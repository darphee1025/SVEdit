#include "diagram/WireUpDialog.h"

#include "app/Theme.h"
#include "diagram/WireSchematic.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace svedit::diagram {
namespace {

QString directionLabel(const QString &direction) {
	if (direction == QLatin1String("input"))
		return QStringLiteral("输入");
	if (direction == QLatin1String("output"))
		return QStringLiteral("输出");
	if (direction == QLatin1String("inout"))
		return QStringLiteral("双向");
	if (direction == QLatin1String("interface"))
		return QStringLiteral("接口");
	return QStringLiteral("未知");
}

int portIndexInInstance(const WireUpInstance &instance, const QString &name) {
	for (int i = 0; i < instance.ports.size(); ++i) {
		if (instance.ports.at(i).name == name)
			return i;
	}
	return -1;
}

} // namespace

WireUpDialog::WireUpDialog(const WireUpScope &scope, int sourceBlock,
	const QString &sourcePort, const AppSettings &settings, QWidget *parent)
	: QDialog(parent), m_scope(scope), m_settings(settings),
	  m_pinnedSourceBlock(sourceBlock), m_pinnedSourcePort(sourcePort) {
	setObjectName(QStringLiteral("wireUpDialog"));
	setWindowTitle(QStringLiteral("接线 · %1").arg(scope.parentModule));
	setModal(true);

	const Theme &theme = themeById(settings.theme);
	const QColor panel = theme.palette.color(QPalette::Base);
	const QColor text = theme.palette.color(QPalette::WindowText);
	const QColor muted = theme.editor.comment;
	const QColor border = theme.palette.color(QPalette::Mid);
	setStyleSheet(QStringLiteral(
		"QDialog#wireUpDialog { background: %1; }"
		"QLabel { color: %2; }"
		"QLabel#wireMuted { color: %3; font-size: 11px; }"
		"QLabel#wireWarning { color: %4; font-size: 11px; }"
		"QGroupBox { color: %2; border: 1px solid %5; border-radius: 5px;"
		" margin-top: 10px; padding-top: 6px; }"
		"QGroupBox::title { subcontrol-origin: margin; left: 9px; padding: 0 3px; }"
		"QListWidget { background: %6; color: %2; border: 1px solid %5;"
		" border-radius: 4px; }"
		"QLineEdit, QComboBox { background: %6; color: %2; border: 1px solid %5;"
		" border-radius: 4px; padding: 2px 6px; }"
		"QPushButton { border: 1px solid %5; border-radius: 4px; padding: 3px 12px;"
		" background: transparent; color: %2; }"
		"QPushButton#wirePrimary { background: %7; border-color: %7; color: white;"
		" font-weight: 600; }")
		.arg(panel.name(), text.name(), muted.name(), QColor(0xe0, 0x47, 0x9e).name(),
			border.name(), theme.palette.color(QPalette::AlternateBase).name(),
			QColor(0x3b, 0x82, 0xd0).name()));

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(12, 12, 12, 10);
	layout->setSpacing(8);

	m_sourceLabel = new QLabel(this);
	m_sourceLabel->setObjectName(QStringLiteral("wireSource"));
	m_sourceLabel->setTextFormat(Qt::RichText);
	m_sourceLabel->setWordWrap(true);
	m_sourceLabel->setMinimumHeight(m_sourceLabel->fontMetrics().height() + 6);
	layout->addWidget(m_sourceLabel);

	// ---- 示意区 ----
	auto *schematicBox = new QGroupBox(QStringLiteral("接线示意"), this);
	auto *schematicLayout = new QVBoxLayout(schematicBox);
	schematicLayout->setContentsMargins(8, 6, 8, 6);
	m_schematic = new WireSchematic(schematicBox);
	m_schematic->setColors(panel, text, muted, border, QColor(0x3f, 0xa4, 0x55),
		QColor(0x3b, 0x82, 0xd0));
	schematicLayout->addWidget(m_schematic);
	layout->addWidget(schematicBox);

	// ---- 起点 ----
	auto *sourceBox = new QGroupBox(QStringLiteral("起点"), this);
	auto *sourceLayout = new QFormLayout(sourceBox);
	sourceLayout->setContentsMargins(8, 6, 8, 6);
	sourceLayout->setSpacing(6);
	m_source = new QComboBox(sourceBox);
	m_source->setObjectName(QStringLiteral("wireSourceInstance"));
	// 源实例只能是父模块的直接子实例：一条 wire 挂在父模块里，起点得是它的实例。
	for (int i = 0; i < m_scope.instances.size(); ++i) {
		const WireUpInstance &instance = m_scope.instances.at(i);
		if (!instance.direct())
			continue;
		m_source->addItem(QStringLiteral("%1（%2）")
			.arg(instance.instanceName, instance.moduleName), i);
	}
	if (m_pinnedSourceBlock >= 0) {
		const int index = m_source->findData(m_pinnedSourceBlock);
		if (index >= 0)
			m_source->setCurrentIndex(index);
		m_source->setEnabled(false);
	}
	sourceLayout->addRow(QStringLiteral("源实例"), m_source);
	m_sourcePorts = new QListWidget(sourceBox);
	m_sourcePorts->setObjectName(QStringLiteral("wireSourcePorts"));
	m_sourcePorts->setMinimumHeight(72);
	m_sourcePorts->setMaximumHeight(110);
	sourceLayout->addRow(QStringLiteral("源端口"), m_sourcePorts);
	// 新端口方向只对**源端新建端口**有意义（目标端的方向由源端推导：输出→输入）。
	// 放在「起点」组里，且只在源端口选了「＋ 新建端口」时才出现；源端口已存在时不适用。
	m_newPortDirection = new QComboBox(sourceBox);
	m_newPortDirection->setObjectName(QStringLiteral("wireNewPortDirection"));
	m_newPortDirection->addItem(QStringLiteral("输出（把本模块信号送出去）"),
		QStringLiteral("output"));
	m_newPortDirection->addItem(QStringLiteral("输入（把外部信号接进来）"),
		QStringLiteral("input"));
	m_newPortDirection->setToolTip(QStringLiteral(
		"源端新建端口的方向；目标端自动取相反方向"));
	sourceLayout->addRow(QStringLiteral("新端口方向"), m_newPortDirection);
	m_sourceLayout = sourceLayout;
	layout->addWidget(sourceBox);

	// ---- 目标 ----
	auto *targetBox = new QGroupBox(QStringLiteral("目标"), this);
	auto *targetLayout = new QFormLayout(targetBox);
	targetLayout->setContentsMargins(8, 6, 8, 6);
	targetLayout->setSpacing(6);
	// 目标可以从任意层级挑：父模块下面的整棵子树都列出来，缩进表示深度。
	// 整棵树不剪枝，实例特别多时靠滚动 + 关键字筛选（搜索命中路径或模块名）。
	auto *targetHolder = new QWidget(targetBox);
	auto *targetHolderLayout = new QVBoxLayout(targetHolder);
	targetHolderLayout->setContentsMargins(0, 0, 0, 0);
	targetHolderLayout->setSpacing(4);
	m_targetSearch = new QLineEdit(targetHolder);
	m_targetSearch->setObjectName(QStringLiteral("wireTargetSearch"));
	m_targetSearch->setPlaceholderText(QStringLiteral("搜索实例 / 模块名（可写路径 u_c.u_d）"));
	m_targetSearch->setClearButtonEnabled(true);
	targetHolderLayout->addWidget(m_targetSearch);
	m_target = new QTreeWidget(targetHolder);
	m_target->setObjectName(QStringLiteral("wireTargetTree"));
	m_target->setHeaderHidden(true);
	m_target->setRootIsDecorated(true);
	m_target->setSelectionMode(QAbstractItemView::SingleSelection);
	m_target->setMinimumHeight(96);
	m_target->setMaximumHeight(180);
	m_target->setToolTip(QStringLiteral(
		"可以选任意层级的实例；穿过中间模块时会自动为它加一个端口"));
	targetHolderLayout->addWidget(m_target);
	targetLayout->addRow(QStringLiteral("目标实例"), targetHolder);
	m_targetCount = new QLabel(targetBox);
	m_targetCount->setObjectName(QStringLiteral("wireTargetCount"));
	targetLayout->addRow(m_targetCount);
	m_ports = new QListWidget(targetBox);
	m_ports->setObjectName(QStringLiteral("wireTargetPorts"));
	m_ports->setMinimumHeight(88);
	m_ports->setMaximumHeight(130);
	targetLayout->addRow(QStringLiteral("目标端口"), m_ports);
	m_newPortName = new QLineEdit(targetBox);
	m_newPortName->setObjectName(QStringLiteral("wireNewPortName"));
	m_newPortName->setPlaceholderText(QStringLiteral("新建端口名（留空 = 用源端口名）"));
	targetLayout->addRow(QStringLiteral("新端口名"), m_newPortName);
	m_warning = new QLabel(targetBox);
	m_warning->setObjectName(QStringLiteral("wireWarning"));
	m_warning->setWordWrap(true);
	targetLayout->addRow(m_warning);
	layout->addWidget(targetBox);

	// ---- 一路多阶 ----
	auto *hopBox = new QGroupBox(QStringLiteral("一路多阶（可选）"), this);
	auto *hopLayout = new QVBoxLayout(hopBox);
	hopLayout->setContentsMargins(8, 6, 8, 6);
	m_hops = new QListWidget(hopBox);
	m_hops->setMaximumHeight(52);
	hopLayout->addWidget(m_hops);
	m_addHop = new QPushButton(QStringLiteral("＋ 再接一阶"), hopBox);
	m_addHop->setToolTip(QStringLiteral("先记下这一阶，再改表单接下一阶"));
	hopLayout->addWidget(m_addHop, 0, Qt::AlignLeft);
	layout->addWidget(hopBox);

	m_summary = new QLabel(this);
	m_summary->setObjectName(QStringLiteral("wireMuted"));
	layout->addWidget(m_summary);

	auto *buttons = new QDialogButtonBox(this);
	auto *cancel = buttons->addButton(QStringLiteral("取消"), QDialogButtonBox::RejectRole);
	auto *apply = buttons->addButton(QStringLiteral("预览并应用…"),
		QDialogButtonBox::AcceptRole);
	apply->setObjectName(QStringLiteral("wirePrimary"));
	layout->addWidget(buttons);

	connect(m_source, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
		rebuildSourcePorts();
		rebuildTargetInstances();
		rebuildTargetPorts();
		updateSchematic();
		updateWarning();
	});
	connect(m_sourcePorts, &QListWidget::currentRowChanged, this, [this] {
		rebuildTargetPorts();
		updateSchematic();
		updateWarning();
	});
	connect(m_target, &QTreeWidget::currentItemChanged, this, [this] {
		rebuildTargetPorts();
		updateSchematic();
		updateWarning();
	});
	connect(m_ports, &QListWidget::currentRowChanged, this, [this] {
		updateSchematic();
		updateWarning();
	});
	connect(m_newPortName, &QLineEdit::textChanged, this, [this] {
		updateSchematic();
		updateWarning();
	});
	connect(m_newPortDirection, QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		[this] {
			updateSchematic();
			updateWarning();
		});
	m_filterTimer = new QTimer(this);
	m_filterTimer->setSingleShot(true);
	m_filterTimer->setInterval(150);
	connect(m_filterTimer, &QTimer::timeout, this, [this] {
		filterTargetTree(m_targetSearch ? m_targetSearch->text() : QString());
	});
	connect(m_targetSearch, &QLineEdit::textChanged, this, [this](const QString &needle) {
		if (m_filterTimer)
			m_filterTimer->start();
		else
			filterTargetTree(needle);
	});
	connect(m_target, &QTreeWidget::itemExpanded, this, [this](QTreeWidgetItem *item) {
		loadTargetChildren(item);
	});
	connect(m_addHop, &QPushButton::clicked, this, &WireUpDialog::appendHop);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(apply, &QPushButton::clicked, this, [this] {
		QString message;
		if (!validate(&message)) {
			m_warning->setText(message);
			return;
		}
		// 保留「＋ 再接一阶」已追加的阶，再补上当前这一阶。
		m_requests.append(currentRequest());
		accept();
	});

	rebuildSourcePorts();
	rebuildTargetInstances();
	rebuildTargetPorts();
	updateSchematic();
	updateWarning();
	setMinimumWidth(560);
	const QSize wanted = sizeHint();
	resize(std::max(560, wanted.width()), std::max(660, wanted.height()));
}

int WireUpDialog::sourceBlockIndex() const {
	if (!m_source)
		return -1;
	return m_source->currentData().toInt();
}

QString WireUpDialog::sourcePortName() const {
	if (!m_sourcePorts || !m_sourcePorts->currentItem())
		return QString();
	return m_sourcePorts->currentItem()->data(Qt::UserRole).toString();
}

void WireUpDialog::rebuildSourcePorts() {
	m_sourcePorts->clear();
	const int blockIndex = sourceBlockIndex();
	if (blockIndex < 0 || blockIndex >= m_scope.instances.size())
		return;
	const WireUpInstance &instance = m_scope.instances.at(blockIndex);
	// 第一项：模块级（新建端口）
	auto *createItem = new QListWidgetItem(QStringLiteral("＋ 新建端口（模块级接线）"));
	createItem->setData(Qt::UserRole, QString());
	m_sourcePorts->addItem(createItem);
	int selectRow = 0;
	for (const WireUpPort &port : instance.ports) {
		QString text = QStringLiteral("%1 · %2").arg(port.name, directionLabel(port.direction));
		if (!port.width.isEmpty())
			text += QStringLiteral(" %1").arg(port.width);
		auto *item = new QListWidgetItem(text);
		item->setData(Qt::UserRole, port.name);
		m_sourcePorts->addItem(item);
		if (!m_pinnedSourcePort.isEmpty() && port.name == m_pinnedSourcePort)
			selectRow = m_sourcePorts->count() - 1;
	}
	m_sourcePorts->setCurrentRow(selectRow);
	m_sourcePorts->setEnabled(m_pinnedSourcePort.isEmpty());
	if (!m_pinnedSourcePort.isEmpty()) {
		const int pinned = portIndexInInstance(instance, m_pinnedSourcePort);
		m_sourceLabel->setText(QStringLiteral("<b>%1</b> · <b>%2</b> · %3")
			.arg(instance.instanceName, m_pinnedSourcePort,
				directionLabel(pinned >= 0 ? instance.ports.at(pinned).direction : QString())));
	} else {
		m_sourceLabel->setText(QStringLiteral("<b>%1</b> 内选择起点与目标端口")
			.arg(m_scope.parentModule));
	}
}

QString WireUpDialog::sourceDirection() const {
	const int blockIndex = sourceBlockIndex();
	if (blockIndex < 0 || blockIndex >= m_scope.instances.size())
		return QString();
	const QString portName = sourcePortName();
	if (portName.isEmpty())
		return m_newPortDirection->currentData().toString();
	const WireUpInstance &instance = m_scope.instances.at(blockIndex);
	const int index = portIndexInInstance(instance, portName);
	return index >= 0 ? instance.ports.at(index).direction : QString();
}

QString WireUpDialog::newSourcePortDirection() const {
	if (sourceBlockIndex() < 0 || !sourcePortName().isEmpty())
		return QString();
	return m_newPortDirection->currentData().toString();
}

QString WireUpDialog::targetDirection(const QString &port) const {
	WireUpInstance instance;
	if (!targetInstance(&instance))
		return QString();
	const int index = portIndexInInstance(instance, port);
	return index >= 0 ? instance.ports.at(index).direction : QString();
}

QString WireUpDialog::newPortNameText() const {
	const QString typed = m_newPortName->text().trimmed();
	if (!typed.isEmpty())
		return typed;
	const QString sourcePort = sourcePortName();
	return sourcePort.isEmpty() ? QStringLiteral("irq_en") : sourcePort;
}

void WireUpDialog::rebuildTargetInstances() {
	const int sourceIndex = sourceBlockIndex();
	const QStringList previous = targetPath();
	m_target->clear();
	const QStringList sourcePath
		= (sourceIndex >= 0 && sourceIndex < m_scope.instances.size())
		? m_scope.instances.at(sourceIndex).path : QStringList();
	QHash<QString, QTreeWidgetItem *> byPath;
	QTreeWidgetItem *wanted = nullptr;
	for (int i = 0; i < m_scope.instances.size(); ++i) {
		const WireUpInstance &instance = m_scope.instances.at(i);
		// 源实例连它整个子树都不能当目标：一条 wire 只能连父模块的两个不同分支。
		if (!sourcePath.isEmpty()
			&& instance.path.mid(0, sourcePath.size()) == sourcePath)
			continue;
		const QString label = QStringLiteral("%1（%2）")
			.arg(instance.instanceName, instance.moduleName);
		QTreeWidgetItem *parent = instance.depth() > 1
			? byPath.value(instance.parentPath().join(QLatin1Char('.')), nullptr)
			: nullptr;
		QTreeWidgetItem *item = parent
			? new QTreeWidgetItem(parent, QStringList{label})
			: new QTreeWidgetItem(m_target, QStringList{label});
		item->setData(0, Qt::UserRole, i);
		item->setData(0, Qt::UserRole + 1, instance.path);
		item->setData(0, Qt::UserRole + 2, false);
		byPath.insert(instance.pathText(), item);
		// 还没展开到这一层：挂一个占位子行，展开时再解析（大设计懒加载）。
		if (m_scope.hasLazyChildren && !instance.recursionStop
			&& instance.depth() >= m_scope.loadedDepth
			&& !m_scope.childrenOf(instance).isEmpty()) {
			auto *placeholder = new QTreeWidgetItem(item,
				QStringList{QStringLiteral("展开以加载下一层…")});
			placeholder->setData(0, Qt::UserRole, -1);
		}
		if (!previous.isEmpty() && instance.path == previous)
			wanted = item;
	}
	if (wanted)
		m_target->setCurrentItem(wanted);
	else if (m_target->topLevelItemCount() > 0)
		m_target->setCurrentItem(m_target->topLevelItem(0));
	filterTargetTree(m_targetSearch ? m_targetSearch->text() : QString());
}

int WireUpDialog::targetNodeCount() const {
	if (!m_target)
		return 0;
	int count = 0;
	std::function<void(QTreeWidgetItem *)> countNode = [&](QTreeWidgetItem *item) {
		if (item->data(0, Qt::UserRole).toInt() >= 0)
			++count;
		for (int i = 0; i < item->childCount(); ++i)
			countNode(item->child(i));
	};
	for (int i = 0; i < m_target->topLevelItemCount(); ++i)
		countNode(m_target->topLevelItem(i));
	return count;
}

void WireUpDialog::filterTargetTree(const QString &needle) {
	if (!m_target)
		return;
	const QString trimmed = needle.trimmed();
	// 空关键字：全部显示。实例多时只展开到第一层，避免一开窗就铺开成千上万行；
	// 顶部计数告诉用户总数，滚动或搜索都能到。
	int matches = 0;

	std::function<bool(QTreeWidgetItem *)> apply = [&](QTreeWidgetItem *item) {
		bool selfMatch = true;
		if (!trimmed.isEmpty()) {
			const QStringList path = item->data(0, Qt::UserRole + 1).toStringList();
			const WireUpInstance *instance = nullptr;
			WireUpInstance resolved;
			const int index = item->data(0, Qt::UserRole).toInt();
			if (index >= 0 && index < m_scope.instances.size()) {
				instance = &m_scope.instances.at(index);
			} else if (item->data(0, Qt::UserRole + 1).isValid()
				&& m_scope.resolvePath(item->data(0, Qt::UserRole + 1).toStringList(),
					&resolved)) {
				instance = &resolved;
			}
			selfMatch = item->text(0).contains(trimmed, Qt::CaseInsensitive)
				|| path.join(QLatin1Char('.')).contains(trimmed, Qt::CaseInsensitive)
				|| (instance
					&& instance->moduleName.contains(trimmed, Qt::CaseInsensitive));
		}
		bool childMatch = false;
		for (int i = 0; i < item->childCount(); ++i)
			childMatch = apply(item->child(i)) || childMatch;
		const bool visibleHere = selfMatch || childMatch;
		item->setHidden(!visibleHere);
		if (visibleHere && selfMatch && !trimmed.isEmpty())
			++matches;
		if (visibleHere && !trimmed.isEmpty() && !selfMatch)
			item->setExpanded(true); // 只是为了让命中的子孙露出来，不触发加载
		return visibleHere;
	};
	if (trimmed.isEmpty()) {
		const bool expandAll = targetNodeCount() <= 300;
		std::function<void(QTreeWidgetItem *, int)> expand = [&](QTreeWidgetItem *item,
			int depth) {
			item->setHidden(false);
			// 带占位行的节点不自动展开：展开会触发懒加载，等于把整棵树拉进来。
			const bool placeholder
				= item->childCount() > 0 && item->child(0)->data(0, Qt::UserRole).toInt() < 0;
			item->setExpanded(placeholder ? false : (expandAll || depth == 0));
			for (int i = 0; i < item->childCount(); ++i)
				expand(item->child(i), depth + 1);
		};
		for (int i = 0; i < m_target->topLevelItemCount(); ++i)
			expand(m_target->topLevelItem(i), 0);
	} else {
		for (int i = 0; i < m_target->topLevelItemCount(); ++i)
			apply(m_target->topLevelItem(i));
	}
	// 已加载的部分没命中、但还有更深没展开：补加载一层再算一次（总数封顶，避免搜一次拉爆）。
	constexpr int kAutoLoadBudget = 2000;
	bool relabeled = false;
	if (!trimmed.isEmpty() && matches == 0 && !m_filtering && m_scope.hasLazyChildren
		&& targetNodeCount() < kAutoLoadBudget) {
		if (loadNextLevel()) {
			m_filtering = true;
			filterTargetTree(trimmed);
			m_filtering = false;
			relabeled = true; // 内层已经按加载后的树更新过计数与可见性
		}
	}
	if (m_targetCount && !relabeled) {
		const int total = targetNodeCount();
		QString text;
		if (trimmed.isEmpty()) {
			text = m_scope.hasLazyChildren
				? QStringLiteral("已加载 %1 个实例（展开节点加载更深）").arg(total)
				: QStringLiteral("共 %1 个实例").arg(total);
		} else if (matches == 0 && m_scope.hasLazyChildren) {
			text = QStringLiteral("已加载的 %1 个里没有匹配（展开节点加载更深）").arg(total);
		} else {
			text = m_scope.hasLazyChildren
				? QStringLiteral("匹配 %1 / 已加载 %2 个实例").arg(matches).arg(total)
				: QStringLiteral("匹配 %1 / %2 个实例").arg(matches).arg(total);
		}
		m_targetCount->setText(text);
	}
}

void WireUpDialog::loadTargetChildren(QTreeWidgetItem *item) {
	if (!item || !m_target || !m_scope.hasLazyChildren)
		return;
	if (item->data(0, Qt::UserRole + 2).toBool())
		return; // 已加载过
	const QStringList path = item->data(0, Qt::UserRole + 1).toStringList();
	if (path.isEmpty())
		return;
	item->setData(0, Qt::UserRole + 2, true);
	// 去掉占位行
	while (item->childCount() > 0) {
		QTreeWidgetItem *child = item->takeChild(0);
		delete child;
	}
	WireUpInstance instance;
	if (m_scope.indexForPath(path) >= 0)
		instance = m_scope.instances.at(m_scope.indexForPath(path));
	else if (!m_scope.resolvePath(path, &instance))
		return;
	const QVector<WireUpInstance> children = m_scope.childrenOf(instance);
	for (const WireUpInstance &child : children) {
		auto *node = new QTreeWidgetItem(item, QStringList{
			QStringLiteral("%1（%2）").arg(child.instanceName, child.moduleName)});
		node->setData(0, Qt::UserRole, m_scope.indexForPath(child.path));
		node->setData(0, Qt::UserRole + 1, child.path);
		node->setData(0, Qt::UserRole + 2, false);
		if (!child.recursionStop && !m_scope.childrenOf(child).isEmpty()) {
			auto *placeholder = new QTreeWidgetItem(node,
				QStringList{QStringLiteral("展开以加载下一层…")});
			placeholder->setData(0, Qt::UserRole, -1);
		}
	}
	item->setExpanded(true);
}

bool WireUpDialog::targetInstance(WireUpInstance *out) const {
	const QStringList path = targetPath();
	if (path.isEmpty())
		return false;
	const int index = m_scope.indexForPath(path);
	if (index >= 0) {
		if (out)
			*out = m_scope.instances.at(index);
		return true;
	}
	return m_scope.resolvePath(path, out);
}

bool WireUpDialog::loadNextLevel() {
	if (!m_target || !m_scope.hasLazyChildren)
		return false;
	bool loadedAny = false;
	QVector<QTreeWidgetItem *> pending;
	std::function<void(QTreeWidgetItem *)> collect = [&](QTreeWidgetItem *item) {
		if (item->childCount() > 0 && item->child(0)->data(0, Qt::UserRole).toInt() < 0)
			pending.append(item);
		for (int i = 0; i < item->childCount(); ++i)
			collect(item->child(i));
	};
	for (int i = 0; i < m_target->topLevelItemCount(); ++i)
		collect(m_target->topLevelItem(i));
	for (QTreeWidgetItem *item : pending) {
		// 占位行换成一个真实子项时 childCount 可能不变（1 → 1），所以按"是否真的加载过"判断。
		loadTargetChildren(item);
		if (item->data(0, Qt::UserRole + 2).toBool())
			loadedAny = true;
	}
	return loadedAny;
}

int WireUpDialog::targetIndex() const {
	if (!m_target)
		return -1;
	const QTreeWidgetItem *item = m_target->currentItem();
	return item ? item->data(0, Qt::UserRole).toInt() : -1;
}

QStringList WireUpDialog::targetPath() const {
	if (!m_target)
		return QStringList();
	const QTreeWidgetItem *item = m_target->currentItem();
	return item ? item->data(0, Qt::UserRole + 1).toStringList() : QStringList();
}

void WireUpDialog::rebuildTargetPorts() {
	m_ports->clear();
	WireUpInstance instance;
	if (!targetInstance(&instance))
		return;
	const QString wanted = newPortNameText();
	auto *createItem = new QListWidgetItem(
		QStringLiteral("＋ 新建输入端口 %1").arg(wanted));
	createItem->setData(Qt::UserRole, QString());
	m_ports->addItem(createItem);
	for (const WireUpPort &port : instance.ports) {
		const bool sameName = !wanted.isEmpty() && port.name == wanted;
		QString text = QStringLiteral("%1 · %2").arg(port.name, directionLabel(port.direction));
		if (!port.width.isEmpty())
			text += QStringLiteral(" %1").arg(port.width);
		if (sameName)
			text += QStringLiteral("　← 同名已存在");
		auto *item = new QListWidgetItem(text);
		item->setData(Qt::UserRole, port.name);
		if (sameName)
			item->setForeground(QColor(0x2f, 0x8a, 0x3c));
		m_ports->addItem(item);
	}
	m_ports->setCurrentRow(0);
}

WireUpRequest WireUpDialog::currentRequest() const {
	WireUpRequest request;
	request.fromBlock = sourceBlockIndex();
	request.fromPort = sourcePortName();
	request.toBlock = targetIndex();
	request.toPath = targetPath();
	if (m_ports->currentItem())
		request.toPort = m_ports->currentItem()->data(Qt::UserRole).toString();
	if (request.toPort.isEmpty() || request.fromPort.isEmpty())
		request.newPortName = newPortNameText();
	request.newSourcePortDirection = newSourcePortDirection();
	return request;
}

void WireUpDialog::updateSchematic() {
	if (!m_schematic)
		return;
	const WireUpRequest request = currentRequest();
	const auto endpointName = [this](int block) {
		if (block < 0 || block >= m_scope.instances.size())
			return QStringLiteral("?");
		const WireUpInstance &info = m_scope.instances.at(block);
		return info.instanceName.isEmpty() ? info.moduleName : info.instanceName;
	};
	SchematicModel model;
	model.startName = endpointName(request.fromBlock);
	model.endName = endpointName(request.toBlock);
	m_schematic->setModel(model);
}

void WireUpDialog::updateWarning() {
	if (!m_warning)
		return;
	// 源端口已存在时不存在「新端口方向」这个问题：整行收起来，别留一个点了没用的下拉。
	if (m_newPortDirection) {
		const bool newSourcePort = m_source ? sourcePortName().isEmpty() : false;
		if (QWidget *label = m_sourceLayout
			? m_sourceLayout->labelForField(m_newPortDirection) : nullptr) {
			label->setVisible(newSourcePort);
		}
		m_newPortDirection->setVisible(newSourcePort);
	}
	const WireUpRequest request = currentRequest();
	const QString sourceDir = sourceDirection();
	QString targetDir = request.toPort.isEmpty() ? QString() : targetDirection(request.toPort);
	if (request.toPort.isEmpty())
		targetDir = sourceDir == QLatin1String("output") ? QStringLiteral("input")
			: QStringLiteral("output");
	QString message;
	if (request.fromBlock == request.toBlock && request.fromBlock >= 0)
		message = QStringLiteral("起点与目标不能是同一个实例");
	else if (!sourceDir.isEmpty() && !targetDir.isEmpty() && sourceDir == targetDir)
		message = QStringLiteral("两侧端口方向相同（都是 %1）：连接后同一网络可能被两处驱动，"
			"请确认").arg(directionLabel(sourceDir));
	m_warning->setText(message);
}

bool WireUpDialog::validate(QString *message) const {
	const WireUpRequest request = currentRequest();
	if (request.fromBlock < 0) {
		*message = QStringLiteral("请选择源实例");
		return false;
	}
	if (request.toBlock < 0 || request.toBlock == request.fromBlock) {
		*message = QStringLiteral("请选择另一个模块作为目标");
		return false;
	}
	if ((request.toPort.isEmpty() || request.fromPort.isEmpty())
		&& request.newPortName.trimmed().isEmpty()) {
		*message = QStringLiteral("请填写新端口名");
		return false;
	}
	return true;
}

void WireUpDialog::appendHop() {
	QString message;
	if (!validate(&message)) {
		m_warning->setText(message);
		return;
	}
	m_requests.append(currentRequest());
	const WireUpRequest &last = m_requests.last();
	const QString targetName = last.toBlock >= 0 && last.toBlock < m_scope.instances.size()
		? m_scope.instances.at(last.toBlock).instanceName : QString();
	m_hops->addItem(QStringLiteral("%1 → %2.%3")
		.arg(last.fromPort.isEmpty() ? QStringLiteral("（新端口）") : last.fromPort,
			last.toPath.isEmpty() ? targetName : last.toPath.join(QLatin1Char('.')),
			last.toPort.isEmpty() ? last.newPortName : last.toPort));
	m_summary->setText(QStringLiteral("已加入 %1 阶；再点「预览并应用」提交")
		.arg(m_requests.size()));
}

void WireUpDialog::confirmForTest() {
	QString message;
	if (!validate(&message))
		return;
	m_requests.append(currentRequest());
}

} // namespace svedit::diagram
