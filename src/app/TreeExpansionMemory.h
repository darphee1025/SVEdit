// 树形面板的展开状态记忆：大纲 / 项目层次 / UVM 层次三块共用。
//
// 这些面板每次重建都是 clear() + 重新填充，视图里的展开位、当前项、滚动位置随之丢失，
// 于是「刷新一下 / 文件在磁盘上变了 / 清空过滤框」都会把用户手动展开的节点折回去。
// 这里把三样都按稳定键记住，重建后还原：
//   - 展开位：监听 itemExpanded / itemCollapsed 实时记录用户意图（点三角、面板的
//     全展开/全折叠按钮都算）；重建时的默认展开与过滤强制展开包在 beginProgrammatic()
//     里，不记进记忆。
//   - 当前项与滚动位置：captureBeforeRebuild() 在 clear() 之前取。
// 还原时只覆盖记忆里出现过的键，其余节点回到本次构建的默认展开
// （snapshotDefaults() 在构建刚结束、还原之前把默认展开记到每一行上）。
// 换文档 / 换项目 / 换聚焦子树时调用 reset()，下一次构建完全按默认。
//
// 键由各面板自己的 labelOf 给出（实例路径、文件路径、大纲 kind+名称），再用
// 「祖先链 + 同标签兄弟序号」拼成整行唯一键，同名兄弟互不串状态。
#pragma once

#include <QHash>
#include <QPointer>
#include <QScrollBar>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QTreeWidget>
#include <QTreeWidgetItem>
#include <QTreeWidgetItemIterator>
#include <QVariant>

#include <functional>

namespace svedit {

class TreeExpansionMemory {
public:
	using KeyOf = std::function<QString(QTreeWidgetItem *)>;

	/// 每行「构建默认展开」用的角色。各面板自己的角色都在 Qt::UserRole + 20 以内。
	static constexpr int kDefaultExpandedRole = Qt::UserRole + 40;

	TreeExpansionMemory() = default;
	TreeExpansionMemory(const TreeExpansionMemory &) = delete;
	TreeExpansionMemory &operator=(const TreeExpansionMemory &) = delete;
	~TreeExpansionMemory() { detach(); }

	/// 接上树并开始记录展开位；labelOf 返回空串的行（及其子树）不参与记忆。
	void attach(QTreeWidget *tree, KeyOf labelOf) {
		detach();
		m_labelOf = std::move(labelOf);
		if (!tree)
			return;
		m_expandedConn = QObject::connect(tree, &QTreeWidget::itemExpanded, tree,
			[this](QTreeWidgetItem *item) { recordExpanded(item, true); });
		m_collapsedConn = QObject::connect(tree, &QTreeWidget::itemCollapsed, tree,
			[this](QTreeWidgetItem *item) { recordExpanded(item, false); });
		m_currentConn = QObject::connect(tree, &QTreeWidget::currentItemChanged, tree,
			[this](QTreeWidgetItem *current, QTreeWidgetItem *) { recordCurrent(current); });
	}

	void detach() {
		if (m_expandedConn)
			QObject::disconnect(m_expandedConn);
		if (m_collapsedConn)
			QObject::disconnect(m_collapsedConn);
		if (m_currentConn)
			QObject::disconnect(m_currentConn);
		m_expandedConn = QMetaObject::Connection();
		m_collapsedConn = QMetaObject::Connection();
		m_currentConn = QMetaObject::Connection();
		if (m_scrollTimer) {
			m_scrollTimer->stop();
			m_scrollTimer->deleteLater();
		}
		m_scrollTimer = nullptr;
		m_labelOf = nullptr;
		m_keys.clear();
	}

	/// 程序化改展开位（重建、过滤强制展开）期间不要记进记忆。
	void beginProgrammatic() { ++m_programmatic; }
	void endProgrammatic() { if (m_programmatic > 0) --m_programmatic; }

	/// clear() 之前调用：记下当前项与竖直滚动位置。
	void captureBeforeRebuild(QTreeWidget *tree) {
		if (!tree)
			return;
		rebuildKeys(tree);
		QTreeWidgetItem *current = tree->currentItem();
		m_currentKey = current ? m_keys.value(current) : QString();
		QScrollBar *bar = tree->verticalScrollBar();
		m_scroll = bar ? bar->value() : 0;
		// 行马上要销毁：键缓存必须清掉，免得新行复用了旧地址拿到过期键。
		m_keys.clear();
	}

	/// 构建刚结束（还原之前）调用：把每行此刻的展开位记成默认值。
	void snapshotDefaults(QTreeWidget *tree) {
		if (!tree)
			return;
		for (QTreeWidgetItemIterator it(tree); *it; ++it) {
			QTreeWidgetItem *item = *it;
			if (item->childCount() == 0)
				continue;
			item->setData(0, kDefaultExpandedRole, item->isExpanded());
		}
	}

	/// 按记忆还原展开位（未命中的行回到本次构建的默认）、当前项与滚动位置。
	/// 返回命中的键数；过滤框清空时传 false/false，只要展开位。
	int restore(QTreeWidget *tree, bool restoreCurrent = true, bool restoreScroll = true) {
		m_restoredCurrent = false;
		if (!tree)
			return 0;
		rebuildKeys(tree);
		int hits = 0;
		++m_programmatic;
		for (QTreeWidgetItemIterator it(tree); *it; ++it) {
			QTreeWidgetItem *item = *it;
			if (item->childCount() == 0)
				continue;
			const QString key = m_keys.value(item);
			if (!key.isEmpty()) {
				const auto found = m_states.constFind(key);
				if (found != m_states.constEnd()) {
					item->setExpanded(found.value());
					++hits;
					continue;
				}
			}
			const QVariant fallback = item->data(0, kDefaultExpandedRole);
			if (fallback.isValid())
				item->setExpanded(fallback.toBool());
		}
		QTreeWidgetItem *current = nullptr;
		if (restoreCurrent && !m_currentKey.isEmpty()) {
			for (QTreeWidgetItemIterator it(tree); *it; ++it) {
				if (m_keys.value(*it) == m_currentKey) {
					current = *it;
					break;
				}
			}
		}
		--m_programmatic;
		if (current) {
			tree->setCurrentItem(current);
			m_restoredCurrent = true;
		}
		if (restoreScroll && m_scroll > 0)
			scheduleScroll(tree, m_scroll);
		return hits;
	}

	/// 上一次 restore() 是否真的把当前项还原回来了（面板据此决定要不要回退到首行）。
	bool restoredCurrentItem() const { return m_restoredCurrent; }

	/// 面板要主动定位（focusSignal / focusModule / 跳到某行）时取消排队中的滚动还原，
	/// 免得延后的 setValue 把刚滚到位的视图拉回去。
	void cancelScrollRestore() {
		if (m_scrollTimer)
			m_scrollTimer->stop();
		m_pendingScroll = 0;
	}

	/// 换文档 / 换项目 / 换聚焦子树：记忆清空，下一次构建完全按默认。
	void reset() {
		m_states.clear();
		m_keys.clear();
		m_currentKey.clear();
		m_scroll = 0;
		m_pendingScroll = 0;
		m_restoredCurrent = false;
		cancelScrollRestore();
	}

private:
	static QString segment(const QString &label, int ordinal) {
		return label + QLatin1Char('\x1f') + QString::number(ordinal);
	}

	void recordExpanded(QTreeWidgetItem *item, bool expanded) {
		if (m_programmatic > 0)
			return;
		const QString key = keyFor(item);
		if (key.isEmpty())
			return;
		m_states.insert(key, expanded);
	}

	void recordCurrent(QTreeWidgetItem *current) {
		if (m_programmatic > 0)
			return;
		m_currentKey = current ? keyFor(current) : QString();
	}

	/// 一次遍历给整棵树算键（标签只算一次，避免逐行重复扫兄弟）。
	void rebuildKeys(QTreeWidget *tree) {
		m_keys.clear();
		if (!tree || !m_labelOf)
			return;
		std::function<void(QTreeWidgetItem *, const QString &)> walk =
			[&](QTreeWidgetItem *parent, const QString &parentKey) {
				QHash<QString, int> seen;
				const int count = parent ? parent->childCount() : tree->topLevelItemCount();
				for (int i = 0; i < count; ++i) {
					QTreeWidgetItem *child = parent ? parent->child(i) : tree->topLevelItem(i);
					const QString label = m_labelOf(child);
					if (label.isEmpty())
						continue; // 这一行（及其子树）不参与记忆
					const int ordinal = seen[label]++;
					const QString key = parentKey.isEmpty()
						? segment(label, ordinal)
						: parentKey + QChar(0x1e) + segment(label, ordinal);
					m_keys.insert(child, key);
					walk(child, key);
				}
			};
		walk(nullptr, QString());
	}

	/// 单行按键：优先查缓存；构建后新增的行按祖先链现算。
	QString keyFor(QTreeWidgetItem *item) const {
		if (!item || !m_labelOf)
			return QString();
		const auto cached = m_keys.constFind(item);
		if (cached != m_keys.constEnd())
			return cached.value();
		QStringList parts;
		for (QTreeWidgetItem *probe = item; probe; probe = probe->parent()) {
			const QString label = m_labelOf(probe);
			if (label.isEmpty())
				return QString();
			const QTreeWidgetItem *parent = probe->parent();
			QTreeWidget *tree = parent ? nullptr : probe->treeWidget();
			const int count = parent ? parent->childCount()
				: (tree ? tree->topLevelItemCount() : 0);
			int ordinal = 0;
			for (int i = 0; i < count; ++i) {
				const QTreeWidgetItem *sibling = parent ? parent->child(i)
					: tree->topLevelItem(i);
				if (sibling == probe)
					break;
				if (m_labelOf(const_cast<QTreeWidgetItem *>(sibling)) == label)
					++ordinal;
			}
			parts.prepend(segment(label, ordinal));
		}
		return parts.join(QChar(0x1e));
	}

	void scheduleScroll(QTreeWidget *tree, int value) {
		if (!tree || value <= 0)
			return;
		if (!m_scrollTimer) {
			m_scrollTimer = new QTimer(tree);
			m_scrollTimer->setSingleShot(true);
			m_scrollTimer->setInterval(0);
			QObject::connect(m_scrollTimer, &QTimer::timeout, tree, [this] {
				if (!m_scrollTimer)
					return;
				QTreeWidget *target = qobject_cast<QTreeWidget *>(m_scrollTimer->parent());
				QScrollBar *bar = target ? target->verticalScrollBar() : nullptr;
				if (bar && m_pendingScroll > 0)
					bar->setValue(m_pendingScroll);
				m_pendingScroll = 0;
			});
		}
		m_pendingScroll = value;
		m_scrollTimer->start();
	}

	KeyOf m_labelOf;
	QHash<QString, bool> m_states;
	QHash<QTreeWidgetItem *, QString> m_keys;
	QString m_currentKey;
	int m_scroll = 0;
	int m_pendingScroll = 0;
	int m_programmatic = 0;
	bool m_restoredCurrent = false;
	QPointer<QTimer> m_scrollTimer;
	QMetaObject::Connection m_expandedConn;
	QMetaObject::Connection m_collapsedConn;
	QMetaObject::Connection m_currentConn;
};

} // namespace svedit
