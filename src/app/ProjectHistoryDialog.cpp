#include "app/ProjectHistoryDialog.h"

#include "input/TextInputEdit.h"

#include <QAbstractItemView>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace svedit {

namespace {

QString lastOpenedText(qint64 ms) {
	if (ms <= 0)
		return QStringLiteral("未知");
	return QDateTime::fromMSecsSinceEpoch(ms).toString(QStringLiteral("yyyy-MM-dd HH:mm"));
}

} // namespace

ProjectHistoryDialog::ProjectHistoryDialog(const QVector<ProjectHistoryEntry> &entries,
	QWidget *parent)
	: QDialog(parent), m_allEntries(entries) {
	setObjectName(QStringLiteral("projectHistoryDialog"));
	setWindowTitle(QStringLiteral("历史项目"));
	setModal(true);
	setAttribute(Qt::WA_DeleteOnClose, false);

	auto *layout = new QVBoxLayout(this);
	auto *description = new QLabel(QStringLiteral("输入名称或路径过滤；双击条目可直接打开。"), this);
	m_filter = new TextInputEdit(this);
	m_filter->setObjectName(QStringLiteral("projectHistoryFilter"));
	m_filter->setPlaceholderText(QStringLiteral("过滤项目名或路径"));
	m_filter->setClearButtonEnabled(true);

	m_tree = new QTreeWidget(this);
	m_tree->setObjectName(QStringLiteral("projectHistoryTree"));
	m_tree->setColumnCount(3);
	m_tree->setHeaderLabels({QStringLiteral("项目"), QStringLiteral("路径"),
		QStringLiteral("最近打开")});
	m_tree->setRootIsDecorated(false);
	m_tree->setUniformRowHeights(true);
	m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_tree->header()->setStretchLastSection(false);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Open | QDialogButtonBox::Cancel, this);

	layout->addWidget(description);
	layout->addWidget(m_filter);
	layout->addWidget(m_tree, 1);
	layout->addWidget(buttons);
	resize(820, 420);

	connect(m_filter, &QLineEdit::textChanged, this, &ProjectHistoryDialog::rebuild);
	connect(m_tree, &QTreeWidget::itemDoubleClicked, this,
		[this](QTreeWidgetItem *, int) { chooseCurrent(); });
	connect(buttons, &QDialogButtonBox::accepted, this, &ProjectHistoryDialog::chooseCurrent);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

	rebuild(QString());
	m_filter->setFocus();
}

void ProjectHistoryDialog::setInputController(TextInputController *controller) {
	if (m_filter)
		m_filter->setInputController(controller);
}

void ProjectHistoryDialog::setBuiltinInputEnabled(bool enabled) {
	if (m_filter)
		m_filter->setBuiltinInputEnabled(enabled);
}

void ProjectHistoryDialog::rebuild(const QString &query) {
	m_tree->clear();
	const QVector<ProjectHistoryEntry> visible = project::filterRecentProjects(
		m_allEntries, query);
	for (const ProjectHistoryEntry &entry : visible) {
		auto *item = new QTreeWidgetItem(m_tree);
		item->setText(0, QFileInfo(entry.path).fileName());
		item->setText(1, entry.path);
		item->setText(2, lastOpenedText(entry.lastOpenedMs));
		item->setData(0, Qt::UserRole, entry.path);
		item->setToolTip(1, entry.path);
	}
	if (!visible.isEmpty())
		m_tree->setCurrentItem(visible.isEmpty() ? nullptr : m_tree->topLevelItem(0));
	m_tree->setEnabled(!visible.isEmpty());
}

void ProjectHistoryDialog::chooseCurrent() {
	QTreeWidgetItem *item = m_tree->currentItem();
	if (!item) {
		QMessageBox::information(this, QStringLiteral("历史项目"),
			QStringLiteral("请先选择一个历史项目。"));
		return;
	}
	m_selectedPath = item->data(0, Qt::UserRole).toString();
	accept();
}

} // namespace svedit
