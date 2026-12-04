#include "lint/LintCleanup.h"

#include "log/RunLog.h"

#include <QDir>
#include <QFile>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>

namespace svedit::lint {

namespace {

QString truncated(const QByteArray &output)
{
	QString text = QString::fromLocal8Bit(output).trimmed();
	if (text.size() > 1200)
		text = text.left(1200) + QStringLiteral("…");
	return text;
}

} // namespace

LintCleanup::LintCleanup(QObject *parent)
	: QObject(parent)
{
}

LintCleanup::~LintCleanup()
{
	if (m_process) {
		if (m_process->state() != QProcess::NotRunning)
			m_process->kill();
		m_process->deleteLater();
	}
	delete m_tempDir;
}

bool LintCleanup::running() const
{
	return m_running;
}

void LintCleanup::run(const QVector<ToolConfig> &tools, const CommandContext &context)
{
	if (m_running)
		return;
	m_tools.clear();
	m_context = context;
	m_index = 0;
	m_succeeded = 0;
	m_failed = 0;
	m_skipped = 0;
	m_failedNames.clear();
	m_details.clear();
	m_output.clear();
	m_canceled = false;
	m_currentHandled = false;
	++m_generation;

	delete m_tempDir;
	m_tempDir = new QTemporaryDir;
	if (!m_tempDir->isValid()) {
		emit finished(0, 0, 0, QStringLiteral("清理失败：无法创建临时目录"),
			QString(), false);
		return;
	}
	m_context.tmpDir = m_tempDir->path();
	QFile fileList(m_tempDir->filePath(QStringLiteral("lint_files.f")));
	if (fileList.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		for (const QString &path : m_context.files)
			fileList.write(path.toUtf8() + '\n');
	}
	for (const ToolConfig &tool : tools) {
		if (!tool.cleanupCommand.trimmed().isEmpty())
			m_tools.append(tool);
		else
			++m_skipped;
	}
	if (m_tools.isEmpty()) {
		emit finished(0, 0, m_skipped, QStringLiteral("没有配置清理指令"),
			QString(), false);
		return;
	}
	m_running = true;
	emit started(m_tools.size());
	startNext();
}

void LintCleanup::cancel()
{
	if (!m_running || m_canceled)
		return;
	m_canceled = true;
	++m_generation;
	if (m_process && m_process->state() != QProcess::NotRunning) {
		m_process->kill();
		return;
	}
	finishRun(true);
}

void LintCleanup::recordFailure(const QString &toolName, const QString &detail)
{
	++m_failed;
	m_failedNames << toolName;
	const QString suffix = detail.trimmed().isEmpty()
		? QStringLiteral("退出码非 0") : detail.trimmed();
	m_details << toolName + QLatin1Char('\n') + suffix;
}

void LintCleanup::clearProcess()
{
	if (m_process) {
		m_process->deleteLater();
		m_process = nullptr;
	}
	m_currentHandled = false;
}

void LintCleanup::beginToolLog(const QString &source, const QString &command,
	const QString &workDir)
{
	m_logSource = source;
	m_logBuffer.clear();
	RunLog::instance().beginRun(source, QStringLiteral("cleanup"), QString(), true, workDir);
	RunLog::instance().appendMeta(source, QStringLiteral("cleanup"),
		QStringLiteral("目录  %1").arg(workDir));
	RunLog::instance().appendMeta(source, QStringLiteral("cleanup"),
		QStringLiteral("命令  %1").arg(command));
}

void LintCleanup::appendLogChunk(const QByteArray &chunk)
{
	if (m_logSource.isEmpty() || chunk.isEmpty())
		return;
	m_logBuffer += chunk;
	int start = 0;
	while (true) {
		const int newline = m_logBuffer.indexOf('\n', start);
		if (newline < 0)
			break;
		QByteArray line = m_logBuffer.mid(start, newline - start);
		line.replace('\r', "");
		RunLog::instance().append(m_logSource, QStringLiteral("cleanup"),
			QString::fromLocal8Bit(line));
		start = newline + 1;
	}
	if (start > 0)
		m_logBuffer.remove(0, start);
}

void LintCleanup::flushLog()
{
	if (m_logSource.isEmpty() || m_logBuffer.isEmpty())
		return;
	QByteArray line = m_logBuffer;
	line.replace('\r', "");
	RunLog::instance().append(m_logSource, QStringLiteral("cleanup"),
		QString::fromLocal8Bit(line));
	m_logBuffer.clear();
}

void LintCleanup::startNext()
{
	if (m_canceled) {
		finishRun(true);
		return;
	}
	if (m_index >= m_tools.size()) {
		finishRun(false);
		return;
	}
	const ToolConfig tool = m_tools.at(m_index);
	QString workError;
	const QString workDir = resolveWorkingDirectory(tool, m_context, &workError);
	if (workDir.isEmpty()) {
		recordFailure(tool.name, workError);
		++m_index;
		startNext();
		return;
	}
	QString commandError;
	const QString command = expandCommandPlaceholders(tool.cleanupCommand,
		tool, m_context, &commandError);
	if (!commandError.isEmpty() || command.trimmed().isEmpty()) {
		recordFailure(tool.name, commandError.isEmpty()
			? QStringLiteral("清理指令为空") : commandError);
		++m_index;
		startNext();
		return;
	}

	beginToolLog(QStringLiteral("Cleanup:") + tool.name, command, workDir);
	if (!tool.shell.trimmed().isEmpty())
		RunLog::instance().append(QStringLiteral("Cleanup:") + tool.name,
			QStringLiteral("cleanup"),
			QStringLiteral("shell  %1 -c").arg(shellProgram(tool)));

	clearProcess();
	m_process = new QProcess(this);
	QProcess *process = m_process;
	process->setProcessChannelMode(QProcess::MergedChannels);
	process->setWorkingDirectory(workDir);
	m_output.clear();
	connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
		if (m_process != process)
			return;
		const QByteArray chunk = process->readAllStandardOutput();
		m_output += chunk;
		appendLogChunk(chunk);
	});
	connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
		this, [this, process, tool](int exitCode, QProcess::ExitStatus status) {
			if (m_currentHandled)
				return;
			m_currentHandled = true;
			if (m_process != process)
				return;
			const QByteArray rest = process->readAllStandardOutput();
			m_output += rest;
			appendLogChunk(rest);
			flushLog();
			if (m_canceled) {
				RunLog::instance().endRun(m_logSource, QStringLiteral("cleanup"),
					QStringLiteral("%1：已取消").arg(tool.name), false);
				clearProcess();
				finishRun(true);
				return;
			}
			if (exitCode == 0 && status == QProcess::NormalExit) {
				++m_succeeded;
				RunLog::instance().endRun(m_logSource, QStringLiteral("cleanup"),
					QStringLiteral("%1：exit 0").arg(tool.name), false);
			} else {
				recordFailure(tool.name, truncated(m_output));
				RunLog::instance().endRun(m_logSource, QStringLiteral("cleanup"),
					QStringLiteral("%1：exit %2").arg(tool.name).arg(exitCode), true);
			}
			clearProcess();
			++m_index;
			startNext();
		});
	connect(process, &QProcess::errorOccurred, this,
		[this, process, tool](QProcess::ProcessError error) {
			if (error != QProcess::FailedToStart || m_currentHandled)
				return;
			m_currentHandled = true;
			if (m_process != process)
				return;
			if (m_canceled) {
				RunLog::instance().endRun(m_logSource, QStringLiteral("cleanup"),
					QStringLiteral("%1：已取消").arg(tool.name), false);
				clearProcess();
				finishRun(true);
				return;
			}
			recordFailure(tool.name, QStringLiteral("无法启动 %1").arg(shellProgram(tool)));
			RunLog::instance().append(m_logSource, QStringLiteral("cleanup"),
				QStringLiteral("无法启动 %1").arg(shellProgram(tool)));
			RunLog::instance().endRun(m_logSource, QStringLiteral("cleanup"),
				QStringLiteral("%1：启动失败").arg(tool.name), true);
			clearProcess();
			++m_index;
			startNext();
		});
	const int generation = ++m_generation;
	QTimer::singleShot(10 * 60 * 1000, this, [this, generation, process] {
		if (generation != m_generation || !m_running || m_process != process)
			return;
		m_canceled = true;
		process->kill();
	});
	process->start(shellProgram(tool), {QStringLiteral("-c"), command});
}

void LintCleanup::finishRun(bool canceled)
{
	if (!m_running)
		return;
	m_running = false;
	++m_generation;
	clearProcess();
	delete m_tempDir;
	m_tempDir = nullptr;
	QString summary;
	if (canceled) {
		summary = QStringLiteral("清理已取消（完成 %1 个）").arg(m_succeeded);
	} else if (m_failed > 0) {
		summary = QStringLiteral("清理完成：%1 个成功，%2 个失败，%3 个跳过（%4）")
			.arg(m_succeeded).arg(m_failed).arg(m_skipped)
			.arg(m_failedNames.join(QStringLiteral("、")));
	} else {
		summary = QStringLiteral("清理完成：%1 个成功，%2 个跳过")
			.arg(m_succeeded).arg(m_skipped);
	}
	emit finished(m_succeeded, m_failed, m_skipped, summary,
		m_details.join(QStringLiteral("\n\n")), canceled);
	m_tools.clear();
}

} // namespace svedit::lint
