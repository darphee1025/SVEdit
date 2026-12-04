// 运行日志总线：Lint/清理/Perforce 等外部命令把“运行头 + 输出行 + 结束行”发到这里，
// LogPanel 负责显示、筛选与保存。只保留内存中的最近记录，不跨会话持久化。
#pragma once

#include <QDateTime>
#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QVector>

namespace svedit {

struct LogRecord {
	QString source;   ///< 例：Lint:slang / Cleanup:ORG300 / P4:sync
	QString category; ///< lint / cleanup / p4
	QString text;
	QString baseDir; ///< 本次运行的执行目录，日志里的相对路径据此解析
	QDateTime time;
	bool header = false;
	bool footer = false;
	bool failed = false;
	/// 命令/目录等运行元信息回显行：不按错误/警告着色，也不参与问题导航。
	bool meta = false;
};

class RunLog : public QObject {
	Q_OBJECT

public:
	static RunLog &instance();

	void beginRun(const QString &source, const QString &category, const QString &title,
		bool autoShow = true, const QString &baseDir = QString());
	void append(const QString &source, const QString &category, const QString &text);
	/// 追加运行元信息行（目录/命令回显），标记 meta。
	void appendMeta(const QString &source, const QString &category, const QString &text);
	void endRun(const QString &source, const QString &category, const QString &summary,
		bool failed = false);
	void clear();
	QVector<LogRecord> records() const;

signals:
	void runStarted(const QString &source, const QString &category, const QString &title,
		bool autoShow);
	void recordAdded(const svedit::LogRecord &record);
	void runFinished(const QString &source, const QString &category,
		const QString &summary, bool failed);
	void cleared();

private:
	explicit RunLog(QObject *parent = nullptr);
	void trim();
	void appendWithFlag(const QString &source, const QString &category,
		const QString &text, bool meta);

	QVector<LogRecord> m_records;
	QHash<QString, QString> m_baseDirs;
};

} // namespace svedit

Q_DECLARE_METATYPE(svedit::LogRecord)
