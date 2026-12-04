// 主窗口悬停弹窗里的代码行（签名/detail 行）与编辑器同源着色。
#include "app/HoverTooltip.h"
#include "app/MainWindow.h"
#include "app/Theme.h"
#include "editor/EditorView.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QtTest>

using namespace svedit;

namespace {

void writeText(const QString &path, const QString &text) {
	QFile file(path);
	QVERIFY2(file.open(QIODevice::WriteOnly | QIODevice::Truncate), qPrintable(path));
	file.write(text.toUtf8());
}

/// 把光标移到 needle 上并等悬停计时器出窗（沿用 tst_duplicate_module_notice 的做法）。
HoverTooltip *hoverSymbol(MainWindow &window, EditorView *editor, const QString &needle,
	QString *plainOut, QString *htmlOut) {
	const QString text = editor->documentText();
	const int charIndex = text.indexOf(needle);
	if (charIndex < 0)
		return nullptr;
	const int pos = static_cast<int>(text.left(charIndex).toUtf8().size());
	const int x = static_cast<int>(editor->send(SCI_POINTXFROMPOSITION, 0, pos)) + 2;
	const int y = static_cast<int>(editor->send(SCI_POINTYFROMPOSITION, 0, pos)) + 2;
	QTest::mouseMove(editor->viewport(), QPoint(2, 2));
	QTest::qWait(20);
	QTest::mouseMove(editor->viewport(), QPoint(x, y));
	QTest::qWait(1300);
	HoverTooltip *tip = window.findChild<HoverTooltip *>();
	if (!tip || !tip->isVisible())
		return nullptr;
	auto *browser = tip->findChild<QTextBrowser *>(QStringLiteral("hoverTooltipBrowser"));
	if (plainOut)
		*plainOut = browser ? browser->toPlainText() : QString();
	if (htmlOut)
		*htmlOut = browser ? browser->toHtml() : QString();
	return tip;
}

} // namespace

class TestHoverSnippetHighlight : public QObject {
	Q_OBJECT
private slots:

	/// 悬停 function 名：签名行里的 function/input 必须是关键字色，而不是整行正文色。
	void routineHoverSignatureUsesLexerColors() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state")).toLocal8Bit());
		const QString root = dir.path();
		writeText(QDir(root).filePath(QStringLiteral("demo.sv")), QStringLiteral(
			"module demo;\n"
			"  // 计算函数\n"
			"  function automatic int add_one(input int value);\n"
			"    add_one = value + 1;\n"
			"  endfunction\n"
			"endmodule\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(QDir(root).filePath(QStringLiteral("demo.sv"))));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setFocus();
		QTest::qWait(30);

		QString plain;
		QString html;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("add_one"), &plain, &html);
		QVERIFY2(tip != nullptr, "悬停应弹出例程签名提示");
		QVERIFY2(plain.contains(QStringLiteral("function")), qPrintable(plain));

		const EditorThemeColors &colors = themeById(QStringLiteral("light")).editor;
		const QString keywordHex = colors.keyword.name();
		QVERIFY2(!keywordHex.isEmpty(), qPrintable(keywordHex));
		QVERIFY2(html.contains(keywordHex, Qt::CaseInsensitive),
			qPrintable(QStringLiteral("签名行缺少关键字色 %1：%2").arg(keywordHex, html)));
		// 注释行仍走注释色（上一行注释也会带进弹窗）。
		QVERIFY2(html.contains(colors.comment.name(), Qt::CaseInsensitive)
			|| html.contains(colors.commentDoc.name(), Qt::CaseInsensitive),
			qPrintable(html));
	}

	/// 非 HDL 文档的悬停内容保持纯文本，不被半截高亮。
	void nonHdlHoverStaysPlainText() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_STATE_DIR", QDir(dir.path()).filePath(QStringLiteral("state2")).toLocal8Bit());
		const QString root = dir.path();
		const QString listPath = QDir(root).filePath(QStringLiteral("demo.f"));
		writeText(listPath, QStringLiteral("+incdir+./rtl\n./rtl/top.v\n"));

		MainWindow window;
		window.setRestoreOnStartup(false);
		window.resize(1200, 800);
		window.show();
		QVERIFY(window.openPath(listPath));
		EditorView *editor = window.currentEditor();
		QVERIFY(editor != nullptr);
		editor->setFocus();
		QTest::qWait(30);

		QString plain;
		QString html;
		HoverTooltip *tip = hoverSymbol(window, editor, QStringLiteral("top"), &plain, &html);
		if (!tip)
			QSKIP("文件列表项没有悬停弹窗，本用例只验证出现弹窗时不着色");
		const EditorThemeColors &colors = themeById(QStringLiteral("light")).editor;
		QVERIFY2(!html.contains(colors.keyword.name(), Qt::CaseInsensitive), qPrintable(html));
	}
};

QTEST_MAIN(TestHoverSnippetHighlight)

#include "tst_hover_snippet_highlight.moc"
