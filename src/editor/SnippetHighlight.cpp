#include "editor/SnippetHighlight.h"

#include "app/Theme.h"
#include "editor/Language.h"
#include "hdl/HdlKeywordSets.h"

#include <Scintilla.h>
#include <SciLexer.h>
#include <ILexer.h>
#include <Lexilla.h>

#include <QByteArray>
#include <QHash>
#include <QStringList>

#include <algorithm>

namespace svedit {

QVector<LexerStyleEntry> hdlLexerStyleEntries(const EditorThemeColors &c) {
	// 这张表是编辑器与悬停片段唯一的 HDL 取色来源：改这里等于同时改两处，不会出现两套真相。
	// portstyling 会把 input/output 后的整段声明标成方向样式；这里统一回关键字色，
	// 方向在编辑器里由端口名上的指示器表达，片段里没有指示器，保持关键字色即可。
	return {
		{ SCE_V_DEFAULT, c.foreground, false, false },
		{ SCE_V_COMMENT, c.comment, false, true },
		{ SCE_V_COMMENTLINE, c.comment, false, true },
		{ SCE_V_COMMENTLINEBANG, c.comment.darker(110), false, true },
		{ SCE_V_COMMENT_WORD, c.commentDoc, false, true },
		{ SCE_V_NUMBER, c.number, false, false },
		{ SCE_V_WORD, c.keyword, true, false },
		{ SCE_V_WORD2, c.keyword2, true, false },
		{ SCE_V_WORD3, c.keyword3, false, false },
		{ SCE_V_STRING, c.string, false, false },
		{ SCE_V_STRINGEOL, c.stringEol, false, false },
		{ SCE_V_PREPROCESSOR, c.preprocessor, false, false },
		{ SCE_V_OPERATOR, c.operatorColor, false, false },
		{ SCE_V_IDENTIFIER, c.identifier, false, false },
		{ SCE_V_USER, c.user, false, false },
		{ SCE_V_INPUT, c.keyword, false, false },
		{ SCE_V_OUTPUT, c.keyword, false, false },
		{ SCE_V_INOUT, c.keyword, false, false },
		{ SCE_V_PORT_CONNECT, c.portConnect, false, false },
	};
}

namespace {

constexpr int kMaxStyle = 64;

struct StyleRun {
	QColor color;
	bool bold = false;
	bool italic = false;
};

QVector<StyleRun> styleTable(const EditorThemeColors &colors) {
	QVector<StyleRun> table(kMaxStyle, StyleRun{colors.foreground, false, false});
	for (const LexerStyleEntry &entry : hdlLexerStyleEntries(colors)) {
		if (entry.style >= 0 && entry.style < kMaxStyle)
			table[entry.style] = StyleRun{entry.color, entry.bold, entry.italic};
	}
	return table;
}

/// 词法器需要一个 IDocument 才能跑；这里提供一个只读的内存文档，
/// 不引入 Scintilla 编辑控件，也不产生任何 UI 侧效果（悬停是只读行为）。
class SnippetDocument : public Scintilla::IDocument {
public:
	explicit SnippetDocument(const QByteArray &text)
		: m_text(text), m_styles(text.size() + 1, '\0') {
		m_lineStarts.append(0);
		for (int i = 0; i < m_text.size(); ++i) {
			if (m_text.at(i) == '\n')
				m_lineStarts.append(i + 1);
		}
	}

	const char *styleData() const { return m_styles.constData(); }

	int SCI_METHOD Version() const override { return 1; }
	void SCI_METHOD SetErrorStatus(int) override {}

	Sci_Position SCI_METHOD Length() const override { return m_text.size(); }

	void SCI_METHOD GetCharRange(char *buffer, Sci_Position position,
		Sci_Position lengthRetrieve) const override {
		if (!buffer)
			return;
		for (Sci_Position i = 0; i < lengthRetrieve; ++i) {
			const Sci_Position p = position + i;
			buffer[i] = (p >= 0 && p < m_text.size()) ? m_text.at(p) : '\0';
		}
	}

	char SCI_METHOD StyleAt(Sci_Position position) const override {
		if (position < 0 || position >= m_text.size())
			return '\0';
		return m_styles.at(int(position));
	}

	Sci_Position SCI_METHOD LineFromPosition(Sci_Position position) const override {
		if (position <= 0)
			return 0;
		Sci_Position low = 0;
		Sci_Position high = m_lineStarts.size() - 1;
		while (low < high) {
			const Sci_Position mid = (low + high + 1) / 2;
			if (m_lineStarts.at(int(mid)) <= position)
				low = mid;
			else
				high = mid - 1;
		}
		return low;
	}

	Sci_Position SCI_METHOD LineStart(Sci_Position line) const override {
		if (line < 0)
			return 0;
		if (line >= m_lineStarts.size())
			return m_text.size();
		return m_lineStarts.at(int(line));
	}

	int SCI_METHOD GetLevel(Sci_Position) const override { return 0; }
	int SCI_METHOD SetLevel(Sci_Position, int) override { return 0; }

	int SCI_METHOD GetLineState(Sci_Position line) const override {
		if (line < 0 || line >= m_lineStates.size())
			return 0;
		return m_lineStates.at(int(line));
	}

	int SCI_METHOD SetLineState(Sci_Position line, int state) override {
		if (line < 0)
			return 0;
		while (m_lineStates.size() <= line)
			m_lineStates.append(0);
		m_lineStates[int(line)] = state;
		return 0;
	}

	void SCI_METHOD StartStyling(Sci_Position position) override {
		m_styleCursor = std::max<Sci_Position>(0, position);
	}

	bool SCI_METHOD SetStyleFor(Sci_Position length, char style) override {
		for (Sci_Position i = 0; i < length; ++i) {
			const Sci_Position p = m_styleCursor + i;
			if (p >= m_text.size())
				break;
			m_styles[int(p)] = style;
		}
		m_styleCursor += length;
		return true;
	}

	bool SCI_METHOD SetStyles(Sci_Position length, const char *styles) override {
		if (!styles)
			return true;
		for (Sci_Position i = 0; i < length; ++i) {
			const Sci_Position p = m_styleCursor + i;
			if (p < m_text.size())
				m_styles[int(p)] = styles[i];
		}
		m_styleCursor += length;
		return true;
	}

	void SCI_METHOD DecorationSetCurrentIndicator(int) override {}
	void SCI_METHOD DecorationFillRange(Sci_Position, int, Sci_Position) override {}
	void SCI_METHOD ChangeLexerState(Sci_Position, Sci_Position) override {}

	int SCI_METHOD CodePage() const override { return SC_CP_UTF8; }
	bool SCI_METHOD IsDBCSLeadByte(char) const override { return false; }

	const char *SCI_METHOD BufferPointer() override { return m_text.constData(); }

	int SCI_METHOD GetLineIndentation(Sci_Position line) override {
		const Sci_Position start = LineStart(line);
		const Sci_Position end = LineEnd(line);
		int width = 0;
		for (Sci_Position p = start; p <= end && p < m_text.size(); ++p) {
			const char ch = m_text.at(int(p));
			if (ch == ' ')
				++width;
			else if (ch == '\t')
				width += 8 - (width % 8);
			else
				break;
		}
		return width;
	}

	Sci_Position SCI_METHOD LineEnd(Sci_Position line) const override {
		const Sci_Position start = LineStart(line);
		Sci_Position p = start;
		while (p < m_text.size() && m_text.at(int(p)) != '\n')
			++p;
		return p;
	}

	Sci_Position SCI_METHOD GetRelativePosition(Sci_Position positionStart,
		Sci_Position characterOffset) const override {
		Sci_Position p = std::max<Sci_Position>(0, positionStart);
		Sci_Position steps = characterOffset;
		if (steps >= 0) {
			while (steps > 0 && p < m_text.size()) {
				p += utf8Width(static_cast<unsigned char>(m_text.at(int(p))));
				--steps;
			}
			return std::min<Sci_Position>(p, m_text.size());
		}
		while (steps < 0 && p > 0) {
			Sci_Position back = p - 1;
			while (back > 0 && isUtf8Continuation(static_cast<unsigned char>(m_text.at(int(back)))))
				--back;
			p = back;
			++steps;
		}
		return p;
	}

	int SCI_METHOD GetCharacterAndWidth(Sci_Position position, Sci_Position *pWidth) const override {
		// 越界时按 Scintilla 的语义返回「NUL，宽度 1」：宽度绝不能是 0，
		// 否则 StyleContext::Forward() 不再推进 currentPos，词法器会原地死循环。
		if (position < 0 || position >= m_text.size()) {
			if (pWidth)
				*pWidth = 1;
			return 0;
		}
		const unsigned char lead = static_cast<unsigned char>(m_text.at(int(position)));
		const int width = std::min(utf8Width(lead), int(m_text.size() - position));
		if (width <= 1) {
			if (pWidth)
				*pWidth = 1;
			return lead;
		}
		const QString ch = QString::fromUtf8(m_text.constData() + position, width);
		if (pWidth)
			*pWidth = width;
		return ch.isEmpty() ? int(lead) : int(ch.at(0).unicode());
	}

	static int utf8Width(unsigned char lead) {
		if (lead < 0x80)
			return 1;
		if ((lead & 0xE0) == 0xC0)
			return 2;
		if ((lead & 0xF0) == 0xE0)
			return 3;
		if ((lead & 0xF8) == 0xF0)
			return 4;
		return 1;
	}

	static bool isUtf8Continuation(unsigned char ch) { return (ch & 0xC0) == 0x80; }

private:
	QByteArray m_text;
	QByteArray m_styles;
	QVector<int> m_lineStarts;
	QVector<int> m_lineStates;
	Sci_Position m_styleCursor = 0;
};

/// 进程内复用的 verilog 词法器：关键字表与选项和 EditorView::setLanguage 完全一致。
class HdlLexer {
public:
	static ILexer5 *get() {
		static HdlLexer instance;
		return instance.m_lexer;
	}

private:
	HdlLexer() {
		m_lexer = CreateLexer("verilog");
		if (!m_lexer)
			return;
		m_lexer->PropertySet("lexer.verilog.portstyling", "1");
		m_lexer->WordListSet(0, hdl::kVerilogKeywords);
		m_lexer->WordListSet(1, hdl::kSystemVerilogKeywords);
		m_lexer->WordListSet(2, hdl::kSystemTasks);
		// 表 3（SCE_V_USER）：UVM 宏与全局任务共用，与编辑器同一份合并表。
		m_uvmWords = QByteArray(hdl::kUvmMacros) + ' ' + QByteArray(hdl::kUvmFunctions);
		m_lexer->WordListSet(3, m_uvmWords.constData());
		m_lexer->WordListSet(4, hdl::kDocKeywords);
	}

	~HdlLexer() {
		if (m_lexer)
			m_lexer->Release();
	}

	ILexer5 *m_lexer = nullptr;
	QByteArray m_uvmWords;
};

QString escapedFragment(const QByteArray &bytes) {
	QString part = QString::fromUtf8(bytes.constData(), bytes.size());
	part = part.toHtmlEscaped();
	part.replace(QLatin1Char(' '), QStringLiteral("&nbsp;"));
	part.replace(QLatin1Char('\t'), QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;"));
	return part;
}

QString plainLineHtml(const QString &line) {
	return escapedFragment(line.toUtf8());
}

/// 一行源码 → 带样式的 HTML：按 UTF-8 字符边界切分样式游程，避免把一个汉字的字节拆开。
QString styledLineHtml(const QByteArray &lineBytes, Sci_Position lineOffset,
	const SnippetDocument &document, const QVector<StyleRun> &table) {
	QString out;
	int cursor = 0;
	int runStyle = -1;
	int runBegin = 0;
	const auto flush = [&](int end) {
		if (end <= runBegin || runStyle < 0)
			return;
		const QString text = escapedFragment(lineBytes.mid(runBegin, end - runBegin));
		if (text.isEmpty())
			return;
		const StyleRun &run = table.value(std::clamp(runStyle, 0, kMaxStyle - 1));
		QString css = QStringLiteral("font-family:monospace;color:%1").arg(run.color.name());
		if (run.bold)
			css += QStringLiteral(";font-weight:bold");
		if (run.italic)
			css += QStringLiteral(";font-style:italic");
		out += QStringLiteral("<span style=\"%1\">%2</span>").arg(css, text);
	};
	while (cursor < lineBytes.size()) {
		const unsigned char lead = static_cast<unsigned char>(lineBytes.at(cursor));
		const int width = SnippetDocument::utf8Width(lead);
		const int style = int(document.StyleAt(lineOffset + cursor));
		if (style != runStyle) {
			flush(cursor);
			runStyle = style;
			runBegin = cursor;
		}
		cursor += std::max(1, width);
	}
	flush(lineBytes.size());
	if (out.isEmpty())
		out = escapedFragment(lineBytes);
	return out;
}

QStringList plainLines(const QStringList &lines, int firstLine, int lastLine) {
	QStringList out;
	for (int i = firstLine; i <= lastLine && i < lines.size(); ++i)
		out << plainLineHtml(lines.at(i));
	return out;
}

} // namespace

QStringList highlightSnippetHtml(const QString &text, const QString &languageKey,
	int firstLine, int lastLine, const EditorThemeColors &colors, int warmupLines) {
	if (text.isEmpty() || lastLine < firstLine)
		return {};
	const QStringList lines = text.split(QLatin1Char('\n'), Qt::KeepEmptyParts);
	if (lines.isEmpty())
		return {};
	const int lineCount = int(lines.size());
	const int clampedFirst = std::clamp(firstLine, 0, lineCount - 1);
	const int clampedLast = std::clamp(lastLine, 0, lineCount - 1);

	const bool hdl = languageKey.isEmpty() || lang::isHdl(languageKey);
	ILexer5 *lexer = hdl ? HdlLexer::get() : nullptr;
	if (!lexer)
		return plainLines(lines, clampedFirst, clampedLast);

	const int windowStart = std::max(0, clampedFirst - std::max(0, warmupLines));
	QByteArray window;
	QVector<Sci_Position> lineOffsets;
	for (int i = windowStart; i <= clampedLast; ++i) {
		lineOffsets.append(window.size());
		QString line = lines.at(i);
		while (line.endsWith(QLatin1Char('\r')))
			line.chop(1);
		window += line.toUtf8();
		if (i < clampedLast)
			window += '\n';
	}

	SnippetDocument document(window);
	lexer->Lex(0, Sci_Position(window.size()), SCE_V_DEFAULT, &document);

	const QVector<StyleRun> table = styleTable(colors);
	QStringList out;
	for (int i = clampedFirst; i <= clampedLast; ++i) {
		const int rel = i - windowStart;
		const Sci_Position begin = lineOffsets.at(rel);
		const Sci_Position end = (rel + 1 < lineOffsets.size())
			? lineOffsets.at(rel + 1) - 1
			: Sci_Position(window.size());
		out << styledLineHtml(window.mid(int(begin), int(end - begin)), begin, document, table);
	}
	return out;
}

QString highlightCodeFragmentHtml(const QString &code, const QString &languageKey,
	const EditorThemeColors &colors) {
	if (code.isEmpty())
		return {};
	const QStringList rendered = highlightSnippetHtml(code, languageKey, 0, 0, colors, 0);
	return rendered.isEmpty() ? plainLineHtml(code) : rendered.first();
}

} // namespace svedit
