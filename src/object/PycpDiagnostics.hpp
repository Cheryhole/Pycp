#ifndef PYCP_DIAGNOSTICS_HPP
#define PYCP_DIAGNOSTICS_HPP

// =============================================================
// 统一诊断格式化（源码行缓存 + Python 风格位置块）
//
// 编译期（词法 / 预处理 / 语法）与运行期（Exception::format()）共用
// 同一份格式化入口，保证输出形态一致、同一处错误只打印一次。
//
// 源码行缓存在 PycpRuntime 中（PYCP_API 导出）：宿主 pycp 把
// PycpFrontend_obj 并入并链接 PycpRuntime，AOT 产物同样链接 PycpRuntime，
// 故三处共享同一份缓存。AOT 产物是独立进程，缓存未命中时优雅回退为
// 原来的两行格式（仅位置行 + 错误文案）。
// =============================================================

#include <string>
#include "object/PycpConfig.hpp"

namespace Pycp {
namespace Diag {

// 登记原始源码文本（按物理行切分，行号 1-based）。
// 同路径重复登记以最后一次为准。登记时会同时写入规范化路径别名，
// 使相对 / 绝对路径都能命中。
PYCP_API void RegisterSource(const std::string& path, const std::string& text);

// 取第 line 行原文；无登记 / 越界 / line < 1 返回空串。
PYCP_API std::string SourceLine(const std::string& path, int line);

// Python 风格位置块：
//   File "<file>", line N[, column M]\n
//       <源码行原文>\n
//       <对齐空格>^\n
// 无源码（缓存未命中 / 越界）时退化为仅位置行。
// column > 0 时 caret 按该列；column <= 0 时指向首个非空白字符。
// 源码行中的 \t 按 4 个显示列计算 caret 对齐。
PYCP_API std::string FormatLocation(const std::string& file, int line, int column);

} // namespace Diag
} // namespace Pycp

#endif // PYCP_DIAGNOSTICS_HPP
