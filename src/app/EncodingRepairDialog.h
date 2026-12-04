// 非 UTF-8 坏字节修复向导：逐段确认替换内容，可选保存原文件副本。
// 只负责收集用户决定；写盘与外部修改保护由 DocumentService::repairAndSave() 完成。
#pragma once

#include "doc/EncodingRepair.h"

#include <QDialog>
#include <QString>
#include <QVector>

class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace svedit {

class EncodingRepairDialog : public QDialog {
	Q_OBJECT

public:
	EncodingRepairDialog(const QString &filePath, const QVector<EncodingIssue> &issues,
		qint64 fileBytes, bool issuesTruncated = false, QWidget *parent = nullptr);

	QVector<EncodingRepairEdit> edits() const;
	bool backupRequested() const;
	QString backupPath() const;

signals:
	/// 双击问题行：请在编辑器里定位到该行（对话框不关闭）。
	void issueActivated(int line);

private:
	void buildUi();
	void updatePreview();
	void applyBulk(const QString &text);
	void validateAndAccept();
	QString replacementForRow(int row) const;
	QString proposedBackupPath() const;
	bool denseFile() const;

	QString m_filePath;
	QVector<EncodingIssue> m_issues;
	qint64 m_fileBytes = 0;
	bool m_issuesTruncated = false;
	bool m_building = false;

	QTableWidget *m_table = nullptr;
	QLabel *m_previewBefore = nullptr;
	QLabel *m_previewAfter = nullptr;
	QLabel *m_status = nullptr;
	QLineEdit *m_bulkText = nullptr;
	QCheckBox *m_backup = nullptr;
	QLineEdit *m_backupPath = nullptr;
	QPushButton *m_browseBackup = nullptr;
	QPushButton *m_apply = nullptr;
};

} // namespace svedit
