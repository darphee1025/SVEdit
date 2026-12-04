#include "input/TextInputPlainTextEdit.h"

#include "compat/QtCompat.h"
#include "input/CandidatePopup.h"
#include "input/ImeRouting.h"

#include <QFocusEvent>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QScreen>
#include <QScrollBar>
#include <QTextCursor>

#include <algorithm>

namespace svedit {

TextInputPlainTextEdit::TextInputPlainTextEdit(QWidget *parent)
	: QPlainTextEdit(parent) {
	m_popup = new CandidatePopup(this);
	connect(m_popup, &CandidatePopup::candidateActivated, this, [this](int index) {
		if (hasFocus() && m_input && m_input->isTarget(this))
			m_input->selectCandidate(index, this);
	});
	connect(m_popup, &CandidatePopup::previousSegmentRequested, this, [this] {
		if (hasFocus() && m_input && m_input->isTarget(this))
			m_input->reselectPreviousSegment();
	});
	connect(this, &QPlainTextEdit::cursorPositionChanged, this,
		&TextInputPlainTextEdit::cancelPreeditForEdit);
	connect(this, &QPlainTextEdit::selectionChanged, this,
		&TextInputPlainTextEdit::cancelPreeditForEdit);
	connect(this, &QPlainTextEdit::textChanged, this, &TextInputPlainTextEdit::cancelPreeditForEdit);
	connect(verticalScrollBar(), &QScrollBar::valueChanged, this, &TextInputPlainTextEdit::syncPopup);
	connect(horizontalScrollBar(), &QScrollBar::valueChanged, this, &TextInputPlainTextEdit::syncPopup);
	setBuiltinInputEnabled(false);
}

TextInputPlainTextEdit::~TextInputPlainTextEdit() {
	cancelPreeditForEdit();
}

void TextInputPlainTextEdit::setInputController(TextInputController *controller) {
	if (m_input == controller)
		return;
	cancelPreeditForEdit();
	if (m_input)
		disconnect(m_input, nullptr, this, nullptr);
	m_input = controller;
	if (m_popup)
		m_popup->clear();
	if (!m_input)
		return;
	connect(m_input, &TextInputController::preeditChanged, this,
		&TextInputPlainTextEdit::syncPopup);
	connect(m_input, &TextInputController::candidatesChanged, this,
		&TextInputPlainTextEdit::syncPopup);
	connect(m_input, &QObject::destroyed, this, [this] {
		m_input = nullptr;
		m_popup->clear();
	});
}

void TextInputPlainTextEdit::setBuiltinInputEnabled(bool enabled) {
	m_builtinInputEnabled = enabled;
	setSystemImeBlocked(this, enabled);
	if (enabled)
		return;
	if (m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("已切换到系统输入法，未确认拼音已取消"));
	if (m_popup)
		m_popup->clear();
}

bool TextInputPlainTextEdit::insertCommittedText(const QString &text) {
	if (isReadOnly())
		return false;
	if (text.isEmpty())
		return true;
	QScopedValueRollback<bool> committing(m_insertingCommitted, true);
	QTextCursor cursor = textCursor();
	cursor.beginEditBlock();
	cursor.insertText(text);
	cursor.endEditBlock();
	setTextCursor(cursor); // QPlainTextEdit 自带撤销支持
	return true;
}

bool TextInputPlainTextEdit::allowsLearning() const {
	return !inputMethodHints().testFlag(Qt::ImhSensitiveData);
}

void TextInputPlainTextEdit::showNotice(const QString &message) {
	emit noticeText(message);
}

void TextInputPlainTextEdit::keyPressEvent(QKeyEvent *event) {
	if (m_builtinInputEnabled && m_input && m_input->filterKeyPress(event, this)) {
		event->accept();
		return;
	}
	QPlainTextEdit::keyPressEvent(event);
}

void TextInputPlainTextEdit::cancelPreeditForEdit() {
	if (!m_insertingCommitted && m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("输入位置已改变，已取消未确认拼音"));
}

void TextInputPlainTextEdit::mousePressEvent(QMouseEvent *event) {
	cancelPreeditForEdit();
	QPlainTextEdit::mousePressEvent(event);
}

void TextInputPlainTextEdit::focusInEvent(QFocusEvent *event) {
	setSystemImeBlocked(this, m_builtinInputEnabled);
	QPlainTextEdit::focusInEvent(event);
	syncPopup();
}

void TextInputPlainTextEdit::focusOutEvent(QFocusEvent *event) {
	if (m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("焦点离开输入框，已取消未确认拼音"));
	if (m_popup)
		m_popup->clear();
	QPlainTextEdit::focusOutEvent(event);
}

void TextInputPlainTextEdit::inputMethodEvent(QInputMethodEvent *event) {
	if (m_builtinInputEnabled) {
		event->ignore();
		return;
	}
	QPlainTextEdit::inputMethodEvent(event);
}

void TextInputPlainTextEdit::syncPopup() {
	if (!m_popup || !m_input)
		return;
	const bool show = m_builtinInputEnabled && m_input->isPreeditActive()
		&& m_input->isTarget(this) && hasFocus();
	if (!show) {
		m_popup->clear();
		return;
	}
	m_popup->setContent(m_input->preeditDisplay(), m_input->candidates(), m_input->currentPage());
	if (!m_popup->isVisible())
		return;
	m_popup->setFont(font());
	const QRect caret = cursorRect();
	const QPoint anchor = viewport()->mapToGlobal(caret.bottomLeft());
	QScreen *screen = compat::screenAtOrPrimary(anchor);
	const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 720);
	m_popup->placeNear(QRect(anchor, QSize(std::max(1, caret.width()), std::max(1, caret.height()))),
		available);
	m_popup->raise();
}

} // namespace svedit
