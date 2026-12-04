// 更新日志对话框：数据来自随包文本资源 resources/changelog.txt（包内
// share/svedit/changelog.txt），每行一条“版本 摘要”，最新在最前；
// 每次发版时直接编辑该文本文件，无需重新编译。文件缺失或内容不可解析时
// 弹窗给出数据缺失提示，不显示伪造内容。
#pragma once

#include <QDialog>
#include <QVector>

namespace svedit {

struct ChangelogEntry {
	QString version;  ///< tag 名，如 v261026.4
	QString summary;  ///< 一句话更新内容
};

/// 解析更新日志文本：跳过空行与 # 注释行；行首 token 须以 v 开头，其余为摘要；
/// 缺摘要或版本不合法的行跳过。返回值保持文件中的顺序（最新在最前由文件约定）。
QVector<ChangelogEntry> parseChangelogText(const QString &text);

/// 读取随包 changelog.txt 并解析；文件缺失或无可解析条目时返回空表。
QVector<ChangelogEntry> changelogEntries();

class ChangelogDialog : public QDialog {
	Q_OBJECT

public:
	explicit ChangelogDialog(QWidget *parent = nullptr);

private:
	void appendChangelogText();
};

} // namespace svedit
