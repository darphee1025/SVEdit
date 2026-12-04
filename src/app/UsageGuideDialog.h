// 使用指南：docs/使用指南/*.md 是唯一内容源，构建时生成单文件离线 HTML；
// 本窗口只读展示并收录 .svedit-project/.f 完整语法，支持窗口内全文查找。
#pragma once

#include <QDialog>

class QLabel;
class QLineEdit;
class QTextBrowser;

namespace svedit {

class UsageGuideDialog : public QDialog {
	Q_OBJECT

public:
	explicit UsageGuideDialog(QWidget *parent = nullptr);

private:
	void findNext();
	void loadGuide();

	QTextBrowser *m_browser = nullptr;
	QLineEdit *m_search = nullptr;
	QLabel *m_hint = nullptr;
};

} // namespace svedit
