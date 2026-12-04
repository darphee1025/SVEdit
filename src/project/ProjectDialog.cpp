#include "project/ProjectDialog.h"

#include "input/TextInputEdit.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace svedit {

namespace {

QWidget *pathRow(QWidget *parent, QLineEdit **edit, QPushButton **button,
	const QString &buttonText, const QString &placeholder,
	QVector<TextInputEdit *> *textInputs) {
	auto *row = new QWidget(parent);
	auto *layout = new QHBoxLayout(row);
	layout->setContentsMargins(0, 0, 0, 0);
	auto *input = new TextInputEdit(row);
	*edit = input;
	if (textInputs)
		textInputs->append(input);
	(*edit)->setPlaceholderText(placeholder);
	*button = new QPushButton(buttonText, row);
	layout->addWidget(*edit, 1);
	layout->addWidget(*button);
	return row;
}

QString projectPathWithSuffix(QString path) {
	path = path.trimmed();
	if (path.isEmpty())
		return path;
	if (!path.endsWith(QLatin1String(".svedit-project")))
		path += QLatin1String(".svedit-project");
	return QDir::cleanPath(path);
}

} // namespace

ProjectDialog::ProjectDialog(const QString &startDir, QWidget *parent)
	: QDialog(parent)
	, m_startDir(startDir.isEmpty() ? QDir::homePath() : startDir) {
	setWindowTitle(QStringLiteral("新建项目"));
	setModal(true);
	resize(680, 380);

	auto *layout = new QVBoxLayout(this);
	auto *form = new QFormLayout();

	QPushButton *projectBrowse = nullptr;
	form->addRow(QStringLiteral("项目文件："), pathRow(this, &m_projectPath, &projectBrowse,
		QStringLiteral("另存为…"), QStringLiteral("例如 /path/to/work/.svedit-project"),
		&m_textInputs));
	connect(projectBrowse, &QPushButton::clicked, this, &ProjectDialog::browseProjectFile);
	m_projectPath->setObjectName(QStringLiteral("projectPathEdit"));
	m_projectPath->setText(QDir(m_startDir).filePath(QStringLiteral(".svedit-project")));

	auto *projectNameInput = new TextInputEdit(this);
	m_projectName = projectNameInput;
	m_projectName->setObjectName(QStringLiteral("projectNameEdit"));
	m_textInputs.append(projectNameInput);
	m_projectName->setPlaceholderText(QStringLiteral("默认取项目文件名"));
	form->addRow(QStringLiteral("项目名称："), m_projectName);

	QPushButton *fileListBrowse = nullptr;
	form->addRow(QStringLiteral("文件列表（-f）："), pathRow(this, &m_fileList, &fileListBrowse,
		QStringLiteral("浏览…"), QStringLiteral(".f / .lst 文件"), &m_textInputs));
	m_fileList->setObjectName(QStringLiteral("projectFileListEdit"));
	connect(fileListBrowse, &QPushButton::clicked, this, &ProjectDialog::browseFileList);

	QPushButton *baseBrowse = nullptr;
	form->addRow(QStringLiteral("基准目录："), pathRow(this, &m_baseDir, &baseBrowse,
		QStringLiteral("浏览…"), QStringLiteral("解析 .f 相对路径的目录"), &m_textInputs));
	m_baseDir->setObjectName(QStringLiteral("projectBaseDirEdit"));
	connect(baseBrowse, &QPushButton::clicked, this, &ProjectDialog::browseBaseDir);
	m_baseDir->setText(m_startDir);

	QPushButton *workspaceBrowse = nullptr;
	form->addRow(QStringLiteral("工作目录："), pathRow(this, &m_workspace, &workspaceBrowse,
		QStringLiteral("浏览…"), QStringLiteral("文件树/工程搜索目录"), &m_textInputs));
	m_workspace->setObjectName(QStringLiteral("projectWorkspaceEdit"));
	connect(workspaceBrowse, &QPushButton::clicked, this, &ProjectDialog::browseWorkspaceDir);
	m_workspace->setText(m_startDir);

	auto *topInput = new TextInputEdit(this);
	m_top = topInput;
	m_top->setObjectName(QStringLiteral("projectTopEdit"));
	m_textInputs.append(topInput);
	m_top->setPlaceholderText(QStringLiteral("例如 PRJ_TOP；留空则自动识别"));
	form->addRow(QStringLiteral("顶层模块："), m_top);

	layout->addLayout(form);
	auto *hint = new QLabel(QStringLiteral(
		"项目文件使用 EDA 文本格式，每行一个选项，例如：\n"
		"-name demo\n-base /work\n-workspace /work/rtl\n-f rtl/files.f\n-top top\n"
		"文件列表中的相对路径按“基准目录”解析；项目文件中的 -f 相对项目文件所在目录。"), this);
	hint->setWordWrap(true);
	hint->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(hint);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("创建并打开"));
	buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
	connect(buttons, &QDialogButtonBox::accepted, this, &ProjectDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);
}

QString ProjectDialog::projectPath() const {
	return projectPathWithSuffix(m_projectPath->text());
}

QString ProjectDialog::projectName() const {
	QString name = m_projectName->text().trimmed();
	if (!name.isEmpty())
		return name;
	const QFileInfo info(projectPath());
	name = info.fileName();
	if (name.endsWith(QLatin1String(".svedit-project")))
		name.chop(QStringLiteral(".svedit-project").size());
	if (name.isEmpty())
		name = QFileInfo(info.absolutePath()).fileName();
	return name;
}

QString ProjectDialog::fileListPath() const {
	return QDir::cleanPath(m_fileList->text().trimmed());
}

QString ProjectDialog::baseDir() const {
	return QDir::cleanPath(m_baseDir->text().trimmed());
}

QString ProjectDialog::workspaceDir() const {
	return QDir::cleanPath(m_workspace->text().trimmed());
}

QString ProjectDialog::topModule() const {
	return m_top->text().trimmed();
}

void ProjectDialog::browseProjectFile() {
	QString path = QFileDialog::getSaveFileName(this, QStringLiteral("保存项目文件"),
		m_projectPath->text(), QStringLiteral("SVEdit 项目 (*.svedit-project);;所有文件 (*)"));
	if (path.isEmpty())
		return;
	path = projectPathWithSuffix(path);
	m_projectPath->setText(path);
	suggestFromProjectPath();
}

void ProjectDialog::browseFileList() {
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("选择文件列表"),
		m_startDir, QStringLiteral("文件列表 (*.f *.F *.lst);;所有文件 (*)"));
	if (path.isEmpty())
		return;
	m_fileList->setText(QDir::cleanPath(path));
	const QString dir = QFileInfo(path).absolutePath();
	if (m_baseDir->text().trimmed().isEmpty() || m_baseDir->text() == m_startDir)
		m_baseDir->setText(dir);
	if (m_workspace->text().trimmed().isEmpty() || m_workspace->text() == m_startDir)
		m_workspace->setText(dir);
}

void ProjectDialog::browseBaseDir() {
	const QString path = QFileDialog::getExistingDirectory(this,
		QStringLiteral("选择基准目录"), m_baseDir->text());
	if (!path.isEmpty())
		m_baseDir->setText(path);
}

void ProjectDialog::browseWorkspaceDir() {
	const QString path = QFileDialog::getExistingDirectory(this,
		QStringLiteral("选择工作目录"), m_workspace->text());
	if (!path.isEmpty())
		m_workspace->setText(path);
}

void ProjectDialog::suggestFromProjectPath() {
	if (!m_projectName->text().trimmed().isEmpty())
		return;
	QString name = QFileInfo(projectPath()).fileName();
	if (name.endsWith(QLatin1String(".svedit-project")))
		name.chop(QStringLiteral(".svedit-project").size());
	if (name.isEmpty())
		name = QFileInfo(QFileInfo(projectPath()).absolutePath()).fileName();
	m_projectName->setText(name);
}

void ProjectDialog::setInputController(TextInputController *controller) {
	for (TextInputEdit *input : m_textInputs)
		input->setInputController(controller);
}

void ProjectDialog::setBuiltinInputEnabled(bool enabled) {
	for (TextInputEdit *input : m_textInputs)
		input->setBuiltinInputEnabled(enabled);
}

void ProjectDialog::accept() {
	const QString project = projectPath();
	if (project.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("项目文件路径为空"),
			QStringLiteral("请指定 .svedit-project 的保存位置。"));
		return;
	}
	if (!QFileInfo(project).absoluteDir().exists()) {
		QMessageBox::warning(this, QStringLiteral("目录不存在"),
			QStringLiteral("项目文件所在目录不存在：%1").arg(QFileInfo(project).absolutePath()));
		return;
	}
	if (!QFileInfo(fileListPath()).isFile()) {
		QMessageBox::warning(this, QStringLiteral("文件列表无效"),
			QStringLiteral("请选择一个存在的 .f/.lst 文件。"));
		return;
	}
	if (!QFileInfo(baseDir()).isDir()) {
		QMessageBox::warning(this, QStringLiteral("基准目录无效"),
			QStringLiteral("基准目录不存在：%1").arg(baseDir()));
		return;
	}
	if (!QFileInfo(workspaceDir()).isDir()) {
		QMessageBox::warning(this, QStringLiteral("工作目录无效"),
			QStringLiteral("工作目录不存在：%1").arg(workspaceDir()));
		return;
	}
	QDialog::accept();
}

} // namespace svedit
