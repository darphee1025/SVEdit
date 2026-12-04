#include "app/ChangelogDialog.h"

#include "app/Version.h"
#include "compat/QtCoreCompat.h"
#include "resources/ResourcePaths.h"

#include <QDir>
#include <QFile>
#include <QPushButton>
#include <QTextBrowser>
#include <QTextStream>
#include <QVBoxLayout>

namespace svedit {

QVector<ChangelogEntry> parseChangelogText(const QString &text) {
	QVector<ChangelogEntry> entries;
	const QStringList lines = text.split(QLatin1Char('\n'));
	for (QString line : lines) {
		line = line.trimmed();
		if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
			continue;
		// 行首 token 是版本号（tag 形如 vYYMMDD.N）；其余整段为摘要。
		const int space = line.indexOf(QLatin1Char(' '));
		if (space <= 0)
			continue;
		const QString version = line.left(space);
		const QString summary = line.mid(space + 1).trimmed();
		if (!version.startsWith(QLatin1Char('v')) || summary.isEmpty())
			continue;
		entries.append({version, summary});
	}
	return entries;
}

QVector<ChangelogEntry> changelogEntries() {
	const QString root = ResourcePaths::root();
	if (root.isEmpty())
		return {};
	QFile file(QDir(root).filePath(QStringLiteral("changelog.txt")));
	if (!file.open(QIODevice::ReadOnly))
		return {};
	QTextStream stream(&file);
	compat::setUtf8(stream); // Qt5 用 setCodec，Qt6 用 setEncoding
	return parseChangelogText(stream.readAll());
}

ChangelogDialog::ChangelogDialog(QWidget *parent)
	: QDialog(parent) {
	setObjectName(QStringLiteral("changelogDialog"));
	setWindowTitle(QStringLiteral("更新日志 - SVEdit"));
	setModal(false);
	setWindowFlag(Qt::WindowMinMaxButtonsHint, false);
	resize(560, 480);

	auto *browser = new QTextBrowser(this);
	browser->setObjectName(QStringLiteral("changelogBrowser"));
	browser->setOpenExternalLinks(false);
	browser->setFrameShape(QFrame::NoFrame);

	auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
	closeButton->setDefault(true);
	connect(closeButton, &QPushButton::clicked, this, &QDialog::close);

	auto *layout = new QVBoxLayout(this);
	layout->addWidget(browser, 1);
	layout->addWidget(closeButton, 0, Qt::AlignRight);
	setLayout(layout);
	appendChangelogText();
}

void ChangelogDialog::appendChangelogText() {
	auto *browser = findChild<QTextBrowser *>(QStringLiteral("changelogBrowser"));
	if (!browser)
		return;
	const QVector<ChangelogEntry> entries = changelogEntries();
	if (entries.isEmpty()) {
		// 数据缺失时如实说明，不显示伪造内容；文件随包分发，正常不应走到这里。
		browser->setHtml(QStringLiteral(
			"<h2>更新日志</h2><p>未找到更新日志数据（随包文件 changelog.txt）。</p>"
			"<p>请确认安装包完整：share/svedit/changelog.txt</p>"));
		return;
	}
	const QString runningVersion = versionString();
	QString html = QStringLiteral("<h2>更新日志</h2>");
	for (const ChangelogEntry &entry : entries) {
		QString versionText = entry.version;
		if (entry.version == runningVersion)
			versionText += QStringLiteral("（当前版本）");
		html += QStringLiteral("<h3>%1</h3><p>%2</p>")
			.arg(versionText.toHtmlEscaped(), entry.summary.toHtmlEscaped());
	}
	browser->setHtml(html);
}

} // namespace svedit
