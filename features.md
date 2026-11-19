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
- [x] **修复递归失效（函数局部作用域缺陷）**：`co->names` / `co->nlocals` 原先在编译函数体**之前**快照，且预扫描 `collect_assignment_targets` 只递归 `if` 分支，导致 `for` 循环变量、`for`/`loop`/`match`/`if` 体内的赋值目标、以及编译器临时量（`$tmp_N_iter` / `$tmp_N_match`）全部不在局部名清单中，运行期被 `Env::Store` 落到模块 `globals` —— 递归重入时子调用覆盖父调用的循环迭代器，外层循环提前终止、条目丢失。修法（仅 `src/codegen/PycpCodegen.cpp`，VM/AOT 共用同一 codegen 故两条路径同时修好，**零 VM/ABI/AOT 改动**）：① 赋值点 `scope.add`（`has_locals` 守卫，顶层语义不变）；② `compile_match` 与 `FOREACH` 的临时量 `scope.add`；③ 三处函数体编译路径（`FUNCTION_EXPRESSION` / 类方法 / `__init_defaults__`）改为 `compile_program` **之后**回填 `names`/`nlocals`。**语义变化（与 Python 一致）**：函数体内的赋值一律为局部，故「函数内先读全局再赋值同名」现在报 `NameError`（等价 Python `UnboundLocalError`），改共享状态须用 List/Map 等可变容器。新增 `tests/recursion/`（9 项：目录树递归 / 嵌套 for / loop if 与 loop 表达式 / match / 闭包捕获循环变量 / 同名局部隔离 / 只读全局 / 重绑报错 + AOT shared+static 一致性）（2026-10-24）
- [x] 关键字 `repeat` 更名为 `loop`（`repeat if` → `loop if`），AST 节点同步更名（`RepeatStatement` → `LoopStatement`、`NodeType::REPEAT_STATEMENT` → `LOOP_STATEMENT`，编号不变）；释放 `repeat`/`to`/`by` 为普通标识符（保留字 22 → 20）（2026-10-11）
- [x] 新增无限循环表达式 `loop { }`（等价 `while true`）：作为表达式，其值即 `break <值>` 的值（Rust 风格）；`loop { }` 内无值 `break` 得 `None`；`break <值>` 仅 `loop { }` 允许，用于 `loop if` / `for` 时编译期报错；新增 AST 节点 `LoopExpression` 与 `BreakStatement.value`，codegen 用 `LoopCtx{breaks, value_loop}` 维护循环上下文；VM/操作码/ABI 零改动，AOT 无需改 `emit.pycp`（2026-10-11）
- [x] **统一诊断输出（Python 风格）+ 修复文件不存在误报**：新增 runtime 层 `PycpDiagnostics.{hpp,cpp}`（`PYCP_API` 导出，「路径→源码行」缓存 + `FormatLocation`），编译期（词法 4 处 / 预处理 3 处 / 语法 2 处）与运行期（`Exception::format()`）共用一个格式化入口，输出「位置行 + 4 空格源码行 + caret + 错误文案」；`parsef` 登记**原始**源码文本、REPL 与 `# expand` 被包含文件同样登记；缺失/不可读的 `.pycp` 改为抛新增的 `FileNotFoundError`（此前因未检查 `!file` 被解析成 `SyntaxError: invalid syntax`）；`Exception::format()` 在空消息时返回空串，消掉「只有 `File ...` 没有内容」的多余行；AOT 生成 main 的 catch 只在 `format()` 非空时打印。缓存未命中（AOT 独立进程 / `.cpycp` / 原生模块）优雅回退原两行格式。`Exception` 新增 `show_location` 开关使文件级错误不被调用点位置污染，并在 VM 重抛处保留该标记。新增 `tests/diagnostics/`（13 项）；顺带修正 `tests/aot_import` 场景 1/2 的既有链接缺失（补链注册桩与全部 `libPycpExt_*.a`）（2026-11-07）

- [x] **新增 `aot-preview` 实验模块（AOT 结构化快路径）**：整包复制 `src/stdlib/aot/` 的 6 个 `.pycp` 到独立的 `src/stdlib/aot-preview/`，**`src/stdlib/aot/` 一行未改**、`pycp -m aot` 产物与改造前逐字节一致；`src/abi/`、`libPycpRuntime`、`cmake/PycpAotEquivalence.cmake` 全部零改动。快路径以白名单判定「简单函数」：① `free_names` 不含任何真捕获（不能出现在模块内任何代码对象的 `names` 中；全局函数/模块名属于纯全局名，可用 `g_mod_ns` 查找）；② 所有 opcode 在允许列表内（排除 `MAKE_FUNCTION`/`MAKE_CLASS`/`MARK_BINDING`/`CALL_KW`）；③ 所有 `STORE_VAR` 目标为局部（顶层因 `import` 的全局写回退，函数体是优化主体）。通过后生成具名 C++ `Owned` 局部 + 栈上定容 `PycpFastStack<N>` + `Owned` 运算符（`+ - * / ^ << >>` 与比较），去掉 `Environment` 帧、`env->local_names`/`locals.assign`、`std::vector` 操作数栈与按名字线性查表；其余函数原样保留栈机产物。函数 ABI 仍为 `pycp_fn_N(self, argv, argc)` + `BytecodeFunction` 包装。新增辅助全部是生成代码内的 `static inline`（`PycpFastStack`、`pycp_push_global` 等），不新增运行时导出符号；既有 `pycp_push`/`pycp_pop` 模板化以兼容两种栈。选项 `--preview-structured=on|off`（默认 on）与 `--show-structured`；**off 时产物与 `aot` 逐字节一致**，产物内以 `// [aot-preview: structured]` / `// [aot-preview: fallback] <原因>` 标注路径选择。求值顺序仍由字节码 1:1 翻译保证（C++17 二元操作数/实参顺序 unspecified），比较结果经 `is_true`、`and`/`or` 保持短路返回操作数、动态派发不去虚拟化；性能收益约 1.3~2×，不承诺数量级飞跃。根 `CMakeLists.txt` 仅追加两处 stdlib 包部署（`:367` 以 `|` 追加包目录、`:391-396` 补一条构建树 `copy_directory`）。新增 `tests/aot_structured/`（15 项：VM / `aot` / `aot-preview` 三方 stdout+stderr+退出码逐字节比对、off 逐字节等价、闭包回退、诊断行号、static runtime+modules 组合、自举 `aot` 包 9562 行产物 8 快路径/1 回退）（2026-11-07）

- [x] **新增规范 CAPI（`PycpCApi.h/.cpp` + `PycpCapi.hpp`）**：C 兼容的 `Pycp_Result {value, code, error}` 错误模型，覆盖工厂/运算/比较/调用/属性/下标/迭代/环境/模块；所有入口统一 `try/catch`，C++ 异常不跨 `extern "C"` 外泄；固定缓冲错误描述保证正常路径零错误对象构造、零额外堆分配。新增不透明句柄 `PycpHandle` / `PycpEnvHandle`，明确「返回 Owned、入参 Borrowed」所有权；C++ 侧 `Pycp::Capi::Handle` 做 RAII 并把错误码转回对应异常。旧 27 个 `PYCP_*` 符号保留链接兼容并加异常边界保护（全仓确认无调用方）。`tests/capi/` 以纯 C（gcc -std=c11）编译链接验证。`PYCP_C_API` 导出、dist/include 自动收集新头（2026-11-16）
- [x] **对象模型热路径提速**：`Integer::FromLong` 命中扩大的小整数池 `[0,256]`（保留 `instances[0]=0` / `instances[1]=1` 索引映射，全仓兼容）；`Pycp::Add/Sub/Mul/Div` 对「双方精确 Integer」（`IsExact<Integer>` 排除 Boolean）走内联快速路径，省掉虚分派与 Float/Decimal 探测，除零检查保留。`GCFlag::TRACKED`（1u<<2）在 `GC::Track/Untrack` 维护；**`Decref` 仍保留 `g_tracked.count()`**——它是防御 GC 回收后悬垂指针的安全检查，改用对象内标志会变成 use-after-free。实测（`tests/object_model_bench/`，REPS=5 中位数）：递归 **1.32×**、整数密集 **1.08×**，其余中性；详见 `docs/performance.md`（2026-11-16）
- [x] **`aot-preview` 接入 CAPI**：产物头部注入 `abi/PycpCApi.h` / `abi/PycpCapi.hpp` 与句柄桥接；快路径二元运算、比较、逻辑取反、`LOAD_ATTR` 改走 `PycpCAPI_*`（经 C++ 包装把错误码转回异常，保留 `src/lineno` 位置补全）；注入 `pycp_call_attr(...)` 与 `PycpIterable`（range-for 适配器）观感 helper（已通过编译，完整 `GET_ATTR`+`CALL` / `FOR_ITER` 折叠留后续）。`src/stdlib/aot/` 零改动、产物 md5 不变（防火墙）；`--preview-structured=off` 因产物多两行 `#include` 不再承诺逐字节一致，改为行为一致。`tests/aot_structured/` 15/15 三方一致、20 套件全绿、自举 aot 包成功（9596 行 / 215 处 CAPI 调用）（2026-11-16）

- [x] **`aot-preview` 生成贴示例观感的 C++**：对通过收紧判据（必须含 FOR_ITER 且 opcode 全在可折叠白名单）的函数，生成 `.ignored/walk.cpp` 风格的产物：`PYCP_IMPORT(os);`、按模块名生成 variadic 窄代理 `os_view`（含 `operator->`，可写 `os->listdir(path)`）、`for (Object* f : PycpIterable(...))`、`if (Pycp::is_true(...))`、具名局部 `fpath`、自递归 `walk(fpath)`，便利函数体内无 `goto L_`。**函数 ABI 不变**：便利函数 `walk(p0)` 承载函数体，`pycp_fn_N(self,argv,argc)` 退化为参数拆包转调壳供 `BytecodeFunction` 包装（闭包/方法/super 不破）。`tests/aot_structured/walk_example.pycp` + grep 观感断言（PYCP_IMPORT、os->、for、walk(fpath)、具名局部、无 goto）；套件 16/16；全量 21 套件绿、自举成功、aot 防火墙 md5 不变（2026-11-16）

- [x] **抽出 `aot-preview` 公共支撑头，生成文件只留业务代码**：新增 `src/abi/PycpAotSupport.hpp`（header-only，随 `pycp-dist` 发布到 `build/dist/include/abi/`），集中 `PycpOwned` / `PycpFastStack<N>` / `pycp_push*` / `pycp_pop` / CAPI 句柄桥接 / `pycp_call_attr` / `PycpIterable` / `pycp_push_global` / `pycp_release_frame` / 通用 `PycpModuleView` 及 `os_view` 等常见模块别名；`src/stdlib/aot-preview/emit.pycp` 改为只输出单个 `#include "abi/PycpAotSupport.hpp"` 与按模块变化的 `PYCP_IMPORT(dep);` / `os_view os{...};`，不再重复生成公共定义；`pycp_push_global` 显式接收 `g_mod_ns` 去掉生成文件隐式依赖；生成 CMake 也校验共享头存在。示例观感（`os->listdir` / `for` / `walk(fpath)` / 具名局部 / 无 goto）保持，`src/stdlib/aot/` 零改动、off 模式继续只承诺行为一致。`tests/aot_structured/` 16/16、25 个测试脚本全绿、dist 头已部署、aot 目录 diff 为空（2026-11-16）

- [x] **重构 `aot-preview` 观感产物与模块视图**：模块 view 在 `pycp_fn_0` 一次性初始化为全局指针并加入 GC root，在 `pycp_fini_consts()` 释放；便利函数不再声明 `os_view os{...}`、`t0_iter` 或循环元素 `f`，而用 `os_view* os = g_os_view` 与 range-for 自身声明，并改用 `PYCP_IF` / `PYCP_ELSE` 宏统一真值判断。运行时新增 `PycpCompiledFunctionEx` 容器形态 ABI：观感 `pycp_fn_N(function_object, receiver, args, kwargs)` 用统一 `Extension::BindParams` 下沉绑定，完整支持位置/可选/关键字/`*args`/`**kwargs`，错误文案含被包装函数名；旧数组 ABI 与 `src/stdlib/aot/` 产物通过兼容构造函数保持不变。新增 `src/abi/stdlib/` 下 `module_view_base.hpp` 与 os/io/pycp/sstream 独立视图（继承 `Pycp::Object`，内部持有真实 Module 并走 CAPI），从 `PycpAotSupport.hpp` 删除通用 `PycpModuleView` 与别名；dist 发布到 `include/stdlib/`，生成 CMake 同步校验；`tests/aot_structured/` 18/18（新增参数绑定与条件宏夹具，三方一致且错误文案含函数名）、全部 25 个测试脚本通过、`src/stdlib/aot/` 零改动（2026-11-17）

- [x] **补全全部内置模块视图并直连 native 函数**：新增进程级 `PycpModuleNativeRegistry`（`RegisterModuleNativeFunctions` / `FindModuleNativeFunction`），十个内置 stdlib 模块在工厂内登记完整函数表，避免新增 DLL 导出符号破坏 `PYCP_EXPORT_MODULE`。`src/abi/stdlib/` 补齐 ast/bytecode/classtools/io/json/maths/moduletools/os/pycp/sstream 十个 `Object` 派生视图；每个视图完整枚举模块公开符号——函数 C++ 方法走 native 注册表，未登记时回退 CAPI，类型以可调用构造器 + `*_type()` 访问器暴露，常量/变量读真实 Module 属性。C++ 关键字符号使用 `this_` / `private_` / `public_` 成员名。`emit.pycp` 按导入输出全部对应 view 头并初始化全局指针。新增 `tests/aot_structured/module_views.pycp` 与十模块覆盖断言；`tests/aot_structured/` 20/20、全部 25 个测试脚本通过（2026-11-17）

- [x] **观感包装函数改用 ArgTable/ArgResult 并遵循脚本变量名**：`PycpExtension` 新增动态 `CompileArgs(const std::vector<ArgSpec>&)` 与非抛 `ArgTable::TryBind`；`BytecodeFunction` 按参数形态/名字缓存 ArgTable 并暴露 `has_kwargs()`，参数元信息或默认值变化即失效重建。`PycpAotSupport::NativeBindResult` 改持 `ArgResult`，生成包装函数经缓存表完成位置/可选/关键字/`*args`/`**kwargs` 绑定并用函数对象真实默认值修正结果。含 `**kwargs` 的函数输出 `// [aot-preview: kwargs]` 注释并生成 `pycp_has_kwargs` + `pycp_bind_native_args_kwargs` 专用分支。生成器按顶层 `LOAD_MODULE + STORE_VAR` 推导 import 别名，模块视图全局指针和便利函数形参直接使用脚本原名（如 `sys`、`path`），删除 `g_*_view`、`p0` 及 `path = p0` 复制。新增 `tests/aot_structured/import_alias.pycp`；`tests/aot_structured/` 22/22、全部 25 个测试脚本通过（2026-11-17）

- [x] **`aot-preview` 全面结构化与直接调用**：按函数形态分流——简单固定位置参数生成自然签名 helper（如 `walk(Pycp::Object* path)`）并让生成调用点直接写 `walk(fpath)`；含默认值/关键字-only/`*args`/`**kwargs` 的函数生成扩展式容器签名并在函数内用缓存 `ArgTable` / `ArgResult` 解析；复杂函数（闭包、类定义、`CALL_KW`、match）保留旧栈机 fallback。已知内置模块通过 view 持有的真实 `Module*` 复用，顶层 `LOAD_MODULE` 不再重复调用 `ImportModule`；用户模块仍走 `ImportModule`。清理函数尾部不可达的重复 `pycp_release_frame(env); return ...;`；观感断言新增自然直调、内置模块复用、特殊参数容器签名检查。`tests/aot_structured/` 22/22、全部 25 个测试脚本通过（2026-11-17）

- [x] **重写 `aot-preview` 为 AST 结构化生成器（C++17 观感二版）**：删除旧字节码观感分支，整包重建（package/util/sdk/plan/project + 新增 model/symbols/constants/emit）。从 `ast.parse` 直接发射 C++；函数按声明与调用点生成两态签名 `(self, argv)` / `(self, argv, kw)`，用 `Pycp::FnFlags` 显式标注 `HasSelf`/`HasKeywords`；参数统一 `CompileArgs`，默认值进模块常量池并 `GC::AddRoot`。模块/类/闭包的外部变量统一写成 `self["x"]`（`Pycp::Scope` 代理），局部变量保持 `Object*` 并由 `Pycp::OwnedScope` 托管，返回值 `scope.result(...)`。模块方法调用收敛为 `Pycp::Call(ns, "name", args...)` / `CallKw`；函数体内删除冗余 `ImportModule` 判空，release 报错不生成 `file/line`，终止语句后不追加不可达 `return`。闭包拆两函数并经 `FrameContext` 捕获，类复用 `Class`/`Instance`。运行时新增 `Scope`/`OwnedScope`/`FnFlags`/`NewFunction`/`NewClosure`、`PycpPlainFunction`、`Function` 两态入口与 `set_flags`、`Module::set_function(Function*)`。`tests/aot_structured/` 22/22 通过（2026-11-19）

中等:f-string(词法复杂度较高)
较大:Type Hints(先「解析+忽略」)。
独立/研究线:网络库(标准库工程)、原生 C++ 生成、语义化运算符。