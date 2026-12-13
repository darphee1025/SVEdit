// 语言注册表：后缀检测、Lexilla 词法器名与显示名。
// 用户可在设置中用后缀映射覆盖默认规则；无后缀文件由主窗口临时指定语言。
#pragma once

#include <QMap>
#include <QString>
#include <QVector>

namespace svedit::lang {

enum class Id {
	PlainText,
	Verilog,
	SystemVerilog,
	Uvm,
	Python,
	Tcl,
	Shell,
	Yaml,
	Log,
	/// 私有结构体转储（首行 `// Struct : <名字>`）：无 Lexilla 词法器，由 dump::highlight 上色。
	DumpStruct,
	ProjectConfig,
	FileList,
	Markdown,
};

struct Language {
	Id id;
	QString key;     ///< 配置/持久化键
	QString title;   ///< 设置与状态栏显示名
	QString lexer;   ///< Lexilla 词法器名；空=纯文本
};

const QVector<Language> &languages();
const Language &languageByKey(const QString &key);
const Language &languageForId(Id id);
QString languageTitle(const QString &key);

bool isHdl(const QString &key);

/// 由 SVEdit 自己上色（无 Lexilla 词法器）的配置类语言：.svedit-project 与 .f/.lst。
bool isConfigStyled(const QString &key);

/// 仿真/工具日志：同样由 SVEdit 自己分段上色，走 log::highlight。
bool isLogStyled(const QString &key);

/// 私有结构体转储：由 dump::highlight 分段上色，悬停/点击显示头部注释里的字段释义。
bool isDumpStyled(const QString &key);

/// 规范化后缀为小写、带前导点；非法输入返回空。
QString normalizeSuffix(const QString &suffix);

/// 默认 后缀 -> 语言键。
QMap<QString, QString> defaultSuffixMap();

/// 依据文件名的最后一个后缀查语言；未命中返回 plain。
QString detectLanguageKey(const QString &path, const QMap<QString, QString> &suffixes);

/// 后缀优先；后缀没有约定映射时再看文件名之外的文本特征。
/// text 可以只给首行（当前只识别结构体转储的 `// Struct :` 魔数）。
/// 后缀被显式映射（含映射为纯文本）时不再按内容猜测。
QString detectLanguageKeyForText(const QString &path, const QString &text,
	const QMap<QString, QString> &suffixes);

} // namespace svedit::lang
