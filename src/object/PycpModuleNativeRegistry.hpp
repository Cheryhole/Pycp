#ifndef PYCP_MODULE_NATIVE_REGISTRY_HPP
#define PYCP_MODULE_NATIVE_REGISTRY_HPP

// =====================================================================
// 内置模块 native 函数注册表
// ---------------------------------------------------------------------
// 各 stdlib 模块在构造 Module 时把公开函数登记到这里；AOT 生成的
// <module>_view 可直接按「模块名 + 符号名」取得 PycpCFunction 并调用，
// 无需为 native 实现新增 DLL 导出符号（避免破坏 PYCP_EXPORT_MODULE）。
// 类型 / 常量 / 变量仍从真实 Module 经 CAPI 读取。
// =====================================================================

#include "object/PycpConfig.hpp"
#include "object/PycpMethodTable.hpp"

#include <vector>

namespace Pycp {

struct ModuleNativeFunction {
	const char*  name = nullptr;
	PycpCFunction fn  = nullptr;
};

using ModuleNativeFunctionTable = std::vector<ModuleNativeFunction>;

void PYCP_API RegisterModuleNativeFunctions(const char* module_name,
                                            const ModuleNativeFunctionTable& table);

// 未登记时返回 nullptr；调用方应回退到 CAPI get_attr + call。
PycpCFunction PYCP_API FindModuleNativeFunction(const char* module_name,
                                                const char* symbol_name);

} // namespace Pycp

#endif /* PYCP_MODULE_NATIVE_REGISTRY_HPP */
