#include "project/ProjectWizard.h"

#include "input/TextInputEdit.h"
#include "project/FileList.h"
#include "project/ProjectFile.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QComboBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSaveFile>
#include <QTableWidget>
#include <QVBoxLayout>

#include <functional>

namespace svedit {
namespace {

QString quotedValue(const QString &value)
{
	if (value.contains(QLatin1Char(' ')) || value.contains(QLatin1Char('\t'))
		|| value.contains(QLatin1Char('#')) || value.contains(QLatin1String("//")))
		return QStringLiteral("\"%1\"").arg(value);
	return value;
}

bool looksLikeIdentifier(const QString &name)
{
	static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
	return identifier.match(name).hasMatch();
}

} // namespace

ProjectWizard::ProjectWizard(const QString &fileListPath, const QString &startDir,
	QWidget *parent)
	: QDialog(parent), m_sourceFileList(fileListPath),
	  m_startDir(startDir.isEmpty() ? QDir::homePath() : startDir) {
	setWindowTitle(QStringLiteral("从文件列表创建项目"));
	setModal(true);
	resize(780, 620);

	auto *layout = new QVBoxLayout(this);
	auto *title = new QLabel(this);
	title->setWordWrap(true);
	title->setText(fileListPath.isEmpty()
		? QStringLiteral("<b>从文件列表创建项目</b>：选择 .f/.lst 后会自动预填项目名、路径、基准目录与环境变量。")
		: QStringLiteral("<b>用 %1 创建项目？</b> 当前没有打开的项目；以下内容已按文件列表预填。")
			.arg(QFileInfo(fileListPath).fileName().toHtmlEscaped()));
	layout->addWidget(title);

	auto *form = new QFormLayout;
	form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
	auto addTextRow = [&](const QString &label, const QString &objectName,
		const QString &placeholder, const QString &browseText,
		std::function<void()> browse) {
		auto *row = new QWidget(this);
		auto *rowLayout = new QHBoxLayout(row);
		rowLayout->setContentsMargins(0, 0, 0, 0);
		auto *edit = new TextInputEdit(row);
		edit->setObjectName(objectName);
		edit->setPlaceholderText(placeholder);
		rowLayout->addWidget(edit, 1);
		if (!browseText.isEmpty()) {
			auto *button = new QPushButton(browseText, row);
			rowLayout->addWidget(button);
			connect(button, &QPushButton::clicked, this, browse);
		}
		form->addRow(label, row);
		m_textInputs.append(edit);
		return edit;
	};

	m_projectName = addTextRow(QStringLiteral("项目名称："), QStringLiteral("wizardNameEdit"),
		QStringLiteral("默认取文件列表基名"), QString(), {});
	m_projectPath = addTextRow(QStringLiteral("项目文件："), QStringLiteral("wizardPathEdit"),
		QStringLiteral("与项目名同名，默认放在文件列表同目录"), QStringLiteral("另存为…"),
		[this] { browseProjectFile(); });
	m_fileList = addTextRow(QStringLiteral("文件列表："), QStringLiteral("wizardFileListEdit"),
		QStringLiteral(".f / .lst 文件"), QStringLiteral("浏览…"),
		[this] { browseFileList(); });
	m_baseDir = addTextRow(QStringLiteral("基准目录："), QStringLiteral("wizardBaseDirEdit"),
		QStringLiteral("解析 .f 相对路径的目录"), QStringLiteral("浏览…"),
		[this] { browseBaseDir(); });
	m_workspace = addTextRow(QStringLiteral("工作目录："), QStringLiteral("wizardWorkspaceEdit"),
		QStringLiteral("文件树/工程搜索目录"), QStringLiteral("浏览…"),
		[this] { browseWorkspaceDir(); });

	auto *topRow = new QWidget(this);
	auto *topLayout = new QHBoxLayout(topRow);
	topLayout->setContentsMargins(0, 0, 0, 0);
	m_topMode = new QComboBox(topRow);
	m_topMode->setObjectName(QStringLiteral("wizardTopMode"));
	m_topMode->addItem(QStringLiteral("自动识别（推荐）"), false);
	m_topMode->addItem(QStringLiteral("手动指定"), true);
	topLayout->addWidget(m_topMode);
	m_top = new TextInputEdit(topRow);
	m_top->setObjectName(QStringLiteral("wizardTopEdit"));
	m_top->setPlaceholderText(QStringLiteral("例如 SOC_TOP"));
	m_top->setVisible(false);
	topLayout->addWidget(m_top, 1);
	form->addRow(QStringLiteral("顶层模块："), topRow);
	m_textInputs.append(m_top);
	connect(m_topMode, qOverload<int>(&QComboBox::currentIndexChanged), this, [this](int) {
		m_top->setVisible(m_topMode->currentData().toBool());
	});

	m_uvm = new QCheckBox(this);
	m_uvm->setObjectName(QStringLiteral("wizardUvmCheck"));
	m_uvm->setVisible(false);
	form->addRow(QString(), m_uvm);
	layout->addLayout(form);

	m_inferHint = new QLabel(this);
	m_inferHint->setObjectName(QStringLiteral("wizardInferHint"));
	m_inferHint->setWordWrap(true);
	QFont hintFont = m_inferHint->font();
	hintFont.setPointSize(std::max(7, hintFont.pointSize() - 1));
	m_inferHint->setFont(hintFont);
	layout->addWidget(m_inferHint);

	layout->addWidget(new QLabel(QStringLiteral(
		"环境变量（扫描文件列表及嵌套 .f）：系统环境按当前值快照写入 -env；"
		"文件列表内 `# svedit-env` 定义的变量不重复写；缺失项可在此填写。"), this));
	m_envTable = new QTableWidget(0, 4, this);
	m_envTable->setObjectName(QStringLiteral("wizardEnvTable"));
	m_envTable->setHorizontalHeaderLabels({QStringLiteral("写入"), QStringLiteral("变量"),
		QStringLiteral("值"), QStringLiteral("来源")});
	m_envTable->verticalHeader()->setVisible(false);
	m_envTable->setSelectionMode(QAbstractItemView::NoSelection);
	m_envTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_envTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Fixed);
	m_envTable->horizontalHeader()->resizeSection(0, 44);
	m_envTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	m_envTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	m_envTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	layout->addWidget(m_envTable, 1);

	auto *footHint = new QLabel(QStringLiteral(
		"项目文件与项目名同名；已存在时不会覆盖，会询问是否打开已有项目。"
		"取消则仅本次临时打开文件列表（稍后可在 项目 → 保存为项目… 生成配置）。"), this);
	footHint->setWordWrap(true);
	footHint->setFont(hintFont);
	layout->addWidget(footHint);

	auto *buttons = new QDialogButtonBox(this);
	auto *cancel = buttons->addButton(QStringLiteral("取消（仅本次临时打开）"),
		QDialogButtonBox::RejectRole);
	auto *ok = buttons->addButton(QStringLiteral("创建并打开"), QDialogButtonBox::AcceptRole);
	ok->setDefault(true);
	connect(ok, &QPushButton::clicked, this, [this] { accept(); });
	connect(cancel, &QPushButton::clicked, this, [this] { reject(); });
	layout->addWidget(buttons);

	connect(m_projectName, &QLineEdit::textEdited, this, [this] {
		if (m_updating)
			return;
		m_nameEdited = true;
		updateProjectPathFromName();
	});
	connect(m_projectPath, &QLineEdit::textEdited, this, [this] {
		if (m_updating)
			return;
		m_pathEdited = true;
		updateNameFromProjectPath();
		updateFileListDisplay();
	});
	connect(m_fileList, &QLineEdit::textEdited, this, [this](const QString &text) {
		const QString path = QFileInfo(text).isAbsolute()
			? text : QDir(m_startDir).filePath(text);
		if (QFileInfo(path).isFile())
			m_sourceFileList = QFileInfo(path).absoluteFilePath();
		refreshFromFileList();
	});

	if (!m_sourceFileList.isEmpty()) {
		m_fileList->setText(QFileInfo(m_sourceFileList).absoluteFilePath());
		refreshFromFileList();
	} else {
		m_inferHint->setText(QStringLiteral("请选择 .f/.lst 文件后再生成项目。"));
	}
}

QString ProjectWizard::fileListPath() const
{
	return m_sourceFileList;
}

void ProjectWizard::setInputController(TextInputController *controller)
{
	for (TextInputEdit *edit : m_textInputs)
		edit->setInputController(controller);
}

void ProjectWizard::setBuiltinInputEnabled(bool enabled)
{
	for (TextInputEdit *edit : m_textInputs)
		edit->setBuiltinInputEnabled(enabled);
}

void ProjectWizard::browseProjectFile()
{
	const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("项目文件"),
		m_projectPath->text().isEmpty()
			? QDir(m_startDir).filePath(QStringLiteral(".svedit-project"))
			: m_projectPath->text(),
		QStringLiteral("SVEdit 项目 (*.svedit-project)"));
	if (path.isEmpty())
		return;
	m_projectPath->setText(path);
	m_pathEdited = true;
	updateNameFromProjectPath();
	updateFileListDisplay();
}

void ProjectWizard::browseFileList()
{
	const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("文件列表"),
		m_startDir, QStringLiteral("文件列表 (*.f *.F *.lst);;所有文件 (*)"));
	if (path.isEmpty())
		return;
	m_sourceFileList = QFileInfo(path).absoluteFilePath();
	m_nameEdited = false;
	m_pathEdited = false;
	m_fileList->setText(path);
	refreshFromFileList();
}

void ProjectWizard::browseBaseDir()
{
	const QString dir = QFileDialog::getExistingDirectory(this,
		QStringLiteral("基准目录"), m_baseDir->text());
	if (!dir.isEmpty())
		m_baseDir->setText(QDir::cleanPath(dir));
}

void ProjectWizard::browseWorkspaceDir()
{
	const QString dir = QFileDialog::getExistingDirectory(this,
		QStringLiteral("工作目录"), m_workspace->text());
	if (!dir.isEmpty())
		m_workspace->setText(QDir::cleanPath(dir));
}

void ProjectWizard::refreshFromFileList()
{
	if (m_sourceFileList.isEmpty() || !QFileInfo(m_sourceFileList).isFile()) {
		m_envRows.clear();
		rebuildEnvTable();
		m_inferHint->setText(QStringLiteral("请选择 .f/.lst 文件后再生成项目。"));
		return;
	}
	const QFileInfo info(m_sourceFileList);
	const QString here = info.absolutePath();
	const QString parent = QDir::cleanPath(here + QStringLiteral("/.."));

	auto trial = [&](const QString &base, int *total, int *missing) {
		project::EnvExpander env(base, {});
		project::FileListOptions options;
		options.evaluateConditionals = true;
		const project::FileListResult parsed = project::parseFileList(m_sourceFileList,
			base, false, env, options);
		*total = parsed.files.size();
		*missing = 0;
		for (const QString &file : parsed.files) {
			if (!QFileInfo(file).isFile())
				++*missing;
		}
		return parsed;
	};
	int hereTotal = 0, hereMissing = 0;
	const project::FileListResult hereParsed = trial(here, &hereTotal, &hereMissing);
	int parentTotal = 0, parentMissing = 0;
	const project::FileListResult parentParsed = trial(parent, &parentTotal, &parentMissing);
	const bool useParent = parentMissing < hereMissing;
	const QString bestBase = useParent ? parent : here;
	m_entryTotal = useParent ? parentTotal : hereTotal;
	m_entryMissing = useParent ? parentMissing : hereMissing;
	m_inferredBase = bestBase;
	const project::FileListResult &entries = useParent ? parentParsed : hereParsed;

	m_updating = true;
	m_baseDir->setText(bestBase);
	m_workspace->setText(bestBase);
	if (!m_nameEdited || m_projectName->text().trimmed().isEmpty())
		m_projectName->setText(info.completeBaseName());
	if (!m_pathEdited || m_projectPath->text().trimmed().isEmpty())
		m_projectPath->setText(QDir(here).filePath(
			info.completeBaseName() + QStringLiteral(".svedit-project")));
	updateFileListDisplay();
	updateInferenceHint();
	m_updating = false;

	// 扫描所有 .f（含嵌套）里的变量引用与 `# svedit-env` 定义。
	QStringList listFiles{m_sourceFileList};
	for (const project::FileListEntry &entry : entries.entries) {
		if (entry.kind == project::FileListEntryKind::FileList
			&& !listFiles.contains(entry.path))
			listFiles.append(entry.path);
	}
	QSet<QString> defined;
	QStringList referenced;
	static const QRegularExpression refPattern(QStringLiteral(
		"(?<!\\$)\\$(?:\\{([A-Za-z_][A-Za-z0-9_]*)\\}|([A-Za-z_][A-Za-z0-9_]*))"));
	for (const QString &file : listFiles) {
		QFile input(file);
		if (!input.open(QIODevice::ReadOnly))
			continue;
		const QStringList lines = QString::fromUtf8(input.readAll()).split(QLatin1Char('\n'));
		bool inScope = false;
		for (const QString &line : lines) {
			const QString trimmed = line.trimmed();
			if (trimmed.startsWith(QStringLiteral("# svedit-env"))) {
				const QString rest = trimmed.mid(QStringLiteral("# svedit-env").size()).trimmed();
				if (rest.startsWith(QStringLiteral("end"))) {
					inScope = false;
					continue;
				}
				QString assignment = rest;
				if (rest.startsWith(QStringLiteral("start")))
					assignment = rest.mid(5).trimmed();
				const int equal = assignment.indexOf(QLatin1Char('='));
				if (equal > 0) {
					const QString name = assignment.left(equal).trimmed();
					if (looksLikeIdentifier(name))
						defined.insert(name);
				}
				if (rest.startsWith(QStringLiteral("start")))
					inScope = true;
				continue;
			}
			if (inScope) {
				const int equal = trimmed.indexOf(QLatin1Char('='));
				if (equal > 0) {
					const QString name = trimmed.left(equal).trimmed();
					if (looksLikeIdentifier(name)) {
						defined.insert(name);
						continue;
					}
				}
			}
			if (trimmed.isEmpty() || trimmed.startsWith(QLatin1Char('#'))
				|| trimmed.startsWith(QStringLiteral("//")))
				continue;
			auto it = refPattern.globalMatch(line);
			while (it.hasNext()) {
				const QRegularExpressionMatch match = it.next();
				const QString name = match.captured(1).isEmpty()
					? match.captured(2) : match.captured(1);
				if (name.isEmpty() || name == QLatin1String("PROJECT_DIR"))
					continue;
				if (!referenced.contains(name))
					referenced.append(name);
			}
		}
	}

	m_envRows.clear();
	for (const QString &name : referenced) {
		EnvRow row;
		row.name = name;
		if (defined.contains(name)) {
			row.source = EnvRow::ListDefined;
			row.value = QStringLiteral("（文件列表内定义）");
		} else if (qEnvironmentVariableIsSet(name.toLocal8Bit().constData())) {
			row.source = EnvRow::System;
			row.value = QString::fromLocal8Bit(qgetenv(name.toLocal8Bit().constData()));
			row.write = true;
		} else {
			row.source = EnvRow::Missing;
			row.write = true;
		}
		m_envRows.append(row);
	}

	// UVM：$UVM_HOME 指向存在目录时给勾选。
	m_uvmHome = QString::fromLocal8Bit(qgetenv("UVM_HOME"));
	m_hasUvm = !m_uvmHome.isEmpty() && QFileInfo(m_uvmHome).isDir();
	m_uvm->setVisible(m_hasUvm);
	if (m_hasUvm) {
		m_uvm->setText(QStringLiteral("加载 UVM 源码：%1").arg(m_uvmHome));
		m_uvm->setChecked(true);
	}
	rebuildEnvTable();
}

void ProjectWizard::rebuildEnvTable()
{
	m_envChecks.clear();
	m_envValues.clear();
	m_envTable->setRowCount(0);
	m_envTable->setRowCount(m_envRows.size());
	for (int i = 0; i < m_envRows.size(); ++i) {
		const EnvRow &row = m_envRows.at(i);
		auto *check = new QCheckBox;
		check->setChecked(row.write);
		check->setEnabled(row.source != EnvRow::ListDefined);
		check->setToolTip(row.source == EnvRow::ListDefined
			? QStringLiteral("该变量由文件列表内的 # svedit-env 定义，不写入 -env")
			: QStringLiteral("写入 -env NAME=值"));
		auto *checkCell = new QWidget;
		auto *checkLayout = new QHBoxLayout(checkCell);
		checkLayout->setContentsMargins(0, 0, 0, 0);
		checkLayout->setAlignment(Qt::AlignCenter);
		checkLayout->addWidget(check);
		m_envTable->setCellWidget(i, 0, checkCell);
		m_envTable->setItem(i, 1, new QTableWidgetItem(row.name));
		auto *value = new QLineEdit(row.value);
		if (row.source == EnvRow::ListDefined) {
			value->setReadOnly(true);
			value->setEnabled(false);
		} else if (row.source == EnvRow::Missing) {
			value->setPlaceholderText(QStringLiteral("系统环境未设置；填写后写入 -env"));
		}
		m_envTable->setCellWidget(i, 2, value);
		QString source;
		switch (row.source) {
		case EnvRow::System:
			source = QStringLiteral("系统环境 · 快照");
			break;
		case EnvRow::ListDefined:
			source = QStringLiteral("文件列表内定义");
			break;
		case EnvRow::Missing:
			source = QStringLiteral("缺失（可填写）");
			break;
		}
		m_envTable->setItem(i, 3, new QTableWidgetItem(source));
		m_envChecks.append(check);
		m_envValues.append(value);
	}
}

void ProjectWizard::updateInferenceHint()
{
	if (m_entryTotal == 0) {
		m_inferHint->setText(QStringLiteral("文件列表没有解析出条目；仍可创建项目后检查。"));
		return;
	}
	if (m_entryMissing == 0) {
		m_inferHint->setText(QStringLiteral("基准目录按 %1 个条目全部命中推断：%2")
			.arg(m_entryTotal).arg(m_inferredBase));
	} else {
		m_inferHint->setText(QStringLiteral("基准目录按缺失 %1 / 共 %2 个条目推断：%3")
			.arg(m_entryMissing).arg(m_entryTotal).arg(m_inferredBase));
	}
}

void ProjectWizard::updateFileListDisplay()
{
	if (m_sourceFileList.isEmpty())
		return;
	const QString projectDir = m_projectPath->text().trimmed().isEmpty()
		? QFileInfo(m_sourceFileList).absolutePath()
		: QFileInfo(m_projectPath->text().trimmed()).absolutePath();
	const QString relative = QDir(projectDir).relativeFilePath(m_sourceFileList);
	const QString display = (!relative.startsWith(QStringLiteral(".."))
		&& !QDir::isAbsolutePath(relative)) ? relative : m_sourceFileList;
	if (m_fileList->text() != display)
		m_fileList->setText(display);
}

void ProjectWizard::updateProjectPathFromName()
{
	if (m_updating)
		return;
	const QString name = m_projectName->text().trimmed();
	if (name.isEmpty())
		return;
	QString dir = m_projectPath->text().trimmed().isEmpty()
		? QString() : QFileInfo(m_projectPath->text().trimmed()).absolutePath();
	if (dir.isEmpty() && !m_sourceFileList.isEmpty())
		dir = QFileInfo(m_sourceFileList).absolutePath();
	if (dir.isEmpty())
		return;
	m_updating = true;
	m_projectPath->setText(QDir(dir).filePath(name + QStringLiteral(".svedit-project")));
	m_updating = false;
	updateFileListDisplay();
}

void ProjectWizard::updateNameFromProjectPath()
{
	if (m_updating)
		return;
	QString base = QFileInfo(m_projectPath->text().trimmed()).fileName();
	if (base.endsWith(QStringLiteral(".svedit-project"), Qt::CaseInsensitive))
		base.chop(QStringLiteral(".svedit-project").size());
	if (!base.isEmpty()) {
		m_updating = true;
		m_projectName->setText(base);
		m_updating = false;
	}
}

QString ProjectWizard::projectNameValue() const
{
	return m_projectName->text().trimmed();
}

QString ProjectWizard::projectDirValue() const
{
	return QFileInfo(m_projectPath->text().trimmed()).absolutePath();
}

void ProjectWizard::accept()
{
	if (m_sourceFileList.isEmpty() || !QFileInfo(m_sourceFileList).isFile()) {
		QMessageBox::warning(this, QStringLiteral("文件列表无效"),
			QStringLiteral("请选择一个存在的 .f/.lst 文件。"));
		return;
	}
	const QString projectPath = m_projectPath->text().trimmed();
	if (projectPath.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("项目文件路径为空"),
			QStringLiteral("请指定 .svedit-project 的保存位置。"));
		return;
	}
	if (projectNameValue().isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("项目名为空"),
			QStringLiteral("项目名会写进 -name，也会用于配置文件命名。"));
		return;
	}
	const QFileInfo projectInfo(projectPath);
	if (!projectInfo.absoluteDir().exists()) {
		QMessageBox::warning(this, QStringLiteral("目录不存在"),
			QStringLiteral("项目文件所在目录不存在：%1").arg(projectInfo.absolutePath()));
		return;
	}
	if (!QFileInfo(m_baseDir->text().trimmed()).isDir()) {
		QMessageBox::warning(this, QStringLiteral("基准目录无效"),
			QStringLiteral("基准目录不存在：%1").arg(m_baseDir->text().trimmed()));
		return;
	}
	if (!QFileInfo(m_workspace->text().trimmed()).isDir()) {
		QMessageBox::warning(this, QStringLiteral("工作目录无效"),
			QStringLiteral("工作目录不存在：%1").arg(m_workspace->text().trimmed()));
		return;
	}

	if (projectInfo.exists()) {
		auto *openExisting = new QMessageBox(QMessageBox::Question,
			QStringLiteral("项目文件已存在"),
			QStringLiteral("目标项目文件已存在：\n%1\n\n打开已有项目，还是取消后换一个名字？")
				.arg(projectPath),
			QMessageBox::NoButton, this);
		auto *open = openExisting->addButton(QStringLiteral("打开已有项目"),
			QMessageBox::AcceptRole);
		openExisting->addButton(QStringLiteral("取消"), QMessageBox::RejectRole);
		openExisting->exec();
		const bool accepted = openExisting->clickedButton() == open;
		delete openExisting;
		if (!accepted)
			return; // 回到向导，可改名/另存
		m_resultPath = projectPath;
		QDialog::accept();
		return;
	}

	const QString text = buildConfigText();
	QSaveFile file(projectPath);
	if (!file.open(QIODevice::WriteOnly) || file.write(text.toUtf8()) < 0
		|| !file.commit()) {
		QMessageBox::warning(this, QStringLiteral("创建项目失败"),
			QStringLiteral("无法写入项目文件：%1").arg(projectPath));
		return;
	}
	m_resultPath = projectPath;
	QDialog::accept();
}

QString ProjectWizard::buildConfigText() const
{
	QString text = project::projectFileCommentHeader();
	text += QStringLiteral("-doubleClickDrive\n");
	text += QStringLiteral("-name %1\n").arg(quotedValue(projectNameValue()));
	text += QStringLiteral("-base %1\n").arg(quotedValue(m_baseDir->text().trimmed()));
	text += QStringLiteral("-workspace %1\n").arg(quotedValue(m_workspace->text().trimmed()));
	text += QStringLiteral("-f %1\n").arg(quotedValue(m_fileList->text().trimmed()));
	if (m_topMode->currentData().toBool()) {
		const QString top = m_top->text().trimmed();
		if (!top.isEmpty())
			text += QStringLiteral("-top %1\n").arg(quotedValue(top));
	}
	for (int i = 0; i < m_envRows.size() && i < m_envChecks.size()
		&& i < m_envValues.size(); ++i) {
		if (m_envRows.at(i).source == EnvRow::ListDefined)
			continue;
		if (!m_envChecks.at(i)->isChecked())
			continue;
		const QString value = m_envValues.at(i)->text().trimmed();
		if (value.isEmpty())
			continue;
		text += QStringLiteral("-env %1=%2\n").arg(m_envRows.at(i).name, quotedValue(value));
	}
	if (m_uvm && m_hasUvm && m_uvm->isChecked() && !m_uvmHome.isEmpty()) {
		text += QStringLiteral("-uvm_home %1\n").arg(quotedValue(m_uvmHome));
		text += QStringLiteral("-uvm\n");
	}
	return text;
}

} // namespace svedit
