// 编辑器主题：UI 调色板 + Scintilla 语法色。所有主题同时覆盖编辑器与面板。
#pragma once

#include <QColor>
#include <QPalette>
#include <QString>
#include <QToolButton>
#include <QVector>

class QMenu;
class QMouseEvent;

namespace svedit {

struct EditorThemeColors {
	QColor background;
	QColor foreground;
	QColor comment;
	QColor commentDoc;
	QColor number;
	QColor keyword;
	QColor keyword2;
	QColor keyword3;
	QColor string;
	QColor stringEol;
	QColor preprocessor;
	QColor operatorColor;
	QColor identifier;
	QColor user;
	QColor input;
	QColor output;
	QColor inout;
	QColor portConnect;
	QColor lineNumberFore;
	QColor lineNumberBack;
	QColor caretLine;
	QColor selection;
	QColor braceLightFore;
	QColor braceLightBack;
	QColor braceBadFore;
	QColor braceBadBack;
	QColor foldBack;
	QColor foldHi;
	QColor portSignal;
	QColor parameter;
	QColor occurrence; ///< 选中标识符在其他位置的出现处底色
	// ---- 语义名称配色（B 方案新增；由主题底色推导，原有颜色不变）----
	QColor className;     ///< 用户类名（class/extends/成员声明里的类型名）
	QColor uvmBaseClass;  ///< UVM 基类名（uvm_component/uvm_phase/...）
	QColor classInstance; ///< 类类型成员/实例名
	QColor uvmConstant;   ///< UVM 常量（UVM_DEFAULT 等 UVM_*）
	QColor routineName;   ///< function/task 名（声明与调用处同一色）
	QColor minimapNeutral; ///< 代码地图中性条（模块定义/声明/普通语句），比正文淡
	// ---- 语义色档位（见 docs/语义色档位.md；由锚点按主题底色推导）----
	QColor semanticError;    ///< 错误：一定不过 / 一定是 bug
	QColor semanticWarning;  ///< 警告：极可能有问题，需要人判断
	QColor semanticNotice;   ///< 提示：合法但值得知道，会改变结果
	QColor semanticInfo;     ///< 信息：中性说明，不需要处理
	QColor semanticSuccess;  ///< 成功/正常状态色（不是档位）
};

struct Theme {
	QString id;    ///< light / system / dark / sepia / green / one-dark / monokai /
	               ///< solarized-light / dracula / navy
	QString title; ///< 设置里显示的中文名
	bool customPalette = false;
	QPalette palette;
	EditorThemeColors editor;
};

/// 语义色档位：颜色只表达「需要关注的程度」，具体文案由调用方决定。
/// 边界与用例见 docs/语义色档位.md，改档位含义前先查那份文件。
enum class SemanticTier {
	Error,   ///< 错误：语法/编译一定不过、引用了不存在的东西
	Warning, ///< 警告：极可能有问题、需要人判断（未连接端口、疑似位宽截断、只读改动）
	Notice,  ///< 提示：合法但值得知道、会改变结果（隐式线网、被宏关闭的行、聚焦状态）
	Info,    ///< 信息：中性说明，不需要处理（统计、补充文字）
	Success, ///< 成功/正常：状态图标，不属于档位
};

/// 内置输入候选框的配色（与编辑器主题解耦，可在设置中单独选择）。
struct CandidateThemeColors {
	QColor background;
	QColor border;
	QColor preedit;
	QColor candidate;
	QColor number;
	QColor hint;
	QColor selectedBackground; ///< 可空：空表示不画选中底
	QColor selectedText;       ///< 可空：空表示沿用首项序号强调色
	QColor separator;          ///< 可空：不画预编辑区分隔线
	int radius = 6;
	bool showPageNumber = true;
};

struct CandidateTheme {
	QString id;
	QString title;
	CandidateThemeColors colors;
};

/// 面板头部的文字按钮统一为无边框、悬停高亮的样式，避免各面板配色不一致。
void stylePanelHeaderButton(QToolButton *button);

/// 配套 stylePanelHeaderButton 的紧凑按钮：宽度按文字算，
/// 不让样式表的边框/内边距把一行按钮撑得很散。
class CompactToolButton : public QToolButton {
public:
	explicit CompactToolButton(QWidget *parent = nullptr);

	QSize sizeHint() const override;
	QSize minimumSizeHint() const override;
};

/// 控件三态用色：平台样式的 mid/midlight 在米色与深色底上要么近乎看不见、要么和底色撞色，
/// 所以这些一律从主题自己的 Button/Window 推导，不依赖未设置的调色板角色。
QColor mutedTextColor(const QPalette &palette);   ///< 禁用态文字（弱化但 ≥3:1）
QColor hoverFillColor(const QPalette &palette);   ///< 悬停底色
QColor pressedFillColor(const QPalette &palette); ///< 按下底色

/// 扁平菜单按钮：整颗按钮点击即弹出菜单，且不画系统下拉指示器/// （下拉箭头由调用方写进文字，宽度才归 CompactToolButton 管）。
void styleMenuButton(QToolButton *button);

/// 工具栏分裂菜单按钮：保留 MenuButtonPopup「点主体执行、点右侧弹菜单」，
/// 但系统指示器是带边框的小箭头盒，与面板「书签 ▾」的文字箭头不同款；
/// 这里隐藏系统指示器图形、保留其点击区，并按调色板文字色自绘同款 ▾。
class SplitMenuToolButton : public QToolButton {
	Q_OBJECT
public:
	explicit SplitMenuToolButton(QWidget *parent = nullptr);

	/// 主题切换后重新钉住文字色：QStyleSheetStyle 下按钮进入 On（菜单打开）状态时
	/// 会改用 Highlight/HighlightedText 画文字，米色主题里会和按下底色撞成一片。
	void setTextColor(const QColor &color);

	/// 分裂按钮的弹出菜单：不用 QToolButton::setMenu——那会把按钮置成 On（菜单打开）
	/// 状态，平台样式在该状态改用 HighlightedText 画文字，与自绘 ▾ 的观感不一致。
	void setPopupMenu(QMenu *menu);
	QMenu *popupMenu() const { return m_menu; }

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;

private:
	QColor m_textColor;
	QMenu *m_menu = nullptr;
};

/// 工具栏可切换按钮的选中态 QSS：用主题强调色填充，并按对比度自动选黑/白文字。
/// 米色/浅色主题的选择色常常和工具栏底色几乎同色，这里统一兜底到可辨认的强调色。
QString toolBarCheckedStyleSheet(const QPalette &palette);

/// 选中态应使用的文字色（与 toolBarCheckedStyleSheet 的填充色成对推导）。
/// DTK chameleon 样式会用 palette(Highlight) 画选中按钮文字，QSS 的 color 管不到；
/// 调用方需把这个颜色写进可切换按钮的 Highlight 角色，否则浅色主题下
/// Highlight 恰好等于填充蓝，文字会彻底消失。
QColor toolBarCheckedTextColor(const QPalette &palette);

const QVector<Theme> &themes();
QString workspaceStyleSheet(const Theme &theme);
QPalette navigationPalette(const Theme &theme, const QPalette &palette);
const Theme &themeById(const QString &id);

/// 当前主题 id：由 MainWindow::applySettings 写入。面板取语义色时不必层层传参，
/// 但主题切换后需要各面板自己重发一次状态文字（见 refreshStatusColor）。
void setCurrentThemeId(const QString &id);
QString currentThemeId();
const Theme &currentTheme();

/// 档位色在指定主题下的实色（正文底 / 页边距底 / 面板底三面均 ≥4.5:1）——**文字用这个**。
QColor semanticColor(const Theme &theme, SemanticTier tier);
/// 档位色在当前主题下的实色（文字口径）。
QColor semanticColor(SemanticTier tier);
/// 标记色（页边竖条、点线下划线这类非文本元素）：全主题同一个鲜艳锚点值，
/// 不做底色推导。文字一律用 semanticColor()，两套口径并存见 docs/语义色档位.md。
QColor semanticMarkColor(SemanticTier tier);
/// 标记色的 #RRGGBB 串。
QString semanticMarkColorHtml(SemanticTier tier);
/// 文件对比 / 文件夹对比里「仅左侧 / 仅右侧」的固定色对（左红右绿）。它们表达的是方向而不是
/// 严重度，不进语义档位（docs/语义色档位.md「刻意没有纳入档位体系的固定色」）。
/// dark 取深色主题那一对；给了 background 就按 ≥4.5:1 兜底，可以直接当文字色用。
QColor compareSideColor(bool left, bool dark, const QColor &background = QColor());
/// 拼进富文本状态行的 #RRGGBB 串（当前主题）。
QString semanticColorHtml(SemanticTier tier);
/// 档位对应的状态图标字符（✓ / ! / ✕ / ◎；Info 档无图标，返回 0）。
QChar statusGlyph(SemanticTier tier);
/// 状态行前缀图标（带档位色的 <span>）；Info 档返回空串。
QString statusIconHtml(SemanticTier tier);

const QVector<CandidateTheme> &candidateThemes();
const CandidateTheme &candidateThemeById(const QString &id);

} // namespace svedit
