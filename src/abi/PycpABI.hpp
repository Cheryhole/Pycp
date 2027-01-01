#ifndef PYCP_ABI_HPP
#define PYCP_ABI_HPP

// =============================================================
// Pycp 公共 ABI（C++ 风格导出，供未来 Native Compiler 依赖）
//
// 该头文件是 Runtime 对外的稳定边界：
//   - 不直接暴露内部 class 布局 / vtable 细节
//   - 所有对象经 PycpObject* 句柄操作
//   - 运算经 Add / Sub ... 自由函数封装，
//     内部转调现有虚函数（__addition__ 等）
//   - 调用统一为 Call(callable, argv, argc) 形态
//   - 对象构造经各类型的静态工厂方法（Integer::FromLong /
//     String::FromCString / List::New / Module::New / Class::New /
//     Instance::New / File::FromStream 等）
//
// 未来 Native Compiler 只需依赖 pycp.h（本头 umbrellized 后）。
//
// 命名约定（见 PycpConfig.hpp）：
//   - 下方 namespace Pycp 内的自由函数【不】带 PYCP 前缀，
//     由 PYCP_API 提供 C++ 风格导出（保留 namespace，可重载）。
//   - 文件末尾 extern "C" 区块提供带 PYCP 前缀的 C 语言 ABI 别名，
//     仅作转发，供 C / FFI 使用。
// =============================================================

#include "object/PycpConfig.hpp"
#include "object/PycpObject.hpp"
#include "object/PycpGC.hpp"
#include "vm/PycpEnvironment.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpString.hpp"
#include "object/PycpManager.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpList.hpp"
#include "object/PycpException.hpp"

#include <string>
#include <cstddef>
#include <istream>
#include <ostream>

namespace Pycp {

class Module;
class Class;
class Instance;
class File;

// 仅以指针形式使用的字节码模块，避免本头文件反向依赖 PycpBytecode.hpp
// （PycpBytecode.hpp 经 PycpABI.hpp 与本文件形成环）。
namespace BC { struct Module; }

// 通用属性访问/赋值：对任意对象（模块/类/实例/文件）执行。
//   GetAttr 返回 Owned 引用；调用方负责 Decref。未找到抛 AttributeError。
//   SetAttr 接管 value 所有权（内部按需 Incref）。
PYCP_API Object* GetAttr(Object* obj, const std::string& name);
PYCP_API void SetAttr(Object* obj, const std::string& name, Object* value);

// 下标运算：内部转调 __get_item__ / __set_item__。
//   GetItem 返回 Owned；SetItem 返回 Owned（通常为 None）。
PYCP_API Object* GetItem(Object* obj, Object* key);
PYCP_API Object* SetItem(Object* obj, Object* key, Object* value);

// 装饰器通用化辅助（VM 与 AOT 产物共用）：
//   ApplyDecorator 把被装饰对象 target 作为参数调用装饰器函数 deco，
//   用返回值替换 target（返回 Owned）。
//   ApplyDecoratorVisibility 用临时占位对象调用 deco 以确定可见性
//   （返回 target 是否私有）。deco 必须可调用，否则抛 TypeError。
PYCP_API Object* ApplyDecorator(Object* deco, Object* target,
                                const std::string& file, int line);
PYCP_API bool ApplyDecoratorVisibility(Object* deco,
                                       const std::string& file, int line);

// 类成员装饰：一次读取可见性 + 只读两种标志（VM 与 AOT 的 MAKE_CLASS 用）。
struct MemberFlags {
	bool priv = false;
	bool readonly = false;
};
PYCP_API MemberFlags ApplyDecoratorMemberFlags(Object* deco,
                                               const std::string& file, int line);

// 叠加装饰器（多个装饰器作用于同一目标）：
//   decos 按源码【自上而下】顺序给出，decos[count-1] 最靠近目标、最先应用。
//   ApplyDecoratorChain 由内向外逐层应用并返回最终对象（Owned）；
//   target 的所有权仍归调用方；任一步装饰器返回非 Function 抛 TypeError。
//   ApplyDecoratorMemberFlagsChain 用同一占位对象串联应用装饰器，读取最终
//   对象的可见性 + 只读标志（= ApplyDecoratorMemberFlags 的多装饰器版）。
//   count 必须 >= 1，调用方保证 decos 至少含 count 个元素。
PYCP_API Object* ApplyDecoratorChain(Object** decos, std::size_t count,
                                     Object* target,
                                     const std::string& file, int line);
PYCP_API MemberFlags ApplyDecoratorMemberFlagsChain(Object** decos, std::size_t count,
                                                    const std::string& file, int line);

// globals map 指针 -> 所属 Module 的进程级注册表：执行模块顶层前登记，
// 使 Env::Store 覆盖全局名时能查询该模块的只读绑定（常量）。
//   globals 为模块命名空间 map 指针（void* 避免暴露具体类型）。
PYCP_API void BindGlobalsModule(void* globals, Module* mod);
PYCP_API Module* LookupGlobalsModule(void* globals);

// 登记模块绑定级属性：以 globals 中 name 当前值的 is_private()/is_readonly()
// 写入所属 Module 的 binding_attrs_（供 @private/@readonly 声明式访问控制）。
// VM 与 AOT 共用（对应 MARK_BINDING opcode）。
PYCP_API void MarkBinding(void* globals, const std::string& name);

// 运算：内部转调虚函数，返回 Owned 结果
PYCP_API Object* Add(Object* lhs, Object* rhs);
PYCP_API Object* Sub(Object* lhs, Object* rhs);
// 一元取负：与 VM 的 UNARY_NEG 共用同一虚方法，保证溢出文案一致。
PYCP_API Object* Neg(Object* value);
PYCP_API Object* Mul(Object* lhs, Object* rhs);
PYCP_API Object* Div(Object* lhs, Object* rhs);
PYCP_API Object* Pow(Object* lhs, Object* rhs);

// 位移：op 分发到 __left_shift__ / __right_shift__（与 Add/Sub 同构）。
PYCP_API Object* LShift(Object* lhs, Object* rhs);
PYCP_API Object* RShift(Object* lhs, Object* rhs);

// 按位运算：统一分发到左操作数的 __or__ / __xor__ / __and__。
// 名称使用 BitOr/BitXor/BitAnd，避免与 AotSupport 中逻辑 Or/And 冲突。
PYCP_API Object* BitOr(Object* lhs, Object* rhs);
PYCP_API Object* BitXor(Object* lhs, Object* rhs);
PYCP_API Object* BitAnd(Object* lhs, Object* rhs);

// 比较：op 取值 0~5（LT/LE/EQ/NE/GT/GE），内部按 op 分发到对应比较虚函数。
// 返回 Owned Boolean（True/False）。
// 异类型时 EQ→False、NE→True，其余抛 TypeError（与 VM COMPARE_OP 语义一致）。
PYCP_API Object* Compare(Object* lhs, Object* rhs, int op);

// 成员测试（`in` 运算符）：转调 container->__contains__(value)，返回 Owned
// Boolean。container 为右操作数、value 为左操作数；container 未实现
// __contains__ 且不可迭代时抛 TypeError。
PYCP_API Object* Contains(Object* container, Object* value);

// 逻辑取反（`not` / `!`）：按 value 的真值（IsFalse，统一经 __boolean__）
// 返回 Owned Boolean —— value 为假返回 True，否则返回 False。
PYCP_API Object* Not(Object* value);

// 真值判定：nullptr / None / Integer 0 视为假，其余为真。
PYCP_API bool IsFalse(Object* v);

// 统一调用入口（见路线图第 5/6 步）
//   callable : 可调用对象（Function 等）
//   argv     : 参数数组（Borrowed）
//   argc     : 参数数量
// 返回 Owned 结果；参数数量或类型不符时抛异常
PYCP_API Object* Call(Object* callable, Object** argv, std::size_t argc);

// 带关键字实参的统一调用入口（VM CALL_KW 与 AOT 共用）：
//   callable : Function（含 BoundMethod）或 Class（实例化）
//   argv     : 位置实参数组（Borrowed）
//   argc     : 位置实参个数
//   kwargs   : 关键字实参字典（Borrowed，可为 nullptr，等价于无关键字）
// 返回 Owned 结果；名字 / 个数不符时抛 TypeError。
PYCP_API Object* CallKw(Object* callable, Object** argv, std::size_t argc,
                        Map* kwargs);

// AOT 生成代码专用：为「尚无位置信息」的当前异常补上调用点位置后重抛。
// 解释器在 execute() 的 catch 里做同样的事（见 PycpBytecodeVM.cpp），本函数
// 让 AOT 产物对「调用点抛出且自身不带位置」的异常（参数绑定错误、不可调用、
// 原生函数内部错误等）给出一致的 `File "...", line N` 前缀。
// 仅在 catch 块内调用；异常已带位置、或不是 Pycp::Exception 时原样传播。
[[noreturn]] PYCP_API void RethrowWithPosition(const char* file, int lineno);

// 关键字实参字典构建（CALL_KW 的 VM / AOT 生成代码共用）。
//   NewKwargs  : 新建空 Map（Owned，由调用方 Decref）
//   KwargsSet  : 写入一项（name 须为 String；内部持有引用，调用方无需接管返回值）
PYCP_API Map* NewKwargs();
PYCP_API void KwargsSet(Map* kwargs, Object* name, Object* value);

// =============================================================
// 模块导入（动态模块导入，类似 CPython 的 PyImport_ImportModule）
// =============================================================
//
// 按模块名从运行时动态来源加载并返回 Pycp::Module*（Borrowed，不增引用；
// 调用方负责视需要 Incref）。只处理：
//   .pycp 源码、.cpycp 字节码、模块文件夹（package.mpycp）、动态库。
// 静态链接模块（AOT 静态翻译模块 / 静态内置扩展）【不】通过本函数查找或
// 初始化，由生成代码直接调用 PycpModule_<name>（见 InitStaticModule）。
//
// 查找顺序（命中即终止，不再下探）：
//
//   0) 进程级缓存（跨 VM 实例、跨 AOT 调用共享；含初始化中的占位模块）
//   1) 当前工作目录（cwd）
//   2) 脚本所在目录（SetModuleSearchDir 设置；为 "." 时与 cwd 重合而跳过）
//   3) 可执行文件所在目录的 stdlib/
//   4) 子模块回退：`a.b` 先导入父模块 `a`，再取其同名模块成员
//
// 文件系统层采用「本地优先」：离用户最近的候选先探测，故本地同名模块
// （含源码）优先于 stdlib/ 下的内置扩展。每个目录内部依次探测
// 「包目录 → .pycp 源码 → .cpycp 字节码 → 同名动态库」：源码优先使
// "改源码即生效"，也允许在 stdlib/ 下放置与内置扩展同名的 .pycp 来覆盖它。
//
// .pycp 源码需宿主经 SetSourceModuleCompiler 注册编译器钩子，未注册时
// 该候选形式自动禁用（AOT 生成的独立程序仅识别动态库），这正是「转译
// 产物不能调用未转译源码」的实现基础。
//
// 已知限制：进程级缓存不按 mtime/内容哈希失效，故同一进程内修改 .pycp
// 源码不会重新加载（重启进程后生效）。
//
// 返回值三态：
//   非 nullptr                        : 已初始化完成的模块对象
//   nullptr 且 *out_source 非 nullptr : 命中源码 / 字节码 / 模块文件夹清单，
//                                       已备好字节码但尚未执行顶层，由 VM
//                                       执行并接管
//   二者皆 nullptr                    : 未命中，调用方应回退 registry_，
//                                       仍无则抛出 ImportError
//
// out_source / diagnostics / out_source_is_package 默认 nullptr，保证 AOT
// 已生成的 ImportModule(dep) 动态导入调用点零改动。
// out_source_is_package：命中形式是否为模块文件夹清单（VM 据此标记包模块）。
// diagnostics 非空时，逐层记录未命中的候选目录，供调用方拼进 ImportError。
//
// 模块对象经 GC::AddRoot + Incref 常驻进程，跨 VM 实例存活，由 Finalize
// 统一回收。from-import 的属性提取由调用方负责（本函数只管模块对象加载），
// 职责与 PyImport_ImportModule 对齐。
PYCP_API Module* ImportModule(const std::string& name,
                              BC::Module** out_source = nullptr,
                              std::string* diagnostics = nullptr,
                              bool* out_source_is_package = nullptr);

// 设置脚本所在目录（第 2 层的第二个候选目录），进程级。
// 解释器在 VM 构造时按入口文件路径设置；AOT 生成的独立程序无需设置。
PYCP_API void SetModuleSearchDir(const std::string& dir);

// AOT 静态模块初始化 ABI（统一签名）：
//   extern "C" Pycp::Module* PycpModule_<sanitized_name>();
// AOT 生成代码对静态链接模块在编译期直接引用该函数符号，并调用
// InitStaticModule() 完成初始化；不经过 ImportModule / 注册表 / dlsym /
// 文件系统查找。
using AotModuleInitFn = Module* (*)();
// 重置回调：Runtime Finalize 时复位生成模块内的静态状态，使
// Finalize → Initialize 后可重新执行模块顶层。
using AotModuleResetFn = void (*)();

// 直接初始化一个已静态链接的模块（无任何发现/搜索逻辑）：
//   - 先查进程级缓存：已初始化或正在初始化的占位模块直接返回（保持重复
//     导入与循环导入语义）；
//   - 未命中时先发布占位模块（Initializing），再调用 init()；
//   - 成功后以返回模块确认缓存（Initialized）；失败时按名移除缓存项并
//     释放引用（回滚到 Uninitialized，允许重试），不保留半初始化模块。
// 参数 init 必须是编译期确定的 PycpModule_<name> 函数地址。
PYCP_API Module* InitStaticModule(const std::string& name, AotModuleInitFn init);

// 注册 AOT 生成模块的 Reset 回调（仅生命周期管理，不承担模块查找/导入）。
// 生成的 __pycp_modules_reg.gen.cpp / __pycp_main.gen.cpp 在静态初始化
// 阶段登记；ImportCache_Finalize 时逐个调用。
PYCP_API void RegisterAotModuleReset(const std::string& name,
                                     AotModuleResetFn reset);

// 进程级模块缓存的占位发布与生命周期管理（进程级模块名唯一）：
//   - GetOrCreateImportPlaceholder：在执行依赖导入前发布正在初始化的模块对象
//     （缓存状态 Initializing），供循环导入命中，避免无限递归；返回 Borrowed。
//     缓存项由 GC::RootHandle 独占一份强引用（Incref + AddRoot），
//     创建时的初始 Owned 引用由函数内部释放。
//   - FinalizeImportPlaceholder：初始化成功后确认缓存绑定（Initialized，幂等）。
//   - AbortImportPlaceholder：初始化失败时移除缓存项（回到 Uninitialized），
//     由 RootHandle 自动解除 Root 并释放引用。
//   - ImportCache_Finalize：Runtime 关闭时清理全部缓存模块并调用 AOT Reset
//     回调，必须在 GC::Collect 之前、NativeExt_Finalize 之前调用。
PYCP_API Module* GetOrCreateImportPlaceholder(const std::string& name);
PYCP_API void FinalizeImportPlaceholder(const std::string& name, Module* mod);
PYCP_API void AbortImportPlaceholder(const std::string& name, Module* mod);
PYCP_API void ImportCache_Finalize();

// 按完整点分类型路径匹配异常（如 pycp.exceptions.ValueError）：
// 解析路径到 Class 对象，按类身份与继承链匹配；无逻辑类的原生 C++ 异常
// 退化为按末段名匹配 type_chain。
PYCP_API bool ExceptionMatchesTypePath(const Exception& e, const std::string& path);

// =============================================================
// 执行环境（Environment）接口 —— VM 与 AOT 统一使用
// =============================================================

namespace Env {

// 新建一个空环境（globals 为 nullptr，需调用方另行设置）。
// 返回的 Environment 由调用方负责 Env::Free 释放。
PYCP_API BC::Environment* New();

// 释放由 Env::New 创建的环境。
PYCP_API void Free(BC::Environment* env);

// 按「局部 -> captured 链 -> 全局」查找变量，返回 Borrowed 引用。
// 未找到时返回 nullptr（调用方负责抛出 NameError 并附带位置信息）。
PYCP_API Object* Lookup(BC::Environment* env, const std::string& name);

// 按「局部 -> captured 链 -> 全局」存储变量（接管 value 所有权，写前
// Decref 旧值）。若局部与捕获链均无此名，则写入 globals（新建或覆盖）。
// globals 为 nullptr 时直接 Decref value（防御，避免泄漏）。
PYCP_API void Store(BC::Environment* env, const std::string& name, Object* value);

// 闭包捕获登记（VM 路径）：把代码对象 co_idx 及其创建的嵌套函数所引用的
// 自由变量名加入 env 的保留集合。MAKE_FUNCTION 创建闭包时调用。
PYCP_API void KeepNamesOfCodeObject(BC::Environment* env,
                                    const BC::Module* module,
                                    std::size_t co_idx);

// 闭包捕获登记（AOT 路径）：按名字列表登记（生成代码内联字符串数组常量）。
PYCP_API void KeepNames(BC::Environment* env, const char* const* names,
                        std::size_t count);

// 帧退出（RETURN/HALT）：释放局部变量中未被闭包捕获的槽位；被捕获的槽位保留
// （由 Environment 析构统一释放），避免闭包引用已释放对象 / 越界读取。
PYCP_API void ReleaseFrame(BC::Environment* env);

} // namespace Env

// =============================================================
// 字节码模块执行（宿主 / stdlib compile 模块共用）
// =============================================================
// 在给定全局命名空间下执行一个字节码模块的顶层，返回其顶层结果（Owned；
// 通常为 None）。module 须在调用期间保持有效（VM 在其生命周期内使用）。
//   globals 为 Map    : 以其内容预置全局命名空间，执行后把新增 / 改动的名字
//                       写回该 Map（对齐 Python exec(code, globals) 的读写语义）
//   globals 为 nullptr / None : 使用全新全局命名空间
//   globals 为其它类型 : 抛 TypeError
PYCP_API Object* RunBytecodeModule(BC::Module* module, Object* globals);

// 在给定 locals / globals 两个活视图 Scope 对象下执行字节码模块顶层。
// 两者都必须是 Scope 对象且仍有效；执行后新增 / 改动的名字按 Python 风格
// 写回对应的作用域（局部名及新增名写入 locals，其余写入 globals）。
PYCP_API Object* RunBytecodeModuleScoped(BC::Module* module, Object* locals,
                                         Object* globals);

} // namespace Pycp

// =============================================================
// C 语言 ABI（extern "C"，保留 PYCP 前缀）
//
// 位置规则：声明在全局作用域并用 extern "C"，故符号保留 PYCP 前缀，
// 经 PYCP_C_API 导出，供 C / FFI 直接链接调用。
// 实现位于 PycpABI.cpp，仅转发至各类型的静态方法 / namespace Pycp 内的
// 同名无前缀版本。
// =============================================================

#ifdef __cplusplus
extern "C" {
#endif

// 工厂（C 端统一以 void* 句柄操作）
PYCP_C_API void* PYCP_Integer_FromLong_void(long long value);
PYCP_C_API void* PYCP_String_FromCString_void(const char* value);

// 运算
PYCP_C_API void* PYCP_Add(void* lhs, void* rhs);
PYCP_C_API void* PYCP_Sub(void* lhs, void* rhs);
PYCP_C_API void* PYCP_Mul(void* lhs, void* rhs);
PYCP_C_API void* PYCP_Div(void* lhs, void* rhs);
PYCP_C_API void* PYCP_Pow(void* lhs, void* rhs);

// 比较 / 真值
PYCP_C_API void* PYCP_Compare(void* lhs, void* rhs, int op);
PYCP_C_API void* PYCP_Contains(void* container, void* value);
PYCP_C_API void* PYCP_Not(void* value);
PYCP_C_API int PYCP_IsFalse(void* v);

// 统一调用
PYCP_C_API void* PYCP_Call(void* callable, void** argv, std::size_t argc);

// 类 / 实例工厂与操作
PYCP_C_API void* PYCP_Class_New_void(const char* name);
PYCP_C_API void* PYCP_Instance_New_void(void* cls);
PYCP_C_API void PYCP_Class_AddMethod(void* cls, const char* name, void* fn);

// 属性访问
PYCP_C_API void* PYCP_GetAttr(void* obj, const char* name);
PYCP_C_API void PYCP_SetAttr(void* obj, const char* name, void* value);

// GC 控制（no-throw：C++ 异常不得跨 extern "C" 边界）
PYCP_C_API void PYCP_Incref(void* obj) noexcept;
PYCP_C_API void PYCP_Decref(void* obj) noexcept;
PYCP_C_API void PYCP_GC_Track(void* obj) noexcept;
PYCP_C_API void PYCP_GC_Untrack(void* obj) noexcept;
PYCP_C_API void PYCP_GC_AddRoot(void* obj) noexcept;
PYCP_C_API void PYCP_GC_RemoveRoot(void* obj) noexcept;
PYCP_C_API void PYCP_GC_Collect() noexcept;
PYCP_C_API std::size_t PYCP_GC_LiveCount() noexcept;

// 运行时初始化（no-throw）
PYCP_C_API void PYCP_Initialize() noexcept;
PYCP_C_API void PYCP_Finalize() noexcept;

#ifdef __cplusplus
}
#endif

#endif // PYCP_ABI_HPP