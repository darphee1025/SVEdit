// verilog-mode 风格 AUTO 注释的生成与删除（不依赖 Emacs）。
// 支持 AUTOARG / AUTOINPUT / AUTOOUTPUT / AUTOWIRE / AUTOREG / AUTOINST / AUTOINSTPARAM，
// 并读取文件末尾 Local Variables 中的 verilog-library-directories/files/extensions。
#pragma once

#include "hdl/HdlStructure.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace svedit::auto_ {

struct ModulePort {
	QString name;
	QString direction; ///< input / output / inout
	QString type;      ///< wire / reg / logic …；空表示未写
	QString width;     ///< "[7:0]"；空表示标量
	bool interfacePort = false;
	QString modport;
};

struct ModuleParam {
	QString name;
	QString kind; ///< parameter / localparam
	QString width; ///< "[7:0]"；空表示未写
};

struct ModuleInfo {
	QString name;
	QString file;
	QVector<ModulePort> ports;
	QVector<ModuleParam> params;

	bool isValid() const { return !name.isEmpty(); }
};

using ModuleResolver = std::function<bool(const QString &moduleName, ModuleInfo *info)>;

/// 项目条件编译上下文：项目 -define/-incdir（由主窗口注入）。
/// AUTO 解析被展开文件与子模块库时都按它选分支，避免按未激活端口生成连接。
struct AutoProjectContext {
	QMap<QString, QString> macros;
	QStringList includeDirs;
};

/// 文件尾部 Local Variables 中的 verilog-library-* 配置；路径已解析为绝对路径。
struct LocalVariables {
	QStringList directories;
	QStringList files;
	QStringList extensions{ QStringLiteral(".v"), QStringLiteral(".va"), QStringLiteral(".sv") };
	QMap<QString, QString> defines; ///< 来自 +define+/ -D，供条件编译与模板 Lisp 使用
	QString unusedIgnoreRegexp;
	QString tieoffIgnoreRegexp;
	QString tieoffDeclaration = QStringLiteral("wire");
	QString activeLowRegexp;
	bool instInterfacePorts = false;
	bool instParamValue = false;
	bool resetBlockingInNon = true;
	QString resetWidths = QStringLiteral("t");
	QString assignmentDelay;
	bool found = false;
};

LocalVariables parseLocalVariables(const QString &text, const QString &filePath);

/// 把解析出的 HdlUnit 转成 AUTO 需要的模块信息（主窗口项目索引回调复用）。
ModuleInfo moduleInfoFromUnit(const hdl::HdlUnit &unit, const QString &file);

struct AutoResult {
	QString text;
	int expanded = 0;     ///< 有内容生成/更新的 AUTO 标记数
	int removed = 0;      ///< 删除的旧生成块数
	int declarations = 0; ///< 生成的声明条数
	int connections = 0;  ///< 生成的端口/参数连接条数
	bool markersFound = false;
	QStringList warnings;
};

/// 展开/刷新所有 AUTO 注释。projectResolver 可为空，仅使用同文件与 Local Variables 库路径。
AutoResult expandAuto(const QString &text, const QString &filePath,
	const ModuleResolver &projectResolver = {},
	const AutoProjectContext &project = {});

/// 删除 AUTO 生成的块，保留 /*AUTO...*/ 标记本身，便于再次生成。
AutoResult deleteAuto(const QString &text);

struct InjectResult {
	QString text;
	int argMarkers = 0;
	int senseMarkers = 0;
	int instMarkers = 0;
	bool changed = false;
	QStringList warnings;
};

/// AUTOINJECT：为已有代码补 AUTOARG / AUTOSENSE / AUTOINST 标记（不执行展开）。
InjectResult injectAuto(const QString &text, const QString &filePath,
	const ModuleResolver &projectResolver = {});

} // namespace svedit::auto_
