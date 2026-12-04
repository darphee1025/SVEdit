// Perforce 提交对话框：列出 p4 opened，选择默认 changelist 文件并填写说明后提交。
#pragma once

#include "perforce/Perforce.h"

#include <QDialog>
#include <QSet>
#include <QVector>

class QCheckBox;
class QLabel;
class QPushButton;
class QTableWidget;

namespace svedit {

class TextInputController;
class TextInputPlainTextEdit;

class P4SubmitDialog : public QDialog {
	Q_OBJECT

public:
	P4SubmitDialog(const P4Client &client, const QString &workingDirectory,
		QWidget *parent = nullptr);

	/// 与主窗口共用内置拼音；不设置控制器时仍使用系统输入法。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);
	/// 文件树右键提交：预先勾选这些默认 changelist depot 文件。
	void setPreferredDepotPaths(const QStringList &depotPaths);

signals:
	void submitted(const QString &output);

private:
	void reload();
	void updateSubmitState();
	void submitSelected();
	QStringList selectedDepotPaths() const;

	P4Client m_client;
	QString m_workingDirectory;
	QVector<p4::OpenedFile> m_files;
	QVector<QCheckBox *> m_checks;
	QTableWidget *m_table = nullptr;
	TextInputPlainTextEdit *m_description = nullptr;
	QLabel *m_status = nullptr;
	QPushButton *m_submit = nullptr;
	QPushButton *m_refresh = nullptr;
	QSet<QString> m_preferredDepotPaths;
	bool m_loadOk = false;
};

} // namespace svedit
