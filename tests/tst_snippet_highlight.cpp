#include "app/Theme.h"
#include "editor/SnippetHighlight.h"

#include <QtTest>

#include <QRegularExpression>

using namespace svedit;

namespace {

/// 每个样式给一个可区分的哨兵色，断言时只看「这个词被涂成了哪个色」，
/// 避免把具体主题实色写进测试（主题实色由 tst_theme_semantic 与 docs/语义色档位.md 守护）。
EditorThemeColors sentinelColors() {
	EditorThemeColors colors;
	colors.foreground = QColor(QStringLiteral("#101010"));
	colors.comment = QColor(QStringLiteral("#202020"));
	colors.commentDoc = QColor(QStringLiteral("#303030"));
	colors.number = QColor(QStringLiteral("#404040"));
	colors.keyword = QColor(QStringLiteral("#505050"));
	colors.keyword2 = QColor(QStringLiteral("#606060"));
	colors.keyword3 = QColor(QStringLiteral("#707070"));
	colors.string = QColor(QStringLiteral("#808080"));
	colors.stringEol = QColor(QStringLiteral("#909090"));
	colors.preprocessor = QColor(QStringLiteral("#a0a0a0"));
	colors.operatorColor = QColor(QStringLiteral("#b0b0b0"));
	colors.identifier = QColor(QStringLiteral("#c0c0c0"));
	colors.user = QColor(QStringLiteral("#d0d0d0"));
	colors.portConnect = QColor(QStringLiteral("#e0e0e0"));
	return colors;
}

const QRegularExpression &spanPattern() {
	static const QRegularExpression re(QStringLiteral(
		"<span style=\"([^\"]*)\">([^<]*)</span>"));
	return re;
}

/// span 文本是 HTML 片段：还原 &nbsp; 与实体，才能和源码里的原始写法对比。
QString normalizeSpaces(const QString &text) {
	QString plain = text;
	plain.replace(QStringLiteral("&nbsp;"), QStringLiteral(" "));
	plain.replace(QStringLiteral("&quot;"), QStringLiteral("\""));
	plain.replace(QStringLiteral("&lt;"), QStringLiteral("<"));
	plain.replace(QStringLiteral("&gt;"), QStringLiteral(">"));
	plain.replace(QStringLiteral("&amp;"), QStringLiteral("&"));
	return plain;
}

/// 找到文本（忽略 &nbsp; 还原的空格）等于 word 的那个 span，返回它的 color: 值；找不到返回无效色。
QColor colorOfWord(const QString &html, const QString &word) {
	QRegularExpressionMatchIterator it = spanPattern().globalMatch(html);
	while (it.hasNext()) {
		const QRegularExpressionMatch match = it.next();
		if (normalizeSpaces(match.captured(2)) != word)
			continue;
		const QString style = match.captured(1);
		const int hash = style.indexOf(QLatin1Char('#'));
		if (hash >= 0)
			return QColor(style.mid(hash, 7));
	}
	return {};
}

bool hasSpan(const QString &html) {
	return spanPattern().match(html).hasMatch();
}

/// 去掉 span 外壳后的可见文本（&nbsp; 还原为空格），用来核对缩进是否原样保留。
QString visibleTextOf(const QString &html) {
	QString out;
	QRegularExpressionMatchIterator it = spanPattern().globalMatch(html);
	while (it.hasNext())
		out += normalizeSpaces(it.next().captured(2));
	return out;
}

} // namespace

class TestSnippetHighlight : public QObject {
	Q_OBJECT

private slots:

	/// 关键字必须走主题的关键字色，而不是整行正文色——这正是修复前弹窗的表现。
	void keywordUsesEditorThemeKeywordColor() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(QStringLiteral("module top;\n"),
			QString(), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QCOMPARE(colorOfWord(lines.first(), QStringLiteral("module")), colors.keyword);
	}

	void commentStringAndNumberUseTheirOwnColors() {
		const EditorThemeColors colors = sentinelColors();
		const QString text = QStringLiteral(
			"// tail text\n"
			"wire [7:0] data = 8'hff; // keep\n"
			"string name = \"uvm_test_top\";\n");
		const QStringList lines = highlightSnippetHtml(text, QStringLiteral("systemverilog"),
			0, 2, colors);
		QCOMPARE(lines.size(), 3);
		QCOMPARE(colorOfWord(lines.at(0), QStringLiteral("// tail text")), colors.comment);
		QCOMPARE(colorOfWord(lines.at(1), QStringLiteral("wire")), colors.keyword);
		QCOMPARE(colorOfWord(lines.at(1), QStringLiteral("8'hff")), colors.number);
		QCOMPARE(colorOfWord(lines.at(1), QStringLiteral("// keep")), colors.comment);
		QCOMPARE(colorOfWord(lines.at(2), QStringLiteral("\"uvm_test_top\"")), colors.string);
	}

	/// 注释里的文档关键字（note/brief/…）走注释文档色，与编辑器同一套词法。
	void docKeywordInsideCommentUsesCommentDocColor() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(QStringLiteral("// note text\n"),
			QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QCOMPARE(colorOfWord(lines.first(), QStringLiteral("// ")), colors.comment);
		QCOMPARE(colorOfWord(lines.first(), QStringLiteral("note")), colors.commentDoc);
	}

	void preprocessorDirectiveUsesPreprocessorColor() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("`ifdef SIM\n"), QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QCOMPARE(colorOfWord(lines.first(), QStringLiteral("`ifdef")), colors.preprocessor);
	}

	/// 跨行块注释的状态靠「向前预热」恢复：片段落在注释中间时仍应是注释色。
	void blockCommentStateRecoveredByWarmup() {
		const EditorThemeColors colors = sentinelColors();
		const QString text = QStringLiteral(
			"/* 头部说明\n"
			"   第二行\n"
			"   第三行\n"
			"   第四行\n"
			"*/\n");
		const QStringList warm = highlightSnippetHtml(text, QStringLiteral("verilog"),
			3, 3, colors);
		QCOMPARE(warm.size(), 1);
		QCOMPARE(colorOfWord(warm.first(), QStringLiteral("   第四行")), colors.comment);

		// 预热关掉时状态无从恢复，只能按正文渲染——这条断言把「有界预热」这个取舍钉住。
		const QStringList cold = highlightSnippetHtml(text, QStringLiteral("verilog"),
			3, 3, colors, 0);
		QCOMPARE(cold.size(), 1);
		QVERIFY2(colorOfWord(cold.first(), QStringLiteral("   第四行")) != colors.comment,
			"零预热不应把注释中段判成注释色");
	}

	/// 样式游程按 UTF-8 字符边界切分，中文不能被拆成半个字。
	void chineseTextSurvivesRunSplitting() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("// 完成判断（被选中方当拍完成，给 ack）\n"),
			QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QVERIFY(normalizeSpaces(lines.first())
			.contains(QStringLiteral("完成判断（被选中方当拍完成，给 ack）")));
		QCOMPARE(colorOfWord(lines.first(),
			QStringLiteral("// 完成判断（被选中方当拍完成，给 ack）")), colors.comment);
	}

	void indentationBecomesNonBreakingSpaces() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("    assign data = 1;\n"), QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QVERIFY(visibleTextOf(lines.first()).startsWith(QStringLiteral("    assign")));
		QVERIFY(lines.first().contains(QStringLiteral("&nbsp;&nbsp;&nbsp;&nbsp;")));
	}

	void tabsBecomeFourNonBreakingSpaces() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("\tassign data = 1;\n"), QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QVERIFY(visibleTextOf(lines.first()).startsWith(QStringLiteral("    assign")));
	}

	void htmlSpecialCharactersAreEscaped() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("wire [7:0] a = b & c; // x < y > z\n"),
			QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		const QString html = lines.first();
		QVERIFY2(!html.contains(QStringLiteral("b & c")), "& 必须转义");
		QVERIFY(html.contains(QStringLiteral("&amp;")));
		QVERIFY(html.contains(QStringLiteral("&lt;")));
		QVERIFY(html.contains(QStringLiteral("&gt;")));
	}

	/// 非 HDL 语言不接这套词法器，保持原来的转义纯文本，不能悄悄画成半截高亮。
	void nonHdlLanguageFallsBackToPlainText() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(QStringLiteral("key: value\n"),
			QStringLiteral("yaml"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QVERIFY2(!hasSpan(lines.first()), "非 HDL 不应产出着色 span");
		QCOMPARE(lines.first(), QStringLiteral("key:&nbsp;value"));
	}

	void outOfRangeLinesClampAndEmptyTextReturnsNothing() {
		const EditorThemeColors colors = sentinelColors();
		QVERIFY(highlightSnippetHtml(QString(), QStringLiteral("verilog"), 0, 3, colors).isEmpty());
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("module top;\n"), QStringLiteral("verilog"), 5, 9, colors);
		QVERIFY2(lines.size() <= 1, "越界行号应被夹到文件范围内");
	}

	void crlfLineEndsDoNotLeakIntoHtml() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("module top;\r\n"), QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QVERIFY2(!lines.first().contains(QLatin1Char('\r')), "行尾 \\r 必须去掉");
		QCOMPARE(colorOfWord(lines.first(), QStringLiteral("module")), colors.keyword);
	}

	/// 单行代码片段（声明签名之类）走同一个着色器。
	void fragmentHelperColorsSingleLine() {
		const EditorThemeColors colors = sentinelColors();
		const QString html = highlightCodeFragmentHtml(
			QStringLiteral("function void build_phase(uvm_phase phase);"),
			QStringLiteral("systemverilog"), colors);
		QCOMPARE(colorOfWord(html, QStringLiteral("function")), colors.keyword);
		// void 属于 SystemVerilog 关键字表（表 1 → SCE_V_WORD2），与编辑器同一档色。
		QCOMPARE(colorOfWord(html, QStringLiteral("void")), colors.keyword2);
	}

	/// 取色表只有一份：编辑器与片段共用 hdlLexerStyleEntries，改这里两处同时生效。
	void styleTableIsTheSingleSourceForHdlColors() {
		const EditorThemeColors colors = sentinelColors();
		const QVector<LexerStyleEntry> entries = hdlLexerStyleEntries(colors);
		QVERIFY2(entries.size() >= 19, "HDL 样式表条目数明显减少，检查是否漏了样式");
		int keywordEntries = 0;
		for (const LexerStyleEntry &entry : entries) {
			if (entry.color == colors.keyword)
				++keywordEntries;
		}
		QVERIFY2(keywordEntries >= 4, "关键字/方向样式应统一回关键字色");
	}

	/// 与编辑器同一张词法表：端口方向声明整段被 portstyling 标成方向样式后，
	/// 片段里仍回落到关键字色，不会把端口名也涂成方向色。
	void portDirectionFallsBackToKeywordColor() {
		const EditorThemeColors colors = sentinelColors();
		const QStringList lines = highlightSnippetHtml(
			QStringLiteral("module m(input clk, output [7:0] dout);\n"),
			QStringLiteral("verilog"), 0, 0, colors);
		QCOMPARE(lines.size(), 1);
		QCOMPARE(colorOfWord(lines.first(), QStringLiteral("input")), colors.keyword);
		QCOMPARE(colorOfWord(lines.first(), QStringLiteral("output")), colors.keyword);
	}
};

QTEST_GUILESS_MAIN(TestSnippetHighlight)

#include "tst_snippet_highlight.moc"
