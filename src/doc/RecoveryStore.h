// 崩溃恢复与会话存储：只写用户可写目录，权限收紧到当前用户，且永不自动覆写源文件。
// 快照内容只包含“已提交到文档模型”的文本，未确认拼音由输入层保证不进入文档。
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit {

struct RecoveryRecord {
	QString id;
	QString filePath;      ///< 空表示新建未命名文档
	QString displayName;
	QString content;
	qint64 savedAtMs = 0;
	/// 写入该快照的实例身份；用于跨实例互不覆盖，并判断快照是否仍属于存活实例。
	QString ownerToken;
	qint64 ownerPid = 0;
	qint64 ownerStartTicks = 0;
};

class RecoveryStore {
public:
	explicit RecoveryStore(QString rootOverride = QString());

	/// 当前进程在 /proc 中的启动时间（clock ticks）；无法读取时返回 0。
	/// 与 ownerPid 一起判断 PID 是否被复用，避免把新进程误认为快照主人。
	static qint64 currentProcessStartTicks();

	/// 快照主人是否仍存活。没有 owner 信息的旧快照一律视为可恢复。
	static bool isOwnerAlive(const RecoveryRecord &record);

	/// 过滤掉仍由存活实例持有的快照；activeSkipped 返回被跳过的数量。
	static QVector<RecoveryRecord> selectRecoverable(const QVector<RecoveryRecord> &records,
		int *activeSkipped = nullptr);

	/// 用户状态目录下的恢复根目录（默认 XDG_STATE_HOME/svedit/recovery）。
	static QString defaultRoot();

	QString root() const { return m_root; }

	/// 写入/更新快照；失败返回 false 并给出原因（不抛异常，不阻断编辑）。
	bool writeSnapshot(const RecoveryRecord &record, QString *error);

	/// 列出全部快照（按保存时间升序）。损坏条目跳过并计入 errors。
	QVector<RecoveryRecord> list(QStringList *errors = nullptr) const;

	bool remove(const QString &id, QString *error = nullptr);
	void removeAll();

	/// 目录权限自检：应为仅当前用户可读写（0700 / 0600）。
	bool isPrivate() const;

private:
	QString filePathFor(const QString &id) const;
	QString m_root;
};

struct SessionDocument {
	QString filePath;
	int caret = 0;
	int scrollLine = 0;
	bool active = false;
};

struct SessionState {
	QVector<SessionDocument> documents;
	int activeIndex = -1;
	QString projectFile;   ///< 会话所属项目（.svedit-project/.f），恢复时一并打开
	QString workspaceRoot; ///< 没有项目时的文件树/搜索根
	QByteArray toJson() const;
	static SessionState fromJson(const QByteArray &json);
};

class SessionStore {
public:
	explicit SessionStore(QString pathOverride = QString());

	QString path() const { return m_path; }
	bool save(const SessionState &state, QString *error);
	SessionState load(QString *error = nullptr) const;
	void clear() const;

private:
	QString m_path;
};

} // namespace svedit
