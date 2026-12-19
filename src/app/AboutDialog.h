// 显示编辑器与 Qt 运行版本。
#pragma once

#include <QDialog>

class QResizeEvent;
class QShowEvent;

namespace svedit {

class AboutDialog : public QDialog {
	Q_OBJECT

public:
	explicit AboutDialog(QWidget *parent = nullptr);

signals:
	void updateRequested();

protected:
	void showEvent(QShowEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;

private:
	// 纵向布局里有自动换行的说明文字：最小尺寸不含 heightForWidth，
	// 窗口偏矮时说明文字可能被截断。
	// 按当前宽度算出实际需要的高度并撑开窗口（ssh -X 等无窗口管理器场景
	// 没人替你执行尺寸提示，必须自己调）。
	void fitHeightToContent();
	bool m_adjustingHeight = false;
};

} // namespace svedit
