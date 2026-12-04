// UVM field 自动化编辑：从当前类字段生成/更新 uvm_field_* 宏。
// 词法级实现，不展开宏、不做重载/继承解析；只修改注册块内的 field 宏行。
#pragma once

#include <QDialog>
#include <QHash>
#include <QStringList>
#include <QVector>

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QTreeWidget;

namespace svedit::uvm {

struct UvmField {
	QString name;
	QString type; ///< 声明类型（含 packed 维度）
	QString dimensions; ///< 名字后的 unpacked 维度，例如 [0:15] / []
	int line = 0;
	bool hasMacro = false;
	QString macroName;
	QString macroFlags;
	QString macroPrefix; ///< 字段名之前的额外实参（例如 uvm_field_enum 的枚举类型）
	int macroLine = -1;
	QString macroIndent;
};

struct UvmFieldParse {
	bool valid = false;
	QString error;
	QString className;
	QString baseName;
	int classLine = -1;
	int classEndLine = -1;
	QString beginMacro;
	QString endMacro;
	bool hasBlock = false;
	int beginLine = -1;
	int endLine = -1;
	int registrationLine = -1; ///< 单行 `uvm_object_utils(...)，创建块时替换
	QVector<UvmField> fields;
	QStringList flags;      ///< 现有宏中的常用 flags
	QString radix;          ///< 现有宏中的 UVM_* radix
	QStringList extraFlags; ///< 现有宏中未识别的 flags
};

struct UvmFieldOptions {
	QStringList selectedFields;
	QStringList flags;
	QString radix;
	QStringList extraFlags;
	QString beginMacro = QStringLiteral("uvm_object_utils_begin");
	QString endMacro = QStringLiteral("uvm_object_utils_end");
	int indentWidth = 4;
	bool useTabs = false;
};

/// 当前文件内的 class 名，按出现顺序。
QStringList uvmFieldClassNames(const QString &text);
/// 解析指定 class 的字段、注册块与现有 field 宏。
UvmFieldParse parseUvmFieldClass(const QString &text, const QString &className);
/// 生成预览块（不包含条件 if/end 包装，仅用于对话框预览）。
QString previewUvmFieldBlock(const UvmFieldParse &parse, const UvmFieldOptions &options);
/// 更新整份文本：替换/删除已有 field 行、插入缺失字段、必要时创建注册块。
QString updateUvmFieldText(const QString &text, const UvmFieldParse &parse,
	const UvmFieldOptions &options, QString *error = nullptr);

class UvmFieldEditorDialog : public QDialog {
	Q_OBJECT

public:
	explicit UvmFieldEditorDialog(const QString &sourceText, const QString &initialClass,
		int indentWidth, bool useTabs, QWidget *parent = nullptr);
	/// analysisText 只用于字段发现（通常传预处理影子，须与 sourceText 行号对齐）；
	/// 预览、生成与写回始终基于 sourceText。
	UvmFieldEditorDialog(const QString &sourceText, const QString &analysisText,
		const QString &initialClass, int indentWidth, bool useTabs,
		QWidget *parent = nullptr);

	QString updatedText() const { return m_updatedText; }

public slots:
	void accept() override;

private:
	void rebuildForClass(const QString &className);
	void populateFlags(const UvmFieldParse &parse);
	UvmFieldOptions currentOptions() const;
	void updatePreview();
	QStringList selectedFields() const;

	QString m_sourceText;
	QString m_analysisText;
	int m_indentWidth = 4;
	bool m_useTabs = false;
	UvmFieldParse m_parse;
	QString m_updatedText;

	QComboBox *m_classCombo = nullptr;
	QLabel *m_statusLabel = nullptr;
	QTreeWidget *m_fieldTree = nullptr;
	QComboBox *m_registrationCombo = nullptr;
	QLineEdit *m_extraFlagsEdit = nullptr;
	QPlainTextEdit *m_preview = nullptr;
	QHash<QString, QCheckBox *> m_flagChecks;
	QHash<QString, QCheckBox *> m_radixChecks;
};

} // namespace svedit::uvm
