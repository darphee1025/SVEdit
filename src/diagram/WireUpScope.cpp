#include "diagram/WireUpScope.h"

#include "hdl/HdlStructure.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>

namespace svedit::diagram {
namespace {

QString canonicalOrAbsolute(const QString &path) {
	if (path.isEmpty())
		return QString();
	const QFileInfo info(path);
	const QString canonical = info.canonicalFilePath();
	return canonical.isEmpty() ? info.absoluteFilePath() : canonical;
}

bool samePath(const QString &a, const QString &b) {
	if (a.isEmpty() || b.isEmpty())
		return false;
	return canonicalOrAbsolute(a) == canonicalOrAbsolute(b);
}

QString readText(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return QString();
	return QString::fromUtf8(file.readAll());
}

const hdl::HdlUnit *findUnit(const hdl::HdlDocument &document, const QString &moduleName) {
	for (const hdl::HdlUnit &unit : document.units) {
		if (unit.name == moduleName)
			return &unit;
	}
	return nullptr;
}

QVector<WireUpPort> portsOf(const hdl::HdlUnit &unit) {
	QVector<WireUpPort> ports;
	for (const hdl::HdlPort &port : unit.ports) {
		WireUpPort out;
		out.name = port.name;
		out.direction = port.direction;
		out.width = port.width;
		ports.append(out);
	}
	return ports;
}

} // namespace

/// 解析上下文：索引、当前编辑器原文与按文件的解析缓存（懒加载也复用这一份）。
struct WireUpScopeContext {
	const project::ProjectIndex *index = nullptr;
	QString currentFile;
	QString currentText;
	mutable QHash<QString, QString> texts;
	mutable QHash<QString, hdl::HdlDocument> documents;

	/// 文件原文；当前文件优先用编辑器内容（未保存的改动也算数）。
	QString text(const QString &path) const {
		if (!path.isEmpty() && samePath(path, currentFile) && !currentText.isNull())
			return currentText;
		if (texts.contains(path))
			return texts.value(path);
		const QString loaded = readText(path);
		texts.insert(path, loaded);
		return loaded;
	}

	const hdl::HdlUnit *unit(const QString &path, const QString &moduleName) const {
		if (path.isEmpty() || moduleName.isEmpty())
			return nullptr;
		if (!documents.contains(path)) {
			const QString source = text(path);
			if (source.isNull())
				return nullptr;
			documents.insert(path, hdl::parseHdl(source));
		}
		return findUnit(documents.value(path), moduleName);
	}

	/// 模块定义文件：索引优先，当前文件兜底。
	QString definitionFileOf(const QString &moduleName) const {
		QString selected;
		QString fallback;
		if (index) {
			for (const project::ProjectIndex::Definition &definition
				: index->definitions(moduleName)) {
				if (definition.file.isEmpty())
					continue;
				if (!currentFile.isEmpty() && samePath(definition.file, currentFile)) {
					selected = definition.file;
					break;
				}
				if (fallback.isEmpty())
					fallback = definition.file;
			}
		}
		if (selected.isEmpty())
			selected = fallback;
		if (selected.isEmpty() && !currentFile.isEmpty() && !currentText.isNull()) {
			const hdl::HdlDocument document = hdl::parseHdl(currentText);
			if (findUnit(document, moduleName))
				selected = currentFile;
		}
		return selected;
	}
};

namespace {

/// 把 hdl 实例转成我们的结构（不含子实例）。
WireUpInstance makeInstance(const WireUpScopeContext &context, const hdl::HdlInstance &instance,
	const QStringList &path, const QStringList &parentChain) {
	WireUpInstance item;
	item.path = path;
	item.moduleChain = parentChain;
	item.moduleChain.append(instance.moduleName);
	item.instanceName = instance.instanceName;
	item.moduleName = instance.moduleName;
	item.instanceLine = instance.line;
	item.definitionFile = context.definitionFileOf(instance.moduleName);
	if (const hdl::HdlUnit *unit = context.unit(item.definitionFile, instance.moduleName))
		item.ports = portsOf(*unit);
	return item;
}

} // namespace

int WireUpScope::instanceIndex(const QString &instanceName) const {
	for (int i = 0; i < instances.size(); ++i) {
		if (instances.at(i).direct() && instances.at(i).instanceName == instanceName)
			return i;
	}
	return -1;
}

int WireUpScope::indexForPath(const QStringList &path) const {
	if (path.isEmpty())
		return -1;
	for (int i = 0; i < instances.size(); ++i) {
		if (instances.at(i).path == path)
			return i;
	}
	return -1;
}

int WireUpScope::indexForParentOf(const WireUpInstance &instance) const {
	return indexForPath(instance.parentPath());
}

QVector<WireUpInstance> WireUpScope::childrenOf(const WireUpInstance &instance) const {
	QVector<WireUpInstance> result;
	if (!context)
		return result;
	const hdl::HdlUnit *unit = context->unit(instance.definitionFile, instance.moduleName);
	if (!unit)
		return result;
	for (const hdl::HdlInstance &child : unit->instances) {
		WireUpInstance item = makeInstance(*context, child, instance.path
			+ QStringList{child.instanceName}, instance.moduleChain);
		if (instance.moduleChain.contains(child.moduleName)) {
			// 递归例化：这个实例本身可以选作目标，但再往下展开就是重复同一段结构。
			item.recursionStop = true;
			recursionStops.append(item.pathText());
		}
		result.append(item);
	}
	return result;
}

bool WireUpScope::resolvePath(const QStringList &path, WireUpInstance *out) const {
	if (path.isEmpty())
		return false;
	const int loaded = indexForPath(path);
	if (loaded >= 0) {
		if (out)
			*out = instances.at(loaded);
		return true;
	}
	if (!context || !isValid())
		return false;
	const hdl::HdlUnit *unit = context->unit(parentFile, parentModule);
	if (!unit)
		return false;
	QStringList prefix;
	QStringList currentChain{parentModule};
	for (int level = 0; level < path.size(); ++level) {
		const hdl::HdlInstance *found = nullptr;
		for (const hdl::HdlInstance &candidate : unit->instances) {
			if (candidate.instanceName == path.at(level)) {
				found = &candidate;
				break;
			}
		}
		if (!found)
			return false;
		prefix.append(path.at(level));
		const QStringList parentChain = (level == 0)
			? QStringList{parentModule} : QStringList();
		WireUpInstance item = makeInstance(*context, *found, prefix,
			level == 0 ? parentChain : currentChain);
		currentChain = item.moduleChain;
		if (level + 1 == path.size()) {
			if (out)
				*out = item;
			return true;
		}
		unit = context->unit(item.definitionFile, item.moduleName);
		if (!unit)
			return false;
	}
	return false;
}

WireUpScope buildWireUpScope(const QString &parentModule,
	const project::ProjectIndex &index, const QString &currentFile, const QString &currentText,
	int eagerBudget) {
	WireUpScope scope;
	scope.parentModule = parentModule;
	if (parentModule.isEmpty())
		return scope;

	auto context = std::make_shared<WireUpScopeContext>();
	context->index = &index;
	context->currentFile = currentFile;
	context->currentText = currentText;
	scope.context = context;

	// ---- 父模块定义文件：索引优先，当前文件里同名模块兜底 ----
	QString fallbackFile;
	for (const project::ProjectIndex::Definition &definition : index.definitions(parentModule)) {
		if (definition.file.isEmpty())
			continue;
		if (!currentFile.isEmpty() && samePath(definition.file, currentFile)) {
			scope.parentFile = definition.file;
			break;
		}
		if (fallbackFile.isEmpty())
			fallbackFile = definition.file;
	}
	if (scope.parentFile.isEmpty())
		scope.parentFile = fallbackFile;
	if (scope.parentFile.isEmpty() && !currentFile.isEmpty() && !currentText.isEmpty()) {
		const hdl::HdlDocument document = hdl::parseHdl(currentText);
		if (findUnit(document, parentModule))
			scope.parentFile = currentFile;
	}
	if (scope.parentFile.isEmpty()) {
		scope.warnings.append(QStringLiteral("找不到模块 %1 的定义文件").arg(parentModule));
		return scope;
	}

	const hdl::HdlUnit *parent = context->unit(scope.parentFile, parentModule);
	if (!parent) {
		scope.warnings.append(QStringLiteral("%1 里解析不到模块 %2")
			.arg(QFileInfo(scope.parentFile).fileName(), parentModule));
		return scope;
	}

	// ---- 第 1 层：直接子实例，总是全部展开 ----
	for (const hdl::HdlInstance &instance : parent->instances) {
		WireUpInstance item = makeInstance(*context, instance,
			QStringList{instance.instanceName}, QStringList{parentModule});
		if (item.ports.isEmpty() && !item.definitionFile.isEmpty()) {
			scope.warnings.append(QStringLiteral("实例 %1 的模块 %2 没有解析到端口")
				.arg(item.pathText(), instance.moduleName));
		} else if (item.definitionFile.isEmpty()) {
			scope.warnings.append(QStringLiteral("实例 %1 的模块 %2 没有找到定义，端口未知")
				.arg(item.pathText(), instance.moduleName));
		}
		scope.instances.append(item);
	}
	scope.loadedDepth = scope.instances.isEmpty() ? 0 : 1;

	// ---- 更深层：按层展开，整层放得下才放（超预算就交给懒加载） ----
	if (eagerBudget > scope.instances.size()) {
		int depth = 1;
		while (depth < 32) {
			QVector<WireUpInstance> next;
			bool anyChild = false;
			const int count = scope.instances.size();
			for (int i = 0; i < count; ++i) {
				const WireUpInstance node = scope.instances.at(i);
				if (node.depth() != depth || node.recursionStop)
					continue;
				const QVector<WireUpInstance> children = scope.childrenOf(node);
				if (children.isEmpty())
					continue;
				anyChild = true;
				next.append(children);
			}
			if (!anyChild)
				break;
			if (scope.instances.size() + next.size() > eagerBudget) {
				scope.hasLazyChildren = true;
				break;
			}
			scope.instances.append(next);
			++depth;
			scope.loadedDepth = depth;
		}
		if (!scope.hasLazyChildren) {
			// 预算够、但还可能有子实例没展开（例如预算刚好放得下最后一层）
			for (const WireUpInstance &node : scope.instances) {
				if (node.depth() != scope.loadedDepth || node.recursionStop)
					continue;
				if (!scope.childrenOf(node).isEmpty()) {
					scope.hasLazyChildren = true;
					break;
				}
			}
		}
	} else {
		// 第 1 层就超预算：更深的一律懒加载
		for (const WireUpInstance &node : scope.instances) {
			if (node.recursionStop)
				continue;
			if (!scope.childrenOf(node).isEmpty()) {
				scope.hasLazyChildren = true;
				break;
			}
		}
	}
	return scope;
}

} // namespace svedit::diagram