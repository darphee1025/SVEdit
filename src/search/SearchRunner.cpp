#include "search/SearchRunner.h"

#include <utility>

namespace svedit {

ScanThread::ScanThread(QString root, QStringList files, bool fileListMode, SearchOptions options,
	QHash<QString, QString> documents)
	: m_root(std::move(root))
	, m_files(std::move(files))
	, m_fileListMode(fileListMode)
	, m_options(std::move(options))
	, m_documents(std::move(documents)) {
}

void ScanThread::run() {
	const ScanReport report = m_fileListMode
		? SearchModel::scanFiles(m_files, m_options, m_documents, m_cancel)
		: SearchModel::scanDirectory(m_root, m_options, m_documents, m_cancel);
	emit reportReady(report);
}

SearchRunner::SearchRunner(QObject *parent)
	: QObject(parent) {
	qRegisterMetaType<ScanReport>("svedit::ScanReport");
}

SearchRunner::~SearchRunner() {
	if (m_thread) {
		// 取消点在每个目录项与文件内每一行，wait 很快返回；不设超时：
		// 超时后继续析构会让仍在运行的线程失去合法的所属对象检查。
		m_thread->requestCancel();
		m_thread->wait();
	}
}

void SearchRunner::start(const QString &root, const SearchOptions &options,
	const QHash<QString, QString> &openDocuments) {
	startInternal(root, {}, false, options, openDocuments);
}

void SearchRunner::startFiles(const QStringList &files, const SearchOptions &options,
	const QHash<QString, QString> &openDocuments) {
	startInternal({}, files, true, options, openDocuments);
}

void SearchRunner::startInternal(QString root, QStringList files, bool fileListMode,
	const SearchOptions &options, const QHash<QString, QString> &openDocuments) {
	if (m_thread) {
		m_thread->requestCancel();
		m_thread->wait();
		// 结束时经 finished -> deleteLater 自毁；这里只断开引用。
	}

	m_running = true;
	emit started();

	// QThread 不允许重复 start，因此每次新建，结束后自毁
	auto *thread = new ScanThread(std::move(root), std::move(files), fileListMode, options,
		openDocuments);
	m_thread = thread;
	connect(thread, &ScanThread::reportReady, this, [this, thread](const ScanReport &report) {
		// 代际校验：被新的 start() 取代的旧线程回执直接丢弃，
		// 不清除当前扫描的 m_running/m_thread 状态。
		if (m_thread.data() != thread)
			return;
		m_running = false;
		m_thread = nullptr;
		emit reportReady(report);
		// 不能在这里 deleteLater：reportReady 可能早于 worker 返回并发出
		// finished 送达主线程，提前销毁运行中的 QThread 会造成悬空。统一由
		// 下面的 finished -> deleteLater 负责自毁。
	}, Qt::QueuedConnection);
	connect(thread, &QThread::finished, thread, &QObject::deleteLater);
	thread->start();
}

void SearchRunner::cancel() {
	if (m_thread)
		m_thread->requestCancel();
}

} // namespace svedit
