#include "clipboard/ClipboardPopup.h"

#include "app/Theme.h"
#include "resources/BundledFont.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QFileInfo>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QSizeGrip>
#include <QToolTip>
#include <QResizeEvent>
#include <QWheelEvent>

#include <algorithm>

namespace svedit::clipboard {

ClipboardPopup::ClipboardPopup(ClipboardHistory *history, QWidget *parent)
	: QWidget(parent, Qt::Popup | Qt::FramelessWindowHint), m_history(history) {
	setObjectName(QStringLiteral("clipboardPopup"));
	setAttribute(Qt::WA_DeleteOnClose, false);
	m_search = new QLineEdit(this);
	m_search->setObjectName(QStringLiteral("clipboardSearch"));
	m_search->setPlaceholderText(QStringLiteral("输入以筛选…"));
	m_search->setFrame(false);
	m_search->installEventFilter(this);
	m_grip = new QSizeGrip(this);
	m_grip->setObjectName(QStringLiteral("clipboardSizeGrip"));
	m_grip->setToolTip(QStringLiteral("拖动调整弹层大小"));
	connect(m_search, &QLineEdit::textChanged, this, [this] {
		rebuildFilter();
		update();
	});
	rebuildFilter();
	syncGeometry();
}

void ClipboardPopup::setSettings(const AppSettings &settings) {
	m_settings = settings;
	applySearchStyle();
	update();
}

void ClipboardPopup::applySearchStyle() const {
	const QPalette pal = palette();
	const QColor border = pal.color(QPalette::Mid);
	const QColor base = pal.color(QPalette::Base);
	const QColor text = pal.color(QPalette::Text);
	const QColor selection = pal.color(QPalette::Highlight);
	m_search->setStyleSheet(QStringLiteral(
		"QLineEdit { border: 1px solid %1; border-radius: 6px; padding: 2px 8px;"
		" background: %2; color: %3; selection-background-color: %4;"
		" selection-color: %5; }")
		.arg(border.name(), base.name(), text.name(), selection.name(),
			pal.color(QPalette::HighlightedText).name()));
	QFont font = QApplication::font();
	font.setPointSizeF(9.5);
	m_search->setFont(font);
}

int ClipboardPopup::visibleRows() const {
	const int reserved = showDivider() ? kDividerHeight : 0;
	const int available = height() - kListTop - kFooterHeight - reserved;
	return std::max(1, available / kRowHeight);
}

int ClipboardPopup::pinnedInVisible() const {
	int count = 0;
	for (int index : m_visible) {
		if (index >= 0 && index < m_history->entries().size()
			&& m_history->entries().at(index).pinned) {
			++count;
		}
	}
	return count;
}

bool ClipboardPopup::showDivider() const {
	if (!m_search->text().trimmed().isEmpty())
		return false;
	const int pinned = pinnedInVisible();
	return pinned > 0 && pinned < m_visible.size();
}

int ClipboardPopup::rowOffset(int visibleIndex) const {
	int offset = 0;
	const int pinned = pinnedInVisible();
	for (int i = 0; i < visibleIndex && i < m_visible.size(); ++i) {
		offset += kRowHeight;
		if (showDivider() && i == pinned - 1)
			offset += kDividerHeight;
	}
	return offset;
}

QRect ClipboardPopup::rowRect(int visibleIndex) const {
	// visibleIndex 是“可见行号”（0 = 视口第一行）；换算成全局偏移后减去视口起点。
	const int top = kListTop + rowOffset(m_firstVisible + visibleIndex)
		- rowOffset(m_firstVisible);
	return QRect(0, top, width(), kRowHeight);
}

QRect ClipboardPopup::starRect(int visibleIndex) const {
	const QRect row = rowRect(visibleIndex);
	return QRect(row.right() - 46, row.top() + 4, 32, 24);
}

int ClipboardPopup::visibleIndexAt(const QPoint &pos) const {
	const int rows = std::min(visibleRows(), int(m_visible.size()) - m_firstVisible);
	for (int row = 0; row < rows; ++row) {
		if (rowRect(row).contains(pos))
			return m_firstVisible + row;
	}
	return -1;
}

int ClipboardPopup::currentHistoryIndex() const {
	if (m_selected < 0 || m_selected >= m_visible.size())
		return -1;
	return m_visible.at(m_selected);
}

void ClipboardPopup::rebuildFilter() {
	const QString needle = m_search ? m_search->text() : QString();
	m_visible = m_history->filtered(needle);
	m_selected = m_visible.isEmpty() ? 0 : 0;
	m_firstVisible = 0;
	ensureSelectionVisible();
	syncGeometry();
}

void ClipboardPopup::refreshFromHistory() {
	const int keep = currentHistoryIndex();
	rebuildFilter();
	// 尽量把选中保持在原来的条目上。
	if (keep >= 0) {
		const int position = m_visible.indexOf(keep);
		if (position >= 0) {
			m_selected = position;
			ensureSelectionVisible();
			update();
		}
	}
}

void ClipboardPopup::ensureSelectionVisible() {
	if (m_visible.isEmpty()) {
		m_selected = 0;
		m_firstVisible = 0;
		return;
	}
	m_selected = std::clamp(m_selected, 0, int(m_visible.size()) - 1);
	if (m_selected < m_firstVisible)
		m_firstVisible = m_selected;
	const int rows = visibleRows();
	if (m_selected >= m_firstVisible + rows)
		m_firstVisible = m_selected - rows + 1;
	m_firstVisible = std::clamp(m_firstVisible, 0,
		std::max(0, int(m_visible.size()) - rows));
}

void ClipboardPopup::layoutChildren() {
	if (m_search) {
		// 右侧留出计数文字的位置，避免 QLineEdit 把计数盖住（Qt5 字体更宽，留足 186）。
		m_search->setGeometry(12, 36, std::max(60, width() - 24 - 186), 30);
		m_search->raise();
	}
	if (m_grip) {
		m_grip->setGeometry(width() - 18, height() - 18, 16, 16);
		m_grip->raise();
	}
}

void ClipboardPopup::syncGeometry() {
	const int rows = std::clamp(int(m_visible.size()), 1, kAutoRows);
	int autoHeight = kListTop + rows * kRowHeight + kFooterHeight;
	if (showDivider())
		autoHeight += kDividerHeight;
	const int minHeight = kListTop + kRowHeight + kFooterHeight;
	m_autoSizing = true;
	// 不能用 setFixedSize：它会锁住 min=max，右下角尺寸手柄就拖不动了。
	setMinimumSize(360, minHeight);
	if (!m_userSized)
		resize(480, autoHeight);
	else
		resize(std::max(width(), 360), std::max(height(), minHeight));
	m_autoSizing = false;
	layoutChildren();
}

void ClipboardPopup::showAt(const QPoint &globalAnchor) {
	ensureSelectionVisible();
	syncGeometry();
	applySearchStyle();
	if (m_search) {
		m_search->clear();
		m_search->selectAll();
	}
	ensureSelectionVisible();
	QScreen *screen = QGuiApplication::screenAt(globalAnchor);
	if (!screen)
		screen = QGuiApplication::primaryScreen();
	const QRect available = screen->availableGeometry();
	int x = std::clamp(globalAnchor.x(), available.left() + 4,
		available.right() - width() - 4);
	int y = globalAnchor.y() + 4;
	if (y + height() > available.bottom() - 4)
		y = globalAnchor.y() - height() - 8;
	y = std::clamp(y, available.top() + 4, available.bottom() - height() - 4);
	move(x, y);
	show();
	raise();
	setFocus();
	if (m_search)
		m_search->setFocus();
	update();
}

void ClipboardPopup::activate(int visibleIndex, bool copyOnly) {
	if (visibleIndex < 0 || visibleIndex >= m_visible.size())
		return;
	const int historyIndex = m_visible.at(visibleIndex);
	const Entry entry = m_history->entries().at(historyIndex);
	// 使用后移到最近区最前（固定标记保留）。
	m_history->addText(entry.text, entry.file, entry.line);
	hide();
	emit pasteRequested(entry.text, copyOnly);
}

void ClipboardPopup::togglePin(int visibleIndex) {
	if (visibleIndex < 0 || visibleIndex >= m_visible.size())
		return;
	const int historyIndex = m_visible.at(visibleIndex);
	const Entry entry = m_history->entries().at(historyIndex);
	if (!m_history->setPinned(historyIndex, !entry.pinned)) {
		const QRect row = rowRect(visibleIndex - m_firstVisible);
		QToolTip::showText(mapToGlobal(QPoint(row.center().x(), row.top())),
			QStringLiteral("最多固定 %1 条；请先取消一条").arg(ClipboardHistory::kMaxPinned),
			this);
		return;
	}
	// 固定后条目会换位置：按文本在新顺序里找回它，保持选中不跳。
	rebuildFilter();
	for (int i = 0; i < m_visible.size(); ++i) {
		const int index = m_visible.at(i);
		if (m_history->entries().at(index).text == entry.text) {
			m_selected = i;
			break;
		}
	}
	ensureSelectionVisible();
	update();
}

void ClipboardPopup::removeEntry(int visibleIndex) {
	if (visibleIndex < 0 || visibleIndex >= m_visible.size())
		return;
	const int historyIndex = m_visible.at(visibleIndex);
	const int position = m_selected;
	m_history->remove(historyIndex);
	rebuildFilter();
	m_selected = std::min(position, std::max(0, int(m_visible.size()) - 1));
	ensureSelectionVisible();
	update();
}

void ClipboardPopup::moveSelection(int delta, bool page) {
	if (m_visible.isEmpty())
		return;
	const int step = page ? visibleRows() : 1;
	m_selected = std::clamp(m_selected + delta * step, 0, int(m_visible.size()) - 1);
	ensureSelectionVisible();
	update();
}

void ClipboardPopup::handleKey(QKeyEvent *event) {
	switch (event->key()) {
	case Qt::Key_Escape:
		hide();
		event->accept();
		return;
	case Qt::Key_Up:
		moveSelection(-1);
		event->accept();
		return;
	case Qt::Key_Down:
		moveSelection(1);
		event->accept();
		return;
	case Qt::Key_PageUp:
		moveSelection(-1, true);
		event->accept();
		return;
	case Qt::Key_PageDown:
		moveSelection(1, true);
		event->accept();
		return;
	case Qt::Key_Home:
		moveSelection(-m_visible.size());
		event->accept();
		return;
	case Qt::Key_End:
		moveSelection(m_visible.size());
		event->accept();
		return;
	case Qt::Key_Return:
	case Qt::Key_Enter:
		activate(m_selected, event->modifiers() & Qt::ControlModifier);
		event->accept();
		return;
	case Qt::Key_Delete:
		removeEntry(m_selected);
		event->accept();
		return;
	case Qt::Key_F2:
		togglePin(m_selected);
		event->accept();
		return;
	case Qt::Key_P:
		if (event->modifiers() & Qt::ControlModifier) {
			togglePin(m_selected);
			event->accept();
			return;
		}
		break;
	default:
		break;
	}
	event->ignore();
}

bool ClipboardPopup::eventFilter(QObject *watched, QEvent *event) {
	if (watched == m_search && event->type() == QEvent::KeyPress) {
		auto *keyEvent = static_cast<QKeyEvent *>(event);
		const int key = keyEvent->key();
		if (key == Qt::Key_Up || key == Qt::Key_Down || key == Qt::Key_PageUp
			|| key == Qt::Key_PageDown || key == Qt::Key_Home || key == Qt::Key_End
			|| key == Qt::Key_Return || key == Qt::Key_Enter || key == Qt::Key_Escape
			|| key == Qt::Key_Delete
			|| key == Qt::Key_F2
			|| (key == Qt::Key_P && (keyEvent->modifiers() & Qt::ControlModifier) != 0)) {
			handleKey(keyEvent);
			return true;
		}
	}
	return QWidget::eventFilter(watched, event);
}

void ClipboardPopup::resizeEvent(QResizeEvent *event) {
	QWidget::resizeEvent(event);
	if (!m_autoSizing && event->oldSize().isValid()
		&& event->size() != event->oldSize()) {
		m_userSized = true;
	}
	layoutChildren();
	ensureSelectionVisible();
	update();
}

void ClipboardPopup::keyPressEvent(QKeyEvent *event) {
	handleKey(event);
	if (!event->isAccepted())
		QWidget::keyPressEvent(event);
}

void ClipboardPopup::wheelEvent(QWheelEvent *event) {
	const int angle = event->angleDelta().y();
	if (angle != 0) {
		// 鼠标滚轮：一格滚一行，选中跟着走并保持可见。
		// angleDelta 正 = 向上滚 = 往前翻（选中上移）。
		const int steps = angle / 120;
		if (steps != 0)
			moveSelection(-steps);
		event->accept();
		return;
	}
	// 触控板：按像素累加，半行折算一步，避免一滑飞很远。
	m_wheelAccum += event->pixelDelta().y();
	while (m_wheelAccum >= kRowHeight / 2) {
		moveSelection(-1);
		m_wheelAccum -= kRowHeight;
	}
	while (m_wheelAccum <= -kRowHeight / 2) {
		moveSelection(1);
		m_wheelAccum += kRowHeight;
	}
	event->accept();
}

void ClipboardPopup::mousePressEvent(QMouseEvent *event) {
	if (event->button() != Qt::LeftButton) {
		QWidget::mousePressEvent(event);
		return;
	}
	const int visibleIndex = visibleIndexAt(event->pos());
	if (visibleIndex < 0) {
		QWidget::mousePressEvent(event);
		return;
	}
	if (starRect(visibleIndex - m_firstVisible).contains(event->pos()))
		togglePin(visibleIndex);
	else {
		m_selected = visibleIndex;
		ensureSelectionVisible();
		update();
	}
	event->accept();
}

void ClipboardPopup::mouseDoubleClickEvent(QMouseEvent *event) {
	const int visibleIndex = visibleIndexAt(event->pos());
	if (visibleIndex >= 0) {
		activate(visibleIndex, false);
		event->accept();
		return;
	}
	QWidget::mouseDoubleClickEvent(event);
}

void ClipboardPopup::contextMenuEvent(QContextMenuEvent *event) {
	const int visibleIndex = visibleIndexAt(event->pos());
	if (visibleIndex < 0)
		return;
	m_selected = visibleIndex;
	ensureSelectionVisible();
	update();
	const int historyIndex = m_visible.at(visibleIndex);
	const bool pinned = m_history->entries().at(historyIndex).pinned;
	QMenu menu(this);
	QAction *pinAction = menu.addAction(pinned ? QStringLiteral("取消固定")
		: QStringLiteral("固定到顶部"));
	QAction *deleteAction = menu.addAction(QStringLiteral("删除这一条"));
	menu.addSeparator();
	QAction *clearAction = menu.addAction(QStringLiteral("清空最近（保留固定）"));
	QAction *chosen = menu.exec(event->globalPos());
	if (chosen == pinAction)
		togglePin(visibleIndex);
	else if (chosen == deleteAction)
		removeEntry(visibleIndex);
	else if (chosen == clearAction) {
		m_history->clearRecent();
		rebuildFilter();
		update();
	}
	event->accept();
}

void ClipboardPopup::paintEvent(QPaintEvent *) {
	QPainter painter(this);
	painter.setRenderHint(QPainter::Antialiasing, true);
	const QPalette pal = palette();
	const QColor border = pal.color(QPalette::Mid);
	const QColor muted = svedit::mutedTextColor(pal);
	const QColor highlight = pal.color(QPalette::Highlight);
	const QColor highlightedText = pal.color(QPalette::HighlightedText);

	// 浮层底色跟随主题（深色/米色主题下不能硬编码浅色）。
	QPainterPath background;
	background.addRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 8, 8);
	painter.fillPath(background, pal.color(QPalette::Window));
	painter.setPen(QPen(border, 1));
	painter.drawPath(background);

	QFont title = QApplication::font();
	title.setPointSizeF(10.5);
	title.setBold(true);
	painter.setFont(title);
	painter.setPen(pal.color(QPalette::Text));
	painter.drawText(QRect(14, 8, 220, 22), Qt::AlignLeft | Qt::AlignVCenter,
		QStringLiteral("剪切板历史"));
	QFont meta = QApplication::font();
	meta.setPointSizeF(9);
	painter.setFont(meta);
	painter.setPen(muted);
	painter.drawText(QRect(width() - 96, 8, 82, 22), Qt::AlignRight | Qt::AlignVCenter,
		QStringLiteral("Esc 关闭"));

	// 搜索框右侧的计数（搜索框本体是 QLineEdit，已为它让出位置）。
	const QRect counterRect(width() - 192, 36, 180, 30);
	if (!m_search || m_search->text().trimmed().isEmpty()) {
		painter.drawText(counterRect, Qt::AlignRight | Qt::AlignVCenter,
			QStringLiteral("固定 %1 · 最近 %2").arg(m_history->pinnedCount())
				.arg(m_history->recentCount()));
	} else {
		painter.drawText(counterRect, Qt::AlignRight | Qt::AlignVCenter,
			QStringLiteral("匹配 %1 条").arg(m_visible.size()));
	}

	const QFont mono = svedit::BundledFont::codeFont(std::max(8.0, m_settings.pointSize - 1.0));
	if (m_visible.isEmpty()) {
		painter.setPen(muted);
		painter.drawText(QRect(0, kListTop, width(), kRowHeight * 2), Qt::AlignCenter,
			m_search && !m_search->text().trimmed().isEmpty()
				? QStringLiteral("没有匹配的条目")
				: QStringLiteral("还没有复制过内容"));
	} else {
		const QRect listRect(0, kListTop, width(), height() - kListTop - kFooterHeight);
		painter.save();
		painter.setClipRect(listRect);
		const int rows = std::min(visibleRows(), int(m_visible.size()) - m_firstVisible);
		const int pinnedVisible = pinnedInVisible();
		for (int row = 0; row < rows; ++row) {
			const int visibleIndex = m_firstVisible + row;
			const int historyIndex = m_visible.at(visibleIndex);
			const Entry &entry = m_history->entries().at(historyIndex);
			const QRect rectRow = rowRect(row);
			const bool selected = visibleIndex == m_selected;
			if (selected) {
				QPainterPath selection;
				selection.addRoundedRect(QRectF(rectRow.adjusted(6, 2, -6, -2)), 5, 5);
				painter.fillPath(selection, highlight);
			}
			const QColor textColor = selected ? highlightedText : pal.color(QPalette::Text);
			painter.setFont(mono);
			painter.setPen(textColor);
			const QString flat = entry.text.split(QLatin1Char('\n')).first();
			const int textWidth = rectRow.width() - 116;
			painter.drawText(QRect(rectRow.left() + 14, rectRow.top() + 4, textWidth, 18),
				Qt::AlignLeft | Qt::AlignVCenter,
				QFontMetrics(mono).elidedText(flat, Qt::ElideRight, textWidth));
			QFont entryMeta = QApplication::font();
			entryMeta.setPointSizeF(9);
			painter.setFont(entryMeta);
			painter.setPen(selected ? highlightedText : muted);
			QString source = entry.file.isEmpty() ? QStringLiteral("系统")
				: QFileInfo(entry.file).fileName()
					+ (entry.line >= 0 ? QStringLiteral(":%1").arg(entry.line + 1) : QString());
			if (entry.truncated)
				source += QStringLiteral(" · 已截断");
			painter.drawText(QRect(rectRow.left() + 14, rectRow.top() + 23, textWidth, 16),
				Qt::AlignLeft | Qt::AlignVCenter,
				QStringLiteral("%1 · %2").arg(source, entry.time.toString(
					QStringLiteral("HH:mm"))));
			// 星标：固定实心，未固定空心。
			painter.setFont(mono);
			painter.setPen(selected ? highlightedText
				: (entry.pinned ? highlight : muted));
			painter.drawText(starRect(row), Qt::AlignRight | Qt::AlignVCenter,
				entry.pinned ? QStringLiteral("★") : QStringLiteral("☆"));
			// 固定区与最近区之间的分隔。
			if (showDivider() && pinnedVisible > 0 && visibleIndex == pinnedVisible - 1) {
				const int dividerTop = rectRow.bottom() + 1;
				QColor dividerColor = pal.color(QPalette::Mid);
				dividerColor.setAlpha(150);
				painter.setPen(QPen(dividerColor, 1));
				painter.drawLine(16, dividerTop, width() - 16, dividerTop);
				QFont tiny = QApplication::font();
				tiny.setPointSizeF(8);
				painter.setFont(tiny);
				painter.setPen(muted);
				painter.drawText(QRect(0, dividerTop, width(), kDividerHeight),
					Qt::AlignCenter, QStringLiteral("最近"));
			}
		}
		painter.restore();

		// 细滚动条
		if (m_visible.size() > visibleRows()) {
			const QRect track(width() - 12, kListTop + 4, 5,
				height() - kListTop - kFooterHeight - 8);
			QPainterPath trackPath;
			trackPath.addRoundedRect(QRectF(track), 2.5, 2.5);
			QColor trackColor = pal.color(QPalette::Shadow);
			trackColor.setAlpha(26);
			painter.fillPath(trackPath, trackColor);
			const int rows = visibleRows();
			const int thumbHeight = std::max(24,
				int(track.height() * rows / int(m_visible.size())));
			const int maxFirst = std::max(1, int(m_visible.size()) - rows);
			const int thumbTop = track.top()
				+ (track.height() - thumbHeight) * m_firstVisible / maxFirst;
			QPainterPath thumb;
			thumb.addRoundedRect(QRectF(track.left(), thumbTop, track.width(), thumbHeight),
				2.5, 2.5);
			QColor thumbColor = muted;
			thumbColor.setAlpha(170);
			painter.fillPath(thumb, thumbColor);
		}
	}

	painter.setPen(QPen(border, 1));
	painter.drawLine(10, height() - 46, width() - 10, height() - 46);
	QFont hint = QApplication::font();
	hint.setPointSizeF(8.0);
	painter.setFont(hint);
	painter.setPen(muted);
	// 两行提示：Qt5 字体更宽，单行会裁掉后半截按键说明。
	const QString hintLine1 = QStringLiteral(
		"↑↓/滚轮 选择 · Enter 粘贴 · Ctrl+Enter 仅复制");
	const QString hintLine2 = QStringLiteral("F2 / Ctrl+P 固定 · Del 删除 · 右键更多");
	painter.drawText(QRect(12, height() - 44, width() - 24, 18),
		Qt::AlignLeft | Qt::AlignVCenter,
		QFontMetrics(hint).elidedText(hintLine1, Qt::ElideRight, width() - 24));
	painter.drawText(QRect(12, height() - 26, width() - 24, 18),
		Qt::AlignLeft | Qt::AlignVCenter,
		QFontMetrics(hint).elidedText(hintLine2, Qt::ElideRight, width() - 24));
}

} // namespace svedit::clipboard
