// 应用自有输入框：与代码区共用同一个内置拼音开关（目标计划 R15）。
#pragma once

#include <QLineEdit>

#include "input/TextInputController.h"

namespace svedit {

class CandidatePopup;

class TextInputEdit : public QLineEdit, public TextTarget {
	Q_OBJECT

public:
	explicit TextInputEdit(QWidget *parent = nullptr);
	~TextInputEdit() override;

	void setInputController(TextInputController *controller);
	/// 内置拼音开/关；关闭时键盘完全交回系统输入法（默认）。
	void setBuiltinInputEnabled(bool enabled);
	bool builtinInputEnabled() const { return m_builtinInputEnabled; }
	/// 打开后滚轮不再穿透到外层滚动区，而是发 wheelStepped（查找框用它弹历史列表）。
	void setWatchesWheel(bool watches);
	bool watchesWheel() const { return m_watchesWheel; }

	// TextTarget
	bool insertCommittedText(const QString &text) override;
	bool allowsLearning() const override;
	bool hasMultipleCarets() const override { return false; }
	void showNotice(const QString &message) override;

signals:
	void noticeText(const QString &message);
	/// 正负号表示滚动方向；仅在 setWatchesWheel(true) 时发出。
	void wheelStepped(int delta);

protected:
	void keyPressEvent(QKeyEvent *event) override;
	void focusInEvent(QFocusEvent *event) override;
	void focusOutEvent(QFocusEvent *event) override;
	void inputMethodEvent(QInputMethodEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;

private:
	void syncPopup();
	void cancelPreeditForEdit();
	bool m_insertingCommitted = false;

	TextInputController *m_input = nullptr;
	CandidatePopup *m_popup = nullptr;
	bool m_builtinInputEnabled = false;
	bool m_watchesWheel = false;
};

} // namespace svedit
