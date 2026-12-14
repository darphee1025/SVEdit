#include <QMessageBox>
#include <QTemporaryFile>
#include "compat/StateDirectory.h"
#include "app/ButtonFocusStyle.h"
#include "app/MainWindow.h"
#include "app/QtMessageFilter.h"
#include "app/Version.h"
#include "resources/AppIcon.h"
#include "resources/BundledFont.h"
#include "resources/ResourcePaths.h"
#include "resources/UserFonts.h"

#include <QApplication>
#include <QDateTime>
#include <QFileInfo>
#ifdef Q_OS_MACOS
#include <QFileOpenEvent>
#include "app/StartupDialog.h"
class MacApplication final : public QApplication {
public:
	using QApplication::QApplication;
	svedit::MainWindow *editor = nullptr;
	QStringList pending;
protected:
	bool event(QEvent *event) override {
		if (event->type() != QEvent::FileOpen)
			return QApplication::event(event);
		const QString path = static_cast<QFileOpenEvent *>(event)->file();
		if (path.isEmpty())
			return false;
		if (!editor)
			pending.append(path);
		else {
			editor->setStartupChooserEnabled(false);
			// Finder can deliver FileOpen after the startup chooser entered exec().
			if (auto *chooser = editor->findChild<svedit::StartupDialog *>())
				chooser->reject();
			editor->openPathOrWorkspace(path);
			editor->raise();
			editor->activateWindow();
		}
		return true;
	}
};
#endif

#include <cstdio>
#include <QPixmap>
#include <QTimer>
#include <QTextStream>

#include <cstdlib>

using svedit::BundledFont;
using svedit::MainWindow;
using svedit::ResourcePaths;

int main(int argc, char *argv[]) {
	// 供 AT-18 计时使用：进程起点；只有设置 SVEDIT_TIMING 时才输出，正常使用无额外开销。
	const qint64 processStartMs = QDateTime::currentMSecsSinceEpoch();
#ifdef Q_OS_MACOS
	MacApplication application(argc, argv);
#else
	QApplication application(argc, argv);
#endif
#ifdef Q_OS_WIN
	{
		const QDir data(svedit::stateDirectoryOverride());
		QTemporaryFile probe(data.filePath(QStringLiteral(".write-XXXXXX")));
		if (!data.mkpath(".") || !probe.open()) {
			QMessageBox::critical(nullptr, "SVEdit", QStringLiteral("无法写入 %1，请将软件解压到可写目录。").arg(data.path()));
			return 1;
		}
	}
#endif
	// 必须在任何控件创建之前装：Qt6 + deepin chameleon 会把焦点圈画到按钮文字上，
	// 圈要在应用样式这一层掐掉（见 app/ButtonFocusStyle.h）。Qt5 基线不动。
	svedit::installButtonFocusRingSuppressStyle();
	application.setProperty("sveditProcessStartMs", processStartMs);
	QCoreApplication::setApplicationName(QStringLiteral("SVEdit"));
	QCoreApplication::setOrganizationName(QStringLiteral("svedit"));
	QCoreApplication::setApplicationVersion(svedit::versionString());
	// 与桌面启动项 svedit-qt6.desktop 对齐，DDE/Wayland 用同一份应用图标归组。
	QGuiApplication::setDesktopFileName(QStringLiteral("svedit-qt6"));
	QApplication::setWindowIcon(svedit::AppIcon::icon());

	// 文件树/工程面板会创建 QFileSystemModel；Qt5 的 POSIX collation 后端随即打印三条
	// “不支持区域/大小写/数字排序”的固定警告。过滤器只丢这三条原文，其余日志照常输出。
	svedit::installQtMessageFilter();

	// 在读取设置、创建编辑器之前注册用户字体，保证选中的自定义字体可直接生效。
	svedit::UserFonts::rescan();

	MainWindow window;
	window.resize(1180, 760);
	window.show();

	if (qEnvironmentVariableIsSet("SVEDIT_TIMING")) {
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		fprintf(stderr, "TIMING startup app+window=%lldms shown=%lldms\n",
			static_cast<long long>(now - processStartMs),
			static_cast<long long>(now - processStartMs));
		fflush(stderr);
	}

	const QStringList arguments = QCoreApplication::arguments();
	QString projectPath;
	QString fileListPath;
	QString compareLeft;
	QString compareRight;
	QString compareDirLeft;
	QString compareDirRight;
	QStringList positional;
#ifdef Q_OS_MACOS
	application.editor = &window;
	positional.swap(application.pending);
#endif
	for (int i = 1; i < arguments.size(); ++i) {
		const QString &argument = arguments.at(i);
		if (argument == QStringLiteral("--builtin-pinyin")) {
			window.enableBuiltinPinyin();
		} else if (argument == QStringLiteral("--project") && i + 1 < arguments.size()) {
			projectPath = arguments.at(++i);
		} else if (argument == QStringLiteral("--filelist") && i + 1 < arguments.size()) {
			fileListPath = arguments.at(++i);
		} else if ((argument == QStringLiteral("--compare")
			|| argument == QStringLiteral("-compare")
			|| argument == QStringLiteral("--diff")
			|| argument == QStringLiteral("-diff")) && i + 2 < arguments.size()) {
			compareLeft = arguments.at(++i);
			compareRight = arguments.at(++i);
		} else if ((argument == QStringLiteral("--compare-dir")
			|| argument == QStringLiteral("-compare-dir")) && i + 2 < arguments.size()) {
			compareDirLeft = arguments.at(++i);
			compareDirRight = arguments.at(++i);
		} else if (!argument.startsWith(QStringLiteral("-"))) {
			positional.append(argument);
		}
	}

	// 命令行已明确指定内容时不再弹启动选择窗口（目录参数也算明确指定）。
	if (!projectPath.isEmpty() || !fileListPath.isEmpty() || !positional.isEmpty()
		|| (!compareLeft.isEmpty() && !compareRight.isEmpty())
		|| (!compareDirLeft.isEmpty() && !compareDirRight.isEmpty())) {
		window.setStartupChooserEnabled(false);
	}

	QString projectError;
	if (!projectPath.isEmpty() && !window.openProject(projectPath, &projectError))
		fprintf(stderr, "PROJECT load failed: %s\n", qUtf8Printable(projectError));
	if (!fileListPath.isEmpty() && !window.openFileList(fileListPath, &projectError))
		fprintf(stderr, "PROJECT load failed: %s\n", qUtf8Printable(projectError));

	for (const QString &argument : positional) {
		if (!window.openPathOrWorkspace(argument))
			fprintf(stderr, "svedit: 无法打开路径：%s\n", qUtf8Printable(argument));
	}
	if (!compareLeft.isEmpty() && !compareRight.isEmpty())
		window.openCompare(compareLeft, compareRight);
	if (!compareDirLeft.isEmpty() && !compareDirRight.isEmpty())
		window.openFolderCompare(compareDirLeft, compareDirRight);

	// SVEDIT_DIAG=1：把字体诊断打印到标准输出，便于跨环境对比证据。
	if (qEnvironmentVariableIsSet("SVEDIT_DIAG")) {
		QTextStream out(stdout);
		out << BundledFont::diagnosticsText(12) << Qt::endl;
		out << "resource root: " << ResourcePaths::root() << Qt::endl;
	}

	// SVEDIT_EXIT_AFTER_MS：自动化冒烟用，到时退出（offscreen 环境）。
	if (qEnvironmentVariableIsSet("SVEDIT_EXIT_AFTER_MS")) {
		const int ms = qEnvironmentVariableIntValue("SVEDIT_EXIT_AFTER_MS");
		QTimer::singleShot(ms > 0 ? ms : 3000, &application, &QApplication::quit);
	}

	// SVEDIT_SNAPSHOT=/path.png：到时抓取窗口，作为跨环境显示验收的证据文件。
	if (qEnvironmentVariableIsSet("SVEDIT_SNAPSHOT")) {
		const QString path = qEnvironmentVariable("SVEDIT_SNAPSHOT");
		const int delay = qEnvironmentVariableIsSet("SVEDIT_SNAPSHOT_MS")
			? qEnvironmentVariableIntValue("SVEDIT_SNAPSHOT_MS") : 1200;
		QTimer::singleShot(delay > 0 ? delay : 1200, [&window, path] {
			const QPixmap pixmap = window.grab();
			if (pixmap.isNull() || !pixmap.save(path))
				qWarning("SVEDIT_SNAPSHOT: 抓取窗口失败 %s", qPrintable(path));
		});
	}

	return application.exec();
}
