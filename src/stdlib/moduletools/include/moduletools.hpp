#ifndef PYCP_MODULETOOLS_HPP
#define PYCP_MODULETOOLS_HPP

// =============================================================
// Pycp moduletools 标准库公开头（moduletools.so / libPycpExt_moduletools.a）
//
// moduletools 是「模块文件夹（package）」特性的配套工具库，只在包清单
// （package.mpycp）及其子文件中使用：
//
//   - this()：返回当前包模块对象（等价于 Python 模块内的模块自身），
//     供清单里覆写 __get_attribute__ / __string__ 等钩子时访问自身命名空间。
//
//   - as_program() / as_library()：声明本包的角色。
//       * program：本包是程序，入口为清单顶层 func main(argv)。
//       * library：本包是库，只能被 import。
//     未声明时由宿主按用途推断（`-m` 直接执行为 program；被 import 为
//     library；AOT 默认为 library），声明与用途冲突即报错。
//
//   - role() / is_program() / is_library()：查询当前角色。
//
//   - aot_mode("debug"|"release")：声明本包 AOT 生成模式；也可写作
//     as_program(mode="debug") / as_library(mode="debug")。CLI 的
//     `pycp -m aot ... --mode=...` 显式指定时优先；未指定时读清单声明，
//     两者都未提供则默认 release。
//
//   - Project()：__codegen__() 返回的项目描述对象，用于向 AOT 声明
//     子模块链接形态与可执行文件名：
//         proj = moduletools.Project()
//         proj.set_executable_name("my_app")
//         proj["obj_a"].static()
//         proj["method_b"].shared()
//         return proj
//
// 动态库导出入口符号 PycpModule_moduletools（extern "C"，按模块名导出）。
// =============================================================

#include "object/PycpConfig.hpp"   // PYCP_MODULE_EXPORT

namespace Pycp {

class Module; // 前置声明（完整定义见 backend/include/PycpModule.hpp）

// 本库的模块名（import moduletools 时匹配）。
constexpr const char* MODULE_NAME = "moduletools";

// 模块入口（定义于 moduletools.cpp，与 PYCP_EXPORT_MODULE 共用链接约定）。
PYCP_MODULE_EXPORT Module* PycpModule_moduletools() PYCP_MODULE_THROWS;

} // namespace Pycp

#endif // PYCP_MODULETOOLS_HPP
