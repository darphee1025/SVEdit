// 终端里的路径识别：把一行单元格文本变成“可打开的文件/目录 + 行列”。
// 纯逻辑，不依赖控件；cwd 与项目根由调用方传入，便于表驱动测试。
#pragma once

#include <QString>
#include <QStringList>

namespace svedit {

enum class TerminalPathKind { None, File, Directory };

struct TerminalPathHit {
	QString raw;        // 终端里的原始写法（已去掉包裹引号），复制路径用
	QString absolute;   // 解析后的绝对/规范路径，打开与 tooltip 用
	int line = 0;       // 1 基；0 表示没有行号
	int column = 0;     // 1 基；0 表示没有列号
	TerminalPathKind kind = TerminalPathKind::None;
	int cellStart = 0;  // 命中的单元格起止（含两端），画下划线用
	int cellEnd = 0;
	int charStart = -1; // 行内字符起止（[charStart,charEnd)），行式终端下划线用
	int charEnd = -1;

	bool isValid() const { return kind != TerminalPathKind::None; }
};

/// 单元格版本：cells 按列给出（宽字符只保留 leading cell，spacer 传空串；
/// 调用方应把落在 spacer 上的 cellX 回退到前一格）。hyperlinkUris 与 cells 同长，
/// 可为空串。只扫描鼠标所在行。
TerminalPathHit detectTerminalPath(const QStringList &cells,
	const QStringList &hyperlinkUris, int cellX, const QString &cwd,
	const QString &projectRoot, const QStringList &commandBases = QStringList());

/// 光标落在字符 charIndex（0 基）上时的识别（行式终端用）。
TerminalPathHit detectTerminalPathAtText(const QString &lineText, int charIndex,
	const QString &cwd, const QString &projectRoot,
	const QStringList &commandBases = QStringList());

/// 从一行 shell 命令回显里提取 `ls [选项] <目录...>` 的目录基准。
/// 只认裸 `ls`（行首或紧跟提示符），只返回存在的目录；用于解析 `ls <目录>`
/// 列出的裸文件名。cwd 仍优先，命令基准其次，项目根最后。
QStringList terminalPathCommandBases(const QString &lineText, const QString &cwd);

/// 选区版本：trim 后必须是一整条路径；多个 token 时取唯一有效者。
TerminalPathHit detectTerminalPathInText(const QString &text, const QString &cwd,
	const QString &projectRoot);

} // namespace svedit