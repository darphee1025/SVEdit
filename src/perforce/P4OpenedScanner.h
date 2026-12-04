// Perforce 未提交文件扫描：p4 opened + pending changes + where，按 changelist 展示。
// 只调用本机 p4 命令行；P4PASSWD 仍只从进程环境继承，不读取/保存。
#pragma once

#include "perforce/Perforce.h"

#include <QHash>
#include <QObject>
#include <QString>
#include <QVector>

class QProcess;

namespace svedit::p4 {

struct PendingChange {
	QString change; ///< 数字字符串；default 不在此列表
	QString user;
	QString client;
	QString description;
};

/// p4 opened 快照：文件、depot→本地路径映射、pending changelist 描述。
struct OpenedSnapshot {
	bool ok = false;
	QVector<OpenedFile> files;
	QHash<QString, QString> localByDepot;
	QVector<PendingChange> changes;
	QString error;
};

/// 解析 `p4 changes -s pending -l`；多行描述合并到首行之后。
QVector<PendingChange> parsePendingChanges(const QString &output);

/// 解析 `p4 fstat` 输出，返回 depotPath → clientFile 本地路径。
QHash<QString, QString> parseFstatMap(const QString &output);

/// 异步执行 opened → changes → where 的扫描器；同一时刻只保留一轮。
class OpenedScanner : public QObject {
	Q_OBJECT

public:
	explicit OpenedScanner(QObject *parent = nullptr);

	void scan(const P4Client &client, const QString &rootDirectory);
	void cancel();
	bool isRunning() const { return m_running; }

signals:
	void snapshotReady(const svedit::p4::OpenedSnapshot &snapshot);
	void scanFailed(const QString &message);

private:
	enum class Stage {
		Opened,
		Changes,
		Fstat
	};

	void startProcess(const QStringList &args, Stage stage);
	void handleFinished(Stage stage, const QString &stdoutText, const QString &stderrText,
		bool started, bool finished, bool commandOk);
	void finishSnapshot();
	void fail(const QString &message);

	P4Client m_client;
	QString m_root;
	OpenedSnapshot m_snapshot;
	QVector<QStringList> m_fstatBatches;
	int m_fstatBatchIndex = 0;
	QProcess *m_process = nullptr;
	int m_generation = 0;
	bool m_running = false;
	QString m_lastError;
};

} // namespace svedit::p4
