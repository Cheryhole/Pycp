#ifndef PYCP_OS_STDLIB_HPP
#define PYCP_OS_STDLIB_HPP

// =============================================================
// pycp os 标准库公开头（动态库 os.so / .dll / .dylib）
//
// os 模块提供文件系统、进程环境与命令执行原语（对齐 Python os / subprocess 常用面）：
//   - mkdir(path [, parents])：创建目录（parents 为真时递归创建）。
//   - listdir(path)：列出目录下的条目名（List[String]）。
//   - join(*parts)：路径拼接（绝对分量会重置，语义同 os.path.join）。
//   - basename(path) / dirname(path)：路径分解。
//   - exists(path) / is_file(path) / is_dir(path)：路径判定。
//   - getenv(name [, default])：读取环境变量（未设置时返回 default，默认 None）。
//   - cwd()：当前工作目录。
//   - chdir(path)：更改当前工作目录。注意：cwd 是 import 查找层之一，
//       改动会影响后续模块查找。
//   - exe_dir()：pycp 可执行文件所在目录。
//   - stdlib_dir()：可执行文件旁的 stdlib/ 目录。
//   - remove(path) / rmdir(path) / rename(old, new) / copy(src, dst) / move(src, dst)：
//       基本文件操作（非递归）。
//   - stat(path) -> Map{size,is_file,is_dir,mtime} / size(path) / mtime(path) /
//       chmod(path, mode)：元数据与权限（chmod 在 Windows 仅“只读”位有效）。
//   - system(command)：走 shell、继承终端，返回退出码（Integer）。
//   - run(command)：shell 形式，捕获输出，返回 Map{"code","stdout","stderr"}。
//   - run(argv)：argv 形式（List[String]），不经 shell 直接启动可执行文件；返回同上。
//   - File(path [, mode])：与 io.File 为【同一类型】（实现已上提至运行时
//       object/PycpFile.hpp，二者共享同一 PycpTypeId::File）。
//
// 跨平台：文件系统用 std::filesystem；命令执行在 POSIX 与 Windows 上行为一致，
// mtime 统一为 epoch 秒。
//
// 动态库导出入口符号 PycpModule_os（extern "C"，按模块名导出）。
// =============================================================

#include "object/PycpConfig.hpp"   // PYCP_MODULE_EXPORT

namespace Pycp {

class Module; // 前置声明（完整定义见 runtime 的 object/PycpModule.hpp）

// 本库的模块名（import os 时匹配）。
constexpr const char* MODULE_NAME = "os";

// 模块入口（定义于 PycpOsModule.cpp，与 PYCP_EXPORT_MODULE 共用链接约定）。
PYCP_MODULE_EXPORT Module* PycpModule_os() PYCP_MODULE_THROWS;

} // namespace Pycp

#endif // PYCP_OS_STDLIB_HPP
