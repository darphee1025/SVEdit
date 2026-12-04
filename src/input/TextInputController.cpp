#include "input/TextInputController.h"

#include <QKeyEvent>
#include <QScopedValueRollback>

#include <algorithm>

namespace svedit {
namespace {

bool isPinyinLetter(const QKeyEvent *event) {
	if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
		return false;
	const QString text = event->text();
	if (text.size() != 1)
		return false;
	const ushort u = text.at(0).unicode();
	return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z');
}

bool isBareKey(const QKeyEvent *event, int key) {
	return event->key() == key && (event->modifiers() & ~Qt::KeypadModifier) == Qt::NoModifier;
}

} // namespace

TextInputController::TextInputController(QObject *parent) : QObject(parent) {}

int TextInputController::selectedLength() const {
	return m_segments.isEmpty() ? 0 : m_segments.last().end;
}

QString TextInputController::selectedText() const {
	QString text;
	for (const Segment &segment : m_segments)
		text += segment.candidate.word;
	return text;
}

QString TextInputController::remainingRaw() const {
	return m_raw.mid(selectedLength());
}

QString TextInputController::preeditDisplay() const {
	if (m_raw.isEmpty())
		return {};
	QString remainder = remainingRaw();
	remainder.insert(std::max(0, m_cursor - selectedLength()), QLatin1Char('|'));
	const QString selected = selectedText();
	return selected.isEmpty() ? remainder : selected + QStringLiteral("  ") + remainder;
}

void TextInputController::resetPreedit(TextTarget *target, const QString &reason) {
	if (m_committing || (m_target && target && m_target != target))
		return;
	m_multiCaretFrozen = false;
	cancelPreedit(target, reason);
}

void TextInputController::movePreeditCursor(int rawPosition) {
	if (!isPreeditActive())
		return;
	m_cursor = std::max(0, std::min(rawPosition, static_cast<int>(m_raw.size())));
	while (!m_segments.isEmpty() && m_segments.last().end > m_cursor)
		m_segments.removeLast();
	refreshCandidates();
}

void TextInputController::reselectPreviousSegment() {
	if (m_segments.isEmpty())
		return;
	m_cursor = m_segments.last().start;
	m_segments.removeLast();
	refreshCandidates();
}

bool TextInputController::filterKeyPress(QKeyEvent *event, TextTarget *target) {
	if (!target || m_committing)
		return false;
	if (m_target && m_target != target)
		clearPreedit();

	if (target->hasMultipleCarets()) {
		if (isPreeditActive())
			clearPreedit();
		if (!m_multiCaretFrozen) {
			m_multiCaretFrozen = true;
			notify(target, QStringLiteral("内置中文输入已暂停：多光标状态下请先回到单光标"));
		}
		return false;
	}
	m_multiCaretFrozen = false;

	if (event->modifiers() & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier)) {
		if (!isPreeditActive())
			return false;
		const int key = event->key();
		const auto mods = event->modifiers();
		const bool undo = key == Qt::Key_Z && (mods & Qt::ControlModifier) && !(mods & Qt::AltModifier);
		const bool redo = key == Qt::Key_Y && (mods & Qt::ControlModifier) && !(mods & Qt::AltModifier);
		if (undo || redo) {
			cancelPreedit(target, QStringLiteral("已取消未确认拼音（再次按撤销/重做将作用于已提交文本）"));
			return true;
		}
		return false;
	}

	if (isBareKey(event, Qt::Key_Escape)) {
		if (!isPreeditActive())
			return false;
		cancelPreedit(target, QStringLiteral("已取消未确认拼音"));
		return true;
	}
	if (isBareKey(event, Qt::Key_Return) || isBareKey(event, Qt::Key_Enter)) {
		if (!isPreeditActive())
			return false;
		commitRaw(target);
		return true;
	}
	if (isBareKey(event, Qt::Key_Space)) {
		if (!isPreeditActive())
			return false;
		if (!m_candidates.isEmpty())
			return selectCandidate(m_page * PinyinEngine::kPageSize, target);
		if (remainingRaw().isEmpty() && !m_segments.isEmpty()) {
			QVector<PinyinEngine::Candidate> selected;
			for (const Segment &segment : m_segments)
				selected.append(segment.candidate);
			return commitSelection(selected, target);
		}
		commitRaw(target);
		return true;
	}
	const bool pageKey = isBareKey(event, Qt::Key_PageDown) || isBareKey(event, Qt::Key_PageUp);
	if (pageKey || isBareKey(event, Qt::Key_Comma) || isBareKey(event, Qt::Key_Period)) {
		if (!isPreeditActive())
			return false;
		const int pages = pageCount();
		if (pages > 1) {
			const bool next = event->key() == Qt::Key_PageDown || event->key() == Qt::Key_Period;
			const int delta = next ? 1 : -1;
			m_page = (m_page + delta + pages) % pages;
			emitCandidates();
			return true;
		}
		if (pageKey)
			return true;
	}

	if (isPreeditActive() && event->modifiers() == Qt::NoModifier) {
		switch (event->key()) {
		case Qt::Key_Left:
			movePreeditCursor(m_cursor - 1);
			return true;
		case Qt::Key_Right:
			movePreeditCursor(m_cursor + 1);
			return true;
		case Qt::Key_Home:
			movePreeditCursor(0);
			return true;
		case Qt::Key_End:
			movePreeditCursor(static_cast<int>(m_raw.size()));
			return true;
		case Qt::Key_Backspace:
			if (m_cursor == selectedLength() && !m_segments.isEmpty()) {
				reselectPreviousSegment();
			} else if (m_cursor > 0) {
				m_raw.remove(--m_cursor, 1);
				refreshCandidates();
			}
			return true;
		case Qt::Key_Delete:
			if (m_cursor < m_raw.size()) {
				m_raw.remove(m_cursor, 1);
				refreshCandidates();
			}
			return true;
		case Qt::Key_Up:
		case Qt::Key_Down:
		case Qt::Key_Tab:
			cancelPreedit(target, QStringLiteral("已取消未确认拼音"));
			return false;
		default:
			break;
		}
	}

	if (event->modifiers() == Qt::NoModifier && event->key() >= Qt::Key_1 && event->key() <= Qt::Key_9) {
		if (!isPreeditActive())
			return false;
		const int index = m_page * PinyinEngine::kPageSize + event->key() - Qt::Key_1;
		if (index < m_candidates.size())
			return selectCandidate(index, target);
		notify(target, QStringLiteral("本页没有该序号的候选"));
		return true;
	}

	const bool separator = isPreeditActive() && isBareKey(event, Qt::Key_Apostrophe);
	if (isPinyinLetter(event) || separator) {
		m_target = target;
		m_raw.insert(m_cursor, separator ? QStringLiteral("'") : event->text());
		++m_cursor;
		refreshCandidates();
		return true;
	}

	if (isPreeditActive() && !event->text().isEmpty())
		cancelPreedit(target, QStringLiteral("已取消未确认拼音，按半角标点输入"));
	return false;
}

void TextInputController::refreshCandidates() {
	if (m_raw.isEmpty()) {
		clearPreedit();
		return;
	}
	m_candidates.clear();
	if (m_engine) {
		const QString remaining = remainingRaw();
		const auto local = m_engine->lookupSegments(remaining, 60);
		const bool hasStrongExact = m_engine->hasStrongExactWord(remaining);
		auto appendUnique = [this](const QVector<PinyinEngine::Candidate> &rows) {
			for (const auto &candidate : rows) {
				bool exists = false;
				for (const auto &existing : m_candidates)
					if (existing.word == candidate.word && existing.pinyin == candidate.pinyin) {
						exists = true;
						break;
					}
				if (!exists) m_candidates.append(candidate);
			}
		};
		if (!hasStrongExact) {
			// 模糊音命中的整词是用户明确输错的已知词，优先于组合猜测。
			if (m_engine->fuzzyEnabled())
				appendUnique(m_engine->lookupFuzzy(remaining, 5));
			const auto sentences = m_engine->lookupSentence(remaining, 4);
			appendUnique(sentences);
			// 有合理整句时不再叠加简拼/纠错，避免候选被同音建议挤满。
			if (sentences.isEmpty()) {
				appendUnique(m_engine->lookupCorrected(remaining, 5));
				appendUnique(m_engine->lookupShorthand(remaining, 5));
			}
		}
		appendUnique(local);
	}
	m_page = 0;
	emit preeditChanged(m_raw);
	emitCandidates();
}

int TextInputController::pageCount() const {
	return (static_cast<int>(m_candidates.size()) + PinyinEngine::kPageSize - 1) / PinyinEngine::kPageSize;
}

void TextInputController::emitCandidates() {
	emit candidatesChanged(m_candidates, m_page);
}

bool TextInputController::selectCandidate(int index, TextTarget *target) {
	if (m_committing || !target || !isTarget(target) || !isPreeditActive())
		return false;
	if (target->hasMultipleCarets()) {
		cancelPreedit(target, QStringLiteral("内置中文输入已暂停：多光标状态下请先回到单光标"));
		return true;
	}
	if (index < 0 || index >= m_candidates.size())
		return true;
	const PinyinEngine::Candidate candidate = m_candidates.at(index);
	const int start = selectedLength();
	if (candidate.consumed <= 0 || candidate.consumed > m_raw.size() - start)
		return true;
	const int end = start + candidate.consumed;
	if (end < m_raw.size()) {
		m_segments.append(Segment{candidate, start, end});
		m_cursor = end;
		refreshCandidates();
		return true;
	}

	QVector<PinyinEngine::Candidate> selected;
	for (const Segment &segment : m_segments)
		selected.append(segment.candidate);
	selected.append(candidate);
	return commitSelection(selected, target);
}

bool TextInputController::commitSelection(const QVector<PinyinEngine::Candidate> &selected, TextTarget *target) {
	QString text;
	for (const auto &candidate : selected)
		text += candidate.word;
	const bool learn = target->allowsLearning();
	QScopedValueRollback<bool> committing(m_committing, true);
	if (!target->insertCommittedText(text)) {
		notify(target, QStringLiteral("未能完整写入，已保留拼音；未记录学习"));
		return true;
	}
	if (learn && m_engine)
		m_engine->recordSelection(selected);
	clearPreedit();
	return true;
}

void TextInputController::commitRaw(TextTarget *target) {
	if (!target || m_raw.isEmpty())
		return;
	QScopedValueRollback<bool> committing(m_committing, true);
	if (!target->insertCommittedText(m_raw)) {
		notify(target, QStringLiteral("未能完整写入，已保留拼音；未记录学习"));
		return;
	}
	clearPreedit();
}

void TextInputController::clearPreedit() {
	m_raw.clear();
	m_segments.clear();
	m_candidates.clear();
	m_cursor = 0;
	m_page = 0;
	m_target = nullptr;
	emit preeditChanged(m_raw);
	emitCandidates();
}

void TextInputController::cancelPreedit(TextTarget *target, const QString &reason) {
	if (!isPreeditActive())
		return;
	clearPreedit();
	notify(target, reason);
}

void TextInputController::notify(TextTarget *target, const QString &message) {
	if (target)
		target->showNotice(message);
	emit noticeEmitted(message);
}

} // namespace svedit
