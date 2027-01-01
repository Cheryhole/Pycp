# Pycp features

语言与运行时概览（详见 `docs/` 与各专题文档）。

## 语言

- 基础类型：`Integer`、`Float`、`Decimal`（精确小数）、`String`、`Boolean`、`None`
- 容器：`List`（`[...]`）、`FixedList`（`#[...]`）、`Map`（`#{...}`）
- 控制流：`if`/`elif`/`else`、`foreach`、`loop { }`（值语义 + `break <value>`）
- `match`/`case`：语句块分支（`case x { ... }`）、表达式分支（`case v => expr`）、
  多常量 `or`、绑定守卫（`case x if cond`）
- f-string 插值（降级为 StringStream，与 VM 语义一致）
- 函数：默认参数、关键字参数（`*` 后 keyword-only）、`*args`/`**kwargs`、
  闭包、装饰器（可见性 / 只读绑定 / 成员标记）
- 类与实例：成员默认值、`__initialize__`、魔术方法、继承、私有/只读绑定
- 异常：`throw`/`try`/`catch as`/`else`/裸重抛；`try?`/`try!` 表达式；
  异常类继承与 `typeof()` 真实类型
- 模块：`import` / `from ... import`、点号路径、模块文件夹（`package.mpycp`）、
  进程级模块缓存、循环导入占位、源码优先于同名扩展
- 预处理器：`# define` / `# expand` / 条件包含 / `#lineno` / `#filename`

## 运行时与工具链

- 字节码 VM：`.pycp` 编译为 `.cpycp`，字节码自省（常量池 / 符号表 / 指令 / 行号）
- REPL（linenoise 行编辑 + 历史）
- AOT：`pycp -m aot` 生成可读 C++ + CMake 工程；Object-centric（语义全部经
  Runtime ABI，不降级为 C++ 原生运算）；debug/release 诊断模式；
  shared/static 模块与运行时链接形态
- 标准库：`io`、`os`、`pycp`、`maths`、`json`、`time`、`sstream`、`bytecode`、
  `ast`、`classtools`、`moduletools`、`argparse`、`typehints`（纯 Pycp 包）
- C API（`Pycp_Result` + 固定缓冲错误描述）与 C++ Interop（`Owned`/`Ref`/
  `ModuleRef`/`StaticExtRef`）
- GC：引用计数 + mark-sweep 兜底、`RootHandle`、Finalize 重入保护
- 跨平台：Linux x86_64、Windows x86_64（UCRT64）、macOS 15+ Apple Silicon（arm64）
