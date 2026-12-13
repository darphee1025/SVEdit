#include "editor/Language.h"

#include "dump/DumpStructure.h"

#include <QFileInfo>
#include <QStringList>

namespace svedit::lang {

const QVector<Language> &languages() {
	static const QVector<Language> value{
		{Id::PlainText, QStringLiteral("plain"), QStringLiteral("纯文本"), QString()},
		{Id::Verilog, QStringLiteral("verilog"), QStringLiteral("Verilog"), QStringLiteral("verilog")},
		{Id::SystemVerilog, QStringLiteral("systemverilog"), QStringLiteral("SystemVerilog"),
			QStringLiteral("verilog")},
		{Id::Uvm, QStringLiteral("uvm"), QStringLiteral("UVM"), QStringLiteral("verilog")},
		{Id::Python, QStringLiteral("python"), QStringLiteral("Python"), QStringLiteral("python")},
		{Id::Tcl, QStringLiteral("tcl"), QStringLiteral("Tcl"), QStringLiteral("tcl")},
		{Id::Shell, QStringLiteral("shell"), QStringLiteral("Shell"), QStringLiteral("bash")},
		{Id::Yaml, QStringLiteral("yaml"), QStringLiteral("YAML"), QStringLiteral("yaml")},
		{Id::Log, QStringLiteral("log"), QStringLiteral("日志"), QString()},
		{Id::DumpStruct, QStringLiteral("dumpstruct"), QStringLiteral("结构体转储"),
			QString()},
		{Id::ProjectConfig, QStringLiteral("svedit-project"),
			QStringLiteral("SVEdit 项目配置"), QString()},
		{Id::FileList, QStringLiteral("filelist"), QStringLiteral("文件列表"), QString()},
		{Id::Markdown, QStringLiteral("markdown"), QStringLiteral("Markdown"), QStringLiteral("markdown")},
	};
	return value;
}

const Language &languageByKey(const QString &key) {
	for (const Language &language : languages()) {
		if (language.key == key)
			return language;
	}
	return languages().first();
}

const Language &languageForId(Id id) {
	for (const Language &language : languages()) {
		if (language.id == id)
			return language;
	}
	return languages().first();
}

QString languageTitle(const QString &key) {
	return languageByKey(key).title;
}

bool isHdl(const QString &key) {
	return key == QLatin1String("verilog") || key == QLatin1String("systemverilog")
		|| key == QLatin1String("uvm");
}

bool isConfigStyled(const QString &key) {
	return key == QLatin1String("svedit-project") || key == QLatin1String("filelist");
}

bool isLogStyled(const QString &key) {
	return key == QLatin1String("log");
}

bool isDumpStyled(const QString &key) {
	return key == QLatin1String("dumpstruct");
}

QString normalizeSuffix(const QString &suffix) {
	QString normalized = suffix.trimmed().toLower();
	if (normalized.isEmpty())
		return QString();
	if (!normalized.startsWith(QLatin1Char('.')))
		normalized.prepend(QLatin1Char('.'));
	if (normalized.contains(QLatin1Char('/')) || normalized.contains(QLatin1Char('\\'))
		|| normalized.contains(QLatin1Char(' ')) || normalized == QLatin1String("."))
		return QString();
	return normalized;
}

QMap<QString, QString> defaultSuffixMap() {
	return {
		{QStringLiteral(".v"), QStringLiteral("verilog")},
		{QStringLiteral(".vh"), QStringLiteral("verilog")},
		{QStringLiteral(".sv"), QStringLiteral("systemverilog")},
		{QStringLiteral(".svh"), QStringLiteral("systemverilog")},
		{QStringLiteral(".svi"), QStringLiteral("systemverilog")},
		{QStringLiteral(".svp"), QStringLiteral("systemverilog")},
		{QStringLiteral(".uvm"), QStringLiteral("uvm")},
		{QStringLiteral(".uvmh"), QStringLiteral("uvm")},
		{QStringLiteral(".py"), QStringLiteral("python")},
		{QStringLiteral(".pyw"), QStringLiteral("python")},
		{QStringLiteral(".pyi"), QStringLiteral("python")},
		{QStringLiteral(".tcl"), QStringLiteral("tcl")},
		{QStringLiteral(".tk"), QStringLiteral("tcl")},
		{QStringLiteral(".do"), QStringLiteral("tcl")},
		{QStringLiteral(".xdc"), QStringLiteral("tcl")},
		{QStringLiteral(".sdc"), QStringLiteral("tcl")},
		{QStringLiteral(".sh"), QStringLiteral("shell")},
		{QStringLiteral(".bash"), QStringLiteral("shell")},
		{QStringLiteral(".bashrc"), QStringLiteral("shell")},
		{QStringLiteral(".zsh"), QStringLiteral("shell")},
		{QStringLiteral(".zshrc"), QStringLiteral("shell")},
		{QStringLiteral(".ksh"), QStringLiteral("shell")},
		{QStringLiteral(".csh"), QStringLiteral("shell")},
		{QStringLiteral(".cshrc"), QStringLiteral("shell")},
		{QStringLiteral(".tcsh"), QStringLiteral("shell")},
		{QStringLiteral(".md"), QStringLiteral("markdown")},
		{QStringLiteral(".markdown"), QStringLiteral("markdown")},
		{QStringLiteral(".mdown"), QStringLiteral("markdown")},
		{QStringLiteral(".yaml"), QStringLiteral("yaml")},
		{QStringLiteral(".yml"), QStringLiteral("yaml")},
		{QStringLiteral(".log"), QStringLiteral("log")},
		{QStringLiteral(".svedit-project"), QStringLiteral("svedit-project")},
		{QStringLiteral(".f"), QStringLiteral("filelist")},
		{QStringLiteral(".lst"), QStringLiteral("filelist")},
	};
}

QString detectLanguageKey(const QString &path, const QMap<QString, QString> &suffixes) {
	const QString name = QFileInfo(path).fileName();
	const int dot = name.lastIndexOf(QLatin1Char('.'));
	if (dot < 0 || dot == name.size() - 1)
		return QStringLiteral("plain");
	const QString suffix = name.mid(dot).toLower();
	const QString key = suffixes.value(suffix);
	return key.isEmpty() ? QStringLiteral("plain") : key;
}

QString detectLanguageKeyForText(const QString &path, const QString &text,
	const QMap<QString, QString> &suffixes) {
	const QString name = QFileInfo(path).fileName();
	const int dot = name.lastIndexOf(QLatin1Char('.'));
	if (dot >= 0 && dot < name.size() - 1) {
		const QString suffix = name.mid(dot).toLower();
		// 显式映射（即便映射为纯文本）优先于按内容猜测。
		if (suffixes.contains(suffix)) {
			const QString key = suffixes.value(suffix);
			return key.isEmpty() ? QStringLiteral("plain") : key;
		}
	}
	if (dump::looksLikeDump(text))
		return QStringLiteral("dumpstruct");
	return QStringLiteral("plain");
}

} // namespace svedit::lang
