#pragma once

#include <QDialog>
#include <QPointer>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace svedit {

class PinyinUserStore;

/// 管理操作直接修改共享用户词库，不属于设置窗口的待确认副本。
class PinyinUserDialog : public QDialog {
	Q_OBJECT
public:
	explicit PinyinUserDialog(PinyinUserStore *store, QWidget *parent = nullptr);

	bool importTsv(const QString &path);
	bool exportTsv(const QString &path);

private:
	void reload();
	void filterRows();
	void updateActions();
	void removeSelected();
	void resetRanking();
	void clearLearning();
	void showResult(bool success, const QString &error, const QString &message);

	QPointer<PinyinUserStore> m_store;
	QLineEdit *m_filter = nullptr;
	QTableWidget *m_table = nullptr;
	QLabel *m_status = nullptr;
	QLabel *m_summary = nullptr;
	QPushButton *m_remove = nullptr;
	QPushButton *m_reset = nullptr;
	QPushButton *m_clear = nullptr;
	QPushButton *m_import = nullptr;
	QPushButton *m_export = nullptr;
};

} // namespace svedit
