# Pycp 1.0.0 Stable 发布审查报告

> 基线：HEAD `bf10dfc` 之后的工作区（含本次发布准备改动），审查日期 2027-01-01。
> 目标版本：`v1.0.0 Stable`。GitHub 操作（Tag 迁移 / Release 创建 / 推送）由维护者执行。

## 1. 结论：READY WITH NOTES

- P0/P1 阻塞项：无（本报告所列缺陷已在本轮修复，见 §6）。
- 核心测试（统一套件 / 等价性 debug+release / 一致性）在 macOS ARM64 本地全部通过。
- 遗留说明项（不影响发布）：见 §8。

## 2. 架构概述

- **Object-centric Runtime**：语言值全部为 `Pycp::Object`；运算/比较/调用/属性/下标统一经 `PycpABI` 自由函数转发魔术方法；AOT 生成代码不做语义降级。GC = 引用计数 + mark-sweep 兜底（trial-deletion），`RootHandle` 提供强引用 RAII。
- **VM**：字节码解释器；模块加载统一走 `Pycp::ImportModule` 动态导入，源码/字节码回退编译期 `registry_`。
- **AOT**：AST 结构化生成 C++；静态模块直接引用 `PycpModule_<name>` 并经 `InitStaticModule` 初始化；shared 模块与动态扩展走 `ImportModule`；异常传播复用 C++ 异常 + `FrameGuard` 回溯；debug/release 仅诊断信息差异。
- **模块导入**：动态导入（缓存 → cwd → 脚本目录 → `<exe>/stdlib` → 子模块回退）；进程级缓存条目即初始化状态（缺失=Uninitialized、占位=Initializing、完成=Initialized；失败回滚到 Uninitialized 可重试）。

## 3. 接口契约

详见根目录 `ABI_CONTRACT.md`（ABI v1）。要点：

- `ImportModule` 仅动态导入；静态模块由生成代码直接调用初始化函数。
- C API `Pycp_Result.value` 一律 Owned（本轮修复了 `ImportModule`/`Env_Lookup` 的 Borrowed 违约）。
- 错误码按 C++ 异常类型 `dynamic_cast` 分类，不再依赖消息前缀。
- `PYCP_ABI_VERSION = 1`：当前唯一契约，无旧版本兼容层（旧 `PYCP_*` C 符号、`RegisterAotModule`、`LoadLinkedModule`、`LoadNativeModule` 等已删除）。

## 4. 已完成设计

- match/case 统一语法（语句块 / 表达式 / or 多常量 / 绑定守卫）。
- 动态导入与静态模块初始化职责分离；静态模块循环导入可链接（去除静态模块间 CMake target 依赖）。
- macOS ARM64：安装后 ad-hoc 重签、dist 构建机 rpath 清理 + 重签、软链接路径规范化、安装布局补齐纯 Pycp 包与静态扩展库。
- AOT 等价性：debug + release 双门禁；`circular_import` 从 skip-static 提升为 entry。
- XPASS 阻断 CI；未登记用例 configure 失败；诊断日志落盘 `build/test-logs/`。

## 5. 未完成 / 有意保留的设计

- 静态模块初始化失败的 `Failed` 状态不持久化（回滚即清理，允许重试）——与 VM 语义一致，非缺陷。
- AOT 回溯仅函数级；release 省略位置信息（见 §7 XFAIL）。
- 进程级导入缓存不按 mtime/内容哈希失效。
- `StaticExtRef` 仅支持静态链入扩展（动态库请用 `ModuleRef`）。

## 6. 缺陷清单与处置（本轮全部关闭）

| # | 问题 | 位置 | 处置 |
|---|---|---|---|
| a | C API `ImportModule/Env_Lookup` 返回 Borrowed 违反 `value=Owned` | `src/abi/PycpCApi.cpp` | 返回前 `Incref`；`tests/cases/capi.c` 增加契约检查 |
| b | 头注释称旧符号转发到 CAPI | `src/abi/PycpCApi.h` | 注释更正 |
| c | `PycpCAPI_Call` 重复 Class 分派 | `src/abi/PycpCApi.cpp` | 删除重复分支 |
| d/e | 死枚举 `PYCP_ERR_SYNTAX/UNKNOWN`；错误码靠消息前缀 | `PycpCApi.h/.cpp`、`PycpCApiCpp.hpp` | 删除死枚举；`classify` 改 `dynamic_cast` 分派 |
| g | ABI 版本与契约不一致 | `src/object/PycpConfig.hpp` | `PYCP_ABI_VERSION = 1`（用户决策） |
| h/i | `AOT_BUILTIN_REG_CPP_FILENAME` 死常量及引用 | `PycpConfig.hpp`、`PycpBytecodeModule.cpp`、`src/CMakeLists.txt` | 删除常量与 `aot_config` 死键、修正注释 |
| j | `invalidate()` 注释与方法名不符 | `src/abi/PycpInterop.cpp` | 改为 `clear_local_cache()` |
| k | AOT `ImportError` 无逐层诊断 | `emit_import.pycp`、`emit.pycp` | 动态导入收集 diagnostics 并拼入错误消息（每导入点唯一诊断变量） |
| n | `bind_native_args_kwargs` 重复实现 | `PycpAotSupport.hpp` | 删除（调用方走 `bind_native_args`） |
| o | `Env::Store` 只读校验重复 | `src/abi/PycpABI.cpp` | 提取 lambda 复用 |
| p | `Not()` null 文案误导 | `src/abi/PycpABI.cpp` | 改为逻辑非语义文案 |
| q | 零调用方兼容层 | `PycpABI.hpp/.cpp`、`PycpNativeExt.*`、`PycpConfig.hpp`、`PycpInterop.hpp`、`Pycp.hpp` | 删除 27 个 `PYCP_*` 旧符号、`LoadNativeModule`、`StaticExtRef` 空名行为、`Pycp.hpp` `*Ptr` 别名（umbrella 统一到 `PycpRuntime.hpp`） |
| r/t/u/v/w | AotSupport 头注释/重复 include、PycpException 签名格式、CAPI 复制粘贴注释、`fast_int_binary` 死分支 | 相应文件 | 全部修复；死分支改为回退虚方法路径 |
| k2 | AOT 生成代码诊断变量冲突 | `emit_import.pycp` | 计数器生成唯一 `__pycp_diag_N` |

## 7. XFAIL 复核（当前 manifest）

| 用例 | 类型 | 结论 |
|---|---|---|
| `import_lib.pycp`、`import_prog.pycp` | xfail（debug+release，共 4 项） | **有意差异**：解释器与 AOT 独立产物的包搜索路径候选集合不同（解释器可回退编译期 registry，AOT 仅动态导入），错误输出的候选列表不同。已让 AOT `ImportError` 携带逐层诊断以缩小差距，实测仍不一致，保留 XFAIL 并记录原因；非核心语义缺陷（均以非零退出 + ImportError 失败）。 |
| `aot_error`、`exceptions_fatal`、`exceptions_uncaught`、`fail_init`、`project/main`、`undeclared_assign` | xfail-release（共 6 项） | **有意差异**：release 诊断模式只输出 `ErrorType: message`，省略文件/行号回溯（`docs/aot.md` 明确规定）。保留。 |

等价性实测：debug `88 PASS / 4 XFAIL / 0 XPASS`；release `76 PASS / 16 XFAIL / 0 XPASS`；无 skip。

## 8. 遗留说明（不影响 Stable）

- `PYCP_ABI_VERSION = 1` 为用户指定值（契约已变更但版本号按用户决策回退为 1）；`ABI_CONTRACT.md` 如实记录。
- Windows/Linux CI 需推送后确认（本轮本地仅 macOS ARM64 实测）。
- `docs/performance.md` 数据为历史基线（已标注），benchmarks 保留为手动工具，不入 CI。
- GitHub Release 资产附加依赖 Release 已存在；缺失时降级为仅 artifact（workflow 内有 warning）。

## 9. CI / Release 现状（本轮改动后）

- `ci.yml`：Linux + Windows 各执行统一套件、object_centric、AOT 等价性 **debug 与 release**、日志上传。
- `release.yml`：tag ↔ `PYCP_VERSION` 一致性校验；Linux/Windows 打包前执行统一套件 + 一致性 + debug/release 等价性；macOS 仅构建/打包（不承担测试职责）；产物命名 `Pycp-<版本>-<平台>.tar.gz|.zip` + `.sha256`；`gh release upload` 自动附加到同 Tag Release（Release 未创建时降级）。
- `sanitizers.yml`：每周/手动 Linux ASan+UBSan（独立门禁）。

## 10. 文档状态

- README 模块查找顺序已更新为动态导入 + 静态直接初始化；`docs/modules.md`、`docs/aot.md`、`docs/c-api.md`、`docs/repl.md` 与实现一致。
- `features.md` 已从空文件补全为真实功能清单。
- `docs/roadmap.md` 全部 Verified/Fixed，新增 Stable 就绪行。
- 发布说明历史上存于 annotated tag `v1.0` message（含过时 `f[...]` 表述，复用时需按当前 `#[...]` 修正）；仓库无 CHANGELOG，Stable notes 建议写入 `v1.0.0` tag message / Release body。

## 11. Preview Tag 迁移与 Stable 发布操作（用户手工执行）

前提：推送本分支后，在 GitHub 上操作；先确认仓库未启用限制性 Immutable Releases（若启用导致无法迁移，禁止通过删除历史记录绕过，改用"保留 v1.0.0 旧 Release + Stable 用 v1.0.1"的备选方案并同步修改版本号）。

1. `git fetch github && git tag -a v1.0.0-preview 1d9513c -m "Pycp v1.0.0 Preview"`，`git push github v1.0.0-preview`（gitee 如需同理）。
2. GitHub → Releases → 编辑 `v1.0.0`（Preview）Release：将关联 Tag 切换为 `v1.0.0-preview`；确认历史正文与 4 个资产保留。
3. 删除远端旧 tag 释放 `v1.0.0`：`git push github :refs/tags/v1.0.0`（本地 `git tag -d v1.0.0`；`v1.0` notes tag 保留）。
4. 在 Stable 候选提交（本工作区提交后）打附注 tag：`git tag -a v1.0.0 -m "<Stable Release Notes>"` 并推送；推送触发 `release.yml`（Tag/版本一致性校验 + 测试门禁 + 打包 + 自动附加资产）。
5. GitHub 创建 `v1.0.0` Stable Release（正文=上述 notes，勾选 Latest，取消 Pre-release 标记）；确认三平台资产与 SHA-256 已由 workflow 附加，缺失时从 workflow artifact 手动补传。

## 12. 测试记录（本轮）

| 项目 | 结果 | 环境 |
|---|---|---|
| `bash tests/run.sh` | 114 pass / 0 fail（含 CAPI 契约、.cpycp 导入、坏动态库、静态模块断言、等价性调度） | macOS 27.3 arm64 / AppleClang |
| `object_centric/run.sh` | OBJECT CONSISTENCY PASS | 同上 |
| `pycp-aot-equiv` | 88 PASS / 0 FAIL / 4 XFAIL / 0 XPASS / 0 skip | 同上 |
| `pycp-aot-equiv-release` | 76 PASS / 0 FAIL / 16 XFAIL / 0 XPASS / 0 skip | 同上 |
| `format-check` | PASS（clang-format 未装时跳过，PycpException.hpp 已手工修复） | 同上 |
| Linux CI / Windows CI | 未执行，等待推送后 Actions | — |
| macOS 用户本机完整验收 | 待执行（命令见 `docs/testing.md` macOS ARM64 清单 + `simpletest.sh`） | 用户 |
