// 非 UTF-8 坏字节的定位与修复（不猜测 GBK 等整文件编码）。
// 只处理“主体是 UTF-8、少量字节非法”的文件；整文件其他编码留给后续编码重开。
#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace svedit {

/// 一段连续非法 UTF-8 字节。连续性按 Unicode 最大子部分划分：
/// 一个非法起始字节连同其后合法的续字节算一段；后面的合法 ASCII 不属于它。
struct EncodingIssue {
	int byteOffset = 0;      ///< 相对文件正文（去掉 UTF-8 BOM 后）的 0 基偏移
	int byteLength = 0;
	int line = 1;            ///< 1 基
	int column = 1;          ///< 1 基字节列（不是显示列）
	QByteArray bytes;        ///< 原始字节
	QString context;         ///< 所在行片段，坏字节用 [0x81] 标出
};

/// 单次最多报告的坏字节段数。二进制文件可能有几十万段，逐段建上下文会拖垮界面；
/// 超过上限时扫描提前结束，truncated=true，调用方必须按“大量坏字节”处理（禁止逐段修复）。
constexpr int kMaxReportedEncodingIssues = 2000;

/// 扫描非法 UTF-8。合法文件返回空列表。空字节（NUL）按合法 ASCII 处理，不在此报告。
QVector<EncodingIssue> scanInvalidUtf8(const QByteArray &data,
	bool *truncated = nullptr, int maxIssues = kMaxReportedEncodingIssues);

/// 一处修复：把 [byteOffset, byteOffset+byteLength) 换成 replacement 的 UTF-8 字节。
/// replacement 为空表示删除这段字节。
struct EncodingRepairEdit {
	int byteOffset = 0;
	int byteLength = 0;
	QString replacement;
};

struct EncodingRepairResult {
	bool ok = false;
	QString error;
	QByteArray bytes;
};

/// 校验每处编辑都精确落在 scanInvalidUtf8() 报告的一段上，再替换并重新校验 UTF-8。
/// 不允许零长度插入、重叠或越界；不修改输入。
EncodingRepairResult repairInvalidUtf8(const QByteArray &data,
	const QVector<EncodingRepairEdit> &edits);

} // namespace svedit
