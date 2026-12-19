#include "app/SettingsDialog.h"

#include "app/FileManagerLauncher.h"
#include "app/Theme.h"
#include "editor/Language.h"
#include "hdl/HdlTemplates.h"
#include "input/TextInputEdit.h"
#include "input/PinyinIndexMaintenance.h"
#include "input/PinyinUserDialog.h"
#include "lint/LintTool.h"
#include "perforce/Perforce.h"
#include "resources/BundledFont.h"
#include "resources/ResourcePaths.h"
#include "resources/SystemFonts.h"
#include "resources/UserFonts.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QStandardPaths>
#include <QFontDatabase>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPalette>
#include <QPlainTextEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollArea>
#include <QSet>
#include <QSpinBox>
#include <QStyledItemDelegate>
#include <QTableWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QToolButton>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

namespace svedit {

namespace {

/// 自动换行的说明标签：把 heightForWidth 的结果写成最小高度。
/// 只靠 sizeHint 时，父布局在空间不足时会把它压到半行（Qt5 大字号实测），
/// 放进滚动区时内容最小高度也不会随之增长。
class WrapLabel : public QLabel {
public:
	explicit WrapLabel(QWidget *parent = nullptr) : QLabel(parent) { setWordWrap(true); }
	WrapLabel(const QString &text, QWidget *parent = nullptr)
		: QLabel(text, parent) { setWordWrap(true); }

protected:
	bool event(QEvent *event) override {
		const bool handled = QLabel::event(event);
		if (event->type() == QEvent::Resize || event->type() == QEvent::FontChange
			|| event->type() == QEvent::LayoutRequest) {
			const int needed = heightForWidth(width());
			if (needed > 0 && minimumHeight() != needed)
				setMinimumHeight(needed);
		}
		return handled;
	}
};

/// 设置表格的字符串编辑器：与代码区共享内置拼音开关。
class BuiltinInputDelegate : public QStyledItemDelegate {
public:
	BuiltinInputDelegate(TextInputController *controller, bool builtin, QObject *parent)
		: QStyledItemDelegate(parent), m_controller(controller), m_builtin(builtin) {
	}

	QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &,
		const QModelIndex &) const override {
		auto *editor = new TextInputEdit(parent);
		editor->setInputController(m_controller);
		editor->setBuiltinInputEnabled(m_builtin);
		return editor;
	}

private:
	TextInputController *m_controller = nullptr;
	bool m_builtin = false;
};

QComboBox *languageCombo(const QString &current) {
	auto *combo = new QComboBox();
	for (const lang::Language &language : lang::languages())
		combo->addItem(language.title, language.key);
	const int index = combo->findData(current);
	combo->setCurrentIndex(index < 0 ? 0 : index);
	return combo;
}

QComboBox *taskPriorityCombo(TaskPriority priority) {
	auto *combo = new QComboBox();
	combo->addItem(QStringLiteral("高"), static_cast<int>(TaskPriority::High));
	combo->addItem(QStringLiteral("中"), static_cast<int>(TaskPriority::Medium));
	combo->addItem(QStringLiteral("低"), static_cast<int>(TaskPriority::Low));
	const int index = combo->findData(static_cast<int>(priority));
	combo->setCurrentIndex(index < 0 ? 1 : index);
	return combo;
}

QIcon candidateSwatch(const CandidateThemeColors &colors) {
	QPixmap pixmap(40, 18);
	pixmap.fill(colors.background);
	QPainter painter(&pixmap);
	painter.fillRect(3, 4, 6, 10, colors.number);
	painter.fillRect(12, 5, 24, 8, colors.candidate);
	painter.setPen(colors.border);
	painter.drawRect(0, 0, pixmap.width() - 1, pixmap.height() - 1);
	painter.end();
	return QIcon(pixmap);
}

} // namespace

SettingsDialog::SettingsDialog(const AppSettings &settings,
	const QVector<ShortcutEntry> &shortcuts, QWidget *parent)
	: QDialog(parent), m_settings(settings), m_shortcuts(shortcuts) {
	setWindowTitle(QStringLiteral("设置"));
	setModal(true);
	setSizeGripEnabled(true);
	const QRect available = screen() ? screen()->availableGeometry()
		: QRect(0, 0, 1280, 800);
	const int preferredWidth = qBound(600, 640, available.width() - 80);
	const int preferredHeight = qBound(440, 520, available.height() - 80);
	setMinimumSize(qMin(600, available.width() - 80), qMin(440, available.height() - 80));
	resize(preferredWidth, preferredHeight);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(12, 12, 12, 10);
	layout->setSpacing(8);
	auto *tabs = new QTabWidget(this);
	m_tabs = tabs;
	m_pinyinIndexMaintenance = new PinyinIndexMaintenance(this);
	connect(m_pinyinIndexMaintenance, &PinyinIndexMaintenance::started, this, [this] {
		m_pinyinIndexProgress = new QProgressDialog(
			m_pinyinIndexRegenerate ? QStringLiteral("正在重新生成拼音索引…")
				: QStringLiteral("正在生成拼音索引…"),
			QStringLiteral("取消"), 0, 0, this);
		m_pinyinIndexProgress->setWindowTitle(QStringLiteral("拼音索引"));
		m_pinyinIndexProgress->setWindowModality(Qt::WindowModal);
		m_pinyinIndexProgress->setMinimumDuration(300);
		m_pinyinIndexProgress->setAutoClose(false);
		m_pinyinIndexProgress->setAutoReset(false);
		connect(m_pinyinIndexProgress, &QProgressDialog::canceled,
			m_pinyinIndexMaintenance, &PinyinIndexMaintenance::cancel);
		m_pinyinIndexProgress->show();
		refreshPinyinIndex();
	});
	connect(m_pinyinIndexMaintenance, &PinyinIndexMaintenance::finished, this,
		&SettingsDialog::finishPinyinIndexOperation);
	tabs->setUsesScrollButtons(true);
	tabs->setElideMode(Qt::ElideRight);
	tabs->setDocumentMode(true);
	tabs->tabBar()->setExpanding(false);
	// 部分 Qt6 样式会给获得焦点的页签文字画一圈焦点虚线，看起来像多了一个椭圆。
	tabs->tabBar()->setFocusPolicy(Qt::NoFocus);
	// 选中页要给明确强调（加粗 + 主题色下划线）：平台样式在深色主题下几个页签几乎同色，
	// 分不清当前是哪一页。这里按当前调色板显式取色，不写死颜色。
	const QPalette tabPalette = palette();
	tabs->tabBar()->setStyleSheet(QStringLiteral(
		"QTabBar::tab { background: %1; color: %2; border: 1px solid %3;"
		" padding: 6px 10px; }"
		"QTabBar::tab:selected { background: %4; color: %2; font-weight: bold;"
		" border-bottom: 2px solid %5; }"
		"QTabBar::tab:!selected { margin-top: 2px; }")
		.arg(tabPalette.color(QPalette::Button).name(),
			tabPalette.color(QPalette::ButtonText).name(),
			tabPalette.color(QPalette::Mid).name(),
			tabPalette.color(QPalette::Base).name(),
			tabPalette.color(QPalette::Highlight).name()));
	for (QToolButton *button : tabs->tabBar()->findChildren<QToolButton *>()) {
		if (button->objectName().startsWith(QLatin1String("Scroll")))
			button->setIconSize(QSize(12, 12));
	}
	layout->addWidget(tabs, 1);

	// ---- 字体 ----
	// 字体页内容高度随界面字号变化；放进滚动区，避免默认窗口高度下说明文字被裁掉。
	auto *fontScroll = new QScrollArea(this);
	fontScroll->setWidgetResizable(true);
	fontScroll->setFrameShape(QFrame::NoFrame);
	auto *fontPage = new QWidget;
	auto *fontForm = new QFormLayout(fontPage);
	fontForm->setContentsMargins(8, 8, 8, 8);
	fontForm->setVerticalSpacing(6);
	// 用普通下拉而不是 QFontComboBox：后者的取值/默认项语义含糊（实测默认显示应用字体，
	// 按确定会把"随包字体"悄悄改成它），这里显式列出"随包"与系统等宽字体。
	m_fontCombo = new QComboBox(fontPage);
	m_fontCombo->setObjectName(QStringLiteral("settingsFontCombo"));
	m_fontCombo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	m_fontCombo->setMinimumContentsLength(18);
	m_fontCombo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	m_fontCombo->addItem(QStringLiteral("随包：霞鹜文楷等宽"), QString());
	const BundledFontReport &bundledReport = BundledFont::install();
	for (const BundledFontEntry &entry : bundledReport.entries) {
		if (entry.defaultFont || entry.family.isEmpty())
			continue;
		m_fontCombo->addItem(QStringLiteral("随包：%1").arg(entry.displayName), entry.family);
	}
	UserFonts::rescan();
	// Qt5/CentOS 7 基线没有 fontconfig，主动扫描标准目录里的等宽字体补进 Qt 字体库。
	// 这些家族按文件名已筛过等宽，不能再依赖 isFixedPitch（部分字体的元数据并不可靠）。
	const QStringList discoveredSystemFamilies = SystemFonts::registerMonoFonts();
	QFontDatabase database;
	QSet<QString> listedFamilies;
	QSet<QString> bundledFamilies;
	for (const BundledFontEntry &entry : bundledReport.entries)
		bundledFamilies.insert(entry.family.toCaseFolded());
	bundledFamilies.insert(bundledReport.chosenFamily.toCaseFolded());
	bundledFamilies.insert(BundledFont::resolvedFamily(settings.pointSize).toCaseFolded());
	const auto isBundledFamily = [&](const QString &family) {
		return bundledFamilies.contains(family.toCaseFolded());
	};
	// Qt5 的 families() 是非静态成员，Qt6 为静态；用实例调用两边都成立
	for (const QString &family : database.families()) {
		if (isBundledFamily(family))
			continue;
		const bool discovered = discoveredSystemFamilies.contains(family, Qt::CaseInsensitive);
		if (discovered || database.isFixedPitch(family)) {
			m_fontCombo->addItem(family, family);
			listedFamilies.insert(family);
		}
	}
	// 个别 Qt 版本对刚注册的应用字体不会立刻刷新 families()，直接补齐扫描结果。
	for (const QString &family : discoveredSystemFamilies) {
		if (isBundledFamily(family) || listedFamilies.contains(family))
			continue;
		m_fontCombo->addItem(family, family);
		listedFamilies.insert(family);
	}
	const QStringList customFamilies = UserFonts::families();
	if (!customFamilies.isEmpty()) {
		m_fontCombo->insertSeparator(m_fontCombo->count());
		for (const QString &family : customFamilies) {
			if (isBundledFamily(family) || listedFamilies.contains(family))
				continue;
			m_fontCombo->addItem(QStringLiteral("%1（自定义）").arg(family), family);
			listedFamilies.insert(family);
		}
	}
	if (settings.fontFamily.isEmpty()) {
		m_fontCombo->setCurrentIndex(0);
	} else {
		int index = m_fontCombo->findData(settings.fontFamily);
		if (index < 0) {
			m_fontCombo->addItem(settings.fontFamily, settings.fontFamily);
			index = m_fontCombo->count() - 1;
		}
		m_fontCombo->setCurrentIndex(index);
	}
	fontForm->addRow(QStringLiteral("代码/界面字体："), m_fontCombo);

	auto *fontDirEdit = new QLineEdit(
		QDir::toNativeSeparators(UserFonts::fontDirectory()), fontPage);
	fontDirEdit->setReadOnly(true);
	fontDirEdit->setCursorPosition(0);
	fontDirEdit->setToolTip(fontDirEdit->text());
	fontForm->addRow(QStringLiteral("自定义字体目录："), fontDirEdit);

	auto *fontHint = new QLabel(QStringLiteral(
		"把 .ttf / .otf / .ttc 放进去，重新打开本窗口即可出现；系统等宽字体也会自动列出。"),
		fontPage);
	fontHint->setWordWrap(true);
	fontHint->setMinimumWidth(0);
	fontHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	fontHint->setTextInteractionFlags(Qt::TextSelectableByMouse);
	fontForm->addRow(fontHint);
	auto *openFontDir = new QPushButton(QStringLiteral("打开字体目录"), fontPage);
	connect(openFontDir, &QPushButton::clicked, this, [] {
		const QString directory = UserFonts::fontDirectory();
		filemanager::reveal(directory, directory);
	});
	auto *fontDirRow = new QWidget(fontPage);
	auto *fontDirLayout = new QHBoxLayout(fontDirRow);
	fontDirLayout->setContentsMargins(0, 0, 0, 0);
	fontDirLayout->addWidget(openFontDir);
	fontDirLayout->addStretch(1);
	fontForm->addRow(fontDirRow);

	m_pointSize = new QSpinBox(fontPage);
	m_pointSize->setRange(6, 48);
	m_pointSize->setSuffix(QStringLiteral(" pt"));
	m_pointSize->setValue(settings.pointSize);
	fontForm->addRow(QStringLiteral("代码字号："), m_pointSize);

	m_uiPointSize = new QSpinBox(fontPage);
	m_uiPointSize->setRange(0, 32);
	m_uiPointSize->setSpecialValueText(QStringLiteral("跟随系统"));
	m_uiPointSize->setSuffix(QStringLiteral(" pt"));
	m_uiPointSize->setToolTip(QStringLiteral("菜单、对话框、文件树、大纲等界面文字；代码区字号独立设置"));
	m_uiPointSize->setValue(settings.uiPointSize);
	fontForm->addRow(QStringLiteral("界面字号："), m_uiPointSize);

	m_panelPointSize = new QSpinBox(fontPage);
	m_panelPointSize->setRange(6, 36);
	m_panelPointSize->setSuffix(QStringLiteral(" pt"));
	m_panelPointSize->setValue(settings.panelPointSize);
	m_panelPointSize->setToolTip(QStringLiteral("文件树、项目层次、UVM 层次、大纲、任务、搜索和信号追踪面板"));
	fontForm->addRow(QStringLiteral("面板字号："), m_panelPointSize);
	auto *uiSizeHint = new QLabel(
		QStringLiteral("界面字号=菜单/对话框/导航；面板字号=停靠面板内容；代码字号=编辑器。"
			"中文缺字时自动回退随包霞鹜文楷等宽。"),
		fontPage);
	uiSizeHint->setWordWrap(true);
	uiSizeHint->setMinimumWidth(0);
	uiSizeHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	fontForm->addRow(uiSizeHint);

	m_lineSpacing = new QDoubleSpinBox(fontPage);
	m_lineSpacing->setRange(0.8, 3.0);
	m_lineSpacing->setSingleStep(0.05);
	m_lineSpacing->setDecimals(2);
	m_lineSpacing->setValue(settings.lineSpacing);
	fontForm->addRow(QStringLiteral("行距倍数："), m_lineSpacing);
	fontScroll->setWidget(fontPage);
	tabs->addTab(fontScroll, QStringLiteral("字体"));

	// ---- 编辑 ----
	auto *editPage = new QWidget(this);
	auto *editForm = new QFormLayout(editPage);
	m_useTabs = new QCheckBox(QStringLiteral("缩进使用 Tab 字符"), editPage);
	m_useTabs->setChecked(settings.useTabs);
	editForm->addRow(QString(), m_useTabs);
	m_tabWidth = new QSpinBox(editPage);
	m_tabWidth->setRange(1, 16);
	m_tabWidth->setValue(settings.tabWidth);
	editForm->addRow(QStringLiteral("Tab 宽度："), m_tabWidth);
	m_indentWidth = new QSpinBox(editPage);
	m_indentWidth->setRange(1, 16);
	m_indentWidth->setValue(settings.indentWidth);
	editForm->addRow(QStringLiteral("自动缩进宽度："), m_indentWidth);
	m_tabConversion = new QComboBox(editPage);
	m_tabConversion->addItem(QStringLiteral("不转换"), QStringLiteral("none"));
	m_tabConversion->addItem(QStringLiteral("保存时转空格"), QStringLiteral("save"));
	m_tabConversion->addItem(QStringLiteral("输入时实时转空格"), QStringLiteral("realtime"));
	{
		const int index = m_tabConversion->findData(settings.tabConversion);
		m_tabConversion->setCurrentIndex(index < 0 ? 0 : index);
	}
	m_tabConversion->setToolTip(QStringLiteral(
		"保存时：写入文件前把 Tab 展开为空格；输入时：Tab 键与自动缩进直接使用空格，"
		"不再插入 Tab 字符。"));
	editForm->addRow(QStringLiteral("Tab 转空格："), m_tabConversion);
	m_detachedClose = new QComboBox(editPage);
	m_detachedClose->setObjectName(QStringLiteral("settingsDetachedClose"));
	m_detachedClose->addItem(QStringLiteral("每次询问"), QStringLiteral("ask"));
	m_detachedClose->addItem(QStringLiteral("归位到主窗口标签栏"), QStringLiteral("dock"));
	m_detachedClose->addItem(QStringLiteral("关闭窗口里的标签"), QStringLiteral("close"));
	{
		const int index = m_detachedClose->findData(settings.detachedCloseBehavior);
		m_detachedClose->setCurrentIndex(index < 0 ? 0 : index);
	}
	m_detachedClose->setToolTip(QStringLiteral(
		"从标签栏拖出的独立编辑窗口在关闭时怎么处理：归位把标签送回主窗口；"
		"关闭则关掉其中的标签（未保存的仍会先询问）。选“每次询问”时，关闭前弹对话框，"
		"勾选“记住”后按所选执行。"));
	editForm->addRow(QStringLiteral("关闭独立窗口时："), m_detachedClose);
	const auto syncUseTabsEnabled = [this] {
		const bool realtime = m_tabConversion->currentData().toString()
			== QLatin1String("realtime");
		m_useTabs->setEnabled(!realtime);
		m_useTabs->setToolTip(realtime
			? QStringLiteral("实时转空格模式下忽略此选项") : QString());
	};
	connect(m_tabConversion, qOverload<int>(&QComboBox::currentIndexChanged),
		this, [syncUseTabsEnabled](int) { syncUseTabsEnabled(); });
	syncUseTabsEnabled();
	m_signalCycleTimeout = new QSpinBox(editPage);
	m_signalCycleTimeout->setRange(0, 60);
	m_signalCycleTimeout->setSuffix(QStringLiteral(" 秒"));
	m_signalCycleTimeout->setSpecialValueText(QStringLiteral("不超时"));
	m_signalCycleTimeout->setValue(settings.signalCycleTimeoutSeconds);
	m_signalCycleTimeout->setToolTip(QStringLiteral(
		"在大纲中连续点击同一信号时，超过该时间自动回到定义；0 表示不自动重置。"
		"按 ESC 或点击大纲之外也会立即退出循环。"));
	editForm->addRow(QStringLiteral("信号循环超时："), m_signalCycleTimeout);
	m_tracePopupLayout = new QComboBox(editPage);
	m_tracePopupLayout->setObjectName(QStringLiteral("settingsTracePopupLayout"));
	m_tracePopupLayout->addItem(QStringLiteral("弹出位置菜单"), QStringLiteral("submenu"));
	m_tracePopupLayout->addItem(QStringLiteral("纵向追踪树（默认）"), QStringLiteral("tree"));
	m_tracePopupLayout->setCurrentIndex(
		settings.tracePopupLayout == QLatin1String("tree") ? 1 : 0);
	m_tracePopupLayout->setToolTip(QStringLiteral(
		"弹出位置菜单：横向子菜单，每个“继续追踪”向右开；"
		"纵向追踪树（默认）：从上到下列出全部位置，可用 F2 固定、滚动查看。"));
	editForm->addRow(QStringLiteral("位置菜单布局："), m_tracePopupLayout);

	// 布局引擎/风格已移到模块图右侧栏（含“保存为默认”），这里只保留标题位置。
	m_diagramTitlePosition = new QComboBox(editPage);
	m_diagramTitlePosition->setObjectName(QStringLiteral("settingsDiagramTitlePosition"));
	m_diagramTitlePosition->addItem(QStringLiteral("模块上方（默认）"), QStringLiteral("top"));
	m_diagramTitlePosition->addItem(QStringLiteral("模块下方"), QStringLiteral("bottom"));
	m_diagramTitlePosition->setCurrentIndex(
		settings.diagramTitlePosition == QLatin1String("bottom") ? 1 : 0);
	m_diagramTitlePosition->setToolTip(QStringLiteral(
		"模块图标题在块外时的位置。上方：标题带在块顶向上 24px；下方：在块底向下 24px。"
		"标题内置由模块图“布局”面板的复选框控制，此处不生效。"));
	editForm->addRow(QStringLiteral("模块图外部标题位置："), m_diagramTitlePosition);
	m_traceNumbering = new QComboBox(editPage);
	m_traceNumbering->setObjectName(QStringLiteral("settingsTraceNumbering"));
	m_traceNumbering->addItem(QStringLiteral("全局顺序（1, 2, 3…）"), QStringLiteral("global"));
	m_traceNumbering->addItem(QStringLiteral("按层级（1, 1.1, 2…）"), QStringLiteral("hierarchical"));
	m_traceNumbering->setCurrentIndex(
		settings.traceNumbering == QLatin1String("hierarchical") ? 1 : 0);
	m_traceNumbering->setToolTip(QStringLiteral(
		"纵向追踪树中圆点内的步骤编号；全局按展开先后，层级按实际分支深度（单子链路不加深）。"));
	editForm->addRow(QStringLiteral("追踪序号："), m_traceNumbering);
	m_traceTreeExpand = new QComboBox(editPage);
	m_traceTreeExpand->setObjectName(QStringLiteral("settingsTraceTreeExpand"));
	m_traceTreeExpand->addItem(QStringLiteral("只展开一层（默认）"), false);
	m_traceTreeExpand->addItem(QStringLiteral("全部展开"), true);
	m_traceTreeExpand->setCurrentIndex(settings.traceTreeExpandAll ? 1 : 0);
	m_traceTreeExpand->setToolTip(QStringLiteral(
		"纵向追踪树初始只显示根层时，点行首“＋”继续展开下一层；也可选择一次展开全部。"));
	editForm->addRow(QStringLiteral("追踪树初始展开："), m_traceTreeExpand);
	m_tracePopupWidth = new QSpinBox(editPage);
	m_tracePopupWidth->setObjectName(QStringLiteral("settingsTracePopupWidth"));
	m_tracePopupWidth->setRange(360, 3000);
	m_tracePopupWidth->setSingleStep(20);
	m_tracePopupWidth->setSuffix(QStringLiteral(" px"));
	m_tracePopupWidth->setValue(settings.tracePopupWidth);
	m_tracePopupWidth->setToolTip(QStringLiteral(
		"纵向追踪树未固定时的默认宽度；旧版固定 640 px，默认 864 px（宽 35%）。"
		"F2 固定后可拖右下角缩放，不受此值限制。"));
	editForm->addRow(QStringLiteral("追踪树弹窗宽度："), m_tracePopupWidth);
	const auto syncTraceNumbering = [this] {
		const bool tree = m_tracePopupLayout->currentData().toString()
			== QLatin1String("tree");
		m_traceNumbering->setEnabled(tree);
		m_traceTreeExpand->setEnabled(tree);
	};
	connect(m_tracePopupLayout, qOverload<int>(&QComboBox::currentIndexChanged), this,
		[syncTraceNumbering](int) { syncTraceNumbering(); });
	syncTraceNumbering();
	m_fileListConditionals = new QCheckBox(QStringLiteral("按宏选择文件列表条件分支"), editPage);
	m_fileListConditionals->setObjectName(QStringLiteral("settingsFileListConditionals"));
	m_fileListConditionals->setChecked(settings.fileListConditionals);
	m_fileListConditionals->setToolTip(QStringLiteral(
		".f/.lst 的 #ifdef/#ifndef/#else/#endif；宏来自项目 -define 和文件列表 +define+/-D。"
		"关闭时读取全部分支；应用后重新解析当前项目。"));
	editForm->addRow(QString(), m_fileListConditionals);
	m_conditionalCompilation = new QCheckBox(QStringLiteral("按项目宏评估条件编译"), editPage);
	m_conditionalCompilation->setObjectName(QStringLiteral("settingsConditionalCompilation"));
	m_conditionalCompilation->setChecked(settings.conditionalCompilation);
	m_conditionalCompilation->setToolTip(QStringLiteral(
		"按项目 -define/+define+ 与源码中的 `define/`undef 选择 `ifdef/`else 分支；"
		"只影响大纲、层次、追踪和提示，修改或保存源码的文本不受影响。"));
	editForm->addRow(QString(), m_conditionalCompilation);
	m_fastProjectAnalysis = new QCheckBox(QStringLiteral("解析加速（并行解析，UVM 索引后台构建）"), editPage);
	m_fastProjectAnalysis->setObjectName(QStringLiteral("settingsFastProjectAnalysis"));
	m_fastProjectAnalysis->setChecked(settings.fastProjectAnalysis);
	m_fastProjectAnalysis->setToolTip(QStringLiteral(
		"项目索引的文档结构按文件并行解析（预处理按 .f 顺序串行，保证跨文件宏向后传播），打开项目时先出模块层次、UVM 索引在后台补齐；"
		"解析完成后状态栏与通知中心给出耗时、内存与 CPU 占用。关闭则逐文件串行解析且 UVM 同步构建。"
		"改动在下次打开项目或点「刷新」时生效。"));
	editForm->addRow(QString(), m_fastProjectAnalysis);
	m_reusePreprocessShadow = new QCheckBox(QStringLiteral("UVM 复用预处理影子（省一遍预处理）"), editPage);
	m_reusePreprocessShadow->setObjectName(QStringLiteral("settingsReusePreprocessShadow"));
	m_reusePreprocessShadow->setChecked(settings.reusePreprocessShadow);
	m_reusePreprocessShadow->setToolTip(QStringLiteral(
		"UVM 索引直接复用项目索引算出的条件编译影子，跳过第二遍读文件/预处理；"
		"影子只保留到 UVM 索引完成（几秒），随后释放。预处理告警已在项目提示里，"
		"UVM 诊断不再重复。与「解析加速」独立，改动在下次打开项目或点「刷新」时生效。"));
	editForm->addRow(QString(), m_reusePreprocessShadow);
	m_sharedAnalysisCache = new QCheckBox(QStringLiteral("分析结果复用与按需任务（实验）"), editPage);
	m_sharedAnalysisCache->setObjectName(QStringLiteral("settingsSharedAnalysisCache"));
	m_sharedAnalysisCache->setChecked(settings.sharedAnalysisCache);
	m_sharedAnalysisCache->setToolTip(QStringLiteral(
		"默认关闭。开启后，大纲、语义标记与代码地图共用当前版本的分析结果；信号追踪复用未修改的工程索引，"
		"并缓存近期查看的文件。项目任务只在任务面板可见或点「刷新」时全量扫描，当前文件仍随编辑更新。"
		"改动立即生效；关闭后恢复原来的逐次解析与启动扫描。"));
	editForm->addRow(QString(), m_sharedAnalysisCache);
	m_changeHistoryMargin = new QCheckBox(QStringLiteral("改动脉条（行号左侧显示修改状态）"), editPage);
	m_changeHistoryMargin->setObjectName(QStringLiteral("settingsChangeHistoryMargin"));
	m_changeHistoryMargin->setChecked(settings.changeHistoryMargin);
	m_changeHistoryMargin->setToolTip(QStringLiteral(
		"编辑过的行在行号左侧显示细竖条：橙=与磁盘不同（含保存后回退旧版），绿=改过且已保存；"
		"完全恢复原样或未改动的行不显示。基于本次会话的撤销历史，重新打开文件后清空，"
		"不写入任何文件。修改本设置只对当前没有撤销/重做记录的文档立即生效，其余文档重开后生效。"));
	editForm->addRow(QString(), m_changeHistoryMargin);
	m_dimInactiveBranches = new QCheckBox(QStringLiteral("淡显未启用分支并标注条件结果"), editPage);
	m_dimInactiveBranches->setObjectName(QStringLiteral("settingsDimInactiveBranches"));
	m_dimInactiveBranches->setChecked(settings.dimInactiveBranches);
	m_dimInactiveBranches->setToolTip(QStringLiteral(
		"用半透明遮罩压暗未启用分支，并在 `ifdef/`else 行显示已定义/未启用提示。"));
	editForm->addRow(QString(), m_dimInactiveBranches);
	const auto syncConditionalEnabled = [this] {
		const bool enabled = m_conditionalCompilation->isChecked();
		m_dimInactiveBranches->setEnabled(enabled);
		m_dimInactiveBranches->setToolTip(enabled
			? QStringLiteral("用半透明遮罩压暗未启用分支，并在 `ifdef/`else 行显示已定义/未启用提示。")
			: QStringLiteral("条件编译关闭时不评估分支，也不淡显"));
	};
	connect(m_conditionalCompilation, &QCheckBox::toggled, this,
		[this, syncConditionalEnabled](bool) { syncConditionalEnabled(); });
	syncConditionalEnabled();
	tabs->addTab(editPage, QStringLiteral("编辑"));

	// ---- 显示 ----
	auto *viewPage = new QWidget(this);
	auto *viewForm = new QFormLayout(viewPage);
	m_theme = new QComboBox(viewPage);
	for (const Theme &theme : themes())
		m_theme->addItem(theme.title, theme.id);
	const int themeIndex = m_theme->findData(settings.theme);
	m_theme->setCurrentIndex(themeIndex < 0 ? 0 : themeIndex);
	viewForm->addRow(QStringLiteral("主题："), m_theme);
	m_autoCheckUpdates = new QCheckBox("启动时检查 GitHub 正式版更新（需联网）", viewPage);
	m_autoCheckUpdates->setObjectName("autoCheckUpdates");
	m_autoCheckUpdates->setChecked(settings.autoCheckUpdates);
	viewForm->addRow(m_autoCheckUpdates);
	m_lineNumbers = new QCheckBox(QStringLiteral("显示行号"), viewPage);
	m_lineNumbers->setChecked(settings.showLineNumbers);
	viewForm->addRow(QString(), m_lineNumbers);
	m_currentLine = new QCheckBox(QStringLiteral("高亮当前行"), viewPage);
	m_currentLine->setChecked(settings.highlightCurrentLine);
	viewForm->addRow(QString(), m_currentLine);
	m_whitespace = new QCheckBox(QStringLiteral("显示空白字符"), viewPage);
	m_whitespace->setChecked(settings.showWhitespace);
	viewForm->addRow(QString(), m_whitespace);
	m_indentGuides = new QCheckBox(QStringLiteral("显示缩进参考线"), viewPage);
	m_indentGuides->setChecked(settings.showIndentGuides);
	viewForm->addRow(QString(), m_indentGuides);
	m_fileTreeHistoryLimit = new QSpinBox(viewPage);
	m_fileTreeHistoryLimit->setObjectName(QStringLiteral("settingsFileTreeHistoryLimit"));
	m_fileTreeHistoryLimit->setRange(1, 500);
	m_fileTreeHistoryLimit->setSuffix(QStringLiteral(" 条"));
	m_fileTreeHistoryLimit->setValue(settings.fileTreeHistoryLimit);
	m_fileTreeHistoryLimit->setToolTip(QStringLiteral("文件树前进/后退最多保留的位置数（默认 50）"));
	viewForm->addRow(QStringLiteral("文件树历史："), m_fileTreeHistoryLimit);
	m_notificationMaxCount = new QSpinBox(viewPage);
	m_notificationMaxCount->setObjectName(QStringLiteral("settingsNotificationMaxCount"));
	m_notificationMaxCount->setRange(1, 200);
	m_notificationMaxCount->setSuffix(QStringLiteral(" 条"));
	m_notificationMaxCount->setValue(settings.notificationMaxCount);
	m_notificationMaxCount->setToolTip(QStringLiteral("通知中心最多保留的条数（默认 36）"));
	viewForm->addRow(QStringLiteral("通知保留条数："), m_notificationMaxCount);
	m_notificationMaxAgeDays = new QSpinBox(viewPage);
	m_notificationMaxAgeDays->setObjectName(QStringLiteral("settingsNotificationMaxAgeDays"));
	m_notificationMaxAgeDays->setRange(1, 365);
	m_notificationMaxAgeDays->setSuffix(QStringLiteral(" 天"));
	m_notificationMaxAgeDays->setValue(settings.notificationMaxAgeDays);
	m_notificationMaxAgeDays->setToolTip(QStringLiteral("通知中心最久保留天数（默认 3）"));
	viewForm->addRow(QStringLiteral("通知保留天数："), m_notificationMaxAgeDays);
	tabs->addTab(viewPage, QStringLiteral("显示"));

	// ---- 输入 ----
	auto *inputScroll = new QScrollArea(this);
	inputScroll->setWidgetResizable(true);
	inputScroll->setFrameShape(QFrame::NoFrame);
	auto *inputPage = new QWidget;
	auto *inputForm = new QFormLayout(inputPage);
	inputForm->setRowWrapPolicy(QFormLayout::WrapLongRows);
	m_candidateTheme = new QComboBox(inputPage);
	for (const CandidateTheme &theme : candidateThemes())
		m_candidateTheme->addItem(candidateSwatch(theme.colors), theme.title, theme.id);
	const int candidateIndex = m_candidateTheme->findData(settings.candidateTheme);
	m_candidateTheme->setCurrentIndex(candidateIndex < 0 ? 0 : candidateIndex);
	m_candidateTheme->setToolTip(QStringLiteral("内置拼音候选框的背景与文字配色"));
	inputForm->addRow(QStringLiteral("候选框主题："), m_candidateTheme);
	m_builtinPinyin = new QCheckBox(QStringLiteral("启动时启用内置拼音"), inputPage);
	m_builtinPinyin->setChecked(settings.builtinPinyin);
	inputForm->addRow(QString(), m_builtinPinyin);
	auto *inputHint = new QLabel(
		QStringLiteral("内置拼音开启时系统输入法让路；关闭时键盘交回系统输入法。"), inputPage);
	inputHint->setWordWrap(true);
	inputHint->setMinimumWidth(0);
	inputHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	inputForm->addRow(inputHint);
	m_pinyinLearning = new QCheckBox(QStringLiteral("启用本地学习"), inputPage);
	m_pinyinLearning->setObjectName(QStringLiteral("settingsPinyinLearning"));
	m_pinyinLearning->setChecked(settings.pinyinLearning);
	inputForm->addRow(QString(), m_pinyinLearning);
	m_pinyinFuzzy = new QCheckBox(QStringLiteral("启用模糊音（z/zh、c/ch、s/sh、n/l）"), inputPage);
	m_pinyinFuzzy->setObjectName(QStringLiteral("settingsPinyinFuzzy"));
	m_pinyinFuzzy->setChecked(settings.pinyinFuzzy);
	inputForm->addRow(QString(), m_pinyinFuzzy);
	auto *learningHint = new QLabel(QStringLiteral(
		"仅在本机记录已确认的中文词和使用次数，可随时清除。关闭后不再新增或计频，已有用户词仍可使用。\n"
		"模糊音默认关闭，只影响整词模糊匹配；开启后候选会标注“模糊”。"), inputPage);
	learningHint->setWordWrap(true);
	learningHint->setMinimumWidth(0);
	learningHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	inputForm->addRow(learningHint);
	m_managePinyinUsers = new QPushButton(QStringLiteral("管理用户词…"), inputPage);
	m_managePinyinUsers->setObjectName(QStringLiteral("settingsManagePinyinUsers"));
	m_managePinyinUsers->setEnabled(false);
	inputForm->addRow(QString(), m_managePinyinUsers);
	auto *manageHint = new QLabel(QStringLiteral(
		"管理窗口中的修改立即生效，不受此处“取消”或“恢复默认”影响。"), inputPage);
	manageHint->setWordWrap(true);
	manageHint->setMinimumWidth(0);
	manageHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	inputForm->addRow(manageHint);
	connect(m_managePinyinUsers, &QPushButton::clicked, this, [this] {
		if (!m_inputController || !m_inputController->engine()
			|| !m_inputController->engine()->userStore())
			return;
		PinyinUserDialog dialog(m_inputController->engine()->userStore(), this);
		dialog.exec();
	});
	auto *indexTitle = new QLabel(QStringLiteral("拼音索引"), inputPage);
	indexTitle->setObjectName(QStringLiteral("settingsPinyinIndexTitle"));
	QFont indexTitleFont = indexTitle->font();
	indexTitleFont.setBold(true);
	indexTitle->setFont(indexTitleFont);
	inputForm->addRow(indexTitle);
	m_pinyinIndexStatus = new QLabel(inputPage);
	m_pinyinIndexStatus->setObjectName(QStringLiteral("settingsPinyinIndexStatus"));
	m_pinyinIndexStatus->setWordWrap(true);
	m_pinyinIndexStatus->setMinimumWidth(0);
	m_pinyinIndexStatus->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	m_pinyinIndexStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
	inputForm->addRow(m_pinyinIndexStatus);
	auto *indexButtons = new QHBoxLayout;
	indexButtons->setSpacing(6);
	m_pinyinIndexGenerate = new QPushButton(QStringLiteral("生成"), inputPage);
	m_pinyinIndexRegenerate = new QPushButton(QStringLiteral("重新生成"), inputPage);
	m_pinyinIndexRemove = new QPushButton(QStringLiteral("删除"), inputPage);
	m_pinyinIndexGenerate->setObjectName(QStringLiteral("settingsPinyinIndexGenerate"));
	m_pinyinIndexRegenerate->setObjectName(QStringLiteral("settingsPinyinIndexRegenerate"));
	m_pinyinIndexRemove->setObjectName(QStringLiteral("settingsPinyinIndexRemove"));
	indexButtons->addWidget(m_pinyinIndexGenerate);
	indexButtons->addWidget(m_pinyinIndexRegenerate);
	indexButtons->addWidget(m_pinyinIndexRemove);
	indexButtons->addStretch();
	inputForm->addRow(indexButtons);
	m_pinyinIndexHint = new QLabel(inputPage);
	m_pinyinIndexHint->setObjectName(QStringLiteral("settingsPinyinIndexHint"));
	m_pinyinIndexHint->setWordWrap(true);
	m_pinyinIndexHint->setMinimumWidth(0);
	m_pinyinIndexHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	inputForm->addRow(m_pinyinIndexHint);
	connect(m_pinyinIndexGenerate, &QPushButton::clicked, this, [this] {
		generatePinyinIndex(false);
	});
	connect(m_pinyinIndexRegenerate, &QPushButton::clicked, this, [this] {
		generatePinyinIndex(true);
	});
	connect(m_pinyinIndexRemove, &QPushButton::clicked, this, &SettingsDialog::removePinyinIndex);
	refreshPinyinIndex();
	inputScroll->setWidget(inputPage);
	tabs->addTab(inputScroll, QStringLiteral("输入"));

	// ---- 语言后缀映射 ----
	auto *languagePage = new QWidget(this);
	auto *languageLayout = new QVBoxLayout(languagePage);
	auto *languageHint = new QLabel(QStringLiteral(
		"文件图标按最后一个后缀识别语言。可添加自定义后缀（如 .myv）；"
		"没有后缀的文件可在“视图 → 语言模式”中临时选择，仅对当前标签有效。"), languagePage);
	languageHint->setWordWrap(true);
	languageHint->setMinimumWidth(0);
	languageHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	languageLayout->addWidget(languageHint);
	m_languageTable = new QTableWidget(languagePage);
	m_languageTable->setObjectName(QStringLiteral("settingsLanguageTable"));
	m_languageTable->setColumnCount(2);
	m_languageTable->setHorizontalHeaderLabels({QStringLiteral("后缀"), QStringLiteral("语言")});
	m_languageTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	m_languageTable->horizontalHeader()->setStretchLastSection(true);
	m_languageTable->verticalHeader()->setVisible(false);
	m_languageTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_languageTable->setSelectionMode(QAbstractItemView::SingleSelection);
	languageLayout->addWidget(m_languageTable, 1);
	auto *languageButtons = new QHBoxLayout;
	auto *addSuffix = new QPushButton(QStringLiteral("添加后缀"), languagePage);
	auto *removeSuffix = new QPushButton(QStringLiteral("删除选中"), languagePage);
	auto *resetSuffix = new QPushButton(QStringLiteral("恢复默认映射"), languagePage);
	languageButtons->addWidget(addSuffix);
	languageButtons->addWidget(removeSuffix);
	languageButtons->addStretch();
	languageButtons->addWidget(resetSuffix);
	languageLayout->addLayout(languageButtons);
	connect(addSuffix, &QPushButton::clicked, this, [this] {
		addLanguageRow(QString(), QStringLiteral("systemverilog"));
		const int row = m_languageTable->rowCount() - 1;
		m_languageTable->editItem(m_languageTable->item(row, 0));
	});
	connect(removeSuffix, &QPushButton::clicked, this, [this] {
		const int row = m_languageTable->currentRow();
		if (row >= 0)
			m_languageTable->removeRow(row);
	});
	connect(resetSuffix, &QPushButton::clicked, this, [this] {
		reloadLanguageTable(lang::defaultSuffixMap());
	});
	reloadLanguageTable(settings.languageSuffixes.isEmpty()
		? lang::defaultSuffixMap() : settings.languageSuffixes);
	tabs->addTab(languagePage, QStringLiteral("语言"));

	// ---- 任务标签 ----
	auto *taskPage = new QWidget(this);
	auto *taskLayout = new QVBoxLayout(taskPage);
	auto *taskHint = new QLabel(QStringLiteral(
		"任务窗口扫描源码注释中的这些标签（大小写不敏感）。优先级用于排序："
		"高优先级条目左侧显示红色叹号。标签名只能包含字母、数字和下划线。"), taskPage);
	taskHint->setWordWrap(true);
	taskHint->setMinimumWidth(0);
	taskHint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	taskLayout->addWidget(taskHint);
	m_taskTable = new QTableWidget(taskPage);
	m_taskTable->setObjectName(QStringLiteral("settingsTaskTable"));
	m_taskTable->setColumnCount(2);
	m_taskTable->setHorizontalHeaderLabels({QStringLiteral("标签"), QStringLiteral("优先级")});
	m_taskTable->horizontalHeader()->setStretchLastSection(true);
	m_taskTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
	m_taskTable->verticalHeader()->setVisible(false);
	m_taskTable->setSelectionBehavior(QAbstractItemView::SelectRows);
	taskLayout->addWidget(m_taskTable, 1);
	auto *taskButtons = new QHBoxLayout;
	auto *addTask = new QPushButton(QStringLiteral("添加标签"), taskPage);
	auto *removeTask = new QPushButton(QStringLiteral("删除选中"), taskPage);
	auto *resetTasks = new QPushButton(QStringLiteral("恢复默认"), taskPage);
	taskButtons->addWidget(addTask);
	taskButtons->addWidget(removeTask);
	taskButtons->addWidget(resetTasks);
	taskButtons->addStretch();
	taskLayout->addLayout(taskButtons);
	connect(addTask, &QPushButton::clicked, this, [this] {
		TaskTag tag;
		tag.name = QStringLiteral("TODO");
		tag.priority = TaskPriority::Medium;
		addTaskRow(tag);
		const int row = m_taskTable->rowCount() - 1;
		m_taskTable->editItem(m_taskTable->item(row, 0));
	});
	connect(removeTask, &QPushButton::clicked, this, [this] {
		const int row = m_taskTable->currentRow();
		if (row >= 0)
			m_taskTable->removeRow(row);
	});
	connect(resetTasks, &QPushButton::clicked, this, [this] {
		reloadTaskTable(defaultTaskTags());
	});
	reloadTaskTable(settings.taskTags);
	tabs->addTab(taskPage, QStringLiteral("任务"));

	// ---- Perforce ----
	auto *p4Page = new QWidget(this);
	auto *p4Layout = new QVBoxLayout(p4Page);
	auto *p4Hint = new QLabel(QStringLiteral(
		"按路径前缀匹配 Perforce client（最长前缀优先，空前缀作为兜底）。"
		"添加映射时会带入环境中的 P4CLIENT/P4PORT/P4USER（P4USER 缺省用登录用户名），"
		"并尝试用 p4 info 读取 client root 作为路径前缀。P4PASSWD 只随进程环境传给 p4，"
		"本程序不读取也不保存密码。"), p4Page);
	p4Hint->setWordWrap(true);
	p4Hint->setMinimumWidth(0);
	p4Hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	p4Layout->addWidget(p4Hint);
	m_p4Table = new QTableWidget(p4Page);
	m_p4Table->setObjectName(QStringLiteral("settingsP4Table"));
	m_p4Table->setColumnCount(4);
	m_p4Table->setHorizontalHeaderLabels({QStringLiteral("路径前缀"), QStringLiteral("P4CLIENT"),
		QStringLiteral("P4PORT（可空）"), QStringLiteral("P4USER（可空）")});
	// 各列独立拖动：Stretch/最后列拉伸会让调整一列时其他列跟着变。
	QHeaderView *p4Header = m_p4Table->horizontalHeader();
	p4Header->setStretchLastSection(false);
	p4Header->setSectionResizeMode(QHeaderView::Interactive);
	p4Header->setMinimumSectionSize(60);
	m_p4Table->setColumnWidth(0, 200);
	m_p4Table->setColumnWidth(1, 110);
	m_p4Table->setColumnWidth(2, 130);
	m_p4Table->setColumnWidth(3, 120);
	m_p4Table->verticalHeader()->setVisible(false);
	m_p4Table->setSelectionBehavior(QAbstractItemView::SelectRows);
	p4Layout->addWidget(m_p4Table, 1);
	auto *p4Buttons = new QHBoxLayout;
	auto *addP4 = new QPushButton(QStringLiteral("添加映射"), p4Page);
	addP4->setObjectName(QStringLiteral("addP4Mapping"));
	auto *removeP4 = new QPushButton(QStringLiteral("删除选中"), p4Page);
	p4Buttons->addWidget(addP4);
	p4Buttons->addWidget(removeP4);
	p4Buttons->addStretch();
	p4Layout->addLayout(p4Buttons);
	m_p4Badges = new QCheckBox(QStringLiteral("在文件树图标右上角显示 Perforce 状态点缀"), p4Page);
	m_p4Badges->setChecked(settings.p4ShowBadges);
	p4Layout->addWidget(m_p4Badges);
	connect(addP4, &QPushButton::clicked, this, [this, settings] {
		P4Client client = p4::clientFromEnvironment(settings.workspaceRoot);
		if (!client.client.isEmpty()) {
			// p4 不可用/服务器不可达时立即返回，最多等 1.5 秒，路径前缀保留工作目录。
			QApplication::setOverrideCursor(Qt::WaitCursor);
			const p4::ClientRootResult root = p4::clientRoot(client, 1500);
			QApplication::restoreOverrideCursor();
			if (root.ok && !root.root.isEmpty())
				client.pathPrefix = root.root;
		}
		addP4Row(client);
		const int row = m_p4Table->rowCount() - 1;
		m_p4Table->editItem(m_p4Table->item(row, 0));
	});
	connect(removeP4, &QPushButton::clicked, this, [this] {
		const int row = m_p4Table->currentRow();
		if (row >= 0)
			m_p4Table->removeRow(row);
	});
	for (const P4Client &client : settings.p4Clients)
		addP4Row(client);
	const int p4Tab = tabs->addTab(p4Page, QStringLiteral("P4"));
	tabs->setTabToolTip(p4Tab, QStringLiteral("Perforce"));

	// ---- 外部工具 ----
	auto *toolsPage = new QWidget;
	auto *toolsLayout = new QVBoxLayout(toolsPage);
	auto *toolsForm = new QFormLayout;
	const auto addStatus = [&](QLabel **status) {
		auto *label = new QLabel(toolsPage);
		label->setWordWrap(true);
		label->setForegroundRole(QPalette::PlaceholderText);
		toolsForm->addRow(QString(), label);
		*status = label;
	};
	const auto addPathRow = [&](const QString &label, const QString &objectName,
		const QString &value, const QString &placeholder) {
		auto *row = new QHBoxLayout;
		auto *edit = new QLineEdit(toolsPage);
		edit->setObjectName(objectName);
		edit->setPlaceholderText(placeholder);
		edit->setText(value);
		auto *browse = new QPushButton(QStringLiteral("浏览…"), toolsPage);
		row->addWidget(edit, 1);
		row->addWidget(browse);
		toolsForm->addRow(label, row);
		connect(browse, &QPushButton::clicked, this, [this, edit] {
			const QFileInfo current(edit->text().trimmed());
			QString start = current.absolutePath();
			if (start.isEmpty() || !QFileInfo(start).isDir())
				start = QStringLiteral("/usr/bin");
			const QString path = QFileDialog::getOpenFileName(this,
				QStringLiteral("选择可执行文件"), start);
			if (!path.isEmpty())
				edit->setText(path);
		});
		return edit;
	};
	const auto updateStatus = [](QLineEdit *edit, QLabel *label, const QString &envName,
		const QString &programName, const QString &emptyText) {
		const QString env = qEnvironmentVariable(envName.toUtf8().constData()).trimmed();
		if (!env.isEmpty()) {
			label->setText(QStringLiteral("环境变量 %1 覆盖：%2").arg(envName, env));
			return;
		}
		const QString configured = edit->text().trimmed();
		if (!configured.isEmpty()) {
			const QFileInfo info(configured);
			label->setText(info.isFile() && info.isExecutable()
				? QStringLiteral("使用：%1").arg(info.absoluteFilePath())
				: QStringLiteral("不可执行：%1").arg(configured));
			return;
		}
		if (programName.isEmpty()) {
			label->setText(emptyText);
			return;
		}
		const QString found = QStandardPaths::findExecutable(programName);
		label->setText(found.isEmpty() ? emptyText
			: QStringLiteral("自动找到：%1").arg(found));
	};

	m_externalGvim = addPathRow(QStringLiteral("gvim 路径："),
		QStringLiteral("externalGvimEdit"), settings.externalGvim,
		QStringLiteral("留空自动查找 gvim"));
	QLabel *gvimStatus = nullptr;
	addStatus(&gvimStatus);
	m_externalTerminal = addPathRow(QStringLiteral("终端程序："),
		QStringLiteral("externalTerminalEdit"), settings.externalTerminal,
		QStringLiteral("留空按桌面自动选择"));
	QLabel *terminalStatus = nullptr;
	addStatus(&terminalStatus);
	m_p4Program = addPathRow(QStringLiteral("p4 可执行文件："),
		QStringLiteral("p4ProgramEdit"), settings.p4Program,
		QStringLiteral("留空使用 PATH 中的 p4"));
	QLabel *p4Status = nullptr;
	addStatus(&p4Status);
	m_fallbackToTerminalVim = new QCheckBox(
		QStringLiteral("找不到 gvim 时用终端 nvim/vim 打开"), toolsPage);
	m_fallbackToTerminalVim->setObjectName(QStringLiteral("fallbackToTerminalVim"));
	m_fallbackToTerminalVim->setChecked(settings.fallbackToTerminalVim);
	toolsLayout->addLayout(toolsForm);
	toolsLayout->addWidget(m_fallbackToTerminalVim);
	auto *toolsHint = new QLabel(QStringLiteral(
		"留空的路径按 PATH/当前桌面自动查找；环境变量 SVEDIT_GVIM、SVEDIT_TERMINAL、"
		"SVEDIT_P4 优先于本页设置。内嵌终端的默认 shell 在日志页 ⚙ 里设置。"), toolsPage);
	toolsHint->setWordWrap(true);
	toolsHint->setForegroundRole(QPalette::PlaceholderText);
	toolsLayout->addWidget(toolsHint);
	toolsLayout->addStretch(1);
	const auto refreshGvim = [=] {
		updateStatus(m_externalGvim, gvimStatus, QStringLiteral("SVEDIT_GVIM"),
			QStringLiteral("gvim"), QStringLiteral("未在 PATH 中找到 gvim"));
	};
	const auto refreshTerminal = [=] {
		updateStatus(m_externalTerminal, terminalStatus,
			QStringLiteral("SVEDIT_TERMINAL"), QString(), QStringLiteral(
				"留空：按当前桌面自动选择终端"));
	};
	const auto refreshP4 = [=] {
		updateStatus(m_p4Program, p4Status, QStringLiteral("SVEDIT_P4"),
			QStringLiteral("p4"), QStringLiteral("未在 PATH 中找到 p4"));
	};
	connect(m_externalGvim, &QLineEdit::textChanged, this, [refreshGvim](const QString &) {
		refreshGvim();
	});
	connect(m_externalTerminal, &QLineEdit::textChanged, this,
		[refreshTerminal](const QString &) { refreshTerminal(); });
	connect(m_p4Program, &QLineEdit::textChanged, this,
		[refreshP4](const QString &) { refreshP4(); });
	refreshGvim();
	refreshTerminal();
	refreshP4();
	const int toolsTab = tabs->addTab(toolsPage, QStringLiteral("外部工具"));
	tabs->setTabToolTip(toolsTab,
		QStringLiteral("gvim/终端/p4 路径；环境变量优先于本页设置"));

	// ---- Lint 工具 ----
	buildTemplateTab(tabs, settings);
	buildLintTab(tabs, settings);

	// ---- 快捷键 ----
	m_shortcutTable = new QTableWidget(shortcuts.size(), 2, this);
	m_shortcutTable->setHorizontalHeaderLabels(
		{QStringLiteral("功能"), QStringLiteral("快捷键")});
	m_shortcutTable->verticalHeader()->setVisible(false);
	m_shortcutTable->setSelectionMode(QAbstractItemView::NoSelection);
	m_shortcutTable->horizontalHeader()->setStretchLastSection(true);
	for (int row = 0; row < shortcuts.size(); ++row) {
		const ShortcutEntry &entry = shortcuts.at(row);
		auto *name = new QTableWidgetItem(entry.title);
		name->setFlags(Qt::ItemIsEnabled);
		m_shortcutTable->setItem(row, 0, name);

		auto *editor = new QKeySequenceEdit(m_shortcutTable);
		const QString configured = settings.shortcuts.value(entry.id);
		editor->setKeySequence(QKeySequence(configured.isEmpty() ? entry.defaultSequence : configured));
		m_shortcutTable->setCellWidget(row, 1, editor);
	}
	tabs->addTab(m_shortcutTable, QStringLiteral("快捷键"));

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("确定"));
	buttons->button(QDialogButtonBox::Cancel)->setText(QStringLiteral("取消"));
	QPushButton *reset = buttons->addButton(QStringLiteral("恢复默认"), QDialogButtonBox::ResetRole);
	layout->addWidget(buttons);
	connect(reset, &QPushButton::clicked, this, &SettingsDialog::resetToDefaults);
	connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

	// 按当前界面字号实际渲染出的标签栏/字体页高度调整默认尺寸；屏幕放不下时
	// 由字体页的滚动区承接，不把说明文字裁掉。
	layout->activate();
	const int maxWidth = qMax(480, available.width() - 80);
	const int maxHeight = qMax(420, available.height() - 80);
	const int desiredWidth = qMax(preferredWidth, tabs->tabBar()->sizeHint().width() + 48);
	const int desiredHeight = qMax(preferredHeight, 640);
	resize(qMin(desiredWidth, maxWidth), qMin(desiredHeight, maxHeight));
}

void SettingsDialog::refreshPinyinIndex() {
	m_pinyinIndexState = PinyinIndexMaintenance::inspect(ResourcePaths::pinyinDictionaryFile(),
		ResourcePaths::pinyinIndexGeneratorFile(), ResourcePaths::pinyinIndexFile());
	const bool running = m_pinyinIndexMaintenance->isRunning();
	const bool writable = m_pinyinIndexState.directoryWritable;
	const bool hasIndex = m_pinyinIndexState.status == PinyinIndexMaintenance::Status::Valid
		|| m_pinyinIndexState.status == PinyinIndexMaintenance::Status::Corrupt;
	const bool generatorAvailable = QFileInfo(m_pinyinIndexState.generatorPath).isExecutable();
	QString status;
	switch (m_pinyinIndexState.status) {
	case PinyinIndexMaintenance::Status::Valid:
		status = QStringLiteral("已生成：索引与当前基础词库匹配。"); break;
	case PinyinIndexMaintenance::Status::Missing:
		status = QStringLiteral("缺失：尚未生成索引，首次开启拼音会直接从词库重建。"); break;
	case PinyinIndexMaintenance::Status::Corrupt:
		status = QStringLiteral("损坏或过期：%1").arg(m_pinyinIndexState.detail); break;
	case PinyinIndexMaintenance::Status::GeneratorMissing:
		status = QStringLiteral("生成器缺失或不可执行：%1").arg(m_pinyinIndexState.detail); break;
	case PinyinIndexMaintenance::Status::SourceMissing:
		status = QStringLiteral("基础词库缺失：%1").arg(m_pinyinIndexState.detail); break;
	}
	if (!writable)
		status += QStringLiteral(" 索引目录不可写，请联系管理员。");
	if (running)
		status = QStringLiteral("正在生成索引，可取消；完成前原索引保持不变。");
	m_pinyinIndexStatus->setText(status);
	m_pinyinIndexStatus->setToolTip(m_pinyinIndexState.indexPath + QLatin1Char('\n')
		+ m_pinyinIndexState.generatorPath);
	QString hint = QStringLiteral("只处理基础词库的 .index，不修改词库或用户词。"
		"操作只影响后续启动，当前进程继续使用内存中的索引。");
	if (m_pinyinIndexRestartNotice && !running)
		hint = QStringLiteral("索引已更新，重启后生效。") + hint;
	m_pinyinIndexHint->setText(hint);
	m_pinyinIndexGenerate->setEnabled(!running && writable && generatorAvailable
		&& (m_pinyinIndexState.status == PinyinIndexMaintenance::Status::Missing
			|| m_pinyinIndexState.status == PinyinIndexMaintenance::Status::Corrupt));
	m_pinyinIndexRegenerate->setEnabled(!running && writable && generatorAvailable
		&& m_pinyinIndexState.status != PinyinIndexMaintenance::Status::SourceMissing);
	m_pinyinIndexRemove->setEnabled(!running && writable && hasIndex);
}

void SettingsDialog::generatePinyinIndex(bool regenerate) {
	refreshPinyinIndex();
	m_pinyinIndexReplaceRequested = regenerate;
	QString error;
	if (!m_pinyinIndexMaintenance->startGenerate(m_pinyinIndexState, &error)) {
		QMessageBox::warning(this, QStringLiteral("拼音索引"), error);
		return;
	}
}

void SettingsDialog::removePinyinIndex() {
	if (QMessageBox::question(this, QStringLiteral("删除拼音索引"),
		QStringLiteral("只删除 .index，不修改基础词库或用户词。\n"
			"当前进程继续使用内存中的索引，重启后生效。确定删除？"))
		!= QMessageBox::Yes)
		return;
	QString error;
	if (!PinyinIndexMaintenance::removeIndex(m_pinyinIndexState, &error)) {
		QMessageBox::warning(this, QStringLiteral("删除拼音索引"), error);
	} else {
		m_pinyinIndexRestartNotice = true;
	}
	refreshPinyinIndex();
}

void SettingsDialog::finishPinyinIndexOperation(bool success, const QString &message) {
	if (m_pinyinIndexProgress) {
		m_pinyinIndexProgress->close();
		m_pinyinIndexProgress->deleteLater();
		m_pinyinIndexProgress = nullptr;
	}
	if (success)
		m_pinyinIndexRestartNotice = true;
	refreshPinyinIndex();
	if (success) {
		QMessageBox::information(this, QStringLiteral("拼音索引"),
			QStringLiteral("索引已生成，重启后生效。"));
	} else if (!message.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("拼音索引"), message);
	}
}

AppSettings SettingsDialog::settings() const {
	return m_settings;
}

AppSettings SettingsDialog::collect() {
	AppSettings result = m_settings;
	result.fontFamily = m_fontCombo->currentData().toString();
	result.pointSize = m_pointSize->value();
	result.uiPointSize = m_uiPointSize->value();
	result.panelPointSize = m_panelPointSize->value();
	result.signalCycleTimeoutSeconds = m_signalCycleTimeout->value();
	result.fileTreeHistoryLimit = m_fileTreeHistoryLimit->value();
	result.notificationMaxCount = m_notificationMaxCount->value();
	result.notificationMaxAgeDays = m_notificationMaxAgeDays->value();
	result.tabConversion = m_tabConversion->currentData().toString();
	result.detachedCloseBehavior = m_detachedClose->currentData().toString();
	result.lineSpacing = m_lineSpacing->value();
	result.useTabs = m_useTabs->isChecked();
	result.tabWidth = m_tabWidth->value();
	result.indentWidth = m_indentWidth->value();
	result.showLineNumbers = m_lineNumbers->isChecked();
	result.highlightCurrentLine = m_currentLine->isChecked();
	result.showWhitespace = m_whitespace->isChecked();
	result.showIndentGuides = m_indentGuides->isChecked();
	result.builtinPinyin = m_builtinPinyin->isChecked();
	result.pinyinLearning = m_pinyinLearning->isChecked();
	result.pinyinFuzzy = m_pinyinFuzzy->isChecked();
	result.tracePopupLayout = m_tracePopupLayout->currentData().toString();
	result.diagramTitlePosition = m_diagramTitlePosition->currentData().toString();
	result.traceNumbering = m_traceNumbering->currentData().toString();
	result.traceTreeExpandAll = m_traceTreeExpand->currentData().toBool();
	result.tracePopupWidth = m_tracePopupWidth->value();
	result.fileListConditionals = m_fileListConditionals->isChecked();
	result.conditionalCompilation = m_conditionalCompilation->isChecked();
	result.fastProjectAnalysis = m_fastProjectAnalysis->isChecked();
	result.reusePreprocessShadow = m_reusePreprocessShadow->isChecked();
	result.sharedAnalysisCache = m_sharedAnalysisCache->isChecked();
	result.changeHistoryMargin = m_changeHistoryMargin->isChecked();
	result.dimInactiveBranches = m_dimInactiveBranches->isChecked();
	result.autoCheckUpdates = m_autoCheckUpdates->isChecked();
	result.theme = m_theme->currentData().toString();
	result.candidateTheme = m_candidateTheme->currentData().toString();
	result.languageSuffixes = editedLanguageMap();
	if (result.languageSuffixes == lang::defaultSuffixMap())
		result.languageSuffixes.clear();
	result.p4Clients = editedP4Clients();
	result.p4ShowBadges = m_p4Badges->isChecked();
	result.externalGvim = m_externalGvim->text().trimmed();
	result.externalTerminal = m_externalTerminal->text().trimmed();
	result.p4Program = m_p4Program->text().trimmed();
	result.fallbackToTerminalVim = m_fallbackToTerminalVim->isChecked();
	result.taskTags = editedTaskTags();
	storeLintToolFields();
	result.lintTools = m_lintDrafts;
	result.hideBuiltinTemplatesOnDuplicate = m_templateHideBuiltin
		&& m_templateHideBuiltin->isChecked();

	result.shortcuts.clear();
	for (int row = 0; row < m_shortcuts.size(); ++row) {
		auto *editor = qobject_cast<QKeySequenceEdit *>(m_shortcutTable->cellWidget(row, 1));
		if (!editor)
			continue;
		const QString sequence = editor->keySequence().toString(QKeySequence::PortableText);
		if (!sequence.isEmpty() && sequence != m_shortcuts.at(row).defaultSequence)
			result.shortcuts.insert(m_shortcuts.at(row).id, sequence);
	}
	return result;
}

QStringList SettingsDialog::findConflicts(const AppSettings &settings,
	const QVector<ShortcutEntry> &shortcuts) {
	QMap<QString, QStringList> bySequence;
	for (const ShortcutEntry &entry : shortcuts) {
		const QString configured = settings.shortcuts.value(entry.id);
		const QString sequence = (configured.isEmpty() ? entry.defaultSequence : configured).trimmed();
		if (sequence.isEmpty())
			continue;
		bySequence[sequence] << entry.title;
	}

	QStringList conflicts;
	for (auto it = bySequence.constBegin(); it != bySequence.constEnd(); ++it) {
		if (it.value().size() > 1)
			conflicts << QStringLiteral("%1 同时绑定：%2").arg(it.key(), it.value().join(QStringLiteral("、")));
	}
	return conflicts;
}

void SettingsDialog::reloadLanguageTable(const QMap<QString, QString> &map) {
	m_languageTable->clearContents();
	m_languageTable->setRowCount(0);
	for (auto it = map.constBegin(); it != map.constEnd(); ++it)
		addLanguageRow(it.key(), it.value());
}

void SettingsDialog::addLanguageRow(const QString &suffix, const QString &key) {
	const int row = m_languageTable->rowCount();
	m_languageTable->insertRow(row);
	m_languageTable->setItem(row, 0, new QTableWidgetItem(suffix));
	m_languageTable->setCellWidget(row, 1, languageCombo(key));
}

QMap<QString, QString> SettingsDialog::editedLanguageMap() const {
	QMap<QString, QString> map;
	for (int row = 0; row < m_languageTable->rowCount(); ++row) {
		const QTableWidgetItem *item = m_languageTable->item(row, 0);
		const QString suffix = lang::normalizeSuffix(item ? item->text() : QString());
		auto *combo = qobject_cast<QComboBox *>(m_languageTable->cellWidget(row, 1));
		if (suffix.isEmpty() || !combo)
			continue;
		map.insert(suffix, combo->currentData().toString());
	}
	return map;
}

void SettingsDialog::reloadP4Table() {
	m_p4Table->clearContents();
	m_p4Table->setRowCount(0);
}

void SettingsDialog::addP4Row(const P4Client &client) {
	const int row = m_p4Table->rowCount();
	m_p4Table->insertRow(row);
	m_p4Table->setItem(row, 0, new QTableWidgetItem(client.pathPrefix));
	m_p4Table->setItem(row, 1, new QTableWidgetItem(client.client));
	m_p4Table->setItem(row, 2, new QTableWidgetItem(client.port));
	m_p4Table->setItem(row, 3, new QTableWidgetItem(client.user));
}

QVector<P4Client> SettingsDialog::editedP4Clients() const {
	QVector<P4Client> clients;
	for (int row = 0; row < m_p4Table->rowCount(); ++row) {
		P4Client client;
		client.pathPrefix = m_p4Table->item(row, 0) ? m_p4Table->item(row, 0)->text().trimmed() : QString();
		client.client = m_p4Table->item(row, 1) ? m_p4Table->item(row, 1)->text().trimmed() : QString();
		client.port = m_p4Table->item(row, 2) ? m_p4Table->item(row, 2)->text().trimmed() : QString();
		client.user = m_p4Table->item(row, 3) ? m_p4Table->item(row, 3)->text().trimmed() : QString();
		if (client.pathPrefix.isEmpty() && client.client.isEmpty())
			continue;
		clients.append(client);
	}
	return clients;
}

void SettingsDialog::setCurrentTab(int index) {
	if (m_tabs && index >= 0 && index < m_tabs->count())
		m_tabs->setCurrentIndex(index);
}

void SettingsDialog::setInputController(TextInputController *controller) {
	m_inputController = controller;
	m_managePinyinUsers->setEnabled(controller && controller->engine()
		&& controller->engine()->userStore());
	for (QTableWidget *table : {m_languageTable, m_p4Table, m_taskTable}) {
		if (!table)
			continue;
		if (QAbstractItemDelegate *old = table->itemDelegate())
			old->deleteLater();
		table->setItemDelegate(new BuiltinInputDelegate(m_inputController,
			m_builtinInputEnabled, table));
	}
}

void SettingsDialog::setBuiltinInputEnabled(bool enabled) {
	m_builtinInputEnabled = enabled;
	for (QTableWidget *table : {m_languageTable, m_p4Table, m_taskTable}) {
		if (!table)
			continue;
		if (QAbstractItemDelegate *old = table->itemDelegate())
			old->deleteLater();
		table->setItemDelegate(new BuiltinInputDelegate(m_inputController,
			m_builtinInputEnabled, table));
	}
}

void SettingsDialog::reloadTaskTable(const QVector<TaskTag> &tags) {
	m_taskTable->clearContents();
	m_taskTable->setRowCount(0);
	for (const TaskTag &tag : tags)
		addTaskRow(tag);
}

void SettingsDialog::addTaskRow(const TaskTag &tag) {
	const int row = m_taskTable->rowCount();
	m_taskTable->insertRow(row);
	m_taskTable->setItem(row, 0, new QTableWidgetItem(tag.name));
	m_taskTable->setCellWidget(row, 1, taskPriorityCombo(tag.priority));
}

QVector<TaskTag> SettingsDialog::editedTaskTags() const {
	QVector<TaskTag> tags;
	for (int row = 0; row < m_taskTable->rowCount(); ++row) {
		const QTableWidgetItem *item = m_taskTable->item(row, 0);
		const QString name = item ? item->text().trimmed() : QString();
		if (name.isEmpty())
			continue;
		TaskTag tag;
		tag.name = name;
		if (auto *combo = qobject_cast<QComboBox *>(m_taskTable->cellWidget(row, 1)))
			tag.priority = static_cast<TaskPriority>(combo->currentData().toInt());
		tags.append(tag);
	}
	return tags;
}

void SettingsDialog::buildTemplateTab(QTabWidget *tabs, const AppSettings &settings) {
	auto *page = new QWidget(this);
	auto *layout = new QVBoxLayout(page);
	layout->setContentsMargins(10, 10, 10, 10);
	layout->setSpacing(8);

	auto *hint = new QLabel(QStringLiteral(
		"模板目录里的 *.snippet 是 Ctrl+Space 与“插入 → 代码块”的片段，文件名就是触发词；"
		"*.tmpl 是插入模板。子目录名会作为分组。用户项与内置项同名时始终排在前面。"
		"导出会分别写入 templates/ 与 snippets/ 子目录。"), page);
	hint->setWordWrap(true);
	hint->setMinimumWidth(0);
	hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	hint->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(hint);

	m_templateHideBuiltin = new QCheckBox(
		QStringLiteral("同名触发词时隐藏内置片段/模板"), page);
	m_templateHideBuiltin->setObjectName(QStringLiteral("settingsTemplateHideBuiltin"));
	m_templateHideBuiltin->setChecked(settings.hideBuiltinTemplatesOnDuplicate);
	m_templateHideBuiltin->setToolTip(QStringLiteral(
		"只影响 Ctrl+Space：用户项已占用的触发词不再列内置项；"
		"不勾选时两者都列出，但用户项在前。"));
	layout->addWidget(m_templateHideBuiltin);

	auto *directoryRow = new QHBoxLayout;
	auto *directoryLabel = new QLabel(QStringLiteral("模板目录："), page);
	auto *directory = new QLineEdit(hdl::defaultUserTemplateDirectory(), page);
	directory->setObjectName(QStringLiteral("settingsTemplateDirectory"));
	directory->setReadOnly(true);
	auto *openDirectory = new QPushButton(QStringLiteral("打开目录…"), page);
	openDirectory->setObjectName(QStringLiteral("settingsTemplateOpenDirectory"));
	directoryRow->addWidget(directoryLabel);
	directoryRow->addWidget(directory, 1);
	directoryRow->addWidget(openDirectory);
	layout->addLayout(directoryRow);

	auto *exportRow = new QHBoxLayout;
	auto *exportBuiltins = new QPushButton(QStringLiteral("导出内置模板与代码块"), page);
	exportBuiltins->setObjectName(QStringLiteral("settingsTemplateExportBuiltins"));
	exportBuiltins->setToolTip(QStringLiteral(
		"把内置 *.tmpl 写到 templates/，*.snippet 写到 snippets/；"
		"已存在的同名文件跳过，不覆盖用户内容。"));
	exportRow->addWidget(exportBuiltins);
	exportRow->addStretch(1);
	layout->addLayout(exportRow);

	auto *status = new QLabel(page);
	status->setObjectName(QStringLiteral("settingsTemplateStatus"));
	status->setWordWrap(true);
	status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	status->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(status);
	layout->addStretch(1);

	m_templateTabIndex = tabs->addTab(page, QStringLiteral("模板"));
	tabs->setTabToolTip(m_templateTabIndex,
		QStringLiteral("用户 *.snippet 代码块、*.tmpl 插入模板与内置导出"));

	connect(openDirectory, &QPushButton::clicked, this, [directory, status] {
		QString error;
		if (!hdl::ensureUserTemplateReadme(directory->text(), &error)) {
			status->setText(error);
			return;
		}
		if (!QDesktopServices::openUrl(QUrl::fromLocalFile(directory->text()))) {
			status->setText(QStringLiteral("无法打开模板目录：%1").arg(directory->text()));
			return;
		}
		status->setText(QStringLiteral("已打开模板目录；README.md 已就绪"));
	});
	connect(exportBuiltins, &QPushButton::clicked, this, [directory, status] {
		const hdl::TemplateExportResult exported =
			hdl::exportBuiltinTemplates(directory->text());
		hdl::reloadUserTemplates(directory->text());
		QString text = QStringLiteral("已导出 %1 个模板（templates/）、%2 个代码块（snippets/）；"
			"跳过已有 %3 个模板、%4 个代码块")
			.arg(exported.written).arg(exported.snippetsWritten)
			.arg(exported.skipped).arg(exported.snippetsSkipped);
		if (!exported.failed.isEmpty())
			text += QStringLiteral("；失败：%1").arg(exported.failed.join(QStringLiteral("；")));
		status->setText(text);
	});
}

void SettingsDialog::buildLintTab(QTabWidget *tabs, const AppSettings &settings) {
	m_lintDrafts = settings.lintTools;
	for (lint::ToolConfig &tool : m_lintDrafts)
		lint::initializePresetArguments(&tool);
	auto *page = new QWidget(this);
	auto *pageLayout = new QVBoxLayout(page);
	pageLayout->setContentsMargins(0, 0, 0, 0);
	pageLayout->setSpacing(0);
	// 内容高度随界面字号变化；放进滚动区，避免大字号下页首说明和参数提示被裁掉。
	// 底部操作按钮留在滚动区外，始终可见。
	auto *scroll = new QScrollArea(page);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *content = new QWidget;
	auto *layout = new QVBoxLayout(content);
	auto *hint = new WrapLabel(QStringLiteral(
		"预设填安装目录；自定义填执行目录与指令，? 查看占位符。"), content);
	hint->setWordWrap(true);
	hint->setMinimumWidth(0);
	hint->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	hint->setForegroundRole(QPalette::PlaceholderText);
	layout->addWidget(hint);

	auto *body = new QHBoxLayout;
	m_lintList = new QListWidget(content);
	m_lintList->setObjectName(QStringLiteral("settingsLintToolList"));
	m_lintList->setMinimumWidth(140);
	m_lintList->setMaximumWidth(220);
	body->addWidget(m_lintList, 0);

	auto *detailColumn = new QWidget(content);
	auto *detailLayout = new QVBoxLayout(detailColumn);
	detailLayout->setContentsMargins(0, 0, 0, 0);
	m_lintEmptyHint = new WrapLabel(QStringLiteral(
		"用下方按钮添加 slang/Verilator 预设或自定义工具。\n"
		"内置 Lint 使用工程索引与高置信规则，不需要在这里配置。"), detailColumn);
	m_lintEmptyHint->setObjectName(QStringLiteral("lintEmptyHint"));
	m_lintEmptyHint->setWordWrap(true);
	m_lintEmptyHint->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	m_lintEmptyHint->setForegroundRole(QPalette::PlaceholderText);
	detailLayout->addWidget(m_lintEmptyHint);
	m_lintDetails = new QWidget(detailColumn);
	auto *form = new QFormLayout(m_lintDetails);
	form->setContentsMargins(0, 0, 0, 0);
	form->setVerticalSpacing(5);
	form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
	m_lintKind = new QLabel(m_lintDetails);
	form->addRow(QStringLiteral("类型："), m_lintKind);
	m_lintName = new QLineEdit(m_lintDetails);
	m_lintName->setObjectName(QStringLiteral("lintToolName"));
	form->addRow(QStringLiteral("名称："), m_lintName);
	auto *pathRow = new QHBoxLayout;
	m_lintPath = new QLineEdit(m_lintDetails);
	m_lintPath->setObjectName(QStringLiteral("lintToolPath"));
	auto *browse = new QPushButton(QStringLiteral("浏览…"), m_lintDetails);
	pathRow->addWidget(m_lintPath, 1);
	pathRow->addWidget(browse);
	m_lintPathLabel = new QLabel(QStringLiteral("安装目录："), m_lintDetails);
	form->addRow(m_lintPathLabel, pathRow);
	// 执行 shell：可编辑下拉，预设常见 shell 也允许直接填路径；仅自定义工具有意义。
	m_lintShellLabel = new QLabel(QStringLiteral("执行 shell："), m_lintDetails);
	m_lintShellRow = new QWidget(m_lintDetails);
	auto *shellLayout = new QHBoxLayout(m_lintShellRow);
	shellLayout->setContentsMargins(0, 0, 0, 0);
	shellLayout->setSpacing(6);
	m_lintShell = new QComboBox(m_lintShellRow);
	m_lintShell->setObjectName(QStringLiteral("lintToolShell"));
	m_lintShell->setEditable(true);
	m_lintShell->addItems({QStringLiteral("/bin/sh"), QStringLiteral("/bin/bash"),
		QStringLiteral("/bin/csh"), QStringLiteral("/bin/tcsh")});
	m_lintShell->setCurrentText(QStringLiteral("/bin/sh"));
	m_lintShell->setToolTip(QStringLiteral(
		"执行指令与清理指令交给该 shell -c 运行；csh 语法的 setup 脚本选 /bin/csh 或 /bin/tcsh。"));
	shellLayout->addWidget(m_lintShell, 1);
	form->addRow(m_lintShellLabel, m_lintShellRow);
	m_lintStatus = new WrapLabel(m_lintDetails);
	m_lintStatus->setWordWrap(true);
	m_lintStatus->setForegroundRole(QPalette::PlaceholderText);
	form->addRow(QString(), m_lintStatus);
	m_lintArguments = new QLineEdit(m_lintDetails);
	m_lintArguments->setObjectName(QStringLiteral("lintToolArguments"));
	m_lintCommand = new QPlainTextEdit(m_lintDetails);
	m_lintCommand->setObjectName(QStringLiteral("lintToolCommand"));
	m_lintCommand->setPlaceholderText(QStringLiteral(
		"例如：my_lint --lint {files}\n"
		"支持 {files}/{filelist}/{incdirs}/{defines}/{top}/{projectdir}/{tmpdir}"));
	m_lintCommand->setFixedHeight(56);
	m_lintCommand->setTabChangesFocus(true);
	m_lintCleanup = new QLineEdit(m_lintDetails);
	m_lintCleanup->setObjectName(QStringLiteral("lintToolCleanup"));
	m_lintCleanup->setPlaceholderText(QStringLiteral("留空则不参与“清理外部工具”"));
	m_lintCleanup->setToolTip(QStringLiteral(
		"由工具栏 Lint → 清理外部工具 统一执行；留空跳过。"));

	auto *placeholderMenu = new QMenu(this);
	for (const lint::PlaceholderEntry &entry : lint::commandPlaceholders())
		placeholderMenu->addAction(
			entry.token + QStringLiteral("  ") + entry.description);
	placeholderMenu->addSeparator();
	// 帮助项保持可读的正文色；点中任一条只关闭菜单，不执行动作。
	placeholderMenu->addAction(
		QStringLiteral("命令通过「执行 shell」-c 执行（默认 /bin/sh）；执行目录留空时用工程目录。"));
	placeholderMenu->addAction(
		QStringLiteral("清理指令由 Lint → 清理外部工具 统一执行；留空跳过。"));
	const QPalette helpPalette = palette();
	const QString helpStyle = QStringLiteral(
		"QToolButton { border: 1px solid %1; border-radius: 11px; background: %2;"
		" color: %3; font-weight: 700; }"
		"QToolButton:hover { background: %4; }")
		.arg(helpPalette.color(QPalette::Mid).name(),
			helpPalette.color(QPalette::Base).name(),
			helpPalette.color(QPalette::Highlight).name(),
			helpPalette.color(QPalette::Button).name());
	const auto makeHelp = [this, placeholderMenu, &helpStyle](const QString &objectName,
		const QString &tooltip, QWidget *parent) {
		auto *button = new QToolButton(parent);
		button->setObjectName(objectName);
		button->setText(QStringLiteral("?"));
		button->setToolTip(tooltip);
		button->setFixedSize(24, 24);
		button->setAutoRaise(true);
		button->setStyleSheet(helpStyle);
		connect(button, &QToolButton::clicked, this, [this, button, placeholderMenu] {
			placeholderMenu->exec(button->mapToGlobal(QPoint(0, button->height())));
		});
		return button;
	};
	m_lintCommandHelp = makeHelp(QStringLiteral("lintToolCommandHelp"),
		QStringLiteral("查看执行指令可用的占位符"), m_lintDetails);
	m_lintCleanupHelp = makeHelp(QStringLiteral("lintToolCleanupHelp"),
		QStringLiteral("查看清理指令可用的占位符"), m_lintDetails);

	m_lintArgumentsLabel = new QLabel(QStringLiteral("额外参数："), m_lintDetails);
	m_lintArgumentsLabel->setObjectName(QStringLiteral("lintToolArgumentsLabel"));
	m_lintArgumentsLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	m_lintArgumentsHint = new WrapLabel(m_lintDetails);
	m_lintArgumentsHint->setObjectName(QStringLiteral("lintToolArgumentsHint"));
	m_lintArgumentsHint->setWordWrap(true);
	m_lintArgumentsHint->setTextFormat(Qt::PlainText);
	m_lintArgumentsHint->setForegroundRole(QPalette::PlaceholderText);
	auto *commandRow = new QWidget(m_lintDetails);
	auto *commandLayout = new QHBoxLayout(commandRow);
	commandLayout->setContentsMargins(0, 0, 0, 0);
	commandLayout->setSpacing(6);
	commandLayout->addWidget(m_lintArguments, 1);
	commandLayout->addWidget(m_lintCommand, 1);
	commandLayout->addWidget(m_lintCommandHelp, 0, Qt::AlignTop);
	auto *argumentsColumn = new QVBoxLayout;
	argumentsColumn->setSpacing(3);
	argumentsColumn->addWidget(commandRow);
	argumentsColumn->addWidget(m_lintArgumentsHint);
	form->addRow(m_lintArgumentsLabel, argumentsColumn);
	m_lintKeywords = new QPlainTextEdit(m_lintDetails);
	m_lintKeywords->setObjectName(QStringLiteral("lintToolKeywords"));
	m_lintKeywords->setPlaceholderText(QStringLiteral(
		"每行一条：error|正则、warning|正则、notice|正则、info|正则\n"
		"命名分组 (?<file>…) (?<line>…) (?<col>…) (?<message>…)，"
		"否则按 路径:行:列 提取"));
	// 自定义工具多了执行目录/指令/清理三行；关键字框限高，Qt5 默认窗口下仍能看到清理指令。
	m_lintKeywords->setMinimumHeight(70);
	m_lintKeywords->setMaximumHeight(80);
	// VCS/Xcelium 模板放到“关键字”标签里，省一行高度；Qt5 默认窗口才放得下清理指令。
	m_lintKeywordsLabel = new QLabel(
		QStringLiteral("关键字：<a href=\"templates\">模板</a>"), m_lintDetails);
	m_lintKeywordsLabel->setObjectName(QStringLiteral("lintToolKeywordsLabel"));
	m_lintKeywordsLabel->setTextFormat(Qt::RichText);
	m_lintKeywordsLabel->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
	m_lintKeywordsLabel->setOpenExternalLinks(false);
	m_lintKeywordsLabel->setToolTip(QStringLiteral("选择 VCS / Xcelium 模板或查看编写说明"));
	m_lintKeywordsLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	form->addRow(m_lintKeywordsLabel, m_lintKeywords);
	m_lintCleanupLabel = new QLabel(QStringLiteral("清理指令："), m_lintDetails);
	m_lintCleanupLabel->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	m_lintCleanupRow = new QWidget(m_lintDetails);
	auto *cleanupRow = m_lintCleanupRow;
	auto *cleanupLayout = new QHBoxLayout(cleanupRow);
	cleanupLayout->setContentsMargins(0, 0, 0, 0);
	cleanupLayout->setSpacing(6);
	cleanupLayout->addWidget(m_lintCleanup, 1);
	cleanupLayout->addWidget(m_lintCleanupHelp, 0);
	form->addRow(m_lintCleanupLabel, cleanupRow);
	detailLayout->addWidget(m_lintDetails, 1);
	detailLayout->addStretch(1);
	body->addWidget(detailColumn, 1);
	layout->addLayout(body, 1);
	scroll->setWidget(content);
	pageLayout->addWidget(scroll, 1);

	auto *buttons = new QHBoxLayout;
	buttons->setContentsMargins(9, 6, 9, 9);
	// Qt5 的 CJK 字体更宽，带“预设”两字时这一行会各自被截掉最后一个字；
	// 预设类型在列表和详情里已经写明，按钮只保留工具名。
	m_lintAddSlang = new QPushButton(QStringLiteral("添加 slang"), page);
	m_lintAddSlang->setObjectName(QStringLiteral("lintAddSlang"));
	m_lintAddVerilator = new QPushButton(QStringLiteral("添加 Verilator"), page);
	m_lintAddVerilator->setObjectName(QStringLiteral("lintAddVerilator"));
	auto *addCustom = new QPushButton(QStringLiteral("添加自定义"), page);
	addCustom->setObjectName(QStringLiteral("lintAddCustom"));
	m_lintRemove = new QPushButton(QStringLiteral("删除选中"), page);
	m_lintRemove->setObjectName(QStringLiteral("lintRemoveTool"));
	auto *discover = new QPushButton(QStringLiteral("自动发现…"), page);
	buttons->addWidget(m_lintAddSlang);
	buttons->addWidget(m_lintAddVerilator);
	buttons->addWidget(addCustom);
	buttons->addWidget(m_lintRemove);
	buttons->addStretch(1);
	buttons->addWidget(discover);
	pageLayout->addLayout(buttons);

	m_lintTabIndex = tabs->addTab(page, QStringLiteral("Lint 工具"));
	tabs->setTabToolTip(m_lintTabIndex,
		QStringLiteral("slang/Verilator 预设与 VCS/Xcelium 等自定义工具"));

	connect(m_lintList, &QListWidget::currentRowChanged, this, [this](int row) {
		if (m_lintLoading)
			return;
		storeLintToolFields();
		loadLintTool(row);
	});
	const auto onEdit = [this] {
		if (m_lintLoading)
			return;
		storeLintToolFields();
		refreshLintStatus();
	};
	connect(m_lintName, &QLineEdit::textChanged, this, onEdit);
	connect(m_lintPath, &QLineEdit::textChanged, this, onEdit);
	connect(m_lintArguments, &QLineEdit::textChanged, this, onEdit);
	connect(m_lintCommand, &QPlainTextEdit::textChanged, this, onEdit);
	connect(m_lintCleanup, &QLineEdit::textChanged, this, onEdit);
	connect(m_lintShell, &QComboBox::currentTextChanged, this, onEdit);
	connect(m_lintKeywords, &QPlainTextEdit::textChanged, this, onEdit);
	connect(browse, &QPushButton::clicked, this, [this] {
		if (m_lintCurrentRow < 0 || m_lintCurrentRow >= m_lintDrafts.size())
			return;
		const lint::ToolConfig &tool = m_lintDrafts.at(m_lintCurrentRow);
		const bool custom = tool.kind == lint::ToolKind::Custom;
		const QString typed = m_lintPath->text().trimmed();
		QString start = QFileInfo(typed).isDir() ? typed : QString();
		if (start.isEmpty())
			start = custom ? QStringLiteral("/") : QDir::homePath();
		const QString dir = QFileDialog::getExistingDirectory(this,
			custom ? QStringLiteral("选择执行目录") : QStringLiteral("选择安装目录"),
			start);
		if (!dir.isEmpty())
			m_lintPath->setText(dir);
	});
	connect(m_lintAddSlang, &QPushButton::clicked, this,
		[this] { addLintPreset(lint::ToolKind::Slang); });
	connect(m_lintAddVerilator, &QPushButton::clicked, this,
		[this] { addLintPreset(lint::ToolKind::Verilator); });
	connect(addCustom, &QPushButton::clicked, this, [this] { addLintCustom(); });
	connect(m_lintRemove, &QPushButton::clicked, this, [this] {
		storeLintToolFields();
		const int row = m_lintCurrentRow;
		if (row < 0 || row >= m_lintDrafts.size())
			return;
		m_lintDrafts.removeAt(row);
		reloadLintList(qMin(row, m_lintDrafts.size() - 1));
	});
	auto *keywordTemplateMenu = new QMenu(this);
	keywordTemplateMenu->setObjectName(QStringLiteral("lintKeywordTemplateMenu"));
	const auto applyKeywordTemplate = [this](const QString &name,
		const QVector<lint::KeywordRule> &rules) {
		const int row = m_lintCurrentRow;
		if (row < 0 || row >= m_lintDrafts.size())
			return;
		// 自定义工具的命令由用户完全控制；模板只填关键字，不能覆盖执行指令。
		m_lintKeywords->setPlainText(lint::keywordRulesText(rules));
		const QString toolName = m_lintName->text().trimmed();
		if (toolName.isEmpty() || toolName == QStringLiteral("自定义工具"))
			m_lintName->setText(name);
		storeLintToolFields();
		refreshLintStatus();
	};
	auto *vcsTemplate = keywordTemplateMenu->addAction(QStringLiteral("VCS"));
	vcsTemplate->setObjectName(QStringLiteral("lintKeywordTemplateVcs"));
	vcsTemplate->setToolTip(QStringLiteral("用 VCS 规则替换当前关键字框，不改执行指令与清理指令"));
	connect(vcsTemplate, &QAction::triggered, this, [this, applyKeywordTemplate] {
		applyKeywordTemplate(QStringLiteral("VCS"), lint::vcsKeywordRules());
	});
	auto *xceliumTemplate = keywordTemplateMenu->addAction(QStringLiteral("Xcelium"));
	xceliumTemplate->setObjectName(QStringLiteral("lintKeywordTemplateXcelium"));
	xceliumTemplate->setToolTip(QStringLiteral("用 Xcelium 规则替换当前关键字框，不改执行指令与清理指令"));
	connect(xceliumTemplate, &QAction::triggered, this, [this, applyKeywordTemplate] {
		applyKeywordTemplate(QStringLiteral("Xcelium"), lint::xceliumKeywordRules());
	});
	keywordTemplateMenu->addSeparator();
	auto *templateHelp = keywordTemplateMenu->addAction(QStringLiteral("编写说明…"));
	templateHelp->setObjectName(QStringLiteral("lintKeywordTemplateHelp"));
	connect(templateHelp, &QAction::triggered, this, [this] {
		QMessageBox box(this);
		box.setIcon(QMessageBox::Information);
		box.setWindowTitle(QStringLiteral("自定义关键字模板"));
		box.setObjectName(QStringLiteral("lintKeywordTemplateHelpDialog"));
		box.setText(QStringLiteral(
			"关键字规则按工具的每一行输出匹配；命中后生成一条问题。\n"
			"选择 VCS/Xcelium 模板会替换当前关键字框，自定义规则先复制留存。\n"
			"模板不改执行指令与清理指令。"));
		box.setInformativeText(QStringLiteral(
			"1. 先运行一次工具，复制一条错误和一条警告的原始输出。\n"
			"2. 每行写“error|正则”或“warning|正则”；还支持 notice/info。"
			"不带前缀按 error，# 开头为注释。\n"
			"3. 用 (?<file>路径) (?<line>行) (?<col>列) (?<message>消息) "
			"提取位置与正文；行、列从 1 开始。\n"
			"4. 没有命名分组时，会尝试从整行提取“路径:行:列”。\n"
			"5. 先写一条具体规则并验证，再补其他格式；尽量不用 .* 匹配所有输出。"));
		box.setDetailedText(QStringLiteral(
			"示例原文：\n"
			"Error: rtl/top.sv:12:4: syntax error\n\n"
			"对应规则：\n"
			"error|^Error:\\s*(?<file>[^:]+):(?<line>\\d+):(?<col>\\d+):"
			"\\s*(?<message>.*)$\n\n"
			"提示：file 写工具实际输出的路径；相对路径按执行目录解析。\n"
			"同一格式如果是 warning，复制规则并把前缀和开头的 Error 改成 Warning。"));
		box.exec();
	});
	connect(m_lintKeywordsLabel, &QLabel::linkActivated, this,
		[this, keywordTemplateMenu](const QString &) {
			keywordTemplateMenu->popup(
				m_lintKeywordsLabel->mapToGlobal(QPoint(0, m_lintKeywordsLabel->height())));
		});
	connect(discover, &QPushButton::clicked, this, [this] {
		storeLintToolFields();
		const QVector<lint::ToolConfig> found = lint::discoverPresetTools();
		if (found.isEmpty()) {
			QMessageBox::information(this, QStringLiteral("自动发现"),
				QStringLiteral("没有找到 slang / verilator。\n候选根目录：\n%1\n"
					"也可以用环境变量 SVEDIT_EDA_DIR 指定。")
					.arg(lint::edaDiscoveryRoots().join(QLatin1Char('\n'))));
			return;
		}
		int select = -1;
		for (const lint::ToolConfig &tool : found) {
			int index = -1;
			for (int i = 0; i < m_lintDrafts.size(); ++i) {
				if (m_lintDrafts.at(i).id == tool.id) {
					index = i;
					break;
				}
			}
			if (index < 0) {
				m_lintDrafts.append(tool);
				index = m_lintDrafts.size() - 1;
			} else if (m_lintDrafts.at(index).path.trimmed().isEmpty()) {
				m_lintDrafts[index].path = tool.path;
			}
			if (select < 0)
				select = index;
		}
		reloadLintList(select);
	});
	reloadLintList(m_lintDrafts.isEmpty() ? -1 : 0);
}

void SettingsDialog::reloadLintList(int selectRow) {
	if (!m_lintList)
		return;
	m_lintLoading = true;
	m_lintList->clear();
	for (const lint::ToolConfig &tool : m_lintDrafts) {
		const QString name = tool.name.trimmed().isEmpty()
			? lint::toolKindTitle(tool.kind) : tool.name;
		auto *item = new QListWidgetItem(name, m_lintList);
		item->setToolTip(lint::toolKindTitle(tool.kind));
	}
	m_lintCurrentRow = -1;
	if (!m_lintDrafts.isEmpty())
		m_lintList->setCurrentRow(qBound(0, selectRow, m_lintDrafts.size() - 1));
	m_lintLoading = false;
	bool haveSlang = false;
	bool haveVerilator = false;
	for (const lint::ToolConfig &tool : m_lintDrafts) {
		if (tool.id == QLatin1String("slang"))
			haveSlang = true;
		if (tool.id == QLatin1String("verilator"))
			haveVerilator = true;
	}
	m_lintAddSlang->setEnabled(!haveSlang);
	m_lintAddVerilator->setEnabled(!haveVerilator);
	loadLintTool(m_lintList->currentRow());
}

void SettingsDialog::loadLintTool(int row) {
	if (!m_lintName)
		return;
	m_lintLoading = true;
	m_lintCurrentRow = row;
	const bool valid = row >= 0 && row < m_lintDrafts.size();
	for (QWidget *widget : {static_cast<QWidget *>(m_lintName),
		 static_cast<QWidget *>(m_lintPath), static_cast<QWidget *>(m_lintArguments),
		 static_cast<QWidget *>(m_lintCommand), static_cast<QWidget *>(m_lintCleanup),
		 static_cast<QWidget *>(m_lintCommandHelp),
		 static_cast<QWidget *>(m_lintCleanupHelp)}) {
		widget->setEnabled(valid);
	}
	m_lintKeywords->setEnabled(valid);
	m_lintRemove->setEnabled(valid);
	if (!valid) {
		m_lintKind->setText(QStringLiteral("（未选择）"));
		m_lintName->clear();
		m_lintPath->clear();
		m_lintArguments->clear();
		m_lintCommand->clear();
		m_lintCleanup->clear();
		m_lintKeywords->clear();
		m_lintArgumentsLabel->setVisible(false);
		m_lintArguments->setVisible(false);
		m_lintCommand->setVisible(false);
		m_lintCommandHelp->setVisible(false);
		m_lintArgumentsHint->setVisible(false);
		m_lintKeywordsLabel->setVisible(false);
		m_lintKeywords->setVisible(false);
		m_lintCleanupLabel->setVisible(false);
		m_lintCleanup->setVisible(false);
		m_lintCleanupHelp->setVisible(false);
		if (m_lintCleanupRow)
			m_lintCleanupRow->hide();
		if (m_lintDetails)
			m_lintDetails->hide();
		if (m_lintEmptyHint)
			m_lintEmptyHint->show();
		m_lintLoading = false;
		refreshLintStatus();
		return;
	}
	lint::ToolConfig &tool = m_lintDrafts[row];
	lint::initializePresetArguments(&tool);
	const bool custom = tool.kind == lint::ToolKind::Custom;
	if (m_lintDetails)
		m_lintDetails->show();
	if (m_lintEmptyHint)
		m_lintEmptyHint->hide();
	m_lintKind->setText(lint::toolKindTitle(tool.kind));
	m_lintPathLabel->setText(custom ? QStringLiteral("执行目录：")
		: QStringLiteral("安装目录："));
	m_lintArgumentsLabel->setText(custom ? QStringLiteral("执行指令：")
		: QStringLiteral("额外参数："));
	m_lintArguments->setToolTip(custom
		? QStringLiteral("点右侧 ? 查看可用占位符。")
		: QStringLiteral(
			"追加到内置命令的额外参数；按空格拆分，支持单双引号，不经过 shell。"
			"顶层、包含目录与宏已自动传入，无需重复。删空即可恢复原生默认行为。"
			"完整参数与报错处理见 F1 使用指南第 9 章。"));
	m_lintArguments->setPlaceholderText(custom ? QString()
		: (tool.kind == lint::ToolKind::Slang
			? QStringLiteral("例如 --error-limit=200 -Wnone")
			: QStringLiteral("例如 -Wno-EOFNEWLINE -Wno-UNUSEDSIGNAL")));
	if (tool.kind == lint::ToolKind::Slang) {
		m_lintArgumentsHint->setText(QStringLiteral(
			"常用参数（空格分隔，支持引号）：\n"
			"--error-limit=N  错误上限；0=不限\n"
			"-Wnone  关闭警告\n"
			"--ignore-unknown-modules  忽略未知模块"));
	} else if (tool.kind == lint::ToolKind::Verilator) {
		m_lintArgumentsHint->setText(QStringLiteral(
			"常用参数（空格分隔，支持引号）：\n"
			"-Wno-EOFNEWLINE  忽略文件末尾缺换行\n"
			"-Wno-UNUSEDSIGNAL  忽略未用信号\n"
			"-Wno-WIDTH  忽略位宽警告"));
	} else {
		m_lintArgumentsHint->clear();
	}
	m_lintArgumentsLabel->setVisible(true);
	m_lintArguments->setVisible(!custom);
	m_lintCommand->setVisible(custom);
	m_lintCommandHelp->setVisible(custom);
	m_lintArgumentsHint->setVisible(!custom);
	m_lintKeywordsLabel->setVisible(custom);
	m_lintKeywords->setVisible(custom);
	m_lintCleanupLabel->setVisible(custom);
	m_lintCleanup->setVisible(custom);
	m_lintCleanupHelp->setVisible(custom);
	if (m_lintCleanupRow)
		m_lintCleanupRow->setVisible(custom);
	m_lintShellLabel->setVisible(custom);
	m_lintShellRow->setVisible(custom);
	m_lintName->setText(tool.name);
	m_lintPath->setText(custom ? tool.workingDirectory : tool.path);
	// 长路径默认滚到行尾会只看到最后几级；载入时回到行首，完整值放悬停提示。
	m_lintPath->setCursorPosition(0);
	m_lintPath->setToolTip(m_lintPath->text());
	m_lintArguments->setText(custom ? QString() : tool.arguments);
	m_lintCommand->setPlainText(custom ? tool.arguments : QString());
	m_lintCleanup->setText(custom ? tool.cleanupCommand : QString());
	m_lintShell->setCurrentText(custom && !tool.shell.trimmed().isEmpty()
		? tool.shell.trimmed() : QStringLiteral("/bin/sh"));
	m_lintKeywords->setPlainText(custom ? lint::keywordRulesText(tool.keywords) : QString());
	m_lintLoading = false;
	refreshLintStatus();
}

void SettingsDialog::storeLintToolFields() {
	const int row = m_lintCurrentRow;
	if (!m_lintName || row < 0 || row >= m_lintDrafts.size())
		return;
	lint::ToolConfig &tool = m_lintDrafts[row];
	tool.name = m_lintName->text().trimmed();
	if (tool.name.isEmpty())
		tool.name = lint::toolKindTitle(tool.kind);
	tool.path = m_lintPath->text().trimmed();
	if (tool.kind == lint::ToolKind::Custom) {
		tool.workingDirectory = tool.path;
		tool.path.clear();
		tool.arguments = m_lintCommand->toPlainText().trimmed();
		tool.cleanupCommand = m_lintCleanup->text().trimmed();
		// /bin/sh 与留空都归一成空串：默认值不写进配置，老配置读出来行为不变。
		const QString shell = m_lintShell->currentText().trimmed();
		tool.shell = (shell.isEmpty() || shell == QStringLiteral("/bin/sh"))
			? QString() : shell;
		tool.keywords = lint::parseKeywordRules(m_lintKeywords->toPlainText());
	} else {
		tool.arguments = m_lintArguments->text().trimmed();
		// 空字符串是用户明确选择的“不要额外参数”，下次启动不能再用默认值覆盖。
		tool.argumentsInitialized = true;
		tool.workingDirectory.clear();
		tool.cleanupCommand.clear();
		tool.shell.clear();
	}
	if (QListWidgetItem *item = m_lintList ? m_lintList->item(row) : nullptr)
		item->setText(tool.name);
}

void SettingsDialog::refreshLintStatus() {
	if (!m_lintStatus)
		return;
	const int row = m_lintCurrentRow;
	if (row < 0 || row >= m_lintDrafts.size()) {
		m_lintStatus->setText(QStringLiteral(
			"添加 slang/Verilator 预设或自定义工具；内置 Lint 无需配置。"));
		return;
	}
	const lint::ToolConfig &tool = m_lintDrafts.at(row);
	if (tool.kind == lint::ToolKind::Custom) {
		if (tool.arguments.trimmed().isEmpty()) {
			m_lintStatus->setText(QStringLiteral("尚未填写执行指令。"));
			return;
		}
		const QString dir = tool.workingDirectory.trimmed();
		QString status = QStringLiteral("命令由 %1 -c 执行")
			.arg(lint::shellProgram(tool));
		if (!dir.isEmpty() && !dir.startsWith(QLatin1Char('~'))
			&& !dir.contains(QLatin1Char('{')) && QDir::isAbsolutePath(dir)
			&& !QFileInfo(dir).isDir()) {
			status = QStringLiteral("执行目录不存在：%1").arg(dir);
		} else if (dir.isEmpty()) {
			status += QStringLiteral("；执行目录为工程目录");
		}
		if (!tool.cleanupCommand.trimmed().isEmpty())
			status += QStringLiteral("；清理指令已配置");
		m_lintStatus->setText(status);
		return;
	}
	const QString executable = lint::toolExecutable(tool);
	if (!executable.isEmpty()) {
		m_lintStatus->setText(QStringLiteral("可执行文件：%1").arg(executable));
		return;
	}
	if (tool.path.trimmed().isEmpty()) {
		m_lintStatus->setText(QStringLiteral("未指定安装目录。"));
		return;
	}
	m_lintStatus->setText(QStringLiteral("目录下未找到可执行文件：%1").arg(tool.path));
}

void SettingsDialog::addLintPreset(lint::ToolKind kind) {
	storeLintToolFields();
	const bool slang = kind == lint::ToolKind::Slang;
	const QString id = slang ? QStringLiteral("slang") : QStringLiteral("verilator");
	for (int i = 0; i < m_lintDrafts.size(); ++i) {
		if (m_lintDrafts.at(i).id == id) {
			reloadLintList(i);
			return;
		}
	}
	lint::ToolConfig tool;
	tool.id = id;
	tool.name = slang ? QStringLiteral("slang") : QStringLiteral("Verilator");
	tool.kind = kind;
	tool.preset = true;
	lint::initializePresetArguments(&tool);
	for (const QString &root : lint::edaDiscoveryRoots()) {
		tool.path = QDir(root).absoluteFilePath(id);
		if (lint::toolAvailable(tool))
			break;
		tool.path.clear();
	}
	m_lintDrafts.append(tool);
	reloadLintList(m_lintDrafts.size() - 1);
}

void SettingsDialog::addLintCustom() {
	storeLintToolFields();
	lint::ToolConfig tool;
	tool.id = QStringLiteral("custom-")
		+ QUuid::createUuid().toString(QUuid::WithoutBraces);
	tool.name = QStringLiteral("自定义工具");
	tool.kind = lint::ToolKind::Custom;
	m_lintDrafts.append(tool);
	reloadLintList(m_lintDrafts.size() - 1);
	m_lintName->setFocus();
	m_lintName->selectAll();
}

int SettingsDialog::lintTabIndex() const {
	return m_lintTabIndex;
}

int SettingsDialog::templateTabIndex() const {
	return m_templateTabIndex;
}

void SettingsDialog::reject() {
	if (m_pinyinIndexMaintenance->isRunning()) {
		QMessageBox::information(this, QStringLiteral("拼音索引"),
			QStringLiteral("索引正在生成，请等待完成或先取消。"));
		return;
	}
	QDialog::reject();
}

void SettingsDialog::resetToDefaults() {
	// 只重置窗口里的控件；点“确定”才会写盘，取消仍然不动配置
	const AppSettings defaults;
	m_fontCombo->setCurrentIndex(0);
	m_pointSize->setValue(defaults.pointSize);
	m_uiPointSize->setValue(defaults.uiPointSize);
	m_panelPointSize->setValue(defaults.panelPointSize);
	m_signalCycleTimeout->setValue(defaults.signalCycleTimeoutSeconds);
	m_fileTreeHistoryLimit->setValue(defaults.fileTreeHistoryLimit);
	m_notificationMaxCount->setValue(defaults.notificationMaxCount);
	m_notificationMaxAgeDays->setValue(defaults.notificationMaxAgeDays);
	m_tracePopupLayout->setCurrentIndex(1);
	m_diagramTitlePosition->setCurrentIndex(0);
	m_traceNumbering->setCurrentIndex(0);
	m_traceTreeExpand->setCurrentIndex(0);
	m_fileListConditionals->setChecked(defaults.fileListConditionals);
	m_conditionalCompilation->setChecked(defaults.conditionalCompilation);
	m_fastProjectAnalysis->setChecked(defaults.fastProjectAnalysis);
	m_reusePreprocessShadow->setChecked(defaults.reusePreprocessShadow);
	m_sharedAnalysisCache->setChecked(defaults.sharedAnalysisCache);
	m_changeHistoryMargin->setChecked(defaults.changeHistoryMargin);
	m_dimInactiveBranches->setChecked(defaults.dimInactiveBranches);
	m_tabConversion->setCurrentIndex(0);
	m_detachedClose->setCurrentIndex(0);
	m_lineSpacing->setValue(defaults.lineSpacing);
	m_useTabs->setChecked(defaults.useTabs);
	m_tabWidth->setValue(defaults.tabWidth);
	m_indentWidth->setValue(defaults.indentWidth);
	m_lineNumbers->setChecked(defaults.showLineNumbers);
	m_currentLine->setChecked(defaults.highlightCurrentLine);
	m_whitespace->setChecked(defaults.showWhitespace);
	m_indentGuides->setChecked(defaults.showIndentGuides);
	m_theme->setCurrentIndex(0);
	m_autoCheckUpdates->setChecked(false);
	m_candidateTheme->setCurrentIndex(0);
	reloadLanguageTable(lang::defaultSuffixMap());
	reloadP4Table();
	reloadTaskTable(defaultTaskTags());
	m_lintDrafts.clear();
	reloadLintList(-1);
	m_templateHideBuiltin->setChecked(defaults.hideBuiltinTemplatesOnDuplicate);
	m_p4Badges->setChecked(defaults.p4ShowBadges);
	m_builtinPinyin->setChecked(defaults.builtinPinyin);
	m_pinyinLearning->setChecked(defaults.pinyinLearning);
	m_pinyinFuzzy->setChecked(defaults.pinyinFuzzy);
	for (int row = 0; row < m_shortcuts.size(); ++row) {
		if (auto *editor = qobject_cast<QKeySequenceEdit *>(m_shortcutTable->cellWidget(row, 1)))
			editor->setKeySequence(QKeySequence(m_shortcuts.at(row).defaultSequence));
	}
}

void SettingsDialog::accept() {
	if (m_pinyinIndexMaintenance->isRunning()) {
		QMessageBox::information(this, QStringLiteral("拼音索引"),
			QStringLiteral("索引正在生成，请等待完成或先取消。"));
		return;
	}
	const AppSettings candidate = collect();
	const QStringList conflicts = findConflicts(candidate, m_shortcuts);
	if (!conflicts.isEmpty()) {
		QMessageBox::warning(this, QStringLiteral("快捷键冲突"),
			QStringLiteral("以下快捷键被多个功能占用，未保存：\n%1")
				.arg(conflicts.join(QLatin1Char('\n'))));
		return;
	}
	static const QRegularExpression validTag(QStringLiteral("^[A-Za-z0-9_]{1,32}$"));
	QSet<QString> seen;
	for (const TaskTag &tag : candidate.taskTags) {
		if (!validTag.match(tag.name).hasMatch()) {
			QMessageBox::warning(this, QStringLiteral("任务标签无效"),
				QStringLiteral("标签“%1”无效：只能包含字母、数字、下划线，长度 1–32。")
					.arg(tag.name));
			return;
		}
		const QString lower = tag.name.toLower();
		if (seen.contains(lower)) {
			QMessageBox::warning(this, QStringLiteral("任务标签重复"),
				QStringLiteral("标签“%1”重复。").arg(tag.name));
			return;
		}
		seen.insert(lower);
	}
	m_settings = candidate;
	QDialog::accept();
}

} // namespace svedit
