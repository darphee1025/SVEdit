#include "app/EncodingRepairDialog.h"

#include "app/Theme.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QDateTime>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFontDatabase>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit {
namespace {

QString hexBytes(const QByteArray &bytes) {
	QStringList parts;
	for (char byte : bytes) {
		parts.append(QStringLiteral("0x%1").arg(
			QString::number(static_cast<unsigned char>(byte), 16)
				.rightJustified(2, QLatin1Char('0')).toUpper()));
	}
	return parts.join(QLatin1Char(' '));
}

QString markerFor(const QByteArray &bytes) {
	return QStringLiteral("[%1]").arg(hexBytes(bytes));
}

QString singleLine(const QString &text) {
	QString out = text;
	out.replace(QLatin1Char('\r'), QStringLiteral("␍"));
	out.replace(QLatin1Char('\n'), QStringLiteral("⏎"));
	return out;
}

} // namespace

EncodingRepairDialog::EncodingRepairDialog(const QString &filePath,
	const QVector<EncodingIssue> &issues, qint64 fileBytes, bool issuesTruncated,
	QWidget *parent)
	: QDialog(parent)
	, m_filePath(filePath)
	, m_issues(issues)
	, m_fileBytes(fileBytes)
	, m_issuesTruncated(issuesTruncated) {
	setObjectName(QStringLiteral("encodingRepairDialog"));
	setWindowTitle(QStringLiteral("修复编码问题"));
	int width = 1040;
	int height = 620;
	if (QScreen *target = screen()) {
		const QRect available = target->availableGeometry();
		width = std::clamp(width, 760, std::max(760, available.width() - 40));
		height = std::clamp(height, 460, std::max(460, available.height() - 40));
	}
	resize(width, height);
	buildUi();
}

bool EncodingRepairDialog::denseFile() const {
	if (m_issuesTruncated || m_issues.size() > 200)
		return true;
	qint64 invalid = 0;
	for (const EncodingIssue &issue : m_issues)
		invalid += issue.byteLength;
	return invalid > 64 && m_fileBytes > 0 && invalid * 20 > m_fileBytes;
}

void EncodingRepairDialog::buildUi() {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(10, 10, 10, 10);
	layout->setSpacing(8);

	auto *title = new QLabel(QStringLiteral("<b>%1</b>")
		.arg(QFileInfo(m_filePath).fileName().toHtmlEscaped()), this);
	title->setTextFormat(Qt::RichText);
	layout->addWidget(title);

	qint64 invalidBytes = 0;
	for (const EncodingIssue &issue : m_issues)
		invalidBytes += issue.byteLength;
	auto *summary = new QLabel(QStringLiteral(
		"%1%2 处非法字节（%3 字节），文件共 %4 字节。请逐处决定替换文本，"
		"修复后才会重新写成有效 UTF-8。")
		.arg(m_issuesTruncated ? QStringLiteral("至少 ") : QString())
		.arg(m_issues.size()).arg(invalidBytes).arg(m_fileBytes), this);
	summary->setWordWrap(true);
	summary->setTextFormat(Qt::PlainText);
	layout->addWidget(summary);

	if (denseFile()) {
		auto *warning = new QLabel(QStringLiteral(
			"检测到大量非 UTF-8 字节，更像是整文件使用了 GBK/UTF-16 等其他编码。"
			"逐字节替换会破坏中文注释等内容；当前版本只支持 UTF-8 文件里的零星坏字节修复。"
			"可以关闭本窗口只读查看，编码重开将在后续版本提供。"), this);
		warning->setObjectName(QStringLiteral("encodingRepairDenseWarning"));
		warning->setWordWrap(true);
		warning->setStyleSheet(QStringLiteral("color: %1;")
			.arg(semanticColorHtml(SemanticTier::Warning)));
		layout->addWidget(warning);
	}

	m_table = new QTableWidget(m_issues.size(), 6, this);
	m_table->setObjectName(QStringLiteral("encodingRepairTable"));
	m_table->setHorizontalHeaderLabels({QStringLiteral("行"), QStringLiteral("字节列"),
		QStringLiteral("偏移"), QStringLiteral("原始字节"), QStringLiteral("上下文"),
		QStringLiteral("替换为")});
	m_table->verticalHeader()->setVisible(false);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setEditTriggers(QAbstractItemView::DoubleClicked
		| QAbstractItemView::SelectedClicked | QAbstractItemView::EditKeyPressed);
	m_table->horizontalHeader()->setStretchLastSection(false);
	m_table->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Fixed);
	m_table->setColumnWidth(5, 170);

	m_building = true;
	for (int row = 0; row < m_issues.size(); ++row) {
		const EncodingIssue &issue = m_issues.at(row);
		const QStringList cells = {QString::number(issue.line), QString::number(issue.column),
			QString::number(issue.byteOffset), hexBytes(issue.bytes), issue.context,
			QStringLiteral("?")};
		for (int column = 0; column < cells.size(); ++column) {
			auto *item = new QTableWidgetItem(cells.at(column));
			if (column != 5)
				item->setFlags(item->flags() & ~Qt::ItemIsEditable);
			if (column == 4)
				item->setToolTip(issue.context);
			if (column <= 2)
				item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
			m_table->setItem(row, column, item);
		}
	}
	m_building = false;
	if (m_table->rowCount() > 0)
		m_table->selectRow(0);
	layout->addWidget(m_table, 1);

	auto *bulkRow = new QHBoxLayout;
	bulkRow->addWidget(new QLabel(QStringLiteral("全部替换为："), this));
	m_bulkText = new QLineEdit(QStringLiteral("?"), this);
	m_bulkText->setObjectName(QStringLiteral("encodingRepairBulkText"));
	bulkRow->addWidget(m_bulkText, 1);
	auto *bulkButton = new QPushButton(QStringLiteral("应用到全部"), this);
	bulkButton->setObjectName(QStringLiteral("encodingRepairBulkApply"));
	connect(bulkButton, &QPushButton::clicked, this,
		[this] { applyBulk(m_bulkText->text()); });
	bulkRow->addWidget(bulkButton);
	auto *deleteButton = new QPushButton(QStringLiteral("全部删除这些字节"), this);
	connect(deleteButton, &QPushButton::clicked, this, [this] { applyBulk(QString()); });
	bulkRow->addWidget(deleteButton);
	layout->addLayout(bulkRow);

	auto *previewBox = new QGridLayout;
	auto *beforeLabel = new QLabel(QStringLiteral("原始："), this);
	auto *afterLabel = new QLabel(QStringLiteral("修复后："), this);
	m_previewBefore = new QLabel(this);
	m_previewBefore->setWordWrap(true);
	m_previewBefore->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_previewAfter = new QLabel(this);
	m_previewAfter->setObjectName(QStringLiteral("encodingRepairPreviewAfter"));
	m_previewAfter->setWordWrap(true);
	m_previewAfter->setTextInteractionFlags(Qt::TextSelectableByMouse);
	const QFont fixedFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	m_previewBefore->setFont(fixedFont);
	m_previewAfter->setFont(fixedFont);
	previewBox->addWidget(beforeLabel, 0, 0);
	previewBox->addWidget(m_previewBefore, 0, 1);
	previewBox->addWidget(afterLabel, 1, 0);
	previewBox->addWidget(m_previewAfter, 1, 1);
	previewBox->setColumnStretch(1, 1);
	layout->addLayout(previewBox);

	auto *backupRow = new QHBoxLayout;
	m_backup = new QCheckBox(QStringLiteral("保存原文件副本"), this);
	m_backup->setObjectName(QStringLiteral("encodingRepairBackup"));
	m_backup->setToolTip(QStringLiteral(
		"勾选后先把原始字节写到旁边的副本，再覆盖原文件。"
		"文件已在版本管理中时通常可以不留副本。"));
	backupRow->addWidget(m_backup);
	m_backupPath = new QLineEdit(this);
	m_backupPath->setObjectName(QStringLiteral("encodingRepairBackupPath"));
	m_backupPath->setEnabled(false);
	backupRow->addWidget(m_backupPath, 1);
	m_browseBackup = new QPushButton(QStringLiteral("浏览…"), this);
	m_browseBackup->setEnabled(false);
	backupRow->addWidget(m_browseBackup);
	layout->addLayout(backupRow);
	connect(m_backup, &QCheckBox::toggled, this, [this](bool checked) {
		m_backupPath->setEnabled(checked);
		m_browseBackup->setEnabled(checked);
		if (checked && m_backupPath->text().trimmed().isEmpty())
			m_backupPath->setText(proposedBackupPath());
	});
	connect(m_browseBackup, &QPushButton::clicked, this, [this] {
		const QString chosen = QFileDialog::getSaveFileName(this,
			QStringLiteral("保存原文件副本"), m_backupPath->text(),
			QStringLiteral("所有文件 (*)"));
		if (!chosen.isEmpty())
			m_backupPath->setText(chosen);
	});

	auto *note = new QLabel(QStringLiteral(
		"应用后会以 UTF-8 原子覆盖原文件，行尾与 BOM 保持不变；当前只读视图的撤销历史会清空。"
		"替换文本留空表示删除这几个字节。默认 ? 只是占位，请按上下文改成合适的字符。"), this);
	note->setWordWrap(true);
	note->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(note);

	m_status = new QLabel(this);
	m_status->setWordWrap(true);
	m_status->setStyleSheet(QStringLiteral("color: %1;")
		.arg(semanticColorHtml(SemanticTier::Warning)));
	layout->addWidget(m_status);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel, this);
	if (QPushButton *cancel = buttons->button(QDialogButtonBox::Cancel))
		cancel->setText(QStringLiteral("取消"));
	m_apply = new QPushButton(QStringLiteral("修复并覆盖原文件"), this);
	m_apply->setObjectName(QStringLiteral("encodingRepairApply"));
	m_apply->setDefault(true);
	buttons->addButton(m_apply, QDialogButtonBox::AcceptRole);
	connect(buttons, &QDialogButtonBox::accepted, this,
		&EncodingRepairDialog::validateAndAccept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);

	connect(m_table, &QTableWidget::itemSelectionChanged, this,
		[this] { updatePreview(); });
	connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
		if (!m_building && item && item->column() == 5)
			updatePreview();
	});
	connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int row, int column) {
		if (row >= 0 && row < m_issues.size() && column != 5)
			emit issueActivated(m_issues.at(row).line);
	});

	if (denseFile()) {
		m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
		m_bulkText->setEnabled(false);
		bulkButton->setEnabled(false);
		deleteButton->setEnabled(false);
		m_backup->setEnabled(false);
		m_apply->setEnabled(false);
	}
	updatePreview();
}

QString EncodingRepairDialog::replacementForRow(int row) const {
	if (!m_table || row < 0 || row >= m_table->rowCount())
		return QString();
	const QTableWidgetItem *item = m_table->item(row, 5);
	return item ? item->text() : QString();
}

void EncodingRepairDialog::updatePreview() {
	if (!m_table) {
		return;
	}
	const int row = m_table->currentRow();
	if (row < 0 || row >= m_issues.size()) {
		m_previewBefore->clear();
		m_previewAfter->clear();
		return;
	}
	const EncodingIssue &issue = m_issues.at(row);
	const QString replacement = replacementForRow(row);
	QString after = issue.context;
	const QString marker = markerFor(issue.bytes);
	after.replace(marker, replacement.isEmpty() ? QStringLiteral("（删除）")
		: singleLine(replacement));
	m_previewBefore->setText(singleLine(issue.context));
	m_previewAfter->setText(after);
}

void EncodingRepairDialog::applyBulk(const QString &text) {
	if (!m_table || denseFile())
		return;
	m_building = true;
	for (int row = 0; row < m_table->rowCount(); ++row) {
		if (QTableWidgetItem *item = m_table->item(row, 5))
			item->setText(text);
	}
	m_building = false;
	updatePreview();
}

QString EncodingRepairDialog::proposedBackupPath() const {
	const QString base = m_filePath + QStringLiteral(".bak");
	if (!QFileInfo::exists(base))
		return base;
	const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
	QString candidate = base + QLatin1Char('-') + stamp;
	int index = 1;
	while (QFileInfo::exists(candidate))
		candidate = base + QLatin1Char('-') + stamp + QLatin1Char('-')
			+ QString::number(++index);
	return candidate;
}

void EncodingRepairDialog::validateAndAccept() {
	if (denseFile())
		return;
	if (m_backup && m_backup->isChecked()) {
		const QString path = m_backupPath->text().trimmed();
		if (path.isEmpty()) {
			m_status->setText(QStringLiteral("勾选了保存副本，请填写备份路径。"));
			m_backupPath->setFocus();
			return;
		}
		if (QFileInfo::exists(path)) {
			m_status->setText(QStringLiteral("备份文件已存在，请换一个名字，避免覆盖已有文件。"));
			m_backupPath->setFocus();
			return;
		}
	}
	accept();
}

QVector<EncodingRepairEdit> EncodingRepairDialog::edits() const {
	QVector<EncodingRepairEdit> result;
	if (!m_table)
		return result;
	result.reserve(m_issues.size());
	for (int row = 0; row < m_issues.size(); ++row) {
		const EncodingIssue &issue = m_issues.at(row);
		result.append({issue.byteOffset, issue.byteLength, replacementForRow(row)});
	}
	return result;
}

bool EncodingRepairDialog::backupRequested() const {
	return m_backup && m_backup->isChecked() && !denseFile();
}

QString EncodingRepairDialog::backupPath() const {
	if (!backupRequested())
		return QString();
	return m_backupPath->text().trimmed();
}

} // namespace svedit
