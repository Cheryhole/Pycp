#ifndef PYCP_JSON_HPP
#define PYCP_JSON_HPP

// json 标准库模块头：实现在 json.cpp 内（匿名命名空间），
// 入口由 PYCP_EXPORT_MODULE(json) 定义。
#include "object/PycpConfig.hpp"   // PYCP_MODULE_EXPORT

namespace Pycp {

class Module; // 前置声明（完整定义见 runtime 的 object/PycpModule.hpp）

// 模块入口（定义于 json.cpp，与 PYCP_EXPORT_MODULE 共用链接约定）。
PYCP_MODULE_EXPORT Module* PycpModule_json() PYCP_MODULE_THROWS;

} // namespace Pycp

#endif // PYCP_JSON_HPP
