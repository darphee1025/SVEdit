// 私有结构体转储（首行 `// Struct : <名字>`）的解析与释义。
// 头部注释即字段树：`Field N : 名字 : HHH (N-bits)`，缩进表达嵌套；PACK 类还有
// `Union field N : 分支 (struct …)` 多布局。数据行 = `@` 之前按叶子字段顺序排列的
// 定宽 token，`@地址` 之后是每行的注解。纯文本分析，不依赖编辑器，便于单测。
#pragma once

#include <QMap>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit::dump {

/// 分段样式。颜色映射在 EditorView::applyTheme 里按主题取现有语法色，
/// 数据行 token 的两档底色为蓝紫双色（见 EditorView 的 dumpPalette）。
enum Style {
	StyleComment = 0,   ///< 普通注释与头部标点
	StyleStructName,    ///< // Struct : 后面的结构体名
	StyleFieldKeyword,  ///< Field / Union field 关键字
	StyleFieldIndex,    ///< Field 序号
	StyleFieldName,     ///< 字段名
	StyleTypeHint,      ///< (unsigned short int) / (struct …) / (union)
	StyleBitToken,      ///< HHHHHHHH 占位串
	StyleBitWidth,      ///< (32-bits)
	StyleTokenEven,     ///< 数据行偶数列 token
	StyleTokenOdd,      ///< 数据行奇数列 token
	StyleUnknownEven,   ///< 偶数列的 X 占位
	StyleUnknownOdd,    ///< 奇数列的 X 占位
	StyleAddr,          ///< @00000000
	StyleAnnoKey,       ///< Codec:
	StyleAnnoValue,     ///< AV1Dec
};

struct Span {
	int start = 0; ///< UTF-16 字符下标
	int length = 0;
	int style = StyleComment;
};

struct Leaf {
	QString name;      ///< Wxdata[3]
	QString path;      ///< 父容器链 + 名字，如 "Wxdata › Wxdata[3]"
	int bits = 0;
	int hexDigits = 0; ///< 头部登记位宽串的 H 个数（数据 token 的期望宽度）
	int bitStart = 0;  ///< 该布局内累计位偏移
	int headerLine = -1;
};

struct Layout {
	QString branch;     ///< union 分支名；无 union 时为空
	QString branchType; ///< 分支的结构体提示（可空）
	QVector<Leaf> leaves;
	int cmdLeaf = -1;   ///< Cmdtype / Cmd_Type 叶子下标，-1 = 无
};

struct HeaderEntry {
	int line = -1;
	bool container = false;
	QString name;
	QString typeHint;
	QString path; ///< 容器链（含自身）
	int bits = 0;
	QString text; ///< 去掉 "// " 前缀的原文
};

struct Structure {
	QString name;
	int headerEndLine = 0; ///< 头部注释最后一行（0 基，含）
	bool hasUnion = false;
	QString unionField;
	QVector<Layout> layouts; ///< 无 union 时恰好一个，branch 为空
	QVector<HeaderEntry> headerEntries;

	bool valid() const { return !name.isEmpty() && !layouts.isEmpty(); }
};

/// 首行是否命中 `// Struct : …`（允许前导空白）。
bool looksLikeDump(const QString &text);
Structure parseStructure(const QString &text);

struct RowToken {
	QString text;
	int start = 0; ///< 行内 UTF-16 偏移
	int length = 0;
};

struct Row {
	bool valid = false;
	int line = -1;
	QVector<RowToken> values; ///< @ 之前的 token
	RowToken addr;            ///< 以 @ 开头的 token
	bool hasAddr = false;
	QString annotation;       ///< @地址 之后去掉首尾空白的原文
	int annotationStart = -1; ///< 注解在行内的起点；无注解 = -1
};

Row parseRow(const QString &line);
Row parseRowAt(const QString &text, int line);

struct Resolution {
	int layoutIndex = -1;
	bool matched = false;   ///< 已唯一确定布局
	bool ambiguous = false; ///< 宽度多分支命中且无法判定
	QStringList candidates;
	QString cmdName;
	QString cmdValue;
};

/// 叶子数唯一命中 → 直接采用；多命中 → 先按 token 宽度（H 个数）过滤，
/// 唯一命中即采用；仍多命中 → 按 cmdToBranch（Cmd 值 → 分支名）判定；
/// 最后仍无法判定时返回候选与 Cmd 值，供界面提示用户指定映射。
Resolution resolveLayout(const Structure &structure, const Row &row,
	const QMap<QString, QString> &cmdToBranch);

/// 从"叶子数唯一命中"的行学习 Cmd 值 → 分支名（只为消除撞数歧义，不覆盖用户映射）。
QMap<QString, QString> learnCmdBranches(const Structure &structure, const QString &text);

struct Description {
	enum Kind { None, HeaderField, DataValue, DataAddr, DataAnnotation };
	bool valid = false;
	Kind kind = None;
	int line = 0;
	QString structName;
	// 头部声明
	QString declText;
	bool container = false;
	// 数据行
	bool ambiguous = false;
	int column = -1; ///< 数据 token 的 1 基列号（与顶部列号标尺一致）
	QStringList candidateBranches;
	QString cmdName;
	QString cmdValue;
	QString branch;
	QString path;
	int bits = 0;
	int bitStart = 0;
	int bitEnd = -1; ///< 含端点；bits=0 时为 -1
	QString rawValue;
	QString addr;
	QString annotation;
};

/// charPosition 为 UTF-16 下标；落在头部声明行或数据 token/地址/注解上时返回可用信息。
Description describe(const QString &text, const Structure &structure, int charPosition,
	const QMap<QString, QString> &cmdToBranch);

QVector<Span> highlight(const QString &text, const Structure &structure);

} // namespace svedit::dump
