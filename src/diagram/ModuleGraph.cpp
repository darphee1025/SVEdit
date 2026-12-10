#include "diagram/ModuleGraph.h"

#include "hdl/HdlKeywordSets.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>

#include <algorithm>

namespace svedit::diagram {
namespace {

const QSet<QString> &hdlWords() {
	static const QSet<QString> words = [] {
		QSet<QString> set;
		auto add = [&set](const char *table) {
			for (const QString &word : QString::fromLatin1(table).split(QLatin1Char(' '),
				Qt::SkipEmptyParts))
				set.insert(word);
		};
		add(hdl::kVerilogKeywords);
		add(hdl::kSystemVerilogKeywords);
		add(hdl::kSystemTasks);
		add(hdl::kUvmMacros);
		add(hdl::kUvmFunctions);
		return set;
	}();
	return words;
}

QStringList identifiers(const QString &text) {
	QStringList result;
	static const QRegularExpression re(QStringLiteral("[A-Za-z_$][A-Za-z0-9_$]*"));
	auto it = re.globalMatch(text);
	while (it.hasNext()) {
		const QString name = it.next().captured(0);
		if (!hdlWords().contains(name) && !result.contains(name))
			result.append(name);
	}
	return result;
}

/// 表达式是「单个已声明信号引用」时返回基名：允许任意位选/段选（a[1:0]、a[i][3:0]），
/// 其余（拼接、运算、层次引用）返回空——它们的位置要按引用到的信号集合判定。
QString simpleSignalBase(const QString &expression, const QSet<QString> &declared) {
	static const QRegularExpression re(QStringLiteral(
		"^\\s*([A-Za-z_$][A-Za-z0-9_$]*)\\s*(?:\\[[^\\]]*\\]\\s*)*$"));
	const QRegularExpressionMatch match = re.match(expression);
	if (!match.hasMatch())
		return QString();
	const QString name = match.captured(1);
	return declared.contains(name) ? name : QString();
}

int findTopLevelEquals(const QString &text) {
	int depth = 0;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{')) {
			++depth;
		} else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}')) {
			depth = std::max(0, depth - 1);
		} else if (ch == QLatin1Char('=') && depth == 0) {
			const QChar prev = i > 0 ? text.at(i - 1) : QChar();
			const QChar next = i + 1 < text.size() ? text.at(i + 1) : QChar();
			if (prev != QLatin1Char('=') && prev != QLatin1Char('!') && prev != QLatin1Char('<')
				&& prev != QLatin1Char('>') && next != QLatin1Char('='))
				return i;
		}
	}
	return -1;
}

QStringList splitTopLevelCommas(const QString &text) {
	QStringList parts;
	int depth = 0;
	int start = 0;
	for (int i = 0; i < text.size(); ++i) {
		const QChar ch = text.at(i);
		if (ch == QLatin1Char('(') || ch == QLatin1Char('[') || ch == QLatin1Char('{'))
			++depth;
		else if (ch == QLatin1Char(')') || ch == QLatin1Char(']') || ch == QLatin1Char('}'))
			depth = std::max(0, depth - 1);
		else if (ch == QLatin1Char(',') && depth == 0) {
			parts.append(text.mid(start, i - start));
			start = i + 1;
		}
	}
	parts.append(text.mid(start));
	return parts;
}

const hdl::HdlUnit *findUnit(const project::ProjectIndex &index, const QString &module,
	const QString &file, int line) {
	const hdl::HdlUnit *best = nullptr;
	for (const project::ProjectIndex::ParsedUnit &parsed : index.parsedUnits()) {
		if (parsed.unit.name != module)
			continue;
		if (!file.isEmpty() && parsed.file != file)
			continue;
		if (parsed.unit.line == line)
			return &parsed.unit;
		if (!best)
			best = &parsed.unit;
	}
	return best;
}

QString readText(const QString &file) {
	QFile input(file);
	if (!input.open(QIODevice::ReadOnly | QIODevice::Text))
		return QString();
	return QString::fromUtf8(input.readAll());
}

PortInfo portInfo(const hdl::HdlPort &port) {
	PortInfo info;
	info.name = port.name;
	info.direction = port.direction;
	info.type = port.type;
	info.width = port.width;
	info.line = port.line;
	info.interfacePort = port.interfacePort;
	return info;
}

void addSignal(QVector<SignalInfo> *signalList, const QString &name, const QString &kind,
	const QString &direction, const QString &width, int line, bool topPort) {
	if (name.isEmpty())
		return;
	for (SignalInfo &signal : *signalList) {
		if (signal.name != name)
			continue;
		if (topPort) {
			signal.topPort = true;
			signal.kind = kind;
			signal.direction = direction;
			signal.width = width;
			signal.line = line;
		}
		if (!signal.topPort && signal.kind.isEmpty())
			signal.kind = kind;
		return;
	}
	SignalInfo info;
	info.name = name;
	info.kind = kind;
	info.direction = direction;
	info.width = width;
	info.line = line;
	info.topPort = topPort;
	signalList->append(info);
}

} // namespace

ModuleGraph buildModuleGraph(const QString &moduleName, const QString &file, int line,
	const project::ProjectIndex &index, const QString &currentText) {
	ModuleGraph graph;
	graph.moduleName = moduleName;
	graph.file = file;
	graph.line = std::max(0, line);

	QString text;
	if (!currentText.isEmpty())
		text = currentText;
	else if (!file.isEmpty())
		text = readText(file);
	if (text.isEmpty() && !file.isEmpty()) {
		graph.warnings << QStringLiteral("无法读取模块源文件：%1").arg(file);
		return graph;
	}

	hdl::HdlDocument document;
	// `default_nettype none 与宏抑制只存在于解析出来的文档里：无论 unit 是否来自
	// 项目索引，都用同一份文本解析一次，避免隐式判定丢上下文。
	if (!text.isEmpty())
		document = hdl::parseHdl(text);
	// 模块名可能来自 `define 宏实例：索引与源文件里登记的是展开后的名字。
	const QString resolvedModule = index.resolvedModuleName(moduleName);
	const hdl::HdlUnit *unit = findUnit(index, resolvedModule, file, line);
	if (!unit && !document.units.isEmpty()) {
		for (const hdl::HdlUnit &candidate : document.units) {
			if (candidate.name != resolvedModule)
				continue;
			unit = &candidate;
			if (candidate.line == line)
				break;
		}
	}
	if (!unit) {
		graph.warnings << QStringLiteral("未找到模块定义：%1").arg(moduleName);
		return graph;
	}
	graph.line = unit->line;
	if (graph.file.isEmpty()) {
		for (const project::ProjectIndex::ParsedUnit &parsed : index.parsedUnits()) {
			if (parsed.unit.name == unit->name && parsed.unit.line == unit->line) {
				graph.file = parsed.file;
				break;
			}
		}
	}
	if (text.isEmpty() && !graph.file.isEmpty())
		text = readText(graph.file);

	QSet<QString> parentSignals;
	for (const hdl::HdlPort &port : unit->ports) {
		parentSignals.insert(port.name);
		graph.declaredSignals.insert(port.name);
		graph.topPorts.append(portInfo(port));
		addSignal(&graph.signalList, port.name, QStringLiteral("port"), port.direction,
			port.width, port.line, true);
	}
	for (const hdl::HdlNamed &declaration : unit->declarations) {
		parentSignals.insert(declaration.name);
		graph.declaredSignals.insert(declaration.name);
		addSignal(&graph.signalList, declaration.name, declaration.kind.isEmpty()
			? QStringLiteral("declaration") : declaration.kind, QString(), declaration.width,
			declaration.line, false);
	}

	// 子实例与其端口连接。
	for (const hdl::HdlInstance &instance : unit->instances) {
		BlockInfo block;
		block.instanceName = instance.instanceName;
		block.moduleName = instance.moduleName;
		block.file = graph.file;
		block.line = instance.line;
		// 子模块名可能是 `define 宏，同名模块也可能重复定义：一律用索引选定的那条定义，
		// 不按本文件的扫描顺序挑，否则图与层次树/跳转各说一套。
		const project::ProjectIndex::ParsedUnit *chosen = index.moduleUnit(instance.moduleName);
		const QVector<project::ProjectIndex::Definition> childDefs =
			index.definitions(instance.moduleName);
		const hdl::HdlUnit *child = chosen ? &chosen->unit : nullptr;
		if (!child) {
			block.unresolved = true;
			graph.warnings << QStringLiteral("子模块 %1 未在项目索引中，端口方向未知")
				.arg(instance.moduleName);
		} else {
			for (const hdl::HdlPort &port : child->ports)
				block.ports.append(portInfo(port));
			if (childDefs.size() > 1) {
				graph.warnings << QStringLiteral("子模块 %1 重复定义 %2 处，本图使用 %3:%4")
					.arg(instance.moduleName).arg(childDefs.size())
					.arg(QFileInfo(childDefs.first().file).fileName())
					.arg(childDefs.first().line + 1);
			}
		}
		const int blockIndex = graph.blocks.size();
		graph.blocks.append(block);

		QSet<QString> explicitPorts;
		for (const hdl::HdlConnection &connection : instance.connections) {
			if (!connection.port.isEmpty())
				explicitPorts.insert(connection.port);
		}

		for (const hdl::HdlConnection &connection : instance.connections) {
			if (connection.wildcard) {
				// .*base 按「base 的成员名」匹配端口，成员要靠类型解析才知道。
				// 这里既不按本层同名信号乱连（连的是另一个网络），也不画 base 引脚
				// （它不是端口），只把这一层通配未展开讲清楚。
				if (!connection.wildcardBase.isEmpty()) {
					graph.warnings << QStringLiteral(
						"实例 %1 用 .*%2，端口名按 %2 的成员匹配，暂不展开为引脚")
						.arg(instance.instanceName, connection.wildcardBase);
					continue;
				}
				// .* 是「按名字隐式连接」：父层有同名网络的子端口都要连出来，
				// 否则整块写 .* 的实例在图上一个引脚都没有。
				if (!child) {
					graph.warnings << QStringLiteral("实例 %1 用 .*，但子模块 %2 未在项目索引中，通配端口无法展开")
						.arg(instance.instanceName, instance.moduleName);
					continue;
				}
				for (const hdl::HdlPort &port : child->ports) {
					if (explicitPorts.contains(port.name) || !parentSignals.contains(port.name))
						continue;
					ConnectionInfo info;
					info.block = blockIndex;
					info.port = port.name;
					info.expression = port.name;
					info.parentSignal = port.name;
					info.net = port.name;
					info.referencedSignals.append(port.name);
					info.childInput = port.direction == QLatin1String("input")
						|| port.direction == QLatin1String("inout");
					info.childOutput = port.direction == QLatin1String("output")
						|| port.direction == QLatin1String("inout");
					info.file = graph.file;
					info.line = connection.line;
					info.column = connection.column;
					graph.connections.append(info);
					graph.structuralSignals.insert(port.name);
				}
				continue;
			}
			ConnectionInfo info;
			info.block = blockIndex;
			info.expression = connection.expression.trimmed();
			info.file = graph.file;
			info.line = connection.line;
			info.column = connection.column;
			info.port = connection.port;
			const hdl::HdlPort *childPort = nullptr;
			if (child) {
				if (!connection.port.isEmpty()) {
					for (const hdl::HdlPort &port : child->ports) {
						if (port.name == connection.port) {
							childPort = &port;
							break;
						}
					}
				} else if (connection.position >= 0
					&& connection.position < child->ports.size()) {
					childPort = &child->ports.at(connection.position);
				}
			}
			if (childPort) {
				info.port = childPort->name;
				info.childInput = childPort->direction == QLatin1String("input")
					|| childPort->direction == QLatin1String("inout");
				info.childOutput = childPort->direction == QLatin1String("output")
					|| childPort->direction == QLatin1String("inout");
			} else {
				// 未解析模块：按输入方向暂放在左侧，图上用虚线块提示。
				info.childInput = true;
			}
			if (info.port.isEmpty())
				info.port = QStringLiteral("#%1").arg(connection.position + 1);
			// 切片/串联等表达式不等于声明名：简单引用（IDENT + 任意切片）收敛到基名，
			// 其余表达式登记它引用到的已声明信号，供筛选与成束使用。
			const QString base = simpleSignalBase(info.expression, parentSignals);
			if (!base.isEmpty()) {
				info.parentSignal = base;
				info.net = base;
				info.referencedSignals.append(base);
			} else {
				info.net = info.expression.isEmpty() ? QStringLiteral("未连接") : info.expression;
				for (const QString &name : identifiers(info.expression)) {
					if (parentSignals.contains(name) && !info.referencedSignals.contains(name))
						info.referencedSignals.append(name);
				}
			}
			graph.connections.append(info);
			for (const QString &name : info.referencedSignals)
				graph.structuralSignals.insert(name);
		}
	}
	// assign 目录：按行扫描，只收集直接 assign；不展开过程赋值。
	QSet<QString> assignedSignals;
	QString clean = text.isEmpty() ? QString() : hdl::sanitizeHdl(text);
	const QStringList lines = clean.split(QLatin1Char('\n'));
	const int firstLine = std::max(0, unit->line);
	const int lastLine = unit->endLine >= 0 ? unit->endLine : lines.size() - 1;
	for (int lineNumber = firstLine; lineNumber <= lastLine && lineNumber < lines.size();
		++lineNumber) {
		const QString trimmed = lines.at(lineNumber).trimmed();
		if (!trimmed.startsWith(QLatin1String("assign"))
			|| trimmed.size() <= 6 || !trimmed.at(6).isSpace())
			continue;
		const QString body = trimmed.mid(6).trimmed();
		for (const QString &part : splitTopLevelCommas(body)) {
			const int equals = findTopLevelEquals(part);
			if (equals < 0)
				continue;
			AssignRelation relation;
			relation.text = part.simplified();
			relation.lhs = identifiers(part.left(equals));
			relation.rhs = identifiers(part.mid(equals + 1));
			relation.line = lineNumber;
			relation.column = 0;
			if (relation.lhs.isEmpty() || relation.rhs.isEmpty())
				continue;
			graph.assigns.append(relation);
			for (const QString &name : relation.lhs + relation.rhs) {
				assignedSignals.insert(name);
				addSignal(&graph.signalList, name, QStringLiteral("assign"), QString(), QString(),
					lineNumber, false);
			}
		}
	}

	// 隐式线网：只作为实例端口连接表达式出现、本模块从未声明的名字。图上它们确实驱动一根网络，
	// 所以按结构信号参与显示/隐藏，但打上 implicitNet 标记，筛选面板里单独成类。
	// 判定与大纲「隐式」分组、源码竖条共用 hdl::findImplicitNets()，不各算各的。
	for (const hdl::HdlImplicitNet &net : hdl::findImplicitNets(*unit, document)) {
		if (graph.declaredSignals.contains(net.name))
			continue;
		graph.implicitSignals.insert(net.name);
		addSignal(&graph.signalList, net.name, QStringLiteral("implicit"), QString(),
			QString(), net.line, false);
	}

	for (SignalInfo &signal : graph.signalList) {
		signal.implicitNet = graph.implicitSignals.contains(signal.name);
		signal.structural = signal.topPort || signal.implicitNet
			|| graph.structuralSignals.contains(signal.name);
		if (!signal.structural && !signal.topPort && assignedSignals.contains(signal.name)) {
			signal.assignOnly = true;
			signal.kind = QStringLiteral("assign");
		} else {
			signal.assignOnly = false;
		}
	}
	// 只保留图上可见/可加入的信号：端口、结构网络、assign 信号；未被使用的声明不进筛选面板。
	graph.signalList.erase(std::remove_if(graph.signalList.begin(), graph.signalList.end(),
		[](const SignalInfo &signal) {
			return !signal.topPort && !signal.structural && !signal.assignOnly;
		}), graph.signalList.end());
	std::stable_sort(graph.signalList.begin(), graph.signalList.end(),
		[](const SignalInfo &a, const SignalInfo &b) {
			const auto rank = [](const SignalInfo &s) {
				if (s.topPort) return 0;
				if (s.structural) return 1;
				if (s.assignOnly) return 2;
				return 3;
			};
			const int ra = rank(a);
			const int rb = rank(b);
			if (ra != rb)
				return ra < rb;
			return a.name < b.name;
		});
	return graph;
}

namespace {

struct NetEnds {
	QSet<int> producers;
	QSet<int> consumers;
	/// 每个 (块, 端口) 端：网络在该块上的形式端口名，供画布端口方块反查。
	QHash<int, QString> producerPort;
	QHash<int, QString> consumerPort;
	bool broken = false;
};

QString bundleKey(BundleKind kind, int fromBlock, int toBlock) {
	return QStringLiteral("%1:%2:%3").arg(int(kind)).arg(fromBlock).arg(toBlock);
}

} // namespace

QVector<BundleInfo> buildBundles(const ModuleGraph &graph, const QSet<QString> &hidden,
	const QSet<QString> &split, QSet<QString> *individualNets,
	const QSet<QString> &hiddenBlocks, int minNets) {
	QSet<QString> topInputs;
	QSet<QString> topOutputs;
	for (const PortInfo &port : graph.topPorts) {
		if (port.direction == QLatin1String("output"))
			topOutputs.insert(port.name);
		else
			topInputs.insert(port.name);
	}

	QHash<QString, NetEnds> ends;
	for (const ConnectionInfo &connection : graph.connections) {
		const QString &net = connection.net;
		if (net.isEmpty() || net == QStringLiteral("未连接"))
			continue;
		if (hidden.contains(net)
			|| (!connection.parentSignal.isEmpty() && hidden.contains(connection.parentSignal)))
			continue;
		// 复合表达式（拼接/运算）没有单一网络名：引用到的信号全部被隐藏时，
		// 这条连接也不画，否则「取消全部信号」后仍会留线。
		if (!connection.referencedSignals.isEmpty()) {
			bool allHidden = true;
			for (const QString &name : connection.referencedSignals) {
				if (!hidden.contains(name)) {
					allHidden = false;
					break;
				}
			}
			if (allHidden)
				continue;
		}
		if (connection.block < 0 || connection.block >= graph.blocks.size())
			continue;
		if (hiddenBlocks.contains(graph.blocks.at(connection.block).instanceName))
			continue;
		NetEnds &entry = ends[net];
		if (!connection.childInput && !connection.childOutput) {
			entry.broken = true;
			continue;
		}
		if (connection.childOutput)
			entry.producers.insert(connection.block);
		if (connection.childInput)
			entry.consumers.insert(connection.block);
		if (connection.childOutput && !connection.port.isEmpty())
			entry.producerPort.insert(connection.block, connection.port);
		if (connection.childInput && !connection.port.isEmpty())
			entry.consumerPort.insert(connection.block, connection.port);
	}

	QMap<QString, BundleInfo> bundles;
	QSet<QString> individual;
	const auto addNet = [&bundles](BundleKind kind, int fromBlock, int toBlock,
		const QString &net, const QString &fromPort, const QString &toPort) {
		BundleInfo &bundle = bundles[bundleKey(kind, fromBlock, toBlock)];
		bundle.kind = kind;
		bundle.fromBlock = fromBlock;
		bundle.toBlock = toBlock;
		if (!bundle.nets.contains(net))
			bundle.nets.append(net);
		if (!fromPort.isEmpty())
			bundle.fromPorts.append(fromPort);
		if (!toPort.isEmpty())
			bundle.toPorts.append(toPort);
	};

	for (auto it = ends.cbegin(); it != ends.cend(); ++it) {
		const QString &net = it.key();
		const NetEnds &entry = it.value();
		if (split.contains(net) || entry.broken) {
			individual.insert(net);
			continue;
		}
		bool placed = false;
		if (topInputs.contains(net)) {
			for (int to : entry.consumers) {
				if (to < 0)
					continue;
				addNet(BundleKind::TopInputToBlock, -1, to, net, QString(),
					entry.consumerPort.value(to));
				placed = true;
			}
		}
		for (int from : entry.producers) {
			for (int to : entry.consumers) {
				if (from == to)
					continue;
				addNet(BundleKind::ModuleToModule, from, to, net,
					entry.producerPort.value(from), entry.consumerPort.value(to));
				placed = true;
			}
			if (topOutputs.contains(net)) {
				addNet(BundleKind::BlockToTopOutput, from, -1, net,
					entry.producerPort.value(from), QString());
				placed = true;
			}
		}
		if (!placed)
			individual.insert(net);
	}

	// 束内被拆出/隐藏后不足 2 根时撤回成细线；直到不再变化。
	bool changed = true;
	while (changed) {
		changed = false;
		for (auto it = bundles.begin(); it != bundles.end();) {
			BundleInfo &bundle = it.value();
			for (int i = bundle.nets.size() - 1; i >= 0; --i) {
				if (individual.contains(bundle.nets.at(i)))
					bundle.nets.removeAt(i);
			}
			if (bundle.nets.size() < minNets) {
				for (const QString &net : bundle.nets)
					individual.insert(net);
				it = bundles.erase(it);
				changed = true;
			} else {
				++it;
			}
		}
	}

	QVector<BundleInfo> result;
	result.reserve(bundles.size());
	for (BundleInfo &bundle : bundles) {
		bundle.nets.sort();
		result.append(bundle);
	}
	if (individualNets)
		*individualNets = individual;
	return result;
}

} // namespace svedit::diagram
