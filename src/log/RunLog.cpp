#include "log/RunLog.h"

#include <QStringList>

namespace svedit {

namespace {
constexpr int kMaxRecords = 20000;
}

RunLog &RunLog::instance()
{
	static RunLog log;
	return log;
}

RunLog::RunLog(QObject *parent)
	: QObject(parent)
{
	qRegisterMetaType<LogRecord>("svedit::LogRecord");
}

void RunLog::beginRun(const QString &source, const QString &category,
	const QString &title, bool autoShow, const QString &baseDir)
{
	if (source.trimmed().isEmpty())
		return;
	m_baseDirs.insert(source, baseDir);
	LogRecord record;
	record.source = source;
	record.category = category;
	record.text = title;
	record.baseDir = baseDir;
	record.time = QDateTime::currentDateTime();
	record.header = true;
	m_records.append(record);
	trim();
	emit runStarted(source, category, title, autoShow);
	emit recordAdded(record);
}

void RunLog::append(const QString &source, const QString &category, const QString &text)
{
	appendWithFlag(source, category, text, false);
}

void RunLog::appendMeta(const QString &source, const QString &category, const QString &text)
{
	appendWithFlag(source, category, text, true);
}

void RunLog::appendWithFlag(const QString &source, const QString &category,
	const QString &text, bool meta)
{
	if (source.trimmed().isEmpty() || text.isEmpty())
		return;
	QStringList lines = text.split(QLatin1Char('\n'));
	if (!lines.isEmpty() && lines.last().isEmpty())
		lines.removeLast();
	const QDateTime now = QDateTime::currentDateTime();
	for (QString line : lines) {
		line.remove(QLatin1Char('\r'));
		LogRecord record;
		record.source = source;
		record.category = category;
		record.text = line;
		record.baseDir = m_baseDirs.value(source);
		record.time = now;
		record.meta = meta;
		m_records.append(record);
		emit recordAdded(record);
	}
	trim();
}

void RunLog::endRun(const QString &source, const QString &category,
	const QString &summary, bool failed)
{
	if (source.trimmed().isEmpty())
		return;
	LogRecord record;
	record.source = source;
	record.category = category;
	record.text = summary;
	record.baseDir = m_baseDirs.value(source);
	record.time = QDateTime::currentDateTime();
	record.footer = true;
	record.failed = failed;
	m_records.append(record);
	trim();
	emit recordAdded(record);
	emit runFinished(source, category, summary, failed);
}

void RunLog::clear()
{
	m_records.clear();
	m_baseDirs.clear();
	emit cleared();
}

QVector<LogRecord> RunLog::records() const
{
	return m_records;
}

void RunLog::trim()
{
	if (m_records.size() <= kMaxRecords)
		return;
	m_records.remove(0, m_records.size() - kMaxRecords);
}

} // namespace svedit
