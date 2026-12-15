// 文档服务：文件字节与内存文本之间的唯一通道（M1 会在此扩展冲突检测与恢复快照）。
// 仍按 UTF-8 设计、不猜测 GBK 等编码；非法 UTF-8 文件可降级为只读视图，逐段修复后才允许覆盖。
#pragma once

#include "doc/EncodingRepair.h"

#include <QByteArray>
#include <QObject>
#include <QSet>
#include <QString>
#include <QVector>

namespace svedit {

enum class LineEnding {
	Lf,
	CrLf,
	Cr,
};

struct LoadReport {
	bool ok = false;
	QString error;
	qint64 bytes = 0;
	bool decodedAsUtf8 = false;
	/// 文件不是合法 UTF-8，但按 allowLossy 只读打开：文本里的坏字节显示为 U+FFFD。
	/// 这类文档禁止保存，必须先走修复流程。
	bool lossy = false;
	QVector<EncodingIssue> encodingIssues;
	/// 坏字节段数超过报告上限，列表不完整；只能只读查看，禁止逐段修复。
	bool encodingIssuesTruncated = false;
	bool hadBom = false;
	LineEnding lineEnding = LineEnding::Lf;
	bool trailingNewlineMissing = false;
	bool fileEmpty = false;
};

/// 已读盘/解码但尚未落到某个 DocumentService 的加载结果；可在工作线程并行准备。
struct PreparedLoad {
	QString path;
	QByteArray raw;
	QString text;
	LoadReport report;
	qint64 mtimeMs = 0;
	bool undecodable = false; ///< 非法 UTF-8 且不允许降级
};

struct ExternalCheck {
	bool checked = false;   ///< false 表示没有可比对的基准（例如新建文档）
	bool missing = false;   ///< 磁盘上文件已不存在
	bool changed = false;   ///< 内容确实变化（哈希不同）
	bool touchedOnly = false; ///< 仅时间戳/大小变化，内容相同
	QString detail;
	/// 最近一次实际读取到的磁盘内容哈希；界面轮询用它去重（同一内容只提示一次）。
	QByteArray diskHash;
};

class DocumentService : public QObject {
	Q_OBJECT

public:
	explicit DocumentService(QObject *parent = nullptr);

	/**
	 * 读取文件并归一为 LF 内存文本；失败时保留原有状态，不产生半加载内容。
	 * allowLossy=true 时，非法 UTF-8 文件仍以只读文档打开：文本按 U+FFFD 显示，
	 * report.lossy=true 且 encodingIssues 给出每个坏字节段；保存仍被禁止，
	 * 需通过 repairAndSave() 修复后覆盖。
	 */
	LoadReport load(const QString &path, QString *outText, bool allowLossy = false);

	/// 纯函数：读盘 + 解码 + 行尾/坏字节统计，不修改任何成员，可在线程池里并行调用。
	static PreparedLoad prepareLoad(const QString &path, bool allowLossy = false);
	/// 把 prepareLoad() 的结果落到本文档（基准哈希/文件路径/加载报告与脏状态）。
	LoadReport applyLoad(const PreparedLoad &prepared, QString *outText = nullptr);

	/**
	 * 为未经过 load() 的文档（例如崩溃恢复直接填充文本的标签）从磁盘建立
	 * 外部修改比对基准与行尾/BOM 记录；不改变内存文本与脏状态。
	 * 磁盘不可读或读取失败时返回 false，基准保持为空。
	 */
	bool adoptDiskBaseline();

	/**
	 * 原子保存：同目录临时文件 + 重命名替换，保留既有权限；
	 * 失败时不截断原文件，并返回错误说明。
	 * 对于最近一次解码失败的路径一律拒绝覆写（AT-12 未知编码子项）。
	 * force=false 时，若磁盘版本与上次读写的基准不一致则拒绝保存（外部修改保护）。
	 */
	/**
	 * 保存到 path。warning（可选）返回"保存成功但需要用户知道"的信息，
	 * 例如多硬链接被原子替换断开——错误与告警必须分开，别把成功说成失败。
	 */
	bool save(const QString &path, const QString &text, QString *error, bool force = false,
		QString *warning = nullptr);

	/** 使用最近一次加载记录的文件名/EOL 状态保存。 */
	bool saveCurrent(const QString &text, QString *error, bool force = false,
		QString *warning = nullptr);

	/**
	 * 与上次读写基准比对磁盘状态；不修改任何文件。
	 * 未变化时只做 stat，供界面轮询所有打开文档；stat 有差异才读盘算哈希。
	 * 保存流程另有提交前哈希复查，stat 未捕捉到的内容替换也不会被静默覆盖。
	 */
	ExternalCheck checkExternal() const;

	/// 该路径当前是否允许覆写（解码失败过的路径不允许）。
	bool mayOverwrite(const QString &path) const;

	/// 当前文档是否以“非法 UTF-8 只读视图”打开。
	bool isLossy() const { return m_loadReport.ok && m_loadReport.lossy; }

	/// 修复并原子覆盖原文件。edits 必须精确覆盖 scanInvalidUtf8() 报告的各段；
	/// backupPath 非空时先把原始字节写到该路径（已存在则失败），再覆盖原文件。
	/// force=false 时若磁盘内容相对加载基准已变化则拒绝；文件只读时返回含“文件只读”的错误。
	bool repairAndSave(const QVector<EncodingRepairEdit> &edits, const QString &backupPath,
		QString *error, bool force = false, QString *warning = nullptr);

	static bool waveformPath(const QString &path);
	static bool binaryPreviewPath(const QString &path);
	bool binaryPreview() const { return binaryPreviewPath(m_filePath); }
	void setFilePath(const QString &path) { m_filePath = path; }
	QString filePath() const { return m_filePath; }

	bool isDirty() const { return m_dirty; }
	void setDirty(bool dirty);
	void markClean();

	const LoadReport &lastLoad() const { return m_loadReport; }

	static QByteArray encode(const QString &text, LineEnding eol, bool bom, bool trailingNewlineMissing);

signals:
	void dirtyChanged(bool dirty);

private:
	QString m_filePath;
	bool m_dirty = false;
	LoadReport m_loadReport;
	QSet<QString> m_undecodablePaths;
	/// 只读降级打开时保留去掉 BOM 的原始字节，修复必须基于与问题列表同一份内容。
	QByteArray m_lossyBody;

	/// 上次读/写时的磁盘基准，用于外部修改检测。
	/// 时间戳/大小在内容校验一致后会向前对齐（mutable），避免轮询反复读盘。
	mutable qint64 m_baselineMtimeMs = -1;
	mutable qint64 m_baselineSize = -1;
	QByteArray m_baselineHash;
};

} // namespace svedit
