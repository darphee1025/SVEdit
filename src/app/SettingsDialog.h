// 设置窗口（R16）：字体/字号/行距、缩进、显示选项、输入偏好与常用快捷键。
// 快捷键冲突在“确定”时统一校验并拒绝保存，不静默夺取按键。
#pragma once

#include "input/PinyinIndexMaintenance.h"
#include "lint/LintTool.h"
#include "settings/AppSettings.h"

#include <QDialog>
#include <QVector>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;

class QProcess;
class QProgressDialog;

class QSpinBox;
class QStyledItemDelegate;
class QTableWidget;
class QTabWidget;
class QToolButton;

namespace svedit {

class TextInputController;

struct ShortcutEntry {
	QString id;
	QString title;
	QString defaultSequence;
};

class SettingsDialog : public QDialog {
	Q_OBJECT

public:
	SettingsDialog(const AppSettings &settings, const QVector<ShortcutEntry> &shortcuts,
		QWidget *parent = nullptr);

	/// 用户在窗口里改成的设置（含快捷键覆盖）。
	AppSettings settings() const;

	/// 打开时直接切到指定页（Perforce 菜单入口用）。
	void setCurrentTab(int index);

	/// 「Lint 工具」页在标签栏中的下标；工具栏 Lint 菜单的“工具设置”直达该页。
	int lintTabIndex() const;
	/// 「模板」页在标签栏中的下标。
	int templateTabIndex() const;

	/// 表格单元格编辑与主窗口共用内置拼音。
	void setInputController(TextInputController *controller);
	void setBuiltinInputEnabled(bool enabled);

	/// 冲突检查：返回可读的冲突描述；空表示无冲突。
	static QStringList findConflicts(const AppSettings &settings,
		const QVector<ShortcutEntry> &shortcuts);

protected:
	void accept() override;
	void reject() override;
	void resetToDefaults();

	void refreshPinyinIndex();
	void generatePinyinIndex(bool regenerate);
	void removePinyinIndex();
	void finishPinyinIndexOperation(bool success, const QString &message);

private:
	AppSettings collect();
	void reloadLanguageTable(const QMap<QString, QString> &map);
	void addLanguageRow(const QString &suffix, const QString &key);
	QMap<QString, QString> editedLanguageMap() const;
	void reloadP4Table();
	void addP4Row(const P4Client &client);
	QVector<P4Client> editedP4Clients() const;
	void reloadTaskTable(const QVector<TaskTag> &tags);
	void addTaskRow(const TaskTag &tag);
	QVector<TaskTag> editedTaskTags() const;
	void buildTemplateTab(QTabWidget *tabs, const AppSettings &settings);
	void buildLintTab(QTabWidget *tabs, const AppSettings &settings);
	void reloadLintList(int selectRow);
	void loadLintTool(int row);
	void storeLintToolFields();
	void refreshLintStatus();
	void addLintPreset(lint::ToolKind kind);
	void addLintCustom();

	AppSettings m_settings;
	QVector<ShortcutEntry> m_shortcuts;

	QComboBox *m_fontCombo = nullptr;
	QSpinBox *m_pointSize = nullptr;
	QSpinBox *m_uiPointSize = nullptr;
	QSpinBox *m_panelPointSize = nullptr;
	QSpinBox *m_signalCycleTimeout = nullptr;
	QSpinBox *m_fileTreeHistoryLimit = nullptr;
	QSpinBox *m_notificationMaxCount = nullptr;
	QSpinBox *m_notificationMaxAgeDays = nullptr;
	QDoubleSpinBox *m_lineSpacing = nullptr;
	QCheckBox *m_autoCheckUpdates = nullptr;
	QComboBox *m_theme = nullptr;
	QComboBox *m_detachedClose = nullptr;
	QComboBox *m_candidateTheme = nullptr;
	QLineEdit *m_externalGvim = nullptr;
	QLineEdit *m_externalTerminal = nullptr;
	QLineEdit *m_p4Program = nullptr;
	QCheckBox *m_fallbackToTerminalVim = nullptr;
	QComboBox *m_tabConversion = nullptr;
	QComboBox *m_tracePopupLayout = nullptr;
	QComboBox *m_traceNumbering = nullptr;
	QComboBox *m_diagramTitlePosition = nullptr;
	QComboBox *m_traceTreeExpand = nullptr;
	QSpinBox *m_tracePopupWidth = nullptr;
	QCheckBox *m_fileListConditionals = nullptr;
	QCheckBox *m_conditionalCompilation = nullptr;
	QCheckBox *m_fastProjectAnalysis = nullptr;
	QCheckBox *m_reusePreprocessShadow = nullptr;
	QCheckBox *m_sharedAnalysisCache = nullptr;
	QCheckBox *m_changeHistoryMargin = nullptr;
	QCheckBox *m_dimInactiveBranches = nullptr;
	QTableWidget *m_languageTable = nullptr;
	QTableWidget *m_p4Table = nullptr;
	QTableWidget *m_taskTable = nullptr;
	QCheckBox *m_p4Badges = nullptr;
	QTabWidget *m_tabs = nullptr;
	QCheckBox *m_useTabs = nullptr;
	QSpinBox *m_tabWidth = nullptr;
	QSpinBox *m_indentWidth = nullptr;
	QCheckBox *m_lineNumbers = nullptr;
	QCheckBox *m_currentLine = nullptr;
	QCheckBox *m_whitespace = nullptr;
	QCheckBox *m_indentGuides = nullptr;
	QCheckBox *m_builtinPinyin = nullptr;
	QCheckBox *m_pinyinLearning = nullptr;
	QCheckBox *m_pinyinFuzzy = nullptr;
	QPushButton *m_managePinyinUsers = nullptr;
	QLabel *m_pinyinIndexStatus = nullptr;
	QLabel *m_pinyinIndexHint = nullptr;
	QPushButton *m_pinyinIndexGenerate = nullptr;
	QPushButton *m_pinyinIndexRegenerate = nullptr;
	QPushButton *m_pinyinIndexRemove = nullptr;
	PinyinIndexMaintenance *m_pinyinIndexMaintenance = nullptr;
	PinyinIndexMaintenance::State m_pinyinIndexState;
	QProgressDialog *m_pinyinIndexProgress = nullptr;
	bool m_pinyinIndexReplaceRequested = false;
	bool m_pinyinIndexRestartNotice = false;
	QTableWidget *m_shortcutTable = nullptr;
	TextInputController *m_inputController = nullptr;
	bool m_builtinInputEnabled = false;

	QCheckBox *m_templateHideBuiltin = nullptr;
	int m_templateTabIndex = -1;

	QVector<lint::ToolConfig> m_lintDrafts;
	int m_lintTabIndex = -1;
	int m_lintCurrentRow = -1;
	bool m_lintLoading = false;
	QListWidget *m_lintList = nullptr;
	QWidget *m_lintDetails = nullptr;
	QLabel *m_lintEmptyHint = nullptr;
	QLineEdit *m_lintName = nullptr;
	QLineEdit *m_lintPath = nullptr;
	QLineEdit *m_lintArguments = nullptr;
	QPlainTextEdit *m_lintCommand = nullptr;
	QLineEdit *m_lintCleanup = nullptr;
	QToolButton *m_lintCommandHelp = nullptr;
	QToolButton *m_lintCleanupHelp = nullptr;
	QLabel *m_lintArgumentsHint = nullptr;
	QLabel *m_lintKind = nullptr;
	QLabel *m_lintStatus = nullptr;
	QLabel *m_lintPathLabel = nullptr;
	QLabel *m_lintArgumentsLabel = nullptr;
	QLabel *m_lintKeywordsLabel = nullptr;
	QLabel *m_lintCleanupLabel = nullptr;
	QWidget *m_lintCleanupRow = nullptr;
	QLabel *m_lintShellLabel = nullptr;
	QWidget *m_lintShellRow = nullptr;
	QComboBox *m_lintShell = nullptr;
	QPlainTextEdit *m_lintKeywords = nullptr;
	QPushButton *m_lintRemove = nullptr;
	QPushButton *m_lintAddSlang = nullptr;
	QPushButton *m_lintAddVerilator = nullptr;
};

} // namespace svedit
