// Qt 版本兼容层：让同一份源码在 Qt6（deepin 25）与 Qt5.15（CentOS 7.9 基线）下都能构建。
//
// 设计原则：
//   - 不引入 Qt6Core5Compat / QTextCodec：UTF-8 校验自己实现，行为在两个 Qt 版本上完全一致；
//   - 只在“确实不同”的地方分叉，其余保持单一代码路径；
//   - 这里不放业务逻辑，只做版本差异吸收。
#pragma once

#include <QByteArray>
#include <QPoint>
#include <QString>

class QScreen;

namespace svedit {
namespace compat {

/// 严格 UTF-8 校验：拒绝过长编码、代理区码位、超出 U+10FFFF、孤立续字节与截断序列。
bool isValidUtf8(const QByteArray &data);

/// 校验通过返回解码文本；不通过时 *valid=false（若提供）并返回空字符串。
QString utf8Decode(const QByteArray &data, bool *valid = nullptr);

/// 用户状态目录（XDG_STATE_HOME，缺省 $HOME/.local/state）。
/// Qt6 有 QStandardPaths::GenericStateLocation，Qt5 没有；这里按同一套 XDG 规则自己算，
/// 保证两个版本落到同一个位置，而不是给 Qt5 随便找个替代枚举。
QString stateLocation();

/// 取全局坐标所在屏幕，取不到时回退主屏幕（可能返回 nullptr，调用方需处理）。
QScreen *screenAtOrPrimary(const QPoint &globalPos);

/// 供诊断显示的实际 Qt 主版本。
int qtMajorVersion();

} // namespace compat
} // namespace svedit
