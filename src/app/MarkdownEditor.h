#pragma once

#include <QWidget>
#include "settings/AppSettings.h"
#include <QImage>
#include <QVector>

class QAction;
class QTabWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QTextEdit;
class QTimer;

namespace svedit {
class EditorView;

// The Scintilla buffer owns undo, dirty state and disk I/O in both modes.
class MarkdownEditor final : public QWidget {
	Q_OBJECT
public:
	void setOpenFiles(const QStringList &files);
	void jumpTo(const QString &fragment);
signals:
	void openDocument(const QString &file, const QString &fragment);
public:
	MarkdownEditor(EditorView *editor, QAction *mode);
	void setFonts(const AppSettings &settings);
	void refresh(const QString &theme);
	void focusText();
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void mapSource();
	bool range(int from, int to, int &start, int &end) const;
	void changed(int pos, int removed, int added);
	bool replace(int start, int end, const QString &text);
	void format(const QString &marker);
	void rejectEdit();
	EditorView *m_editor;
	QTabWidget *m_navigation;
	QTreeWidget *m_files;
	QStringList m_paths;
	QPoint m_pressPos;
	QTreeWidget *m_outline;
	QVector<QTreeWidgetItem *> m_items;
	QString m_searchable, m_pressed;
	void follow(const QString &href);
	void insertMarkup(const QString &kind);
	QString displaySource(QList<QPair<QString, QString>> &tables);
	void applyDocumentFonts();
	bool m_explicitHeadingSize = false;
	QFont m_bodyFont, m_headingFont, m_codeFont;
	bool m_overrideBody = false, m_overrideHeading = false, m_overrideCode = false;
	QTextEdit *m_reader;
	QLabel *m_notice;
	QTimer *m_refresh;
	QString m_source, m_rendered, m_theme;
	struct Timing { QString marker, raw; int start, begin, length; QImage image; };
	QVector<Timing> m_timings;
	struct Formula { QString marker, raw; int start; bool display; };
	QVector<Formula> m_formulas;
	void editFormula(int index);
	QVector<int> m_offsets;
	bool m_busy = false;
};
}
