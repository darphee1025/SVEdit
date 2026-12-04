#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include "input/PinyinEngine.h"

class QKeyEvent;

namespace svedit {

class TextTarget {
public:
	virtual ~TextTarget() = default;
	virtual bool insertCommittedText(const QString &text) = 0;
	virtual bool hasMultipleCarets() const { return false; }
	virtual bool allowsLearning() const { return true; }
	virtual void showNotice(const QString &message) { Q_UNUSED(message); }
};

class TextInputController : public QObject {
	Q_OBJECT

public:
	explicit TextInputController(QObject *parent = nullptr);

	void setEngine(PinyinEngine *engine) { m_engine = engine; }
	PinyinEngine *engine() const { return m_engine; }

	bool isPreeditActive() const { return !m_raw.isEmpty(); }
	QString preeditRaw() const { return m_raw; }
	QString preeditDisplay() const;
	QString selectedText() const;
	QString remainingRaw() const;
	int preeditCursor() const { return m_cursor; }
	bool isTarget(const TextTarget *target) const { return m_target == target; }
	void movePreeditCursor(int rawPosition);
	void reselectPreviousSegment();
	bool selectCandidate(int absoluteIndex, TextTarget *target);

	const QVector<PinyinEngine::Candidate> &candidates() const { return m_candidates; }
	int currentPage() const { return m_page; }
	int pageCount() const;
	int candidateTotal() const { return static_cast<int>(m_candidates.size()); }

	bool filterKeyPress(QKeyEvent *event, TextTarget *target);
	void resetPreedit(TextTarget *target, const QString &reason);

signals:
	void preeditChanged(const QString &raw);
	void candidatesChanged(const QVector<PinyinEngine::Candidate> &candidates, int page);
	void noticeEmitted(const QString &message);

private:
	struct Segment {
		PinyinEngine::Candidate candidate;
		int start = 0;
		int end = 0;
	};

	int selectedLength() const;
	void refreshCandidates();
	void emitCandidates();
	void clearPreedit();
	bool commitSelection(const QVector<PinyinEngine::Candidate> &selected, TextTarget *target);
	void commitRaw(TextTarget *target);
	void cancelPreedit(TextTarget *target, const QString &reason);
	void notify(TextTarget *target, const QString &message);

	PinyinEngine *m_engine = nullptr;
	TextTarget *m_target = nullptr;
	QString m_raw;
	QVector<Segment> m_segments;
	QVector<PinyinEngine::Candidate> m_candidates;
	int m_cursor = 0;
	int m_page = 0;
	bool m_multiCaretFrozen = false;
	bool m_committing = false;
};

} // namespace svedit
