#include "analysis/SignalJump.h"

#include "analysis/SignalNavigation.h"
#include "hdl/HdlSymbols.h"

#include <QFileInfo>
#include <QSet>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>

namespace svedit::analysis {
namespace {

int utf8LengthAt(const QString &text, int index) {
	const QChar ch = text.at(index);
	if (ch.isHighSurrogate() && index + 1 < text.size() && text.at(index + 1).isLowSurrogate())
		return 4;
	const ushort code = ch.unicode();
	if (code < 0x80)
		return 1;
	if (code < 0x800)
		return 2;
	return 3;
}

/// 字符偏移 ↔（行，UTF-8 字节列）换算：解析器记的括号/端口偏移是字符偏移，
/// 编辑器与落点用的是字节列，两边不能直接比。
struct TextIndex {
	QString text;
	QVector<int> starts;

	explicit TextIndex(const QString &source) : text(source) {
		starts.append(0);
		for (int i = 0; i < text.size(); ++i) {
			if (text.at(i) == QLatin1Char('\n'))
				starts.append(i + 1);
		}
	}

	int offsetAt(int line, int byteColumn) const {
		if (line < 0 || line >= starts.size())
			return -1;
		int index = starts.at(line);
		int bytes = 0;
		while (index < text.size() && bytes < byteColumn) {
			if (text.at(index) == QLatin1Char('\n'))
				break;
			bytes += utf8LengthAt(text, index);
			++index;
		}
		return index;
	}

	void lineColumnAt(int offset, int *line, int *byteColumn) const {
		int low = 0;
		int high = starts.size() - 1;
		while (low < high) {
			const int mid = (low + high + 1) / 2;
			if (starts.at(mid) <= offset)
				low = mid;
			else
				high = mid - 1;
		}
		int bytes = 0;
		for (int i = starts.at(low); i < offset && i < text.size(); ++i)
			bytes += utf8LengthAt(text, i);
		if (line)
			*line = low;
		if (byteColumn)
			*byteColumn = bytes;
	}

	QString lineText(int line) const {
		if (line < 0 || line >= starts.size())
			return QString();
		const int begin = starts.at(line);
		int end = line + 1 < starts.size() ? starts.at(line + 1) - 1 : text.size();
		if (end < begin)
			end = begin;
		return text.mid(begin, end - begin);
	}
};

bool sameFile(const QString &a, const QString &b) {
	if (a.isEmpty() || b.isEmpty())
		return a == b;
	return QFileInfo(a).absoluteFilePath() == QFileInfo(b).absoluteFilePath();
}

/// 该行里标识符的字节列；找不到返回 -1（按词边界，前缀名不算）。
int identifierColumn(const QString &text, int line, const QString &name) {
	const TextIndex index(text);
	const QString lineText = index.lineText(line);
	const int at = hdl::indexOfIdentifier(lineText, name);
	if (at < 0)
		return -1;
	return lineText.left(at).toUtf8().size();
}

bool isOutputDirection(const QString &direction) {
	return direction == QLatin1String("output") || direction == QLatin1String("inout");
}

bool isInputDirection(const QString &direction) {
	return direction == QLatin1String("input") || direction == QLatin1String("inout");
}

const hdl::HdlPort *findPort(const hdl::HdlUnit &unit, const QString &name) {
	for (const hdl::HdlPort &port : unit.ports) {
		if (port.name == name)
			return &port;
	}
	return nullptr;
}

/// 连接上的落点：命名连接落在形式端口名上，位置连接与 `.*` 落在表达式起点。
void fillConnectionSite(JumpSite *site, const hdl::HdlConnection &connection,
	const QString &portName, const QString &fallbackSymbol) {
	if (!connection.port.isEmpty() && connection.portLine >= 0) {
		site->line = connection.portLine;
		site->column = connection.portColumn;
		site->symbol = connection.port;
		site->length = connection.port.toUtf8().size();
		return;
	}
	site->line = connection.line;
	site->column = connection.column;
	site->symbol = fallbackSymbol;
	site->length = fallbackSymbol.toUtf8().size();
}

QString connectionDetail(const QString &moduleName, const hdl::HdlInstance &instance,
	const QString &portName, const hdl::HdlConnection &connection) {
	return QStringLiteral("%1 %2 · .%3(%4)").arg(moduleName, instance.instanceName, portName,
		connection.expression);
}

bool sameUnit(const TraceUnit &candidate, const JumpScope &scope) {
	return candidate.unit.name == scope.unit.name && candidate.unit.line == scope.unit.line
		&& sameFile(candidate.file, scope.file);
}

void sortSites(QVector<JumpSite> *sites) {
	std::sort(sites->begin(), sites->end(), [](const JumpSite &a, const JumpSite &b) {
		if (a.file != b.file)
			return a.file < b.file;
		if (a.line != b.line)
			return a.line < b.line;
		return a.column < b.column;
	});
}

void dedupeSites(QVector<JumpSite> *sites) {
	QSet<QString> seen;
	QVector<JumpSite> unique;
	for (const JumpSite &site : *sites) {
		const QString key = QStringLiteral("%1:%2:%3").arg(site.file).arg(site.line)
			.arg(site.column);
		if (seen.contains(key))
			continue;
		seen.insert(key);
		unique.append(site);
	}
	*sites = unique;
}

} // namespace

QString jumpKindLabel(JumpKind kind) {
	switch (kind) {
	case JumpKind::LocalAssignment:
		return QStringLiteral("本模块赋值");
	case JumpKind::ChildConnection:
		return QStringLiteral("子模块输出连接");
	case JumpKind::ChildPortDeclaration:
		return QStringLiteral("子模块端口声明");
	case JumpKind::ParentConnection:
		return QStringLiteral("父模块连接");
	case JumpKind::ParentInstance:
		return QStringLiteral("父模块例化");
	case JumpKind::LocalPortDeclaration:
		return QStringLiteral("端口声明");
	case JumpKind::ChildModule:
		return QStringLiteral("子模块定义");
	}
	return QString();
}

QString JumpWorld::resolve(const QString &name) const {
	return moduleResolver ? moduleResolver(name) : name;
}

const TraceUnit *JumpWorld::module(const QString &name) const {
	const QString resolved = resolve(name);
	if (resolved.isEmpty())
		return nullptr;
	for (const TraceUnit &candidate : units) {
		if (candidate.unit.name == resolved)
			return &candidate;
	}
	return nullptr;
}

QString JumpWorld::textOf(const QString &file) const {
	return textProvider ? textProvider(file) : QString();
}

ConnectionContext connectionContextAt(const hdl::HdlUnit &unit, const QString &text, int line,
	int byteColumn) {
	ConnectionContext context;
	const TextIndex index(text);
	const int caret = index.offsetAt(line, byteColumn);
	for (const hdl::HdlInstance &instance : unit.instances) {
		const bool onLine = instance.line == line;
		const bool inside = caret >= 0 && instance.connectionOpenOffset >= 0
			&& instance.connectionCloseOffset > instance.connectionOpenOffset
			&& caret > instance.connectionOpenOffset && caret < instance.connectionCloseOffset;
		if (!onLine && !inside)
			continue;

		const hdl::HdlConnection *chosen = nullptr;
		if (inside) {
			// 光标正落在形式端口名上：归属看端口名自己的行与列，避免被源码更靠前的连接抢走。
			for (const hdl::HdlConnection &connection : instance.connections) {
				if (connection.port.isEmpty() || connection.portLine != line)
					continue;
				const int length = connection.port.toUtf8().size();
				if (byteColumn >= connection.portColumn
					&& byteColumn < connection.portColumn + length) {
					chosen = &connection;
					break;
				}
			}
			if (!chosen) {
				int best = -1;
				for (const hdl::HdlConnection &connection : instance.connections) {
					const int start = !connection.port.isEmpty() && connection.portLine >= 0
						? index.offsetAt(connection.portLine, connection.portColumn)
						: index.offsetAt(connection.line, connection.column);
					if (start < 0 || start > caret)
						continue;
					if (start > best) {
						best = start;
						chosen = &connection;
					}
				}
			}
		}
		if (inside && chosen) {
			context.onInstanceLine = onLine;
			context.inConnection = true;
			context.instance = instance;
			context.connection = *chosen;
			return context;
		}
		if (onLine && !context.onInstanceLine) {
			context.onInstanceLine = true;
			context.instance = instance;
		}
	}
	return context;
}

TraceResult traceDrivers(const JumpWorld &world, const JumpScope &scope, const QString &symbol,
	int line) {
	const SignalTracer tracer(world.units, world.textProvider, world.moduleResolver);
	return tracer.trace(symbol, scope.unit.name, scope.file, std::max(0, line),
		TraceMode::Drivers);
}

QVector<JumpSite> localAssignmentSites(const TraceResult &drivers, const QString &scopeFile) {
	QVector<JumpSite> sites;
	static const QSet<QString> kinds{QStringLiteral("连续赋值"), QStringLiteral("过程赋值"),
		QStringLiteral("声明初始化")};
	QSet<QString> seen;
	for (const TraceHit &hit : drivers.hits) {
		if (!kinds.contains(hit.kind) || !sameFile(hit.file, scopeFile))
			continue;
		const QString key = QStringLiteral("%1:%2").arg(hit.line).arg(hit.column);
		if (seen.contains(key))
			continue;
		seen.insert(key);
		JumpSite site;
		site.valid = true;
		site.kind = JumpKind::LocalAssignment;
		site.file = hit.file;
		site.line = hit.line;
		site.column = hit.column;
		site.symbol = drivers.signal;
		site.length = drivers.signal.toUtf8().size();
		site.module = drivers.module;
		site.detail = hit.detail;
		sites.append(site);
	}
	sortSites(&sites);
	return sites;
}

QVector<JumpSite> childDriverSites(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol) {
	QVector<JumpSite> sites;
	if (symbol.isEmpty())
		return sites;
	for (const hdl::HdlInstance &instance : scope.unit.instances) {
		const TraceUnit *child = world.module(instance.moduleName);
		if (!child)
			continue;
		for (const hdl::HdlPort &port : child->unit.ports) {
			if (!isOutputDirection(port.direction))
				continue;
			const QVector<hdl::HdlConnection> connections = instanceConnectionsForPort(instance,
				child->unit, port.name, portIndexOf(child->unit, port.name), true);
			for (const hdl::HdlConnection &connection : connections) {
				if (connection.expression.isEmpty()
					|| !containsIdentifier(connection.expression, symbol))
					continue;
				JumpSite site;
				site.valid = true;
				site.kind = JumpKind::ChildConnection;
				site.file = scope.file;
				site.module = scope.unit.name;
				site.instanceName = instance.instanceName;
				site.instanceLine = instance.line;
				fillConnectionSite(&site, connection, port.name, symbol);
				site.nextModule = child->unit.name;
				site.nextSignal = port.name;
				site.detail = connectionDetail(instance.moduleName, instance, port.name, connection);
				sites.append(site);
			}
		}
	}
	dedupeSites(&sites);
	sortSites(&sites);
	return sites;
}

QVector<JumpSite> parentConnectionSites(const JumpWorld &world, const JumpScope &scope,
	const QString &portName) {
	QVector<JumpSite> sites;
	if (portName.isEmpty() || scope.unit.name.isEmpty())
		return sites;
	const int portIndex = portIndexOf(scope.unit, portName);
	for (const TraceUnit &parent : world.units) {
		if (sameUnit(parent, scope))
			continue;
		for (const hdl::HdlInstance &instance : parent.unit.instances) {
			if (world.resolve(instance.moduleName) != scope.unit.name)
				continue;
			const QVector<hdl::HdlConnection> connections = instanceConnectionsForPort(instance,
				scope.unit, portName, portIndex, isDeclaredSignal(parent.unit, portName));
			for (const hdl::HdlConnection &connection : connections) {
				JumpSite site;
				site.valid = true;
				site.kind = JumpKind::ParentConnection;
				site.file = parent.file;
				site.module = parent.unit.name;
				site.instanceName = instance.instanceName;
				site.instanceLine = instance.line;
				fillConnectionSite(&site, connection, portName, portName);
				site.nextModule = parent.unit.name;
				const QString actual = connection.expression.trimmed();
				static const QRegularExpression simple(QStringLiteral("^[a-zA-Z_][a-zA-Z0-9_$]*$"));
				if (simple.match(actual).hasMatch())
					site.nextSignal = actual;
				site.detail = connectionDetail(scope.unit.name, instance, portName, connection);
				sites.append(site);
			}
		}
	}
	dedupeSites(&sites);
	sortSites(&sites);
	return sites;
}

QVector<JumpSite> parentInstanceSites(const JumpWorld &world, const JumpScope &scope) {
	QVector<JumpSite> sites;
	if (scope.unit.name.isEmpty())
		return sites;
	for (const TraceUnit &parent : world.units) {
		if (sameUnit(parent, scope))
			continue;
		for (const hdl::HdlInstance &instance : parent.unit.instances) {
			if (world.resolve(instance.moduleName) != scope.unit.name)
				continue;
			JumpSite site;
			site.valid = true;
			site.kind = JumpKind::ParentInstance;
			site.file = parent.file;
			site.line = instance.line;
			site.symbol = instance.instanceName;
			site.module = parent.unit.name;
			site.instanceName = instance.instanceName;
			site.instanceLine = instance.line;
			const int column = identifierColumn(world.textOf(parent.file), instance.line,
				instance.instanceName);
			if (column >= 0) {
				site.column = column;
				site.length = instance.instanceName.toUtf8().size();
			}
			site.detail = QStringLiteral("%1 %2 例化 %3").arg(parent.unit.name,
				instance.instanceName, scope.unit.name);
			sites.append(site);
		}
	}
	dedupeSites(&sites);
	sortSites(&sites);
	return sites;
}

JumpSite portDeclarationSite(const hdl::HdlUnit &unit, const QString &file, const QString &text,
	const QString &portName) {
	JumpSite site;
	site.kind = JumpKind::LocalPortDeclaration;
	site.file = file;
	site.symbol = portName;
	site.module = unit.name;
	const PortDefinition definition = findPortDefinition(text, portName, unit.line);
	if (definition.found) {
		site.valid = true;
		site.line = definition.line;
		site.column = definition.column;
		site.length = definition.length;
		return site;
	}
	if (const hdl::HdlPort *port = findPort(unit, portName)) {
		site.valid = true;
		site.line = port->line;
		const int column = identifierColumn(text, port->line, portName);
		if (column >= 0) {
			site.column = column;
			site.length = portName.toUtf8().size();
		}
	}
	return site;
}

JumpSite childModuleSite(const JumpWorld &world, const hdl::HdlInstance &instance) {
	JumpSite site;
	const TraceUnit *child = world.module(instance.moduleName);
	if (!child)
		return site;
	site.valid = true;
	site.kind = JumpKind::ChildModule;
	site.file = child->file;
	site.line = child->unit.line;
	site.symbol = child->unit.name;
	site.module = child->unit.name;
	site.instanceName = instance.instanceName;
	site.instanceLine = instance.line;
	const int column = identifierColumn(world.textOf(child->file), child->unit.line,
		child->unit.name);
	if (column >= 0) {
		site.column = column;
		site.length = child->unit.name.toUtf8().size();
	}
	site.detail = QStringLiteral("进入子模块 %1（%2）").arg(instance.moduleName,
		instance.instanceName);
	return site;
}

QVector<JumpSite> assignmentSites(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol, int line) {
	QVector<JumpSite> sites = localAssignmentSites(traceDrivers(world, scope, symbol, line),
		scope.file);
	sites += childDriverSites(world, scope, symbol);
	dedupeSites(&sites);
	sortSites(&sites);
	return sites;
}

QVector<JumpSite> inputPortAssignmentSites(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol) {
	QVector<JumpSite> sites = parentConnectionSites(world, scope, symbol);
	if (!sites.isEmpty())
		return sites;
	const JumpSite declaration = portDeclarationSite(scope.unit, scope.file, scope.text, symbol);
	if (declaration.valid)
		sites.append(declaration);
	return sites;
}

BoundaryContinuation boundaryContinuation(const JumpWorld &world, const JumpScope &scope,
	const ConnectionContext &context, const QString &symbol) {
	BoundaryContinuation continuation;
	if (!context.inConnection || symbol.isEmpty())
		return continuation;
	const TraceUnit *child = world.module(context.instance.moduleName);
	if (!child)
		return continuation;
	const hdl::HdlPort *port = connectionPort(child->unit, context.connection);
	if (!port || port->direction.isEmpty())
		return continuation;
	const bool onFormalPort = !context.connection.port.isEmpty()
		&& context.connection.port == symbol;
	const bool inExpression = !context.connection.expression.isEmpty()
		&& containsIdentifier(context.connection.expression, symbol);
	if (!onFormalPort && !inExpression)
		return continuation;

	if (isOutputDirection(port->direction)) {
		// 子模块驱动这个信号：进入子模块，落到该形式端口的 input/output 声明行。
		JumpSite site = portDeclarationSite(child->unit, child->file, world.textOf(child->file),
			port->name);
		if (!site.valid)
			return continuation;
		site.kind = JumpKind::ChildPortDeclaration;
		site.instanceName = context.instance.instanceName;
		site.instanceLine = context.instance.line;
		site.detail = QStringLiteral("%1 %2 · 端口 %3 的声明").arg(context.instance.moduleName,
			context.instance.instanceName, port->name);
		continuation.found = true;
		continuation.enterChild = true;
		continuation.site = site;
		return continuation;
	}
	if (isInputDirection(port->direction)) {
		// 子模块只是负载：驱动在父层的实际信号里，交给调用方在本层继续找赋值。
		const QStringList actuals = declaredIdentifiers(scope.unit, context.connection.expression);
		if (actuals.isEmpty())
			return continuation;
		continuation.found = true;
		continuation.enterChild = false;
		continuation.signal = actuals.first();
	}
	return continuation;
}

DriverPaths driverPaths(const JumpWorld &world, const JumpScope &scope,
	const QString &symbol, int line, const JumpSite &firstChild) {
	DriverPaths result;
	QVector<JumpSite> path;
	QSet<QString> visiting;
	int budget = 512;
	std::function<void(const JumpScope &, const QString &, int)> walk;
	walk = [&](const JumpScope &here, const QString &name, int at) {
		if (--budget < 0 || path.size() >= 48 || result.paths.size() >= 128) {
			result.truncated = true;
			return;
		}
		const QString key = here.unit.name + QLatin1Char('.') + name;
		if (visiting.contains(key)) {
			result.truncated = true;
			return;
		}
		visiting.insert(key);
		QVector<JumpSite> sites;
		if (path.isEmpty() && firstChild.valid) {
			JumpSite child = firstChild;
			child.nextModule = child.module;
			child.nextSignal = child.symbol;
			sites.append(child);
		} else {
			const auto *port = findPort(here.unit, name);
			if (port && isInputDirection(port->direction))
				sites = inputPortAssignmentSites(world, here, name);
			if (!port || !isInputDirection(port->direction) || isOutputDirection(port->direction))
				sites += assignmentSites(world, here, name, at);
		}
		for (const JumpSite &site : sites) {
			if (result.paths.size() >= 128 || budget <= 0) {
				result.truncated = true;
				break;
			}
			path.append(site);
			const int before = result.paths.size();
			if (!site.nextSignal.isEmpty()) {
				if (const auto *next = world.module(site.nextModule)) {
					const int nextLine = site.kind == JumpKind::ChildConnection ? next->unit.line : site.line;
					walk({next->file, world.textOf(next->file), next->unit}, site.nextSignal, nextLine);
				}
			}
			if (before == result.paths.size()) result.paths.append(path);
			path.removeLast();
		}
		visiting.remove(key);
	};
	walk(scope, symbol, line);
	return result;
}

QVector<JumpSite> upSites(const JumpWorld &world, const JumpScope &scope, const QString &symbol) {
	if (symbol.isEmpty())
		return {};
	if (findPort(scope.unit, symbol)) {
		QVector<JumpSite> sites = parentConnectionSites(world, scope, symbol);
		if (!sites.isEmpty())
			return sites;
		const JumpSite declaration = portDeclarationSite(scope.unit, scope.file, scope.text, symbol);
		if (declaration.valid)
			return {declaration};
		return {};
	}
	return parentInstanceSites(world, scope);
}

JumpSite enterSite(const JumpWorld &world, const JumpScope &scope,
	const ConnectionContext &context) {
	JumpSite site;
	if (context.inConnection) {
		const TraceUnit *child = world.module(context.instance.moduleName);
		if (!child)
			return site;
		const hdl::HdlPort *port = connectionPort(child->unit, context.connection);
		if (!port)
			return childModuleSite(world, context.instance);
		site = portDeclarationSite(child->unit, child->file, world.textOf(child->file), port->name);
		if (!site.valid)
			return childModuleSite(world, context.instance);
		site.kind = JumpKind::ChildPortDeclaration;
		site.instanceName = context.instance.instanceName;
		site.instanceLine = context.instance.line;
		site.detail = QStringLiteral("%1 %2 · 端口 %3 的声明").arg(context.instance.moduleName,
			context.instance.instanceName, port->name);
		return site;
	}
	if (context.onInstanceLine)
		return childModuleSite(world, context.instance);
	return site;
}

int siteIndexAt(const QVector<JumpSite> &sites, const QString &currentFile, int line, int column) {
	for (int i = 0; i < sites.size(); ++i) {
		const JumpSite &site = sites.at(i);
		if (!site.valid || site.line != line || !sameFile(site.file, currentFile))
			continue;
		if (site.column < 0)
			return i;
		if (column >= site.column && column <= site.column + std::max(1, site.length))
			return i;
	}
	return -1;
}

int nextSiteIndex(const QVector<JumpSite> &sites, const QString &currentFile, int line,
	int column) {
	if (sites.isEmpty())
		return -1;
	const int at = siteIndexAt(sites, currentFile, line, column);
	if (at >= 0)
		return (at + 1) % sites.size();
	for (int i = 0; i < sites.size(); ++i) {
		const JumpSite &site = sites.at(i);
		if (!site.valid || !sameFile(site.file, currentFile))
			continue;
		if (site.line > line || (site.line == line && site.column > column))
			return i;
	}
	return 0;
}

} // namespace svedit::analysis
