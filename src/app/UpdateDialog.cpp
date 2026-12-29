#include "app/UpdateDialog.h"
#include "app/Version.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace svedit {
namespace {
constexpr int metadataLimit = 2 * 1024 * 1024;
const QString latest = QStringLiteral("https://api.github.com/repos/darphee1025/SVEdit/releases/latest");
QString sizeText(qint64 bytes) {
	return QString::number(bytes / 1048576.0, 'f', 1) + " MiB";
}
}

UpdateDialog::UpdateDialog(QWidget *parent, std::function<bool()> prepareInstall)
	: QDialog(parent), m_prepare(std::move(prepareInstall)) {
	setWindowTitle("检查更新");
	setAttribute(Qt::WA_DeleteOnClose);
	resize(580, 420);
	auto *layout = new QVBoxLayout(this);
	layout->addWidget(new QLabel("SVEdit  ·  当前版本 " + versionString(), this));
	m_status = new QLabel(this);
	m_status->setObjectName("updateStatus");
	m_status->setWordWrap(true);
	m_status->setTextFormat(Qt::PlainText);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	layout->addWidget(m_status);
	m_notes = new QPlainTextEdit(this);
	m_notes->setReadOnly(true);
	m_notes->setPlaceholderText("此处显示 GitHub 正式版更新说明");
	layout->addWidget(m_notes, 1);
	m_progress = new QProgressBar(this);
	layout->addWidget(m_progress);
	auto *buttons = new QHBoxLayout;
	auto *retry = new QPushButton("重新检查", this);
	m_download = new QPushButton("下载并更新", this);
	m_download->setObjectName("downloadUpdate");
	m_download->setEnabled(false);
	auto *cancel = new QPushButton("关闭", this);
	buttons->addWidget(retry);
	buttons->addStretch();
	buttons->addWidget(m_download);
	buttons->addWidget(cancel);
	layout->addLayout(buttons);
	m_timer = new QTimer(this);
	connect(retry, &QPushButton::clicked, this, [this] { check(false); });
	connect(cancel, &QPushButton::clicked, this, &UpdateDialog::reject);
	connect(m_download, &QPushButton::clicked, this, &UpdateDialog::download);
	connect(&m_process, &QProcess::stateChanged, this, [retry, cancel](QProcess::ProcessState state) {
		retry->setEnabled(state == QProcess::NotRunning);
		cancel->setText(state == QProcess::NotRunning ? "关闭" : "取消");
	});
	connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
		if (error == QProcess::FailedToStart)
			fail("无法启动系统工具 " + m_process.program() + "：" + m_process.errorString());
	});
	connect(&m_process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, &UpdateDialog::finish);
	connect(m_timer, &QTimer::timeout, this, [this] {
		if (m_step != Step::Download && m_step != Step::Check) return;
		const auto received = QFileInfo(m_path).size();
		if (received > (m_step == Step::Check ? metadataLimit : m_release.size)) {
			m_process.kill();
			fail("收到的数据超过预期大小，已取消。");
		} else if (m_step == Step::Download) {
			m_progress->setValue(int(received * 100 / m_release.size));
		}
	});
}

UpdateDialog::~UpdateDialog() {
	m_process.disconnect(this);
	if (m_process.state() != QProcess::NotRunning) {
		m_process.kill();
		m_process.waitForFinished(2000);
	}
}

void UpdateDialog::reject() {
	m_step = Step::Idle;
	if (m_process.state() != QProcess::NotRunning) m_process.kill();
	QDialog::reject();
}

void UpdateDialog::present() {
	m_background = false;
	show();
	raise();
	activateWindow();
}

void UpdateDialog::check(bool automatic) {
	if (m_step != Step::Idle) return;
	m_background = automatic;
	if (!automatic) present();
	m_notes->clear();
	m_download->setEnabled(false);
	m_stage.reset();
	m_release = {};
	m_temp = std::make_unique<QTemporaryDir>();
	if (!m_temp->isValid()) {
		fail("无法创建临时下载目录。");
		return;
	}
	m_path = m_temp->filePath("release.json");
	m_status->setText("正在查询 GitHub 正式发布版本…");
	run(Step::Check, updates::curlPath(), updates::curlArguments(latest, metadataLimit, true));
}

void UpdateDialog::run(Step step, const QString &program, QStringList args) {
	m_step = step;
	m_progress->show();
	m_progress->setRange(0, step == Step::Download ? 100 : 0);
	m_progress->setValue(0);
	const bool fetching = step == Step::Check || step == Step::Download;
	auto env = QProcessEnvironment::systemEnvironment();
	// 不让便携包的运行库和用户 tar 参数改变系统工具的加载与解包行为。
	for (const auto *key : {"LD_LIBRARY_PATH", "QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH",
		"SVEDIT_RESOURCE_DIR", "TAR_OPTIONS"})
		env.remove(key);
	m_process.setProcessEnvironment(env);
	m_process.setWorkingDirectory(m_temp->path());
	m_process.setStandardOutputFile(fetching ? m_path : QProcess::nullDevice());
	m_timer->start(200);
	m_process.start(program, args);
}

void UpdateDialog::fail(const QString &message) {
	m_timer->stop();
	m_step = Step::Idle;
	m_progress->hide();
	m_status->setText(message);
	m_stage.reset();
	if (m_background) {
		emit backgroundError(message);
		deleteLater();
	}
}

void UpdateDialog::finish(int code, QProcess::ExitStatus status) {
	m_timer->stop();
	const Step step = m_step;
	m_step = Step::Idle;
	if (step == Step::Idle) return;
	m_progress->hide();
	if (code != 0 || status != QProcess::NormalExit) {
		const QString detail = QString::fromLocal8Bit(m_process.readAllStandardError()).left(400).trimmed();
		const auto reason = step == Step::Check || step == Step::Download
			? QString("无法访问 GitHub，请检查网络、代理或访问限制") : QString("解包或应用校验失败");
		fail(reason + QString("（%1）\n").arg(code) + detail);
		return;
	}
	if (step == Step::Check) {
		QFile data(m_path);
		if (!data.open(QIODevice::ReadOnly) || data.size() > metadataLimit) {
			fail("无法读取发布信息或数据过大。");
			return;
		}
		m_release = updates::parseLatest(data.readAll(), versionString(), m_package);
		m_notes->setPlainText(m_release.notes);
		const QString title = m_release.tag.isEmpty() ? QString() : "最新正式版 " + m_release.tag + "\n";
		if (!m_release.error.isEmpty()) {
			fail(title + m_release.error);
			return;
		}
		if (!m_release.newer) {
			m_status->setText(title + "没有更新的正式版本。");
			if (m_background) deleteLater();
			return;
		}
		m_status->setText(title + m_release.name + "  ·  " + sizeText(m_release.size));
		m_download->setEnabled(true);
		if (m_background) present();
	} else if (step == Step::Download) {
		if (!updates::verifyFile(m_path, m_release)) {
			fail("文件大小或 SHA-256 校验失败，禁止安装。");
			return;
		}
		install();
	} else if (step == Step::Extract && m_package == updates::Package::MacArm) {
		run(Step::VerifyApp, "/usr/bin/codesign", {"--verify", "--deep", "--strict", m_stage->filePath("SVEdit.app")});
	} else {
		launch();
	}
}

void UpdateDialog::download() {
	if (m_step != Step::Idle || !m_release.available()) return;
	m_download->setEnabled(false);
	m_path = m_temp->filePath(m_release.name);
	m_status->setText("正在下载 " + m_release.name + "  ·  " + sizeText(m_release.size));
	run(Step::Download, updates::curlPath(), updates::curlArguments(m_release.url, m_release.size, false));
}

void UpdateDialog::install() {
	m_status->setText("SHA-256 校验通过。");
	if (m_package == updates::Package::Deb) {
		if (QMessageBox::question(this, "系统安装", "是否保存文档并交给系统安装器？安装完成后请重新启动 SVEdit。",
			QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes || !m_prepare()) return;
		const auto dest = QFileDialog::getSaveFileName(this, "保存 DEB 到新文件",
			QDir(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)).filePath(m_release.name), "DEB (*.deb)");
		if (dest.isEmpty()) return;
		if (!dest.endsWith(".deb", Qt::CaseInsensitive) || !QFile::copy(m_path, dest)) {
			fail("请指定未被占用的新 .deb 文件。");
			return;
		}
		if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dest))) {
			fail("无法启动系统安装器，请手动打开 " + dest);
			return;
		}
		m_status->setText("已交给系统安装器。请确认安装结果后重新启动。");
		return;
	}
#ifdef Q_OS_MACOS
	const auto parent = updates::macInstallDirectory(QCoreApplication::applicationDirPath(),
		"/Applications", QDir::home().filePath("Applications"));
	if (!QDir().mkpath(parent)) {
		fail("无法创建应用目录：" + parent);
		return;
	}
	const auto pattern = QStringLiteral(".svedit-update-XXXXXX");
#else
	const auto parent = QFileDialog::getExistingDirectory(this, "选择安装位置，将新建独立目录并保留旧版", QDir::homePath());
	if (parent.isEmpty()) {
		m_download->setEnabled(true);
		return;
	}
	const auto pattern = "SVEdit-" + m_release.tag + "-XXXXXX";
#endif
	if (!updates::verifyFile(m_path, m_release)) {
		fail("安装包在选择目录期间发生变化，请重新下载。");
		return;
	}
	m_stage = std::make_unique<QTemporaryDir>(QDir(parent).filePath(pattern));
	if (!m_stage->isValid()) {
		fail("无法在此位置创建更新目录，请检查写入权限：" + parent);
		return;
	}
	m_status->setText("正在解包并校验新版应用…");
	if (m_package == updates::Package::MacArm) {
		run(Step::Extract, "/usr/bin/ditto", {"-x", "-k", m_path, m_stage->path()});
	} else {
#ifdef Q_OS_WIN
		const auto tar = QDir(qEnvironmentVariable("SystemRoot")).filePath("System32/tar.exe");
#else
		const auto tar = QStringLiteral("/bin/tar");
#endif
		run(Step::Extract, tar, {"-xf", m_path, "-C", m_stage->path()});
	}
}

void UpdateDialog::launch() {
	const QString path = m_stage->filePath(updates::entryPoint(m_package));
	const QFileInfo exe(path);
	if (!exe.isFile() || !exe.isExecutable() || exe.isSymLink()
		|| !exe.canonicalFilePath().startsWith(QFileInfo(m_stage->path()).canonicalFilePath() + "/")) {
		fail("未找到有效的 SVEdit 启动程序。");
		return;
	}
	const auto parent = QFileInfo(m_stage->path()).absolutePath();
	const QString destination = m_package == updates::Package::MacArm
		? "安装位置：" + QDir(parent).filePath("SVEdit.app") + "\n此位置已有的 SVEdit 将被替换。"
		: "新位置：" + m_stage->path() + "\n原应用及快捷方式保持不变。";
	if (QMessageBox::question(this, "启动新版本",
		"校验已通过。保存未保存的文档，启动新版本并关闭当前窗口？\n" + destination,
		QMessageBox::Yes | QMessageBox::Cancel,
		QMessageBox::Cancel) != QMessageBox::Yes || !m_prepare()) {
		m_stage.reset();
		m_status->setText("已取消，当前版本继续运行。");
		m_download->setEnabled(true);
		return;
	}
	QProcess program;
	program.setProcessEnvironment(m_process.processEnvironment());
#ifdef Q_OS_MACOS
	program.setWorkingDirectory(parent);
	const auto error = updates::installMacApp(*m_stage, [&program](const QString &exe) {
		program.setProgram(exe);
		return program.startDetached();
	});
	if (!error.isEmpty()) {
		fail(error);
		return;
	}
	m_stage.reset();
#else
	program.setProgram(path);
	program.setWorkingDirectory(m_stage->path());
	if (!program.startDetached()) {
		fail("无法启动新版本：" + program.errorString());
		return;
	}
	m_stage->setAutoRemove(false);
#endif
	parentWidget()->close();
}

} // namespace svedit
