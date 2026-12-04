// 外部编辑器：把当前文件交给 gvim（或终端 vim/nvim）打开。
#pragma once

#include <QString>
#include <QStringList>

namespace svedit::external {

/// gvim 可执行文件：$SVEDIT_GVIM > configured（设置页）> PATH；找不到返回空。
QString gvimProgram(const QString &configured = QString());

/// gvim 参数：复用 SVEDIT server 的新标签，并按行号定位。
QStringList gvimArguments(const QString &filePath, int oneBasedLine);

} // namespace svedit::external
