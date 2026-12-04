// 编辑/查看位置历史：工具栏“上一处/下一处”共用，最多保留 200 条。
#pragma once

#include <QString>
#include <QVector>

namespace svedit {

struct NavigationPoint {
	QString file;
	int line = 0;
	int column = 0;

	bool isValid() const { return !file.isEmpty(); }
	bool operator==(const NavigationPoint &other) const {
		return file == other.file && line == other.line && column == other.column;
	}
};

class NavigationHistory {
public:
	static constexpr int kMaxEntries = 200;

	void clear();
	/// 记录位置；与当前项相同则忽略，回退后记录新位置会丢弃前向分支。
	void record(const NavigationPoint &point);

	bool canGoBack() const { return m_index > 0; }
	bool canGoForward() const { return m_index >= 0 && m_index + 1 < m_points.size(); }
	NavigationPoint back();
	NavigationPoint forward();

	int size() const { return m_points.size(); }
	int index() const { return m_index; }
	int maxEntries() const { return kMaxEntries; }

private:
	QVector<NavigationPoint> m_points;
	int m_index = -1;
};

} // namespace svedit
