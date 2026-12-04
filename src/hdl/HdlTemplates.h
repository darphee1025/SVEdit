// HDL/UVM 代码模板（R09）：静态片段 + 命名占位 ${name}。
// 只做文本替换，不生成任何依赖上下文的代码；插入后由编辑器保证一次撤销。
#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::hdl {

struct HdlTemplate {
	QString id;
	QString group;   ///< HDL / UVM / 片段
	QString title;
	QString text;
	bool needsName = false;
};

/// 内置代码块：Ctrl+Space 与“插入 → 代码块”共用同一份定义。
struct BuiltinSnippet {
	QString trigger;
	QString title;
	QString text;
	QString language; ///< 空=Verilog/SystemVerilog 都可用；"sv" 或 "verilog" 限定语言
};

/// 用户 *.snippet：文件名是 Ctrl+Space 触发词，正文按补全片段语法展开。
/// 可在首行写 `// svedit: lang=sv` 或 `lang=verilog` 限定语言；该行不进入插入文本。
struct HdlSnippet {
	QString id;
	QString group;
	QString trigger;
	QString text;
	QString language;
};

struct TemplateExportResult {
	int written = 0;          ///< 模板
	int skipped = 0;
	int snippetsWritten = 0;  ///< 代码块
	int snippetsSkipped = 0;
	QStringList failed;
};

const QVector<HdlTemplate> &templates();
const QVector<HdlSnippet> &userSnippets();
const QVector<BuiltinSnippet> &builtinSnippets();

/// 代码块语言是否匹配当前文件。空语言两者皆可；"sv" 只进 SystemVerilog，"verilog" 只进 Verilog。
bool snippetMatchesLanguage(const QString &language, bool systemVerilog);

/// $SVEDIT_STATE_DIR/templates；未设置时 ~/.config/svedit/templates。
QString defaultUserTemplateDirectory();

/// 扫描用户模板目录下的 *.tmpl 与 *.snippet：文件名作标题/触发词，可选子目录名作分组。
/// 在启动、目录变化或菜单/补全需要时调用；目录不存在时仅保留内置模板。
void reloadUserTemplates(const QString &directory, QString *error = nullptr);
QString userTemplatesError();

/// 模板在 Ctrl+Space 里的触发词：内置项用 id，用户项用文件名去掉 .tmpl/语言后缀。
QString templateTrigger(const HdlTemplate &entry);

/// 确保用户模板目录存在；没有 README.md 时写入使用说明。已存在时绝不覆盖。
bool ensureUserTemplateReadme(const QString &directory, QString *error = nullptr);

/// 把内置 *.tmpl 导出到 `<directory>/templates`，内置 *.snippet 导出到 `<directory>/snippets`；
/// 已存在同名文件跳过，不覆盖用户内容。语言限定的代码块在首行写 `// svedit: lang=...`。
TemplateExportResult exportBuiltinTemplates(const QString &directory);

/// 按名字展开占位；名字为空时把 ${name} 替换为 "unnamed"。
/// variables 可提供 file/dir/date/time/user/project/year 等额外占位。
QString expandTemplate(const HdlTemplate &entry, const QString &name,
	const QHash<QString, QString> &variables = {});

} // namespace svedit::hdl
