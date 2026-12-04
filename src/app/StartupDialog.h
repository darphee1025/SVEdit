// 启动选择窗口：主界面显示后再询问打开项目、打开文件、恢复会话或空白编辑。
// 最近项目/文件只做快捷入口，不自动加载任何旧工程。
#pragma once

#include "project/ProjectHistory.h"
#include "settings/RecentFiles.h"

#include <QDialog>

class QListWidget;
class QListWidgetItem;
class QPushButton;
class QSpinBox;

namespace svedit {

class StartupDialog : public QDialog {
	Q_OBJECT

public:
	enum class Choice {
		Blank,        ///< 空白编辑器（关闭窗口/Esc 同此）
		Project,      ///< 打开项目；selectedPath 为空表示让主窗口弹文件选择框
		NewProject,   ///< 新建 .svedit-project
		File,         ///< 打开文件；selectedPath 为空表示让主窗口弹文件选择框
		ResumeSession ///< 恢复上次会话（仅在有可恢复文件时提供）
	};

	StartupDialog(const QVector<ProjectHistoryEntry> &recentProjects,
		const QVector<RecentFileEntry> &recentFiles, int sessionFileCount,
		int projectRestoreFileLimit = 8, QWidget *parent = nullptr);

	Choice choice() const { return m_choice; }
	QString selectedPath() const { return m_path; }
	/// 打开项目时恢复最近文件的数量（0–20，0 = 不恢复）。
	int projectRestoreFileLimit() const;

private:
	void choose(Choice choice, const QString &path = QString());
	void openListSelection(QListWidget *list, Choice choice);
	void populateProjects(const QVector<ProjectHistoryEntry> &entries);
	void populateFiles(const QVector<RecentFileEntry> &entries);

	QListWidget *m_projectList = nullptr;
	QListWidget *m_fileList = nullptr;
	QPushButton *m_openProject = nullptr;
	QPushButton *m_browseProject = nullptr;
	QPushButton *m_openFile = nullptr;
	QPushButton *m_resumeButton = nullptr;
	QPushButton *m_blankButton = nullptr;
	QSpinBox *m_restoreLimit = nullptr;
	Choice m_choice = Choice::Blank;
	QString m_path;
};

} // namespace svedit
