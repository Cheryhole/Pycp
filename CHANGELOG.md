# 变更记录

本文件记录 Pycp 语言、运行时与工具链的用户可见变更，最新条目在最前。
结构参考 [Keep a Changelog](https://keepachangelog.com/)，日期为提交日期（UTC+8）。

## 2026-12-12 — 标准库与 AOT 修复

### 新增

- **`time` 原生标准库**：`time.time()` / `time.monotonic()`（Float 秒）与
  `time.sleep(sec)`，VM 与 AOT 共用。
- **`os.run(timeout=秒)`**：不传时保持原有阻塞等待；指定时终止超时子进程并抛
  `pycp.exceptions.TimeoutError`，返回结构 `{"code","stdout","stderr"}` 不变。
- **裸 `return`**：等价于 `return None`。
- `pycp.exceptions.TimeoutError` 构造器与 C++ `TimeoutError` 异常类型。

### 修复

- AOT 外部入口 `from pkg.sub import x` 改为包根重导出：编译期自动改写为
  `from pkg import x`，包根收集并重导出子模块公开名；VM 侧点号语法不变。
- AOT 同名 `__initialize__`：函数生成键改为「类.方法」，不再合并到同一实现。
- AOT 顶层 `let f = func(){}` 按绑定名注册模块属性（此前注册成 `@anonymous` 导致
  `f()` 不可调用）；函数自身的名字仍为 `@anonymous`，与 VM 一致。
- 多行匿名回调作为实参：词法器在 `BRACKET_BODY` 中保留语句块内换行，
  map/普通括号内仍抑制换行。
- AOT 带关键字实参的调用不再走模块直连快路径（原先会静默丢失 `timeout=` 等参数）；
  导入模块指针统一加前缀，避免与 C 库符号（如 `time()`）重名。
- AOT 不再把匿名函数改名成绑定名：`NewFunction` 的显示名取函数表达式自身名字
  （匿名函数为 `@anonymous`，具名函数保持原名），模块属性名仍为绑定名。

### 文档与边界

- 文档明确仅默认 shared AOT 为受支持路径；macOS 下显式 static 会给非致命提示。
- 更新 `docs/builtins.md`、`docs/exceptions.md`、`docs/functions.md`、
  `docs/modules.md`、`docs/aot.md`、`docs/testing.md`、`README.md`。
- 新增 6 个 VM/AOT 用例，`tests/run.sh` 28 项全通过。

## 2026-12-06 — `pycp.exceptions` 子模块与点号模块名

### 新增

- **`pycp.exceptions` 子模块**：16 个内置异常构造器（`Exception`、`TypeError`、
  `ValueError`、`KeyError`、`FileNotFoundError` 等）集中于此，用法为
  `pycp.exceptions.ValueError("bad")`。
- **点号模块名导入**：`import pkg.sub`、`import pkg.sub as s`、
  `from pkg.sub import name` 均可用。无别名时 `import a.b` 只绑定首段 `a`
  （绑定值为根模块，与 Python 一致）；有别名时绑定完整（子）模块。
- **loader 子模块回退**：`ImportModule("a.b")` 在「进程内符号/静态注册表 → cwd →
  脚本目录 → stdlib」全部未命中后，回退为「导入父模块 `a`，取其成员 `b`
  且必须是模块对象」，并复用进程级导入缓存。原生扩展据此挂载子模块。

### 变更

- **不兼容**：`pycp.ValueError`、`pycp.NameError` 等旧写法已移除，访问会抛
  `AttributeError`，请改用 `pycp.exceptions.*`（或 `from pycp.exceptions import ...`）。
- VM codegen 对点号导入生成「完整名解析 + 根模块绑定」两条路径；AOT 同步生成
  `ImportModule("<full>")` 校验与 `ImportModule("<root>")` 绑定，两侧语义一致。
- AOT 的 `ctx["imports"]` 键改为**绑定名**（别名或首段），避免生成
  `pycp_2eexceptions` 这类由点号转义而来的变量名。

### 测试与文档

- `tests/cases/exceptions*.pycp` 与 `aot_exceptions.pycp` 全部迁移到
  `pycp.exceptions.*`；新增断言覆盖 `import pycp.exceptions`、
  `from pycp.exceptions import ValueError` 与「旧名抛 `AttributeError`」，
  `bash tests/run.sh` 21 项全通过。
- 更新 `docs/exceptions.md`（命名空间与三种导入形式）、`docs/modules.md`
  （点号模块名与子模块解析规则）、`docs/identifiers-and-keywords.md`、
  `README.md` 标准库表与 `features.md` 实现注记。

## 2026-12-06 — 异常处理

### 新增

- **`try` / `catch` / `else` 语句**：`try { } catch <类型> [as e] { } catch { } else { }`。
  `else` 仅在 try 体正常结束时执行，其内部异常不被同一条 try 捕获；
  **不提供 `finally`**（用 `catch { cleanup(); throw }` 代替）。
- `catch` 支持单类型名、`(A | B)` 联合匹配与裸 `catch` 兜底（裸 catch 必须最后）；
  匹配按异常类型名进行，`catch Exception` 匹配一切。
- `catch ... as e` 绑定异常实例：`e.type` / `e.message` / `e.file` / `e.line`；
  `pycp` 模块新增 16 个异常构造器（`ValueError`、`TypeError`、`KeyError`、
  `FileNotFoundError` 等），`throw pycp.ValueError("msg")` 可用。
- `throw` 语句：抛出异常实例（可调用对象先无参实例化）；裸 `throw` 在 catch 内重抛。
- 表达式糖：`try? expr`（捕获一切，求值为 `None`）、`try! expr`（打印回溯后退出码 1）、
  透明前缀 `try expr`（零语义）。
- 未捕获异常输出 Python 风格调用栈回溯
  （`Traceback (most recent call last):` + 逐帧 `File "...", line N, in <fn>`）。

### 变更

- `try` / `catch` / `throw` 成为**硬关键字**（与 `let` 一致），不可再作标识符；
  关键字总数 25 → 28。
- 字节码新增 5 条指令：`PUSH_HANDLER` / `POP_HANDLER` / `MATCH_EXCEPT` / `THROW` /
  `FATAL`；格式 minor 4 → 5（记录布局未变）。
- VM 在每帧维护异常处理器栈；`break` / `continue` 跳出 try 块时按差值补
  `POP_HANDLER`，`return` 随帧销毁处理器。
- AOT 以原生 C++ `try/catch` 实现同一语义，并按函数插入帧守卫：回溯为函数级
  （无行号），与 VM 的逐行回溯存在差异（详见 `docs/exceptions.md`）。

### 修复

- 异常构造器对消息实参使用 `__string__()` 时，避免对返回借用 `this` 的
  `String` 误 `Decref`（曾导致常量池字符串悬垂、随机崩溃）。

### 测试与文档

- 新增 `tests/cases/exceptions.pycp`、`exceptions_uncaught.pycp`、
  `exceptions_fatal.pycp`、`exceptions_bad_throw.pycp`、`aot_exceptions.pycp`；
  `tests/run.sh` 增加回溯文本、退出码、编译期裸 throw 与 AOT 分组断言（21 项全通过）。
- 新增 `docs/exceptions.md`，更新 `docs/README.md`、`docs/identifiers-and-keywords.md`、
  `docs/testing.md`、`README.md` 与 `features.md`（构想 → 实现状态注记）。

## 2026-12-06 — `let` 变量声明系统

### 新增

- **`let` 变量声明系统**：语言新增声明关键字 `let`，支持四种形式：
  - `let x` —— 声明 `x`，绑定全局共享的默认 `Object` 单例；
  - `let x: T` —— 同上，`T` 仅作 AST 元数据（不校验、不求值）；
  - `let x = v` —— 声明并以 `v` 初始化；
  - `let x: T = v` —— 声明并初始化，`T` 仅作标注。
- 默认 `Object` 单例（`Pycp::DefaultObject()`，`PERMANENT` + GC 常驻根），
  由 `Pycp::Initialize()` 创建、`Pycp::Finalize()` 回收；`let a` 与 `let b`
  指向**同一个**对象。
- 字节码指令 `LOAD_DEFAULT_OBJECT`（0x62，压默认 `Object` 单例）与
  `STORE_VAR_ASSIGN`（0x63，赋值语义：目标未声明即抛 `NameError`）。
- 测试用例 `tests/cases/undeclared_assign.pycp` 及 `tests/run.sh` 中的
  `NameError` 断言；`operators.pycp` 增加 `.` / `[]` 高于 `|` 的优先级断言；
  `objects.pycp` 增加 `let bare`（默认单例）断言。

### 变更

- **裸赋值语义收紧**：`x = v` 只用于对**已声明**变量的（重）绑定；名字未声明时
  抛 `NameError: name 'x' is not defined`（此前任何赋值都会隐式声明）。
  声明是**函数级**作用域：`if` / `for` / `loop` / `match` 块内的 `let` 对整个
  函数调用可见，不限于该块。
- `func f() {}`、`class C {}`、`@decorator name = value` 仍属声明语义，
  无需前置 `let`；`import` / `from ... import` 的绑定未变。
- **运算符优先级**：新增 `%left OP_DOT OP_LBRACKET`，成员访问与下标绑定强于
  位或，`a | b.c` 解析为 `a | (b.c)`，`a | b[c]` 解析为 `a | (b[c])`。
- 字节码格式 **minor 3 → 4**（`src/object/PycpConfig.hpp`）：仅指令集扩充，
  记录布局未变，旧产物（minor < 4）仍可读取。
- 全仓 Pycp 源码补 `let` 声明：`src/stdlib/**` 与 `tests/cases/**` 的
  18 个 `.pycp` 共 358 处、`src/stdlib/aot/package.mpycp` 79 处。

### 移除

- AST 节点 `TypeHintStatement`（`x: T` 纯标注语句）及 `TYPE_HINT_STATEMENT`
  节点类型；声明变量必须写 `let`。函数形参 `x: T`、返回值 `-> T`、类成员
  `side: T` 的标注语义**不变**。
- `PycpParser.y` 的 3 个 shift/reduce 冲突（`IDENTIFIER OP_COLON` 前缀歧义、
  `type_hint` 后缀优先级）；`bison -Wall -Wcounterexamples` 现为 0 冲突。

### 修复

- 消除 Flex 生成代码触发的 clang 告警
  `-Wunneeded-internal-declaration: function 'yyinput' is not needed`：
  `src/parser/PycpLexer.l` 增加 `%option noinput`，Flex 2.6.4 不再编译
  `static int yyinput()`（该函数唯一引用是自身 C++ 分支内的 `return yyinput();`）。
  `unput()` 仍然保留 —— `EXPECT_ELIF` 规则依赖它回退一个字符，故未声明 `nounput`。

### 文档

- 重写 `docs/variables-and-assignment.md`（`let` 四种形式、裸赋值 `NameError`、
  属性/下标赋值、作用域、读写全局、`delete` 的真实语义）。
- 更新 `docs/type-hints.md`（标注只出现在 `let` / 形参 / 返回值 / 类成员上，
  AST 暴露 `LetStatement`）、`docs/identifiers-and-keywords.md`（关键字 25 个，
  新增 `let`）、`docs/operators.md`（`.` / `[]` 高于 `|`）、`docs/testing.md`
  （新增诊断用例）。
- 同步 `README.md` 与 `docs/*.md` 中全部示例代码为 `let` 声明形式。

### 验证

- `bash tests/run.sh`：16/16 通过（含字节码编译/执行、REPL、C API、包角色、AOT）。
- AOT 侧单独验证 `let` 四种形式、函数内 `let` 与裸重赋值可生成、编译并运行。
- 全仓 `.pycp` / `.mpycp` 源码通过 `pycp -c` 编译校验（仅故意非法的
  `tests/cases/diagnostics_bad.pycp` 失败，符合预期）。
