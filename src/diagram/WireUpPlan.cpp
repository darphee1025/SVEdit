#include "diagram/WireUpPlan.h"

#include <QFileInfo>
#include <QRegularExpression>

#include <algorithm>

namespace svedit::diagram {
namespace {

/// 找模块定义单元；同名多定义时取第一个（与项目索引「第一个 wins」同口径）。
const hdl::HdlUnit *findUnit(const hdl::HdlDocument &doc, const QString &moduleName) {
	for (const hdl::HdlUnit &unit : doc.units) {
		if (unit.name == moduleName)
			return &unit;
	}
	return nullptr;
}

const hdl::HdlInstance *findInstance(const hdl::HdlUnit &unit, const QString &instanceName) {
	for (const hdl::HdlInstance &instance : unit.instances) {
		if (instance.instanceName == instanceName)
			return &instance;
	}
	return nullptr;
}

int portIndexIn(const hdl::HdlUnit &unit, const QString &name) {
	if (name.isEmpty())
		return -1;
	for (int i = 0; i < unit.ports.size(); ++i) {
		if (unit.ports.at(i).name == name)
			return i;
	}
	return -1;
}

/// ANSI 端口表里追加一个端口的文本（带前导逗号）。
QString ansiPortText(const hdl::HdlPort &port) {
	QString text = QStringLiteral(",");
	text += QLatin1Char(' ') + (port.direction.isEmpty()
		? QStringLiteral("input") : port.direction);
	text += QLatin1Char(' ') + (port.type.isEmpty()
		? QStringLiteral("logic") : port.type);
	if (!port.width.isEmpty())
		text += QLatin1Char(' ') + port.width;
	text += QLatin1Char(' ') + port.name;
	return text;
}

/// 非 ANSI：端口表加名字 + 体内加方向声明，返回两处编辑。
void planNonAnsiPort(const hdl::HdlUnit &unit, const QString &text, const hdl::HdlPort &port,
	const QString &label, const QString &file, WirePlan *plan) {
	plan->edits.append(WireEdit{file, unit.portListCloseOffset,
		QStringLiteral(", ") + port.name, label + QStringLiteral("（端口表）"), 0});
	const int endOffset = unit.endOffset >= 0 ? unit.endOffset : text.size();
	const int bodyLine = text.lastIndexOf(QLatin1Char('\n'), endOffset);
	const int insertAt = bodyLine >= 0 ? bodyLine : endOffset;
	QString decl = QLatin1Char('\n') + QStringLiteral("  ")
		+ (port.direction.isEmpty() ? QStringLiteral("input") : port.direction);
	decl += QLatin1Char(' ') + (port.type.isEmpty() ? QStringLiteral("logic") : port.type);
	if (!port.width.isEmpty())
		decl += QLatin1Char(' ') + port.width;
	decl += QLatin1Char(' ') + port.name + QLatin1Char(';');
	plan->edits.append(WireEdit{file, insertAt, decl,
		label + QStringLiteral("（体内声明）"), 0});
}

/// 在一侧模块定义里为端口（newPort）加声明；alreadyOk 返回该端口是否已存在。
bool ensureModulePort(const QString &moduleName, const QString &file, const QString &text,
	const hdl::HdlPort &port, const QString &label, WirePlan *plan) {
	if (file.isEmpty()) {
		plan->errors.append(QStringLiteral("模块 %1 的定义文件未知，无法加端口")
			.arg(moduleName));
		return false;
	}
	const hdl::HdlDocument doc = hdl::parseHdl(text);
	const hdl::HdlUnit *unit = findUnit(doc, moduleName);
	if (!unit) {
		plan->errors.append(QStringLiteral("文件 %1 里找不到模块 %2")
			.arg(QFileInfo(file).fileName(), moduleName));
		return false;
	}
	if (portIndexIn(*unit, port.name) >= 0)
		return true; // 已存在，不用改
	// 本计划里已安排过同一个端口（多阶接线共用）：不重复插入。
	const QString key = file + QLatin1Char('|') + port.name;
	if (plan->pendingPorts.contains(key))
		return true;
	plan->pendingPorts.insert(key, port.direction);
	if (unit->portListOpenOffset < 0 || unit->portListCloseOffset < 0) {
		plan->errors.append(QStringLiteral("模块 %1 没有可识别的端口表").arg(moduleName));
		return false;
	}
	if (!unit->ansiPorts) {
		planNonAnsiPort(*unit, text, port, label, file, plan);
		return true;
	}
	plan->edits.append(WireEdit{file, unit->portListCloseOffset, ansiPortText(port),
		label, port.line});
	return true;
}

/// 在实例的连接表里加一条命名连接。
bool addInstanceConnection(const QString &text, const hdl::HdlUnit &unit,
	const QString &instanceName, const QString &portName, const QString &netName,
	const QString &file, const QString &label, WirePlan *plan) {
	const hdl::HdlInstance *instance = findInstance(unit, instanceName);
	if (!instance) {
		plan->errors.append(QStringLiteral("模块 %1 里找不到实例 %2")
			.arg(unit.name, instanceName));
		return false;
	}
	if (instance->connectionCloseOffset < 0) {
		plan->errors.append(QStringLiteral("实例 %1 的端口连接表无法定位（不是 (...) 形式）")
			.arg(instanceName));
		return false;
	}
	// 该实例已显式连过这个端口：不重复添加，交给调用方改线。
	for (const hdl::HdlConnection &connection : instance->connections) {
		if (connection.port == portName) {
			plan->warnings.append(QStringLiteral("实例 %1 已经连接了 .%2（%3），未重复添加")
				.arg(instanceName, portName, connection.expression));
			return true;
		}
	}
	const int insertAt = instance->connectionCloseOffset;
	bool hasComma = false;
	for (int i = insertAt - 1; i > instance->connectionOpenOffset; --i) {
		const QChar ch = text.at(i);
		if (ch.isSpace())
			continue;
		hasComma = ch == QLatin1Char(',');
		break;
	}
	const QString connection = QStringLiteral(".%1 (%2)").arg(portName, netName);
	plan->edits.append(WireEdit{file, insertAt,
		(hasComma ? QStringLiteral(" ") : QStringLiteral(", ")) + connection,
		label, instance->line});
	return true;
}

} // namespace

bool planHop(const WireHop &hop, const QString &parentText, const QString &fromModuleText,
	const QString &toModuleText, WirePlan *plan) {
	if (!plan)
		return false;

	const hdl::HdlDocument parentDoc = hdl::parseHdl(parentText);
	const hdl::HdlUnit *parent = findUnit(parentDoc, hop.parentModule);
	if (!parent) {
		plan->errors.append(QStringLiteral("父文件 %1 里找不到模块 %2")
			.arg(QFileInfo(hop.parentFile).fileName(), hop.parentModule));
		return false;
	}
	const hdl::HdlInstance *fromInstance = findInstance(*parent, hop.fromInstance);
	const hdl::HdlInstance *toInstance = findInstance(*parent, hop.toInstance);
	if (!fromInstance) {
		plan->errors.append(QStringLiteral("父模块 %1 里找不到实例 %2")
			.arg(hop.parentModule, hop.fromInstance));
		return false;
	}
	if (!toInstance) {
		plan->errors.append(QStringLiteral("父模块 %1 里找不到实例 %2")
			.arg(hop.parentModule, hop.toInstance));
		return false;
	}

	// ---- 源端端口：已有则用，没有则写进源模块定义 ----
	hdl::HdlPort fromPort = hop.newFromPort;
	QString fromPortName = hop.fromPort;
	if (fromPortName.isEmpty()) {
		if (fromPort.name.isEmpty()) {
			plan->errors.append(QStringLiteral("缺少源端新端口定义"));
			return false;
		}
		fromPortName = fromPort.name;
		if (!ensureModulePort(hop.fromModule, hop.fromModuleFile, fromModuleText, fromPort,
			QStringLiteral("%1 端口表 +1").arg(hop.fromModule), plan))
			return false;
	} else {
		const hdl::HdlDocument fromDoc = hdl::parseHdl(fromModuleText);
		const hdl::HdlUnit *fromUnit = findUnit(fromDoc, hop.fromModule);
		const int index = fromUnit ? portIndexIn(*fromUnit, fromPortName) : -1;
		if (index >= 0) {
			fromPort = fromUnit->ports.at(index);
		} else {
			// 多阶接线：这个端口可能是本计划前一阶刚安排的。
			const QString key = hop.fromModuleFile + QLatin1Char('|') + fromPortName;
			if (!plan->pendingPorts.contains(key)) {
				plan->errors.append(QStringLiteral("模块 %1 没有端口 %2")
					.arg(hop.fromModule, fromPortName));
				return false;
			}
			fromPort = hdl::HdlPort();
			fromPort.name = fromPortName;
			fromPort.direction = plan->pendingPorts.value(key);
		}
	}

	// ---- 目标端端口 ----
	hdl::HdlPort toPort = hop.newToPort;
	QString toPortName = hop.toPort;
	if (toPortName.isEmpty()) {
		if (toPort.name.isEmpty())
			toPort.name = fromPortName;
		toPortName = toPort.name;
		if (toPort.direction.isEmpty()) {
			// 方向与源端相反：源 output → 目标 input；源 input → 目标 output。
			toPort.direction = fromPort.direction == QLatin1String("output")
				? QStringLiteral("input") : QStringLiteral("output");
		}
		if (!ensureModulePort(hop.toModule, hop.toModuleFile, toModuleText, toPort,
			QStringLiteral("%1 端口表 +1").arg(hop.toModule), plan))
			return false;
	} else {
		const hdl::HdlDocument toDoc = hdl::parseHdl(toModuleText);
		const hdl::HdlUnit *toUnit = findUnit(toDoc, hop.toModule);
		const int index = toUnit ? portIndexIn(*toUnit, toPortName) : -1;
		if (index >= 0) {
			toPort = toUnit->ports.at(index);
		} else {
			const QString key = hop.toModuleFile + QLatin1Char('|') + toPortName;
			if (!plan->pendingPorts.contains(key)) {
				plan->errors.append(QStringLiteral("模块 %1 没有端口 %2")
					.arg(hop.toModule, toPortName));
				return false;
			}
			toPort = hdl::HdlPort();
			toPort.name = toPortName;
			toPort.direction = plan->pendingPorts.value(key);
		}
	}

	// ---- 方向校验：两端都必须在模块定义里存在，且方向相反 ----
	const QString fromDirection = fromPort.direction;
	const QString toDirection = toPort.direction;
	if (!fromDirection.isEmpty() && !toDirection.isEmpty()
		&& fromDirection == toDirection) {
		plan->warnings.append(QStringLiteral("两侧端口方向相同（都是 %1）："
			"连接后同一网络被两处驱动或两处悬空，请确认")
			.arg(fromDirection));
	} else if (fromDirection == QLatin1String("input")) {
		plan->warnings.append(QStringLiteral("源端口 %1.%2 是 input：接线后由对端驱动它")
			.arg(hop.fromModule, fromPortName));
	}

	// ---- 父文件：wire 声明（可省）+ 两条连接 ----
	const QString netName = hop.netName.isEmpty() ? toPortName : hop.netName;
	bool parentDeclaresNet = false;
	for (const hdl::HdlNamed &named : parent->declarations) {
		if (named.name == netName) {
			parentDeclaresNet = true;
			break;
		}
	}
	for (const hdl::HdlPort &port : parent->ports) {
		if (port.name == netName) {
			parentDeclaresNet = true;
			break;
		}
	}
	if (parentDeclaresNet) {
		plan->warnings.append(QStringLiteral("父模块已声明 %1，直接复用").arg(netName));
	} else if (!hop.skipWireDeclaration) {
		// 插到第一条实例声明所在行的行首（没有实例则插到 end* 之前），缩进沿用那一行。
		int insertAt = -1;
		if (!parent->instances.isEmpty()) {
			int lineStart = 0;
			for (int line = 0; line < parent->instances.first().line; ++line) {
				const int next = parentText.indexOf(QLatin1Char('\n'), lineStart);
				if (next < 0) {
					lineStart = -1;
					break;
				}
				lineStart = next + 1;
			}
			if (lineStart >= 0 && lineStart < parentText.size())
				insertAt = lineStart;
		}
		if (insertAt < 0) {
			const int endOffset = parent->endOffset >= 0 ? parent->endOffset : parentText.size();
			const int lineStart = parentText.lastIndexOf(QLatin1Char('\n'), endOffset) + 1;
			insertAt = lineStart > 0 ? lineStart : endOffset;
		}
		// 该行缩进
		QString indent;
		for (int i = insertAt; i < parentText.size(); ++i) {
			const QChar ch = parentText.at(i);
			if (ch == QLatin1Char(' ') || ch == QLatin1Char('\t'))
				indent += ch;
			else
				break;
		}
		if (indent.isEmpty())
			indent = QStringLiteral("  ");
		plan->edits.append(WireEdit{hop.parentFile, insertAt,
			indent + QStringLiteral("wire ") + netName + QLatin1Char(';') + QLatin1Char('\n'),
			QStringLiteral("%1 声明 wire").arg(hop.parentModule), 0});
	}

	if (!addInstanceConnection(parentText, *parent, hop.fromInstance, fromPortName, netName,
		hop.parentFile, QStringLiteral("%1 增连").arg(hop.fromInstance), plan))
		return false;
	if (!addInstanceConnection(parentText, *parent, hop.toInstance, toPortName, netName,
		hop.parentFile, QStringLiteral("%1 增连").arg(hop.toInstance), plan))
		return false;

	for (const WireEdit &edit : plan->edits) {
		if (!edit.file.isEmpty() && !plan->touchedFiles.contains(edit.file))
			plan->touchedFiles.append(edit.file);
	}
	return true;
}

WirePlan buildWirePlan(const QVector<WireHop> &hops,
	const QHash<QString, QString> &textByFile) {
	WirePlan plan;
	for (const WireHop &hop : hops) {
		const QString parentText = textByFile.value(hop.parentFile);
		const QString fromText = textByFile.value(hop.fromModuleFile);
		const QString toText = textByFile.value(hop.toModuleFile);
		if (parentText.isNull()) {
			plan.errors.append(QStringLiteral("缺少父文件内容：%1").arg(hop.parentFile));
			continue;
		}
		if (fromText.isNull() || toText.isNull()) {
			plan.errors.append(QStringLiteral("缺少模块定义内容：%1 / %2")
				.arg(hop.fromModuleFile, hop.toModuleFile));
			continue;
		}
		planHop(hop, parentText, fromText, toText, &plan);
	}
	// 每文件内 offset 降序：从后往前插入，行号不漂移。同 offset 保持登记顺序。
	std::stable_sort(plan.edits.begin(), plan.edits.end(),
		[](const WireEdit &a, const WireEdit &b) {
			if (a.file != b.file)
				return a.file < b.file;
			if (a.offset != b.offset)
				return a.offset > b.offset;
			return a.order > b.order;
		});
	return plan;
}

} // namespace svedit::diagram