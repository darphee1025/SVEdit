// 构建时注入的版本号：tag 构建为 tag 名，开发构建为 git describe。
#pragma once

#include <QString>

namespace svedit {

QString versionString();

} // namespace svedit
