# Pycp 功能索引

Pycp 是一门单线程、静态类型可选、支持 VM 与 AOT 双执行路径的脚本语言。
本文件是功能总览与文档入口；完整文档索引见 [docs/README.md](docs/README.md)，
运行时的优化计划、审计项状态与后续路线见 [docs/roadmap.md](docs/roadmap.md)。

## 语言核心

- 变量与作用域：`let` 声明、动态属性、作用域查询与 `eval`/`exec`
  → [docs/variables-and-assignment.md](docs/variables-and-assignment.md)、[docs/builtins.md](docs/builtins.md)
- 类型与类型提示：`Integer`、`Float`、`Decimal`、`String`、`Boolean`、`None`、容器、`TypeHint`
  → [docs/type-hints.md](docs/type-hints.md)、[docs/literals.md](docs/literals.md)
- 运算符、相等语义、数值精确比较与溢出规则
  → [docs/operators.md](docs/operators.md)、[docs/magic-methods.md](docs/magic-methods.md)
- 控制流：`if` / `elif`、`loop { }`、`loop if`、`for`、`match`、`break`/`continue`
  → [docs/control-flow.md](docs/control-flow.md)
- 函数、参数、可变参数、闭包、装饰器与可见性
  → [docs/functions.md](docs/functions.md)、[docs/parameters.md](docs/parameters.md)、[docs/decorators.md](docs/decorators.md)
- 类与单继承、构造器、魔术方法与 `super`
  → [docs/classes.md](docs/classes.md)、[docs/magic-methods.md](docs/magic-methods.md)

## 异常与诊断

- `try` / `catch` / `else`、`throw`、`try?` / `try!` / `try`
- `catch` 按异常继承链匹配：内置层级 + 用户 `inherits` 异常类
  → [docs/exceptions.md](docs/exceptions.md)
- 编译期/运行期诊断与 AOT release/debug 诊断模式
  → [docs/diagnostics.md](docs/diagnostics.md)

## 容器与内存模型

- `List`、`FixedList`、`Map`、`Map view`（`__map__`）及所有权/删除语义
  → [docs/containers.md](docs/containers.md)
- GC 引用计数、循环回收、根保护与重入保护
  → [docs/thread-safety.md](docs/thread-safety.md)、[docs/performance.md](docs/performance.md)

## 模块与标准库

- 模块导入、包文件夹与 `package.mpycp` 清单
  → [docs/modules.md](docs/modules.md)
- 标准库：`pycp`、`io`、`os`、`json`、`sstream`、`maths`、`time`、`argparse`、`classtools`、`moduletools`、`bytecode`、`ast`
  → [docs/builtins.md](docs/builtins.md)、[docs/modules.md](docs/modules.md)

## AOT 与工程化

- `pycp -m aot`：AST 结构化 C++ 代码生成、release/debug 模式、包清单配置、CMake 项目输出
  → [docs/aot.md](docs/aot.md)
- C API / 扩展开发
  → [docs/c-api.md](docs/c-api.md)
- 测试体系、等价性验证与 CI
  → [docs/testing.md](docs/testing.md)
- 当前优化路线图与审计项状态
  → [docs/roadmap.md](docs/roadmap.md)
