// 用户显式选择的 Emacs 后端：调用系统 emacs 自带的 verilog-mode 展开 AUTO。
// 内置实现（VerilogAuto.h）不依赖外部程序，但 AUTO_TEMPLATE 的 Lisp 表达式只能退回同名连接；
// 这条路径把整份 verilog-mode 语义交给 emacs，命令行输出原样进通知中心。
#pragma once

#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <QString>

class QProcess;
class QTemporaryDir;
class QTemporaryFile;
class QTimer;

namespace svedit::auto_ {

struct EmacsAutoResult {
	bool ok = false;
	bool canceled = false;
	QString text;    ///< ok 时为展开后的全文
	QString output;  ///< emacs 命令行合并输出（stdout+stderr），成功时通常为空
	QString error;   ///< 失败原因；ok 时为空
	QString program;
	qint64 elapsedMs = 0;
};

/// SVEDIT_EMACS 覆盖，否则取 PATH 上的 emacs；找不到返回空串。
QString findEmacsProgram();

/// 异步执行一次 emacs --batch 展开，可取消；结束后发 finished()，结果取 result()。
/// start() 返回 false 表示前置条件不满足（error 已填好），此时不会再发 finished()。
class EmacsAutoRunner : public QObject {
	Q_OBJECT
public:
	explicit EmacsAutoRunner(QObject *parent = nullptr);
	~EmacsAutoRunner() override;

	bool start(const QString &text, const QString &filePath, const QString &program,
		const QMap<QString, QString> &extraEnv = QMap<QString, QString>(),
		int timeoutMs = 60000);
	void cancel();
	bool isRunning() const { return m_running; }
	const EmacsAutoResult &result() const { return m_result; }

signals:
	void finished();

private:
	void onProcessFinished(int exitCode, int exitStatus);
	void fail(const QString &message);
	void finish();
	void removeTempFiles();

	QProcess *m_process = nullptr;
	QTimer *m_timer = nullptr;
	QTemporaryFile *m_input = nullptr;
	QTemporaryDir *m_outputDir = nullptr;
	QString m_outputPath;
	EmacsAutoResult m_result;
	QElapsedTimer m_elapsed;
	bool m_running = false;
	bool m_canceled = false;
	bool m_timedOut = false;
};

} // namespace svedit::auto_