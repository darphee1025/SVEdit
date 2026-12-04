// 文档服务测试：UTF-8 边界、EOL/BOM 保持、原子保存失败不破坏原文件。
#include "doc/DocumentService.h"

#include <QByteArray>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include <unistd.h>
#include <QtTest>

#include <sys/stat.h>
#include <sys/types.h>

using svedit::DocumentService;
using svedit::EncodingIssue;
using svedit::EncodingRepairEdit;
using svedit::ExternalCheck;
using svedit::LineEnding;
using svedit::LoadReport;

namespace {

QByteArray readAll(const QString &path) {
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return QByteArray();
	const QByteArray content = file.readAll();
	file.close();
	return content;
}

void writeText(const QString &path, const QByteArray &content) {
	QFile file(path);
	if (file.open(QIODevice::WriteOnly | QIODevice::Truncate))
		file.write(content);
}

void makeReadOnlyDir(const QString &dirPath) {
	::chmod(dirPath.toLocal8Bit().constData(), 0500);
}

void makeWritableDir(const QString &dirPath) {
	::chmod(dirPath.toLocal8Bit().constData(), 0700);
}

} // namespace

class TestDocumentService : public QObject {
	Q_OBJECT

private slots:
	void encodeHandlesEolBomAndMissingTrailingNewline() {
		const QString text = QStringLiteral("line1\nline2\n");

		QCOMPARE(DocumentService::encode(text, LineEnding::Lf, false, false),
			QByteArray("line1\nline2\n"));
		QCOMPARE(DocumentService::encode(text, LineEnding::CrLf, false, false),
			QByteArray("line1\r\nline2\r\n"));
		QCOMPARE(DocumentService::encode(text, LineEnding::Lf, true, false),
			QByteArray("\xEF\xBB\xBFline1\nline2\n"));
		QCOMPARE(DocumentService::encode(text, LineEnding::Lf, false, true),
			QByteArray("line1\nline2"));
		// 已含 CRLF 的文本不应产生 CRCRLF
		QCOMPARE(DocumentService::encode(QStringLiteral("a\r\nb\r\n"), LineEnding::CrLf, false, false),
			QByteArray("a\r\nb\r\n"));
	}

	void loadRecordsBomAndEolAndMissingNewline() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("sample.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("\xEF\xBB\xBFlogic a;\r\nlogic b;\r\nlogic c;");
		}

		DocumentService service;
		QString text;
		const LoadReport report = service.load(path, &text);
		QVERIFY2(report.ok, qPrintable(report.error));
		QCOMPARE(report.hadBom, true);
		QVERIFY2(report.lineEnding == LineEnding::CrLf, "应为 CRLF");
		QCOMPARE(report.trailingNewlineMissing, true);
		QCOMPARE(text.contains(QLatin1Char('\r')), false); // 内存文本统一为 LF
		QCOMPARE(text.count(QLatin1Char('\n')), 2);
	}

	void preparedLoadAppliesToAnotherDocument() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("prepared.sv"));
		writeText(path, QByteArray("\xEF\xBB\xBF") + "module m;\r\n// 中文\r\nendmodule");

		const svedit::PreparedLoad prepared = DocumentService::prepareLoad(path, true);
		QVERIFY(prepared.report.ok);
		QVERIFY(prepared.report.hadBom);
		QCOMPARE(prepared.report.lineEnding, LineEnding::CrLf);
		QVERIFY(prepared.report.trailingNewlineMissing);

		DocumentService target;
		QString text;
		const LoadReport report = target.applyLoad(prepared, &text);
		QVERIFY(report.ok);
		QCOMPARE(text, QStringLiteral("module m;\n// 中文\nendmodule"));
		QCOMPARE(target.filePath(), path);
		QVERIFY(!target.isDirty());
		const ExternalCheck check = target.checkExternal();
		QVERIFY(check.checked);
		QVERIFY(!check.changed);
	}

	void rejectsInvalidUtf8WithoutTouchingFile() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("broken.txt"));
		QByteArray broken("module m;\n");
		broken.append('\xFF');
		broken.append('\xFE');
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(broken);
		}

		DocumentService service;
		QString text;
		const LoadReport report = service.load(path, &text);
		QCOMPARE(report.ok, false);
		QVERIFY(report.error.contains(QStringLiteral("UTF-8")));
		QCOMPARE(text.isEmpty(), true);
		QCOMPARE(readAll(path), broken);

		// 失败加载后保存必须显式拒绝，不能把空内容写回原文件
		QString error;
		QCOMPARE(service.save(path, QString(), &error), false);
		QCOMPARE(readAll(path), broken);
	}

	void lossyLoadExposesIssuesAndBlocksSave() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("broken.sv"));
		const QByteArray broken("module m;\n// 8-PEL; 8+5\x81" "1\nendmodule\n");
		writeText(path, broken);

		DocumentService service;
		QString text;
		const LoadReport report = service.load(path, &text, true);
		QVERIFY2(report.ok, qPrintable(report.error));
		QVERIFY(report.lossy);
		QCOMPARE(report.decodedAsUtf8, false);
		QCOMPARE(report.encodingIssues.size(), 1);
		QVERIFY(text.contains(QStringLiteral("8+5")));
		QVERIFY(text.contains(QChar(0xFFFD)));
		QVERIFY(service.isLossy());
		QCOMPARE(service.mayOverwrite(path), false);

		// 只读视图直接保存必须被拦下，原文件保持原样
		QString error;
		QCOMPARE(service.saveCurrent(text, &error), false);
		QVERIFY(error.contains(QStringLiteral("UTF-8")));
		QCOMPARE(readAll(path), broken);

		// 严格加载（其他调用方）仍然拒绝
		QCOMPARE(service.load(path, &text).ok, false);
	}

	void repairAndSaveOverwritesOriginalAndOptionallyBacksUp() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("broken.sv"));
		const QByteArray broken("module m;\n// 8-PEL; 8+5\x81" "1\nendmodule\n");
		writeText(path, broken);

		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text, true).lossy);
		const QVector<EncodingIssue> issues = service.lastLoad().encodingIssues;
		QCOMPARE(issues.size(), 1);
		const QString backup = dir.filePath(QStringLiteral("broken.sv.bak"));
		QString error;
		QString warning;
		QVERIFY2(service.repairAndSave(
			{{issues.at(0).byteOffset, issues.at(0).byteLength, QStringLiteral("×")}},
			backup, &error, false, &warning),
			qPrintable(error));
		QCOMPARE(readAll(backup), broken);
		QCOMPARE(readAll(path),
			QByteArray("module m;\n// 8-PEL; 8+5×1\nendmodule\n"));
		QVERIFY(!service.isLossy());
		QVERIFY(service.mayOverwrite(path));
		QCOMPARE(service.lastLoad().encodingIssues.size(), 0);

		// 修复后成为普通 UTF-8 文档，可以正常保存
		QVERIFY2(service.saveCurrent(QString::fromUtf8(readAll(path)), &error),
			qPrintable(error));
	}

	void repairAndSavePreservesBomAndCrLf() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("bom.sv"));
		const QByteArray broken("\xEF\xBB\xBF" "a;\r\n// x\x81" "y\r\n");
		writeText(path, broken);

		DocumentService service;
		QString text;
		const LoadReport report = service.load(path, &text, true);
		QVERIFY(report.ok);
		QVERIFY(report.lossy);
		QVERIFY(report.hadBom);
		QCOMPARE(report.lineEnding, LineEnding::CrLf);
		const EncodingIssue issue = report.encodingIssues.first();
		QString error;
		QVERIFY2(service.repairAndSave(
			{{issue.byteOffset, issue.byteLength, QStringLiteral("?")}}, QString(), &error),
			qPrintable(error));
		const QByteArray repaired = readAll(path);
		QVERIFY(repaired.startsWith("\xEF\xBB\xBF"));
		QCOMPARE(repaired, QByteArray("\xEF\xBB\xBF" "a;\r\n// x?y\r\n"));
	}

	void repairAndSaveRejectsExternalChangeUnlessForced() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("changed.sv"));
		writeText(path, QByteArray("a\x81" "b\n"));

		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text, true).lossy);
		const EncodingIssue issue = service.lastLoad().encodingIssues.first();
		writeText(path, QByteArray("external\r\n"));

		QString error;
		QCOMPARE(service.repairAndSave(
			{{issue.byteOffset, issue.byteLength, QStringLiteral("?")}}, QString(), &error), false);
		QVERIFY(error.contains(QStringLiteral("磁盘版本已变化")));
		QCOMPARE(readAll(path), QByteArray("external\r\n"));

		QVERIFY2(service.repairAndSave(
			{{issue.byteOffset, issue.byteLength, QStringLiteral("?")}}, QString(), &error, true),
			qPrintable(error));
		QCOMPARE(readAll(path), QByteArray("a?b\n"));
	}

	void repairAndSaveRejectsReadOnlyAndExistingBackup() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("ro.sv"));
		writeText(path, QByteArray("a\x81" "b\n"));
		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text, true).lossy);
		const EncodingIssue issue = service.lastLoad().encodingIssues.first();

		const QString backup = dir.filePath(QStringLiteral("ro.sv.bak"));
		writeText(backup, QByteArray("do not overwrite"));
		QString error;
		QCOMPARE(service.repairAndSave(
			{{issue.byteOffset, issue.byteLength, QStringLiteral("?")}}, backup, &error), false);
		QVERIFY(error.contains(QStringLiteral("备份文件已存在")));
		QCOMPARE(readAll(path), QByteArray("a\x81" "b\n"));
		QCOMPARE(readAll(backup), QByteArray("do not overwrite"));

		::chmod(path.toLocal8Bit().constData(), 0444);
		QCOMPARE(service.repairAndSave(
			{{issue.byteOffset, issue.byteLength, QStringLiteral("?")}}, QString(), &error), false);
		QVERIFY(error.contains(QStringLiteral("文件只读")));
		::chmod(path.toLocal8Bit().constData(), 0644);
	}

	void saveRoundTripsChineseContent() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("fifo.sv"));
		const QString content = QStringLiteral("// 中文注释：复位后清零\nmodule fifo (input logic clk);\nendmodule\n");

		DocumentService service;
		QString error;
		QVERIFY(service.save(path, content, &error));

		QString loaded;
		const LoadReport report = service.load(path, &loaded);
		QVERIFY2(report.ok, qPrintable(report.error));
		QCOMPARE(loaded, content);
		QCOMPARE(readAll(path), content.toUtf8());
	}

	void saveFailureKeepsOriginalContent() {
		// 本用例靠"只读目录让保存失败"来验证不破坏原文件；root 不受目录权限约束，
		// 保存会真的成功，断言前提不成立。容器里以 root 构建时明确跳过，
		// 真实覆盖由非 root 账户跑同一测试提供（AT-17 本来就要求非 root）。
		if (getuid() == 0)
			QSKIP("以 root 运行时目录权限不生效，无法验证保存失败路径");

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		makeReadOnlyDir(dir.path());

		const QString path = dir.filePath(QStringLiteral("existing.v"));
		QString error;
		DocumentService service;
		QCOMPARE(service.save(path, QStringLiteral("new content\n"), &error), false);
		QVERIFY(!error.isEmpty());
		QCOMPARE(QFile::exists(path), false); // 目标原本不存在，失败后也不应留下文件

		makeWritableDir(dir.path());
		QVERIFY(service.save(path, QStringLiteral("original\n"), &error));
		makeReadOnlyDir(dir.path());

		QCOMPARE(service.save(path, QStringLiteral("changed\n"), &error), false);
		QCOMPARE(readAll(path), QByteArray("original\n"));
		makeWritableDir(dir.path());
	}

	void readOnlyTargetIsRejectedBeforeWriting() {
		if (getuid() == 0)
			QSKIP("以 root 运行时只读权限不生效，无法验证拒绝路径");

		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("locked.sv"));
		writeText(path, "original\n");
		QVERIFY(::chmod(path.toLocal8Bit().constData(), 0444) == 0);

		DocumentService service;
		QString loaded;
		const LoadReport report = service.load(path, &loaded);
		QVERIFY2(report.ok, qPrintable(report.error));

		QString error;
		QCOMPARE(service.save(path, QStringLiteral("changed\n"), &error), false);
		QVERIFY2(error.contains(QStringLiteral("只读")), qPrintable(error));
		QCOMPARE(readAll(path), QByteArray("original\n"));
		struct stat info {};
		QVERIFY(::stat(path.toLocal8Bit().constData(), &info) == 0);
		QCOMPARE(info.st_mode & 0777, 0444);

		::chmod(path.toLocal8Bit().constData(), 0644);
	}

	/// 软链接：保存必须"写穿"到目标，链接本身保留（QSaveFile 的实测行为，锁定它）
	void symlinkSaveWritesThroughAndKeepsLink() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString target = dir.filePath(QStringLiteral("real.sv"));
		const QString link = dir.filePath(QStringLiteral("link.sv"));
		writeText(target, "v1\n");
#ifndef Q_OS_UNIX
		QSKIP("需要符号链接");
#else
		QVERIFY(QFile::link(target, link)); // QFile::link 在 Unix 上创建的是符号链接

		DocumentService service;
		QString text;
		QVERIFY(service.load(link, &text).ok);
		QCOMPARE(text, QStringLiteral("v1\n"));

		QString error;
		QString warning;
		QVERIFY2(service.save(link, QStringLiteral("v2\n"), &error, false, &warning), qPrintable(error));
		QVERIFY(QFileInfo(link).isSymLink());
		QCOMPARE(readAll(target), QByteArray("v2\n"));
		QVERIFY2(warning.isEmpty(), qPrintable(warning)); // 软链接不属于硬链接告警
#endif
	}

	/// 多硬链接：原子保存会换 inode 断开链接；保存成功但必须给出明确告警
	void hardLinkSaveReportsBrokenLink() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString a = dir.filePath(QStringLiteral("a.sv"));
		const QString b = dir.filePath(QStringLiteral("b.sv"));
		writeText(a, "v1\n");
#ifndef Q_OS_UNIX
		QSKIP("需要硬链接支持");
#else
		QVERIFY(::link(QFile::encodeName(a).constData(), QFile::encodeName(b).constData()) == 0);
		struct stat before;
		QVERIFY(::stat(QFile::encodeName(b).constData(), &before) == 0);
		QCOMPARE(static_cast<int>(before.st_nlink), 2);

		DocumentService service;
		QString text;
		QVERIFY(service.load(b, &text).ok);
		QString error;
		QString warning;
		QVERIFY2(service.save(b, QStringLiteral("v2\n"), &error, false, &warning), qPrintable(error));
		QVERIFY2(warning.contains(QStringLiteral("硬链接")), qPrintable(warning));
		QVERIFY2(warning.contains(QStringLiteral("2")), qPrintable(warning));
		QCOMPARE(readAll(b), QByteArray("v2\n"));
		QCOMPARE(readAll(a), QByteArray("v1\n")); // 另一名字保留旧内容，这正是告警存在的原因
#endif
	}

	void normalFileSaveHasNoLinkWarning() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("plain.sv"));
		writeText(path, "v1\n");
		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text).ok);
		QString error;
		QString warning;
		QVERIFY(service.save(path, QStringLiteral("v2\n"), &error, false, &warning));
		QVERIFY2(warning.isEmpty(), qPrintable(warning));
	}

	void crlfBomAndMissingTrailingNewlineSurviveRoundTrip() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("keep.sv"));
		const QByteArray original = "\xEF\xBB\xBFlogic a;\r\nlogic b;\r\nlogic c;";
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(original);
		}

		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text).ok);
		QString error;
		QVERIFY(service.save(path, text, &error));
		QCOMPARE(readAll(path), original); // 单纯打开保存不得改变字节
	}

	void loneCrLineEndingIsPreserved() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("legacy.txt"));
		const QByteArray original("alpha\rbeta\rgamma");
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write(original);
		}

		DocumentService service;
		QString text;
		const LoadReport report = service.load(path, &text);
		QVERIFY(report.ok);
		QVERIFY2(report.lineEnding == LineEnding::Cr, "应为 CR");
		QCOMPARE(text, QStringLiteral("alpha\nbeta\ngamma"));

		QString error;
		QVERIFY(service.save(path, text, &error));
		QCOMPARE(readAll(path), original);
	}

	void externalContentChangeBlocksSaveUnlessForced() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("conflict.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module disk_v1;\n");
		}

		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text).ok);
		QCOMPARE(service.checkExternal().changed, false);

		// 外部改写磁盘内容
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module disk_v2_by_other;\n");
		}
		const ExternalCheck external = service.checkExternal();
		QCOMPARE(external.changed, true);
		QCOMPARE(external.missing, false);

		QString error;
		QCOMPARE(service.save(path, QStringLiteral("module mine;\n"), &error), false);
		QVERIFY(error.contains(QStringLiteral("磁盘版本已变化")));
		QCOMPARE(readAll(path), QByteArray("module disk_v2_by_other;\n")); // 未被覆盖

		QVERIFY(service.save(path, QStringLiteral("module mine;\n"), &error, true));
		QCOMPARE(readAll(path), QByteArray("module mine;\n"));
		QCOMPARE(service.checkExternal().changed, false); // 保存后基准已更新
	}

	void touchWithoutContentChangeIsNotAConflict() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("touched.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module same;\n");
		}

		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text).ok);

		QFile touch(path);
		QVERIFY(touch.open(QIODevice::ReadWrite));
		QVERIFY(touch.setFileTime(QFileInfo(path).lastModified().addSecs(120),
			QFileDevice::FileModificationTime));
		touch.close();

		const ExternalCheck external = service.checkExternal();
		QCOMPARE(external.changed, false);
		QCOMPARE(external.touchedOnly, true);

		QString error;
		QVERIFY(service.save(path, QStringLiteral("module edited;\n"), &error)); // 允许保存
	}

	void externallyDeletedFileIsReported() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("vanished.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module gone;\n");
		}

		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text).ok);
		QVERIFY(QFile::remove(path));

		const ExternalCheck external = service.checkExternal();
		QCOMPARE(external.missing, true);
		QCOMPARE(external.changed, true);
		QVERIFY(external.detail.contains(QStringLiteral("删除")));
	}

	void dirtyFlagEmitsAndClearsOnSave() {
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		DocumentService service;
		QSignalSpy spy(&service, &DocumentService::dirtyChanged);
		service.setDirty(true);
		service.setDirty(true); // 重复设置不应再次发信号
		QCOMPARE(spy.count(), 1);
		service.markClean();
		QCOMPARE(spy.count(), 2);
		QCOMPARE(service.isDirty(), false);
	}

	void crlfMissingTrailingNewlineSurvivesEditorAddedNewline() {
		// 原文件无结尾换行 + 用户在编辑器补了回车：落盘必须还原为
		// 无结尾换行，且 CRLF 只截 2 字节，不能留下孤立的 '\r'。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("chop.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("a\r\nb");
		}

		DocumentService service;
		QString text;
		QVERIFY(service.load(path, &text).ok);
		QString error;
		const QString edited = text + QLatin1Char('\n'); // 编辑器补的回车
		QVERIFY(service.save(path, edited, &error));
		QCOMPARE(readAll(path), QByteArray("a\r\nb"));
	}

	void loadFailureKeepsPreviousEolRecord() {
		// 已打开的 CRLF 文档重载失败（非 UTF-8）后，lastLoad 仍保留
		// 原文件的行尾/BOM 记录；被默认 LF/无 BOM 覆盖会把行尾静默改写。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString good = dir.filePath(QStringLiteral("good.sv"));
		const QString bad = dir.filePath(QStringLiteral("bad.bin"));
		{
			QFile file(good);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("\xEF\xBB\xBFmodule m;\r\nendmodule\r\n");
		}
		{
			QFile file(bad);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("\xFF\xFE");
		}

		DocumentService service;
		QString text;
		QVERIFY(service.load(good, &text).ok);
		const QString before = text;
		const LoadReport failed = service.load(bad, &text);
		QCOMPARE(failed.ok, false);
		QCOMPARE(text, before); // 失败加载不产生半加载内容，outText 保持原值
		QVERIFY2(service.lastLoad().lineEnding == LineEnding::CrLf,
			"失败加载不得清掉上次成功的行尾记录");
		QCOMPARE(service.lastLoad().hadBom, true);
	}

	void adoptDiskBaselineEnablesExternalProtection() {
		// 崩溃恢复的标签未经 load()：adoptDiskBaseline 后应有外部修改保护，
		// 磁盘被他人改写时保存被拒绝，而不是无确认覆盖。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("recovered.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module v1;\r\nendmodule\r\n");
		}

		DocumentService service;
		service.setFilePath(path);
		QVERIFY(service.adoptDiskBaseline());
		QVERIFY2(service.lastLoad().lineEnding == LineEnding::CrLf,
			"基准应按磁盘字节识别行尾");

		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("module v2_by_other;\r\nendmodule\r\n");
		}
		QString error;
		QCOMPARE(service.saveCurrent(QStringLiteral("module mine;\n"), &error), false);
		QVERIFY(error.contains(QStringLiteral("磁盘版本已变化")));

		// 磁盘未再变化时按磁盘行尾保存（恢复 CRLF，而非默认 LF）
		QVERIFY(service.saveCurrent(QStringLiteral("module mine;\n"), &error, true));
		QCOMPARE(readAll(path), QByteArray("module mine;\r\n"));
	}

	void adoptDiskBaselinePreservesCrOnlyTrailingNewline() {
		// CR-only 文件以 '\r' 结尾；结尾换行判断不能只看 '\n'，
		// 否则保存时会把最后一个 '\r' 当编辑器补的换行截掉。
		QTemporaryDir dir;
		QVERIFY(dir.isValid());
		const QString path = dir.filePath(QStringLiteral("cr.sv"));
		{
			QFile file(path);
			QVERIFY(file.open(QIODevice::WriteOnly));
			file.write("a\rb\r");
		}

		DocumentService service;
		service.setFilePath(path);
		QVERIFY(service.adoptDiskBaseline());
		QCOMPARE(service.lastLoad().lineEnding, LineEnding::Cr);
		QCOMPARE(service.lastLoad().trailingNewlineMissing, false);

		QString error;
		QVERIFY(service.saveCurrent(QStringLiteral("a\nb\n"), &error, true));
		QCOMPARE(readAll(path), QByteArray("a\rb\r"));
	}
};

QTEST_GUILESS_MAIN(TestDocumentService)
#include "tst_document_service.moc"
