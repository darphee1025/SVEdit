// EditorView 的 Verilog AUTO / 格式化动作：生成、删除、撤销与光标保持。
#include "editor/EditorView.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QMenu>
#include <QSignalSpy>
#include <QTimer>
#include <QtTest>

#include <Scintilla.h>

using namespace svedit;

class TestVerilogAutoEditor : public QObject {
	Q_OBJECT

private:
	static QString childSource() {
		return QStringLiteral(
			"module child (input a, output b);\n"
			"endmodule\n"
			"module top;\n"
			"  child u (/*AUTOINST*/);\n"
			"endmodule\n");
	}

private slots:
	void expandAutoGeneratesAndUndoRestores() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		view.setDocumentText(childSource());
		QSignalSpy notices(&view, &EditorView::noticeText);
		view.expandVerilogAuto();
		QVERIFY2(view.documentText().contains(QStringLiteral(".a (a)")),
			qPrintable(view.documentText()));
		QVERIFY2(view.documentText().contains(QStringLiteral(".b (b)")),
			qPrintable(view.documentText()));
		QVERIFY(!notices.isEmpty());
		QVERIFY(notices.last().at(0).toString().startsWith(QStringLiteral("Verilog AUTO")));
		QVERIFY(view.send(SCI_CANUNDO) != 0);
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), childSource());
	}

	void autoSubmenuPutsEmacsFirstAndBuiltinLast() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		view.setDocumentText(childSource());
		view.resize(600, 400);
		view.show();
		view.activateWindow();
		QVERIFY(QTest::qWaitForWindowExposed(&view));

		QStringList entries;
		QTimer inspectTimer;
		inspectTimer.setSingleShot(true);
		connect(&inspectTimer, &QTimer::timeout, this, [&entries] {
			auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
			if (!menu)
				return;
			for (QAction *action : menu->actions()) {
				QMenu *submenu = action->menu();
				if (!submenu || action->text() != QStringLiteral("Verilog AUTO"))
					continue;
				for (QAction *entry : submenu->actions()) {
					if (!entry->isSeparator())
						entries << entry->text();
				}
			}
			menu->close();
		});
		inspectTimer.start(50);
		QTimer safetyTimer;
		safetyTimer.setSingleShot(true);
		connect(&safetyTimer, &QTimer::timeout, this, [] {
			if (auto *popup = QApplication::activePopupWidget())
				popup->close();
		});
		safetyTimer.start(2000);
		const QPoint local(40, 40);
		QContextMenuEvent event(QContextMenuEvent::Mouse, local, view.mapToGlobal(local));
		QApplication::sendEvent(view.viewport(), &event);
		inspectTimer.stop();
		safetyTimer.stop();
		QCOMPARE(entries, QStringList({
			QStringLiteral("用 Emacs 生成/刷新"),
			QStringLiteral("删除生成内容"),
			QStringLiteral("注入 AUTO 标记"),
			QStringLiteral("生成/刷新"),
		}));
	}

	void deleteAutoKeepsMarkersAndUndoWorks() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		view.setDocumentText(childSource());
		view.expandVerilogAuto();
		const QString expanded = view.documentText();
		view.deleteVerilogAuto();
		QVERIFY(!view.documentText().contains(QStringLiteral("// Beginning of automatic")));
		QVERIFY(view.documentText().contains(QStringLiteral("/*AUTOINST*/")));
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), expanded);
	}


	void injectAutoIsUndoable() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		const QString input = QStringLiteral(
			"module child (input i, output o);\n"
			"endmodule\n"
			"module top (i, o);\n"
			"  input i;\n"
			"  output o;\n"
			"  always @(i) o = i;\n"
			"  child u (.i(i));\n"
			"endmodule\n");
		view.setDocumentText(input);
		view.injectVerilogAuto();
		QVERIFY2(view.documentText().contains(QStringLiteral("AUTOARG")),
			qPrintable(view.documentText()));
		QVERIFY2(view.documentText().contains(QStringLiteral("/*AS*/")),
			qPrintable(view.documentText()));
		QVERIFY2(view.documentText().contains(QStringLiteral("/*AUTOINST*/")),
			qPrintable(view.documentText()));
		QVERIFY(view.send(SCI_CANUNDO) != 0);
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), input);
	}

	void formatDocumentUsesIndentWidthAndUndoRestores() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		const QString input = QStringLiteral(
			"module m;\n"
			"always @(*) begin\n"
			"x = 1;\n"
			"end\n"
			"endmodule\n");
		view.setDocumentText(input);
		view.setIndentWidth(2);
		view.formatDocument();
		QVERIFY2(view.documentText().contains(QStringLiteral("\n  always")),
			qPrintable(view.documentText()));
		QVERIFY2(view.documentText().contains(QStringLiteral("\n    x = 1;")),
			qPrintable(view.documentText()));
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), input);
	}

	void formatDocumentRestylesWholeDocument() {
		// 整篇替换后必须从头重跑词法器：否则 highlightDeclaredNames 的
		// SCI_STARTSTYLING 会把“已着色到”推过未重扫的行，个别注释保留旧颜色。
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		view.setDocumentText(QStringLiteral(
			"module m;\n"
			"always @(*) begin\n"
			"x = 1; // note\n"
			"end\n"
			"endmodule\n"));
		view.formatDocument();
		const int length = static_cast<int>(view.send(SCI_GETTEXTLENGTH));
		QCOMPARE(static_cast<int>(view.send(SCI_GETENDSTYLED)), length);
	}

	void formatNoopKeepsTextAndReports() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		const QString input = QStringLiteral("module m;\nendmodule\n");
		view.setDocumentText(input);
		QSignalSpy notices(&view, &EditorView::noticeText);
		view.formatDocument();
		QCOMPARE(view.documentText(), input);
		QVERIFY(!notices.isEmpty());
		QVERIFY(notices.last().at(0).toString().contains(QStringLiteral("已符合")));
	}

	void tabsToSpacesUsesTabWidthAcrossLineEndingsAndUndoes() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		view.setTabWidth(4);
		const QString input = QStringLiteral("a\tb\n\tc\nx\r\n\ty\n");
		view.setDocumentText(input);
		QSignalSpy notices(&view, &EditorView::noticeText);
		view.expandTabsToSpaces();
		QCOMPARE(view.documentText(), QStringLiteral("a   b\n    c\nx\r\n    y\n"));
		QVERIFY(!view.documentText().contains(QLatin1Char('\t')));
		QVERIFY(!notices.isEmpty());
		QVERIFY(notices.last().at(0).toString().contains(QStringLiteral("3 个制表符")));
		view.send(SCI_UNDO);
		QCOMPARE(view.documentText(), input);
	}

	void tabsToSpacesWithoutTabsReportsAndKeepsText() {
		EditorView view;
		QString failure;
		QVERIFY2(view.setLanguage(QStringLiteral("verilog"), &failure), qPrintable(failure));
		const QString input = QStringLiteral("module m;\nendmodule\n");
		view.setDocumentText(input);
		QSignalSpy notices(&view, &EditorView::noticeText);
		view.expandTabsToSpaces();
		QCOMPARE(view.documentText(), input);
		QVERIFY(!notices.isEmpty());
		QVERIFY(notices.last().at(0).toString().contains(QStringLiteral("没有制表符")));
	}
};

QTEST_MAIN(TestVerilogAutoEditor)
#include "tst_verilog_auto_editor.moc"
