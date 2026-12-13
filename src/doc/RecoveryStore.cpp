#include "compat/QtCompat.h"
#include "doc/RecoveryStore.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>

#ifdef Q_OS_MACOS
#include <libproc.h>
#include <sys/proc.h>
#endif
#ifdef Q_OS_WIN
#include <qt_windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cerrno>
#include <csignal>

namespace svedit {

namespace {

/// 快照文件名只由文档身份决定，避免把路径直接当文件名造成越界写入。
QString safeId(const QString &filePath) {
	if (filePath.isEmpty())
		return QStringLiteral("unnamed");
	const QByteArray digest = QCryptographicHash::hash(filePath.toUtf8(), QCryptographicHash::Sha256);
	return QString::fromLatin1(digest.toHex().left(32));
}

#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
struct ProcInfo {
	bool readable = false;
	bool zombie = false;
	qint64 startTicks = 0;
};

/// 读取 /proc/<pid>/stat 的进程状态与第 22 字段 starttime。
/// comm 字段允许包含空格与括号，因此从最后一个 ')' 之后再分段。
ProcInfo readProcInfo(qint64 pid) {
	ProcInfo info;
	if (pid <= 0)
		return info;
#ifdef Q_OS_MACOS
	proc_bsdinfo process{};
	if (proc_pidinfo(int(pid), PROC_PIDTBSDINFO, 0, &process, sizeof(process)) == sizeof(process)) {
		info.readable = true;
		info.zombie = process.pbi_status == SZOMB;
		info.startTicks = qint64(process.pbi_start_tvsec) * 1000000 + process.pbi_start_tvusec;
	}
#else
	QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
	if (!file.open(QIODevice::ReadOnly))
		return info;
	const QByteArray data = file.readAll();
	const qsizetype close = data.lastIndexOf(')');
	if (close < 0 || close + 2 >= data.size())
		return info;
	const QList<QByteArray> fields = data.mid(close + 2).split(' ');
	// '/' 后依次是字段 3(state) ... 字段 22(starttime)，即索引 19。
	if (fields.size() <= 19)
		return info;
	info.readable = true;
	info.zombie = fields.at(0) == "Z" || fields.at(0) == "X";
	bool ok = false;
	info.startTicks = fields.at(19).toLongLong(&ok);
	if (!ok)
		info.startTicks = 0;
#endif
	return info;
}
#endif

#ifdef Q_OS_WIN
qint64 creationTicks(HANDLE process) {
	FILETIME created, exited, kernel, user;
	if (!GetProcessTimes(process, &created, &exited, &kernel, &user))
		return 0;
	return (qint64(created.dwHighDateTime) << 32) | created.dwLowDateTime;
}
#endif

void tightenPermissions(const QString &path, int mode) {
#ifdef Q_OS_WIN
	// Windows files inherit the portable directory's ACL.
	Q_UNUSED(path);
	Q_UNUSED(mode);
#else
	::chmod(path.toLocal8Bit().constData(), mode);
#endif
}

QJsonObject recordToJson(const RecoveryRecord &record) {
	QJsonObject object;
	object.insert(QStringLiteral("id"), record.id);
	object.insert(QStringLiteral("filePath"), record.filePath);
	object.insert(QStringLiteral("displayName"), record.displayName);
	object.insert(QStringLiteral("content"), record.content);
	object.insert(QStringLiteral("savedAtMs"), record.savedAtMs);
	object.insert(QStringLiteral("ownerToken"), record.ownerToken);
	object.insert(QStringLiteral("ownerPid"), record.ownerPid);
	object.insert(QStringLiteral("ownerStartTicks"), record.ownerStartTicks);
	object.insert(QStringLiteral("version"), 2);
	return object;
}

RecoveryRecord recordFromJson(const QJsonObject &object) {
	RecoveryRecord record;
	record.id = object.value(QStringLiteral("id")).toString();
	record.filePath = object.value(QStringLiteral("filePath")).toString();
	record.displayName = object.value(QStringLiteral("displayName")).toString();
	record.content = object.value(QStringLiteral("content")).toString();
	record.savedAtMs = static_cast<qint64>(object.value(QStringLiteral("savedAtMs")).toDouble());
	record.ownerToken = object.value(QStringLiteral("ownerToken")).toString();
	record.ownerPid = static_cast<qint64>(object.value(QStringLiteral("ownerPid")).toDouble());
	record.ownerStartTicks = static_cast<qint64>(
		object.value(QStringLiteral("ownerStartTicks")).toDouble());
	return record;
}

} // namespace

RecoveryStore::RecoveryStore(QString rootOverride) {
	m_root = rootOverride.isEmpty() ? defaultRoot() : rootOverride;
	QDir().mkpath(m_root);
	tightenPermissions(m_root, 0700);
}

QString RecoveryStore::defaultRoot() {
	const QString root = compat::stateLocation() + QStringLiteral("/svedit/recovery");
	return root;
}

qint64 RecoveryStore::currentProcessStartTicks() {
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
	return readProcInfo(::getpid()).startTicks;
#elif defined(Q_OS_WIN)
	return creationTicks(GetCurrentProcess());
#else
	return 0;
#endif
}

bool RecoveryStore::isOwnerAlive(const RecoveryRecord &record) {
	// 旧版快照没有 owner 信息，无法证明还有实例持有它，按崩溃遗留处理。
	if (record.ownerPid <= 0)
		return false;
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
	const ProcInfo info = readProcInfo(record.ownerPid);
	if (!info.readable) {
		// hidepid 等环境读不到 /proc/<pid>/stat 时退回 kill(0)：
		// 存在但属于其他用户的进程返回 EPERM，同样视为存活。
		if (::kill(static_cast<pid_t>(record.ownerPid), 0) == 0)
			return true;
		return errno == EPERM;
	}
	if (info.zombie)
		return false;
	if (record.ownerStartTicks > 0 && info.startTicks > 0)
		return info.startTicks == record.ownerStartTicks;
	return true;
#elif defined(Q_OS_WIN)
	HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, DWORD(record.ownerPid));
	if (!process)
		return GetLastError() != ERROR_INVALID_PARAMETER;
	const qint64 created = creationTicks(process);
	const bool alive = WaitForSingleObject(process, 0) != WAIT_OBJECT_0;
	CloseHandle(process);
	return alive && (!created || !record.ownerStartTicks || record.ownerStartTicks == created);
#else
	if (::kill(static_cast<pid_t>(record.ownerPid), 0) == 0)
		return true;
	return errno == EPERM; // 进程存在但属于其他用户
#endif
}

QVector<RecoveryRecord> RecoveryStore::selectRecoverable(const QVector<RecoveryRecord> &records,
	int *activeSkipped) {
	QVector<RecoveryRecord> recoverable;
	int skipped = 0;
	for (const RecoveryRecord &record : records) {
		if (isOwnerAlive(record)) {
			++skipped;
			continue;
		}
		recoverable.append(record);
	}
	if (activeSkipped)
		*activeSkipped = skipped;
	return recoverable;
}

QString RecoveryStore::filePathFor(const QString &id) const {
	return QDir(m_root).filePath(id + QStringLiteral(".json"));
}

bool RecoveryStore::writeSnapshot(const RecoveryRecord &input, QString *error) {
	RecoveryRecord record = input;
	if (record.id.isEmpty()) {
		// 有实例身份时把 token 并入文件名：两个实例编辑同一路径不再互覆。
		const QString base = safeId(record.filePath);
		record.id = record.ownerToken.isEmpty()
			? base : base + QLatin1Char('-') + record.ownerToken.left(8);
	}
	if (record.savedAtMs == 0)
		record.savedAtMs = QDateTime::currentMSecsSinceEpoch();

	QJsonObject object = recordToJson(record);
	const QByteArray data = QJsonDocument(object).toJson(QJsonDocument::Compact);

	QSaveFile file(filePathFor(record.id));
	if (!file.open(QIODevice::WriteOnly)) {
		if (error)
			*error = file.errorString().isEmpty() ? QStringLiteral("无法写入恢复快照") : file.errorString();
		return false;
	}
	// 首次创建的快照默认按 0666&umask 落盘；在写入任何内容之前先把临时文件
	// 收紧到 0600，rename 会保留该权限，消除“提交后才 chmod”的可读窗口。
	file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	if (file.write(data) != data.size() || !file.commit()) {
		if (error)
			*error = QStringLiteral("恢复快照写入失败，源文件未受影响");
		file.cancelWriting();
		return false;
	}

	tightenPermissions(filePathFor(record.id), 0600);
	return true;
}

QVector<RecoveryRecord> RecoveryStore::list(QStringList *errors) const {
	QVector<RecoveryRecord> records;
	QDir dir(m_root);
	const QStringList entries = dir.entryList(QStringList() << QStringLiteral("*.json"), QDir::Files, QDir::Time);

	for (const QString &entry : entries) {
		QFile file(dir.filePath(entry));
		if (!file.open(QIODevice::ReadOnly)) {
			if (errors)
				errors->append(QStringLiteral("无法读取 %1").arg(entry));
			continue;
		}
		QJsonParseError parseError;
		const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
		if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
			if (errors)
				errors->append(QStringLiteral("快照损坏，已跳过: %1").arg(entry));
			continue;
		}
		RecoveryRecord record = recordFromJson(document.object());
		if (record.id.isEmpty())
			record.id = QFileInfo(entry).completeBaseName();
		records.append(record);
	}

	std::sort(records.begin(), records.end(), [](const RecoveryRecord &a, const RecoveryRecord &b) {
		return a.savedAtMs < b.savedAtMs;
	});
	return records;
}

bool RecoveryStore::remove(const QString &id, QString *error) {
	const QString path = filePathFor(id);
	if (!QFile::exists(path))
		return true;
	if (QFile::remove(path))
		return true;
	if (error)
		*error = QStringLiteral("无法删除恢复快照: %1").arg(path);
	return false;
}

void RecoveryStore::removeAll() {
	QDir dir(m_root);
	const QStringList entries = dir.entryList(QStringList() << QStringLiteral("*.json"), QDir::Files);
	for (const QString &entry : entries)
		QFile::remove(dir.filePath(entry));
}

bool RecoveryStore::isPrivate() const {
#ifdef Q_OS_WIN
	return false; // POSIX permissions cannot prove an exclusive Windows ACL.
#else
	QFileInfo info(m_root);
	if (!info.exists())
		return false;
	const mode_t mode = static_cast<mode_t>(info.permissions() & 07777);
	const bool dirPrivate = (mode & (S_IRGRP | S_IWGRP | S_IXGRP | S_IROTH | S_IWOTH | S_IXOTH)) == 0;
	if (!dirPrivate)
		return false;

	const QStringList entries = QDir(m_root).entryList(QStringList() << QStringLiteral("*.json"), QDir::Files);
	for (const QString &entry : entries) {
		const mode_t fileMode = static_cast<mode_t>(QFileInfo(QDir(m_root).filePath(entry)).permissions() & 07777);
		if (fileMode & (S_IRGRP | S_IWGRP | S_IROTH | S_IWOTH))
			return false;
	}
	return true;
#endif
}

QByteArray SessionState::toJson() const {
	QJsonArray documents;
	for (const SessionDocument &document : this->documents) {
		QJsonObject object;
		object.insert(QStringLiteral("filePath"), document.filePath);
		object.insert(QStringLiteral("caret"), document.caret);
		object.insert(QStringLiteral("scrollLine"), document.scrollLine);
		object.insert(QStringLiteral("active"), document.active);
		documents.append(object);
	}
	QJsonObject root;
	root.insert(QStringLiteral("version"), 1);
	root.insert(QStringLiteral("documents"), documents);
	root.insert(QStringLiteral("activeIndex"), activeIndex);
	root.insert(QStringLiteral("projectFile"), projectFile);
	root.insert(QStringLiteral("workspaceRoot"), workspaceRoot);
	return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

SessionState SessionState::fromJson(const QByteArray &json) {
	SessionState state;
	QJsonParseError error;
	const QJsonDocument document = QJsonDocument::fromJson(json, &error);
	if (error.error != QJsonParseError::NoError || !document.isObject())
		return state;

	const QJsonObject root = document.object();
	const QJsonArray documents = root.value(QStringLiteral("documents")).toArray();
	for (const QJsonValue &value : documents) {
		const QJsonObject object = value.toObject();
		SessionDocument entry;
		entry.filePath = object.value(QStringLiteral("filePath")).toString();
		entry.caret = object.value(QStringLiteral("caret")).toInt();
		entry.scrollLine = object.value(QStringLiteral("scrollLine")).toInt();
		entry.active = object.value(QStringLiteral("active")).toBool();
		state.documents.append(entry);
	}
	state.activeIndex = root.value(QStringLiteral("activeIndex")).toInt(-1);
	state.projectFile = root.value(QStringLiteral("projectFile")).toString();
	state.workspaceRoot = root.value(QStringLiteral("workspaceRoot")).toString();
	return state;
}

SessionStore::SessionStore(QString pathOverride) {
	if (!pathOverride.isEmpty()) {
		m_path = pathOverride;
		return;
	}
	const QString base = QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation);
	const QString dir = (base.isEmpty() ? QDir::homePath() + QStringLiteral("/.config") : base)
		+ QStringLiteral("/svedit");
	QDir().mkpath(dir);
	m_path = QDir(dir).filePath(QStringLiteral("session.json"));
}

bool SessionStore::save(const SessionState &state, QString *error) {
	const QByteArray data = state.toJson();
	QSaveFile file(m_path);
	if (!file.open(QIODevice::WriteOnly)) {
		if (error)
			*error = file.errorString().isEmpty() ? QStringLiteral("无法写入会话文件") : file.errorString();
		return false;
	}
	file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
	if (file.write(data) != data.size() || !file.commit()) {
		if (error)
			*error = QStringLiteral("会话文件写入失败");
		file.cancelWriting();
		return false;
	}
	tightenPermissions(m_path, 0600);
	return true;
}

SessionState SessionStore::load(QString *error) const {
	if (error)
		error->clear(); // 出参一律先清空，成功路径不留残留值

	QFile file(m_path);
	if (!file.exists())
		return SessionState();
	if (!file.open(QIODevice::ReadOnly)) {
		if (error)
			*error = file.errorString();
		return SessionState();
	}
	QJsonParseError parseError;
	const QJsonDocument document = QJsonDocument::fromJson(file.readAll(), &parseError);
	if (parseError.error != QJsonParseError::NoError) {
		if (error)
			*error = QStringLiteral("会话文件损坏，已忽略");
		return SessionState();
	}
	return SessionState::fromJson(document.toJson());
}

void SessionStore::clear() const {
	QFile::remove(m_path);
}

} // namespace svedit
