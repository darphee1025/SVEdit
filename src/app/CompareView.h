// 文件对比窗口：左右/上下双栏只读编辑器，行级差异标色，可选同步滚动。
#pragma once

#include "analysis/LineDiff.h"
#include "settings/AppSettings.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QSplitter;
class QToolButton;
class QPainter;

namespace svedit {

class DocumentService;
class EditorView;

class CompareView : public QDialog {
	Q_OBJECT

public:
	explicit CompareView(QWidget *parent = nullptr);
	void setSettings(const AppSettings &settings);
	bool setFiles(const QString &leftPath, const QString &rightPath);
	/// 直接比较两段内存文本（例如 Perforce head 与工作区），languagePath 用于词法高亮。
	void setContents(const QString &leftLabel, const QString &leftText,
		const QString &rightLabel, const QString &rightText, const QString &languagePath);

private:
	struct DiffHunk {
		int leftStart = 0;
		int leftCount = 0;
		int rightStart = 0;
		int rightCount = 0;
	};
	void applyEditorSettings(EditorView *editor, const QString &path);
	void markDifferences();
	void markChangedTokens(const analysis::LineDiffResult &result);
	void markTokenRange(EditorView *editor, int byteStart, int byteLength);
	/// 按差异块把一侧的文档行映射到另一侧：hunk 外按累计偏移平移，
	/// hunk 内按相对位置比例落点（目标侧为空时落在 hunk 起点）。
	int mapLineToOtherSide(int line, bool fromLeft) const;
	void syncScroll(EditorView *from, EditorView *to);
	void syncHorizontal(EditorView *from, EditorView *to);
	void setOrientation(int index);
	void updateHunkNavigation();
	void gotoHunk(int direction);
	void updateDiffGutter();
	void paintDiffConnectors(QPainter &painter, QWidget *gutter) const;
	int lineTopInGutter(EditorView *editor, int line, QWidget *gutter) const;
	int lineHeight(EditorView *editor, int line) const;

	AppSettings m_settings;
	DocumentService *m_leftDocument = nullptr;
	DocumentService *m_rightDocument = nullptr;
	EditorView *m_left = nullptr;
	EditorView *m_right = nullptr;
	QSplitter *m_splitter = nullptr;
	QLabel *m_leftHeader = nullptr;
	QLabel *m_rightHeader = nullptr;
	QLabel *m_summary = nullptr;
	QLabel *m_diffCount = nullptr;
	QToolButton *m_prevDiff = nullptr;
	QToolButton *m_nextDiff = nullptr;
	QComboBox *m_orientation = nullptr;
	QCheckBox *m_syncScroll = nullptr;
	QCheckBox *m_syncHorizontal = nullptr;
	QCheckBox *m_ignoreWhitespace = nullptr;
	bool m_syncing = false;
	QVector<DiffHunk> m_hunks;
	int m_hunkIndex = -1;
	QString m_leftPath;
	QString m_rightPath;
};

} // namespace svedit
