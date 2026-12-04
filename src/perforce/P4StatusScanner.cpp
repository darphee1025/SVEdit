#include "perforce/P4StatusScanner.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>

namespace svedit::p4 {

namespace {

QString normalizedLocalPath(const QString &path) {
	if (path.trimmed().isEmpty())
		return QString();
	return QDir::cleanPath(QFileInfo(path).absoluteFilePath());
}

bool isInside(const QString &prefix, const QString &path) {
	if (prefix.isEmpty())
		return true;
	return path == prefix || path.startsWith(prefix + QLatin1Char('/'));
}

bool isOutOfScopeError(const QString &text) {
	return text.contains(QLatin1String("not under"), Qt::CaseInsensitive)
		&& text.contains(QLatin1String("client"), Qt::CaseInsensitive)
		&& text.contains(QLatin1String("root"), Qt::CaseInsensitive);
}

} // namespace

StatusScanner::StatusScanner(QObject *parent)
	: QObject(parent) {
}

void StatusScanner::setClients(const QVector<P4Client> &clients) {
	cancel();
	m_clients = clients;
}

void StatusScanner::cancel() {
	++m_generation;
	m_running = false;
	m_jobs.clear();
	m_jobIndex = 0;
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

void StatusScanner::scan(const QString &rootDirectory) {
	cancel();
	m_root = normalizedLocalPath(rootDirectory);
	m_statuses.clear();
	m_lastError.clear();

	for (const P4Client &client : m_clients) {
		if (client.client.trimmed().isEmpty())
			continue;
		const QString prefix = normalizedLocalPath(client.pathPrefix);
		QString queryRoot;
		if (m_root.isEmpty())
			queryRoot = prefix;
		else if (prefix.isEmpty() || isInside(prefix, m_root))
			queryRoot = m_root;
		else if (isInside(m_root, prefix) && QFileInfo(prefix).isDir())
			queryRoot = prefix; // 工作区包含 client root：只扫描 client 子树
		else
			continue; // 与 client root 无交集：该目录没有 P4 功能，不查询
		if (queryRoot.isEmpty() || !QFileInfo(queryRoot).isDir())
			continue;
		m_jobs.append({ client, QDir(queryRoot).filePath(QStringLiteral("...")) });
	}

	if (m_jobs.isEmpty()) {
		emit statusesReady(m_statuses);
		return;
	}
	m_running = true;
	m_jobIndex = 0;
	startNext();
}

void StatusScanner::startNext() {
	if (!m_running)
		return;
	if (m_jobIndex >= m_jobs.size()) {
		finishScan();
		return;
	}

	const Job job = m_jobs.at(m_jobIndex);
	auto *process = new QProcess(this);
	m_process = process;
	const QString workingDir = QFileInfo(m_root).isDir()
		? m_root : job.client.pathPrefix.trimmed();
	if (!workingDir.isEmpty())
		process->setWorkingDirectory(workingDir);
	const int generation = m_generation;
	connect(process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
		[this, process, generation](int, QProcess::ExitStatus) {
			if (generation != m_generation) {
				process->deleteLater();
				return;
			}
			const QString out = QString::fromLocal8Bit(process->readAllStandardOutput());
			const QString err = QString::fromLocal8Bit(process->readAllStandardError());
			finishJob(out, err, true, true);
			process->deleteLater();
		});
	QTimer::singleShot(60000, process, [process] {
		if (process->state() != QProcess::NotRunning)
			process->kill();
	});
	process->start(programPath(),
		commandArguments(job.client, { QStringLiteral("fstat"), job.queryPath }));
	if (!process->waitForStarted(3000)) {
		finishJob(QString(), process->errorString(), false, false);
		process->deleteLater();
	}
}

void StatusScanner::finishJob(const QString &stdoutText, const QString &stderrText,
	bool started, bool finished) {
	if (!m_running)
		return;
	if (!started) {
		if (m_lastError.isEmpty())
			m_lastError = QStringLiteral("无法启动 p4 命令：%1").arg(stderrText);
	} else if (!finished) {
		if (m_lastError.isEmpty())
			m_lastError = QStringLiteral("p4 fstat 未正常结束");
	} else {
		QHash<QString, QString> fields;
		auto flush = [this, &fields] {
			if (!fields.isEmpty()) {
				parseRecord(fields);
				fields.clear();
			}
		};
		const QStringList lines = stdoutText.split(QLatin1Char('\n'));
		for (const QString &line : lines) {
			if (line.trimmed().isEmpty()) {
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
		const QString trimmedError = stderrText.trimmed();
		if (!trimmedError.isEmpty() && m_lastError.isEmpty()
			&& !isOutOfScopeError(trimmedError))
			m_lastError = trimmedError;
	}
	++m_jobIndex;
	startNext();
}

void StatusScanner::parseRecord(const QHash<QString, QString> &fields) {
	const QString clientFile = fields.value(QStringLiteral("clientFile"));
	if (clientFile.isEmpty())
		return;
	const QString path = QFileInfo(clientFile).absoluteFilePath();
	if (path.isEmpty())
		return;
	const QString action = fields.value(QStringLiteral("action")).trimmed().toLower();
	const int headRev = fields.value(QStringLiteral("headRev")).toInt();
	const int haveRev = fields.value(QStringLiteral("haveRev")).toInt();

	FileStatus status = FileStatus::NotManaged;
	if (!action.isEmpty() && action != QLatin1String("none")) {
		if (action == QLatin1String("add") || action == QLatin1String("move/add")
			|| headRev == 0) {
			status = FileStatus::Added;
		} else if (haveRev > 0 && headRev > haveRev) {
			status = FileStatus::Conflict;
		} else {
			status = FileStatus::Edited;
		}
	} else if (headRev > 0 && headRev > haveRev) {
		status = FileStatus::Differs;
	} else if (headRev > 0) {
		status = FileStatus::Clean;
	} else {
		return;
	}
	m_statuses.insert(path, status);
}

void StatusScanner::finishScan() {
	m_running = false;
	m_process = nullptr;
	if (m_statuses.isEmpty() && !m_lastError.isEmpty())
		emit scanFailed(m_lastError);
	else
		emit statusesReady(m_statuses);
}

} // namespace svedit::p4
