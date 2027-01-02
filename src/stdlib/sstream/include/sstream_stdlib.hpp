#ifndef PYCP_SSTREAM_STDLIB_HPP
#define PYCP_SSTREAM_STDLIB_HPP

// =============================================================
// sstream 标准库公开头（动态库 sstream.so / sstream.dll / sstream.dylib）
//
// sstream 库提供 C++ `std::stringstream` 的 Pycp 等价物：
//   - sstream.StringStream([init])：可变字符串流。用 `<<` 追加任意对象的
//     文本形式（返回流自身以支持链式），用 str() / clear() / length() /
//     empty() 读取与清空；io.print(ss) 直接打印当前内容。
//
// 动态库导出入口符号 PycpModule_sstream（extern "C"，按模块名导出），由运行时
// VM::load_module 经 Pycp::ImportModule 动态加载后 dlsym("PycpModule_sstream") 调用。
// =============================================================

#include "object/PycpConfig.hpp"   // PYCP_MODULE_EXPORT

namespace Pycp {

class Module; // 前置声明（完整定义见 runtime 的 backend/include/PycpModule.hpp）

// 本库的模块名（import sstream 时匹配）。
constexpr const char* MODULE_NAME = "sstream";

// 模块入口（定义于 PycpModule.cpp，与 PYCP_EXPORT_MODULE 共用链接约定）。
PYCP_MODULE_EXPORT Module* PycpModule_sstream() PYCP_MODULE_THROWS;

} // namespace Pycp

#endif // PYCP_SSTREAM_STDLIB_HPP
