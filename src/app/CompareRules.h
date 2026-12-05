// 文件对比与文件夹对比共用的比较规则：忽略空白、注释处理方式，以及按文件语言识别注释写法。
#pragma once

#include "analysis/LineDiff.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace svedit {

/// 对比窗口的比较规则。每个窗口各自持有、不写入设置（与「同步滚动」同类）；
/// 文件夹对比打开文件对比时把自己的规则带过去。
struct CompareRules {
	bool ignoreWhitespace = true;
	analysis::CommentMode commentMode = analysis::CommentMode::Keep;

	bool operator==(const CompareRules &other) const {
		return ignoreWhitespace == other.ignoreWhitespace && commentMode == other.commentMode;
	}
	bool operator!=(const CompareRules &other) const { return !(*this == other); }
};

/// 注释三态的显示文字，下标即 analysis::CommentMode。
QStringList commentModeLabels();

/// 「注释」选项的说明（菜单悬停提示），两个对比窗口共用。
QString commentModeToolTip();

analysis::CommentStyle commentStyleForLanguage(const QString &languageKey);

/// 按文件路径判断注释写法：后缀优先，无后缀约定时用首行识别（与主编辑器同一判定）。
analysis::CommentStyle commentStyleForFile(const QString &path, const QString &firstLine,
	const QMap<QString, QString> &suffixes);

} // namespace svedit
