#include "input/PinyinUserDialog.h"

#include "input/PinyinUserStore.h"
#include "settings/AppSettings.h"

#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QTableWidget>
#include <QVBoxLayout>

namespace svedit {

PinyinUserDialog::PinyinUserDialog(PinyinUserStore *store, QWidget *parent)
	: QDialog(parent), m_store(store) {
	setObjectName(QStringLiteral("pinyinUserDialog"));
	setWindowTitle(QStringLiteral("管理用户词"));
	setSizeGripEnabled(true);
	const QRect available = screen() ? screen()->availableGeometry() : QRect(0, 0, 1280, 800);
	setMinimumSize(qMin(600, available.width() - 40), qMin(420, available.height() - 40));
	resize(qMin(680, available.width() - 40), qMin(520, available.height() - 40));
	auto *layout = new QVBoxLayout(this);
	auto *hint = new QLabel(QStringLiteral(
		"这里的修改立即生效，关闭窗口或取消设置不会撤销。仅管理本地学习数据，不修改基础词库及原有 pinyin_user.tsv。"), this);
	hint->setWordWrap(true);
	hint->setMinimumWidth(0);
	hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	layout->addWidget(hint);

	auto *filterRow = new QHBoxLayout;
	auto *filterLabel = new QLabel(QStringLiteral("筛选："), this);
	// 管理界面使用系统输入法，不连接被管理的共享控制器，避免筛选本身产生学习记录。
	m_filter = new QLineEdit(this);
	m_filter->setObjectName(QStringLiteral("pinyinUserFilter"));
	m_filter->setPlaceholderText(QStringLiteral("输入词或拼音"));
	m_filter->setClearButtonEnabled(true);
	filterLabel->setBuddy(m_filter);
	filterRow->addWidget(filterLabel);
	filterRow->addWidget(m_filter, 1);
	layout->addLayout(filterRow);

	m_table = new QTableWidget(0, 4, this);
	m_table->setObjectName(QStringLiteral("pinyinUserTable"));
	m_table->setHorizontalHeaderLabels({QStringLiteral("词"), QStringLiteral("拼音"),
		QStringLiteral("次数"), QStringLiteral("来源")});
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->setAlternatingRowColors(true);
	m_table->verticalHeader()->hide();
	m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::ResizeToContents);
	m_table->setSortingEnabled(true);
	m_table->setMinimumHeight(160);
	layout->addWidget(m_table, 1);

	m_summary = new QLabel(this);
	m_summary->setObjectName(QStringLiteral("pinyinUserSummary"));
	m_summary->setWordWrap(true);
	layout->addWidget(m_summary);
	auto *editRow = new QHBoxLayout;
	m_remove = new QPushButton(QStringLiteral("删除选中"), this);
	m_remove->setObjectName(QStringLiteral("pinyinUserRemove"));
	m_reset = new QPushButton(QStringLiteral("重置排序"), this);
	m_reset->setObjectName(QStringLiteral("pinyinUserReset"));
	m_reset->setToolTip(QStringLiteral("清除使用次数和最近使用记录，保留用户词"));
	m_clear = new QPushButton(QStringLiteral("清空学习数据…"), this);
	m_clear->setObjectName(QStringLiteral("pinyinUserClear"));
	m_clear->setToolTip(QStringLiteral("删除自动学习的词和使用记录，保留 TSV 导入词及基础词库"));
	for (QPushButton *button : {m_remove, m_reset, m_clear}) {
		button->setAutoDefault(false);
		editRow->addWidget(button);
	}
	editRow->addStretch();
	layout->addLayout(editRow);
	auto *fileRow = new QHBoxLayout;
	m_import = new QPushButton(QStringLiteral("导入 TSV…"), this);
	m_import->setObjectName(QStringLiteral("pinyinUserImport"));
	m_import->setToolTip(QStringLiteral("读取并合并词、拼音、次数三列的 TSV 文件，不修改来源文件"));
	m_export = new QPushButton(QStringLiteral("导出 TSV…"), this);
	m_export->setObjectName(QStringLiteral("pinyinUserExport"));
	for (QPushButton *button : {m_import, m_export}) {
		button->setAutoDefault(false);
		fileRow->addWidget(button);
	}
	fileRow->addStretch();
	layout->addLayout(fileRow);
	m_status = new QLabel(this);
	m_status->setObjectName(QStringLiteral("pinyinUserStatus"));
	m_status->setTextFormat(Qt::PlainText);
	m_status->setWordWrap(true);
	m_status->setMinimumWidth(0);
	m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	layout->addWidget(m_status);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	layout->addWidget(buttons);

	connect(m_filter, &QLineEdit::textChanged, this, &PinyinUserDialog::filterRows);
	connect(m_table, &QTableWidget::itemSelectionChanged, this, &PinyinUserDialog::updateActions);
	connect(m_remove, &QPushButton::clicked, this, &PinyinUserDialog::removeSelected);
	connect(m_reset, &QPushButton::clicked, this, &PinyinUserDialog::resetRanking);
	connect(m_clear, &QPushButton::clicked, this, &PinyinUserDialog::clearLearning);
	connect(m_import, &QPushButton::clicked, this, [this] {
		const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("导入用户词"),
			QString(), QStringLiteral("TSV 词库 (*.tsv);;所有文件 (*)"));
		if (!path.isEmpty())
			importTsv(path);
	});
	connect(m_export, &QPushButton::clicked, this, [this] {
		const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出用户词"),
			QStringLiteral("pinyin_export.tsv"), QStringLiteral("TSV 词库 (*.tsv)"));
		if (!path.isEmpty())
			exportTsv(path);
	});
	if (m_store) {
		connect(m_store, &PinyinUserStore::changed, this, &PinyinUserDialog::reload);
		connect(m_store, &PinyinUserStore::errorOccurred, this, [this](const QString &error) {
			showResult(false, error, QString());
		});
		connect(m_store, &QObject::destroyed, this, [this] {
			m_store = nullptr;
			reload();
		});
	}
	reload();
}

void PinyinUserDialog::reload() {
	m_table->setSortingEnabled(false);
	m_table->setRowCount(0);
	if (m_store) {
		const auto entries = m_store->entries();
		m_table->setRowCount(entries.size());
		for (int row = 0; row < entries.size(); ++row) {
			const auto &entry = entries.at(row);
			m_table->setItem(row, 0, new QTableWidgetItem(entry.word));
			m_table->setItem(row, 1, new QTableWidgetItem(entry.pinyin));
			auto *count = new QTableWidgetItem;
			count->setData(Qt::DisplayRole, entry.count);
			m_table->setItem(row, 2, count);
			m_table->setItem(row, 3, new QTableWidgetItem(entry.userWord
				? QStringLiteral("用户词") : QStringLiteral("使用记录")));
		}
	}
	m_table->setSortingEnabled(true);
	filterRows();
}

void PinyinUserDialog::filterRows() {
	const QString filter = m_filter->text().trimmed();
	QString compact = filter;
	compact.remove(QLatin1Char(' '));
	compact.remove(QLatin1Char('\''));
	int visible = 0;
	for (int row = 0; row < m_table->rowCount(); ++row) {
		QString pinyin = m_table->item(row, 1)->text();
		pinyin.remove(QLatin1Char(' '));
		pinyin.remove(QLatin1Char('\''));
		const bool match = filter.isEmpty() || m_table->item(row, 0)->text().contains(filter)
			|| pinyin.contains(compact, Qt::CaseInsensitive);
		m_table->setRowHidden(row, !match);
		if (match)
			++visible;
	}
	if (!m_store)
		m_summary->setText(QStringLiteral("用户词库不可用，请重新打开设置。"));
	else if (!m_table->rowCount())
		m_summary->setText(QStringLiteral("暂无学习记录。启用本地学习并确认中文词，或导入 TSV 词库。"));
	else
		m_summary->setText(QStringLiteral("显示 %1 / %2 条").arg(visible).arg(m_table->rowCount()));
	updateActions();
}

void PinyinUserDialog::updateActions() {
	bool selected = false;
	for (const QModelIndex &index : m_table->selectionModel()->selectedRows()) {
		if (!m_table->isRowHidden(index.row())) {
			selected = true;
			break;
		}
	}
	m_remove->setEnabled(m_store && selected);
	const bool populated = m_store && m_table->rowCount() > 0;
	m_reset->setEnabled(populated);
	m_clear->setEnabled(populated);
	m_export->setEnabled(populated);
	m_import->setEnabled(m_store != nullptr);
}

void PinyinUserDialog::removeSelected() {
	if (!m_store)
		return;
	QVector<QPair<QString, QString>> selected;
	for (const QModelIndex &index : m_table->selectionModel()->selectedRows()) {
		if (!m_table->isRowHidden(index.row()))
			selected.append(qMakePair(m_table->item(index.row(), 0)->text(),
				m_table->item(index.row(), 1)->text()));
	}
	if (selected.isEmpty() || QMessageBox::question(this, QStringLiteral("删除选中记录"),
		QStringLiteral("删除选中的 %1 条个人词或使用记录？此操作不可撤销，不会删除基础词库中的同名词。")
			.arg(selected.size()), QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
		return;
	for (const auto &entry : selected) {
		if (!m_store)
			return;
		QString error;
		if (!m_store->removeEntry(entry.first, entry.second, &error)) {
			showResult(false, error, QString());
			return;
		}
	}
	showResult(true, QString(), QStringLiteral("已删除选中记录。"));
}

void PinyinUserDialog::resetRanking() {
	if (!m_store)
		return;
	QString error;
	const bool ok = m_store->resetRanking(&error);
	showResult(ok, error, QStringLiteral("已重置使用次数和最近使用记录，用户词已保留。"));
}

void PinyinUserDialog::clearLearning() {
	if (!m_store || QMessageBox::question(this, QStringLiteral("清空学习数据"),
		QStringLiteral("删除自动学习的词和使用记录？此操作不可撤销。TSV 导入词、基础词库及原有 pinyin_user.tsv 将保留；导入词可用“删除选中”单独管理。"),
		QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes || !m_store)
		return;
	QString error;
	const bool ok = m_store->clearLearning(&error);
	showResult(ok, error, QStringLiteral("已清空自动学习记录，TSV 导入词已保留。"));
}

bool PinyinUserDialog::importTsv(const QString &path) {
	if (!m_store)
		return false;
	QString error;
	const bool ok = m_store->importTsv(path, &error);
	showResult(ok, error, QStringLiteral("用户词已导入并立即生效，来源文件未修改。"));
	return ok;
}

bool PinyinUserDialog::exportTsv(const QString &path) {
	if (!m_store)
		return false;
	// 导出不能覆盖启动时只读追加的原有词库，也不能破坏自动学习状态。
	const auto resolved = [](const QString &file) {
		const QFileInfo info(file);
		return info.exists() ? info.canonicalFilePath() : info.absoluteFilePath();
	};
	const QDir stateDir(QFileInfo(SettingsStore::defaultPath()).absolutePath());
	for (const QString &name : {QStringLiteral("pinyin_user.tsv"), QStringLiteral("pinyin_learning.json")}) {
		if (resolved(path) == resolved(stateDir.filePath(name))) {
			showResult(false, QStringLiteral("不能覆盖应用的原有词库或学习状态，请选择其他导出文件。"), QString());
			return false;
		}
	}
	QString error;
	const bool ok = m_store->exportTsv(path, &error);
	showResult(ok, error, QStringLiteral("用户词已导出。"));
	return ok;
}

void PinyinUserDialog::showResult(bool success, const QString &error, const QString &message) {
	m_status->setText(success ? message : QStringLiteral("操作失败：%1")
		.arg(error.isEmpty() ? QStringLiteral("用户词库不可用，请重试。") : error));
}

} // namespace svedit
