#include "app/ProjectWaves.h"

#include <QDateTime>
#include <QDirIterator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QThread>
#include <QVBoxLayout>
#include <algorithm>
#include <memory>

namespace svedit {
ProjectWaves::ProjectWaves(QWidget *parent) : QWidget(parent) {
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(4, 4, 4, 4);
	auto *top = new QHBoxLayout;
	search = new QLineEdit;
	search->setPlaceholderText("筛选文件名或目录");
	auto *reload = new QPushButton("刷新");
	top->addWidget(search);
	top->addWidget(reload);
	layout->addLayout(top);
	files = new QListWidget;
	files->setObjectName("projectWaveFiles");
	files->setTextElideMode(Qt::ElideMiddle);
	files->setUniformItemSizes(true);
	layout->addWidget(files, 1);
	summary = new QLabel("请先打开项目或工作目录");
	layout->addWidget(summary);
	connect(search, &QLineEdit::textChanged, this, &ProjectWaves::filter);
	connect(reload, &QPushButton::clicked, this, [this] { scan(root); });
	connect(files, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
		emit openRequested(item->data(Qt::UserRole).toString());
	});
}

ProjectWaves::~ProjectWaves() {
	if (scanThread) scanThread->requestInterruption();
}

QString ProjectWaves::waveDirectory(const QString &workspace) {
	if (workspace.isEmpty()) return {};
	const QString sim = QDir(workspace).filePath("sim");
	return QFileInfo(sim).isDir() ? sim : workspace;
}

void ProjectWaves::scan(const QString &directory) {
	if (scanThread) scanThread->requestInterruption();
	scanThread = nullptr;
	if (directory != root) search->clear();
	root = directory;
	files->clear();
	const QString base = root;
	summary->setToolTip(base);
	if (root.isEmpty() || !QFileInfo(root).isDir()) {
		summary->setText("请先打开项目或工作目录");
		return;
	}
	summary->setText("正在查找 VCD / FST / FSDB…");
	struct Entry { QString path; QDateTime modified; qint64 bytes; };
	auto entries = std::make_shared<QVector<Entry>>();
	auto *thread = QThread::create([base, entries] {
		QDirIterator it(base, QDir::Files | QDir::Dirs | QDir::Hidden | QDir::NoDotAndDotDot,
			QDirIterator::Subdirectories);
		while (it.hasNext()) {
			if (QThread::currentThread()->isInterruptionRequested()) return;
			const QString path = it.next();
			if (!path.endsWith(".vcd", Qt::CaseInsensitive) && !path.endsWith(".fst", Qt::CaseInsensitive)
				&& !path.endsWith(".fsdb", Qt::CaseInsensitive))
				continue;
			const auto info = it.fileInfo();
			if (info.isFile())
				entries->append({path, info.lastModified(), info.size()});
		}
		const QString sim = QDir(base).filePath("sim/");
		std::sort(entries->begin(), entries->end(), [sim](const Entry &a, const Entry &b) {
			const bool aSim = a.path.startsWith(sim);
			const bool bSim = b.path.startsWith(sim);
			if (aSim != bSim) return aSim;
			return a.modified == b.modified ? a.path < b.path : a.modified > b.modified;
		});
	});
	scanThread = thread;
	connect(thread, &QThread::finished, this, [this, entries, thread] {
		if (scanThread != thread) return;
		scanThread = nullptr;
		const QDir directory(root);
		for (const auto &entry : *entries) {
			const QString relative = directory.relativeFilePath(entry.path);
			auto *item = new QListWidgetItem(relative + "\n" + entry.modified.toString("yyyy-MM-dd HH:mm:ss")
				+ "   " + QLocale().formattedDataSize(entry.bytes), files);
			item->setData(Qt::UserRole, entry.path);
			item->setToolTip(entry.path);
		}
		filter();
	});
	connect(thread, &QThread::finished, thread, &QObject::deleteLater);
	thread->start();
}

void ProjectWaves::filter() {
	int shown = 0;
	for (int i = 0; i < files->count(); ++i) {
		auto *item = files->item(i);
		bool match = item->text().section('\n', 0, 0).contains(search->text().trimmed(), Qt::CaseInsensitive);
		item->setHidden(!match);
		if (match) ++shown;
	}
	summary->setText(QString("%1 / %2 个波形 · sim 优先，组内最新优先").arg(shown).arg(files->count()));
}
}
