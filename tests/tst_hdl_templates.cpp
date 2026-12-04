// 模板库验收（R09）：条目齐全、id 唯一、命名占位全部展开。
#include "hdl/HdlTemplates.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>
#include <QtTest>

using namespace svedit::hdl;

class TestHdlTemplates : public QObject {
	Q_OBJECT

private slots:
	void templatesCoverRequiredKinds() {
		QStringList ids;
		QSet<QString> groups;
		for (const HdlTemplate &entry : templates()) {
			ids << entry.id;
			groups.insert(entry.group);
		}
		QVERIFY(ids.contains(QStringLiteral("module")));
		QVERIFY(ids.contains(QStringLiteral("interface")));
		QVERIFY(ids.contains(QStringLiteral("package")));
		QVERIFY(ids.contains(QStringLiteral("always_ff")));
		QVERIFY(ids.contains(QStringLiteral("always_comb")));
		QVERIFY(ids.contains(QStringLiteral("function")));
		QVERIFY(ids.contains(QStringLiteral("task")));
		QVERIFY(ids.contains(QStringLiteral("uvm_test")));
		QVERIFY(ids.contains(QStringLiteral("uvm_env")));
		QVERIFY(ids.contains(QStringLiteral("uvm_agent")));
		QVERIFY(ids.contains(QStringLiteral("uvm_driver")));
		QVERIFY(ids.contains(QStringLiteral("uvm_monitor")));
		QVERIFY(ids.contains(QStringLiteral("uvm_scoreboard")));
		QVERIFY(ids.contains(QStringLiteral("uvm_sequence")));
		QCOMPARE(groups.size() >= 3, true);
	}

	void templateIdsAreUnique() {
		QSet<QString> seen;
		for (const HdlTemplate &entry : templates()) {
			QVERIFY2(!seen.contains(entry.id), qPrintable(entry.id));
			seen.insert(entry.id);
		}
	}

	void expandsHeaderVariables() {
		HdlTemplate header;
		header.text = QStringLiteral("// ${name} ${date} ${user} ${project} ${file}\n");
		QHash<QString, QString> variables;
		variables.insert(QStringLiteral("name"), QStringLiteral("top"));
		variables.insert(QStringLiteral("date"), QStringLiteral("2026-10-29"));
		variables.insert(QStringLiteral("user"), QStringLiteral("alice"));
		variables.insert(QStringLiteral("project"), QStringLiteral("demo"));
		variables.insert(QStringLiteral("file"), QStringLiteral("/p/top.sv"));
		const QString expanded = expandTemplate(header, QStringLiteral("ignored"), variables);
		QCOMPARE(expanded, QStringLiteral("// top 2026-10-29 alice demo /p/top.sv\n"));
	}

	void namedTemplatesExpandWithoutLeavingPlaceholders() {
		for (const HdlTemplate &entry : templates()) {
			const QString text = expandTemplate(entry, QStringLiteral("my_name"));
			QVERIFY2(!text.contains(QStringLiteral("${name}")), qPrintable(entry.id));
			if (entry.needsName)
				QVERIFY2(text.contains(QStringLiteral("my_name")), qPrintable(entry.id));
		}
	}

	void emptyNameFallsBackToExplicitPlaceholder() {
		const HdlTemplate *module = nullptr;
		for (const HdlTemplate &entry : templates()) {
			if (entry.id == QStringLiteral("module"))
				module = &entry;
		}
		QVERIFY(module != nullptr);
		const QString text = expandTemplate(*module, QString());
		QVERIFY(text.contains(QStringLiteral("module unnamed")));
	}

	void templatesKeepOneUndoInsertionShape() {
		// 模板文本以换行结束或至少非空，插入端据此拼块
		for (const HdlTemplate &entry : templates())
			QVERIFY2(!entry.text.isEmpty(), qPrintable(entry.id));
	}

	void userTemplatesMergeWithBuiltins() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("RTL")));
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("uvm")));
		const auto write = [&dir](const QString &relative, const QByteArray &text) {
			QFile file(QDir(dir.path()).filePath(relative));
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(text);
		};
		write(QStringLiteral("RTL/my_module.tmpl"), "module ${name};\nendmodule\n");
		write(QStringLiteral("uvm/my_test.tmpl"), "class ${name} extends uvm_test;\nendclass\n");
		write(QStringLiteral("plain.tmpl"), "// no placeholder\n");
		write(QStringLiteral("empty.tmpl"), "");

		QString error;
		reloadUserTemplates(dir.path(), &error);
		QVERIFY(!error.isEmpty()); // 空模板给出警告，但不影响其他条目

		const HdlTemplate *module = nullptr;
		const HdlTemplate *test = nullptr;
		const HdlTemplate *plain = nullptr;
		bool hasBuiltin = false;
		for (const HdlTemplate &entry : templates()) {
			hasBuiltin = hasBuiltin || entry.id == QStringLiteral("module");
			if (entry.title == QStringLiteral("my_module"))
				module = &entry;
			else if (entry.title == QStringLiteral("my_test"))
				test = &entry;
			else if (entry.title == QStringLiteral("plain"))
				plain = &entry;
		}
		QVERIFY(hasBuiltin);
		QVERIFY(module != nullptr);
		QCOMPARE(module->group, QStringLiteral("RTL"));
		QCOMPARE(module->needsName, true);
		QCOMPARE(expandTemplate(*module, QStringLiteral("foo")).contains(QStringLiteral("module foo;")),
			true);
		QVERIFY(test != nullptr);
		QCOMPARE(test->group, QStringLiteral("uvm"));
		QVERIFY(plain != nullptr);
		QCOMPARE(plain->group, QStringLiteral("自定义"));
		QCOMPARE(plain->needsName, false);
		QVERIFY(!templates().isEmpty());
		QVERIFY(userTemplatesError().contains(QStringLiteral("empty.tmpl")));

		// 恢复内置列表，避免影响同进程后续用例。
		reloadUserTemplates(QStringLiteral("/nonexistent-svedit-templates"));
		QVERIFY(userTemplatesError().isEmpty());
		for (const HdlTemplate &entry : templates())
			QVERIFY(!entry.id.startsWith(QStringLiteral("user:")));
	}

	void loadsSnippetsAlongsideTemplates() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("rtl")));
		QVERIFY(QDir(dir.path()).mkpath(QStringLiteral("uvm")));
		const auto write = [&dir](const QString &relative, const QByteArray &text) {
			QFile file(QDir(dir.path()).filePath(relative));
			if (!file.open(QIODevice::WriteOnly))
				return false;
			return file.write(text) == text.size();
		};
		QVERIFY(write(QStringLiteral("rtl/case.sv.snippet"),
			"case (${expr})\n>${label}: begin\n>>${body}\n>end\nendcase\n"));
		QVERIFY(write(QStringLiteral("rtl/always_ff.snippet"),
			"// svedit: lang=sv\nalways_ff @(posedge ${clk}) begin\n>${body}\nend\n"));
		QVERIFY(write(QStringLiteral("uvm/my_seq.tmpl"),
			"class ${name} extends uvm_sequence;\nendclass\n"));
		QString error;
		reloadUserTemplates(dir.path(), &error);
		QVERIFY2(error.isEmpty(), qPrintable(error));

		const QVector<HdlSnippet> &snippets = userSnippets();
		QCOMPARE(snippets.size(), 2);
		const HdlSnippet *caseSnippet = nullptr;
		const HdlSnippet *ffSnippet = nullptr;
		for (const HdlSnippet &snippet : snippets) {
			if (snippet.trigger == QStringLiteral("case"))
				caseSnippet = &snippet;
			else if (snippet.trigger == QStringLiteral("always_ff"))
				ffSnippet = &snippet;
		}
		QVERIFY(caseSnippet);
		QCOMPARE(caseSnippet->group, QStringLiteral("rtl"));
		QVERIFY(caseSnippet->language.isEmpty());
		QVERIFY(caseSnippet->text.contains(QStringLiteral("${expr}")));
		QVERIFY(ffSnippet);
		QCOMPARE(ffSnippet->language, QStringLiteral("sv"));
		QVERIFY(!ffSnippet->text.contains(QStringLiteral("svedit:")));
		QVERIFY(ffSnippet->text.startsWith(QStringLiteral("always_ff")));

		const HdlTemplate *user = nullptr;
		for (const HdlTemplate &entry : templates()) {
			if (entry.id == QStringLiteral("user:uvm/my_seq.tmpl"))
				user = &entry;
		}
		QVERIFY(user != nullptr);
		QCOMPARE(user->group, QStringLiteral("uvm"));
		QCOMPARE(templateTrigger(*user), QStringLiteral("my_seq"));
		QVERIFY(user->needsName);

		reloadUserTemplates(QStringLiteral("/nonexistent-svedit-templates"));
		QVERIFY(userSnippets().isEmpty());
	}

	void readmeIsCreatedOnceAndNeverOverwritten() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString templates = dir.filePath(QStringLiteral("templates"));
		QString error;
		QVERIFY2(ensureUserTemplateReadme(templates, &error), qPrintable(error));
		const QString readme = QDir(templates).filePath(QStringLiteral("README.md"));
		QVERIFY(QFileInfo::exists(readme));
		QFile file(readme);
		QVERIFY(file.open(QIODevice::ReadOnly));
		const QByteArray first = file.readAll();
		file.close();
		QVERIFY(first.contains(".snippet"));
		QVERIFY(first.contains("${name}"));

		QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
		file.write("自定义说明");
		file.close();
		QVERIFY(ensureUserTemplateReadme(templates, &error));
		QVERIFY(file.open(QIODevice::ReadOnly));
		QCOMPARE(file.readAll(), QByteArray("自定义说明"));
	}

	void exportsBuiltinsWithoutOverwritingUserFiles() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString root = dir.filePath(QStringLiteral("templates"));
		const QString templateFiles = QDir(root).filePath(QStringLiteral("templates"));
		const QString snippetFiles = QDir(root).filePath(QStringLiteral("snippets"));
		const TemplateExportResult first = exportBuiltinTemplates(root);
		QVERIFY(first.failed.isEmpty());
		int builtinCount = 0;
		for (const HdlTemplate &entry : templates()) {
			if (!entry.id.startsWith(QStringLiteral("user:")))
				++builtinCount;
		}
		QCOMPARE(first.written, builtinCount);
		QCOMPARE(first.skipped, 0);
		QCOMPARE(first.snippetsWritten, builtinSnippets().size());
		QCOMPARE(first.snippetsSkipped, 0);
		QVERIFY(QFileInfo::exists(QDir(root).filePath(QStringLiteral("README.md"))));
		QVERIFY(QFileInfo::exists(QDir(templateFiles).filePath(QStringLiteral("module.tmpl"))));
		QVERIFY(QFileInfo::exists(QDir(snippetFiles).filePath(QStringLiteral("case.snippet"))));
		QVERIFY(QFileInfo::exists(QDir(snippetFiles).filePath(QStringLiteral("always_ff.snippet"))));
		QVERIFY(QFileInfo::exists(QDir(snippetFiles).filePath(QStringLiteral("always.snippet"))));
		QVERIFY(!QFileInfo::exists(QDir(snippetFiles).filePath(QStringLiteral("module.snippet"))));

		QFile sv(QDir(snippetFiles).filePath(QStringLiteral("always_ff.snippet")));
		QVERIFY(sv.open(QIODevice::ReadOnly));
		QVERIFY(sv.readAll().startsWith("// svedit: lang=sv\n"));
		QFile vlog(QDir(snippetFiles).filePath(QStringLiteral("always.snippet")));
		QVERIFY(vlog.open(QIODevice::ReadOnly));
		QVERIFY(vlog.readAll().startsWith("// svedit: lang=verilog\n"));
		QFile common(QDir(snippetFiles).filePath(QStringLiteral("case.snippet")));
		QVERIFY(common.open(QIODevice::ReadOnly));
		QVERIFY(!common.readAll().startsWith("// svedit:"));

		QFile module(QDir(templateFiles).filePath(QStringLiteral("module.tmpl")));
		QVERIFY(module.open(QIODevice::WriteOnly | QIODevice::Truncate));
		module.write("// 用户修改");
		module.close();
		QFile snippet(QDir(snippetFiles).filePath(QStringLiteral("case.snippet")));
		QVERIFY(snippet.open(QIODevice::WriteOnly | QIODevice::Truncate));
		snippet.write("// 用户代码块");
		snippet.close();

		const TemplateExportResult second = exportBuiltinTemplates(root);
		QVERIFY(second.failed.isEmpty());
		QCOMPARE(second.written, 0);
		QCOMPARE(second.snippetsWritten, 0);
		QCOMPARE(second.skipped, first.written);
		QCOMPARE(second.snippetsSkipped, first.snippetsWritten);
		QVERIFY(module.open(QIODevice::ReadOnly));
		QCOMPARE(module.readAll(), QByteArray("// 用户修改"));
		QVERIFY(snippet.open(QIODevice::ReadOnly));
		QCOMPARE(snippet.readAll(), QByteArray("// 用户代码块"));
	}

	void defaultUserTemplateDirectoryFollowsStateDir() {
		QVERIFY(defaultUserTemplateDirectory().endsWith(QStringLiteral("/templates")));
	}
};

QTEST_MAIN(TestHdlTemplates)
#include "tst_hdl_templates.moc"
