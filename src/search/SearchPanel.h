// 搜索面板：查找/替换/目录中查找/项目中查找/标记五页签，结果列表可双击定位。
#pragma once

#include <QColor>
#include <QWidget>

#include "input/TextInputEdit.h"
#include "search/SearchModel.h"

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QEvent;
class QGridLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QPushButton;
class QRadioButton;
class QStackedWidget;
class QTabWidget;
class QToolButton;
class QTreeWidget;
class QVBoxLayout;

namespace svedit {

class SearchPanel : public QWidget {
	Q_OBJECT

public:
	explicit SearchPanel(QWidget *parent = nullptr);
	QSize sizeHint() const override;

	/// 让查找/替换输入框走内置输入策略（否则系统输入法会截住键入内容）。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

	SearchOptions options() const;
	void setOptions(const SearchOptions &options);
	/// 用给定文本填入查找框（选中文本打开查找时使用）。
	void setSearchText(const QString &text);
	QString searchText() const;

	QString replacementText() const;
	QString rootPath() const;
	void setRootPath(const QString &path);

	/// 标记页当前样式颜色与样式索引。
	QColor markColor() const;
	int markStyleIndex() const;

	int currentTab() const;
	void setCurrentTab(int tab);

signals:
	void rootPathChanged(const QString &path);
	/// 当前页签所需高度变化；搜索窗据此调整自身高度。
	void preferredSizeChanged();
	/// 历史记录变化；主窗口据此延迟保存设置。
	void historyChanged();

public:
	enum class Scope {
		CurrentDocument,
		OpenDocuments,
		Selection,
	};

	/// 查找/替换/标记页的范围（打开文档在当前编辑器会话内跨文件查找）。
	Scope scope() const;
	bool openDocumentsScope() const;
	/// 选区作用域：只在该文件当前选中的字节范围内查找。
	bool selectionScope() const;
	/// 编辑器当前是否有选区；没有时“选取范围”不可选。
	void setSelectionAvailable(bool available);

	/// 查找/替换历史（最新在前，最多 20 条），由主窗口读写设置持久化。
	QStringList findHistory() const { return m_findHistory; }
	QStringList replaceHistory() const { return m_replaceHistory; }
	void setFindHistory(const QStringList &history);
	void setReplaceHistory(const QStringList &history);

	/// 切换作用域（Ctrl+Shift+F 会切到“目录中查找”）。
	void setProjectScope(bool project);
	/// 切到“项目中查找”页签：搜索项目解析出的全部文件（含 UVM 用户源码）。
	void setWholeProjectScope(bool project);
	bool wholeProjectScope() const;
	/// 切到“选区（当前文件）”作用域；false 时回到“当前文件”。
	void setSelectionScope(bool selection);

	/// 项目上下文：是否可以搜索整个项目，以及项目是否加载了 UVM 源码。
	/// 由主窗口在打开/关闭项目时调用；没有项目时“项目中查找”页签不可选。
	void setProjectContext(bool projectAvailable, bool uvmLoaded);
	bool includeUvmLibrary() const;

	/// 展示扫描结果；truncated/cancelled/skipped 都会体现在状态行。
	void showResults(const ScanReport &report);
	/// 关闭搜索窗时调用：清空并收起结果列表，仍在扫描的那次一并作废。
	void clearResults();
	void setStatus(const QString &text);
	/// 搜索进行中才允许取消；开始/结束时由主窗口调用。
	void setSearchRunning(bool running);
	QString statusText() const;
	void focusSearchField();

signals:
	void findRequested(bool backwards);
	void countRequested(const svedit::SearchOptions &options);
	void findAllInFileRequested(const svedit::SearchOptions &options);
	void openDocumentsSearchRequested(const svedit::SearchOptions &options);
	void replaceRequested(const svedit::SearchOptions &options, const QString &replacement);
	void replaceAllInFileRequested(const svedit::SearchOptions &options, const QString &replacement);
	void replaceOpenDocumentsRequested(const svedit::SearchOptions &options, const QString &replacement);
	void projectSearchRequested(const svedit::SearchOptions &options, const QString &root);
	/// “整个项目”范围：文件列表由主窗口按项目索引生成；includeUvmLibrary 控制是否含 -uvm_home 库源码。
	void wholeProjectSearchRequested(const svedit::SearchOptions &options, bool includeUvmLibrary);
	void projectReplaceRequested(const svedit::SearchOptions &options, const QString &replacement,
		const QString &root);
	void markAllRequested(const svedit::SearchOptions &options, const QColor &color,
		bool wholeLine, bool clearPrevious);
	void clearMarksRequested();
	void copyMarkedTextRequested();
	void cancelRequested();
	void closeRequested();
	void openMatchRequested(const svedit::SearchMatch &match);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	enum Page { FindPage = 0, ReplacePage = 1, FilesPage = 2, ProjectPage = 3, MarkPage = 4 };

	void changeEvent(QEvent *event) override;
	void fillContentColumn();
	void applyButtonPalette();
	void buildUi();
	QWidget *createFindPage();
	QWidget *createReplacePage();
	QWidget *createFilesPage();
	QWidget *createProjectPage();
	QWidget *createMarkPage();
	QWidget *createRulesArea();
	QWidget *createModeArea();
	QWidget *createScopeArea();
	void updateTabUi();
	void updateCompactHeight();
	void updateActionColumnWidth();
	void updateContextWidgets();
	void updateScopeAvailability();
	void browseRoot();
	void searchFromFiles();
	void searchFromProject();
	void emitFindNext();
	void emitFindPrev();
	void emitMarkAll();
	void showRegexHelp();
	void showEscapeHelp();
	void insertRegexSymbol(const QString &symbol);
	void insertEscapeSymbol(const QString &symbol);
	void insertSymbolAtCursor(const QString &symbol, bool regexMode);
	TextInputEdit *activeFindField() const;
	TextInputEdit *addFindField(QWidget *parent, const QString &objectName);
	void installHistoryPopup(TextInputEdit *field, bool findField);
	void showHistoryPopup(TextInputEdit *field, bool findField);
	void rememberHistory(const QString &text, bool findField);
	QStringList parseFileTypes(const QString &text) const;
	QStringList splitFileTypes(const QString &text) const;

	QTabWidget *m_tabs = nullptr;
	TextInputEdit *m_find = nullptr;
	TextInputEdit *m_findReplace = nullptr;
	TextInputEdit *m_findFiles = nullptr;
	TextInputEdit *m_findProject = nullptr;
	TextInputEdit *m_findMark = nullptr;
	TextInputEdit *m_replace = nullptr;
	TextInputEdit *m_fileTypes = nullptr;
	TextInputEdit *m_projectFileTypes = nullptr;
	TextInputEdit *m_root = nullptr;
	QVector<TextInputEdit *> m_findFields;
	QToolButton *m_browse = nullptr;
	QComboBox *m_markStyle = nullptr;
	QCheckBox *m_case = nullptr;
	QCheckBox *m_word = nullptr;
	QCheckBox *m_loop = nullptr;
	QCheckBox *m_recursive = nullptr;
	QCheckBox *m_hidden = nullptr;
	QCheckBox *m_markLine = nullptr;
	QCheckBox *m_clearPrevious = nullptr;
	QCheckBox *m_includeUvmLibrary = nullptr;
	QVBoxLayout *m_optionsLayout = nullptr;
	QRadioButton *m_modeNormal = nullptr;
	QRadioButton *m_modeEscaped = nullptr;
	QRadioButton *m_modeRegex = nullptr;
	QToolButton *m_regexHelp = nullptr;
	QToolButton *m_escapeHelp = nullptr;
	QButtonGroup *m_scopeButtons = nullptr;
	QRadioButton *m_scopeCurrent = nullptr;
	QRadioButton *m_scopeOpenDocs = nullptr;
	QRadioButton *m_scopeSelection = nullptr;
	QWidget *m_scopeArea = nullptr;
	QWidget *m_rulesArea = nullptr;
	QPushButton *m_searchProject = nullptr;
	QPushButton *m_searchWholeProject = nullptr;
	QPushButton *m_findButton = nullptr;
	QPushButton *m_findPrevButton = nullptr;
	QPushButton *m_replaceFindPrevButton = nullptr;
	QPushButton *m_count = nullptr;
	QPushButton *m_findAll = nullptr;
	QPushButton *m_replaceAll = nullptr;
	QPushButton *m_markAll = nullptr;
	QPushButton *m_markClear = nullptr;
	QPushButton *m_markCopy = nullptr;
	QPushButton *m_close = nullptr;
	QStackedWidget *m_actionStack = nullptr;
	QWidget *m_optionsRow = nullptr;
	int m_actionColumnWidth = 0;
	QTreeWidget *m_results = nullptr;
	bool m_fillingColumns = false;
	QLabel *m_status = nullptr;
	QToolButton *m_cancel = nullptr;
	bool m_searchRunning = false;
	bool m_dropNextReport = false;
	bool m_selectionAvailable = false;
	bool m_restoreOpenDocsScope = false;
	bool m_uvmLoaded = false;
	QStringList m_findHistory;
	QStringList m_replaceHistory;
	QMenu *m_historyMenu = nullptr;
};

} // namespace svedit
