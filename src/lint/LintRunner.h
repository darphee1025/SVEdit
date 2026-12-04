#pragma once

#include "issues/Issues.h"
#include "lint/LintTool.h"

#include <QObject>
#include <QStringList>

class QProcess;
class QTemporaryDir;

namespace svedit::lint {

/// 异步运行外部 Lint 工具。每次运行只允许一个进程；取消时直接终止。
class LintRunner : public QObject {
	Q_OBJECT

public:
	struct Context {
		QString projectDir;
		QStringList files;
		QStringList includeDirs;
		QStringList defines;
		QString top;
		QString currentFile;
	};

	explicit LintRunner(QObject *parent = nullptr);
	~LintRunner() override;

	bool running() const;
	void run(const ToolConfig &tool, const Context &context);
	void cancel();

signals:
	void started(const QString &toolId, const QString &toolName);
	void finished(const QString &toolId, const QString &toolName,
		const QVector<svedit::issues::Issue> &issues, const QString &summary,
		bool canceled, bool failed);

private:
	void startProcess(const QString &program, const QStringList &arguments,
		const QString &workDir);
	void startShell(const QString &command, const QString &workDir);
	void prepareProcessEnvironment(const ToolConfig &tool);
	QStringList targetFiles(const Context &context) const;
	void writeFileList(const Context &context);
	void parseAndFinish(const QString &output, int exitCode, bool crashed);
	void appendLogChunk(const QByteArray &chunk);
	void flushLog();
	void beginProcessLog(const QString &source, const QString &command,
		const QString &workDir);

	QProcess *m_process = nullptr;
	QTemporaryDir *m_tempDir = nullptr;
	ToolConfig m_tool;
	Context m_context;
	QByteArray m_output;
	bool m_canceled = false;
	bool m_emitted = false;
	bool m_parseSlangJson = false;
	int m_generation = 0;
	QString m_slangJsonPath;
	QString m_logSource;
	QString m_issueBaseDir;
	QByteArray m_logBuffer;
};

} // namespace svedit::lint
