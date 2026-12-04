// 项目配置/.f 行中的路径引用：定位鼠标下/行内第一个可打开的文件、目录、列表或项目。
#pragma once

#include <QString>
#include <QStringList>

namespace svedit::project {

struct ProjectConfig;

struct LineReference {
	QString path;      ///< 展开后的绝对路径；空表示没有可识别引用
	bool exists = false;
	bool isDirectory = false;
	bool isFileList = false;
	bool isProject = false;
	QStringList unresolvedVariables; ///< 项目/进程环境展开后仍未解决的变量名
};

/// cursorColumn 是行内 QChar 下标（不是字节列）。baseDir 为空时相对文档目录解析。
/// project 提供活动项目的 -env 和 PROJECT_DIR，不改变相对路径的解析基准。
LineReference referenceAtLine(const QString &documentPath, const QString &lineText,
	int cursorColumn, const QString &baseDir = QString(), const ProjectConfig *project = nullptr);

} // namespace svedit::project
