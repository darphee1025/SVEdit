// Perforce 辅助：按路径最长前缀匹配 client，执行 p4 edit 与只读处理。
// 只调用本机 p4 命令行，不解析 .p4config、不保存票据、不执行 shell 拼接。
#pragma once

#include "settings/AppSettings.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace svedit::p4 {

/// 文件在工作区中的 P4 状态；用于文件树角标与悬停说明。
enum class FileStatus {
	NotManaged, ///< 未纳管/不在映射内
	Added,      ///< p4 add，尚未提交
	Edited,     ///< p4 edit，尚未提交，服务器无更新
	Clean,      ///< 已提交，工作区与服务器最新版一致
	Differs,    ///< 已提交，但工作区内容与服务器最新版不同（未签出）
	Conflict,   ///< 待提交且服务器已有更新，需要 resolve
};

QString fileStatusTitle(FileStatus status);

/// 返回与 path 最长匹配的 client；没有匹配返回 nullptr。
const P4Client *matchClient(const QVector<P4Client> &clients, const QString &path);

/// 从启动环境读取 P4CLIENT/P4PORT/P4USER（P4USER 缺省用登录用户名 USER/USERNAME）。
/// P4PASSWD 不在此读取或保存；p4 子进程仍继承进程环境中的 P4PASSWD。
P4Client clientFromEnvironment(const QString &fallbackPathPrefix = QString());

struct ClientRootResult {
	bool ok = false;
	QString root;   ///< p4 info 输出的 Client root
	QString output; ///< 失败/诊断输出
};

/// 从 p4 info 输出提取 Client root（纯解析，便于单测）。
QString parseClientRoot(const QString &output);

/// 执行 p4 info，读取 client root；p4 不存在或连接失败时 ok=false。
ClientRootResult clientRoot(const P4Client &client, int timeoutMs = 2000);

bool isReadOnly(const QString &path);
bool makeWritable(const QString &path, QString *error);

struct CommandResult {
	bool ok = false;
	QString output; ///< 合并后的 stdout/stderr，便于用户排查
};

struct EditResult {
	bool ok = false;
	QString output; ///< 合并后的 stdout/stderr，便于用户排查
};

/// p4 可执行文件：环境变量 SVEDIT_P4 > 设置页配置 > "p4"。
QString programPath();
/// 设置页保存的 p4 路径；空 = 使用 PATH 中的 p4。环境变量仍优先。
void setConfiguredProgram(const QString &path);

/// 构造 p4 的公共连接参数：-c client [-p port] [-u user] + args。
QStringList commandArguments(const P4Client &client, const QStringList &args);

/// 本地路径 → p4 filespec；目录展开为 "<dir>/..."，文件用绝对路径。
QString syncFilespec(const QString &localPath, bool directory);

struct SyncSpec {
	bool ok = false;
	QString filespec;
	QString error;
};

/// 指定版本/CL 的 filespec：文件可用 #版本号 或 @Changelist；
/// 目录只能按 @Changelist（通配符配 #版本 没有意义）。
SyncSpec syncRevisionSpec(const QString &localPath, bool directory, bool useRevision, int value);

/// p4 sync 的参数（不含 -c/-p/-u 公共参数）。
QStringList syncArguments(const QString &filespec, bool force);

struct SyncSummary {
	int updated = 0;      ///< updating/refreshing 行数
	bool upToDate = false; ///< 输出包含 file(s) up-to-date
	bool noSuchFile = false;
	bool notInClientView = false;
};

/// 纯解析器：汇总 p4 sync 输出，供完成提示使用。
SyncSummary parseSyncOutput(const QString &output);

/// 同步执行 p4 命令（不经 shell）；timeoutMs<=0 表示不限总时长，仅保留启动超时。
CommandResult runCommand(const P4Client &client, const QStringList &args,
	const QString &workingDirectory = QString(), int timeoutMs = 30000);

/// 执行 p4 -c client [-p port] [-u user] edit <path>，超时 15 秒。
EditResult edit(const P4Client &client, const QString &path, int timeoutMs = 15000);

/// p4 opened 的一行：文件、操作与所在 changelist。
struct OpenedFile {
	QString depotPath;
	int revision = 0;
	QString action;      ///< edit/add/delete/move/add...
	QString change;      ///< "default" 或编号字符串
	bool defaultChange = false;
	QString type;        ///< text, text+w...
};

struct OpenedResult {
	bool ok = false;
	QVector<OpenedFile> files;
	QString output;
};

/// 纯解析器，便于单测；忽略非 opened 行。
QVector<OpenedFile> parseOpenedFiles(const QString &output);

/// p4 opened：列出当前 client 已打开文件。
OpenedResult openedFiles(const P4Client &client, const QString &workingDirectory,
	int timeoutMs = 30000);

struct SubmitResult {
	bool ok = false;
	QString output;
};

/// 提交编号 changelist：p4 submit -c <change>。说明已保存在 changelist 中，不附加 -d。
SubmitResult submitChangelist(const P4Client &client, const QString &change,
	const QString &workingDirectory, int timeoutMs = 120000);

/// p4 submit -d <description> <depot paths...>；只允许提交默认 changelist 文件。
/// 若 p4 版本只接受单个 filespec（参数错误），自动改用临时编号 changelist 提交。
SubmitResult submitFiles(const P4Client &client, const QStringList &depotPaths,
	const QString &description, const QString &workingDirectory, int timeoutMs = 120000);

struct PrintResult {
	bool ok = false;
	QByteArray content; ///< 原始 stdout，不做 trim
	QString output;     ///< 失败时的 stderr/诊断
};

/// p4 print -q <file>：读取服务器最新版内容（新增文件可能没有 head）。
PrintResult printHead(const P4Client &client, const QString &file,
	const QString &workingDirectory, int timeoutMs = 30000);

/// p4 print -q "<depotFile>#<revision>"：读取指定历史版本。
PrintResult printRevision(const P4Client &client, const QString &depotFile, int revision,
	const QString &workingDirectory, int timeoutMs = 30000);

/// p4 filelog 的一条版本记录。
struct FileRevision {
	QString depotFile;
	int revision = 0;
	int change = 0;
	QString action;
	QString date;        ///< yyyy/MM/dd
	QString time;        ///< HH:mm:ss
	QString user;
	QString client;
	QString description;
	QString branchFrom;  ///< branch/copy/move from 的目标（可空）
};

struct FilelogResult {
	bool ok = false;
	QString depotFile;
	QVector<FileRevision> revisions;
	QString output;
};

/// 纯解析器：解析 `p4 filelog -l` 输出，便于单测。
QVector<FileRevision> parseFilelog(const QString &output);

/// p4 filelog -l -m <max> <file>：读取版本历史。
FilelogResult filelog(const P4Client &client, const QString &file,
	const QString &workingDirectory, int maxRevisions = 200, int timeoutMs = 30000);

} // namespace svedit::p4
