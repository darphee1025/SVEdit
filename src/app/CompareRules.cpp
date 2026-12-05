#include "app/CompareRules.h"

#include "editor/Language.h"

namespace svedit {

QStringList commentModeLabels() {
	return {QStringLiteral("不忽略注释"), QStringLiteral("仅忽略文件头的注释"),
		QStringLiteral("忽略全部注释")};
}

QString commentModeToolTip() {
	return QStringLiteral(
		"不忽略注释：注释文字的改动照常算差异（默认）。\n"
		"仅忽略文件头的注释：文件开头第一段代码之前的注释不算差异，其余注释照常比较。\n"
		"忽略全部注释：行尾注释、整行注释、块注释都不算差异，只比较代码。\n"
		"注释按语言识别：Verilog/SystemVerilog 用 // 与 /* */，Shell、Python、Tcl、YAML 用 #；"
		"纯文本、日志等没有约定注释写法的文件不受这个选项影响。");
}

analysis::CommentStyle commentStyleForLanguage(const QString &languageKey) {
	if (languageKey == QLatin1String("verilog") || languageKey == QLatin1String("systemverilog")
		|| languageKey == QLatin1String("uvm")) {
		return analysis::CommentStyle::Slash;
	}
	if (languageKey == QLatin1String("filelist"))
		return analysis::CommentStyle::FileList;
	if (languageKey == QLatin1String("tcl"))
		return analysis::CommentStyle::Tcl;
	if (languageKey == QLatin1String("shell") || languageKey == QLatin1String("python")
		|| languageKey == QLatin1String("yaml")) {
		return analysis::CommentStyle::Hash;
	}
	return analysis::CommentStyle::None;
}

analysis::CommentStyle commentStyleForFile(const QString &path, const QString &firstLine,
	const QMap<QString, QString> &suffixes) {
	return commentStyleForLanguage(lang::detectLanguageKeyForText(path, firstLine, suffixes));
}

} // namespace svedit
