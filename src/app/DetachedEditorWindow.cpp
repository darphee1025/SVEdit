#include "app/DetachedEditorWindow.h"

#include "app/MainWindow.h"

#include <QCloseEvent>
#include <QLabel>
#include <QTabWidget>
#include <QVBoxLayout>

namespace svedit {

DetachedEditorWindow::DetachedEditorWindow(MainWindow *owner, QWidget *parent)
	: QWidget(parent, Qt::Window), m_owner(owner) {
	setObjectName(QStringLiteral("detachedEditorWindow"));
	setWindowTitle(QStringLiteral("SVEdit · 独立窗口"));
	// 无父窗口的顶层窗口才会进任务栏；关闭时自行销毁，主窗口通过 destroyed 摘除登记。
	setAttribute(Qt::WA_DeleteOnClose, true);
	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(0, 0, 0, 0);
	layout->setSpacing(0);
	m_pathBar = new PathBar(this);
	m_status = new QLabel(this);
	m_status->setObjectName(QStringLiteral("detachedStatusLabel"));
	m_status->setContentsMargins(8, 2, 8, 2);
	m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	layout->addWidget(m_pathBar);
	layout->addWidget(m_status);
	resize(760, 540);
}

void DetachedEditorWindow::attachGroup(QTabWidget *group) {
	if (!group)
		return;
	m_group = group;
	auto *layout = qobject_cast<QVBoxLayout *>(this->layout());
	if (!layout)
		return;
	layout->insertWidget(0, group, 1);
}

void DetachedEditorWindow::setStatusText(const QString &text) {
	if (m_status)
		m_status->setText(text);
}

void DetachedEditorWindow::closeEvent(QCloseEvent *event) {
	if (m_allowClose) {
		event->accept();
		return;
	}
	// 关闭策略在主窗口：归位 / 关闭标签 / 首次询问。
	event->ignore();
	emit closeRequested();
}

void DetachedEditorWindow::changeEvent(QEvent *event) {
	QWidget::changeEvent(event);
	if (event->type() == QEvent::ActivationChange && isActiveWindow())
		emit activated();
}

void DetachedEditorWindow::closeNow() {
	m_allowClose = true;
	close();
}

} // namespace svedit
