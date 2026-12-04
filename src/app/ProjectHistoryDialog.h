// “所有历史项目”对话框：按项目名/路径过滤最近项目，双击或回车打开。
#pragma once

#include "project/ProjectHistory.h"

#include <QDialog>

class QTreeWidget;

namespace svedit {

class TextInputController;
class TextInputEdit;

class ProjectHistoryDialog : public QDialog {
	Q_OBJECT

public:
	explicit ProjectHistoryDialog(const QVector<ProjectHistoryEntry> &entries,
		QWidget *parent = nullptr);

	QString selectedPath() const { return m_selectedPath; }
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

private:
	void rebuild(const QString &query);
	void chooseCurrent();

	TextInputEdit *m_filter = nullptr;
	QTreeWidget *m_tree = nullptr;
	QVector<ProjectHistoryEntry> m_allEntries;
	QString m_selectedPath;
};

} // namespace svedit
