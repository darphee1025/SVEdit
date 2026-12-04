// 多行文本输入：与代码区/TextInputEdit 共用同一个内置拼音开关与候选窗。
#pragma once

#include <QPlainTextEdit>

#include "input/TextInputController.h"

namespace svedit {

class CandidatePopup;

class TextInputPlainTextEdit : public QPlainTextEdit, public TextTarget {
	Q_OBJECT

public:
	explicit TextInputPlainTextEdit(QWidget *parent = nullptr);
	~TextInputPlainTextEdit() override;

	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);
	bool builtinInputEnabled() const { return m_builtinInputEnabled; }

	// TextTarget
	bool insertCommittedText(const QString &text) override;
	bool allowsLearning() const override;
	bool hasMultipleCarets() const override { return false; }
	void showNotice(const QString &message) override;

signals:
	void noticeText(const QString &message);

protected:
	void keyPressEvent(QKeyEvent *event) override;
	void focusInEvent(QFocusEvent *event) override;
	void focusOutEvent(QFocusEvent *event) override;
	void inputMethodEvent(QInputMethodEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;

private:
	void syncPopup();
	void cancelPreeditForEdit();
	bool m_insertingCommitted = false;

	TextInputController *m_input = nullptr;
	CandidatePopup *m_popup = nullptr;
	bool m_builtinInputEnabled = false;
};

} // namespace svedit
