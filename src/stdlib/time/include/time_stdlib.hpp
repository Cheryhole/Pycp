#ifndef PYCP_TIME_STDLIB_HPP
#define PYCP_TIME_STDLIB_HPP

// =============================================================
// Pycp time 标准库公开头（time 动态库 / libPycpExt_time.a）
//
// 提供最小实用集：
//   - time()      Unix epoch 秒（Float）
//   - monotonic() 单调时钟秒（Float，起点未定义）
//   - sleep(sec)  按秒阻塞（非负 Integer / Float）
//
// 入口：导出符号 PycpModule_time（按模块名命名，extern "C"）。
// =============================================================

#include "object/PycpModule.hpp"

namespace Pycp {

// 构造 time 模块（含全部函数）。
Module* make_time_module();

} // namespace Pycp

#endif // PYCP_TIME_STDLIB_HPP
