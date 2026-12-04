#include "lint/LintTool.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QSet>

#include <algorithm>

namespace svedit::lint {

namespace {

QString severityKey(issues::Severity severity) {
	switch (severity) {
	case issues::Severity::Error:
		return QStringLiteral("error");
	case issues::Severity::Warning:
		return QStringLiteral("warning");
	case issues::Severity::Notice:
		return QStringLiteral("notice");
	case issues::Severity::Info:
		return QStringLiteral("info");
	}
	return QStringLiteral("error");
}

issues::Severity severityFromKey(const QString &key) {
	const QString lower = key.trimmed().toLower();
	if (lower == QLatin1String("warning"))
		return issues::Severity::Warning;
	if (lower == QLatin1String("notice"))
		return issues::Severity::Notice;
	if (lower == QLatin1String("info"))
		return issues::Severity::Info;
	return issues::Severity::Error;
}

QString findExecutable(const QStringList &candidates) {
	for (const QString &candidate : candidates) {
		const QFileInfo info(candidate);
		if (info.isFile() && info.isExecutable())
			return info.absoluteFilePath();
	}
	return QString();
}

QString canonicalCandidate(const QString &base, const QString &relative) {
	return QDir(base).absoluteFilePath(relative);
}

} // namespace

QString shellQuote(const QString &value) {
	QString escaped = value;
	escaped.replace(QLatin1Char('\''), QLatin1String("'\\''"));
	return QLatin1Char('\'') + escaped + QLatin1Char('\'');
}

QString shellQuoteList(const QStringList &values) {
	QStringList parts;
	parts.reserve(values.size());
	for (const QString &value : values)
		parts << shellQuote(value);
	return parts.join(QLatin1Char(' '));
}

QString shellProgram(const ToolConfig &tool) {
	const QString shell = tool.shell.trimmed();
	return shell.isEmpty() ? QStringLiteral("/bin/sh") : shell;
}

QString expandCommandPlaceholders(const QString &command, const ToolConfig &tool,
	const CommandContext &context, QString *error) {
	if (error)
		error->clear();
	QString result = command;
	if (result.contains(QStringLiteral("{tool}"))) {
		const QString executable = toolExecutable(tool);
		if (executable.isEmpty()) {
			if (error)
				*error = QStringLiteral("旧配置里 {tool} 对应的可执行文件不可用");
			return QString();
		}
		result.replace(QStringLiteral("{tool}"), shellQuote(executable));
	}
	result.replace(QStringLiteral("{filelist}"),
		shellQuote(QDir(context.tmpDir).filePath(QStringLiteral("lint_files.f"))));
	result.replace(QStringLiteral("{files}"), shellQuoteList(context.files));
	result.replace(QStringLiteral("{incdirs}"), shellQuoteList(context.includeDirs));
	result.replace(QStringLiteral("{defines}"), shellQuoteList(context.defines));
	result.replace(QStringLiteral("{top}"), shellQuote(context.top));
	result.replace(QStringLiteral("{projectdir}"), shellQuote(context.projectDir));
	result.replace(QStringLiteral("{tmpdir}"), shellQuote(context.tmpDir));
	return result;
}

QString resolveWorkingDirectory(const ToolConfig &tool, const CommandContext &context,
	QString *error) {
	if (error)
		error->clear();
	const QString base = context.projectDir.isEmpty()
		? QDir::currentPath() : context.projectDir;
	const QString configured = tool.kind == ToolKind::Custom
		? tool.workingDirectory.trimmed() : QString();
	if (configured.isEmpty())
		return QDir(base).absolutePath();
	QString resolved = configured;
	resolved.replace(QStringLiteral("{projectdir}"), base);
	resolved.replace(QStringLiteral("{tmpdir}"), context.tmpDir);
	if (resolved == QLatin1String("~"))
		resolved = QDir::homePath();
	else if (resolved.startsWith(QLatin1String("~/")))
		resolved = QDir::homePath() + resolved.mid(1);
	if (!QDir::isAbsolutePath(resolved))
		resolved = QDir(base).absoluteFilePath(resolved);
	resolved = QDir::cleanPath(resolved);
	if (!QFileInfo(resolved).isDir()) {
		if (error)
			*error = QStringLiteral("执行目录不存在：%1").arg(resolved);
		return QString();
	}
	return resolved;
}

QVector<PlaceholderEntry> commandPlaceholders() {
	return {
		{QStringLiteral("{files}"), QStringLiteral("工程 .v/.sv 文件列表（自动加引号）")},
		{QStringLiteral("{filelist}"), QStringLiteral("临时 .f 文件，适合 -f 参数")},
		{QStringLiteral("{incdirs}"), QStringLiteral("包含目录，每个都已转义")},
		{QStringLiteral("{defines}"), QStringLiteral("宏定义，每个都已转义")},
		{QStringLiteral("{top}"), QStringLiteral("工程配置里的顶层模块")},
		{QStringLiteral("{projectdir}"), QStringLiteral("工程目录（.svedit-project 所在处）")},
		{QStringLiteral("{tmpdir}"), QStringLiteral("本次运行专用的临时目录")},
	};
}

QString toolKindKey(ToolKind kind) {
	switch (kind) {
	case ToolKind::Slang:
		return QStringLiteral("slang");
	case ToolKind::Verilator:
		return QStringLiteral("verilator");
	case ToolKind::Custom:
		return QStringLiteral("custom");
	}
	return QStringLiteral("custom");
}

ToolKind toolKindFromKey(const QString &key, ToolKind fallback) {
	const QString lower = key.trimmed().toLower();
	if (lower == QLatin1String("slang"))
		return ToolKind::Slang;
	if (lower == QLatin1String("verilator"))
		return ToolKind::Verilator;
	if (lower == QLatin1String("custom"))
		return ToolKind::Custom;
	return fallback;
}

QString toolKindTitle(ToolKind kind) {
	switch (kind) {
	case ToolKind::Slang:
		return QStringLiteral("slang 预设");
	case ToolKind::Verilator:
		return QStringLiteral("Verilator 预设");
	case ToolKind::Custom:
		return QStringLiteral("自定义工具");
	}
	return QStringLiteral("自定义工具");
}

QJsonObject toolToJson(const ToolConfig &tool) {
	QJsonObject object;
	object.insert(QStringLiteral("id"), tool.id);
	object.insert(QStringLiteral("name"), tool.name);
	object.insert(QStringLiteral("kind"), toolKindKey(tool.kind));
	object.insert(QStringLiteral("path"), tool.path);
	object.insert(QStringLiteral("workingDirectory"), tool.workingDirectory);
	object.insert(QStringLiteral("arguments"), tool.arguments);
	object.insert(QStringLiteral("cleanupCommand"), tool.cleanupCommand);
	object.insert(QStringLiteral("shell"), tool.shell);
	object.insert(QStringLiteral("argumentsInitialized"), tool.argumentsInitialized);
	object.insert(QStringLiteral("preset"), tool.preset);
	QJsonArray keywords;
	for (const KeywordRule &rule : tool.keywords) {
		QJsonObject item;
		item.insert(QStringLiteral("pattern"), rule.pattern);
		item.insert(QStringLiteral("severity"), severityKey(rule.severity));
		keywords.append(item);
	}
	object.insert(QStringLiteral("keywords"), keywords);
	return object;
}

ToolConfig toolFromJson(const QJsonObject &object) {
	ToolConfig tool;
	tool.id = object.value(QStringLiteral("id")).toString();
	tool.name = object.value(QStringLiteral("name")).toString();
	tool.kind = toolKindFromKey(object.value(QStringLiteral("kind")).toString());
	tool.path = object.value(QStringLiteral("path")).toString();
	tool.workingDirectory = object.value(QStringLiteral("workingDirectory")).toString();
	tool.arguments = object.value(QStringLiteral("arguments")).toString();
	tool.cleanupCommand = object.value(QStringLiteral("cleanupCommand")).toString();
	tool.shell = object.value(QStringLiteral("shell")).toString();
	tool.argumentsInitialized = object.value(QStringLiteral("argumentsInitialized")).toBool(false);
	tool.preset = object.value(QStringLiteral("preset")).toBool(false);
	// 旧版自定义工具把可执行文件放在 path、命令里用 {tool} 引用。新版没有可执行文件
	// 字段，加载时把 {tool} 展开成带引号的绝对路径；空命令则还原为“可执行文件 + 文件列表”
	// 的旧运行方式。迁移后清空 path，避免同一个值在两处出现。
	if (tool.kind == ToolKind::Custom && !tool.path.trimmed().isEmpty()) {
		const QString legacyPath = tool.path.trimmed();
		if (tool.arguments.contains(QStringLiteral("{tool}"))) {
			tool.arguments.replace(QStringLiteral("{tool}"), shellQuote(legacyPath));
		} else if (tool.arguments.trimmed().isEmpty()) {
			tool.arguments = shellQuote(legacyPath) + QStringLiteral(" {files}");
		}
		tool.path.clear();
	}
	const QJsonArray keywords = object.value(QStringLiteral("keywords")).toArray();
	for (const QJsonValue &value : keywords) {
		const QJsonObject item = value.toObject();
		KeywordRule rule;
		rule.pattern = item.value(QStringLiteral("pattern")).toString();
		rule.severity = severityFromKey(item.value(QStringLiteral("severity")).toString());
		if (!rule.pattern.trimmed().isEmpty())
			tool.keywords.append(rule);
	}
	if (tool.id.isEmpty())
		tool.id = QStringLiteral("custom-") + toolKindKey(tool.kind) + QLatin1Char('-')
			+ QString::number(keywords.size());
	return tool;
}

QVector<KeywordRule> parseKeywordRules(const QString &text) {
	QVector<KeywordRule> rules;
	const QStringList lines = text.split(QLatin1Char('\n'));
	for (QString line : lines) {
		line = line.trimmed();
		if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
			continue;
		KeywordRule rule;
		const int bar = line.indexOf(QLatin1Char('|'));
		if (bar > 0) {
			const QString prefix = line.left(bar).trimmed().toLower();
			if (prefix == QLatin1String("error") || prefix == QLatin1String("warning")
				|| prefix == QLatin1String("notice") || prefix == QLatin1String("info")) {
				rule.severity = severityFromKey(prefix);
				line = line.mid(bar + 1).trimmed();
			}
		}
		if (line.isEmpty())
			continue;
		rule.pattern = line;
		rules.append(rule);
	}
	return rules;
}

QString keywordRulesText(const QVector<KeywordRule> &rules) {
	QStringList lines;
	for (const KeywordRule &rule : rules)
		lines << severityKey(rule.severity) + QLatin1Char('|') + rule.pattern;
	return lines.join(QLatin1Char('\n'));
}

QString slangExecutable(const QString &root) {
	const QFileInfo info(root);
	if (info.isFile() && info.isExecutable()
		&& (info.fileName() == QLatin1String("slang") || info.fileName().startsWith(
			QLatin1String("slang"))))
		return info.absoluteFilePath();
	return findExecutable({canonicalCandidate(root, QStringLiteral("bin/slang")),
		canonicalCandidate(root, QStringLiteral("slang"))});
}

QString verilatorExecutable(const QString &root) {
	const QFileInfo info(root);
	if (info.isFile() && info.isExecutable()
		&& (info.fileName() == QLatin1String("verilator")
			|| info.fileName() == QLatin1String("verilator_bin")))
		return info.absoluteFilePath();
	return findExecutable({canonicalCandidate(root, QStringLiteral("bin/verilator_bin")),
		canonicalCandidate(root, QStringLiteral("bin/verilator")),
		canonicalCandidate(root, QStringLiteral("verilator_bin")),
		canonicalCandidate(root, QStringLiteral("verilator"))});
}

QString toolExecutable(const ToolConfig &tool) {
	switch (tool.kind) {
	case ToolKind::Slang:
		return slangExecutable(tool.path);
	case ToolKind::Verilator:
		return verilatorExecutable(tool.path);
	case ToolKind::Custom: {
		const QFileInfo info(tool.path);
		return info.isFile() && info.isExecutable() ? info.absoluteFilePath() : QString();
	}
	}
	return QString();
}

bool toolAvailable(const ToolConfig &tool) {
	return !toolExecutable(tool).isEmpty();
}

QString defaultPresetArguments(ToolKind kind) {
	switch (kind) {
	case ToolKind::Slang:
		// slang 默认最多输出 64 条错误；放宽到 200，既保留上限又不至于被前几十条挡住。
		return QStringLiteral("--error-limit=200");
	case ToolKind::Verilator:
		// -Wall 会打开默认关闭的 EOFNEWLINE 风格警告；默认参数把它关掉，需要时可删。
		return QStringLiteral("-Wno-EOFNEWLINE");
	case ToolKind::Custom:
		return QString();
	}
	return QString();
}

bool initializePresetArguments(ToolConfig *tool) {
	if (!tool || tool->kind == ToolKind::Custom || tool->argumentsInitialized)
		return false;
	if (tool->arguments.trimmed().isEmpty())
		tool->arguments = defaultPresetArguments(tool->kind);
	tool->argumentsInitialized = true;
	return true;
}

QStringList edaDiscoveryRoots() {
	QStringList roots;
	const QString env = qEnvironmentVariable("SVEDIT_EDA_DIR").trimmed();
	if (!env.isEmpty())
		roots << env;
	const QDir app(QCoreApplication::applicationDirPath());
	roots << app.absoluteFilePath(QStringLiteral("../eda"));
	roots << app.absoluteFilePath(QStringLiteral("../../eda"));

	QStringList result;
	QSet<QString> seen;
	for (const QString &root : roots) {
		const QString canonical = QDir(root).absolutePath();
		if (seen.contains(canonical))
			continue;
		seen.insert(canonical);
		result << canonical;
	}
	return result;
}

QVector<ToolConfig> discoverPresetTools() {
	QVector<ToolConfig> tools;
	bool haveSlang = false;
	bool haveVerilator = false;
	for (const QString &root : edaDiscoveryRoots()) {
		if (!haveSlang) {
			const QString slangRoot = QDir(root).absoluteFilePath(QStringLiteral("slang"));
			if (!slangExecutable(slangRoot).isEmpty()) {
				ToolConfig tool;
				tool.id = QStringLiteral("slang");
				tool.name = QStringLiteral("slang");
				tool.kind = ToolKind::Slang;
				tool.path = slangRoot;
				tool.preset = true;
				initializePresetArguments(&tool);
				tools.append(tool);
				haveSlang = true;
			}
		}
		if (!haveVerilator) {
			const QString verilatorRoot = QDir(root).absoluteFilePath(QStringLiteral("verilator"));
			if (!verilatorExecutable(verilatorRoot).isEmpty()) {
				ToolConfig tool;
				tool.id = QStringLiteral("verilator");
				tool.name = QStringLiteral("Verilator");
				tool.kind = ToolKind::Verilator;
				tool.path = verilatorRoot;
				tool.preset = true;
				initializePresetArguments(&tool);
				tools.append(tool);
				haveVerilator = true;
			}
		}
	}
	return tools;
}

QVector<KeywordRule> xceliumKeywordRules() {
	return {
		{QStringLiteral("^\\s*xm(?:vlog|elab|sim):\\s*\\*[EF],([A-Z0-9_]+)\\s+"
			"\\((?<file>[^,]+),(?<line>\\d+)\\|(?<col>\\d+)\\):\\s*(?<message>.*)$"),
			issues::Severity::Error},
		{QStringLiteral("^\\s*xm(?:vlog|elab|sim):\\s*\\*W,([A-Z0-9_]+)\\s+"
			"\\((?<file>[^,]+),(?<line>\\d+)\\|(?<col>\\d+)\\):\\s*(?<message>.*)$"),
			issues::Severity::Warning},
		{QStringLiteral("^\\s*\\*[EF],\\s*(?:[A-Z0-9_]+:)?\\s*"
			"\\((?<file>[^,]+),(?<line>\\d+)\\|(?<col>\\d+)\\):\\s*(?<message>.*)$"),
			issues::Severity::Error},
		{QStringLiteral("^\\s*\\*W,\\s*(?:[A-Z0-9_]+:)?\\s*"
			"\\((?<file>[^,]+),(?<line>\\d+)\\|(?<col>\\d+)\\):\\s*(?<message>.*)$"),
			issues::Severity::Warning},
		{QStringLiteral("^\\s*UVM_(?:ERROR|FATAL)\\b.*$"), issues::Severity::Error},
		{QStringLiteral("^\\s*UVM_WARNING\\b.*$"), issues::Severity::Warning},
	};
}

QString xceliumArgumentsTemplate() {
	return QStringLiteral("{tool} -sv -f {filelist} -incdir {incdirs}");
}

QVector<KeywordRule> vcsKeywordRules() {
	const QString errorLocated = QStringLiteral(
		"^\\s*Error-\\[[A-Z0-9_]+\\]\\s+(?<file>.+?)"
		"(?:,\\s*line\\s+|,\\s*|:\\s+|\\s+)(?<line>\\d+)(?::(?<col>\\d+))?"
		"(?::\\s*|\\s+)(?<message>.*)$");
	QString warningLocated = errorLocated;
	warningLocated.replace(QStringLiteral("Error-"), QStringLiteral("Warning-"));
	QString errorBang = errorLocated;
	errorBang.replace(QStringLiteral("Error-\\[[A-Z0-9_]+\\]"), QStringLiteral("Error!"));
	QString warningBang = warningLocated;
	warningBang.replace(QStringLiteral("Warning-\\[[A-Z0-9_]+\\]"), QStringLiteral("Warning!"));
	return {
		{errorLocated, issues::Severity::Error},
		{warningLocated, issues::Severity::Warning},
		{errorBang, issues::Severity::Error},
		{warningBang, issues::Severity::Warning},
		{QStringLiteral("^\\s*Error:\\s*(?<file>.+?):(?<line>\\d+)"
			"(?::(?<col>\\d+))?:\\s*(?<message>.*)$"), issues::Severity::Error},
		{QStringLiteral("^\\s*Warning:\\s*(?<file>.+?):(?<line>\\d+)"
			"(?::(?<col>\\d+))?:\\s*(?<message>.*)$"), issues::Severity::Warning},
		{QStringLiteral("^\\s*UVM_(?:ERROR|FATAL)\\b.*$"), issues::Severity::Error},
		{QStringLiteral("^\\s*UVM_WARNING\\b.*$"), issues::Severity::Warning},
	};
}

} // namespace svedit::lint
