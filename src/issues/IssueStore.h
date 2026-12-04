// 汇总层：项目级扫描结果 + 打开文档的实时检查，按「同一文件同一来源只留一份」合并。
// 打开文档的检查更贴近未保存文本，因此覆盖项目索引里同来源的结果；项目级规则
// （工程索引 / UVM）与文档级规则（隐式线网 / 语法 / YAML / 环境变量）互不遮蔽。
#pragma once

#include "issues/Issues.h"

#include <QHash>
#include <QSet>
#include <QString>

namespace svedit::issues {

class IssueStore {
public:
	struct LiveEntry {
		QSet<QString> origins;
		QVector<Issue> issues;
	};

	/// 用一份文档级结果替换该文件之前的实时结果；origins 是这份结果能代表的来源。
	void setLive(const QString &file, const QSet<QString> &origins,
		const QVector<Issue> &issues);
	/// 用当前标签的实时结果整批替换；父文件不再带出的 include 子文件也会一并撤下。
	void replaceLive(const QHash<QString, LiveEntry> &entries);
	void removeLive(const QString &file);
	void clearLive();

	/// 项目级结果（工程索引、UVM、项目级隐式线网）。整体替换。
	void setProject(const QVector<Issue> &issues);
	void clearProject();

	void clear();

	/// 合并后的结果，已按 issueLessThan 排序。
	QVector<Issue> issues() const;

private:
	QHash<QString, LiveEntry> m_live; ///< 绝对路径 → 文档级结果
	QHash<QString, QVector<Issue>> m_projectByFile;
	QVector<Issue> m_projectWithoutFile;
};

} // namespace svedit::issues
