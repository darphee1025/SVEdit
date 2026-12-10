#include "outline/OutlinePanel.h"
#include "app/FilterHighlightDelegate.h"
#include "app/PanelMenuButton.h"
#include <QDockWidget>
#include "input/TextInputEdit.h"

#include "app/Theme.h"

#include <QAbstractItemView>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QRegularExpression>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace svedit {

namespace {

QTreeWidgetItem *makeItem(QTreeWidgetItem *parent, QTreeWidget *tree, const QString &text,
	int line, const QString &kind = QString(), const QString &name = QString()) {
	auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
	item->setText(0, text);
	item->setData(0, Qt::UserRole, line);
	item->setData(0, Qt::UserRole + 1, kind);
	item->setData(0, Qt::UserRole + 2, name);
	return item;
}

QString portText(const hdl::HdlPort &port) {
	QString text = port.name;
	if (!port.direction.isEmpty())
		text += QStringLiteral(" : ") + port.direction;
	if (!port.width.isEmpty())
		text += QLatin1Char(' ') + port.width;
	return text;
}

QString namedText(const hdl::HdlNamed &named) {
	QString text = named.name;
	if (!named.width.isEmpty())
		text += QLatin1Char(' ') + named.width;
	if (!named.kind.isEmpty())
		text += QStringLiteral(" : ") + named.kind;
	return text;
}

/// 返回该节点是否可见；父节点匹配时其子树全部保留。
bool filterTreeItem(QTreeWidgetItem *item, const QString &needle, bool ancestorMatched) {
	const bool self = needle.isEmpty() || ancestorMatched
		|| item->text(0).contains(needle, Qt::CaseInsensitive);
	if (item->childCount() == 0) {
		item->setHidden(!self);
		return self;
	}
	bool anyChild = false;
	for (int i = 0; i < item->childCount(); ++i) {
		if (filterTreeItem(item->child(i), needle, self))
			anyChild = true;
	}
	const bool visible = self || anyChild;
	item->setHidden(!visible);
	if (!needle.isEmpty())
		item->setExpanded(visible);
	return visible;
}

QStringList identifierCandidates(const QString &text) {
	QStringList candidates;
	const QString trimmed = text.trimmed();
	if (!trimmed.isEmpty())
		candidates << trimmed;
	static const QRegularExpression identifier(QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
	auto it = identifier.globalMatch(text);
	while (it.hasNext()) {
		const QString name = it.next().captured(0);
		if (!name.isEmpty() && !candidates.contains(name))
			candidates << name;
	}
	return candidates;
}

QTreeWidgetItem *findNamedItem(QTreeWidgetItem *item, const QStringList &names,
	const QString &kind, Qt::CaseSensitivity sensitivity) {
	if (!item)
		return nullptr;
	if (item->data(0, Qt::UserRole + 1).toString() == kind) {
		const QString name = item->data(0, Qt::UserRole + 2).toString();
		for (const QString &candidate : names) {
			if (QString::compare(candidate, name, sensitivity) == 0)
				return item;
		}
	}
	for (int i = 0; i < item->childCount(); ++i) {
		if (QTreeWidgetItem *found = findNamedItem(item->child(i), names, kind, sensitivity))
			return found;
	}
	return nullptr;
}

QTreeWidgetItem *findNamedItem(QTreeWidget *tree, const QStringList &names,
	const QString &kind, Qt::CaseSensitivity sensitivity) {
	for (int i = 0; i < tree->topLevelItemCount(); ++i) {
		if (QTreeWidgetItem *found = findNamedItem(tree->topLevelItem(i), names, kind, sensitivity))
			return found;
	}
	return nullptr;
}

bool itemHiddenWithAncestors(const QTreeWidgetItem *item) {
	for (const QTreeWidgetItem *probe = item; probe; probe = probe->parent()) {
		if (probe->isHidden())
			return true;
	}
	return false;
}

/// 展开记忆用的行标签：kind + 名称。分组行没有名字，用标题并去掉尾部计数
/// （「端口 (12)」→「端口」），否则改一个声明就丢掉这组的展开位。
QString outlineItemLabel(QTreeWidgetItem *item) {
	if (!item)
		return QString();
	const QString kind = item->data(0, Qt::UserRole + 1).toString();
	QString name = item->data(0, Qt::UserRole + 2).toString();
	if (name.isEmpty()) {
		name = item->text(0);
		if (name.endsWith(QLatin1Char(')'))) {
			const int paren = name.lastIndexOf(QStringLiteral(" ("));
			if (paren > 0)
				name = name.left(paren);
		}
	}
	return kind + QLatin1Char('\x1f') + name;
}

} // namespace

OutlinePanel::OutlinePanel(QWidget *parent)
	: QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(2);

	auto *header = new QHBoxLayout;
	m_filter = new TextInputEdit(this);
	m_filter->setObjectName(QStringLiteral("outlineFilter"));
	m_filter->setPlaceholderText(QStringLiteral("搜索大纲"));
	m_filter->setClearButtonEnabled(true);
	m_filter->setFixedHeight(24);
	m_filter->setToolTip(QStringLiteral("按名称过滤大纲；匹配项及其分组自动展开"));
	connect(m_filter, &QLineEdit::textChanged, this, &OutlinePanel::applyFilter);
	header->addWidget(m_filter, 1);
	auto *collapse = new QToolButton(this);
	collapse->setText(QStringLiteral("全部折叠"));
	collapse->setToolTip(QStringLiteral("折叠当前文件大纲"));
	stylePanelHeaderButton(collapse);
	connect(collapse, &QToolButton::clicked, this, [this] { m_tree->collapseAll(); });
	header->addWidget(collapse);
	// 面板菜单：替代 dock 标题栏的浮动/关闭两颗按钮（绑定 dock 后才出现）
	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	layout->addLayout(header);

	m_tree = new QTreeWidget(this);
	m_tree->setHeaderHidden(true);
	m_tree->setUniformRowHeights(true);
	m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	connect(m_tree, &QTreeWidget::itemClicked, this,
		[this](QTreeWidgetItem *item, int) { activateItem(item, false); });
	connect(m_tree, &QTreeWidget::itemActivated, this,
		[this](QTreeWidgetItem *item, int) { activateItem(item, true); });
	connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
		[this](QTreeWidgetItem *item, int) { activateItem(item, true); });
	m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_tree, &QTreeWidget::customContextMenuRequested, this,
		&OutlinePanel::showContextMenu);
	// 重建（每次编辑后的 300 ms 防抖刷新）不该把用户手动展开的分组折回去。
	m_memory.attach(m_tree, outlineItemLabel);
	// 筛选命中：命中的子串在结果里加粗换强调色，行底色不动。
	m_delegate = new FilterHighlightDelegate(m_tree);
	m_tree->setItemDelegate(m_delegate);
	layout->addWidget(m_tree, 1);

	m_status = new QLabel(this);
	m_status->setWordWrap(false);
	m_status->setTextFormat(Qt::RichText);
	m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(m_status);
}

void OutlinePanel::activateCurrent() {
	activateItem(m_tree->currentItem(), true);
}

void OutlinePanel::activateItem(QTreeWidgetItem *item, bool preferDefinition) {
	if (!item)
		return;
	const int line = item->data(0, Qt::UserRole).toInt();
	const QString kind = item->data(0, Qt::UserRole + 1).toString();
	const QString name = item->data(0, Qt::UserRole + 2).toString();
	if (kind == QLatin1String("instance") && preferDefinition) {
		const QString module = item->data(0, Qt::UserRole + 3).toString();
		if (!module.isEmpty()) {
			emit instanceDefinitionRequested(module, line);
			return;
		}
	}
	if (kind == QLatin1String("port") && !name.isEmpty())
		emit portActivated(name, line);
	else if (kind == QLatin1String("signal") && !name.isEmpty())
		emit signalActivated(name, line);
	else if (kind == QLatin1String("param") && !name.isEmpty())
		emit parameterActivated(name, line);
	else if (line >= 0)
		emit lineActivated(line);
}

void OutlinePanel::showContextMenu(const QPoint &pos) {
	QTreeWidgetItem *item = m_tree->itemAt(pos);
	if (!item)
		return;
	const QString kind = item->data(0, Qt::UserRole + 1).toString();
	const QString name = item->data(0, Qt::UserRole + 2).toString();
	if (name.isEmpty())
		return;
	// 「隐式」分组：右键给修复入口（修一处 / 本文件全修 / 本文件不标记）。
	if (kind == QLatin1String("implicitGroup")) {
		QMenu menu(this);
		const QString firstName = item->childCount() > 0
			? item->child(0)->data(0, Qt::UserRole + 2).toString() : QString();
		QAction *one = nullptr;
		if (!firstName.isEmpty())
			one = menu.addAction(QStringLiteral("补上 wire 声明（%1）").arg(firstName));
		QAction *all = menu.addAction(QStringLiteral("补上 wire 声明（本文件全部 %1 处）")
			.arg(item->childCount()));
		QAction *off = menu.addAction(QStringLiteral("本文件不标记隐式线网"));
		const QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
		if (chosen && chosen == one)
			emit implicitFixRequested(firstName);
		else if (chosen == all)
			emit implicitFixRequested(QString());
		else if (chosen == off)
			emit implicitMarksToggled(false);
		return;
	}
	const bool signalLike = kind == QLatin1String("signal")
		|| kind == QLatin1String("port");
	// 单元行（module/interface/package/class）本身也是「模块」入口：本模块行同样
	// 要给「绘制模块图」，不必先钻到某个例化行才有。
	const QString unitKind = item->data(0, Qt::UserRole + 4).toString();
	const bool moduleLike = kind == QLatin1String("module")
		|| kind == QLatin1String("instance")
		|| (kind == QLatin1String("unit") && unitKind == QLatin1String("module"));
	if (!signalLike && !moduleLike)
		return;
	// 隐式分组里的信号：除了普通信号动作，还给「补该信号 / 补本文件全部」。
	QTreeWidgetItem *group = item->parent();
	const bool underImplicit = group
		&& group->data(0, Qt::UserRole + 1).toString() == QLatin1String("implicitGroup");
	QMenu menu(this);
	QAction *fixThis = nullptr;
	QAction *fixAll = nullptr;
	if (underImplicit) {
		fixThis = menu.addAction(QStringLiteral("补上 wire 声明（%1）").arg(name));
		fixAll = menu.addAction(QStringLiteral("补上 wire 声明（本文件全部 %1 处）")
			.arg(group->childCount()));
		menu.addSeparator();
	}
	QAction *copySignalPath = nullptr;
	QAction *add = nullptr;
	QAction *draw = nullptr;
	QAction *wireUp = nullptr;
	if (signalLike) {
		copySignalPath = menu.addAction(QStringLiteral("复制信号路径"));
		copySignalPath->setToolTip(QStringLiteral(
			"复制当前项目层次选择 + 该信号/端口名；无项目时回退模块名 + 信号名"));
		add = menu.addAction(QStringLiteral("加入模块图"));
		add->setToolTip(QStringLiteral("把该信号加入当前文件的模块图（必要时自动打开）"));
		if (kind == QLatin1String("port")) {
			wireUp = menu.addAction(QStringLiteral("从此端口接线…"));
			wireUp->setToolTip(QStringLiteral("把 %1 连到另一个模块").arg(name));
		}
	} else {
		draw = menu.addAction(QStringLiteral("绘制模块图"));
		draw->setToolTip(kind == QLatin1String("unit")
			? QStringLiteral("绘制本模块 %1 的模块图").arg(name)
			: QStringLiteral("实例优先按实例展开；找不到层次时回退到模块定义"));
		wireUp = menu.addAction(QStringLiteral("接线到其他模块…"));
		wireUp->setToolTip(QStringLiteral("在本模块的模块图里把两个子实例连起来"));
	}
	const QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
	if (chosen && chosen == fixThis)
		emit implicitFixRequested(name);
	else if (chosen && chosen == fixAll)
		emit implicitFixRequested(QString());
	else if (chosen == copySignalPath)
		emit copySignalPathRequested(name, item->data(0, Qt::UserRole).toInt());
	else if (chosen == add)
		emit addToDiagramRequested(name, item->data(0, Qt::UserRole).toInt());
	else if (chosen == wireUp) {
		// 端口行的模块名要从祖先行取（端口项本身只带端口名）。
		QString moduleName;
		for (QTreeWidgetItem *probe = item; probe; probe = probe->parent()) {
			const QString probeKind = probe->data(0, Qt::UserRole + 1).toString();
			if (probeKind == QLatin1String("module") || probeKind == QLatin1String("unit")) {
				moduleName = probe->data(0, Qt::UserRole + 2).toString();
				break;
			}
		}
		emit wireUpRequested(moduleName.isEmpty() ? name : moduleName,
			kind == QLatin1String("port") ? name : QString());
	}
	else if (chosen == draw) {
		const QString instanceModule = item->data(0, Qt::UserRole + 3).toString();
		if (kind == QLatin1String("instance") && !instanceModule.isEmpty())
			emit drawModuleDiagramRequested(instanceModule, name, true);
		else
			emit drawModuleDiagramRequested(name, name, false);
	}
}

void OutlinePanel::setStatusLine(const QString &summary, const QString &tooltip, bool warning) {
	m_statusTier = warning ? SemanticTier::Warning : SemanticTier::Success;
	m_statusSummary = summary;
	m_statusTooltip = tooltip;
	emitStatusLine();
}

void OutlinePanel::emitStatusLine() {
	if (!m_status)
		return;
	if (m_statusSummary.isEmpty()) {
		m_status->clear();
		m_status->setToolTip(QString());
		return;
	}
	const QString icon = statusIconHtml(m_statusTier);
	const QString summary = m_statusSummary.toHtmlEscaped();
	m_status->setText(icon.isEmpty() ? summary
		: QStringLiteral("%1 %2").arg(icon, summary));
	m_status->setToolTip(m_statusTooltip);
}

void OutlinePanel::refreshStatusColor() {
	emitStatusLine();
}

void OutlinePanel::setInputController(TextInputController *controller) {
	if (m_filter)
		m_filter->setInputController(controller);
}

void OutlinePanel::setBuiltinInputEnabled(bool enabled) {
	if (m_filter)
		m_filter->setBuiltinInputEnabled(enabled);
}

void OutlinePanel::clear() {
	// 只清视图：展开记忆留着，切回这个文件时还能按原样铺开。
	m_memory.captureBeforeRebuild(m_tree);
	// clear() 会发 currentItemChanged(nullptr)：别让它把刚记下的当前项冲掉。
	m_memory.beginProgrammatic();
	m_tree->clear();
	m_memory.endProgrammatic();
	m_statusSummary.clear();
	m_statusTooltip.clear();
	m_status->clear();
	m_status->setToolTip(QString());
}

void OutlinePanel::applyFilter(const QString &text) {
	const QString needle = text.trimmed();
	if (m_delegate)
		m_delegate->setNeedle(needle);
	if (needle.isEmpty()) {
		for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
			filterTreeItem(m_tree->topLevelItem(i), needle, false);
		// 清空过滤：过滤期间被强制展开的分组回到用户留下的状态（没动过的回默认）。
		m_memory.restore(m_tree, false, false);
		m_tree->viewport()->update();
		return;
	}
	// 命中处必须展开才看得见；这是程序化展开，不能记进用户展开记忆，
	// 否则清空过滤后分组会一直停在「被过滤撑开」的形状。
	m_memory.beginProgrammatic();
	for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
		filterTreeItem(m_tree->topLevelItem(i), needle, false);
	m_memory.endProgrammatic();
	m_tree->viewport()->update();
}

void OutlinePanel::beginRebuild(const QString &sourceKey) {
	if (sourceKey != m_sourceKey) {
		m_memory.reset();
		m_sourceKey = sourceKey;
	}
	m_memory.captureBeforeRebuild(m_tree);
	m_memory.beginProgrammatic();
}

void OutlinePanel::finishRebuild() {
	m_memory.snapshotDefaults(m_tree);
	m_memory.endProgrammatic();
	m_memory.restore(m_tree);
}

bool OutlinePanel::focusSignal(const QString &text, QString *matched) {
	const QStringList candidates = identifierCandidates(text);
	if (candidates.isEmpty())
		return false;
	QTreeWidgetItem *item = nullptr;
	// 信号优先；端口在模块边界同样是被选中的“信号”，作为第二优先级。
	for (const QString &kind : {QStringLiteral("signal"), QStringLiteral("port")}) {
		for (Qt::CaseSensitivity sensitivity : {Qt::CaseSensitive, Qt::CaseInsensitive}) {
			item = findNamedItem(m_tree, candidates, kind, sensitivity);
			if (item)
				break;
		}
		if (item)
			break;
	}
	if (!item)
		return false;
	if (itemHiddenWithAncestors(item) && m_filter)
		m_filter->clear();
	for (QTreeWidgetItem *parent = item->parent(); parent; parent = parent->parent())
		parent->setExpanded(true);
	// 主动定位优先：取消上一轮重建排队的滚动还原，别把视图拉回原处。
	m_memory.cancelScrollRestore();
	m_tree->setCurrentItem(item);
	m_tree->scrollToItem(item, QAbstractItemView::PositionAtCenter);
	m_tree->setFocus();
	if (matched)
		*matched = item->data(0, Qt::UserRole + 2).toString();
	return true;
}

void OutlinePanel::setUnavailable(const QString &reason) {
	m_memory.captureBeforeRebuild(m_tree);
	// 同 clear()：保留刚记下的当前项，不被 currentItemChanged(nullptr) 冲掉。
	m_memory.beginProgrammatic();
	m_tree->clear();
	m_memory.endProgrammatic();
	const QString shortReason = reason.section(QStringLiteral("："), 0, 0);
	setStatusLine(QStringLiteral("结构解析不可用：%1").arg(shortReason), reason, true);
}

void OutlinePanel::setDocument(const hdl::HdlDocument &document, const QString &sourceKey) {
	beginRebuild(sourceKey);
	m_tree->clear();
	for (const hdl::HdlUnit &unit : document.units)
		addUnit(unit, document);

	// 类外定义的方法（foo::bar）与 $unit 作用域函数不属于任何单元，放在根级分组。
	if (!document.externalRoutines.isEmpty()) {
		auto *group = makeItem(nullptr, m_tree,
			QStringLiteral("外部函数/任务 (%1)").arg(document.externalRoutines.size()),
			document.externalRoutines.first().line, QStringLiteral("group"));
		group->setToolTip(0, QStringLiteral("类外定义的 类名::方法 与文件级 function/task"));
		for (const hdl::HdlRoutine &routine : document.externalRoutines) {
			const QString name = routine.scope.isEmpty()
				? routine.name
				: routine.scope + QStringLiteral("::") + routine.name;
			makeItem(group, m_tree, QStringLiteral("%1 %2").arg(routine.kind, name),
				routine.line, QStringLiteral("routine"), name);
		}
	}

	QStringList counts;
	if (!document.units.isEmpty())
		counts << QStringLiteral("%1 个结构单元").arg(document.units.size());
	if (!document.externalRoutines.isEmpty())
		counts << QStringLiteral("%1 个外部函数/任务").arg(document.externalRoutines.size());
	if (counts.isEmpty()) {
		const QString detail = document.notes.isEmpty()
			? QStringLiteral("未识别到 module/interface/package/class 结构")
			: document.notes.join(QLatin1Char('\n'));
		setStatusLine(QStringLiteral("未识别到结构"), detail, true);
	} else if (document.notes.isEmpty()) {
		setStatusLine(counts.join(QStringLiteral(" · ")),
			QStringLiteral("当前文件共 %1，未发现解析提示。")
				.arg(counts.join(QStringLiteral("、"))), false);
	} else {
		setStatusLine(QStringLiteral("%1 · %2 条提示")
			.arg(counts.join(QStringLiteral(" · "))).arg(document.notes.size()),
			document.notes.join(QLatin1Char('\n')), true);
	}
	finishRebuild();
	applyFilter(m_filter ? m_filter->text() : QString());
}

void OutlinePanel::addUnit(const hdl::HdlUnit &unit, const hdl::HdlDocument &document) {
	QString title = QStringLiteral("%1 %2").arg(unit.kind, unit.name);
	if (!unit.closed())
		title += QStringLiteral("（未闭合）");
	auto *unitItem = makeItem(nullptr, m_tree, title, unit.line, QStringLiteral("unit"), unit.name);
	// 记录 HDL 单元种类：右键「绘制模块图」只对 module 单元出现（package/class 无模块图可言）。
	unitItem->setData(0, Qt::UserRole + 4, unit.kind);

	// 分组默认全部折叠，只有「隐式」展开：隐式线网值得先看一眼，其余的按需展开。
	if (!unit.params.isEmpty()) {
		auto *group = makeItem(unitItem, m_tree, QStringLiteral("参数 (%1)").arg(unit.params.size()),
			unit.params.first().line, QStringLiteral("group"));
		for (const hdl::HdlNamed &param : unit.params)
			makeItem(group, m_tree, namedText(param), param.line, QStringLiteral("param"), param.name);
	}
	if (!unit.instances.isEmpty()) {
		auto *group = makeItem(unitItem, m_tree,
			QStringLiteral("子模块 (%1)").arg(unit.instances.size()),
			unit.instances.first().line, QStringLiteral("group"));
		for (const hdl::HdlInstance &instance : unit.instances) {
			QString text = QStringLiteral("%1 : %2").arg(instance.instanceName, instance.moduleName);
			if (instance.inGenerate)
				text += QStringLiteral("  [generate]");
			if (instance.arrayed)
				text += QStringLiteral("  [数组]");
			auto *item = makeItem(group, m_tree, text, instance.line,
				QStringLiteral("instance"), instance.instanceName);
			item->setData(0, Qt::UserRole + 3, instance.moduleName);
		}
	}
	if (!unit.ports.isEmpty()) {
		auto *group = makeItem(unitItem, m_tree, QStringLiteral("端口 (%1)").arg(unit.ports.size()),
			unit.ports.first().line, QStringLiteral("group"));
		for (const hdl::HdlPort &port : unit.ports)
			makeItem(group, m_tree, portText(port), port.line, QStringLiteral("port"), port.name);
	}
	// 隐式线网：只作为实例端口连接表达式出现、本模块从未声明。放在「信号」之前，
	// 因为「看起来有、其实没声明」比正常信号更值得注意。单一来源 findImplicitNets()。
	const QVector<hdl::HdlImplicitNet> nets = hdl::findImplicitNets(unit, document);
	if (!nets.isEmpty()) {
		QVector<hdl::HdlImplicitNet> heads;
		for (const hdl::HdlImplicitNet &net : nets) {
			bool seen = false;
			for (const hdl::HdlImplicitNet &head : heads) {
				if (head.name == net.name) {
					seen = true;
					break;
				}
			}
			if (!seen)
				heads.append(net);
		}
		auto *group = makeItem(unitItem, m_tree,
			QStringLiteral("隐式 (%1)").arg(heads.size()),
			heads.first().line, QStringLiteral("implicitGroup"), unit.name);
		// 组名用提示档颜色：要提醒但不是报错，红色只留给错误（见 docs/语义色档位.md）。
		group->setForeground(0, QBrush(semanticColor(SemanticTier::Notice)));
		for (const hdl::HdlImplicitNet &head : heads) {
			QStringList occurrences;
			int count = 0;
			for (const hdl::HdlImplicitNet &net : nets) {
				if (net.name != head.name)
					continue;
				++count;
				if (occurrences.size() < 6) {
					occurrences << QStringLiteral("· %1%2（第 %3 行）")
						.arg(net.instance,
							net.port.isEmpty() ? QString() : QStringLiteral(" .%1").arg(net.port),
							QString::number(net.line + 1));
				}
			}
			QString text = head.name;
			if (count > 1)
				text += QStringLiteral("  [%1 处]").arg(count);
			auto *item = makeItem(group, m_tree, text, head.line,
				QStringLiteral("signal"), head.name);
			QString tooltip = QStringLiteral(
				"未在本模块声明，按 1-bit 隐式线网处理。\n出现位置：\n%1")
				.arg(occurrences.join(QLatin1Char('\n')));
			if (count > occurrences.size())
				tooltip += QStringLiteral("\n… 另有 %1 处").arg(count - occurrences.size());
			item->setToolTip(0, tooltip);
		}
		group->setExpanded(true);
	}
	if (!unit.declarations.isEmpty()) {
		auto *group = makeItem(unitItem, m_tree, QStringLiteral("信号 (%1)").arg(unit.declarations.size()),
			unit.declarations.first().line, QStringLiteral("group"));
		for (const hdl::HdlNamed &named : unit.declarations)
			makeItem(group, m_tree, namedText(named), named.line, QStringLiteral("signal"), named.name);
	}
	if (!unit.routines.isEmpty()) {
		auto *group = makeItem(unitItem, m_tree, QStringLiteral("函数/任务 (%1)").arg(unit.routines.size()),
			unit.routines.first().line, QStringLiteral("group"));
		for (const hdl::HdlRoutine &routine : unit.routines)
			makeItem(group, m_tree, QStringLiteral("%1 %2").arg(routine.kind, routine.name),
				routine.line, QStringLiteral("routine"), routine.name);
	}
	unitItem->setExpanded(true);
}

void OutlinePanel::setEntries(const QVector<outline::Entry> &entries, const QString &summary,
	const QString &tooltip, bool warning, const QString &sourceKey) {
	beginRebuild(sourceKey);
	m_tree->clear();
	for (const outline::Entry &entry : entries)
		addEntry(nullptr, entry);
	setStatusLine(summary, tooltip, warning);
	finishRebuild();
	applyFilter(m_filter ? m_filter->text() : QString());
}

void OutlinePanel::addEntry(QTreeWidgetItem *parent, const outline::Entry &entry) {
	auto *item = makeItem(parent, m_tree, entry.text, entry.line, entry.kind, entry.name);
	if (!entry.tooltip.isEmpty())
		item->setToolTip(0, entry.tooltip);
	for (const outline::Entry &child : entry.children)
		addEntry(item, child);
	// 类/函数带子项时默认展开：大纲主体就是方法列表，再点一层才看得到不划算。
	if (!entry.children.isEmpty())
		item->setExpanded(true);
}

void OutlinePanel::setPanelDock(QDockWidget *dock) {
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
}

} // namespace svedit
