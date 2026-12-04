// 仿真/工具日志高亮分段：UVM/xmsim/legacy/VCS/Questa 行型与段落样式。
// 覆盖 irun.log 的实测格式；编辑器按 UTF-8 字节换算，见 EditorView::restyleLog。
#include "log/LogSyntax.h"

#include <QtTest>

using namespace svedit;

namespace {

/// 取某个字符位置最终生效的样式：基色先写、覆盖段后写，后写的胜出。
int styleAt(const QVector<log::Span> &spans, int position)
{
	int style = log::DefaultStyle;
	for (const log::Span &span : spans) {
		if (position >= span.start && position < span.start + span.length)
			style = span.style;
	}
	return style;
}

} // namespace

class TestLogSyntax : public QObject {
	Q_OBJECT

private slots:
	void uvmInfoLineMarksPrefixTimeIdAndMessage()
	{
		const QString text = QStringLiteral(
			"UVM_INFO @ 2203.00: [scb] vec.pkt_src 3th line passed!");
		const QVector<log::Span> spans = log::highlight(text);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("UVM_INFO"))),
			int(log::InfoPrefixStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("@ 2203.00"))), int(log::TimeStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("[scb]"))), int(log::IdStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("vec.pkt_src"))), int(log::PathStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("passed!"))), int(log::SuccessStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("3th line"))), int(log::DefaultStyle));
	}

	void uvmWarningLineKeepsWholeLineSeverity()
	{
		const QString text = QStringLiteral(
			"UVM_WARNING @ 203000.00: [HANG] TB:No comparison occurs in 100k cycles!");
		const QVector<log::Span> spans = log::highlight(text);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("UVM_WARNING"))),
			int(log::WarningBoldStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("@ 203000.00"))), int(log::TimeStyle));
		// [HANG] 与消息正文继承整行基色。
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("[HANG]"))), int(log::WarningStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("cycles!"))), int(log::WarningStyle));
	}

	void uvmErrorLineUsesErrorTier()
	{
		const QString text = QStringLiteral("UVM_ERROR @ 100.00: [TB] mismatch detected");
		const QVector<log::Span> spans = log::highlight(text);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("UVM_ERROR"))),
			int(log::ErrorBoldStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("mismatch"))), int(log::ErrorStyle));
	}

	void legacyWarningPathIsBlue()
	{
		const QString text = QStringLiteral(
			"WARNING: tb_top.u_dut.u_param.i_div_calc.U1.DWF_div_uns: Division by zero");
		const QVector<log::Span> spans = log::highlight(text);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("WARNING:"))),
			int(log::WarningBoldStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("tb_top.u_dut"))), int(log::PathStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("DWF_div_uns"))), int(log::PathStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("Division"))), int(log::DefaultStyle));
	}

	void toolCodeOnlyColorsSeverityCode()
	{
		const QString warn = QStringLiteral(
			"xmsim: *W,PRHOPT: The design contains optimized signals.");
		const QVector<log::Span> warnSpans = log::highlight(warn);
		QCOMPARE(styleAt(warnSpans, warn.indexOf(QStringLiteral("xmsim:"))),
			int(log::InfoPrefixStyle));
		QCOMPARE(styleAt(warnSpans, warn.indexOf(QStringLiteral("*W,PRHOPT:"))),
			int(log::WarningStyle));
		QCOMPARE(styleAt(warnSpans, warn.indexOf(QStringLiteral("The design"))),
			int(log::DefaultStyle));

		const QString error = QStringLiteral("xmsim: *E,ASRTST: assertion failed");
		const QVector<log::Span> errorSpans = log::highlight(error);
		QCOMPARE(styleAt(errorSpans, error.indexOf(QStringLiteral("*E,ASRTST:"))),
			int(log::ErrorStyle));
	}

	void reportCountLinesDoNotAlarmOnZero()
	{
		const QString zero = QStringLiteral("UVM_ERROR :    0");
		const QVector<log::Span> zeroSpans = log::highlight(zero);
		QCOMPARE(styleAt(zeroSpans, zero.indexOf(QStringLiteral("UVM_ERROR"))),
			int(log::ErrorStyle));
		QCOMPARE(styleAt(zeroSpans, zero.indexOf(QStringLiteral("0"))), int(log::DefaultStyle));

		const QString two = QStringLiteral("UVM_WARNING :    2");
		const QVector<log::Span> twoSpans = log::highlight(two);
		QCOMPARE(styleAt(twoSpans, two.indexOf(QStringLiteral("UVM_WARNING"))),
			int(log::WarningStyle));
		QCOMPARE(styleAt(twoSpans, two.indexOf(QStringLiteral("2"))), int(log::TimeStyle));
	}

	void verdictPromptAndRule()
	{
		const QString hang = QStringLiteral("TEST CASE HANG");
		QCOMPARE(styleAt(log::highlight(hang), hang.indexOf(QStringLiteral("TEST"))),
			int(log::ErrorBoldStyle));

		const QString pass = QStringLiteral("TEST PASSED");
		QCOMPARE(styleAt(log::highlight(pass), pass.indexOf(QStringLiteral("TEST"))),
			int(log::SuccessBoldStyle));

		const QString prompt = QStringLiteral("xcelium> database waves");
		const QVector<log::Span> promptSpans = log::highlight(prompt);
		QCOMPARE(styleAt(promptSpans, prompt.indexOf(QStringLiteral("xcelium>"))),
			int(log::PromptStyle));
		QCOMPARE(styleAt(promptSpans, prompt.indexOf(QStringLiteral("database"))),
			int(log::DefaultStyle));

		const QString rule = QStringLiteral("--------------------------------------------------");
		QCOMPARE(styleAt(log::highlight(rule), rule.size() / 2), int(log::RuleStyle));

		const QString header = QStringLiteral("#### Factory Configuration (*)");
		QCOMPARE(styleAt(log::highlight(header), header.size() / 2), int(log::RuleStyle));
	}

	void simulationCompleteColorsFinishAndTime()
	{
		const QString text = QStringLiteral(
			"Simulation complete via $finish(1) at time 203 US + 30");
		const QVector<log::Span> spans = log::highlight(text);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("$finish(1)"))),
			int(log::KeywordStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("203 US + 30"))),
			int(log::TimeStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("Simulation"))),
			int(log::DefaultStyle));
	}

	void optionDumpColorsOptionsAndPaths()
	{
		const QString home = QStringLiteral("\t-uvmhome /tools/cad/uvm/1.2/sv");
		const QVector<log::Span> homeSpans = log::highlight(home);
		QCOMPARE(styleAt(homeSpans, home.indexOf(QStringLiteral("-uvmhome"))),
			int(log::OptionStyle));
		QCOMPARE(styleAt(homeSpans, home.indexOf(QStringLiteral("/tools/cad/uvm/1.2/sv"))),
			int(log::ArgPathStyle));

		const QString flag = QStringLiteral("\t-R");
		QCOMPARE(styleAt(log::highlight(flag), flag.indexOf(QStringLiteral("-R"))),
			int(log::OptionStyle));

		const QString define = QStringLiteral("\t-define FF_DLY=0.1");
		const QVector<log::Span> defineSpans = log::highlight(define);
		QCOMPARE(styleAt(defineSpans, define.indexOf(QStringLiteral("-define"))),
			int(log::OptionStyle));
		QCOMPARE(styleAt(defineSpans, define.indexOf(QStringLiteral("FF_DLY"))),
			int(log::DefaultStyle));

		// +VAR=/path 的内嵌绝对路径也要上参数路径色。
		const QString simDir = QStringLiteral("\t+SIM_DIR=/proj/sim/data");
		const QVector<log::Span> simDirSpans = log::highlight(simDir);
		QCOMPARE(styleAt(simDirSpans, simDir.indexOf(QStringLiteral("+SIM_DIR"))),
			int(log::OptionStyle));
		QCOMPARE(styleAt(simDirSpans, simDir.indexOf(QStringLiteral("/proj/sim/data"))),
			int(log::ArgPathStyle));
	}

	void idSummaryLineColorsBothColumns()
	{
		const QString text = QStringLiteral("[scb]  3390");
		const QVector<log::Span> spans = log::highlight(text);
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("[scb]"))), int(log::IdStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("3390"))), int(log::TimeStyle));
	}

	void severityTierKeepsDockRulesAndAnchoredFormats()
	{
		QCOMPARE(log::severityTier(QStringLiteral("uvm_error blah")), 2);
		QCOMPARE(log::severityTier(QStringLiteral("xmsim: *E,CODE: ...")), 2);
		QCOMPARE(log::severityTier(QStringLiteral("xmsim: *W,OLDURR: ...")), 1);
		QCOMPARE(log::severityTier(QStringLiteral("Error-[SE] Syntax error")), 2);
		QCOMPARE(log::severityTier(QStringLiteral("Warning-[vpath] something")), 1);
		QCOMPARE(log::severityTier(QStringLiteral("# ** Error: foo")), 2);
		QCOMPARE(log::severityTier(QStringLiteral("# ** Warning: foo")), 1);
		QCOMPARE(log::severityTier(QStringLiteral("ERROR: x")), 2);
		QCOMPARE(log::severityTier(QStringLiteral("Created default SHM database waves")), 0);
	}

	void multilineOffsetsAndChineseMessages()
	{
		const QString text = QStringLiteral(
			"Created default SHM database waves\nUVM_INFO @ 1.00: [TB] 中文消息\n");
		const QVector<log::Span> spans = log::highlight(text);
		const int info = text.indexOf(QStringLiteral("UVM_INFO"));
		QVERIFY(info > 0);
		QCOMPARE(styleAt(spans, info), int(log::InfoPrefixStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("[TB]"))), int(log::IdStyle));
		QCOMPARE(styleAt(spans, text.indexOf(QStringLiteral("中文消息"))), int(log::DefaultStyle));

		const QString crlf = QStringLiteral("UVM_INFO @ 1.00: [TB] ok\r\n");
		const QVector<log::Span> crlfSpans = log::highlight(crlf);
		QCOMPARE(styleAt(crlfSpans, crlf.indexOf(QStringLiteral("UVM_INFO"))),
			int(log::InfoPrefixStyle));
	}

	void tableRowsStayPlain()
	{
		const QString text = QStringLiteral(
			"  bus_top_env      bus_top_env              -     @556");
		QVERIFY(log::highlight(text).isEmpty());
	}
};

QTEST_MAIN(TestLogSyntax)
#include "tst_log_syntax.moc"
