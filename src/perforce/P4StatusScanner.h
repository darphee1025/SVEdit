// Perforce 文件状态扫描：按 client 批量执行 p4 fstat，异步返回文件树角标所需状态。
#pragma once

#include "perforce/Perforce.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>

class QProcess;

namespace svedit::p4 {

class StatusScanner : public QObject {
	Q_OBJECT

public:
	explicit StatusScanner(QObject *parent = nullptr);

	void setClients(const QVector<P4Client> &clients);
	/// 扫描 root 下的文件；多次调用会取消上一轮。
	void scan(const QString &rootDirectory);
	void cancel();
	bool isRunning() const { return m_running; }
	QHash<QString, FileStatus> statuses() const { return m_statuses; }

signals:
	void statusesReady(const QHash<QString, p4::FileStatus> &statuses);
	void scanFailed(const QString &message);

private:
	struct Job {
		P4Client client;
		QString queryPath;
	};

	void startNext();
	void finishJob(const QString &stdoutText, const QString &stderrText, bool started, bool finished);
	void parseRecord(const QHash<QString, QString> &fields);
	void finishScan();

	QVector<P4Client> m_clients;
	QVector<Job> m_jobs;
	int m_jobIndex = 0;
	QProcess *m_process = nullptr;
	QHash<QString, FileStatus> m_statuses;
	QString m_root;
	QString m_lastError;
	bool m_running = false;
	int m_generation = 0;
};

} // namespace svedit::p4
