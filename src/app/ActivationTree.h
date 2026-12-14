#pragma once

#include <QKeyEvent>
#include <QTreeWidget>

namespace svedit {
// macOS 可把 Return 当成重命名。导航树统一由 Enter 激活当前项，
// 消费事件以免其他平台再由 QAbstractItemView 激活一次。
class ActivationTree final : public QTreeWidget {
public:
	using QTreeWidget::QTreeWidget;

protected:
	void keyPressEvent(QKeyEvent *event) override {
		const auto modifiers = event->modifiers() & ~Qt::KeypadModifier;
		if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter)
			&& !modifiers && state() != EditingState && currentItem()
			&& (currentItem()->flags() & Qt::ItemIsEnabled)) {
			event->accept();
			emit activated(currentIndex());
			return;
		}
		QTreeWidget::keyPressEvent(event);
	}
};
} // namespace svedit
