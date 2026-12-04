#include "project/ProjectIndex.h"

#include "hdl/HdlSymbols.h"
#include "hdl/Preprocessor.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>
#include <atomic>
#include <thread>

namespace svedit::project {

namespace {

constexpr int kMaxHierarchyNodes = 20000;
constexpr int kMaxHierarchyDepth = 64;
constexpr int kMaxIncludeDepth = 8;
constexpr int kMaxIndexedFiles = 4000;
constexpr qint64 kMaxSourceBytes = 8 * 1024 * 1024;
constexpr int kMaxMacroChain = 4;

/// 单文件读取与预处理（并行安全）：只求宏和影子，不建结构。
/// 主编译流必须按 .f 顺序串行调用它才能让宏向后传递；结构解析可以另起线程。
struct ProjectFileParse {
	bool readable = false;
	bool tooLarge = false;
	bool missing = false;
	QString readError;
	hdl::PreprocessResult pre;
	hdl::HdlDocument document;
};

ProjectFileParse preprocessProjectFile(const QString &file,
	const hdl::PreprocessOptions &baseOptions, const QStringList &includeDirs) {
	ProjectFileParse out;
	if (!QFileInfo(file).isFile()) {
		out.missing = true;
		return out;
	}
	QFile input(file);
	if (!input.open(QIODevice::ReadOnly)) {
		out.readError = input.errorString();
		return out;
	}
	const QByteArray data = input.readAll();
	if (data.size() > kMaxSourceBytes) {
		out.tooLarge = true;
		return out;
	}
	out.readable = true;
	hdl::PreprocessOptions options = baseOptions;
	options.file = file;
	options.includeDirs = includeDirs;
	options.followIncludes = true;
	out.pre = hdl::preprocess(QString::fromUtf8(data), options);
	return out;
}

/// 读文件 → 预处理 → parseHdl（include 文件独立建结构时用）。
ProjectFileParse parseProjectFile(const QString &file,
	const hdl::PreprocessOptions &baseOptions, const QStringList &includeDirs) {
	ProjectFileParse out = preprocessProjectFile(file, baseOptions, includeDirs);
	if (out.readable)
		out.document = hdl::parseHdl(out.pre.shadow);
	return out;
}

bool isPlainIdentifier(const QString &text) {
	if (text.isEmpty())
		return false;
	const QChar first = text.at(0);
	if (!(first.isLetter() || first == QLatin1Char('_') || first == QLatin1Char('$')))
		return false;
	for (int i = 1; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (!(ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$')))
			return false;
	}
	return true;
}

/// 宏体是否就是「一个标识符」（可再带一层反引号）；是则返回它，否则返回空。
/// 带位宽、拼接、参数表的都不当作模块别名，宁可不展开也不伪造结构。
QString macroIdentifierValue(const QVector<ProjectIndex::MacroDefinition> &defs) {
	for (const ProjectIndex::MacroDefinition &macro : defs) {
		if (macro.functionLike)
			continue;
		QString value = macro.value.trimmed();
		if (value.startsWith(QLatin1Char('`')))
			value = value.mid(1);
		if (isPlainIdentifier(value))
			return value;
	}
	return QString();
}

QString canonicalPath(const QString &path) {
	const QString canonical = QFileInfo(path).canonicalFilePath();
	return canonical.isEmpty() ? QFileInfo(path).absoluteFilePath() : canonical;
}

/// 条件编译宏注入（编辑器与索引同源）：在项目 -define 初值之上，注入索引里任何文件定义过的宏。
/// 项目 -define 优先（已含的名字跳过）；本文件自定义的宏不提前注入，留给预处理按源码顺序生效，
/// 否则 `ifndef GUARD / `define GUARD 的自守护会在 define 行之前就被判为已定义而整段淡显。
QMap<QString, QString> injectSourceMacros(QMap<QString, QString> predefined,
	const QMap<QString, QString> &sourceValues,
	const QHash<QString, QVector<ProjectIndex::MacroDefinition>> &macroDefs,
	const QString &file) {
	const QString target = canonicalPath(file);
	for (auto it = sourceValues.constBegin(); it != sourceValues.constEnd(); ++it) {
		if (predefined.contains(it.key()))
			continue;
		bool ownFile = false;
		const auto defIt = macroDefs.constFind(it.key());
		if (defIt != macroDefs.constEnd()) {
			for (const ProjectIndex::MacroDefinition &def : defIt.value()) {
				if (!def.file.isEmpty() && canonicalPath(def.file) == target) {
					ownFile = true;
					break;
				}
			}
		}
		if (ownFile)
			continue;
		predefined.insert(it.key(), it.value());
	}
	return predefined;
}

bool isHierarchyUnit(const QString &kind) {
	return kind == QLatin1String("module") || kind == QLatin1String("interface")
		|| kind == QLatin1String("program");
}

int subtreeSize(const HierarchyNode &node) {
	int size = 1;
	for (const HierarchyNode &child : node.children)
		size += subtreeSize(child);
	return size;
}

} // namespace

void ProjectIndex::clear() {
	m_units.clear();
	m_implicitNets.clear();
	m_indexedFiles.clear();
	m_includedFileCount = 0;
	m_definitions.clear();
	m_macros.clear();
	m_macroValues.clear();
	m_moduleAliases.clear();
	m_portDirections.clear();
	m_moduleOrder.clear();
	m_roots.clear();
	m_warnings.clear();
	m_warningDetails.clear();
	m_fileCount = 0;
	m_missingCount = 0;
	m_parsedFileCount = 0;
	m_instanceCount = 0;
	m_unresolvedCount = 0;
	m_duplicateCount = 0;
	m_truncated = false;
}

QStringList ProjectIndex::moduleNames() const {
	QStringList names = m_definitions.keys();
	names.sort(Qt::CaseInsensitive);
	return names;
}

QStringList ProjectIndex::macroNames() const {
	QStringList names = m_macros.keys();
	names.sort(Qt::CaseInsensitive);
	return names;
}

void ProjectIndex::addDefinition(const QString &name, const Definition &definition) {
	if (!m_definitions.contains(name))
		m_moduleOrder.append(name);
	m_definitions[name].append(definition);
}

void ProjectIndex::addWarning(const QString &message, const QString &file, int line,
	const QString &origin, const QString &code) {
	Warning warning;
	warning.message = message;
	warning.file = file;
	warning.line = line;
	warning.origin = origin;
	warning.code = code;
	m_warnings.append(message);
	m_warningDetails.append(warning);
}

bool ProjectIndex::build(const ResolvedProject &project, bool evaluateConditionals,
	const ProgressCallback &progress, int threads, QHash<QString, QString> *fileShadows) {
	clear();
	m_fileCount = project.files.size();
	m_missingCount = project.missingFiles.size();
	for (const QString &warning : project.warnings)
		addWarning(warning);
	const int baseWarningCount = m_warnings.size();

	// 单遍解析：显式文件按 .f 顺序连成一条编译流，前面文件（含其 include 链）的
	// `define 向后传给后面的文件；后面的定义不回溯，与仿真器编译顺序一致。
	if (!runParsePass(project, evaluateConditionals, progress, threads, fileShadows,
		baseWarningCount))
		return false;

	for (const QString &name : m_moduleOrder) {
		const QVector<Definition> defs = m_definitions.value(name);
		if (defs.size() <= 1)
			continue;
		m_duplicateCount += defs.size() - 1;
		QStringList locations;
		for (const Definition &definition : defs)
			locations << QStringLiteral("%1:%2").arg(QFileInfo(definition.file).fileName())
				.arg(definition.line + 1);
		addWarning(QStringLiteral("模块 %1 重复定义 %2 次：%3；层次树使用第一个")
			.arg(name).arg(defs.size()).arg(locations.join(QStringLiteral(", "))),
			defs.first().file, defs.first().line);
	}

	buildModuleAliases();

	QSet<QString> instantiated;
	for (const ParsedUnit &parsed : m_units) {
		for (const hdl::HdlInstance &instance : parsed.unit.instances)
			instantiated.insert(resolvedModuleName(instance.moduleName));
	}

	QStringList topNames = project.config.tops;
	if (topNames.isEmpty()) {
		for (const QString &name : m_moduleOrder) {
			if (!instantiated.contains(name))
				topNames.append(name);
		}
		if (topNames.isEmpty() && !m_moduleOrder.isEmpty()) {
			addWarning(QStringLiteral("没有自动识别出顶层模块（可能全部被实例化或存在环），按全部模块展开"));
			topNames = m_moduleOrder;
		}
	}

	if (progress
		&& !progress(QStringLiteral("正在构建模块层次…"), m_indexedFiles.size(), m_indexedFiles.size()))
		return false;

	int nodeCount = 0;
	for (const QString &top : topNames) {
		QStringList stack;
		m_roots.append(buildNode(top, QString(), QString(), -1, false, false, stack, 0, &nodeCount));
	}
	if (project.config.tops.isEmpty() && m_roots.size() > 1) {
		// 未显式指定 tops 时，把实例规模最大的根排在前面：直接打开 .f 时优先展示主设计，
		// 未使用的库模块仍然保留为独立根，不静默丢弃。
		std::stable_sort(m_roots.begin(), m_roots.end(),
			[](const HierarchyNode &a, const HierarchyNode &b) {
				return subtreeSize(a) > subtreeSize(b);
			});
		QStringList names;
		for (const HierarchyNode &root : m_roots)
			names << root.moduleName;
		addWarning(QStringLiteral("未设置 tops，自动识别出 %1 个顶层：%2")
			.arg(m_roots.size()).arg(names.join(QStringLiteral(", "))));
	}
	if (m_truncated)
		addWarning(QStringLiteral("层次节点超过 %1 个，已截断；请为大工程设置 tops")
			.arg(kMaxHierarchyNodes));
	return true;
}

bool ProjectIndex::runParsePass(const ResolvedProject &project, bool evaluateConditionals,
	const ProgressCallback &progress, int threads, QHash<QString, QString> *fileShadows,
	int baseWarningCount) {
	// 重置解析态；层次/别名/重复计数留给 build 收尾后一次性算。告警截断到项目级告警之后。
	m_units.clear();
	m_implicitNets.clear();
	m_indexedFiles.clear();
	m_includeChildren.clear();
	m_includedFileCount = 0;
	m_definitions.clear();
	m_macros.clear();
	m_macroValues.clear();
	m_portDirections.clear();
	m_enumMembers.clear();
	m_enumSeen.clear();
	m_moduleOrder.clear();
	m_parsedFileCount = 0;
	while (m_warnings.size() > baseWarningCount)
		m_warnings.removeLast();
	while (m_warningDetails.size() > baseWarningCount)
		m_warningDetails.removeLast();
	if (fileShadows)
		fileShadows->clear();

	QSet<QString> missing;
	for (const QString &path : project.missingFiles)
		missing.insert(path);
	// 父文件的预处理结果会递归带出 include 子文件诊断；子文件随后还会单独解析，
	// 用真实归属位置去重，避免同一个问题在项目面板出现两次。
	QSet<QString> addedPreprocessWarnings;

	struct PendingFile {
		QString path;
		int depth = 0;
		bool explicitFile = false;
	};
	// 显式文件按 .f 顺序构成主编译流；include 文件不属于这条流，等主流程收尾后
	// 再单独建结构——它们的符号仍要进索引，但不参与「向后传宏」。
	QVector<QString> explicitFiles;
	QVector<PendingFile> pendingIncludes;
	QSet<QString> seen;
	for (const QString &file : project.files) {
		const QString key = canonicalPath(file);
		if (seen.contains(key))
			continue;
		seen.insert(key);
		explicitFiles.append(file);
	}

	hdl::PreprocessOptions preprocessOptions;
	preprocessOptions.predefined = hdl::projectMacros(project.defines);
	preprocessOptions.evaluate = evaluateConditionals;
	const QMap<QString, QString> projectMacroValues = preprocessOptions.predefined;
	// 编译流宏表：初值只有项目 -define，每解析完一个显式文件就换成它的 finalMacros。
	QMap<QString, QString> carriedMacros = projectMacroValues;

	if (progress
		&& !progress(QStringLiteral("正在读取项目源文件列表…"), 0,
			explicitFiles.size()))
		return false;

	const auto queueIncludes = [&](const QString &file, int depth,
			const hdl::PreprocessResult &pre) {
		if (depth >= kMaxIncludeDepth)
			return;
		for (const QString &included : pre.includedFiles) {
			const QString key = canonicalPath(included);
			if (seen.contains(key))
				continue;
			if (explicitFiles.size() + pendingIncludes.size() >= kMaxIndexedFiles) {
				addWarning(QStringLiteral("include 文件超过 %1 个，已停止继续索引")
					.arg(kMaxIndexedFiles));
				break;
			}
			seen.insert(key);
			pendingIncludes.append({included, depth + 1, false});
		}
	};

	// 归并一个已解析文件：只碰索引状态，与解析线程分离，保证结果按队列顺序落地。
	const auto mergeParsed = [&](const QString &file, int depth, bool explicitFile,
			const ProjectFileParse &parsed) {
		if (parsed.missing) {
			if (explicitFile && !missing.contains(file))
				addWarning(QStringLiteral("找不到源文件：%1").arg(file), file);
			return;
		}
		if (!parsed.readable) {
			if (parsed.tooLarge) {
				addWarning(QStringLiteral("源文件超过 %1 MiB，已跳过层次解析：%2")
					.arg(kMaxSourceBytes / (1024 * 1024)).arg(file), file);
			} else {
				addWarning(QStringLiteral("无法读取源文件 %1：%2")
					.arg(file, parsed.readError), file);
			}
			return;
		}
		++m_parsedFileCount;
		if (!explicitFile)
			++m_includedFileCount;
		m_indexedFiles.append(file);
		const hdl::PreprocessResult &pre = parsed.pre;
		// 影子可以留给 UvmIndex 复用（省它一遍预处理）；用不用由调用方决定。
		if (fileShadows)
			fileShadows->insert(file, pre.shadow);
		// 记录「本文件直接 include 了谁」：用本文件的 include 指令（只含激活分支）解析，
		// 不用递归的 pre.includedFiles（那会把孙代也拉平）。
		for (const hdl::IncludeDirective &include : pre.includes) {
			const QString resolved = hdl::resolveIncludePath(include, file,
				project.includeDirs);
			if (resolved.isEmpty())
				continue;
			QVector<IncludeEdge> &children = m_includeChildren[QFileInfo(file).absoluteFilePath()];
			const QString child = QFileInfo(resolved).absoluteFilePath();
			bool seenChild = false;
			for (const IncludeEdge &edge : children) {
				if (edge.path == child) {
					seenChild = true;
					break;
				}
			}
			if (!seenChild)
				children.append({child, std::max(0, include.line)});
		}
		for (const hdl::PreprocessDiagnostic &diagnostic : pre.diagnostics) {
			const QString ownerFile = diagnostic.file.isEmpty() ? file : diagnostic.file;
			const QString key = canonicalPath(ownerFile) + QStringLiteral(":%1:%2")
				.arg(diagnostic.line).arg(diagnostic.message);
			if (addedPreprocessWarnings.contains(key))
				continue;
			addedPreprocessWarnings.insert(key);
			addWarning(QStringLiteral("%1: 第 %2 行：%3")
				.arg(QFileInfo(ownerFile).fileName()).arg(diagnostic.line + 1)
				.arg(diagnostic.message),
				ownerFile, diagnostic.line, QStringLiteral("preprocess"), diagnostic.code);
		}
		for (const hdl::MacroDecl &decl : pre.defines) {
			MacroDefinition macro;
			macro.name = decl.name;
			macro.parameters = decl.parameters;
			macro.value = decl.value;
			macro.file = file;
			macro.line = decl.line;
			macro.functionLike = decl.functionLike;
			m_macros[macro.name].append(macro);
		}
		const hdl::HdlDocument &document = parsed.document;
		for (const hdl::HdlDiagnostic &diagnostic : document.diagnostics) {
			addWarning(QStringLiteral("%1: %2").arg(QFileInfo(file).fileName(),
				diagnostic.message), file, diagnostic.line, QStringLiteral("hdl"),
				diagnostic.code);
		}
		for (const hdl::HdlUnit &unit : document.units) {
			// 枚举元素跨 package/module 收集（含 package，不止层次单元），供补全使用。
			for (const QString &member : unit.enumMembers) {
				if (!m_enumSeen.contains(member)) {
					m_enumSeen.insert(member);
					m_enumMembers.append(member);
				}
			}
			// 隐式线网与编辑器同一判定；这里为全项目文件各留一份，
			// 打开中的文档再由编辑器用未保存文本覆盖。
			for (const hdl::HdlImplicitNet &net : hdl::findImplicitNets(unit, document))
				m_implicitNets.append({file, net});
			if (!isHierarchyUnit(unit.kind))
				continue;
			Definition definition;
			definition.file = file;
			definition.line = unit.line;
			definition.endLine = unit.endLine;
			definition.unitIndex = m_units.size();
			m_units.append({file, unit});
			addDefinition(unit.name, definition);
			if (!m_portDirections.contains(unit.name)) {
				QHash<QString, QString> ports;
				for (const hdl::HdlPort &port : unit.ports) {
					if (!port.name.isEmpty() && !port.direction.isEmpty())
						ports.insert(port.name, port.direction);
				}
				m_portDirections.insert(unit.name, ports);
			}
		}
		queueIncludes(file, depth, pre);
	};

	const int threadCount = std::max(1, threads);
	const int chunkSize = std::max(16, threadCount * 4);

	// 主流程（显式文件）：预处理必须串行——宏按 .f 顺序向后传，后面的文件才能看到前面的
	// `define；文档结构只依赖本文件的影子文本，仍按块并行，归并按块内顺序，结果与串行一致。
	int done = 0;
	while (done < explicitFiles.size()) {
		const int count = std::min(chunkSize,
			static_cast<int>(explicitFiles.size()) - done);
		if (threadCount <= 1) {
			// 串行路径保持逐文件上报：关闭「解析加速」时进度与取消粒度和原来一致。
			for (int i = 0; i < count; ++i) {
				const QString &file = explicitFiles.at(done + i);
				if (progress
					&& !progress(QStringLiteral("正在分析 RTL：%1")
						.arg(QFileInfo(file).fileName()), done + i, explicitFiles.size()))
					return false;
				hdl::PreprocessOptions options = preprocessOptions;
				options.predefined = carriedMacros;
				const ProjectFileParse parsed = parseProjectFile(file, options,
					project.includeDirs);
				if (parsed.readable) {
					carriedMacros = parsed.pre.finalMacros;
					// 项目 -define 优先：源文件里的同名 define/undef 不改变工程配置。
					for (auto it = projectMacroValues.constBegin();
						it != projectMacroValues.constEnd(); ++it)
						carriedMacros.insert(it.key(), it.value());
				}
				mergeParsed(file, 0, true, parsed);
			}
		} else {
			if (progress
				&& !progress(QStringLiteral("正在分析 RTL：%1")
					.arg(QFileInfo(explicitFiles.at(done)).fileName()),
					done, explicitFiles.size()))
				return false;
			QVector<ProjectFileParse> pres(count);
			for (int i = 0; i < count; ++i) {
				const QString &file = explicitFiles.at(done + i);
				hdl::PreprocessOptions options = preprocessOptions;
				options.predefined = carriedMacros;
				pres[i] = preprocessProjectFile(file, options, project.includeDirs);
				if (pres[i].readable) {
					carriedMacros = pres[i].pre.finalMacros;
					for (auto it = projectMacroValues.constBegin();
						it != projectMacroValues.constEnd(); ++it)
						carriedMacros.insert(it.key(), it.value());
				}
			}
			std::atomic<int> next{0};
			const int workers = std::min(threadCount, count);
			std::vector<std::thread> pool;
			pool.reserve(workers);
			for (int worker = 0; worker < workers; ++worker) {
				pool.emplace_back([&] {
					for (;;) {
						const int index = next.fetch_add(1);
						if (index >= count)
							return;
						if (pres[index].readable)
							pres[index].document = hdl::parseHdl(pres[index].pre.shadow);
					}
				});
			}
			for (std::thread &thread : pool)
				thread.join();
			for (int i = 0; i < count; ++i)
				mergeParsed(explicitFiles.at(done + i), 0, true, pres.at(i));
		}
		done += count;
	}

	// include 文件不在 .f 编译流里：用主流程收尾时的宏表独立重建结构，按发现顺序
	// 分块并行（块间顺序归并），块内新发现的 include 追加到同一队列尾部。
	if (!pendingIncludes.isEmpty()) {
		hdl::PreprocessOptions includeOptions = preprocessOptions;
		includeOptions.predefined = carriedMacros;
		int includeDone = 0;
		while (includeDone < pendingIncludes.size()) {
			const int count = std::min(chunkSize,
				static_cast<int>(pendingIncludes.size()) - includeDone);
			if (progress
				&& !progress(QStringLiteral("正在分析 include 文件：%1")
					.arg(QFileInfo(pendingIncludes.at(includeDone).path).fileName()),
					includeDone, pendingIncludes.size()))
				return false;
			QVector<ProjectFileParse> results(count);
			if (threadCount <= 1) {
				for (int i = 0; i < count; ++i)
					results[i] = parseProjectFile(pendingIncludes.at(includeDone + i).path,
						includeOptions, project.includeDirs);
			} else {
				std::atomic<int> next{0};
				const int workers = std::min(threadCount, count);
				std::vector<std::thread> pool;
				pool.reserve(workers);
				for (int worker = 0; worker < workers; ++worker) {
					pool.emplace_back([&] {
						for (;;) {
							const int index = next.fetch_add(1);
							if (index >= count)
								return;
							results[index] = parseProjectFile(
								pendingIncludes.at(includeDone + index).path,
								includeOptions, project.includeDirs);
						}
					});
				}
				for (std::thread &thread : pool)
					thread.join();
			}
			for (int i = 0; i < count; ++i) {
				const PendingFile &entry = pendingIncludes.at(includeDone + i);
				mergeParsed(entry.path, entry.depth, entry.explicitFile, results.at(i));
			}
			includeDone += count;
		}
	}

	if (progress
		&& !progress(QStringLiteral("正在整理模块与宏定义…"),
			explicitFiles.size() + pendingIncludes.size(),
			explicitFiles.size() + pendingIncludes.size()))
		return false;

	// +define+/ -define 只提供值，不指向源码位置；同名源码定义优先展示。
	for (const QString &define : project.defines) {
		const int eq = define.indexOf(QLatin1Char('='));
		const QString name = (eq < 0 ? define : define.left(eq)).trimmed();
		if (name.isEmpty())
			continue;
		MacroDefinition macro;
		macro.name = name;
		macro.value = eq < 0 ? QString() : define.mid(eq + 1).trimmed();
		m_macros[name].append(macro);
	}

	// 条件编译与「跳转到定义」共用这份表：同名优先源码定义，值只用于展示与宏名展开。
	m_macroValues.clear();
	for (auto it = m_macros.constBegin(); it != m_macros.constEnd(); ++it) {
		if (it.value().isEmpty())
			continue;
		QString value = it.value().first().value;
		for (const MacroDefinition &definition : it.value()) {
			if (!definition.file.isEmpty()) {
				value = definition.value;
				break;
			}
		}
		m_macroValues.insert(it.key(), value);
	}
	return true;
}

void ProjectIndex::buildModuleAliases() {
	m_moduleAliases.clear();
	// 名字顺序固定，避免同一宏名有多个候选时结果随进程漂移。
	QStringList names = m_macros.keys();
	names.sort();
	for (const QString &name : names) {
		if (m_definitions.contains(name))
			continue; // 宏名本身就是模块名时按字面走，不抢真模块
		QString value = macroIdentifierValue(m_macros.value(name));
		if (value.isEmpty())
			continue;
		for (int hop = 0; hop < kMaxMacroChain; ++hop) {
			if (m_definitions.contains(value) || value == name)
				break;
			const QString next = macroIdentifierValue(m_macros.value(value));
			if (next.isEmpty() || next == value) {
				value.clear();
				break;
			}
			value = next;
		}
		if (!value.isEmpty() && m_definitions.contains(value))
			m_moduleAliases.insert(name, value);
	}
}

QString ProjectIndex::resolvedModuleName(const QString &name) const {
	return m_moduleAliases.value(name, name);
}

bool ProjectIndex::macroDefinedInFile(const QString &name, const QString &file) const {
	const QString target = canonicalPath(file);
	const auto it = m_macros.constFind(name);
	if (it == m_macros.constEnd())
		return false;
	for (const MacroDefinition &definition : it.value()) {
		if (!definition.file.isEmpty() && canonicalPath(definition.file) == target)
			return true;
	}
	return false;
}

QMap<QString, QString> ProjectIndex::inheritInto(QMap<QString, QString> base,
	const QString &file) const {
	return injectSourceMacros(std::move(base), m_macroValues, m_macros, file);
}

QMap<QString, QString> ProjectIndex::conditionalPredefined(const QStringList &projectDefines,
	const QString &file) const {
	return inheritInto(hdl::projectMacros(projectDefines), file);
}

HierarchyNode ProjectIndex::buildNode(const QString &moduleName, const QString &instanceName,
	const QString &instanceFile, int instanceLine, bool inGenerate, bool arrayed,
	QStringList &stack, int depth, int *nodeCount) {
	HierarchyNode node;
	node.instanceName = instanceName;
	node.moduleName = moduleName;
	node.instanceFile = instanceFile;
	node.instanceLine = instanceLine;
	node.inGenerate = inGenerate;
	node.arrayed = arrayed;
	// 实例位置写的可能是 `define 宏：树里保留原样显示，查表一律用展开后的模块名。
	const QString canonical = resolvedModuleName(moduleName);
	if (canonical != moduleName)
		node.resolvedModule = canonical;

	if (!instanceName.isEmpty())
		++m_instanceCount;

	if (*nodeCount >= kMaxHierarchyNodes) {
		m_truncated = true;
		node.note = QStringLiteral("层次节点数达到上限，已停止展开");
		return node;
	}
	++(*nodeCount);

	const QVector<Definition> defs = m_definitions.value(canonical);
	if (defs.isEmpty()) {
		node.unresolved = true;
		// 字面名其实是宏、且宏值也不在工程里时，把展开名一起写出来，便于直接去文件列表里找。
		QString suffix;
		if (canonical == moduleName) {
			const QString hint = macroIdentifierValue(m_macros.value(moduleName));
			if (!hint.isEmpty() && hint != moduleName)
				suffix = QStringLiteral("（宏展开为 %1）").arg(hint);
		}
		const QString message = QStringLiteral("未找到模块 %1 的定义%2").arg(moduleName, suffix);
		node.note = message;
		auto existing = std::find_if(m_warningDetails.begin(), m_warningDetails.end(),
			[&message](const Warning &entry) { return entry.message == message; });
		if (existing == m_warningDetails.end()) {
			addWarning(message, instanceFile, instanceLine);
		} else if (existing->file.isEmpty() && !instanceFile.isEmpty()) {
			existing->file = instanceFile;
			existing->line = instanceLine;
		}
		++m_unresolvedCount;
		return node;
	}

	const Definition definition = defs.first();
	node.definitionFile = definition.file;
	node.definitionLine = definition.line;
	node.definitionEndLine = definition.endLine;
	if (defs.size() > 1) {
		node.duplicateDefinition = true;
		node.note = QStringLiteral("重复定义 %1 处，使用 %2:%3")
			.arg(defs.size()).arg(QFileInfo(definition.file).fileName()).arg(definition.line + 1);
	}

	if (stack.contains(canonical)) {
		node.cycle = true;
		node.note = QStringLiteral("实例关系出现环，已停止展开");
		return node;
	}
	if (depth >= kMaxHierarchyDepth) {
		node.note = QStringLiteral("层次超过 %1 层，已停止展开").arg(kMaxHierarchyDepth);
		return node;
	}
	if (definition.unitIndex < 0 || definition.unitIndex >= m_units.size())
		return node;

	stack.append(canonical);
	const hdl::HdlUnit &unit = m_units.at(definition.unitIndex).unit;
	for (const hdl::HdlInstance &instance : unit.instances) {
		if (*nodeCount >= kMaxHierarchyNodes) {
			m_truncated = true;
			break;
		}
		node.children.append(buildNode(instance.moduleName, instance.instanceName,
			definition.file, instance.line, instance.inGenerate, instance.arrayed,
			stack, depth + 1, nodeCount));
	}
	stack.removeLast();
	return node;
}

QString ProjectIndex::portDirection(const QString &moduleName, const QString &portName) const {
	return m_portDirections.value(resolvedModuleName(moduleName)).value(portName);
}

const ProjectIndex::ParsedUnit *ProjectIndex::moduleUnit(const QString &moduleName) const {
	const QVector<Definition> defs = definitions(moduleName);
	if (defs.isEmpty())
		return nullptr;
	const int unitIndex = defs.first().unitIndex;
	if (unitIndex < 0 || unitIndex >= m_units.size())
		return nullptr;
	return &m_units.at(unitIndex);
}

QString ProjectIndex::definitionFile(const QString &moduleName) const {
	const QVector<Definition> defs = m_definitions.value(resolvedModuleName(moduleName));
	return defs.isEmpty() ? QString() : defs.first().file;
}

int ProjectIndex::definitionLine(const QString &moduleName) const {
	const QVector<Definition> defs = m_definitions.value(resolvedModuleName(moduleName));
	return defs.isEmpty() ? -1 : defs.first().line;
}

} // namespace svedit::project
