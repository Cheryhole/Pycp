#ifndef PYCP_NATIVE_EXT_HPP
#define PYCP_NATIVE_EXT_HPP

// =============================================================
// Pycp 原生扩展加载（类似 Python 的 pyd / C 扩展）
//
// import 语句可导入 C++ 编写的动态库（Linux .so / Windows .dll /
// macOS .dylib），扩展导出一个入口符号：
//
//   extern "C" Pycp::Module* PycpModule_<name>();
//
// 返回一个已构建好的 Module（Owned，refcount_=1），其命名空间
// 内可放置 Function（复用 PycpCFunction 签名）等对象。
//
// 加载链：VM::load_module 经 Pycp::ImportModule 统一编排，在 registry_
// （.pycp 依赖）之前完成「进程内符号 / stdlib / cwd / 脚本目录」的查找。
// =============================================================

#include "object/PycpObject.hpp"
#include "object/PycpModule.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <string>

namespace Pycp {

// 仅以指针形式使用的字节码模块，避免本头文件反向依赖 PycpBytecode.hpp
// （PycpBytecode.hpp 经 PycpABI.hpp 间接依赖本文件，形成环）。
namespace BC { struct Module; }

// 平台原生动态库后缀（纯原生，无特殊命名）：
//   Linux  ".so" / Windows ".dll" / macOS ".dylib"
const char* native_ext_suffix();

// 当前可执行文件所在目录，惰性计算并缓存（跨平台原语）。
// 如 pycp 位于 /usr/local/bin/pycp，则返回 /usr/local/bin；取不到时返回空串。
// 注：GetStdlibDir() 与本函数都基于它，避免各处重复实现平台分支。
PYCP_API const std::string& GetExeDir();

// 标准库动态库目录（可执行文件旁的 stdlib/），惰性计算并缓存。
// 如 pycp 可执行文件位于 /usr/local/bin/pycp，则返回 /usr/local/bin/stdlib。
PYCP_API const std::string& GetStdlibDir();

// =============================================================
// 模块查找原语
//
// ImportModule 按「进程内符号 -> exe 目录/stdlib -> cwd -> 脚本目录」
// 的顺序编排下列原语，每个原语只负责单一来源的探测。
// =============================================================

// .pycp 源码模块编译器钩子：源码路径 -> 字节码 Module。
// 返回堆分配对象，所有权移交运行时。编译失败时抛异常（由调用方转换为
// 带位置信息的 ImportError）。默认的空实现返回 nullptr，使 .pycp 源码
// 层自动禁用（AOT 生成的独立程序即为此情形，仅识别原生动态库）。
//   注：backend 无法解析 .pycp（parser / Codegen 位于 frontend），故由
//   宿主（PycpMain）注册，避免 libPycpRuntime 反向依赖 frontend。
using SourceModuleCompiler = BC::Module* (*)(const char* path);
void SetSourceModuleCompiler(SourceModuleCompiler fn);

// =============================================================
// 源码「字符串」编译 / 执行 / 解析钩子
// -------------------------------------------------------------
// 与 SetSourceModuleCompiler（按【路径】编译）并列：这三个钩子以【内存源码
// 字符串】为输入，供语言内 stdlib 模块（compile / codebyte / ast）使用。
//
// 运行时（PycpRuntime）不含 parser / codegen，故实现必须由链接了 PycpFrontend
// 的宿主（pycp 可执行文件）注册——延续「backend 无法解析 .pycp，由宿主注入」
// 的设计，避免 stdlib .so 反向依赖前端（Windows 下 DLL 无法解析宿主静态符号）。
//
// 未注册时，下方便捷调用会抛 RuntimeError（提示宿主未链接前端）。
// =============================================================

// 源码字符串 -> 字节码 Module（返回堆分配对象，所有权移交调用方）。
using SourceStringCompiler = BC::Module* (*)(const std::string& source,
                                             const std::string& filename);
PYCP_API void SetSourceStringCompiler(SourceStringCompiler fn);

// 源码字符串 -> 编译并执行，返回顶层结果（Owned）。
//   globals 为可选的 Map：非空时以其内容作为全局命名空间执行，并把执行后
//   新增 / 改动的名字写回该 Map（对齐 Python exec(code, globals)）。
//   globals 为 nullptr / None 时使用全新全局命名空间。
using SourceExecutor = Object* (*)(const std::string& source,
                                   const std::string& filename, Object* globals);
PYCP_API void SetSourceExecutor(SourceExecutor fn);

// 双作用域版本：locals / globals 为活视图 Scope 对象；eval_mode=true 时
// 顶层表达式保留返回值（供 pycp.eval），false 为普通 exec 语义。
using ScopedSourceExecutor = Object* (*)(const std::string& source,
                                         const std::string& filename,
                                         Object* locals, Object* globals,
                                         bool eval_mode);
PYCP_API void SetScopedSourceExecutor(ScopedSourceExecutor fn);

// 源码字符串 -> AST 根节点（已转换为 pycp 对象，供 ast.parse 使用）。返回 Owned。
using SourceParser = Object* (*)(const std::string& source,
                                 const std::string& filename);
PYCP_API void SetSourceParser(SourceParser fn);

// 便捷调用：钩子未注册时抛 RuntimeError，语义见各自的钩子类型。
PYCP_API BC::Module* CompileSourceString(const std::string& source,
                                         const std::string& filename);
PYCP_API Object* ExecSourceString(const std::string& source,
                                  const std::string& filename, Object* globals);
PYCP_API Object* ExecSourceStringScoped(const std::string& source,
                                        const std::string& filename,
                                        Object* locals, Object* globals,
                                        bool eval_mode);
PYCP_API Object* ParseSourceString(const std::string& source,
                                   const std::string& filename);

// =============================================================
// 源码「模块集」加载钩子（递归解析入口及其 import 依赖）
// -------------------------------------------------------------
// 对应前端的 ModuleLoader::load_all：aot 模块需要一次性拿到「入口 + 全部
// 依赖模块」的字节码与包名集合，才能在 pycp 里做形态决策与逐模块翻译。
// 与前三个钩子同理：运行时不含 parser/codegen，实现由宿主注册。
// =============================================================

//   entry_path     : 入口 .pycp 文件，或模块文件夹（目录 / package.mpycp 清单）
//   out_entry_name : 入口模块名（包为包名，普通文件为去扩展名的 basename）
//   out_modules    : 模块名 -> 堆分配 BC::Module*（所有权移交调用方）
//   out_packages   : 模块文件夹（包）名集合
using SourceModuleSetLoader = void (*)(const std::string& entry_path,
                                       std::string* out_entry_name,
                                       std::map<std::string, BC::Module*>* out_modules,
                                       std::set<std::string>* out_packages);
PYCP_API void SetSourceModuleSetLoader(SourceModuleSetLoader fn);

// 便捷调用：钩子未注册时抛 RuntimeError。
PYCP_API void LoadSourceModuleSet(const std::string& entry_path,
                                  std::string* out_entry_name,
                                  std::map<std::string, BC::Module*>* out_modules,
                                  std::set<std::string>* out_packages);

// =============================================================
// 命令行参数（argv）注入
//
// 宿主（PycpMain 解释器入口 / AOT 生成的 main）在启动时一次性写入，
// 由 pycp 内置模块在构造时经 GetArgv() 读取并暴露为 pycp.argv
// （语义对齐 Python 的 sys.argv）。默认空 vector => pycp.argv == []。
//   - 解释运行：宿主传入 [脚本名, 脚本参数...]，不含 pycp 可执行文件本身。
//   - AOT 产物：宿主透传完整 argc/argv，argv[0] 为程序路径（对齐 sys.argv[0]）。
// 该状态进程级、写一次读多次，普通全局变量即可（无需原子/锁）。
// =============================================================
void SetArgv(const std::vector<std::string>& args);

// 返回注入的参数列表（只读引用；未注入时为空 vector）。
const std::vector<std::string>& GetArgv();

// 第 1 层（前）：在当前进程已加载的全局符号表中查找 PycpModule_<name>。
//   Linux/macOS : dlsym(RTLD_DEFAULT, ...)
//   Windows     : GetModuleHandle(NULL) + GetProcAddress（仅主程序模块）
// 未找到返回 nullptr（属正常，交由后续层级继续）。
// 找到但入口返回 nullptr 时抛 ImportError——符号存在即表明明确的链接
// 意图，静默下探会掩盖「静态库成员被链接器丢弃」这类问题。
Module* LoadLinkedModule(const std::string& name);

// 单目录探测原语：仅在 dir 指定的单一目录下查找模块，不跨目录回退。
//   dir 为空时表示当前工作目录。
// 同一目录内的探测顺序（源码形态优先于原生扩展，包优先于同名文件）：
//   ① <dir>/<name（点号转目录）>/package.mpycp  ：模块文件夹的清单
//   ② <dir>/<name（点号转目录）>.pycp        ：源码（经 SourceModuleCompiler）
//   ③ <dir>/<name（点号转目录）>.cpycp       ：已编译字节码（运行时自身
//      反序列化，【不】依赖宿主编译器钩子，AOT 独立程序同样可用）
//   ④ <dir>/<name><suffix>                   ：原生动态库（文件名用原点号名，
//      与 AOT 产物的 OUTPUT_NAME 一致）
//   返回非 nullptr          : 已初始化完成的模块对象（Owned）。
//   返回 nullptr 且 *out_source 非 nullptr : 命中源码 / 字节码 / 包清单，
//                            已备好字节码但尚未执行顶层，交由 VM 完成执行。
//   二者皆 nullptr          : 本目录下不存在该模块的任何形式。
//   *out_source_is_package  : 命中形式是否为「模块文件夹清单」（供 VM 把该
//                            模块标记为包模块，启用脚本属性钩子与角色校验）。
Module* LoadNativeModuleFrom(const std::string& dir, const std::string& name,
                             BC::Module** out_source = nullptr,
                             bool* out_source_is_package = nullptr);

// 兼容旧入口：等价于按既有顺序（cwd -> search_dir -> stdlib）依次调用
// LoadNativeModuleFrom。新代码应直接使用 LoadNativeModuleFrom 自行编排，
// 保留本函数仅为不破坏既有外部调用方。
Module* LoadNativeModule(const std::string& name,
                         const std::string& search_dir,
                         BC::Module** out_source = nullptr);

// 统一关闭所有已加载的 dlopen 句柄并清空句柄缓存（进程退出前调用）。
void NativeExt_Finalize();

// 注：拆箱辅助（旧 ArgInt/ArgString/ArgBool）已随旧参数框架一并删除。
// 参数个数 / 名字由 PycpExtension.hpp 的参数规范表声明，值的类型判断
// 由业务函数在拿到 Object* 后自行完成（框架不做类型检查）。

} // namespace Pycp

#endif // PYCP_NATIVE_EXT_HPP
