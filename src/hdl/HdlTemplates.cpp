#include "hdl/HdlTemplates.h"

#include "settings/AppSettings.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSet>

#include <algorithm>

namespace svedit::hdl {
namespace {

constexpr int kMaxTemplateFiles = 200;
constexpr qint64 kMaxTemplateBytes = 64 * 1024;

QString groupForFile(const QDir &base, const QString &path) {
	const QString relative = base.relativeFilePath(path);
	const QString first = relative.section(QLatin1Char('/'), 0, 0);
	return first == relative || first.isEmpty() ? QStringLiteral("自定义") : first;
}

QString triggerStem(const QFileInfo &info) {
	QString stem = info.completeBaseName();
	for (const QString &suffix : {QStringLiteral(".sv"), QStringLiteral(".v"),
		QStringLiteral(".svh"), QStringLiteral(".vh")}) {
		if (stem.endsWith(suffix, Qt::CaseInsensitive)) {
			stem.chop(suffix.size());
			break;
		}
	}
	return stem.isEmpty() ? info.completeBaseName() : stem;
}

bool readTemplateText(const QString &path, QString *text, QString *error) {
	const QFileInfo info(path);
	if (info.size() <= 0 || info.size() > kMaxTemplateBytes) {
		*error = QStringLiteral("模板/片段过大或为空：%1").arg(info.fileName());
		return false;
	}
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		*error = QStringLiteral("无法读取模板：%1").arg(info.fileName());
		return false;
	}
	QString content = QString::fromUtf8(file.readAll());
	if (content.startsWith(QChar(0xfeff)))
		content.remove(0, 1);
	if (content.trimmed().isEmpty())
		return false;
	*text = content;
	return true;
}

/// 读取代码块首行的语言元数据并把它从正文里去掉；没有可识别的 lang 时整行保留。
QString takeSnippetLanguage(QString *text) {
	const int newline = text->indexOf(QLatin1Char('\n'));
	const QString first = newline < 0 ? *text : text->left(newline);
	if (!first.startsWith(QStringLiteral("// svedit:"), Qt::CaseInsensitive))
		return QString();
	const QString meta = first.mid(QStringLiteral("// svedit:").size()).trimmed();
	QString language;
	for (const QString &part : meta.split(QLatin1Char(';'))) {
		const QString token = part.trimmed();
		if (!token.startsWith(QStringLiteral("lang="), Qt::CaseInsensitive))
			continue;
		const QString value = token.mid(5).trimmed().toLower();
		if (value == QLatin1String("sv") || value == QLatin1String("systemverilog"))
			language = QStringLiteral("sv");
		else if (value == QLatin1String("verilog") || value == QLatin1String("v"))
			language = QStringLiteral("verilog");
	}
	if (language.isEmpty())
		return QString();
	if (newline < 0)
		text->clear();
	else
		text->remove(0, newline + 1);
	return language;
}

QString templateReadmeText() {
	return QStringLiteral(
		"# SVEdit 模板与代码块目录\n"
		"\n"
		"把文件放在本目录即可扩展 Ctrl+Space 与“插入”菜单。\n"
		"子目录名会作为分组显示；单文件最大 64 KiB，模板/片段各自最多扫描 200 个。\n"
		"\n"
		"## *.snippet：代码块片段\n"
		"\n"
		"- 文件名（不含后缀）就是触发词，例如 `my_case.snippet` 在输入 `my_case` 时出现。\n"
		"- `${name}` 是 Tab 停靠点；展开后默认文本被选中，Tab/Shift+Tab 在停靠点间跳转，Esc 退出。\n"
		"- 同名 `${name}` 会联动：修改任一处，其余同名占位符同步更新；Tab 对每个名字只停一次。\n"
		"- 行首每多一个 `>` 表示在基缩进上多一级；缩进单位跟随编辑器设置。\n"
		"- 可选首行 `// svedit: lang=sv` 或 `// svedit: lang=verilog` 限定语言；\n"
		"  该行只作元数据，不会进入插入文本。\n"
		"- 例：\n"
		"\n"
		"```systemverilog\n"
		"// svedit: lang=sv\n"
		"always_ff @(posedge ${clk} or negedge ${rst_n}) begin\n"
		">if (!${rst_n}) begin\n"
		">>${body}\n"
		">end\n"
		"end\n"
		"```\n"
		"\n"
		"这里两处 `${rst_n}` 会一起改；`${clk}`、`${rst_n}`、`${body}` 各按一次 Tab。\n"
		"\n"
		"用户片段排在同名内置片段之前；可在“设置 → 模板”隐藏同名内置项。\n"
		"\n"
		"## *.tmpl：插入模板\n"
		"\n"
		"- 文件名是标题，子目录是分组。\n"
		"- `${name}` 在插入时替换成你输入的名称；同样会出现在 Ctrl+Space 的“模板”候选里。\n"
		"- 例：`my_module.tmpl` 内容可以是 `module ${name}; ... endmodule`。\n"
		"\n"
		"## 同名与导出\n"
		"\n"
		"- “设置 → 模板”提供“同名触发词时隐藏内置项”和“导出内置模板与代码块”。\n"
		"- 模板导出到 `templates/`，代码块导出到 `snippets/`；导出不会覆盖已有文件。\n"
		"- 修改文件后会自动重新扫描；也可用“插入 → 重新扫描模板/代码块”。\n");
}

const QVector<HdlTemplate> &builtinTemplates() {
	static const QVector<HdlTemplate> list = {
		{QStringLiteral("module"), QStringLiteral("HDL"), QStringLiteral("module 骨架"), QStringLiteral(
			"module ${name} #(\n"
			"    parameter int WIDTH = 8\n"
			") (\n"
			"    input  logic             clk,\n"
			"    input  logic             rst_n,\n"
			"    input  logic [WIDTH-1:0] din,\n"
			"    output logic [WIDTH-1:0] dout\n"
			");\n"
			"\n"
			"endmodule\n"), true},
		{QStringLiteral("interface"), QStringLiteral("HDL"), QStringLiteral("interface 骨架"), QStringLiteral(
			"interface ${name} #(\n"
			"    parameter int WIDTH = 8\n"
			") ();\n"
			"    logic             clk;\n"
			"    logic             rst_n;\n"
			"    logic [WIDTH-1:0] data;\n"
			"\n"
			"    modport master (output data, input clk, rst_n);\n"
			"    modport slave  (input  data, input clk, rst_n);\n"
			"endinterface\n"), true},
		{QStringLiteral("package"), QStringLiteral("HDL"), QStringLiteral("package 骨架"), QStringLiteral(
			"package ${name};\n"
			"    localparam int WIDTH = 8;\n"
			"\n"
			"endpackage\n"), true},
		{QStringLiteral("always_ff"), QStringLiteral("HDL"), QStringLiteral("always_ff 时序块"), QStringLiteral(
			"always_ff @(posedge clk or negedge rst_n) begin\n"
			"    if (!rst_n) begin\n"
			"        // 复位\n"
			"    end else begin\n"
			"        // 更新\n"
			"    end\n"
			"end\n"), false},
		{QStringLiteral("always_comb"), QStringLiteral("HDL"), QStringLiteral("always_comb 组合块"), QStringLiteral(
			"always_comb begin\n"
			"    // 组合逻辑\n"
			"end\n"), false},
		{QStringLiteral("function"), QStringLiteral("HDL"), QStringLiteral("function"), QStringLiteral(
			"function automatic logic ${name}(input logic a, input logic b);\n"
			"    return a & b;\n"
			"endfunction\n"), true},
		{QStringLiteral("task"), QStringLiteral("HDL"), QStringLiteral("task"), QStringLiteral(
			"task ${name}();\n"
			"endtask\n"), true},

		{QStringLiteral("uvm_test"), QStringLiteral("UVM"), QStringLiteral("uvm_test"), QStringLiteral(
			"class ${name} extends uvm_test;\n"
			"    `uvm_component_utils(${name})\n"
			"\n"
			"    function new(string name, uvm_component parent);\n"
			"        super.new(name, parent);\n"
			"    endfunction\n"
			"endclass\n"), true},
		{QStringLiteral("uvm_env"), QStringLiteral("UVM"), QStringLiteral("uvm_env"), QStringLiteral(
			"class ${name} extends uvm_env;\n"
			"    `uvm_component_utils(${name})\n"
			"\n"
			"    function new(string name, uvm_component parent);\n"
			"        super.new(name, parent);\n"
			"    endfunction\n"
			"endclass\n"), true},
		{QStringLiteral("uvm_agent"), QStringLiteral("UVM"), QStringLiteral("uvm_agent"), QStringLiteral(
			"class ${name} extends uvm_agent;\n"
			"    `uvm_component_utils(${name})\n"
			"\n"
			"    function new(string name, uvm_component parent);\n"
			"        super.new(name, parent);\n"
			"    endfunction\n"
			"endclass\n"), true},
		{QStringLiteral("uvm_driver"), QStringLiteral("UVM"), QStringLiteral("uvm_driver"), QStringLiteral(
			"class ${name} extends uvm_driver #(uvm_sequence_item);\n"
			"    `uvm_component_utils(${name})\n"
			"\n"
			"    function new(string name, uvm_component parent);\n"
			"        super.new(name, parent);\n"
			"    endfunction\n"
			"endclass\n"), true},
		{QStringLiteral("uvm_monitor"), QStringLiteral("UVM"), QStringLiteral("uvm_monitor"), QStringLiteral(
			"class ${name} extends uvm_monitor;\n"
			"    `uvm_component_utils(${name})\n"
			"\n"
			"    function new(string name, uvm_component parent);\n"
			"        super.new(name, parent);\n"
			"    endfunction\n"
			"endclass\n"), true},
		{QStringLiteral("uvm_scoreboard"), QStringLiteral("UVM"), QStringLiteral("uvm_scoreboard"), QStringLiteral(
			"class ${name} extends uvm_scoreboard;\n"
			"    `uvm_component_utils(${name})\n"
			"\n"
			"    function new(string name, uvm_component parent);\n"
			"        super.new(name, parent);\n"
			"    endfunction\n"
			"endclass\n"), true},
		{QStringLiteral("uvm_sequence"), QStringLiteral("UVM"), QStringLiteral("uvm_sequence"), QStringLiteral(
			"class ${name} extends uvm_sequence #(uvm_sequence_item);\n"
			"    `uvm_object_utils(${name})\n"
			"\n"
			"    function new(string name = \"${name}\");\n"
			"        super.new(name);\n"
			"    endfunction\n"
			"endclass\n"), true},

		{QStringLiteral("phase_build"), QStringLiteral("片段"), QStringLiteral("build_phase"), QStringLiteral(
			"virtual function void build_phase(uvm_phase phase);\n"
			"    super.build_phase(phase);\n"
			"endfunction\n"), false},
		{QStringLiteral("phase_connect"), QStringLiteral("片段"), QStringLiteral("connect_phase"), QStringLiteral(
			"virtual function void connect_phase(uvm_phase phase);\n"
			"    super.connect_phase(phase);\n"
			"endfunction\n"), false},
		{QStringLiteral("phase_run"), QStringLiteral("片段"), QStringLiteral("run_phase"), QStringLiteral(
			"virtual task run_phase(uvm_phase phase);\n"
			"    phase.raise_objection(this);\n"
			"    // 激励\n"
			"    phase.drop_objection(this);\n"
			"endtask\n"), false},
		{QStringLiteral("macro_info"), QStringLiteral("片段"), QStringLiteral("uvm_info / warning / error"), QStringLiteral(
			"`uvm_info(get_type_name(), $sformatf(\"...\"), UVM_MEDIUM)\n"
			"`uvm_warning(get_type_name(), \"...\")\n"
			"`uvm_error(get_type_name(), \"...\")\n"), false},
		{QStringLiteral("macro_config_set"), QStringLiteral("片段"), QStringLiteral("uvm_config_db::set"), QStringLiteral(
			"uvm_config_db#(virtual ${name})::set(this, \"*\", \"vif\", vif);\n"), true},
		{QStringLiteral("macro_config_get"), QStringLiteral("片段"), QStringLiteral("uvm_config_db::get"), QStringLiteral(
			"if (!uvm_config_db#(virtual ${name})::get(this, \"\", \"vif\", vif))\n"
			"    `uvm_fatal(get_type_name(), \"未拿到 vif\")\n"), true},
	};
	return list;
}

QVector<HdlTemplate> &allTemplates() {
	static QVector<HdlTemplate> list = builtinTemplates();
	return list;
}

QVector<HdlSnippet> &allSnippets() {
	static QVector<HdlSnippet> list;
	return list;
}

QString userError;

} // namespace

const QVector<HdlTemplate> &templates() {
	return allTemplates();
}

const QVector<HdlSnippet> &userSnippets() {
	return allSnippets();
}

const QVector<BuiltinSnippet> &builtinSnippets() {
	static const QVector<BuiltinSnippet> list = {
		{QStringLiteral("case"), QStringLiteral("case…endcase 块"),
			QStringLiteral("case (${expr})\n>${label}: begin\n>>${body}\n>end\nendcase"), QString()},
		{QStringLiteral("casex"), QStringLiteral("casex…endcase 块"),
			QStringLiteral("casex (${expr})\n>${label}: begin\n>>${body}\n>end\nendcase"), QString()},
		{QStringLiteral("casez"), QStringLiteral("casez…endcase 块"),
			QStringLiteral("casez (${expr})\n>${label}: begin\n>>${body}\n>end\nendcase"), QString()},
		{QStringLiteral("if"), QStringLiteral("if…begin…end 块"),
			QStringLiteral("if (${cond}) begin\n>${body}\nend"), QString()},
		{QStringLiteral("for"), QStringLiteral("for…begin…end 循环"),
			QStringLiteral("for (${init}; ${cond}; ${step}) begin\n>${body}\nend"), QString()},
		{QStringLiteral("while"), QStringLiteral("while…begin…end 循环"),
			QStringLiteral("while (${cond}) begin\n>${body}\nend"), QString()},
		{QStringLiteral("forever"), QStringLiteral("forever…begin…end 块"),
			QStringLiteral("forever begin\n>${body}\nend"), QString()},
		{QStringLiteral("begin"), QStringLiteral("begin…end 块"),
			QStringLiteral("begin\n>${body}\nend"), QString()},
		{QStringLiteral("initial"), QStringLiteral("initial…begin…end 块"),
			QStringLiteral("initial begin\n>${body}\nend"), QString()},
		{QStringLiteral("always"), QStringLiteral("always 块"),
			QStringLiteral("always @(${sens}) begin\n>${body}\nend"), QStringLiteral("verilog")},
		{QStringLiteral("always_ff"), QStringLiteral("always_ff 时序块"),
			QStringLiteral("always_ff @(posedge ${clk}) begin\n>${body}\nend"), QStringLiteral("sv")},
		{QStringLiteral("always_comb"), QStringLiteral("always_comb 组合块"),
			QStringLiteral("always_comb begin\n>${body}\nend"), QStringLiteral("sv")},
		{QStringLiteral("task"), QStringLiteral("task…endtask 定义"),
			QStringLiteral("task ${name}();\n>${body}\nendtask"), QString()},
		{QStringLiteral("function"), QStringLiteral("function…endfunction 定义"),
			QStringLiteral("function ${ret} ${name}();\n>${body}\nendfunction"), QString()},
	};
	return list;
}

bool snippetMatchesLanguage(const QString &language, bool systemVerilog) {
	const QString normalized = language.trimmed().toLower();
	if (normalized.isEmpty())
		return true;
	if (normalized == QLatin1String("sv") || normalized == QLatin1String("systemverilog"))
		return systemVerilog;
	if (normalized == QLatin1String("verilog") || normalized == QLatin1String("v"))
		return !systemVerilog;
	return true;
}

QString defaultUserTemplateDirectory() {
	return QDir(QFileInfo(SettingsStore::defaultPath()).absolutePath())
		.filePath(QStringLiteral("templates"));
}

QString templateTrigger(const HdlTemplate &entry) {
	if (entry.id.startsWith(QLatin1String("user:")))
		return triggerStem(QFileInfo(entry.id.mid(5)));
	return entry.id;
}

void reloadUserTemplates(const QString &directory, QString *error) {
	userError.clear();
	QVector<HdlTemplate> userTemplates;
	QVector<HdlSnippet> snippets;
	QDir base(directory);
	if (base.exists()) {
		QDirIterator iterator(directory,
			{QStringLiteral("*.tmpl"), QStringLiteral("*.snippet")},
			QDir::Files | QDir::Readable, QDirIterator::Subdirectories);
		const auto noteError = [](const QString &message) {
			if (userError.isEmpty())
				userError = message;
			else
				userError += QLatin1Char('\n') + message;
		};
		while (iterator.hasNext()) {
			const QString path = iterator.next();
			const QFileInfo info(path);
			const bool snippet = info.suffix().compare(QLatin1String("snippet"),
				Qt::CaseInsensitive) == 0;
			if ((snippet ? snippets.size() : userTemplates.size()) >= kMaxTemplateFiles)
				continue;
			QString text;
			QString readError;
			if (!readTemplateText(path, &text, &readError)) {
				if (!readError.isEmpty())
					noteError(readError);
				continue;
			}
			const QString group = groupForFile(base, path);
			if (snippet) {
				const QString trigger = triggerStem(info);
				if (trigger.isEmpty())
					continue;
				const QString language = takeSnippetLanguage(&text);
				if (text.trimmed().isEmpty())
					continue;
				snippets.append({QStringLiteral("user:") + base.relativeFilePath(path),
					group, trigger, text, language});
			} else {
				userTemplates.append(HdlTemplate{QStringLiteral("user:")
					+ base.relativeFilePath(path), group, info.completeBaseName(), text,
					text.contains(QStringLiteral("${name}"))});
			}
		}
	}
	std::sort(userTemplates.begin(), userTemplates.end(), [](const HdlTemplate &a,
		const HdlTemplate &b) {
		if (a.group != b.group) return a.group < b.group;
		if (a.title != b.title) return a.title < b.title;
		return a.id < b.id;
	});
	std::sort(snippets.begin(), snippets.end(), [](const HdlSnippet &a, const HdlSnippet &b) {
		if (a.group != b.group) return a.group < b.group;
		if (a.trigger != b.trigger) return a.trigger < b.trigger;
		return a.id < b.id;
	});
	auto &all = allTemplates();
	all = builtinTemplates();
	all += userTemplates;
	allSnippets() = snippets;
	if (error)
		*error = userError;
}

QString userTemplatesError() {
	return userError;
}

bool ensureUserTemplateReadme(const QString &directory, QString *error) {
	if (!QDir().mkpath(directory)) {
		if (error)
			*error = QStringLiteral("无法创建模板目录：%1").arg(directory);
		return false;
	}
	const QString path = QDir(directory).filePath(QStringLiteral("README.md"));
	if (QFileInfo::exists(path))
		return true;
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		if (error)
			*error = QStringLiteral("无法写入模板说明：%1").arg(path);
		return false;
	}
	const QByteArray data = templateReadmeText().toUtf8();
	if (file.write(data) != data.size() || !file.flush()) {
		if (error)
			*error = QStringLiteral("无法写入模板说明：%1").arg(path);
		return false;
	}
	return true;
}

TemplateExportResult exportBuiltinTemplates(const QString &directory) {
	TemplateExportResult result;
	if (!QDir().mkpath(directory)) {
		result.failed << QStringLiteral("无法创建模板目录：%1").arg(directory);
		return result;
	}
	QString readmeError;
	if (!ensureUserTemplateReadme(directory, &readmeError) && !readmeError.isEmpty())
		result.failed << readmeError;

	const auto writeFile = [](const QString &path, const QByteArray &data) {
		QSaveFile file(path);
		if (!file.open(QIODevice::WriteOnly))
			return false;
		if (file.write(data) != data.size() || !file.commit()) {
			file.cancelWriting();
			return false;
		}
		return true;
	};

	const QString templatesDir = QDir(directory).filePath(QStringLiteral("templates"));
	if (!QDir().mkpath(templatesDir)) {
		result.failed << QStringLiteral("无法创建模板导出目录：%1").arg(templatesDir);
	} else {
		for (const HdlTemplate &entry : builtinTemplates()) {
			if (entry.id.isEmpty() || entry.id.contains(QLatin1Char('/'))
				|| entry.id.contains(QLatin1Char('\\'))) {
				result.failed << QStringLiteral("内置模板 id 不可用作文件名：%1").arg(entry.id);
				continue;
			}
			const QString path = QDir(templatesDir).filePath(entry.id + QStringLiteral(".tmpl"));
			if (QFileInfo::exists(path)) {
				++result.skipped;
				continue;
			}
			if (!writeFile(path, entry.text.toUtf8())) {
				result.failed << QStringLiteral("无法写入：%1").arg(path);
				continue;
			}
			++result.written;
		}
	}

	const QString snippetsDir = QDir(directory).filePath(QStringLiteral("snippets"));
	if (!QDir().mkpath(snippetsDir)) {
		result.failed << QStringLiteral("无法创建代码块导出目录：%1").arg(snippetsDir);
	} else {
		for (const BuiltinSnippet &entry : builtinSnippets()) {
			if (entry.trigger.isEmpty() || entry.trigger.contains(QLatin1Char('/'))
				|| entry.trigger.contains(QLatin1Char('\\'))) {
				result.failed << QStringLiteral("内置代码块触发词不可用作文件名：%1")
					.arg(entry.trigger);
				continue;
			}
			const QString path = QDir(snippetsDir).filePath(entry.trigger
				+ QStringLiteral(".snippet"));
			if (QFileInfo::exists(path)) {
				++result.snippetsSkipped;
				continue;
			}
			QByteArray data;
			if (!entry.language.isEmpty()) {
				data += QStringLiteral("// svedit: lang=%1\n").arg(entry.language).toUtf8();
			}
			data += entry.text.toUtf8();
			if (!writeFile(path, data)) {
				result.failed << QStringLiteral("无法写入：%1").arg(path);
				continue;
			}
			++result.snippetsWritten;
		}
	}
	return result;
}

QString expandTemplate(const HdlTemplate &entry, const QString &name,
	const QHash<QString, QString> &variables) {
	QString text = entry.text;
	const QString resolvedName = variables.contains(QStringLiteral("name"))
		? variables.value(QStringLiteral("name"))
		: (name.isEmpty() ? QStringLiteral("unnamed") : name);
	if (text.contains(QStringLiteral("${name}")))
		text.replace(QStringLiteral("${name}"), resolvedName);
	for (auto it = variables.cbegin(); it != variables.cend(); ++it) {
		if (it.key() == QLatin1String("name"))
			continue;
		text.replace(QStringLiteral("${%1}").arg(it.key()), it.value());
	}
	return text;
}

} // namespace svedit::hdl
