// GV 编辑命令。位置是 Scintilla UTF-8 字节偏移，范围右端不含，矩形按展开 Tab 的列计算。
#include "editor/EditorView.h"

#include <QApplication>
#include <QClipboard>
#include <QKeyEvent>
#include <QRegularExpression>
#include <QScopedValueRollback>
#include <Scintilla.h>
#include <algorithm>

namespace svedit {
namespace {
const QChar blockKey(22);
const QChar escapeKey(27);

bool in(QChar ch, const char *keys) {
	return !ch.isNull() && QLatin1String(keys).contains(ch);
}
}

int EditorView::gvNext(int pos) const { return int(send(SCI_POSITIONAFTER, pos)); }
int EditorView::gvPrev(int pos) const { return int(send(SCI_POSITIONBEFORE, pos)); }
int EditorView::gvColumn(int pos) const { return int(send(SCI_GETCOLUMN, pos)); }

QString EditorView::gvText(int start, int end) const {
	if (end <= start)
		return {};
	QByteArray bytes(end - start + 1, '\0');
	Sci_TextRange range{{start, end}, bytes.data()};
	send(SCI_GETTEXTRANGE, 0, reinterpret_cast<sptr_t>(&range));
	return QString::fromUtf8(bytes.constData(), end - start);
}

void EditorView::gvReplace(int start, int end, const QString &text) {
	const auto bytes = text.toUtf8();
	send(SCI_SETTARGETRANGE, start, end);
	send(SCI_REPLACETARGET, bytes.size(), reinterpret_cast<sptr_t>(bytes.constData()));
}

int EditorView::gvFirst(int line) const {
	const int start = gvimLineStart(line), end = gvimLineEnd(line);
	const int indent = int(send(SCI_GETLINEINDENTPOSITION, line));
	return indent == end ? start : indent;
}

int EditorView::gvAt(int line, int column, bool materialize) {
	const int p = int(send(SCI_FINDCOLUMN, line, column));
	const int left = gvColumn(p);
	if (!materialize || left == column)
		return p;
	// 只有真正写入时才拆开边界上的 Tab 或为短行补空格。
	const int end = p == gvimLineEnd(line) ? p : gvNext(p);
	gvReplace(p, end, QString(std::max(column, gvColumn(end)) - left, ' '));
	return p + column - left;
}

void EditorView::gvAdjustPositions(int pos, int length, bool inserted) {
	for (auto it = m_gv.marks.begin(); it != m_gv.marks.end(); ++it) {
		if (it.value() >= pos)
			it.value() = inserted ? it.value() + length : std::max(pos, it.value() - length);
	}
	// 只复制在插入点连续提交的内容，移动光标或修改别处时不能把原文带入其他行。
	if (!m_gv.inserting || m_gv.insertLength < 0)
		return;
	const int offset = pos - m_gv.insertAt;
	if (offset < 0 || offset + (inserted ? 0 : length) > m_gv.insertLength)
		m_gv.insertLength = -1;
	else
		m_gv.insertLength += inserted ? length : -length;
}

void EditorView::gvBeginInsert(int pos) {
	gvimSetCaret(pos);
	send(SCI_BEGINUNDOACTION);
	m_gv.inserting = true;
	m_gv.insertAt = pos;
	m_gv.insertLength = 0;
	gvimEnterInsert();
}

void EditorView::gvEndInsert() {
	m_gv.inserting = false;
	const int pos = m_gv.insertAt;
	const auto text = gvText(pos, pos + m_gv.insertLength);
	if (m_gv.blockLast >= 0 && !text.isEmpty() && !text.contains('\n') && !text.contains('\r')) {
		for (int line = std::min(lineCount() - 1, m_gv.blockLast); line > lineAtPosition(pos); --line) {
			const int end = gvimLineEnd(line);
			if (!m_gv.blockAppend && gvColumn(end) < m_gv.blockColumn)
				continue;
			const int at = m_gv.blockColumn < 0 ? end : gvAt(line, m_gv.blockColumn, true);
			gvReplace(at, at, text);
		}
		gvimSetCaret(pos);
	} else if (!text.isEmpty() && currentColumn() > 0) {
		gvimSetCaret(gvPrev(int(send(SCI_GETCURRENTPOS))));
	}
	m_gv.blockLast = -1;
	send(SCI_ENDUNDOACTION);
	if (!text.contains(escapeKey) && m_gv.insertLength >= 0) {
		// 单独标记提交文本，重放时若插入命令失败，绝不能将正文解释为命令。
		const auto input = QString(QChar::Null) + text + escapeKey;
		m_gv.keys += input;
		if (!m_gv.recording.isNull())
			m_gv.macros[m_gv.recording] += input;
		gvChanged();
	}
}

void EditorView::gvChanged() {
	if (!m_gv.replaying && !m_gv.keys.isEmpty())
		m_gv.repeat = m_gv.keys;
}

bool EditorView::gvVisual() const {
	return m_gvimMode == GvimMode::Visual || m_gvimMode == GvimMode::VisualLine
		|| m_gvimMode == GvimMode::VisualBlock;
}

void EditorView::gvCancel() {
	if (m_gv.inserting)
		gvEndInsert();
	if (gvVisual())
		gvimSetCaret(m_gv.cursor);
	hideCompletion();
	setGvimMode(GvimMode::Normal);
	gvimResetPending();
	m_gvimCommand.clear();
	m_gvimMessage.clear();
	updateGvimInputMethod();
	emit gvimStateChanged();
}

void EditorView::gvShowSelection() {
	const int a = m_gv.anchor, b = m_gv.cursor;
	const int lo = std::min(a, b), hi = std::max(a, b);
	const int first = lineAtPosition(lo), last = lineAtPosition(hi);
	if (m_gvimMode == GvimMode::VisualBlock) {
		const int left = m_gv.toEnd ? gvColumn(a) : std::min(gvColumn(a), m_gv.desiredColumn);
		const int right = std::max(gvColumn(a), m_gv.desiredColumn) + 1;
		for (int line = first; line <= last; ++line) {
			const int start = gvAt(line, left);
			int end = m_gv.toEnd ? gvimLineEnd(line) : gvAt(line, right);
			if (!m_gv.toEnd && gvColumn(end) < right && end < gvimLineEnd(line))
				end = gvNext(end);
			send(line == first ? SCI_SETSELECTION : SCI_ADDSELECTION, end, start);
		}
		send(SCI_SETMAINSELECTION, lineAtPosition(b) - first);
	} else {
		const bool lines = m_gvimMode == GvimMode::VisualLine;
		const int start = lines ? gvimLineStart(first) : lo;
		const int end = lines ? gvNext(gvimLineEnd(last)) : gvNext(hi);
		send(SCI_SETSEL, a <= b ? start : end, a <= b ? end : start);
	}
	send(SCI_SCROLLCARET);
}

void EditorView::gvSave(const QString &text, GvimMode shape) {
	GvRegister value{text, shape};
	const QChar reg = m_gv.reg;
	if (reg == '_')
		return;
	if (reg.isUpper())
		value.text.prepend(m_gv.registers.value(reg.toLower()).text);
	if (in(reg, "+*"))
		QApplication::clipboard()->setText(text);
	if (!reg.isNull())
		m_gv.registers[reg.toLower()] = value;
	m_gv.registers['"'] = value;
}

void EditorView::gvPut(int count, bool before) {
	const auto key = m_gv.reg.isNull() ? QChar('"') : m_gv.reg.toLower();
	auto value = m_gv.registers.value(key);
	if (in(key, "+*")) {
		const auto clip = QApplication::clipboard()->text();
		if (value.text != clip)
			value = {clip, clip.endsWith('\n') ? GvimMode::VisualLine : GvimMode::Visual};
	}
	if (value.text.isEmpty() || qint64(value.text.size()) * count > 64000000) {
		m_gvimMessage = QStringLiteral("寄存器为空或粘贴内容过大");
		return;
	}
	if (!gvimEnsureWritable())
		return;
	const int line = currentLine();
	int p = int(send(SCI_GETCURRENTPOS));
	if (!before && p < gvimLineEnd(line))
		p = gvNext(p);
	send(SCI_BEGINUNDOACTION);
	if (value.shape == GvimMode::VisualBlock) {
		const auto rows = value.text.split('\n');
		const int column = gvColumn(p);
		for (int i = 0; i < rows.size(); ++i) {
			if (line + i >= lineCount()) {
				const int end = int(send(SCI_GETLENGTH));
				gvReplace(end, end, "\n");
			}
			const int at = gvAt(line + i, column, true);
			gvReplace(at, at, rows.at(i).repeated(count));
		}
	} else if (value.shape == GvimMode::VisualLine) {
		auto text = value.text.repeated(count);
		p = gvimLineStart(line);
		if (!before) {
			if (line + 1 < lineCount())
				p = gvimLineStart(line + 1);
			else {
				p = gvimLineEnd(line);
				text.chop(1);
				text.prepend('\n');
			}
		}
		gvReplace(p, p, text);
		p = gvFirst(before ? line : line + 1);
	} else {
		const QString text = value.text.repeated(count);
		gvReplace(p, p, text);
		p = gvPrev(p + text.toUtf8().size());
	}
	send(SCI_ENDUNDOACTION);
	gvimSetCaret(p);
	gvChanged();
}

void EditorView::gvBlock(QChar op, int first, int last, int left, int right) {
	const bool append = op == 'A';
	const bool insert = append || op == 'I';
	QStringList rows;
	const int column = append ? right : left;
	int top = first;
	if (!insert) {
		for (int line = last; line >= first; --line) {
			const int width = gvColumn(gvimLineEnd(line));
			const int stop = right < 0 ? width : std::min(right, width);
			QString row;
			if (stop > left) {
				int start = gvAt(line, left);
				int end = gvAt(line, stop);
				// 复制部分 Tab 时只取相交的空格，不能为复制改写原文。
				if (gvColumn(start) < left) {
					row += QString(std::min(stop, gvColumn(gvNext(start))) - left, ' ');
					start = gvNext(start);
				}
				row += gvText(start, end);
				if (end >= start && gvColumn(end) < stop)
					row += QString(stop - gvColumn(end), ' ');
				if (op != 'y') {
					start = gvAt(line, left, true);
					end = gvAt(line, stop, true);
					gvReplace(start, end, {});
				}
			}
			if (right >= 0 && width < right)
				row += QString(right - std::max(width, left), ' ');
			rows.prepend(row);
		}
		gvSave(rows.join('\n'), GvimMode::VisualBlock);
	}
	if (insert || op == 'c') {
		while (!append && top <= last && gvColumn(gvimLineEnd(top)) < left)
			++top;
		if (top > last)
			return;
		m_gv.blockColumn = column;
		m_gv.blockLast = last;
		m_gv.blockAppend = append;
		gvBeginInsert(column < 0 ? gvimLineEnd(top) : gvAt(top, column, true));
	} else {
		gvimSetCaret(gvAt(first, left));
	}
}

void EditorView::gvIndent(int first, int last, bool right) {
	const int delta = right ? m_indentWidth : -m_indentWidth;
	for (int line = last; line >= first; --line) {
		if (gvimLineStart(line) == gvimLineEnd(line))
			continue;
		const int old = int(send(SCI_GETLINEINDENTATION, line));
		send(SCI_SETLINEINDENTATION, line, std::max(0, old + delta));
	}
	gvimSetCaret(gvFirst(first));
}

// 字符范围为 [from,to)，行、块范围用首尾行内的两个位置。
void EditorView::gvApply(QChar op, int from, int to, GvimMode shape) {
	if (op != 'y' && !gvimEnsureWritable())
		return;
	const int first = lineAtPosition(from);
	const int last = lineAtPosition(to);
	setGvimMode(GvimMode::Normal);
	gvimSetCaret(from);
	send(SCI_BEGINUNDOACTION);
	if (in(op, "<>")) {
		gvIndent(first, last, op == '>');
	} else if (shape == GvimMode::VisualBlock) {
		const int a = gvColumn(m_gv.anchor), b = m_gv.desiredColumn;
		gvBlock(op, first, last, m_gv.toEnd ? a : std::min(a, b), m_gv.toEnd ? -1 : std::max(a, b) + 1);
	} else if (shape == GvimMode::VisualLine) {
		gvSave(gvimLinesText(first, last - first + 1), shape);
		if (op == 'd') {
			gvimDeleteLines(first, last - first + 1, false, false);
			gvimSetCaret(gvFirst(currentLine()));
		} else if (op == 'c') {
			const int start = gvFirst(first);
			gvReplace(start, gvimLineEnd(last), {});
			gvBeginInsert(start);
		}
	} else {
		if (to > from) {
			gvSave(gvText(from, to), shape);
			if (op != 'y')
				gvReplace(from, to, {});
		}
		if (op == 'c')
			gvBeginInsert(from);
		else if (op == 'd' && from == gvimLineEnd(first) && from > gvimLineStart(first))
			gvimSetCaret(gvPrev(from));
	}
	send(SCI_ENDUNDOACTION);
	if (op == 'y' && m_gv.reg.isNull())
		m_gv.registers['0'] = m_gv.registers.value('"');
	if (op != 'y' && !m_gv.inserting)
		gvChanged();
}

int EditorView::gvClass(int pos, bool big) const {
	const int c = int(send(SCI_GETCHARAT, pos));
	if (c <= ' ' && c >= 0)
		return 0;
	if (big || c >= 128 || c < 0 || c == '_' || c == '$' || QChar(ushort(c)).isLetterOrNumber())
		return 1;
	return 2;
}

int EditorView::gvWord(int p, QChar motion, int count) const {
	const int size = int(send(SCI_GETLENGTH));
	const bool big = motion.isUpper();
	const QChar key = motion.toLower();
	auto kind = [&](int at) { return gvClass(at, big); };
	for (int i = 0; i < count; ++i) {
		const int old = p;
		if (key == 'b' || key == 'g') {
			if (key == 'g' && p < size && kind(p))
				while (p > 0 && kind(gvPrev(p)) == kind(p))
					p = gvPrev(p);
			if (p > 0)
				p = gvPrev(p);
			while (p > 0 && !kind(p))
				p = gvPrev(p);
			if (key == 'b')
				while (p > 0 && kind(gvPrev(p)) == kind(p))
					p = gvPrev(p);
		} else if (key == 'w') {
			const int initial = kind(p);
			while (p < size && kind(p) == initial)
				p = gvNext(p);
			while (p < size && !kind(p))
				p = gvNext(p);
		} else {
			p = gvNext(p);
			while (p < size && !kind(p))
				p = gvNext(p);
			while (p < size && kind(gvNext(p)) == kind(p))
				p = gvNext(p);
		}
		if (old == p)
			break;
	}
	return p;
}

void EditorView::gvFold(QChar command) {
	if (in(command, "MR")) {
		send(SCI_FOLDALL, command == 'M' ? SC_FOLDACTION_CONTRACT : SC_FOLDACTION_EXPAND);
		return;
	}
	int line = currentLine();
	if (!(send(SCI_GETFOLDLEVEL, line) & SC_FOLDLEVELHEADERFLAG))
		line = int(send(SCI_GETFOLDPARENT, line));
	if (line < 0 || !in(command, "aco")) {
		m_gvimMessage = QStringLiteral("无可用折叠");
		return;
	}
	send(SCI_FOLDLINE, line, command == 'a' ? SC_FOLDACTION_TOGGLE :
		(command == 'c' ? SC_FOLDACTION_CONTRACT : SC_FOLDACTION_EXPAND));
	if (!send(SCI_GETFOLDEXPANDED, line))
		gvimSetCaret(gvFirst(line));
}

void EditorView::gvMove(const QString &motion, int count) {
	const int p = gvVisual() ? m_gv.cursor : int(send(SCI_GETCURRENTPOS));
	const int line = lineAtPosition(p);
	const int start = gvimLineStart(line), end = gvimLineEnd(line);
	const QChar op = m_gv.op, key = motion.front();
	int dest = p;
	bool inclusive = false, lines = false;
	const bool vertical = in(key, "jk");
	const bool dollar = key == '$';
	if ((key == op && motion.size() == 1) || vertical || motion == "gg" || key == 'G') {
		int target = line;
		if (key == op)
			target += count - 1;
		else if (vertical)
			target += key == 'j' ? count : -count;
		else
			target = key == 'G' && m_gvimCountText.isEmpty() ? lineCount() - 1 : count - 1;
		target = std::clamp(target, 0, lineCount() - 1);
		if (vertical && target == line && !op.isNull())
			return;
		lines = true;
		dest = vertical ? gvAt(target, gvVisual() ? m_gv.desiredColumn : gvColumn(p)) : gvFirst(target);
		if (gvVisual() && m_gv.toEnd && vertical)
			dest = std::max(gvimLineStart(target), gvPrev(gvimLineEnd(target)));
	} else if (in(key, "hl")) {
		for (int i = 0; i < count; ++i) {
			if (key == 'l' && dest < end)
				dest = gvNext(dest);
			else if (key == 'h' && dest > start)
				dest = gvPrev(dest);
			else
				break;
		}
	} else if (in(key, "0^")) {
		dest = key == '0' ? start : gvFirst(line);
	} else if (dollar || motion == "g_") {
		const int target = std::min(lineCount() - 1, line + count - 1);
		const int begin = gvimLineStart(target);
		dest = gvimLineEnd(target);
		if (motion == "g_")
			while (dest > begin && !gvClass(gvPrev(dest), false))
				dest = gvPrev(dest);
		if (dest > begin) {
			dest = gvPrev(dest);
			inclusive = true;
		}
	} else if (in(key, "wWbBeE") || motion == "ge" || motion == "gE") {
		QChar word = key == 'g' ? (motion == "ge" ? 'g' : 'G') : key;
		if (op == 'c' && in(key, "wW") && gvClass(p, false)) {
			// cw 在非空白处改到词尾，单字符词也不能吃掉后一个词。
			while (dest < end && gvClass(gvNext(dest), key.isUpper()) == gvClass(dest, key.isUpper()))
				dest = gvNext(dest);
			dest = gvWord(dest, key == 'w' ? 'e' : 'E', count - 1);
			inclusive = true;
		} else {
			dest = gvWord(p, word, count);
			inclusive = in(word, "eEgG");
			if (in(word, "wW") && !op.isNull() && dest > end && count == 1)
				dest = end;
		}
	} else if (in(key, "ia") && motion.size() == 2 && in(motion.back(), "wW")) {
		const bool big = motion.back().isUpper();
		int left = p, right = p;
		while (left > start && gvClass(gvPrev(left), big) == gvClass(p, big))
			left = gvPrev(left);
		while (right < end && gvClass(right, big) == gvClass(p, big))
			right = gvNext(right);
		if (count > 1)
			right = gvNext(gvWord(gvPrev(right), big ? 'E' : 'e', count - 1));
		if (key == 'a') {
			const int old = right;
			while (right < end && !gvClass(right, big))
				right = gvNext(right);
			if (old == right)
				while (left > start && !gvClass(gvPrev(left), big))
					left = gvPrev(left);
		}
		gvApply(op, left, right, GvimMode::Visual);
		return;
	} else if (key == '%') {
		while (dest < end && !in(QChar(ushort(send(SCI_GETCHARAT, dest))), "()[]{}"))
			dest = gvNext(dest);
		if (dest == end)
			return;
		const int match = int(send(SCI_BRACEMATCH, dest, 0));
		if (match < 0)
			return;
		dest = match;
		inclusive = true;
	} else if (in(key, "fFtT;,")) {
		if (motion.size() == 2) {
			m_gv.find = key;
			m_gv.target = motion.back();
		}
		const auto find = m_gv.find;
		if (find.isNull())
			return;
		const bool back = find.isUpper() != (key == ',');
		const bool till = in(find, "tT");
		auto step = [&](int at) { return back ? gvPrev(at) : gvNext(at); };
		if (till && in(key, ";,"))
			dest = step(dest);
		for (int i = 0; i < count; ++i) {
			do {
				if (back ? dest <= start : dest >= end)
					return;
				dest = step(dest);
			} while (gvText(dest, gvNext(dest)) != QString(m_gv.target));
		}
		if (till)
			dest = back ? gvNext(dest) : gvPrev(dest);
		inclusive = !back;
	} else if (key == '\'' || key == char(96)) {
		if (!m_gv.marks.contains(motion.back())) {
			m_gvimMessage = QStringLiteral("标记未设置");
			return;
		}
		dest = m_gv.marks.value(motion.back());
		lines = key == '\'';
		if (lines)
			dest = gvFirst(lineAtPosition(dest));
	} else {
		m_gvimMessage = QStringLiteral("未支持：%1").arg(motion);
		return;
	}

	if (!op.isNull()) {
		if (dollar && p == end && count == 1)
			return;
		const int lo = std::min(p, dest), hi = std::max(p, dest);
		if (lines || in(op, "<>"))
			gvApply(op, lo, hi, GvimMode::VisualLine);
		else if (hi != lo || inclusive)
			gvApply(op, lo, inclusive ? gvNext(hi) : hi, GvimMode::Visual);
		return;
	}
	const int target = lineAtPosition(dest);
	if (dest == gvimLineEnd(target) && dest > gvimLineStart(target))
		dest = gvPrev(dest);
	if (gvVisual()) {
		m_gv.cursor = dest;
		if (!vertical) {
			m_gv.toEnd = dollar;
			m_gv.desiredColumn = gvColumn(dest);
		}
		gvShowSelection();
	} else {
		gvimSetCaret(dest);
	}
}

void EditorView::gvReplay(QString keys, int count) {
	if (m_gv.replaying || keys.isEmpty() || qint64(keys.size()) * count > 100000)
		return;
	QScopedValueRollback<bool> replay(m_gv.replaying, true);
	gvimResetPending();
	for (int n = 0; n < count; ++n) {
		for (int i = 0; i < keys.size(); ++i) {
			if (keys.at(i).isNull() || m_gv.inserting) {
				if (!keys.at(i).isNull() || !m_gv.inserting) {
					gvCancel();
					return;
				}
				++i;
				const int end = keys.indexOf(escapeKey, i);
				if (end < 0) {
					gvCancel();
					return;
				}
				insertCommittedText(keys.mid(i, end - i));
				gvCancel();
				i = end;
			} else if (keys.at(i) == escapeKey) {
				gvCancel();
			} else {
				gvKey(keys.at(i));
			}
		}
	}
}

void EditorView::gvKey(QChar ch) {
	const bool visual = gvVisual();
	int p = visual ? m_gv.cursor : int(send(SCI_GETSELECTIONSTART));
	// 字节列可能来自外部诊断定位，编辑前回退到字符首字节。
	while (p > 0 && (send(SCI_GETCHARAT, p) & 0xc0) == 0x80)
		--p;
	if (!visual && send(SCI_GETSELECTIONEND) != p && !in(ch, "nN"))
		gvimSetCaret(p);
	const int line = lineAtPosition(p);
	const int end = gvimLineEnd(line);
	const QString pending = m_gvimPending;
	auto &gv = m_gv;
	if (pending.isEmpty() && ch == 'q' && !gv.recording.isNull() && !gv.replaying) {
		gv.recording = QChar();
		gvimResetPending();
		return;
	}
	if (!gv.recording.isNull() && !gv.replaying) {
		if (pending.isEmpty() && in(ch, ":/?")) {
			gv.recording = QChar();
			m_gvimMessage = QStringLiteral("已停止录制，命令行不录入宏");
		} else {
			gv.macros[gv.recording] += ch;
		}
	}
	gv.keys += ch;
	if (pending.isEmpty() && ch.isDigit() && (ch != '0' || !m_gvimCountText.isEmpty())) {
		m_gvimCountText += ch;
		return;
	}
	const int count = int(std::min<qint64>(1000000, qint64(gvimCount()) * gv.multiplier));
	m_gvimPending.clear();
	if (pending == "\"") {
		gv.reg = ch;
		return;
	}
	if (pending == "q") {
		if (!gv.replaying && ch.isLetterOrNumber()) {
			gv.recording = ch.toLower();
			if (!ch.isUpper())
				gv.macros[gv.recording].clear();
		}
	} else if (pending == "@") {
		if (ch != '@')
			gv.lastMacro = ch.toLower();
		gvReplay(gv.macros.value(gv.lastMacro), count);
	} else if (pending == "m") {
		if (ch.isLetter())
			gv.marks[ch] = p;
	} else if (pending == "z") {
		gvFold(ch);
	} else if (pending == "r") {
		int stop = p;
		for (int i = 0; i < count && stop < end; ++i)
			stop = gvNext(stop);
		if (send(SCI_COUNTCHARACTERS, p, stop) == count && gvimEnsureWritable()) {
			send(SCI_BEGINUNDOACTION);
			gvReplace(p, stop, QString(count, ch));
			send(SCI_ENDUNDOACTION);
			gvimSetCaret(gvPrev(p + count * QString(ch).toUtf8().size()));
			gvChanged();
		}
	} else if (pending == "g" && in(ch, "jk") && gv.op.isNull() && !visual) {
		gvimMoveScreenLine(ch == 'j' ? 1 : -1, count);
	} else if (!pending.isEmpty()) {
		gvMove(pending + ch, count);
	} else if (ch == '"' || in(ch, "gfFtT'") || ch == char(96)
		|| (!visual && gv.op.isNull() && in(ch, "qm@rz"))
		|| (!gv.op.isNull() && in(ch, "ia"))) {
		m_gvimPending = ch;
		return;
	} else if (gv.op.isNull() && (ch == blockKey || in(ch, "vV"))) {
		const auto mode = ch == blockKey ? GvimMode::VisualBlock :
			(ch == 'v' ? GvimMode::Visual : GvimMode::VisualLine);
		if (mode == m_gvimMode) {
			gvCancel();
			return;
		}
		if (!visual) {
			gv.anchor = gv.cursor = p;
			gv.desiredColumn = gvColumn(p);
			gv.toEnd = false;
		}
		setGvimMode(mode);
		gvShowSelection();
	} else if (visual && ch == 'o') {
		std::swap(gv.anchor, gv.cursor);
		gv.desiredColumn = gvColumn(gv.cursor);
		gvShowSelection();
	} else if (visual && m_gvimMode == GvimMode::VisualBlock && in(ch, "DC")) {
		gv.toEnd = true;
		gvApply(ch == 'D' ? 'd' : 'c', std::min(p, gv.anchor), std::max(p, gv.anchor), m_gvimMode);
	} else if (visual && (in(ch, "dxcy<>s") || (m_gvimMode == GvimMode::VisualBlock && in(ch, "IA")))) {
		const int lo = std::min(p, gv.anchor), hi = std::max(p, gv.anchor);
		const QChar op = ch == 'x' ? QChar('d') : ch == 's' ? QChar('c') : ch;
		gvApply(op, lo, m_gvimMode == GvimMode::Visual && !in(op, "<>") ? gvNext(hi) : hi, m_gvimMode);
	} else if (!gv.op.isNull() || in(ch, "hljk0^$wWbBeEG%;,")) {
		gvMove(QString(ch), count);
	} else if (ch == ':' && !gv.replaying) {
		if (visual) {
			gv.rangeFirst = lineAtPosition(std::min(p, gv.anchor));
			gv.rangeLast = lineAtPosition(std::max(p, gv.anchor));
			gvimSetCaret(gvimLineStart(gv.rangeFirst));
		}
		gvimEnterCommandLine(':');
		if (visual)
			m_gvimCommand = QStringLiteral("'<,'>");
	} else if (visual) {
		m_gvimMessage = QStringLiteral("选区未支持：%1").arg(ch);
	} else if (in(ch, "dyc<>")) {
		gv.op = ch;
		gv.multiplier = count;
		m_gvimCountText.clear();
		return;
	} else if (in(ch, "xXs")) {
		int other = p;
		for (int i = 0; i < count; ++i) {
			if (ch == 'X' && other > gvimLineStart(line))
				other = gvPrev(other);
			else if (ch != 'X' && other < end)
				other = gvNext(other);
			else
				break;
		}
		if (other != p || ch == 's')
			gvApply(ch == 's' ? 'c' : 'd', std::min(p, other), std::max(p, other), GvimMode::Visual);
	} else if (in(ch, "DC")) {
		gvApply(ch == 'D' ? 'd' : 'c', p, gvimLineEnd(std::min(lineCount() - 1, line + count - 1)), GvimMode::Visual);
	} else if (in(ch, "YS")) {
		gvApply(ch == 'Y' ? 'y' : 'c', p, gvimLineEnd(std::min(lineCount() - 1, line + count - 1)), GvimMode::VisualLine);
	} else if (in(ch, "iaIAoO")) {
		if (gvimEnsureWritable()) {
			if (in(ch, "oO")) {
				send(SCI_BEGINUNDOACTION);
				gvimOpenLine(ch == 'o');
				gvBeginInsert(int(send(SCI_GETCURRENTPOS)));
				send(SCI_ENDUNDOACTION);
			} else {
				gvBeginInsert(ch == 'I' ? gvFirst(line) : ch == 'A' ? end :
					ch == 'a' && p < end ? gvNext(p) : p);
			}
		}
	} else if (in(ch, "pP")) {
		gvPut(count, ch == 'P');
	} else if (ch == '.') {
		gvReplay(gv.repeat, count);
	} else if (ch == 'u') {
		if (gvimEnsureWritable())
			for (int i = 0; i < count && send(SCI_CANUNDO); ++i)
				send(SCI_UNDO);
	} else if (in(ch, "/?") && !gv.replaying) {
		gvimEnterCommandLine(ch);
	} else if (in(ch, "nN")) {
		gvimRepeatSearch(ch == 'N');
	} else if (in(ch, "*#")) {
		const QString text = gvimLineText(line);
		const int column = gvText(gvimLineStart(line), p).size();
		static const QRegularExpression word(QStringLiteral("[A-Za-z0-9_$]+"));
		auto matches = word.globalMatch(text);
		m_gvimMessage = QStringLiteral("光标处没有单词");
		while (matches.hasNext()) {
			const auto match = matches.next();
			if (match.capturedEnd() < column)
				continue;
			if (match.capturedStart() <= column)
				gvimExecuteSearch(QStringLiteral("(?<![A-Za-z0-9_$])") +
					QRegularExpression::escape(match.captured()) + QStringLiteral("(?![A-Za-z0-9_$])"),
					ch == '*' ? '/' : '?');
			break;
		}
	} else {
		m_gvimMessage = QStringLiteral("未支持：%1").arg(ch);
	}
	m_gvimCountText.clear();
	if (!gvVisual() && !gv.inserting)
		gvimResetPending();
}

bool EditorView::handleGvimNormalKey(QKeyEvent *event) {
	const int key = event->key();
	const auto mods = event->modifiers() & ~Qt::KeypadModifier;
	bool control = mods == Qt::ControlModifier;
#ifdef Q_OS_MACOS
	control = control || mods == Qt::MetaModifier;
#endif
	if (key == Qt::Key_Escape) {
		if (!m_gv.recording.isNull())
			m_gv.macros[m_gv.recording] += escapeKey;
		gvCancel();
		return true;
	}
	QChar ch = event->text().size() == 1 ? event->text().front() : QChar();
	if (control && key == Qt::Key_V)
		ch = blockKey;
	else if (mods == Qt::NoModifier) {
		switch (key) {
		case Qt::Key_Left: ch = 'h'; break;
		case Qt::Key_Down: ch = 'j'; break;
		case Qt::Key_Up: ch = 'k'; break;
		case Qt::Key_Right: ch = 'l'; break;
		default: break;
		}
	} else if (mods != Qt::ShiftModifier && !control) {
		return true;
	}
	const bool pageKey = mods == Qt::NoModifier && (key == Qt::Key_PageDown || key == Qt::Key_PageUp);
	const bool full = pageKey || (control && (key == Qt::Key_F || key == Qt::Key_B));
	const bool half = control && (key == Qt::Key_D || key == Qt::Key_U);
	m_gvimMessage.clear();
	if ((full || half) && !gvVisual()) {
		const int direction = (key == Qt::Key_PageUp || key == Qt::Key_B || key == Qt::Key_U) ? -1 : 1;
		const int first = int(send(SCI_GETFIRSTVISIBLELINE));
		const int distance = full ? gvimCount() : (m_gvimCountText.isEmpty()
			? std::max(1, int(send(SCI_LINESONSCREEN)) / 2) : gvimCount());
		for (int i = 0; i < distance; ++i) {
			const auto before = send(SCI_GETCURRENTPOS);
			if (full)
				send(direction > 0 ? SCI_PAGEDOWN : SCI_PAGEUP);
			else
				send(direction > 0 ? SCI_LINEDOWN : SCI_LINEUP);
			if (send(SCI_GETCURRENTPOS) == before)
				break;
		}
		if (half) {
			send(SCI_SETFIRSTVISIBLELINE, std::max(0, first + direction * distance));
			send(SCI_SCROLLCARET);
		}
		gvimResetPending();
	} else if (control && key == Qt::Key_R && !gvVisual()) {
		if (gvimEnsureWritable())
			send(SCI_REDO);
		gvimResetPending();
	} else if (ch == blockKey || (!control && ch.isPrint())) {
		gvKey(ch);
	}
	emit gvimStateChanged();
	return true;
}

} // namespace svedit
