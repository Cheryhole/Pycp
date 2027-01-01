#ifndef PYCP_INTEROP_HPP
#define PYCP_INTEROP_HPP

// =============================================================
// PycpInterop —— C++ 与 pycp 脚本的互操作层（增量，纯转发）
// -------------------------------------------------------------
// 目标：抹平「C++ 侧写运行时对象」与「pycp 脚本侧运行时体验」之间的摩擦，
// 让扩展作者与 AOT 生成代码用同一套写法操作运行时对象。
//
// 设计约束（不可违背，违背即语义漂移）：
//   1) 语义单点：本层【不】实现任何比较 / 运算 / 调用策略，一律转发 PycpABI
//      的自由函数（Add/Sub/Mul/Div/Pow/LShift/RShift/Compare/Contains/Not/
//      GetItem/SetItem/Call/CallKw）。禁止直调 Object 的魔术方法——
//      Compare 的身份短路、数值提升、None/Class/Instance 特例只在 ABI 一处
//      维护（历史 bug：直调 __equal__ 曾致 `None == None` 为假）。
//   2) 不改 Object：不往基类加运算符。全仓（VM / AOT / 扩展）一律传裸
//      Object*，成员运算符对指针不生效（收益为零）；且 operator== 会与
//      `ptr == nullptr` 惯用法冲突、operator bool 会改变 `if (obj)` 语义。
//      运算符只定义在句柄 Owned / Ref 上。
//   3) 不新造绑定 / 闭包机制：参数绑定仍由 Function::invoke 的 BindParams
//      内核完成；闭包仍用 BytecodeFunction + Environment。
//   4) 池化对象安全：None::instance / Boolean::True/False / Compare 返回的
//      小整数 0/1 均为 PERMANENT + GC root；Incref/Decref 平衡且 Decref 只会
//      把引用计数复位为 1、不会释放（见 PycpGC.cpp 的 Decref）。
//   5) 模块对象由 GC 常驻（ImportModule 返回 Borrowed），故 ModuleRef 可安全
//      缓存 Module*，无需持有引用。
//
// 所有权契约：
//   - Owned<T> 持有一次引用计数，不持有 GC Root；跨 GC 长期缓存时必须显式
//     使用 RootHandle 或由模块/作用域持有。
//   - Ref<T> 是非拥有借用视图，不延长生命周期；对象被释放后不得继续使用。
//   - release() 转移的是引用计数所有权，不涉及 Root 所有权；get() 仅用于
//     ABI 调用或低层适配。
//   - 析构函数不抛异常，也不调用任何可能抛异常的 ABI 包装。
// =============================================================

#include "object/PycpObject.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpString.hpp"
#include "object/PycpList.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpClass.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpException.hpp"
#include "object/PycpExtension.hpp"
#include "abi/PycpABI.hpp"

#include <cstddef>
#include <initializer_list>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace Pycp {

// 前向声明：interop_detail::as_object_ptr 需在句柄类定义前可见（见下方声明）。
template <typename T> class Ref;
template <typename T> class Owned;

namespace interop_detail {
// 从「裸指针 / Ref / Owned」统一取出 Object*，供句柄的变参调用使用。
// 此处仅声明；定义置于两个句柄类之后（模板定义可后置，实例化发生在
// 用户代码包含完本头文件之后）。
template <typename T> Object* as_object_ptr(const Ref<T>& r);
template <typename T> Object* as_object_ptr(const Owned<T>& o);
inline Object* as_object_ptr(Object* p) { return p; }
} // namespace interop_detail

// =============================================================
// Ref<T>：只读借用视图（Borrowed）
//   - 不拥有对象、禁止释放、可自由拷贝；
//   - 指针构造为非 explicit，便于 Object* / Owned<T> 直接进入运算符实参。
// =============================================================
template <typename T = Object>
class Ref {
	static_assert(std::is_base_of<Object, T>::value,
	              "Ref<T> requires T derived from Pycp::Object");
public:
	Ref() noexcept : p_(nullptr) {}
	Ref(std::nullptr_t) noexcept : p_(nullptr) {}
	Ref(T* p) noexcept : p_(p) {}

	T*       get() const noexcept { return p_; }
	T*       operator->() const noexcept { return p_; }
	T&       operator*() const noexcept { return *p_; }
	explicit operator bool() const noexcept { return p_ != nullptr; }

	// 调用 Borrowed 可调用对象（转发 Pycp::Call）。实参可为 Object* / Ref / Owned，
	// 便于 `mod.attr("f")(a, b)` 一步完成取属性与调用。
	// 仅声明：返回类型 Owned<Object> 需完整定义，故定义置于 Owned 之后。
	template <typename... A>
	Owned<Object> operator()(A... args) const;

	// 与 nullptr 的比较保持 C++ 惯用法（指针空判定），不参与 pycp 相等语义。
	bool operator==(std::nullptr_t) const noexcept { return p_ == nullptr; }
	bool operator!=(std::nullptr_t) const noexcept { return p_ != nullptr; }

	// 带关键字实参的调用（kwargs 为 Borrowed，见 KwargsBuilder）。
	// 仅声明：返回类型 Owned<Object> 需完整定义，定义置于 Owned 之后。
	Owned<Object> call_kw(std::initializer_list<Object*> args, Map* kwargs) const;

private:
	T* p_;
};

// =============================================================
// Owned<T>：独占所有权句柄（Owned）
//   - 析构 Decref；拷贝 Incref（显式语义）；移动零成本；
//   - 隐式转换为 Ref<U>，使其可进入任何 Borrowed 形参。
// =============================================================
template <typename T = Object>
class Owned {
	static_assert(std::is_base_of<Object, T>::value,
	              "Owned<T> requires T derived from Pycp::Object");
public:
	Owned() noexcept : p_(nullptr) {}
	Owned(std::nullptr_t) noexcept : p_(nullptr) {}
	explicit Owned(T* p) noexcept : p_(p) {}

	Owned(Owned&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
	Owned& operator=(Owned&& o) noexcept {
		if (this != &o) {
			if (p_) Decref(p_);
			p_ = o.p_;
			o.p_ = nullptr;
		}
		return *this;
	}
	Owned(const Owned& o) : p_(o.p_) { if (p_) Incref(p_); }
	Owned& operator=(const Owned& o) {
		if (this != &o) {
			T* np = o.p_;
			if (np) Incref(np);
			if (p_) Decref(p_);
			p_ = np;
		}
		return *this;
	}
	// 向上转换：Owned<Derived> -> Owned<Base>（如 Owned<Integer> -> Owned<Object>）。
	// 反向（向下）转换被 disable，避免不安全的隐式下行。
	// 右值走移动版本（零成本）；左值走拷贝版本（Incref）。
	template <typename U,
	          typename = std::enable_if_t<std::is_base_of<T, U>::value>>
	Owned(const Owned<U>& o) : p_(o.get()) { if (p_) Incref(p_); }
	template <typename U,
	          typename = std::enable_if_t<std::is_base_of<T, U>::value>>
	Owned(Owned<U>&& o) noexcept : p_(o.release()) {}
	~Owned() { if (p_) Decref(p_); }

	T*       get() const noexcept { return p_; }
	T*       operator->() const noexcept { return p_; }
	T&       operator*() const noexcept { return *p_; }
	explicit operator bool() const noexcept { return p_ != nullptr; }
	T*       release() noexcept { T* p = p_; p_ = nullptr; return p; }
	void     reset(T* p = nullptr) noexcept {
		if (p == p_) return; // 自我重置不能先 Decref 再接管同一指针
		if (p_) Decref(p_);
		p_ = p;
	}
	// 从 Borrowed 指针建立新的 Owned 引用。
	static Owned retain(T* p) noexcept {
		if (p != nullptr) Incref(p);
		return Owned(p);
	}

	// 借用视图（不增引用）：Owned<Integer> 可进入 Ref<Object> 形参。
	template <typename U>
	operator Ref<U>() const noexcept { return Ref<U>(p_); }

	// ---- 算术 / 位运算 / 位移：转发 ABI 自由函数 ----
	// `^` 是 Pycp 位异或；幂运算使用自由函数 Pycp::pow(a, b)。
	Owned<Object> operator+(const Ref<Object>& r) const {
		return Owned<Object>(Add(p_, r.get()));
	}
	Owned<Object> operator-(const Ref<Object>& r) const {
		return Owned<Object>(Sub(p_, r.get()));
	}
	Owned<Object> operator*(const Ref<Object>& r) const {
		return Owned<Object>(Mul(p_, r.get()));
	}
	Owned<Object> operator/(const Ref<Object>& r) const {
		return Owned<Object>(Div(p_, r.get()));
	}
	Owned<Object> operator|(const Ref<Object>& r) const {
		return Owned<Object>(BitOr(p_, r.get()));
	}
	Owned<Object> operator^(const Ref<Object>& r) const {
		return Owned<Object>(BitXor(p_, r.get()));
	}
	Owned<Object> operator&(const Ref<Object>& r) const {
		return Owned<Object>(BitAnd(p_, r.get()));
	}
	Owned<Object> operator<<(const Ref<Object>& r) const {
		return Owned<Object>(LShift(p_, r.get()));
	}
	Owned<Object> operator>>(const Ref<Object>& r) const {
		return Owned<Object>(RShift(p_, r.get()));
	}

	// ---- 下标：转发 GetItem ----
	Owned<Object> operator[](const Ref<Object>& key) const {
		return Owned<Object>(GetItem(p_, key.get()));
	}

	// ---- 调用：转发 Call / CallKw（变参，实参可为 Object* / Ref / Owned）----
	template <typename... A>
	Owned<Object> operator()(A... args) const {
		constexpr std::size_t argc = sizeof...(A);
		// 下标留 1 个槽，避免 argc == 0 时零长数组（MSVC 不允许）。
		Object* argv[argc > 0 ? argc : 1] = {interop_detail::as_object_ptr(args)...};
		return Owned<Object>(Call(p_, argv, argc));
	}
	// 带关键字实参的调用（kwargs 为 Borrowed，见 KwargsBuilder）。
	Owned<Object> call_kw(std::initializer_list<Object*> args, Map* kwargs) const {
		const std::size_t argc = args.size();
		if (argc == 0) return Owned<Object>(CallKw(p_, nullptr, 0, kwargs));
		std::vector<Object*> argv(args.begin(), args.end());
		return Owned<Object>(CallKw(p_, argv.data(), argc, kwargs));
	}

	// ---- 比较：返回 pycp Boolean 对象，与脚本语义一致 ----
	// 因此 `if (a == b)` 不成立（刻意）：请用 Pycp::equals(a, b) 取 bool，
	// 或 Pycp::is_true(a == b)。这样避免把 pycp 相等语义与 C++ bool 混淆。
	Owned<Object> operator==(const Ref<Object>& r) const {
		return Owned<Object>(Compare(p_, r.get(), 2));
	}
	Owned<Object> operator!=(const Ref<Object>& r) const {
		return Owned<Object>(Compare(p_, r.get(), 3));
	}
	Owned<Object> operator<(const Ref<Object>& r) const {
		return Owned<Object>(Compare(p_, r.get(), 0));
	}
	Owned<Object> operator<=(const Ref<Object>& r) const {
		return Owned<Object>(Compare(p_, r.get(), 1));
	}
	Owned<Object> operator>(const Ref<Object>& r) const {
		return Owned<Object>(Compare(p_, r.get(), 4));
	}
	Owned<Object> operator>=(const Ref<Object>& r) const {
		return Owned<Object>(Compare(p_, r.get(), 5));
	}
	// nullptr 比较保持 C++ 惯用法（精确匹配优先于 Ref 的用户定义转换）。
	bool operator==(std::nullptr_t) const noexcept { return p_ == nullptr; }
	bool operator!=(std::nullptr_t) const noexcept { return p_ != nullptr; }

	// ---- 一元运算：仅转发现有 ABI ----
	// `!` 对应 Pycp `not` / `!`；`-` 对应 Pycp 一元负号 `__negation__`。
	// 当前 ABI 无 `%`、一元 `+`、`~`、`floor_div` 入口，本层不伪造语义。
	Owned<Object> operator!() const { return Owned<Object>(Not(p_)); }
	Owned<Object> operator-() const { return Owned<Object>(Neg(p_)); }

private:
	T* p_;
};

// =============================================================
// Ref<T>::operator() 的类外定义（返回类型 Owned<Object> 需完整类型）
// =============================================================
template <typename T>
template <typename... A>
Owned<Object> Ref<T>::operator()(A... args) const {
	constexpr std::size_t argc = sizeof...(A);
	// 下标留 1 个槽，避免 argc == 0 时零长数组（MSVC 不允许）。
	Object* argv[argc > 0 ? argc : 1] = {interop_detail::as_object_ptr(args)...};
	return Owned<Object>(Call(p_, argv, argc));
}

// Ref<T>::call_kw 的类外定义（返回类型 Owned<Object> 需完整类型）。
template <typename T>
Owned<Object> Ref<T>::call_kw(std::initializer_list<Object*> args, Map* kwargs) const {
	const std::size_t argc = args.size();
	if (argc == 0) return Owned<Object>(CallKw(p_, nullptr, 0, kwargs));
	std::vector<Object*> argv(args.begin(), args.end());
	return Owned<Object>(CallKw(p_, argv.data(), argc, kwargs));
}

// as_object_ptr 的定义（前向声明见文件头部）。
namespace interop_detail {
template <typename T>
inline Object* as_object_ptr(const Ref<T>& r) { return r.get(); }
template <typename T>
inline Object* as_object_ptr(const Owned<T>& o) { return o.get(); }
} // namespace interop_detail

// =============================================================
// 自由辅助：把句柄运算结果收敛为 C++ bool / Owned
// =============================================================

// 真值判定（统一经 ABI IsFalse，与 VM 一致）。
inline bool is_true(const Ref<Object>& v) { return !IsFalse(v.get()); }

// pycp 相等判定（经 ABI Compare，含身份短路与 None 特例）。
inline bool equals(const Ref<Object>& a, const Ref<Object>& b) {
	return !IsFalse(Compare(a.get(), b.get(), 2));
}

// 对象身份比较（不调用 Pycp 相等语义）。
inline bool is_same(const Ref<Object>& a, const Ref<Object>& b) noexcept {
	return a.get() == b.get();
}

// 成员测试（`x in obj`）。
inline bool contains(const Ref<Object>& container, const Ref<Object>& value) {
	return !IsFalse(Contains(container.get(), value.get()));
}

inline Owned<Object> pow(const Ref<Object>& a, const Ref<Object>& b) {
	return Owned<Object>(Pow(a.get(), b.get()));
}

// 属性 / 下标命名接口：与运算符共用 ABI，不重新实现语义。
inline Owned<Object> getattr(const Ref<Object>& obj, const char* name) {
	return Owned<Object>(GetAttr(obj.get(), name));
}
inline void setattr(const Ref<Object>& obj, const char* name, const Ref<Object>& value) {
	SetAttr(obj.get(), name, value.get());
}
inline Owned<Object> getitem(const Ref<Object>& obj, const Ref<Object>& key) {
	return Owned<Object>(GetItem(obj.get(), key.get()));
}
inline void setitem(const Ref<Object>& obj, const Ref<Object>& key, const Ref<Object>& value) {
	Object* result = SetItem(obj.get(), key.get(), value.get());
	if (result != nullptr) Decref(result); // ABI 返回 Owned（None 常驻，Decref 安全）
}

// =============================================================
// 工厂：与 VM / 扩展作者现有写法同形，返回 Owned
// =============================================================
inline Owned<Integer> make_integer(long long v) {
	return Owned<Integer>(static_cast<Integer*>(Integer::FromLong(static_cast<int64_t>(v))));
}
inline Owned<String> make_string(const char* s) {
	return Owned<String>(static_cast<String*>(String::FromCString(s)));
}
inline Owned<String> make_string(const std::string& s) {
	return Owned<String>(static_cast<String*>(String::FromString(s)));
}
inline Owned<Float> make_float(double d) {
	return Owned<Float>(static_cast<Float*>(Float::FromDouble(d)));
}
inline Owned<Decimal> make_decimal(const char* s) {
	return Owned<Decimal>(static_cast<Decimal*>(Decimal::FromString(s)));
}
inline Owned<Boolean> make_boolean(bool b) {
	return Owned<Boolean>(b ? Boolean::True() : Boolean::False());
}
// None 为常驻单例：Owned 析构只会把引用计数复位，不会释放。
inline Owned<None> none() { return Owned<None>(None::instance); }
inline Owned<List> make_list() { return Owned<List>(List::New()); }
inline Owned<List> make_list(std::initializer_list<Object*> items) {
	Owned<List> l = Owned<List>(List::New());
	for (Object* it : items) l->append(it);   // List::append 接管所有权（内部 Incref）
	return l;
}
inline Owned<Map>  make_map() { return Owned<Map>(Map::New()); }

// =============================================================
// KwargsBuilder：关键字实参构造器（Owned 容器，析构释放）
//   KwargsSet 内部持有引用，调用方保留自身引用并负责释放，故这里
//   对 name / value 均构造临时 Owned 并在 set 后自动释放。
// =============================================================
class KwargsBuilder {
public:
	KwargsBuilder() : m_(NewKwargs()) {}
	~KwargsBuilder() { if (m_) Decref(m_); }
	KwargsBuilder(const KwargsBuilder&) = delete;
	KwargsBuilder& operator=(const KwargsBuilder&) = delete;

	KwargsBuilder& set(const char* name, const Ref<Object>& value) {
		Owned<String> key = make_string(name);
		KwargsSet(m_, key.get(), value.get());   // 内部持有引用
		return *this;                            // key / value 由 Owned 释放
	}
	Map*       get() const noexcept { return m_; }
	Map*       release() noexcept { Map* m = m_; m_ = nullptr; return m; }
private:
	Map* m_;
};

// =============================================================
// ModuleRef：模块代理（第一层，动态解析 + 缓存）
//   - 懒加载：首次 resolve() 经 ImportModule 定位模块（Borrowed，GC 常驻）；
//   - attr()   取模块级对象（Borrowed；未找到抛 AttributeError）；
//   - call()   取模块级函数并调用（Owned 返回）；
//   - 线程安全性与运行时的进程级状态一致：非线程安全，勿跨线程共享实例。
// =============================================================
class PYCP_API ModuleRef {
public:
	explicit ModuleRef(const char* name);

	const std::string& name() const noexcept { return name_; }

	// 懒加载并缓存；失败抛 ImportError（附各层候选目录诊断）。
	Module* resolve();

	// 取模块级对象（变量 / 常量 / 类型 / 函数）。
	Ref<Object> attr(const char* name);

	// 调用模块级函数：attr + Pycp::Call / CallKw。
	Owned<Object> call(const char* name, std::initializer_list<Object*> args,
	                   Map* kwargs = nullptr);

	// 仅清空本代理的本地缓存，不影响进程级 ImportModule 缓存，也不实现热替换。
	// 需要真正失效/重载模块时，应由 Runtime 级 API 处理缓存与对象生命周期。
	void clear_local_cache() noexcept { mod_ = nullptr; }

private:
	std::string name_;
	Module*     mod_ = nullptr;   // Borrowed（模块由 GC 常驻）
};

// =============================================================
// StaticExtRef<InitFn>：静态链入内置扩展的链接期句柄（第二层）
//   InitFn 形如 &PycpModule_os（extern "C" Pycp::Module* PycpModule_os()）。
// 与 ModuleRef 的差别：不经 ImportModule 的四层查找，链接期直接解析，
// 省掉目录探测 + 注册表哈希。仅当该扩展被【静态链入】
// （libPycpExt_<name>.a 编入本程序）时可用；DLL 形态下此符号不在本进程
// 链接接口内，必须改用 ModuleRef（运行期 dlopen）。
// =============================================================
template <Module* (*InitFn)()>
class StaticExtRef {
public:
	// name 非空时经 InitStaticModule 复用进程级缓存/占位/失败回滚；
	// 为空保留旧的直接调用行为。
	explicit StaticExtRef(const char* name = nullptr) : name_(name) {}
	Module* resolve() {   // 懒执行模块顶层；返回 Borrowed
		if (name_ != nullptr) return InitStaticModule(name_, InitFn);
		return InitFn();
	}
	Ref<Object> attr(const char* name) {
		return Ref<Object>(Module::GetAttr(resolve(), name));
	}
	Owned<Object> call(const char* name, std::initializer_list<Object*> args,
	                   Map* kwargs = nullptr) {
		Ref<Object> fn = attr(name);
		const std::size_t argc = args.size();
		if (argc == 0) {
			if (kwargs == nullptr) return Owned<Object>(Call(fn.get(), nullptr, 0));
			return Owned<Object>(CallKw(fn.get(), nullptr, 0, kwargs));
		}
		std::vector<Object*> argv(args.begin(), args.end());
		if (kwargs == nullptr) return Owned<Object>(Call(fn.get(), argv.data(), argc));
		return Owned<Object>(CallKw(fn.get(), argv.data(), argc, kwargs));
	}
private:
	const char* name_ = nullptr;
};

// =============================================================
// 便捷宏（函数体内使用；static 局部避免重复解析）
// =============================================================

// 第一层：模块代理（动态解析，任何形态可用）。
//   PYCP_IMPORT(os) os_mod;            // 声明
//   os_mod.call("listdir", path);      // 调用模块级函数
#define PYCP_IMPORT(name) static ::Pycp::ModuleRef name##_mod(#name)

// 对象导入：把模块级「对象」（变量 / 常量 / 类型 / 函数）取为借用视图。
//   Ref<Object> obj = PYCP_IMPORT_OBJ(os, some_value);
// 注意：第二个形参名不能叫 attr——宏体内的 `.attr` 会被当作形参引用而
// 被实参替换（曾因此展开成 `.greeting(...)`）。
#define PYCP_IMPORT_OBJ(mod, obj) (mod##_mod).attr(#obj)

// 第二层：静态链入内置扩展的链接期句柄（仅静态形态可用）。
//   需保证 extern "C" Pycp::Module* PycpModule_<mod>(); 已声明且该扩展被静态链入。
#define PYCP_IMPORT_STATIC(mod)                                     \
	extern "C" Pycp::Module* PycpModule_##mod();                    \
	static ::Pycp::StaticExtRef<&PycpModule_##mod> mod##_static(#mod)

} // namespace Pycp

#endif // PYCP_INTEROP_HPP
