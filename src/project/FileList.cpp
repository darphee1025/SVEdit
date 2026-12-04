#include "project/FileList.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMap>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <QSet>

#include <algorithm>

namespace svedit::project {

namespace {

QStringList tokenize(const QString &line, QVector<int> *offsets = nullptr) {
	QStringList tokens;
	QString current;
	bool tokenStarted = false;
	bool inQuotes = false;
	bool escape = false;
	for (int i = 0; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		if (inQuotes) {
			if (escape) {
				current.append(ch);
				escape = false;
			} else if (ch == QLatin1Char('\\')) {
				escape = true;
			} else if (ch == QLatin1Char('"')) {
				inQuotes = false;
			} else {
				current.append(ch);
			}
			continue;
		}
		if (ch.isSpace()) {
			if (tokenStarted) {
				tokens.append(current);
				current.clear();
				tokenStarted = false;
			}
			continue;
		}
		if (!tokenStarted && offsets)
			offsets->append(i);
		if (ch == QLatin1Char('"')) {
			inQuotes = true;
			tokenStarted = true;
			continue;
		}
		current.append(ch);
		tokenStarted = true;
	}
	if (tokenStarted)
		tokens.append(current);
	return tokens;
}

/// 去掉 //、/* */ 与位于 token 起始处的 # 注释；引号内不处理。
QString stripComments(const QString &line, bool *inBlockComment, bool preserveDirective = false,
	QVector<int> *offsets = nullptr) {
	QString out;
	out.reserve(line.size());
	auto append = [&](QChar ch, int offset) {
		out.append(ch);
		if (offsets)
			offsets->append(offset);
	};
	bool inQuotes = false;
	bool escape = false;
	for (int i = 0; i < line.size(); ++i) {
		const QChar ch = line.at(i);
		const QChar next = (i + 1 < line.size()) ? line.at(i + 1) : QChar();
		if (*inBlockComment) {
			if (ch == QLatin1Char('*') && next == QLatin1Char('/')) {
				*inBlockComment = false;
				++i;
			}
			continue;
		}
		if (inQuotes) {
			append(ch, i);
			if (escape) {
				escape = false;
			} else if (ch == QLatin1Char('\\')) {
				escape = true;
			} else if (ch == QLatin1Char('"')) {
				inQuotes = false;
			}
			continue;
		}
		if (ch == QLatin1Char('"')) {
			inQuotes = true;
			append(ch, i);
			continue;
		}
		if (ch == QLatin1Char('/') && next == QLatin1Char('/'))
			break;
		if (ch == QLatin1Char('/') && next == QLatin1Char('*')) {
			append(QLatin1Char(' '), i);
			*inBlockComment = true;
			++i;
			continue;
		}
		if (ch == QLatin1Char('#') && (i == 0 || line.at(i - 1).isSpace())) {
			if (!preserveDirective || !out.trimmed().isEmpty())
				break;
			const QString body = line.mid(i + 1);
			static const QRegularExpression envStart(QStringLiteral(R"(^\s*svedit-env(?:\s|$))"));
			// 环境指令的值是原文，路径中的 /*、// 不能作为注释处理。
			if (envStart.match(body).hasMatch()) {
				for (; i < line.size(); ++i)
					append(line.at(i), i);
				return out;
			}
			static const QRegularExpression directiveStart(QStringLiteral(
				R"(^\s*(?:ifdef|ifndef|elsif|else|endif|define|undef)(?:\s|//|/\*|$))"));
			if (!directiveStart.match(body).hasMatch())
				break;
		}
		append(ch, i);
	}
	return out;
}

QStringList conditionalDirective(const QString &line) {
	const QString text = line.trimmed();
	if (!text.startsWith(QLatin1Char('#')))
		return {};
	bool inBlockComment = false;
	const QString stripped = stripComments(text, &inBlockComment, true);
	const QStringList tokens = tokenize(stripped.mid(1));
	if (tokens.isEmpty())
		return {};
	static const QSet<QString> directives{QStringLiteral("ifdef"), QStringLiteral("ifndef"),
		QStringLiteral("elsif"), QStringLiteral("else"), QStringLiteral("endif")};
	return directives.contains(tokens.first()) ? tokens : QStringList();
}

bool ignoredOption(const QString &token) {
	static const QSet<QString> ignored{
		QStringLiteral("-sverilog"), QStringLiteral("-sv"), QStringLiteral("+v2k"),
		QStringLiteral("-full64"), QStringLiteral("+libext+.v"),
		QStringLiteral("+libext+.sv"), QStringLiteral("-ntb_opts")};
	return ignored.contains(token) || token.startsWith(QLatin1String("+libext+"))
		|| token.startsWith(QLatin1String("-timescale"));
}

struct EnvDirective {
	enum Kind { None, Assignment, Start, End };
	Kind kind = None;
	QString name;
	QString value;
};

EnvDirective parseEnvDirective(const QString &line) {
	EnvDirective directive;
	const QString text = line.trimmed();
	if (!text.startsWith(QLatin1Char('#')))
		return directive;
	const QString body = text.mid(1).trimmed();
	if (!body.startsWith(QLatin1String("svedit-env")))
		return directive;
	const QString rest = body.mid(QStringLiteral("svedit-env").size()).trimmed();
	if (rest.compare(QLatin1String("end"), Qt::CaseInsensitive) == 0) {
		directive.kind = EnvDirective::End;
		return directive;
	}
	if (rest.compare(QLatin1String("start"), Qt::CaseInsensitive) == 0
		|| rest.startsWith(QLatin1String("start "), Qt::CaseInsensitive)) {
		directive.kind = EnvDirective::Start;
		const QString assignment = rest.mid(5).trimmed();
		if (!assignment.isEmpty()) {
			const int equal = assignment.indexOf(QLatin1Char('='));
			if (equal > 0) {
				directive.name = assignment.left(equal).trimmed();
				directive.value = assignment.mid(equal + 1).trimmed();
				if (directive.value.size() >= 2
					&& directive.value.startsWith(QLatin1Char('"'))
					&& directive.value.endsWith(QLatin1Char('"'))) {
					directive.value = directive.value.mid(1, directive.value.size() - 2);
				}
			}
		}
		return directive;
	}
	const int equal = rest.indexOf(QLatin1Char('='));
	if (equal > 0) {
		directive.kind = EnvDirective::Assignment;
		directive.name = rest.left(equal).trimmed();
		directive.value = rest.mid(equal + 1).trimmed();
		if (directive.value.size() >= 2
			&& directive.value.startsWith(QLatin1Char('"'))
			&& directive.value.endsWith(QLatin1Char('"'))) {
			directive.value = directive.value.mid(1, directive.value.size() - 2);
		}
	}
	return directive;
}

struct DefineDirective {
	enum Kind { None, Define, Undef };
	Kind kind = None;
	QString name;
};

/// `#define NAME [值]` / `#undef NAME`：只关心宏名是否存在，值不影响条件求值。
DefineDirective parseDefineDirective(const QString &line) {
	DefineDirective result;
	const QString text = line.trimmed();
	if (!text.startsWith(QLatin1Char('#')))
		return result;
	const QString body = text.mid(1).trimmed();
	int wordEnd = 0;
	while (wordEnd < body.size() && !body.at(wordEnd).isSpace())
		++wordEnd;
	const QString word = body.left(wordEnd).toLower();
	if (word == QLatin1String("define"))
		result.kind = DefineDirective::Define;
	else if (word == QLatin1String("undef"))
		result.kind = DefineDirective::Undef;
	else
		return result;
	const QString rest = body.mid(wordEnd).trimmed();
	int nameEnd = 0;
	while (nameEnd < rest.size() && !rest.at(nameEnd).isSpace())
		++nameEnd;
	static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_$]*$"));
	const QString name = rest.left(nameEnd);
	if (identifier.match(name).hasMatch())
		result.name = name;	// 留空表示宏名缺失，由调用方提示
	return result;
}

struct Parser {
	QString baseDir;
	bool relativeToFile = false;
	EnvExpander &env;
	bool evaluateConditionals = true;
	FileListResult result;
	QSet<QString> activeFilelists;
	QSet<QString> fileSeen;
	QSet<QString> includeSeen;
	QSet<QString> defineSeen;
	QSet<QString> macroNames;
	/// 当前正在处理的 .f 与行号，供 warnAtSource 给告警带上可跳转位置。
	QString currentSourcePath;
	int currentSourceLine = 0;
	bool analyzing = false;
	bool collectingLines = false;
	QSet<QString> warningSeen;
	int depth = 0;
	/// 树形条目：同一父下的同一条目只记一次，跨父保留（同一文件可被多处列出/包含）。
	QSet<QString> entrySeen;
	int entryOrder = 0;

	Parser(QString base, bool relative, EnvExpander &expander, const FileListOptions &options,
		bool analyze = false)
		: baseDir(std::move(base))
		, relativeToFile(relative)
		, env(expander)
		, evaluateConditionals(options.evaluateConditionals)
		, analyzing(analyze) {
		for (const QString &define : options.predefined)
			macroNames.insert(define.section(QLatin1Char('='), 0, 0).trimmed());
	}

	void warnOnLine(const QString &message) {
		if (!collectingLines || currentSourceLine <= 0 || currentSourceLine > result.lines.size())
			return;
		QStringList &warnings = result.lines[currentSourceLine - 1].warnings;
		if (!warnings.contains(message))
			warnings.append(message);
	}

	void warn(const QString &message) {
		warnOnLine(message);
		if (warningSeen.contains(message))
			return;
		warningSeen.insert(message);
		result.warnings.append(message);
	}

	/// 带“文件:行：”前缀的告警：项目提示窗口据此跳到具体行，编辑器也按行画提示。
	void warnAtSource(const QString &message) {
		if (currentSourcePath.isEmpty() || currentSourceLine <= 0) {
			warn(message);
			return;
		}
		warn(QStringLiteral("%1:%2：%3").arg(currentSourcePath).arg(currentSourceLine)
			.arg(message));
	}

	QString entryBase(const QString &fileListPath) const {
		return relativeToFile ? QFileInfo(fileListPath).absolutePath() : baseDir;
	}

	void addFile(const QString &path, const QString &base) {
		const QString resolved = resolvePath(path, base);
		if (resolved.isEmpty())
			return;
		recordEntry(FileListEntryKind::File, resolved);
		if (analyzing && !QFileInfo(resolved).isFile())
			warnAtSource(QStringLiteral("找不到源文件：%1").arg(resolved));
		if (fileSeen.contains(resolved))
			return;
		fileSeen.insert(resolved);
		result.files.append(resolved);
	}

	/// 记一条树形条目：parent 是当前 .f，行号取当前行（1 基转 0 基）。
	void recordEntry(FileListEntryKind kind, const QString &resolved) {
		const QString entryKey = currentSourcePath + QLatin1Char('\n') + resolved;
		if (entrySeen.contains(entryKey))
			return;
		entrySeen.insert(entryKey);
		FileListEntry entry;
		entry.kind = kind;
		entry.path = resolved;
		entry.parent = currentSourcePath;
		entry.line = std::max(0, currentSourceLine - 1);
		entry.order = entryOrder++;
		result.entries.append(entry);
	}

	void addInclude(const QString &path, const QString &base) {
		const QString resolved = resolvePath(path, base);
		if (resolved.isEmpty())
			return;
		if ((analyzing || !includeSeen.contains(resolved)) && !QFileInfo(resolved).isDir())
			warnAtSource(QStringLiteral("includeDir 不存在：%1").arg(resolved));
		if (includeSeen.contains(resolved))
			return;
		includeSeen.insert(resolved);
		result.includeDirs.append(resolved);
	}

	void addDefine(const QString &define) {
		const QString value = define.trimmed();
		if (value.isEmpty())
			return;
		macroNames.insert(value.section(QLatin1Char('='), 0, 0).trimmed());
		if (defineSeen.contains(value))
			return;
		defineSeen.insert(value);
		result.defines.append(value);
	}

	void addWildcard(const QString &pattern, const QString &base) {
		if (pattern.contains(QLatin1String("**"))) {
			warn(QStringLiteral("不支持递归通配符，已按字面路径处理：%1").arg(pattern));
			addFile(pattern, base);
			return;
		}
		const QFileInfo info(pattern);
		const QString dirPart = info.path().isEmpty() ? QStringLiteral(".") : info.path();
		const QString dir = resolvePath(dirPart, base);
		const QStringList matches = QDir(dir).entryList(QStringList{info.fileName()},
			QDir::Files | QDir::NoDotAndDotDot, QDir::Name);
		if (matches.isEmpty()) {
			warn(QStringLiteral("通配符没有匹配到文件：%1").arg(pattern));
			addFile(pattern, base);
			return;
		}
		for (const QString &name : matches)
			addFile(QDir(dir).filePath(name), base);
	}

	void parseFile(const QString &fileListPath) {
		// 这些错误发生在进入子文件之前：位置属于“调用它的那一行”。
		if (depth > 32) {
			warnAtSource(QStringLiteral("文件列表嵌套过深，已停止：%1").arg(fileListPath));
			return;
		}
		const QFileInfo info(fileListPath);
		if (!info.isFile()) {
			warnAtSource(QStringLiteral("找不到文件列表：%1").arg(fileListPath));
			return;
		}
		const QString key = info.canonicalFilePath().isEmpty()
			? info.absoluteFilePath() : info.canonicalFilePath();
		if (activeFilelists.contains(key)) {
			warnAtSource(QStringLiteral("文件列表存在循环引用：%1").arg(fileListPath));
			return;
		}
		QFile file(info.absoluteFilePath());
		if (!file.open(QIODevice::ReadOnly)) {
			warnAtSource(QStringLiteral("无法读取文件列表 %1：%2")
				.arg(fileListPath, file.errorString()));
			return;
		}
		parseText(QString::fromUtf8(file.readAll()), info.absoluteFilePath());
	}

	void parseText(QString text, const QString &fileListPath, bool collectLines = false) {
		QScopedValueRollback<QString> sourcePath(currentSourcePath, fileListPath);
		QScopedValueRollback<int> sourceLine(currentSourceLine, 0);
		QScopedValueRollback<bool> rootLines(collectingLines, collectLines);
		text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
		text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
		const QFileInfo info(fileListPath);
		const QString key = info.canonicalFilePath().isEmpty()
			? info.absoluteFilePath() : info.canonicalFilePath();
		activeFilelists.insert(key);
		++depth;
		const QString base = entryBase(fileListPath);
		bool inBlockComment = false;
		QStringList logicalLines;
		QVector<int> lineNumbers;
		QVector<QVector<int>> tokenLineNumbers;
		QString pending;
		QVector<int> pendingSources;
		int lineNumber = 1;
		const QStringList physicalLines = text.split(QLatin1Char('\n'));
		if (collectLines)
			result.lines.resize(physicalLines.size());
		auto finishLine = [&] {
			QVector<int> commentOffsets;
			const QString line = stripComments(pending, &inBlockComment, true,
				analyzing ? &commentOffsets : nullptr);
			logicalLines.append(line);
			lineNumbers.append(lineNumber);
			if (analyzing) {
				QVector<int> tokenOffsets;
				tokenize(line, &tokenOffsets);
				QVector<int> tokenLines;
				for (int offset : tokenOffsets)
					tokenLines.append(pendingSources.at(commentOffsets.at(offset)));
				tokenLineNumbers.append(tokenLines);
			}
			pending.clear();
			pendingSources.clear();
		};
		for (int i = 0; i < physicalLines.size(); ++i) {
			pending.append(physicalLines.at(i));
			if (analyzing)
				pendingSources += QVector<int>(physicalLines.at(i).size(), i + 1);
			QString trimmed = pending;
			while (trimmed.endsWith(QLatin1Char(' ')) || trimmed.endsWith(QLatin1Char('\t')))
				trimmed.chop(1);
			if (trimmed.endsWith(QLatin1Char('\\'))) {
				pending.chop(pending.size() - trimmed.size() + 1);
				if (analyzing) {
					pendingSources.resize(pending.size());
					pendingSources.append(i + 1);
				}
				pending.append(QLatin1Char(' '));
				continue;
			}
			finishLine();
			lineNumber = i + 2;
		}
		if (!pending.isEmpty())
			finishLine();

		QMap<QString, QString> fileEnv;
		int scanDepth = 0;
		int conditionDepth = 0;
		for (const QString &line : logicalLines) {
			const QStringList conditional = conditionalDirective(line);
			if (evaluateConditionals && !conditional.isEmpty()) {
				if (conditional.first() == QLatin1String("ifdef")
					|| conditional.first() == QLatin1String("ifndef"))
					++conditionDepth;
				else if (conditional.first() == QLatin1String("endif"))
					conditionDepth = std::max(0, conditionDepth - 1);
				continue;
			}
			// 条件内的环境赋值只在启用分支按行生效，不能提前泄漏到整份列表。
			if (conditionDepth > 0)
				continue;
			const EnvDirective directive = parseEnvDirective(line);
			if (directive.kind == EnvDirective::Start) {
				++scanDepth;
			} else if (directive.kind == EnvDirective::End) {
				scanDepth = std::max(0, scanDepth - 1);
			} else if (directive.kind == EnvDirective::Assignment && scanDepth == 0) {
				fileEnv.insert(directive.name, directive.value);
			}
		}
		env.pushScope(fileEnv);

		struct ConditionalFrame {
			bool parentActive;
			bool taken;
			bool elseSeen;
			int line;
		};
		QVector<ConditionalFrame> conditions;
		bool active = true;
		int envBlockDepth = 0;
		QVector<int> envBlockLines;
		for (int lineIndex = 0; lineIndex < logicalLines.size(); ++lineIndex) {
			const QString &line = logicalLines.at(lineIndex);
			const int sourceLine = lineNumbers.at(lineIndex);
			currentSourceLine = sourceLine;
			FileListLineState state;
			state.active = active;
			state.foldLevel = conditions.size();
			auto storeState = [&] {
				if (!collectingLines)
					return;
				const int end = lineIndex + 1 < lineNumbers.size()
					? lineNumbers.at(lineIndex + 1) - 1 : physicalLines.size();
				for (int i = sourceLine - 1; i < end; ++i) {
					FileListLineState &target = result.lines[i];
					target.directive = state.directive;
					target.active = state.active;
					target.header = state.header && i == sourceLine - 1;
					target.foldLevel = state.foldLevel;
					target.hint = state.hint;
				}
			};
			storeState();
			const QStringList conditional = conditionalDirective(line);
			if ((evaluateConditionals || analyzing) && !conditional.isEmpty()) {
				const QString &word = conditional.first();
				state.directive = true;
				const bool hasName = word == QLatin1String("ifdef")
					|| word == QLatin1String("ifndef") || word == QLatin1String("elsif");
				static const QRegularExpression identifier(QStringLiteral("^[A-Za-z_][A-Za-z0-9_$]*$"));
				const bool valid = hasName ? conditional.size() == 2
					&& identifier.match(conditional.at(1)).hasMatch() : conditional.size() == 1;
				if (!valid)
					warnAtSource(QStringLiteral("#%1 %2").arg(word, hasName
						? QStringLiteral("需要一个宏名") : QStringLiteral("不接受参数")));
				const bool defined = valid && hasName && macroNames.contains(conditional.at(1));
				if (word == QLatin1String("ifdef") || word == QLatin1String("ifndef")) {
					state.header = true;
					const bool branch = !evaluateConditionals || (active && valid
						&& (word == QLatin1String("ifndef") ? !defined : defined));
					conditions.append({active, branch, false, sourceLine});
					active = branch;
				} else if (conditions.isEmpty()) {
					warnAtSource(QStringLiteral("#%1 没有匹配的 #ifdef/#ifndef").arg(word));
				} else if (word == QLatin1String("endif")) {
					state.active = conditions.last().parentActive;
					active = conditions.last().parentActive;
					conditions.removeLast();
				} else {
					ConditionalFrame &frame = conditions.last();
					state.active = frame.parentActive;
					if (frame.elseSeen)
						warnAtSource(QStringLiteral("#else 之后不能再出现 #%1").arg(word));
					active = !evaluateConditionals || (valid && frame.parentActive
						&& !frame.taken && !frame.elseSeen
						&& (word == QLatin1String("else") || defined));
					frame.taken = frame.taken || active;
					frame.elseSeen = frame.elseSeen || word == QLatin1String("else");
				}
				if (!evaluateConditionals) {
					state.hint = QStringLiteral("条件求值未启用");
				} else if (word == QLatin1String("endif")) {
					state.hint = QStringLiteral("条件结束");
				} else {
					const QString label = hasName && valid
						? QStringLiteral("%1 · %2").arg(conditional.at(1), defined
							? QStringLiteral("已定义") : QStringLiteral("未定义"))
						: word == QLatin1String("else") ? QStringLiteral("其他分支")
							: QStringLiteral("无效条件");
					state.hint = QStringLiteral("%1 → %2").arg(label, active
						? QStringLiteral("本分支生效") : QStringLiteral("本分支不生效"));
				}
				storeState();
				continue;
			}
			const DefineDirective define = parseDefineDirective(line);
			if (define.kind != DefineDirective::None) {
				state.directive = true;
				state.hint = QStringLiteral("未启用");
				if (evaluateConditionals && active) {
					if (define.name.isEmpty()) {
						warnAtSource(QStringLiteral("#%1 需要一个宏名").arg(
							define.kind == DefineDirective::Define
								? QStringLiteral("define") : QStringLiteral("undef")));
					} else if (define.kind == DefineDirective::Define) {
						macroNames.insert(define.name);
						state.hint = QStringLiteral("%1 · 已定义").arg(define.name);
					} else {
						macroNames.remove(define.name);
						state.hint = QStringLiteral("%1 · 已取消定义").arg(define.name);
					}
				}
				storeState();
				continue;
			}
			const EnvDirective directive = parseEnvDirective(line);
			if (directive.kind != EnvDirective::None) {
				state.directive = true;
				storeState();
			}
			if (!active)
				continue;
			if (directive.kind == EnvDirective::Start) {
				QMap<QString, QString> block;
				if (!directive.name.isEmpty())
					block.insert(directive.name, directive.value);
				env.pushScope(block);
				envBlockLines.append(sourceLine);
				++envBlockDepth;
				continue;
			}
			if (directive.kind == EnvDirective::End) {
				if (envBlockDepth > 0) {
					env.popScope();
					envBlockLines.removeLast();
					--envBlockDepth;
				} else {
					warn(QStringLiteral("svedit-env end 没有匹配的 start：%1")
						.arg(fileListPath));
				}
				continue;
			}
			if (directive.kind == EnvDirective::Assignment) {
				if (envBlockDepth > 0 || (evaluateConditionals && !conditions.isEmpty()))
					env.setScopedValue(directive.name, directive.value);
				continue;
			}
			if (line.trimmed().startsWith(QLatin1Char('#')))
				continue;
			const QStringList tokens = tokenize(line);
			auto expandToken = [&](int index) {
				if (analyzing)
					currentSourceLine = tokenLineNumbers.at(lineIndex).at(index);
				const QString value = env.expand(tokens.at(index));
				// 未定义变量等展开告警必须归到当前文件行，项目提示窗口才能跳转。
				// 编辑器侧对未定义变量已有独立红线，分析模式不重复加行告警。
				const QStringList envWarnings = env.takeWarnings();
				if (!analyzing) {
					for (const QString &warning : envWarnings)
						warnAtSource(warning);
				}
				return value;
			};
			for (int i = 0; i < tokens.size(); ++i) {
				const QString token = expandToken(i);
				if (token.isEmpty())
					continue;
				if (token == QLatin1String("-timescale") || token == QLatin1String("-ntb_opts")) {
					if (i + 1 < tokens.size())
						++i;
					continue;
				}
				if (ignoredOption(token))
					continue;

				if (token == QLatin1String("-f") || token == QLatin1String("-F")
					|| token.startsWith(QLatin1String("-f=")) || token.startsWith(QLatin1String("-F="))
					|| (token.size() > 2 && (token.startsWith(QLatin1String("-f"))
						|| token.startsWith(QLatin1String("-F"))))) {
					QString nested;
					if (token == QLatin1String("-f") || token == QLatin1String("-F")) {
						if (i + 1 >= tokens.size()) {
							warn(QStringLiteral("-f 缺少文件路径"));
							continue;
						}
						nested = expandToken(++i);
					} else if (token.startsWith(QLatin1String("-f="))) {
						nested = token.mid(3);
					} else if (token.startsWith(QLatin1String("-F="))) {
						nested = token.mid(3);
					} else {
						nested = token.mid(2);
					}
					if (nested.isEmpty()) {
						warn(QStringLiteral("-f 缺少文件路径"));
					} else {
						const QString nestedResolved = resolvePath(nested, base);
						if (!nestedResolved.isEmpty())
							recordEntry(FileListEntryKind::FileList, nestedResolved);
						parseFile(resolvePath(nested, base));
					}
					continue;
				}
				if (token.startsWith(QLatin1String("+incdir+"))) {
					const QString rest = token.mid(QStringLiteral("+incdir+").size());
					for (const QString &part : rest.split(QLatin1Char('+')))
						if (!part.trimmed().isEmpty())
							addInclude(part, base);
					continue;
				}
				if (token.startsWith(QLatin1String("+define+"))) {
					const QString rest = token.mid(QStringLiteral("+define+").size());
					for (const QString &part : rest.split(QLatin1Char('+')))
						addDefine(part);
					continue;
				}
				if (token == QLatin1String("-v")) {
					if (i + 1 >= tokens.size()) {
						warn(QStringLiteral("-v 缺少文件路径"));
						continue;
					}
					addFile(expandToken(++i), base);
					continue;
				}
				if (token.startsWith(QLatin1String("-v")) && token.size() > 2) {
					addFile(token.mid(2), base);
					continue;
				}
				if (token == QLatin1String("-I") || token == QLatin1String("-incdir")) {
					if (i + 1 >= tokens.size()) {
						warn(QStringLiteral("%1 缺少目录").arg(token));
						continue;
					}
					addInclude(expandToken(++i), base);
					continue;
				}
				if (token.startsWith(QLatin1String("-I")) && token.size() > 2) {
					addInclude(token.mid(2), base);
					continue;
				}
				if (token == QLatin1String("-D")) {
					if (i + 1 >= tokens.size()) {
						warn(QStringLiteral("-D 缺少宏定义"));
						continue;
					}
					addDefine(expandToken(++i));
					continue;
				}
				if (token.startsWith(QLatin1String("-D")) && token.size() > 2) {
					addDefine(token.mid(2));
					continue;
				}
				if (token == QLatin1String("-y")) {
					if (i + 1 < tokens.size())
						++i;
					warn(QStringLiteral("-y 库目录未展开（可在 .svedit-project 中显式列出文件）"));
					continue;
				}
				if (token.startsWith(QLatin1Char('+')) || token.startsWith(QLatin1Char('-'))) {
					warn(QStringLiteral("忽略未识别的文件列表选项：%1").arg(token));
					continue;
				}
				if (token.contains(QLatin1Char('*')) || token.contains(QLatin1Char('?')))
					addWildcard(token, base);
				else
					addFile(token, base);
			}
		}
		while (envBlockDepth-- > 0)
			env.popScope();
		for (int line : envBlockLines) {
			currentSourceLine = line;
			warn(QStringLiteral("svedit-env start 未闭合，已作用到文件末尾：%1")
				.arg(fileListPath));
		}
		env.popScope();
		for (const ConditionalFrame &frame : conditions) {
			currentSourceLine = frame.line;
			warnAtSource(QStringLiteral("#ifdef/#ifndef 未闭合"));
		}
		--depth;
		activeFilelists.remove(key);
	}
};

} // namespace

FileListResult parseFileList(const QString &path, const QString &baseDir,
	bool filelistRelativeToFile, EnvExpander &env, const FileListOptions &options) {
	Parser parser(baseDir, filelistRelativeToFile, env, options);
	parser.parseFile(QFileInfo(path).absoluteFilePath());
	return parser.result;
}

FileListResult analyzeFileList(const QString &text, const QString &path, const QString &baseDir,
	bool filelistRelativeToFile, EnvExpander &env, const FileListOptions &options) {
	Parser parser(baseDir, filelistRelativeToFile, env, options, true);
	parser.parseText(text, QFileInfo(path).absoluteFilePath(), true);
	return parser.result;
}

} // namespace svedit::project
