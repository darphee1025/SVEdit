#include "perforce/Perforce.h"

#include "log/RunLog.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

#include <algorithm>

namespace svedit::p4 {
namespace {

QString normalizedPath(const QString &path) {
	QString expanded = path.trimmed();
	if (expanded.startsWith(QLatin1String("~/")))
		expanded = QDir::homePath() + expanded.mid(1);
	return QDir::cleanPath(QFileInfo(expanded).absoluteFilePath());
}

QString normalizedPrefix(const QString &prefix) {
	if (prefix.trimmed().isEmpty())
		return QString();
	return normalizedPath(prefix);
}

bool isInside(const QString &prefix, const QString &path) {
	if (prefix.isEmpty())
		return true;
	if (path == prefix)
		return true;
	return path.startsWith(prefix + QLatin1Char('/'));
}

} // namespace

QString fileStatusTitle(FileStatus status) {
	switch (status) {
	case FileStatus::NotManaged:
		return QStringLiteral("未纳管（未 add 或不在 P4 映射内）");
	case FileStatus::Added:
		return QStringLiteral("已 add，尚未提交");
	case FileStatus::Edited:
		return QStringLiteral("已签出编辑，尚未提交（与最新版无冲突）");
	case FileStatus::Clean:
		return QStringLiteral("已提交，工作区与服务器最新版一致");
	case FileStatus::Differs:
		return QStringLiteral("工作区内容与服务器最新版不同（未签出）");
	case FileStatus::Conflict:
		return QStringLiteral("待提交，且服务器已有更新，需要 resolve");
	}
	return QString();
}

const P4Client *matchClient(const QVector<P4Client> &clients, const QString &path) {
	const QString normalized = normalizedPath(path);
	const P4Client *best = nullptr;
	int bestLength = -1;
	for (const P4Client &client : clients) {
		if (client.client.trimmed().isEmpty())
			continue;
		const QString prefix = normalizedPrefix(client.pathPrefix);
		if (!isInside(prefix, normalized))
			continue;
		const int length = prefix.size();
		if (length > bestLength) {
			best = &client;
			bestLength = length;
		}
	}
	return best;
}

P4Client clientFromEnvironment(const QString &fallbackPathPrefix) {
	P4Client client;
	client.pathPrefix = fallbackPathPrefix;
	client.client = qEnvironmentVariable("P4CLIENT").trimmed();
	client.port = qEnvironmentVariable("P4PORT").trimmed();
	client.user = qEnvironmentVariable("P4USER").trimmed();
	if (client.user.isEmpty())
		client.user = qEnvironmentVariable("USER").trimmed();
	if (client.user.isEmpty())
		client.user = qEnvironmentVariable("USERNAME").trimmed();
	return client;
}

QString parseClientRoot(const QString &output) {
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (const QString &line : lines) {
		const QString trimmed = line.trimmed();
		if (!trimmed.startsWith(QLatin1String("Client root:"), Qt::CaseInsensitive))
			continue;
		const QString root = trimmed.mid(int(QStringLiteral("Client root:").size())).trimmed();
		if (!root.isEmpty())
			return QDir::cleanPath(root);
	}
	return QString();
}

bool isReadOnly(const QString &path) {
	const QFileInfo info(path);
	return info.exists() && info.isFile() && !info.isWritable();
}

bool makeWritable(const QString &path, QString *error) {
	if (error)
		error->clear();
	const QFileInfo info(path);
	if (!info.exists()) {
		if (error)
			*error = QStringLiteral("文件不存在：%1").arg(path);
		return false;
	}
	QFile::Permissions permissions = info.permissions();
	permissions |= QFileDevice::ReadOwner | QFileDevice::WriteOwner;
	if (!QFile::setPermissions(path, permissions)) {
		if (error)
			*error = QStringLiteral("无法修改文件权限：%1").arg(path);
		return false;
	}
	if (!QFileInfo(path).isWritable()) {
		if (error)
			*error = QStringLiteral("权限已修改，但当前用户仍不可写（可能受 ACL 或只读挂载限制）");
		return false;
	}
	return true;
}

namespace {
QString g_configuredProgram;
}

void setConfiguredProgram(const QString &path) {
	g_configuredProgram = path.trimmed();
}

QString programPath() {
	const QString override = qEnvironmentVariable("SVEDIT_P4").trimmed();
	if (!override.isEmpty())
		return override;
	if (!g_configuredProgram.isEmpty())
		return g_configuredProgram;
	return QStringLiteral("p4");
}

QString syncFilespec(const QString &localPath, bool directory) {
	QString path = QDir::cleanPath(QFileInfo(localPath).absoluteFilePath());
	if (!directory)
		return path;
	if (!path.endsWith(QLatin1Char('/')))
		path += QLatin1Char('/');
	return path + QStringLiteral("...");
}

SyncSpec syncRevisionSpec(const QString &localPath, bool directory, bool useRevision, int value) {
	SyncSpec spec;
	if (value <= 0) {
		spec.error = QStringLiteral("版本号/Changelist 必须大于 0");
		return spec;
	}
	if (directory && useRevision) {
		spec.error = QStringLiteral("目录同步只能按 Changelist（@N）");
		return spec;
	}
	spec.filespec = syncFilespec(localPath, directory)
		+ (useRevision ? QStringLiteral("#%1") : QStringLiteral("@%1")).arg(value);
	spec.ok = true;
	return spec;
}

QStringList syncArguments(const QString &filespec, bool force) {
	QStringList args{QStringLiteral("sync")};
	if (force)
		args << QStringLiteral("-f");
	args << filespec;
	return args;
}

SyncSummary parseSyncOutput(const QString &output) {
	SyncSummary summary;
	for (const QString &rawLine : output.split(QLatin1Char('\n'))) {
		const QString line = rawLine.trimmed();
		if (line.isEmpty())
			continue;
		if (line.contains(QLatin1String(" - updating "))
			|| line.contains(QLatin1String(" - refreshing ")))
			++summary.updated;
		if (line.contains(QLatin1String("up-to-date")))
			summary.upToDate = true;
		if (line.contains(QLatin1String("no such file")))
			summary.noSuchFile = true;
		if (line.contains(QLatin1String("not in client view")))
			summary.notInClientView = true;
	}
	return summary;
}

QStringList commandArguments(const P4Client &client, const QStringList &args) {
	QStringList arguments;
	if (!client.client.trimmed().isEmpty())
		arguments << QStringLiteral("-c") << client.client.trimmed();
	if (!client.port.trimmed().isEmpty())
		arguments << QStringLiteral("-p") << client.port.trimmed();
	if (!client.user.trimmed().isEmpty())
		arguments << QStringLiteral("-u") << client.user.trimmed();
	arguments += args;
	return arguments;
}

namespace {

QString p4LogSource(const QStringList &args)
{
	return QStringLiteral("P4:") + (args.isEmpty() ? QStringLiteral("p4") : args.first());
}

void beginP4Log(const QString &source, const P4Client &client, const QStringList &args,
	const QString &workingDirectory, bool autoShow)
{
	RunLog::instance().beginRun(source, QStringLiteral("p4"),
		args.join(QLatin1Char(' ')), autoShow, workingDirectory);
	RunLog::instance().appendMeta(source, QStringLiteral("p4"),
		QStringLiteral("目录  %1").arg(workingDirectory));
	RunLog::instance().appendMeta(source, QStringLiteral("p4"),
		QStringLiteral("命令  %1 %2").arg(programPath(),
			commandArguments(client, args).join(QLatin1Char(' '))));
}

} // namespace

CommandResult runCommand(const P4Client &client, const QStringList &args,
	const QString &workingDirectory, int timeoutMs) {
	CommandResult result;
	const QString source = p4LogSource(args);
	const QString subcommand = args.value(0);
	const bool autoShow = subcommand == QLatin1String("edit")
		|| subcommand == QLatin1String("submit")
		|| subcommand == QLatin1String("change");
	beginP4Log(source, client, args, workingDirectory, autoShow);
	QProcess process;
	if (!workingDirectory.isEmpty())
		process.setWorkingDirectory(workingDirectory);
	process.start(programPath(), commandArguments(client, args));
	if (!process.waitForStarted(3000)) {
		result.output = QStringLiteral("无法启动 p4 命令。请确认已安装 Perforce 并可从终端运行 p4；"
			"也可检查设置中的 client/port 是否正确。");
		RunLog::instance().append(source, QStringLiteral("p4"), result.output);
		RunLog::instance().endRun(source, QStringLiteral("p4"),
			QStringLiteral("p4 %1：启动失败").arg(args.value(0)), true);
		return result;
	}
	if (timeoutMs > 0 && !process.waitForFinished(timeoutMs)) {
		process.kill();
		process.waitForFinished(1000);
		result.output = QStringLiteral("p4 命令超时（%1 ms）。若需要登录，请先在终端执行 p4 login。")
			.arg(timeoutMs);
		RunLog::instance().append(source, QStringLiteral("p4"), result.output);
		RunLog::instance().endRun(source, QStringLiteral("p4"),
			QStringLiteral("p4 %1：超时").arg(args.value(0)), true);
		return result;
	}
	if (timeoutMs <= 0)
		process.waitForFinished(-1);

	const QString stdoutText = QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
	const QString stderrText = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
	result.output = QStringList{stdoutText, stderrText}.filter(QString()).join(QLatin1Char('\n'));
	if (result.output.isEmpty())
		result.output = QStringLiteral("p4 未返回输出。");
	result.ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
	RunLog::instance().append(source, QStringLiteral("p4"), result.output);
	RunLog::instance().endRun(source, QStringLiteral("p4"),
		QStringLiteral("p4 %1：exit %2").arg(args.value(0)).arg(process.exitCode()),
		!result.ok);
	return result;
}

ClientRootResult clientRoot(const P4Client &client, int timeoutMs) {
	ClientRootResult result;
	if (QStandardPaths::findExecutable(programPath()).isEmpty()) {
		result.output = QStringLiteral("未找到 p4 命令");
		return result;
	}
	const CommandResult command = runCommand(client, {QStringLiteral("info")}, QString(), timeoutMs);
	result.ok = command.ok;
	result.output = command.output;
	if (command.ok)
		result.root = parseClientRoot(command.output);
	return result;
}

EditResult edit(const P4Client &client, const QString &path, int timeoutMs) {
	const QString absolute = QFileInfo(path).absoluteFilePath();
	const CommandResult result = runCommand(client,
		{QStringLiteral("edit"), absolute}, QFileInfo(path).absolutePath(), timeoutMs);
	EditResult editResult;
	editResult.ok = result.ok;
	editResult.output = result.output;
	return editResult;
}

QVector<OpenedFile> parseOpenedFiles(const QString &output) {
	QVector<OpenedFile> files;
	static const QRegularExpression re(QStringLiteral(
		R"(^(//.+?)#(\d+) - (\S+) (default change|change \d+) \((.*)\)\s*$)"));
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (const QString &rawLine : lines) {
		const QString line = rawLine.trimmed();
		if (line.isEmpty() || !line.startsWith(QLatin1String("//")))
			continue;
		const QRegularExpressionMatch match = re.match(line);
		if (!match.hasMatch())
			continue;
		OpenedFile file;
		file.depotPath = match.captured(1);
		file.revision = match.captured(2).toInt();
		file.action = match.captured(3);
		const QString change = match.captured(4);
		file.defaultChange = change.startsWith(QLatin1String("default"));
		file.change = file.defaultChange ? QStringLiteral("default")
			: change.section(QLatin1Char(' '), 1, 1);
		file.type = match.captured(5);
		files.append(file);
	}
	return files;
}

QVector<FileRevision> parseFilelog(const QString &output) {
	QVector<FileRevision> revisions;
	QString depotFile;
	bool inDescription = false;
	// p4 各版本的行式有差异：动作前可能多一个字面 "action"，时间后可能带时区或
	// Unix 时间戳，长格式（-l）的描述在后续缩进行里。因此只锚定 “#N change M”，
	// 其余字段按 token 归类，避免整份历史因为一个格式差异被判定成“没有版本”。
	static const QRegularExpression revisionHead(QStringLiteral("^#(\\d+)\\s+change\\s+(\\d+)\\b(.*)$"));
	static const QRegularExpression datePattern(QStringLiteral("^\\d{4}[-/]\\d{2}[-/]\\d{2}$"));
	static const QRegularExpression timePattern(QStringLiteral("^\\d{2}:\\d{2}:\\d{2}$"));
	static const QRegularExpression whitespace(QStringLiteral("\\s+"));
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (const QString &rawLine : lines) {
		const QString line = rawLine.trimmed();
		if (line.startsWith(QLatin1String("..."))) {
			const QString body = line.mid(3).trimmed();
			if (body.startsWith(QLatin1String("..."))) {
				const QString detail = body.mid(3).trimmed();
				if (!detail.isEmpty() && !revisions.isEmpty()) {
					const int from = detail.indexOf(QLatin1String(" from "));
					if (from > 0) {
						QString source = detail.mid(from + 6);
						const int note = source.indexOf(QLatin1String(" ("));
						if (note > 0)
							source = source.left(note);
						if (!source.isEmpty() && revisions.last().branchFrom.isEmpty())
							revisions.last().branchFrom = source.trimmed();
					}
				}
				continue;
			}
			const QRegularExpressionMatch match = revisionHead.match(body);
			if (!match.hasMatch()) {
				// 长格式（-l）的附属信息：Change 头或 Description: 之后的缩进正文是描述，
				// 其余 Client:/User:/Time: 等键值行跳过。
				static const QRegularExpression keyLine(QStringLiteral(
					"^(Client|User|Time|DepotFile|OtherOpenable|TotalRevisions|Filesize|Digest"
					"|FileRev|Change)\\s*:"));
				if (body.startsWith(QLatin1String("Change "))
					|| body.startsWith(QLatin1String("Description:"))) {
					inDescription = true;
					const QString inlineText = body.startsWith(QLatin1String("Description:"))
						? body.mid(12).trimmed() : QString();
					if (!inlineText.isEmpty() && !revisions.isEmpty())
						revisions.last().description = inlineText;
				} else if (!keyLine.match(body).hasMatch() && inDescription && !body.isEmpty()
					&& !revisions.isEmpty()) {
					revisions.last().description = revisions.last().description.isEmpty()
						? body : revisions.last().description + QLatin1Char(' ') + body;
				}
				continue;
			}
			inDescription = false;
			FileRevision revision;
			revision.depotFile = depotFile;
			revision.revision = match.captured(1).toInt();
			revision.change = match.captured(2).toInt();
			QString rest = match.captured(3).trimmed();
			const int quote = rest.indexOf(QLatin1Char('\''));
			const int close = rest.lastIndexOf(QLatin1Char('\''));
			if (quote >= 0 && close > quote) {
				revision.description = rest.mid(quote + 1, close - quote - 1);
				rest = (rest.left(quote) + rest.mid(close + 1)).trimmed();
			}
			const QStringList tokens = rest.split(whitespace, Qt::SkipEmptyParts);
			for (int t = 0; t < tokens.size(); ++t) {
				const QString &token = tokens.at(t);
				if (token.compare(QLatin1String("by"), Qt::CaseInsensitive) == 0
					&& t + 1 < tokens.size()) {
					const QString submitter = tokens.at(++t);
					const int at = submitter.lastIndexOf(QLatin1Char('@'));
					if (at > 0) {
						revision.user = submitter.left(at);
						revision.client = submitter.mid(at + 1);
					} else {
						revision.user = submitter;
					}
					continue;
				}
				if (datePattern.match(token).hasMatch()) {
					revision.date = token;
					continue;
				}
				if (timePattern.match(token).hasMatch()) {
					revision.time = token;
					continue;
				}
				if (token.startsWith(QLatin1Char('(')) && token.endsWith(QLatin1Char(')')))
					continue;	// 文件类型 (text)/(binary+Fl)
				if (token.compare(QLatin1String("action"), Qt::CaseInsensitive) == 0
					|| token.compare(QLatin1String("on"), Qt::CaseInsensitive) == 0)
					continue;
				if (revision.action.isEmpty() && !token.contains(QLatin1Char('/'))
					&& !token.contains(QLatin1Char(':')) && !token.contains(QLatin1Char('#')))
					revision.action = token;
			}
			revisions.append(revision);
			continue;
		}
		if (line.startsWith(QLatin1String("//")))
			depotFile = line;
	}
	return revisions;
}

FilelogResult filelog(const P4Client &client, const QString &file,
	const QString &workingDirectory, int maxRevisions, int timeoutMs) {
	FilelogResult result;
	const CommandResult command = runCommand(client,
		{QStringLiteral("filelog"), QStringLiteral("-l"), QStringLiteral("-m"),
			QString::number(std::max(1, maxRevisions)), QFileInfo(file).absoluteFilePath()},
		workingDirectory, timeoutMs);
	result.ok = command.ok;
	result.output = command.output;
	if (!command.ok)
		return result;
	result.revisions = parseFilelog(command.output);
	for (const FileRevision &revision : result.revisions) {
		if (!revision.depotFile.isEmpty()) {
			result.depotFile = revision.depotFile;
			break;
		}
	}
	if (result.depotFile.isEmpty()) {
		const QStringList lines = command.output.split(QLatin1Char('\n'));
		for (const QString &line : lines) {
			const QString trimmed = line.trimmed();
			if (trimmed.startsWith(QLatin1String("//"))) {
				result.depotFile = trimmed;
				break;
			}
		}
	}
	return result;
}

OpenedResult openedFiles(const P4Client &client, const QString &workingDirectory, int timeoutMs) {
	OpenedResult result;
	const CommandResult command = runCommand(client, { QStringLiteral("opened") },
		workingDirectory, timeoutMs);
	result.output = command.output;
	result.files = parseOpenedFiles(command.output);
	const QString lower = command.output.toLower();
	const bool noFiles = lower.contains(QLatin1String("not opened"))
		|| lower.contains(QLatin1String("no files opened"));
	result.ok = command.ok || noFiles;
	return result;
}

namespace {

CommandResult runCommandWithInput(const P4Client &client, const QStringList &args,
	const QByteArray &input, const QString &workingDirectory, int timeoutMs) {
	CommandResult result;
	const QString source = p4LogSource(args);
	const QString subcommand = args.value(0);
	const bool autoShow = subcommand == QLatin1String("edit")
		|| subcommand == QLatin1String("submit")
		|| subcommand == QLatin1String("change");
	beginP4Log(source, client, args, workingDirectory, autoShow);
	QProcess process;
	if (!workingDirectory.isEmpty())
		process.setWorkingDirectory(workingDirectory);
	process.start(programPath(), commandArguments(client, args));
	if (!process.waitForStarted(3000)) {
		result.output = QStringLiteral("无法启动 p4 命令。请确认已安装 Perforce 并可从终端运行 p4；"
			"也可检查设置中的 client/port 是否正确。");
		RunLog::instance().append(source, QStringLiteral("p4"), result.output);
		RunLog::instance().endRun(source, QStringLiteral("p4"),
			QStringLiteral("p4 %1：启动失败").arg(args.value(0)), true);
		return result;
	}
	process.write(input);
	process.closeWriteChannel();
	if (timeoutMs > 0 && !process.waitForFinished(timeoutMs)) {
		process.kill();
		process.waitForFinished(1000);
		result.output = QStringLiteral("p4 命令超时（%1 ms）。若需要登录，请先在终端执行 p4 login。")
			.arg(timeoutMs);
		RunLog::instance().append(source, QStringLiteral("p4"), result.output);
		RunLog::instance().endRun(source, QStringLiteral("p4"),
			QStringLiteral("p4 %1：超时").arg(args.value(0)), true);
		return result;
	}
	if (timeoutMs <= 0)
		process.waitForFinished(-1);
	const QString stdoutText = QString::fromLocal8Bit(process.readAllStandardOutput()).trimmed();
	const QString stderrText = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
	result.output = QStringList{stdoutText, stderrText}.filter(QString()).join(QLatin1Char('\n'));
	if (result.output.isEmpty())
		result.output = QStringLiteral("p4 未返回输出。");
	result.ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
	RunLog::instance().append(source, QStringLiteral("p4"), result.output);
	RunLog::instance().endRun(source, QStringLiteral("p4"),
		QStringLiteral("p4 %1：exit %2").arg(args.value(0)).arg(process.exitCode()),
		!result.ok);
	return result;
}

/// 旧版 p4 submit 只接受一个 filespec；用编号 changelist 承载多文件，再按 changelist 提交。
SubmitResult submitViaChangelist(const P4Client &client, const QStringList &depotPaths,
	const QString &description, const QString &workingDirectory, int timeoutMs) {
	SubmitResult result;
	QString user = client.user.trimmed();
	if (user.isEmpty())
		user = qEnvironmentVariable("USER").trimmed();
	QStringList form{ QStringLiteral("Change: new") };
	if (!client.client.trimmed().isEmpty())
		form << QStringLiteral("Client: ") + client.client.trimmed();
	if (!user.isEmpty())
		form << QStringLiteral("User: ") + user;
	form << QStringLiteral("Status: new") << QStringLiteral("Description:");
	for (QString line : description.trimmed().split(QLatin1Char('\n'))) {
		if (line.endsWith(QLatin1Char('\r')))
			line.chop(1);
		form << QLatin1Char('\t') + line;
	}
	const CommandResult created = runCommandWithInput(client,
		{ QStringLiteral("change"), QStringLiteral("-i") },
		(form.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8(), workingDirectory, timeoutMs);
	if (!created.ok) {
		result.output = QStringLiteral("p4 不接受多个 filespec，改走 changelist 也失败：%1")
			.arg(created.output);
		return result;
	}
	static const QRegularExpression createdPattern(
		QStringLiteral(R"(Change\s+(\d+)\s+created)"), QRegularExpression::CaseInsensitiveOption);
	const QRegularExpressionMatch match = createdPattern.match(created.output);
	if (!match.hasMatch()) {
		result.output = QStringLiteral("p4 change -i 未返回 changelist 编号：%1").arg(created.output);
		return result;
	}
	const QString change = match.captured(1);
	for (const QString &path : depotPaths) {
		const CommandResult reopened = runCommand(client,
			{ QStringLiteral("reopen"), QStringLiteral("-c"), change, path },
			workingDirectory, timeoutMs);
		if (!reopened.ok) {
			result.output = QStringLiteral("已创建 changelist %1，但 p4 reopen 失败：%2")
				.arg(change, reopened.output);
			return result;
		}
	}
	// 说明已写入 changelist；旧版 p4 的 submit -c 不接受 -d，带上会被判为 Usage 错误。
	const SubmitResult submitted = submitChangelist(client, change, workingDirectory, timeoutMs);
	result.ok = submitted.ok;
	if (submitted.ok) {
		result.output = QStringLiteral("%1\n（经 changelist %2 提交；兼容只接受单个 filespec 的 p4）")
			.arg(submitted.output, change);
	} else {
		result.output = QStringLiteral("已创建 changelist %1 并移入文件，提交失败：%2\n"
			"文件仍保留在该 changelist；可在终端用 `p4 submit -c %1` 重试，"
			"或先 reopen 回 default 后再在编辑器中提交。")
			.arg(change, submitted.output);
	}
	return result;
}

} // namespace

SubmitResult submitChangelist(const P4Client &client, const QString &change,
	const QString &workingDirectory, int timeoutMs) {
	SubmitResult result;
	const QString number = change.trimmed();
	if (number.isEmpty() || number == QLatin1String("default")) {
		result.output = QStringLiteral("不是有效的编号 changelist：%1").arg(change);
		return result;
	}
	const CommandResult submitted = runCommand(client,
		{ QStringLiteral("submit"), QStringLiteral("-c"), number },
		workingDirectory, timeoutMs);
	result.ok = submitted.ok;
	result.output = submitted.output;
	return result;
}

SubmitResult submitFiles(const P4Client &client, const QStringList &depotPaths,
	const QString &description, const QString &workingDirectory, int timeoutMs) {
	SubmitResult result;
	const QString text = description.trimmed();
	if (text.isEmpty()) {
		result.output = QStringLiteral("提交说明不能为空（p4 submit -d）");
		return result;
	}
	if (depotPaths.isEmpty()) {
		result.output = QStringLiteral("没有选择要提交的文件");
		return result;
	}
	QStringList args{ QStringLiteral("submit"), QStringLiteral("-d"), text };
	args += depotPaths;
	const CommandResult command = runCommand(client, args, workingDirectory, timeoutMs);
	result.ok = command.ok;
	result.output = command.output;
	// 旧版 p4（Usage 里写作 [file]）只允许一个 filespec；参数错误时没有提交任何内容，可安全重试。
	if (!command.ok
		&& command.output.contains(QLatin1String("Missing/wrong number of arguments"),
			Qt::CaseInsensitive)
		&& command.output.contains(QLatin1String("submit"), Qt::CaseInsensitive)) {
		const SubmitResult fallback = submitViaChangelist(client, depotPaths, text,
			workingDirectory, timeoutMs);
		if (fallback.ok)
			return fallback;
		result.output = command.output + QLatin1Char('\n') + fallback.output;
	}
	return result;
}

namespace {

PrintResult printFilespec(const P4Client &client, const QString &filespec,
	const QString &workingDirectory, int timeoutMs) {
	PrintResult result;
	const QStringList args{ QStringLiteral("print"), QStringLiteral("-q"), filespec };
	const QString source = p4LogSource(args);
	const QString subcommand = args.value(0);
	const bool autoShow = subcommand == QLatin1String("edit")
		|| subcommand == QLatin1String("submit")
		|| subcommand == QLatin1String("change");
	beginP4Log(source, client, args, workingDirectory, autoShow);
	QProcess process;
	if (!workingDirectory.isEmpty())
		process.setWorkingDirectory(workingDirectory);
	process.start(programPath(), commandArguments(client, args));
	if (!process.waitForStarted(3000)) {
		result.output = QStringLiteral("无法启动 p4 命令。请确认已安装 Perforce 并可从终端运行 p4。");
		RunLog::instance().append(source, QStringLiteral("p4"), result.output);
		RunLog::instance().endRun(source, QStringLiteral("p4"),
			QStringLiteral("p4 print：启动失败"), true);
		return result;
	}
	if (timeoutMs > 0 && !process.waitForFinished(timeoutMs)) {
		process.kill();
		process.waitForFinished(1000);
		result.output = QStringLiteral("p4 print 超时（%1 ms）").arg(timeoutMs);
		RunLog::instance().append(source, QStringLiteral("p4"), result.output);
		RunLog::instance().endRun(source, QStringLiteral("p4"),
			QStringLiteral("p4 print：超时"), true);
		return result;
	}
	if (timeoutMs <= 0)
		process.waitForFinished(-1);
	result.content = process.readAllStandardOutput();
	const QString stderrText = QString::fromLocal8Bit(process.readAllStandardError()).trimmed();
	result.ok = process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
	if (!result.ok) {
		result.output = stderrText;
		if (result.output.isEmpty())
			result.output = QStringLiteral("p4 print 失败（退出码 %1）").arg(process.exitCode());
		RunLog::instance().append(source, QStringLiteral("p4"), result.output);
	}
	RunLog::instance().endRun(source, QStringLiteral("p4"),
		QStringLiteral("p4 print：exit %1").arg(process.exitCode()), !result.ok);
	return result;
}

} // namespace

PrintResult printHead(const P4Client &client, const QString &file,
	const QString &workingDirectory, int timeoutMs) {
	return printFilespec(client, QFileInfo(file).absoluteFilePath(), workingDirectory, timeoutMs);
}

PrintResult printRevision(const P4Client &client, const QString &depotFile, int revision,
	const QString &workingDirectory, int timeoutMs) {
	if (depotFile.trimmed().isEmpty() || revision <= 0) {
		PrintResult result;
		result.output = QStringLiteral("版本参数无效");
		return result;
	}
	return printFilespec(client,
		QStringLiteral("%1#%2").arg(depotFile, QString::number(revision)),
		workingDirectory, timeoutMs);
}

} // namespace svedit::p4
