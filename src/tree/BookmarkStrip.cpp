#include "BookmarkStrip.h"

#include <QApplication>
#include <QFontMetrics>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QToolButton>
#include <QWheelEvent>

namespace svedit {

namespace {

constexpr int kGap = 4;        ///< 芯片之间的水平间距
constexpr int kRowGap = 4;     ///< 行间距
constexpr int kMaxRowsLimit = 5;

/// 芯片底色全部走 palette 相对取色，切主题时自动跟随，不写死颜色。
QString chipStyle()
{
	return QStringLiteral(
		"QToolButton{background:palette(Button); color:palette(WindowText);"
		" border:1px solid palette(Mid); border-radius:9px; padding:1px 8px;}"
		"QToolButton:hover{background:palette(Dark); color:palette(BrightText);}"
		"QToolButton:disabled{color:palette(Mid);}");
}

QString fadeStyle()
{
	return QStringLiteral(
		"QToolButton{background:transparent; color:palette(DarkText); border:none;}");
}

} // namespace

BookmarkStrip::BookmarkStrip(QWidget *parent)
	: QWidget(parent) {
	setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	m_addButton = new QToolButton(this);
	m_addButton->setObjectName(QStringLiteral("bookmarkAddChip"));
	m_addButton->setText(QStringLiteral("＋"));
	m_addButton->setToolTip(QStringLiteral("把当前目录加为书签"));
	m_addButton->setStyleSheet(chipStyle());
	connect(m_addButton, &QToolButton::clicked, this, [this] { emit addRequested(); });

	m_overflowButton = new QToolButton(this);
	m_overflowButton->setObjectName(QStringLiteral("bookmarkOverflowChip"));
	m_overflowButton->setStyleSheet(chipStyle());
	m_overflowButton->setVisible(false);
	connect(m_overflowButton, &QToolButton::clicked, this, [this] {
		emit overflowClicked(m_overflowButton->mapToGlobal(
			QPoint(0, m_overflowButton->height())));
	});

	m_fadeLeft = new QToolButton(this);
	m_fadeLeft->setObjectName(QStringLiteral("bookmarkFadeLeft"));
	m_fadeLeft->setText(QStringLiteral("◀"));
	m_fadeLeft->setStyleSheet(fadeStyle());
	m_fadeLeft->setVisible(false);
	connect(m_fadeLeft, &QToolButton::clicked, this, [this] {
		m_scrollX = qMax(0, m_scrollX - 80);
		relayout();
	});

	m_fadeRight = new QToolButton(this);
	m_fadeRight->setObjectName(QStringLiteral("bookmarkFadeRight"));
	m_fadeRight->setText(QStringLiteral("▶"));
	m_fadeRight->setStyleSheet(fadeStyle());
	m_fadeRight->setVisible(false);
	connect(m_fadeRight, &QToolButton::clicked, this, [this] {
		m_scrollX = qMin(singleRowContentWidth(), m_scrollX + 80);
		relayout();
	});
}

void BookmarkStrip::setBookmarks(const QVector<DirectoryBookmark> &bookmarks)
{
	m_bookmarks = bookmarks;
	rebuildChips();
	relayout();
}

void BookmarkStrip::setMaxRows(int rows)
{
	const int clamped = qBound(1, rows, kMaxRowsLimit);
	if (clamped == m_maxRows)
		return;
	m_maxRows = clamped;
	m_scrollX = 0;
	relayout();
}

void BookmarkStrip::setInvalid(const QStringList &paths)
{
	m_invalid = paths;
	for (Chip &chip : m_chips)
		chip.button->setEnabled(!m_invalid.contains(chip.path));
	update();
}

void BookmarkStrip::rebuildChips()
{
	for (Chip &chip : m_chips)
		delete chip.button;
	m_chips.clear();
	for (const DirectoryBookmark &bookmark : m_bookmarks) {
		auto *button = new QToolButton(this);
		button->setObjectName(QStringLiteral("bookmarkChip"));
		// 芯片不放「★」前缀：省下的横向空间直接决定一行能放几枚书签
		button->setText(bookmark.name);
		button->setToolTip(QStringLiteral("%1\n%2\n\n单击进入 · 拖动排序 · 右键重命名/删除")
			.arg(bookmark.name, bookmark.path));
		button->setStyleSheet(chipStyle());
		// 宽度自己按字体算：套了 QSS 的 padding/边框后 sizeHint() 比实际绘制窄，
		// 直接用 sizeHint 排布会让芯片互相压住、末尾的「＋」被盖住
		button->setFixedWidth(chipWidthFor(button->text()));
		const QString path = bookmark.path;
		connect(button, &QToolButton::clicked, this, [this, path] {
			// 拖拽结束时 Qt 也会发 clicked，用拖拽标记吞掉，避免“排序顺带跳转”
			if (m_dragging)
				return;
			emit bookmarkClicked(path);
		});
		button->setContextMenuPolicy(Qt::CustomContextMenu);
		button->installEventFilter(this);
		connect(button, &QWidget::customContextMenuRequested, this,
			[this, button, path](const QPoint &) {
				QMenu menu(this);
				QAction *rename = menu.addAction(QStringLiteral("重命名书签…"));
				QAction *remove = menu.addAction(QStringLiteral("删除书签"));
				QAction *chosen = menu.exec(button->mapToGlobal(QPoint(0, button->height())));
				if (chosen == rename)
					emit renameRequested(path);
				else if (chosen == remove)
					emit removeRequested(path);
			});
		Chip chip;
		chip.button = button;
		chip.path = bookmark.path;
		m_chips.append(chip);
	}
	setInvalid(m_invalid);
}

int BookmarkStrip::chipWidthFor(const QString &text) const
{
	// 8px 左右内边距 + 1px 左右边框 + 一点余量
	return fontMetrics().horizontalAdvance(text) + 22;
}

int BookmarkStrip::singleRowContentWidth() const
{
	int width = 0;
	for (const Chip &chip : m_chips)
		width += chip.button->width() + kGap;
	if (m_addButton->isVisible())
		width += m_addButton->width() + kGap;
	if (m_overflowButton->isVisible())
		width += m_overflowButton->width() + kGap;
	return width;
}

void BookmarkStrip::relayout()
{
	const QFontMetrics metrics(font());
	const int chipHeight = metrics.height() + 8;
	const int available = width();
	const int rows = qBound(1, m_maxRows, kMaxRowsLimit);
	const bool singleLine = rows == 1;

	int contentWidth = 0;
	for (Chip &chip : m_chips)
		contentWidth += chip.button->width() + kGap;
	const bool needsScroll = singleLine && contentWidth > available;
	Q_UNUSED(needsScroll);

	// 实际行数与溢出条数：单行模式不换行，所以永远 1 行、0 条溢出（靠滚动）
	int usedRows = 0;
	int hidden = 0;
	int x = singleLine ? -m_scrollX : 0;
	int y = 0;
	usedRows = m_chips.isEmpty() ? 0 : 1;
	for (Chip &chip : m_chips) {
		const int chipWidth = chip.button->width();
		if (!singleLine && x + chipWidth > available && x > 0) {
			if (usedRows >= rows) {
				++hidden;
				chip.rect = QRect();
				chip.button->setVisible(false);
				continue;
			}
			++usedRows;
			x = 0;
			y += chipHeight + kRowGap;
		}
		chip.rect = QRect(x, y, chipWidth, chipHeight);
		chip.button->setGeometry(chip.rect);
		chip.button->setVisible(true);
		x += chipWidth + kGap;
	}

	m_usedRows = qMax(usedRows, m_chips.isEmpty() ? 0 : 1);
	m_hiddenCount = hidden;

	if (singleLine && m_scrollX > 0 && m_scrollX > contentWidth)
		m_scrollX = qMax(0, contentWidth - available);

	m_addButton->setFixedWidth(chipWidthFor(m_addButton->text()));
	m_overflowButton->setFixedWidth(chipWidthFor(m_overflowButton->text()));
	const int addWidth = m_addButton->width();
	if (singleLine) {
		// 「＋」钉在右端不参与滚动：面板窄到刚好放不下时它会被挤出可视区，
		// 钉住才能保证任何时候都能收藏当前目录
		m_addButton->setGeometry(available - addWidth, 0, addWidth, chipHeight);
		m_addButton->setVisible(true);
	} else {
		int tailX = x;
		int tailY = y;
		if (hidden > 0) {
			const QString overflowText = QStringLiteral("＋%1 ▾").arg(hidden);
			m_overflowButton->setText(overflowText);
			const int overflowWidth = m_overflowButton->width();
			if (tailX + overflowWidth > available) {
				tailX = 0;
				tailY += chipHeight + kRowGap;
			}
			m_overflowButton->setGeometry(tailX, tailY, overflowWidth, chipHeight);
			m_overflowButton->setVisible(true);
			tailX += overflowWidth + kGap;
		} else {
			m_overflowButton->setVisible(false);
		}
		m_addButton->setGeometry(tailX, tailY, addWidth, chipHeight);
		m_addButton->setVisible(true);
	}

	const int newHeight = m_usedRows * chipHeight + qMax(0, m_usedRows - 1) * kRowGap;
	setMinimumHeight(newHeight);
	setMaximumHeight(newHeight);
	updateFadeArrows();
	update();
}

void BookmarkStrip::updateFadeArrows()
{
	const bool singleLine = m_maxRows == 1;
	// 可滚动区域要扣掉钉在右端的「＋」，否则最后一颗芯片会被它盖住
	const int viewWidth = qMax(0, width() - (singleLine ? m_addButton->width() : 0));
	const bool showLeft = singleLine && m_scrollX > 0;
	const bool showRight = singleLine && singleRowContentWidth() > viewWidth
		&& m_scrollX + viewWidth < singleRowContentWidth();
	m_fadeLeft->setVisible(showLeft);
	m_fadeRight->setVisible(showRight);
	if (showLeft)
		m_fadeLeft->setGeometry(0, 0, 22, height());
	if (showRight)
		m_fadeRight->setGeometry(viewWidth - 22, 0, 22, height());
}

void BookmarkStrip::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	relayout();
}

void BookmarkStrip::wheelEvent(QWheelEvent *event)
{
	if (m_maxRows != 1)
		return QWidget::wheelEvent(event);
	const QPoint delta = event->angleDelta();
	const int step = qAbs(delta.x()) >= qAbs(delta.y()) ? -delta.x() : -delta.y();
	const int limit = qMax(0, singleRowContentWidth()
		- qMax(0, width() - m_addButton->width()));
	m_scrollX = qBound(0, m_scrollX + step, limit);
	relayout();
	event->accept();
}

int BookmarkStrip::chipIndexAt(const QPoint &pos) const
{
	for (int i = 0; i < m_chips.size(); ++i) {
		if (m_chips.at(i).rect.isValid() && m_chips.at(i).rect.contains(pos))
			return i;
	}
	return -1;
}

void BookmarkStrip::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::RightButton && chipIndexAt(event->pos()) < 0) {
		QMenu menu(this);
		menu.addAction(QStringLiteral("显示行数"))->setEnabled(false);
		for (int rows = 1; rows <= kMaxRowsLimit; ++rows) {
			QAction *action = menu.addAction(QStringLiteral("%1 行").arg(rows));
			action->setCheckable(true);
			action->setChecked(rows == m_maxRows);
			connect(action, &QAction::triggered, this, [this, rows] { emit maxRowsRequested(rows); });
		}
		menu.exec(event->globalPos());
		return;
	}
	if (event->button() == Qt::LeftButton) {
		m_dragIndex = chipIndexAt(event->pos());
		m_dragStart = event->pos();
		m_dragging = false;
	}
	QWidget::mousePressEvent(event);
}

void BookmarkStrip::mouseMoveEvent(QMouseEvent *event)
{
	if (m_dragIndex >= 0 && !m_dragging
		&& (event->pos() - m_dragStart).manhattanLength() > QApplication::startDragDistance()) {
		m_dragging = true;
		setCursor(Qt::SizeHorCursor);
	}
	if (m_dragging)
		update();
	QWidget::mouseMoveEvent(event);
}

void BookmarkStrip::mouseReleaseEvent(QMouseEvent *event)
{
	if (m_dragging) {
		m_dragging = false;
		unsetCursor();
		const int target = chipIndexAt(event->pos());
		if (target >= 0 && target != m_dragIndex)
			emit reorderRequested(m_chips.at(m_dragIndex).path, target);
	}
	m_dragIndex = -1;
	QWidget::mouseReleaseEvent(event);
}

/// 芯片是子控件，鼠标事件先落在芯片上；拖拽排序必须在事件过滤器里做，
/// 并在拖拽结束时吞掉 release，避免“排完序顺带跳转了一次”。
bool BookmarkStrip::eventFilter(QObject *watched, QEvent *event)
{
	for (int i = 0; i < m_chips.size(); ++i) {
		if (m_chips.at(i).button != watched)
			continue;
		switch (event->type()) {
		case QEvent::MouseButtonPress: {
			auto *press = static_cast<QMouseEvent *>(event);
			if (press->button() == Qt::LeftButton) {
				m_dragIndex = i;
				m_dragStart = press->pos();
				m_dragging = false;
			}
			break;
		}
		case QEvent::MouseMove: {
			auto *move = static_cast<QMouseEvent *>(event);
			if (m_dragIndex >= 0 && !m_dragging
				&& (move->pos() - m_dragStart).manhattanLength()
					> QApplication::startDragDistance()) {
				m_dragging = true;
				setCursor(Qt::SizeHorCursor);
			}
			break;
		}
		case QEvent::MouseButtonRelease: {
			if (!m_dragging)
				break;
			auto *release = static_cast<QMouseEvent *>(event);
			const QPoint inStrip = m_chips.at(i).button->mapToParent(release->pos());
			const int target = chipIndexAt(inStrip);
			if (target >= 0 && target != m_dragIndex)
				emit reorderRequested(m_chips.at(m_dragIndex).path, target);
			m_dragIndex = -1;
			m_dragging = false;
			unsetCursor();
			return true;
		}
		default:
			break;
		}
		break;
	}
	return QWidget::eventFilter(watched, event);
}

} // namespace svedit
