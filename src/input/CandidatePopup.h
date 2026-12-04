#pragma once

#include <QRect>
#include <QSize>
#include <QVector>
#include <QWidget>

#include "app/Theme.h"
#include "input/PinyinEngine.h"

class QPaintEvent;
class QMouseEvent;

namespace svedit {

class CandidatePopup : public QWidget {
	Q_OBJECT

public:
	explicit CandidatePopup(QWidget *parent = nullptr);
	void setContent(const QString &preedit, const QVector<PinyinEngine::Candidate> &candidates, int page);
	void clear();
	void setThemeColors(const CandidateThemeColors &colors);
	void placeNear(const QRect &caretRectGlobal, const QRect &available);
	bool isActive() const { return isVisible(); }
	int pageCount() const;

signals:
	void candidateActivated(int absoluteIndex);
	void previousSegmentRequested();

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void leaveEvent(QEvent *event) override;

private:
	struct Item {
		int index = 0;
		QRect rect;
		QString text;
	};
	QSize contentSize() const;
	int contentWidth() const;
	QVector<Item> candidateItems(int width) const;
	QRect previousRect() const;
	int hitTest(const QPoint &point) const;
	bool canReselect() const;

	QString m_preedit;
	QVector<PinyinEngine::Candidate> m_candidates;
	int m_page = 0;
	int m_availableWidth = 420;
	int m_hover = -1;
	int m_pressed = -1;
	CandidateThemeColors m_colors = candidateThemeById(QStringLiteral("glass")).colors;
};

} // namespace svedit
