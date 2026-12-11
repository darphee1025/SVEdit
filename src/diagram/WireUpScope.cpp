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
		if (instances.at(i).instanceName == instanceName)
			return i;
	}
	return -1;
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

	for (const hdl::HdlInstance &instance : parent->instances) {
		WireUpInstance item;
		item.instanceName = instance.instanceName;
		item.moduleName = instance.moduleName;
		item.instanceLine = instance.line;

		// 子模块定义文件：写端口表要写进定义处，不是父文件。
		QString fallback;
		for (const project::ProjectIndex::Definition &definition
			: index.definitions(instance.moduleName)) {
			if (definition.file.isEmpty())
				continue;
			if (!currentFile.isEmpty() && samePath(definition.file, currentFile)) {
				item.definitionFile = definition.file;
				break;
			}
			if (fallback.isEmpty())
				fallback = definition.file;
		}
		if (item.definitionFile.isEmpty())
			item.definitionFile = fallback;
		if (item.definitionFile.isEmpty() && !currentFile.isEmpty()
			&& !currentText.isNull()) {
			const hdl::HdlDocument document = hdl::parseHdl(currentText);
			if (findUnit(document, instance.moduleName))
				item.definitionFile = currentFile;
		}

		if (const hdl::HdlUnit *unit = parser.unit(item.definitionFile, instance.moduleName)) {
			for (const hdl::HdlPort &port : unit->ports) {
				WireUpPort out;
				out.name = port.name;
				out.direction = port.direction;
				out.width = port.width;
				item.ports.append(out);
			}
		} else {
			scope.warnings.append(QStringLiteral("实例 %1 的模块 %2 没有找到定义，端口未知")
				.arg(instance.instanceName, instance.moduleName));
		}
		scope.instances.append(item);
	}
	return scope;
}

} // namespace svedit::diagram
