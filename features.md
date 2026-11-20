# Features / Ideas

个人想法与待办列表。自由记录，无需格式。

## Todo

- [ ] 实现 Pythonic 的 f-string 功能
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
- 对 `of` 关键字添加更多应用（更加语义化）
- 为不需要返回值的场景做优化，提供无返回值的函数

## Done

中等:f-string(词法复杂度较高)
较大:Type Hints(先「解析+忽略」)。
独立/研究线:网络库(标准库工程)、原生 C++ 生成、语义化运算符。