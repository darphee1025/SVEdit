// UVM field 编辑器：字段/注册块解析、宏更新、注册块创建与对话框写回。
#include "hdl/Preprocessor.h"
#include "uvm/UvmFieldEditor.h"

#include <QCheckBox>
#include <QHash>
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QtTest>

using namespace svedit::uvm;

namespace {

QString sampleWithBlock() {
	return QStringLiteral(
		"class MODRMC extends uvm_object;\n"
		"  int FrameIdx;\n"
		"  bit isMBEnd;\n"
		"  bit [1:0] BUS_R1Ch;\n"
		"  time substep_time;\n"
		"  string label;\n"
		"  my_obj handle;\n"
		"  my_enum_t state;\n"
		"  uvm_analysis_port #(my_item) ap;\n"
		"  rand int rnd;\n"
		"  function void build();\n"
		"    int local_x;\n"
		"  endfunction\n"
		"  `uvm_object_utils_begin(MODRMC)\n"
		"    if (E) begin\n"
		"      `uvm_field_int(FrameIdx, UVM_DEFAULT | UVM_NOCOMPARE | UVM_HEX)\n"
		"      `uvm_field_int(isMBEnd, UVM_DEFAULT)\n"
		"    end\n"
		"    `uvm_field_int(BUS_R1Ch, UVM_DEFAULT)\n"
		"    `uvm_field_enum(my_enum_t, state, UVM_DEFAULT)\n"
		"  `uvm_object_utils_end\n"
		"endclass\n");
}

} // namespace

class TestUvmFieldEditor : public QObject {
	Q_OBJECT

private slots:
	void parsesClassFieldsAndRegistrationBlock() {
		const UvmFieldParse parse = parseUvmFieldClass(sampleWithBlock(),
			QStringLiteral("MODRMC"));
		QVERIFY2(parse.valid, qPrintable(parse.error));
		QCOMPARE(parse.className, QStringLiteral("MODRMC"));
		QVERIFY(parse.hasBlock);
		QVERIFY(parse.baseName.contains(QStringLiteral("uvm_object")));
		QCOMPARE(parse.beginMacro, QStringLiteral("uvm_object_utils_begin"));
		QCOMPARE(parse.endMacro, QStringLiteral("uvm_object_utils_end"));
		QCOMPARE(parse.fields.size(), 8); // 不含 ap 端口和 build() 内部 local_x
		QCOMPARE(parse.flags,
			(QStringList{QStringLiteral("UVM_DEFAULT"), QStringLiteral("UVM_NOCOMPARE")}));
		QCOMPARE(parse.radix, QStringLiteral("UVM_HEX"));
		int registered = 0;
		QStringList names;
		for (const UvmField &field : parse.fields) {
			names << field.name;
			if (field.hasMacro)
				++registered;
		}
		QCOMPARE(registered, 4);
		QVERIFY(names.contains(QStringLiteral("substep_time")));
		QVERIFY(names.contains(QStringLiteral("rnd")));
		QVERIFY(!names.contains(QStringLiteral("ap")));
		QVERIFY(!names.contains(QStringLiteral("local_x")));
		for (const UvmField &field : parse.fields) {
			if (field.name == QStringLiteral("state")) {
				QVERIFY(field.hasMacro);
				QCOMPARE(field.macroName, QStringLiteral("uvm_field_enum"));
				QCOMPARE(field.macroPrefix, QStringLiteral("my_enum_t"));
			}
		}
		QCOMPARE(uvmFieldClassNames(sampleWithBlock()).size(), 1);
	}

	void parsesCommaSeparatedDeclarations() {
		const QString source = QStringLiteral(
			"class multi_c extends uvm_object;\n"
			"  bit [15:0] SBX,SY;\n"
			"  bit [9:0] CEDFBlkIdx0,CEDFBlkIdx1;\n"
			"  int a = 1, b = 2;\n"
			"  bit [7:0] arr [4], other;\n"
			"  uvm_analysis_port #(my_item) ap, bp;\n"
			"  `uvm_object_utils_begin(multi_c)\n"
			"    `uvm_field_int(CEDFBlkIdx1, UVM_DEFAULT)\n"
			"  `uvm_object_utils_end\n"
			"endclass\n");
		const UvmFieldParse parse = parseUvmFieldClass(source, QStringLiteral("multi_c"));
		QVERIFY2(parse.valid, qPrintable(parse.error));
		QStringList names;
		QHash<QString, QString> types;
		QHash<QString, QString> dimensions;
		QHash<QString, bool> registered;
		for (const UvmField &field : parse.fields) {
			names << field.name;
			types.insert(field.name, field.type);
			dimensions.insert(field.name, field.dimensions);
			registered.insert(field.name, field.hasMacro);
		}
		QCOMPARE(names,
			(QStringList{QStringLiteral("SBX"), QStringLiteral("SY"),
				QStringLiteral("CEDFBlkIdx0"), QStringLiteral("CEDFBlkIdx1"),
				QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("arr"),
				QStringLiteral("other")}));
		QCOMPARE(types.value(QStringLiteral("SBX")), QStringLiteral("bit [15:0]"));
		QCOMPARE(types.value(QStringLiteral("SY")), QStringLiteral("bit [15:0]"));
		QCOMPARE(types.value(QStringLiteral("CEDFBlkIdx0")), QStringLiteral("bit [9:0]"));
		QCOMPARE(types.value(QStringLiteral("CEDFBlkIdx1")), QStringLiteral("bit [9:0]"));
		QCOMPARE(types.value(QStringLiteral("a")), QStringLiteral("int"));
		QCOMPARE(types.value(QStringLiteral("b")), QStringLiteral("int"));
		QCOMPARE(dimensions.value(QStringLiteral("arr")), QStringLiteral("[4]"));
		QCOMPARE(types.value(QStringLiteral("other")), QStringLiteral("bit [7:0]"));
		QVERIFY(!names.contains(QStringLiteral("ap")));
		QVERIFY(!names.contains(QStringLiteral("bp")));
		QVERIFY(registered.value(QStringLiteral("CEDFBlkIdx1")));
		QVERIFY(!registered.value(QStringLiteral("CEDFBlkIdx0")));
	}

	void skipsConstantsAndTypeDefinitionBodies() {
		const QString source = QStringLiteral(
			"class const_c extends uvm_object;\n"
			"  localparam int WIDTH = 8;\n"
			"  parameter int DEPTH = 4;\n"
			"  typedef struct packed {\n"
			"    bit [7:0] lo;\n"
			"    bit [7:0] hi;\n"
			"  } pair_t;\n"
			"  typedef enum {\n"
			"    IDLE,\n"
			"    BUSY\n"
			"  } state_t;\n"
			"  static const int ZERO = 0;\n"
			"  rand bit [3:0] first, second;\n"
			"endclass\n");
		const UvmFieldParse parse = parseUvmFieldClass(source, QStringLiteral("const_c"));
		QVERIFY2(parse.valid, qPrintable(parse.error));
		QStringList names;
		QHash<QString, QString> types;
		for (const UvmField &field : parse.fields) {
			names << field.name;
			types.insert(field.name, field.type);
		}
		QCOMPARE(names, (QStringList{QStringLiteral("ZERO"), QStringLiteral("first"),
			QStringLiteral("second")}));
		QCOMPARE(types.value(QStringLiteral("ZERO")), QStringLiteral("int"));
		QCOMPARE(types.value(QStringLiteral("first")), QStringLiteral("bit [3:0]"));
		QCOMPARE(types.value(QStringLiteral("second")), QStringLiteral("bit [3:0]"));
	}

	void dialogDiscoversFieldsFromAnalysisText() {
		const QString raw = QStringLiteral(
			"class branch_c extends uvm_object;\n"
			"`ifdef FOO\n"
			"  int foo_field;\n"
			"`else\n"
			"  int bar_field;\n"
			"`endif\n"
			"  int always_field;\n"
			"endclass\n");
		svedit::hdl::PreprocessOptions options;
		options.predefined.insert(QStringLiteral("FOO"), QString());
		const QString shadow = svedit::hdl::preprocess(raw, options).shadow;
		UvmFieldEditorDialog dialog(raw, shadow, QStringLiteral("branch_c"), 4, false);
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("uvmFieldTree"));
		QVERIFY(tree != nullptr);
		QCOMPARE(tree->topLevelItemCount(), 2);
		QCOMPARE(tree->topLevelItem(0)->text(0), QStringLiteral("foo_field"));
		QCOMPARE(tree->topLevelItem(1)->text(0), QStringLiteral("always_field"));
		dialog.accept();
		QVERIFY(dialog.updatedText().contains(QStringLiteral("`uvm_field_int(foo_field")));
		QVERIFY(!dialog.updatedText().contains(QStringLiteral("`uvm_field_int(bar_field")));
		QVERIFY(dialog.updatedText().contains(QStringLiteral("  int bar_field;")));
	}

	void updatesExistingBlockAndInsertsMissingFields() {
		const QString source = sampleWithBlock();
		const UvmFieldParse parse = parseUvmFieldClass(source, QStringLiteral("MODRMC"));
		UvmFieldOptions options;
		options.selectedFields = QStringList{QStringLiteral("FrameIdx"),
			QStringLiteral("isMBEnd"), QStringLiteral("substep_time"),
			QStringLiteral("state"), QStringLiteral("rnd")};
		options.flags = QStringList{QStringLiteral("UVM_DEFAULT"),
			QStringLiteral("UVM_NOCOMPARE")};
		options.radix = QStringLiteral("UVM_BIN");
		options.beginMacro = parse.beginMacro;
		options.endMacro = parse.endMacro;
		options.indentWidth = 2;
		QString error;
		const QString updated = updateUvmFieldText(source, parse, options, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QVERIFY(updated.contains(QStringLiteral(
			"      `uvm_field_int(FrameIdx, UVM_DEFAULT | UVM_NOCOMPARE | UVM_BIN)")));
		QVERIFY(updated.contains(QStringLiteral(
			"      `uvm_field_int(isMBEnd, UVM_DEFAULT | UVM_NOCOMPARE | UVM_BIN)")));
		QVERIFY(!updated.contains(QStringLiteral("uvm_field_int(BUS_R1Ch")));
		QVERIFY(updated.contains(QStringLiteral(
			"    `uvm_field_int(substep_time, UVM_DEFAULT | UVM_NOCOMPARE | UVM_BIN)")));
		QVERIFY(updated.contains(QStringLiteral(
			"    `uvm_field_int(rnd, UVM_DEFAULT | UVM_NOCOMPARE | UVM_BIN)")));
		QVERIFY(updated.contains(QStringLiteral(
			"    `uvm_field_enum(my_enum_t, state, UVM_DEFAULT | UVM_NOCOMPARE | UVM_BIN)")));
		QVERIFY(updated.contains(QStringLiteral("if (E) begin")));
		QVERIFY(updated.contains(QStringLiteral("    end")));
		QVERIFY(updated.indexOf(QStringLiteral("substep_time"))
			< updated.indexOf(QStringLiteral("`uvm_object_utils_end")));

		const UvmFieldParse reparsed = parseUvmFieldClass(updated, QStringLiteral("MODRMC"));
		QVERIFY(reparsed.valid);
		const QString again = updateUvmFieldText(updated, reparsed, options, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QCOMPARE(again, updated);
	}

	void createsBlockReplacingSingleLineRegistration() {
		const QString source = QStringLiteral(
			"class child_c extends uvm_object;\n"
			"  int a;\n"
			"  string s;\n"
			"  `uvm_object_utils(child_c)\n"
			"endclass\n");
		const UvmFieldParse parse = parseUvmFieldClass(source, QStringLiteral("child_c"));
		QVERIFY2(parse.valid, qPrintable(parse.error));
		QVERIFY(!parse.hasBlock);
		QCOMPARE(parse.registrationLine, 3);
		QCOMPARE(parse.fields.size(), 2);
		UvmFieldOptions options;
		options.selectedFields = QStringList{QStringLiteral("a"), QStringLiteral("s")};
		options.flags = QStringList{QStringLiteral("UVM_DEFAULT")};
		options.beginMacro = QStringLiteral("uvm_object_utils_begin");
		options.endMacro = QStringLiteral("uvm_object_utils_end");
		options.indentWidth = 4;
		QString error;
		const QString updated = updateUvmFieldText(source, parse, options, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		const QString expected = QStringLiteral(
			"class child_c extends uvm_object;\n"
			"  int a;\n"
			"  string s;\n"
			"  `uvm_object_utils_begin(child_c)\n"
			"    `uvm_field_int(a, UVM_DEFAULT)\n"
			"    `uvm_field_string(s, UVM_DEFAULT)\n"
			"  `uvm_object_utils_end\n"
			"endclass\n");
		QCOMPARE(updated, expected);
		QCOMPARE(updated.count(QStringLiteral("uvm_object_utils(")), 0);
	}

	void createsComponentBlockWhenMissing() {
		const QString source = QStringLiteral(
			"class comp_c extends uvm_component;\n"
			"  int count;\n"
			"endclass\n");
		const UvmFieldParse parse = parseUvmFieldClass(source, QStringLiteral("comp_c"));
		QVERIFY(parse.valid);
		QCOMPARE(parse.beginMacro, QStringLiteral("uvm_component_utils_begin"));
		UvmFieldOptions options;
		options.selectedFields = QStringList{QStringLiteral("count")};
		options.beginMacro = parse.beginMacro;
		options.endMacro = parse.endMacro;
		options.indentWidth = 2;
		QString error;
		const QString updated = updateUvmFieldText(source, parse, options, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QVERIFY(updated.contains(QStringLiteral("  `uvm_component_utils_begin(comp_c)\n")));
		QVERIFY(updated.contains(QStringLiteral("    `uvm_field_int(count, UVM_DEFAULT)\n")));
		QVERIFY(updated.contains(QStringLiteral("  `uvm_component_utils_end\nendclass\n")));
	}

	void perFieldConfigsKeepIndependentFlags() {
		const QString source = QStringLiteral(
			"class c extends uvm_object;\n"
			"  int a;\n"
			"  int b;\n"
			"  `uvm_object_utils_begin(c)\n"
			"    `uvm_field_int(a, UVM_DEFAULT | UVM_DEC)\n"
			"    `uvm_field_int(b, UVM_DEFAULT | UVM_HEX)\n"
			"  `uvm_object_utils_end\n"
			"endclass\n");
		const UvmFieldParse parse = parseUvmFieldClass(source, QStringLiteral("c"));
		QVERIFY2(parse.valid, qPrintable(parse.error));
		UvmFieldOptions options;
		options.selectedFields = QStringList{QStringLiteral("a"), QStringLiteral("b")};
		UvmFieldConfig configA;
		configA.flags = QStringList{QStringLiteral("UVM_DEFAULT")};
		configA.radix = QStringLiteral("UVM_BIN");
		UvmFieldConfig configBValue;
		configBValue.flags = QStringList{QStringLiteral("UVM_NOCOMPARE")};
		configBValue.radix = QStringLiteral("UVM_OCT");
		options.perField.insert(QStringLiteral("a"), configA);
		options.perField.insert(QStringLiteral("b"), configBValue);
		QString error;
		const QString updated = updateUvmFieldText(source, parse, options, &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));
		QVERIFY2(updated.contains(QStringLiteral(
			"`uvm_field_int(a, UVM_DEFAULT | UVM_BIN)")), qPrintable(updated));
		QVERIFY2(updated.contains(QStringLiteral(
			"`uvm_field_int(b, UVM_NOCOMPARE | UVM_OCT)")), qPrintable(updated));
	}

	void dialogEditsSelectedFieldFlagsIndependently() {
		const QString source = QStringLiteral(
			"class c extends uvm_object;\n"
			"  int a;\n"
			"  int b;\n"
			"  `uvm_object_utils_begin(c)\n"
			"    `uvm_field_int(a, UVM_DEFAULT | UVM_DEC)\n"
			"    `uvm_field_int(b, UVM_DEFAULT | UVM_HEX)\n"
			"  `uvm_object_utils_end\n"
			"endclass\n");
		UvmFieldEditorDialog dialog(source, QStringLiteral("c"), 4, false);
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("uvmFieldTree"));
		QVERIFY(tree != nullptr);
		QCOMPARE(tree->topLevelItemCount(), 2);
		// 选中 b：控件应显示 b 自己的 UVM_HEX，而不是第一行的 UVM_DEC。
		tree->setCurrentItem(tree->topLevelItem(1));
		QCoreApplication::processEvents();
		auto *hex = dialog.findChild<QCheckBox *>(QStringLiteral("uvmFieldRadix_UVM_HEX"));
		auto *dec = dialog.findChild<QCheckBox *>(QStringLiteral("uvmFieldRadix_UVM_DEC"));
		QVERIFY(hex && dec);
		QVERIFY(hex->isChecked());
		QVERIFY(!dec->isChecked());
		// 只改 b 的进制与一个 flag，a 行保持不变。
		dec->setChecked(false);
		auto *oct = dialog.findChild<QCheckBox *>(QStringLiteral("uvmFieldRadix_UVM_OCT"));
		QVERIFY(oct);
		oct->setChecked(true);
		auto *nocompare = dialog.findChild<QCheckBox *>(QStringLiteral("uvmFieldFlag_UVM_NOCOMPARE"));
		QVERIFY(nocompare);
		nocompare->setChecked(true);
		dialog.accept();
		const QString updated = dialog.updatedText();
		QVERIFY2(updated.contains(QStringLiteral(
			"`uvm_field_int(a, UVM_DEFAULT | UVM_DEC)")), qPrintable(updated));
		QVERIFY2(updated.contains(QStringLiteral(
			"`uvm_field_int(b, UVM_DEFAULT | UVM_NOCOMPARE | UVM_OCT)")), qPrintable(updated));
	}

	void dialogAppliesFlagEditsToAllSelectedRows() {
		const QString source = QStringLiteral(
			"class c extends uvm_object;\n"
			"  int a;\n"
			"  int b;\n"
			"  `uvm_object_utils_begin(c)\n"
			"    `uvm_field_int(a, UVM_DEFAULT | UVM_DEC)\n"
			"    `uvm_field_int(b, UVM_DEFAULT | UVM_HEX)\n"
			"  `uvm_object_utils_end\n"
			"endclass\n");
		UvmFieldEditorDialog dialog(source, QStringLiteral("c"), 4, false);
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("uvmFieldTree"));
		QVERIFY(tree != nullptr);
		tree->setCurrentItem(tree->topLevelItem(1));
		tree->topLevelItem(0)->setSelected(true);
		tree->topLevelItem(1)->setSelected(true);
		QCoreApplication::processEvents();
		auto *noprint = dialog.findChild<QCheckBox *>(QStringLiteral("uvmFieldFlag_UVM_NOPRINT"));
		QVERIFY(noprint);
		noprint->setChecked(true);
		dialog.accept();
		const QString updated = dialog.updatedText();
		QVERIFY2(updated.contains(QStringLiteral(
			"`uvm_field_int(a, UVM_DEFAULT | UVM_NOPRINT | UVM_DEC)")), qPrintable(updated));
		QVERIFY2(updated.contains(QStringLiteral(
			"`uvm_field_int(b, UVM_DEFAULT | UVM_NOPRINT | UVM_HEX)")), qPrintable(updated));
	}

	void dialogPopulatesAndWritesBack() {
		const QString source = QStringLiteral(
			"class dlg_c extends uvm_object;\n"
			"  int a;\n"
			"  bit [3:0] b;\n"
			"  bit [9:0] c, d;\n"
			"endclass\n");
		UvmFieldEditorDialog dialog(source, QStringLiteral("dlg_c"), 4, false);
		auto *tree = dialog.findChild<QTreeWidget *>(QStringLiteral("uvmFieldTree"));
		QVERIFY(tree != nullptr);
		QCOMPARE(tree->topLevelItemCount(), 4);
		QCOMPARE(tree->topLevelItem(0)->checkState(0), Qt::Checked);
		QCOMPARE(tree->topLevelItem(1)->checkState(0), Qt::Checked);
		QCOMPARE(tree->topLevelItem(3)->text(0), QStringLiteral("d"));
		auto *preview = dialog.findChild<QPlainTextEdit *>(QStringLiteral("uvmFieldPreview"));
		QVERIFY(preview != nullptr);
		QVERIFY(preview->toPlainText().contains(QStringLiteral("uvm_field_int(a")));
		QVERIFY(preview->toPlainText().contains(QStringLiteral("uvm_field_int(b")));
		QVERIFY(preview->toPlainText().contains(QStringLiteral("uvm_field_int(c")));
		QVERIFY(preview->toPlainText().contains(QStringLiteral("uvm_field_int(d")));
		dialog.accept();
		QCOMPARE(dialog.result(), int(QDialog::Accepted));
		QVERIFY(dialog.updatedText().contains(QStringLiteral("`uvm_object_utils_begin(dlg_c)")));
		QVERIFY(dialog.updatedText().contains(QStringLiteral("`uvm_field_int(a, UVM_DEFAULT)")));
	}
};

QTEST_MAIN(TestUvmFieldEditor)
#include "tst_uvm_field_editor.moc"
