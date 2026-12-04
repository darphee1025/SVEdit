// 统一问题模型：内置检查（隐式线网、语法、环境变量、YAML、UVM、工程索引）
// 与后续外部工具共用同一套严重度、来源与位置口径，供汇总面板过滤与跳转。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::issues {

enum class Severity {
	Error = 0,
	Warning = 1,
	Notice = 2,
	Info = 3,
};

struct Issue {
	QString file;    ///< 绝对路径；空表示没有可跳转的位置
	int line = -1;   ///< 0 基
	int column = -1; ///< 0 基字节列；-1 表示未知
	Severity severity = Severity::Notice;
	QString origin; ///< implicit / syntax / hdl / preprocess / yaml / env / uvm / project
	QString message;
	QString code;    ///< 稳定错误码；没有结构化检查来源时为空
};

/// 来源 id 的显示名；未知 id 原样返回。
QString originTitle(const QString &origin);
/// 内置来源 id（面板菜单与设置持久化都用这些稳定键）。
QStringList builtinOrigins();

/// 隐式线网条目的统一文案（编辑器实时结果与项目索引共用，避免两处漂移）。
QString implicitNetMessage(const QString &name, const QString &instance, const QString &port);

/// 档位名与筛选菜单用文案。
QString severityTitle(Severity severity);

/// 排序口径：档位（错误优先）→ 文件 → 行 → 列 → 来源 → 消息。
bool issueLessThan(const Issue &a, const Issue &b);

/// 面板档位图标使用的 QChar（Info 档无图标，返回空）。
QChar severityGlyph(Severity severity);

} // namespace svedit::issues
