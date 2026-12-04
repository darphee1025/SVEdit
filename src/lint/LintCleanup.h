// 依次执行所有自定义外部工具的清理指令。不复用 LintRunner：清理输出不进问题面板，
// 单个失败不阻断后续工具，最后按成功/失败/跳过汇总。
#pragma once

#include "lint/LintTool.h"

#include <QObject>
#include <QStringList>

class QProcess;
class QTemporaryDir;

namespace svedit::lint {

class LintCleanup : public QObject {
	Q_OBJECT

public:
	explicit LintCleanup(QObject *parent = nullptr);
	~LintCleanup() override;

	bool running() const;
	/// 过滤出 cleanupCommand 非空的工具，按列表顺序执行。
	void run(const QVector<ToolConfig> &tools, const CommandContext &context);
	void cancel();

signals:
	void started(int total);
	/// details 只包含失败工具的输出（截断后），成功时为空。
	void finished(int succeeded, int failed, int skipped, const QString &summary,
		const QString &details, bool canceled);

private:
	void startNext();
	void finishRun(bool canceled);
	void recordFailure(const QString &toolName, const QString &detail);
	void clearProcess();
	void beginToolLog(const QString &source, const QString &command,
		const QString &workDir);
	void appendLogChunk(const QByteArray &chunk);
	void flushLog();

	QVector<ToolConfig> m_tools;
	CommandContext m_context;
	QProcess *m_process = nullptr;
	QTemporaryDir *m_tempDir = nullptr;
	int m_index = 0;
	int m_succeeded = 0;
	int m_failed = 0;
	int m_skipped = 0;
	QStringList m_failedNames;
	QStringList m_details;
	QByteArray m_output;
	bool m_canceled = false;
	bool m_running = false;
	bool m_currentHandled = false;
	int m_generation = 0;
	QString m_logSource;
	QByteArray m_logBuffer;
};

} // namespace svedit::lint
