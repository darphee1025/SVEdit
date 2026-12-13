#include "terminal/GhosttyTerminalEngine.h"

#include "terminal/TerminalTheme.h"

#include <algorithm>
#include <cstring>

namespace svedit {

namespace {

QColor toColor(const GhosttyColorRgb &rgb)
{
	return QColor(rgb.r, rgb.g, rgb.b);
}

GhosttyColorRgb toRgb(QRgb rgb)
{
	GhosttyColorRgb out {};
	out.r = static_cast<uint8_t>(qRed(rgb));
	out.g = static_cast<uint8_t>(qGreen(rgb));
	out.b = static_cast<uint8_t>(qBlue(rgb));
	return out;
}

/// 标准 xterm 256 色表；前 16 色由主题覆盖。
GhosttyColorRgb standardPaletteColor(int index)
{
	GhosttyColorRgb out {};
	static const uint8_t base[16][3] = {
		{0, 0, 0}, {205, 0, 0}, {0, 205, 0}, {205, 205, 0},
		{0, 0, 238}, {205, 0, 205}, {0, 205, 205}, {229, 229, 229},
		{127, 127, 127}, {255, 0, 0}, {0, 255, 0}, {255, 255, 0},
		{92, 92, 255}, {255, 0, 255}, {0, 255, 255}, {255, 255, 255}};
	if (index < 16) {
		out.r = base[index][0];
		out.g = base[index][1];
		out.b = base[index][2];
		return out;
	}
	if (index < 232) {
		static const uint8_t steps[6] = {0, 95, 135, 175, 215, 255};
		const int i = index - 16;
		out.r = steps[i / 36];
		out.g = steps[(i / 6) % 6];
		out.b = steps[i % 6];
		return out;
	}
	const uint8_t level = static_cast<uint8_t>(8 + (index - 232) * 10);
	out.r = level;
	out.g = level;
	out.b = level;
	return out;
}

GhosttyKey ghosttyKeyForQt(int key)
{
	if (key >= Qt::Key_A && key <= Qt::Key_Z)
		return static_cast<GhosttyKey>(GHOSTTY_KEY_A + (key - Qt::Key_A));
	if (key >= Qt::Key_0 && key <= Qt::Key_9)
		return static_cast<GhosttyKey>(GHOSTTY_KEY_DIGIT_0 + (key - Qt::Key_0));
	if (key >= Qt::Key_F1 && key <= Qt::Key_F12)
		return static_cast<GhosttyKey>(GHOSTTY_KEY_F1 + (key - Qt::Key_F1));
	switch (key) {
	case Qt::Key_Return:
	case Qt::Key_Enter:
		return GHOSTTY_KEY_ENTER;
	case Qt::Key_Backspace:
		return GHOSTTY_KEY_BACKSPACE;
	case Qt::Key_Tab:
	case Qt::Key_Backtab:
		return GHOSTTY_KEY_TAB;
	case Qt::Key_Escape:
		return GHOSTTY_KEY_ESCAPE;
	case Qt::Key_Space:
		return GHOSTTY_KEY_SPACE;
	case Qt::Key_Delete:
		return GHOSTTY_KEY_DELETE;
	case Qt::Key_Home:
		return GHOSTTY_KEY_HOME;
	case Qt::Key_End:
		return GHOSTTY_KEY_END;
	case Qt::Key_Insert:
		return GHOSTTY_KEY_INSERT;
	case Qt::Key_PageUp:
		return GHOSTTY_KEY_PAGE_UP;
	case Qt::Key_PageDown:
		return GHOSTTY_KEY_PAGE_DOWN;
	case Qt::Key_Up:
		return GHOSTTY_KEY_ARROW_UP;
	case Qt::Key_Down:
		return GHOSTTY_KEY_ARROW_DOWN;
	case Qt::Key_Left:
		return GHOSTTY_KEY_ARROW_LEFT;
	case Qt::Key_Right:
		return GHOSTTY_KEY_ARROW_RIGHT;
	case Qt::Key_Minus:
		return GHOSTTY_KEY_MINUS;
	case Qt::Key_Equal:
		return GHOSTTY_KEY_EQUAL;
	case Qt::Key_BracketLeft:
		return GHOSTTY_KEY_BRACKET_LEFT;
	case Qt::Key_BracketRight:
		return GHOSTTY_KEY_BRACKET_RIGHT;
	case Qt::Key_Backslash:
		return GHOSTTY_KEY_BACKSLASH;
	case Qt::Key_Semicolon:
		return GHOSTTY_KEY_SEMICOLON;
	case Qt::Key_Apostrophe:
		return GHOSTTY_KEY_QUOTE;
	case Qt::Key_Comma:
		return GHOSTTY_KEY_COMMA;
	case Qt::Key_Period:
		return GHOSTTY_KEY_PERIOD;
	case Qt::Key_Slash:
		return GHOSTTY_KEY_SLASH;
	case Qt::Key_QuoteLeft:
		return GHOSTTY_KEY_BACKQUOTE;
	default:
		return GHOSTTY_KEY_UNIDENTIFIED;
	}
}

GhosttyMods ghosttyModsForQt(Qt::KeyboardModifiers mods)
{
	GhosttyMods out = 0;
	if (mods.testFlag(Qt::ShiftModifier))
		out |= GHOSTTY_MODS_SHIFT;
	if (mods.testFlag(Qt::ControlModifier))
		out |= GHOSTTY_MODS_CTRL;
	if (mods.testFlag(Qt::AltModifier))
		out |= GHOSTTY_MODS_ALT;
	if (mods.testFlag(Qt::MetaModifier))
		out |= GHOSTTY_MODS_SUPER;
	return out;
}

QString codepointsToQString(const uint32_t *codepoints, size_t count)
{
	QString text;
	for (size_t i = 0; i < count; ++i) {
		const uint codepoint = codepoints[i];
		if (QChar::requiresSurrogates(codepoint)) {
			text.append(QChar(QChar::highSurrogate(codepoint)));
			text.append(QChar(QChar::lowSurrogate(codepoint)));
		} else {
			text.append(QChar(static_cast<ushort>(codepoint)));
		}
	}
	return text;
}

QString graphemesQString(GhosttyRenderStateRowCells cells, uint32_t codepointCount)
{
	uint32_t codepoints[32];
	GhosttyCodepointBuffer buffer {};
	buffer.ptr = codepoints;
	buffer.cap = sizeof(codepoints) / sizeof(codepoints[0]);
	if (codepointCount <= buffer.cap
		&& ghostty_render_state_row_cells_get(cells,
			GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_BUF, &buffer)
			== GHOSTTY_SUCCESS) {
		const size_t count = buffer.len < buffer.cap ? buffer.len : buffer.cap;
		return codepointsToQString(codepoints, count);
	}
	// 超长组合串：改走 UTF-8 缓冲。
	GhosttyBuffer needed {};
	if (ghostty_render_state_row_cells_get(cells,
			GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8, &needed)
		!= GHOSTTY_OUT_OF_SPACE) {
		return QString();
	}
	QByteArray bytes(static_cast<int>(needed.len), '\0');
	GhosttyBuffer out {};
	out.ptr = reinterpret_cast<uint8_t *>(bytes.data());
	out.cap = static_cast<size_t>(bytes.size());
	if (ghostty_render_state_row_cells_get(cells,
			GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_UTF8, &out)
		!= GHOSTTY_SUCCESS) {
		return QString();
	}
	return QString::fromUtf8(bytes.constData(), static_cast<int>(out.len));
}

} // namespace

GhosttyTerminalEngine::GhosttyTerminalEngine(int cols, int rows)
	: m_cols(qMax(2, cols))
	, m_rows(qMax(2, rows)) {
	if (ghostty_terminal_new(nullptr, &m_terminal,
			static_cast<uint16_t>(m_cols), static_cast<uint16_t>(m_rows))
		!= GHOSTTY_SUCCESS) {
		m_terminal = nullptr;
		return;
	}
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_USERDATA, this);
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_WRITE_PTY,
		reinterpret_cast<const void *>(&GhosttyTerminalEngine::writePtyThunk));
	// 标题与目录由程序用 OSC 主动上报（vim/make/ssh/tmux 都会发 OSC 2），本地没有替代来源。
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_TITLE_CHANGED,
		reinterpret_cast<const void *>(&GhosttyTerminalEngine::titleChangedThunk));
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_PWD_CHANGED,
		reinterpret_cast<const void *>(&GhosttyTerminalEngine::pwdChangedThunk));
	if (ghostty_render_state_new(nullptr, &m_render) != GHOSTTY_SUCCESS
		|| ghostty_render_state_row_iterator_new(nullptr, &m_rowIter)
			!= GHOSTTY_SUCCESS
		|| ghostty_render_state_row_cells_new(nullptr, &m_cells)
			!= GHOSTTY_SUCCESS
		|| ghostty_key_encoder_new(nullptr, &m_encoder) != GHOSTTY_SUCCESS
		|| ghostty_key_event_new(nullptr, &m_keyEvent) != GHOSTTY_SUCCESS
		|| ghostty_mouse_encoder_new(nullptr, &m_mouseEncoder) != GHOSTTY_SUCCESS
		|| ghostty_mouse_event_new(nullptr, &m_mouseEvent) != GHOSTTY_SUCCESS) {
		return;
	}
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES,
		&m_scrollbackLines);
}

GhosttyTerminalEngine::~GhosttyTerminalEngine()
{
	if (m_mouseEvent)
		ghostty_mouse_event_free(m_mouseEvent);
	if (m_mouseEncoder)
		ghostty_mouse_encoder_free(m_mouseEncoder);
	if (m_keyEvent)
		ghostty_key_event_free(m_keyEvent);
	if (m_encoder)
		ghostty_key_encoder_free(m_encoder);
	if (m_cells)
		ghostty_render_state_row_cells_free(m_cells);
	if (m_rowIter)
		ghostty_render_state_row_iterator_free(m_rowIter);
	if (m_render)
		ghostty_render_state_free(m_render);
	if (m_terminal)
		ghostty_terminal_free(m_terminal);
}

void GhosttyTerminalEngine::setWriteHook(const WriteHook &hook)
{
	m_write = hook;
}

void GhosttyTerminalEngine::writePtyThunk(GhosttyTerminal, void *userdata,
	const uint8_t *data, size_t len)
{
	auto *engine = static_cast<GhosttyTerminalEngine *>(userdata);
	if (!engine || !engine->m_write || !data || len == 0)
		return;
	engine->m_write(QByteArray(reinterpret_cast<const char *>(data),
		static_cast<int>(len)));
}

void GhosttyTerminalEngine::titleChangedThunk(GhosttyTerminal, void *userdata)
{
	auto *engine = static_cast<GhosttyTerminalEngine *>(userdata);
	if (!engine)
		return;
	const QString title = engine->dataString(GHOSTTY_TERMINAL_DATA_TITLE);
	if (title == engine->m_title)
		return;
	engine->m_title = title;
	if (engine->m_titleHook)
		engine->m_titleHook(title);
}

void GhosttyTerminalEngine::pwdChangedThunk(GhosttyTerminal, void *userdata)
{
	auto *engine = static_cast<GhosttyTerminalEngine *>(userdata);
	if (!engine)
		return;
	const QString pwd = engine->dataString(GHOSTTY_TERMINAL_DATA_PWD);
	if (pwd == engine->m_pwd)
		return;
	engine->m_pwd = pwd;
	if (engine->m_pwdHook)
		engine->m_pwdHook(pwd);
}

/// 借用的 UTF-8 字符串；指针有效期到下一次改动终端的调用，所以立刻拷成 QString。
QString GhosttyTerminalEngine::dataString(GhosttyTerminalData data) const
{
	if (!m_terminal)
		return QString();
	GhosttyString string {};
	if (ghostty_terminal_get(m_terminal, data, &string) != GHOSTTY_SUCCESS)
		return QString();
	if (!string.ptr || string.len == 0)
		return QString();
	return QString::fromUtf8(reinterpret_cast<const char *>(string.ptr),
		static_cast<int>(string.len));
}

void GhosttyTerminalEngine::feed(const QByteArray &bytes)
{
	if (!m_terminal || bytes.isEmpty())
		return;
	ghostty_terminal_vt_write(m_terminal,
		reinterpret_cast<const uint8_t *>(bytes.constData()),
		static_cast<size_t>(bytes.size()));
}

void GhosttyTerminalEngine::resize(int cols, int rows, int cellWidthPx,
	int cellHeightPx)
{
	if (!m_terminal)
		return;
	m_cols = qMax(2, cols);
	m_rows = qMax(2, rows);
	ghostty_terminal_resize(m_terminal, static_cast<uint16_t>(m_cols),
		static_cast<uint16_t>(m_rows),
		static_cast<uint32_t>(qMax(1, cellWidthPx)),
		static_cast<uint32_t>(qMax(1, cellHeightPx)));
}

void GhosttyTerminalEngine::setTheme(const QVector<QRgb> &palette16,
	QRgb defaultFg, QRgb defaultBg, int scrollbackLines)
{
	m_palette16 = palette16;
	m_defaultFg = QColor(defaultFg);
	m_defaultBg = QColor(defaultBg);
	if (!m_terminal)
		return;
	const QColor background(defaultBg);
	for (int i = 0; i < 256; ++i) {
		GhosttyColorRgb rgb = i < palette16.size() ? toRgb(palette16.at(i))
												   : standardPaletteColor(i);
		// LS_COLORS 常把符号链接/目录写成 38;5;51、38;5;27 这类 256 色；
		// xterm 基表里的高亮青色在米色底上仅约 1:1 对比度，必须按当前底色压暗。
		const QColor readable = terminalReadableColor(
			QColor(rgb.r, rgb.g, rgb.b), background);
		m_palette[i] = toRgb(readable.rgb());
	}
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_COLOR_PALETTE,
		m_palette);
	m_defaultFgRgb = toRgb(defaultFg);
	m_defaultBgRgb = toRgb(defaultBg);
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_COLOR_FOREGROUND,
		&m_defaultFgRgb);
	ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_COLOR_BACKGROUND,
		&m_defaultBgRgb);
	if (scrollbackLines > 0) {
		m_scrollbackLines = static_cast<size_t>(scrollbackLines);
		ghostty_terminal_set(m_terminal,
			GHOSTTY_TERMINAL_OPT_SCROLLBACK_MAX_LINES, &m_scrollbackLines);
	}
}

GhosttyTerminalEngine::Frame GhosttyTerminalEngine::frame()
{
	Frame result;
	if (!m_terminal || !m_render)
		return result;
	if (ghostty_render_state_update(m_render, m_terminal) != GHOSTTY_SUCCESS)
		return result;

	uint16_t cols = 0;
	uint16_t rows = 0;
	ghostty_render_state_get(m_render, GHOSTTY_RENDER_STATE_DATA_COLS, &cols);
	ghostty_render_state_get(m_render, GHOSTTY_RENDER_STATE_DATA_ROWS, &rows);
	result.cols = cols;
	result.rows = rows;
	result.lines.resize(rows);
	for (int y = 0; y < rows; ++y)
		result.lines[y].resize(cols);

	GhosttyRenderStateColors colors = GHOSTTY_INIT_SIZED(GhosttyRenderStateColors);
	if (ghostty_render_state_get(m_render,
			GHOSTTY_RENDER_STATE_DATA_COLORS, &colors) != GHOSTTY_SUCCESS) {
		colors.foreground = toRgb(m_defaultFg.rgb());
		colors.background = toRgb(m_defaultBg.rgb());
	}

	GhosttyRenderStateRowIterator rowIter = m_rowIter;
	if (ghostty_render_state_get(m_render,
			GHOSTTY_RENDER_STATE_DATA_ROW_ITERATOR, &rowIter) != GHOSTTY_SUCCESS) {
		return result;
	}
	while (ghostty_render_state_row_iterator_next(rowIter)) {
		int32_t y = 0;
		ghostty_render_state_row_get(rowIter,
			GHOSTTY_RENDER_STATE_ROW_DATA_VIEWPORT_Y, &y);
		if (y < 0 || y >= rows)
			continue;
		GhosttyRenderStateRowCells cells = m_cells;
		if (ghostty_render_state_row_get(rowIter,
				GHOSTTY_RENDER_STATE_ROW_DATA_CELLS, &cells) != GHOSTTY_SUCCESS) {
			continue;
		}
		int col = 0;
		while (col < cols && ghostty_render_state_row_cells_next(cells)) {
			Cell cell;

			uint32_t graphemeCount = 0;
			ghostty_render_state_row_cells_get(cells,
				GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_GRAPHEMES_LEN,
				&graphemeCount);

			GhosttyStyle style {};
			ghostty_render_state_row_cells_get(cells,
				GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_STYLE, &style);
			cell.bold = (style.flags & GHOSTTY_STYLE_FLAG_BOLD) != 0;
			cell.italic = (style.flags & GHOSTTY_STYLE_FLAG_ITALIC) != 0;
			cell.inverse = (style.flags & GHOSTTY_STYLE_FLAG_INVERSE) != 0;
			cell.underline = GHOSTTY_STYLE_UNDERLINE(style)
				!= GHOSTTY_SGR_UNDERLINE_NONE;

			bool selected = false;
			if (ghostty_render_state_row_cells_get(cells,
					GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_SELECTED, &selected)
				== GHOSTTY_SUCCESS) {
				cell.selected = selected;
			}

			GhosttyCell raw {};
			GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
			if (ghostty_render_state_row_cells_get(cells,
					GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_RAW, &raw)
				== GHOSTTY_SUCCESS) {
				ghostty_cell_get(raw, GHOSTTY_CELL_DATA_WIDE, &wide);
			}
			if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL
				|| wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) {
				cell.spacer = true;
				result.lines[y][col] = cell;
				continue; // 宽字符已经占了两列，占位格不再推进
			}
			cell.wide = wide == GHOSTTY_CELL_WIDE_WIDE;

			if (graphemeCount > 0)
				cell.text = graphemesQString(cells, graphemeCount);

			GhosttyColorRgb fg = colors.foreground;
			const bool hasFg = ghostty_render_state_row_cells_get(cells,
				GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_FG_COLOR, &fg)
				== GHOSTTY_SUCCESS;
			if (cell.bold && style.fg_color.tag == GHOSTTY_STYLE_COLOR_PALETTE) {
				const uint32_t index = style.fg_color.value.palette;
				if (index < 8)
					fg = colors.palette[index + 8];
			} else if (!hasFg) {
				fg = colors.foreground;
			}
			cell.fg = toColor(fg);

			GhosttyColorRgb bg = colors.background;
			if (ghostty_render_state_row_cells_get(cells,
					GHOSTTY_RENDER_STATE_ROW_CELLS_DATA_BG_COLOR, &bg)
				== GHOSTTY_SUCCESS) {
				cell.hasBg = true;
			}
			cell.bg = toColor(bg);
			if (cell.inverse) {
				const QColor swapped = cell.fg;
				cell.fg = cell.bg;
				cell.bg = swapped;
				cell.hasBg = true;
			}

			result.lines[y][col] = cell;
			col += cell.wide ? 2 : 1;
		}
	}

	GhosttyRenderStateCursor cursor = GHOSTTY_INIT_SIZED(GhosttyRenderStateCursor);
	if (ghostty_render_state_get(m_render,
			GHOSTTY_RENDER_STATE_DATA_CURSOR, &cursor) == GHOSTTY_SUCCESS) {
		result.cursor.visible = cursor.visible && cursor.viewport_has_value;
		result.cursor.hasPosition = cursor.viewport_has_value;
		result.cursor.x = cursor.viewport_x;
		result.cursor.y = cursor.viewport_y;
		result.cursor.style = static_cast<int>(cursor.visual_style);
		result.cursor.wideTail = cursor.wide_tail;
	}
	GhosttyColorRgb cursorRgb {};
	if (ghostty_render_state_get(m_render,
			GHOSTTY_RENDER_STATE_DATA_COLOR_CURSOR, &cursorRgb) == GHOSTTY_SUCCESS) {
		result.cursorColor = toColor(cursorRgb);
	} else {
		result.cursorColor = m_defaultFg;
	}

	ghostty_render_state_clean(m_render);
	return result;
}

GhosttyTerminalEngine::LineSnapshot GhosttyTerminalEngine::viewportLine(
	int viewportY) const
{
	LineSnapshot out;
	if (!m_terminal)
		return out;
	out.cols = m_cols;
	out.cells.clear();
	out.hyperlinks.clear();
	for (int i = 0; i < out.cols; ++i) {
		out.cells.append(QString());
		out.hyperlinks.append(QString());
	}
	out.spacers.fill(false, out.cols);
	const int y = std::clamp(viewportY, 0, std::max(0, m_rows - 1));
	for (int x = 0; x < m_cols; ++x) {
		GhosttyGridRef ref {};
		if (!viewportGridRef(x, y, &ref))
			continue;
		GhosttyCell cell {};
		if (ghostty_grid_ref_cell(&ref, &cell) != GHOSTTY_SUCCESS)
			continue;
		GhosttyCellWide wide = GHOSTTY_CELL_WIDE_NARROW;
		ghostty_cell_get(cell, GHOSTTY_CELL_DATA_WIDE, &wide);
		if (wide == GHOSTTY_CELL_WIDE_SPACER_TAIL
			|| wide == GHOSTTY_CELL_WIDE_SPACER_HEAD) {
			out.spacers[x] = true;
			continue;
		}
		uint32_t stack[16];
		size_t count = 0;
		const GhosttyResult result = ghostty_grid_ref_graphemes(&ref, stack,
			sizeof(stack) / sizeof(stack[0]), &count);
		QString text;
		if (result == GHOSTTY_SUCCESS && count > 0) {
			text = codepointsToQString(stack, count);
		} else if (result == GHOSTTY_OUT_OF_SPACE && count > 0 && count <= 64) {
			QVector<uint32_t> heap(static_cast<int>(count));
			if (ghostty_grid_ref_graphemes(&ref, heap.data(),
					static_cast<size_t>(heap.size()), &count) == GHOSTTY_SUCCESS) {
				text = codepointsToQString(heap.constData(), count);
			}
		}
		out.cells[x] = text;
		for (int i = 0; i < text.size(); ++i)
			out.charColumns.append(x);

		size_t length = 0;
		if (ghostty_grid_ref_hyperlink_uri(&ref, nullptr, 0, &length)
				== GHOSTTY_OUT_OF_SPACE
			&& length > 0 && length <= 4096) {
			QByteArray bytes(static_cast<int>(length), '\0');
			if (ghostty_grid_ref_hyperlink_uri(&ref,
					reinterpret_cast<uint8_t *>(bytes.data()),
					static_cast<size_t>(bytes.size()), &length)
				== GHOSTTY_SUCCESS) {
				out.hyperlinks[x] = QString::fromUtf8(bytes.constData(),
					static_cast<int>(length));
			}
		}
	}
	return out;
}

QString GhosttyTerminalEngine::hyperlinkAt(int viewportX, int viewportY) const
{
	GhosttyGridRef ref {};
	if (!viewportGridRef(viewportX, viewportY, &ref))
		return QString();
	size_t length = 0;
	if (ghostty_grid_ref_hyperlink_uri(&ref, nullptr, 0, &length)
			!= GHOSTTY_OUT_OF_SPACE
		|| length == 0 || length > 4096) {
		return QString();
	}
	QByteArray bytes(static_cast<int>(length), '\0');
	if (ghostty_grid_ref_hyperlink_uri(&ref,
			reinterpret_cast<uint8_t *>(bytes.data()),
			static_cast<size_t>(bytes.size()), &length) != GHOSTTY_SUCCESS) {
		return QString();
	}
	return QString::fromUtf8(bytes.constData(), static_cast<int>(length));
}

GhosttyTerminalEngine::Scrollbar GhosttyTerminalEngine::scrollbar() const
{
	Scrollbar out;
	if (!m_terminal)
		return out;
	GhosttyTerminalScrollbar bar {};
	if (ghostty_terminal_get(m_terminal, GHOSTTY_TERMINAL_DATA_SCROLLBAR, &bar)
		== GHOSTTY_SUCCESS) {
		out.total = bar.total;
		out.offset = bar.offset;
		out.len = bar.len;
	}
	return out;
}

bool GhosttyTerminalEngine::viewportActive() const
{
	if (!m_terminal)
		return true;
	bool active = true;
	if (ghostty_terminal_get(m_terminal, GHOSTTY_TERMINAL_DATA_VIEWPORT_ACTIVE,
			&active) != GHOSTTY_SUCCESS) {
		return true;
	}
	return active;
}

void GhosttyTerminalEngine::scrollRows(qint64 delta)
{
	if (!m_terminal || delta == 0)
		return;
	GhosttyTerminalScrollViewport viewport {};
	viewport.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_DELTA;
	viewport.value.delta = static_cast<intptr_t>(delta);
	ghostty_terminal_scroll_viewport(m_terminal, viewport);
}

void GhosttyTerminalEngine::scrollToRow(quint64 row)
{
	if (!m_terminal)
		return;
	GhosttyTerminalScrollViewport viewport {};
	viewport.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_ROW;
	viewport.value.row = static_cast<size_t>(row);
	ghostty_terminal_scroll_viewport(m_terminal, viewport);
}

void GhosttyTerminalEngine::scrollToBottom()
{
	if (!m_terminal)
		return;
	GhosttyTerminalScrollViewport viewport {};
	viewport.tag = GHOSTTY_TERMINAL_SCROLL_VIEWPORT_BOTTOM;
	viewport.value.row = 0;
	ghostty_terminal_scroll_viewport(m_terminal, viewport);
}


bool GhosttyTerminalEngine::viewportGridRef(int x, int y, GhosttyGridRef *ref) const
{
	if (!m_terminal || !ref)
		return false;
	GhosttyPoint point {};
	point.tag = GHOSTTY_POINT_TAG_VIEWPORT;
	point.value.coordinate.x = static_cast<uint16_t>(
		std::clamp(x, 0, std::max(0, m_cols - 1)));
	point.value.coordinate.y = static_cast<uint32_t>(
		std::clamp(y, 0, std::max(0, m_rows - 1)));
	return ghostty_terminal_grid_ref(m_terminal, point, ref) == GHOSTTY_SUCCESS;
}

bool GhosttyTerminalEngine::applySelection(const GhosttySelection &selection)
{
	if (!m_terminal)
		return false;
	return ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_SELECTION,
		&selection) == GHOSTTY_SUCCESS;
}

bool GhosttyTerminalEngine::screenGridRef(int x, uint32_t y, GhosttyGridRef *ref) const
{
	if (!m_terminal || !ref)
		return false;
	GhosttyPoint point {};
	point.tag = GHOSTTY_POINT_TAG_SCREEN;
	point.value.coordinate.x = static_cast<uint16_t>(
		std::clamp(x, 0, std::max(0, m_cols - 1)));
	point.value.coordinate.y = y;
	return ghostty_terminal_grid_ref(m_terminal, point, ref) == GHOSTTY_SUCCESS;
}

bool GhosttyTerminalEngine::selectViewportRange(int startX, int startY, int endX,
	int endY, bool rectangle)
{
	GhosttyGridRef start {};
	GhosttyGridRef end {};
	if (!viewportGridRef(startX, startY, &start)
		|| !viewportGridRef(endX, endY, &end)) {
		return false;
	}
	GhosttySelection selection {};
	selection.start = start;
	selection.end = end;
	selection.rectangle = rectangle;
	return applySelection(selection);
}

bool GhosttyTerminalEngine::selectScreenRange(int startX, uint32_t startScreenY,
	int endX, uint32_t endScreenY, bool rectangle)
{
	GhosttyGridRef start {};
	GhosttyGridRef end {};
	if (!screenGridRef(startX, startScreenY, &start)
		|| !screenGridRef(endX, endScreenY, &end)) {
		return false;
	}
	GhosttySelection selection {};
	selection.start = start;
	selection.end = end;
	selection.rectangle = rectangle;
	return applySelection(selection);
}

bool GhosttyTerminalEngine::selectWordAt(int viewportX, int viewportY)
{
	GhosttyGridRef ref {};
	if (!viewportGridRef(viewportX, viewportY, &ref))
		return false;
	GhosttyTerminalSelectWordOptions options =
		GHOSTTY_INIT_SIZED(GhosttyTerminalSelectWordOptions);
	options.ref = ref;
	GhosttySelection selection {};
	if (ghostty_terminal_select_word(m_terminal, &options, &selection)
		!= GHOSTTY_SUCCESS) {
		return false;
	}
	return applySelection(selection);
}

bool GhosttyTerminalEngine::selectAll()
{
	if (!m_terminal)
		return false;
	GhosttySelection selection {};
	if (ghostty_terminal_select_all(m_terminal, &selection) != GHOSTTY_SUCCESS)
		return false;
	return applySelection(selection);
}

void GhosttyTerminalEngine::clearSelection()
{
	if (m_terminal)
		ghostty_terminal_set(m_terminal, GHOSTTY_TERMINAL_OPT_SELECTION, nullptr);
}

bool GhosttyTerminalEngine::hasSelection() const
{
	if (!m_terminal)
		return false;
	GhosttySelection selection {};
	return ghostty_terminal_get(m_terminal, GHOSTTY_TERMINAL_DATA_SELECTION,
		&selection) == GHOSTTY_SUCCESS;
}

QString GhosttyTerminalEngine::selectionText() const
{
	if (!m_terminal)
		return QString();
	GhosttySelection selection {};
	if (ghostty_terminal_get(m_terminal, GHOSTTY_TERMINAL_DATA_SELECTION,
			&selection) != GHOSTTY_SUCCESS) {
		return QString();
	}
	GhosttyFormatter formatter = nullptr;
	if (ghostty_formatter_terminal_new(nullptr, &formatter, m_terminal)
		!= GHOSTTY_SUCCESS) {
		return QString();
	}
	bool unwrap = true;
	ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_UNWRAP, &unwrap);
	ghostty_formatter_set(formatter, GHOSTTY_FORMATTER_OPT_SELECTION, &selection);
	uint8_t *buffer = nullptr;
	size_t length = 0;
	QString text;
	if (ghostty_formatter_format_alloc(formatter, nullptr, &buffer, &length)
		== GHOSTTY_SUCCESS) {
		text = QString::fromUtf8(reinterpret_cast<const char *>(buffer),
			static_cast<int>(length));
		ghostty_free(nullptr, buffer, length);
	}
	ghostty_formatter_free(formatter);
	return text;
}

QString GhosttyTerminalEngine::plainText() const
{
	if (!m_terminal)
		return QString();
	GhosttyFormatter formatter = nullptr;
	if (ghostty_formatter_terminal_new(nullptr, &formatter, m_terminal)
		!= GHOSTTY_SUCCESS) {
		return QString();
	}
	uint8_t *buffer = nullptr;
	size_t length = 0;
	QString text;
	if (ghostty_formatter_format_alloc(formatter, nullptr, &buffer, &length)
		== GHOSTTY_SUCCESS) {
		text = QString::fromUtf8(reinterpret_cast<const char *>(buffer),
			static_cast<int>(length));
		ghostty_free(nullptr, buffer, length);
	}
	ghostty_formatter_free(formatter);
	return text;
}

bool GhosttyTerminalEngine::mouseTracking() const
{
	if (!m_terminal)
		return false;
	bool tracking = false;
	if (ghostty_terminal_get(m_terminal, GHOSTTY_TERMINAL_DATA_MOUSE_TRACKING,
			&tracking) != GHOSTTY_SUCCESS) {
		return false;
	}
	return tracking;
}

int GhosttyTerminalEngine::mouseShape() const
{
	if (!m_terminal)
		return GHOSTTY_MOUSE_SHAPE_DEFAULT;
	GhosttyMouseShape shape = GHOSTTY_MOUSE_SHAPE_DEFAULT;
	if (ghostty_terminal_get(m_terminal, GHOSTTY_TERMINAL_DATA_MOUSE_SHAPE,
			&shape) != GHOSTTY_SUCCESS) {
		return GHOSTTY_MOUSE_SHAPE_DEFAULT;
	}
	return static_cast<int>(shape);
}

QByteArray GhosttyTerminalEngine::encodeMouse(GhosttyMouseAction action,
	GhosttyMouseButton button, int xPx, int yPx, Qt::KeyboardModifiers mods,
	bool anyButtonPressed, bool clearButton, int screenWidth, int screenHeight,
	int cellWidth, int cellHeight)
{
	if (!m_terminal || !m_mouseEncoder || !m_mouseEvent)
		return QByteArray();
	ghostty_mouse_encoder_set_from_terminal(m_mouseEncoder, m_terminal);

	GhosttyMouseEncoderSize size {};
	size.size = sizeof(GhosttyMouseEncoderSize);
	size.screen_width = static_cast<uint32_t>(std::max(1, screenWidth));
	size.screen_height = static_cast<uint32_t>(std::max(1, screenHeight));
	size.cell_width = static_cast<uint32_t>(std::max(1, cellWidth));
	size.cell_height = static_cast<uint32_t>(std::max(1, cellHeight));
	ghostty_mouse_encoder_set(m_mouseEncoder, GHOSTTY_MOUSE_ENCODER_OPT_SIZE,
		&size);
	bool anyPressed = anyButtonPressed;
	ghostty_mouse_encoder_set(m_mouseEncoder,
		GHOSTTY_MOUSE_ENCODER_OPT_ANY_BUTTON_PRESSED, &anyPressed);
	bool trackCell = true;
	ghostty_mouse_encoder_set(m_mouseEncoder,
		GHOSTTY_MOUSE_ENCODER_OPT_TRACK_LAST_CELL, &trackCell);

	ghostty_mouse_event_set_action(m_mouseEvent, action);
	if (clearButton)
		ghostty_mouse_event_clear_button(m_mouseEvent);
	else
		ghostty_mouse_event_set_button(m_mouseEvent, button);
	ghostty_mouse_event_set_mods(m_mouseEvent, ghosttyModsForQt(mods));
	GhosttyMousePosition position {};
	position.x = static_cast<float>(xPx);
	position.y = static_cast<float>(yPx);
	ghostty_mouse_event_set_position(m_mouseEvent, position);

	uint8_t buffer[128];
	size_t written = 0;
	if (ghostty_mouse_encoder_encode(m_mouseEncoder, m_mouseEvent, buffer,
			sizeof(buffer), &written)
		!= GHOSTTY_SUCCESS) {
		return QByteArray();
	}
	return QByteArray(reinterpret_cast<const char *>(buffer),
		static_cast<int>(written));
}

QByteArray GhosttyTerminalEngine::encodeKey(int qtKey,
	Qt::KeyboardModifiers mods, const QString &text, bool repeat)
{
	if (!m_terminal || !m_encoder || !m_keyEvent)
		return text.toUtf8();
	GhosttyKey key = ghosttyKeyForQt(qtKey);
	if (key == GHOSTTY_KEY_UNIDENTIFIED)
		return text.toUtf8();
	if (qtKey == Qt::Key_Backtab)
		mods |= Qt::ShiftModifier;

	ghostty_key_encoder_set_from_terminal(m_encoder, m_terminal);
	ghostty_key_event_set_key(m_keyEvent, key);
	ghostty_key_event_set_action(m_keyEvent,
		repeat ? GHOSTTY_KEY_ACTION_REPEAT : GHOSTTY_KEY_ACTION_PRESS);
	ghostty_key_event_set_mods(m_keyEvent, ghosttyModsForQt(mods));

	QByteArray utf8;
	const bool control = mods.testFlag(Qt::ControlModifier);
	if (!control && !text.isEmpty() && text.at(0) >= QChar(0x20))
		utf8 = text.toUtf8();
	GhosttyString utf8String {};
	if (!utf8.isEmpty()) {
		utf8String.ptr = reinterpret_cast<const uint8_t *>(utf8.constData());
		utf8String.len = static_cast<size_t>(utf8.size());
	}
	ghostty_key_event_set_utf8(m_keyEvent, utf8String);

	uint32_t unshifted = 0;
	if (!text.isEmpty() && text.at(0).unicode() >= 0x20)
		unshifted = text.at(0).toUpper().unicode();
	else if (qtKey >= Qt::Key_A && qtKey <= Qt::Key_Z)
		unshifted = static_cast<uint32_t>(qtKey);
	else if (qtKey >= Qt::Key_0 && qtKey <= Qt::Key_9)
		unshifted = static_cast<uint32_t>(qtKey);
	ghostty_key_event_set_unshifted_codepoint(m_keyEvent, unshifted);
	ghostty_key_event_set_consumed_mods(m_keyEvent,
		mods.testFlag(Qt::ShiftModifier) && !utf8.isEmpty()
			? GHOSTTY_MODS_SHIFT : 0);

	uint8_t buffer[128];
	size_t written = 0;
	if (ghostty_key_encoder_encode(m_encoder, m_keyEvent, buffer, sizeof(buffer),
			&written)
			== GHOSTTY_SUCCESS
		&& written > 0) {
		return QByteArray(reinterpret_cast<const char *>(buffer),
			static_cast<int>(written));
	}
	if (!control && !utf8.isEmpty())
		return utf8;
	return QByteArray();
}

} // namespace svedit