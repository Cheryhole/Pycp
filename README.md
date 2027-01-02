# Pycp

Pycp 是一个 **Python-like 语言** 的编译器与解释器，使用 C++17 实现。它采用与 Python 相近的语法，自研词法/语法分析器、AST、代码生成器、栈式字节码虚拟机（VM）与序列化字节码格式。

`.pycp` 源码被编译为自定义字节码 `.cpycp`（类似 Python 的 `.pyc`），随后由内嵌的 Pycp VM 解释执行；也可以经 AOT 翻译为依赖 Pycp 运行时的 C++ 项目，编译成独立可执行程序。

## 特性

| 类别 | 说明 |
|------|------|
| 前端 | Flex 词法分析 + Bison 语法分析 → AST → 字节码（Codegen） |
| 运行时 | 引用计数 + 标记-清除 GC、对象模型、ABI 接口 |
| 虚拟机 | 栈式字节码 VM：函数调用、闭包、类、继承、装饰器、控制流 |
| 字节码 | `.cpycp` 二进制格式（小端 + LEB128），可序列化 / 反序列化 |
| 标准库 | C++ 原生扩展（`io` / `pycp` / `classtools` / `moduletools` / `ast` / `bytecode` / `os` / `maths` / `json` / `sstream`）与纯 Pycp 包（`argparse` / `typehints` / `aot`） |
| 模块系统 | 源码优先的动态 `import`、模块文件夹（package）、原生扩展加载 |
| AOT | `pycp -m aot` 从 AST 结构化生成依赖 Pycp 运行时的 C++ 项目 |

完整语言与工具链文档见 [docs/README.md](docs/README.md)。

## 依赖与构建

### 依赖

| 依赖 | 版本要求 | 用途 |
|------|---------|------|
| CMake | ≥ 3.15 | 构建系统 |
| C++ 编译器（GCC/Clang/MSVC） | 支持 C++17 | 编译源码 |
| Flex | 任意 | 词法分析器生成 |
| Bison | 任意 | 语法分析器生成 |

### 安装

构建完成后安装完整 SDK：

```bash
make -C build install
```

默认安装到 `/usr/local`（macOS/Linux）或 `Program Files\Pycp`（Windows），并自动把 `bin` 加入用户 PATH。详见 [docs/install.md](docs/install.md)。

Ubuntu / Debian 一键安装：

```bash
sudo apt update
sudo apt install cmake build-essential flex bison
```

Windows 需安装 [win_flex_bison](https://github.com/lexxmark/winflexbison/releases) 并将其所在目录加入 `PATH`，或显式指定 `-DBISON_EXECUTABLE=... -DFLEX_EXECUTABLE=...`。

### 构建

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

构建完成后可执行文件位于 `build/pycp`，最终自包含产物由 `pycp-dist` 目标收集到命名分发目录（默认随构建自动归档：`pycp-<版本>-<平台>-<架构>-<编译器>/` 与同名归档）。

## 快速开始

创建 `hello.pycp`：

```
import io
import pycp

let a = 23 - 5 * 7
io.print(a)                 # -12
io.print(2 ** 3)            # 8
```

运行：

```bash
./build/pycp hello.pycp
```

无参数启动进入交互式 REPL：

```bash
./build/pycp
```

## 命令行接口

```
pycp [options] <input_file>
```

| 选项 | 说明 |
|------|------|
| `-h, --help` | 显示帮助信息 |
| `-i, --interpret` | 解释执行（默认；接受 `.pycp` 或 `.cpycp`） |
| `-c, --compile` | 将 `.pycp` 编译为 `.cpycp` 字节码（不执行） |
| `-b, --bytecode` | 生成 `.cpycp` 字节码（`-c` 的别名） |
| `-o, --output <f>` | 指定输出路径（与 `-c/-b` 为 `.cpycp`；与 `-p` 为 `.pp.pycp`） |
| `-d, --dump` | 查看字节码内容（常量池 / 符号表 / 代码对象 / 指令与行号） |
| `-p, --preprocess` | 预处理 `.pycp`（不执行），输出 `<basename>.pp.pycp` |
| `-m, --module <name> ...` | 把位置参数当作**模块文件夹**运行；其后的参数原样交给包的 `main(argv)` |

AOT 经 `-m aot` 进入：`pycp -m aot <entry.pycp | 模块文件夹> [out_dir] [--compile-* ...]`（用法见 `pycp -m aot --help`）。

默认 shared AOT 为受支持路径；显式 `--compile-runtime=static` 为尽力而为（best-effort）。

## 语言概述

块定界符为花括号 `{}`，与 Python 类似但不用缩进区分作用域。

### 字面量与语法

- 变量声明：`let x` / `let x: T` / `let x = v` / `let x: T = v`；裸赋值 `x = v` 只作用于已声明变量（未声明抛 `NameError`）
- 注释：`//` 与 `/* */`；`#` 是**预处理指令**而非注释。
- 字符串：仅双引号 `"..."`；转义 `\n \t \r \0 \\ \" \xHH \uXXXX`。
- 数值：整数 `[0-9]+`、十六进制 `0x..`、浮点 `[0-9]+\.[0-9]+`；后缀 `f/F`→Float、`d/D`→Decimal。
- 运算符：算术 `+ - * /`、幂 `**`、一元负 `-`；位移 `<<` `>>`（优先级低于加减、高于比较；`Integer` 实现位移语义，`sstream.StringStream` 以 `<<` 表示追加并返回流自身）；比较 `< <= > >= == !=`。
- 逻辑运算符为关键字 `and` / `or`（短路、Python 语义：返回操作数本身；无 `&&`/`||`），另有前缀 `not` / `!`；优先级 `or` < `and` < `not` < 比较。无 `//` 整除（用 `maths.floor(a/b)`）。

### 控制流与函数

- `if / elif / else`
- 循环：`loop if cond`（while 语义）/ `loop { }`（无限循环，等价 while true）；`loop { }` 是表达式，支持 Rust 风格 `break <值>` 返回值；计数/范围遍历用 `for i in pycp.range(a, b, s)`；`break` 跳出最内层循环，`continue` 跳到最内层循环的下一轮（两者均只影响最内层；无 `while`）
- `match` 匹配表达式：`常量` / `常量 or 常量` / `绑定 if 守卫` / 裸绑定（默认）四种模式，`=>` 右侧可为表达式（有值）或 `{ 语句 }`（无值，退化为语句）；无匹配且无默认分支抛 `MatchError`
- `func name(params) { ... }` 与匿名函数 `func(params) { ... }`
- 默认值形参、`*args`（收集为不可变 `FixedList`）、`**kwargs`（收集为 `Map`）、关键字-only 形参（裸 `*` 之后）
- 闭包（匿名函数捕获外层局部变量）
- 异常处理：`try { } catch <类型> [as e] { } catch { } else { }`（无 `finally`）；`catch` 按异常继承链匹配，父类型可捕获子类型（内置层级 + 用户 `inherits` 异常类）；`throw <异常实例>` 与裸 `throw` 重抛；表达式糖 `try? expr` / `try! expr` / 透明 `try expr`；未捕获异常输出 Python 风格调用栈回溯（VM 含行号，AOT 为函数级）

### 类与对象

- `class Name { ... }` 与实例化，`class Child inherits Parent { ... }` 单继承
- 魔术方法：`__initialize__` / `__string__` / `__raw_string__` 及运算符重载（`__addition__` / `__equal__` 等）
- 装饰器 `@decorator`（支持叠加，最靠近目标者最先应用）；访问控制 `@private` / `@public` / `@readonly`（也可直接调用）

### 容器

- `List`：`[a, b, c]`、下标读写、负索引、`length()`、`+` 拼接
- `FixedList`：`#[a, b, c]` 不可变定长序列（对应 Python tuple）
- `Map`：`#{k: v, ...}` 键值映射（对应 Python dict）；`{...}` 仅表示代码块

### 模块

```pycp
import foo
import foo as bar
from foo import a, b
```

运行期查找顺序（命中即止，仅动态导入）：模块缓存 → cwd → 脚本目录 → 可执行文件同级 `stdlib/`；每层 `.pycp` 源码优先于同名动态库。AOT 静态链接模块不参与运行时查找：生成代码直接引用 `PycpModule_<name>` 并经 `InitStaticModule` 初始化（复用模块缓存与循环导入语义）。

**模块文件夹（package）**：一个目录即一个模块，`package.mpycp` 为清单，其余 `.pycp` 为包内子模块（点号全名 `pkg.sub`）。

## 对象系统

内置类型：`Integer`、`String`、`Float`、`Decimal`、`Boolean`（`Integer` 的子类）、`None`、`List`、`FixedList`、`Map`、`Function`、`Class`、`Instance`、`Module`、`File`、`Iterator`。

数值转换用构造器：`pycp.String(x)` / `pycp.Integer(x)` / `pycp.Float(x)` / `pycp.Decimal(x)`。

## 标准库

| 模块 | 说明 |
|------|------|
| `io` | `print` / `input`、`stdin` / `stdout` / `stderr`、`File`（write / read / readline / flush 等） |
| `pycp` | 类型转换构造器、`public` / `private` / `readonly` 装饰器、`argv`、类型内省；异常构造器在子模块 `pycp.exceptions`（`pycp.exceptions.ValueError` 等） |
| `classtools` | `super()`、可见性装饰器 |
| `moduletools` | 包角色声明（`as_program` / `as_library`）、`this()`、AOT `Project` 配置 |
| `argparse` | 命令行参数解析（位置/选项、默认值、choices、help；纯 Pycp 包） |
| `typehints` | 注释性类型标注的常用名字与类型表达式（纯 Pycp 包，不做校验） |
| `maths` | 数值数学（`sqrt` / `gcd` 等） |
| `time` | `time` / `monotonic`（Float 秒）、`sleep(sec)`；原生扩展，VM 与 AOT 共用 |
| `json` | `load(s)`（字符串 → 对象）与 `dump(obj, indent, sort_keys, separators)`（对象 → 字符串） |
| `os` | 文件系统、进程环境与命令执行（`run` 支持 shell 字符串与 argv 列表） |
| `ast` | 源码字符串编译（AST 级） |
| `bytecode` | 源码字符串编译（字节码级） |
| `aot` | AOT 编译器（AST 结构化直译，纯 Pycp 包，经 `pycp -m aot` 使用） |

## AOT 编译

```bash
# 将 .pycp 及其全部 import 依赖翻译为一个 CMake 项目目录（默认 ./hello/）
./build/pycp -m aot hello.pycp
# 或指定输出目录
./build/pycp -m aot hello.pycp ./my_project

cd hello && cmake -S . -B build && cmake --build build
./build/hello
```

链接形态由 `--compile-runtime` / `--compile-modules` / `--compile-module:<name>=` 控制（`shared` / `static`）：

- 默认：运行时动态链接，每个依赖模块编译为独立 DLL，运行期按名加载。
- 全静态自包含：`--compile-runtime=static --compile-modules=static`。
- 被 ≥2 个链接目标引用的 `static` 模块会自动提升为 `shared`（`--compile-runtime=static` 与任何动态模块组合直接报错）。

生成器：

- `pycp -m aot`：从 AST 直接发射结构化 C++，产物贴近源码结构。函数按声明/调用点生成两态签名：无关键字 `(self, argv)`、有关键字 `(self, argv, kw)`，并用 `Pycp::FnFlags` 显式登记 `HasSelf` / `HasKeywords`；参数统一由 `Extension::CompileArgs` 声明。模块/类/闭包内的 `self` 是 `Pycp::Scope` 代理，外部变量读写写成 `self["x"]`；局部变量保持 `Pycp::Object*`，由 `Pycp::OwnedScope` 注册并统一释放，返回值用 `scope.result(...)` 移交。模块方法调用统一为 `Pycp::Call(ns, "name", args...)` / `CallKw`；默认参数进模块常量池并在初始化时 `GC::AddRoot`；AOT 作为 release 只保留错误类型与简述，不生成 `file/line`，函数体内不再重复 `ImportModule` 判空，终止语句后不追加不可达 `return`。闭包拆成外层装配与内层业务函数并经 `FrameContext` 传捕获，类复用运行时 `Class`/`Instance`/`BoundMethod`。

### C++ 与脚本对象互操作

`include/abi/PycpInterop.hpp` 提供一层增量互操作 API（不改动既有 `Object` / `Module` / `Function` 签名）：

```cpp
#include "abi/PycpInterop.hpp"

// 所有权句柄：唯一致力于把「手写 Incref/Decref」换成 RAII。
Pycp::Owned<Pycp::Object> n = Pycp::make_integer(42);
Pycp::Owned<Pycp::Object> s = Pycp::make_string("hi");
Pycp::Owned<Pycp::Object> l = Pycp::make_list({n.get(), s.get()});

// 句柄运算符：一律转发 ABI 自由函数（Add/Sub/Compare/GetItem/Call/Contains），
// 保证 C++ 侧、AOT 产物、解释器三者语义一致。
Pycp::Owned<Pycp::Object> m = n + n;      // -> Pycp::Add
Pycp::Owned<Pycp::Object> e = n == n;     // -> Pycp::Compare(..., kEq)
Pycp::Owned<Pycp::Object> it = l[Pycp::make_integer(0).get()];

// 模块代理：懒加载 + 每调用点缓存，语法上直接调用。
PYCP_IMPORT(io);
io.call("print", s.get());
Pycp::Owned<Pycp::Object> v = io.attr("some_value");   // 对象导入（变量/常量/类型/函数）
```

**为什么不在 `Object` 上重载运算符**：全仓（VM / AOT / 扩展）一律传裸 `Object*`，成员运算符对指针不生效；且 `operator==` 会与 `ptr == nullptr` 惯用法冲突，`operator bool` 会改变 `if (obj)` 语义，`Compare` 的身份短路 / 数值提升 / 特例策略也必须保持单点。因此运算符只放在 `Owned`/`Ref` 句柄上，并 100% 转发 ABI 自由函数；脚本侧的自定义类仍经 ABI → `Instance` → 类内魔术方法，行为不变。

**AOT 生成侧的函数分类与开关**：

| 形态 | 判据 | 运行时载体 | 调用方式 |
|---|---|---|---|
| Native | C++ 扩展内置 | `Function`（容器形态 `PycpCFunction`） | `Function::invoke` / `Pycp::Call` |
| Direct | 无捕获（`free_names` 为空） | `BytecodeFunction`，`captured = nullptr` | 可直调；否则 `Pycp::Call` |
| Closure | 捕获外层变量 | `BytecodeFunction` + `Environment` 捕获链 | `Pycp::Call` |

- `--aot-direct-calls=on`：对「顶层定义、未被重绑定、未逃逸、形参完全静态可知」的模块级函数发射直接 C++ 调用（省掉 `Env::Lookup` 哈希 + `Call` 虚分派 + `BindParams`）。判据不满足即自动回退 `Pycp::Call`，默认关闭。
- `--aot-static-import=on`（默认）：静态链入的内置扩展通过 `extern "C" PycpModule_<name>()` 链接期直接取模块，跳过 `ImportModule` 的四层探测。
- `--show-imports` 会同时打印直调判据明细（`direct` / `rejected` 及原因），便于人工核对。

## 项目结构

```
src/
├── object/    对象系统 + GC + 类型系统
├── bytecode/  字节码格式 + 序列化 + dump
├── vm/        执行引擎
├── abi/       稳定 ABI + 原生扩展加载
├── parser/    AST + 词法/语法（Flex/Bison）+ 预处理
├── codegen/   字节码代码生成
├── loader/    模块加载器
├── main/      可执行入口（PycpMain.cpp）
└── stdlib/    原生标准库扩展（io/pycp/classtools/... ）
```

两个库：**PycpRuntime**（object + bytecode + vm + abi）与 **PycpFrontend**（parser + codegen + loader）。

## 测试

```bash
# 主套件：解释器功能与 AOT 生成/构建/运行
bash tests/run.sh
# 可选一致性检查：解释器与 AOT 输出逐字节对比（shared 与 static）
cmake --build build --target pycp-aot-equiv
```
