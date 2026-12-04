// 离线拼音词查询、分段候选、整句组合与本地学习；不依赖外部语言模型。
#pragma once

#include <QHash>
#include <QPointer>
#include <QSet>
#include <QVector>
#include <QString>
#include <QStringList>

#include "input/PinyinUserStore.h"

namespace svedit {

class PinyinEngine {
public:
	enum Kind : quint8 { Plain, Sentence, Shorthand, Corrected, Fuzzy };

	struct Candidate {
		QString word;
		QString key;
		int frequency = 0;
		QString pinyin;
		int consumed = 0;
		bool userWord = false;
		Kind kind = Plain;
		/// Sentence：按顺序记录 "词<TAB>规范拼音"，用于逐词学习。
		QStringList pieces;
		/// Corrected：被纠正后的原始字母；显示与学习仍保留用户实际输入意图。
		QString correction;
	};

	bool loadDictionary(const QString &path, QString *errorText = nullptr);
	/// 忽略二进制索引缓存，直接从 TSV 重建；用于缓存生成器与回退验证。
	bool loadDictionaryUncached(const QString &path, QString *errorText = nullptr);
	/// 把当前基础词库及索引写成版本化二进制缓存；追加用户词后不可保存。
	bool saveIndexCache(const QString &cachePath, QString *errorText = nullptr) const;
	bool appendDictionary(const QString &path, QString *errorText = nullptr);
	void clear();

	/// 完整校验缓存头、结构、词库指纹与负载校验和，不保留载入的数据。
	static bool validateIndexCache(const QString &cachePath, const QString &dictionaryPath,
		QString *errorText = nullptr);

	bool isReady() const;
	int entryCount() const { return static_cast<int>(m_entries.size()); }
	QString sourcePath() const { return m_sourcePath; }
	bool containsWord(const QString &word, const QString &pinyin) const;

	/// 旧词查询：完整精确优先，然后整键前缀补全；无 store 时按静态词频。
	QVector<Candidate> lookup(const QString &raw, int limit = 60) const;
	/// 分段查询：consumed 是原始查询 UTF-16 字符数（包括已消费的分隔符）。
	QVector<Candidate> lookupSegments(const QString &raw, int limit = 60) const;
	/// 整句组合：强整词（用户词或基础词频 > 1）存在时不生成，consumed 覆盖整段剩余输入。
	QVector<Candidate> lookupSentence(const QString &raw, int limit = 4) const;
	/// 是否存在会阻断组合的强整词；权重 1 的弱同音整词不阻断。
	bool hasStrongExactWord(const QString &raw) const;
	/// 简拼与全拼混输：仅在输入不像任何完整拼音键前缀时生成。
	QVector<Candidate> lookupShorthand(const QString &raw, int limit = 6) const;
	/// 相邻字母颠倒纠错：只生成候选，不修改用户原始输入。
	QVector<Candidate> lookupCorrected(const QString &raw, int limit = 6) const;
	/// 可选模糊音：仅整词匹配，默认关闭。
	QVector<Candidate> lookupFuzzy(const QString &raw, int limit = 6) const;
	void setFuzzyEnabled(bool enabled);
	bool fuzzyEnabled() const;
	void setUserStore(PinyinUserStore *store);
	PinyinUserStore *userStore() const;
	/// 仅在一次组合完整、成功上屏后调用，保留选中的音节及多音读音。
	void recordSelection(const QVector<Candidate> &segments);

	static constexpr int kPageSize = 9;

private:
	bool readEntries(const QString &path, QVector<Candidate> &target, QString *errorText) const;
	bool loadIndexCache(const QString &cachePath, const QString &dictionaryPath, QString *errorText);
	void rebuildIndex();
	void syncUserIndex() const;
	double score(const Candidate &candidate) const;
	QVector<Candidate> query(const QString &raw, int limit, bool segments) const;
	bool hasExactKey(const QString &key) const;
	bool hasKeyPrefix(const QString &key) const;
	double adjacencyBonus(const QString &first, const QString &second) const;

	QVector<Candidate> m_entries;
	QString m_sourcePath;
	bool m_hasAppendedEntries = false;
	QVector<int> m_keyOrder;
	// 短前缀预建 top 缓存；首次查询也不排序整个大分组。
	QHash<QString, QVector<int>> m_shortPrefixTop;
	QHash<QString, QVector<int>> m_shortSegmentTop;
	QVector<QPair<QString, int>> m_initialOrder;
	mutable QVector<QPair<QString, int>> m_userInitialOrder;
	QVector<QPair<QString, int>> m_fuzzyOrder;
	mutable QVector<QPair<QString, int>> m_userFuzzyOrder;
	QSet<QString> m_syllables;
	mutable QHash<QString, QVector<Candidate>> m_prefixCache;
	bool m_fuzzy = false;
	QPointer<PinyinUserStore> m_store;
	mutable quint64 m_userRevision = 0;
	mutable QVector<Candidate> m_userEntries;
	mutable QVector<int> m_userKeyOrder;
	mutable QHash<QString, PinyinUserStore::Entry> m_learning;
	/// 只在本进程内累计的组合内相邻词搭配，不写入学习文件。
	QHash<QString, int> m_adjacency;
};

} // namespace svedit
