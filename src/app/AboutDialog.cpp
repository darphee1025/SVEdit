#include "app/AboutDialog.h"

#include "app/Version.h"

#include <QColor>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QVBoxLayout>

namespace svedit {
AboutDialog::AboutDialog(QWidget *parent)
	: QDialog(parent) {
	setObjectName(QStringLiteral("aboutDialog"));
	setWindowTitle(QStringLiteral("关于 - SVEdit"));
	setModal(false);
	setWindowFlag(Qt::WindowMinMaxButtonsHint, false);
	resize(430, 195);

	const QColor muted = palette().color(QPalette::Disabled, QPalette::WindowText);
	const QString version = versionString();

	auto *title = new QLabel(this);
	title->setObjectName(QStringLiteral("aboutTitle"));
	title->setText(QStringLiteral(
		"<span style=\"font-size:16pt;font-weight:600\">关于 SVEdit</span>"
		"&nbsp;&nbsp;<span style=\"color:%1\">%2</span>")
		.arg(muted.name(), version.toHtmlEscaped()));

	auto *description = new QLabel(this);
	description->setObjectName(QStringLiteral("aboutDescription"));
	description->setWordWrap(true);
	description->setText(QStringLiteral(
		"<p style=\"margin:0\">Verilog / SystemVerilog / UVM 原生编辑器。</p>"
		"<p style=\"margin:8px 0 0 0\">版本号来自构建 tag（本地开发构建取最近 tag）。"
		"<br/>Qt 运行版本：%1</p>")
		.arg(QString::fromLatin1(qVersion()).toHtmlEscaped()));

	auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
	closeButton->setObjectName(QStringLiteral("aboutCloseButton"));
	closeButton->setDefault(true);
	connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
	auto *buttonRow = new QHBoxLayout;
	auto *updates = new QPushButton("检查更新…", this);
	updates->setObjectName("aboutCheckUpdates");
	connect(updates, &QPushButton::clicked, this, &AboutDialog::updateRequested);
	buttonRow->addWidget(updates);
	buttonRow->addStretch(1);
	buttonRow->addWidget(closeButton);

	auto *layout = new QVBoxLayout(this);
	// 默认约束只在没有显式最小尺寸时套用布局最小值；fitHeightToContent()
	// 会把换算过换行的高度设成最小高度，不能被布局激活时覆盖回去。
	layout->setSizeConstraint(QLayout::SetDefaultConstraint);
	layout->setContentsMargins(18, 16, 18, 14);
	layout->setSpacing(10);
	layout->addWidget(title);
	layout->addWidget(description);
	layout->addLayout(buttonRow);
	setLayout(layout);
}

void AboutDialog::showEvent(QShowEvent *event) {
	QDialog::showEvent(event);
	fitHeightToContent();
}

void AboutDialog::resizeEvent(QResizeEvent *event) {
	QDialog::resizeEvent(event);
	fitHeightToContent();
}

void AboutDialog::fitHeightToContent() {
	if (m_adjustingHeight)
		return;
	QLayout *topLayout = layout();
	if (!topLayout)
		return;
	const int needed = topLayout->totalHeightForWidth(width());
	if (needed <= 0)
		return;
	m_adjustingHeight = true;
	// 只增不减：窗口变窄时换行更多会继续撑高，变宽后保留最小高度避免跳动。
	if (needed > minimumHeight())
		setMinimumHeight(needed);
	if (height() < needed)
		resize(width(), needed);
	m_adjustingHeight = false;
}

} // namespace svedit
