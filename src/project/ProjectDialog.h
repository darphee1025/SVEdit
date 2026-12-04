// 新建 .svedit-project：收集项目文件、-f 文件列表、基准/工作目录和顶层模块。
#pragma once

#include <QDialog>
#include <QVector>

class QLineEdit;

namespace svedit {

class TextInputController;
class TextInputEdit;

class ProjectDialog : public QDialog {
	Q_OBJECT

public:
	explicit ProjectDialog(const QString &startDir, QWidget *parent = nullptr);

	QString projectPath() const;
	QString projectName() const;
	QString fileListPath() const;
	QString baseDir() const;
	QString workspaceDir() const;
	QString topModule() const;

	/// 与主窗口共用内置拼音控制器和开关。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

protected:
	void accept() override;

private:
	void browseProjectFile();
	void browseFileList();
	void browseBaseDir();
	void browseWorkspaceDir();
	void suggestFromProjectPath();

	QString m_startDir;
	QLineEdit *m_projectPath = nullptr;
	QLineEdit *m_projectName = nullptr;
	QLineEdit *m_fileList = nullptr;
	QLineEdit *m_baseDir = nullptr;
	QLineEdit *m_workspace = nullptr;
	QLineEdit *m_top = nullptr;
	QVector<TextInputEdit *> m_textInputs;
};

} // namespace svedit
