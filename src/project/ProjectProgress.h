// 项目/UVM 分析的进度回调：stage 为当前阶段（可含文件名），
// current/total 为当前阶段进度；total <= 0 表示不确定。返回 false 请求取消。
#pragma once

#include <QString>

#include <functional>

namespace svedit::project {

using ProgressCallback = std::function<bool(const QString &stage, int current, int total)>;

} // namespace svedit::project
