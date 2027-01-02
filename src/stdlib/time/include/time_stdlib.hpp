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
#include "object/PycpConfig.hpp"   // PYCP_MODULE_EXPORT

namespace Pycp {

// 构造 time 模块（含全部函数）。
Module* make_time_module();

// 模块入口（定义于 time.cpp，与 PYCP_EXPORT_MODULE 共用链接约定）。
PYCP_MODULE_EXPORT Module* PycpModule_time() PYCP_MODULE_THROWS;

} // namespace Pycp

#endif // PYCP_TIME_STDLIB_HPP
