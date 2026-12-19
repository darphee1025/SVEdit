#include "app/Theme.h"

#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QStyle>
#include <QStyleOptionToolButton>
#include <QToolButton>
#include <QtMath>

#include <cmath>

namespace svedit {

namespace {

/// 当前主题 id：由 MainWindow::applySettings 写入，面板拼状态文字时按它取档位色，
/// 避免把主题 id 层层传到每个面板。主题切换后各面板需重发一次状态文字。
QString g_currentThemeId = QStringLiteral("sepia");

QColor rgb(const char *hex) {
	return QColor(QString::fromLatin1(hex));
}

qreal linearChannel(qreal channel) {
	return channel <= 0.04045 ? channel / 12.92
		: std::pow((channel + 0.055) / 1.055, 2.4);
}

qreal relativeLuminance(const QColor &color) {
	return 0.2126 * linearChannel(color.redF()) + 0.7152 * linearChannel(color.greenF())
		+ 0.0722 * linearChannel(color.blueF());
}

qreal contrastRatio(const QColor &first, const QColor &second) {
	const qreal a = relativeLuminance(first);
	const qreal b = relativeLuminance(second);
	return a > b ? (a + 0.05) / (b + 0.05) : (b + 0.05) / (a + 0.05);
}

/// 两色线性混合（t=0 全 a，t=1 全 b）。
QColor blendColors(const QColor &a, const QColor &b, qreal t) {
	return QColor(static_cast<int>(a.red() + (b.red() - a.red()) * t),
		static_cast<int>(a.green() + (b.green() - a.green()) * t),
		static_cast<int>(a.blue() + (b.blue() - a.blue()) * t));
}

/// 语义色的底色适配：保留色相，仅按对比度门槛调整明度（深色主题向亮调）。
QColor readableColor(QColor color, const QColor &background, qreal minRatio) {
	if (contrastRatio(color, background) >= minRatio)
		return color;
	const bool lighten = relativeLuminance(background) < 0.5;
	for (int i = 0; i < 40 && contrastRatio(color, background) < minRatio; ++i)
		color = lighten ? color.lighter(108) : color.darker(108);
	// lighter()/darker() 只动 HSV 的 V；深色底上的红、靛紫把 V 顶到 1.0 仍够不到门槛
	// （实测 #c0392b 在 #1e1e1e 只有 4.3:1），此时再向白混合，色相不变、饱和度略降。
	for (int i = 0; i < 40 && lighten && contrastRatio(color, background) < minRatio; ++i) {
		const auto mix = [](int channel) { return qRound(channel + (255 - channel) * 0.04); };
		color = QColor(mix(color.red()), mix(color.green()), mix(color.blue()));
	}
	return color;
}

/// 在多个底色上同时达标：逐个适配，取最不利那个面决定的结果。
QColor readableOnAll(QColor color, const QVector<QColor> &backgrounds, qreal minRatio) {
	for (const QColor &background : backgrounds)
		color = readableColor(color, background, minRatio);
	return color;
}

/// 档位锚点 = 标记色（页边竖条、点线下划线）：全主题同一个鲜艳值，不做推导。
/// 文字色另走 readableOnAll() 推导，保证正文底/页边底/面板底三面 ≥4.5:1（双标口径，
/// 见 docs/语义色档位.md）。
QColor tierAnchor(SemanticTier tier) {
	switch (tier) {
	case SemanticTier::Error:
		return rgb("#ff513f");
	case SemanticTier::Warning:
		return rgb("#e0479e");
	case SemanticTier::Notice:
		return rgb("#3197db");
	case SemanticTier::Success:
		return rgb("#3faa44");
	case SemanticTier::Info:
		break;
	}
	return rgb("#8c96a5");
}

QPalette makePalette(const QColor &window, const QColor &base, const QColor &text,
	const QColor &button, const QColor &highlight, const QColor &highlightedText,
	const QColor &tooltipBase, const QColor &tooltipText, const QColor &link) {
	QPalette palette;
	palette.setColor(QPalette::Window, window);
	palette.setColor(QPalette::WindowText, text);
	palette.setColor(QPalette::Base, base);
	palette.setColor(QPalette::AlternateBase, base.lighter(105));
	palette.setColor(QPalette::Text, text);
	palette.setColor(QPalette::Button, button);
	palette.setColor(QPalette::ButtonText, text);
	// 部分平台的菜单样式用 BrightText 绘制弹出菜单文字，不能用警告红色。
	palette.setColor(QPalette::BrightText, text);
	palette.setColor(QPalette::Highlight, highlight);
	palette.setColor(QPalette::HighlightedText, highlightedText);
	palette.setColor(QPalette::ToolTipBase, tooltipBase);
	palette.setColor(QPalette::ToolTipText, tooltipText);
	palette.setColor(QPalette::Link, link);
	// placeholder-text 兼作提示/说明文字（输入占位、设置页状态与脚注）。它是给人读的
	// 正文级文字，比正文淡但必须 ≥4.5:1；palette(mid) 是填充色，在米色/深色底上会糊掉。
	QColor muted = blendColors(text, window, 0.42);
	const bool mutedLighten = relativeLuminance(window) < 0.5;
	// 提示文字同时出现在 Window（设置页/脚注）与 Base（输入框占位）上，
	// 深色主题的 Base 比 Window 稍亮，必须按更差的一面兜底。
	for (int i = 0; i < 40
		&& (contrastRatio(muted, window) < 4.5 || contrastRatio(muted, base) < 4.5);
		++i)
		muted = mutedLighten ? muted.lighter(108) : muted.darker(108);
	palette.setColor(QPalette::PlaceholderText, muted);
	palette.setColor(QPalette::Disabled, QPalette::Text, text.darker(150));
	palette.setColor(QPalette::Disabled, QPalette::WindowText, text.darker(150));
	palette.setColor(QPalette::Disabled, QPalette::ButtonText, text.darker(150));
	// Light/Midlight/Dark/Mid/Shadow 必须由主题自己给全：Qt 默认值来自系统浅色系，
	// 深色主题不覆盖就会出现「深底上一块浅灰胶囊」；而留空还会让控件在主题切换后
	// 继续用上一个主题的观感（设置页微调按钮、dock 分隔条都踩过）。
	const bool dark = relativeLuminance(window) < 0.5;
	palette.setColor(QPalette::Light, dark ? button.lighter(128) : button.lighter(112));
	palette.setColor(QPalette::Midlight, dark ? button.lighter(112) : button.lighter(104));
	palette.setColor(QPalette::Dark, dark ? button.darker(128) : button.darker(120));
	palette.setColor(QPalette::Mid, dark ? button.darker(112) : button.darker(112));
	palette.setColor(QPalette::Shadow, dark ? window.darker(140) : window.darker(160));
	return palette;
}

EditorThemeColors lightEditorColors() {
	return {
		rgb("#ffffff"), rgb("#1f2327"), rgb("#7a828c"), rgb("#4a7fb5"),
		rgb("#985a10"), rgb("#a625b0"), rgb("#1f6fa3"), rgb("#0f7b6c"),
		rgb("#0a7d33"), rgb("#c0392b"), rgb("#b05e00"), rgb("#444a52"),
		rgb("#1f2327"), rgb("#7b3fa5"), rgb("#2b6cb0"), rgb("#2b8b50"),
		rgb("#8a6200"), rgb("#555b66"), rgb("#8a9098"), rgb("#f3f4f6"),
		rgb("#f2f7ff"), rgb("#cfe3f8"), rgb("#000000"), rgb("#c8e6ff"),
		rgb("#c0392b"), rgb("#ffdfdf"), rgb("#f3f4f6"), rgb("#e6e8ec"),
		rgb("#2b6cb0"), rgb("#00897b"), rgb("#f3d36b")};
}

Theme lightTheme() {
	Theme theme;
	theme.id = QStringLiteral("light");
	theme.title = QStringLiteral("浅色");
	theme.customPalette = true;
	theme.palette = makePalette(rgb("#f2f3f5"), rgb("#ffffff"), rgb("#1f2327"),
		rgb("#eceef1"), rgb("#2b6cb0"), rgb("#ffffff"), rgb("#ffffff"),
		rgb("#1f2327"), rgb("#2b6cb0"));
	theme.editor = lightEditorColors();
	return theme;
}

Theme navyTheme() {
	Theme theme = lightTheme();
	theme.id = QStringLiteral("navy");
	theme.title = QStringLiteral("海军蓝白");
	const auto ink = rgb("#233548"), accent = rgb("#115fa8"), paper = rgb("#ffffff");
	theme.palette = makePalette(rgb("#f5f7fa"), paper, ink, paper, accent, paper,
		rgb("#f8fafc"), ink, accent);
	theme.palette.setColor(QPalette::AlternateBase, rgb("#eef3f9"));
	theme.palette.setColor(QPalette::Mid, rgb("#d4dce4"));
	theme.palette.setColor(QPalette::Midlight, rgb("#e1efff"));
	for (auto role : {QPalette::Text, QPalette::WindowText, QPalette::ButtonText})
		theme.palette.setColor(QPalette::Disabled, role, rgb("#56697e"));
	auto &e = theme.editor;
	e.foreground = e.identifier = e.operatorColor = ink;
	e.comment = e.commentDoc = rgb("#477961");
	e.keyword = e.keyword2 = e.input = accent;
	e.keyword3 = e.output = e.portSignal = rgb("#067e84");
	e.parameter = e.number = e.preprocessor = rgb("#8853ae");
	e.lineNumberFore = e.portConnect = rgb("#56697e");
	e.lineNumberBack = e.foldBack = rgb("#f8fafc");
	e.caretLine = rgb("#eaf3ff");
	e.selection = rgb("#c5e1ff");
	return theme;
}

Theme systemTheme() {
	Theme theme;
	theme.id = QStringLiteral("system");
	theme.title = QStringLiteral("当前（跟随系统）");
	theme.editor = lightEditorColors();
	return theme;
}

Theme darkTheme() {
	Theme theme;
	theme.id = QStringLiteral("dark");
	theme.title = QStringLiteral("深色");
	theme.customPalette = true;
	theme.palette = makePalette(rgb("#1e1e1e"), rgb("#252526"), rgb("#d4d4d4"),
		rgb("#333333"), rgb("#094771"), rgb("#ffffff"), rgb("#252526"),
		rgb("#d4d4d4"), rgb("#4fc1ff"));
	theme.editor = {
		rgb("#1e1e1e"), rgb("#d4d4d4"), rgb("#6a9955"), rgb("#608b4e"),
		rgb("#b5cea8"), rgb("#569cd6"), rgb("#4ec9b0"), rgb("#dcdcaa"),
		rgb("#ce9178"), rgb("#f44747"), rgb("#c586c0"), rgb("#d4d4d4"),
		rgb("#d4d4d4"), rgb("#dcdcaa"), rgb("#4fc1ff"), rgb("#4ec9b0"),
		rgb("#dcdcaa"), rgb("#9cdcfe"), rgb("#858585"), rgb("#1e1e1e"),
		rgb("#2a2a2a"), rgb("#264f78"), rgb("#ffffff"), rgb("#3a3d41"),
		rgb("#f44747"), rgb("#4b1818"), rgb("#3c3c3c"), rgb("#505050"),
		rgb("#4fc1ff"), rgb("#e2a8d8"), rgb("#8a742c")};
	return theme;
}

Theme sepiaTheme() {
	Theme theme;
	theme.id = QStringLiteral("sepia");
	theme.title = QStringLiteral("护眼米色（默认）");
	theme.customPalette = true;
	theme.palette = makePalette(rgb("#f4ecd8"), rgb("#fbf5e6"), rgb("#3b3228"),
		rgb("#eadfc8"), rgb("#d8c9a8"), rgb("#2b241d"), rgb("#fbf5e6"),
		rgb("#3b3228"), rgb("#2b5f8a"));
	theme.editor = {
		rgb("#f4ecd8"), rgb("#3b3228"), rgb("#8a7a63"), rgb("#6b7a3a"),
		rgb("#8a5a00"), rgb("#cb4b16"), rgb("#cb4b16"), rgb("#8a3f6b"),
		rgb("#5f7d3a"), rgb("#b03a2e"), rgb("#9a5b00"), rgb("#4b4034"),
		rgb("#3b3228"), rgb("#6b4a7a"), rgb("#2b5f8a"), rgb("#3a6b3a"),
		rgb("#8a6200"), rgb("#6b5b45"), rgb("#a99a80"), rgb("#ede2cc"),
		rgb("#ede2cc"), rgb("#d8c9a8"), rgb("#3b3228"), rgb("#f0dfb8"),
		rgb("#b03a2e"), rgb("#f4d5cf"), rgb("#ede2cc"), rgb("#e0d2b8"),
		rgb("#1f5f8a"), rgb("#6f4a9e"), rgb("#d9b64a")};
	return theme;
}

Theme greenTheme() {
	Theme theme;
	theme.id = QStringLiteral("green");
	theme.title = QStringLiteral("护眼绿色");
	theme.customPalette = true;
	theme.palette = makePalette(rgb("#d7efd9"), rgb("#e9f7ea"), rgb("#183a22"),
		rgb("#c3e6c9"), rgb("#a8d8b3"), rgb("#102a17"), rgb("#e9f7ea"),
		rgb("#183a22"), rgb("#1f5f8a"));
	theme.editor = {
		rgb("#d7efd9"), rgb("#183a22"), rgb("#4f6f53"), rgb("#4f6f53"),
		rgb("#7a4e00"), rgb("#1f5f8a"), rgb("#2e6b3a"), rgb("#6b4a7a"),
		rgb("#3e6b2f"), rgb("#a33a2e"), rgb("#7a4e00"), rgb("#2b3a2f"),
		rgb("#183a22"), rgb("#5a3f6b"), rgb("#1f5f8a"), rgb("#2e6b3a"),
		rgb("#7a4e00"), rgb("#3e5a45"), rgb("#6f8f73"), rgb("#c7e3ca"),
		rgb("#c9e6cd"), rgb("#a8d8b3"), rgb("#183a22"), rgb("#d6eed9"),
		rgb("#a33a2e"), rgb("#f0d0ca"), rgb("#c7e3ca"), rgb("#b8d9bd"),
		rgb("#1f5f8a"), rgb("#7b3fa5"), rgb("#e6cf6b")};
	return theme;
}

Theme oneDarkTheme() {
	Theme theme;
	theme.id = QStringLiteral("one-dark");
	theme.title = QStringLiteral("One Dark");
	theme.customPalette = true;
	theme.palette = makePalette(rgb("#21252b"), rgb("#282c34"), rgb("#abb2bf"),
		rgb("#2c313a"), rgb("#3e4451"), rgb("#ffffff"), rgb("#21252b"),
		rgb("#abb2bf"), rgb("#61afef"));
	theme.editor = {
		rgb("#282c34"), rgb("#abb2bf"), rgb("#5c6370"), rgb("#7f848e"),
		rgb("#d19a66"), rgb("#c678dd"), rgb("#61afef"), rgb("#e5c07b"),
		rgb("#98c379"), rgb("#e06c75"), rgb("#56b6c2"), rgb("#56b6c2"),
		rgb("#abb2bf"), rgb("#e5c07b"), rgb("#61afef"), rgb("#98c379"),
		rgb("#e5c07b"), rgb("#56b6c2"), rgb("#636d83"), rgb("#21252b"),
		rgb("#2c313a"), rgb("#3e4451"), rgb("#abb2bf"), rgb("#3e4451"),
		rgb("#e06c75"), rgb("#4b2b30"), rgb("#21252b"), rgb("#3e4451"),
		rgb("#61afef"), rgb("#d19a66"), rgb("#c9a227")};
	return theme;
}

Theme monokaiTheme() {
	Theme theme;
	theme.id = QStringLiteral("monokai");
	theme.title = QStringLiteral("Monokai");
	theme.customPalette = true;
	theme.palette = makePalette(rgb("#1e1f1c"), rgb("#272822"), rgb("#f8f8f2"),
		rgb("#3e3d32"), rgb("#49483e"), rgb("#ffffff"), rgb("#1e1f1c"),
		rgb("#f8f8f2"), rgb("#66d9ef"));
	theme.editor = {
		rgb("#272822"), rgb("#f8f8f2"), rgb("#75715e"), rgb("#90908a"),
		rgb("#ae81ff"), rgb("#f92672"), rgb("#66d9ef"), rgb("#a6e22e"),
		rgb("#e6db74"), rgb("#f92672"), rgb("#f92672"), rgb("#f92672"),
		rgb("#f8f8f2"), rgb("#fd971f"), rgb("#66d9ef"), rgb("#a6e22e"),
		rgb("#fd971f"), rgb("#66d9ef"), rgb("#90908a"), rgb("#1e1f1c"),
		rgb("#3e3d32"), rgb("#49483e"), rgb("#f8f8f2"), rgb("#49483e"),
		rgb("#f92672"), rgb("#4b1e24"), rgb("#1e1f1c"), rgb("#49483e"),
		rgb("#66d9ef"), rgb("#ae81ff"), rgb("#b8a33a")};
	return theme;
}

Theme solarizedLightTheme() {
	Theme theme;
	theme.id = QStringLiteral("solarized-light");
	theme.title = QStringLiteral("Solarized Light");
	theme.customPalette = true;
	// 原版 Solarized 的 base00/base1 在米黄底上对比度只有 2.5~4.1，中文小字号显得发虚；
	// 这里保留色相，把正文/注释/语法色各压一档，正文达到 5.6:1、注释 3.6:1。
	theme.palette = makePalette(rgb("#eee8d5"), rgb("#fdf6e3"), rgb("#53656c"),
		rgb("#eee8d5"), rgb("#d9d2c2"), rgb("#073642"), rgb("#fdf6e3"),
		rgb("#53656c"), rgb("#2076b3"));
	theme.editor = {
		rgb("#fdf6e3"), rgb("#53656c"), rgb("#738484"), rgb("#728486"),
		rgb("#ce2d7b"), rgb("#697800"), rgb("#2076b3"), rgb("#8e6c00"),
		rgb("#217d76"), rgb("#da2825"), rgb("#c44815"), rgb("#53656c"),
		rgb("#53656c"), rgb("#6369c0"), rgb("#2076b3"), rgb("#697800"),
		rgb("#8e6c00"), rgb("#217d76"), rgb("#728383"), rgb("#eee8d5"),
		rgb("#eee8d5"), rgb("#d9d2c2"), rgb("#073642"), rgb("#d9d2c2"),
		rgb("#dc322f"), rgb("#f5d7d2"), rgb("#eee8d5"), rgb("#d9d2c2"),
		rgb("#2076b3"), rgb("#6369c0"), rgb("#b58900")};
	return theme;
}

Theme draculaTheme() {
	Theme theme;
	theme.id = QStringLiteral("dracula");
	theme.title = QStringLiteral("Dracula");
	theme.customPalette = true;
	theme.palette = makePalette(rgb("#21222c"), rgb("#282a36"), rgb("#f8f8f2"),
		rgb("#44475a"), rgb("#44475a"), rgb("#f8f8f2"), rgb("#21222c"),
		rgb("#f8f8f2"), rgb("#8be9fd"));
	theme.editor = {
		rgb("#282a36"), rgb("#f8f8f2"), rgb("#6272a4"), rgb("#6272a4"),
		rgb("#bd93f9"), rgb("#ff79c6"), rgb("#8be9fd"), rgb("#50fa7b"),
		rgb("#f1fa8c"), rgb("#ff5555"), rgb("#ff79c6"), rgb("#ff79c6"),
		rgb("#f8f8f2"), rgb("#ffb86c"), rgb("#8be9fd"), rgb("#50fa7b"),
		rgb("#ffb86c"), rgb("#8be9fd"), rgb("#6272a4"), rgb("#21222c"),
		rgb("#44475a"), rgb("#44475a"), rgb("#f8f8f2"), rgb("#44475a"),
		rgb("#ff5555"), rgb("#4b2b30"), rgb("#21222c"), rgb("#44475a"),
		rgb("#8be9fd"), rgb("#bd93f9"), rgb("#e6c86e")};
	return theme;
}

} // namespace

QString workspaceStyleSheet(const Theme &theme) {
	if (theme.id != QLatin1String("navy"))
		return {};
	return QStringLiteral(
		"QMenuBar, QMenuBar::item { background: #15263c; color: #ffffff; }"
		"QMenuBar::item:selected { background: #115fa8; }"
		"QStatusBar { background: #154d80; color: white; }"
		"QStatusBar QLabel { color: white; }"
		"QStatusBar QLabel#readOnlyLabel { background: #ffffff; padding: 0 4px; }"
		"QStatusBar QToolButton { background: transparent; color: white; border: none; }"
		"QStatusBar QToolButton:hover { background: #115fa8; }"
		"QStatusBar::item { border: none; }"
		"QTabBar::tab:selected { background: white; color: #115fa8; border-top: 2px solid #115fa8; }"
		"QTreeWidget#flowTree { background: #f5f7fa; }"
		"QTreeWidget#flowTree::item:selected { background: #e1efff; color: #115fa8; }"
		"QDockWidget#flowAssistant QWidget { background: #f8fafc; }"
		"QDockWidget#flowAssistant QLabel#flowContext { background: #eef3f9; padding: 8px; }"
		"QListWidget#waveSignals, QLabel#waveSignalHeader { background: #192d45; color: #dce9f4; }"
		"QListWidget#waveSignals::item:selected { background: #154d80; color: white; }");
}

QPalette navigationPalette(const Theme &theme, const QPalette &palette) {
	if (theme.id != QLatin1String("navy"))
		return palette;
	QPalette bar = palette;
	bar.setColor(QPalette::Window, rgb("#15263c"));
	bar.setColor(QPalette::WindowText, rgb("#ffffff"));
	bar.setColor(QPalette::Button, rgb("#192d45"));
	bar.setColor(QPalette::ButtonText, rgb("#ffffff"));
	bar.setColor(QPalette::Mid, rgb("#40536a"));
	return bar;
}

const QVector<Theme> &themes() {
	static const QVector<Theme> value = [] {
		QVector<Theme> list{sepiaTheme(), lightTheme(), systemTheme(), darkTheme(),
			greenTheme(), oneDarkTheme(), monokaiTheme(), solarizedLightTheme(),
			draculaTheme(), navyTheme()};
		// 语义名称色：固定色相，按各自底色压/提到可读对比度；原有颜色保持不变。
		for (Theme &theme : list) {
			theme.editor.className = readableColor(rgb("#1f6f6b"),
				theme.editor.background, 4.5);
			theme.editor.uvmBaseClass = readableColor(rgb("#2b5f8a"),
				theme.editor.background, 4.5);
			theme.editor.classInstance = readableColor(rgb("#a3306b"),
				theme.editor.background, 4.5);
			theme.editor.uvmConstant = readableColor(rgb("#6b4a7a"),
				theme.editor.background, 4.5);
			theme.editor.routineName = readableColor(rgb("#8a5a00"),
				theme.editor.background, 4.5);
			// 代码地图中性条（模块定义/声明/普通语句）：石板蓝灰锚点，浅色底保持原值，
			// 深色底提亮到 3:1（条状图形按非文本门槛；正文色会让整条带发黑）。
			theme.editor.minimapNeutral = readableColor(rgb("#5f7484"),
				theme.editor.background, 3.0);
			// 语义色档位：正文底、页边距底（竖条/下划线所在）与面板底（状态文字所在）
			// 三个面都要过 4.5:1，所以按最不利的面推导。见 docs/语义色档位.md。
			QVector<QColor> surfaces;
			surfaces << theme.editor.background << theme.editor.lineNumberBack;
			surfaces << (theme.customPalette
				? theme.palette.color(QPalette::Base) : QColor(QStringLiteral("#ffffff")));
			for (SemanticTier tier : {SemanticTier::Error, SemanticTier::Warning,
				SemanticTier::Notice, SemanticTier::Info, SemanticTier::Success}) {
				const QColor color = readableOnAll(tierAnchor(tier), surfaces, 4.5);
				switch (tier) {
				case SemanticTier::Error: theme.editor.semanticError = color; break;
				case SemanticTier::Warning: theme.editor.semanticWarning = color; break;
				case SemanticTier::Notice: theme.editor.semanticNotice = color; break;
				case SemanticTier::Info: theme.editor.semanticInfo = color; break;
				case SemanticTier::Success: theme.editor.semanticSuccess = color; break;
				}
			}
		}
		return list;
	}();
	return value;
}

void setCurrentThemeId(const QString &id) {
	g_currentThemeId = themeById(id).id;
}

QString currentThemeId() {
	return g_currentThemeId;
}

const Theme &currentTheme() {
	return themeById(g_currentThemeId);
}

QColor semanticColor(const Theme &theme, SemanticTier tier) {
	switch (tier) {
	case SemanticTier::Error:
		return theme.editor.semanticError;
	case SemanticTier::Warning:
		return theme.editor.semanticWarning;
	case SemanticTier::Notice:
		return theme.editor.semanticNotice;
	case SemanticTier::Success:
		return theme.editor.semanticSuccess;
	case SemanticTier::Info:
		break;
	}
	return theme.editor.semanticInfo;
}

QColor semanticMarkColor(SemanticTier tier) {
	return tierAnchor(tier);
}

QString semanticMarkColorHtml(SemanticTier tier) {
	return tierAnchor(tier).name(QColor::HexRgb);
}

QColor compareSideColor(bool left, bool dark, const QColor &background) {
	const QColor mark = left
		? (dark ? QColor(0xc0, 0x5a, 0x4e) : QColor(0xb8, 0x44, 0x35))
		: (dark ? QColor(0x6f, 0x9f, 0x63) : QColor(0x4f, 0x8a, 0x50));
	return background.isValid() ? readableColor(mark, background, 4.5) : mark;
}

QColor semanticColor(SemanticTier tier) {
	return semanticColor(currentTheme(), tier);
}

QString semanticColorHtml(SemanticTier tier) {
	return semanticColor(tier).name(QColor::HexRgb);
}

QChar statusGlyph(SemanticTier tier) {
	switch (tier) {
	case SemanticTier::Error:
		return QChar(0x2717);      // ✗（沿用 UVM 面板原有的 &#10007;）
	case SemanticTier::Warning:
		return QLatin1Char('!');
	case SemanticTier::Notice:
		return QChar(0x25CE);      // ◎
	case SemanticTier::Success:
		return QChar(0x2713);      // ✓
	case SemanticTier::Info:
		break;
	}
	return QChar();
}

QString statusIconHtml(SemanticTier tier) {
	const QChar glyph = statusGlyph(tier);
	if (glyph.isNull())
		return QString();
	// 图标走实体编号：富文本里直接放非 ASCII 字符在个别 Qt5 字体下会掉字。
	return QStringLiteral("<span style=\"color:%1; font-weight:600;\">&#%2;</span>")
		.arg(semanticColorHtml(tier)).arg(static_cast<unsigned int>(glyph.unicode()));
}

namespace {

QVector<CandidateTheme> makeCandidateThemes() {
	QVector<CandidateTheme> list;
	list.append({QStringLiteral("glass"), QStringLiteral("深色玻璃"),
		{rgb("#2b2f36"), rgb("#5a6270"), rgb("#ffffff"), rgb("#d8dee8"),
		 rgb("#7fc753"), rgb("#9aa3b2")}});
	list.append({QStringLiteral("paper"), QStringLiteral("浅色雅白"),
		{rgb("#fbfbfa"), rgb("#cfd3d8"), rgb("#1f2327"), rgb("#2d3339"),
		 rgb("#2b6cb0"), rgb("#6b7280")}});
	list.append({QStringLiteral("bean"), QStringLiteral("护眼豆沙绿"),
		{rgb("#e8f3e6"), rgb("#b9d3b6"), rgb("#26402a"), rgb("#3c5a40"),
		 rgb("#2e7d32"), rgb("#6b8a6f")}});
	list.append({QStringLiteral("sand"), QStringLiteral("暖沙米色"),
		{rgb("#f4ecd8"), rgb("#d8c9a8"), rgb("#3b3228"), rgb("#5a4c3c"),
		 rgb("#8a6200"), rgb("#8a7a63")}});
	list.append({QStringLiteral("mist"), QStringLiteral("雾霾蓝"),
		{rgb("#e8eef5"), rgb("#b9c8da"), rgb("#22303f"), rgb("#3a4c60"),
		 rgb("#2b5f8a"), rgb("#6b7c90")}});
	// 清风风格：独立视觉实现，只借鉴圆角、分隔线与半透明选中的视觉语言。
	list.append({QStringLiteral("qingfeng"), QStringLiteral("清风"),
		{rgb("#ffffff"), rgb("#e2e5eb"), rgb("#5a6072"), rgb("#4a4a4a"),
		 rgb("#676e79"), rgb("#676e79"), QColor(59, 130, 246, 26), rgb("#2563eb"),
		 QColor(0, 0, 0, 18), 12, false}});
	return list;
}

} // namespace

const QVector<CandidateTheme> &candidateThemes() {
	static const QVector<CandidateTheme> value = makeCandidateThemes();
	return value;
}

const CandidateTheme &candidateThemeById(const QString &id) {
	const QVector<CandidateTheme> &all = candidateThemes();
	for (const CandidateTheme &theme : all) {
		if (theme.id == id)
			return theme;
	}
	return all.first();
}

const Theme &themeById(const QString &id) {
	const QVector<Theme> &all = themes();
	for (const Theme &theme : all) {
		if (theme.id == id)
			return theme;
	}
	return all.first();
}


namespace {

bool darkWindow(const QPalette &palette) {
	return relativeLuminance(palette.color(QPalette::Window)) < 0.5;
}

} // namespace

/// 弱化但仍可读的文字色（禁用态用）：正文与底色混合后，再按 3:1 兜底。
/// 不用 palette(mid)——平台样式给的 mid 在米色/深色底上要么近乎看不见，要么和底色撞色。
QColor mutedTextColor(const QPalette &palette) {
	const QColor base = palette.color(QPalette::Window);
	return readableColor(blendColors(palette.color(QPalette::WindowText), base, 0.42),
		base, 3.0);
}

/// 悬停底色：深色主题明显提亮，浅色主题只提一档，避免出现「奶油底上一块系统灰」。
QColor hoverFillColor(const QPalette &palette) {
	const QColor button = palette.color(QPalette::Button);
	return darkWindow(palette) ? button.lighter(128) : button.lighter(107);
}

/// 按下/选中描边底色。
QColor pressedFillColor(const QPalette &palette) {
	const QColor button = palette.color(QPalette::Button);
	return darkWindow(palette) ? button.lighter(150) : button.darker(112);
}

namespace {

void stylePanelHeaderButtonImpl(QToolButton *button) {
	if (!button)
		return;
	button->setAutoRaise(true);
	button->setCursor(Qt::PointingHandCursor);
	// 一律用角色关键字：这些按钮只在创建时样式化一次，写死实色就会在主题切换后停在旧色上
	// （tst_main_window_tabs 的极性断言就是抓这条）。Light/Midlight/Dark/Mid 现在都由主题
	// 自己给全，所以 hover/pressed 不会再退回平台灰；禁用态用 placeholder-text（弱化但仍可读）。
	button->setStyleSheet(QStringLiteral(
		"QToolButton { border: 1px solid transparent; border-radius: 3px;"
		" padding: 1px 5px; background: transparent; color: palette(button-text); }"
		"QToolButton:hover { background: palette(midlight); border-color: palette(mid); }"
		"QToolButton:pressed { background: palette(mid); }"
		"QToolButton:checked { background: palette(highlight); color: palette(highlighted-text);"
		" border-color: palette(highlight); }"
		"QToolButton:disabled { color: palette(placeholder-text); }"));
}

} // namespace

void stylePanelHeaderButton(QToolButton *button) {
	stylePanelHeaderButtonImpl(button);
}

CompactToolButton::CompactToolButton(QWidget *parent)
	: QToolButton(parent) {
	setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
}

QSize CompactToolButton::sizeHint() const {
	const QFontMetrics metrics = fontMetrics();
	return QSize(metrics.horizontalAdvance(text()) + 12, qMax(20, metrics.height() + 6));
}

QSize CompactToolButton::minimumSizeHint() const { return sizeHint(); }

void styleMenuButton(QToolButton *button) {
	if (!button)
		return;
	stylePanelHeaderButton(button);
	button->setStyleSheet(button->styleSheet()
		+ QStringLiteral("QToolButton::menu-indicator { image: none; width: 0px; }"));
	button->setPopupMode(QToolButton::InstantPopup);
}

SplitMenuToolButton::SplitMenuToolButton(QWidget *parent)
	: QToolButton(parent) {
	setTextColor(palette().color(QPalette::ButtonText));
}

void SplitMenuToolButton::setTextColor(const QColor &color) {
	m_textColor = color;
	// 平台样式在按下/选中态会用不同文字角色画字（QSS color 压不住），把常见
	// 文字角色都钉成正文色，米色主题才不会出现浅字压浅底。
	QPalette fixed = palette();
	fixed.setColor(QPalette::WindowText, color);
	fixed.setColor(QPalette::Text, color);
	fixed.setColor(QPalette::ButtonText, color);
	fixed.setColor(QPalette::BrightText, color);
	fixed.setColor(QPalette::HighlightedText, color);
	setPalette(fixed);
	// 只抹掉系统指示器的边框、底色与图形，保留其占位宽度（sizeHint 已计入，
	// 文字不会被箭头压住）；▾ 由 paintEvent 自绘。
	setStyleSheet(QStringLiteral(
		"QToolBar#mainToolBar QToolButton { color: %1; }"
		"QToolBar#mainToolBar QToolButton:on { color: %1; }"
		"QToolBar#mainToolBar QToolButton:pressed { color: %1; }"
		"QToolBar#mainToolBar QToolButton:disabled { color: %2; }"
		"QToolButton::menu-button { border: none; background: transparent; }"
		"QToolButton::menu-indicator { image: none; }")
		.arg(color.name(),
			palette().color(QPalette::Disabled, QPalette::ButtonText).name()));
}

void SplitMenuToolButton::setPopupMenu(QMenu *menu) {
	m_menu = menu;
}

void SplitMenuToolButton::paintEvent(QPaintEvent *event) {
	QToolButton::paintEvent(event);
	// 按下态平台样式会用 HighlightedText 画文字（QSS color 也压不住，米色主题
	// 变成浅字压浅底）；这里用正常态选项把文字重画一遍，颜色与常态一致。
	if (isDown()) {
		QStyleOptionToolButton labelOpt;
		initStyleOption(&labelOpt);
		labelOpt.state &= ~(QStyle::State_Sunken | QStyle::State_On
			| QStyle::State_MouseOver);
		labelOpt.state |= QStyle::State_Raised;
		QPainter painter(this);
		style()->drawControl(QStyle::CE_ToolButtonLabel, &labelOpt, &painter, this);
	}
	QStyleOptionToolButton opt;
	initStyleOption(&opt);
	const QRect rect = style()->subControlRect(QStyle::CC_ToolButton, &opt,
		QStyle::SC_ToolButtonMenu, this);
	if (!rect.isValid() || rect.isEmpty())
		return;
	QPainter painter(this);
	const QPalette::ColorGroup group = isEnabled() ? QPalette::Normal : QPalette::Disabled;
	painter.setPen(group == QPalette::Normal ? m_textColor
		: palette().color(group, QPalette::ButtonText));
	// 与「书签 ▾」完全同款：同字符、同按钮字体字号，不缩号；行盒居中即与文字基线对齐。
	painter.drawText(rect, Qt::AlignCenter, QStringLiteral("▾"));
}

void SplitMenuToolButton::mousePressEvent(QMouseEvent *event) {
	// 自绘 ▾ 与点击区共用同一个 menu 子控件矩形；菜单自己 popup，不交给
	// QToolButton::showMenu（后者会把按钮置成 On 状态）。
	if (event->button() == Qt::LeftButton && m_menu) {
		QStyleOptionToolButton opt;
		initStyleOption(&opt);
		const QRect rect = style()->subControlRect(QStyle::CC_ToolButton, &opt,
			QStyle::SC_ToolButtonMenu, this);
		if (rect.isValid() && rect.contains(event->pos())) {
			if (m_menu->isVisible())
				m_menu->close();
			else
				m_menu->popup(mapToGlobal(QPoint(0, height())));
			event->accept();
			return;
		}
	}
	QToolButton::mousePressEvent(event);
}

namespace {

struct ToolBarCheckedColors {
	QColor accent;
	QColor text;
	QColor hover;
};

ToolBarCheckedColors toolBarCheckedColors(const QPalette &palette) {
	const QColor bar = palette.color(QPalette::Window);
	// Link 是各主题里最饱和的强调色；选择色（Highlight）在米色/浅色主题下常与
	// 工具栏底色几乎同色，单独使用会看不出按下状态。
	QColor accent = palette.color(QPalette::Link);
	if (contrastRatio(accent, bar) < 2.5)
		accent = palette.color(QPalette::Highlight);
	const bool lighten = relativeLuminance(bar) < 0.5;
	for (int i = 0; i < 20 && contrastRatio(accent, bar) < 2.5; ++i)
		accent = lighten ? accent.lighter(112) : accent.darker(112);
	const QColor white(Qt::white);
	const QColor black(Qt::black);
	const bool lightText = contrastRatio(accent, white) >= contrastRatio(accent, black);
	return {accent, lightText ? white : black,
		lightText ? accent.lighter(115) : accent.darker(112)};
}

} // namespace

QColor toolBarCheckedTextColor(const QPalette &palette) {
	return toolBarCheckedColors(palette).text;
}

QString toolBarCheckedStyleSheet(const QPalette &palette) {
	const ToolBarCheckedColors checked = toolBarCheckedColors(palette);
	const QColor bar = palette.color(QPalette::Window);
	return QStringLiteral(
		"QToolBar#mainToolBar { background: %4; border: none; }"
		"QToolBar#mainToolBar QToolButton { color: %5; }"
		"QToolBar#mainToolBar QToolButton:hover { background: %8; border-radius: 3px; }"
		"QToolBar#mainToolBar QToolButton:disabled { color: %6; }"
		"QToolBar#mainToolBar::separator { background: %7; width: 1px;"
		" margin: 2px 4px; }"
		// 选中规则的优先级必须高于上面的 `#mainToolBar QToolButton`，否则 QSS 的
		// color 会被普通态规则压掉（Fusion/Windows 样式下表现为深字压蓝底）。
		"QToolBar#mainToolBar QToolButton:checked { background: %1; color: %2;"
		" border-radius: 3px; }"
		"QToolBar#mainToolBar QToolButton:checked:hover { background: %3; }")
		.arg(checked.accent.name(), checked.text.name(), checked.hover.name(), bar.name(),
			palette.color(QPalette::WindowText).name(),
			mutedTextColor(palette).name(),
			palette.color(QPalette::Mid).name(),
			hoverFillColor(palette).name());
}

} // namespace svedit
