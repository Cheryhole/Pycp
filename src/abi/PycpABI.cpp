#include "abi/PycpABI.hpp"
#include "bytecode/PycpBytecode.hpp"   // Env::KeepNamesOfCodeObject 需读 CodeObject::free_names
#include "object/PycpClass.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpNumeric.hpp"     // is_numeric_nan（NaN 优先于身份短路）
#include "object/PycpBoolean.hpp"   // Boolean::True/False（EQ/NE 的统一结果类型）
#include "object/PycpExtension.hpp"  // Extension::Invoke（装饰器调用）
#include "abi/PycpNativeExt.hpp"
#include <algorithm>
#include <functional>
#include <map>
#include <unordered_map>
#include <mutex>
#include <utility>
#include <vector>

namespace Pycp {

Object* GetAttr(Object* obj, const std::string& name){
	if (obj == nullptr) throw AttributeError("cannot get attribute from null object.");
	// 返回 Owned：调用方负责 Decref。
	// 实例方法：新建绑定方法（self 自动绑定）。
	// 注：instance 的 type_name 为所属类名，无法用字符串与 class 区分，
	// 故用 dynamic_cast 判定（类与实例的「名称」一致，正是用户预期）。
	if (dynamic_cast<Instance*>(obj) != nullptr) {
		Instance* inst = static_cast<Instance*>(obj);
		// 字段优先；其次方法（绑定）。
		// 注：Instance::__get_attribute__ 对类方法已返回 BoundMethod（自带
		// self 绑定，见 PycpClass.cpp get_bound_method），因此这里不得再次
		// 包装——否则每次实例方法调用 self 会被注入两次，带参方法将错位。
		Object* field = inst->__get_attribute__(name);
		if (field != nullptr) {
			// __get_attribute__ 统一返回 Owned：BoundMethod 直接返回；
			// 其余 Function 包装为 BoundMethod（新对象 Incref 方法后释放原 Owned）；
			// 普通字段直接转交 Owned 引用。
			if (dynamic_cast<BoundMethod*>(field) != nullptr) {
				return field;
			}
			if (field->is_type("Function")) {
				BoundMethod* bm = New<BoundMethod>(obj, static_cast<Function*>(field));
				Decref(field);
				return bm;
			}
			return field;
		}
		// 字段不存在时，尝试方法。
		Object* bm = inst->get_bound_method(name);
		if (bm != nullptr) return bm; // 已 Owned（refcount_=1）
		throw AttributeError("instance has no attribute '" + name + "'");
	}
	// 文件对象的方法：绑定到文件对象（self 自动绑定）。
	if (obj->is_type("File")) {
		Object* v = obj->__get_attribute__(name);
		if (v == nullptr) {
			throw AttributeError("file has no attribute '" + name + "'");
		}
		if (v->is_type("Function")) {
			// 绑定方法：新建 BoundMethod（Owned）。
			return New<BoundMethod>(obj, static_cast<Function*>(v));
		}
		// 非方法属性：Borrowed 转 Owned。
		Incref(v);
		return v;
	}
	// 模块对象：命名空间里的函数（io.print/io.input 等）是普通函数、不带
	// self，调用时实参直接对应形参。故【不】包装成 BoundMethod（否则会把
	// 模块对象作为 self 插入 argv[0]，导致参数偏移/argc 多 1）。
	// 非函数属性（io.stdout/io.stdin 等 File 对象）返回行为保持不变。
	if (dynamic_cast<Pycp::Module*>(obj) != nullptr) {
		// __get_attribute__ 已统一返回 Owned（普通命名空间成员与魔术方法
		// 包装的 BoundMethod 均在此转为 Owned），故此处不再额外 Incref，
		// 否则模块魔术方法产生的 BoundMethod 会被重复引用计数导致泄漏。
		Object* v = obj->__get_attribute__(name);
		if (v == nullptr) {
			throw AttributeError("module has no attribute '" + name + "'");
		}
		return v; // 已 Owned（调用方负责 Decref）
	}
	// 类对象（Class）：取方法返回【未绑定】函数，self 须由调用方手动传入
	// （对齐 Python `Class.method` 语义）。不包装 BoundMethod，否则会把
	// Class 自身当作 self 注入，导致未实例化直接调用 `Class.method()` 时
	// 静默执行而非报"缺少参数"。类内部 self 调用靠 internal_access 放行。
	if (dynamic_cast<Pycp::Class*>(obj) != nullptr) {
		// Class::__get_attribute__() 所有路径均返回 Owned。
		return obj->__get_attribute__(name);
	}
	// 其他类型（list/map/string 等）：__get_attribute__ 统一返回 Owned。
	// 若返回的是 Function（如 list 的 length 方法），包装为绑定方法并释放
	// 原 Owned 引用，使调用时 self 自动绑定到接收者对象。
	Object* v = obj->__get_attribute__(name);
	if (v != nullptr && v->is_type("Function")) {
		BoundMethod* bm = New<BoundMethod>(obj, static_cast<Function*>(v));
		Decref(v);
		return bm;
	}
	return v;
}

void SetAttr(Object* obj, const std::string& name, Object* value){
	if (obj == nullptr) {
		if (value != nullptr) Decref(value);
		throw AttributeError("cannot set attribute on null object.");
	}
	obj->__set_attribute__(name, value);
}

Object* GetItem(Object* obj, Object* key){
	if (obj == nullptr) throw TypeError("Cannot get item from null object.");
	return obj->__get_item__(key);
}

Object* SetItem(Object* obj, Object* key, Object* value){
	if (obj == nullptr) throw TypeError("Cannot set item on null object.");
	return obj->__set_item__(key, value);
}

Object* ApplyDecorator(Object* deco, Object* target,
                       const std::string& file, int line){
	if (deco == nullptr) {
		throw TypeError(file, line, "decorator object is null");
	}
	if (!deco->is_type("Function")) {
		throw TypeError(file, line, "decorator is not callable");
	}
	Function* fn = static_cast<Function*>(deco);
	// 装饰器返回 Owned；调用方负责接管或释放。
	return Extension::Invoke(fn, nullptr, { target });
}

bool ApplyDecoratorVisibility(Object* deco,
                              const std::string& file, int line){
	OwnedObject placeholder(New<Object>("@anonymous"));
	OwnedObject result(ApplyDecorator(deco, placeholder.get(), file, line));
	if (result.get() == nullptr) {
		throw TypeError(file, line, "decorator returned null");
	}
	return result->is_private();
}

MemberFlags ApplyDecoratorMemberFlags(Object* deco,
                                      const std::string& file, int line) {
	OwnedObject placeholder(New<Object>("@anonymous"));
	OwnedObject result(ApplyDecorator(deco, placeholder.get(), file, line));
	if (result.get() == nullptr) {
		throw TypeError(file, line, "decorator returned null");
	}
	MemberFlags f;
	f.priv = result->is_private();
	f.readonly = result->is_readonly();
	return f;
}

Object* ApplyDecoratorChain(Object** decos, std::size_t count,
                            Object* target,
                            const std::string& file, int line) {
	if (count == 0 || decos == nullptr || target == nullptr) {
		throw TypeError(file, line, "decorator chain requires at least 1 decorator");
	}
	// cur 持有当前中间对象的 Owned 引用；target 的所有权仍归调用方。
	// 由内向外：decos[count-1]（最靠近目标）最先应用；OwnedObject 保证
	// 异常展开时自动释放 placeholder / 中间对象与当前 Owned 结果。
	OwnedObject cur(target);
	Incref(cur.get());
	for (std::size_t k = count; k-- > 0; ) {
		OwnedObject next(ApplyDecorator(decos[k], cur.get(), file, line));
		if (next.get() == nullptr || !next->is_type("Function")) {
			throw TypeError(file, line, "decorator must return a function.");
		}
		cur = std::move(next);
	}
	return cur.release(); // Owned，调用方接管
}

MemberFlags ApplyDecoratorMemberFlagsChain(Object** decos, std::size_t count,
                                           const std::string& file, int line) {
	if (count == 0 || decos == nullptr) {
		throw TypeError(file, line, "decorator chain requires at least 1 decorator");
	}
	// 用同一占位对象由内向外串联应用：private/readonly 等原地设置的标志
	// 在串联过程中自然累加，无需额外的标志合并逻辑。
	OwnedObject placeholder(New<Object>("@anonymous"));
	OwnedObject cur(placeholder.get());
	Incref(cur.get());
	for (std::size_t k = count; k-- > 0; ) {
		OwnedObject next(ApplyDecorator(decos[k], cur.get(), file, line));
		if (next.get() == nullptr) {
			throw TypeError(file, line, "decorator returned null");
		}
		cur = std::move(next);
	}
	MemberFlags f;
	f.priv = cur->is_private();
	f.readonly = cur->is_readonly();
	return f;
}

// globals map 指针 -> 所属 Module 注册表（供模块只读绑定覆盖检查）。
namespace {
std::mutex g_globals_module_mutex;
std::unordered_map<void*, Module*> g_globals_module;
}

void BindGlobalsModule(void* globals, Module* mod) {
	std::lock_guard<std::mutex> lock(g_globals_module_mutex);
	if (mod != nullptr) {
		g_globals_module[globals] = mod;
	} else {
		g_globals_module.erase(globals);
	}
}

Module* LookupGlobalsModule(void* globals) {
	std::lock_guard<std::mutex> lock(g_globals_module_mutex);
	auto it = g_globals_module.find(globals);
	return (it != g_globals_module.end()) ? it->second : nullptr;
}

void MarkBinding(void* globals, const std::string& name) {
	Module* owner = LookupGlobalsModule(globals);
	if (owner == nullptr || globals == nullptr) return;
	auto* ns = static_cast<std::unordered_map<std::string, Object*>*>(globals);
	auto it = ns->find(name);
	AccessAttrs attrs;
	if (it != ns->end() && it->second != nullptr) {
		attrs.priv = it->second->is_private();
		attrs.readonly = it->second->is_readonly();
	}
	owner->mark_binding(name, attrs);
}

// 精确 Integer 二元快速路径：省掉虚分派与 as_float/as_decimal 探测。
// 只对双方都是【精确 Integer】（Boolean 子类由 IsExact 排除）生效；
// 结果经 Integer::FromLong 命中池，与虚调用的 New<Integer> 语义一致。
namespace {
enum class IntOp { ADD, SUB, MUL, DIV };
inline Object* fast_int_binary(Object* lhs, Object* rhs, IntOp op, bool& handled) {
	handled = false;
	if (!IsExact<Integer>(lhs) || !IsExact<Integer>(rhs)) return nullptr;
	const int64_t a = static_cast<Integer*>(lhs)->get_value();
	const int64_t b = static_cast<Integer*>(rhs)->get_value();
	handled = true;
	int64_t r = 0;
	switch (op) {
		case IntOp::ADD:
#if defined(__GNUC__) || defined(__clang__)
			if (__builtin_add_overflow(a, b, &r)) { handled = false; return nullptr; }
			return Integer::FromLong(r);
#else
			handled = false;
			return nullptr;
#endif
		case IntOp::SUB:
#if defined(__GNUC__) || defined(__clang__)
			if (__builtin_sub_overflow(a, b, &r)) { handled = false; return nullptr; }
			return Integer::FromLong(r);
#else
			handled = false;
			return nullptr;
#endif
		case IntOp::MUL:
#if defined(__GNUC__) || defined(__clang__)
			if (__builtin_mul_overflow(a, b, &r)) { handled = false; return nullptr; }
			return Integer::FromLong(r);
#else
			handled = false;
			return nullptr;
#endif
		case IntOp::DIV:
			if (b == 0) throw ValueError("Division by zero.");
			if (a == INT64_MIN && b == -1) { handled = false; return nullptr; }
			return Integer::FromLong(a / b);
	}
	return nullptr;
}
} // namespace

Object* Add(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot add null object.");
	bool handled = false;
	if (Object* r = fast_int_binary(lhs, rhs, IntOp::ADD, handled)) return r;
	if (handled) return Integer::FromLong(0); // 结果恰为 nullptr 不可能（池/新对象非 null）
	return lhs->__addition__(rhs);
}

Object* Sub(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot subtract null object.");
	bool handled = false;
	if (Object* r = fast_int_binary(lhs, rhs, IntOp::SUB, handled)) return r;
	if (handled) return Integer::FromLong(0);
	return lhs->__subtraction__(rhs);
}

Object* Mul(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot multiply null object.");
	bool handled = false;
	if (Object* r = fast_int_binary(lhs, rhs, IntOp::MUL, handled)) return r;
	if (handled) return Integer::FromLong(0);
	return lhs->__multiplication__(rhs);
}

Object* Div(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot divide null object.");
	bool handled = false;
	if (Object* r = fast_int_binary(lhs, rhs, IntOp::DIV, handled)) return r;
	if (handled) return Integer::FromLong(0);
	return lhs->__division__(rhs);
}

Object* Pow(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot power null object.");
	return lhs->__power__(rhs);
}

Object* LShift(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot shift null object.");
	return lhs->__left_shift__(rhs);
}

Object* RShift(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot shift null object.");
	return lhs->__right_shift__(rhs);
}

Object* BitOr(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot bit-or null object.");
	return lhs->__or__(rhs);
}

Object* BitXor(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot bit-xor null object.");
	return lhs->__xor__(rhs);
}

Object* BitAnd(Object* lhs, Object* rhs){
	if (lhs == nullptr || rhs == nullptr) throw TypeError("Cannot bit-and null object.");
	return lhs->__and__(rhs);
}

namespace {

// EQ/NE 递归比较的活动对象对（EQ-003/EQ-005）：
//   - 规范化为无序对，避免 a==b 与 b==a 互相回调时漏判；
//   - 再次进入同一对象对时按「共同归纳假设相等」返回，防止循环容器/用户
//     比较方法无限递归；
//   - RAII 入栈/出栈，异常路径也能正确恢复。
struct ComparePair {
	Object* lo;
	Object* hi;
};
thread_local std::vector<ComparePair> t_active_compare_pairs;

class ActiveComparePair {
public:
	ActiveComparePair(Object* a, Object* b) : active_(false) {
		std::less<Object*> less;
		if (less(a, b)) {
			lo_ = a; hi_ = b;
		} else {
			lo_ = b; hi_ = a;
		}
		active_ = std::any_of(t_active_compare_pairs.begin(),
		                      t_active_compare_pairs.end(),
		                      [&](const ComparePair& p) {
			                      return p.lo == lo_ && p.hi == hi_;
		                      });
		if (!active_) t_active_compare_pairs.push_back({lo_, hi_});
	}
	~ActiveComparePair() {
		if (active_) return;
		for (auto it = t_active_compare_pairs.begin();
		     it != t_active_compare_pairs.end(); ++it) {
			if (it->lo == lo_ && it->hi == hi_) {
				t_active_compare_pairs.erase(it);
				break;
			}
		}
	}
	bool was_active() const { return active_; }
private:
	Object* lo_;
	Object* hi_;
	bool active_;
};

Object* cmp_bool(bool v) {
	return v ? Boolean::True() : Boolean::False();
}

bool has_eq_method(Instance* in) {
	if (in == nullptr || in->get_class() == nullptr) return false;
	return in->get_class()->find_method("__equal__") != nullptr;
}

bool has_ne_method(Instance* in) {
	if (in == nullptr || in->get_class() == nullptr) return false;
	return in->get_class()->find_method("__not_equal__") != nullptr;
}

// 按用户确认的协议调用实例比较方法，并把结果归一化为 Boolean。
// op：2 = EQ、3 = NE；owner 为拥有比较方法的实例，other 为另一操作数。
Object* invoke_instance_equality(Instance* owner, Object* other, int op) {
	const bool want_eq = (op == 2);
	if (want_eq) {
		if (has_eq_method(owner)) {
			Object* r = owner->__equal__(other);
			if (r == nullptr) throw TypeError("__equal__ returned null.");
			const bool eq = !IsFalse(r);
			Decref(r);
			return cmp_bool(eq);
		}
		// 仅定义 __not_equal__：EQ 取其反。
		Object* r = owner->__not_equal__(other);
		if (r == nullptr) throw TypeError("__not_equal__ returned null.");
		const bool ne = !IsFalse(r);
		Decref(r);
		return cmp_bool(!ne);
	}
	if (has_ne_method(owner)) {
		Object* r = owner->__not_equal__(other);
		if (r == nullptr) throw TypeError("__not_equal__ returned null.");
		const bool ne = !IsFalse(r);
		Decref(r);
		return cmp_bool(ne);
	}
	// 仅定义 __equal__：NE 取其反。
	Object* r = owner->__equal__(other);
	if (r == nullptr) throw TypeError("__equal__ returned null.");
	const bool eq = !IsFalse(r);
	Decref(r);
	return cmp_bool(!eq);
}

} // anonymous namespace

Object* Compare(Object* lhs, Object* rhs, int op){
	if (lhs == nullptr || rhs == nullptr)
		throw TypeError("Cannot compare null object.");

	// NaN 规则优先于身份短路与循环守卫（EQ-004）：NaN 与任何值都不相等，
	// 同一 NaN 对象自比较也不相等；所有有序比较返回 False。
	if (is_numeric_nan(lhs) || is_numeric_nan(rhs)) {
		if (op == 2 || op == 3) return cmp_bool(op == 3);
		return Boolean::False();
	}

	// 活动对象对守卫必须覆盖整个 Compare 调用（容器 __equal__ 在守卫之后
	// 才递归调用 Compare），因此放在函数作用域而非 EQ/NE 分支内部。
	ActiveComparePair guard(lhs, rhs);

	// 非 NaN 的身份短路（对齐 Python：同一对象恒相等，x == x 永不为假）。
	// 必须置于 comparable 判定【之前】：List/Map/Instance/None 等未被
	// comparable 覆盖的组合，否则会把「同一对象自比较」误判为不等。
	if (op == 2 || op == 3) {
		if (lhs == rhs) return cmp_bool(op == 2);
		if (guard.was_active()) return cmp_bool(op == 2);

		// 自定义比较协议（EQ-002/EQ-003）：左侧实例有比较方法时优先；
		// 左侧未定义时回退右侧，双方都未定义时走内置/默认身份语义。
		Instance* li = dynamic_cast<Instance*>(lhs);
		Instance* ri = dynamic_cast<Instance*>(rhs);
		if (li != nullptr && (has_eq_method(li) || has_ne_method(li))) {
			return invoke_instance_equality(li, rhs, op);
		}
		if (ri != nullptr && (has_eq_method(ri) || has_ne_method(ri))) {
			return invoke_instance_equality(ri, lhs, op);
		}
	}

	// 数值族（Integer/Boolean/Float/Decimal）可跨类型参与真正的值比较
	//（提升规则见各类型魔术方法）；其余组合（含 None、跨类型）与 VM
	// COMPARE_OP 语义一致：EQ → false、NE → true、其余抛 TypeError。
	const bool both_class =
		IsType(lhs, PycpTypeId::Class) && IsType(rhs, PycpTypeId::Class);
	const bool both_instance =
		IsType(lhs, PycpTypeId::Instance) && IsType(rhs, PycpTypeId::Instance);
	auto is_numeric = [](Object* o){
		return dynamic_cast<Integer*>(o) != nullptr ||
		       dynamic_cast<Float*>(o) != nullptr ||
		       dynamic_cast<Decimal*>(o) != nullptr;
	};
	const bool numeric_pair = is_numeric(lhs) && is_numeric(rhs);
	const bool same_type = (lhs->type_name() == rhs->type_name());

	// 相等 / 不等：同类型（或类/实例/数值族）统一走虚函数分派，
	// 由各类型实现值语义或身份语义；真正的不同类型按 Python 返回
	// False / True（不抛错）。
	if (op == 2 || op == 3) {
		if (same_type || both_class || both_instance || numeric_pair) {
			return (op == 2) ? lhs->__equal__(rhs) : lhs->__not_equal__(rhs);
		}
		return (op == 2) ? Boolean::False() : Boolean::True();
	}

	// 序关系：仅数值族、同类型的 String/List/FixedList/Range，以及
	// 实例（转发用户魔术方法）可比较；其余组合抛 TypeError。
	bool orderable = numeric_pair || both_instance;
	if (same_type) {
		orderable = orderable ||
			lhs->is_type("String") || lhs->is_type("List") ||
			lhs->is_type("FixedList") || lhs->is_type("Range");
	}
	if (orderable) {
		switch (op) {
			case 0: return lhs->__less_than__(rhs);
			case 1: return lhs->__less_equal__(rhs);
			case 4: return lhs->__greater_than__(rhs);
			case 5: return lhs->__greater_equal__(rhs);
			default: break;
		}
	}

	throw TypeError("cannot compare different types.");
}

Object* Contains(Object* container, Object* value){
	if (container == nullptr || value == nullptr)
		throw TypeError("Cannot test membership with null object.");
	// 协议分派：由 container 的 __contains__ 决定（内置类型覆写为高效实现；
	// Object 默认实现为「可迭代则遍历比较，否则抛 TypeError」）。
	return container->__contains__(value);
}

Object* Neg(Object* value){
	if (value == nullptr)
		throw TypeError("Cannot negate null object.");
	return value->__negation__();
}

Object* Not(Object* value){
	if (value == nullptr)
		throw TypeError("Cannot negate null object.");
	// 真值经 IsFalse（统一调 __boolean__，None/0/空为假）→ 取反为 Boolean。
	return IsFalse(value) ? Boolean::True() : Boolean::False();
}

bool IsFalse(Object* v){
	if (v == nullptr) return true;
	if (v->is_type("None")) return true;
	// 统一经 __boolean__() 取得布尔对象（等价于隐式 Boolean(v)），
	// 再按整数值判定真假（0 为假，非 0 为真）。Boolean 继承 Integer，
	// dynamic_cast 对 Boolean / Integer 均成功。
	Object* b = v->__boolean__();
	if (Integer* ib = dynamic_cast<Integer*>(b))
		return ib->get_value() == 0;
	// __boolean__ 返回非 Integer 子类时按真处理（理论上不会发生）。
	return false;
}

Object* Call(Object* callable, Object** argv, std::size_t argc){
	if (callable == nullptr) throw TypeError("Cannot call null object.");
	if (callable->is_type("Function")){
		Function* fn = static_cast<Function*>(callable);
		// 数组兼容入口：打包位置实参后转调容器形态（未绑定方法调用由该重载
		// 自行把首个实参提升为接收者）。
		return fn->invoke(nullptr, argv, argc);
	}
	if (Class* cls = dynamic_cast<Class*>(callable)) {
		// 类构造：与 CallKw 的 Class 分支一致（无关键字）。
		return cls->instantiate(argv, argc);
	}
	if (Instance* inst = dynamic_cast<Instance*>(callable)) {
		// 实例可调用：转发到类定义的 __call__（未定义时由 invoke_call 抛错）。
		const bool no_args = (argv == nullptr || argc == 0);
		Extension::OwnedArgsGuard args(
		    no_args ? Extension::EmptyArgs() : Extension::MakeArgs(argv, argc),
		    !no_args);
		return inst->invoke_call(args.get(), nullptr);
	}
	throw TypeError("Object is not callable.");
}

Object* CallKw(Object* callable, Object** argv, std::size_t argc, Map* kwargs){
	if (callable == nullptr) throw TypeError("Cannot call null object.");
	if (callable->is_type("Function")) {
		Function* fn = static_cast<Function*>(callable);
		// 数组合规入口：与 Call 同门，仅多带关键字（未绑定方法调用时
		// 仍由该重载把首个位置实参提升为接收者）。
		return fn->invoke(nullptr, argv, argc, kwargs);
	}
	if (Class* cls = dynamic_cast<Class*>(callable)) {
		// 实例构造：位置 + 关键字一并交给 instantiate（BuiltinTypeClass
		// 的构造回调同样经参数规范表消费 kwargs）。
		return cls->instantiate(argv, argc, kwargs);
	}
	if (Instance* inst = dynamic_cast<Instance*>(callable)) {
		// 实例可调用：关键字一并透传给类定义的 __call__。
		const bool no_args = (argv == nullptr || argc == 0);
		Extension::OwnedArgsGuard args(
		    no_args ? Extension::EmptyArgs() : Extension::MakeArgs(argv, argc),
		    !no_args);
		return inst->invoke_call(args.get(), kwargs);
	}
	throw TypeError("object is not callable.");
}

void RethrowWithPosition(const char* file, int lineno){
	try {
		throw;   // 重抛当前活动异常
	} catch (Exception& e) {
		// 已经带位置（例如同帧 AOT 指令自己标注过）时不覆盖，保持最内层信息。
		if (e.file.empty()) {
			if (file != nullptr) e.file = file;
			e.lineno = lineno;
		}
		throw;
	}
}

Map* NewKwargs(){
	return Map::New();
}

void KwargsSet(Map* kwargs, Object* name, Object* value){
	if (kwargs == nullptr || name == nullptr) return;
	Object* r = kwargs->__set_item__(name, value);   // 内部持有引用
	if (r != nullptr) Decref(r);
}

BC::Environment* Env::New(){
	return new BC::Environment();
}

void Env::Free(BC::Environment* env){
	delete env;
}

Object* Env::Lookup(BC::Environment* env, const std::string& name){
	if (env == nullptr) return nullptr;

	long local_idx = env->find_local(name);
	if (local_idx >= 0) return env->locals[static_cast<std::size_t>(local_idx)];

	std::shared_ptr<BC::Environment> cap = env->captured;
	while (cap) {
		long c = cap->find_local(name);
		if (c >= 0) return cap->locals[static_cast<std::size_t>(c)];
		cap = cap->captured;
	}

	if (env->globals) {
		auto it = env->globals->find(name);
		if (it != env->globals->end()) return it->second;
	}
	return nullptr;
}

void Env::Store(BC::Environment* env, const std::string& name,
                       Object* value){
	if (env == nullptr) {
		Decref(value);
		return;
	}

	long local_idx = env->find_local(name);
	if (local_idx >= 0) {
		if (env->locals[static_cast<std::size_t>(local_idx)])
			Decref(env->locals[static_cast<std::size_t>(local_idx)]);
		env->locals[static_cast<std::size_t>(local_idx)] = value;
		return;
	}

	std::shared_ptr<BC::Environment> cap = env->captured;
	while (cap) {
		long c = cap->find_local(name);
		if (c >= 0) {
			if (cap->locals[static_cast<std::size_t>(c)])
				Decref(cap->locals[static_cast<std::size_t>(c)]);
			cap->locals[static_cast<std::size_t>(c)] = value;
			return;
		}
		cap = cap->captured;
	}

	if (env->globals) {
		auto it = env->globals->find(name);
		if (it != env->globals->end()) {
			// 模块常量绑定：以绑定级属性为权威（@readonly 声明经 MARK_BINDING
			// 登记）。不再回退值级 is_readonly，避免被池化共享值（小整数等）
			// 误标只读导致无关变量重赋值被拒。
			Module* owner = LookupGlobalsModule(env->globals);
			if (owner != nullptr && owner->is_readonly_binding(name)) {
				Decref(value); // 消费待写引用（Env::Store 接管所有权）
				throw AttributeError("cannot reassign read-only binding '" +
				                     name + "'.");
			}
			if (it->second) Decref(it->second);
			it->second = value;
		} else {
			// 新名字分支：同样要查绑定级只读（此前仅「已存在」分支校验，
			// 导致宿主预先标记为只读、但尚未写入 globals 的名字——如入口
			// 模块的 __name__ —— 可以被脚本覆盖）。
			Module* owner = LookupGlobalsModule(env->globals);
			if (owner != nullptr && owner->is_readonly_binding(name)) {
				Decref(value);
				throw AttributeError("cannot reassign read-only binding '" +
				                     name + "'.");
			}
			(*env->globals)[name] = value;
		}
		return;
	}

	Decref(value);
}

void Env::KeepNamesOfCodeObject(BC::Environment* env,
                                       const BC::Module* module,
                                       std::size_t co_idx) {
	if (env == nullptr || module == nullptr) return;
	if (co_idx >= module->code_objects.size()) return;
	for (const std::string& name : module->code_objects[co_idx].free_names) {
		env->keep_names.insert(name);
	}
}

void Env::KeepNames(BC::Environment* env,
                           const char* const* names, std::size_t count) {
	if (env == nullptr || names == nullptr) return;
	for (std::size_t i = 0; i < count; ++i) {
		if (names[i] != nullptr) env->keep_names.insert(names[i]);
	}
}

void Env::ReleaseFrame(BC::Environment* env) {
	if (env == nullptr) return;
	const std::size_t n = env->locals.size();
	for (std::size_t i = 0; i < n; ++i) {
		Object* v = env->locals[i];
		if (v == nullptr) continue;
		// 被闭包捕获的槽位保留（交由 ~Environment 释放）；其余立即释放。
		const bool kept = (i < env->local_names.size()) &&
		                  (env->keep_names.count(env->local_names[i]) != 0);
		if (kept) continue;
		env->locals[i] = nullptr;
		Decref(v);
	}
}

// =============================================================
// 模块导入（类似 CPython 的 PyImport_ImportModule）
// =============================================================
// 职责边界：
//   * ImportModule() 只负责运行时动态导入（.pycp / .cpycp / 动态库）与
//     进程级模块对象缓存；不查找、不调用静态链接模块。
//   * AOT 静态模块由生成代码在编译期显式引用 PycpModule_<name>，通过
//     InitStaticModule() 直接调用初始化函数；该入口只管理缓存 / 占位 /
//     初始化状态与失败回滚，不做任何模块发现或文件系统探测。
//   * 模块初始化状态由缓存项表达：
//       缓存缺失                      -> Uninitialized（失败回滚后同样回到此状态，可重试）
//       缓存项为占位模块              -> Initializing
//       缓存项为初始化完成模块        -> Initialized
//     失败时移除缓存项并释放 RootHandle 强引用，不保留半初始化模块。
// =============================================================
namespace {

// 模块缓存：每个条目由 GC::RootHandle 独占一份强引用（Incref + AddRoot），
// 擦除或 ImportCache_Finalize 时自动 RemoveRoot + Decref，避免手工配对失衡。
class ImportCache {
public:
	Module* get(const std::string& name) const {
		auto it = entries_.find(name);
		if (it == entries_.end() || it->second.get() == nullptr) return nullptr;
		return static_cast<Module*>(it->second.get());
	}
	// RootHandle 自行 Incref + AddRoot，不消费调用方持有的引用。
	Module* put(const std::string& name, Module* mod) {
		if (mod == nullptr) return nullptr;
		auto it = entries_.find(name);
		if (it != entries_.end() && it->second.get() == mod) return mod;
		if (it != entries_.end()) entries_.erase(it);
		entries_.emplace(name, GC::RootHandle(mod));
		return mod;
	}
	void erase(const std::string& name, Module* mod) {
		auto it = entries_.find(name);
		if (it == entries_.end()) return;
		if (mod != nullptr && it->second.get() != mod) return;
		entries_.erase(it);
	}
	void clear() { entries_.clear(); }
private:
	std::map<std::string, GC::RootHandle> entries_;
};

// 单 Runtime 状态接缝：集中进程级模块缓存、AOT 模块注册表与脚本搜索目录。
// Pycp 仍是单线程 Runtime（见 docs/thread-safety.md），此结构不引入锁语义，
// 仅用 mutex 保护搜索目录字符串以兼容既有 ABI 调用模式。
struct RuntimeContext {
	// 进程级单例故意不参与静态析构：若宿主在异常路径跳过 Pycp::Finalize()，
	// 静态析构顺序可能早于 GC 表销毁；显式清理统一由 ImportCache_Finalize 完成。
	ImportCache imports;
	// AOT 静态模块的 Reset 回调（仅生命周期管理：Finalize 时复位生成模块的
	// g_self_done 等静态状态；不参与模块查找/导入发现）。
	std::map<std::string, AotModuleResetFn> aot_resets;
	std::string module_search_dir;
	std::mutex search_dir_mutex;
};

RuntimeContext& runtime_ctx() {
	static RuntimeContext* ctx = new RuntimeContext();
	return *ctx;
}

std::string module_search_dir() {
	std::lock_guard<std::mutex> lock(runtime_ctx().search_dir_mutex);
	return runtime_ctx().module_search_dir;
}

// 调用 AOT 模块初始化函数（跨模块边界保护异常）。
Module* call_aot_init(AotModuleInitFn init, const std::string& name) {
	Module* mod = nullptr;
	try {
		mod = init();
	} catch (const Pycp::Exception&) {
		throw; // 已含位置信息，直接向上传播
	} catch (const std::exception& e) {
		throw Pycp::Exception("AOT module '" + name +
		                      "' init failed: " + e.what());
	} catch (...) {
		throw Pycp::Exception("unknown exception in AOT module '" + name + "'");
	}
	if (mod == nullptr) {
		throw Pycp::ImportError("AOT module '" + name +
		                        "' init function returned null module.");
	}
	return mod;
}
} // anonymous namespace

void RegisterAotModuleReset(const std::string& name, AotModuleResetFn reset) {
	if (reset == nullptr) {
		runtime_ctx().aot_resets.erase(name);
		return;
	}
	runtime_ctx().aot_resets[name] = reset;
}

// 静态链接模块的唯一初始化入口（AOT 生成代码直接传入编译期确定的初始化
// 函数地址，不经过模块发现/搜索）。复用进程级缓存与占位发布机制：
//   - 已在缓存（含正在初始化的占位对象）直接返回，保证重复导入与循环导入
//     与 VM 语义一致；
//   - 初始化失败时按名移除缓存项（内部 guard 已移除时幂等），允许后续重试；
//   - 不查询 AOT 注册表、不做 dlsym、不探测文件系统。
Module* InitStaticModule(const std::string& name, AotModuleInitFn init) {
	if (init == nullptr) {
		throw ImportError("static module '" + name +
		                  "' has no initialization function.");
	}
	ImportCache& imports = runtime_ctx().imports;
	if (Module* cached = imports.get(name)) return cached;
	Module* placeholder = GetOrCreateImportPlaceholder(name);
	(void)placeholder;
	try {
		Module* mod = call_aot_init(init, name);
		FinalizeImportPlaceholder(name, mod);
		Module* cached = imports.get(name);
		return cached != nullptr ? cached : mod;
	} catch (...) {
		// 按名擦除（nullptr 匹配任意模块）：生成模块内部 guard 可能已先移除
		// 占位项并释放对象，不能再用可能悬空的 placeholder 指针比较。
		imports.erase(name, nullptr);
		throw;
	}
}

void SetModuleSearchDir(const std::string& dir) {
	auto& ctx = runtime_ctx();
	std::lock_guard<std::mutex> lock(ctx.search_dir_mutex);
	ctx.module_search_dir = dir;
}

// 缓存登记：RootHandle 自行 Incref + AddRoot，不消费调用方持有的引用。
// 调用方若持有新建对象（如 Module::New 的 Owned），需自行 Decref 释放该份。
static Module* cache_module_borrowed(const std::string& name, Module* mod) {
	return runtime_ctx().imports.put(name, mod);
}

Module* GetOrCreateImportPlaceholder(const std::string& name) {
	auto& imports = runtime_ctx().imports;
	if (Module* cached = imports.get(name)) return cached;
	Module* fresh = Module::New(name);  // Owned
	cache_module_borrowed(name, fresh); // 缓存独占一份 RootHandle 强引用
	Decref(fresh);                      // 释放创建时的初始 Owned 引用
	return fresh;                       // Borrowed
}

void FinalizeImportPlaceholder(const std::string& name, Module* mod) {
	if (mod == nullptr) return;
	cache_module_borrowed(name, mod);
}

void AbortImportPlaceholder(const std::string& name, Module* mod) {
	runtime_ctx().imports.erase(name, mod); // RootHandle 自动 RemoveRoot + Decref
}

void ImportCache_Finalize() {
	auto& ctx = runtime_ctx();
	ctx.imports.clear(); // 每个 RootHandle 自动 RemoveRoot + Decref
	// 复位 AOT 生成模块的静态状态（done / mod / 常量池），使其可在
	// Finalize → Initialize 后重新执行顶层；必须早于 GC::Collect 与
	// NativeExt_Finalize（由 PycpManager::Finalize 的调用顺序保证）。
	for (const auto& kv : ctx.aot_resets) {
		if (kv.second != nullptr) kv.second();
	}
}

// 解析完整点分类型路径到 Class*：从最长模块前缀开始尝试 ImportModule，
// 再沿属性链获取最终 Class 对象。
static Class* resolve_exception_class_path(const std::string& path) {
	std::vector<std::string> parts;
	std::size_t start = 0;
	while (start <= path.size()) {
		const std::size_t dot = path.find('.', start);
		if (dot == std::string::npos) {
			parts.push_back(path.substr(start));
			break;
		}
		parts.push_back(path.substr(start, dot - start));
		start = dot + 1;
	}
	if (parts.empty()) return nullptr;
	for (std::size_t split = parts.size(); split > 0; --split) {
		std::string modname = parts[0];
		for (std::size_t i = 1; i < split; ++i) modname += "." + parts[i];
		Module* mod = ImportModule(modname);
		if (mod == nullptr) continue;
		OwnedObject cur(mod);
		Incref(cur.get());
		bool ok = true;
		for (std::size_t i = split; i < parts.size(); ++i) {
			OwnedObject next(GetAttr(cur.get(), parts[i]));
			if (next.get() == nullptr) { ok = false; break; }
			cur = std::move(next);
		}
		if (ok) return dynamic_cast<Class*>(cur.get());
	}
	return nullptr;
}

// 从定义路径（VM source_path 或 AOT 模块名）提取模块名。
static std::string module_name_from_defining_path(const std::string& path) {
	if (path.empty()) return std::string();
	std::string s = path;
	const std::size_t slash = s.find_last_of("/\\");
	if (slash != std::string::npos) s = s.substr(slash + 1);
	const std::size_t dot = s.find_last_of('.');
	if (dot != std::string::npos) s = s.substr(0, dot);
	return s;
}

bool ExceptionMatchesTypePath(const Exception& e, const std::string& path) {
	if (path.empty()) return false;
	const bool dotted = path.find('.') != std::string::npos;
	if (!dotted) {
		// 单段名：按异常类型链名称匹配（含原生 C++ 异常与 pycp.exceptions 内建）。
		return ExceptionChainMatches(e.type_chain, path);
	}
	// 完整点分路径：严格按类身份与继承链匹配，解析失败绝不退回末段名。
	Class* actual = e.logical_type_class();
	if (actual == nullptr) {
		// 原生 C++ 异常（如 VM 的 Op::MATCH_ERROR 抛出的 MatchError）不带脚本侧
		// logical_type_class；VM 包装时会经 LookupExceptionClass(error_name) 关联
		// pycp.exceptions 内建类。仅在路径严格解析为 pycp.exceptions 内建类且与
		// type_chain 匹配时放行，保持 VM/AOT 一致且不退回末段名误匹配用户异常。
		if (path.compare(0, 16, "pycp.exceptions.") != 0) return false;
		try {
			Class* target = resolve_exception_class_path(path);
			if (target != nullptr &&
			    ExceptionChainMatches(e.type_chain, target->get_name())) return true;
		} catch (const Pycp::Exception&) {
			// 匹配期间的属性访问/导入异常不得遮蔽正在处理的原始异常。
		}
		return false;
	}
	for (Class* c = actual; c != nullptr; c = c->get_parent()) {
		const std::string mod = module_name_from_defining_path(c->defining_module());
		if (!mod.empty() && mod + "." + c->get_name() == path) return true;
	}
	try {
		Class* target = resolve_exception_class_path(path);
		if (target != nullptr) {
			for (Class* c = actual; c != nullptr; c = c->get_parent()) {
				if (c == target) return true;
			}
		}
	} catch (const Pycp::Exception&) {
		// 匹配期间的属性访问/导入异常不得遮蔽正在处理的原始异常。
	}
	return false;
}

// =============================================================
//  缓存 → ①cwd → ②脚本目录 → ③exe 目录/stdlib → ④子模块回退。
//
// 顺序要点（「本地优先」）：仅动态导入，不查找静态模块——缓存之后依次
// 探测 cwd、脚本目录、exe 目录/stdlib/；离用户最近的候选先探测，故本地
// 同名模块（含源码）可覆盖内置扩展；每个目录内部按「包 → .pycp → .cpycp
// → 同名动态库」尝试。
//
// 全部未命中返回 nullptr（out_source 亦为空），调用方回退到自身机制
// （如 VM::load_module 的源码 registry 路径）并抛出 ImportError。
// diagnostics 非空时，逐层记录未命中的候选，供 ImportError 展示。
// 静态链接模块不参与此查找（见 InitStaticModule）。
// =============================================================
Module* ImportModule(const std::string& name, BC::Module** out_source,
                     std::string* diagnostics, bool* out_source_is_package) {
	if (out_source != nullptr) *out_source = nullptr;
	if (diagnostics != nullptr) diagnostics->clear();
	if (out_source_is_package != nullptr) *out_source_is_package = false;

	// 进程级缓存（跨 VM 实例、跨 AOT 调用共享，进程内模块名唯一）。
	if (Module* cached = runtime_ctx().imports.get(name)) return cached;

	// 命中并缓存模块对象：RootHandle 持有缓存强引用，不改变调用方引用数。
	auto cached = [&](Module* mod) -> Module* {
		return cache_module_borrowed(name, mod);
	};
	// 命中 .pycp 源码（已编译、尚未执行顶层）：交由 VM 执行。
	auto source_hit = [&]() {
		return out_source != nullptr && *out_source != nullptr;
	};

	// 目录探测结果：kMiss 未命中、kSource 命中源码（*out_source 已填充）、
	// kNative 命中原生动态库（*out 为已缓存的 Module*）。
	enum class Probe { kMiss, kSource, kNative };

	// 在单个候选目录内按「包目录 → .pycp → .cpycp → 同名动态库」探测；
	// 未命中时把该层记入 diagnostics，便于 ImportError 直接列出全部候选。
	auto probe_dir = [&](const std::string& dir, const char* label,
	                     Module** out) -> Probe {
		bool is_pkg = false;
		Module* r = LoadNativeModuleFrom(dir, name, out_source, &is_pkg);
		if (r != nullptr) {
			*out = cached(r);
			return Probe::kNative;
		}
		if (source_hit()) {
			if (out_source_is_package != nullptr) *out_source_is_package = is_pkg;
			return Probe::kSource;
		}
		if (diagnostics != nullptr) {
			const std::string shown = dir.empty() ? std::string("./") : dir;
			const std::string sep =
			    (!shown.empty() && shown.back() != '/' && shown.back() != '\\')
			        ? "/" : "";
			*diagnostics += "\n  - " + std::string(label) + ": " +
			                shown + sep + name + Pycp::EXT_PYCP + " or " +
			                shown + sep + name + Pycp::EXT_CPYCP +
			                " or same-named shared library: not found";
		}
		return Probe::kMiss;
	};

	// 动态导入仅探测文件系统（包 / .pycp / .cpycp / 动态库）；静态链接模块
	// 由 AOT 生成代码直接调用其初始化函数，不在此查找。

	// ---- ① 当前工作目录 ----
	Module* hit = nullptr;
	if (probe_dir(std::string(), "current working directory", &hit) != Probe::kMiss) {
		return hit; // kSource 时为 nullptr（源码交由 VM 执行）
	}

	// ---- ② 脚本所在目录（为 "." 时与 cwd 重合，已在上一步覆盖）----
	const std::string script_dir = module_search_dir();
	if (!script_dir.empty() && script_dir != ".") {
		if (probe_dir(script_dir, "script directory", &hit) != Probe::kMiss) {
			return hit;
		}
	}

	// ---- ③ 可执行文件所在目录的 stdlib/ ----
	const std::string& stdlib_dir = GetStdlibDir();
	if (!stdlib_dir.empty()) {
		if (probe_dir(stdlib_dir, "exe directory stdlib/", &hit) != Probe::kMiss) {
			return hit;
		}
	}

	// ---- ④ 子模块回退：`a.b` → 先导入父模块 `a`，再取其同名成员 ----
	// 原生扩展可把子模块作为成员挂进自身命名空间（如 pycp.exceptions），
	// 这类名字在文件系统中不作为独立文件存在。此处刻意放在全部既有探测
	// 之后，保证源码包（pkg.sub）与动态库的优先级不变。
	// 约束：成员必须确实是模块对象，否则按「未找到」交回调用方报 ImportError。
	{
		const std::size_t dot = name.find_last_of('.');
		if (dot != std::string::npos && dot > 0 && dot + 1 < name.size()) {
			const std::string parent_name = name.substr(0, dot);
			const std::string leaf = name.substr(dot + 1);
			Module* parent = ImportModule(parent_name, nullptr, nullptr, nullptr);
			if (parent != nullptr) {
				Object* child = parent->TryGetAttr(leaf); // Borrowed
				// Module 的 type_name 是模块名（如 "pycp.exceptions"），不能用
				// is_type("Module") 判型，须用精确 type_id。
				if (child != nullptr &&
				    child->type_id() == PycpTypeId::Module) {
					return cache_module_borrowed(name, static_cast<Module*>(child));
				}
				if (diagnostics != nullptr) {
					*diagnostics += "\n  - submodule: module '" + parent_name +
					                "' has no module member '" + leaf + "'";
				}
			}
		}
	}

	// 全部未命中：交回调用方处理（如解释器 registry）。
	return nullptr;
}

} // namespace Pycp

// =============================================================
// C 语言 ABI 转发（保留 PYCP 前缀，extern "C"）
//   历史符号（27 个，全仓无调用方）保留兼容。
//   C++ 异常不得跨 extern "C" 外泄：以下转发现有 try/catch 包裹，
//   失败时返回 nullptr（void 入口静默忽略），规范调用方请用 PycpCApi.h
//   的 Pycp_Result 版本（PycpCAPI_*），可获得错误码与描述。
// =============================================================

#ifdef __cplusplus
extern "C" {
#endif

// 旧符号统一经「不抛异常」包装：失败返回 nullptr / 0。
// 规范调用方请改用 PycpCApi.h 的 Pycp_Result 版本。
#define PYCP_LEGACY_GUARD(body, fail) \
	try { body; } catch (...) { return fail; }
#define PYCP_LEGACY_GUARD_VOID(body) \
	try { body; } catch (...) {}

PYCP_C_API void* PYCP_Integer_FromLong_void(long long value){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Integer::FromLong(value)), nullptr);
}
PYCP_C_API void* PYCP_String_FromCString_void(const char* value){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::String::FromCString(value)), nullptr);
}
PYCP_C_API void* PYCP_Add(void* lhs, void* rhs){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Add(static_cast<Pycp::Object*>(lhs), static_cast<Pycp::Object*>(rhs))), nullptr);
}
PYCP_C_API void* PYCP_Sub(void* lhs, void* rhs){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Sub(static_cast<Pycp::Object*>(lhs), static_cast<Pycp::Object*>(rhs))), nullptr);
}
PYCP_C_API void* PYCP_Mul(void* lhs, void* rhs){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Mul(static_cast<Pycp::Object*>(lhs), static_cast<Pycp::Object*>(rhs))), nullptr);
}
PYCP_C_API void* PYCP_Div(void* lhs, void* rhs){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Div(static_cast<Pycp::Object*>(lhs), static_cast<Pycp::Object*>(rhs))), nullptr);
}
PYCP_C_API void* PYCP_Pow(void* lhs, void* rhs){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Pow(static_cast<Pycp::Object*>(lhs), static_cast<Pycp::Object*>(rhs))), nullptr);
}
PYCP_C_API void* PYCP_Compare(void* lhs, void* rhs, int op){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Compare(static_cast<Pycp::Object*>(lhs), static_cast<Pycp::Object*>(rhs), op)), nullptr);
}
PYCP_C_API void* PYCP_Contains(void* container, void* value){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Contains(static_cast<Pycp::Object*>(container), static_cast<Pycp::Object*>(value))), nullptr);
}
PYCP_C_API void* PYCP_Not(void* value){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Not(static_cast<Pycp::Object*>(value))), nullptr);
}
PYCP_C_API int PYCP_IsFalse(void* v){
	PYCP_LEGACY_GUARD(return Pycp::IsFalse(static_cast<Pycp::Object*>(v)) ? 1 : 0, 1);
}
PYCP_C_API void* PYCP_Call(void* callable, void** argv, std::size_t argc){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Call(static_cast<Pycp::Object*>(callable), reinterpret_cast<Pycp::Object**>(argv), argc)), nullptr);
}
PYCP_C_API void* PYCP_Class_New_void(const char* name){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Class::New(std::string(name))), nullptr);
}
PYCP_C_API void* PYCP_Instance_New_void(void* cls){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::Instance::New(static_cast<Pycp::Class*>(cls))), nullptr);
}
PYCP_C_API void PYCP_Class_AddMethod(void* cls, const char* name, void* fn){
	PYCP_LEGACY_GUARD_VOID(Pycp::Class::AddMethod(static_cast<Pycp::Class*>(cls), std::string(name),
	                       static_cast<Pycp::Object*>(fn)););
}
PYCP_C_API void* PYCP_GetAttr(void* obj, const char* name){
	PYCP_LEGACY_GUARD(return static_cast<void*>(Pycp::GetAttr(static_cast<Pycp::Object*>(obj), std::string(name))), nullptr);
}
PYCP_C_API void PYCP_SetAttr(void* obj, const char* name, void* value){
	PYCP_LEGACY_GUARD_VOID(Pycp::SetAttr(static_cast<Pycp::Object*>(obj), std::string(name),
	              static_cast<Pycp::Object*>(value)););
}
PYCP_C_API void PYCP_Incref(void* obj) noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::Incref(static_cast<Pycp::Object*>(obj)););
}
PYCP_C_API void PYCP_Decref(void* obj) noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::Decref(static_cast<Pycp::Object*>(obj)););
}
PYCP_C_API void PYCP_GC_Track(void* obj) noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::GC::Track(static_cast<Pycp::Object*>(obj)););
}
PYCP_C_API void PYCP_GC_Untrack(void* obj) noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::GC::Untrack(static_cast<Pycp::Object*>(obj)););
}
PYCP_C_API void PYCP_GC_AddRoot(void* obj) noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::GC::AddRoot(static_cast<Pycp::Object*>(obj)););
}
PYCP_C_API void PYCP_GC_RemoveRoot(void* obj) noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::GC::RemoveRoot(static_cast<Pycp::Object*>(obj)););
}
PYCP_C_API void PYCP_GC_Collect() noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::GC::Collect(););
}
PYCP_C_API std::size_t PYCP_GC_LiveCount() noexcept {
	PYCP_LEGACY_GUARD(return Pycp::GC::LiveCount();, 0);
}
PYCP_C_API void PYCP_Initialize() noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::Initialize(););
}
PYCP_C_API void PYCP_Finalize() noexcept {
	PYCP_LEGACY_GUARD_VOID(Pycp::Finalize(););
}

#ifdef __cplusplus
}
#endif