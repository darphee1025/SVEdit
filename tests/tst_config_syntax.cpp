// 项目配置/文件列表的高亮分段：选项、注释、变量、字符串与未知选项的归属。
#include "editor/ConfigSyntax.h"

#include <QSet>
#include <QStringList>
#include <QtTest>

using svedit::config::highlight;
using svedit::config::Span;
using svedit::config::Style;

namespace {

/// 后写入的 span 覆盖先写入的，与 Scintilla 的 SETSTYLING 行为一致。
int styleAt(const QVector<Span> &spans, int position) {
	int style = Style::DefaultStyle;
	for (const Span &span : spans) {
		if (position >= span.start && position < span.start + span.length)
			style = span.style;
	}
	return style;
}

} // namespace

class TestConfigSyntax : public QObject {
	Q_OBJECT

private slots:
	void projectFileStylesOptionsAndComments() {
		const QString text = QStringLiteral(
			"# 项目说明\n"
			"-name demo\n"
			"-base ${PROJECT_DIR}/rtl\n"
			"-mystery value  # 未知选项与行尾注释\n"
			"rtl/top.sv\n");
		const QVector<Span> spans = highlight(text, false);
		QCOMPARE(styleAt(spans, 2), Style::CommentStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("-name"))), Style::OptionStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("demo"))), Style::ValueStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("${PROJECT_DIR}"))),
			Style::VariableStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("-mystery"))),
			Style::UnknownOptionStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("未知选项"))), Style::CommentStyle);
		// 不带选项名的整行是源文件路径
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("rtl/top.sv"))), Style::ValueStyle);
	}

	void fileListStylesTokensDirectivesAndBlockComments() {
		const QString text = QStringLiteral(
			"# 普通注释\n"
			"# svedit-env RTL=/x/y\n"
			"+define+SIM=1 rtl/top.sv\n"
			"/* 块注释\n"
			"   继续 */ -f next.f\n");
		const QVector<Span> spans = highlight(text, true);
		QCOMPARE(styleAt(spans, 2), Style::CommentStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("svedit-env"))), Style::OptionStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("/x/y"))), Style::ValueStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("+define+SIM=1"))),
			Style::OptionStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("rtl/top.sv"))), Style::ValueStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("块注释"))), Style::CommentStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("继续"))), Style::CommentStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("-f"))), Style::OptionStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("next.f"))), Style::ValueStyle);
	}

	void quotedPathsKeepVariablesInsideStringsPlain() {
		const QString text = QStringLiteral("-file \"$RTL/top $1.sv\"\n");
		const QVector<Span> spans = highlight(text, false);
		const int quote = text.indexOf(QLatin1Char('"'));
		QCOMPARE(styleAt(spans, quote), Style::StringStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("$RTL"))), Style::VariableStyle);
	}

	void unknownVariablesGetStyleAndReport() {
		const QString text = QStringLiteral(
			"-env RTL=$PWD/rtl\n"
			"-base $RTL/top\n"
			"-file ${MISSING}/x.sv\n");
		QSet<QString> known;
		known << QStringLiteral("PWD") << QStringLiteral("RTL");
		QVector<svedit::config::UnknownVariable> unknown;
		const QVector<Span> spans = highlight(text, false, &known, &unknown);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("$RTL"))), Style::VariableStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("${MISSING}"))),
			Style::UnknownVariableStyle);
		// 变量名本身也标出来，未知项按出现顺序报告，偏移与 span 同一坐标系。
		QCOMPARE(unknown.size(), 1);
		QVERIFY2(!unknown.isEmpty(), QStringLiteral("未收集到未知变量").toUtf8());
		QCOMPARE(unknown.at(0).name, QStringLiteral("MISSING"));
		QCOMPARE(unknown.at(0).start, text.indexOf(QStringLiteral("${MISSING}")));
		QCOMPARE(unknown.at(0).length, 10);
	}

	void literalDollarAndEmptyReferenceStayPlain() {
		const QString text = QStringLiteral("-file \"$$net 1.sv\"\n-file \"${}\"\n");
		QSet<QString> known;
		QVector<svedit::config::UnknownVariable> unknown;
		const QVector<Span> spans = highlight(text, false, &known, &unknown);
		// $$ 是字面量美元符，后面的 net 不是变量；${} 没有名字，不提示。
		QCOMPARE(unknown.size(), 0);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("net"))), Style::StringStyle);
	}

	void declaredVariableNamesCoverBothSyntaxes() {
		const QString project = QStringLiteral(
			"-env RTL=/x\n-ENV TOP=/y\n  -env   MID =/z\n-env BAD\n");
		QStringList names = svedit::config::declaredVariableNames(project, false);
		names.sort();
		QCOMPARE(names, (QStringList{ QStringLiteral("MID"), QStringLiteral("RTL"),
			QStringLiteral("TOP") }));
		const QString list = QStringLiteral(
			"# svedit-env A=1\n# svedit-env start B=2\n# svedit-env end\n");
		QCOMPARE(svedit::config::declaredVariableNames(list, true),
			(QStringList{ QStringLiteral("A"), QStringLiteral("B") }));
	}

	void fileListDefinesAreStyledAsDirectives() {
		const QString text = QStringLiteral("#define SIM 1 // 仿真\n#undef SIM\n");
		const auto spans = highlight(text, true);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("define"))), Style::OptionStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("undef"))), Style::OptionStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("SIM"))), Style::ValueStyle);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("仿真"))), Style::CommentStyle);
	}
};

QTEST_GUILESS_MAIN(TestConfigSyntax)
#include "tst_config_syntax.moc"
