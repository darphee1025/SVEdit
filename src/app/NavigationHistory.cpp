#include "app/NavigationHistory.h"

namespace svedit {

void NavigationHistory::clear() {
	m_points.clear();
	m_index = -1;
}

void NavigationHistory::record(const NavigationPoint &point) {
	if (!point.isValid())
		return;
	if (m_index >= 0 && m_index < m_points.size() && m_points.at(m_index) == point)
		return;
	if (m_index + 1 < m_points.size())
		m_points.resize(m_index + 1);
	m_points.append(point);
	if (m_points.size() > kMaxEntries)
		m_points.remove(0);
	m_index = m_points.size() - 1;
}

NavigationPoint NavigationHistory::back() {
	if (!canGoBack())
		return NavigationPoint();
	--m_index;
	return m_points.at(m_index);
}

NavigationPoint NavigationHistory::forward() {
	if (!canGoForward())
		return NavigationPoint();
	++m_index;
	return m_points.at(m_index);
}

} // namespace svedit
