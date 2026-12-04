// libghostty-vt 的 C++ 薄封装：无界面终端内核 + 渲染快照。
// 只做宿主侧需要的状态访问（颜色/单元格/光标/滚动条/键编码/纯文本），不涉及窗口系统。
#pragma once

#include <ghostty/vt.h>

#include <QByteArray>
#include <QColor>
#include <QString>
#include <QStringList>
#include <QVector>
#include <Qt>

#include <functional>

namespace svedit {

class GhosttyTerminalEngine {
public:
	struct Cell {
		QString text;
		QColor fg;
		QColor bg;          // 无效表示用终端默认背景
		bool hasBg = false;
		bool bold = false;
		bool italic = false;
		bool underline = false;
		bool inverse = false;
		bool selected = false;
		bool wide = false;
		bool spacer = false; // 宽字符占位格：不绘制，也不推进列
	};

	struct Cursor {
		bool visible = false;
		bool hasPosition = false;
		int x = 0;
		int y = 0;
		int style = 0; // GhosttyCursorStyle
		bool wideTail = false;
	};

	struct Scrollbar {
		quint64 total = 0;
		quint64 offset = 0;
		quint64 len = 0;
	};

	struct Frame {
		int cols = 0;
		int rows = 0;
		QVector<QVector<Cell>> lines;
		Cursor cursor;
		QColor cursorColor;
	};

	using WriteHook = std::function<void(const QByteArray &)>;
	/// OSC 0/2 设置标题时回调（空串表示程序把标题清掉）。
	using TitleHook = std::function<void(const QString &title)>;
	/// OSC 7 / OSC 9 / OSC 1337 报告目录时回调；值是原始字符串（OSC 7 为 file:// URI，不解析）。
	using PwdHook = std::function<void(const QString &pwd)>;

	GhosttyTerminalEngine(int cols, int rows);
	~GhosttyTerminalEngine();
	GhosttyTerminalEngine(const GhosttyTerminalEngine &) = delete;
	GhosttyTerminalEngine &operator=(const GhosttyTerminalEngine &) = delete;

	bool isValid() const { return m_terminal != nullptr; }
	int cols() const { return m_cols; }
	int rows() const { return m_rows; }

	/// 终端对 pty 的应答（DA/DSR 等）经此回调写回。
	void setWriteHook(const WriteHook &hook);
	void setTitleHook(const TitleHook &hook) { m_titleHook = hook; }
	void setPwdHook(const PwdHook &hook) { m_pwdHook = hook; }
	/// 程序设置的标题（OSC 0/2）；未设置或已清空时为空串。
	QString title() const { return m_title; }
	/// 程序报告的目录原始值（OSC 7 为 file:// URI，未解析）；未设置时为空串。
	QString pwd() const { return m_pwd; }

	void feed(const QByteArray &bytes);
	void resize(int cols, int rows, int cellWidthPx, int cellHeightPx);

	/// palette16 是前 16 色（随主题明暗）；其余 240 色用标准 xterm 表。
	void setTheme(const QVector<QRgb> &palette16, QRgb defaultFg, QRgb defaultBg,
		int scrollbackLines = 10000);

	Frame frame();
	/// 单行快照：只读鼠标所在行，不重建整屏（hover 识别路径用）。
	struct LineSnapshot {
		int cols = 0;
		QStringList cells;       // 每列文本；宽字符只保留 leading cell
		QVector<bool> spacers;   // 宽字符占位格
		QStringList hyperlinks;  // 每列 OSC 8 URI，可空串
		QVector<int> charColumns;// 拼接文本中每个 QChar 对应的列
	};
	LineSnapshot viewportLine(int viewportY) const;
	/// 单格的 OSC 8 超链接 URI；没有则为空。
	QString hyperlinkAt(int viewportX, int viewportY) const;
	Scrollbar scrollbar() const;
	bool viewportActive() const;
	void scrollRows(qint64 delta);
	void scrollToRow(quint64 row);
	void scrollToBottom();

	/// 当前屏幕的纯文本（测试与状态展示用；不支持样式）。
	QString plainText() const;

	/// 选中视口内 (startX,startY) → (endX,endY) 的单元格范围（含两端）。
	bool selectViewportRange(int startX, int startY, int endX, int endY,
		bool rectangle = false);
	/// 选中屏幕坐标（含 scrollback，y 为 SCREEN 行）的矩形/线性范围。
	bool selectScreenRange(int startX, uint32_t startScreenY, int endX,
		uint32_t endScreenY, bool rectangle = false);
	/// 双击选词。
	bool selectWordAt(int viewportX, int viewportY);
	/// 全选可选中内容。
	bool selectAll();
	void clearSelection();
	bool hasSelection() const;
	/// 选中文本（plain、unwrap、trim），空串表示没有选区。
	QString selectionText() const;

	/// 把 Qt 按键编码成应写入 pty 的字节；text 是 QKeyEvent::text()。
	QByteArray encodeKey(int qtKey, Qt::KeyboardModifiers mods, const QString &text,
		bool repeat);

	/// 应用是否开启了鼠标上报（X10/normal/button/any-event 任一）。
	bool mouseTracking() const;
	/// 应用通过 OSC 22 请求的指针形状（GhosttyMouseShape；默认 DEFAULT）。
	int mouseShape() const;
	/// 把鼠标事件编码成应用请求的格式（SGR/UTF8/URXVT/X10）。
	QByteArray encodeMouse(GhosttyMouseAction action, GhosttyMouseButton button,
		int xPx, int yPx, Qt::KeyboardModifiers mods, bool anyButtonPressed,
		bool clearButton, int screenWidth, int screenHeight, int cellWidth,
		int cellHeight);

private:
	static void writePtyThunk(GhosttyTerminal terminal, void *userdata,
		const uint8_t *data, size_t len);
	static void titleChangedThunk(GhosttyTerminal terminal, void *userdata);
	static void pwdChangedThunk(GhosttyTerminal terminal, void *userdata);
	/// 读取 GHOSTTY_TERMINAL_DATA_* 的借用字符串；失效或空值时返回空串。
	QString dataString(GhosttyTerminalData data) const;
	bool viewportGridRef(int x, int y, GhosttyGridRef *ref) const;
	bool screenGridRef(int x, uint32_t y, GhosttyGridRef *ref) const;
	bool applySelection(const GhosttySelection &selection);

	GhosttyTerminal m_terminal = nullptr;
	GhosttyRenderState m_render = nullptr;
	GhosttyRenderStateRowIterator m_rowIter = nullptr;
	GhosttyRenderStateRowCells m_cells = nullptr;
	GhosttyKeyEncoder m_encoder = nullptr;
	GhosttyKeyEvent m_keyEvent = nullptr;
	GhosttyMouseEncoder m_mouseEncoder = nullptr;
	GhosttyMouseEvent m_mouseEvent = nullptr;
	WriteHook m_write;
	TitleHook m_titleHook;
	PwdHook m_pwdHook;
	QString m_title;
	QString m_pwd;
	GhosttyColorRgb m_palette[256] = {};
	GhosttyColorRgb m_defaultFgRgb = {};
	GhosttyColorRgb m_defaultBgRgb = {};
	size_t m_scrollbackLines = 10000;
	QVector<QRgb> m_palette16;
	QColor m_defaultFg;
	QColor m_defaultBg;
	int m_cols = 80;
	int m_rows = 24;
};

} // namespace svedit