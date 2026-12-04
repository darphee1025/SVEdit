// .f 文件列表解析：支持注释、续行、引号路径、嵌套 -f、+incdir+、+define+、-v。
// 相对条目默认相对 baseDir 解析；filelistRelativeToFile=true 时相对当前 .f 目录。
#pragma once

#include "project/ProjectFile.h"

#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::project {

struct FileListOptions {
	bool evaluateConditionals = true;
	QStringList predefined;
};

struct FileListLineState {
	bool directive = false;
	bool active = true;
	bool header = false;
	int foldLevel = 0;
	QString hint;
	QStringList warnings;
};

struct FileListResult {
	QStringList files;       ///< 绝对路径，保留缺失条目
	QStringList includeDirs; ///< 绝对路径
	QStringList defines;
	QStringList warnings;
	QVector<FileListLineState> lines;
	QVector<FileListEntry> entries; ///< 全部条目（文件与嵌套 .f），带父与行号
};

FileListResult parseFileList(const QString &path, const QString &baseDir,
	bool filelistRelativeToFile, EnvExpander &env, const FileListOptions &options = {});
FileListResult analyzeFileList(const QString &text, const QString &path, const QString &baseDir,
	bool filelistRelativeToFile, EnvExpander &env, const FileListOptions &options = {});

} // namespace svedit::project
