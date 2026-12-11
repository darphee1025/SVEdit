#include "diagram/WireUpScope.h"

#include "hdl/HdlStructure.h"

#include <QFile>
#include <QFileInfo>
#include <QHash>

#include <functional>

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

/// 一个文件只解析一次：同一父模块下多个实例常常指向同一个子模块定义。
class FileParser {
public:
	explicit FileParser(const QString &currentFile, const QString &currentText)
		: m_currentFile(currentFile), m_currentText(currentText) {}

	/// 文件原文；当前文件优先用编辑器内容（未保存的改动也算数）。
	QString text(const QString &path) {
		if (!path.isEmpty() && samePath(path, m_currentFile) && !m_currentText.isNull())
			return m_currentText;
		if (m_texts.contains(path))
			return m_texts.value(path);
		const QString loaded = readText(path);
		m_texts.insert(path, loaded);
		return loaded;
	}

	const hdl::HdlUnit *unit(const QString &path, const QString &moduleName) {
		if (path.isEmpty() || moduleName.isEmpty())
			return nullptr;
		if (!m_documents.contains(path)) {
			const QString source = text(path);
			if (source.isNull())
				return nullptr;
			m_documents.insert(path, hdl::parseHdl(source));
		}
		return findUnit(m_documents.value(path), moduleName);
	}

private:
	QString m_currentFile;
	QString m_currentText;
	QHash<QString, QString> m_texts;
	QHash<QString, hdl::HdlDocument> m_documents;
};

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

WireUpScope buildWireUpScope(const QString &parentModule,
	const project::ProjectIndex &index, const QString &currentFile, const QString &currentText) {
	WireUpScope scope;
	scope.parentModule = parentModule;
	if (parentModule.isEmpty())
		return scope;

	FileParser parser(currentFile, currentText);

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
	if (scope.parentFile.isEmpty() && !currentFile.isEmpty()
		&& !currentText.isEmpty()) {
		const hdl::HdlDocument document = hdl::parseHdl(currentText);
		if (findUnit(document, parentModule))
			scope.parentFile = currentFile;
	}
	if (scope.parentFile.isEmpty()) {
		scope.warnings.append(QStringLiteral("找不到模块 %1 的定义文件").arg(parentModule));
		return scope;
	}

	const hdl::HdlUnit *parent = parser.unit(scope.parentFile, parentModule);
	if (!parent) {
		scope.warnings.append(QStringLiteral("%1 里解析不到模块 %2")
			.arg(QFileInfo(scope.parentFile).fileName(), parentModule));
		return scope;
	}

	// 子模块定义文件：写端口表要写进定义处，不是父文件。索引优先，当前文件兜底。
	const auto definitionFileOf = [&](const QString &moduleName) {
		QString selected;
		QString fallback;
		for (const project::ProjectIndex::Definition &definition
			: index.definitions(moduleName)) {
			if (definition.file.isEmpty())
				continue;
			if (!currentFile.isEmpty() && samePath(definition.file, currentFile)) {
				selected = definition.file;
				break;
			}
			if (fallback.isEmpty())
				fallback = definition.file;
		}
		if (selected.isEmpty())
			selected = fallback;
		if (selected.isEmpty() && !currentFile.isEmpty() && !currentText.isNull()) {
			const hdl::HdlDocument document = hdl::parseHdl(currentText);
			if (findUnit(document, moduleName))
				selected = currentFile;
		}
		return selected;
	};

	// 沿层次往下展开：目标可以挑任意层级，所以**不按深度或数量剪枝**——
	// 只靠「同一模块名已在当前链路里」这一条止损：递归例化（模块里例化自己）否则会无限嵌套。
	// 排序保持深度优先，界面上按层缩进即可直接读。
	std::function<void(const hdl::HdlUnit &, const QStringList &, const QStringList &)> expand =
		[&](const hdl::HdlUnit &unit, const QStringList &prefix, const QStringList &chain) {
			for (const hdl::HdlInstance &instance : unit.instances) {
				WireUpInstance item;
				item.path = prefix;
				item.path.append(instance.instanceName);
				item.instanceName = instance.instanceName;
				item.moduleName = instance.moduleName;
				item.instanceLine = instance.line;
				item.definitionFile = definitionFileOf(instance.moduleName);

				const hdl::HdlUnit *child = parser.unit(item.definitionFile, item.moduleName);
				if (child) {
					for (const hdl::HdlPort &port : child->ports) {
						WireUpPort out;
						out.name = port.name;
						out.direction = port.direction;
						out.width = port.width;
						item.ports.append(out);
					}
				} else {
					scope.warnings.append(QStringLiteral("实例 %1 的模块 %2 没有找到定义，端口未知")
						.arg(item.pathText(), instance.moduleName));
				}
				scope.instances.append(item);
				if (!child)
					continue;
				if (chain.contains(instance.moduleName)) {
					// 递归例化：再往下展开就是同一段结构重复，到此为止（保留这个实例本身）。
					scope.recursionStops.append(item.pathText());
					continue;
				}
				QStringList nextChain = chain;
				nextChain.append(instance.moduleName);
				expand(*child, item.path, nextChain);
			}
		};
	expand(*parent, QStringList(), QStringList{parentModule});
	return scope;
}

} // namespace svedit::diagram
