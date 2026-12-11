#include "diagram/WireUpPlan.h"

#include "diagram/WireUpScope.h"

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
	// fromInstance 为空是跨层接线的中间跳：源端是父模块自己的端口，没有实例可找。
	if (!hop.fromInstance.isEmpty() && !fromInstance) {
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
	if (hop.fromInstance.isEmpty()) {
		// 跨层接线的中间跳：源端是**父模块自己的端口**（上一跳刚给它加的），
		// 不需要在父模块里再连一个实例，只把目标实例接到这个端口上。
		const int index = portIndexIn(*parent, hop.fromPort);
		if (index >= 0) {
			fromPort = parent->ports.at(index);
		} else {
			// 上一跳刚给这个模块安排了端口，但文本还没写（同一份原文里看不到）：
			// 与 toPort 的处理一致，从 pendingPorts 认它。
			const QString key = hop.parentFile + QLatin1Char('|') + hop.fromPort;
			if (!plan->pendingPorts.contains(key)) {
				plan->errors.append(QStringLiteral("模块 %1 没有端口 %2（跨层接线的中间端口未建立）")
					.arg(hop.parentModule, hop.fromPort));
				return false;
			}
			fromPort = hdl::HdlPort();
			fromPort.name = hop.fromPort;
			fromPort.direction = plan->pendingPorts.value(key);
		}
		fromPortName = hop.fromPort;
	} else if (fromPortName.isEmpty()) {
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
	// 模块端口（跨层中间跳）驱动子实例的同向端口是正常写法，不算「两处驱动」。
	if (!hop.fromInstance.isEmpty() && !fromDirection.isEmpty() && !toDirection.isEmpty()
		&& fromDirection == toDirection) {
		plan->warnings.append(QStringLiteral("两侧端口方向相同（都是 %1）："
			"连接后同一网络被两处驱动或两处悬空，请确认")
			.arg(fromDirection));
	} else if (!hop.fromInstance.isEmpty() && fromDirection == QLatin1String("input")) {
		// 模块端口那条不适用：在它的模块体内它就是驱动方。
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

	if (!hop.fromInstance.isEmpty()
		&& !addInstanceConnection(parentText, *parent, hop.fromInstance, fromPortName, netName,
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

QVector<WireHop> buildWireHops(const WireUpScope &scope, const QString &fromInstance,
	const QString &fromPort, const QStringList &toPath, const QString &toPort,
	const QString &newPortName, const QString &newSourcePortDirection, QString *error) {
	const auto fail = [error](const QString &message) {
		if (error)
			*error = message;
		return QVector<WireHop>();
	};
	if (!scope.isValid())
		return fail(QStringLiteral("接线范围无效：找不到模块定义"));
	if (toPath.isEmpty())
		return fail(QStringLiteral("没有选择目标实例"));
	const int sourceIndex = scope.instanceIndex(fromInstance);
	if (sourceIndex < 0)
		return fail(QStringLiteral("%1 里找不到实例 %2").arg(scope.parentModule, fromInstance));
	const int targetIndex = scope.indexForPath(toPath);
	if (targetIndex < 0)
		return fail(QStringLiteral("层次里找不到 %1").arg(toPath.join(QLatin1Char('.'))));
	if (toPath.size() == 1 && toPath.first() == fromInstance)
		return fail(QStringLiteral("起点与目标不能是同一个实例"));

	const WireUpInstance &source = scope.instances.at(sourceIndex);
	const WireUpInstance &target = scope.instances.at(targetIndex);
	// 深一层的端口名：目标端新端口用调用方给的名字（空 = 沿用源端口名）。
	const QString leafPortName = toPort.isEmpty()
		? (newPortName.trimmed().isEmpty() ? fromPort : newPortName.trimmed())
		: toPort;
	const QString netName = leafPortName.isEmpty() ? fromPort : leafPortName;

	// 信号穿过的中间端口方向沿用**目标端口方向**：往下送就是 input，往回抽就是 output。
	QString leafDirection;
	if (!toPort.isEmpty()) {
		for (const WireUpPort &port : target.ports) {
			if (port.name == toPort) {
				leafDirection = port.direction;
				break;
			}
		}
	}
	if (leafDirection.isEmpty()) {
		// 目标端要新建端口：方向由源端反向推导（与同层接线的规则一致）。
		QString sourceDirection;
		if (fromPort.isEmpty()) {
			sourceDirection = newSourcePortDirection.isEmpty()
				? QStringLiteral("output") : newSourcePortDirection;
		} else {
			for (const WireUpPort &port : source.ports) {
				if (port.name == fromPort) {
					sourceDirection = port.direction;
					break;
				}
			}
		}
		leafDirection = sourceDirection == QLatin1String("input")
			? QStringLiteral("output") : QStringLiteral("input");
	}

	QVector<WireHop> hops;
	QString previousPort = fromPort;
	for (int level = 0; level < toPath.size(); ++level) {
		const QStringList nodePath = toPath.mid(0, level + 1);
		const int nodeIndex = scope.indexForPath(nodePath);
		if (nodeIndex < 0)
			return fail(QStringLiteral("层次里找不到 %1").arg(nodePath.join(QLatin1Char('.'))));
		const WireUpInstance &node = scope.instances.at(nodeIndex);
		const bool last = (level + 1 == toPath.size());

		WireHop hop;
		if (level == 0) {
			hop.parentFile = scope.parentFile;
			hop.parentModule = scope.parentModule;
			hop.fromInstance = source.instanceName;
			hop.fromModule = source.moduleName;
			hop.fromModuleFile = source.definitionFile;
		} else {
			const int parentIndex = scope.indexForParentOf(node);
			if (parentIndex < 0)
				return fail(QStringLiteral("层次里找不到 %1 的父实例")
					.arg(node.pathText()));
			const WireUpInstance &above = scope.instances.at(parentIndex);
			hop.parentFile = above.definitionFile;
			hop.parentModule = above.moduleName;
			hop.fromInstance = QString();
			hop.fromModule = above.moduleName;
			hop.fromModuleFile = above.definitionFile;
		}
		hop.fromPort = previousPort;
		hop.toInstance = node.instanceName;
		hop.toModule = node.moduleName;
		hop.toModuleFile = node.definitionFile;
		hop.netName = netName;
		if (last) {
			hop.toPort = toPort;
			if (toPort.isEmpty()) {
				hop.newToPort.name = leafPortName;
				hop.newToPort.direction = leafDirection;
			}
		} else {
			// 中间层：给这个模块加一个端口（名字沿用网名），再在自己体内把它接到下一层。
			hop.toPort = QString();
			hop.newToPort.name = netName;
			hop.newToPort.direction = leafDirection;
			previousPort = netName;
		}
		if (level == 0 && fromPort.isEmpty()) {
			hop.newFromPort.name = leafPortName;
			hop.newFromPort.direction = newSourcePortDirection.isEmpty()
				? QStringLiteral("output") : newSourcePortDirection;
		}
		hops.append(hop);
	}
	if (error)
		error->clear();
	return hops;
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