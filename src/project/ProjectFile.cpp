#include "project/ProjectFile.h"

#include "project/FileList.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QVector>

#include <algorithm>

namespace svedit::project {

namespace {

void appendUnique(QStringList *target, QSet<QString> *seen, const QStringList &values) {
	for (const QString &value : values) {
		if (value.isEmpty() || seen->contains(value))
			continue;
		seen->insert(value);
		target->append(value);
	}
}

/// UVM 的类主要分布在 uvm_home/src/**/*.svh；全部加入项目，既可阅读也可供符号索引。
QStringList discoverUvmSourceFiles(const QString &home) {
	QString root = QDir(home).filePath(QStringLiteral("src"));
	if (!QFileInfo(root).isDir())
		root = home;
	QStringList files;
	QDirIterator it(root, QDir::Files, QDirIterator::Subdirectories);
	while (it.hasNext()) {
		const QString path = QDir::cleanPath(it.next());
		const QString suffix = QFileInfo(path).suffix().toLower();
		if (suffix == QLatin1String("sv") || suffix == QLatin1String("svh"))
			files.append(path);
	}
	std::sort(files.begin(), files.end());
	return files;
}

} // namespace

EnvExpander::EnvExpander(QString projectDir, QMap<QString, QString> projectEnv)
	: m_projectDir(std::move(projectDir))
	, m_projectEnv(std::move(projectEnv)) {
}

void EnvExpander::pushScope(const QMap<QString, QString> &values) {
	// 空作用域也必须入栈：`svedit-env start` 可以下一行再定义变量，
	// 若这里跳过空 map，块内赋值会错误地写进外层作用域。
	m_scopes.append(values);
	m_cache.clear();
}

void EnvExpander::popScope() {
	if (m_scopes.isEmpty())
		return;
	m_scopes.removeLast();
	m_cache.clear();
}

void EnvExpander::setScopedValue(const QString &name, const QString &value) {
	if (name.isEmpty() || m_scopes.isEmpty())
		return;
	m_scopes.last().insert(name, value);
	m_cache.clear();
}

QString EnvExpander::lookup(const QString &name, bool *found) {
	*found = true;
	if (name == QLatin1String("PROJECT_DIR"))
		return m_projectDir;
	if (m_cache.contains(name))
		return m_cache.value(name);

	QString raw;
	bool inMap = false;
	for (int i = m_scopes.size() - 1; i >= 0; --i) {
		if (m_scopes.at(i).contains(name)) {
			raw = m_scopes.at(i).value(name);
			inMap = true;
			break;
		}
	}
	if (!inMap && m_projectEnv.contains(name)) {
		raw = m_projectEnv.value(name);
		inMap = true;
	}
	if (inMap) {
		if (m_resolving.contains(name)) {
			m_warnings.append(QStringLiteral("环境变量 %1 存在循环引用，已按空值处理").arg(name));
			*found = false;
			return QString();
		}
		m_resolving.insert(name);
		const QString value = expand(raw);
		m_resolving.remove(name);
		m_cache.insert(name, value);
		return value;
	}

	if (qEnvironmentVariableIsSet(name.toLocal8Bit().constData()))
		return QString::fromLocal8Bit(qgetenv(name.toLocal8Bit().constData()));
	*found = false;
	return QString();
}

QStringList EnvExpander::takeWarnings() {
	QStringList warnings;
	warnings.swap(m_warnings);
	return warnings;
}

QString EnvExpander::expand(const QString &text) {
	QString out;
	out.reserve(text.size());
	int i = 0;
	while (i < text.size()) {
		const QChar ch = text.at(i);
		if (ch != QLatin1Char('$')) {
			out.append(ch);
			++i;
			continue;
		}
		if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('$')) {
			out.append(QLatin1Char('$'));
			i += 2;
			continue;
		}
		if (i + 1 < text.size() && text.at(i + 1) == QLatin1Char('{')) {
			const int close = text.indexOf(QLatin1Char('}'), i + 2);
			if (close > i + 2) {
				const QString name = text.mid(i + 2, close - i - 2);
				bool found = false;
				const QString value = lookup(name, &found);
				if (found) {
					out.append(value);
				} else {
					m_warnings.append(QStringLiteral("未定义环境变量 ${%1}").arg(name));
					out.append(text.mid(i, close - i + 1));
				}
				i = close + 1;
				continue;
			}
		}
		if (i + 1 < text.size()
			&& (text.at(i + 1).isLetter() || text.at(i + 1) == QLatin1Char('_'))) {
			int end = i + 2;
			while (end < text.size()
				&& (text.at(end).isLetterOrNumber() || text.at(end) == QLatin1Char('_')))
				++end;
			const QString name = text.mid(i + 1, end - i - 1);
			bool found = false;
			const QString value = lookup(name, &found);
			if (found) {
				out.append(value);
			} else {
				m_warnings.append(QStringLiteral("未定义环境变量 $%1").arg(name));
				out.append(text.mid(i, end - i));
			}
			i = end;
			continue;
		}
		out.append(QLatin1Char('$'));
		++i;
	}
	return out;
}

QString unquote(QString value) {
	value = value.trimmed();
	if (value.size() >= 2) {
		const QChar first = value.front();
		const QChar last = value.back();
		if ((first == QLatin1Char('"') && last == QLatin1Char('"'))
			|| (first == QLatin1Char('\'') && last == QLatin1Char('\''))) {
			value = value.mid(1, value.size() - 2);
		}
	}
	return value;
}

QString stripProjectComment(const QString &line) {
	bool inQuotes = false;
	QChar quote;
	for (int i = 0; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		const QChar next = (i + 1 < line.size()) ? line.at(i + 1) : QChar();
		if (inQuotes) {
			if (ch == quote)
				inQuotes = false;
			continue;
		}
		if (ch == QLatin1Char('"') || ch == QLatin1Char('\'')) {
			inQuotes = true;
			quote = ch;
			continue;
		}
		if (ch == QLatin1Char('#'))
			return line.left(i);
		if (ch == QLatin1Char('/') && next == QLatin1Char('/'))
			return line.left(i);
	}
	return line;
}

QString resolvePath(const QString &path, const QString &base) {
	QString value = path.trimmed();
	if (value.isEmpty())
		return QString();
	if (value == QLatin1String("~"))
		value = QDir::homePath();
	else if (value.startsWith(QLatin1String("~/")))
		value = QDir::homePath() + value.mid(1);
	if (QDir::isAbsolutePath(value))
		return QDir::cleanPath(value);
	return QDir::cleanPath(QDir(base).absoluteFilePath(value));
}

QString projectFileCommentHeader() {
	return QStringLiteral(
		"# SVEdit 项目文件（EDA 文本格式）\n"
		"# 每行一个选项；空行忽略；# 或 // 后为注释。含空格、#、// 的值请用双引号括起。\n"
		"#\n"
		"# 可用选项：\n"
		"#   -name <名称>              项目名称（可选，默认取文件名）\n"
		"#   -base <目录>              相对路径的基准目录（默认项目文件所在目录）\n"
		"#   -workspace <目录>         文件树/工程搜索根目录（默认同 -base）\n"
		"#   -f <文件列表>             .f/.lst 文件列表，可重复\n"
		"#   -file <源文件>            显式源文件，可重复\n"
		"#   -include <目录>           头文件搜索目录，可重复\n"
		"#   -define <NAME[=VALUE]>    工程宏，可重复\n"
		"#   -env <NAME=VALUE>         项目级环境变量，供 $VAR / ${VAR} 展开\n"
		"#   -doubleClickDrive        默认双击信号追踪驱动\n"
		"#   -top <模块名>             顶层模块，可重复；留空自动识别\n"
		"#   -uvm_home <目录>          UVM 源码根目录（例如 uvm-1800.2-2020.3.2）\n"
		"#   -uvm                      加载 uvm_home/src 下的 .sv/.svh，供阅读与跳转\n"
		"#   -filelistBase <base|file> .f 条目相对 -base 或 .f 所在目录\n"
		"#\n"
		"# 示例：\n"
		"#   -name demo\n"
		"#   -base /work/project\n"
		"#   -workspace /work/project/rtl\n"
		"#   -f rtl/files.f\n"
		"#   -file rtl/top.sv\n"
		"#   -include rtl/include\n"
		"#   -define SIM=1\n"
		"#   -top top\n"
		"#   -uvm_home /opt/uvm-1800.2\n"
		"#   -uvm\n"
		"\n");
}

QMap<QString, QString> resolvedProjectEnvironment(const ProjectConfig &config)
{
	QMap<QString, QString> out;
	if (config.projectDir.isEmpty() && config.env.isEmpty())
		return out;
	EnvExpander expander(config.projectDir, config.env);
	for (auto it = config.env.constBegin(); it != config.env.constEnd(); ++it) {
		if (!it.key().trimmed().isEmpty())
			out.insert(it.key(), expander.expand(it.value()));
	}
	if (!config.projectDir.isEmpty())
		out.insert(QStringLiteral("PROJECT_DIR"), config.projectDir);
	return out;
}

ResolvedProject loadProject(const QString &path, QString *error, bool fileListConditionals) {
	ResolvedProject result;
	if (error)
		error->clear();

	const QFileInfo info(path);
	if (!info.isFile()) {
		if (error)
			*error = QStringLiteral("找不到项目文件：%1").arg(path);
		return result;
	}
	QFile file(info.absoluteFilePath());
	if (!file.open(QIODevice::ReadOnly)) {
		if (error)
			*error = QStringLiteral("无法读取项目文件：%1").arg(file.errorString());
		return result;
	}

	const QString configPath = info.absoluteFilePath();
	const QString text = QString::fromUtf8(file.readAll());
	QStringList logicalLines;
	QVector<int> logicalLineNumbers;
	QString pending;
	int pendingLine = 1;
	int physicalLine = 0;
	for (const QString &physical : text.split(QLatin1Char('\n'))) {
		++physicalLine;
		if (pending.isEmpty())
			pendingLine = physicalLine;
		pending.append(physical);
		QString trimmed = pending;
		while (trimmed.endsWith(QLatin1Char(' ')) || trimmed.endsWith(QLatin1Char('\t')))
			trimmed.chop(1);
		if (trimmed.endsWith(QLatin1Char('\\'))) {
			pending.chop(pending.size() - trimmed.size() + 1);
			pending.append(QLatin1Char(' '));
			continue;
		}
		logicalLines.append(pending);
		logicalLineNumbers.append(pendingLine);
		pending.clear();
	}
	if (!pending.isEmpty()) {
		logicalLines.append(pending);
		logicalLineNumbers.append(pendingLine);
	}

	struct Entry {
		QString option;
		QString value;
		int line = 0;
	};
	QVector<Entry> entries;
	for (int lineIndex = 0; lineIndex < logicalLines.size(); ++lineIndex) {
		const int sourceLine = logicalLineNumbers.value(lineIndex, 0);
		const QString line = stripProjectComment(logicalLines.at(lineIndex)).trimmed();
		if (line.isEmpty())
			continue;
		if (!line.startsWith(QLatin1Char('-'))) {
			// EDA 风格：不带选项的行就是显式源文件。
			entries.append({QStringLiteral("-file"), unquote(line), sourceLine});
			continue;
		}
		int split = 0;
		while (split < line.size() && !line.at(split).isSpace())
			++split;
		Entry entry;
		entry.option = line.left(split).toLower();
		entry.value = split < line.size() ? unquote(line.mid(split + 1).trimmed()) : QString();
		entry.line = sourceLine;
		entries.append(entry);
	}

	ProjectConfig config;
	config.filePath = configPath;
	config.projectDir = info.absolutePath();
	config.name = info.fileName();
	if (config.name.endsWith(QLatin1String(".svedit-project")))
		config.name.chop(QStringLiteral(".svedit-project").size());

	// 配置行告警统一带“文件:行：”，项目提示窗口才能定位并双击跳转。
	const auto configWarning = [&result, &configPath](int line, const QString &message) {
		result.warnings << (line > 0
			? QStringLiteral("%1:%2：%3").arg(configPath).arg(line).arg(message)
			: message);
	};

	// 环境变量声明先整体收集，保证 -base/-f 等可以引用文件后面定义的变量。
	for (const Entry &entry : entries) {
		if (entry.option != QLatin1String("-env"))
			continue;
		const int equal = entry.value.indexOf(QLatin1Char('='));
		if (equal <= 0) {
			configWarning(entry.line,
				QStringLiteral("-env 需要 NAME=VALUE：%1").arg(entry.value));
			continue;
		}
		const QString name = entry.value.left(equal).trimmed();
		const QString value = unquote(entry.value.mid(equal + 1).trimmed());
		if (name.isEmpty())
			configWarning(entry.line, QStringLiteral("-env 变量名为空，已忽略"));
		else
			config.env.insert(name, value);
	}

	EnvExpander expander(config.projectDir, config.env);
	// 展开过程中的未定义变量告警归到当前配置行；取走后不再落入无位置汇总。
	const auto expandValue = [&expander, &configWarning](const Entry &entry) {
		const QString value = expander.expand(entry.value);
		for (const QString &warning : expander.takeWarnings())
			configWarning(entry.line, warning);
		return value;
	};
	config.baseDir = config.projectDir;
	config.workspaceRoot = config.projectDir;
	bool workspaceSpecified = false;
	for (const Entry &entry : entries) {
		if (entry.option == QLatin1String("-name")) {
			config.name = expandValue(entry);
		} else if (entry.option == QLatin1String("-base") || entry.option == QLatin1String("-basedir")) {
			config.baseDir = resolvePath(expandValue(entry), config.projectDir);
		} else if (entry.option == QLatin1String("-workspace")
			|| entry.option == QLatin1String("-workspaceroot")) {
			config.workspaceRoot = resolvePath(expandValue(entry), config.projectDir);
			workspaceSpecified = true;
		} else if (entry.option == QLatin1String("-uvm_home")) {
			config.uvmHome = resolvePath(expandValue(entry), config.projectDir);
		} else if (entry.option == QLatin1String("-uvm")) {
			config.uvmEnabled = true;
		} else if (entry.option == QLatin1String("-filelistbase")) {
			if (entry.value.compare(QLatin1String("file"), Qt::CaseInsensitive) == 0)
				config.filelistRelativeToFile = true;
			else if (!entry.value.isEmpty() && entry.value.compare(QLatin1String("base"), Qt::CaseInsensitive) != 0
				&& entry.value.compare(QLatin1String("basedir"), Qt::CaseInsensitive) != 0
				&& entry.value.compare(QLatin1String("project"), Qt::CaseInsensitive) != 0)
				configWarning(entry.line,
					QStringLiteral("未知 -filelistBase=%1，按 baseDir 处理").arg(entry.value));
		}
	}
	if (config.baseDir.isEmpty() || !QFileInfo(config.baseDir).isDir()) {
		if (error)
			*error = QStringLiteral("项目 -base 不是目录：%1").arg(config.baseDir);
		return result;
	}
	if (!workspaceSpecified || config.workspaceRoot.isEmpty())
		config.workspaceRoot = config.baseDir;
	if (!QFileInfo(config.workspaceRoot).isDir())
		result.warnings << QStringLiteral("-workspace 不是目录，文件树将使用 baseDir：%1")
			.arg(config.workspaceRoot);

	QStringList uvmFiles;
	if (config.uvmEnabled) {
		if (config.uvmHome.isEmpty()) {
			result.warnings << QStringLiteral("-uvm 需要在项目中同时设置 -uvm_home");
		} else if (!QFileInfo(config.uvmHome).isDir()) {
			result.warnings << QStringLiteral("-uvm_home 不是目录：%1").arg(config.uvmHome);
		} else {
			uvmFiles = discoverUvmSourceFiles(config.uvmHome);
			if (uvmFiles.isEmpty())
				result.warnings << QStringLiteral("-uvm_home 下没有找到 .sv/.svh 源码：%1")
					.arg(config.uvmHome);
		}
	} else if (!config.uvmHome.isEmpty()) {
		result.warnings << QStringLiteral("已设置 -uvm_home 但未加 -uvm，UVM 源码未加载");
	}

	QHash<QString, int> fileListLines;
	for (const Entry &entry : entries) {
		if (entry.option == QLatin1String("-f") || entry.option == QLatin1String("-filelist")) {
			const QString resolved = resolvePath(expandValue(entry), config.projectDir);
			if (!resolved.isEmpty()) {
				config.filelists.append(resolved);
				if (!fileListLines.contains(resolved))
					fileListLines.insert(resolved, entry.line);
				FileListEntry top;
				top.kind = FileListEntryKind::FileList;
				top.path = resolved;
				top.line = std::max(0, entry.line - 1);
				top.order = config.entries.size();
				config.entries.append(top);
			}
		} else if (entry.option == QLatin1String("-file") || entry.option == QLatin1String("-src")) {
			const QString resolved = resolvePath(expandValue(entry), config.projectDir);
			if (!resolved.isEmpty()) {
				config.files.append(resolved);
				FileListEntry top;
				top.kind = FileListEntryKind::File;
				top.path = resolved;
				top.line = std::max(0, entry.line - 1);
				top.order = config.entries.size();
				config.entries.append(top);
			}
		} else if (entry.option == QLatin1String("-include") || entry.option == QLatin1String("-incdir")) {
			const QString resolved = resolvePath(expandValue(entry), config.projectDir);
			if (!resolved.isEmpty())
				config.includeDirs.append(resolved);
		} else if (entry.option == QLatin1String("-define")) {
			if (!entry.value.isEmpty())
				config.defines.append(entry.value);
		} else if (entry.option == QLatin1String("-doubleclickdrive")) {
			config.doubleClickDrive = true;
		} else if (entry.option == QLatin1String("-top")) {
			if (!entry.value.isEmpty())
				config.tops.append(entry.value);
		} else if (entry.option != QLatin1String("-name")
			&& entry.option != QLatin1String("-uvm")
			&& entry.option != QLatin1String("-uvm_home")
			&& entry.option != QLatin1String("-env")
			&& entry.option != QLatin1String("-base")
			&& entry.option != QLatin1String("-basedir")
			&& entry.option != QLatin1String("-workspace")
			&& entry.option != QLatin1String("-workspaceroot")
			&& entry.option != QLatin1String("-filelistbase")) {
			configWarning(entry.line, QStringLiteral("忽略未知项目选项：%1").arg(entry.option));
		}
	}

	if (config.files.isEmpty() && config.filelists.isEmpty() && uvmFiles.isEmpty()) {
		if (error)
			*error = QStringLiteral("项目没有 -f 文件列表、-file 源文件或可用的 -uvm 源码");
		return result;
	}

	result.config = config;
	QSet<QString> fileSeen;
	for (const QString &entry : config.files) {
		const QString resolved = resolvePath(entry, config.baseDir);
		if (!fileSeen.contains(resolved)) {
			fileSeen.insert(resolved);
			result.files.append(resolved);
		}
	}

	QSet<QString> includeSeen;
	QSet<QString> defineSeen;
	appendUnique(&result.includeDirs, &includeSeen, config.includeDirs);
	appendUnique(&result.defines, &defineSeen, config.defines);

	for (const QString &filelist : config.filelists) {
		if (!QFileInfo(filelist).isFile()) {
			configWarning(fileListLines.value(filelist, 0),
				QStringLiteral("找不到文件列表：%1").arg(filelist));
			continue;
		}
		FileListOptions options;
		options.evaluateConditionals = fileListConditionals;
		options.predefined = result.defines;
		const FileListResult parsed = parseFileList(filelist, config.baseDir,
			config.filelistRelativeToFile, expander, options);
		for (const QString &entry : parsed.files) {
			const QString resolved = resolvePath(entry, config.baseDir);
			if (resolved.isEmpty() || fileSeen.contains(resolved))
				continue;
			fileSeen.insert(resolved);
			result.files.append(resolved);
		}
		appendUnique(&result.includeDirs, &includeSeen, parsed.includeDirs);
		appendUnique(&result.defines, &defineSeen, parsed.defines);
		result.warnings.append(parsed.warnings);
		result.fileListEntries.append(parsed.entries);
	}
	for (const QString &uvmFile : uvmFiles) {
		result.uvmFiles.append(uvmFile);
		if (!fileSeen.contains(uvmFile)) {
			fileSeen.insert(uvmFile);
			result.files.append(uvmFile);
		}
	}

	// 正常路径下各次展开与文件列表解析已取走告警；这里只兜底处理残留。
	for (const QString &warning : expander.takeWarnings())
		configWarning(0, warning);
	for (const QString &entry : result.files) {
		if (!QFileInfo(entry).isFile())
			result.missingFiles.append(entry);
	}
	if (result.files.isEmpty()) {
		if (error)
			*error = QStringLiteral("项目/文件列表没有解析出任何源文件");
	}
	return result;
}

ResolvedProject loadFileListProject(const QString &fileListPath, const QString &baseDir,
	QString *error, bool fileListConditionals) {
	ResolvedProject result;
	if (error)
		error->clear();

	const QFileInfo info(fileListPath);
	if (!info.isFile()) {
		if (error)
			*error = QStringLiteral("找不到文件列表：%1").arg(fileListPath);
		return result;
	}
	const QString resolvedBase = resolvePath(baseDir.isEmpty() ? info.absolutePath() : baseDir,
		info.absolutePath());
	if (!QFileInfo(resolvedBase).isDir()) {
		if (error)
			*error = QStringLiteral("文件列表基准目录不存在：%1").arg(resolvedBase);
		return result;
	}

	ProjectConfig config;
	config.filePath = info.absoluteFilePath();
	config.projectDir = info.absolutePath();
	config.name = info.completeBaseName();
	config.baseDir = resolvedBase;
	config.workspaceRoot = info.absolutePath();
	config.filelistRelativeToFile = false;
	const auto suffix = info.suffix().toLower();
	config.doubleClickDrive = suffix == QStringLiteral("f") || suffix == QStringLiteral("lst");

	EnvExpander expander(config.projectDir, config.env);
	FileListOptions options;
	options.evaluateConditionals = fileListConditionals;
	const FileListResult parsed = parseFileList(config.filePath, config.baseDir, false, expander, options);
	config.filelists.append(config.filePath);
	{
		FileListEntry top;
		top.kind = FileListEntryKind::FileList;
		top.path = config.filePath;
		top.order = 0;
		config.entries.append(top);
	}
	result.config = config;
	result.fileListEntries = parsed.entries;
	QSet<QString> fileSeen;
	for (const QString &entry : parsed.files) {
		if (fileSeen.contains(entry))
			continue;
		fileSeen.insert(entry);
		result.files.append(entry);
	}
	QSet<QString> includeSeen;
	QSet<QString> defineSeen;
	appendUnique(&result.includeDirs, &includeSeen, parsed.includeDirs);
	appendUnique(&result.defines, &defineSeen, parsed.defines);
	result.warnings = parsed.warnings;
	for (const QString &warning : expander.takeWarnings())
		result.warnings.append(warning);
	for (const QString &entry : result.files) {
		if (!QFileInfo(entry).isFile())
			result.missingFiles.append(entry);
	}
	if (result.files.isEmpty() && error)
		*error = QStringLiteral("文件列表没有解析出任何源文件");
	return result;
}

} // namespace svedit::project
