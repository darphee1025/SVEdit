// .svedit-project（EDA 文本选项）与 .f 文件列表解析。
// 只做路径/环境变量展开与结构化，不执行 shell，也不改写任何工程文件。
#pragma once

#include <QMap>
#include <QSet>
#include <QVector>
#include <QString>
#include <QStringList>

namespace svedit::project {

/// 展开 $VAR / ${VAR}；未定义变量保留原文并记入 warnings。
class EnvExpander {
public:
	EnvExpander(QString projectDir, QMap<QString, QString> projectEnv);

	QString expand(const QString &text);
	QStringList warnings() const { return m_warnings; }
	/// 取走累计告警：调用方需把它们归到具体文件/行（项目提示窗口才能跳转），
	/// 取走后不会再出现在后续的 warnings() 汇总里。
	QStringList takeWarnings();

	/// 文件列表局部环境（`# svedit-env NAME=VALUE`）：按嵌套深度覆盖项目级 -env，
	/// 离开当前 .f 后自动恢复；同一变量名可对不同 .f 取不同值。
	void pushScope(const QMap<QString, QString> &values);
	void popScope();
	/// 修改当前最内层作用域的值（文件列表 env 块内逐行定义用）。
	void setScopedValue(const QString &name, const QString &value);

private:
	QString lookup(const QString &name, bool *found);

	QString m_projectDir;
	QMap<QString, QString> m_projectEnv;
	QVector<QMap<QString, QString>> m_scopes;
	QMap<QString, QString> m_cache;
	QSet<QString> m_resolving;
	QStringList m_warnings;
};

/// 文件列表里的一条记录（保留嵌套结构，供「文件」视图按来源展开）。
enum class FileListEntryKind {
	File,
	FileList,
};

struct FileListEntry {
	FileListEntryKind kind = FileListEntryKind::File;
	QString path;   ///< 绝对路径
	QString parent; ///< 所在 .f 的绝对路径；空表示项目文件本身（-file）
	int line = 0;   ///< 0 基；条目在 parent 里的行号
	int order = 0;  ///< 同一父下的出现顺序
};

struct ProjectConfig {
	QString filePath;       ///< 项目文件绝对路径
	QString projectDir;     ///< 项目文件所在目录
	QString name;
	QString baseDir;        ///< 文件列表条目的解析基准
	QString workspaceRoot;  ///< 文件树/工程搜索使用的工作目录
	QMap<QString, QString> env;
	QStringList files;      ///< 已展开、已解析为绝对路径的显式文件
	QStringList filelists;  ///< 已解析为绝对路径的 .f
	QStringList includeDirs;
	QStringList defines;
	QStringList tops;
	QString uvmHome;      ///< -uvm_home：UVM 源码根目录
	bool doubleClickDrive = true; ///< 新旧项目与文件列表默认开启，本机可按项目关闭
	bool uvmEnabled = false; ///< -uvm：加载 uvm_home/src 下的源码
	/// true = .f 内相对路径相对该 .f 所在目录；false = 相对 baseDir（默认，贴近仿真器按 cwd 的用法）
	bool filelistRelativeToFile = false;
	/// 顶层配置项，按项目文件里的出现顺序排列（parent 为空）。供「文件」视图按来源建树。
	QVector<FileListEntry> entries;
};

struct ResolvedProject {
	ProjectConfig config;
	QStringList files;        ///< 有序、绝对路径；可能包含不存在的条目
	QStringList missingFiles;
	QStringList includeDirs;
	QStringList defines;
	QStringList uvmFiles;     ///< -uvm 加载的 UVM 源码文件（已去重）
	/// 全部 .f 内部条目（文件与嵌套 .f），parent 指向所在 .f；与 config.entries 合起来可还原树。
	QVector<FileListEntry> fileListEntries;
	QStringList warnings;
};

/// 新建项目时写入文件开头的注释语法说明（全部为 # 注释，解析时忽略）。
QString projectFileCommentHeader();

/// 展开发挥 ${VAR} 的项目级环境（含隐式 PROJECT_DIR），供外部子进程使用。
/// 未打开项目时返回空表；文件列表局部 `# svedit-env` 不在其中。
QMap<QString, QString> resolvedProjectEnvironment(const ProjectConfig &config);

/// 读取 .svedit-project，并展开其中引用的 .f。
ResolvedProject loadProject(const QString &path, QString *error = nullptr,
	bool fileListConditionals = true);

/// 直接打开 .f（没有 .svedit-project）时使用；baseDir 是相对条目的解析基准。
ResolvedProject loadFileListProject(const QString &fileListPath, const QString &baseDir,
	QString *error = nullptr, bool fileListConditionals = true);

/// 把相对路径按 base 解析；保留绝对路径；支持 ~/。
QString resolvePath(const QString &path, const QString &base);

} // namespace svedit::project
