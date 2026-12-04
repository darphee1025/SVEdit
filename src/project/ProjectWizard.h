// 由文件列表创建项目：预填项目名/路径/基准/环境变量，系统环境变量按当前值快照。
#pragma once

#include <QDialog>
#include <QString>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QTableWidget;

namespace svedit {

class TextInputController;
class TextInputEdit;

class ProjectWizard : public QDialog {
	Q_OBJECT

public:
	/// fileListPath 可为空（新建项目入口，用户在向导内浏览）；startDir 是浏览默认目录。
	explicit ProjectWizard(const QString &fileListPath, const QString &startDir,
		QWidget *parent = nullptr);

	/// 生成成功、或用户选择「打开已有项目」后的项目文件路径；取消为空。
	QString projectPath() const { return m_resultPath; }
	QString fileListPath() const;

	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

protected:
	void accept() override;

private:
	struct EnvRow {
		enum Source { System, ListDefined, Missing };
		QString name;
		QString value;
		Source source = Missing;
		bool write = false;
	};

	void browseProjectFile();
	void browseFileList();
	void browseBaseDir();
	void browseWorkspaceDir();
	void refreshFromFileList();
	void rebuildEnvTable();
	void updateInferenceHint();
	void updateFileListDisplay();
	void updateProjectPathFromName();
	void updateNameFromProjectPath();
	QString buildConfigText() const;
	QString projectNameValue() const;
	QString projectDirValue() const;

	void collectEnvRows(const QString &baseDir, int *total, int *missingFiles);

	QString m_sourceFileList;
	QString m_startDir;
	QString m_resultPath;
	QString m_inferredBase;
	int m_entryTotal = 0;
	int m_entryMissing = 0;
	bool m_updating = false;
	bool m_nameEdited = false;
	bool m_pathEdited = false;
	bool m_hasUvm = false;
	QString m_uvmHome;

	QLineEdit *m_fileList = nullptr;
	QLineEdit *m_projectPath = nullptr;
	QLineEdit *m_projectName = nullptr;
	QLineEdit *m_baseDir = nullptr;
	QLineEdit *m_workspace = nullptr;
	QComboBox *m_topMode = nullptr;
	TextInputEdit *m_top = nullptr;
	QCheckBox *m_uvm = nullptr;
	QLabel *m_inferHint = nullptr;
	QTableWidget *m_envTable = nullptr;
	QVector<EnvRow> m_envRows;
	QVector<QCheckBox *> m_envChecks;
	QVector<QLineEdit *> m_envValues;
	QVector<TextInputEdit *> m_textInputs;
};

} // namespace svedit
