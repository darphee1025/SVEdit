// 搜索与替换核心逻辑（无 GUI，便于单测）。
//
// 位置约定：与 Scintilla 一致，行内偏移按 UTF-8 字节计数；行号从 0 开始。
// 作用域约定：工作目录搜索以“已打开文档的内存内容”为准，磁盘内容只用于未打开的文件；
// 指向工作目录之外的符号链接与循环链接不参与遍历（目标计划 5.1 的边界）。
#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>

namespace svedit {

struct SearchOptions {
	QString pattern;
	bool useRegex = false;
	/// 扩展模式：展开查找内容和替换内容中的 \n、\r、\t、\0、\xNN。
	bool useEscapes = false;
	bool caseSensitive = false;
	bool wholeWord = false;
	/// 查找下一个到达末尾/开头时是否回卷。
	bool wrapAround = true;
	/// 工作目录搜索是否进入子目录、是否包含隐藏目录。
	bool recursive = true;
	bool includeHidden = false;
	/// 工作目录/项目搜索是否按 includeGlobs 过滤；文件类型输入为空时保持全部。
	bool restrictToGlobs = false;
	QStringList includeGlobs { QStringLiteral("*.v"), QStringLiteral("*.vh"),
		QStringLiteral("*.sv"), QStringLiteral("*.svh") };
	QStringList excludeDirs { QStringLiteral(".git"), QStringLiteral("build"),
		QStringLiteral("dist"), QStringLiteral("bench"), QStringLiteral("sim") };
	// 验收夹具预期 10,000 命中；上限用于防止超大工程把内存吃满，超出会标记 truncated
	int maxMatches = 20000;
};

struct SearchMatch {
	QString filePath;
	int line = 0;        ///< 0 基行号
	int column = 0;      ///< UTF-8 字节列（0 基）
	int length = 0;      ///< 命中字节长度
	QString lineText;    ///< 所在行内容（用于结果展示）
	bool fromMemory = false; ///< 来自已打开文档的未保存内容
};

struct SearchEdit {
	int line = 0;     ///< 0 基行号
	int column = 0;   ///< UTF-8 字节列
	int length = 0;   ///< 被替换内容的字节长度
	QString text;     ///< 替换后的文本（已完成捕获组展开）
};

struct ReplaceOutcome {
	int replaced = 0;
	QString newText;
	QVector<SearchEdit> edits; ///< 供编辑器按“从后往前”方式应用，保留撤销历史
	QString error;
};

struct ScanReport {
	bool cancelled = false;
	bool truncated = false;
	qint64 filesScanned = 0;
	qint64 bytesScanned = 0;
	QStringList skipped;      ///< 跳过原因（不可解码、二进制、越界、无法读取）
	QString error;
	QVector<SearchMatch> matches;
};

class SearchModel {
public:
	/// 在单行文本中查找全部命中；pattern 为空时返回空。
	static QVector<SearchMatch> findInLine(const QString &filePath, int lineIndex,
		const QString &lineText, const SearchOptions &options);

	/// 在整篇文本中查找，最多返回 options.maxMatches 条。
	/// rangeStart/rangeEnd 为 UTF-8 字节区间（闭开区间），-1 表示不限。用于“选区内查找”。
	/// cancelRequested 非空时逐行检查；取消时立即返回已找到的命中。
	static QVector<SearchMatch> findInText(const QString &filePath, const QString &text,
		const SearchOptions &options, int rangeStartByte = -1, int rangeEndByte = -1,
		const std::atomic_bool *cancelRequested = nullptr);

	/// 替换整篇文本中的命中；捕获组替换沿用正则表达式语法。
	static ReplaceOutcome replaceInText(const QString &text, const SearchOptions &options,
		const QString &replacement);

	/// 只保留与扫描结果对应的编辑：行号、UTF-8 列与长度都在扫描命中里，
	/// 且该行当前文本与扫描时一致（忽略 CRLF/CR-only 的尾部换行与 BOM）。
	/// scannedMatches 必须与 currentText 属于同一文件。
	/// 用于后台扫描完成后、用户确认前文本可能已变化的跨文件替换。
	static QVector<SearchEdit> filterEditsToScan(const QVector<SearchEdit> &edits,
		const QString &currentText, const QVector<SearchMatch> &scannedMatches);

	/// 遍历工作目录。openDocuments 用规范路径映射内存内容，优先于磁盘内容。
	static ScanReport scanDirectory(const QString &root, const SearchOptions &options,
		const QHash<QString, QString> &openDocuments, const std::atomic_bool &cancelRequested);

	/// 只扫描显式给出的文件列表（“整个项目”范围）：不做 glob/目录遍历，
	/// 缺失文件计入 skipped；已打开文档同样以内存储内容优先。
	static ScanReport scanFiles(const QStringList &files, const SearchOptions &options,
		const QHash<QString, QString> &openDocuments, const std::atomic_bool &cancelRequested);

	static bool matchesGlob(const QString &fileName, const QStringList &globs);

	/// 路径是否位于 root 之内（解析 .. 与符号链接目标后判断）。
	static bool isInsideRoot(const QString &root, const QString &candidate);
};

} // namespace svedit
