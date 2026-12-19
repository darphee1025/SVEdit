#pragma once

#include "app/ReleaseUpdate.h"
#include <QDialog>
#include <QProcess>
#include <QTemporaryDir>
#include <functional>
#include <memory>

class QLabel;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QTimer;

namespace svedit {

class UpdateDialog final : public QDialog {
	Q_OBJECT
public:
	explicit UpdateDialog(QWidget *parent, std::function<bool()> prepareInstall);
	~UpdateDialog() override;
	void check(bool automatic);
	void present();

signals:
	void backgroundError(const QString &message);

private:
	enum class Step { Idle, Check, Download, Extract, VerifyApp };
	void run(Step step, const QString &program, QStringList args);
	void finish(int code, QProcess::ExitStatus status);
	void fail(const QString &message);
	void download();
	void install();
	void launch();
	void reject() override;

	std::function<bool()> m_prepare;
	QLabel *m_status;
	QPlainTextEdit *m_notes;
	QProgressBar *m_progress;
	QPushButton *m_download;
	QProcess m_process;
	QTimer *m_timer;
	Step m_step = Step::Idle;
	bool m_background = false;
	updates::Release m_release;
	const updates::Package m_package = updates::localPackage();
	std::unique_ptr<QTemporaryDir> m_temp, m_stage;
	QString m_path;
};

} // namespace svedit
