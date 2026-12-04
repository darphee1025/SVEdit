#include "input/TextInputEdit.h"

#include "compat/QtCompat.h"
#include "input/CandidatePopup.h"
#include "input/ImeRouting.h"

#include <QFocusEvent>
#include <QGuiApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QScopedValueRollback>
#include <QScreen>
#include <QValidator>

#include <algorithm>

namespace svedit {

TextInputEdit::TextInputEdit(QWidget *parent)
	: QLineEdit(parent) {
	m_popup = new CandidatePopup(this);
	connect(m_popup, &CandidatePopup::candidateActivated, this, [this](int index) {
		if (hasFocus() && m_input && m_input->isTarget(this))
			m_input->selectCandidate(index, this);
	});
	connect(m_popup, &CandidatePopup::previousSegmentRequested, this, [this] {
		if (hasFocus() && m_input && m_input->isTarget(this))
			m_input->reselectPreviousSegment();
	});
	connect(this, &QLineEdit::cursorPositionChanged, this, &TextInputEdit::cancelPreeditForEdit);
	connect(this, &QLineEdit::selectionChanged, this, &TextInputEdit::cancelPreeditForEdit);
	connect(this, &QLineEdit::textChanged, this, &TextInputEdit::cancelPreeditForEdit);
	// 默认关闭内置拼音：与代码区一致，键盘交回系统输入法/基础键盘。
	setBuiltinInputEnabled(false);
}

TextInputEdit::~TextInputEdit() {
	cancelPreeditForEdit();
}

void TextInputEdit::setInputController(TextInputController *controller) {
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
	connect(m_input, &TextInputController::preeditChanged, this, &TextInputEdit::syncPopup);
	connect(m_input, &TextInputController::candidatesChanged, this, &TextInputEdit::syncPopup);
	connect(m_input, &QObject::destroyed, this, [this] {
		m_input = nullptr;
		m_popup->clear();
	});
}

void TextInputEdit::setBuiltinInputEnabled(bool enabled) {
	m_builtinInputEnabled = enabled;
	setSystemImeBlocked(this, enabled);
	if (enabled)
		return;
	if (m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("已切换到系统输入法，未确认拼音已取消"));
	if (m_popup)
		m_popup->clear();
}

bool TextInputEdit::insertCommittedText(const QString &text) {
	if (isReadOnly())
		return false;
	if (text.isEmpty())
		return true;
	const int start = hasSelectedText() ? selectionStart() : cursorPosition();
	QString proposed = this->text();
	proposed.replace(start, selectedText().size(), text);
	if (proposed.size() > maxLength())
		return false;
	if (const QValidator *check = validator()) {
		QString validated = proposed;
		int position = start + text.size();
		if (check->validate(validated, position) == QValidator::Invalid || validated != proposed)
			return false;
	}
	// 掩码同样不能把一次选词静默截成半个词；先在无控制器的临时框里验证。
	if (!inputMask().isEmpty()) {
		QLineEdit probe;
		probe.setInputMask(inputMask());
		probe.setMaxLength(maxLength());
		probe.setText(this->text());
		probe.setCursorPosition(cursorPosition());
		if (hasSelectedText())
			probe.setSelection(start, selectedText().size());
		probe.insert(text);
		if (probe.text() != proposed)
			return false;
	}
	QScopedValueRollback<bool> committing(m_insertingCommitted, true);
	insert(text); // QLineEdit 自带撤销支持，单次插入即一个撤销步
	return this->text() == proposed;
}

bool TextInputEdit::allowsLearning() const {
	// ImhHiddenText 被普通内置输入路由使用，不能据此判断密码框。
	return echoMode() == QLineEdit::Normal && !inputMethodHints().testFlag(Qt::ImhSensitiveData);
}

void TextInputEdit::showNotice(const QString &message) {
	emit noticeText(message);
}

void TextInputEdit::keyPressEvent(QKeyEvent *event) {
	if (m_builtinInputEnabled && m_input && m_input->filterKeyPress(event, this)) {
		event->accept();
		return;
	}
	QLineEdit::keyPressEvent(event);
}

void TextInputEdit::cancelPreeditForEdit() {
	if (!m_insertingCommitted && m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("输入位置已改变，已取消未确认拼音"));
}

void TextInputEdit::mousePressEvent(QMouseEvent *event) {
	cancelPreeditForEdit();
	QLineEdit::mousePressEvent(event);
}

void TextInputEdit::focusInEvent(QFocusEvent *event) {
	// 与代码区同理：拿到焦点时重新断言一次输入路由，开关状态不随焦点历史漂移。
	setSystemImeBlocked(this, m_builtinInputEnabled);
	QLineEdit::focusInEvent(event);
	syncPopup();
}

void TextInputEdit::focusOutEvent(QFocusEvent *event) {
	if (m_input && m_input->isTarget(this) && m_input->isPreeditActive())
		m_input->resetPreedit(this, QStringLiteral("焦点离开输入框，已取消未确认拼音"));
	if (m_popup)
		m_popup->clear();
	QLineEdit::focusOutEvent(event);
}

void TextInputEdit::setWatchesWheel(bool watches) {
	m_watchesWheel = watches;
}

void TextInputEdit::wheelEvent(QWheelEvent *event) {
	if (!m_watchesWheel || !event) {
		QLineEdit::wheelEvent(event);
		return;
	}
	const int delta = event->angleDelta().y();
	event->accept();
	if (delta != 0)
		emit wheelStepped(delta);
}

void TextInputEdit::inputMethodEvent(QInputMethodEvent *event) {
	if (m_builtinInputEnabled) {
		event->ignore();
		return;
	}
	QLineEdit::inputMethodEvent(event);
}

void TextInputEdit::syncPopup() {
	if (!m_popup || !m_input)
		return;

	const bool show = m_builtinInputEnabled
		&& m_input->isPreeditActive()
		&& m_input->isTarget(this)
		&& hasFocus();
	if (!show) {
		m_popup->clear();
		return;
	}

	m_popup->setContent(m_input->preeditDisplay(), m_input->candidates(), m_input->currentPage());
	if (!m_popup->isVisible())
		return;

	m_popup->setFont(font());
	// 行内光标矩形没有公开 API，这里锚定在输入框左下角
	const QPoint anchor = mapToGlobal(QPoint(0, height()));
	QScreen *screen = compat::screenAtOrPrimary(anchor);
	const QRect available = screen ? screen->availableGeometry() : QRect(0, 0, 1280, 720);
	m_popup->placeNear(QRect(anchor, QSize(std::max(1, width()), std::max(1, height()))), available);
	m_popup->raise();
}

} // namespace svedit
