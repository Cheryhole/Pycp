# Pycp ABI Contract (v1)

> 对应 `PYCP_ABI_VERSION = 1`（`src/object/PycpConfig.hpp`）。以当前代码为准；
> 不保留旧版本兼容层，接口变更时整体递增版本号并更新本文。

## 1. 总则

- 单线程 Runtime（见 `docs/thread-safety.md`）；进程级状态单例不参与静态析构，清理统一走 `ImportCache_Finalize` / `Pycp::Finalize`。
- 所有权三态：**Owned**（调用方持一次引用，负责 Decref）、**Borrowed**（不增引用，不得跨作用域持有）、**Rooted**（`GC::AddRoot` 非所有权保护；强引用 RAII 用 `GC::RootHandle`）。
- C++ 异常在 C API 边界转为 `Pycp_Result`；C++/AOT 内部沿用 C++ 异常传播。
- 语义单点：所有语言语义（运算/比较/调用/属性/下标）在 `PycpABI` 自由函数实现；`PycpInterop` 与 `PycpAotSupport` 仅转发，禁止直调魔术方法。

## 2. PycpABI（C++ ABI，`src/abi/PycpABI.hpp`）

### 2.1 对象创建
各类型静态工厂（`Integer::FromLong`、`String::FromString`、`Module::New`、`List::New`、`New<T>(...)` 等）返回 **Owned**。

### 2.2 运算 / 比较 / 真值
`Add/Sub/Mul/Div/Pow`、`LShift/RShift`、`BitOr/BitXor/BitAnd`、`Neg`、`Contains` → **Owned**；入参 Borrowed。`Compare(lhs, rhs, op 0..5)` → Owned Boolean（身份短路 + 循环比较守卫 + 自定义 `__equal__/__not_equal__` 协议）。`Not` → Owned Boolean；`IsFalse` 经 `__boolean__`（异常语义见 §6）。精确 Integer 二元快速路径失败（溢出等）回退虚方法路径，不吞错。

### 2.3 属性 / 下标
`GetAttr` → **Owned**（未找到抛 AttributeError）；`SetAttr` **接管 value 所有权**；`GetItem` → Owned；`SetItem` → Owned（通常 None）。
注意：`Module::GetAttr/TryGetAttr`（静态成员函数）返回 **Borrowed/非抛出**，与自由函数不同。

### 2.4 调用
`Call(callable, argv Borrowed, argc)` / `CallKw(..., kwargs Borrowed Map* 可空)` → **Owned**；分派 Function / Class（实例化）/ Instance（`__call__`）。`NewKwargs` → Owned `Map*`；`KwargsSet` 内部持引用，调用方保留自身引用。`RethrowWithPosition` 仅 catch 块内调用。

### 2.5 装饰器
`ApplyDecorator*` 仅接受 `Function`（Class/Instance 装饰器为 TypeError，**有意约束**）；返回 Owned；`ApplyDecoratorChain` 自上而下应用。

### 2.6 环境
`Env::New/Free`；`Env::Lookup` → **Borrowed**（未命中 nullptr）；`Env::Store` **接管 value 所有权**（只读绑定校验覆盖已存在与新名字两个分支）；`ReleaseFrame` 释放未被闭包捕获的槽位。

### 2.7 模块导入（动态）
`ImportModule(name, out_source*, diagnostics*, out_source_is_package*)` → **Borrowed**（缓存 RootHandle 常驻）。仅处理 `.pycp` / `.cpycp` / 包清单 / 动态库；查找顺序：进程缓存（含 Initializing 占位）→ cwd → 脚本目录 → `<exe>/stdlib` → 子模块回退（父模块成员须为 Module）。返回三态：Module*（完成）；nullptr + `*out_source`（VM 接管执行）；皆 nullptr（未命中）。已知限制：缓存不按 mtime/内容失效。

### 2.8 静态模块初始化
统一入口 ABI：`extern "C" Pycp::Module* PycpModule_<sanitized_name>()`（`.` → `__`）。
`InitStaticModule(name, init)`：查缓存（含占位）→ 发布占位（Initializing）→ 调用编译期确定的 `init` → 成功 Finalize（Initialized）/ 失败按名移除缓存项（回滚到 Uninitialized，可重试）。无发现/搜索/dlsym/文件系统探测；静态符号缺失即链接错误，无运行时回退。
`RegisterAotModuleReset(name, reset)`：仅生命周期登记；`ImportCache_Finalize`（先清缓存再逐个 Reset，必须早于 `GC::Collect` 与 `NativeExt_Finalize`）。
占位 API：`GetOrCreateImportPlaceholder`（Borrowed）/ `FinalizeImportPlaceholder` / `AbortImportPlaceholder`。

### 2.9 异常匹配
`ExceptionMatchesTypePath(e, path)`：单段名按 `type_chain`；点分路径严格按 `logical_type_class()` 类身份 + 继承链 `module.name` 匹配；无逻辑类的原生异常仅在路径严格前缀 `pycp.exceptions.` 且链匹配时放行。

### 2.10 字节码宿主
`RunBytecodeModule(Scoped)` → Owned；globals 读写对齐 Python `exec`。

## 3. C API（`src/abi/PycpCApi.h`）

- `Pycp_Result { value(Owned), code, error{type,message,file,line 固定缓冲} }`；`PycpCAPI_Discard/Decref` 释放 value。
- **所有返回 value 的入口均为 Owned**（`ImportModule`/`Env_Lookup` 内部补引用）；入参一律 Borrowed；`PycpCAPI_SetAttr`/`Env_Store` 为 void 且**接管 value 所有权**（失败静默，`PycpCAPI_LastError` 观察）。
- 错误码 `PycpStatus`：OK/TYPE/NAME/ATTRIBUTE/IMPORT/IO/FILE_NOT_FOUND/INDEX/VALUE/RUNTIME/MATCH/STOP_ITERATION；由 C++ 异常类型 `dynamic_cast` 分类（未知 → RUNTIME）。
- 生命周期：`InitializeEx/FinalizeEx`（Result）与 void 版本；`Finalize` 在 GC Collecting 期间被拒绝（缓存保持）。
- 迭代协议：`Next` 返回 `PYCP_ERR_STOP_ITERATION` 表示结束。
- 旧 `PYCP_*` extern "C" 符号已删除（v1 无兼容层）；规范入口即 `PycpCAPI_*`。

## 4. C++ Interop（`src/abi/PycpInterop.hpp`）

- `Owned<T>`：一次引用；拷贝 Incref、移动零成本；`release()` 转移计数所有权；运算符全部转发 ABI（`^` 位异或、幂用 `Pycp::pow`；`==` 返回 Pycp Boolean 对象，取 bool 用 `equals/is_true`）。
- `Ref<T>`：非拥有借用视图；可拷贝；`operator()` 转发 Call。
- `ModuleRef(name)`：懒加载经 `ImportModule`（Borrowed + GC 常驻故可缓存裸指针）；`clear_local_cache()` 仅清本地代理缓存。
- `StaticExtRef<&PycpModule_x>(name)`：必须传模块名；`resolve()` 经 `InitStaticModule`（缓存/占位/回滚一致）；仅静态链入扩展可用（DLL 场景用 `ModuleRef`）。
- `KwargsBuilder`：Owned 容器；`release()` 后 Map 所有权移交调用方（传给 `CallKw` 仍为 Borrowed 语义）。
- 工厂 `make_integer/make_string/...` → Owned。

## 5. PycpAotSupport（AOT 专用，`src/abi/PycpAotSupport.hpp`）

- 仅辅助封装（作用域/帧/常量/异常绑定/参数绑定），不重复语言语义；除 TLS 状态（`LiveFrames`/`PendingFrames`/`scopes::Stack`，PYCP_API 导出以保证 PE/COFF 跨 DLL 单一实体）外均为 inline/template。
- `OwnedScope`：函数内所有权池（`own/retain/result`），析构统一 Decref —— 生成代码的异常安全基础。
- `FrameGuard`：debug 记录行号，release line=-1；异常展开累积 PendingFrames，`FormatPendingTraceback` / `FormatReleaseException` 输出；catch 处理后 `ClearPendingTraceback`。
- `InitStaticModule` / `RegisterAotModuleReset` 由生成代码直接调用（静态模块初始化契约见 §2.8）。

## 6. 异常

- `Pycp::Exception` 携带 file/lineno/traceback/`type_chain`/`logical_type_class`；15 个内置子类消息前缀 `<Name>: `。
- `typeof()` 返回真实类型：`ExceptionInstance::get_type_class()` 优先 `logical_type_`（用户异常类或内置异常类），不因统一 C++ 包装退化为 `Exception`。
- VM 跨帧传播显式拷贝 logical_type_class / type_chain / traceback；AOT catch 用 `ExceptionNameIs/NamesIn`，`BindException` 绑定 `as e`。
- Debug：Python 风格完整回溯；Release：`ErrorType: message`（有意差异，见等价性 xfail-release）。
- `IsFalse` / `PycpCAPI_IsFalse` 异常路径分别按"假/1"折衷（不抛边界，已记录）。

## 7. 已删除的兼容层（v1 起不存在）

- `RegisterAotModule` / 静态注册表动态发现；`LoadLinkedModule`（dlsym）；`LoadNativeModule` 旧入口。
- 27 个 `PYCP_*` extern "C" 旧符号（`PYCP_Integer_FromLong_void` 等）。
- `PYCP_ERR_SYNTAX` / `PYCP_ERR_UNKNOWN` 错误码；消息前缀错误分类。
- `AOT_BUILTIN_REG_CPP_FILENAME` 常量与 `aot_config()["aot_builtin_reg_cpp_filename"]`。
- `StaticExtRef` 无名构造（裸初始化）；`bind_native_args_kwargs`/`pycp_bind_native_args_kwargs`。
- `Pycp.hpp` 的 `*Ptr` 类型别名（umbrella 统一转发 `PycpRuntime.hpp`）。

## 8. 版本策略

`PYCP_ABI_VERSION` 变更必须伴随本文更新；本版本（v1）即当前唯一契约。后续新增/变更导出签名、所有权契约或生成代码依赖的入口时整体递增，不保留过渡兼容层。
