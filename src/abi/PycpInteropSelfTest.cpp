// =====================================================================
// PycpInterop 自测（可选目标 pycp-interop-test，-DBUILD_TEST=ON 构建）
// ---------------------------------------------------------------------
// 校验 C++/pycp 互操作层的所有权正确性与「语义单点」约束：
//   1) 工厂 + Owned 生命周期：临时句柄析构后不泄漏（GC::LiveCount 回归基线）；
//   2) 句柄算术/比较/下标/调用一律经 ABI 自由函数：
//      - Compare 的身份短路（None == None 为真）；
//      - 异类型比较为假；
//      - GetItem / Call 结果正确；
//   3) ModuleRef（PYCP_IMPORT）懒加载 + 模块级对象导入 + 调用；
//   4) KwargsBuilder + call_kw 打通；
//   5) None / Boolean 等常驻池对象经 Owned 反复 Incref/Decref 不被释放。
// =====================================================================
#include <iostream>

#include "abi/PycpInterop.hpp"
#include "abi/PycpNativeExt.hpp"   // RegisterAotModule
#include "object/PycpGC.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpExtension.hpp"

// ---- 合成测试模块（经 AOT 注册表提供，无需任何 DLL / 源码钩子）----
static Pycp::Object* itst_answer(Pycp::Object*, Pycp::FixedList*, Pycp::Map*) {
	return Pycp::Integer::FromLong(42);
}

static Pycp::Object* itst_add(Pycp::Object*, Pycp::FixedList* args, Pycp::Map*) {
	Pycp::Object* a = (args != nullptr && args->size() > 0) ? args->at(0) : nullptr;
	Pycp::Object* b = (args != nullptr && args->size() > 1) ? args->at(1) : nullptr;
	if (a == nullptr || b == nullptr) throw Pycp::TypeError("itst_add() needs 2 args.");
	return Pycp::Add(a, b);
}

static Pycp::Object* itst_kw(Pycp::Object*, Pycp::FixedList* args, Pycp::Map* kwargs) {
	static const Pycp::Extension::ArgTable spec = Pycp::Extension::CompileArgs("kw", {
		Pycp::Arg::Rest("args"),
		Pycp::Arg::RestKeywords("kw"),
	});
	auto r = spec.Bind(args, kwargs);
	Pycp::FixedList* rest = static_cast<Pycp::FixedList*>(r["args"]);
	long long n = static_cast<long long>(rest != nullptr ? rest->size() : 0);
	if (kwargs != nullptr && kwargs->size() > 0) n += 1000;
	return Pycp::Integer::FromLong(n);
}

static Pycp::Module* itst_init() {
	Pycp::Module* m = Pycp::Module::New("itst");
	m->set_function("answer", &itst_answer);
	m->set_function("add", &itst_add);
	m->set_function("kw", &itst_kw, /*with_keywords=*/true);
	m->set_variable("greeting", Pycp::String::FromCString("hi"));  // set_variable 接管引用
	Pycp::GC::AddRoot(m);   // 与 AOT 生成的 PycpModule_* 一致：常驻
	return m;
}

static int failures = 0;
static void check(const char* label, bool ok) {
	std::cout << (ok ? "[PASS] " : "[FAIL] ") << label << std::endl;
	if (!ok) ++failures;
}

int main() {
	Pycp::Initialize();
	Pycp::RegisterAotModule("itst", &itst_init);

	// ---- 3) ModuleRef：PYCP_IMPORT + 对象导入 + 调用 ----
	PYCP_IMPORT(itst);
	Pycp::Owned<Pycp::Object> ans = itst_mod.call("answer", {});
	check("ModuleRef.call 取到模块级函数并返回 42",
	      Pycp::IsInstance<Pycp::Integer>(ans.get()) &&
	      static_cast<Pycp::Integer*>(ans.get())->get_value() == 42);

	Pycp::Ref<Pycp::Object> greeting = PYCP_IMPORT_OBJ(itst, greeting);
	check("对象导入（模块级变量）取到 \"hi\"",
	      Pycp::IsString(greeting.get()) && Pycp::equals(greeting, Pycp::make_string("hi")));

	// Ref 直接调用：attr + 变参实参（Owned 自动进入 Ref<Object> 形参）。
	Pycp::Owned<Pycp::Object> added = itst_mod.attr("add")(Pycp::make_integer(19),
	                                                       Pycp::make_integer(23));
	check("Ref 变参调用（19 + 23 == 42）",
	      Pycp::equals(added, Pycp::make_integer(42)));

	// ---- 2) 算术 / 比较 / 下标：一律经 ABI 自由函数 ----
	Pycp::Owned<Pycp::Object> a = Pycp::make_integer(20);
	Pycp::Owned<Pycp::Object> b = Pycp::make_integer(22);
	Pycp::Owned<Pycp::Object> sum = a + b;                        // Add
	Pycp::Owned<Pycp::Object> quo = sum / Pycp::make_integer(2);  // Div
	Pycp::Owned<Pycp::Object> pw  = Pycp::pow(Pycp::make_integer(2), Pycp::make_integer(10));
	check("句柄算术 + / pow 经 ABI 转发",
	      Pycp::equals(sum, Pycp::make_integer(42)) &&
	      Pycp::equals(quo, Pycp::make_integer(21)) &&
	      Pycp::equals(pw, Pycp::make_integer(1024)));

	Pycp::Owned<Pycp::Object> bor = Pycp::make_integer(6) | Pycp::make_integer(3);
	Pycp::Owned<Pycp::Object> bxor = Pycp::make_integer(6) ^ Pycp::make_integer(3);
	Pycp::Owned<Pycp::Object> band = Pycp::make_integer(6) & Pycp::make_integer(3);
	check("句柄位运算 | ^ & 经 ABI 转发",
	      Pycp::equals(bor, Pycp::make_integer(7)) &&
	      Pycp::equals(bxor, Pycp::make_integer(5)) &&
	      Pycp::equals(band, Pycp::make_integer(2)));
	check("一元负号经 Neg 转发",
	      Pycp::equals(-Pycp::make_integer(7), Pycp::make_integer(-7)));

	Pycp::Owned<Pycp::Object> self_handle = Pycp::make_integer(7);
	Pycp::Object* self_raw = self_handle.get();
	self_handle.reset(self_handle.get());
	check("Owned 自我 reset 不改变持有对象",
	      self_handle.get() == self_raw && Pycp::equals(self_handle, Pycp::make_integer(7)));

	// Compare 的身份短路：None == None 必须为真（直调 __equal__ 的历史 bug 点）。
	check("Compare 身份短路：None == None 为真",
	      Pycp::is_true(Pycp::none() == Pycp::none()));
	check("Compare 同值字符串相等", Pycp::is_true(Pycp::make_string("x") == Pycp::make_string("x")));
	check("Compare 异类型为假", !Pycp::is_true(Pycp::make_string("x") == Pycp::make_integer(1)));
	check("Compare 大小比较", Pycp::is_true(Pycp::make_integer(2) < Pycp::make_integer(3)) &&
	                          Pycp::is_true(Pycp::make_integer(1) != Pycp::make_integer(2)));
	check("一元取反经 Not 转发", Pycp::is_true(!Pycp::make_boolean(false)));

	Pycp::Owned<Pycp::Object> e0 = Pycp::make_integer(10);
	Pycp::Owned<Pycp::Object> e1 = Pycp::make_integer(32);
	Pycp::Owned<Pycp::Object> lst = Pycp::make_list({e0.get(), e1.get()});
	Pycp::Owned<Pycp::Object> second = lst[Pycp::make_integer(1)];   // GetItem
	check("operator[] 经 GetItem 转发", Pycp::equals(second, Pycp::make_integer(32)));
	check("contains 经 Contains 转发",
	      Pycp::contains(lst, Pycp::make_integer(32)) && !Pycp::contains(lst, Pycp::make_integer(7)));

	// ---- 4) KwargsBuilder + call_kw ----
	Pycp::KwargsBuilder kb;
	kb.set("sep", Pycp::make_string("-"));
	Pycp::Map* kw = kb.release();   // 接管 Owership
	Pycp::Owned<Pycp::Object> kwres = itst_mod.attr("kw").call_kw({}, kw);
	Pycp::Decref(kw);
	check("KwargsBuilder + call_kw 打通（0 位置实参 + 1 关键字 -> 1000）",
	      Pycp::equals(kwres, Pycp::make_integer(1000)));

	// ---- 5) 常驻池对象反复 Incref/Decref 不被释放 ----
	bool pool_ok = true;
	for (int i = 0; i < 1000; ++i) {
		Pycp::Owned<Pycp::None> n = Pycp::none();
		Pycp::Owned<Pycp::Boolean> t = Pycp::make_boolean(true);
		Pycp::Owned<Pycp::Object> pooled = Pycp::make_integer(1) == Pycp::make_integer(1);  // 池化 Integer
		if (n.get() == nullptr || t.get() == nullptr || pooled.get() == nullptr) pool_ok = false;
	}
	check("常驻池对象（None/Boolean/小整数）可安全反复 Acquire/Release", pool_ok);

	// ---- 1) 无泄漏：Owned 析构后存活对象数回归基线 ----
	const std::size_t baseline = Pycp::GC::LiveCount();
	for (int i = 0; i < 200; ++i) {
		Pycp::Owned<Pycp::Object> x = Pycp::make_integer(i);
		Pycp::Owned<Pycp::Object> y = Pycp::make_string("tmp");
		Pycp::Owned<Pycp::Object> z = x + Pycp::make_integer(1);
		Pycp::Owned<Pycp::Object> l = Pycp::make_list({x.get(), y.get(), z.get()});
		(void)l[Pycp::make_integer(0)];
	}
	const bool no_leak = (Pycp::GC::LiveCount() == baseline);
	check("Owned 生命周期无泄漏（GC::LiveCount 回归基线）", no_leak);

	std::cout << (failures == 0 ? "INTEROP OK" : "INTEROP FAIL")
	          << " failures=" << failures << std::endl;
	Pycp::Finalize();
	return failures == 0 ? 0 : 1;
}
