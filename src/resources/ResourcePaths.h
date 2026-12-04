// 随包资源定位：优先环境变量，其次可执行文件相对路径，最后回退源码树（开发构建）。
#pragma once

#include <QString>
#include <QStringList>

namespace svedit {

class ResourcePaths {
public:
	/** 资源根目录（包含 fonts/、data/、images/、licenses/）。找不到时返回空字符串。 */
	static QString root();

	static QString fontDirectory();
	static QString dataDirectory();
	/** 关于与赞助页使用的图片（xhs.png / wxzsm.png）所在目录。 */
	static QString imageDirectory();

	/** 随包等宽字体文件路径；不存在时返回空字符串。 */
	static QString bundledMonoFontFile();

	/** 全部随包字体文件（默认霞鹜文楷在前，Ubuntu Mono 四个字重在后）；只返回存在的文件。 */
	static QStringList bundledFontFiles();

	/** 基础拼音词库文件路径；不存在时返回空字符串。 */
	static QString pinyinDictionaryFile();

	/** 与基础词库相邻的二进制索引路径；即使索引尚未生成也返回目标路径。 */
	static QString pinyinIndexFile();

	/** 与主程序同目录的离线索引生成器；不存在时返回空字符串。 */
	static QString pinyinIndexGeneratorFile();

	/** 模块图 ELK 布局引擎脚本（elk/elk.bundled.js）；不存在时返回空字符串。 */
	static QString elkBundleFile();

	/** F1 使用指南 HTML；开发构建优先读取构建产物，发布包读取 share/svedit/。 */
	static QString usageGuideFile();

	/** 诊断文本，用于证明实际加载的是随包资源。 */
	static QString describeSearchOrder();
};

} // namespace svedit
