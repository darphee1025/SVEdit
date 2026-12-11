// 文件对比窗口：左右/上下双栏只读编辑器，行级差异标色，可选同步滚动。
#pragma once

#include "analysis/LineDiff.h"
#include "app/CompareRules.h"
#include "settings/AppSettings.h"

#include <QDialog>
#include <QVector>

class QAction;
class QCheckBox;
class QComboBox;
class QEvent;
class QLabel;
class QMenu;
class QPushButton;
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
	/// 比较规则（忽略空白、注释处理方式）。设完立即重算。
	void setRules(const CompareRules &rules);
	CompareRules rules() const { return m_rules; }
	/// 计入「共 N 处不同」的差异块数（不含被注释选项忽略的块）。
	int hunkCount() const { return m_navHunks.size(); }
	int ignoredLineCount() const { return m_ignoredLines; }

protected:
	/// 窗口管理器改了窗口状态（标题栏双击、快捷键）时按钮文字要跟着变。
	void changeEvent(QEvent *event) override;

private:
	void applyEditorSettings(EditorView *editor, const QString &path);
	/// 单页（合并）视图：单页模式首次选中时才创建，双栏模式不占内存/不影响既有布局。
	void ensureUnifiedPanel();
	/// 按 diff 结果重建单页合并文本、页边距（旧/新行号 + 加减号）与差异标记。
	void rebuildUnified(const analysis::LineDiffResult &result);
	void configureUnifiedMargins(int oldDigits, int newDigits);
	void markUnifiedTokens(const analysis::LineDiffResult &result);
	void updateUnifiedHeader();
	bool unifiedActive() const;
	/// 两侧文件的注释写法；两边不一致时按不识别处理。
	void updateCommentStyle();
	void markDifferences();
	void markChangedTokens();
	void markTokenRange(EditorView *editor, int byteStart, int byteLength);
	/// 按差异块把一侧的文档行映射到另一侧：hunk 外按累计偏移平移，
	/// hunk 内按相对位置比例落点（目标侧为空时落在 hunk 起点）。
	int mapLineToOtherSide(int line, bool fromLeft) const;
	void syncScroll(EditorView *from, EditorView *to);
	void syncHorizontal(EditorView *from, EditorView *to);
	void setOrientation(int index);
	void updateHunkNavigation();
	void gotoHunk(int direction);
	/// 「最大化 / 还原」切换：窗口内按钮与标题栏最大化按钮走同一条路。
	void toggleMaximized();
	void updateMaximizeButton();
	void updateDiffGutter();
	void paintDiffConnectors(QPainter &painter, QWidget *gutter) const;
	int lineTopInGutter(EditorView *editor, int line, QWidget *gutter) const;
	int lineHeight(EditorView *editor, int line) const;

	AppSettings m_settings;
	CompareRules m_rules;
	analysis::CommentStyle m_commentStyle = analysis::CommentStyle::None;
	DocumentService *m_leftDocument = nullptr;
	DocumentService *m_rightDocument = nullptr;
	EditorView *m_left = nullptr;
	EditorView *m_right = nullptr;
	QSplitter *m_splitter = nullptr;
	QWidget *m_leftPanel = nullptr;
	QWidget *m_rightPanel = nullptr;
	/// 单页（合并）模式的面板；首次切到该模式时才创建。
	QWidget *m_unifiedPanel = nullptr;
	QLabel *m_unifiedHeader = nullptr;
	EditorView *m_unified = nullptr;
	/// 与 m_hunks 同下标：该差异块起点在合并文档里的行号（跳转用）。
	QVector<int> m_unifiedHunkRow;
	QLabel *m_leftHeader = nullptr;
	QLabel *m_rightHeader = nullptr;
	QLabel *m_summary = nullptr;
	QLabel *m_diffCount = nullptr;
	QToolButton *m_prevDiff = nullptr;
	QToolButton *m_nextDiff = nullptr;
	QComboBox *m_orientation = nullptr;
	QCheckBox *m_syncScroll = nullptr;
	QCheckBox *m_syncHorizontal = nullptr;
	QAction *m_ignoreWhitespace = nullptr;
	QMenu *m_optionsMenu = nullptr;
	QVector<QAction *> m_commentActions; ///< 下标即 analysis::CommentMode
	QToolButton *m_optionsButton = nullptr;
	QPushButton *m_maximize = nullptr;
	bool m_syncing = false;
	/// 全部差异块（含被注释选项忽略的块）：滚动对齐要用到它们。
	QVector<analysis::DiffHunk> m_hunks;
	/// m_hunks 里未忽略块的下标：跳转与连接带只认这些。
	QVector<int> m_navHunks;
	int m_hunkIndex = -1;
	int m_ignoredLines = 0;
	QVector<bool> m_leftSkipped;  ///< 仅注释或与注释行配对的空行：不加 token 框
	QVector<bool> m_rightSkipped;
	QString m_leftPath;
	QString m_rightPath;
};

} // namespace svedit
