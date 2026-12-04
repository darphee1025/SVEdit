// Lint 工具配置：内置 Lint 之外的 slang / Verilator 预设与用户自定义工具。
// 预设的 path 是安装目录；自定义工具用 workingDirectory + arguments（完整命令），
// cleanupCommand 是工具栏 Lint → 清理外部工具 时执行的清理命令。
#pragma once

#include "issues/Issues.h"

#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::lint {

enum class ToolKind {
	Slang,
	Verilator,
	Custom,
};

struct KeywordRule {
	QString pattern;
	issues::Severity severity = issues::Severity::Error;

	bool operator==(const KeywordRule &other) const
	{
		return pattern == other.pattern && severity == other.severity;
	}
};

struct ToolConfig {
	QString id;        ///< 稳定 id：slang / verilator / custom-<uuid>
	QString name;      ///< 菜单与设置页显示名
	ToolKind kind = ToolKind::Custom;
	QString path;      ///< 预设=安装目录；旧版自定义工具的可执行文件（加载时迁移进命令）
	QString workingDirectory; ///< 自定义工具的执行目录；空=工程目录
	/// 预设=追加到内置命令的额外参数（空格分隔，支持引号，不经过 shell）；
	/// 自定义=完整命令模板，支持 {files}/{filelist}/{incdirs}/{defines}/{top}/{projectdir}/{tmpdir}
	QString arguments;
	QString cleanupCommand; ///< 自定义工具的清理命令；空=不参与“清理外部工具”
	/// 自定义工具的执行 shell 程序（如 /bin/csh）；空=默认 /bin/sh -c。
	/// EDA 的 setup 脚本多是 csh 语法，选对 shell 才能 source。
	QString shell;
	/// 预设的 arguments 已初始化过：默认值只填一次，用户清空后不会在下次启动时回填。
	bool argumentsInitialized = false;
	QVector<KeywordRule> keywords; ///< 自定义工具的输出关键字（按行首匹配）
	bool preset = false;           ///< 由 slang/Verilator 预设或自动发现生成

	bool operator==(const ToolConfig &other) const
	{
		return id == other.id && name == other.name && kind == other.kind
			&& path == other.path && workingDirectory == other.workingDirectory
			&& arguments == other.arguments && cleanupCommand == other.cleanupCommand
			&& shell == other.shell
			&& argumentsInitialized == other.argumentsInitialized
			&& keywords == other.keywords && preset == other.preset;
	}
	bool operator!=(const ToolConfig &other) const { return !(*this == other); }
};

/// 一次 Lint/清理运行可用的上下文；占位符从这里取值。
struct CommandContext {
	QString projectDir;
	QStringList files;
	QStringList includeDirs;
	QStringList defines;
	QString top;
	QString tmpDir;
};

/// 单引号转义，供命令模板里的路径与列表使用。
QString shellQuote(const QString &value);
QString shellQuoteList(const QStringList &values);

/// 自定义工具实际使用的 shell 程序：shell 为空时回落到 /bin/sh。
QString shellProgram(const ToolConfig &tool);

/// 替换命令模板里的占位符；{tool} 只用于兼容旧配置。
/// 出错时返回空字符串并写入 error。
QString expandCommandPlaceholders(const QString &command, const ToolConfig &tool,
	const CommandContext &context, QString *error = nullptr);

/// 自定义工具的执行目录：空=工程目录；支持 ~、{projectdir}、{tmpdir} 与相对路径。
/// 目录不存在时返回空字符串并写入 error。
QString resolveWorkingDirectory(const ToolConfig &tool, const CommandContext &context,
	QString *error = nullptr);

/// 设置页 ? 帮助里列出的占位符（不含旧配置专用的 {tool}）。
struct PlaceholderEntry {
	QString token;
	QString description;
};
QVector<PlaceholderEntry> commandPlaceholders();

QString toolKindKey(ToolKind kind);
ToolKind toolKindFromKey(const QString &key, ToolKind fallback = ToolKind::Custom);
QString toolKindTitle(ToolKind kind);

QJsonObject toolToJson(const ToolConfig &tool);
ToolConfig toolFromJson(const QJsonObject &object);

/// 设置页文本框里一行一条：`error|<正则>` / `warning|...` / `notice|...` / `info|...`；
/// 不带前缀按 error，空行与 # 开头的行跳过。
QVector<KeywordRule> parseKeywordRules(const QString &text);
QString keywordRulesText(const QVector<KeywordRule> &rules);

/// 预设工具的实际可执行文件；自定义工具返回 path（必须可执行）。
QString toolExecutable(const ToolConfig &tool);
bool toolAvailable(const ToolConfig &tool);

/// slang / Verilator 预设的推荐额外参数（只含放宽/降噪的安全默认值）。
/// 自定义工具返回空字符串。
QString defaultPresetArguments(ToolKind kind);

/// 给旧配置补一次预设默认参数；返回是否修改了 tool。
/// 只处理 slang/Verilator 且 argumentsInitialized=false 的工具：
/// 参数为空时填入 defaultPresetArguments()，非空则原样保留；随后标记已初始化。
/// 用户清空参数后 argumentsInitialized 仍为 true，不会再次回填。
bool initializePresetArguments(ToolConfig *tool);

/// 自动发现候选根目录：环境变量 SVEDIT_EDA_DIR、可执行文件旁 ../eda 与 ../../eda。
QStringList edaDiscoveryRoots();

/// 在候选目录里查找 <root>/slang 与 <root>/verilator，返回已配置好路径的预设。
QVector<ToolConfig> discoverPresetTools();

/// Xcelium 常用输出的关键字模板；供设置页“填入 Xcelium 模板”使用。
QVector<KeywordRule> xceliumKeywordRules();
QString xceliumArgumentsTemplate();

/// VCS 常用输出的关键字模板；供设置页“填入 VCS 模板”使用。
QVector<KeywordRule> vcsKeywordRules();

QString slangExecutable(const QString &root);
QString verilatorExecutable(const QString &root);

} // namespace svedit::lint
