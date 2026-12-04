#pragma once

#include <QObject>
#include <QString>
#include <QVector>
#include <memory>

namespace svedit {

class PinyinEngine;

class PinyinUserStore : public QObject {
	Q_OBJECT
public:
	struct Entry {
		QString word;
		QString pinyin;
		int count = 0;
		qint64 lastUsed = 0;
		bool userWord = false;
	};

	explicit PinyinUserStore(QObject *parent = nullptr);
	~PinyinUserStore() override;
	bool load(const QString &path, QString *error = nullptr);
	bool flush(QString *error = nullptr);
	QVector<Entry> entries() const;
	void setLearningEnabled(bool enabled);
	bool learningEnabled() const;
	void learn(const QString &word, const QString &pinyin, bool userWord);
	bool removeEntry(const QString &word, const QString &pinyin, QString *error = nullptr);
	bool resetRanking(QString *error = nullptr);
	bool clearLearning(QString *error = nullptr);
	bool importTsv(const QString &path, QString *error = nullptr);
	bool exportTsv(const QString &path, QString *error = nullptr) const;

signals:
	void changed();
	void errorOccurred(const QString &error);

private:
	friend class PinyinEngine;
	quint64 revision() const;
	static bool normalizeEntry(const QString &word, const QString &pinyin, QString *normalized);
	struct Data;
	std::unique_ptr<Data> d;
};

} // namespace svedit
