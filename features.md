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
	`
- [ ] 实现 `[ from a to b (by c)]` （类似 range，但左右包含）
	语法糖，实际为 `
	l = []
	repeat from a to b by c as i{
		l.append(i)
	}
	`
- 支持 Type Hints
- [ ] 弱重载（按参数类型分派的同名函数/方法）—— 拟用 `functools.override` 风格装饰器
	目标：同名函数/方法可有多个「按参数类型」的实现；调用时按实参运行时类型（含子类）自动选中，用户无需在函数体内手写类型判断。
	示例（拟）：
		import pycp
		import functools

		@functools.override
		func f(x, y) { ... }              // 兜底 / 默认实现

		@f.bind(pycp.Integer, None)
		func f_int_n(x, y) { ... }

		@f.register(pycp.String, pycp.String)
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

中等:f-string(词法复杂度较高);a of b(需接受新关键字)。
较大:Type Hints(先「解析+忽略」)。
独立/研究线:网络库(标准库工程)、原生 C++ 生成、语义化运算符。