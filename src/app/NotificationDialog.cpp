#include "app/NotificationDialog.h"

#include "app/NotificationStore.h"

#include <QDialogButtonBox>
#include <QFont>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace svedit {

NotificationDialog::NotificationDialog(NotificationStore *store, QWidget *parent)
	: QDialog(parent), m_store(store) {
	setObjectName(QStringLiteral("notificationDialog"));
	setWindowTitle(QStringLiteral("通知中心"));
	setSizeGripEnabled(true);
	resize(560, 420);

	auto *layout = new QVBoxLayout(this);
	m_empty = new QLabel(QStringLiteral("暂无通知"), this);
	m_empty->setObjectName(QStringLiteral("notificationEmpty"));
	m_empty->setAlignment(Qt::AlignCenter);
	m_empty->setEnabled(false);
	layout->addWidget(m_empty, 1);

	m_list = new QListWidget(this);
	m_list->setObjectName(QStringLiteral("notificationList"));
	m_list->setWordWrap(true);
	m_list->setTextElideMode(Qt::ElideNone);
	m_list->setSelectionMode(QAbstractItemView::SingleSelection);
	m_list->setSpacing(2);
	layout->addWidget(m_list, 1);

	auto *buttons = new QHBoxLayout;
	m_markRead = new QPushButton(QStringLiteral("全部已读"), this);
	m_markRead->setObjectName(QStringLiteral("notificationMarkAllRead"));
	m_clear = new QPushButton(QStringLiteral("全部删除"), this);
	m_clear->setObjectName(QStringLiteral("notificationClearAll"));
	buttons->addWidget(m_markRead);
	buttons->addWidget(m_clear);
	buttons->addStretch();
	layout->addLayout(buttons);

	auto *box = new QDialogButtonBox(QDialogButtonBox::Close, this);
	box->button(QDialogButtonBox::Close)->setText(QStringLiteral("关闭"));
	connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(box);

	connect(m_markRead, &QPushButton::clicked, this, [this] {
		m_store->markAllRead();
		reload();
		emit changed();
	});
	connect(m_clear, &QPushButton::clicked, this, [this] {
		m_store->clear();
		reload();
		emit changed();
	});
	reload();
}

void NotificationDialog::reload() {
	m_list->clear();
	const QVector<NotificationEntry> entries = m_store->newestFirst();
	for (const NotificationEntry &entry : entries) {
		auto *item = new QListWidgetItem(m_list);
		item->setText(QStringLiteral("%1  %2\n%3")
			.arg(entry.read ? QStringLiteral(" ") : QStringLiteral("●"),
				entry.createdAt.toString(QStringLiteral("yyyy-MM-dd HH:mm")),
				entry.text));
		item->setToolTip(entry.createdAt.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))
			+ QStringLiteral("\n") + entry.text);
		if (!entry.read) {
			QFont font = item->font();
			font.setBold(true);
			item->setFont(font);
		}
	}
	m_empty->setVisible(entries.isEmpty());
	m_list->setVisible(!entries.isEmpty());
	updateButtons();
}

void NotificationDialog::updateButtons() {
	const bool empty = m_store->entries().isEmpty();
	m_markRead->setEnabled(!empty && m_store->unreadCount() > 0);
	m_clear->setEnabled(!empty);
}

} // namespace svedit
