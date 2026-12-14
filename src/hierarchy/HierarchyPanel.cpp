#include "app/ActivationTree.h"
#include "hierarchy/HierarchyPanel.h"
#include "app/FilterHighlightDelegate.h"
#include "app/PanelMenuButton.h"
#include <QDockWidget>
#include "input/TextInputEdit.h"

#include "app/Theme.h"

#include <QBrush>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMenu>
#include <QMouseEvent>
#include <QPalette>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QLineEdit>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

namespace svedit {

namespace {

enum ItemRole {
	InstanceFileRole = Qt::UserRole,
	InstanceLineRole,
	DefinitionFileRole,
	DefinitionLineRole,
	ModuleNameRole,
	InstanceNameRole,
	FileNodeKindRole,     ///< 0=文件 1=文件列表 2=虚拟分组（uvm）
	FileListItemPathRole  ///< 文件列表/虚拟分组自身的路径（双击打开用）
};

enum FileNodeKind {
	FileNode = 0,
	FileListNode = 1,
	VirtualGroupNode = 2
};

QString locationText(const QString &path, int line) {
	if (path.isEmpty())
		return QStringLiteral("（无）");
	QString text = path;
	if (line >= 0)
		text += QStringLiteral(":%1").arg(line + 1);
	return text;
}

int warningLineAfter(const QString &text, const QString &path) {
	const QRegularExpression re(QRegularExpression::escape(path)
		+ QStringLiteral("\\s*:\\s*(\\d+)"));
	const QRegularExpressionMatch match = re.match(text);
	if (!match.hasMatch())
		return -1;
	return qMax(0, match.captured(1).toInt() - 1);
}

/// 为不携带结构化位置的提示（多来自项目配置）尽力解析出可打开的文件。
bool resolveWarningLocation(const QString &text, const QStringList &projectFiles,
	QString *file, int *line) {
	// 解析器写出的“文件:行：”前缀最精确；先按它取，路径含空格也不受影响。
	static const QRegularExpression prefixed(
		QStringLiteral(R"(^(.+?):(\d+)：[^\n]*$)"));
	const QRegularExpressionMatch prefixedMatch = prefixed.match(text);
	if (prefixedMatch.hasMatch()) {
		const QFileInfo candidate(prefixedMatch.captured(1));
		if (candidate.isFile()) {
			*file = candidate.absoluteFilePath();
			*line = qMax(0, prefixedMatch.captured(2).toInt() - 1);
			return true;
		}
	}

	QStringList paths = projectFiles;
	std::sort(paths.begin(), paths.end(), [](const QString &left, const QString &right) {
		return left.size() > right.size();
	});
	for (const QString &path : paths) {
		if (!path.isEmpty() && text.contains(path)) {
			*file = path;
			*line = warningLineAfter(text, path);
			return true;
		}
	}

	QHash<QString, QString> byName;
	QSet<QString> ambiguous;
	for (const QString &path : paths) {
		const QString name = QFileInfo(path).fileName();
		if (name.isEmpty())
			continue;
		if (byName.contains(name) && byName.value(name) != path)
			ambiguous.insert(name);
		else
			byName.insert(name, path);
	}
	for (auto it = byName.cbegin(); it != byName.cend(); ++it) {
		if (ambiguous.contains(it.key()))
			continue;
		const QRegularExpression re(QStringLiteral("(?:^|[^\\w./])%1(?![\\w.])"
			"(?:\\s*:\\s*(\\d+))?").arg(QRegularExpression::escape(it.key())));
		const QRegularExpressionMatch match = re.match(text);
		if (!match.hasMatch())
			continue;
		*file = it.value();
		*line = match.captured(1).isEmpty() ? warningLineAfter(text, it.value())
			: qMax(0, match.captured(1).toInt() - 1);
		return true;
	}

	static const QRegularExpression absolutePath(
		QStringLiteral(R"((/[^\s:;,，；、"()（）\[\]{}<>]+))"));
	auto matches = absolutePath.globalMatch(text);
	while (matches.hasNext()) {
		const QRegularExpressionMatch match = matches.next();
		QString candidate = match.captured(1);
		while (!candidate.isEmpty() && QStringLiteral(".,;，。；、)").contains(candidate.back()))
			candidate.chop(1);
		const QFileInfo info(candidate);
		if (!info.isFile())
			continue;
		*file = info.absoluteFilePath();
		*line = warningLineAfter(text, candidate);
		return true;
	}
	return false;
}

QString warningLocationLabel(const QString &file, int line) {
	if (file.isEmpty())
		return QStringLiteral("—");
	QString label = QFileInfo(file).fileName();
	if (line >= 0)
		label += QStringLiteral(":%1").arg(line + 1);
	return label;
}

/// 模块树展开记忆用的行标签：实例名（顶层行没有实例名，用模块名）。
QString moduleTreeLabel(QTreeWidgetItem *item) {
	if (!item)
		return QString();
	QString name = item->data(0, InstanceNameRole).toString();
	if (name.isEmpty())
		name = item->data(0, ModuleNameRole).toString();
	return name;
}

/// 文件视图展开记忆用的行标签：节点种类 + 路径（虚拟分组只有标题，去掉尾部计数）。
QString fileTreeLabel(QTreeWidgetItem *item) {
	if (!item)
		return QString();
	const int kind = item->data(0, FileNodeKindRole).toInt();
	QString path = item->data(0, FileListItemPathRole).toString();
	if (path.isEmpty())
		path = item->data(0, DefinitionFileRole).toString();
	if (path.isEmpty()) {
		path = item->text(0);
		if (path.endsWith(QLatin1Char(')'))) {
			const int paren = path.lastIndexOf(QStringLiteral(" ("));
			if (paren > 0)
				path = path.left(paren);
		}
	}
	return QString::number(kind) + QLatin1Char('\x1f') + path;
}

} // namespace

HierarchyPanel::HierarchyPanel(QWidget *parent)
	: QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(3);

	auto *header = new QHBoxLayout();
	header->setContentsMargins(0, 0, 0, 0);
	header->setSpacing(2);
	m_modeButton = new CompactToolButton(this);
	m_modeButton->setObjectName(QStringLiteral("hierarchyModeButton"));
	m_modeButton->setText(QStringLiteral("模块层次"));	stylePanelHeaderButton(m_modeButton);
	connect(m_modeButton, &QToolButton::clicked, this, [this] {
		const bool showFiles = m_stack->currentIndex() == 0;
		m_stack->setCurrentIndex(showFiles ? 1 : 0);
		updateModeButton();
		currentTree()->setFocus();
	});
	header->addWidget(m_modeButton);
	m_topButton = new CompactToolButton(this);
	m_topButton->setObjectName(QStringLiteral("hierarchyTopButton"));
	m_topButton->setText(QStringLiteral("TOP"));
	m_topButton->setToolTip(QStringLiteral("恢复完整项目层次（取消模块聚焦）"));
	stylePanelHeaderButton(m_topButton);
	m_topButton->setEnabled(false);
	connect(m_topButton, &QToolButton::clicked, this, &HierarchyPanel::clearModuleFocus);
	header->addWidget(m_topButton);
	auto *expandAll = new CompactToolButton(this);
	expandAll->setObjectName(QStringLiteral("hierarchyExpandAll"));
	expandAll->setText(QStringLiteral("全展开"));
	expandAll->setToolTip(QStringLiteral("展开当前树的全部节点"));
	stylePanelHeaderButton(expandAll);
	connect(expandAll, &QToolButton::clicked, this, [this] { currentTree()->expandAll(); });
	header->addWidget(expandAll);
	auto *collapseAll = new CompactToolButton(this);
	collapseAll->setObjectName(QStringLiteral("hierarchyCollapseAll"));
	collapseAll->setText(QStringLiteral("全折叠"));
	collapseAll->setToolTip(QStringLiteral("折叠当前树的全部节点"));
	stylePanelHeaderButton(collapseAll);
	connect(collapseAll, &QToolButton::clicked, this, [this] { currentTree()->collapseAll(); });
	header->addWidget(collapseAll);
	m_refresh = new CompactToolButton(this);
	m_refresh->setText(QStringLiteral("刷新"));
	m_refresh->setToolTip(QStringLiteral("重新读取 .svedit-project / .f 与源文件"));
	stylePanelHeaderButton(m_refresh);
	m_refresh->setEnabled(false);
	connect(m_refresh, &QToolButton::clicked, this, &HierarchyPanel::refreshRequested);
	header->addWidget(m_refresh);
	header->addStretch(1);
	// 面板菜单：替代 dock 标题栏的浮动/关闭两颗按钮（绑定 dock 后才出现）
	m_panelMenu = new PanelMenuButton(this);
	header->addWidget(m_panelMenu);
	layout->addLayout(header);

	m_filter = new TextInputEdit(this);
	m_filter->setObjectName(QStringLiteral("hierarchyFilter"));
	m_filter->setPlaceholderText(QStringLiteral("过滤模块/文件…"));
	m_filter->setClearButtonEnabled(true);
	connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &) { applyFilter(); });
	layout->addWidget(m_filter);

	m_stack = new QStackedWidget(this);
	m_tree = new ActivationTree(this);
	m_tree->setObjectName(QStringLiteral("hierarchyTree"));
	m_tree->setHeaderHidden(true);
	m_tree->setUniformRowHeights(true);
	m_tree->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_tree->setSelectionMode(QAbstractItemView::SingleSelection);
	m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_tree->header()->setStretchLastSection(true);
	connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item, int) {
		activateItem(item, false);
	});
	connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
		activateItem(item, true);
	});
	connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
		activateItem(item, true);
	});
	m_tree->setToolTip(QStringLiteral("单击查看例化处，双击 / Enter 打开模块定义"));
	connect(m_tree, &QWidget::customContextMenuRequested, this, &HierarchyPanel::showContextMenu);
	m_stack->addWidget(m_tree);

	m_files = new ActivationTree(this);
	m_files->setObjectName(QStringLiteral("hierarchyFiles"));
	m_files->setHeaderHidden(true);
	m_files->setUniformRowHeights(true);
	m_files->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_files->setSelectionMode(QAbstractItemView::SingleSelection);
	m_files->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_files->header()->setStretchLastSection(true);
	connect(m_files, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item, int) {
		activateFileItem(item, false);
	});
	connect(m_files, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item, int) {
		activateFileItem(item, true);
	});
	m_stack->addWidget(m_files);
	layout->addWidget(m_stack, 1);

	// 展开记忆：刷新项目、文件在磁盘上变化、重新分析都会重建这两棵树，
	// 重建后按用户留下的展开形状铺开，而不是一律回到一层。
	m_treeMemory.attach(m_tree, moduleTreeLabel);
	m_filesMemory.attach(m_files, fileTreeLabel);
	// 筛选命中：两个视图共用一个绘制口径（命中子串加粗换强调色）。
	m_treeDelegate = new FilterHighlightDelegate(m_tree);
	m_tree->setItemDelegate(m_treeDelegate);
	m_filesDelegate = new FilterHighlightDelegate(m_files);
	m_files->setItemDelegate(m_filesDelegate);

	m_status = new QLabel(this);
	m_status->setObjectName(QStringLiteral("hierarchyStatus"));
	m_status->setWordWrap(false);
	m_status->setTextFormat(Qt::RichText);
	m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_status->installEventFilter(this);
	layout->addWidget(m_status);

	m_infoMenu = new QMenu(this);
	m_infoMenu->setObjectName(QStringLiteral("hierarchyInfoMenu"));
	m_infoTimer = new QTimer(this);
	m_infoTimer->setSingleShot(true);
	m_infoTimer->setInterval(250);
	connect(m_infoTimer, &QTimer::timeout, this, &HierarchyPanel::showInfoMenu);

	clear();
}

void HierarchyPanel::setInputController(TextInputController *controller) {
	if (m_filter)
		m_filter->setInputController(controller);
}

void HierarchyPanel::setBuiltinInputEnabled(bool enabled) {
	if (m_filter)
		m_filter->setBuiltinInputEnabled(enabled);
}

void HierarchyPanel::clear() {
	// 记忆随视图一起作废：清空后是「未加载项目」状态。
	m_treeMemory.reset();
	m_filesMemory.reset();
	m_projectKey.clear();
	m_tree->clear();
	m_files->clear();
	m_roots.clear();
	m_focusModule.clear();
	if (m_topButton)
		m_topButton->setEnabled(false);
	m_stack->setCurrentIndex(0);
	m_fileCount = 0;
	m_missingCount = 0;
	m_moduleCount = 0;
	m_instanceCount = 0;
	m_unresolvedCount = 0;
	m_duplicateCount = 0;
	m_warnings.clear();
	m_warningInfos.clear();
	m_projectFiles.clear();
	m_projectLoaded = false;
	if (m_infoTimer)
		m_infoTimer->stop();
	if (m_infoMenu)
		m_infoMenu->hide();
	updateModeButton();
	setStatusLine(SemanticTier::Success, QStringLiteral("未加载项目"),
		QStringLiteral("当前没有打开 .svedit-project 或 .f 项目文件。"));
	m_refresh->setEnabled(false);
	if (m_filter)
		m_filter->clear();
}

void HierarchyPanel::setProject(const project::ResolvedProject &project,
	const project::ProjectIndex &index) {
	// 换项目（含从 .f 临时项目切到正式项目）：上一次的展开记忆不再适用。
	const QString projectKey = project.config.filePath.isEmpty()
		? project.config.baseDir : project.config.filePath;
	if (projectKey != m_projectKey) {
		m_treeMemory.reset();
		m_filesMemory.reset();
		m_projectKey = projectKey;
	}
	m_roots = index.roots();
	m_focusModule.clear();
	updateFocusButton();
	rebuildTree();

	// 文件视图：顶层是项目配置项（-file / -f），.f 按嵌套逐级展开，文件按 include 关系下钻。
	populateFileTree(project, index);
	applyFilter();
	m_moduleCount = index.moduleCount();
	m_instanceCount = index.instanceCount();
	m_unresolvedCount = index.unresolvedCount();
	m_duplicateCount = index.duplicateCount();
	m_projectLoaded = true;
	updateModeButton();
	m_refresh->setEnabled(true);

	QStringList warnings = index.warnings();
	m_projectFiles = project.files;
	m_warningInfos.clear();
	if (m_missingCount > 0) {
		const QString summary = QStringLiteral("缺失 %1 个文件").arg(m_missingCount);
		warnings.prepend(summary);
		m_warningInfos.append({ summary, QString(), -1 });
	}
	const QVector<project::ProjectIndex::Warning> &details = index.warningDetails();
	if (details.size() == index.warnings().size()) {
		for (const project::ProjectIndex::Warning &detail : details) {
			WarningInfo info{ detail.message, detail.file, detail.line };
			if (info.file.isEmpty()) {
				resolveWarningLocation(info.text, m_projectFiles, &info.file, &info.line);
			} else if (info.line < 0) {
				info.line = warningLineAfter(info.text, info.file);
			}
			m_warningInfos.append(info);
		}
	} else {
		for (const QString &message : index.warnings()) {
			WarningInfo info{ message, QString(), -1 };
			resolveWarningLocation(message, m_projectFiles, &info.file, &info.line);
			m_warningInfos.append(info);
		}
	}
	const SemanticTier tier = warnings.isEmpty() ? SemanticTier::Success : SemanticTier::Warning;
	const QString summary = warnings.isEmpty()
		? QStringLiteral("%1 个文件 · %2 个模块")
			.arg(m_fileCount).arg(index.moduleCount())
		: QStringLiteral("%1 个文件 · %2 条警告")
			.arg(m_fileCount).arg(warnings.size());
	m_warnings = warnings;
	QStringList tooltip;
	tooltip << QStringLiteral("%1 个文件（项目 %2，含 UVM %3；include 发现 %4；缺失 %5） · %6 个模块 · %7 个实例")
		.arg(m_fileCount).arg(project.files.size()).arg(project.uvmFiles.size())
		.arg(std::max(0, m_fileCount - int(project.files.size())))
		.arg(m_missingCount).arg(m_moduleCount).arg(m_instanceCount);
	if (m_unresolvedCount > 0)
		tooltip << QStringLiteral("未解析 %1 个实例").arg(m_unresolvedCount);
	if (m_duplicateCount > 0)
		tooltip << QStringLiteral("重复定义 %1 个模块").arg(m_duplicateCount);
	tooltip << (m_warnings.isEmpty()
		? QStringLiteral("悬停查看项目信息，点击打开完整信息窗口")
		: QStringLiteral("%1 条项目提示：悬停显示前 10 条，点击打开完整信息窗口")
			.arg(m_warnings.size()));
	setStatusLine(tier, summary, tooltip.join(QLatin1Char('\n')));
}

void HierarchyPanel::populateFileTree(const project::ResolvedProject &project,
	const project::ProjectIndex &index) {
	m_filesMemory.captureBeforeRebuild(m_files);
	m_filesMemory.beginProgrammatic();
	m_files->clear();
	QHash<QString, QVector<project::FileListEntry>> entriesByParent;
	for (const project::FileListEntry &entry : project.fileListEntries)
		entriesByParent[entry.parent].append(entry);
	for (auto it = entriesByParent.begin(); it != entriesByParent.end(); ++it) {
		std::sort(it->begin(), it->end(), [](const project::FileListEntry &a,
			const project::FileListEntry &b) { return a.order < b.order; });
	}
	QSet<QString> missing;
	for (const QString &path : project.missingFiles)
		missing.insert(QFileInfo(path).absoluteFilePath());

	QSet<QString> counted;
	QSet<QString> missingCounted;
	auto fillFileItem = [&](QTreeWidgetItem *item, const QString &path,
		const QString &viaText) -> QString {
		const QString abs = QFileInfo(path).absoluteFilePath();
		QString display = QFileInfo(abs).fileName();
		const bool isMissing = missing.contains(abs) || !QFileInfo(abs).isFile();
		if (isMissing) {
			display += QStringLiteral("  [缺失]");
			missingCounted.insert(abs);
			item->setForeground(0, QBrush(QColor(180, 60, 60)));
		}
		item->setText(0, display);
		item->setData(0, FileNodeKindRole, int(FileNode));
		item->setData(0, DefinitionFileRole, abs);
		item->setData(0, DefinitionLineRole, 0);
		QString tip = abs;
		if (!viaText.isEmpty())
			tip += QLatin1Char('\n') + viaText;
		item->setToolTip(0, tip);
		counted.insert(abs);
		return abs;
	};
	auto boldText = [](QTreeWidgetItem *item) {
		QFont font = item->font(0);
		font.setBold(true);
		item->setFont(0, font);
	};
	std::function<void(QTreeWidgetItem *, const QString &, QSet<QString> &)> addIncludes;
	addIncludes = [&](QTreeWidgetItem *parent, const QString &file, QSet<QString> &chain) {
		if (chain.size() > 16 || chain.contains(file))
			return;
		chain.insert(file);
		for (const project::ProjectIndex::IncludeEdge &edge
			: index.includeChildren().value(file)) {
			auto *child = new QTreeWidgetItem(parent);
			const QString childAbs = fillFileItem(child, edge.path,
				QStringLiteral("被 %1 `include（第 %2 行）")
					.arg(QFileInfo(file).fileName()).arg(edge.line + 1));
			addIncludes(child, childAbs, chain);
		}
		chain.remove(file);
	};
	std::function<void(QTreeWidgetItem *, const QString &, QSet<QString> &, int)> addFileList;
	addFileList = [&](QTreeWidgetItem *parent, const QString &filelist,
		QSet<QString> &chain, int depth) {
		if (depth > 16 || chain.contains(filelist))
			return;
		chain.insert(filelist);
		for (const project::FileListEntry &entry : entriesByParent.value(filelist)) {
			if (entry.kind == project::FileListEntryKind::FileList) {
				auto *node = new QTreeWidgetItem(parent);
				QString display = QFileInfo(entry.path).fileName();
				const bool isMissing = !QFileInfo(entry.path).isFile();
				if (isMissing) {
					display += QStringLiteral("  [缺失]");
					node->setForeground(0, QBrush(QColor(180, 60, 60)));
				}
				node->setText(0, display);
				boldText(node);
				node->setData(0, FileNodeKindRole, int(FileListNode));
				node->setData(0, FileListItemPathRole, entry.path);
				node->setToolTip(0, QStringLiteral("%1\n文件列表（第 %2 行）")
					.arg(entry.path).arg(entry.line + 1));
				addFileList(node, entry.path, chain, depth + 1);
			} else {
				auto *fileItem = new QTreeWidgetItem(parent);
				QSet<QString> fileChain;
				const QString abs = fillFileItem(fileItem, entry.path, QString());
				addIncludes(fileItem, abs, fileChain);
			}
		}
		chain.remove(filelist);
	};

	// 顶层 = 项目配置项（-file / -f，按出现顺序）；手工构造的 ResolvedProject 没有
	// entries 时按 files/filelists 兜底，保证测试与直接调用也能建树。
	QVector<project::FileListEntry> tops = project.config.entries;
	if (tops.isEmpty()) {
		const QStringList topFiles = project.config.files.isEmpty()
			? project.files : project.config.files;
		for (const QString &file : topFiles) {
			project::FileListEntry entry;
			entry.kind = project::FileListEntryKind::File;
			entry.path = file;
			entry.order = tops.size();
			tops.append(entry);
		}
		for (const QString &filelist : project.config.filelists) {
			project::FileListEntry entry;
			entry.kind = project::FileListEntryKind::FileList;
			entry.path = filelist;
			entry.order = tops.size();
			tops.append(entry);
		}
	}
	for (const project::FileListEntry &top : tops) {
		if (top.kind == project::FileListEntryKind::FileList) {
			auto *node = new QTreeWidgetItem(m_files);
			QString display = QFileInfo(top.path).fileName();
			const bool isMissing = !QFileInfo(top.path).isFile();
			if (isMissing) {
				display += QStringLiteral("  [缺失]");
				node->setForeground(0, QBrush(QColor(180, 60, 60)));
			}
			node->setText(0, display);
			boldText(node);
			node->setData(0, FileNodeKindRole, int(FileListNode));
			node->setData(0, FileListItemPathRole, top.path);
			node->setToolTip(0, top.path);
			QSet<QString> chain;
			addFileList(node, top.path, chain, 0);
		} else {
			auto *item = new QTreeWidgetItem(m_files);
			QSet<QString> fileChain;
			const QString abs = fillFileItem(item, top.path, QString());
			addIncludes(item, abs, fileChain);
		}
	}

	// -uvm_home 的库源码不属于任何 .f：放在末尾的虚拟分组，折叠后不干扰配置结构。
	if (!project.uvmFiles.isEmpty()) {
		auto *uvm = new QTreeWidgetItem(m_files);
		uvm->setText(0, QStringLiteral("uvm (%1)").arg(project.uvmFiles.size()));
		boldText(uvm);
		uvm->setData(0, FileNodeKindRole, int(VirtualGroupNode));
		uvm->setToolTip(0, project.config.uvmHome.isEmpty()
			? QStringLiteral("-uvm_home\nUVM 库源码")
			: QStringLiteral("%1\nUVM 库源码").arg(project.config.uvmHome));
		QStringList uvmFiles = project.uvmFiles;
		std::sort(uvmFiles.begin(), uvmFiles.end(), [](const QString &a, const QString &b) {
			return a.compare(b, Qt::CaseInsensitive) < 0;
		});
		for (const QString &file : uvmFiles) {
			auto *item = new QTreeWidgetItem(uvm);
			fillFileItem(item, file, QString());
		}
	}

	m_fileCount = counted.size();
	m_missingCount = missingCounted.size();
	m_files->expandToDepth(0);
	m_filesMemory.snapshotDefaults(m_files);
	m_filesMemory.endProgrammatic();
	m_filesMemory.restore(m_files);
}

void HierarchyPanel::activateFileItem(QTreeWidgetItem *item, bool openGroup) {
	if (!item)
		return;
	const int kind = item->data(0, FileNodeKindRole).toInt();
	if (kind == FileListNode || kind == VirtualGroupNode) {
		const QString path = item->data(0, FileListItemPathRole).toString();
		if (openGroup && !path.isEmpty()) {
			emit locationActivated(path, 0);
			return;
		}
		item->setExpanded(!item->isExpanded());
		return;
	}
	const QString file = item->data(0, DefinitionFileRole).toString();
	if (!file.isEmpty())
		emit locationActivated(file, 0);
}

void HierarchyPanel::rebuildTree() {
	m_treeMemory.captureBeforeRebuild(m_tree);
	m_treeMemory.beginProgrammatic();
	m_tree->clear();
	// 默认只展开一层：expandToDepth(0) 展开顶层行，其直接子模块可见但仍折叠，
	// 更深要手动点三角或按头部“全展开”。加载、刷新、清除聚焦都走这里；
	// 用户留下的展开形状在 restore() 里按成员记忆覆盖回去。
	if (m_focusModule.isEmpty()) {
		for (const project::HierarchyNode &root : m_roots)
			addNode(nullptr, root, true);
		m_tree->expandToDepth(0);
	} else {
		addFocusMatches(m_roots, m_focusModule);
		m_tree->expandToDepth(0);
		if (m_tree->topLevelItemCount() > 0)
			m_tree->setCurrentItem(m_tree->topLevelItem(0));
	}
	m_treeMemory.snapshotDefaults(m_tree);
	m_treeMemory.endProgrammatic();
	m_treeMemory.restore(m_tree);
}

int HierarchyPanel::addFocusMatches(const QVector<project::HierarchyNode> &nodes,
	const QString &moduleName) {
	int count = 0;
	for (const project::HierarchyNode &node : nodes) {
		if (node.moduleName == moduleName) {
			// 整棵子树已由 addNode 复制，不再向下重复查找同名模块。
			addNode(nullptr, node, true, true);
			++count;
			continue;
		}
		count += addFocusMatches(node.children, moduleName);
	}
	return count;
}

bool HierarchyPanel::focusModule(const QString &moduleName) {
	const QString target = moduleName.trimmed();
	if (target.isEmpty() || m_roots.isEmpty())
		return false;
	const QString previous = m_focusModule;
	m_focusModule = target;
	// 聚焦换了一棵子树：旧的展开记忆不再对应，按默认一层重新铺开。
	m_treeMemory.reset();
	m_treeMemory.beginProgrammatic();
	m_tree->clear();
	if (addFocusMatches(m_roots, target) == 0) {
		m_treeMemory.endProgrammatic();
		m_focusModule = previous;
		rebuildTree();
		applyFilter();
		return false;
	}
	m_tree->expandToDepth(0);
	if (m_tree->topLevelItemCount() > 0)
		m_tree->setCurrentItem(m_tree->topLevelItem(0));
	m_treeMemory.snapshotDefaults(m_tree);
	m_treeMemory.endProgrammatic();
	m_treeMemory.restore(m_tree);
	applyFilter();
	m_stack->setCurrentIndex(0);
	updateModeButton();
	updateFocusButton();
	updateFocusStatus();
	m_tree->setFocus();
	return true;
}

void HierarchyPanel::clearModuleFocus() {
	if (m_focusModule.isEmpty())
		return;
	m_focusModule.clear();
	// 回到完整层次：聚焦期间的展开形状不适用于整棵树，按默认一层重建。
	m_treeMemory.reset();
	rebuildTree();
	applyFilter();
	m_stack->setCurrentIndex(0);
	updateModeButton();
	updateFocusButton();
	updateFocusStatus();
	m_tree->setFocus();
}

void HierarchyPanel::setFilesMode(bool files) {
	if (!m_stack)
		return;
	m_stack->setCurrentIndex(files ? 1 : 0);
	updateModeButton();
}

void HierarchyPanel::updateFocusButton() {
	if (m_topButton)
		m_topButton->setEnabled(!m_focusModule.isEmpty());
}

void HierarchyPanel::setStatusLine(SemanticTier tier, const QString &summary,
	const QString &tooltip) {
	m_statusTier = tier;
	m_statusSummary = summary;
	m_statusTooltip = tooltip;
	updateFocusStatus();
}

void HierarchyPanel::refreshStatusColor() {
	updateFocusStatus();
}

void HierarchyPanel::updateFocusStatus() {
	if (!m_status)
		return;
	if (m_focusModule.isEmpty()) {
		const QString icon = statusIconHtml(m_statusTier);
		const QString summary = m_statusSummary.toHtmlEscaped();
		m_status->setText(icon.isEmpty() ? summary
			: QStringLiteral("%1 %2").arg(icon, summary));
		m_status->setToolTip(m_statusTooltip);
		return;
	}
	// 聚焦是「值得知道、不需要处理」的状态 → 提示档（原来是硬编码 #2e5f9e）。
	m_status->setText(QStringLiteral("%1 聚焦 %2 · TOP 恢复完整层次")
		.arg(statusIconHtml(SemanticTier::Notice), m_focusModule.toHtmlEscaped()));
	m_status->setToolTip(QStringLiteral(
		"当前只显示模块 %1 及其子模块。\n点击工具栏 TOP 恢复完整项目层次。")
		.arg(m_focusModule));
}

void HierarchyPanel::addNode(QTreeWidgetItem *parent, const project::HierarchyNode &node,
	bool isRoot, bool focusRoot) {
	auto *item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
	QString text = isRoot
		? node.moduleName
		: QStringLiteral("%1 : %2").arg(node.instanceName, node.moduleName);
	if (isRoot && !focusRoot)
		text += QStringLiteral("  [顶层]");
	if (!node.resolvedModule.isEmpty())
		text += QStringLiteral("  [宏]");
	if (node.unresolved)
		text += QStringLiteral("  [未解析]");
	if (node.duplicateDefinition)
		text += QStringLiteral("  [重复定义]");
	if (node.cycle)
		text += QStringLiteral("  [环]");
	if (node.inGenerate)
		text += QStringLiteral("  [generate]");
	if (node.arrayed)
		text += QStringLiteral("  [数组]");
	item->setText(0, text);

	item->setData(0, InstanceFileRole, node.instanceFile);
	item->setData(0, InstanceLineRole, node.instanceLine);
	item->setData(0, DefinitionFileRole, node.definitionFile);
	item->setData(0, DefinitionLineRole, node.definitionLine);
	item->setData(0, ModuleNameRole, node.moduleName);
	item->setData(0, InstanceNameRole, node.instanceName);

	QStringList tooltip;
	tooltip << QStringLiteral("模块：%1").arg(node.moduleName);
	if (!node.resolvedModule.isEmpty())
		tooltip << QStringLiteral("宏展开：%1 = %2").arg(node.moduleName, node.resolvedModule);
	if (!node.instanceFile.isEmpty())
		tooltip << QStringLiteral("实例：%1").arg(locationText(node.instanceFile, node.instanceLine));
	if (!node.definitionFile.isEmpty())
		tooltip << QStringLiteral("定义：%1").arg(locationText(node.definitionFile, node.definitionLine));
	if (!node.note.isEmpty())
		tooltip << QStringLiteral("说明：%1").arg(node.note);
	item->setToolTip(0, tooltip.join(QLatin1Char('\n')));

	if (node.unresolved || node.cycle)
		item->setForeground(0, QBrush(QColor(180, 60, 60)));
	else if (node.duplicateDefinition)
		item->setForeground(0, QBrush(QColor(160, 100, 20)));
	else if (node.inGenerate)
		item->setForeground(0, QBrush(QColor(90, 100, 130)));

	for (const project::HierarchyNode &child : node.children)
		addNode(item, child, false);
}

void HierarchyPanel::rebuildInfoMenu() {
	if (!m_infoMenu)
		return;
	m_infoMenu->clear();
	QAction *title = m_infoMenu->addAction(
		QStringLiteral("项目层次：%1 个文件 · %2 个模块 · %3 个实例")
			.arg(m_fileCount).arg(m_moduleCount).arg(m_instanceCount));
	title->setEnabled(false);
	auto addDetail = [this](const QString &text) {
		QAction *action = m_infoMenu->addAction(text);
		action->setEnabled(false);
	};
	if (m_missingCount > 0)
		addDetail(QStringLiteral("缺失文件：%1 个").arg(m_missingCount));
	if (m_unresolvedCount > 0)
		addDetail(QStringLiteral("未解析实例：%1 个").arg(m_unresolvedCount));
	if (m_duplicateCount > 0)
		addDetail(QStringLiteral("重复定义模块：%1 个").arg(m_duplicateCount));

	if (!m_warningInfos.isEmpty()) {
		m_infoMenu->addSeparator();
		constexpr int kMenuLimit = 10;
		const int shown = std::min(kMenuLimit, static_cast<int>(m_warningInfos.size()));
		for (int i = 0; i < shown; ++i) {
			const WarningInfo &info = m_warningInfos.at(i);
			QString message = info.text.simplified();
			if (message.size() > 96)
				message = message.left(95) + QChar(0x2026);
			const bool locatable = !info.file.isEmpty() && QFileInfo(info.file).isFile();
			QAction *action = m_infoMenu->addAction(locatable
				? QStringLiteral("提示 · %1  →").arg(message)
				: QStringLiteral("提示 · %1").arg(message));
			action->setEnabled(locatable);
			if (locatable) {
				action->setToolTip(QStringLiteral("点击跳转到 %1")
					.arg(locationText(info.file, info.line)));
				connect(action, &QAction::triggered, this, [this, info] {
					emit locationActivated(info.file, info.line >= 0 ? info.line : 0);
				});
			} else {
				action->setToolTip(QStringLiteral("该提示没有可定位的源文件"));
			}
		}
		m_infoMenu->addSeparator();
		if (m_warningInfos.size() > shown) {
			QAction *more = m_infoMenu->addAction(
				QStringLiteral("查看全部 %1 条项目提示…").arg(m_warningInfos.size()));
			connect(more, &QAction::triggered, this, &HierarchyPanel::showProjectInfoDialog);
			return;
		}
	}
	QAction *all = m_infoMenu->addAction(QStringLiteral("打开项目信息窗口…"));
	connect(all, &QAction::triggered, this, &HierarchyPanel::showProjectInfoDialog);
}

void HierarchyPanel::showInfoMenu() {
	if (!m_infoMenu || !m_status || !m_projectLoaded)
		return;
	rebuildInfoMenu();
	m_infoMenu->popup(m_status->mapToGlobal(QPoint(0, m_status->height())));
}

void HierarchyPanel::showProjectInfoDialog() {
	if (m_infoTimer)
		m_infoTimer->stop();
	if (m_infoMenu)
		m_infoMenu->hide();

	QDialog dialog(this);
	dialog.setObjectName(QStringLiteral("hierarchyInfoDialog"));
	dialog.setWindowTitle(QStringLiteral("项目信息"));
	dialog.resize(820, 420);
	auto *layout = new QVBoxLayout(&dialog);
	auto *summary = new QLabel(&dialog);
	summary->setTextFormat(Qt::RichText);
	QString summaryText = QStringLiteral(
		"<b>%1 个文件</b> · %2 个模块 · %3 个实例")
		.arg(m_fileCount).arg(m_moduleCount).arg(m_instanceCount);
	QStringList extra;
	if (m_missingCount > 0)
		extra << QStringLiteral("缺失文件 %1").arg(m_missingCount);
	if (m_unresolvedCount > 0)
		extra << QStringLiteral("未解析实例 %1").arg(m_unresolvedCount);
	if (m_duplicateCount > 0)
		extra << QStringLiteral("重复定义模块 %1").arg(m_duplicateCount);
	if (!extra.isEmpty())
		summaryText += QStringLiteral(" · ") + extra.join(QStringLiteral(" · "));
	summary->setText(summaryText);
	layout->addWidget(summary);

	auto *tree = new QTreeWidget(&dialog);
	tree->setObjectName(QStringLiteral("hierarchyInfoTree"));
	tree->setColumnCount(3);
	tree->setHeaderLabels({QStringLiteral("级别"), QStringLiteral("信息"),
		QStringLiteral("位置")});
	tree->setRootIsDecorated(false);
	tree->setUniformRowHeights(true);
	tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
	tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	QString jumpFile;
	int jumpLine = -1;
	if (m_warningInfos.isEmpty()) {
		auto *item = new QTreeWidgetItem(tree);
		item->setText(0, QStringLiteral("信息"));
		item->setText(1, QStringLiteral("项目层次解析没有警告"));
	} else {
		for (const WarningInfo &info : m_warningInfos) {
			auto *item = new QTreeWidgetItem(tree);
			item->setText(0, QStringLiteral("提示"));
			item->setText(1, info.text);
			item->setText(2, warningLocationLabel(info.file, info.line));
			item->setToolTip(1, info.text);
			const bool locatable = !info.file.isEmpty() && QFileInfo(info.file).isFile();
			if (locatable) {
				item->setData(0, Qt::UserRole, info.file);
				item->setData(0, Qt::UserRole + 1, info.line);
				item->setToolTip(2, QStringLiteral("双击跳转到 %1")
					.arg(locationText(info.file, info.line)));
			} else {
				item->setForeground(2, QBrush(QColor(140, 140, 140)));
				item->setToolTip(2, QStringLiteral("该提示没有可定位的源文件"));
			}
		}
	}
	auto activateItem = [&dialog, &jumpFile, &jumpLine](QTreeWidgetItem *item) {
		if (!item || !jumpFile.isEmpty())
			return;
		const QString path = item->data(0, Qt::UserRole).toString();
		if (path.isEmpty())
			return;
		jumpFile = path;
		jumpLine = item->data(0, Qt::UserRole + 1).toInt();
		dialog.accept();
	};
	connect(tree, &QTreeWidget::itemDoubleClicked, this,
		[&activateItem](QTreeWidgetItem *item, int) { activateItem(item); });
	connect(tree, &QTreeWidget::itemActivated, this,
		[&activateItem](QTreeWidgetItem *item, int) { activateItem(item); });
	layout->addWidget(tree, 1);
	auto *hint = new QLabel(QStringLiteral("双击有“位置”的条目可跳转到对应源文件"), &dialog);
	hint->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(hint);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
	buttons->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
	connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
	layout->addWidget(buttons);
	dialog.exec();
	if (!jumpFile.isEmpty())
		emit locationActivated(jumpFile, jumpLine >= 0 ? jumpLine : 0);
}

bool HierarchyPanel::eventFilter(QObject *watched, QEvent *event) {
	if (watched == m_status) {
		if (event->type() == QEvent::Enter) {
			if (m_projectLoaded && m_infoTimer)
				m_infoTimer->start();
		} else if (event->type() == QEvent::Leave) {
			if (m_infoTimer)
				m_infoTimer->stop();
		} else if (event->type() == QEvent::MouseButtonRelease) {
			auto *mouse = static_cast<QMouseEvent *>(event);
			if (mouse->button() == Qt::LeftButton && m_projectLoaded) {
				if (m_infoTimer)
					m_infoTimer->stop();
				showProjectInfoDialog();
				return true;
			}
		} else if (event->type() == QEvent::ToolTip) {
			if (m_projectLoaded)
				return true; // 用可交互信息菜单代替静态 tooltip
		}
	}
	return QWidget::eventFilter(watched, event);
}

QTreeWidget *HierarchyPanel::currentTree() const {
	return m_stack && m_stack->currentIndex() == 1 ? m_files : m_tree;
}

void HierarchyPanel::updateModeButton() {
	if (!m_modeButton || !m_stack)
		return;
	// 按钮显示“将要切换到的模式”，而不是当前模式。
	const bool files = m_stack->currentIndex() == 1;
	m_modeButton->setText(files ? QStringLiteral("模块层次")
		: QStringLiteral("文件 (%1)").arg(m_fileCount));
	m_modeButton->setToolTip(files ? QStringLiteral("切换到模块层次")
		: QStringLiteral("按项目配置与 include 关系展开的文件树"));
}

void HierarchyPanel::activateCurrent() {
	if (!m_stack)
		return;
	if (m_stack->currentWidget() == m_files) {
		activateFileItem(m_files->currentItem(), false);
		return;
	}
	activateItem(m_tree->currentItem(), true);
}

void HierarchyPanel::activateItem(QTreeWidgetItem *item, bool preferDefinition) {
	if (!item)
		return;
	// 单击实例 = 看它在父模块中的例化处；双击 / Enter = 打开模块定义。
	const QString instanceFile = item->data(0, InstanceFileRole).toString();
	const int instanceLine = item->data(0, InstanceLineRole).toInt();
	const QString definitionFile = item->data(0, DefinitionFileRole).toString();
	const int definitionLine = item->data(0, DefinitionLineRole).toInt();
	QString file = preferDefinition ? definitionFile : instanceFile;
	int line = preferDefinition ? definitionLine : instanceLine;
	if (file.isEmpty()) {
		file = preferDefinition ? instanceFile : definitionFile;
		line = preferDefinition ? instanceLine : definitionLine;
	}
	if (!file.isEmpty())
		emit locationActivated(file, line >= 0 ? line : 0);
}

void HierarchyPanel::applyFilter() {
	if (!m_filter || !m_tree || !m_files)
		return;
	const QString needle = m_filter->text().trimmed();
	if (m_treeDelegate)
		m_treeDelegate->setNeedle(needle);
	if (m_filesDelegate)
		m_filesDelegate->setNeedle(needle);
	if (needle.isEmpty()) {
		for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
			(*it)->setHidden(false);
		for (QTreeWidgetItemIterator it(m_files); *it; ++it)
			(*it)->setHidden(false);
		// 清空过滤：过滤期间被强制展开的行回到用户留下的形状（没动过的回默认一层）。
		m_treeMemory.restore(m_tree, false, false);
		m_filesMemory.restore(m_files, false, false);
		m_tree->viewport()->update();
		m_files->viewport()->update();
		return;
	}
	// 命中链铺开：程序化展开不记进用户展开记忆。
	// 模块树只按行上看得见的名字（实例名 / 模块名 / 标记）匹配：tooltip 带源文件路径，
	// 父行一命中，下面每条子行的「实例：…/xxx_top.v」路径都跟着命中，整棵子树被铺开，
	// 看上去像过滤时默认全展开。文件视图默认只按文件名（含后缀）匹配，
	// 关键字里写了路径分隔符（`code/top`）才按整条路径命中。
	m_treeMemory.beginProgrammatic();
	m_filesMemory.beginProgrammatic();
	for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
		filterItem(m_tree->topLevelItem(i), needle, FilterRowKind::ModuleName);
	for (int i = 0; i < m_files->topLevelItemCount(); ++i)
		filterItem(m_files->topLevelItem(i), needle, FilterRowKind::FileRow);
	m_filesMemory.endProgrammatic();
	m_treeMemory.endProgrammatic();
	m_tree->viewport()->update();
	m_files->viewport()->update();
}

QString HierarchyPanel::fileRowPath(QTreeWidgetItem *item) {
	if (!item)
		return QString();
	const QString definition = item->data(0, DefinitionFileRole).toString();
	if (!definition.isEmpty())
		return definition;
	return item->data(0, FileListItemPathRole).toString();
}

bool HierarchyPanel::filterItem(QTreeWidgetItem *item, const QString &needle, FilterRowKind kind) {
	if (!item)
		return false;
	bool childMatch = false;
	for (int i = 0; i < item->childCount(); ++i)
		childMatch = filterItem(item->child(i), needle, kind) || childMatch;
	const bool selfMatch = kind == FilterRowKind::FileRow
		? filterMatchesFileRow(item->text(0), fileRowPath(item), needle)
		: item->text(0).contains(needle, Qt::CaseInsensitive);
	const bool visible = selfMatch || childMatch;
	item->setHidden(!visible);
	// 只展开「后代里有命中」的枝干；只自身命中的行保持原样，不因为过滤被撑开。
	// 子行全被过滤掉时 Qt 自己就不画分支三角（Qt5/Qt6 实测），不会留下点开是空的箭头。
	if (childMatch)
		item->setExpanded(true);
	return visible;
}

void HierarchyPanel::showContextMenu(const QPoint &pos) {
	QTreeWidgetItem *item = m_tree->itemAt(pos);
	if (!item)
		return;
	const QString instanceFile = item->data(0, InstanceFileRole).toString();
	const int instanceLine = item->data(0, InstanceLineRole).toInt();
	const QString definitionFile = item->data(0, DefinitionFileRole).toString();
	const int definitionLine = item->data(0, DefinitionLineRole).toInt();
	const QString moduleName = item->data(0, ModuleNameRole).toString();

	QStringList contextParts;
	for (QTreeWidgetItem *probe = item; probe; probe = probe->parent()) {
		const QString instanceName = probe->data(0, InstanceNameRole).toString();
		if (!instanceName.isEmpty())
			contextParts.prepend(instanceName);
	}
	const QString contextPath = contextParts.isEmpty()
		? moduleName : contextParts.join(QLatin1Char('.'));

	QMenu menu(this);
	QAction *draw = nullptr;
	// 不再提供子菜单：有实例上下文就从实例展开，否则回退模块定义。
	const bool fromInstance = !instanceFile.isEmpty() && !contextPath.isEmpty();
	if (!moduleName.isEmpty() && !definitionFile.isEmpty()) {
		draw = menu.addAction(QStringLiteral("绘制模块图"));
		draw->setToolTip(fromInstance
			? QStringLiteral("从实例 %1 展开").arg(contextPath)
			: QStringLiteral("绘制模块定义 %1").arg(moduleName));
		menu.addSeparator();
	}
	QAction *instanceAction = menu.addAction(QStringLiteral("跳转到实例"));
	instanceAction->setEnabled(!instanceFile.isEmpty());
	QAction *definitionAction = menu.addAction(QStringLiteral("打开模块定义"));
	definitionAction->setEnabled(!definitionFile.isEmpty());
	QAction *focusAction = menu.addAction(QStringLiteral("聚焦此模块"));
	focusAction->setEnabled(!moduleName.isEmpty());
	focusAction->setToolTip(QStringLiteral("只显示该模块及其子模块；工具栏 TOP 恢复完整层次"));
	menu.addSeparator();
	// 接线：在**父模块**的图里把这个实例当起点。父模块名从父行的 ModuleNameRole 取，
	// 顶层（没有父行）时用本行模块自身（此时图里是它的子实例，起点由对话框再选）。
	QAction *wireUp = nullptr;
	if (!item->data(0, InstanceNameRole).toString().isEmpty()) {
		QString parentModule;
		for (QTreeWidgetItem *probe = item->parent(); probe; probe = probe->parent()) {
			const QString probeModule = probe->data(0, ModuleNameRole).toString();
			if (!probeModule.isEmpty()) {
				parentModule = probeModule;
				break;
			}
		}
		wireUp = menu.addAction(QStringLiteral("接线到其他模块…"));
		wireUp->setToolTip(parentModule.isEmpty()
			? QStringLiteral("在 %1 的模块图里接线").arg(moduleName)
			: QStringLiteral("在父模块 %1 的模块图里把本实例接到别的实例")
				.arg(parentModule));
		m_wireUpParentModule = parentModule;
	}
	QAction *refreshAction = menu.addAction(QStringLiteral("刷新项目"));
	const QAction *chosen = menu.exec(m_tree->viewport()->mapToGlobal(pos));
	if (chosen == wireUp)
		emit wireUpRequested(m_wireUpParentModule.isEmpty() ? moduleName
			: m_wireUpParentModule, item->data(0, InstanceNameRole).toString());
	else if (chosen == draw)
		emit moduleDiagramRequested(moduleName, definitionFile,
			definitionLine >= 0 ? definitionLine : 0,
			fromInstance ? contextPath : moduleName, fromInstance);
	else if (chosen == instanceAction)
		emit locationActivated(instanceFile, instanceLine >= 0 ? instanceLine : 0);
	else if (chosen == definitionAction)
		emit locationActivated(definitionFile, definitionLine >= 0 ? definitionLine : 0);
	else if (chosen == focusAction)
		focusModule(moduleName);
	else if (chosen == refreshAction)
		emit refreshRequested();
}

int HierarchyPanel::rootItemCount() const {
	return m_tree->topLevelItemCount();
}

int HierarchyPanel::fileItemCount() const {
	// 树形后顶层是配置项；对外计数统一用唯一文件数（含 include 与 UVM）。
	return m_fileCount;
}

void HierarchyPanel::setPanelDock(QDockWidget *dock) {
	if (m_panelMenu)
		m_panelMenu->setDock(dock);
}

} // namespace svedit
