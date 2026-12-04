#include "app/P4HistoryDialog.h"

#include <QDialogButtonBox>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit {

namespace {

constexpr int RevisionRole = Qt::UserRole;

} // namespace

P4HistoryDialog::P4HistoryDialog(const QString &localPath, const p4::FilelogResult &log,
	QWidget *parent)
	: QDialog(parent), m_localPath(localPath) {
	setObjectName(QStringLiteral("p4HistoryDialog"));
	setWindowTitle(QStringLiteral("Perforce 版本历史 — %1")
		.arg(QFileInfo(localPath).fileName()));
	setModal(true);
	m_depotFile = log.depotFile;
	if (m_depotFile.isEmpty() && !log.revisions.isEmpty())
		m_depotFile = log.revisions.first().depotFile;

	auto *layout = new QVBoxLayout(this);
	auto *header = new QLabel(this);
	QStringList headerLines;
	headerLines << QStringLiteral("<b>%1</b>")
		.arg(m_depotFile.isEmpty() ? localPath : m_depotFile);
	headerLines << QStringLiteral("本地：%1").arg(localPath);
	if (!log.revisions.isEmpty()) {
		headerLines << QStringLiteral("%1 个历史版本 · 选择两个版本后比较")
			.arg(log.revisions.size());
	}
	header->setText(headerLines.join(QStringLiteral("<br>")));
	header->setTextFormat(Qt::RichText);
	header->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(header);

	m_tree = new QTreeWidget(this);
	m_tree->setObjectName(QStringLiteral("p4HistoryTree"));
	m_tree->setColumnCount(6);
	m_tree->setHeaderLabels({QStringLiteral("版本"), QStringLiteral("Changelist"),
		QStringLiteral("操作"), QStringLiteral("日期"), QStringLiteral("提交者"),
		QStringLiteral("描述")});
	m_tree->setRootIsDecorated(true);
	m_tree->setUniformRowHeights(true);
	m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_tree->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(4, QHeaderView::ResizeToContents);
	m_tree->header()->setSectionResizeMode(5, QHeaderView::Stretch);

	for (const p4::FileRevision &revision : log.revisions) {
		auto *item = new QTreeWidgetItem(m_tree);
		item->setText(0, QStringLiteral("#%1").arg(revision.revision));
		item->setText(1, QString::number(revision.change));
		item->setText(2, revision.action);
		item->setText(3, QStringLiteral("%1 %2").arg(revision.date, revision.time));
		QString submitter = revision.user;
		if (!revision.client.isEmpty())
			submitter += QStringLiteral("@") + revision.client;
		item->setText(4, submitter);
		item->setText(5, revision.description.simplified());
		item->setData(0, RevisionRole, revision.revision);
		QString tooltip = QStringLiteral("#%1 · change %2 · %3\n%4 %5\n%6")
			.arg(revision.revision).arg(revision.change).arg(revision.action)
			.arg(revision.date, revision.time, revision.description);
		if (!revision.branchFrom.isEmpty())
			tooltip += QStringLiteral("\n来源：%1").arg(revision.branchFrom);
		for (int column = 0; column < 6; ++column)
			item->setToolTip(column, tooltip);
		if (!revision.branchFrom.isEmpty()) {
			auto *branch = new QTreeWidgetItem(item);
			branch->setText(0, QStringLiteral("↳ branch from %1").arg(revision.branchFrom));
			branch->setFirstColumnSpanned(true);
			branch->setFlags(branch->flags() & ~Qt::ItemIsSelectable);
		}
		item->setExpanded(!revision.branchFrom.isEmpty());
	}
	if (m_tree->topLevelItemCount() > 0)
		m_tree->setCurrentItem(m_tree->topLevelItem(0));
	layout->addWidget(m_tree, 1);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	m_compare = buttons->addButton(QStringLiteral("比较选中版本"),
		QDialogButtonBox::ActionRole);
	m_compare->setObjectName(QStringLiteral("p4HistoryCompareButton"));
	m_compare->setEnabled(false);
	connect(m_tree, &QTreeWidget::itemSelectionChanged, this,
		&P4HistoryDialog::updateCompareButton);
	connect(m_compare, &QPushButton::clicked, this,
		&P4HistoryDialog::acceptComparison);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);

	resize(1040, 480);
}

QVector<int> P4HistoryDialog::selectedRevisions() const {
	QVector<int> revisions;
	for (QTreeWidgetItem *item : m_tree->selectedItems()) {
		const int revision = item->data(0, RevisionRole).toInt();
		if (revision > 0 && !revisions.contains(revision))
			revisions.append(revision);
	}
	std::sort(revisions.begin(), revisions.end());
	return revisions;
}

void P4HistoryDialog::updateCompareButton() {
	if (!m_compare)
		return;
	const int count = selectedRevisions().size();
	m_compare->setEnabled(count == 2);
	m_compare->setToolTip(count == 2
		? QStringLiteral("比较选中的两个历史版本")
		: QStringLiteral("请选择恰好两个版本（当前 %1 个）").arg(count));
}

void P4HistoryDialog::acceptComparison() {
	const QVector<int> revisions = selectedRevisions();
	if (revisions.size() != 2)
		return;
	m_olderRevision = revisions.first();
	m_newerRevision = revisions.last();
	accept();
}

} // namespace svedit
