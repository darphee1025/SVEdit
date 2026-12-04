// 工作目录搜索的后台执行器：不阻塞界面，可取消，过期结果直接丢弃。
//
// 线程模型：取消标志由 ScanThread 自身持有（SearchRunner 只保留指回它的指针），
// 这样线程的生命周期不依赖 SearchRunner 的存活；被新扫描取代的旧线程照常跑完并
// 自毁，其回执在主线程按线程指针做代际校验后丢弃，不会清掉新扫描的状态。
#pragma once

#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QThread>

#include "search/SearchModel.h"

#include <atomic>

namespace svedit {

/// 在工作线程里执行纯逻辑扫描；结果通过队列信号回到主线程。
/// 取消标志是线程自己的成员：即使 SearchRunner 先于线程析构，
/// 线程读到的也永远是有效存储，不会悬空。
class ScanThread : public QThread {
	Q_OBJECT

public:
	ScanThread(QString root, QStringList files, bool fileListMode, SearchOptions options,
		QHash<QString, QString> documents);

	void requestCancel() { m_cancel.store(true); }

	void run() override;

signals:
	void reportReady(const svedit::ScanReport &report);

private:
	QString m_root;
	QStringList m_files;
	bool m_fileListMode = false;
	SearchOptions m_options;
	QHash<QString, QString> m_documents;
	std::atomic_bool m_cancel { false };
};

class SearchRunner : public QObject {
	Q_OBJECT

public:
	explicit SearchRunner(QObject *parent = nullptr);
	~SearchRunner() override;

	bool isRunning() const { return m_running; }

	/// 发起一次工作目录扫描；若已有任务在跑，先请求取消并等待其结束。
	void start(const QString &root, const SearchOptions &options,
		const QHash<QString, QString> &openDocuments);
	/// 发起一次显式文件列表扫描（“整个项目”范围）。
	void startFiles(const QStringList &files, const SearchOptions &options,
		const QHash<QString, QString> &openDocuments);
	void cancel();

signals:
	void reportReady(const svedit::ScanReport &report);
	void started();

private:
	void startInternal(QString root, QStringList files, bool fileListMode,
		const SearchOptions &options, const QHash<QString, QString> &openDocuments);

	/// 被新的 start() 取代的旧线程回执在主线程按指针代际校验后丢弃，
	/// 不会清掉新扫描的状态；线程结束后经 deleteLater 自毁。
	QPointer<ScanThread> m_thread;
	bool m_running = false;
};

} // namespace svedit

Q_DECLARE_METATYPE(svedit::ScanReport)
