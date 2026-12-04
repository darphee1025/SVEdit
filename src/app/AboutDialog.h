// “关于与赞助”对话框：版本/运行环境、开源仓库地址，以及作者的小红书与
// 微信赞赏二维码。图片随包放在 resources/images/，缺失时给出明确路径提示，
// 不显示空白图。
#pragma once

#include <QDialog>

class QResizeEvent;
class QShowEvent;

namespace svedit {

class AboutDialog : public QDialog {
	Q_OBJECT

public:
	explicit AboutDialog(QWidget *parent = nullptr);

protected:
	void showEvent(QShowEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private:
	// 纵向布局里有自动换行的说明文字：最小尺寸不含 heightForWidth，
	// 窗口偏矮时布局会把二维码卡片压到最小高度以下并互相重叠。
	// 按当前宽度算出实际需要的高度并撑开窗口（ssh -X 等无窗口管理器场景
	// 没人替你执行尺寸提示，必须自己调）。
	void fitHeightToContent();
	bool m_adjustingHeight = false;
};

} // namespace svedit
