#include "perforce/P4OpenedScanner.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>

#include <algorithm>

namespace svedit::p4 {
namespace {

constexpr int kWhereBatchSize = 40;

QString cleanDepotKey(QString path) {
	const int hash = path.lastIndexOf(QLatin1Char('#'));
	if (hash > 0)
		path.truncate(hash);
	return path;
}

} // namespace

QVector<PendingChange> parsePendingChanges(const QString &output) {
	QVector<PendingChange> changes;
	static const QRegularExpression header(QStringLiteral(
		R"(^Change (\d+) on .+ by (\S+) '(.*)$)"));
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (const QString &raw : lines) {
		const QString line = raw.trimmed();
		if (line.isEmpty())
			continue;
		const QRegularExpressionMatch match = header.match(line);
		if (match.hasMatch()) {
			PendingChange change;
			change.change = match.captured(1);
			const QString userClient = match.captured(2);
			const int at = userClient.lastIndexOf(QLatin1Char('@'));
			if (at > 0) {
				change.user = userClient.left(at);
				change.client = userClient.mid(at + 1);
			} else {
				change.user = userClient;
			}
			change.description = match.captured(3);
			if (change.description.endsWith(QLatin1Char('\'')))
				change.description.chop(1);
			changes.append(change);
			continue;
		}
		if (!changes.isEmpty() && !line.startsWith(QLatin1String("Change "))) {
			QString &description = changes.last().description;
			if (!description.isEmpty())
				description += QLatin1Char('\n');
			description += line;
			if (description.endsWith(QLatin1Char('\'')))
				description.chop(1);
		}
	}
	for (PendingChange &change : changes) {
		change.description = change.description.trimmed();
		if (change.description.size() > 240)
			change.description = change.description.left(239) + QStringLiteral("…");
	}
	return changes;
}

QHash<QString, QString> parseFstatMap(const QString &output) {
	QHash<QString, QString> result;
	QHash<QString, QString> fields;
	auto flush = [&result, &fields] {
		QString depot = fields.value(QStringLiteral("depotFile"));
		QString local = fields.value(QStringLiteral("clientFile"));
		if (local.isEmpty())
			local = fields.value(QStringLiteral("path"));
		if (!depot.isEmpty() && !local.isEmpty())
			result.insert(cleanDepotKey(depot), QDir::cleanPath(local));
		fields.clear();
	};
	const QStringList lines = output.split(QLatin1Char('\n'));
	for (const QString &raw : lines) {
		const QString line = raw.trimmed();
		if (line.isEmpty()) {
			flush();
			continue;
		}
		if (!line.startsWith(QLatin1String("... ")))
			continue;
		const QString body = line.mid(4);
		const int space = body.indexOf(QLatin1Char(' '));
		if (space <= 0)
			continue;
		fields.insert(body.left(space), body.mid(space + 1).trimmed());
	}
	flush();
	return result;
}

OpenedScanner::OpenedScanner(QObject *parent)
	: QObject(parent) {
}

void OpenedScanner::scan(const P4Client &client, const QString &rootDirectory) {
	cancel();
	m_client = client;
	m_root = QFileInfo(rootDirectory).isDir()
		? QDir::cleanPath(rootDirectory) : client.pathPrefix.trimmed();
	m_snapshot = OpenedSnapshot();
	m_fstatBatches.clear();
	m_fstatBatchIndex = 0;
	m_lastError.clear();
	m_running = true;
	++m_generation;
	startProcess({ QStringLiteral("opened") }, Stage::Opened);
}

void OpenedScanner::cancel() {
	++m_generation;
	m_running = false;
	m_fstatBatches.clear();
	m_fstatBatchIndex = 0;
	if (m_process) {
		m_process->disconnect(this);
		if (m_process->state() != QProcess::NotRunning) {
			m_process->kill();
			m_process->waitForFinished(1000);
		}
		m_process->deleteLater();
		m_process = nullptr;
	}
}

void OpenedScanner::startProcess(const QStringList &args, Stage stage) {
	if (!m_running)
		return;
	auto *process = new QProcess(this);
	m_process = process;
	if (!m_root.isEmpty())
		process->setWorkingDirectory(m_root);
	const int generation = m_generation;
	connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
		[this, process, stage, generation](int exitCode, QProcess::ExitStatus exitStatus) {
			if (generation != m_generation) {
				process->deleteLater();
				return;
			}
			const QString out = QString::fromLocal8Bit(process->readAllStandardOutput());
			const QString err = QString::fromLocal8Bit(process->readAllStandardError());
			m_process = nullptr;
			process->deleteLater();
			handleFinished(stage, out, err, true, true,
				exitCode == 0 && exitStatus == QProcess::NormalExit);
		});
	QTimer::singleShot(60000, process, [process] {
		if (process->state() != QProcess::NotRunning)
			process->kill();
	});
	process->start(programPath(), commandArguments(m_client, args));
	if (!process->waitForStarted(3000)) {
		const QString error = process->errorString();
		m_process = nullptr;
		process->deleteLater();
		handleFinished(stage, QString(), error, false, false, false);
	}
}

void OpenedScanner::handleFinished(Stage stage, const QString &stdoutText,
	const QString &stderrText, bool started, bool finished, bool commandOk) {
	if (!m_running)
		return;
	if (!started) {
		fail(QStringLiteral("无法启动 p4 命令：%1").arg(stderrText));
		return;
	}
	if (!finished) {
		fail(QStringLiteral("p4 命令未正常结束"));
		return;
	}

	if (stage == Stage::Opened) {
		const QString lower = stdoutText.toLower();
		const bool noFiles = lower.contains(QLatin1String("not opened"))
			|| lower.contains(QLatin1String("no files opened"));
		if (!commandOk && !noFiles) {
			fail(stderrText.trimmed().isEmpty()
				? QStringLiteral("p4 opened 失败") : stderrText.trimmed());
			return;
		}
		m_snapshot.files = parseOpenedFiles(stdoutText);
		if (m_snapshot.files.isEmpty()) {
			finishSnapshot();
			return;
		}
		startProcess({ QStringLiteral("changes"), QStringLiteral("-s"),
			QStringLiteral("pending"), QStringLiteral("-c"), m_client.client,
			QStringLiteral("-l"), QStringLiteral("-m"), QStringLiteral("200") },
			Stage::Changes);
		return;
	}

	if (stage == Stage::Changes) {
		m_snapshot.changes = parsePendingChanges(stdoutText);
		QSet<QString> seen;
		QStringList depots;
		for (const OpenedFile &file : m_snapshot.files) {
			const QString depot = cleanDepotKey(file.depotPath);
			if (depot.isEmpty() || seen.contains(depot))
				continue;
			seen.insert(depot);
			depots << depot;
		}
		for (int i = 0; i < depots.size(); i += kWhereBatchSize) {
			m_fstatBatches.append(depots.mid(i, kWhereBatchSize));
		}
		if (m_fstatBatches.isEmpty()) {
			finishSnapshot();
			return;
		}
		m_fstatBatchIndex = 0;
		QStringList args{ QStringLiteral("fstat") };
		args += m_fstatBatches.at(m_fstatBatchIndex++);
		startProcess(args, Stage::Fstat);
		return;
	}

	// fstat：失败只影响本地路径映射，分组仍按 depot 路径展示。
	const QHash<QString, QString> mapping = parseFstatMap(stdoutText);
	for (auto it = mapping.cbegin(); it != mapping.cend(); ++it)
		m_snapshot.localByDepot.insert(it.key(), it.value());
	if (m_fstatBatchIndex < m_fstatBatches.size()) {
		QStringList args{ QStringLiteral("fstat") };
		args += m_fstatBatches.at(m_fstatBatchIndex++);
		startProcess(args, Stage::Fstat);
		return;
	}
	finishSnapshot();
}

void OpenedScanner::finishSnapshot() {
	m_running = false;
	m_process = nullptr;
	m_snapshot.ok = true;
	m_snapshot.error.clear();
	emit snapshotReady(m_snapshot);
}

void OpenedScanner::fail(const QString &message) {
	m_running = false;
	m_process = nullptr;
	m_snapshot.ok = false;
	m_snapshot.error = message;
	if (m_lastError != message) {
		m_lastError = message;
		emit scanFailed(message);
	}
}

} // namespace svedit::p4
