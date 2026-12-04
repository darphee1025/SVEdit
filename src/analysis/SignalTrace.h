// 信号驱动/负载追踪（词法级）：当前模块内的赋值与引用，以及项目内实例端口连接。
// 不展开 generate/参数化；端口方向按项目索引中的模块定义判断。
// 实例位置写的模块名可能是 `define 宏，由 moduleResolver 展开成真实模块名（可选）。
#pragma once

#include "hdl/HdlStructure.h"

#include <QMetaType>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>

namespace svedit::analysis {

enum class TraceMode {
	Drivers,
	Loads,
};

struct TraceUnit {
	QString file;
	hdl::HdlUnit unit;
};

struct TraceHit {
	QString kind;       ///< 连续赋值 / 过程赋值 / 实例输出连接 / 引用 …
	QString detail;     ///< 原文片段，供信息窗口显示
	QString file;
	int line = 0;       ///< 0 基
	int column = 0;     ///< UTF-8 字节列
	/// 可继续追踪的信号；空表示仅是一个观察点。
	QString relatedSignal;
	QString relatedModule;
	QString relatedFile;
	int relatedLine = -1;
	/// 该项只是跨模块的一跳（进入 relatedModule 继续），本身不是具体位置。
	bool moduleHop = false;
	/// 位置处应选中的是 relatedSignal（如赋值目标），而不是本次追踪信号。
	bool locationIsRelated = false;
	bool heuristic = false;
};

struct TraceResult {
	QString signal;
	QString module;
	QString file;
	int line = 0;        ///< 声明行；未知时取发起追踪的位置
	int column = 0;
	QString direction;   ///< input/output/inout/logic/parameter…
	TraceMode mode = TraceMode::Drivers;
	QVector<TraceHit> hits;
	QStringList notes;
};

using TraceTextProvider = std::function<QString(const QString &file)>;
/// 实例位置的模块名 → 真实模块名（`define 宏别名展开）；为空表示按字面名查。
using ModuleNameResolver = std::function<QString(const QString &name)>;

class SignalTracer {
public:
	SignalTracer(QVector<TraceUnit> units, TraceTextProvider provider,
		ModuleNameResolver resolver = {});

	TraceResult trace(const QString &signal, const QString &module, const QString &file,
		int line, TraceMode mode) const;

private:
	const TraceUnit *findUnit(const QString &module, const QString &file, int line) const;
	const TraceUnit *findModule(const QString &module) const;
	QString unitText(const TraceUnit &unit) const;
	/// 实例位置的模块名按 resolver 展开；没有 resolver 时原样返回。
	QString resolveName(const QString &moduleName) const;

	QVector<TraceUnit> m_units;
	TraceTextProvider m_text;
	ModuleNameResolver m_resolver;
};

QString traceModeLabel(TraceMode mode);

} // namespace svedit::analysis

Q_DECLARE_METATYPE(svedit::analysis::TraceMode)
