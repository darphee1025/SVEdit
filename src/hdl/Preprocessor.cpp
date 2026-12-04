#include "hdl/Preprocessor.h"

#include "hdl/HdlStructure.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <algorithm>

namespace svedit::hdl {
namespace {

/// 与 ProjectIndex 的文件上限一致；include 链在主线程展开，不能无界读入。
constexpr qint64 kMaxIncludeBytes = 8 * 1024 * 1024;

struct Directive {
	QString word;
	QString rest;
	int start = -1;    ///< 反引号位置
	int wordEnd = -1;  ///< 指令名结束位置
	int spanEnd = -1;  ///< 本指令片段结束（下一个指令开始或行尾）
	int argEnd = -1;   ///< 指令参数结束，其后是同一行的代码
};

const QSet<QString> &directiveWords() {
	static const QSet<QString> words{
		QStringLiteral("ifdef"), QStringLiteral("ifndef"), QStringLiteral("elsif"),
		QStringLiteral("else"), QStringLiteral("endif"), QStringLiteral("define"),
		QStringLiteral("undef"), QStringLiteral("include")
	};
	return words;
}

/// 一行里可以有多个指令（如 `ifdef X .port(A), `endif），逐个找出并划出各自的片段。
QVector<Directive> scanDirectives(const QString &cleanLine) {
	QVector<Directive> found;
	for (int p = cleanLine.indexOf(QLatin1Char('`')); p >= 0;
		p = cleanLine.indexOf(QLatin1Char('`'), p + 1)) {
		if (p > 0 && !cleanLine.at(p - 1).isSpace())
			continue;
		int end = p + 1;
		while (end < cleanLine.size()
			&& (cleanLine.at(end).isLetterOrNumber() || cleanLine.at(end) == QLatin1Char('_')))
			++end;
		const QString word = cleanLine.mid(p + 1, end - p - 1).toLower();
		if (!directiveWords().contains(word))
			continue;
		Directive directive;
		directive.start = p;
		directive.wordEnd = end;
		directive.word = word;
		directive.spanEnd = cleanLine.size();
		found.append(directive);
	}
	for (int i = 0; i < found.size(); ++i) {
		Directive &directive = found[i];
		directive.spanEnd = i + 1 < found.size() ? found.at(i + 1).start : cleanLine.size();
		directive.rest = cleanLine.mid(directive.wordEnd,
			directive.spanEnd - directive.wordEnd).trimmed();
		int argEnd = directive.wordEnd;
		if (directive.word == QLatin1String("ifdef")
			|| directive.word == QLatin1String("ifndef")
			|| directive.word == QLatin1String("elsif")) {
			int lead = directive.wordEnd;
			while (lead < directive.spanEnd && cleanLine.at(lead).isSpace())
				++lead;
			int stop = lead;
			while (stop < directive.spanEnd && !cleanLine.at(stop).isSpace())
				++stop;
			argEnd = stop;
		} else if (directive.word != QLatin1String("else")
			&& directive.word != QLatin1String("endif")) {
			argEnd = directive.spanEnd; // define/undef/include 吃掉整段
		}
		directive.argEnd = argEnd;
	}
	return found;
}

QString maskLine(const QString &line) {
	QString masked(line.size(), QLatin1Char(' '));
	for (int i = 0; i < line.size(); ++i) {
		if (line.at(i) == QLatin1Char('\r'))
			masked[i] = QLatin1Char('\r');
	}
	return masked;
}

QString conditionHint(const QString &name, bool known, bool trueForIfdef, bool ifndef) {
	QString text = name;
	if (!known) {
		text += QStringLiteral(" · 未知（按未定义）");
	} else if (ifndef) {
		text += trueForIfdef ? QStringLiteral(" · 未定义") : QStringLiteral(" · 已定义");
	} else {
		text += trueForIfdef ? QStringLiteral(" · 已定义") : QStringLiteral(" · 未定义");
	}
	return text;
}

QString takeFirstWord(QString *text) {
	int lead = 0;
	while (lead < text->size() && text->at(lead).isSpace())
		++lead;
	text->remove(0, lead);
	int end = 0;
	while (end < text->size() && !text->at(end).isSpace())
		++end;
	const QString word = text->left(end);
	*text = text->mid(end).trimmed();
	return word;
}

} // namespace

QMap<QString, QString> projectMacros(const QStringList &defines) {
	QMap<QString, QString> macros;
	for (const QString &define : defines) {
		const int eq = define.indexOf(QLatin1Char('='));
		const QString name = (eq < 0 ? define : define.left(eq)).trimmed();
		if (!name.isEmpty())
			macros.insert(name, eq < 0 ? QString() : define.mid(eq + 1).trimmed());
	}
	return macros;
}

namespace {

QString canonicalPath(const QString &path) {
	const QString canonical = QFileInfo(path).canonicalFilePath();
	return canonical.isEmpty() ? QFileInfo(path).absoluteFilePath() : canonical;
}

} // namespace

QString resolveIncludePath(const IncludeDirective &include, const QString &fromFile,
	const QStringList &includeDirs) {
	if (include.path.isEmpty())
		return QString();
	if (QFileInfo(include.path).isAbsolute())
		return QFileInfo(include.path).isFile() ? canonicalPath(include.path) : QString();
	QStringList dirs;
	if (!include.angled && !fromFile.isEmpty())
		dirs.append(QFileInfo(fromFile).absolutePath());
	for (const QString &dir : includeDirs) {
		if (!dirs.contains(dir))
			dirs.append(dir);
	}
	for (const QString &dir : dirs) {
		const QString candidate = QDir(dir).filePath(include.path);
		if (QFileInfo(candidate).isFile())
			return canonicalPath(candidate);
	}
	return QString();
}

PreprocessResult preprocessFile(const QString &text, const PreprocessOptions &options,
	const QString &file, int depth, QSet<QString> &includeStack,
	const QMap<QString, QString> &initialMacros) {
	PreprocessResult result;
	const QString clean = sanitizeHdl(text);
	const QStringList rawLines = text.split(QLatin1Char('\n'));
	const QStringList cleanLines = clean.split(QLatin1Char('\n'));
	result.lines.resize(rawLines.size());

	QMap<QString, QString> macros = initialMacros;
	const QVector<MacroDecl> scanned = scanMacros(text);
	QHash<int, MacroDecl> macroByLine;
	QSet<int> continuationLines;
	for (const MacroDecl &macro : scanned) {
		macroByLine.insert(macro.line, macro);
		for (int line = macro.line + 1; line <= macro.endLine; ++line)
			continuationLines.insert(line);
	}

	struct Frame {
		bool parentActive = true;
		bool taken = false;
		bool elseSeen = false;
		bool conditionKnown = true;
		bool conditionTrue = false;
		int line = 0;
		int column = 0;
		QString condition;
	};
	QVector<Frame> frames;
	bool active = true;

	QStringList shadowLines;
	shadowLines.reserve(rawLines.size());

	auto projectDefined = [&macros](const QString &name) {
		return macros.contains(name);
	};

	// warnings 保留给既有消费者；diagnostics 记录不可从字符串反解的真实文件与字节列。
	auto warn = [&result, &file](int line, int column, const QString &code,
		const QString &message) {
		result.warnings.append(QStringLiteral("第 %1 行：%2").arg(line + 1).arg(message));
		result.diagnostics.append({file, line, column, code, message});
	};
	auto directiveColumn = [&cleanLines](int line, const Directive &directive) {
		return cleanLines.value(line).left(directive.start).toUtf8().size();
	};

	for (int i = 0; i < rawLines.size(); ++i) {
		const QString &rawLine = rawLines.at(i);
		const QString &cleanLine = cleanLines.value(i);
		ConditionalLine &state = result.lines[i];
		bool mask = !active;

		// 多行宏的续行属于上一条指令，避免被再次当成条件/普通代码。
		if (continuationLines.contains(i)) {
			state.directive = true;
			state.directiveName = QStringLiteral("define");
			mask = true;
			shadowLines.append(maskLine(rawLine));
			continue;
		}

		const QVector<Directive> directives = scanDirectives(cleanLine);
		if (!directives.isEmpty()) {
			state.directive = true;
			state.directiveName = directives.first().word;
			mask = true;
			QString shadow = maskLine(rawLine);
			bool sawCode = false;
			bool sawActiveCode = false;
			// 指令行本身是否位于启用分支：ifdef 看进入本条前的状态，
			// else/elsif/endif 看所属分支的外层状态，嵌套在未启用分支里的指令也要淡显。
			bool lineParentActive = active;
			auto keepCode = [&](int from, int to) {
				from = qMax(0, from);
				to = qMin(to, rawLine.size());
				if (from >= to || rawLine.mid(from, to - from).trimmed().isEmpty())
					return;
				sawCode = true;
				if (!active)
					return;
				sawActiveCode = true;
				for (int k = from; k < to; ++k) {
					if (rawLine.at(k) == QLatin1Char('\r'))
						continue;
					shadow[k] = rawLine.at(k);
				}
			};

			int cursor = 0;
			for (const Directive &directive : directives) {
				keepCode(cursor, directive.start);
				cursor = directive.spanEnd;
				result.hasConditionals = result.hasConditionals
					|| directive.word == QLatin1String("ifdef")
					|| directive.word == QLatin1String("ifndef");

				if (directive.word == QLatin1String("ifdef")
					|| directive.word == QLatin1String("ifndef")) {
					QString rest = directive.rest;
					const QString name = takeFirstWord(&rest);
					const bool negate = directive.word == QLatin1String("ifndef");
					const bool known = !name.isEmpty() && projectDefined(name);
					const bool cond = negate ? !known : known;
					const bool branch = options.evaluate && active && cond;
					Frame frame;
					frame.parentActive = active;
					frame.taken = branch;
					frame.conditionKnown = known;
					frame.conditionTrue = cond;
					frame.line = i;
					frame.column = directiveColumn(i, directive);
					frame.condition = name;
					frames.append(frame);
					state.condition = name;
					state.conditionKnown = known;
					state.conditionTrue = cond;
					state.hint = lineParentActive ? conditionHint(name, known, cond, negate)
						: QStringLiteral("%1 · 外层未启用").arg(name);
					active = options.evaluate ? branch : true;
				} else if (directive.word == QLatin1String("elsif")) {
					if (frames.isEmpty()) {
						warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.orphan-elsif"),
							QStringLiteral("`elsif 没有匹配的 `ifdef"));
					} else {
						Frame &frame = frames.last();
						QString rest = directive.rest;
						const QString name = takeFirstWord(&rest);
						lineParentActive = frame.parentActive;
						if (frame.elseSeen)
							warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.elsif-after-else"),
								QStringLiteral("`else 之后又出现 `elsif"));
						const bool known = !name.isEmpty() && projectDefined(name);
						const bool branch = options.evaluate && frame.parentActive
							&& !frame.taken && known;
						frame.taken = frame.taken || branch;
						frame.conditionKnown = known;
						frame.conditionTrue = known;
						frame.condition = name;
						state.condition = name;
						state.conditionKnown = known;
						state.conditionTrue = known;
						state.hint = lineParentActive ? conditionHint(name, known, known, false)
							: QStringLiteral("%1 · 外层未启用").arg(name);
						active = options.evaluate ? branch : true;
					}
				} else if (directive.word == QLatin1String("else")) {
					if (frames.isEmpty()) {
						warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.orphan-else"),
							QStringLiteral("`else 没有匹配的 `ifdef"));
					} else {
						Frame &frame = frames.last();
						lineParentActive = frame.parentActive;
						if (frame.elseSeen)
							warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.duplicate-else"),
								QStringLiteral("重复的 `else"));
						frame.elseSeen = true;
						const bool branch = options.evaluate && frame.parentActive && !frame.taken;
						frame.taken = true;
						state.hint = branch ? QStringLiteral("已启用") : QStringLiteral("未启用");
						active = options.evaluate ? branch : true;
					}
				} else if (directive.word == QLatin1String("endif")) {
					if (frames.isEmpty()) {
						warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.orphan-endif"),
							QStringLiteral("`endif 没有匹配的 `ifdef"));
					} else {
						active = options.evaluate ? frames.last().parentActive : true;
						lineParentActive = frames.last().parentActive;
						frames.removeLast();
					}
				} else if (directive.word == QLatin1String("define")) {
					const auto macroIt = macroByLine.constFind(i);
					if (macroIt != macroByLine.constEnd()) {
						if (active) {
							macros.insert(macroIt->name, macroIt->value);
							result.defines.append(macroIt.value());
						}
					}
				} else if (directive.word == QLatin1String("undef")) {
					QString rest = directive.rest;
					const QString name = takeFirstWord(&rest);
					if (active)
						macros.remove(name);
				} else if (directive.word == QLatin1String("include")) {
					// 路径在字符串里，sanitize 后的 clean 行只剩空格，必须从原文取。
					QString rest = rawLine.mid(directive.wordEnd,
						directive.spanEnd - directive.wordEnd).trimmed();
					IncludeDirective include;
					include.line = i;
					if (rest.startsWith(QLatin1Char('"'))) {
						const int endQuote = rest.indexOf(QLatin1Char('"'), 1);
						if (endQuote > 1)
							include.path = rest.mid(1, endQuote - 1);
					} else if (rest.startsWith(QLatin1Char('<'))) {
						const int endAngle = rest.indexOf(QLatin1Char('>'), 1);
						if (endAngle > 1) {
							include.path = rest.mid(1, endAngle - 1);
							include.angled = true;
						}
					}
					if (!include.path.isEmpty()) {
						state.hint = active ? QStringLiteral("→ include") : QStringLiteral("未启用");
						if (active) {
							result.includes.append(include);
							if (options.followIncludes) {
								const QString resolved = resolveIncludePath(include, file,
									options.includeDirs);
								if (resolved.isEmpty()) {
									warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.include-missing"),
										QStringLiteral("include 未找到：%1").arg(include.path));
								} else if (depth >= options.maxIncludeDepth) {
									warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.include-depth"),
										QStringLiteral("include 深度超过 %1，已停止展开 %2")
											.arg(options.maxIncludeDepth).arg(include.path));
								} else if (includeStack.contains(resolved)) {
									warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.include-cycle"),
										QStringLiteral("include 循环：%1").arg(include.path));
								} else {
									QFile included(resolved);
									if (!included.open(QIODevice::ReadOnly)) {
										warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.include-unreadable"),
											QStringLiteral("无法读取 include %1：%2")
												.arg(include.path, included.errorString()));
									} else {
										// 有界读取：先检查 QFileInfo 再 readAll 会被文件增长绕过，
										// 这里最多读上限 +1 字节来判定是否超限。
										const QByteArray raw = included.read(kMaxIncludeBytes + 1);
										if (raw.size() > kMaxIncludeBytes) {
											warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.include-too-large"),
												QStringLiteral("include %1 超过 8MiB，已跳过").arg(include.path));
										} else if (included.error() != QFileDevice::NoError) {
											warn(i, directiveColumn(i, directive), QStringLiteral("preprocess.include-read-error"),
												QStringLiteral("include %1 读取不完整：%2")
													.arg(include.path, included.errorString()));
										} else {
											const QString includedText = QString::fromUtf8(raw);
											includeStack.insert(resolved);
											const PreprocessResult child = preprocessFile(includedText, options,
												resolved, depth + 1, includeStack, macros);
											includeStack.remove(resolved);
											// 只传播宏，不把 include 正文拼进影子文本。
											macros = child.finalMacros;
											if (!result.includedFiles.contains(resolved))
												result.includedFiles.append(resolved);
											for (const QString &nested : child.includedFiles) {
												if (!result.includedFiles.contains(nested))
													result.includedFiles.append(nested);
											}
											const QString prefix = QFileInfo(resolved).fileName()
												+ QStringLiteral(": ");
											for (const QString &warning : child.warnings)
												result.warnings.append(prefix + warning);
											result.diagnostics.append(child.diagnostics);
										}
									}
								}
							}
						}
					}
				}
				keepCode(directive.argEnd, directive.spanEnd);
			}
			keepCode(cursor, rawLine.size());
			if (!lineParentActive || (sawCode && !sawActiveCode)) {
				state.kind = ConditionalLineKind::Inactive;
				++result.inactiveLines;
				result.hasInactive = true;
			}
			shadowLines.append(shadow);
			continue;
		}

		state.kind = active ? ConditionalLineKind::Active : ConditionalLineKind::Inactive;
		if (!active) {
			++result.inactiveLines;
			result.hasInactive = true;
		}
		shadowLines.append(mask ? maskLine(rawLine) : rawLine);
	}

	for (const Frame &frame : frames) {
		warn(frame.line, frame.column, QStringLiteral("preprocess.unclosed-ifdef"),
			QStringLiteral("`ifdef %1 未闭合").arg(frame.condition));
	}

	result.shadow = shadowLines.join(QLatin1Char('\n'));
	result.finalMacros = macros;
	return result;
}

PreprocessResult preprocess(const QString &text, const PreprocessOptions &options) {
	QSet<QString> includeStack;
	if (!options.file.isEmpty())
		includeStack.insert(canonicalPath(options.file));
	return preprocessFile(text, options, options.file, 0, includeStack, options.predefined);
}

} // namespace svedit::hdl
