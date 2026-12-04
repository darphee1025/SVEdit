// 通知中心：查看完整通知、全部已读与全部删除。
#pragma once

#include <QDialog>

class QLabel;
class QListWidget;
class QPushButton;

namespace svedit {

class NotificationStore;

class NotificationDialog : public QDialog {
	Q_OBJECT

public:
	explicit NotificationDialog(NotificationStore *store, QWidget *parent = nullptr);

signals:
	void changed();

private:
	void reload();
	void updateButtons();

	NotificationStore *m_store = nullptr;
	QListWidget *m_list = nullptr;
	QLabel *m_empty = nullptr;
	QPushButton *m_markRead = nullptr;
	QPushButton *m_clear = nullptr;
};

} // namespace svedit
