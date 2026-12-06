# 变更记录

本文件记录 Pycp 语言、运行时与工具链的用户可见变更，最新条目在最前。
结构参考 [Keep a Changelog](https://keepachangelog.com/)，日期为提交日期（UTC+8）。

## 2026-12-06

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
