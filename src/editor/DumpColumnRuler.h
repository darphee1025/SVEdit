// 结构体转储的列号标尺：贴在编辑视口顶部的窄条，按数据 token 的真实像素位置
// 显示 1 基列号。奇偶列沿用正文的两档底色；光标所在列加一条强调线。
// 只负责绘制，列位置由 EditorView 通过 Scintilla 坐标换算后灌入。
#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

class QContextMenuEvent;

namespace svedit {

class DumpColumnRuler : public QWidget {
	Q_OBJECT

public:
	struct Column {
		int start = 0;  ///< 相对视口左缘的像素
		int end = 0;
		int number = 0; ///< 1 基列号
		bool even = true;
	};

	explicit DumpColumnRuler(QWidget *parent = nullptr);

	/// 数据列与当前光标列（0 表示不高亮）。空列集 = 当前视口没有可用数据行。
	void setColumns(const QVector<Column> &columns, int highlightedNumber);
	void setColors(const QColor &background, const QColor &evenBack, const QColor &oddBack,
		const QColor &text, const QColor &highlight);
	/// 编号起点：1（默认）或 0；右键菜单切换后由主窗口持久化再回灌。
	void setNumberBase(int base);
	int numberBase() const { return m_numberBase; }

	const QVector<Column> &columns() const { return m_columns; }
	int highlightedNumber() const { return m_highlighted; }

	QSize sizeHint() const override;

signals:
	/// 右键菜单选择了新的起始编号（0 或 1）。
	void numberBaseRequested(int base);

protected:
	void paintEvent(QPaintEvent *event) override;
	void contextMenuEvent(QContextMenuEvent *event) override;

private:
	QVector<Column> m_columns;
	int m_highlighted = 0;
	int m_numberBase = 1;
	QColor m_background;
	QColor m_evenBack;
	QColor m_oddBack;
	QColor m_text;
	QColor m_highlight;
};

} // namespace svedit
