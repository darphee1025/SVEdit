#include "app/AboutDialog.h"

#include "app/Version.h"
#include "resources/ResourcePaths.h"

#include <QColor>
#include <QDir>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPushButton>
#include <QResizeEvent>
#include <QShowEvent>
#include <QUrl>
#include <QVBoxLayout>

namespace svedit {
namespace {

/// 二维码图片按面板宽度等比缩放；QLabel 默认 sizeHint 会按原图撑宽对话框。
class ScaledPixmapLabel : public QLabel {
public:
	explicit ScaledPixmapLabel(QWidget *parent = nullptr)
		: QLabel(parent) {
		setAlignment(Qt::AlignCenter);
		setMinimumHeight(180);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
	}

	void setSource(const QPixmap &pixmap) {
		m_source = pixmap;
		rescale();
	}

	QSize sizeHint() const override { return QSize(260, 180); }

protected:
	void resizeEvent(QResizeEvent *event) override {
		QLabel::resizeEvent(event);
		rescale();
	}

private:
	void rescale() {
		if (m_source.isNull() || width() <= 0 || height() <= 0)
			return;
		QLabel::setPixmap(m_source.scaled(size(), Qt::KeepAspectRatio,
			Qt::SmoothTransformation));
	}

	QPixmap m_source;
};

} // namespace

AboutDialog::AboutDialog(QWidget *parent)
	: QDialog(parent) {
	setObjectName(QStringLiteral("aboutDialog"));
	setWindowTitle(QStringLiteral("关于与赞助 - SVEdit"));
	setModal(false);
	setWindowFlag(Qt::WindowMinMaxButtonsHint, false);
	resize(680, 560);

	const QColor muted = palette().color(QPalette::Disabled, QPalette::WindowText);
	const QString version = versionString();

	auto *title = new QLabel(this);
	title->setObjectName(QStringLiteral("aboutTitle"));
	title->setText(QStringLiteral(
		"<span style=\"font-size:16pt;font-weight:600\">关于与赞助 SVEdit</span>"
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

	auto *separator = new QFrame(this);
	separator->setFrameShape(QFrame::HLine);
	separator->setFrameShadow(QFrame::Sunken);

	auto *supportText = new QLabel(this);
	supportText->setObjectName(QStringLiteral("aboutSupportText"));
	supportText->setWordWrap(true);
	supportText->setText(QStringLiteral(
		"如果觉得有用，欢迎关注我的小红书或微信赞赏，是您的关注和赞赏，"
		"让开源项目走的更远。无论是否赞赏，工具都是开源免费的。"));

	auto makeQrCard = [this, &muted](const QString &imageName, const QString &imageObject,
		const QString &caption, const QString &captionObject) {
		auto *card = new QFrame(this);
		card->setObjectName(imageObject + QStringLiteral("Card"));
		card->setFrameShape(QFrame::StyledPanel);
		card->setFrameShadow(QFrame::Plain);
		auto *layout = new QVBoxLayout(card);
		// 二维码区高度固定为 180 + 说明行；把最小尺寸上报给外层，
		// 否则 Qt5 字体变大时对话框会把卡片压扁，说明文字盖到图片上。
		layout->setSizeConstraint(QLayout::SetMinimumSize);
		layout->setContentsMargins(12, 12, 12, 10);
		layout->setSpacing(8);

		auto *image = new ScaledPixmapLabel(card);
		image->setObjectName(imageObject);
		image->setAccessibleName(caption);
		const QString path = QDir(ResourcePaths::imageDirectory()).filePath(imageName);
		const QPixmap pixmap(path);
		if (pixmap.isNull()) {
			image->setText(QStringLiteral("二维码图片缺失：<br/>images/%1")
				.arg(imageName.toHtmlEscaped()));
			image->setWordWrap(true);
			image->setAlignment(Qt::AlignCenter);
			image->setProperty("imageLoaded", false);
		} else {
			image->setSource(pixmap);
			image->setProperty("imageLoaded", true);
		}
		layout->addWidget(image, 1);

		auto *captionLabel = new QLabel(caption, card);
		captionLabel->setObjectName(captionObject);
		captionLabel->setAlignment(Qt::AlignCenter);
		QFont font = captionLabel->font();
		font.setBold(true);
		captionLabel->setFont(font);
		layout->addWidget(captionLabel);
		return card;
	};

	auto *qrRow = new QHBoxLayout;
	qrRow->setSpacing(12);
	qrRow->addWidget(makeQrCard(QStringLiteral("xhs.png"),
		QStringLiteral("aboutXhsQr"), QStringLiteral("小红书"),
		QStringLiteral("aboutXhsCaption")), 1);
	qrRow->addWidget(makeQrCard(QStringLiteral("wxzsm.png"),
		QStringLiteral("aboutWechatQr"), QStringLiteral("微信赞赏"),
		QStringLiteral("aboutWechatCaption")), 1);

	auto *repository = new QLabel(this);
	repository->setObjectName(QStringLiteral("aboutRepository"));
	repository->setTextFormat(Qt::RichText);
	repository->setTextInteractionFlags(Qt::TextBrowserInteraction);
	repository->setOpenExternalLinks(true);
	repository->setText(QStringLiteral(
		"仓库地址：<a href=\"https://cnb.cool/linshi-2026/svedit\">"
		"cnb.cool/linshi-2026/svedit</a>"));

	auto *closeButton = new QPushButton(QStringLiteral("关闭"), this);
	closeButton->setObjectName(QStringLiteral("aboutCloseButton"));
	closeButton->setDefault(true);
	connect(closeButton, &QPushButton::clicked, this, &QDialog::close);
	auto *buttonRow = new QHBoxLayout;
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
	layout->addWidget(separator);
	layout->addWidget(supportText);
	layout->addLayout(qrRow);
	layout->addWidget(repository);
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
