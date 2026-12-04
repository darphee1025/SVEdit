#include "app/P4SubmitDialog.h"

#include "input/TextInputPlainTextEdit.h"

#include <QApplication>
#include <QCheckBox>
#include <QColor>
#include <QSignalBlocker>
#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace svedit {
namespace {

QColor disabledText() {
	return QColor(0x8a, 0x8a, 0x8a);
}

QString changeLabel(const p4::OpenedFile &file) {
	return file.defaultChange
		? QStringLiteral("default") : QStringLiteral("change %1").arg(file.change);
}

} // namespace

P4SubmitDialog::P4SubmitDialog(const P4Client &client, const QString &workingDirectory,
	QWidget *parent)
	: QDialog(parent), m_client(client), m_workingDirectory(workingDirectory) {
	setWindowTitle(QStringLiteral("Perforce 提交"));
	setModal(true);
	setSizeGripEnabled(true);
	resize(940, 600);

	if (m_workingDirectory.isEmpty() || !QFileInfo(m_workingDirectory).isDir()) {
		m_workingDirectory = client.pathPrefix.trimmed();
		if (m_workingDirectory.isEmpty() || !QFileInfo(m_workingDirectory).isDir())
			m_workingDirectory = QDir::currentPath();
	}

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(8, 8, 8, 8);
	layout->setSpacing(6);

	auto *title = new QLabel(QStringLiteral("Perforce 提交"), this);
	QFont titleFont = title->font();
	titleFont.setBold(true);
	title->setFont(titleFont);
	layout->addWidget(title);

	auto *clientLabel = new QLabel(QStringLiteral("Client：%1    工作区：%2")
		.arg(m_client.client, QDir::toNativeSeparators(m_workingDirectory)), this);
	clientLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	clientLabel->setToolTip(QStringLiteral("p4 -c %1\n%2").arg(m_client.client,
		QDir::toNativeSeparators(m_workingDirectory)));
	layout->addWidget(clientLabel);

	auto *hint = new QLabel(QStringLiteral(
		"仅默认 changelist 的文件可以在此勾选提交；编号 changelist 的文件请先在终端处理。"
		"提交说明会作为 p4 submit -d 的说明发送到服务器。"), this);
	hint->setWordWrap(true);
	layout->addWidget(hint);

	m_table = new QTableWidget(this);
	m_table->setObjectName(QStringLiteral("p4OpenedTable"));
	m_table->setColumnCount(5);
	m_table->setHorizontalHeaderLabels({QStringLiteral("选择"), QStringLiteral("文件"),
		QStringLiteral("操作"), QStringLiteral("Changelist"), QStringLiteral("Depot 路径")});
	m_table->verticalHeader()->setVisible(false);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setAlternatingRowColors(true);
	m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
	layout->addWidget(m_table, 1);

	auto *descriptionLabel = new QLabel(QStringLiteral("提交说明："), this);
	layout->addWidget(descriptionLabel);
	m_description = new TextInputPlainTextEdit(this);
	m_description->setObjectName(QStringLiteral("p4SubmitDescription"));
	m_description->setPlaceholderText(QStringLiteral("必填，例如：修复顶层反压握手"));
	m_description->setTabChangesFocus(true);
	m_description->setFixedHeight(86);
	layout->addWidget(m_description);

	auto *buttonRow = new QHBoxLayout;
	m_refresh = new QPushButton(QStringLiteral("刷新"), this);
	m_refresh->setObjectName(QStringLiteral("p4RefreshButton"));
	auto *selectAll = new QPushButton(QStringLiteral("全选可提交"), this);
	auto *clearSelection = new QPushButton(QStringLiteral("清空选择"), this);
	buttonRow->addWidget(m_refresh);
	buttonRow->addWidget(selectAll);
	buttonRow->addWidget(clearSelection);
	buttonRow->addStretch(1);
	auto *cancel = new QPushButton(QStringLiteral("取消"), this);
	m_submit = new QPushButton(QStringLiteral("提交"), this);
	m_submit->setObjectName(QStringLiteral("p4SubmitButton"));
	m_submit->setDefault(true);
	buttonRow->addWidget(cancel);
	buttonRow->addWidget(m_submit);
	layout->addLayout(buttonRow);

	m_status = new QLabel(this);
	m_status->setWordWrap(false);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	layout->addWidget(m_status);

	connect(m_refresh, &QPushButton::clicked, this, &P4SubmitDialog::reload);
	connect(selectAll, &QPushButton::clicked, this, [this] {
		QSignalBlocker blocker(m_table);
		for (int row = 0; row < m_checks.size(); ++row) {
			if (row < m_files.size() && m_files.at(row).defaultChange && m_checks.at(row))
				m_checks.at(row)->setChecked(true);
		}
		updateSubmitState();
	});
	connect(clearSelection, &QPushButton::clicked, this, [this] {
		QSignalBlocker blocker(m_table);
		for (QCheckBox *check : m_checks) {
			if (check)
				check->setChecked(false);
		}
		updateSubmitState();
	});
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	connect(m_submit, &QPushButton::clicked, this, &P4SubmitDialog::submitSelected);
	connect(m_description, &QPlainTextEdit::textChanged, this,
		&P4SubmitDialog::updateSubmitState);

	updateSubmitState();
	QTimer::singleShot(0, this, &P4SubmitDialog::reload);
}

void P4SubmitDialog::setInputController(TextInputController *controller) {
	if (m_description)
		m_description->setInputController(controller);
}

void P4SubmitDialog::setBuiltinInputEnabled(bool enabled) {
	if (m_description)
		m_description->setBuiltinInputEnabled(enabled);
}

void P4SubmitDialog::setPreferredDepotPaths(const QStringList &depotPaths) {
	m_preferredDepotPaths.clear();
	for (const QString &path : depotPaths) {
		if (!path.trimmed().isEmpty())
			m_preferredDepotPaths.insert(path.trimmed());
	}
}

void P4SubmitDialog::reload() {
	m_refresh->setEnabled(false);
	m_loadOk = false;
	m_submit->setEnabled(false);
	m_status->setText(QStringLiteral("正在查询 p4 opened…"));
	m_status->setToolTip(QString());
	QApplication::setOverrideCursor(Qt::WaitCursor);
	const p4::OpenedResult result = p4::openedFiles(m_client, m_workingDirectory, 30000);
	QApplication::restoreOverrideCursor();
	m_refresh->setEnabled(true);

	m_files = result.files;
	m_checks.clear();
	m_table->setRowCount(0);
	QSignalBlocker blocker(m_table);
	int defaultCount = 0;
	int numberedCount = 0;
	for (const p4::OpenedFile &file : m_files) {
		const int row = m_table->rowCount();
		m_table->insertRow(row);
		auto *check = new QCheckBox(m_table);
		check->setObjectName(QStringLiteral("p4FileCheck%1").arg(row));
		check->setEnabled(file.defaultChange);
		if (file.defaultChange && m_preferredDepotPaths.contains(file.depotPath))
			check->setChecked(true);
		connect(check, &QCheckBox::toggled, this, &P4SubmitDialog::updateSubmitState);
		m_table->setCellWidget(row, 0, check);
		m_checks.append(check);

		auto *name = new QTableWidgetItem(QFileInfo(file.depotPath).fileName());
		name->setToolTip(file.depotPath);
		if (file.defaultChange) {
			++defaultCount;
		} else {
			name->setForeground(disabledText());
			name->setToolTip(QStringLiteral("%1\n该文件在编号 changelist %2，需在终端提交或先 reopen 到 default")
				.arg(file.depotPath, file.change));
			++numberedCount;
		}
		m_table->setItem(row, 1, name);
		auto *action = new QTableWidgetItem(file.action);
		auto *change = new QTableWidgetItem(changeLabel(file));
		auto *depot = new QTableWidgetItem(file.depotPath);
		if (!file.defaultChange) {
			action->setForeground(disabledText());
			change->setForeground(disabledText());
			depot->setForeground(disabledText());
		}
		m_table->setItem(row, 2, action);
		m_table->setItem(row, 3, change);
		m_table->setItem(row, 4, depot);
	}

	if (!result.ok) {
		m_status->setText(QStringLiteral("p4 opened 失败：%1").arg(result.output));
		m_status->setToolTip(result.output);
		updateSubmitState();
		return;
	}
	m_loadOk = true;
	if (m_files.isEmpty()) {
		m_status->setText(QStringLiteral("没有需要提交的已打开文件"));
	} else {
		QString text = QStringLiteral("%1 个默认 changelist 文件可提交").arg(defaultCount);
		if (numberedCount > 0)
			text += QStringLiteral("；%1 个编号 changelist 文件需在终端处理").arg(numberedCount);
		m_status->setText(text);
	}
	m_status->setToolTip(result.output);
	updateSubmitState();
}

QStringList P4SubmitDialog::selectedDepotPaths() const {
	QStringList paths;
	for (int row = 0; row < m_checks.size() && row < m_files.size(); ++row) {
		if (m_checks.at(row) && m_files.at(row).defaultChange && m_checks.at(row)->isChecked())
			paths.append(m_files.at(row).depotPath);
	}
	return paths;
}

void P4SubmitDialog::updateSubmitState() {
	const int selected = selectedDepotPaths().size();
	const bool hasDescription = !m_description->toPlainText().trimmed().isEmpty();
	m_submit->setEnabled(m_loadOk && selected > 0 && hasDescription);
	m_submit->setToolTip(selected == 0 ? QStringLiteral("请先勾选至少一个文件")
		: (!hasDescription ? QStringLiteral("请填写提交说明") : QString()));
}

void P4SubmitDialog::submitSelected() {
	const QStringList paths = selectedDepotPaths();
	const QString description = m_description->toPlainText().trimmed();
	if (paths.isEmpty()) {
		QMessageBox::information(this, QStringLiteral("Perforce 提交"),
			QStringLiteral("请先勾选至少一个文件。"));
		return;
	}
	if (description.isEmpty()) {
		QMessageBox::information(this, QStringLiteral("Perforce 提交"),
			QStringLiteral("请填写提交说明（p4 submit -d）。"));
		return;
	}

	QStringList names;
	for (const QString &path : paths)
		names << QFileInfo(path).fileName();
	const QString preview = names.mid(0, 20).join(QStringLiteral("\n"));
	const QString more = names.size() > 20
		? QStringLiteral("\n…（共 %1 个）").arg(names.size()) : QString();
	const QMessageBox::StandardButton choice = QMessageBox::question(this,
		QStringLiteral("确认 Perforce 提交"),
		QStringLiteral("将立即向服务器提交 %1 个文件：\n%2%3\n\n说明：\n%4")
			.arg(paths.size()).arg(preview, more, description),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
	if (choice != QMessageBox::Yes)
		return;

	QApplication::setOverrideCursor(Qt::WaitCursor);
	const p4::SubmitResult result = p4::submitFiles(m_client, paths, description,
		m_workingDirectory, 120000);
	QApplication::restoreOverrideCursor();
	if (!result.ok) {
		m_status->setText(QStringLiteral("p4 submit 失败：%1").arg(result.output));
		m_status->setToolTip(result.output);
		QMessageBox::warning(this, QStringLiteral("Perforce 提交失败"), result.output);
		return;
	}
	m_status->setText(QStringLiteral("提交成功"));
	m_status->setToolTip(result.output);
	emit submitted(result.output);
	QMessageBox::information(this, QStringLiteral("Perforce 提交成功"), result.output);
	accept();
}

} // namespace svedit
