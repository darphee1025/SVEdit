#include "auto/EmacsAuto.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QTimer>

namespace svedit::auto_ {

namespace {

// 不用 verilog-mode 自带的 `-f verilog-batch-auto`：它内部硬设 enable-local-eval t，
// 会执行文件尾 Local Variables 里的任意 `eval:`  Lisp（实测可写出任意文件）。
// 这里改成 :safe + 关 eval，verilog-library-* 都标了 safe-local-variable，库路径照常解析。
// 相对库路径按 buffer 文件所在目录展开（verilog-expand-dirnames），所以临时副本必须落在源文件同目录。
const char kDriver[] = R"ELISP(
(progn
  (require 'verilog-mode)
  (setq make-backup-files nil
        create-lockfiles nil
        enable-local-variables :safe
        enable-local-eval nil)
  (setq-default major-mode 'verilog-mode)
  (let ((coding-system-for-read 'utf-8-unix))
    (find-file (getenv "SVEAUTO_IN")))
  (verilog-mode)
  (verilog-auto-reeval-locals)
  (verilog-getopt-flags)
  (verilog-auto)
  ;; CentOS 7 自带 emacs 24.3 没有 verilog-star-cleanup。它只是按 verilog-auto-star-save
  ;; 决定是否删除临时的 .* 展开；24.3 里直接用底层删除函数兜底，保持“save=nil 不写回”的语义。
  (if (fboundp 'verilog-star-cleanup)
      (verilog-star-cleanup)
    (when (and (boundp 'verilog-auto-star-save)
               (not (symbol-value 'verilog-auto-star-save))
               (fboundp 'verilog-delete-auto-star-implicit))
      (verilog-delete-auto-star-implicit)))
  (let ((coding-system-for-write 'utf-8-unix))
    (write-region (point-min) (point-max) (getenv "SVEAUTO_OUT") nil 'quiet)))
)ELISP";

} // namespace

QString findEmacsProgram() {
	const QString override = qEnvironmentVariable("SVEDIT_EMACS").trimmed();
	if (!override.isEmpty())
		return override;
	return QStandardPaths::findExecutable(QStringLiteral("emacs"));
}

EmacsAutoRunner::EmacsAutoRunner(QObject *parent) : QObject(parent) {
}

EmacsAutoRunner::~EmacsAutoRunner() {
	if (m_process && m_running) {
		m_process->disconnect(this);
		m_process->kill();
		m_process->waitForFinished(1000);
	}
	removeTempFiles();
}

bool EmacsAutoRunner::start(const QString &text, const QString &filePath,
	const QString &program, const QMap<QString, QString> &extraEnv, int timeoutMs) {
	m_result = EmacsAutoResult();
	m_result.program = program;
	m_canceled = false;
	m_timedOut = false;
	if (m_running) {
		m_result.error = QStringLiteral("上一次 Emacs 展开还在运行");
		return false;
	}
	if (program.isEmpty()) {
		m_result.error = QStringLiteral("未找到 emacs；安装 Emacs（自带 verilog-mode）"
			"或设置 SVEDIT_EMACS 指向可执行文件");
		return false;
	}
	const QFileInfo info(filePath);
	if (filePath.isEmpty() || !info.isFile()) {
		m_result.error = QStringLiteral("请先保存文件：Emacs 后端要在源文件同目录写临时副本，"
			"才能按 verilog-mode 的规则解析相对库路径");
		return false;
	}
	const QDir dir = info.absoluteDir();
	if (!QFileInfo(dir.absolutePath()).isWritable()) {
		m_result.error = QStringLiteral("源文件目录不可写：%1").arg(dir.absolutePath());
		return false;
	}

	QString suffix = info.suffix();
	if (suffix.isEmpty())
		suffix = QStringLiteral("v");
	m_input = new QTemporaryFile(
		dir.absoluteFilePath(QStringLiteral(".svedit-emacs-auto-XXXXXX.")) + suffix, this);
	if (!m_input->open()) {
		m_result.error = QStringLiteral("无法在 %1 创建临时副本：%2")
			.arg(dir.absolutePath(), m_input->errorString());
		removeTempFiles();
		return false;
	}
	const QByteArray utf8 = text.toUtf8();
	if (m_input->write(utf8) != utf8.size() || !m_input->flush()) {
		m_result.error = QStringLiteral("写入临时副本失败：%1").arg(m_input->errorString());
		removeTempFiles();
		return false;
	}
	m_input->close();

	m_outputDir = new QTemporaryDir();
	if (!m_outputDir->isValid()) {
		m_result.error = QStringLiteral("无法创建临时输出目录：%1").arg(m_outputDir->errorString());
		removeTempFiles();
		return false;
	}
	m_outputPath = m_outputDir->filePath(QStringLiteral("expanded.v"));

	m_process = new QProcess(this);
	// 通知里要的是「命令行输出」，emacs 的警告在 stderr、batch 报错 backtrace 在 stdout，合并保留顺序。
	m_process->setProcessChannelMode(QProcess::MergedChannels);
	m_process->setWorkingDirectory(dir.absolutePath());
	QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
	// 项目 -env（已展开）覆盖同名系统变量；文件 Local Variables 里的
	// verilog-library-directories 常引用 $PROJ_ROOT 这类项目变量。
	for (auto it = extraEnv.constBegin(); it != extraEnv.constEnd(); ++it) {
		if (!it.key().trimmed().isEmpty())
			env.insert(it.key(), it.value());
	}
	env.insert(QStringLiteral("SVEAUTO_IN"), m_input->fileName());
	env.insert(QStringLiteral("SVEAUTO_OUT"), m_outputPath);
	m_process->setProcessEnvironment(env);

	connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
		this, [this](int exitCode, QProcess::ExitStatus status) {
			onProcessFinished(exitCode, static_cast<int>(status));
		});
	connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
		if (error == QProcess::FailedToStart)
			fail(QStringLiteral("无法启动 %1：%2").arg(m_result.program, m_process->errorString()));
	});

	m_timer = new QTimer(this);
	m_timer->setSingleShot(true);
	connect(m_timer, &QTimer::timeout, this, [this] {
		m_timedOut = true;
		if (m_process)
			m_process->kill();
	});
	m_timer->start(timeoutMs);

	m_elapsed.start();
	m_running = true;
	m_process->start(program, {QStringLiteral("--batch"), QStringLiteral("-Q"),
		QStringLiteral("-l"), QStringLiteral("verilog-mode"),
		QStringLiteral("--eval"), QString::fromUtf8(kDriver)});
	return true;
}

void EmacsAutoRunner::cancel() {
	m_canceled = true;
	if (m_process && m_running)
		m_process->kill();
}

void EmacsAutoRunner::onProcessFinished(int exitCode, int exitStatus) {
	m_result.elapsedMs = m_elapsed.elapsed();
	m_result.output = QString::fromUtf8(m_process->readAll()).trimmed();
	if (m_canceled) {
		m_result.canceled = true;
		m_result.error = QStringLiteral("已取消 Emacs 展开");
	} else if (m_timedOut) {
		m_result.error = QStringLiteral("Emacs 展开超时，已终止");
	} else if (exitStatus != static_cast<int>(QProcess::NormalExit)) {
		m_result.error = QStringLiteral("Emacs 异常退出（%1）").arg(exitCode);
	} else if (exitCode != 0) {
		m_result.error = QStringLiteral("Emacs 展开失败（退出码 %1）").arg(exitCode);
	} else {
		QFile out(m_outputPath);
		if (!out.open(QIODevice::ReadOnly)) {
			m_result.error = QStringLiteral("Emacs 未写出结果文件：%1").arg(out.errorString());
		} else {
			m_result.text = QString::fromUtf8(out.readAll());
			m_result.ok = true;
		}
	}
	finish();
}

void EmacsAutoRunner::fail(const QString &message) {
	m_result.elapsedMs = m_elapsed.isValid() ? m_elapsed.elapsed() : 0;
	m_result.error = message;
	finish();
}

void EmacsAutoRunner::finish() {
	m_running = false;
	if (m_timer) {
		m_timer->stop();
		m_timer->deleteLater();
		m_timer = nullptr;
	}
	removeTempFiles();
	emit finished();
}

void EmacsAutoRunner::removeTempFiles() {
	// QTemporaryFile/QTemporaryDir 析构即删；源目录里只留下过这一个隐藏副本。
	delete m_input;
	m_input = nullptr;
	delete m_outputDir;
	m_outputDir = nullptr;
	m_outputPath.clear();
}

} // namespace svedit::auto_