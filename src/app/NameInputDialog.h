// 名称输入对话框：模板名、实例名、文件名等统一走应用自有输入策略（R15）。
#pragma once

#include <QString>

class QWidget;

namespace svedit {

class TextInputController;

class NameInputDialog {
public:
	/// 返回去空白后的文本；accepted 为 false 表示用户取消。
	static QString getText(QWidget *parent, TextInputController *controller, bool builtinInput,
		const QString &title, const QString &label, const QString &initial, bool *accepted);
};

} // namespace svedit
