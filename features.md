# Features / Ideas

个人想法与待办列表。自由记录，无需格式。

## Todo

- [ ] 实现 Python-like 的 f-string 功能
	`f"a = {a}, b = {obj1.b1()}"`
- [ ] 实现 `[ i for i in ...]`
	语法糖，实际为 `
	l = []
	for i in ...{
		l.append(i)
	}
	`
- [ ] 实现 `[ i for i in ... if ...]`
	语法糖，实际为 `
	l = []
	for i in ...{
		if ... {
			l.append(i)
		}
	}

- 支持 Type Hints
- [ ] 弱重载（按参数类型分派的同名函数/方法）—— 拟用 `functools.override` 风格装饰器
	目标：同名函数/方法可有多个「按参数类型」的实现；调用时按实参运行时类型（含子类）自动选中，用户无需在函数体内手写类型判断。
	示例（拟）：
		import pycp
		import functools

		@functools.override
		func f(x, y) { ... }              // 兜底 / 默认实现

		@f.bind(pycp.Integer, functools.AnyType)
		func f_int_any(x, y) { ... }

		@f.bind(pycp.List, None)
		func f_list_n(x, y) { ... }

		// 可以指定参数名称的类型
		@f.bind(x = pycp.String, y = pycp.String)
		func f_st2(x, y) { ... }

## Ideas

- 支持更语义化的运算符表达，例如 `equals` `is greater than` `is not ...` 等
- 支持网络库
- 支持指定直接生成原生	C++，如 `Integer` -> `int64_t`， `func f(i, s) -> NoReturn` -> `void f(int64_t i, const std::string& s)`， `class obj{...}` -> `class obj{...};`
- 对 `to` `by` `of` 关键字添加更多应用（更加语义化）
- 为不需要返回值的场景做优化，提供无返回值的函数

## Done

- [x] json 模块：`json.load(s)` / `json.dump(obj, indent, sort_keys, separators)`，位于 `src/stdlib/json/`（2026-10-01）
- [x] `in` 运算符与 `__contains__` 魔术方法：List/FixedList 遍历元素、String 子串、`map.keys()`/`map.values()`；自定义 class 通用分派 + 迭代回退；未实现且不可迭代抛 TypeError；VM 与 AOT 双路径（2026-10-01）
- [x] `not` / `!` 一元逻辑取反运算符（Python 风格优先级，低于比较；`!` 为 `not` 别名；可链式），VM 与 AOT 双路径（2026-10-01）
- [x] `of` 反向成员访问关键字：`a of b` ≡ `b.a`，左操作数仅裸标识符、右结合（`a of b of c` ≡ `(c.b).a`），VM 与 AOT 双路径（2026-10-01）
- [x] 标准库 `filesystem` 重命名为 `os`，并新增：命令执行 `system` / `run`（支持 shell 字符串与 argv 列表）、`chdir`、文件管理 `remove/rmdir/rename/copy/move`、元数据权限 `stat/size/mtime/chmod`（Windows 与 Linux 兼容）（2026-10-04）
- [x] 修复既有 VM/AOT bug：`GET_ITEM` 先 `Decref(obj)` 再保护 Borrowed 结果，导致「原生调用结果直接取下标」（如 `os.listdir(p)[0]`）段错误（2026-10-04）
- [x] 移除 `repeat` 范围循环族（`repeat from a to b [by s] [as i]` 共 4 种形式）及配套死代码（`RepeatMode::RANGE` / `start_expr`/`end_expr`/`step_expr` 三字段 / codegen 范围分支与两个 helper / `CHECK_INT` 与 `CHECK_RANGE_DIRECTION` 操作码，编号留空不重排）；范围遍历改用 `for i in pycp.range(...)`（2026-10-11）
- [x] 新增 `pycp.range` 类型（`src/object/PycpRange.{hpp,cpp}`，在 pycp 模块以 `set_type` 注册）：完全对齐 Python range——`range(stop)` / `range(start, stop)` / `range(start, stop, step)`、可迭代且**可重复迭代**、`length()`、下标（含负索引）、`step == 0` 抛 `ValueError`、越界抛 `IndexError`、非 Integer 抛 `TypeError`；VM 与 AOT 双路径（2026-10-11）
- [x] `repeat` 收敛为**纯条件循环**：删除计数形式 `repeat N { }` 与 `repeat N as i { }`，并清理其死代码（`RepeatMode` 枚举、`RepeatStatement` 的 `mode`/`count_expr`/`var_name` 字段与 codegen 分支）；28 处内置（`src/stdlib/aot/` 六个文件）与测试计数循环迁移为 `for i in pycp.range(N)`。附带效果：`as` 现仅用于 import 别名，此前暂缓的 `as` 一元运算符不再有语法歧义（2026-10-11）
- [x] 新增 `match` 匹配表达式（`src/parser/PycpParser.y` 的 match 产生式组 + AST `MatchExpression`/`MatchBranch` + codegen `compile_match`）：四种模式（常量、常量 `or` 列表、`绑定 if 守卫`、裸绑定默认）；`=>` 右侧可为表达式（有值）或 `{ 语句 }`（无值，退化为语句），后者用于表达式位置时报编译期错误；scrutinee 只求值一次；无匹配且无默认分支时抛新增的 `MatchError`（新操作码 `MATCH_ERROR = 0x5B`，VM 与 AOT 双路径）；本轮**不做**解构/类型窄化/穷尽性检查（2026-10-17）
- [x] 新增 `or` / `and` 关键字作为 `||` / `&&` 风格的短路逻辑运算符：Python 语义（返回操作数本身、不强制转 Boolean）、优先级 `or` < `and` < `not` < 比较；零新增操作码（用既有 `DUP_TOP` + `JUMP_IF_FALSE` + `JUMP` + `POP_TOP`）；保留字 20 → 23（2026-10-17）
- [x] `match` 语法落地实战：`src/stdlib/aot` 的 if/elif 链全面改用 `match` —— `emit.pycp` 的 ~41 分支指令分发链与 ~33 分支栈深计算链（后者用 `or` 列表按分支体归组，9 个 `+1` / 15 个 `-1` 各并一支，代码量降约 60%）、`util.pycp`/`project.pycp` 的三处字符转义链与 `sanitize_module_name`、`package.mpycp` 的 argv 选项解析（守卫模式）、`util.pycp` 的 `is_ident_byte`（表达式模式 + `and`）；另用 `or` 合并同类条件。AOT 生成 C++ 与改写前**逐字节一致**（三重验证：旧/新编译器同输入一致、自举交叉 6 个 `.gen.cpp` md5 一致、argv 全选项冒烟）（2026-10-17）
- [x] 新增位移运算符 `<<` / `>>` 与魔术方法 `__left_shift__` / `__right_shift__`：优先级与 C/Python 一致（低于加减、高于比较，文法在 comparison 与 additive 之间插入 `shift_expression` 一级）；新操作码 `BINARY_LSHIFT`/`BINARY_RSHIFT`（0x5C/0x5D，追加不重排）+ ABI `LShift`/`RShift` + `Object` 虚方法/默认实现 + `Instance` 转发 + `PycpMagic` thunk；内置 `Integer` 按 **Python 语义**实现（负移位报 `ValueError`、移位 ≥64 饱和为 `0`/`-1`、负左操作数右移为算术移位，左移经无符号转换、右移用掩码补高位，全程无 UB）；`Float`/`Decimal`/`String` 不实现（对齐 Python）。新增 `tests/shift_ops/`（9 项，含 AOT shared+static 一致性）（2026-10-24）
- [x] 新增 `continue` 语句（补全循环控制流）：完全复刻 `break` 的六层机制——词法 `KW_CONTINUE`、文法 `continue_statement`、AST `ContinueStatement`（`NodeType::CONTINUE_STATEMENT = 37`）、新操作码 `Op::CONTINUE = 0x5E`（追加不重排）+ 两处名称表 + VM 分支 + AOT `emit.pycp` 发射；codegen 的 `LoopCtx` 增加 `continues`/`continue_target`，三种循环各自回填到「下一轮入口」（`loop if`/`loop { }` 为 `loop_start`，`for` 为 `FOR_ITER` 指令位置）。`continue` 无值、不改变栈，故与 `loop { }` 的带值 `break` 无冲突；仅影响最内层循环。循环外使用 → 编译期报错。**顺带修复既有潜在 bug**：函数体编译未保存 `loop_stack`，导致循环内定义的函数中 `break` 会向错误代码对象发射跳转（运行期 `jump out of range`）——改为 `LoopStackGuard` RAII 守卫隔离三处函数体编译路径，修后报编译期错误。保留字 23 → 24。新增 `tests/continue/`（8 项，含 AOT shared+static 一致性）（2026-10-24）
- [x] 新增 `sstream` 标准库（C++ `std::stringstream` 的 Pycp 等价物）：运行时新类型 `StringStream`（`src/object/PycpStringStream.{hpp,cpp}`，`PycpTypeId::StringStream` 末尾追加，内部 `std::string` 使 append 均摊 O(1)，规避 pycp 侧不可变字符串反复拼接的 O(n²)）；新建原生模块 `src/stdlib/sstream/`（`OUTPUT_NAME "sstream"`、静态档 `PycpExt_sstream`、`PYCP_EXPORT_MODULE(sstream)`、独立 static OBJECT 库 + `PYCP_STATIC`）。API：`sstream.StringStream([init])` 构造（0/1 参，非 String 报 TypeError）、`<<` 追加任意对象（经 `__string__`，**返回流自身以支持链式**）、`str()` / `clear()`（亦返回自身）/ `length()`（字节数）/ `empty()`、`__string__`/`__raw_string__`/`__boolean__`/`__inspect__`。`__left_shift__` 逐字复刻 `io.print` 的所有权安全模式（`if (s != rhs) Decref(s)`）。**本轮不做 `>>` 提取**（Pycp 无引用传参）。新增 `tests/sstream/`（10 项，含 AOT shared+static 一致性）（2026-10-24）
- [x] aot 编译器全面改用 `sstream` 累积生成产物：`emit.pycp` / `project.pycp` / `util.pycp` / `package.mpycp` 中全部 **590 处** `out = out + …` / `txt = txt + …` 改写为 `out << …`（`out = sstream.StringStream()` 起流、`return out.str()` 收尾），并去掉 `<<` 链中的 `S()` 包装 113 处（已证 `pycp.String(x)` ≡ `x.__string__()`）。O(n²) 拼接降为均摊 O(1)：**自举 AOT 由 8.1s 降至 1.9s（4.3× 提速）**。`sdk.pycp`/`static_closure`/`dll_candidates`/`sort_strings` 的 `out` 是 List，未动；`cpp_string_literal` 的 `out = "\""` 与 `return out + "\""` 特殊形态单独处理。AOT 生成 C++ 与改写前**逐字节一致**（三输入交叉验证：aot_import / prog_pkg / 自举 48742 行）（2026-10-24）
- [x] **修复递归失效（函数局部作用域缺陷）**：`co->names` / `co->nlocals` 原先在编译函数体**之前**快照，且预扫描 `collect_assignment_targets` 只递归 `if` 分支，导致 `for` 循环变量、`for`/`loop`/`match`/`if` 体内的赋值目标、以及编译器临时量（`$tmp_N_iter` / `$tmp_N_match`）全部不在局部名清单中，运行期被 `Environment_Store` 落到模块 `globals` —— 递归重入时子调用覆盖父调用的循环迭代器，外层循环提前终止、条目丢失。修法（仅 `src/codegen/PycpCodegen.cpp`，VM/AOT 共用同一 codegen 故两条路径同时修好，**零 VM/ABI/AOT 改动**）：① 赋值点 `scope.add`（`has_locals` 守卫，顶层语义不变）；② `compile_match` 与 `FOREACH` 的临时量 `scope.add`；③ 三处函数体编译路径（`FUNCTION_EXPRESSION` / 类方法 / `__init_defaults__`）改为 `compile_program` **之后**回填 `names`/`nlocals`。**语义变化（与 Python 一致）**：函数体内的赋值一律为局部，故「函数内先读全局再赋值同名」现在报 `NameError`（等价 Python `UnboundLocalError`），改共享状态须用 List/Map 等可变容器。新增 `tests/recursion/`（9 项：目录树递归 / 嵌套 for / loop if 与 loop 表达式 / match / 闭包捕获循环变量 / 同名局部隔离 / 只读全局 / 重绑报错 + AOT shared+static 一致性）（2026-10-24）
- [x] 关键字 `repeat` 更名为 `loop`（`repeat if` → `loop if`），AST 节点同步更名（`RepeatStatement` → `LoopStatement`、`NodeType::REPEAT_STATEMENT` → `LOOP_STATEMENT`，编号不变）；释放 `repeat`/`to`/`by` 为普通标识符（保留字 22 → 20）（2026-10-11）
- [x] 新增无限循环表达式 `loop { }`（等价 `while true`）：作为表达式，其值即 `break <值>` 的值（Rust 风格）；`loop { }` 内无值 `break` 得 `None`；`break <值>` 仅 `loop { }` 允许，用于 `loop if` / `for` 时编译期报错；新增 AST 节点 `LoopExpression` 与 `BreakStatement.value`，codegen 用 `LoopCtx{breaks, value_loop}` 维护循环上下文；VM/操作码/ABI 零改动，AOT 无需改 `emit.pycp`（2026-10-11）
- [x] **统一诊断输出（Python 风格）+ 修复文件不存在误报**：新增 runtime 层 `PycpDiagnostics.{hpp,cpp}`（`PYCP_API` 导出，「路径→源码行」缓存 + `FormatLocation`），编译期（词法 4 处 / 预处理 3 处 / 语法 2 处）与运行期（`Exception::format()`）共用一个格式化入口，输出「位置行 + 4 空格源码行 + caret + 错误文案」；`parsef` 登记**原始**源码文本、REPL 与 `# expand` 被包含文件同样登记；缺失/不可读的 `.pycp` 改为抛新增的 `FileNotFoundError`（此前因未检查 `!file` 被解析成 `SyntaxError: invalid syntax`）；`Exception::format()` 在空消息时返回空串，消掉「只有 `File ...` 没有内容」的多余行；AOT 生成 main 的 catch 只在 `format()` 非空时打印。缓存未命中（AOT 独立进程 / `.cpycp` / 原生模块）优雅回退原两行格式。`Exception` 新增 `show_location` 开关使文件级错误不被调用点位置污染，并在 VM 重抛处保留该标记。新增 `tests/diagnostics/`（13 项）；顺带修正 `tests/aot_import` 场景 1/2 的既有链接缺失（补链注册桩与全部 `libPycpExt_*.a`）（2026-11-07）

中等:f-string(词法复杂度较高)
较大:Type Hints(先「解析+忽略」)。
独立/研究线:网络库(标准库工程)、原生 C++ 生成、语义化运算符。