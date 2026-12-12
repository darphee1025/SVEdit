#include "uvm/UvmFieldEditor.h"

#include "hdl/HdlStructure.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFontDatabase>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPalette>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace svedit::uvm {
namespace {

const QStringList &knownFieldFlags() {
	static const QStringList flags{
		QStringLiteral("UVM_ALL_ON"), QStringLiteral("UVM_DEFAULT"),
		QStringLiteral("UVM_NOCOPY"), QStringLiteral("UVM_NOCOMPARE"),
		QStringLiteral("UVM_NOPRINT"), QStringLiteral("UVM_NORECORD"),
		QStringLiteral("UVM_NODEFPRINT"), QStringLiteral("UVM_NOPACK"),
		QStringLiteral("UVM_SHOLLOW"), QStringLiteral("UVM_REFERENCE"),
		QStringLiteral("UVM_PHYSICAL"), QStringLiteral("UVM_ABSTRACT"),
		QStringLiteral("UVM_READONLY")
	};
	return flags;
}

const QStringList &knownRadixFlags() {
	static const QStringList flags{
		QStringLiteral("UVM_BIN"), QStringLiteral("UVM_DEC"),
		QStringLiteral("UVM_UNSIGNED"), QStringLiteral("UVM_OCT"),
		QStringLiteral("UVM_HEX"), QStringLiteral("UVM_STRING"),
		QStringLiteral("UVM_TIME")
	};
	return flags;
}

QString leadingWhitespace(const QString &line) {
	int end = 0;
	while (end < line.size()
		&& (line.at(end) == QLatin1Char(' ') || line.at(end) == QLatin1Char('\t')))
		++end;
	return line.left(end);
}

QString indentUnit(int width, bool useTabs) {
	if (useTabs)
		return QStringLiteral("\t");
	return QString(std::max(1, width), QLatin1Char(' '));
}

struct MacroCall {
	bool ok = false;
	QString name;
	QString inner;
};

MacroCall parseBacktickMacro(const QString &trimmed) {
	MacroCall call;
	if (!trimmed.startsWith(QLatin1Char('`')))
		return call;
	int end = 1;
	while (end < trimmed.size()
		&& (trimmed.at(end).isLetterOrNumber() || trimmed.at(end) == QLatin1Char('_')))
		++end;
	call.name = trimmed.mid(1, end - 1);
	call.ok = !call.name.isEmpty();
	if (!call.ok)
		return call;
	while (end < trimmed.size() && trimmed.at(end).isSpace())
		++end;
	if (end < trimmed.size() && trimmed.at(end) == QLatin1Char('(')) {
		int depth = 0;
		int close = -1;
		for (int i = end; i < trimmed.size(); ++i) {
			const QChar ch = trimmed.at(i);
			if (ch == QLatin1Char('('))
				++depth;
			else if (ch == QLatin1Char(')')) {
				--depth;
				if (depth == 0) {
					close = i;
					break;
				}
			}
		}
		if (close > end)
			call.inner = trimmed.mid(end + 1, close - end - 1);
	}
	return call;
}

QStringList splitTopLevel(const QString &text, QChar separator) {
	QStringList result;
	int depth = 0;
	int start = 0;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			--depth;
		else if (ch == separator && depth == 0) {
			result << text.mid(start, i - start).trimmed();
			start = i + 1;
		}
	}
	result << text.mid(start).trimmed();
	return result;
}

/// 去掉声明符末尾的 unpacked 维度（如 `[0:15]`、`[]`、`[int]`），返回拼好的维度串。
QString takeTrailingDimensions(QString *text) {
	QString dimensions;
	while (true) {
		const QString current = text->trimmed();
		if (!current.endsWith(QLatin1Char(']')))
			break;
		int depth = 0;
		int open = -1;
		for (int p = current.size() - 1; p >= 0; --p) {
			const QChar ch = current.at(p);
			if (ch == QLatin1Char(']'))
				++depth;
			else if (ch == QLatin1Char('[')) {
				--depth;
				if (depth == 0) {
					open = p;
					break;
				}
			}
		}
		if (open < 0)
			break;
		dimensions.prepend(current.mid(open));
		*text = current.left(open).trimmed();
	}
	return dimensions;
}

int topLevelAssignment(const QString &text) {
	int depth = 0;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			--depth;
		else if (ch == QLatin1Char('=') && depth == 0) {
			const QChar next = i + 1 < text.size() ? text.at(i + 1) : QChar();
			const QChar prev = i > 0 ? text.at(i - 1) : QChar();
			if (next != QLatin1Char('=') && prev != QLatin1Char('!')
				&& prev != QLatin1Char('<') && prev != QLatin1Char('>')
				&& prev != QLatin1Char('='))
				return i;
		}
	}
	return -1;
}

bool isIdentifierChar(QChar ch) {
	return ch.isLetterOrNumber() || ch == QLatin1Char('_') || ch == QLatin1Char('$');
}

bool isIntegralType(const QString &type) {
	static const QSet<QString> words{
		QStringLiteral("bit"), QStringLiteral("logic"), QStringLiteral("reg"),
		QStringLiteral("int"), QStringLiteral("integer"), QStringLiteral("byte"),
		QStringLiteral("shortint"), QStringLiteral("longint"), QStringLiteral("time"),
		QStringLiteral("wire"), QStringLiteral("uwire")
	};
	const QStringList tokens = type.toLower().split(QRegularExpression(QStringLiteral("[^a-z0-9_]+")),
		Qt::SkipEmptyParts);
	for (const QString &token : tokens) {
		if (words.contains(token))
			return true;
	}
	return false;
}

QString inferredMacro(const UvmField &field) {
	const QString lower = field.type.toLower();
	const bool stringType = lower.contains(QStringLiteral("string"));
	const bool realType = lower.contains(QStringLiteral("real"));
	const bool integral = isIntegralType(lower);
	const QString element = stringType ? QStringLiteral("string")
		: (integral ? QStringLiteral("int") : QStringLiteral("object"));
	if (!field.dimensions.isEmpty()) {
		if (field.dimensions.contains(QLatin1Char('$')))
			return QStringLiteral("uvm_field_queue_%1").arg(element);
		if (field.dimensions.contains(QStringLiteral("[]")))
			return QStringLiteral("uvm_field_array_%1").arg(element);
		return QStringLiteral("uvm_field_sarray_%1").arg(element);
	}
	if (stringType)
		return QStringLiteral("uvm_field_string");
	if (realType)
		return QStringLiteral("uvm_field_real");
	if (integral)
		return QStringLiteral("uvm_field_int");
	return QStringLiteral("uvm_field_object");
}

UvmFieldConfig configForField(const UvmFieldOptions &options, const QString &field) {
	if (options.perField.contains(field))
		return options.perField.value(field);
	UvmFieldConfig config;
	config.flags = options.flags;
	config.radix = options.radix;
	config.extraFlags = options.extraFlags;
	return config;
}

QStringList normalizedFlags(const UvmFieldConfig &config) {
	QStringList result;
	auto append = [&result](const QString &flag) {
		const QString trimmed = flag.trimmed();
		if (!trimmed.isEmpty() && !result.contains(trimmed))
			result << trimmed;
	};
	for (const QString &flag : config.flags)
		append(flag);
	for (const QString &flag : config.extraFlags) {
		for (const QString &part : flag.split(QRegularExpression(QStringLiteral("[|,\\s]+")),
			Qt::SkipEmptyParts))
			append(part);
	}
	if (result.isEmpty())
		result << QStringLiteral("UVM_DEFAULT");
	if (!config.radix.trimmed().isEmpty())
		append(config.radix);
	return result;
}

/// 从现有宏的 flags 片段解析出「常用 flags / 进制 / 其它」。
UvmFieldConfig parseFieldConfig(const QString &macroFlags) {
	UvmFieldConfig config;
	const QStringList parts = macroFlags.split(QRegularExpression(QStringLiteral("[|,]+")));
	for (const QString &raw : parts) {
		const QString token = raw.trimmed();
		if (token.isEmpty())
			continue;
		if (knownRadixFlags().contains(token)) {
			if (config.radix.isEmpty())
				config.radix = token;
		} else if (knownFieldFlags().contains(token)) {
			if (!config.flags.contains(token))
				config.flags << token;
		} else if (!config.extraFlags.contains(token)) {
			config.extraFlags << token;
		}
	}
	return config;
}

QString fieldMacroLine(const UvmField &field, const QStringList &flags) {
	const QString macro = field.hasMacro && !field.macroName.isEmpty()
		? field.macroName : inferredMacro(field);
	QString line = QStringLiteral("`%1(").arg(macro);
	if (field.hasMacro && !field.macroPrefix.trimmed().isEmpty())
		line += field.macroPrefix.trimmed() + QStringLiteral(", ");
	line += field.name + QStringLiteral(", ") + flags.join(QStringLiteral(" | ")) + QStringLiteral(")");
	return line;
}

bool isComponentBase(const QString &line) {
	const QString lower = line.toLower();
	static const QStringList bases{
		QStringLiteral("uvm_component"), QStringLiteral("uvm_test"),
		QStringLiteral("uvm_env"), QStringLiteral("uvm_agent"),
		QStringLiteral("uvm_driver"), QStringLiteral("uvm_monitor"),
		QStringLiteral("uvm_scoreboard"), QStringLiteral("uvm_subscriber"),
		QStringLiteral("uvm_sequencer")
	};
	for (const QString &base : bases) {
		if (lower.contains(base))
			return true;
	}
	return false;
}

QString registrationEndFor(const QString &begin) {
	QString end = begin;
	end.replace(QStringLiteral("_utils_begin"), QStringLiteral("_utils_end"));
	return end;
}

QString serializeLines(const QStringList &lines, const QString &separator) {
	return lines.join(separator);
}

QStringList splitDocument(const QString &text, QString *separator) {
	if (text.contains(QStringLiteral("\r\n"))) {
		*separator = QStringLiteral("\r\n");
		return text.split(QStringLiteral("\r\n"), Qt::KeepEmptyParts);
	}
	if (text.contains(QLatin1Char('\r')) && !text.contains(QLatin1Char('\n'))) {
		*separator = QStringLiteral("\r");
		return text.split(QLatin1Char('\r'), Qt::KeepEmptyParts);
	}
	*separator = QStringLiteral("\n");
	return text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
}

} // namespace

QStringList uvmFieldClassNames(const QString &text) {
	QStringList names;
	const hdl::HdlDocument document = hdl::parseHdl(text);
	for (const hdl::HdlUnit &unit : document.units) {
		if (unit.kind == QLatin1String("class") && !names.contains(unit.name))
			names << unit.name;
	}
	return names;
}

UvmFieldParse parseUvmFieldClass(const QString &text, const QString &className) {
	UvmFieldParse result;
	if (text.isEmpty()) {
		result.error = QStringLiteral("文件为空");
		return result;
	}
	const hdl::HdlDocument document = hdl::parseHdl(text);
	const hdl::HdlUnit *unit = nullptr;
	for (const hdl::HdlUnit &candidate : document.units) {
		if (candidate.kind != QLatin1String("class"))
			continue;
		if (className.isEmpty() || candidate.name == className) {
			unit = &candidate;
			break;
		}
	}
	if (!unit) {
		result.error = className.isEmpty() ? QStringLiteral("当前文件没有 class")
			: QStringLiteral("未找到 class %1").arg(className);
		return result;
	}
	const QString sanitized = hdl::sanitizeHdl(text);
	QStringList sanitizedLines = sanitized.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
	QStringList rawLines = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
	if (sanitizedLines.size() != rawLines.size())
		sanitizedLines = rawLines;
	const int lastLine = std::min(rawLines.size() - 1,
		unit->endLine >= 0 ? unit->endLine : rawLines.size() - 1);

	result.valid = true;
	result.className = unit->name;
	result.classLine = unit->line;
	result.classEndLine = unit->endLine;
	const QString header = rawLines.value(unit->line) + QLatin1Char(' ')
		+ rawLines.value(unit->line + 1);
	result.baseName = header.section(QStringLiteral("extends"), 1)
		.section(QLatin1Char(';'), 0, 0).trimmed();

	int beginLine = -1;
	int endLine = -1;
	QString beginMacro;
	QString endMacro;
	for (int i = unit->line + 1; i < lastLine; ++i) {
		const MacroCall call = parseBacktickMacro(sanitizedLines.value(i).trimmed());
		if (!call.ok)
			continue;
		const QString lower = call.name.toLower();
		const QStringList args = splitTopLevel(call.inner, QLatin1Char(','));
		const bool matchesClass = args.isEmpty() || args.first().trimmed().isEmpty()
			|| args.first().trimmed() == unit->name;
		if (beginLine < 0 && lower.endsWith(QLatin1String("_utils_begin")) && matchesClass) {
			beginLine = i;
			beginMacro = lower;
			continue;
		}
		if (beginLine >= 0 && lower.endsWith(QLatin1String("_utils_end"))) {
			endLine = i;
			endMacro = lower;
			break;
		}
		if (result.registrationLine < 0 && lower.startsWith(QLatin1String("uvm_"))
			&& lower.contains(QLatin1String("_utils")) && !lower.endsWith(QLatin1String("_begin"))
			&& !lower.endsWith(QLatin1String("_end")) && matchesClass) {
			result.registrationLine = i;
		}
	}
	if (beginLine >= 0 && endLine < 0) {
		result.valid = false;
		result.error = QStringLiteral("UVM 注册块缺少 %1")
			.arg(registrationEndFor(beginMacro));
		return result;
	}
	result.hasBlock = beginLine >= 0 && endLine > beginLine;
	result.beginLine = beginLine;
	result.endLine = endLine;
	if (result.hasBlock) {
		result.beginMacro = beginMacro;
		result.endMacro = endMacro;
	} else {
		const QString component = isComponentBase(header) ? QStringLiteral("component")
			: QStringLiteral("object");
		result.beginMacro = QStringLiteral("uvm_%1_utils_begin").arg(component);
		result.endMacro = registrationEndFor(result.beginMacro);
	}

	// 先建立字段表，再把注册块内的 field 宏按实参中的字段名挂上去。
	QVector<UvmField> fields;
	QSet<QString> fieldNames;
	bool inRoutine = false;
	int braceSkip = 0;
	for (int i = unit->line + 1; i < lastLine; ++i) {
		const QString trimmed = sanitizedLines.value(i).trimmed();
		if (trimmed.isEmpty())
			continue;
		if (result.hasBlock && i >= beginLine && i <= endLine)
			continue;
		if (i == result.registrationLine)
			continue;
		if (braceSkip > 0) {
			braceSkip += trimmed.count(QLatin1Char('{')) - trimmed.count(QLatin1Char('}'));
			if (braceSkip <= 0)
				braceSkip = 0;
			continue;
		}
		const QString lower = trimmed.toLower();
		const QString firstWord = QRegularExpression(
			QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)")).match(lower).captured(1);
		if (firstWord == QLatin1String("typedef") || firstWord == QLatin1String("struct")
			|| firstWord == QLatin1String("union") || firstWord == QLatin1String("enum")) {
			// 类型定义与匿名结构体的块体不是字段，整段跳过（与 UvmIndex 的成员口径一致）。
			braceSkip = trimmed.count(QLatin1Char('{')) - trimmed.count(QLatin1Char('}'));
			if (braceSkip < 0)
				braceSkip = 0;
			continue;
		}
		if (lower.startsWith(QLatin1String("constraint ")) || lower.startsWith(QLatin1String("covergroup "))) {
			braceSkip = trimmed.count(QLatin1Char('{')) - trimmed.count(QLatin1Char('}'));
			if (braceSkip <= 0)
				braceSkip = 0;
			continue;
		}
		if (inRoutine) {
			if (lower.startsWith(QLatin1String("endfunction"))
				|| lower.startsWith(QLatin1String("endtask")))
				inRoutine = false;
			continue;
		}
		if (QRegularExpression(QStringLiteral(
			"^(?:(?:virtual|static|extern|pure|automatic|local|protected)\\s+)*(function|task)\\b"))
			.match(trimmed).hasMatch()) {
			inRoutine = true;
			continue;
		}
		static const QSet<QString> skippedPrefixes{
			QStringLiteral("import"), QStringLiteral("export"),
			QStringLiteral("extern"), QStringLiteral("pure"), QStringLiteral("class"),
			QStringLiteral("if"), QStringLiteral("else"), QStringLiteral("for"),
			QStringLiteral("foreach"), QStringLiteral("while"), QStringLiteral("case"),
			QStringLiteral("return"), QStringLiteral("begin"), QStringLiteral("end"),
			QStringLiteral("initial"), QStringLiteral("always"), QStringLiteral("assign"),
			QStringLiteral("parameter"), QStringLiteral("localparam"), QStringLiteral("let"),
			QStringLiteral("default")
		};
		if (skippedPrefixes.contains(firstWord) || lower.startsWith(QLatin1Char('`')))
			continue;
		if (!trimmed.endsWith(QLatin1Char(';')))
			continue;
		// 一条声明可含多个逗号分隔的变量（bit [9:0] a, b），共享类型；
		// 每个声明符各自可带 unpacked 维度与初值。
		const QString declaration = trimmed.left(trimmed.size() - 1).trimmed();
		const QStringList declarators = splitTopLevel(declaration, QLatin1Char(','));
		static const QSet<QString> qualifiers{
			QStringLiteral("rand"), QStringLiteral("randc"), QStringLiteral("local"),
			QStringLiteral("protected"), QStringLiteral("static"), QStringLiteral("const"),
			QStringLiteral("var"), QStringLiteral("automatic")
		};
		QString sharedType;
		bool typeReady = false;
		for (const QString &declarator : declarators) {
			QString code = declarator.trimmed();
			const int assignment = topLevelAssignment(code);
			if (assignment >= 0)
				code = code.left(assignment).trimmed();
			if (!typeReady) {
				bool stripped = true;
				while (stripped) {
					stripped = false;
					const QRegularExpressionMatch match = QRegularExpression(
						QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)\\b")).match(code);
					if (match.hasMatch() && qualifiers.contains(match.captured(1).toLower())) {
						code = code.mid(match.capturedEnd()).trimmed();
						stripped = true;
					}
				}
				if (code.isEmpty())
					break;
			}
			const QString dimensions = takeTrailingDimensions(&code);
			const QRegularExpressionMatch nameMatch = QRegularExpression(
				QStringLiteral("([A-Za-z_][A-Za-z0-9_$]*)\\s*$")).match(code);
			if (!nameMatch.hasMatch()) {
				if (!typeReady)
					break;
				continue;
			}
			const QString name = nameMatch.captured(1);
			if (!typeReady) {
				const QString type = code.left(nameMatch.capturedStart(1)).trimmed();
				if (type.isEmpty())
					break;
				const QString typeLower = type.toLower();
				const QString typeFirstWord = QRegularExpression(
					QStringLiteral("^([A-Za-z_][A-Za-z0-9_]*)")).match(typeLower).captured(1);
				if (skippedPrefixes.contains(typeFirstWord)
					|| typeLower.startsWith(QLatin1String("function"))
					|| typeLower.startsWith(QLatin1String("task"))
					|| typeLower.contains(QLatin1String("constraint"))
					|| typeLower.contains(QLatin1String("covergroup")))
					break;
				// TLM 端口/导出/实现不是 field 自动化的对象。
				if (typeLower.contains(QLatin1String("_port"))
					|| typeLower.contains(QLatin1String("_export"))
					|| typeLower.contains(QLatin1String("_imp"))
					|| typeLower.startsWith(QLatin1String("uvm_tlm")))
					break;
				sharedType = type.simplified();
				typeReady = true;
			}
			if (fieldNames.contains(name))
				continue;
			fieldNames.insert(name);
			UvmField field;
			field.name = name;
			field.type = sharedType;
			field.type += dimensions;
			field.dimensions = dimensions;
			field.line = i;
			fields.append(field);
		}
	}
	QHash<QString, int> fieldIndexByName;
	for (int i = 0; i < fields.size(); ++i)
		fieldIndexByName.insert(fields.at(i).name, i);

	// 解析注册块中的 field 宏。按实参中出现的字段名识别字段，
	// 兼容 uvm_field_enum(T, field, flags) 这种前置类型参数。
	struct ExistingMacro {
		QString name;
		QStringList argsAfterField;
		QStringList argsBeforeField;
		int line = -1;
	};
	QVector<ExistingMacro> existing;
	if (result.hasBlock) {
		for (int i = beginLine + 1; i < endLine; ++i) {
			const MacroCall call = parseBacktickMacro(sanitizedLines.value(i).trimmed());
			if (!call.ok || !call.name.toLower().startsWith(QLatin1String("uvm_field_")))
				continue;
			const QStringList args = splitTopLevel(call.inner, QLatin1Char(','));
			int fieldIndex = -1;
			for (int a = 0; a < args.size(); ++a) {
				if (fieldIndexByName.contains(args.at(a).trimmed())) {
					fieldIndex = a;
					break;
				}
			}
			if (fieldIndex < 0)
				continue;
			ExistingMacro macro;
			macro.name = call.name;
			macro.line = i;
			for (int a = 0; a < args.size(); ++a) {
				if (a < fieldIndex)
					macro.argsBeforeField << args.at(a);
				else if (a > fieldIndex)
					macro.argsAfterField << args.at(a);
			}
			existing.append(macro);
			const int fieldIndexInList = fieldIndexByName.value(args.at(fieldIndex).trimmed(), -1);
			if (fieldIndexInList >= 0) {
				UvmField &field = fields[fieldIndexInList];
				if (!field.hasMacro) {
					field.hasMacro = true;
					field.macroName = macro.name;
					field.macroPrefix = macro.argsBeforeField.join(QStringLiteral(", "));
					field.macroFlags = macro.argsAfterField.join(QStringLiteral(", "));
					field.macroLine = i;
					field.macroIndent = leadingWhitespace(rawLines.value(i));
				}
			}
		}
	}

	// 以第一个已有 field 宏初始化全局 flags/radix。
	if (result.hasBlock) {
		for (const UvmField &field : fields) {
			if (!field.hasMacro)
				continue;
			const QStringList parts = field.macroFlags.split(QLatin1Char('|'));
			for (const QString &raw : parts) {
				const QString token = raw.trimmed();
				if (token.isEmpty())
					continue;
				if (knownRadixFlags().contains(token)) {
					if (result.radix.isEmpty())
						result.radix = token;
				} else if (knownFieldFlags().contains(token)) {
					if (!result.flags.contains(token))
						result.flags << token;
				} else if (!result.extraFlags.contains(token)) {
					result.extraFlags << token;
				}
			}
			break;
		}
	}

	result.fields = fields;
	return result;
}

QString previewUvmFieldBlock(const UvmFieldParse &parse, const UvmFieldOptions &options) {
	if (!parse.valid)
		return parse.error;
	const QString unit = indentUnit(options.indentWidth, options.useTabs);
	const QString beginIndent = unit;
	const QString fieldIndent = unit + unit;
	QStringList lines;
	lines << beginIndent + QStringLiteral("`%1(%2)").arg(options.beginMacro, parse.className);
	QSet<QString> selected;
	for (const QString &name : options.selectedFields)
		selected.insert(name);
	for (const UvmField &field : parse.fields) {
		if (!selected.contains(field.name))
			continue;
		lines << fieldIndent + fieldMacroLine(field, normalizedFlags(configForField(options, field.name)));
	}
	lines << beginIndent + QStringLiteral("`%1").arg(options.endMacro);
	return lines.join(QLatin1Char('\n'));
}

QString updateUvmFieldText(const QString &text, const UvmFieldParse &parse,
	const UvmFieldOptions &options, QString *error) {
	if (error)
		error->clear();
	if (!parse.valid) {
		if (error)
			*error = parse.error;
		return text;
	}
	QSet<QString> selected;
	for (const QString &name : options.selectedFields)
		selected.insert(name);
	QString separator;
	QStringList lines = splitDocument(text, &separator);
	if (parse.classEndLine < 0 || parse.classEndLine >= lines.size()) {
		if (error)
			*error = QStringLiteral("class 没有匹配的 endclass");
		return text;
	}
	QString unit = indentUnit(options.indentWidth, options.useTabs);
	// 优先跟随文件现有缩进：类体首字段 / 注册块内最浅的 field 宏。
	const QString classIndent = leadingWhitespace(lines.value(parse.classLine));
	for (const UvmField &field : parse.fields) {
		if (field.line > parse.classLine && field.line < parse.classEndLine) {
			const QString memberIndent = leadingWhitespace(lines.value(field.line));
			if (memberIndent.size() > classIndent.size()
				&& memberIndent.startsWith(classIndent)) {
				unit = memberIndent.mid(classIndent.size());
			}
			break;
		}
	}
	if (parse.hasBlock) {
		const QString beginIndent = leadingWhitespace(lines.value(parse.beginLine));
		QString inferred;
		for (const UvmField &field : parse.fields) {
			if (!field.hasMacro || field.macroLine < 0)
				continue;
			const QString macroIndent = leadingWhitespace(lines.value(field.macroLine));
			if (macroIndent.size() > beginIndent.size()
				&& macroIndent.startsWith(beginIndent)) {
				const QString suffix = macroIndent.mid(beginIndent.size());
				if (inferred.isEmpty() || suffix.size() < inferred.size())
					inferred = suffix;
			}
		}
		if (!inferred.isEmpty() && inferred.size() <= 8)
			unit = inferred;
	}

	if (parse.hasBlock) {
		if (parse.beginLine < 0 || parse.endLine <= parse.beginLine
			|| parse.endLine >= lines.size()) {
			if (error)
				*error = QStringLiteral("UVM 注册块位置无效");
			return text;
		}
		const QString beginIndent = leadingWhitespace(lines.value(parse.beginLine));
		const QString newFieldIndent = beginIndent + unit;
		QHash<int, QString> replacements;
		QSet<int> removals;
		QSet<QString> withMacro;
		for (const UvmField &field : parse.fields) {
			if (!field.hasMacro || field.macroLine < 0)
				continue;
			withMacro.insert(field.name);
			if (!selected.contains(field.name)) {
				removals.insert(field.macroLine);
				continue;
			}
			replacements.insert(field.macroLine,
				field.macroIndent + fieldMacroLine(field, normalizedFlags(configForField(options, field.name))));
		}
		QStringList output;
		output.reserve(lines.size() + parse.fields.size());
		for (int i = 0; i <= parse.beginLine; ++i)
			output << lines.at(i);
		for (int i = parse.beginLine + 1; i < parse.endLine; ++i) {
			if (removals.contains(i))
				continue;
			output << (replacements.contains(i) ? replacements.value(i) : lines.at(i));
		}
		for (const UvmField &field : parse.fields) {
			if (!selected.contains(field.name) || withMacro.contains(field.name))
				continue;
			output << newFieldIndent + fieldMacroLine(field, normalizedFlags(configForField(options, field.name)));
		}
		for (int i = parse.endLine; i < lines.size(); ++i)
			output << lines.at(i);
		return serializeLines(output, separator);
	}

	// 没有注册块：把字段宏块插入类体；若已有单行 uvm_*_utils(...)，用它换掉，
	// 避免同一个类同时出现 uvm_object_utils 和 uvm_object_utils_begin。
	QString beginMacro = options.beginMacro;
	QString endMacro = options.endMacro;
	if (beginMacro.isEmpty())
		beginMacro = parse.beginMacro;
	if (endMacro.isEmpty())
		endMacro = registrationEndFor(beginMacro);
	if (selected.isEmpty()) {
		if (error)
			*error = QStringLiteral("至少选择一个字段");
		return text;
	}
	QString memberIndent;
	for (const UvmField &field : parse.fields) {
		if (field.line > parse.classLine && field.line < parse.classEndLine) {
			memberIndent = leadingWhitespace(lines.value(field.line));
			if (!memberIndent.isEmpty())
				break;
		}
	}
	if (memberIndent.isEmpty())
		memberIndent = leadingWhitespace(lines.value(parse.classLine)) + unit;
	QStringList block;
	block << memberIndent + QStringLiteral("`%1(%2)").arg(beginMacro, parse.className);
	for (const UvmField &field : parse.fields) {
		if (!selected.contains(field.name))
			continue;
		block << memberIndent + unit + fieldMacroLine(field, normalizedFlags(configForField(options, field.name)));
	}
	block << memberIndent + QStringLiteral("`%1").arg(endMacro);

	QStringList output;
	if (parse.registrationLine >= 0 && parse.registrationLine < lines.size()) {
		for (int i = 0; i < parse.registrationLine; ++i)
			output << lines.at(i);
		output.append(block);
		for (int i = parse.registrationLine + 1; i < lines.size(); ++i)
			output << lines.at(i);
	} else {
		const int insertAt = parse.classEndLine;
		for (int i = 0; i < insertAt; ++i)
			output << lines.at(i);
		output.append(block);
		for (int i = insertAt; i < lines.size(); ++i)
			output << lines.at(i);
	}
	return serializeLines(output, separator);
}

UvmFieldEditorDialog::UvmFieldEditorDialog(const QString &sourceText,
	const QString &initialClass, int indentWidth, bool useTabs, QWidget *parent)
	: UvmFieldEditorDialog(sourceText, sourceText, initialClass, indentWidth, useTabs, parent) {}

UvmFieldEditorDialog::UvmFieldEditorDialog(const QString &sourceText,
	const QString &analysisText, const QString &initialClass, int indentWidth,
	bool useTabs, QWidget *parent)
	: QDialog(parent)
	, m_sourceText(sourceText)
	// 影子必须与原文行号对齐，否则写回会落到错误行；对不上就退回原文。
	, m_analysisText(analysisText.isEmpty()
		|| analysisText.count(QLatin1Char('\n')) != sourceText.count(QLatin1Char('\n'))
		? sourceText : analysisText)
	, m_indentWidth(std::clamp(indentWidth, 1, 16))
	, m_useTabs(useTabs) {
	setWindowTitle(QStringLiteral("UVM Field Editor"));
	setModal(true);
	resize(820, 620);

	auto *layout = new QVBoxLayout(this);
	auto *top = new QHBoxLayout;
	top->addWidget(new QLabel(QStringLiteral("类："), this));
	m_classCombo = new QComboBox(this);
	m_classCombo->setObjectName(QStringLiteral("uvmFieldClassCombo"));
	m_classCombo->setMinimumWidth(180);
	top->addWidget(m_classCombo);
	m_statusLabel = new QLabel(this);
	m_statusLabel->setObjectName(QStringLiteral("uvmFieldStatus"));
	m_statusLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
	top->addWidget(m_statusLabel, 1);
	layout->addLayout(top);

	auto *body = new QHBoxLayout;
	auto *fieldsBox = new QGroupBox(QStringLiteral("Fields"), this);
	auto *fieldsLayout = new QVBoxLayout(fieldsBox);
	m_fieldTree = new QTreeWidget(fieldsBox);
	m_fieldTree->setObjectName(QStringLiteral("uvmFieldTree"));
	m_fieldTree->setColumnCount(2);
	m_fieldTree->setHeaderLabels({ QStringLiteral("字段"), QStringLiteral("类型") });
	m_fieldTree->setRootIsDecorated(false);
	m_fieldTree->setUniformRowHeights(true);
	m_fieldTree->setSelectionMode(QAbstractItemView::ExtendedSelection);
	m_fieldTree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_fieldTree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	fieldsLayout->addWidget(m_fieldTree, 1);
	auto *selectRow = new QHBoxLayout;
	auto *selectAll = new QPushButton(QStringLiteral("Select all"), fieldsBox);
	selectAll->setObjectName(QStringLiteral("uvmFieldSelectAll"));
	auto *selectNone = new QPushButton(QStringLiteral("Deselect all"), fieldsBox);
	selectNone->setObjectName(QStringLiteral("uvmFieldDeselectAll"));
	selectRow->addStretch();
	selectRow->addWidget(selectAll);
	selectRow->addWidget(selectNone);
	fieldsLayout->addLayout(selectRow);
	body->addWidget(fieldsBox, 3);

	auto *right = new QWidget(this);
	auto *rightLayout = new QVBoxLayout(right);
	rightLayout->setContentsMargins(0, 0, 0, 0);
	auto *opsBox = new QGroupBox(QStringLiteral("Field Operations"), right);
	auto *opsGrid = new QGridLayout(opsBox);
	int flagIndex = 0;
	for (const QString &flag : knownFieldFlags()) {
		auto *check = new QCheckBox(flag, opsBox);
		check->setObjectName(QStringLiteral("uvmFieldFlag_%1").arg(flag));
		m_flagChecks.insert(flag, check);
		opsGrid->addWidget(check, flagIndex / 2, flagIndex % 2);
		++flagIndex;
	}
	auto *allOn = new QPushButton(QStringLiteral("All on"), opsBox);
	allOn->setObjectName(QStringLiteral("uvmFieldFlagsAllOn"));
	auto *allOff = new QPushButton(QStringLiteral("All off"), opsBox);
	allOff->setObjectName(QStringLiteral("uvmFieldFlagsAllOff"));
	const int buttonRow = (flagIndex + 1) / 2;
	opsGrid->addWidget(allOn, buttonRow, 0);
	opsGrid->addWidget(allOff, buttonRow, 1);
	auto *scopeNote = new QLabel(QStringLiteral("参数应用到选中变量（可多选）"), opsBox);
	QPalette notePalette = scopeNote->palette();
	notePalette.setColor(QPalette::WindowText, notePalette.color(QPalette::Disabled, QPalette::WindowText));
	scopeNote->setPalette(notePalette);
	opsGrid->addWidget(scopeNote, buttonRow + 1, 0, 1, 2);
	rightLayout->addWidget(opsBox);

	auto *radixBox = new QGroupBox(QStringLiteral("Print Radix"), right);
	auto *radixGrid = new QGridLayout(radixBox);
	int radixIndex = 0;
	for (const QString &flag : knownRadixFlags()) {
		auto *check = new QCheckBox(flag, radixBox);
		check->setObjectName(QStringLiteral("uvmFieldRadix_%1").arg(flag));
		m_radixChecks.insert(flag, check);
		radixGrid->addWidget(check, radixIndex / 2, radixIndex % 2);
		++radixIndex;
	}
	auto *radixClear = new QPushButton(QStringLiteral("Clear"), radixBox);
	radixClear->setObjectName(QStringLiteral("uvmFieldRadixClear"));
	radixGrid->addWidget(radixClear, (radixIndex + 1) / 2, 0, 1, 2);
	rightLayout->addWidget(radixBox);

	auto *extraBox = new QGroupBox(QStringLiteral("其它 flags"), right);
	auto *extraLayout = new QVBoxLayout(extraBox);
	m_extraFlagsEdit = new QLineEdit(extraBox);
	m_extraFlagsEdit->setObjectName(QStringLiteral("uvmFieldExtraFlags"));
	m_extraFlagsEdit->setPlaceholderText(QStringLiteral("例如 UVM_NOCOMPARE | UVM_NODEFPRINT"));
	extraLayout->addWidget(m_extraFlagsEdit);
	rightLayout->addWidget(extraBox);
	rightLayout->addStretch();
	body->addWidget(right, 2);
	layout->addLayout(body, 1);

	auto *registrationBox = new QGroupBox(QStringLiteral("UVM Registration Macro"), this);
	auto *registrationLayout = new QHBoxLayout(registrationBox);
	m_registrationCombo = new QComboBox(registrationBox);
	m_registrationCombo->setObjectName(QStringLiteral("uvmFieldRegistrationCombo"));
	for (const QString &macro : {QStringLiteral("uvm_object_utils_begin"),
		QStringLiteral("uvm_component_utils_begin"),
		QStringLiteral("uvm_object_param_utils_begin"),
		QStringLiteral("uvm_component_param_utils_begin")}) {
		m_registrationCombo->addItem(macro, macro);
	}
	registrationLayout->addWidget(m_registrationCombo, 1);
	layout->addWidget(registrationBox);

	m_preview = new QPlainTextEdit(this);
	m_preview->setObjectName(QStringLiteral("uvmFieldPreview"));
	m_preview->setReadOnly(true);
	m_preview->setMaximumHeight(130);
	QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
	mono.setPointSizeF(std::max(8.0, font().pointSizeF() - 0.5));
	m_preview->setFont(mono);
	m_preview->setStyleSheet(QStringLiteral(
		"QPlainTextEdit { background: #e6f7e6; color: #183a22;"
		" border: 1px solid #a8d8a8; padding: 3px; }"));
	layout->addWidget(m_preview);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel | QDialogButtonBox::Ok, this);
	buttons->button(QDialogButtonBox::Ok)->setObjectName(QStringLiteral("uvmFieldApply"));
	layout->addWidget(buttons);

	const QStringList classes = uvmFieldClassNames(m_analysisText);
	{
		const QSignalBlocker blocker(m_classCombo);
		for (const QString &name : classes)
			m_classCombo->addItem(name, name);
		if (!classes.isEmpty()) {
			int index = classes.indexOf(initialClass);
			if (index < 0)
				index = 0;
			m_classCombo->setCurrentIndex(index);
		}
	}

	connect(buttons, &QDialogButtonBox::accepted, this, &UvmFieldEditorDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	connect(m_classCombo, qOverload<int>(&QComboBox::currentIndexChanged), this,
		[this](int index) {
			const QString name = m_classCombo->itemData(index).toString();
			if (!name.isEmpty() && name != m_parse.className)
				rebuildForClass(name);
		});
	connect(m_registrationCombo, qOverload<int>(&QComboBox::currentIndexChanged),
		this, [this](int) { updatePreview(); });
	connect(m_extraFlagsEdit, &QLineEdit::textChanged, this,
		[this](const QString &) { applySelectedExtraFlags(); });
	connect(m_fieldTree, &QTreeWidget::itemSelectionChanged, this,
		[this] { loadConfigForSelection(); });
	connect(m_fieldTree, &QTreeWidget::itemChanged, this,
		[this](QTreeWidgetItem *, int) { updatePreview(); });
	connect(selectAll, &QPushButton::clicked, this, [this] {
		{
			const QSignalBlocker blocker(m_fieldTree);
			for (int i = 0; i < m_fieldTree->topLevelItemCount(); ++i)
				m_fieldTree->topLevelItem(i)->setCheckState(0, Qt::Checked);
		}
		updatePreview();
	});
	connect(selectNone, &QPushButton::clicked, this, [this] {
		{
			const QSignalBlocker blocker(m_fieldTree);
			for (int i = 0; i < m_fieldTree->topLevelItemCount(); ++i)
				m_fieldTree->topLevelItem(i)->setCheckState(0, Qt::Unchecked);
		}
		updatePreview();
	});
	connect(allOn, &QPushButton::clicked, this, [this] {
		for (QCheckBox *check : m_flagChecks) {
			const QSignalBlocker blocker(check);
			check->setChecked(true);
		}
		applyAllFlags(true);
	});
	connect(allOff, &QPushButton::clicked, this, [this] {
		for (QCheckBox *check : m_flagChecks) {
			const QSignalBlocker blocker(check);
			check->setChecked(false);
		}
		applyAllFlags(false);
	});
	connect(radixClear, &QPushButton::clicked, this, [this] {
		for (QCheckBox *check : m_radixChecks) {
			const QSignalBlocker blocker(check);
			check->setChecked(false);
		}
		applySelectedRadix(QString());
	});
	for (auto it = m_flagChecks.cbegin(); it != m_flagChecks.cend(); ++it) {
		const QString flag = it.key();
		connect(it.value(), &QCheckBox::toggled, this,
			[this, flag](bool checked) { applySelectedFlag(flag, checked); });
	}
	for (QCheckBox *check : m_radixChecks) {
		connect(check, &QCheckBox::toggled, this, [this, check](bool checked) {
			if (checked) {
				for (QCheckBox *other : m_radixChecks) {
					if (other == check)
						continue;
					const QSignalBlocker blocker(other);
					other->setChecked(false);
				}
			}
			if (checked)
				applySelectedRadix(check->text());
			else
				applySelectedRadix(QString());
		});
	}

	if (!classes.isEmpty()) {
		rebuildForClass(m_classCombo->currentData().toString());
	} else {
		m_parse.valid = false;
		m_parse.error = QStringLiteral("当前文件没有 class");
		updatePreview();
		buttons->button(QDialogButtonBox::Ok)->setEnabled(false);
	}
}

void UvmFieldEditorDialog::rebuildForClass(const QString &className) {
	m_parse = parseUvmFieldClass(m_analysisText, className);
	m_fieldTree->clear();
	if (!m_parse.valid) {
		m_registrationCombo->setEnabled(false);
		updatePreview();
		return;
	}
	m_fieldConfigs.clear();
	for (const UvmField &field : m_parse.fields) {
		UvmFieldConfig config;
		if (field.hasMacro) {
			config = parseFieldConfig(field.macroFlags);
			if (config.flags.isEmpty() && config.radix.isEmpty()
				&& config.extraFlags.isEmpty()) {
				config.flags << QStringLiteral("UVM_DEFAULT");
			}
		} else {
			config.flags << QStringLiteral("UVM_DEFAULT");
		}
		m_fieldConfigs.insert(field.name, config);
	}
	{
		const QSignalBlocker blocker(m_registrationCombo);
		QString begin = m_parse.beginMacro;
		if (begin.isEmpty())
			begin = QStringLiteral("uvm_object_utils_begin");
		int index = m_registrationCombo->findData(begin);
		if (index < 0) {
			m_registrationCombo->addItem(begin, begin);
			index = m_registrationCombo->count() - 1;
		}
		m_registrationCombo->setCurrentIndex(index);
	}
	m_registrationCombo->setEnabled(!m_parse.hasBlock);
	m_registrationCombo->setToolTip(m_parse.hasBlock
		? QStringLiteral("现有注册块保持不变；只更新块内的 field 宏")
		: QStringLiteral("创建新的 %1 注册块").arg(m_parse.beginMacro));
	{
		const QSignalBlocker blocker(m_fieldTree);
		for (const UvmField &field : m_parse.fields) {
			auto *item = new QTreeWidgetItem(m_fieldTree);
			item->setText(0, field.name);
			item->setText(1, field.type);
			item->setData(0, Qt::UserRole, field.name);
			item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
			item->setCheckState(0,
				(field.hasMacro || !m_parse.hasBlock) ? Qt::Checked : Qt::Unchecked);
			item->setToolTip(0, field.hasMacro
				? QStringLiteral("已注册：`%1(%2)")
					.arg(field.macroName, field.macroFlags)
				: QStringLiteral("未注册"));
		}
	}
	m_fieldTree->resizeColumnToContents(0);
	if (m_fieldTree->topLevelItemCount() > 0) {
		m_fieldTree->setCurrentItem(m_fieldTree->topLevelItem(0));
		loadConfigForSelection();
	}
	updatePreview();
}

void UvmFieldEditorDialog::populateFlags(const UvmFieldConfig &config) {
	m_syncingControls = true;
	for (auto it = m_flagChecks.cbegin(); it != m_flagChecks.cend(); ++it) {
		const QSignalBlocker blocker(it.value());
		it.value()->setChecked(config.flags.contains(it.key()));
	}
	if (config.flags.isEmpty() && config.radix.isEmpty() && config.extraFlags.isEmpty()) {
		if (QCheckBox *defaults = m_flagChecks.value(QStringLiteral("UVM_DEFAULT"))) {
			const QSignalBlocker blocker(defaults);
			defaults->setChecked(true);
		}
	}
	for (auto it = m_radixChecks.cbegin(); it != m_radixChecks.cend(); ++it) {
		const QSignalBlocker blocker(it.value());
		it.value()->setChecked(config.radix == it.key());
	}
	{
		QSignalBlocker blocker(m_extraFlagsEdit);
		QStringList extra = config.extraFlags;
		if (!config.radix.isEmpty() && !knownRadixFlags().contains(config.radix))
			extra << config.radix;
		m_extraFlagsEdit->setText(extra.join(QStringLiteral(" ")));
	}
	m_syncingControls = false;
}

QStringList UvmFieldEditorDialog::selectedRowFields() const {
	QStringList names;
	for (const QTreeWidgetItem *item : m_fieldTree->selectedItems())
		names << item->text(0);
	if (names.isEmpty() && m_fieldTree->currentItem())
		names << m_fieldTree->currentItem()->text(0);
	return names;
}

void UvmFieldEditorDialog::loadConfigForSelection() {
	if (m_syncingControls)
		return;
	const QTreeWidgetItem *item = m_fieldTree->currentItem();
	if (!item)
		return;
	populateFlags(m_fieldConfigs.value(item->text(0)));
}

UvmFieldConfig &UvmFieldEditorDialog::configForEdit(const QString &name) {
	auto it = m_fieldConfigs.find(name);
	if (it == m_fieldConfigs.end()) {
		UvmFieldConfig config;
		config.flags << QStringLiteral("UVM_DEFAULT");
		it = m_fieldConfigs.insert(name, config);
	}
	return it.value();
}

void UvmFieldEditorDialog::applySelectedFlag(const QString &flag, bool enabled) {
	if (m_syncingControls)
		return;
	for (const QString &name : selectedRowFields()) {
		UvmFieldConfig &config = configForEdit(name);
		config.flags.removeAll(flag);
		if (enabled)
			config.flags << flag;
	}
	updatePreview();
}

void UvmFieldEditorDialog::applySelectedRadix(const QString &radix) {
	if (m_syncingControls)
		return;
	for (const QString &name : selectedRowFields())
		configForEdit(name).radix = radix;
	updatePreview();
}

void UvmFieldEditorDialog::applySelectedExtraFlags() {
	if (m_syncingControls)
		return;
	const QString extra = m_extraFlagsEdit->text().trimmed();
	QStringList parts;
	if (!extra.isEmpty()) {
		parts = extra.split(QRegularExpression(QStringLiteral("[|,\\s]+")),
			Qt::SkipEmptyParts);
	}
	for (const QString &name : selectedRowFields())
		configForEdit(name).extraFlags = parts;
	updatePreview();
}

void UvmFieldEditorDialog::applyAllFlags(bool enabled) {
	if (m_syncingControls)
		return;
	for (const QString &name : selectedRowFields()) {
		UvmFieldConfig &config = configForEdit(name);
		config.flags = enabled ? knownFieldFlags() : QStringList();
	}
	updatePreview();
}

QStringList UvmFieldEditorDialog::selectedFields() const {
	QStringList result;
	for (int i = 0; i < m_fieldTree->topLevelItemCount(); ++i) {
		const QTreeWidgetItem *item = m_fieldTree->topLevelItem(i);
		if (item->checkState(0) == Qt::Checked)
			result << item->data(0, Qt::UserRole).toString();
	}
	return result;
}

UvmFieldOptions UvmFieldEditorDialog::currentOptions() const {
	UvmFieldOptions options;
	options.selectedFields = selectedFields();
	options.perField = m_fieldConfigs;
	options.indentWidth = m_indentWidth;
	options.useTabs = m_useTabs;
	for (const QString &flag : knownFieldFlags()) {
		QCheckBox *check = m_flagChecks.value(flag);
		if (check && check->isChecked())
			options.flags << flag;
	}
	for (const QString &flag : knownRadixFlags()) {
		QCheckBox *check = m_radixChecks.value(flag);
		if (check && check->isChecked()) {
			options.radix = flag;
			break;
		}
	}
	for (const QString &part : m_extraFlagsEdit->text().split(
		QRegularExpression(QStringLiteral("[|,\\s]+")), Qt::SkipEmptyParts))
		options.extraFlags << part;
	if (m_parse.hasBlock) {
		options.beginMacro = m_parse.beginMacro;
		options.endMacro = m_parse.endMacro;
	} else {
		options.beginMacro = m_registrationCombo->currentData().toString();
		if (options.beginMacro.isEmpty())
			options.beginMacro = m_parse.beginMacro;
		options.endMacro = registrationEndFor(options.beginMacro);
	}
	return options;
}

void UvmFieldEditorDialog::updatePreview() {
	if (!m_parse.valid) {
		m_statusLabel->setText(QStringLiteral("无法编辑：%1").arg(m_parse.error));
		m_preview->setPlainText(m_parse.error);
		return;
	}
	const UvmFieldOptions options = currentOptions();
	int registered = 0;
	for (const UvmField &field : m_parse.fields) {
		if (field.hasMacro)
			++registered;
	}
	m_statusLabel->setText(QStringLiteral("类 %1 · 已注册 %2/%3 · 选中 %4")
		.arg(m_parse.className).arg(registered).arg(m_parse.fields.size())
		.arg(options.selectedFields.size()));
	m_preview->setPlainText(previewUvmFieldBlock(m_parse, options));
}

void UvmFieldEditorDialog::accept() {
	if (!m_parse.valid) {
		QMessageBox::warning(this, QStringLiteral("UVM 字段编辑器"), m_parse.error);
		return;
	}
	const UvmFieldOptions options = currentOptions();
	if (options.selectedFields.isEmpty() && !m_parse.hasBlock) {
		QMessageBox::warning(this, QStringLiteral("UVM 字段编辑器"),
			QStringLiteral("至少选择一个要注册的字段。"));
		return;
	}
	QString error;
	const QString updated = updateUvmFieldText(m_sourceText, m_parse, options, &error);
	if (!error.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("UVM 字段编辑器"), error);
		return;
	}
	m_updatedText = updated;
	QDialog::accept();
}

} // namespace svedit::uvm
