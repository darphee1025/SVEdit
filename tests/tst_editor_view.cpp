// 编辑内核验证（M0 关键问题：多光标 / UTF-8 中文 / 行距 / 撤销 / 随包字体 / 词法着色）。
// 通过 offscreen 平台运行，不替代真实 X11 环境下的视觉验收。
#include "app/Theme.h"
#include "doc/DocumentService.h"
#include "dump/DumpStructure.h"
#include "editor/DumpColumnRuler.h"
#include "editor/EditorView.h"
#include "hdl/HdlStructure.h"
#include "hdl/Preprocessor.h"
#include "input/CandidatePopup.h"
#include "input/TextInputEdit.h"
#include "input/TextInputPlainTextEdit.h"
#include "input/PinyinUserStore.h"
#include "lint/BuiltinLint.h"

#include <QRegularExpressionValidator>
#include <QScrollBar>
#include <QVBoxLayout>
#include "resources/ResourcePaths.h"
#include "resources/BundledFont.h"
#include "resources/SystemFonts.h"
#include "resources/FontPolicy.h"
#include "resources/UserFonts.h"

#include <QApplication>
#include <QAction>
#include <QByteArray>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QWidgetAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QFontDatabase>
#include <QLabel>
#include <QFontMetrics>
#include <QMenu>
#include <QRawFont>
#include <QRect>
#include <QScreen>
#include <QSignalSpy>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <QtTest>

#include <Scintilla.h>
#include <SciLexer.h>

#include <algorithm>

using svedit::BundledFont;
using svedit::BundledFontEntry;
using svedit::applyFontToWidgetTree;
using svedit::fontFallbackFamilies;
using svedit::BundledFontReport;
using svedit::DocumentService;
using svedit::EditorView;
using svedit::LineEnding;
using svedit::LoadReport;
using svedit::ResourcePaths;
namespace dump = svedit::dump;

class TestEditorView : public QObject {
	Q_OBJECT

private:
	static QString pinyinFixture(const QTemporaryDir &dir) {
		const QString path = dir.filePath(QStringLiteral("pinyin.tsv"));
		QFile file(path);
		if (!file.open(QIODevice::WriteOnly))
			return QString();
		file.write(QStringLiteral("复位\tfu wei\t100\n窗口\tchuang kou\t90\n").toUtf8());
		return path;
	}

	/// Scintilla 位置按 UTF-8 字节计数，QString 下标按 UTF-16 计数；两者必须换算。
	static int toBytePosition(const QString &text, int charIndex) {
		return static_cast<int>(text.left(charIndex).toUtf8().size());
	}

	/// 取 needle 首次出现位置的样式编号；needle 不存在时返回 -1。
	int styleAt(EditorView &view, const QString &text, const QString &needle, int fromChar = 0) {
		const int charIndex = text.indexOf(needle, fromChar);
		if (charIndex < 0)
			return -1;
		return static_cast<int>(view.send(SCI_GETSTYLEAT, toBytePosition(text, charIndex), 0));
	}

private slots:
	void bundledFontIsRegisteredAndUsed() {
		const auto &report = BundledFont::install();
		QVERIFY2(report.registered, qPrintable(QStringLiteral("随包字体未注册: %1").arg(report.failureReason)));
		QVERIFY(report.path.startsWith(ResourcePaths::root()));
		QVERIFY(!report.chosenFamily.isEmpty());

		EditorView view;
		const QString applied = view.applyBundledFont();
		const QString resolved = BundledFont::resolvedFamily(12);
		QVERIFY(!resolved.isEmpty());
		QCOMPARE(applied, resolved);

		QByteArray buffer(64, '\0');
		view.sends(SCI_STYLEGETFONT, STYLE_DEFAULT, buffer.data());
		const QString scintillaFamily = QString::fromUtf8(buffer.constData());
		QCOMPARE(scintillaFamily, applied);
	}

	void foldGutterUsesCompactWidth() {
		EditorView view;
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 3)), 11);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINSENSITIVEN, 3)), 1);
	}

	// 行号列(margin 1)不许继承 Scintilla 默认的 ~MaskFolders：否则改动脉条会在行号列
	// 再画一遍（按 22px 列宽算出的 8px 色块，压住数字）。
	void lineNumberMarginDoesNotInheritHistoryMask() {
		EditorView view;
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINMASKN, 1)), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINMASKN, 0)),
			static_cast<int>(SC_MASK_HISTORY));
	}

	// ---- 改动脉条（Change History）：双色细条，最左列（margin 0）----

	void changeHistoryMarksModifiedLines() {
		EditorView view;
		view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
		// 载入后撤销栈为空：默认设置下已启用，最左列展开。
		QVERIFY(static_cast<int>(view.send(SCI_GETCHANGEHISTORY)) != 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 0)), 8);
		view.send(SCI_SETSEL, 8, 8);
		view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
		QVERIFY2(static_cast<int>(view.send(SCI_MARKERGET, 0))
			& (1 << SC_MARKNUM_HISTORY_MODIFIED), "改动行应命中 MODIFIED(23)");
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1))
			& (1 << SC_MARKNUM_HISTORY_MODIFIED), 0);
	}

	void changeHistorySavedAfterSavepoint() {
		EditorView view;
		view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
		view.send(SCI_SETSEL, 8, 8);
		view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
		view.send(SCI_SETSAVEPOINT);
		QVERIFY2(static_cast<int>(view.send(SCI_MARKERGET, 0))
			& (1 << SC_MARKNUM_HISTORY_SAVED), "保存后应命中 SAVED(22)");
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 0))
			& (1 << SC_MARKNUM_HISTORY_MODIFIED), 0);
	}

	void changeHistoryRevertFoldsStates() {
		// 未存改动直接撤销：回到干净态，行上没有任何历史标记（视觉=无条）。
		{
			EditorView view;
			view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
			view.send(SCI_SETSEL, 8, 8);
			view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
			view.send(SCI_UNDO);
			QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 0)), 0);
		}
		// 恢复原样：改→存→撤销（撤销删除的是已存文本），bit 21 置位。
		// 此时文件是脏的（内存回到载入内容、磁盘是保存后的版本），21 号应显示回退蓝条。
		{
			EditorView view;
			view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
			view.send(SCI_SETSEL, 8, 8);
			view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
			view.send(SCI_SETSAVEPOINT);
			view.send(SCI_UNDO);
			QVERIFY2(static_cast<int>(view.send(SCI_MARKERGET, 0))
				& (1 << SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN),
				"存后撤回到原样应命中 REVERTED_TO_ORIGIN(21)");
			QCOMPARE(static_cast<int>(view.send(SCI_GETMODIFY)), 1);
			QCOMPARE(static_cast<int>(view.send(SCI_MARKERSYMBOLDEFINED,
				SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN)), static_cast<int>(SC_MARK_BAR));
		}
		// 干净文档里的 21 号不可见（同一次撤销后重新保存 → 与磁盘一致）。
		{
			EditorView view;
			view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
			view.send(SCI_SETSEL, 8, 8);
			view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
			view.send(SCI_SETSAVEPOINT);
			view.send(SCI_UNDO);
			view.send(SCI_SETSAVEPOINT);
			QCOMPARE(static_cast<int>(view.send(SCI_GETMODIFY)), 0);
			QCOMPARE(static_cast<int>(view.send(SCI_MARKERSYMBOLDEFINED,
				SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN)), static_cast<int>(SC_MARK_EMPTY));
		}
		// 未保存就撤销（文件仍干净）：21 号也不可见。
		{
			EditorView view;
			view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
			view.send(SCI_SETSEL, 8, 8);
			view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
			view.send(SCI_UNDO);
			QCOMPARE(static_cast<int>(view.send(SCI_GETMODIFY)), 0);
			QCOMPARE(static_cast<int>(view.send(SCI_MARKERSYMBOLDEFINED,
				SC_MARKNUM_HISTORY_REVERTED_TO_ORIGIN)), static_cast<int>(SC_MARK_EMPTY));
		}
		// 改回旧版（REVERTED_TO_MODIFIED，内核实测拓扑：改→删→存→撤销）：
		// 撤销把「已保存的删除」退回去，找回的文本本身带改动版本号 → bit 24；
		// 该行与磁盘不同（磁盘是删除后的样子），双色口径并入橙。
		// 注：改①→存→改②→存→撤销一步落在 bit21+22（=恢复原样+已存）；同列同宽、22 后绘制，
		// 视觉为绿（该行同时含已保存与回退片段）。
		{
			EditorView view;
			view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
			view.send(SCI_SETSEL, 8, 8);
			view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("1"));
			view.send(SCI_SETSEL, 8, 9);
			view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>(""));
			view.send(SCI_SETSAVEPOINT);
			view.send(SCI_UNDO);
			QVERIFY2(static_cast<int>(view.send(SCI_MARKERGET, 0))
				& (1 << SC_MARKNUM_HISTORY_REVERTED_TO_MODIFIED),
				"撤销已保存的删除应命中 REVERTED_TO_MODIFIED(24)");
		}
	}

	void changeHistoryDisabledBySetting() {
		EditorView view;
		view.setChangeHistoryEnabled(false);
		view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
		QCOMPARE(static_cast<int>(view.send(SCI_GETCHANGEHISTORY)), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 0)), 0);
		view.send(SCI_SETSEL, 8, 8);
		view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 0)), 0);
		// 撤销栈非空的文档中途打开设置：保持停用（Scintilla 约束）。
		view.setChangeHistoryEnabled(true);
		QCOMPARE(static_cast<int>(view.send(SCI_GETCHANGEHISTORY)), 0);
	}

	void changeHistoryTogglesOnForCleanDocument() {
		EditorView view;
		view.setChangeHistoryEnabled(false);
		view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
		QCOMPARE(static_cast<int>(view.send(SCI_GETCHANGEHISTORY)), 0);
		// 未改动文档撤销栈为空：中途打开设置立即生效。
		view.setChangeHistoryEnabled(true);
		QVERIFY(static_cast<int>(view.send(SCI_GETCHANGEHISTORY)) != 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 0)), 8);
	}

	void changeHistoryDisabledClearsExistingBars() {
		EditorView view;
		view.setDocumentText(QStringLiteral("module t;\nendmodule\n"));
		view.send(SCI_SETSEL, 8, 8);
		view.send(SCI_REPLACESEL, 0, reinterpret_cast<sptr_t>("x"));
		QVERIFY(static_cast<int>(view.send(SCI_MARKERGET, 0))
			& (1 << SC_MARKNUM_HISTORY_MODIFIED));
		view.setChangeHistoryEnabled(false);
		QCOMPARE(static_cast<int>(view.send(SCI_GETCHANGEHISTORY)), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 0)), 0);
		// 停用后历史 marker 不再参与 GetMark，也不会残留在页边。
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 0)), 0);
	}

	void implicitNetFixKeepsCrlfAndKeywordStyling() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("crlf_implicit.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module top(input logic clk);\r\n"
				"  sub u(.b(zz));\r\n"
				"endmodule\r\n"
				"\r\n"
				"module sub(input logic b);\r\n"
				"endmodule\r\n");
		}
		DocumentService document;
		QString text;
		const LoadReport report = document.load(path, &text);
		QVERIFY2(report.ok, qPrintable(report.error));
		QCOMPARE(report.lineEnding, LineEnding::CrLf);

		EditorView view;
		view.resize(800, 300);
		view.show();
		QVERIFY(view.setLanguage(QStringLiteral("systemverilog")));
		view.setDocumentText(text);
		QVERIFY2(!view.documentText().contains(QLatin1Char('\r')),
			"编辑器内存文本应统一为 LF");
		QCOMPARE(view.declareImplicitNets(QStringList{QStringLiteral("zz")}), 1);
		const QString fixed = view.documentText();
		QVERIFY2(!fixed.contains(QLatin1Char('\r')), "插入的声明不能带 CR");
		QVERIFY2(fixed.contains(QStringLiteral("  wire zz;\n")), qPrintable(fixed));
		// 程序化插入的多行也必须走词法器：新行的 wire 要和 module 同为关键字样式。
		view.repaint();
		QTest::qWait(50);
		const int keywordStyle = styleAt(view, fixed, QStringLiteral("module"));
		const int wireStyle = styleAt(view, fixed, QStringLiteral("wire"));
		QVERIFY2(wireStyle == keywordStyle,
			qPrintable(QStringLiteral("wire 样式 %1，关键字样式 %2")
				.arg(wireStyle).arg(keywordStyle)));

		QString error;
		QVERIFY2(document.saveCurrent(fixed, &error), qPrintable(error));
		QFile saved(path);
		QVERIFY(saved.open(QIODevice::ReadOnly));
		const QByteArray bytes = saved.readAll();
		QVERIFY2(bytes.contains("\r\n  wire zz;\r\n"), bytes.constData());
		for (int i = 0; i < bytes.size(); ++i) {
			if (bytes.at(i) != '\n')
				continue;
			QVERIFY2(i > 0 && bytes.at(i - 1) == '\r',
				"保存后的 CRLF 文件不应出现孤立 LF");
		}
	}

	void verilogFoldingHandlesExternAndCustomMacros() {
		EditorView view;
		view.resize(800, 500);
		view.show();
		QVERIFY(view.setLanguage(QStringLiteral("systemverilog")));
		view.setDocumentText(QStringLiteral(
			"class demo_top_env;\n"
			"  extern virtual task run_phase(uvm_phase phase);\n"
			"endclass : demo_top_env\n"
			"\n"
			"`demo_block_begin\n"
			"  `demo_add_item(ITEM_A)\n"
			"`demo_block_end\n"));
		QTest::qWait(150);
		auto level = [&view](int line) {
			return static_cast<int>(view.send(SCI_GETFOLDLEVEL, static_cast<uptr_t>(line))
				& SC_FOLDLEVELNUMBERMASK);
		};
		auto header = [&view](int line) {
			return (view.send(SCI_GETFOLDLEVEL, static_cast<uptr_t>(line))
				& SC_FOLDLEVELHEADERFLAG) != 0;
		};
		// class 正常折叠；extern 声明本身不能变成折叠头，也不能打断类折叠。
		QVERIFY(header(0));
		QCOMPARE(level(0), int(SC_FOLDLEVELBASE));
		QVERIFY(!header(1));
		QCOMPARE(level(1), int(SC_FOLDLEVELBASE) + 1);
		QCOMPARE(level(2), int(SC_FOLDLEVELBASE) + 1);
		QCOMPARE(level(3), int(SC_FOLDLEVELBASE));
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT);
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 1));
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 2));
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 3));
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_EXPAND);

		// 任意 `xxx_begin` / `xxx_end` 预处理宏对按前缀配对折叠。
		QVERIFY(header(4));
		QCOMPARE(level(4), int(SC_FOLDLEVELBASE));
		QCOMPARE(level(5), int(SC_FOLDLEVELBASE) + 1);
		QCOMPARE(level(6), int(SC_FOLDLEVELBASE) + 1);
		view.send(SCI_FOLDLINE, 4, SC_FOLDACTION_CONTRACT);
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 5));
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 6));
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 0));
		view.send(SCI_FOLDLINE, 4, SC_FOLDACTION_EXPAND);
	}

	void bundledFontFileIsMediumStyle() {
		const QString path = ResourcePaths::bundledMonoFontFile();
		QVERIFY2(!path.isEmpty(), "随包字体文件未找到");
		QRawFont raw(path, 12);
		QVERIFY(raw.isValid());
		QCOMPARE(raw.styleName(), QStringLiteral("Medium"));
	}

	void mixedFontListForEditorAndInputMethod() {
		EditorView view;
		const QStringList names{"Ubuntu Mono", BundledFont::install().chosenFamily, QString(80, 'x')};
		view.setFontFamily(names.first(), names.mid(1));
		view.setDocumentText(QStringLiteral("text 中文"));
		const auto font = static_cast<QWidget *>(&view)->inputMethodQuery(Qt::ImFont).value<QFont>();
		QCOMPARE(font.families(), names);
		view.setFontFamily({});
		QCOMPARE(view.resolvedFontFamily(), BundledFont::install().chosenFamily);
	}

	void ubuntuMonoIsBundledWithAllStyles() {
		const BundledFontReport &report = BundledFont::install();
		const BundledFontEntry *ubuntu = nullptr;
		for (const BundledFontEntry &entry : report.entries) {
			if (entry.displayName == QStringLiteral("Ubuntu Mono")) {
				ubuntu = &entry;
				break;
			}
		}
		QVERIFY2(ubuntu != nullptr, "随包列表里没有 Ubuntu Mono");
		QVERIFY(!ubuntu->family.isEmpty());

		QStringList styles;
		for (const QString &path : ResourcePaths::bundledFontFiles()) {
			if (!QFileInfo(path).fileName().startsWith(QStringLiteral("UbuntuMono")))
				continue;
			QRawFont raw(path, 12);
			QVERIFY2(raw.isValid(), qPrintable(path));
			styles << raw.styleName();
		}
		styles.sort(Qt::CaseInsensitive);
		QCOMPARE(styles, QStringList({QStringLiteral("Bold"), QStringLiteral("Bold Italic"),
			QStringLiteral("Italic"), QStringLiteral("Regular")}));

		EditorView view;
		view.setFontFamily(ubuntu->family);
		QCOMPARE(view.resolvedFontFamily(), ubuntu->family);
	}

	void columnModeUsesRectangularSelection() {
		EditorView view;
		view.resize(420, 240);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setDocumentText(QStringLiteral("abc\ndef\nghi\n"));
		view.send(SCI_SETSEL, 1, 9);
		view.setColumnSelectionMode(true);
		QVERIFY(view.columnSelectionMode());
		QCOMPARE(static_cast<int>(view.send(SCI_GETSELECTIONMODE)), int(SC_SEL_RECTANGLE));
		view.insertCommittedText(QStringLiteral("X"));
		QCOMPARE(view.documentText(), QStringLiteral("aXbc\ndXef\ngXhi\n"));
		view.setColumnSelectionMode(false);
		QVERIFY(!view.columnSelectionMode());
		QCOMPARE(static_cast<int>(view.send(SCI_GETSELECTIONMODE)), int(SC_SEL_STREAM));
	}

	void lineNumberMarginMatchesLineCountDigits() {
		EditorView view;
		view.setDocumentText(QString(200, QLatin1Char('\n')));
		const int digitWidth = static_cast<int>(view.send(SCI_TEXTWIDTH, STYLE_DEFAULT,
			reinterpret_cast<sptr_t>("0")));
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 1)), digitWidth * 3 + 6);
	}

	void enterAutoIndentsAfterBegin() {
		EditorView view;
		view.setDocumentText(QStringLiteral(
			"module m;\n"
			"  always_comb begin\n"
			"    a = 1;\n"
			"  end\n"
			"endmodule\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(1, 19);
		QTest::keyClick(&view, Qt::Key_Return);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(view.currentLine(), 2);
		QCOMPARE(lines.value(2), QStringLiteral("      "));
	}

	void enterAfterEndReindentsToMatchingBegin() {
		// end 在体内层级输入，回车后 end 行本身回到 begin 的层级，
		// 新行从该层级继续（一次撤销还原）。
		EditorView view;
		view.setDocumentText(QStringLiteral(
			"module m;\n"
			"  always_comb begin\n"
			"    a = 1;\n"
			"    end\n"
			"endmodule\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(3, 7); // “    end”行尾
		QTest::keyClick(&view, Qt::Key_Return);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(lines.value(3), QStringLiteral("  end"));
		QCOMPARE(lines.value(4), QStringLiteral("  "));
		QCOMPARE(view.currentLine(), 4);
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), QStringLiteral(
			"module m;\n"
			"  always_comb begin\n"
			"    a = 1;\n"
			"    end\n"
			"endmodule\n"));
	}

	void enterAfterEndmoduleAlignsWithModule() {
		EditorView view;
		view.setDocumentText(QStringLiteral(
			"module m;\n"
			"  endmodule\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(1, 11);
		QTest::keyClick(&view, Qt::Key_Return);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(lines.value(1), QStringLiteral("endmodule"));
		QCOMPARE(lines.value(2), QString());
	}

	void enterAfterUnmatchedEndDedentsOneUnit() {
		// 没有 begin 可配对（如块尚未输入）：回退一级缩进。
		EditorView view;
		view.setDocumentText(QStringLiteral("    end\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(0, 7);
		QTest::keyClick(&view, Qt::Key_Return);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(lines.value(0), QStringLiteral("end"));
		QCOMPARE(lines.value(1), QString());
	}

	void enterAfterEndElseBeginIndentsBranchBody() {
		// else-begin 打开的块体 = 起始层级 + 一个缩进单位（默认 4 空格）。
		EditorView view;
		view.setDocumentText(QStringLiteral(
			"    if (x) begin\n"
			"        a = 1;\n"
			"        end else begin\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(2, 22); // “        end else begin”行尾
		QTest::keyClick(&view, Qt::Key_Return);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(lines.value(2), QStringLiteral("    end else begin"));
		QCOMPARE(lines.value(3), QStringLiteral("        "));
	}

	void enterMidWordDoesNotTreatEndAsCloser() {
		// 在 endmodule 单词中间回车是拆行，不是块结束：不做重排。
		EditorView view;
		view.setDocumentText(QStringLiteral("  endmodule\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(0, 5);
		QTest::keyClick(&view, Qt::Key_Return);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(lines.value(0), QStringLiteral("  end"));
		QCOMPARE(lines.value(1), QStringLiteral("  module"));
	}

	void tabAfterEndAlignsToMatchingBegin() {
		// 在体内层级输入 end 后按 Tab：只重排当前行，不插入空行。
		const QString original = QStringLiteral(
			"module m;\n"
			"  always_comb begin\n"
			"    a = 1;\n"
			"    end\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(original);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		const int lineCount = view.lineCount();
		view.setCaretPosition(3, 7); // “    end”行尾
		QTest::keyClick(&view, Qt::Key_Tab);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(lines.value(3), QStringLiteral("  end"));
		QCOMPARE(view.lineCount(), lineCount);
		QCOMPARE(view.currentLine(), 3);
		QCOMPARE(view.currentColumn(), 5);
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), original);
	}

	void tabAfterEndmoduleAlignsWithModule() {
		EditorView view;
		view.setDocumentText(QStringLiteral("module m;\n  endmodule\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(1, 11);
		QTest::keyClick(&view, Qt::Key_Tab);
		QCOMPARE(view.documentText(), QStringLiteral("module m;\nendmodule\n"));
		QCOMPARE(view.currentColumn(), 9);
	}

	void tabAfterEndElseBeginAlignsWithOuterIf() {
		EditorView view;
		view.setDocumentText(QStringLiteral(
			"    if (x) begin\n"
			"        a = 1;\n"
			"        end else begin\n"));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setCaretPosition(2, 22);
		QTest::keyClick(&view, Qt::Key_Tab);
		QCOMPARE(view.documentText(), QStringLiteral(
			"    if (x) begin\n"
			"        a = 1;\n"
			"    end else begin\n"));
		QCOMPARE(view.currentColumn(), 18);
	}

	void doubleClickSelectionFindsNestedBeginEnd() {
		EditorView view;
		const QString text = QStringLiteral(
			"module m;\n"
			"  // 中文注释：begin 不是关键字\n"
			"  initial begin\n"
			"    begin\n"
			"      a = 1;\n"
			"    end\n"
			"  end\n"
			"endmodule\n");
		view.setDocumentText(text);
		const int begin = text.indexOf(QStringLiteral("begin"),
			text.indexOf(QStringLiteral("initial begin")));
		const int end = text.lastIndexOf(QStringLiteral("end"), text.indexOf(QStringLiteral("endmodule")) - 1);
		QVERIFY(begin >= 0 && end > begin);
		QVERIFY(view.selectBeginEndBlockAt(toBytePosition(text, begin)));
		QCOMPARE(view.selectedText(), text.mid(begin, end + 3 - begin));
	}

	void writeProtectedEditorAsksBeforeChangingText() {
		EditorView view;
		view.resize(420, 240);
		view.setDocumentText(QStringLiteral("abc"));
		view.send(SCI_GOTOPOS, 3);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setFocus();

		int unlockCalls = 0;
		bool allow = false;
		view.setWriteUnlockHandler([&] {
			++unlockCalls;
			return allow;
		});
		view.setWriteProtected(true);
		QVERIFY(view.writeProtected());

		QTest::keyClicks(&view, QStringLiteral("x"));
		QCOMPARE(view.documentText(), QStringLiteral("abc"));
		QCOMPARE(unlockCalls, 1);

		allow = true;
		QTest::keyClicks(&view, QStringLiteral("y"));
		QCOMPARE(view.documentText(), QStringLiteral("abcy"));
		QVERIFY(!view.writeProtected());
		QCOMPARE(unlockCalls, 2);

		QTest::keyClicks(&view, QStringLiteral("z"));
		QCOMPARE(view.documentText(), QStringLiteral("abcyz"));
		QCOMPARE(unlockCalls, 2);

		// 程序化插入（模板/内置拼音）也不能绕过保护。
		allow = false;
		view.setWriteProtected(true);
		view.insertCommittedText(QStringLiteral("!"));
		QCOMPARE(view.documentText(), QStringLiteral("abcyz"));
		QCOMPARE(unlockCalls, 3);

		// 装载/重新加载可由程序完成，不应被写保护挡住。
		view.setDocumentText(QStringLiteral("reloaded"));
		QCOMPARE(view.documentText(), QStringLiteral("reloaded"));
		QVERIFY(view.writeProtected());
	}

	void pinnedSignalsSurviveSelection() {
		EditorView view;
		QVERIFY(view.setLanguage(QStringLiteral("systemverilog")));
		const QString text = QStringLiteral("module m;\nwire alpha, beta;\nassign beta = alpha; // alpha\nendmodule\n");
		view.setDocumentText(text);
		view.resize(600, 300);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.send(SCI_COLOURISE, 0, -1);
		const auto pick = [&](int pos, const QString &label) {
			const auto factor = view.viewport()->property("ScintillaScale").toDouble();
			const auto scale = factor > 0 ? factor : 1;
			const QPoint point(qRound((1 + view.send(SCI_POINTXFROMPOSITION, 0, pos)) / scale),
				qRound((3 + view.send(SCI_POINTYFROMPOSITION, 0, pos)) / scale));
			QTimer closer;
			connect(&closer, &QTimer::timeout, &view, [&] {
				for (auto *menu : view.findChildren<QMenu *>()) {
					if (menu->title() == QStringLiteral("固定高亮"))
						for (auto *action : menu->actions())
							if (action->text() == label)
								action->trigger();
					if (menu->isVisible())
						menu->close();
				}
			});
			closer.start(5);
			QContextMenuEvent event(QContextMenuEvent::Mouse, point, view.viewport()->mapToGlobal(point));
			QApplication::sendEvent(view.viewport(), &event);
		};
		const int alpha = text.indexOf("alpha"), beta = text.indexOf("beta");
		pick(alpha + 1, QStringLiteral("蓝色"));
		pick(beta + 1, QStringLiteral("绿色"));
		view.setCaretPosition(0, 1);
		QVERIFY(view.send(SCI_INDICATORVALUEAT, 1, alpha));
		QVERIFY(view.send(SCI_INDICATORVALUEAT, 3, text.lastIndexOf("beta")));
		QVERIFY(!view.send(SCI_INDICATORVALUEAT, 1, text.lastIndexOf("alpha")));
		pick(alpha + 1, QStringLiteral("取消当前高亮"));
		QVERIFY(!view.send(SCI_INDICATORVALUEAT, 1, alpha));
		QVERIFY(view.send(SCI_INDICATORVALUEAT, 3, beta));
		pick(beta + 1, QStringLiteral("全部清除"));
		QVERIFY(!view.send(SCI_INDICATORVALUEAT, 3, beta));
	}

	void doubleClickDriveFiltersNonSignals() {
		EditorView view;
		QVERIFY(view.setLanguage(QStringLiteral("systemverilog")));
		view.resize(600, 300);
		const QString text = QStringLiteral("module m;\nwire data;\n// data\ninitial $display(\"data\");\n`data\nendmodule\n");
		view.setDocumentText(text);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.send(SCI_COLOURISE, 0, -1);
		QSignalSpy spy(&view, &EditorView::signalDoubleClicked);
		const auto click = [&view](int pos, Qt::KeyboardModifiers mods, int dx = 0) {
			const int x = view.send(SCI_POINTXFROMPOSITION, 0, pos);
			const int y = view.send(SCI_POINTYFROMPOSITION, 0, pos);
			const qreal stored = view.viewport()->property("ScintillaScale").toDouble();
			const qreal scale = stored > 0 ? stored : 1;
			const QPoint pt(qRound((x + 1) / scale), qRound((y + 3) / scale));
			QTest::mouseDClick(view.viewport(), Qt::LeftButton, mods, pt);
			QTest::mouseRelease(view.viewport(), Qt::LeftButton, mods, pt + QPoint(dx, 0));
		};
		const int data = text.indexOf(QStringLiteral("data"));
		click(data + 1, Qt::NoModifier);
		view.setDoubleClickDrive(true);
		click(data + 1, Qt::NoModifier, 50);
		click(data + 4, Qt::NoModifier);
		click(2, Qt::NoModifier);
		for (int pos = text.indexOf(QStringLiteral("data"), data + 1); pos >= 0;
			pos = text.indexOf(QStringLiteral("data"), pos + 1))
			click(pos + 1, Qt::NoModifier);
		QCOMPARE(spy.size(), 0);
		click(data + 1, Qt::ShiftModifier);
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.first().at(0).toString(), QStringLiteral("data"));
		QCOMPARE(spy.first().at(1).toInt(), data);
		QVERIFY(spy.first().at(2).toBool());
		QVERIFY(view.setLanguage(QStringLiteral("plain")));
		click(data + 1, Qt::NoModifier);
		QCOMPARE(spy.size(), 1);
	}

	void doubleClickOnBeginAlsoSelectsWholeBlock() {
		EditorView view;
		view.resize(500, 240);
		const QString text = QStringLiteral(
			"module m;\n"
			"  initial begin\n"
			"    a = 1;\n"
			"  end\n"
			"endmodule\n");
		view.setDocumentText(text);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.send(SCI_COLOURISE, 0, -1);
		const int beginChar = text.indexOf(QStringLiteral("begin"));
		const int beginByte = toBytePosition(text, beginChar);
		const int x = static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0, beginByte + 2));
		const int y = static_cast<int>(view.send(SCI_POINTYFROMPOSITION, 0, beginByte + 2));
		QTest::mouseDClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(x, y));
		QTest::qWait(20);
		const int endChar = text.indexOf(QStringLiteral("  end"), beginChar) + 2;
		const QString block = text.mid(beginChar, endChar + 3 - beginChar);
		QCOMPARE(view.selectedText(), block);
		// QTest 的鼠标按键是进程级全局状态；QWidget 版 mouseDClick 只发双击事件，
		// 不复位会让后续 mouseMove 一直带“左键按下”。顺手验证 release 不会缩掉整块选择。
		QTest::mouseRelease(view.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
		QCOMPARE(view.selectedText(), block);
	}

	void fontFallbackKeepsBundledCjkAfterLatinSelection() {
		const BundledFontReport &report = BundledFont::install();
		QVERIFY(report.registered);
		const QStringList latinFirst = fontFallbackFamilies(QStringLiteral("DejaVu Sans Mono"));
		QCOMPARE(latinFirst.first(), QStringLiteral("DejaVu Sans Mono"));
		QVERIFY(latinFirst.contains(report.chosenFamily));
		const QStringList bundledOnly = fontFallbackFamilies(QString());
		QCOMPARE(bundledOnly.first(), report.chosenFamily);

		QWidget root;
		QLabel label(QStringLiteral("中文 English"), &root);
		QFont bold = label.font();
		bold.setBold(true);
		label.setFont(bold);
		QFont source;
		source.setFamilies(latinFirst);
		source.setPointSizeF(18);
		applyFontToWidgetTree(&root, source);
		QCOMPARE(label.font().pointSizeF(), 18.0);
		QVERIFY(label.font().bold());
		QCOMPARE(label.font().families(), source.families());

		QFont latin = source;
		latin.setFamilies({QStringLiteral("Ubuntu Mono"), report.chosenFamily});
		QFontMetrics metrics(latin);
		QVERIFY(metrics.inFontUcs4(0x4E2D));
	}

	void selectedFontFamilyIsApplied() {
		EditorView view;
		const QString bundled = view.applyBundledFont();
		QVERIFY(!bundled.isEmpty());
		view.setFontFamily(bundled);
		QCOMPARE(view.resolvedFontFamily(), bundled);
		view.setFontFamily(QStringLiteral("__svedit_missing_font__"));
		QCOMPARE(view.resolvedFontFamily(), bundled);
		view.setFontFamily(QString());
		QCOMPARE(view.resolvedFontFamily(), bundled);
	}

	void userFontDirectoryHonoursOverride() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		qputenv("SVEDIT_FONT_DIR", dir.path().toUtf8());
		QCOMPARE(QDir(svedit::UserFonts::fontDirectory()).absolutePath(),
			QDir(dir.path()).absolutePath());
		const QString source = ResourcePaths::bundledMonoFontFile();
		QVERIFY(!source.isEmpty());
		QVERIFY(QFile::copy(source, dir.filePath(QStringLiteral("user-copy.ttf"))));
		const QStringList families = svedit::UserFonts::rescan();
		qunsetenv("SVEDIT_FONT_DIR");
		QVERIFY(!families.isEmpty());
	}

	void systemMonoFontDiscoveryHonoursOverride() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString source = ResourcePaths::bundledMonoFontFile();
		QVERIFY(!source.isEmpty());
		const QString copied = dir.filePath(QStringLiteral("DemoMono.ttf"));
		QVERIFY(QFile::copy(source, copied));
		{
			QFile text(dir.filePath(QStringLiteral("readme.txt")));
			QVERIFY(text.open(QIODevice::WriteOnly));
			text.write("not a font");
		}
		struct EnvGuard {
			QByteArray old;
			bool had = false;
			EnvGuard() {
				had = qEnvironmentVariableIsSet("SVEDIT_SYSTEM_FONT_DIRS");
				old = qgetenv("SVEDIT_SYSTEM_FONT_DIRS");
			}
			~EnvGuard() {
				if (had)
					qputenv("SVEDIT_SYSTEM_FONT_DIRS", old);
				else
					qunsetenv("SVEDIT_SYSTEM_FONT_DIRS");
			}
		} guard;
		qputenv("SVEDIT_SYSTEM_FONT_DIRS", dir.path().toLocal8Bit());
		const QStringList files = svedit::SystemFonts::monoFontFiles();
		QVERIFY2(files.contains(QFileInfo(copied).canonicalFilePath()), qPrintable(files.join(QStringLiteral(", "))));
		QVERIFY(!files.contains(dir.filePath(QStringLiteral("readme.txt"))));
		const QStringList families = svedit::SystemFonts::registerMonoFonts();
		QVERIFY2(families.contains(QStringLiteral("LXGW WenKai Mono"), Qt::CaseInsensitive),
			qPrintable(families.join(QStringLiteral(", "))));
	}

	void builtinPinyinIsOffByDefaultAndBlocksSystemImeWhenOn() {
		// 默认关闭：键盘完全交回系统输入法，敲代码不受任何内置处理影响。
		// 开启后必须让输入法让路（ImhHiddenText），仅有 WA 属性不足以让路。
		EditorView view;
		QCOMPARE(view.builtinInputEnabled(), false);
		QCOMPARE(view.testAttribute(Qt::WA_InputMethodEnabled), true);
		QCOMPARE(view.inputMethodHints().testFlag(Qt::ImhHiddenText), false);

		view.setBuiltinInputEnabled(true);
		QCOMPARE(view.testAttribute(Qt::WA_InputMethodEnabled), false);
		QCOMPARE(view.inputMethodHints().testFlag(Qt::ImhHiddenText), true);

		view.setBuiltinInputEnabled(false);
		QCOMPARE(view.testAttribute(Qt::WA_InputMethodEnabled), true);
		QCOMPARE(view.inputMethodHints().testFlag(Qt::ImhHiddenText), false);
	}

	void textRoundTripsChineseContent() {
		EditorView view;
		const QString text = QStringLiteral("// 中文注释：端口不应遗漏\nmodule fifo (input logic clk);\nendmodule\n");
		view.setDocumentText(text);
		QCOMPARE(view.documentText(), text);
		QCOMPARE(view.selectionCount(), 1);

		// 中文字符不能破坏字符位置语义
		const int commentStart = static_cast<int>(view.send(SCI_POSITIONFROMLINE, 0));
		view.send(SCI_SETSEL, commentStart, commentStart);
		view.send(SCI_CHARRIGHT);
		const int afterOneChar = static_cast<int>(view.send(SCI_GETCURRENTPOS));
		QCOMPARE(afterOneChar - commentStart, 1); // Scintilla 按 UTF-8 字符计数
	}

	void sharedAnalysisCachesOnlyCurrentRevision() {
		EditorView view;
		view.show();
		QTRY_VERIFY(view.isVisible());
		view.setSharedAnalysisEnabled(true);
		view.setDocumentText(QStringLiteral("module first; endmodule\n"));
		const auto first = view.analysisDocument();
		QVERIFY(first);
		QCOMPARE(first->units.size(), 1);
		QCOMPARE(first->units.first().name, QStringLiteral("first"));
		QCOMPARE(view.analysisDocument(), first);

		view.setDocumentText(QStringLiteral("module second; endmodule\n"));
		const auto second = view.analysisDocument();
		QVERIFY(second);
		QVERIFY(second != first);
		QCOMPARE(second->units.first().name, QStringLiteral("second"));
		QCOMPARE(view.analysisDocument(), second);

		view.setSharedAnalysisEnabled(false);
		QVERIFY(view.analysisDocument() != second);
	}

	void verilogLexerStylesKeywordsCommentsAndNumbers() {
		EditorView view;
		QString error;
		QVERIFY2(view.installHdlLexer(&error), qPrintable(error));

		const QString text = QStringLiteral(
			"// 注释 module fake\n"
			"module demo (input logic clk);\n"
			"  logic [7:0] value = 8'hA5;\n"
			"endmodule\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);

		QCOMPARE(styleAt(view, text, "//"), SCE_V_COMMENTLINE);
		QCOMPARE(styleAt(view, text, "module", text.indexOf(QStringLiteral("module demo"))), SCE_V_WORD);
		// portStyling=1 时，端口声明行内 input 之后的标识符按端口样式着色（词法器实测行为）
		QCOMPARE(styleAt(view, text, "clk"), SCE_V_INPUT);
		// 非端口行的 logic 应命中 SystemVerilog 关键字表
		QCOMPARE(styleAt(view, text, "logic", text.indexOf(QStringLiteral("logic [7:0]"))), SCE_V_WORD2);
		QCOMPARE(styleAt(view, text, "8'hA5"), SCE_V_NUMBER);
		// 单引号不得把后续内容变成字符串（AT-06 的关键回归点）
		QCOMPARE(styleAt(view, text, "endmodule"), SCE_V_WORD);
		QVERIFY(styleAt(view, text, "value") != SCE_V_STRING);
	}

	void systemVerilogEndclassKeywordIsStyled() {
		EditorView view;
		QString error;
		QVERIFY2(view.installHdlLexer(&error), qPrintable(error));
		const QString text = QStringLiteral(
			"class MODTOPSRCDEFBUF2 extends uvm_test;\n"
			"endclass : MODTOPSRCDEFBUF2\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, text, QStringLiteral("endclass")), SCE_V_WORD2);
	}

	void keywordTablesCoverStandardReservedWords() {
		EditorView view;
		QString error;
		QVERIFY2(view.installHdlLexer(&error), qPrintable(error));
		// 每行一个词并留尾随空格，避免 styleAt 的 indexOf 命中其它词的子串。
		const QString text = QStringLiteral(
			"randcase \nrandsequence \nrand \nrandc \npriority \ninside \nwildcard \n"
			"soft \nfork \nthroughout \nwait_order \nglobal \nnettype \ninterconnect \n"
			"ignore_bins \nillegal_bins \nlet \nimplements \nimplies \nreject_on \n"
			"sync_accept_on \nsync_reject_on \neventually \nshortreal \nstrong \nweak \n"
			"automatic \niff \nuwire \nsupply0 \npull1 \nstrong0 \nwor \nsmall \n"
			"medium \nlarge \n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		for (const char *word : { "randcase", "randsequence", "rand", "randc", "priority",
			"inside", "wildcard", "soft", "fork", "throughout", "wait_order", "global",
			"nettype", "interconnect", "ignore_bins", "illegal_bins", "let", "implements",
			"implies", "reject_on", "sync_accept_on", "sync_reject_on", "eventually",
			"shortreal", "strong", "weak" }) {
			QCOMPARE(styleAt(view, text, QString::fromLatin1(word) + QLatin1Char(' ')),
				static_cast<int>(SCE_V_WORD2));
		}
		for (const char *word : { "automatic", "iff", "uwire", "supply0", "pull1",
			"strong0", "wor", "small", "medium", "large" }) {
			QCOMPARE(styleAt(view, text, QString::fromLatin1(word) + QLatin1Char(' ')),
				static_cast<int>(SCE_V_WORD));
		}
	}

	void uvmHelperTasksUseDistinctStyle() {
		EditorView view;
		QString error;
		QVERIFY2(view.installHdlLexer(&error), qPrintable(error));
		const QString text = QStringLiteral(
			"module tb;\n"
			"  initial begin\n"
			"    uvm_hdl_read(\"top.sig\", value);\n"
			"    uvm_report_info(\"TB\", \"done\");\n"
			"  end\n"
			"  function void build_phase(uvm_phase phase);\n"
			"  endfunction\n"
			"endmodule\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, text, QStringLiteral("uvm_hdl_read")), SCE_V_USER);
		QCOMPARE(styleAt(view, text, QStringLiteral("uvm_report_info")), SCE_V_USER);
		QCOMPARE(styleAt(view, text, QStringLiteral("build_phase")), SCE_V_USER);
		// 普通标识符不应被 UVM 样式误伤
		QVERIFY(styleAt(view, text, QStringLiteral("value")) != SCE_V_USER);
	}

	void preprocessorCommentKeepsFollowingHighlighting() {
		EditorView view;
		QString error;
		QVERIFY2(view.installHdlLexer(&error), qPrintable(error));
		const QString text = QStringLiteral(
			"//`define fpga_partition\n"
			"//`define fpga_blk0_fb_buf\n"
			"//`define fpga_vp8_cbp_merge\n"
			"\n"
			"//`define db2idct_pipe // for debugging, need revise before use\n"
			"module m;\n"
			"endmodule\n");
		// 载入文本后不手动 COLOURISE，模拟打开文件的首帧。
		view.setDocumentText(text);
		QCOMPARE(styleAt(view, text, "module", text.indexOf(QStringLiteral("module m"))),
			static_cast<int>(SCE_V_WORD));
		QCOMPARE(styleAt(view, text, "//"), static_cast<int>(SCE_V_COMMENTLINE));
	}

	void languageSwitchAppliesScriptLexersAndRejectsUnknown() {
		EditorView view;
		QString error;

		QVERIFY2(view.setLanguage(QStringLiteral("python"), &error), qPrintable(error));
		QCOMPARE(view.languageKey(), QStringLiteral("python"));
		QString text = QStringLiteral("def f():\n    return 1  # note\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, text, "#"), SCE_P_COMMENTLINE);

		QVERIFY2(view.setLanguage(QStringLiteral("tcl"), &error), qPrintable(error));
		text = QStringLiteral("# note\nset value 1\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, text, "#"), SCE_TCL_COMMENTLINE);

		QVERIFY2(view.setLanguage(QStringLiteral("shell"), &error), qPrintable(error));
		text = QStringLiteral("# note\nfor f in a; do\n  echo \"$f\"\ndone\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, text, "#"), SCE_SH_COMMENTLINE);

		QVERIFY2(view.setLanguage(QStringLiteral("yaml"), &error), qPrintable(error));
		QCOMPARE(view.languageKey(), QStringLiteral("yaml"));
		text = QStringLiteral("# note\nkey: value\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, text, "#"), SCE_YAML_COMMENT);
		QCOMPARE(styleAt(view, text, "key"), SCE_YAML_IDENTIFIER);

		QVERIFY2(view.setLanguage(QStringLiteral("uvm"), &error), qPrintable(error));
		QCOMPARE(view.languageKey(), QStringLiteral("uvm"));

		QVERIFY2(view.setLanguage(QStringLiteral("plain"), &error), qPrintable(error));
		text = QStringLiteral("def f():\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, text, "def"), 0);

		QVERIFY(!view.setLanguage(QStringLiteral("cobol"), &error));
		QVERIFY(!error.isEmpty());
		QCOMPARE(view.languageKey(), QStringLiteral("plain"));
	}

	void pythonKeywordsBuiltinsAndDecoratorsAreStyled() {
		EditorView view;
		QVERIFY(view.setLanguage(QStringLiteral("python")));
		const QString text = QStringLiteral(
			"import os\n"
			"class Greeter(Base):\n"
			"    @app.route('/hi')\n"
			"    async def hello(self, name='x'):\n"
			"        print(name)\n"
			"        os.open(name)\n");
		view.setDocumentText(text);
		view.send(SCI_COLOURISE, 0, -1);
		// 关键字表 0：关键字本身，以及 class/def 名字（两者以关键字命中为前提）。
		QCOMPARE(styleAt(view, text, "import"), static_cast<int>(SCE_P_WORD));
		QCOMPARE(styleAt(view, text, "async"), static_cast<int>(SCE_P_WORD));
		QCOMPARE(styleAt(view, text, "Greeter"), static_cast<int>(SCE_P_CLASSNAME));
		QCOMPARE(styleAt(view, text, "hello"), static_cast<int>(SCE_P_DEFNAME));
		// 表 1（内置标识符）与装饰器属性。
		QCOMPARE(styleAt(view, text, "print"), static_cast<int>(SCE_P_WORD2));
		QCOMPARE(styleAt(view, text, "@"), static_cast<int>(SCE_P_DECORATOR));
		QCOMPARE(styleAt(view, text, "route"), static_cast<int>(SCE_P_DECORATOR));
		// 普通名字保持标识符色；作为属性出现的内置名（os.open）不按 WORD2 误染。
		QCOMPARE(styleAt(view, text, "Base"), static_cast<int>(SCE_P_IDENTIFIER));
		QCOMPARE(styleAt(view, text, "open"), static_cast<int>(SCE_P_IDENTIFIER));

		// match/case 是软关键字：后跟 = 时按标识符，用于解构时按关键字。
		const QString soft = QStringLiteral("match = 1\nmatch value:\n    case 1:\n        pass\n");
		view.setDocumentText(soft);
		view.send(SCI_COLOURISE, 0, -1);
		QCOMPARE(styleAt(view, soft, "match"), static_cast<int>(SCE_P_IDENTIFIER));
		QCOMPARE(styleAt(view, soft, "match", 1), static_cast<int>(SCE_P_WORD));
		QCOMPARE(styleAt(view, soft, "case"), static_cast<int>(SCE_P_WORD));
	}

	void pythonIndentBlocksAndDocstringsFold() {
		EditorView view;
		QVERIFY(view.setLanguage(QStringLiteral("python")));
		view.setDocumentText(QStringLiteral(
			"class A:\n"
			"    def f(self):\n"
			"        return 1\n"
			"\n"
			"def g():\n"
			"    return 2\n"));
		QTRY_VERIFY(view.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
		QVERIFY(view.send(SCI_GETFOLDLEVEL, 1) & SC_FOLDLEVELHEADERFLAG);
		QVERIFY(view.send(SCI_GETFOLDLEVEL, 4) & SC_FOLDLEVELHEADERFLAG);
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT);
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 1));
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 2));
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 4));
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_EXPAND);

		// fold.quotes.python：三引号文档字符串本身可折叠。
		view.setDocumentText(QStringLiteral(
			"\"\"\"module docstring\n"
			"second line\n"
			"\"\"\"\n"
			"value = 1\n"));
		QTRY_VERIFY(view.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT);
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 1));
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 2));
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 3));
	}

	void multipleCaretsCanBeAddedAndReduced() {
		EditorView view;
		const QString text = QStringLiteral("assign clk = clk & clk;\n");
		view.setDocumentText(text);
		view.send(SCI_SETSEL, 7, 10); // 第一个 clk
		QCOMPARE(view.selectionCount(), 1);

		QVERIFY(view.addCaretAtNextOccurrence());
		QCOMPARE(view.selectionCount(), 2);
		QVERIFY(view.hasMultipleCarets());

		QVERIFY(view.addCaretAtNextOccurrence());
		QCOMPARE(view.selectionCount(), 3);

		view.reduceToSingleCaret();
		QCOMPARE(view.selectionCount(), 1);
		QCOMPARE(view.hasMultipleCarets(), false);
	}

	void committedTextWritesAllCaretsAndKeepsThem() {
		EditorView view;
		const QString original = QStringLiteral("clk clk clk\n");
		view.setDocumentText(original);
		view.send(SCI_SETSEL, 0, 3);
		QVERIFY(view.addCaretAtNextOccurrence());
		QVERIFY(view.addCaretAtNextOccurrence());
		QCOMPARE(view.selectionCount(), 3);

		// 替换文本比选区长短都不同，用来验证光标位置换算
		view.insertCommittedText(QStringLiteral("X"));
		QCOMPARE(view.documentText(), QStringLiteral("X X X\n"));
		QCOMPARE(view.selectionCount(), 3);
		for (int i = 0; i < 3; ++i) {
			const int caret = static_cast<int>(view.send(SCI_GETSELECTIONNCARET, i));
			QCOMPARE(caret, 1 + i * 2); // 每个 X 之后
		}

		view.send(SCI_UNDO); // 一次撤销回到原状
		QCOMPARE(view.documentText(), original);
	}

	void typingWithMultipleCaretsReachesEveryCaret() {
		EditorView view;
		view.setDocumentText(QStringLiteral("aa aa aa\n"));
		view.send(SCI_SETSEL, 0, 2);
		QVERIFY(view.addCaretAtNextOccurrence());
		QVERIFY(view.addCaretAtNextOccurrence());
		QCOMPARE(view.selectionCount(), 3);

		QKeyEvent press(QEvent::KeyPress, Qt::Key_Z, Qt::NoModifier, QStringLiteral("z"));
		QApplication::sendEvent(&view, &press);

		QCOMPARE(view.documentText(), QStringLiteral("z z z\n")); // 每个选区都被替换
		QCOMPARE(view.selectionCount(), 3); // 副光标不得被静默丢弃
	}

	void snippetLinkedPlaceholdersEditTogetherAndKeepLaterStopsAccurate() {
		EditorView view;
		const QString original = QStringLiteral("module t;\n  zz_link\nendmodule\n");
		view.setDocumentText(original);
		view.send(SCI_GOTOPOS,
			static_cast<uptr_t>(original.indexOf(QStringLiteral("zz_link")) + 7));

		svedit::hdl::CompletionEntry entry;
		entry.text = QStringLiteral("zz_link");
		entry.kind = QStringLiteral("代码块");
		entry.snippet = QStringLiteral(
			"// 中文注释 ${rst_n}\n"
			"always_ff @(posedge clk or negedge ${rst_n}) begin\n"
			">if (!${rst_n}) ${body}\n"
			"end");
		view.startCompletion({entry});
		QVERIFY(view.completionActive());
		QTest::keyClick(&view, Qt::Key_Return);
		QVERIFY(!view.completionActive());

		const QString inserted = QStringLiteral(
			"module t;\n"
			"  // 中文注释 rst_n\n"
			"  always_ff @(posedge clk or negedge rst_n) begin\n"
			"      if (!rst_n) body\n"
			"  end\n"
			"endmodule\n");
		QCOMPARE(view.documentText(), inserted);
		// 同名三处同时选中，Tab 只按唯一名字前进（这里直接跳到 body）。
		QCOMPARE(view.selectionCount(), 3);

		auto selectedText = [&view]() {
			const int start = static_cast<int>(view.send(SCI_GETSELECTIONNSTART, 0));
			const int end = static_cast<int>(view.send(SCI_GETSELECTIONNEND, 0));
			QByteArray buffer(std::max(0, end - start) + 1, '\0');
			Sci_TextRange range;
			range.chrg.cpMin = start;
			range.chrg.cpMax = end;
			range.lpstrText = buffer.data();
			view.send(SCI_GETTEXTRANGE, 0, reinterpret_cast<sptr_t>(&range));
			return QString::fromUtf8(buffer.constData(), end - start);
		};
		QCOMPARE(selectedText(), QStringLiteral("rst_n"));

		// 替换文本比默认占位短；三处必须一起变，且后续 body 停靠点位置不能漂。
		QTest::keyClicks(&view, QStringLiteral("rst"));
		const QString afterRst = QStringLiteral(
			"module t;\n"
			"  // 中文注释 rst\n"
			"  always_ff @(posedge clk or negedge rst) begin\n"
			"      if (!rst) body\n"
			"  end\n"
			"endmodule\n");
		QCOMPARE(view.documentText(), afterRst);

		QTest::keyClick(&view, Qt::Key_Tab);
		QCOMPARE(view.selectionCount(), 1);
		QCOMPARE(selectedText(), QStringLiteral("body"));

		QTest::keyClicks(&view, QStringLiteral("go"));
		QCOMPARE(view.documentText(), QString(afterRst).replace(QStringLiteral("body"),
			QStringLiteral("go")));

		// 回到上一个联动组再前进，验证两次长度变化后所有停靠点仍然准确。
		QTest::keyClick(&view, Qt::Key_Tab, Qt::ShiftModifier);
		QCOMPARE(view.selectionCount(), 3);
		QCOMPARE(selectedText(), QStringLiteral("rst"));
		QTest::keyClick(&view, Qt::Key_Tab);
		QCOMPARE(view.selectionCount(), 1);
		QCOMPARE(selectedText(), QStringLiteral("go"));

		QTest::keyClick(&view, Qt::Key_Tab); // 最后一个停靠点：退出片段模式
		QCOMPARE(view.selectionCount(), 1);
		QCOMPARE(selectedText(), QStringLiteral("go"));
	}

	void snippetLinkedTypingUndoRestoresAllOccurrences() {
		EditorView view;
		const QString original = QStringLiteral("zz_link\n");
		view.setDocumentText(original);
		view.send(SCI_GOTOPOS, 7);

		svedit::hdl::CompletionEntry entry;
		entry.text = QStringLiteral("zz_link");
		entry.kind = QStringLiteral("代码块");
		entry.snippet = QStringLiteral(
			"always_ff @(posedge clk or negedge ${rst_n}) begin\n"
			">if (!${rst_n}) ${body}\n"
			"end");
		view.startCompletion({entry});
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.selectionCount(), 2);

		QTest::keyClicks(&view, QStringLiteral("rst"));
		QVERIFY(view.documentText().contains(QStringLiteral("negedge rst)")));
		QVERIFY(view.documentText().contains(QStringLiteral("if (!rst) body")));

		// 联动输入逐键入撤销栈；撤销时退出联动并把三处一起回退到默认占位文本。
		QTest::keyClick(&view, Qt::Key_Z, Qt::ControlModifier);
		QCOMPARE(view.selectionCount(), 1);
		QVERIFY(view.documentText().contains(QStringLiteral("negedge rs)")));
		QTest::keyClick(&view, Qt::Key_Z, Qt::ControlModifier);
		QTest::keyClick(&view, Qt::Key_Z, Qt::ControlModifier);
		QCOMPARE(view.documentText(), QStringLiteral(
			"always_ff @(posedge clk or negedge rst_n) begin\n"
			"    if (!rst_n) body\n"
			"end\n"));
		QCOMPARE(view.selectionCount(), 1);
	}

	void insertSnippetAtCaretExpandsAtCurrentIndent() {
		EditorView view;
		view.setDocumentText(QStringLiteral("module t;\n  \nendmodule\n"));
		view.setCaretPosition(1, 2);
		QVERIFY(view.insertSnippetAtCaret(
			QStringLiteral("case (${expr})\n>${body}\nendcase")));
		QCOMPARE(view.documentText(),
			QStringLiteral("module t;\n  case (expr)\n      body\n  endcase\nendmodule\n"));
		QCOMPARE(view.selectionCount(), 1);
		const int start = static_cast<int>(view.send(SCI_GETSELECTIONNSTART, 0));
		const int end = static_cast<int>(view.send(SCI_GETSELECTIONNEND, 0));
		QCOMPARE(end - start, 4); // 默认选中 ${expr}
	}

	void snippetLinkedPasteReachesEveryOccurrence() {
		EditorView view;
		view.setDocumentText(QStringLiteral("zz"));
		view.send(SCI_GOTOPOS, 2);

		svedit::hdl::CompletionEntry entry;
		entry.text = QStringLiteral("zz");
		entry.kind = QStringLiteral("代码块");
		entry.snippet = QStringLiteral("a ${sig} b ${sig}\n");
		view.startCompletion({entry});
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.selectionCount(), 2);

		QApplication::clipboard()->setText(QStringLiteral("rst_n"));
		QTest::keyClick(&view, Qt::Key_V, Qt::ControlModifier);
		QCOMPARE(view.documentText(), QStringLiteral("a rst_n b rst_n\n"));
	}

	void committedTextIsSingleUndoStep() {
		EditorView view;
		view.setDocumentText(QStringLiteral("abc"));
		view.send(SCI_SETSEL, 3, 3);

		view.insertCommittedText(QStringLiteral("中文词"));
		QCOMPARE(view.documentText(), QStringLiteral("abc中文词"));

		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), QStringLiteral("abc"));

		view.send(SCI_REDO);
		QCOMPARE(view.documentText(), QStringLiteral("abc中文词"));
	}

	void lineSpacingChangesLineHeight() {
		EditorView view;
		view.setDocumentText(QStringLiteral("line one\nline two\n"));
		view.setLineSpacingFactor(1.0);
		const int base = static_cast<int>(view.send(SCI_TEXTHEIGHT, 0));
		QVERIFY(base > 0);

		view.setLineSpacingFactor(1.6);
		const int wide = static_cast<int>(view.send(SCI_TEXTHEIGHT, 0));
		QVERIFY2(wide > base, qPrintable(QStringLiteral("行距未生效: base=%1 wide=%2").arg(base).arg(wide)));

		// 边界裁切保护：字号与行距组合后行高必须仍能容纳字符
		view.setPointSize(24);
		view.setLineSpacingFactor(1.0);
		QCOMPARE(view.pointSize(), 24);
		QVERIFY(static_cast<int>(view.send(SCI_TEXTHEIGHT, 0)) > base);
	}

	void caretRectTracksCaretPosition() {
		EditorView view;
		view.resize(600, 300);
		view.setDocumentText(QStringLiteral("first line\nsecond line\nthird line\n"));
		view.show();
		QVERIFY(view.isVisible());
		QVERIFY(view.size().width() > 0);

		view.send(SCI_GOTOPOS, 0);
		const QRect top = view.caretRectOnScreen();
		view.send(SCI_GOTOPOS, static_cast<uptr_t>(QStringLiteral("first line\n").toUtf8().size()));
		const QRect second = view.caretRectOnScreen();

		QVERIFY(top.height() > 0);
		QVERIFY2(second.y() > top.y(), qPrintable(QStringLiteral("top=%1 second=%2")
			.arg(top.y()).arg(second.y())));
	}

	void searchReplaceAppliesUndoSafely() {
		EditorView view;
		const QString original = QStringLiteral("assign clk = clk;\nlogic clk2;\n");
		view.setDocumentText(original);

		svedit::SearchOptions options;
		options.pattern = QStringLiteral("clk");
		const svedit::ReplaceOutcome outcome = svedit::SearchModel::replaceInText(original, options,
			QStringLiteral("core"));
		QCOMPARE(outcome.replaced, 3);

		const int applied = view.applyEdits(outcome.edits);
		QCOMPARE(applied, 3);
		QCOMPARE(view.documentText(), QStringLiteral("assign core = core;\nlogic core2;\n"));

		view.send(SCI_UNDO); // 一次撤销全部还原
		QCOMPARE(view.documentText(), original);
	}

	void selectRangeUsesUtf8ByteColumns() {
		EditorView view;
		view.setDocumentText(QStringLiteral("// 中文 clk\n"));
		view.selectRange(0, 10, 3);
		const int start = static_cast<int>(view.send(SCI_GETSELECTIONSTART));
		const int end = static_cast<int>(view.send(SCI_GETSELECTIONEND));
		QCOMPARE(start, 10);
		QCOMPARE(end - start, 3);
		const QByteArray selected(3, '\0');
		view.send(SCI_GETSELTEXT, 0, reinterpret_cast<sptr_t>(const_cast<char *>(selected.constData())));
		QCOMPARE(QString::fromUtf8(selected), QStringLiteral("clk"));
	}

	void selectedTextReturnsUtf8Selection() {
		EditorView view;
		view.setDocumentText(QStringLiteral("// 中文 clk\n"));
		view.selectRange(0, 3, 6);
		QCOMPARE(view.selectedText(), QStringLiteral("中文"));
		view.send(SCI_SETSEL, 0, 0);
		QVERIFY(view.selectedText().isEmpty());
	}

	void textModifiedDoesNotLoopFromPortHighlighting() {
		// 端口指示器着色会产生 Update::Content；若从中派生 textModified，
		// 会不断重启大纲防抖计时器，导致大纲永远不刷新。
		const QString text = QStringLiteral(
			"module top(input logic clk, output logic q);\n"
			"  assign q = clk;\n"
			"endmodule\n");
		EditorView view;
		QSignalSpy spy(&view, &EditorView::textModified);
		view.setDocumentText(text);
		QTest::qWait(400);
		const int settled = spy.count();
		QVERIFY(settled >= 1);
		QTest::qWait(400);
		QCOMPARE(spy.count(), settled);

		view.selectRange(1, 4, 1);
		view.insertCommittedText(QStringLiteral("x"));
		QTRY_VERIFY(spy.count() > settled);
	}

	void symbolAtReturnsIdentifierAndMacroFlag() {
		const QString text = QStringLiteral(
			"module top;\n"
			"`define WIDE 16\n"
			"  logic [`WIDE-1:0] acc;\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);

		int start = -1;
		bool macro = false;
		const int accPos = toBytePosition(text, text.indexOf(QStringLiteral("acc")));
		QCOMPARE(view.symbolAt(accPos, &start, &macro), QStringLiteral("acc"));
		QVERIFY(!macro);
		QCOMPARE(start, accPos);
		QCOMPARE(view.lineAtPosition(start), 2);

		// 指到反引号或宏名本身都应识别为宏使用
		const int tickPos = toBytePosition(text, text.indexOf(QStringLiteral("`WIDE")));
		QCOMPARE(view.symbolAt(tickPos, &start, &macro), QStringLiteral("WIDE"));
		QVERIFY(macro);
		QCOMPARE(view.symbolAt(tickPos + 1, &start, &macro), QStringLiteral("WIDE"));
		QVERIFY(macro);

		// 标点与空白处没有符号
		const int bracketPos = toBytePosition(text, text.indexOf(QLatin1Char('[')));
		QVERIFY(view.symbolAt(bracketPos, &start, &macro).isEmpty());
		QVERIFY(view.symbolAt(-1).isEmpty());
	}

	void contextMenuFiltersCommentIncludes_data() {
		QTest::addColumn<QString>("text");
		QTest::addColumn<int>("includeStyle");
		QTest::addColumn<int>("signalCount");

		QTest::newRow("normal-include")
			<< QStringLiteral("module m;\n  `include \"defs.svh\"\nendmodule\n")
			<< int(SCE_V_PREPROCESSOR) << 1;
		QTest::newRow("multiline-block-comment")
			<< QStringLiteral("module m;\n/* comment\n  `include \"defs.svh\"\n*/\nendmodule\n")
			<< int(SCE_V_COMMENT) << 0;
		QTest::newRow("line-comment")
			<< QStringLiteral("module m;\n// `include \"defs.svh\"\nendmodule\n")
			<< int(SCE_V_COMMENTLINE) << 0;
	}

	void contextMenuFiltersCommentIncludes() {
		QFETCH(QString, text);
		QFETCH(int, includeStyle);
		QFETCH(int, signalCount);

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filePath = dir.filePath(QStringLiteral("context.sv"));
		EditorView view;
		view.resize(640, 300);
		view.setFilePath(filePath);
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setDocumentText(text);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.send(SCI_COLOURISE, 0, -1);

		const int includeChar = text.indexOf(QStringLiteral("`include"));
		QVERIFY(includeChar >= 0);
		const int includePos = toBytePosition(text, includeChar);
		const int contextLine = text.left(includeChar).count(QLatin1Char('\n'));
		QCOMPARE(static_cast<int>(view.send(SCI_GETSTYLEAT, includePos)) & ~0x40, includeStyle);
		const int x = static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0, includePos));
		const int y = static_cast<int>(view.send(SCI_POINTYFROMPOSITION, 0, includePos));
		const int height = static_cast<int>(view.send(SCI_TEXTHEIGHT, contextLine));
		// 与 positionFromPoint 的 PixelAligned 换算互逆，事件坐标属于 viewport。
		const qreal storedScale = view.viewport()->property("ScintillaScale").toDouble();
		const qreal scale = storedScale > 0.0 ? storedScale : 1.0;
		const QPoint point(qRound((x + 1) / scale), qRound((y + height / 2) / scale));
		QVERIFY(view.viewport()->rect().contains(point));

		QSignalSpy spy(&view, &EditorView::projectLineContextMenuRequested);
		QVERIFY(spy.isValid());
		bool menuClosed = false;
		QTimer closeMenu;
		connect(&closeMenu, &QTimer::timeout, &view, [&] {
			for (QMenu *menu : view.findChildren<QMenu *>(QString(), Qt::FindDirectChildrenOnly)) {
				if (menu->isVisible()) {
					menu->close();
					menuClosed = true;
				}
			}
		});
		closeMenu.start(0);
		QContextMenuEvent event(QContextMenuEvent::Mouse, point, view.viewport()->mapToGlobal(point));
		QApplication::sendEvent(view.viewport(), &event);
		closeMenu.stop();
		QVERIFY(menuClosed);
		QVERIFY(event.isAccepted());
		QCOMPARE(view.currentLine(), contextLine);
		QCOMPARE(spy.count(), signalCount);
		if (signalCount == 1) {
			QCOMPARE(spy.at(0).at(1).toString(), filePath);
			QCOMPARE(spy.at(0).at(2).toString(),
				text.split(QLatin1Char('\n')).at(contextLine) + QLatin1Char('\n'));
		}
	}

	void caseContextMenuOffersBranchJumpAndStateGraph() {
		const QString text = QStringLiteral(
			"module m;\n"
			"always_comb begin\n"
			"  case (state)\n"
			"    IDLE: state_n = en ? RUN : IDLE;\n"
			"    RUN: if (done) state_n = IDLE;\n"
			"    default: state_n = RUN;\n"
			"  endcase\n"
			"end\n"
			"endmodule\n");
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString filePath = dir.filePath(QStringLiteral("case_menu.sv"));
		EditorView view;
		view.resize(640, 320);
		view.setFilePath(filePath);
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setDocumentText(text);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.send(SCI_COLOURISE, 0, -1);

		const int index = text.indexOf(QStringLiteral("RUN: if"));
		QVERIFY(index >= 0);
		const int line = text.left(index).count(QLatin1Char('\n'));
		QCOMPARE(line, 4);
		const int pos = toBytePosition(text, index);
		const int x = static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0, pos));
		const int y = static_cast<int>(view.send(SCI_POINTYFROMPOSITION, 0, pos));
		const int height = static_cast<int>(view.send(SCI_TEXTHEIGHT, line));
		const qreal storedScale = view.viewport()->property("ScintillaScale").toDouble();
		const qreal scale = storedScale > 0.0 ? storedScale : 1.0;
		const QPoint point(qRound((x + 1) / scale), qRound((y + height / 2) / scale));

		QSignalSpy jumpSpy(&view, &EditorView::caseBranchJumpRequested);
		QSignalSpy graphSpy(&view, &EditorView::stateGraphRequested);
		QVERIFY(jumpSpy.isValid());
		QVERIFY(graphSpy.isValid());
		bool sawMenu = false;
		QTimer closeMenu;
		connect(&closeMenu, &QTimer::timeout, &view, [&] {
			for (QMenu *menu : view.findChildren<QMenu *>()) {
				for (QAction *action : menu->actions()) {
					if (action->menu() && action->text() == QStringLiteral("跳转到分支")) {
						QVector<QWidgetAction *> rows;
						for (QAction *entry : action->menu()->actions()) {
							if (auto *rowAction = qobject_cast<QWidgetAction *>(entry))
								rows << rowAction;
						}
						QCOMPARE(rows.size(), 3);
						rows.at(1)->trigger();
						sawMenu = true;
					} else if (action->text() == QStringLiteral("状态跳转图…")) {
						action->trigger();
					}
				}
				if (menu->isVisible())
					menu->close();
			}
		});
		closeMenu.start(0);
		QContextMenuEvent event(QContextMenuEvent::Mouse, point,
			view.viewport()->mapToGlobal(point));
		QApplication::sendEvent(view.viewport(), &event);
		closeMenu.stop();
		QVERIFY(sawMenu);
		QCOMPARE(jumpSpy.count(), 1);
		QCOMPARE(jumpSpy.at(0).at(0).toInt(), 4);
		QCOMPARE(graphSpy.count(), 1);
		QCOMPARE(graphSpy.at(0).at(0).toInt(), 4);
	}

	void hoverSignalFiresAfterOneSecondAndClears() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  logic acc;\n"
			"endmodule\n");
		EditorView view;
		view.resize(420, 240);
		view.setDocumentText(text);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));

		const int pos = toBytePosition(text, text.indexOf(QStringLiteral("acc")));
		const int x = static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0, pos)) + 2;
		const int y = static_cast<int>(view.send(SCI_POINTYFROMPOSITION, 0, pos)) + 2;

		QSignalSpy hover(&view, &EditorView::symbolHoverRequested);
		QSignalSpy cleared(&view, &EditorView::symbolHoverCleared);
		// offscreen 平台会合并同一全局坐标的移动事件；先移到空白处，避免沿用上一用例的鼠标位置。
		QTest::mouseMove(view.viewport(), QPoint(2, 2));
		QTest::qWait(10);
		QTest::mouseMove(view.viewport(), QPoint(x, y));
		QTest::qWait(300);
		QCOMPARE(hover.count(), 0); // 未满 1 秒不弹
		QTRY_COMPARE_WITH_TIMEOUT(hover.count(), 1, 1600);
		QCOMPARE(hover.at(0).at(0).toString(), QStringLiteral("acc"));

		QTest::mouseMove(view.viewport(), QPoint(view.viewport()->width() - 6,
			view.viewport()->height() - 6));
		QTRY_COMPARE_WITH_TIMEOUT(cleared.count(), 1, 500);
	}

	void numberHoverFiresAndClears() {
		const QString text = QStringLiteral("logic [7:0] x = 8'hA5;\n");
		EditorView view;
		view.resize(420, 200);
		view.setDocumentText(text);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));

		const int pos = toBytePosition(text, text.indexOf(QStringLiteral("A5")));
		const int x = static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0, pos)) + 2;
		const int y = static_cast<int>(view.send(SCI_POINTYFROMPOSITION, 0, pos)) + 2;
		QSignalSpy hover(&view, &EditorView::numberHoverRequested);
		QSignalSpy cleared(&view, &EditorView::symbolHoverCleared);
		QTest::mouseRelease(view.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(2, 2));
		QTest::mouseMove(view.viewport(), QPoint(2, 2));
		QTest::qWait(10);
		QTest::mouseMove(view.viewport(), QPoint(x, y));
		QTRY_COMPARE_WITH_TIMEOUT(hover.count(), 1, 1600);
		QCOMPARE(hover.at(0).at(0).toString(), QStringLiteral("8'hA5"));
		QTest::mouseMove(view.viewport(), QPoint(view.viewport()->width() - 6,
			view.viewport()->height() - 6));
		QTRY_VERIFY_WITH_TIMEOUT(cleared.count() >= 1, 500);
	}

	void dumpStructLanguageStylesHeaderAndColumns() {
		EditorView view;
		const QString text = QStringLiteral(
			"// Struct : Demo\n"
			"//   Field 1 : Cmd : HH (8-bits)\n"
			"//   Field 2 : Payload :\n"
			"//     Field 1 : A : HHHHHH (24-bits)\n"
			"//     Field 2 : B : HH (8-bits)\n"
			"FF 000000 00 @00000000 K: V;\n"
			"XX 000000 00 @00000004 K: W;\n");
		view.setDocumentText(text);
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("dumpstruct"), &error), qPrintable(error));
		const int styleBase = 60; // 与 EditorView::kDumpStyleBase 同步（<128，读回不符号扩展）
		const int headerLine = text.indexOf(QStringLiteral("Field 1 : Cmd"));
		QCOMPARE(styleAt(view, text, "Demo"), styleBase + int(dump::StyleStructName));
		QCOMPARE(styleAt(view, text, "Field", headerLine),
			styleBase + int(dump::StyleFieldKeyword));
		QCOMPARE(styleAt(view, text, "1", headerLine), styleBase + int(dump::StyleFieldIndex));
		QCOMPARE(styleAt(view, text, "Cmd", headerLine), styleBase + int(dump::StyleFieldName));
		QCOMPARE(styleAt(view, text, "(8-bits)", headerLine),
			styleBase + int(dump::StyleBitWidth));
		QCOMPARE(styleAt(view, text, "HH", headerLine), styleBase + int(dump::StyleBitToken));
		const int dataRow = text.indexOf(QStringLiteral("FF 000000"));
		QCOMPARE(styleAt(view, text, "FF", dataRow), styleBase + int(dump::StyleTokenEven));
		QCOMPARE(styleAt(view, text, "000000", dataRow), styleBase + int(dump::StyleTokenOdd));
		QCOMPARE(styleAt(view, text, "00", text.indexOf(QStringLiteral("00 @00000000"))),
			styleBase + int(dump::StyleTokenEven));
		QCOMPARE(styleAt(view, text, "@00000000"), styleBase + int(dump::StyleAddr));
		QCOMPARE(styleAt(view, text, "K", dataRow), styleBase + int(dump::StyleAnnoKey));
		QCOMPARE(styleAt(view, text, "V", dataRow), styleBase + int(dump::StyleAnnoValue));
		// X 占位单独一档，但仍保持所在列的奇偶底色（applyTheme 里两档同底色）。
		QCOMPARE(styleAt(view, text, "XX"), styleBase + int(dump::StyleUnknownEven));
	}

	// 转储标尺把视口顶边整体下移；Scintilla 的 Qt 平台层若把这段位移当成
	// 客户端原点，视口最顶一行的文字会被裁掉、只剩行号（2026-12-09 用户报告
	// 「滚动到某行，该行有数据却显示空白」）。首行文字必须真实可见。
	void dumpRulerDoesNotClipTopVisibleLine() {
		QString text = QStringLiteral(
			"// Struct : Demo\n"
			"//   Field 1 : Cmd : HH (8-bits)\n");
		for (int i = 0; i < 40; ++i) {
			text += QStringLiteral("FF %1 00 @%2 K: V;\n")
				.arg(i, 6, 16, QLatin1Char('0'))
				.arg(i, 8, 16, QLatin1Char('0'));
		}
		EditorView view;
		view.resize(560, 320);
		view.setDocumentText(text);
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("dumpstruct"), &error), qPrintable(error));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		QTest::qWait(30);

		auto *ruler = view.findChild<svedit::DumpColumnRuler *>(
			QStringLiteral("dumpColumnRuler"));
		QVERIFY(ruler != nullptr);
		QVERIFY2(ruler->isVisible() && ruler->height() > 0, "转储标尺应在视口顶部显示");
		const int lineHeight = static_cast<int>(view.send(SCI_TEXTHEIGHT, 0));
		QVERIFY(lineHeight > 4);
		const QRect vp = view.viewport()->geometry();
		QCOMPARE(vp.top(), ruler->geometry().bottom() + 1); // 标尺正好占住上边距

		const QImage shot = view.grab().toImage();
		QVERIFY(!shot.isNull());
		const int marginWidth = static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 0));
		const int x0 = vp.left() + std::max(40, marginWidth) + 6;
		const int x1 = vp.right() - 6;
		int glyphs = 0;
		for (int y = vp.top() + 2; y < vp.top() + lineHeight - 2; ++y) {
			for (int x = x0; x < x1; ++x) {
				if (qGray(shot.pixelColor(x, y).rgb()) < 150)
					++glyphs;
			}
		}
		QVERIFY2(glyphs > 30, "视口最顶一行的文字被裁掉了（只剩行号）");
	}

	void dumpFieldHoverAndClickEmitPositions() {
		const QString text = QStringLiteral(
			"// Struct : Demo\n"
			"//   Field 1 : Cmd : HH (8-bits)\n"
			"//   Field 2 : Payload :\n"
			"//     Field 1 : A : HHHHHH (24-bits)\n"
			"//     Field 2 : B : HH (8-bits)\n"
			"FF 000000 00 @00000000 K: V;\n");
		EditorView view;
		view.resize(520, 260);
		view.setDocumentText(text);
		QVERIFY(view.setLanguage(QStringLiteral("dumpstruct")));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));

		const int target = toBytePosition(text,
			text.indexOf(QStringLiteral("000000"), text.indexOf(QStringLiteral("FF "))));
		const int x = static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0, target)) + 2;
		const int y = static_cast<int>(view.send(SCI_POINTYFROMPOSITION, 0, target)) + 2;

		QSignalSpy clicked(&view, &EditorView::dumpFieldClicked);
		QSignalSpy hover(&view, &EditorView::dumpFieldHoverRequested);
		QTest::mouseClick(view.viewport(), Qt::LeftButton, Qt::NoModifier, QPoint(x, y));
		QCOMPARE(clicked.count(), 1);
		const int clickPosition = clicked.at(0).at(0).toInt();
		QVERIFY(clickPosition >= target && clickPosition < target + 6);

		// 与 HDL 悬停同一节奏：先移到别处复位，再驻留 1 秒。
		QTest::mouseMove(view.viewport(), QPoint(2, 2));
		QTest::qWait(10);
		QTest::mouseMove(view.viewport(), QPoint(x, y));
		QTRY_COMPARE_WITH_TIMEOUT(hover.count(), 1, 1800);
		const int hoverPosition = hover.at(0).at(0).toInt();
		QVERIFY(hoverPosition >= target && hoverPosition < target + 6);
	}

	void dumpColumnsUseBluePurpleBothThemes() {
		EditorView view;
		view.setTheme(svedit::themeById(QStringLiteral("light")).editor);
		view.setDocumentText(QStringLiteral(
			"// Struct : Demo\n"
			"//   Field 1 : A : HH (8-bits)\n"
			"FF @00000000 K: V;\n"));
		QVERIFY(view.setLanguage(QStringLiteral("dumpstruct")));
		const int styleBase = 60;
		const int evenStyle = styleBase + int(dump::StyleTokenEven);
		const int oddStyle = styleBase + int(dump::StyleTokenOdd);
		// B 方案：偶数列淡蓝、奇数列淡紫（浅色主题为 #F1F6FE / #F5F0FE）。
		QCOMPARE(view.send(SCI_STYLEGETBACK, evenStyle, 0), static_cast<sptr_t>(0xfef6f1));
		QCOMPARE(view.send(SCI_STYLEGETBACK, oddStyle, 0), static_cast<sptr_t>(0xfef0f5));
		QCOMPARE(view.send(SCI_STYLEGETUNDERLINE, oddStyle, 0), static_cast<sptr_t>(0));
		view.setTheme(svedit::themeById(QStringLiteral("dark")).editor);
		QCOMPARE(view.send(SCI_STYLEGETBACK, evenStyle, 0), static_cast<sptr_t>(0x493224));
		QCOMPARE(view.send(SCI_STYLEGETBACK, oddStyle, 0), static_cast<sptr_t>(0x522d38));
	}

	void dumpColumnRulerTracksDataColumns() {
		EditorView view;
		view.resize(560, 260);
		const QString text = QStringLiteral(
			"// Struct : Demo\n"
			"//   Field 1 : Cmd : HH (8-bits)\n"
			"//   Field 2 : A : HHHH (16-bits)\n"
			"//   Field 3 : B : HHHHHHHH (32-bits)\n"
			"FF 0000 00000000 @00000000 K: V;\n");
		view.setDocumentText(text);
		QVERIFY(view.setLanguage(QStringLiteral("dumpstruct")));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));

		auto *ruler = view.findChild<svedit::DumpColumnRuler *>();
		QVERIFY(ruler);
		QTRY_VERIFY(ruler->isVisible());
		QTRY_COMPARE(int(ruler->columns().size()), 3);
		// 顶部预留带由视口边距让出，标尺就画在带子里。
		QVERIFY(view.viewport()->geometry().top() > 0);
		QCOMPARE(ruler->geometry().top(),
			view.viewport()->geometry().top() - ruler->height());

		// 列位置必须与正文 token 的像素区间一致（含行号槽与横向滚动）。
		const int rowChar = text.indexOf(QStringLiteral("FF 0000"));
		const int tokenByte = toBytePosition(text, rowChar);
		QCOMPARE(ruler->columns().first().start,
			static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0, tokenByte)));
		QCOMPARE(ruler->columns().first().end,
			static_cast<int>(view.send(SCI_POINTXFROMPOSITION, 0,
				toBytePosition(text, rowChar + 2))));

		// 光标在第 2 列 token 内：标尺高亮 2；移到头部注释后回退到首条数据行、无高亮。
		const int secondToken = text.indexOf(QStringLiteral("0000"), rowChar);
		view.send(SCI_GOTOPOS, toBytePosition(text, secondToken + 1));
		QTRY_COMPARE(ruler->highlightedNumber(), 2);
		view.send(SCI_GOTOPOS, 3);
		QTRY_COMPARE(ruler->highlightedNumber(), 0);
		QTRY_COMPARE(int(ruler->columns().size()), 3);
	}

	void dumpColumnRulerContextMenuSwitchesBase() {
		EditorView view;
		view.resize(560, 260);
		view.setDocumentText(QStringLiteral(
			"// Struct : Demo\n"
			"//   Field 1 : Cmd : HH (8-bits)\n"
			"//   Field 2 : A : HHHH (16-bits)\n"
			"FF 0000 @00000000 K: V;\n"));
		QVERIFY(view.setLanguage(QStringLiteral("dumpstruct")));
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		auto *ruler = view.findChild<svedit::DumpColumnRuler *>();
		QVERIFY(ruler);
		QCOMPARE(ruler->numberBase(), 1);
		QCOMPARE(view.dumpColumnBase(), 1);

		QSignalSpy requested(&view, &EditorView::dumpColumnBaseChangeRequested);
		QTimer::singleShot(50, [] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				if (action->text() != QStringLiteral("从 0 开始"))
					continue;
				QTest::mouseClick(menu, Qt::LeftButton, Qt::NoModifier,
					menu->actionGeometry(action).center());
				return;
			}
			menu->close();
		});
		// 兜底：菜单若未按时出现，关闭它让 exec 返回，断言会给出失败而不是挂住。
		QTimer::singleShot(600, [] {
			if (auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget()))
				menu->close();
		});
		const QPoint local(20, ruler->height() / 2);
		QContextMenuEvent contextEvent(QContextMenuEvent::Mouse, local,
			ruler->mapToGlobal(local));
		QApplication::sendEvent(ruler, &contextEvent);

		QCOMPARE(requested.count(), 1);
		QCOMPARE(requested.first().first().toInt(), 0);
		QCOMPARE(ruler->numberBase(), 0);
		QCOMPARE(view.dumpColumnBase(), 0);
	}

	void portSignalsUseDistinctIndicator() {		const QString text = QStringLiteral(
			"module top(input logic clk, output logic q);\n"
			"  logic normal_sig;\n"
			"  assign q = clk & normal_sig;\n"
			"endmodule\n");
		const svedit::hdl::HdlDocument parsed = svedit::hdl::parseHdl(text);
		QCOMPARE(parsed.units.size(), 1);
		QCOMPARE(parsed.units.first().ports.size(), 2);
		EditorView view;
		view.setDocumentText(text);
		auto indicatorAt = [&](const QString &needle, int indicator, int from = 0) -> sptr_t {
			const int charIndex = text.indexOf(needle, from);
			if (charIndex < 0)
				return -1;
			return view.send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(toBytePosition(text, charIndex)));
		};
		QVERIFY(indicatorAt(QStringLiteral("clk"), 20) != 0);
		QVERIFY(indicatorAt(QStringLiteral("q"), 21) != 0);
		QCOMPARE(indicatorAt(QStringLiteral("clk"), 21), 0);
		QCOMPARE(indicatorAt(QStringLiteral("q"), 20), 0);
		QCOMPARE(indicatorAt(QStringLiteral("normal_sig"), 20), 0);
		QVERIFY(view.send(SCI_INDICGETFORE, 20, 0) != view.send(SCI_INDICGETFORE, 21, 0));
	}

	void formalInstancePortsUseChildDirections() {
		const QString text = QStringLiteral(
			"module top(input logic clk);\n"
			"  A u_a(.foo(clk), .bar(clk));\n"
			"endmodule\n");
		EditorView view;
		view.setFormalPortDirectionResolver([](const QString &module, const QString &port) {
			if (module != QStringLiteral("A"))
				return QString();
			if (port == QStringLiteral("foo"))
				return QStringLiteral("input");
			if (port == QStringLiteral("bar"))
				return QStringLiteral("output");
			return QString();
		});
		view.setDocumentText(text);
		auto indicatorAt = [&](const QString &needle, int indicator) -> sptr_t {
			const int charIndex = text.indexOf(needle);
			if (charIndex < 0)
				return -1;
			return view.send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(toBytePosition(text, charIndex)));
		};
		QVERIFY(indicatorAt(QStringLiteral("foo"), 20) != 0);
		QVERIFY(indicatorAt(QStringLiteral("bar"), 21) != 0);
		QCOMPARE(indicatorAt(QStringLiteral("foo"), 21), 0);
		QCOMPARE(indicatorAt(QStringLiteral("bar"), 20), 0);
	}

	void directionKeywordBoldDoesNotBoldWholeDeclaration() {
		const QString text = QStringLiteral(
			"module pad_io #(parameter WIDTH = 8) (\n"
			"  input wire clk,\n"
			"  inout wire [WIDTH-1:0] pad,\n"
			"  output reg [WIDTH-1:0] sampled\n"
			");\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		auto styleAt = [&](const QString &needle) -> sptr_t {
			const int index = text.indexOf(needle);
			return view.send(SCI_GETSTYLEAT,
				static_cast<sptr_t>(toBytePosition(text, index)));
		};
		const sptr_t inputStyle = styleAt(QStringLiteral("input"));
		const sptr_t inoutStyle = styleAt(QStringLiteral("inout"));
		const sptr_t outputStyle = styleAt(QStringLiteral("output"));
		QVERIFY(view.send(SCI_STYLEGETBOLD, inputStyle, 0) != 0);
		QVERIFY(view.send(SCI_STYLEGETBOLD, inoutStyle, 0) != 0);
		QVERIFY(view.send(SCI_STYLEGETBOLD, outputStyle, 0) != 0);
		// 方向声明后续的 wire/reg、位宽与端口名保持普通字重。
		QCOMPARE(view.send(SCI_STYLEGETBOLD, styleAt(QStringLiteral("wire")), 0), 0);
		QCOMPARE(view.send(SCI_STYLEGETBOLD, styleAt(QStringLiteral("reg")), 0), 0);
		QCOMPARE(view.send(SCI_STYLEGETBOLD, styleAt(QStringLiteral("clk")), 0), 0);
		QCOMPARE(view.send(SCI_STYLEGETBOLD, styleAt(QStringLiteral("sampled")), 0), 0);
	}

	void lastPortKeywordKeepsBoldAndLexerCursorAtEnd() {
		// 方向关键字加粗用 SCI_STARTSTYLING/SCI_SETSTYLING，会把 Scintilla 的
		// 「已着色到」位置倒回最后一个方向关键字处；下一次增量词法扫描会从该行行首
		// 重扫，把这行的加粗覆盖掉（用户看到 96 行 input 粗、97 行 input 不粗）。
		// 关键字着色结束后必须把该位置推回原来的终点。
		const QString text = QStringLiteral(
			"module m (\n"
			"  input CLK,\n"
			"  input RST_n\n"
			");\n"
			"endmodule\n");
		EditorView view;
		QVERIFY(view.setLanguage(QStringLiteral("systemverilog")));
		view.setDocumentText(text);
		const int length = static_cast<int>(view.send(SCI_GETTEXTLENGTH));
		QCOMPARE(static_cast<int>(view.send(SCI_GETENDSTYLED)), length);
		auto inputBold = [&](int fromChar) {
			const int index = text.indexOf(QStringLiteral("input"), fromChar);
			const sptr_t style = view.send(SCI_GETSTYLEAT,
				static_cast<sptr_t>(toBytePosition(text, index)));
			return view.send(SCI_STYLEGETBOLD, style, 0) != 0;
		};
		QVERIFY(inputBold(0));
		QVERIFY(inputBold(text.indexOf(QStringLiteral("input")) + 1));
	}

	void parameterNamesUseDistinctIndicator() {
		const QString text = QStringLiteral(
			"module top #(parameter int DW = 8) (\n"
			"  input logic clk,\n"
			"  output logic [DW-1:0] q\n"
			");\n"
			"  logic [DW-1:0] sig;\n"
			"  assign q = sig;\n"
			"endmodule\n");
		const svedit::hdl::HdlDocument parsed = svedit::hdl::parseHdl(text);
		QCOMPARE(parsed.units.size(), 1);
		QCOMPARE(parsed.units.first().params.size(), 1);
		EditorView view;
		view.setDocumentText(text);
		auto indicatorAt = [&](const QString &needle, int indicator, int from = 0) -> sptr_t {
			const int charIndex = text.indexOf(needle, from);
			if (charIndex < 0)
				return -1;
			return view.send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(toBytePosition(text, charIndex)));
		};
		QVERIFY(indicatorAt(QStringLiteral("DW"), 23) != 0);
		QCOMPARE(indicatorAt(QStringLiteral("DW"), 20), 0);
		QCOMPARE(indicatorAt(QStringLiteral("DW"), 21), 0);
		QVERIFY(indicatorAt(QStringLiteral("clk"), 20) != 0);
		QCOMPARE(indicatorAt(QStringLiteral("clk"), 23), 0);
		const int reference = text.indexOf(QStringLiteral("DW"), text.indexOf(QStringLiteral("DW")) + 2);
		QVERIFY(reference > 0);
		QVERIFY(indicatorAt(QStringLiteral("DW"), 23, reference) != 0);
		QVERIFY(view.send(SCI_INDICGETFORE, 23, 0) != view.send(SCI_INDICGETFORE, 20, 0));
	}

	void selectedIdentifierHighlightsCodeOccurrences() {
		const QString text = QStringLiteral(
			"module m;\n"
			"  logic side_wd_cnt;\n"
			"  assign side_wd_cnt = 1'b1;\n"
			"  // side_wd_cnt in comment\n"
			"  string s = \"side_wd_cnt in string\";\n"
			"  assign y = side_wd_cnt;\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QTest::qWait(150);

		QVector<int> occurrences;
		int from = 0;
		while (true) {
			const int index = text.indexOf(QStringLiteral("side_wd_cnt"), from);
			if (index < 0)
				break;
			occurrences.append(index);
			from = index + 1;
		}
		QCOMPARE(occurrences.size(), 5); // 声明、赋值左值、注释、字符串、赋值右值

		auto selectCharRange = [&](int charIndex, int charLength) {
			const int line = text.left(charIndex).count(QLatin1Char('\n'));
			const int lineStart = text.lastIndexOf(QLatin1Char('\n'), charIndex - 1) + 1;
			const int column = text.mid(lineStart, charIndex - lineStart).toUtf8().size();
			view.selectRange(line, column, text.mid(charIndex, charLength).toUtf8().size());
		};
		auto indicatorAt = [&](int charIndex) {
			return view.send(SCI_INDICATORVALUEAT, 24,
				static_cast<sptr_t>(toBytePosition(text, charIndex)));
		};

		selectCharRange(occurrences.at(1), QStringLiteral("side_wd_cnt").size());
		QCOMPARE(view.selectedText(), QStringLiteral("side_wd_cnt"));
		QTest::qWait(100);
		QVERIFY2(indicatorAt(occurrences.at(0)) != 0, "声明处应高亮");
		QCOMPARE(indicatorAt(occurrences.at(1)), static_cast<sptr_t>(0)); // 当前选区保持系统选中色
		QCOMPARE(indicatorAt(occurrences.at(2)), static_cast<sptr_t>(0)); // 注释
		QVERIFY2(indicatorAt(occurrences.at(3)) != 0, "字符串里的同名标识符应一起高亮");
		QVERIFY2(indicatorAt(occurrences.at(4)) != 0, "其他代码出现处应高亮");
		QCOMPARE(view.send(SCI_INDICGETSTYLE, 24, 0),
			static_cast<sptr_t>(INDIC_STRAIGHTBOX));

		// 关键字不做全文出现处高亮。
		const int keyword = text.indexOf(QStringLiteral("assign"));
		selectCharRange(keyword, QStringLiteral("assign").size());
		QTest::qWait(100);
		QCOMPARE(indicatorAt(occurrences.at(0)), static_cast<sptr_t>(0));

		// 取消选区或光标移走即清除。
		view.setCaretPosition(0, 0);
		QTest::qWait(100);
		QCOMPARE(indicatorAt(occurrences.at(0)), static_cast<sptr_t>(0));
	}

	void fileListFoldsConditionalsAndMarksLineNotes() {
		EditorView view;
		QVERIFY(view.setLanguage(QStringLiteral("filelist")));
		svedit::project::ProjectConfig project;
		project.defines = QStringList{QStringLiteral("SIM=1")};
		view.setFileListContext(project, true, true);
		view.setDocumentText(QStringLiteral(
			"#ifdef SIM\nsim.v\n#endif\n#ifdef OFF\noff.v\n#endif\n"));
		QTest::qWait(220);	// restyleConfig 防抖 120ms

		auto foldLevel = [&view](int line) {
			return static_cast<int>(view.send(SCI_GETFOLDLEVEL,
				static_cast<uptr_t>(line), 0));
		};
		// 两个 #ifdef 都是折叠标题，块内（含 #endif）比外层深一级。
		QVERIFY(foldLevel(0) & SC_FOLDLEVELHEADERFLAG);
		QCOMPARE(foldLevel(0) & SC_FOLDLEVELNUMBERMASK, SC_FOLDLEVELBASE);
		QCOMPARE(foldLevel(1) & SC_FOLDLEVELNUMBERMASK, SC_FOLDLEVELBASE + 1);
		QVERIFY(foldLevel(3) & SC_FOLDLEVELHEADERFLAG);
		QCOMPARE(foldLevel(4) & SC_FOLDLEVELNUMBERMASK, SC_FOLDLEVELBASE + 1);
		QCOMPARE(foldLevel(6) & SC_FOLDLEVELNUMBERMASK, SC_FOLDLEVELBASE);

		// 未定义分支淡显，已定义分支保持正常；指令行本身不淡。
		const QVector<svedit::hdl::ConditionalLine> states = view.conditionalLines();
		QCOMPARE(states.size(), 7);
		if (states.size() == 7) {
			QCOMPARE(states.at(1).kind, svedit::hdl::ConditionalLineKind::Active);
			QCOMPARE(states.at(4).kind, svedit::hdl::ConditionalLineKind::Inactive);
			QVERIFY(states.at(3).directive);
			QVERIFY(states.at(3).hint.contains(QStringLiteral("未定义")));
		}

		const int markedLine = static_cast<int>(view.send(SCI_POSITIONFROMLINE,
			static_cast<uptr_t>(1), 0)) + 1;
		QVERIFY2(view.send(SCI_INDICATORVALUEAT, 15, markedLine) != 0,
			"启用分支的缺失路径应画波浪线");
		QCOMPARE(view.send(SCI_INDICATORVALUEAT, 15,
			static_cast<int>(view.send(SCI_POSITIONFROMLINE, static_cast<uptr_t>(4), 0)) + 1),
			static_cast<sptr_t>(0));
	}

	void fileListFoldingSurvivesRestyleAndClearsOnLanguageChange() {
		EditorView view;
		view.resize(800, 500);
		view.show();
		QVERIFY(view.setLanguage(QStringLiteral("filelist")));
		view.setDocumentText(QStringLiteral("#ifdef OFF\nmissing.v\n#endif\nafter.v\n"));
		QTRY_VERIFY(view.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT);
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 1));
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 2));
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 3));
		view.setFileListContext({}, true, true);
		QTest::qWait(220);
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 1));
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_EXPAND);
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 1));
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT);
		view.send(SCI_SETTARGETRANGE, 0, 10);
		view.send(SCI_REPLACETARGET, 9, reinterpret_cast<sptr_t>("# comment"));
		QTRY_VERIFY(!(view.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG));
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 1));
		view.setDocumentText(QStringLiteral("#ifdef OFF\nmissing.v\n#endif\nafter.v\n"));
		QTRY_VERIFY(view.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
		view.send(SCI_FOLDLINE, 0, SC_FOLDACTION_CONTRACT);
		QVERIFY(view.setLanguage(QStringLiteral("systemverilog")));
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 1));
		QVERIFY(view.conditionalLines().isEmpty());
		QCOMPARE(view.send(SCI_INDICATORVALUEAT, 15, 35), sptr_t(0));
	}

	void fileListDiagnosticsRespectContextAndUnsavedEdits() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir().mkpath(dir.path() + QStringLiteral("/present")));
		EditorView view;
		view.setFilePath(dir.path() + QStringLiteral("/test.f"));
		QVERIFY(view.setLanguage(QStringLiteral("filelist")));
		svedit::project::ProjectConfig project;
		project.projectDir = dir.path();
		project.baseDir = dir.path();
		project.env.insert(QStringLiteral("ROOT"), dir.path());
		view.setFileListContext(project, true, true);
		view.setDocumentText(QStringLiteral(
			"#ifdef OFF\n-incdir $ROOT/missing\n#endif\n"
			"#define SIM 1\n#ifdef SIM\n-incdir $ROOT/present\n#endif\n"));
		auto marked = [&view](int line) {
			return view.send(SCI_INDICATORVALUEAT, 15,
				view.send(SCI_POSITIONFROMLINE, line));
		};
		QTRY_COMPARE(view.conditionalLines().size(), 8);
		QCOMPARE(marked(1), sptr_t(0));
		QCOMPARE(marked(5), sptr_t(0));
		view.setFileListContext(project, false, true);
		QTRY_VERIFY(marked(1) != 0);
		QCOMPARE(view.conditionalLines().at(1).kind, svedit::hdl::ConditionalLineKind::Active);
		QVERIFY(view.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
		project.env[QStringLiteral("ROOT")] = dir.path() + QStringLiteral("/other");
		view.setFileListContext(project, true, true);
		QTRY_VERIFY(marked(5) != 0);
		QCOMPARE(marked(1), sptr_t(0));
		view.setDocumentText(QStringLiteral("# svedit-env ROOT=%1\n-incdir $ROOT/present\n")
			.arg(dir.path()));
		QTRY_COMPARE(view.conditionalLines().size(), 3);
		QCOMPARE(marked(0), sptr_t(0));
		QCOMPARE(marked(1), sptr_t(0));
		view.setDocumentText(QString());
		QTRY_VERIFY(view.conditionalLines().isEmpty());
		QCOMPARE(view.send(SCI_GETFOLDLEVEL, 0), sptr_t(SC_FOLDLEVELBASE));
		QVERIFY(view.setLanguage(QStringLiteral("svedit-project")));
		view.setDocumentText(QStringLiteral("-name DEMO\n-top top\n-env ROOT=/nonexistent\n"));
		QTest::qWait(220);
		QCOMPARE(marked(0), sptr_t(0));
		QCOMPARE(marked(1), sptr_t(0));
		QCOMPARE(marked(2), sptr_t(0));
	}

	void logLanguageStylesSeverityTimeIdAndPaths() {
		EditorView view;
		view.setTheme(svedit::themeById(QStringLiteral("light")).editor);
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("log"), &error), qPrintable(error));
		const QString text = QStringLiteral(
			"UVM_INFO @ 1.00: [TB] 中文消息\n"
			"UVM_INFO @ 2203.00: [scb] vec.pkt_src 3th line passed!\n"
			"UVM_WARNING @ 203000.00: [HANG] TB:No comparison occurs in 100k cycles!\n"
			"WARNING: tb_top.u_dut.i_calc.U1.div_uns: Division by zero\n"
			"xcelium> run\n"
			"TEST CASE HANG\n"
			"UVM_ERROR :    0\n");
		view.setDocumentText(text);
		QTest::qWait(220); // restyleLog 防抖 120ms

		const svedit::EditorThemeColors &c = svedit::themeById(QStringLiteral("light")).editor;
		// SCI_STYLEGETFORE 返回 Scintilla 的 0x00BBGGRR 字节序。
		auto styleColour = [](const QColor &color) {
			return static_cast<sptr_t>((color.blue() << 16) | (color.green() << 8) | color.red());
		};
		// 样式 0 也取得到颜色（STYLECLEARALL 已复制默认前景），只在找不到 needle 时返回 -1。
		auto colourOf = [&](const QString &needle) {
			const int style = styleAt(view, text, needle);
			return style < 0 ? sptr_t(-1) : view.send(SCI_STYLEGETFORE, style, 0);
		};
		auto boldOf = [&](const QString &needle) {
			const int style = styleAt(view, text, needle);
			return style < 0 ? 0 : static_cast<int>(view.send(SCI_STYLEGETBOLD, style, 0));
		};

		// 中文消息在第一行：后面各行的样式仍然正确，说明 UTF-8 字节换算没有错位。
		QCOMPARE(colourOf(QStringLiteral("UVM_INFO")), styleColour(c.semanticInfo));
		QCOMPARE(colourOf(QStringLiteral("@ 2203.00")), styleColour(c.number));
		QCOMPARE(colourOf(QStringLiteral("[scb]")), styleColour(c.keyword3));
		QCOMPARE(colourOf(QStringLiteral("vec.pkt_src")), styleColour(c.input));
		QCOMPARE(colourOf(QStringLiteral("passed!")), styleColour(c.string));

		// 整行警告：前缀加粗，消息保持档位色。
		QCOMPARE(colourOf(QStringLiteral("UVM_WARNING")), styleColour(c.semanticWarning));
		QCOMPARE(boldOf(QStringLiteral("UVM_WARNING")), 1);
		QCOMPARE(colourOf(QStringLiteral("cycles!")), styleColour(c.semanticWarning));
		// 老式 WARNING 行：关键字加粗、路径用信号色，正文不动。
		QCOMPARE(boldOf(QStringLiteral("WARNING:")), 1);
		QCOMPARE(colourOf(QStringLiteral("tb_top.u_dut")), styleColour(c.input));
		QCOMPARE(colourOf(QStringLiteral("Division")), styleColour(c.foreground));

		QCOMPARE(colourOf(QStringLiteral("xcelium>")), styleColour(c.keyword2));
		QCOMPARE(colourOf(QStringLiteral("TEST CASE HANG")), styleColour(c.semanticError));
		QCOMPARE(boldOf(QStringLiteral("TEST CASE HANG")), 1);
		// 汇总计数：0 不能被染红（取最后一个 0，避开第一行时间的 1.00）。
		QCOMPARE(colourOf(QStringLiteral("UVM_ERROR")), styleColour(c.semanticError));
		const int zeroStyle = static_cast<int>(view.send(SCI_GETSTYLEAT,
			toBytePosition(text, text.lastIndexOf(QLatin1Char('0'))), 0));
		QCOMPARE(view.send(SCI_STYLEGETFORE, zeroStyle, 0), styleColour(c.foreground));

		// 切回纯文本后日志样式必须全部清掉。
		QVERIFY(view.setLanguage(QStringLiteral("plain")));
		QCOMPARE(styleAt(view, text, QStringLiteral("UVM_WARNING")), 0);
	}

	void nestedBeginEndPairsUseDistinctIndicators() {
		const QString text = QStringLiteral(
			"module m;\n"
			"  always_ff @(posedge clk) begin\n"
			"    if (a) begin\n"
			"      x <= 1'b1;\n"
			"    end else begin\n"
			"      x <= 1'b0;\n"
			"    end\n"
			"  end\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QTest::qWait(250);

		auto positions = [&text](const QString &word) {
			QVector<int> result;
			QRegularExpression re(QStringLiteral("\\b%1\\b").arg(word));
			auto it = re.globalMatch(text);
			while (it.hasNext())
				result.append(it.next().capturedStart());
			return result;
		};
		const QVector<int> begins = positions(QStringLiteral("begin"));
		const QVector<int> ends = positions(QStringLiteral("end"));
		QCOMPARE(begins.size(), 3);
		QCOMPARE(ends.size(), 3);

		auto indicatorAt = [&](int charIndex) -> int {
			const sptr_t position = static_cast<sptr_t>(toBytePosition(text, charIndex));
			for (int indicator = 25; indicator <= 31; ++indicator) {
				if (view.send(SCI_INDICATORVALUEAT, indicator, position) != 0)
					return indicator;
			}
			return -1;
		};
		const int outerBegin = indicatorAt(begins.at(0));
		const int innerBegin = indicatorAt(begins.at(1));
		const int elseBegin = indicatorAt(begins.at(2));
		QVERIFY(outerBegin >= 25);
		QVERIFY(innerBegin >= 25);
		QVERIFY(elseBegin >= 25);
		QVERIFY2(outerBegin != innerBegin && innerBegin != elseBegin && outerBegin != elseBegin,
			"每对 begin/end 必须使用不同颜色");
		QCOMPARE(indicatorAt(ends.at(2)), outerBegin); // 最外层 end
		QCOMPARE(indicatorAt(ends.at(0)), innerBegin); // if 分支 end
		QCOMPARE(indicatorAt(ends.at(1)), elseBegin);  // else 分支 end
		QCOMPARE(view.send(SCI_INDICGETSTYLE, outerBegin, 0),
			static_cast<sptr_t>(INDIC_TEXTFORE));
		QVERIFY(view.send(SCI_INDICGETFORE, outerBegin, 0)
			!= view.send(SCI_INDICGETFORE, innerBegin, 0));
	}

	void pairedBracketsUseNestedColorsAndUnmatchedSquiggle() {
		const QString text = QStringLiteral(
			"module top;\n"
			"  assign x = {a[3:0], (b + {2{c[1:0]}})};\n"
			"  assign y = (a + b] + {c, d;\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QTest::qWait(250);
		auto at = [&](int charIndex, int indicator) -> sptr_t {
			return view.send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(toBytePosition(text, charIndex)));
		};
		const int outerOpen = text.indexOf(QStringLiteral("{"));
		const int line1End = text.indexOf(QStringLiteral(";"), outerOpen);
		const int outerClose = text.lastIndexOf(QStringLiteral("}"), line1End);
		QVERIFY(outerOpen >= 0 && outerClose > outerOpen);
		QVERIFY(at(outerOpen, 38) != 0);
		QCOMPARE(at(outerClose, 38), at(outerOpen, 38));
		const int bracketOpen = text.indexOf(QStringLiteral("["));
		const int bracketClose = text.indexOf(QStringLiteral("]"));
		QVERIFY(at(bracketOpen, 39) != 0);
		QCOMPARE(at(bracketClose, 39), at(bracketOpen, 39));
		const int parenOpen = text.indexOf(QStringLiteral("("), outerOpen);
		const int parenClose = text.indexOf(QStringLiteral(")"), parenOpen);
		QVERIFY(parenOpen >= 0 && parenClose > parenOpen);
		QVERIFY(at(parenOpen, 39) != 0);
		QCOMPARE(at(parenClose, 39), at(parenOpen, 39));
		const int nestedOpen = text.indexOf(QStringLiteral("{2{"), outerOpen);
		QVERIFY(nestedOpen >= 0);
		QVERIFY(at(nestedOpen, 40) != 0);
		QVERIFY(at(nestedOpen + 2, 41) != 0);
		const int innerBracket = text.indexOf(QStringLiteral("["), nestedOpen);
		QVERIFY(at(innerBracket, 38) != 0);

		const int badParen = text.indexOf(QStringLiteral("y = (")) + 4;
		const int badBracket = text.indexOf(QStringLiteral("]"), badParen);
		const int badBrace = text.indexOf(QStringLiteral("+ {"), badParen) + 2;
		QVERIFY(badParen > 0 && badBracket > badParen && badBrace > badBracket);
		for (int position : {badParen, badBracket, badBrace}) {
			QVERIFY2(at(position, 42) != 0, "未配对括号应有红色文字指示器");
			QVERIFY2(at(position, 43) != 0, "未配对括号应有红色波浪线指示器");
		}
		QCOMPARE(view.send(SCI_INDICGETSTYLE, 43, 0),
			static_cast<sptr_t>(INDIC_SQUIGGLE));
	}

	void ansiMultiPortListColorsEveryName() {
		const QString text = QStringLiteral(
			"module top(input logic clk, output reg [7:0] d0, d1);\n"
			"  assign d1 = d0;\n"
			"endmodule\n");
		const svedit::hdl::HdlDocument parsed = svedit::hdl::parseHdl(text);
		QCOMPARE(parsed.units.size(), 1);
		QCOMPARE(parsed.units.first().ports.size(), 3);
		EditorView view;
		view.setDocumentText(text);
		auto indicatorAt = [&](const QString &needle, int indicator) -> sptr_t {
			const int charIndex = text.indexOf(needle);
			if (charIndex < 0)
				return -1;
			return view.send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(toBytePosition(text, charIndex)));
		};
		QVERIFY(indicatorAt(QStringLiteral("d0"), 21) != 0);
		QVERIFY(indicatorAt(QStringLiteral("d1"), 21) != 0);
		QCOMPARE(indicatorAt(QStringLiteral("d1"), 20), 0);
	}

	void darkThemeChangesScintillaStyles() {
		EditorView view;
		view.setTheme(svedit::themeById(QStringLiteral("dark")).editor);
		QCOMPARE(view.send(SCI_STYLEGETBACK, STYLE_DEFAULT, 0), static_cast<sptr_t>(0x1e1e1e));
		QCOMPARE(view.send(SCI_STYLEGETFORE, SCE_V_IDENTIFIER, 0), static_cast<sptr_t>(0xd4d4d4));
		QCOMPARE(view.send(SCI_STYLEGETBACK, SCE_V_COMMENT, 0), static_cast<sptr_t>(0x1e1e1e));
	}

	void candidatePopupWrapsInsteadOfGrowingTooWide() {
		svedit::CandidatePopup popup;
		QVector<svedit::PinyinEngine::Candidate> many;
		for (int i = 0; i < 9; ++i)
			many.append({QStringLiteral("候选词语%1").arg(i), QStringLiteral("xuan"), 100 - i});

		popup.setContent(QStringLiteral("xuangaociyuyifa"), many, 0);
		QVERIFY(popup.isVisible());
		// 宽度受上限约束，超出的候选折到第二行，而不是横贯半个屏幕
		QVERIFY2(popup.width() <= 470, qPrintable(QStringLiteral("宽度=%1").arg(popup.width())));
		QVERIFY2(popup.height() >= popup.fontMetrics().height() * 3,
			qPrintable(QStringLiteral("高度=%1").arg(popup.height())));

		// 留一张渲染图供人工核对（不依赖真实桌面，offscreen 抓取）
		const QString shot = QDir::temp().filePath(QStringLiteral("svedit-candidate-popup.png"));
		if (popup.grab().save(shot))
			qInfo() << "候选窗渲染图:" << shot << "尺寸" << popup.size();
	}

	/// 只验证内置输入管线逻辑（sendEvent 绕过平台层），不覆盖 X11 按键投递
	void ownInputFieldRoutesInputToBuiltinEngine() {
		svedit::PinyinEngine engine;
		QVERIFY(engine.loadDictionary(svedit::ResourcePaths::pinyinDictionaryFile()));

		svedit::TextInputEdit edit;
		// 默认与代码区一致：内置拼音关闭，键盘归系统输入法；回显始终可见。
		QCOMPARE(edit.builtinInputEnabled(), false);
		QCOMPARE(int(edit.echoMode()), int(QLineEdit::Normal));

		svedit::TextInputController controller;
		controller.setEngine(&engine);
		edit.setInputController(&controller);
		edit.setBuiltinInputEnabled(true);
		QCOMPARE(edit.inputMethodHints().testFlag(Qt::ImhHiddenText), true);
		QCOMPARE(edit.testAttribute(Qt::WA_InputMethodEnabled), false);
		edit.show();

		QKeyEvent letter(QEvent::KeyPress, Qt::Key_N, Qt::NoModifier, QStringLiteral("n"));
		QApplication::sendEvent(&edit, &letter);
		QCOMPARE(edit.text().isEmpty(), true); // 预编辑不写入输入框
		QCOMPARE(controller.isPreeditActive(), true);

		QKeyEvent pick(QEvent::KeyPress, Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));
		QApplication::sendEvent(&edit, &pick);
		QCOMPARE(controller.isPreeditActive(), false);
		QCOMPARE(edit.text().isEmpty(), false); // 选词结果进入搜索框

		// 切回系统输入法：能力交还输入法，属性与提示一并复位
		edit.setBuiltinInputEnabled(false);
		QCOMPARE(edit.builtinInputEnabled(), false);
		QCOMPARE(edit.testAttribute(Qt::WA_InputMethodEnabled), true);
		QCOMPARE(edit.inputMethodHints().testFlag(Qt::ImhHiddenText), false);
	}

	void committedTextRequiresFullAcceptance() {
		svedit::TextInputEdit line;
		line.setText(QStringLiteral("abc"));
		line.setMaxLength(4);
		line.setCursorPosition(1);
		QVERIFY(!line.insertCommittedText(QStringLiteral("复位")));
		QCOMPARE(line.text(), QStringLiteral("abc"));
		QCOMPARE(line.cursorPosition(), 1);
		line.setSelection(1, 1);
		QVERIFY(line.insertCommittedText(QStringLiteral("复位")));
		QCOMPARE(line.text(), QStringLiteral("a复位c"));
		line.undo();
		QCOMPARE(line.text(), QStringLiteral("abc"));
		line.setReadOnly(true);
		QVERIFY(!line.insertCommittedText(QStringLiteral("字")));
		QCOMPARE(line.text(), QStringLiteral("abc"));
		line.setReadOnly(false);
		line.setMaxLength(100);
		QRegularExpressionValidator validator(QRegularExpression(QStringLiteral("[0-9]*")));
		line.setText(QStringLiteral("12"));
		line.setValidator(&validator);
		line.selectAll();
		QVERIFY(!line.insertCommittedText(QStringLiteral("复位")));
		QCOMPARE(line.text(), QStringLiteral("12"));
		QVERIFY(line.hasSelectedText());
		QVERIFY(line.insertCommittedText(QStringLiteral("34")));
		QCOMPARE(line.text(), QStringLiteral("34"));
		svedit::TextInputPlainTextEdit plain;
		plain.setPlainText(QStringLiteral("old"));
		plain.setReadOnly(true);
		QVERIFY(!plain.insertCommittedText(QStringLiteral("复位")));
		QCOMPARE(plain.toPlainText(), QStringLiteral("old"));
		plain.setReadOnly(false);
		plain.selectAll();
		QVERIFY(plain.insertCommittedText(QStringLiteral("复位窗口")));
		QCOMPARE(plain.toPlainText(), QStringLiteral("复位窗口"));
		plain.undo();
		QCOMPARE(plain.toPlainText(), QStringLiteral("old"));
		EditorView editor;
		editor.setDocumentText(QStringLiteral("old"));
		editor.setWriteProtected(true);
		QVERIFY(!editor.insertCommittedText(QStringLiteral("复位")));
		QCOMPARE(editor.documentText(), QStringLiteral("old"));
		editor.setWriteProtected(false);
		editor.send(SCI_SETREADONLY, 1);
		QVERIFY(!editor.insertCommittedText(QStringLiteral("复位")));
	}

	void rejectedOrSensitiveCommitNeverLearns() {
		QTemporaryDir dir;
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		svedit::PinyinEngine engine;
		QVERIFY(engine.loadDictionary(pinyinFixture(dir)));
		engine.setUserStore(&store);
		svedit::TextInputController controller;
		controller.setEngine(&engine);
		svedit::TextInputEdit line;
		line.setInputController(&controller);
		line.setBuiltinInputEnabled(true);
		line.setMaxLength(1);
		QTest::keyClicks(&line, "fuwei");
		QTest::keyClick(&line, Qt::Key_Space);
		QVERIFY(line.text().isEmpty());
		QVERIFY(controller.isPreeditActive());
		QVERIFY(store.entries().isEmpty());
		line.setMaxLength(10);
		QRegularExpressionValidator validator(QRegularExpression(QStringLiteral("[0-9]*")));
		line.setValidator(&validator);
		QTest::keyClick(&line, Qt::Key_Space);
		QVERIFY(line.text().isEmpty());
		QVERIFY(store.entries().isEmpty());
		line.setValidator(nullptr);
		line.setReadOnly(true);
		QTest::keyClick(&line, Qt::Key_Space);
		QVERIFY(line.text().isEmpty());
		QVERIFY(store.entries().isEmpty());
		line.setReadOnly(false);
		line.setEchoMode(QLineEdit::Password);
		QTest::keyClick(&line, Qt::Key_Space);
		QCOMPARE(line.text(), QStringLiteral("复位"));
		QVERIFY(!controller.isPreeditActive());
		QVERIFY(store.entries().isEmpty());
	}

	void sensitiveTargetsDoNotAllowLearning() {
		svedit::TextInputEdit line;
		line.setBuiltinInputEnabled(true);
		QVERIFY(line.inputMethodHints().testFlag(Qt::ImhHiddenText));
		QVERIFY(line.allowsLearning());
		for (const auto mode : {QLineEdit::Password, QLineEdit::PasswordEchoOnEdit, QLineEdit::NoEcho}) {
			line.setEchoMode(mode);
			QVERIFY(!line.allowsLearning());
		}
		line.setEchoMode(QLineEdit::Normal);
		line.setInputMethodHints(line.inputMethodHints() | Qt::ImhSensitiveData);
		QVERIFY(!line.allowsLearning());
		svedit::TextInputPlainTextEdit plain;
		plain.setBuiltinInputEnabled(true);
		QVERIFY(plain.allowsLearning());
		plain.setInputMethodHints(plain.inputMethodHints() | Qt::ImhSensitiveData);
		QVERIFY(!plain.allowsLearning());
		EditorView editor;
		editor.setBuiltinInputEnabled(true);
		QVERIFY(editor.allowsLearning());
		editor.setInputMethodHints(editor.inputMethodHints() | Qt::ImhSensitiveData);
		QVERIFY(!editor.allowsLearning());
	}

	void candidateClickKeepsFocusAndCommitsOnce_data() {
		QTest::addColumn<int>("kind");
		QTest::newRow("line") << 0;
		QTest::newRow("plain") << 1;
		QTest::newRow("editor") << 2;
	}

	void candidateClickKeepsFocusAndCommitsOnce() {
		QFETCH(int, kind);
		QTemporaryDir dir;
		svedit::PinyinUserStore store;
		QVERIFY(store.load(dir.filePath(QStringLiteral("learning.json"))));
		svedit::PinyinEngine engine;
		QVERIFY(engine.loadDictionary(pinyinFixture(dir)));
		engine.setUserStore(&store);
		svedit::TextInputController controller;
		controller.setEngine(&engine);
		QWidget window;
		auto *layout = new QVBoxLayout(&window);
		QWidget *target = nullptr;
		std::function<QString()> text;
		std::function<void()> undo;
		if (kind == 0) {
			auto *line = new svedit::TextInputEdit(&window);
			line->setInputController(&controller);
			line->setBuiltinInputEnabled(true);
			target = line;
			text = [line] { return line->text(); };
			undo = [line] { line->undo(); };
		} else if (kind == 1) {
			auto *plain = new svedit::TextInputPlainTextEdit(&window);
			plain->setInputController(&controller);
			plain->setBuiltinInputEnabled(true);
			target = plain;
			text = [plain] { return plain->toPlainText(); };
			undo = [plain] { plain->undo(); };
		} else {
			auto *editor = new EditorView(&window);
			editor->setInputController(&controller);
			editor->setBuiltinInputEnabled(true);
			target = editor;
			text = [editor] { return editor->documentText(); };
			undo = [editor] { editor->send(SCI_UNDO); };
		}
		layout->addWidget(target);
		window.show();
		window.activateWindow();
		target->setFocus();
		QTRY_VERIFY(target->hasFocus());
		QTest::keyClicks(target, "fuweichuangkou");
		auto *popup = target->findChild<svedit::CandidatePopup *>();
		QVERIFY(popup && popup->isVisible());
		QVERIFY(!controller.candidates().isEmpty());
		QCOMPARE(controller.candidates().first().kind, svedit::PinyinEngine::Sentence);
		QCOMPARE(controller.candidates().first().word, QStringLiteral("复位窗口"));
		// 第一候选位于预编辑行下方；通过真实鼠标事件走 popup 的命中检测。
		const QPoint first(16, 6 + popup->fontMetrics().height() + 8);
		QTest::mouseClick(popup, Qt::LeftButton, Qt::NoModifier, first);
		QVERIFY(target->hasFocus());
		QCOMPARE(text(), QStringLiteral("复位窗口"));
		QVERIFY(!controller.isPreeditActive());
		QVERIFY(!store.entries().isEmpty());
		undo();
		QVERIFY(text().isEmpty());

		// 学习后整词已是普通首选；用第二个候选做分段，重选后再整体提交。
		QTest::keyClicks(target, "fuweichuangkou");
		QTest::keyClick(target, Qt::Key_2);
		QCOMPARE(controller.selectedText(), QStringLiteral("复位"));
		QVERIFY(text().isEmpty());
		QVERIFY(QMetaObject::invokeMethod(popup, "previousSegmentRequested", Qt::DirectConnection));
		QVERIFY(controller.selectedText().isEmpty());
		QTest::keyClick(target, Qt::Key_2);
		QTest::keyClick(target, Qt::Key_1);
		QVERIFY(target->hasFocus());
		QCOMPARE(text(), QStringLiteral("复位窗口"));
		QVERIFY(!controller.isPreeditActive());
	}

	void preeditDoesNotFollowChangedPositionsOrOtherTargets() {
		QTemporaryDir dir;
		svedit::PinyinEngine engine;
		QVERIFY(engine.loadDictionary(pinyinFixture(dir)));
		svedit::TextInputController controller;
		controller.setEngine(&engine);
		QWidget window;
		auto *layout = new QVBoxLayout(&window);
		auto *line = new svedit::TextInputEdit(&window);
		auto *plain = new svedit::TextInputPlainTextEdit(&window);
		auto *editor = new EditorView(&window);
		line->setInputController(&controller);
		plain->setInputController(&controller);
		editor->setInputController(&controller);
		line->setBuiltinInputEnabled(true);
		plain->setBuiltinInputEnabled(true);
		editor->setBuiltinInputEnabled(true);
		layout->addWidget(line);
		layout->addWidget(plain);
		layout->addWidget(editor);
		line->setText(QStringLiteral("abc"));
		plain->setPlainText(QStringLiteral("abc"));
		editor->setDocumentText(QStringLiteral("abc\ndef\n"));
		window.show();
		window.activateWindow();
		line->setFocus();
		QTRY_VERIFY(line->hasFocus());
		QTest::keyClicks(line, "fuwei");
		QVERIFY(controller.isPreeditActive());
		line->setCursorPosition(0);
		QVERIFY(!controller.isPreeditActive());
		QTest::keyClicks(line, "fuwei");
		QTest::mouseClick(line, Qt::LeftButton);
		QVERIFY(!controller.isPreeditActive());
		QTest::keyClicks(line, "fuwei");
		plain->setFocus();
		QTRY_VERIFY(plain->hasFocus());
		QVERIFY(!controller.isPreeditActive());
		QTest::keyClicks(plain, "chuangkou");
		auto *oldPopup = line->findChild<svedit::CandidatePopup *>();
		QVERIFY(QMetaObject::invokeMethod(oldPopup, "candidateActivated", Qt::DirectConnection, Q_ARG(int, 0)));
		QVERIFY(controller.isPreeditActive());
		QCOMPARE(plain->toPlainText(), QStringLiteral("abc"));
		line->setBuiltinInputEnabled(false); // 非活动目标不能清除另一个目标的组合
		QVERIFY(controller.isPreeditActive());
		QTextCursor cursor = plain->textCursor();
		cursor.movePosition(QTextCursor::End);
		plain->setTextCursor(cursor);
		QVERIFY(!controller.isPreeditActive());
		// Qt5 offscreen 在候选窗显示后可能丢失窗口激活，直接 setFocus 不会生效。
		window.activateWindow();
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
		QApplication::setActiveWindow(&window);
#endif
		QTest::qWait(20);
		editor->setFocus(Qt::OtherFocusReason);
		QTRY_VERIFY(editor->hasFocus());
		QTest::keyClicks(editor, "fuwei");
		QVERIFY(controller.isPreeditActive());
		QSignalSpy notices(&controller, &svedit::TextInputController::noticeEmitted);
		editor->send(SCI_SETSAVEPOINT);
		editor->send(SCI_LINESCROLL, 0, 1);
		// 直接投递 Scintilla 滚动通知；offscreen 的待处理窗口激活并非滚动语义。
		editor->updateUi(Scintilla::Update::VScroll);
		QVERIFY2(controller.isPreeditActive(), notices.isEmpty() ? "预编辑意外丢失"
			: qPrintable(notices.last().first().toString()));
		editor->send(SCI_SETSEL, 2, 2);
		// UI 通知可以延迟，候选点击也必须拒绝旧位置。
		auto *editorPopup = editor->findChild<svedit::CandidatePopup *>();
		QVERIFY(QMetaObject::invokeMethod(editorPopup, "candidateActivated", Qt::DirectConnection, Q_ARG(int, 0)));
		QVERIFY(!controller.isPreeditActive());
		QCOMPARE(editor->documentText(), QStringLiteral("abc\ndef\n"));
		QTest::keyClicks(editor, "fuwei");
		editor->send(SCI_ADDSELECTION, 4, 4);
		QVERIFY(QMetaObject::invokeMethod(editorPopup, "candidateActivated", Qt::DirectConnection, Q_ARG(int, 0)));
		QVERIFY(!controller.isPreeditActive());
		QCOMPARE(editor->documentText(), QStringLiteral("abc\ndef\n"));
	}

	void displayTogglesMapToScintilla() {
		EditorView view;
		view.setDocumentText(QStringLiteral("module a;\nendmodule\n"));

		view.setLineNumbersVisible(false);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 1)), 0);
		view.setLineNumbersVisible(true);
		QVERIFY(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 1)) > 0);

		view.setShowWhitespace(true);
		QCOMPARE(static_cast<int>(view.send(SCI_GETVIEWWS)), static_cast<int>(SCWS_VISIBLEALWAYS));
		view.setShowWhitespace(false);
		QCOMPARE(static_cast<int>(view.send(SCI_GETVIEWWS)), static_cast<int>(SCWS_INVISIBLE));

		view.setShowIndentGuides(false);
		QCOMPARE(static_cast<int>(view.send(SCI_GETINDENTATIONGUIDES)), static_cast<int>(SC_IV_NONE));
		view.setShowIndentGuides(true);
		QCOMPARE(static_cast<int>(view.send(SCI_GETINDENTATIONGUIDES)), static_cast<int>(SC_IV_REAL));

		view.setHighlightCurrentLine(false);
		QCOMPARE(static_cast<int>(view.send(SCI_GETCARETLINEVISIBLE)), 0);
		view.setHighlightCurrentLine(true);
		QCOMPARE(static_cast<int>(view.send(SCI_GETCARETLINEVISIBLE)), 1);
	}

	void toggleLineCommentRoundTrips() {
		EditorView view;
		const QString text = QStringLiteral("module demo;\nendmodule\n");
		view.setDocumentText(text);
		view.send(SCI_SETSEL, 0, static_cast<uptr_t>(text.toUtf8().size()));

		view.toggleLineComment();
		const QString commented = view.documentText();
		QVERIFY(commented.startsWith(QStringLiteral("// module")));
		QVERIFY(commented.contains(QStringLiteral("// endmodule")));

		view.send(SCI_SETSEL, 0, static_cast<uptr_t>(commented.toUtf8().size()));
		view.toggleLineComment();
		QCOMPARE(view.documentText(), text);
	}

	void yamlDiagnosticsRunAfterEditDebounce() {
		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("yaml"), &error), qPrintable(error));
		view.setDocumentText(QStringLiteral("a: 1\n\tb: 2\n"));
		QVERIFY(view.yamlIssues().isEmpty()); // 防抖期内尚未诊断
		QTest::qWait(700);
		QVERIFY(!view.yamlIssues().isEmpty());
		QCOMPARE(view.yamlIssues().first().line, 1);
		QVERIFY(view.yamlIssues().first().severity == svedit::yaml::Severity::Error);

		// 修正后诊断清零
		view.setDocumentText(QStringLiteral("a: 1\nb: 2\n"));
		QTest::qWait(700);
		QVERIFY(view.yamlIssues().isEmpty());

		// 切到非 YAML 语言时清理诊断状态
		view.setDocumentText(QStringLiteral("a: 1\n\tb: 2\n"));
		QTest::qWait(700);
		QVERIFY(!view.yamlIssues().isEmpty());
		QVERIFY2(view.setLanguage(QStringLiteral("plain"), &error), qPrintable(error));
		QVERIFY(view.yamlIssues().isEmpty());
	}

	void diagnosticIssuesMapSyntaxAndImplicitNets() {
		EditorView view;
		view.setFilePath(QStringLiteral("/tmp/top.sv"));
		view.setDocumentText(QStringLiteral(
			"module top;\n"
			"  child u_c (.a(not_declared));\n"
			"  initial begin\n"
			"    call(a];\n"
			"  end\n"
			"endmodule\n"));
		view.refreshPortHighlight();
		const QVector<svedit::issues::Issue> found = view.diagnosticIssues();
		bool implicit = false;
		bool mismatch = false;
		bool unclosed = false;
		for (const svedit::issues::Issue &issue : found) {
			if (issue.origin == QLatin1String("implicit")) {
				implicit = issue.message.contains(QStringLiteral("not_declared"))
					&& issue.severity == svedit::issues::Severity::Notice
					&& issue.line == 1;
			}
			if (issue.origin == QLatin1String("syntax")) {
				mismatch = mismatch || issue.message.contains(QStringLiteral("括号不匹配"));
				unclosed = unclosed || issue.message.contains(QStringLiteral("括号未闭合"));
			}
			QCOMPARE(issue.file, QStringLiteral("/tmp/top.sv"));
		}
		QVERIFY(implicit);
		QVERIFY(mismatch);
		QVERIFY(unclosed);

		EditorView stringView;
		stringView.setFilePath(QStringLiteral("/tmp/str.sv"));
		stringView.setDocumentText(QStringLiteral(
			"module s;\n"
			"  initial s = \"oops;\n"
			"endmodule\n"));
		stringView.refreshPortHighlight();
		bool unclosedString = false;
		for (const svedit::issues::Issue &issue : stringView.diagnosticIssues()) {
			if (issue.origin == QLatin1String("syntax")
				&& issue.message.contains(QStringLiteral("字符串字面量未闭合")))
				unclosedString = true;
		}
		QVERIFY(unclosedString);
	}

	// 编辑器内复制把「文件:行」交给剪贴板历史；插入历史条目是一步撤销。
	void clipboardCopyReportsSourceAndInsertIsUndoable() {
		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setFilePath(QStringLiteral("/tmp/copy.sv"));
		view.setDocumentText(QStringLiteral(
			"module m;\n"
			"  assign q = data;\n"
			"endmodule\n"));
		view.selectRange(1, 13, 4); // "data"
		QSignalSpy spy(&view, &EditorView::textCopied);
		QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
		QCOMPARE(spy.count(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("/tmp/copy.sv"));
		QCOMPARE(spy.at(0).at(1).toInt(), 1);
		QCOMPARE(spy.at(0).at(2).toString(), QStringLiteral("data"));

		view.selectRange(1, 2, 6); // "assign"
		QVERIFY(view.insertTextAtSelection(QStringLiteral("drive")));
		QCOMPARE(view.lineTextAt(1), QStringLiteral("  drive q = data;"));
		view.send(SCI_UNDO);
		QCOMPARE(view.lineTextAt(1), QStringLiteral("  assign q = data;"));
	}

	void diagnosticIssuesWarnNonAsciiInCodeOnly() {
		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setFilePath(QStringLiteral("/tmp/charset.sv"));
		view.setDocumentText(QString::fromUtf8(
			"module m(input logic b, output logic a);\n"
			"  // 注释里的中文不报\n"
			"  string s = \"字符串里的中文不报\";\n"
			"  assign 甲 = 乙;\n"
			"  assign ok = b; // svedit lint_off non-ascii\n"
			"  assign 丙 = b;\n"
			"endmodule\n"));
		view.refreshPortHighlight();
		QVector<svedit::issues::Issue> found;
		for (const svedit::issues::Issue &issue : view.diagnosticIssues()) {
			if (issue.origin == QLatin1String("charset"))
				found.append(issue);
		}
		QCOMPARE(found.size(), 1);
		QCOMPARE(found.first().file, QStringLiteral("/tmp/charset.sv"));
		QCOMPARE(found.first().line, 3);
		QCOMPARE(found.first().column, 9);
		QCOMPARE(found.first().severity, svedit::issues::Severity::Warning);
		QCOMPARE(found.first().code, QStringLiteral("charset.non-ascii"));
		// 与内置 Lint 的 non-ascii 规则同一文案，Lint 合并时才能去重。
		QVERIFY(found.first().message.startsWith(QStringLiteral("代码行包含 2 处非英文字符")));
		QVERIFY(found.first().message.contains(QStringLiteral("甲")));
		QVERIFY(found.first().message.endsWith(QStringLiteral("（non-ascii）")));
		QVERIFY(view.diagnosticOrigins().contains(QStringLiteral("charset")));

		// 注释/字符串不算；恢复指令之后重新报警。
		view.setDocumentText(QString::fromUtf8(
			"module m(input logic b, output logic a);\n"
			"  // 中文注释\n"
			"  localparam W＝8;\n"
			"endmodule\n"));
		view.refreshPortHighlight();
		found.clear();
		for (const svedit::issues::Issue &issue : view.diagnosticIssues()) {
			if (issue.origin == QLatin1String("charset"))
				found.append(issue);
		}
		QCOMPARE(found.size(), 1);
		QCOMPARE(found.first().line, 2);
		QCOMPARE(found.first().column, 14);
		QVERIFY(found.first().message.contains(QStringLiteral("U+FF1D")));
	}

	// 任务标签：注释开头的 FIXME/TODO/INFO 加粗正体、按优先级取语义色；
	// 正文里提到的标签不改色；块注释续行也算；1 秒后不被词法重扫覆盖。
	void taskTagsUseBoldUprightPriorityStyles() {
		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setTaskTags(svedit::defaultTaskTags());
		view.setDocumentText(QString::fromUtf8(
			"module m;\n"
			"  // FIXME: high\n"
			"  // TODO: medium\n"
			"  // INFO: low\n"
			"  // prose TODO stays comment\n"
			"  /*\n"
			"   * TODO: block\n"
			"   */\n"
			"endmodule\n"));
		view.refreshPortHighlight();
		const QByteArray bytes = view.documentText().toUtf8();
		const int high = bytes.indexOf("FIXME");
		const int medium = bytes.indexOf("TODO");
		const int low = bytes.indexOf("INFO");
		const int prose = bytes.indexOf("prose TODO") + 6;
		const int block = bytes.lastIndexOf("TODO");
		QVERIFY(high >= 0 && medium >= 0 && low >= 0 && prose >= 0 && block > medium);
		QCOMPARE(static_cast<int>(view.send(SCI_GETSTYLEAT, high)), 101);
		QCOMPARE(static_cast<int>(view.send(SCI_GETSTYLEAT, medium)), 102);
		QCOMPARE(static_cast<int>(view.send(SCI_GETSTYLEAT, low)), 103);
		QVERIFY(static_cast<int>(view.send(SCI_GETSTYLEAT, prose)) != 101);
		QVERIFY(static_cast<int>(view.send(SCI_GETSTYLEAT, prose)) != 102);
		QVERIFY(static_cast<int>(view.send(SCI_GETSTYLEAT, prose)) != 103);
		QCOMPARE(static_cast<int>(view.send(SCI_GETSTYLEAT, block)), 102);

		// 三个标签样式：加粗、正体、前景取当前主题的档位色。
		const svedit::EditorThemeColors colors =
			svedit::themeById(svedit::AppSettings().theme).editor;
		const auto colourOf = [](const QColor &c) {
			return (static_cast<long>(c.blue()) << 16) | (static_cast<long>(c.green()) << 8)
				| static_cast<long>(c.red());
		};
		for (int style : {101, 102, 103}) {
			QCOMPARE(static_cast<int>(view.send(SCI_STYLEGETBOLD, style)), 1);
			QCOMPARE(static_cast<int>(view.send(SCI_STYLEGETITALIC, style)), 0);
		}
		QCOMPARE(static_cast<long>(view.send(SCI_STYLEGETFORE, 101)),
			colourOf(colors.semanticError));
		QCOMPARE(static_cast<long>(view.send(SCI_STYLEGETFORE, 102)),
			colourOf(colors.semanticWarning));
		QCOMPARE(static_cast<long>(view.send(SCI_STYLEGETFORE, 103)),
			colourOf(colors.semanticNotice));

		// 回归：词法器的「已着色到」被上色倒退后必须恢复，否则末行重扫会盖掉标签样式。
		QTest::qWait(400);
		QCOMPARE(static_cast<int>(view.send(SCI_GETSTYLEAT, block)), 102);

		// 自定义标签按设置的优先级套同一套样式。
		QVector<svedit::TaskTag> tags = svedit::defaultTaskTags();
		tags.append({QStringLiteral("REVIEW"), svedit::TaskPriority::High});
		view.setTaskTags(tags);
		view.setDocumentText(QString::fromUtf8("module m;\n  // REVIEW: check\nendmodule\n"));
		view.refreshPortHighlight();
		const int review = view.documentText().toUtf8().indexOf("REVIEW");
		QVERIFY(review >= 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETSTYLEAT, review)), 101);
	}

	// 实时诊断与内置 Lint 的同名规则必须逐字相同：runBuiltinLint 按
	// 「文件/行/列/档位/消息」去重，文案或字节列差一点就会变成同一行两条。
	void charsetIssueMatchesBuiltinLintForDedup() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("charset.sv"));
		const QByteArray content = QString::fromUtf8(
			"module m(input logic b, output logic a);\n"
			"  assign 甲 = 乙;\n"
			"endmodule\n").toUtf8();
		QFile file(path);
		QVERIFY(file.open(QIODevice::WriteOnly));
		QCOMPARE(file.write(content), qint64(content.size()));
		file.close();

		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setFilePath(path);
		view.setDocumentText(QString::fromUtf8(content));
		view.refreshPortHighlight();
		svedit::issues::Issue live;
		bool sawLive = false;
		for (const svedit::issues::Issue &issue : view.diagnosticIssues()) {
			if (issue.origin == QLatin1String("charset")) {
				live = issue;
				sawLive = true;
			}
		}
		QVERIFY(sawLive);
		QCOMPARE(live.file, QFileInfo(path).absoluteFilePath());
		const QVector<svedit::issues::Issue> builtin = svedit::lint::scanBuiltinRules({path});
		bool matched = false;
		for (const svedit::issues::Issue &issue : builtin) {
			if (!issue.message.endsWith(QStringLiteral("（non-ascii）")))
				continue;
			matched = true;
			QCOMPARE(issue.line, live.line);
			QCOMPARE(issue.column, live.column);
			QCOMPARE(static_cast<int>(issue.severity), static_cast<int>(live.severity));
			QCOMPARE(issue.message, live.message);
		}
		QVERIFY(matched);
	}

	void hdlAndPreprocessDiagnosticsPublishAndClear() {
		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setFilePath(QStringLiteral("/tmp/live.sv"));
		view.setDocumentText(QString::fromUtf8(
			"// 中文注释\r\n  module broken;\r\n"));
		QElapsedTimer elapsed;
		elapsed.start();
		bool sawStructure = false;
		while (!sawStructure && elapsed.elapsed() < 700) {
			QTest::qWait(10);
			for (const svedit::issues::Issue &issue : view.diagnosticIssues()) {
				if (issue.origin != QLatin1String("hdl"))
					continue;
				if (issue.code == QLatin1String("hdl.unclosed-unit")) {
					sawStructure = true;
					QCOMPARE(issue.file, QStringLiteral("/tmp/live.sv"));
					QCOMPARE(issue.line, 1);
					QCOMPARE(issue.column, 2);
					QCOMPARE(issue.severity, svedit::issues::Severity::Error);
				}
			}
		}
		QVERIFY2(sawStructure && elapsed.elapsed() >= 450 && elapsed.elapsed() < 600,
			"结构诊断应在最后一次文本变化约 500ms 后发布，而不是解析完成后再等 500ms");
		QVERIFY(view.diagnosticOrigins().contains(QStringLiteral("hdl")));
		QVERIFY(view.diagnosticOrigins().contains(QStringLiteral("preprocess")));

		// 补齐 endmodule 后，停笔发布的新结果必须清掉旧结构问题。
		view.setDocumentText(QStringLiteral("module broken;\nendmodule\n"));
		QTest::qWait(750);
		for (const svedit::issues::Issue &issue : view.diagnosticIssues())
			QVERIFY(issue.origin != QLatin1String("hdl"));

		svedit::hdl::PreprocessDiagnostic root;
		root.file = QStringLiteral("/tmp/live.sv");
		root.line = 3;
		root.column = 4;
		root.code = QStringLiteral("preprocess.orphan-else");
		root.message = QStringLiteral("`else 没有匹配的 `ifdef");
		svedit::hdl::PreprocessDiagnostic child = root;
		child.file = QStringLiteral("/tmp/defs.svh");
		child.line = 8;
		child.column = 0;
		child.code = QStringLiteral("preprocess.unclosed-ifdef");
		child.message = QStringLiteral("`ifdef USE_X 未闭合");
		view.setPreprocessDiagnostics({root, child, child});
		const QVector<svedit::issues::Issue> pre = view.diagnosticIssues();
		QCOMPARE(pre.size(), 2);
		QCOMPARE(pre.at(0).file, root.file);
		QCOMPARE(pre.at(0).line, 3);
		QCOMPARE(pre.at(0).column, 4);
		QCOMPARE(pre.at(0).code, root.code);
		QCOMPARE(pre.at(1).file, child.file);
		QCOMPARE(pre.at(1).line, 8);
		for (const svedit::issues::Issue &issue : pre)
			QCOMPARE(issue.origin, QStringLiteral("preprocess"));

		// 文本一变化就清空旧预处理结果，不能等到下一次预处理才消失。
		view.setDocumentText(QStringLiteral("module broken;\nendmodule\n"));
		for (const svedit::issues::Issue &issue : view.diagnosticIssues())
			QVERIFY(issue.origin != QLatin1String("preprocess"));
		view.setPreprocessDiagnostics({root});
		QVERIFY2(view.setLanguage(QStringLiteral("plain"), &error), qPrintable(error));
		for (const svedit::issues::Issue &issue : view.diagnosticIssues()) {
			QVERIFY(issue.origin != QLatin1String("hdl"));
			QVERIFY(issue.origin != QLatin1String("preprocess"));
		}
	}

	void structureIssueTimerStopsWhenAnalysisTextIsUnchanged() {
		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("systemverilog"), &error), qPrintable(error));
		view.setFilePath(QStringLiteral("/tmp/live.sv"));
		const QString analysis = QStringLiteral("module broken;\nendmodule\n");
		view.setAnalysisText(analysis);
		QTest::qWait(650);

		QTimer *structureTimer = nullptr;
		for (QTimer *timer : view.findChildren<QTimer *>()) {
			if (timer->interval() == 500 && timer->isSingleShot())
				structureTimer = timer;
		}
		QVERIFY(structureTimer != nullptr);

		// 模拟只改未启用分支：MainWindow 推送的影子文本不变。停掉端口语义定时器，
		// 确认结构诊断定时器不会因为 pending revision 对不上而永久空转。
		view.setDocumentText(QStringLiteral(
			"`ifdef X\nmodule broken;\n`else\nendmodule\n`endif\n"));
		for (QTimer *timer : view.findChildren<QTimer *>()) {
			if (timer->interval() == 120)
				timer->stop();
		}
		view.setAnalysisText(analysis);
		QTest::qWait(650);
		QVERIFY(!structureTimer->isActive());
	}

	void diagnosticIssuesMapYamlAndUndefinedEnvironment() {
		EditorView yamlView;
		QString error;
		QVERIFY2(yamlView.setLanguage(QStringLiteral("yaml"), &error), qPrintable(error));
		yamlView.setFilePath(QStringLiteral("/tmp/a.yaml"));
		yamlView.setDocumentText(QStringLiteral("a: 1\n\tb: 2\n"));
		QTest::qWait(700);
		bool yamlMapped = false;
		for (const svedit::issues::Issue &issue : yamlView.diagnosticIssues()) {
			if (issue.origin == QLatin1String("yaml")
				&& issue.severity == svedit::issues::Severity::Error && issue.line == 1)
				yamlMapped = true;
		}
		QVERIFY(yamlMapped);

		EditorView fileListView;
		QVERIFY(fileListView.setLanguage(QStringLiteral("filelist")));
		fileListView.setFilePath(QStringLiteral("/tmp/files.f"));
		fileListView.setDocumentText(
			QStringLiteral("$SVEDIT_TEST_UNDEFINED_42/x.v\n"));
		QTest::qWait(250);
		bool envMapped = false;
		for (const svedit::issues::Issue &issue : fileListView.diagnosticIssues()) {
			if (issue.origin == QLatin1String("env")
				&& issue.message.contains(QStringLiteral("SVEDIT_TEST_UNDEFINED_42"))
				&& issue.line == 0)
				envMapped = true;
		}
		QVERIFY(envMapped);
	}

	void yamlFormatterFixesTabIndentationViaFormatDocument() {
		EditorView view;
		QString error;
		QVERIFY2(view.setLanguage(QStringLiteral("yaml"), &error), qPrintable(error));
		view.setDocumentText(QStringLiteral("a:\n\tb: 1\n"));
		view.formatDocument();
		QCOMPARE(view.documentText(), QStringLiteral("a:\n  b: 1\n"));
	}

	void gvimVisualBlockEdits() {
		EditorView view;
		const auto original = QStringLiteral("ab中文\ncd34\nef56");
		view.setDocumentText(original);
		view.setGvimEnabled(true);
		auto block = [&] { QTest::keyClick(&view, Qt::Key_V, Qt::ControlModifier); };
		QTest::keyClicks(&view, "l");
		block();
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::VisualBlock);
		QTest::keyClicks(&view, "2jl");
		QCOMPARE(int(view.send(SCI_GETSELECTIONS)), 3);
		QVERIFY(view.gvimInfoText().endsWith("3,3"));
		QTest::keyClicks(&view, "d");
		QCOMPARE(view.documentText(), QStringLiteral("a文\nc4\ne6"));
		QTest::keyClicks(&view, "P");
		QCOMPARE(view.documentText(), original);
		QTest::keyClicks(&view, "gg0");
		block();
		QTest::keyClicks(&view, "2jI// ");
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.documentText(), QStringLiteral("// ab中文\n// cd34\n// ef56"));
		QCOMPARE(view.send(SCI_GETSELECTIONS), 1);
		QTest::keyClicks(&view, "u");
		QCOMPARE(view.documentText(), original);
		QTest::keyClicks(&view, "G0");
		block();
		QTest::keyClicks(&view, "2klc");
		QVERIFY(view.insertCommittedText(QStringLiteral("输入")));
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.documentText(), QStringLiteral("输入中文\n输入34\n输入56"));
		QTest::keyClicks(&view, "u");
		QCOMPARE(view.documentText(), original);
	}

	void gvimBlockColumnsAndReadOnly() {
		EditorView view;
		view.send(SCI_SETTABWIDTH, 4);
		const QString original = QStringLiteral("abcd\n\tfoo\nx\n\n1234");
		view.setDocumentText(original);
		view.setGvimEnabled(true);
		auto block = [&] {
			QTest::keyClicks(&view, "gg02l");
			QTest::keyClick(&view, Qt::Key_V, Qt::ControlModifier);
			QTest::keyClicks(&view, "4j");
		};
		block();
		QTest::keyClicks(&view, "d");
		QCOMPARE(view.documentText(), QStringLiteral("abd\n   foo\nx\n\n124"));
		QTest::keyClicks(&view, "u");
		QCOMPARE(view.documentText(), original);
		block();
		QTest::keyClicks(&view, "A!");
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.documentText(), QStringLiteral("abc!d\n   ! foo\nx  !\n   !\n123!4"));
		QTest::keyClicks(&view, "u");
		block();
		QTest::keyClicks(&view, "$A;");
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.documentText(), QStringLiteral("abcd;\n\tfoo;\nx;\n;\n1234;"));
		QTest::keyClicks(&view, "u");
		view.send(SCI_SETREADONLY, 1);
		block();
		QTest::keyClicks(&view, "d");
		QVERIFY(view.gvimDetailText().contains("E45"));
		QTest::keyClick(&view, Qt::Key_Escape);
		block();
		QTest::keyClicks(&view, "y");
		QCOMPARE(view.documentText(), original);
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Normal);
	}

	void gvimVisualRangesAndRegisters() {
		EditorView view;
		view.setDocumentText(QStringLiteral("中文abc\n中文def\n中文ghi"));
		view.setGvimEnabled(true);
		QTest::keyClicks(&view, "vl");
		QCOMPARE(view.selectedText(), QStringLiteral("中文"));
		QTest::keyClicks(&view, "\"ay");
		QTest::keyClicks(&view, "Vjd");
		QCOMPARE(view.documentText(), QStringLiteral("中文ghi"));
		QTest::keyClicks(&view, "\"aP");
		QCOMPARE(view.documentText(), QStringLiteral("中文中文ghi"));
		QTest::keyClicks(&view, "uuggVj:s/./X/");
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.documentText(), QStringLiteral("X文abc\nX文def\n中文ghi"));
		QTest::keyClicks(&view, ":2,3d");
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.documentText(), QStringLiteral("X文abc"));
	}

	void gvimWordsAndChanges() {
		EditorView view;
		view.setDocumentText(QStringLiteral("sig_a[0] foo 中文\nsig_b[1] bar"));
		view.setGvimEnabled(true);
		QTest::keyClicks(&view, "w");
		QCOMPARE(view.currentColumn(), 5);
		QTest::keyClicks(&view, "%");
		QCOMPARE(view.currentColumn(), 7);
		QTest::keyClicks(&view, "B");
		QCOMPARE(view.currentColumn(), 0);
		QTest::keyClicks(&view, "WE");
		QCOMPARE(view.currentColumn(), 11);
		QTest::keyClicks(&view, "bciwport");
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.documentText(), QStringLiteral("sig_a[0] port 中文\nsig_b[1] bar"));
		QTest::keyClicks(&view, "j.");
		QCOMPARE(view.documentText(), QStringLiteral("sig_a[0] port 中文\nsig_b[1] port"));
		QTest::keyClicks(&view, "u");
		QCOMPARE(view.documentText(), QStringLiteral("sig_a[0] port 中文\nsig_b[1] bar"));
		QTest::keyClicks(&view, "ggd2W");
		QCOMPARE(view.documentText(), QStringLiteral("中文\nsig_b[1] bar"));
		QTest::keyClicks(&view, "rX");
		QCOMPARE(view.documentText(), QStringLiteral("X文\nsig_b[1] bar"));
		QTest::keyClicks(&view, "lCdone");
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.documentText(), QStringLiteral("Xdone\nsig_b[1] bar"));
	}

	void gvimFindMarksMacrosAndFolds() {
		EditorView view;
		view.setDocumentText(QStringLiteral("a,b,c\n  def\nghi"));
		view.setGvimEnabled(true);
		QTest::keyClicks(&view, "f,;");
		QCOMPARE(view.currentColumn(), 3);
		QTest::keyClicks(&view, ",");
		QCOMPARE(view.currentColumn(), 1);
		QTest::keyClicks(&view, "tc");
		QCOMPARE(view.currentColumn(), 3);
		QTest::keyClicks(&view, "Fa");
		QCOMPARE(view.currentColumn(), 0);
		QTest::keyClicks(&view, "j$ma");
		QTest::keyClicks(&view, "ggI//");
		QTest::keyClick(&view, Qt::Key_Escape);
		QTest::keyClicks(&view, "'a");
		QCOMPARE(view.currentColumn(), 2);
		QTest::keyClicks(&view, "\x60" "a");
		QCOMPARE(view.currentColumn(), 4);
		QTest::keyClicks(&view, "ggqa0I>");
		QTest::keyClick(&view, Qt::Key_Escape);
		QTest::keyClicks(&view, "jq@a@@");
		QCOMPARE(view.documentText(), QStringLiteral(">//a,b,c\n  >def\n>ghi"));
		view.send(SCI_SETFOLDLEVEL, 0, SC_FOLDLEVELBASE | SC_FOLDLEVELHEADERFLAG);
		view.send(SCI_SETFOLDLEVEL, 1, SC_FOLDLEVELBASE + 1);
		QTest::keyClicks(&view, "ggzc");
		QVERIFY(!view.send(SCI_GETLINEVISIBLE, 1));
		QTest::keyClicks(&view, "zo");
		QVERIFY(view.send(SCI_GETLINEVISIBLE, 1));
	}

	void gvimOperatorsAndAnchoredSubstitution() {
		EditorView view;
		view.setDocumentText(QStringLiteral("one two 中文\nthree four\nfive"));
		view.setGvimEnabled(true);
		QTest::keyClicks(&view, "dw");
		QCOMPARE(view.documentText(), QStringLiteral("two 中文\nthree four\nfive"));
		QTest::keyClicks(&view, "yw$p");
		QCOMPARE(view.documentText(), QStringLiteral("two 中文two \nthree four\nfive"));
		QTest::keyClicks(&view, "0wd$");
		QCOMPARE(view.documentText(), QStringLiteral("two \nthree four\nfive"));
		QTest::keyClicks(&view, "0sT");
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.documentText(), QStringLiteral("Two \nthree four\nfive"));
		QTest::keyClicks(&view, "Vj:s/^/# /");
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.documentText(), QStringLiteral("# Two \n# three four\nfive"));
		QTest::keyClicks(&view, "u");
		QCOMPARE(view.documentText(), QStringLiteral("Two \nthree four\nfive"));
		QTest::keyClicks(&view, "gg0>>");
		QVERIFY(view.documentText().startsWith(" ") || view.documentText().startsWith("\t"));
		QTest::keyClicks(&view, "<<");
		QCOMPARE(view.documentText(), QStringLiteral("Two \nthree four\nfive"));
	}

	void gvimUnicodeDelete() {
		EditorView view;
		view.setDocumentText(QStringLiteral("a中文😀b\n下一行"));
		view.setGvimEnabled(true);
		QTest::keyClicks(&view, "lx");
		QCOMPARE(view.documentText(), QStringLiteral("a文😀b\n下一行"));
		QTest::keyClicks(&view, "2x");
		QCOMPARE(view.documentText(), QStringLiteral("ab\n下一行"));
		QTest::keyClicks(&view, "5x");
		QCOMPARE(view.documentText(), QStringLiteral("a\n下一行"));
		QTest::keyClicks(&view, "uuu");
		QCOMPARE(view.documentText(), QStringLiteral("a中文😀b\n下一行"));
	}

	void gvimNormalPageViewport() {
		EditorView view;
		view.resize(640, 380);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		const auto text = QStringLiteral("wire clk;\n").repeated(500);
		view.setDocumentText(text);
		view.setGvimEnabled(true);
		view.setCaretPosition(0, 0);
		const int lines = int(view.send(SCI_LINESONSCREEN));
		QVERIFY(lines > 4);
		QTest::keyClick(&view, Qt::Key_D, Qt::ControlModifier);
		QCOMPARE(view.currentLine(), lines / 2);
		QCOMPARE(int(view.send(SCI_GETFIRSTVISIBLELINE)), lines / 2);
		QTest::keyClick(&view, Qt::Key_U, Qt::ControlModifier);
		QCOMPARE(int(view.send(SCI_GETFIRSTVISIBLELINE)), 0);
		QTest::keyClick(&view, Qt::Key_PageDown);
		QVERIFY(view.send(SCI_GETFIRSTVISIBLELINE) > 0);
		QTest::keyClick(&view, Qt::Key_PageUp);
		QCOMPARE(int(view.send(SCI_GETFIRSTVISIBLELINE)), 0);
		QTest::keyClicks(&view, "3");
		QTest::keyClick(&view, Qt::Key_Down);
		QCOMPARE(view.currentLine(), 3);
		QCOMPARE(view.documentText(), text);
	}

	void gvimNormalOperatorsAndMotions() {
		EditorView view;
		view.resize(420, 320);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setDocumentText(QStringLiteral("one\ntwo\nthree\n"));
		view.setGvimEnabled(true);
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Normal);
		QCOMPARE(view.gvimModeLabel(), QStringLiteral("-- NORMAL --"));

		view.gotoLine(1);
		QTest::keyClicks(&view, QStringLiteral("dd"));
		QCOMPARE(view.documentText(), QStringLiteral("one\nthree\n"));
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), QStringLiteral("one\ntwo\nthree\n"));

		view.gotoLine(0);
		QTest::keyClicks(&view, QStringLiteral("yy"));
		QTest::keyClicks(&view, QStringLiteral("p"));
		QCOMPARE(view.documentText(), QStringLiteral("one\none\ntwo\nthree\n"));

		view.gotoLine(1);
		QTest::keyClicks(&view, QStringLiteral("gg"));
		QCOMPARE(view.currentLine(), 0);
		QTest::keyClicks(&view, QStringLiteral("G"));
		QCOMPARE(view.currentLine(), view.lineCount() - 1);

		view.setDocumentText(QStringLiteral("alpha beta gamma\n  foo  \n"));
		view.setGvimEnabled(true);
		view.setCaretPosition(0, 11);
		QTest::keyClicks(&view, QStringLiteral("ge"));
		QCOMPARE(view.currentLine(), 0);
		QCOMPARE(view.currentColumn(), 9);
		QTest::keyClicks(&view, QStringLiteral("g_"));
		QCOMPARE(view.currentLine(), 0);
		view.gotoLine(1);
		QTest::keyClicks(&view, QStringLiteral("g_"));
		QCOMPARE(view.currentColumn(), 4);
		view.gotoLine(0);
		QTest::keyClicks(&view, QStringLiteral("gj"));
		QCOMPARE(view.currentLine(), 1);
		QTest::keyClicks(&view, QStringLiteral("gk"));
		QCOMPARE(view.currentLine(), 0);
	}

	void gvimInsertCommandSearchAndSubstitute() {
		EditorView view;
		view.resize(420, 320);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setDocumentText(QStringLiteral("alpha\nbeta\n"));
		view.setGvimEnabled(true);

		QTest::keyClicks(&view, QStringLiteral("i"));
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Insert);
		QCOMPARE(view.gvimModeLabel(), QStringLiteral("-- INSERT --"));
		QTest::keyClicks(&view, QStringLiteral("X"));
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Normal);
		QVERIFY(view.documentText().startsWith(QStringLiteral("Xalpha\nbeta\n")));

		QTest::keyClicks(&view, QStringLiteral(":s/alpha/ALPHA/"));
		QTest::keyClick(&view, Qt::Key_Return);
		QVERIFY(view.documentText().contains(QStringLiteral("XALPHA")));
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Normal);

		QTest::keyClicks(&view, QStringLiteral("/beta"));
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::CommandLine);
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.selectedText(), QStringLiteral("beta"));

		QTest::keyClicks(&view, QStringLiteral(":a"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Insert);
		QTest::keyClicks(&view, QStringLiteral("new"));
		QTest::keyClick(&view, Qt::Key_Escape);
		QVERIFY(view.documentText().contains(QStringLiteral("new")));
	}

	void gvimNormalModeUsesBlockCaret() {
		EditorView view;
		view.resize(420, 320);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setDocumentText(QStringLiteral("alpha\nbeta\n"));
		const auto caretStyle = [&view] {
			return static_cast<int>(view.send(SCI_GETCARETSTYLE));
		};
		QCOMPARE(caretStyle(), int(CARETSTYLE_LINE));

		view.setGvimEnabled(true);
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Normal);
		QCOMPARE(caretStyle(), int(CARETSTYLE_BLOCK));

		QTest::keyClicks(&view, QStringLiteral("i"));
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Insert);
		QCOMPARE(caretStyle(), int(CARETSTYLE_LINE));
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(caretStyle(), int(CARETSTYLE_BLOCK));

		QTest::keyClicks(&view, QStringLiteral(":"));
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::CommandLine);
		QCOMPARE(caretStyle(), int(CARETSTYLE_LINE));
		QTest::keyClick(&view, Qt::Key_Escape);
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Normal);
		QCOMPARE(caretStyle(), int(CARETSTYLE_BLOCK));

		QTest::keyClicks(&view, QStringLiteral("o"));
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Insert);
		QCOMPARE(caretStyle(), int(CARETSTYLE_LINE));
		QTest::keyClick(&view, Qt::Key_Escape);

		view.setGvimEnabled(false);
		QCOMPARE(caretStyle(), int(CARETSTYLE_LINE));
	}

	void gvimCommandLineFileAndSearchCommands() {
		EditorView view;
		QSignalSpy spy(&view, &EditorView::gvimFileCommandRequested);
		view.setDocumentText(QStringLiteral("alpha\nbeta\ngamma\n"));
		view.setGvimEnabled(true);
		QTest::keyClicks(&view, QStringLiteral(":w"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(spy.size(), 1);
		QCOMPARE(spy.at(0).at(0).toString(), QStringLiteral("w"));
		QCOMPARE(view.gvimMode(), EditorView::GvimMode::Normal);

		QTest::keyClicks(&view, QStringLiteral(":%s/a/A/g"));
		QTest::keyClick(&view, Qt::Key_Return);
		QVERIFY(!view.documentText().contains(QLatin1Char('a')));
		QVERIFY(view.documentText().contains(QStringLiteral("gAmmA")));

		QTest::keyClicks(&view, QStringLiteral(":1"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.currentLine(), 0);
		const int beforeDelete = view.lineCount();
		QTest::keyClicks(&view, QStringLiteral(":d"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.lineCount(), beforeDelete - 1);
	}

	void gvimStarWholeWord() {
		EditorView view;
		view.setDocumentText(QStringLiteral("sig_a sig_ab 中文 sig_a sig_a"));
		view.setGvimEnabled(true);
		view.gotoLine(0);
		QTest::keyClicks(&view, "*");
		QCOMPARE(view.selectedText(), QStringLiteral("sig_a"));
		QCOMPARE(view.gvimDetailText(), QStringLiteral("匹配 3 处"));
		const int second = QStringLiteral("sig_a sig_ab 中文 ").toUtf8().size();
		QCOMPARE(int(view.send(SCI_GETSELECTIONSTART)), second);
		QTest::keyClicks(&view, "n");
		QCOMPARE(int(view.send(SCI_GETSELECTIONSTART)), second + 6);
		QTest::keyClicks(&view, "N");
		QCOMPARE(int(view.send(SCI_GETSELECTIONSTART)), second);
	}

	void gvimSearchAndSubstituteUseRegularExpressions() {
		EditorView view;
		view.resize(420, 320);
		view.show();
		QVERIFY(QTest::qWaitForWindowExposed(&view));
		view.setDocumentText(QStringLiteral("sig_a = v_1;\nsig_b = v_22;\n"));
		view.setGvimEnabled(true);
		view.gotoLine(0);

		QTest::keyClicks(&view, QStringLiteral("/v_\\d+"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.selectedText(), QStringLiteral("v_1"));
		QVERIFY2(view.gvimDetailText().contains(QStringLiteral("匹配 2 处")),
			qPrintable(view.gvimDetailText()));
		QTest::keyClicks(&view, QStringLiteral("n"));
		QCOMPARE(view.selectedText(), QStringLiteral("v_22"));

		QTest::keyClicks(&view, QStringLiteral(":%s/v_(\\d+)/x_\\1/g"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.documentText(), QStringLiteral("sig_a = x_1;\nsig_b = x_22;\n"));
		QCOMPARE(view.gvimDetailText(), QStringLiteral("替换 2 处"));

		// 转义分隔符仍能作为字面量 /；空模式复用上一次搜索
		const QString text = QStringLiteral("a/b a/b\n");
		view.setDocumentText(text);
		QTest::keyClicks(&view, QStringLiteral("/a\\/b"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.selectedText(), QStringLiteral("a/b"));
		const int secondMatch = text.indexOf(QStringLiteral("a/b"), 1);
		QVERIFY2(view.send(SCI_INDICATORVALUEAT, 36, toBytePosition(text, secondMatch)) != 0,
			"所有命中都应带搜索高亮");

		QTest::keyClicks(&view, QStringLiteral(":s//c/"));
		QTest::keyClick(&view, Qt::Key_Return);
		QCOMPARE(view.documentText(), QStringLiteral("c a/b\n"));

		QTest::keyClicks(&view, QStringLiteral(":noh"));
		QTest::keyClick(&view, Qt::Key_Return);
		QVERIFY(view.gvimDetailText().contains(QStringLiteral("已清除")));
		QCOMPARE(view.send(SCI_INDICATORVALUEAT, 36, toBytePosition(text, secondMatch)),
			static_cast<sptr_t>(0));
	}


	void semanticNameColorsUseIndependentIndicators() {
		EditorView view;
		const QString text = QStringLiteral(
			"class base_c;\n"
			"endclass\n"
			"class my_test extends base_c;\n"
			"    my_env i_env;\n"
			"    virtual function void f(uvm_phase phase);\n"
			"        UVM_DEFAULT;\n"
			"        f(phase);\n"
			"        $display(\"hi\");\n"
			"        $sscanf(\"a=1\", \"a=%d\", i_env);\n"
			"    endfunction\n"
			"endclass\n");
		view.setDocumentText(text);
		auto indicatorAt = [&](const QString &needle, int indicator) -> sptr_t {
			const int index = text.indexOf(needle);
			if (index < 0)
				return -1;
			return view.send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(toBytePosition(text, index)));
		};
		// 10 类实例 / 11 UVM 基类 / 12 用户类名 / 13 UVM 常量（与 EditorView 内常数一致）。
		QVERIFY(indicatorAt(QStringLiteral("base_c"), 12) != 0);
		QVERIFY(indicatorAt(QStringLiteral("my_test"), 12) != 0);
		QVERIFY(indicatorAt(QStringLiteral("my_env"), 12) != 0);
		QVERIFY(indicatorAt(QStringLiteral("i_env"), 10) != 0);
		QVERIFY(indicatorAt(QStringLiteral("uvm_phase"), 11) != 0);
		QVERIFY(indicatorAt(QStringLiteral("UVM_DEFAULT"), 13) != 0);
		// 9 例程名：声明与调用处同色，系统任务也归入这一类。
		QVERIFY(indicatorAt(QStringLiteral("f(uvm_phase"), 9) != 0);
		QVERIFY(indicatorAt(QStringLiteral("$display"), 9) != 0);
		QVERIFY(indicatorAt(QStringLiteral("$sscanf"), 9) != 0);
		QVERIFY(indicatorAt(QStringLiteral("f(phase)"), 9) != 0);
		// 角色互不串色
		QCOMPARE(indicatorAt(QStringLiteral("i_env"), 12), static_cast<sptr_t>(0));
		QCOMPARE(indicatorAt(QStringLiteral("base_c"), 10), static_cast<sptr_t>(0));
		QCOMPARE(indicatorAt(QStringLiteral("uvm_phase"), 12), static_cast<sptr_t>(0));
		QCOMPARE(indicatorAt(QStringLiteral("i_env"), 9), static_cast<sptr_t>(0));
		QCOMPARE(indicatorAt(QStringLiteral("base_c"), 9), static_cast<sptr_t>(0));
	}

	void inactiveSelectionBackgroundFollowsTheme() {
		EditorView view;
		const svedit::EditorThemeColors colors = svedit::themeById(QStringLiteral("sepia")).editor;
		view.setTheme(colors);
		const auto element = [&](int id) {
			// send() 返回 sptr_t；颜色最高字节为 0xff 时会是负数，先截到 32 位。
			return static_cast<qulonglong>(view.send(SCI_GETELEMENTCOLOUR, id, 0))
				& 0xffffffffULL;
		};
		const QColor mixed((colors.selection.red() + colors.background.red()) / 2,
			(colors.selection.green() + colors.background.green()) / 2,
			(colors.selection.blue() + colors.background.blue()) / 2);
		const qulonglong expected = (static_cast<qulonglong>(0xffU) << 24)
			| (static_cast<qulonglong>(mixed.blue()) << 16)
			| (static_cast<qulonglong>(mixed.green()) << 8) | mixed.red();
		// 失焦选区不能退回 Scintilla 的不透明灰 #808080（查找命中整行时文字会被压灰）。
		QCOMPARE(element(SC_ELEMENT_SELECTION_INACTIVE_BACK), expected);
		QCOMPARE(element(SC_ELEMENT_SELECTION_INACTIVE_ADDITIONAL_BACK), expected);
		QVERIFY((expected & 0xffffffULL)
			!= (static_cast<qulonglong>(0x808080)));
		// 活动选区仍是主题原色。
		const qulonglong active = element(SC_ELEMENT_SELECTION_BACK) & 0xffffffULL;
		QCOMPARE(active, static_cast<qulonglong>(colors.selection.red())
			| (static_cast<qulonglong>(colors.selection.green()) << 8)
			| (static_cast<qulonglong>(colors.selection.blue()) << 16));
	}

	void hoverCommentsUseAboveLineAndTrailingSegments() {
		EditorView view;
		const QString text = QStringLiteral(
			"// above: ppcnt\n"
			"output [143:0] SOC_VCP_PPCNT_MB, // MB frame-level performance counter\n"
			"wire y; /* inline */ // tail\n"
			"/* block start\n"
			" * middle\n"
			" */\n"
			"input a;\n"
			"wire z; /* open block\n"
			" * still\n"
			" */\n"
			"wire s = \"// not comment\"; // real\n");
		view.setDocumentText(text);
		QCOMPARE(view.commentLineAbove(1), QStringLiteral("// above: ppcnt"));
		QCOMPARE(view.commentLineAbove(2), QString());
		QCOMPARE(view.commentLineAbove(6), QStringLiteral("/* block start\n* middle\n*/"));
		QCOMPARE(view.commentLineAbove(4), QString());

		const int envPos = text.indexOf(QStringLiteral("SOC_VCP_PPCNT_MB"));
		QCOMPARE(view.trailingComments(1,
			toBytePosition(text, envPos + QStringLiteral("SOC_VCP_PPCNT_MB").size())),
			QStringList{QStringLiteral("// MB frame-level performance counter")});

		const int yPos = text.indexOf(QStringLiteral("y;"));
		QCOMPARE(view.trailingComments(2, toBytePosition(text, yPos + 1)),
			(QStringList{QStringLiteral("/* inline */"), QStringLiteral("// tail")}));

		const int zPos = text.indexOf(QStringLiteral("z;"));
		QCOMPARE(view.trailingComments(7, toBytePosition(text, zPos + 1)),
			QStringList{QStringLiteral("/* open block\n* still\n*/")});

		const int sPos = text.indexOf(QStringLiteral("s ="));
		QCOMPARE(view.trailingComments(10, toBytePosition(text, sPos + 1)),
			QStringList{QStringLiteral("// real")});
	}

	void fileHeaderInsertsAtTopAndUndoes() {
		EditorView view;
		view.setDocumentText(QStringLiteral("module top;\nendmodule\n"));
		QVERIFY(view.insertFileHeader(QStringLiteral("// file header\n")));
		QCOMPARE(view.documentText(), QStringLiteral("// file header\nmodule top;\nendmodule\n"));
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), QStringLiteral("module top;\nendmodule\n"));

		view.setDocumentText(QStringLiteral("#!/bin/sh\necho hi\n"));
		QVERIFY(view.insertFileHeader(QStringLiteral("// header\n")));
		QVERIFY(view.documentText().startsWith(QStringLiteral("#!/bin/sh\n// header\n")));
	}

	// ---- 隐式线网标记：页边竖条 + 点线下划线（数据源与大纲/模块图同一个）----

	void implicitNetsGetMarginBarAndDots() {
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX));\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QCOMPARE(view.implicitNets().size(), 1);
		QCOMPARE(view.implicitNets().first().name, QStringLiteral("CDEF_E2P_MBYIDX"));
		QCOMPARE(view.implicitNets().first().line, 1);
		// 竖条：页边距 2 展开，marker 落在连接行而不是模块头
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 14);
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 3), 1 << 3);
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 0)) & (1 << 3), 0);
		// 点线只落在括号里的实连接名，不落在形式端口上
		auto indicatorAt = [&](const QString &needle, int indicator, int from = 0) -> sptr_t {
			const int charIndex = text.indexOf(needle, from);
			if (charIndex < 0)
				return -1;
			return view.send(SCI_INDICATORVALUEAT, indicator,
				static_cast<sptr_t>(toBytePosition(text, charIndex)));
		};
		const int formal = text.indexOf(QStringLiteral(".CDEF_E2P_MBYIDX"));
		const int actual = text.indexOf(QStringLiteral("(CDEF_E2P_MBYIDX)"));
		QVERIFY(formal >= 0 && actual >= 0);
		QCOMPARE(indicatorAt(QStringLiteral("CDEF_E2P_MBYIDX"), 7, formal), 0);
		QVERIFY(indicatorAt(QStringLiteral("CDEF_E2P_MBYIDX"), 7, actual) != 0);
		// 标记色走「标记口径」：全主题同一个鲜艳锚点，不是文字推导色
		const QColor mark = svedit::semanticMarkColor(svedit::SemanticTier::Notice);
		QCOMPARE(static_cast<int>(view.send(SCI_INDICGETFORE, 7, 0)),
			(mark.blue() << 16) | (mark.green() << 8) | mark.red());
	}

	void implicitMarksCanBeTurnedOffForThisFile() {
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX));\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QVERIFY(!view.implicitNets().isEmpty());
		view.setImplicitMarksEnabled(false);
		QVERIFY(view.implicitNets().isEmpty());
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 3), 0);
		view.setImplicitMarksEnabled(true);
		QCOMPARE(view.implicitNets().size(), 1);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 14);
	}

	void problemIssuesGetSeverityBarsByHighestTier() {
		EditorView view;
		view.setDocumentText(QStringLiteral(
			"module t;\nline1\nline2\nline3\nline4\nendmodule\n"));
		const auto issue = [](int line, svedit::issues::Severity severity,
			const QString &origin = QStringLiteral("lint:builtin")) {
			svedit::issues::Issue item;
			item.file = QStringLiteral("/tmp/t.sv");
			item.line = line;
			item.column = 0;
			item.severity = severity;
			item.origin = origin;
			item.message = QStringLiteral("m");
			return item;
		};
		view.setProblemIssues({
			issue(1, svedit::issues::Severity::Warning),
			issue(1, svedit::issues::Severity::Error),
			issue(2, svedit::issues::Severity::Notice),
			issue(3, svedit::issues::Severity::Info),
			issue(5, svedit::issues::Severity::Error, QStringLiteral("implicit")),
		});
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 14);
		QVERIFY(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 4));
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 5), 0);
		QVERIFY(static_cast<int>(view.send(SCI_MARKERGET, 2)) & (1 << 6));
		QVERIFY(static_cast<int>(view.send(SCI_MARKERGET, 3)) & (1 << 7));
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 5)) & (1 << 4), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERSYMBOLDEFINED, 4)),
			static_cast<int>(SC_MARK_BAR));

		view.setProblemIssues({});
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & 0xF8, 0);
	}

	void problemBarsYieldToImplicitNoticeMarker() {
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX));\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 3), 1 << 3);

		svedit::issues::Issue warning;
		warning.file = QStringLiteral("/tmp/t.sv");
		warning.line = 1;
		warning.column = 0;
		warning.severity = svedit::issues::Severity::Warning;
		warning.origin = QStringLiteral("lint:builtin");
		warning.message = QStringLiteral("m");
		view.setProblemIssues({warning});
		QVERIFY(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 5));
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 3), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 14);

		view.setProblemIssues({});
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 3), 1 << 3);
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 5), 0);
	}

	void problemBarsSurviveImplicitMarksBeingDisabled() {
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX));\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		svedit::issues::Issue error;
		error.file = QStringLiteral("/tmp/t.sv");
		error.line = 1;
		error.column = 0;
		error.severity = svedit::issues::Severity::Error;
		error.origin = QStringLiteral("syntax");
		error.message = QStringLiteral("m");
		view.setProblemIssues({error});
		QVERIFY(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 4));
		view.setImplicitMarksEnabled(false);
		QVERIFY(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 4));
		QCOMPARE(static_cast<int>(view.send(SCI_MARKERGET, 1)) & (1 << 3), 0);
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 14);
		view.setProblemIssues({});
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 0);
	}

	// 语义分析按主窗口推送的项目影子：未激活分支里的连接不算隐式线网；
	// 文本改动后影子过期，退回原文自解析。
	void pushedAnalysisTextControlsImplicitNets() {
		const QString raw = QStringLiteral(
			"module top;\n"
			"    sub u_a (.x (inactive_n));\n"
			"    sub u_b (.y (active_n));\n"
			"endmodule\n");
		QString shadow = raw;
		// 把第一条连接行整行抹成空格：与预处理器影子文本同形、等长、行号不变。
		const int lineStart = raw.indexOf(QLatin1Char('\n')) + 1;
		const int lineEnd = raw.indexOf(QLatin1Char('\n'), lineStart);
		for (int i = lineStart; i < lineEnd; ++i)
			shadow[i] = QLatin1Char(' ');
		EditorView view;
		view.setDocumentText(raw);
		QCOMPARE(view.implicitNets().size(), 2);
		view.setAnalysisText(shadow);
		QCOMPARE(view.implicitNets().size(), 1);
		QCOMPARE(view.implicitNets().first().name, QStringLiteral("active_n"));
		// 改动文本 → 影子过期 → 退回原文口径（未激活分支也报）
		view.setDocumentText(raw + QStringLiteral("// edit\n"));
		QCOMPARE(view.implicitNets().size(), 2);
	}

	void implicitNetAtPositionHitsTheExpressionNotTheFormalPort() {
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    MOD_CDEF u_cdef (.MBY (MBY), .P0 (P0));\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QCOMPARE(view.implicitNets().size(), 2);
		const int formalMby = text.indexOf(QStringLiteral(".MBY"));
		const int actualMby = text.indexOf(QStringLiteral("(MBY)")) + 1;
		QVERIFY(view.implicitNetAtPosition(formalMby + 1) == nullptr);
		const svedit::hdl::HdlImplicitNet *hit = view.implicitNetAtPosition(actualMby);
		QVERIFY(hit != nullptr);
		QCOMPARE(hit->name, QStringLiteral("MBY"));
		const int actualP0 = text.indexOf(QStringLiteral("(P0)")) + 1;
		const svedit::hdl::HdlImplicitNet *hit2 = view.implicitNetAtPosition(actualP0);
		QVERIFY(hit2 != nullptr);
		QCOMPARE(hit2->name, QStringLiteral("P0"));
		// 关掉标记后不再命中（「本文件不标记」出口）
		view.setImplicitMarksEnabled(false);
		QVERIFY(view.implicitNetAtPosition(actualMby) == nullptr);
	}

	void declareImplicitNetsInsertsWireBeforeUse() {
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    MOD_CDEF u_cdef (.MBY (MBY), .P0 (P0));\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		// 修一个：只补 MBY，P0 仍留在隐式列表里
		QStringList one;
		one << QStringLiteral("MBY");
		QCOMPARE(view.declareImplicitNets(one), 1);
		const QString after = view.documentText();
		QVERIFY2(after.contains(QStringLiteral("    wire MBY;\n")), qPrintable(after));
		QVERIFY(after.indexOf(QStringLiteral("wire MBY;"))
			< after.indexOf(QStringLiteral("MOD_CDEF u_cdef")));
		QCOMPARE(view.implicitNets().size(), 1);
		QCOMPARE(view.implicitNets().first().name, QStringLiteral("P0"));
		// 本文件全修：剩下的补齐后竖条列收回
		QCOMPARE(view.declareImplicitNets(), 1);
		QVERIFY(view.documentText().contains(QStringLiteral("wire P0;")));
		QVERIFY(view.implicitNets().isEmpty());
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 0);
		// 每个动作是一个独立 undo step：撤销一次只退掉「全修」那步，MBY 声明保留
		view.send(SCI_UNDO);
		QVERIFY(!view.documentText().contains(QStringLiteral("wire P0;")));
		QVERIFY(view.documentText().contains(QStringLiteral("wire MBY;")));
	}

	void declareImplicitNetsInsertsBeforeInstanceNotInsidePortList() {
		// 实窗核对抓到的错：连接行在 `( ... )` 里面，按连接行插会把 wire 塞进端口表中间
		const QString text = QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    wire [7:0] cdef_en;\n"
			"    DUT_TOP_BLK2CDEF_EXT2P u_blk2 (\n"
			"        .clk (clk),\n"
			"        .MBY (MBY),\n"
			"        .cdef_en (cdef_en)\n"
			"    );\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QCOMPARE(view.implicitNets().size(), 1);
		QCOMPARE(view.implicitNets().first().line, 4);          // 连接行
		QCOMPARE(view.implicitNets().first().instanceLine, 2);  // 例化语句起始行
		QCOMPARE(view.declareImplicitNets(), 1);
		const QStringList lines = view.documentText().split(QLatin1Char('\n'));
		QCOMPARE(lines.value(2), QStringLiteral("    wire MBY;"));
		QVERIFY2(lines.value(3).contains(QStringLiteral("DUT_TOP_BLK2CDEF_EXT2P")),
			qPrintable(lines.value(3)));
		// 补完即不再隐式，竖条列收回
		QVERIFY(view.implicitNets().isEmpty());
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 0);
	}

	void declaredSignalsAndNoneNettypeKeepTheMarginClosed() {
		EditorView declared;
		declared.setDocumentText(QStringLiteral(
			"module DUT_TOP (input logic clk);\n"
			"    wire CDEF_E2P_MBYIDX;\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX));\n"
			"endmodule\n"));
		QVERIFY(declared.implicitNets().isEmpty());
		QCOMPARE(static_cast<int>(declared.send(SCI_GETMARGINWIDTHN, 2)), 0);

		EditorView none;
		none.setDocumentText(QStringLiteral(
			"`default_nettype none\n"
			"module DUT_TOP (input logic clk);\n"
			"    MOD_CDEF u_cdef (.CDEF_E2P_MBYIDX (CDEF_E2P_MBYIDX));\n"
			"endmodule\n"));
		QVERIFY(none.implicitNets().isEmpty());
		QCOMPARE(static_cast<int>(none.send(SCI_GETMARGINWIDTHN, 2)), 0);

		// 非 HDL 文档不占页边距
		EditorView plain;
		plain.setDocumentText(QStringLiteral("just some text with (CDEF_E2P_MBYIDX)\n"));
		QCOMPARE(static_cast<int>(plain.send(SCI_GETMARGINWIDTHN, 2)), 0);
	}

	void marksRefreshAsTheBufferIsEdited() {
		const QString text = QStringLiteral(
			"module top (input logic clk);\n"
			"    sub u (.a (undeclared_net));\n"
			"endmodule\n");
		EditorView view;
		view.setDocumentText(text);
		QCOMPARE(view.implicitNets().size(), 1);
		// 补上声明：竖条与点线应随重解析消失、页边距收回
		const QByteArray insert = QByteArrayLiteral("    wire undeclared_net;\n");
		view.send(SCI_INSERTTEXT, static_cast<uptr_t>(text.left(
			text.indexOf(QStringLiteral("    sub"))).toUtf8().size()),
			reinterpret_cast<uptr_t>(insert.constData()));
		view.refreshPortHighlight();
		QVERIFY2(view.implicitNets().isEmpty(),
			qPrintable(QStringLiteral("剩余 %1 处").arg(view.implicitNets().size())));
		QCOMPARE(static_cast<int>(view.send(SCI_GETMARGINWIDTHN, 2)), 0);
	}
};

QTEST_MAIN(TestEditorView)
#include "tst_editor_view.moc"
