// 应用私有字体：随包 TTF 只注册到本进程，不写入系统或用户字体目录。
#pragma once

#include <QFont>
#include <QString>
#include <QStringList>
#include <QVector>

namespace svedit {

struct BundledFontEntry {
	QString displayName; ///< 设置页显示名，例如“Ubuntu Mono”
	QString family;      ///< 注册后传给 QFont 的家族名
	QString path;
	bool defaultFont = false; ///< 默认识别为随包霞鹜文楷
};

struct BundledFontReport {
	QString path;                 ///< 实际加载的默认字体文件绝对路径
	qint64 fileSizeBytes = 0;
	bool registered = false;      ///< 默认字体 addApplicationFont 是否成功
	int fontId = -1;
	QStringList families;         ///< 默认字体文件提供的家族名
	QString chosenFamily;         ///< 应用默认选用的家族名
	QVector<BundledFontEntry> entries; ///< 所有随包字体（默认字体在前）
	QStringList additionalFailures;    ///< 附加随包字体加载失败原因
	QString failureReason;
};

class BundledFont {
public:
	/** 注册随包字体；重复调用返回同一结果。资源缺失时 registered=false，不抛异常。 */
	static const BundledFontReport &install();

	static bool isAvailable();

	/** 代码区字体：优先随包家族，缺失时回退系统等宽字体并由调用方提示。 */
	static QFont codeFont(qreal pointSize);

	/** 解析后的实际字体信息，用于证明没有回退到系统同名字体。 */
	static QString resolvedFamily(qreal pointSize);

	/** 诊断文本：路径、大小、SHA-256、注册结果、候选家族、解析结果与搜索顺序。 */
	static QString diagnosticsText(qreal pointSize);
};

} // namespace svedit
