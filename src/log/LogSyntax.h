// 仿真/工具日志的高亮分段：纯文本分析，不依赖编辑器，便于单测。
// 只做“这是什么东西”的样式归类，不解析 UVM 语义；边界见 docs/行为契约.md。
#pragma once

#include <QString>
#include <QVector>

namespace svedit::log {

/// 分段样式。颜色映射在 EditorView::applyTheme 里按主题取现有语法色与语义档位色。
enum Style {
	DefaultStyle = 0,
	InfoPrefixStyle,  ///< UVM_INFO、xmsim: 等“说话人”前缀（信息灰）
	TimeStyle,        ///< @ 时间、at time 时间、非零报告计数
	IdStyle,          ///< [ID] 消息源标签
	PromptStyle,      ///< xcelium> / simvision> 等控制台提示符
	RuleStyle,        ///< ---- / ==== / #### 分节线
	PathStyle,        ///< 层次路径、点分信号名
	KeywordStyle,     ///< $finish 等系统任务
	OptionStyle,      ///< 启动参数转储里的 -选项 / +选项
	ArgPathStyle,     ///< 参数里的绝对路径
	SuccessStyle,     ///< passed!
	SuccessBoldStyle, ///< TEST PASSED 等结论行
	WarningStyle,
	WarningBoldStyle,
	ErrorStyle,
	ErrorBoldStyle,
};

struct Span {
	int start = 0; ///< UTF-16 字符下标；调用方负责换算成 UTF-8 字节
	int length = 0;
	int style = DefaultStyle;
};

/// 输出坞与编辑器共用的严重度判定：0=普通，1=警告，2=错误。
/// 子串规则保持输出坞既有行为；行首锚定规则覆盖 UVM/xmsim/VCS/Questa 常见格式。
int severityTier(const QString &line);

/// 把整篇文本逐行切成分段；返回的 start 是全文 UTF-16 字符下标。
QVector<Span> highlight(const QString &text);

} // namespace svedit::log
