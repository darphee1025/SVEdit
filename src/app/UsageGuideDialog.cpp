#include "app/UsageGuideDialog.h"

#include "resources/ResourcePaths.h"

#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextCursor>
#include <QVBoxLayout>

namespace svedit {

UsageGuideDialog::UsageGuideDialog(QWidget *parent)
	: QDialog(parent) {
	setObjectName(QStringLiteral("usageGuideDialog"));
	setWindowTitle(QStringLiteral("使用指南 - SVEdit"));
	setModal(false);
	resize(980, 720);

	auto *layout = new QVBoxLayout(this);

	auto *searchRow = new QHBoxLayout();
	searchRow->setSpacing(6);
	m_search = new QLineEdit(this);
	m_search->setObjectName(QStringLiteral("usageGuideSearch"));
	m_search->setPlaceholderText(QStringLiteral("在指南中查找（项目语法、快捷键、功能名…）"));
	m_search->setClearButtonEnabled(true);
	searchRow->addWidget(m_search, 1);
	auto *findButton = new QPushButton(QStringLiteral("查找"), this);
	findButton->setObjectName(QStringLiteral("usageGuideFindButton"));
	searchRow->addWidget(findButton);
	m_hint = new QLabel(this);
	m_hint->setObjectName(QStringLiteral("usageGuideHint"));
	searchRow->addWidget(m_hint);
	layout->addLayout(searchRow);

	m_browser = new QTextBrowser(this);
	m_browser->setObjectName(QStringLiteral("usageGuideBrowser"));
	// 指南里的官方文档链接（slang/Verilator）用系统浏览器打开；页内锚点仍由 QTextBrowser 处理。
	m_browser->setOpenExternalLinks(true);
	m_browser->setFrameShape(QFrame::NoFrame);
	layout->addWidget(m_browser, 1);

	auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
	closeButton->setDefault(true);
	connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
	layout->addWidget(closeButton, 0, Qt::AlignRight);

	connect(findButton, &QPushButton::clicked, this, &UsageGuideDialog::findNext);
	connect(m_search, &QLineEdit::returnPressed, this, &UsageGuideDialog::findNext);
	connect(m_search, &QLineEdit::textChanged, this, [this] { m_hint->clear(); });

	loadGuide();
	m_browser->setFocus();
}

void UsageGuideDialog::loadGuide() {
	QFile file(ResourcePaths::usageGuideFile());
	if (file.open(QIODevice::ReadOnly)) {
		m_browser->setHtml(QString::fromUtf8(file.readAll()));
		return;
	}
	m_browser->setHtml(QStringLiteral(
		"<h2>使用指南</h2><p>未找到构建生成的 usage-guide.html。</p>"
		"<p>源码构建请检查 docs/使用指南/*.md；发布包请确认 share/svedit/usage-guide.html 完整。</p>"));
}

void UsageGuideDialog::findNext() {
	if (!m_browser || !m_search)
		return;
	const QString text = m_search->text().trimmed();
	if (text.isEmpty()) {
		m_hint->clear();
		return;
	}
	if (!m_browser->find(text)) {
		// 从文档开头再找一次，实现循环查找。
		QTextCursor cursor = m_browser->textCursor();
		cursor.movePosition(QTextCursor::Start);
		m_browser->setTextCursor(cursor);
		if (m_browser->find(text)) {
			m_hint->setText(QStringLiteral("已回到开头"));
		} else {
			m_hint->setText(QStringLiteral("未找到"));
		}
	} else {
		m_hint->clear();
	}
}

} // namespace svedit
