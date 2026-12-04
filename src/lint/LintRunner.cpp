#include "lint/LintRunner.h"

#include "lint/LintParsers.h"
#include "log/RunLog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>

namespace svedit::lint {

namespace {

QString toolRoot(const ToolConfig &tool)
{
	const QFileInfo info(tool.path);
	return info.isFile() ? info.absolutePath() : info.absoluteFilePath();
}

/// 预设的额外参数按 POSIX shell 的引号规则拆分，但不交给 shell：
/// 分号、管道、重定向只会成为普通参数，避免设置页输入被当成命令执行。
QStringList presetArguments(const ToolConfig &tool)
{
	const QString text = tool.arguments.trimmed();
	return text.isEmpty() ? QStringList() : QProcess::splitCommand(text);
}

QString commandDisplay(const QString &program, const QStringList &arguments)
{
	QStringList parts;
	parts << shellQuote(program);
	for (const QString &argument : arguments) {
		parts << (argument.contains(QLatin1Char(' '))
			|| argument.contains(QLatin1Char('\''))
			? shellQuote(argument) : argument);
	}
	return parts.join(QLatin1Char(' '));
}

} // namespace

LintRunner::LintRunner(QObject *parent)
	: QObject(parent)
{
}

LintRunner::~LintRunner()
{
	if (m_process) {
		if (m_process->state() != QProcess::NotRunning)
			m_process->kill();
		m_process->deleteLater();
	}
	delete m_tempDir;
}

bool LintRunner::running() const
{
	return m_process && m_process->state() != QProcess::NotRunning;
}

QStringList LintRunner::targetFiles(const Context &context) const
{
	QStringList files = context.files;
	if (files.isEmpty() && !context.currentFile.isEmpty())
		files << context.currentFile;
	return files;
}

void LintRunner::prepareProcessEnvironment(const ToolConfig &tool)
{
	// 自定义工具的 path/workingDirectory 是工作目录，不是安装根；不要往里塞 lib 搜索路径。
	if (tool.kind == ToolKind::Custom)
		return;
	QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
	const QString root = toolRoot(tool);
	const QDir rootDir(root);
	const QDir libDir(rootDir.absoluteFilePath(QStringLiteral("lib")));
	if (libDir.exists()) {
		QStringList entries = environment.value(QStringLiteral("LD_LIBRARY_PATH"))
			.split(QLatin1Char(':'), Qt::SkipEmptyParts);
		entries.removeAll(libDir.absolutePath());
		entries.prepend(libDir.absolutePath());
		environment.insert(QStringLiteral("LD_LIBRARY_PATH"),
			entries.join(QLatin1Char(':')));
	}
	const QDir verilatorShare(rootDir.absoluteFilePath(QStringLiteral("share/verilator")));
	if (verilatorShare.exists())
		environment.insert(QStringLiteral("VERILATOR_ROOT"), verilatorShare.absolutePath());
	m_process->setProcessEnvironment(environment);
}

void LintRunner::writeFileList(const Context &context)
{
	if (!m_tempDir)
		return;
	const QStringList files = targetFiles(context);
	QFile file(m_tempDir->filePath(QStringLiteral("lint_files.f")));
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		return;
	for (const QString &path : files)
		file.write(path.toUtf8() + '\n');
}

void LintRunner::startProcess(const QString &program, const QStringList &arguments,
	const QString &workDir)
{
	if (m_process) {
		m_process->deleteLater();
		m_process = nullptr;
	}
	m_process = new QProcess(this);
	m_process->setProcessChannelMode(QProcess::MergedChannels);
	m_process->setWorkingDirectory(workDir.isEmpty() ? QDir::currentPath() : workDir);
	prepareProcessEnvironment(m_tool);
	m_process->setProgram(program);
	m_process->setArguments(arguments);
	connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
		if (!m_process)
			return;
		const QByteArray chunk = m_process->readAllStandardOutput();
		m_output += chunk;
		appendLogChunk(chunk);
	});
	connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
		this, [this](int exitCode, QProcess::ExitStatus status) {
			if (m_process)
				m_output += m_process->readAllStandardOutput();
			parseAndFinish(QString::fromLocal8Bit(m_output), exitCode,
				status == QProcess::CrashExit);
		});
	connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
		if (error != QProcess::FailedToStart || m_emitted)
			return;
		m_emitted = true;
		issues::Issue issue;
		issue.severity = issues::Severity::Error;
		issue.origin = QStringLiteral("lint:") + m_tool.id;
		issue.message = QStringLiteral("无法启动 Lint 工具：%1").arg(
			m_process ? m_process->program() : m_tool.path);
		RunLog::instance().append(m_logSource, QStringLiteral("lint"), issue.message);
		RunLog::instance().endRun(m_logSource, QStringLiteral("lint"),
			QStringLiteral("%1：启动失败").arg(m_tool.name), true);
		emit finished(m_tool.id, m_tool.name, {issue},
			QStringLiteral("%1：启动失败").arg(m_tool.name), false, true);
	});
	m_process->start();
}

void LintRunner::startShell(const QString &command, const QString &workDir)
{
	// 自定义工具允许管道/重定向，因此走 shell -c；shell 默认 /bin/sh，可在设置里
	// 选 csh/tcsh 等（EDA 的 setup 脚本多是 csh 语法）。参数已由 placeholder 统一转义。
	startProcess(shellProgram(m_tool), {QStringLiteral("-c"), command}, workDir);
}

void LintRunner::beginProcessLog(const QString &source, const QString &command,
	const QString &workDir)
{
	if (source.isEmpty())
		return;
	RunLog::instance().beginRun(source, QStringLiteral("lint"), QString(), true, workDir);
	RunLog::instance().appendMeta(source, QStringLiteral("lint"),
		QStringLiteral("目录  %1").arg(workDir));
	RunLog::instance().appendMeta(source, QStringLiteral("lint"),
		QStringLiteral("命令  %1").arg(command));
}

void LintRunner::appendLogChunk(const QByteArray &chunk)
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
		RunLog::instance().append(m_logSource, QStringLiteral("lint"),
			QString::fromLocal8Bit(line));
		start = newline + 1;
	}
	if (start > 0)
		m_logBuffer.remove(0, start);
}

void LintRunner::flushLog()
{
	if (m_logSource.isEmpty() || m_logBuffer.isEmpty())
		return;
	QByteArray line = m_logBuffer;
	line.replace('\r', "");
	RunLog::instance().append(m_logSource, QStringLiteral("lint"),
		QString::fromLocal8Bit(line));
	m_logBuffer.clear();
}

void LintRunner::run(const ToolConfig &tool, const Context &context)
{
	if (running())
		return;
	m_tool = tool;
	m_context = context;
	m_canceled = false;
	m_emitted = false;
	m_parseSlangJson = false;
	m_slangJsonPath.clear();
	m_output.clear();
	m_logSource = QStringLiteral("Lint:") + tool.name;
	m_issueBaseDir = context.projectDir;
	m_logBuffer.clear();
	const int generation = ++m_generation;
	delete m_tempDir;
	m_tempDir = new QTemporaryDir;
	if (!m_tempDir->isValid()) {
		issues::Issue issue;
		issue.severity = issues::Severity::Error;
		issue.origin = QStringLiteral("lint:") + tool.id;
		issue.message = QStringLiteral("无法创建 Lint 临时目录");
		emit finished(tool.id, tool.name, {issue},
			QStringLiteral("%1：运行失败").arg(tool.name), false, true);
		return;
	}

	QString executable;
	if (tool.kind != ToolKind::Custom) {
		executable = toolExecutable(tool);
		if (executable.isEmpty()) {
			issues::Issue issue;
			issue.severity = issues::Severity::Error;
			issue.origin = QStringLiteral("lint:") + tool.id;
			issue.message = QStringLiteral("找不到可执行文件：%1").arg(tool.path);
			emit finished(tool.id, tool.name, {issue},
				QStringLiteral("%1：路径无效").arg(tool.name), false, true);
			return;
		}
	} else if (tool.arguments.trimmed().isEmpty()) {
		issues::Issue issue;
		issue.severity = issues::Severity::Error;
		issue.origin = QStringLiteral("lint:") + tool.id;
		issue.message = QStringLiteral("未填写执行指令；请在设置 → Lint 工具里补充。");
		emit finished(tool.id, tool.name, {issue},
			QStringLiteral("%1：未配置命令").arg(tool.name), false, true);
		return;
	}

	emit started(tool.id, tool.name);
	const QStringList files = targetFiles(context);
	// 自定义工具可能完全依赖自己的工程流程；预设有内置文件列表参数，必须要有输入。
	if (files.isEmpty() && tool.kind != ToolKind::Custom) {
		issues::Issue issue;
		issue.severity = issues::Severity::Warning;
		issue.origin = QStringLiteral("lint:") + tool.id;
		issue.message = QStringLiteral("没有可 Lint 的文件（请先打开工程或文件）");
		emit finished(tool.id, tool.name, {issue},
			QStringLiteral("%1：没有输入文件").arg(tool.name), false, true);
		return;
	}

	CommandContext commandContext;
	commandContext.projectDir = context.projectDir;
	commandContext.files = files;
	commandContext.includeDirs = context.includeDirs;
	commandContext.defines = context.defines;
	commandContext.top = context.top;
	commandContext.tmpDir = m_tempDir->path();

	if (tool.kind == ToolKind::Slang) {
		m_parseSlangJson = true;
		m_slangJsonPath = m_tempDir->filePath(QStringLiteral("slang.json"));
		QStringList arguments;
		arguments << QStringLiteral("--single-unit") << QStringLiteral("--lint-only")
			<< QStringLiteral("--diag-json") << m_slangJsonPath;
		if (!context.top.isEmpty())
			arguments << QStringLiteral("--top") << context.top;
		for (const QString &include : context.includeDirs)
			arguments << QStringLiteral("-I") << include;
		for (const QString &define : context.defines)
			arguments << QStringLiteral("-D") << define;
		// 额外参数放在内置参数之后，让 -W... / -Wno-... 能覆盖前面的默认；
		// 文件列表始终在最后，避免用户参数里的文件名改变输入集合。
		arguments << presetArguments(tool);
		arguments << files;
		beginProcessLog(m_logSource, commandDisplay(executable, arguments),
			context.projectDir);
		startProcess(executable, arguments, context.projectDir);
	} else if (tool.kind == ToolKind::Verilator) {
		QStringList arguments;
		arguments << QStringLiteral("--lint-only") << QStringLiteral("-Wall")
			<< QStringLiteral("-Wno-fatal") << QStringLiteral("-sv")
			<< QStringLiteral("--timing");
		if (!context.top.isEmpty())
			arguments << QStringLiteral("--top-module") << context.top;
		for (const QString &include : context.includeDirs)
			arguments << QStringLiteral("-I") + include;
		for (const QString &define : context.defines)
			arguments << QStringLiteral("-D") + define;
		arguments << presetArguments(tool);
		arguments << files;
		beginProcessLog(m_logSource, commandDisplay(executable, arguments),
			context.projectDir);
		startProcess(executable, arguments, context.projectDir);
	} else {
		writeFileList(context);
		QString pathError;
		const QString workDir = resolveWorkingDirectory(tool, commandContext, &pathError);
		if (workDir.isEmpty()) {
			issues::Issue issue;
			issue.severity = issues::Severity::Error;
			issue.origin = QStringLiteral("lint:") + tool.id;
			issue.message = pathError;
			emit finished(tool.id, tool.name, {issue},
				QStringLiteral("%1：执行目录无效").arg(tool.name), false, true);
			return;
		}
		QString commandError;
		const QString command = expandCommandPlaceholders(tool.arguments,
			tool, commandContext, &commandError);
		if (!commandError.isEmpty() || command.trimmed().isEmpty()) {
			issues::Issue issue;
			issue.severity = issues::Severity::Error;
			issue.origin = QStringLiteral("lint:") + tool.id;
			issue.message = commandError.isEmpty()
				? QStringLiteral("执行指令为空；请在设置 → Lint 工具里补充。")
				: commandError;
			emit finished(tool.id, tool.name, {issue},
				QStringLiteral("%1：命令无效").arg(tool.name), false, true);
			return;
		}
		m_issueBaseDir = workDir;
		beginProcessLog(m_logSource, command, workDir);
		if (!m_tool.shell.trimmed().isEmpty())
			RunLog::instance().append(m_logSource, QStringLiteral("lint"),
				QStringLiteral("shell  %1 -c").arg(shellProgram(m_tool)));
		startShell(command, workDir);
	}

	QTimer::singleShot(10 * 60 * 1000, this, [this, generation] {
		if (generation != m_generation || !running() || m_emitted)
			return;
		m_canceled = true;
		if (m_process)
			m_process->kill();
	});
}

void LintRunner::cancel()
{
	if (!running() || m_emitted)
		return;
	m_canceled = true;
	if (m_process)
		m_process->kill();
}

void LintRunner::parseAndFinish(const QString &output, int exitCode, bool crashed)
{
	if (m_emitted)
		return;
	m_emitted = true;
	const QString origin = QStringLiteral("lint:") + m_tool.id;
	QVector<issues::Issue> issues;
	bool failed = crashed;
	QString detail;

	if (m_tool.kind == ToolKind::Slang) {
		QString error;
		issues = parseSlangJsonFile(m_slangJsonPath, origin, m_issueBaseDir, &error);
		if (!error.isEmpty()) {
			failed = true;
			issues += parseCompilerOutput(output, origin, m_issueBaseDir);
			if (issues.isEmpty()) {
				issues::Issue issue;
				issue.severity = issues::Severity::Error;
				issue.origin = origin;
				issue.message = error;
				issues.append(issue);
			}
			if (detail.isEmpty())
				detail = error;
		}
	} else if (m_tool.kind == ToolKind::Verilator) {
		issues = parseVerilatorOutput(output, origin, m_issueBaseDir);
	} else {
		if (!m_tool.keywords.isEmpty())
			issues = parseKeywordOutput(output, m_tool.keywords, origin,
				m_issueBaseDir);
		else
			issues = parseCompilerOutput(output, origin, m_issueBaseDir);
		if (issues.isEmpty() && (crashed || exitCode != 0)) {
			QString text = output.trimmed();
			if (text.size() > 1200)
				text = text.left(1200) + QStringLiteral("…");
			issues::Issue issue;
			issue.severity = issues::Severity::Error;
			issue.origin = origin;
			issue.message = text.isEmpty()
				? QStringLiteral("工具退出码 %1，且没有可解析的输出").arg(exitCode)
				: text;
			issues.append(issue);
		}
	}
	if (crashed && issues.isEmpty()) {
		issues::Issue issue;
		issue.severity = issues::Severity::Error;
		issue.origin = origin;
		issue.message = QStringLiteral("Lint 工具异常退出（退出码 %1）").arg(exitCode);
		issues.append(issue);
		failed = true;
	}

	int errors = 0;
	int warnings = 0;
	for (const issues::Issue &issue : issues) {
		if (issue.severity == issues::Severity::Error)
			++errors;
		else if (issue.severity == issues::Severity::Warning)
			++warnings;
	}
	QString summary;
	if (m_canceled)
		summary = QStringLiteral("%1：已取消（已解析 %2 条）").arg(m_tool.name)
			.arg(issues.size());
	else if (failed)
		summary = QStringLiteral("%1：运行失败").arg(m_tool.name);
	else
		summary = QStringLiteral("%1：%2 个错误，%3 个警告").arg(m_tool.name)
			.arg(errors).arg(warnings);
	if (!detail.isEmpty() && !m_canceled)
		summary += QStringLiteral("（%1）").arg(detail);
	flushLog();
	if (!m_canceled)
		RunLog::instance().append(m_logSource, QStringLiteral("lint"),
			QStringLiteral("退出码 %1").arg(exitCode));
	RunLog::instance().endRun(m_logSource, QStringLiteral("lint"), summary,
		failed && !m_canceled);
	emit finished(m_tool.id, m_tool.name, issues, summary, m_canceled, failed);
}

} // namespace svedit::lint
