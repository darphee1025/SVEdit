#include "input/PinyinIndexMaintenance.h"

#include "input/PinyinEngine.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>

namespace svedit {

PinyinIndexMaintenance::PinyinIndexMaintenance(QObject *parent) : QObject(parent) {}

PinyinIndexMaintenance::~PinyinIndexMaintenance() {
	cancel();
}

PinyinIndexMaintenance::State PinyinIndexMaintenance::inspect(
	const QString &dictionaryPath, const QString &generatorPath, const QString &indexPath) {
	State state;
	state.dictionaryPath = QFileInfo(dictionaryPath).absoluteFilePath();
	state.generatorPath = QFileInfo(generatorPath).absoluteFilePath();
	state.indexPath = indexPath.isEmpty() ? QDir(QFileInfo(state.dictionaryPath).absolutePath())
		.filePath(QFileInfo(state.dictionaryPath).completeBaseName() + QStringLiteral(".index"))
		: QFileInfo(indexPath).absoluteFilePath();
	const QFileInfo dictionary(state.dictionaryPath);
	const QFileInfo directory(QFileInfo(state.indexPath).absolutePath());
	state.directoryWritable = dictionaryPath.isEmpty() ? false : directory.isDir()
		&& directory.isWritable();
	if (!dictionaryPath.isEmpty() && !dictionary.isFile()) {
		state.status = Status::SourceMissing;
		state.detail = QStringLiteral("未找到基础词库文件");
		return state;
	}
	const bool generatorAvailable = !generatorPath.isEmpty()
		&& QFileInfo(state.generatorPath).isFile()
		&& QFileInfo(state.generatorPath).isExecutable();
	if (!QFileInfo::exists(state.indexPath)) {
		state.status = generatorAvailable ? Status::Missing : Status::GeneratorMissing;
		state.detail = generatorAvailable ? QStringLiteral("索引缺失")
			: QStringLiteral("索引缺失，且找不到可执行的索引生成器");
		return state;
	}
	QString error;
	if (PinyinEngine::validateIndexCache(state.indexPath, state.dictionaryPath, &error)) {
		state.status = Status::Valid;
		state.detail = QStringLiteral("索引已生成，与当前词库匹配");
	} else {
		state.status = Status::Corrupt;
		state.detail = QStringLiteral("索引损坏或与词库不一致：%1").arg(error);
	}
	if (!generatorAvailable)
		state.detail += QStringLiteral("；索引生成器缺失或不可执行");
	return state;
}

bool PinyinIndexMaintenance::removeIndex(const State &state, QString *errorText) {
	if (!state.directoryWritable) {
		if (errorText) *errorText = QStringLiteral("索引目录不可写，请联系管理员");
		return false;
	}
	if (!QFileInfo::exists(state.indexPath))
		return true;
	if (!QFile::remove(state.indexPath)) {
		if (errorText) *errorText = QStringLiteral("无法删除索引：%1").arg(state.indexPath);
		return false;
	}
	return true;
}

bool PinyinIndexMaintenance::isRunning() const {
	return m_process && m_process->state() != QProcess::NotRunning;
}

bool PinyinIndexMaintenance::startGenerate(const State &state, QString *errorText) {
	if (isRunning()) {
		if (errorText) *errorText = QStringLiteral("索引生成正在进行");
		return false;
	}
	if (!state.directoryWritable) {
		if (errorText) *errorText = QStringLiteral("索引目录不可写，请联系管理员");
		return false;
	}
	if (state.status == Status::SourceMissing) {
		if (errorText) *errorText = QStringLiteral("未找到基础词库文件");
		return false;
	}
	const QFileInfo generator(state.generatorPath);
	if (!generator.isFile() || !generator.isExecutable()) {
		if (errorText) *errorText = QStringLiteral("找不到可执行的索引生成器");
		return false;
	}
	m_process = new QProcess(this);
	m_process->setProgram(generator.absoluteFilePath());
	m_process->setArguments({state.dictionaryPath, state.indexPath});
	m_process->setProcessChannelMode(QProcess::MergedChannels);
	m_canceled = false;
	connect(m_process, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
		[this](int exitCode, QProcess::ExitStatus exitStatus) {
			QProcess *process = m_process;
			m_process = nullptr;
			const bool canceled = m_canceled;
			const QString output = QString::fromUtf8(process->readAllStandardOutput()).trimmed();
			process->deleteLater();
			if (canceled) {
				emit finished(false, QStringLiteral("已取消生成，原索引保持不变"));
				return;
			}
			if (exitStatus != QProcess::NormalExit || exitCode != 0) {
				emit finished(false, output.isEmpty()
					? QStringLiteral("生成器失败，退出码 %1").arg(exitCode) : output);
				return;
			}
			QString error;
			if (!PinyinEngine::validateIndexCache(process->arguments().at(1),
					process->arguments().at(0), &error)) {
				emit finished(false, QStringLiteral("生成结果校验失败：%1").arg(error));
				return;
			}
			emit finished(true, output);
		});
	connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
		if (error != QProcess::FailedToStart || !m_process)
			return;
		QProcess *process = m_process;
		m_process = nullptr;
		const QString detail = process->errorString();
		process->deleteLater();
		emit finished(false, QStringLiteral("无法启动索引生成器：%1").arg(detail));
	});
	emit started();
	m_process->start();
	return true;
}

void PinyinIndexMaintenance::cancel() {
	if (!m_process)
		return;
	m_canceled = true;
	m_process->kill();
}

} // namespace svedit
