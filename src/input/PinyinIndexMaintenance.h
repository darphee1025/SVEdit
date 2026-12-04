// 拼音基础索引的检查、离线生成与删除；只操作与 TSV 相邻的 .index。
#pragma once

#include <QObject>
#include <QString>

class QProcess;

namespace svedit {

class PinyinIndexMaintenance : public QObject {
	Q_OBJECT

public:
	enum class Status { Valid, Missing, Corrupt, GeneratorMissing, SourceMissing };
	struct State {
		Status status = Status::SourceMissing;
		bool directoryWritable = false;
		QString dictionaryPath;
		QString indexPath;
		QString generatorPath;
		QString detail;
	};

	explicit PinyinIndexMaintenance(QObject *parent = nullptr);
	~PinyinIndexMaintenance() override;

	static State inspect(const QString &dictionaryPath, const QString &generatorPath,
		const QString &indexPath = QString());
	static bool removeIndex(const State &state, QString *errorText = nullptr);
	bool isRunning() const;
	bool startGenerate(const State &state, QString *errorText = nullptr);
	void cancel();

signals:
	void started();
	void finished(bool success, const QString &message);

private:
	QProcess *m_process = nullptr;
	bool m_canceled = false;
};

} // namespace svedit
