// Perforce 文件版本历史：列出 filelog，选择两个版本交给主窗口比较。
#pragma once

#include "perforce/Perforce.h"

#include <QDialog>

class QPushButton;
class QTreeWidget;

namespace svedit {

class P4HistoryDialog : public QDialog {
public:
	P4HistoryDialog(const QString &localPath, const p4::FilelogResult &log,
		QWidget *parent = nullptr);

	QString depotFile() const { return m_depotFile; }
	int olderRevision() const { return m_olderRevision; }
	int newerRevision() const { return m_newerRevision; }

private:
	void updateCompareButton();
	void acceptComparison();
	QVector<int> selectedRevisions() const;

	QTreeWidget *m_tree = nullptr;
	QPushButton *m_compare = nullptr;
	QString m_localPath;
	QString m_depotFile;
	int m_olderRevision = 0;
	int m_newerRevision = 0;
};

} // namespace svedit
