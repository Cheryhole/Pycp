#ifndef PYCP_AOT_SUPPORT_HPP
#define PYCP_AOT_SUPPORT_HPP

// =====================================================================
// PycpAotSupport —— AOT 生成代码公共支撑头（header-only）
// ---------------------------------------------------------------------
// 生成文件 #include "abi/PycpAotSupport.hpp" 后即可获得：
//   * Pycp::AotSupport::Owned / FastStack / pycp_push / pycp_pop
//   * CAPI 句柄桥接 / pycp_call_attr / CppIterableAdapter
//   * pycp_push_global / pycp_release_frame
//   * PYCP_IF / PYCP_ELIF / PYCP_ELSE 条件宏
//   * 容器形态包装函数使用的 pycp_bind_native_args
// 独立模块视图由 <PYCP_DIST>/include/stdlib/<module>_view.hpp 提供。
//
// 发布位置：<PYCP_DIST>/include/abi/PycpAotSupport.hpp
// 引用方式：#include "abi/PycpAotSupport.hpp"
//
// 所有定义均为 inline / template / 类内定义，不新增运行时导出符号，
// 也不需要额外 target_link_libraries。
// =====================================================================

#include "abi/PycpABI.hpp"
#include "abi/PycpScope.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpManager.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpClass.hpp"
#include "object/PycpList.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpFixedList.hpp"
#include "vm/PycpBytecodeVM.hpp"
#include "bytecode/PycpBytecode.hpp"
#include "abi/PycpNativeExt.hpp"
#include "abi/PycpInterop.hpp"
#include "abi/PycpCApi.h"
#include "abi/PycpCApiCpp.hpp"
#include "object/PycpException.hpp"
#include "object/PycpExceptionInstance.hpp"

#include <cstdlib>
#include <exception>
#include <initializer_list>
#include <iostream>
#include <string>
#include <vector>
#include "object/PycpException.hpp"
#include "object/PycpExtension.hpp"
#include "object/PycpFrameContext.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <functional>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

// 生成代码中的条件统一经宏做 Pycp 真值判断；调用点只写 Python 表达式。
#define PYCP_IF(expr)    if (::Pycp::AotSupport::truth_value(expr))
#define PYCP_ELIF(expr)  else if (::Pycp::AotSupport::truth_value(expr))
#define PYCP_ELSE        else

namespace Pycp {
namespace Capi {

// 生成代码中的 LOAD_TRUE / LOAD_FALSE 经此进入 CAPI。
inline Handle Boolean(bool value) {
	return unwrap(PycpCAPI_Boolean(value ? 1 : 0));
}

} // namespace Capi

namespace AotSupport {

using Owned = ::Pycp::Owned<::Pycp::Object>;
using NamespaceMap = std::unordered_map<std::string, ::Pycp::Object*>;

// 条件宏的真值分派：Pycp 对象走 Pycp::is_true；C++ 比较结果（bool）直接用。
inline bool truth_value(bool v, int) { return v; }
inline bool truth_value(::Pycp::Object* v, int) { return ::Pycp::is_true(v); }

template <typename T>
inline bool truth_value(const T& v, long) { return ::Pycp::is_true(v); }

template <typename T>
inline bool truth_value(T&& v) { return truth_value(std::forward<T>(v), 0); }

// 容器形态包装函数的绑定结果。result 必须活到便利函数返回之后：
// 它持有 *args / **kwargs 收集出的容器；其引用的 ArgTable 由 BytecodeFunction 缓存。
struct NativeBindResult {
	std::vector<::Pycp::Object*> argv;
	::Pycp::Extension::ArgResult result;
	std::string error;
};

inline bool bind_native_args_impl(::Pycp::Object* function_object,
                                  ::Pycp::Object* receiver,
                                  ::Pycp::FixedList* args,
                                  ::Pycp::Map* kwargs,
                                  NativeBindResult& out) {
	auto* fn = dynamic_cast<::Pycp::BytecodeFunction*>(function_object);
	if (fn == nullptr) {
		out.error = "invalid function object";
		return false;
	}

	std::vector<::Pycp::Object*> pos;
	if (receiver != nullptr) pos.push_back(receiver);
	if (args != nullptr) {
		for (std::size_t i = 0; i < args->size(); ++i) pos.push_back(args->at(i));
	}
	::Pycp::Extension::OwnedArgsGuard packed(
	    ::Pycp::Extension::MakeArgs(pos.data(), pos.size()), true);

	::Pycp::Extension::BindError err;
	const bool ok = fn->arg_table().TryBind(packed.get(), kwargs, out.result, err);
	if (!ok) {
		out.error = ::Pycp::Extension::FormatLanguageBindError(fn->get_name(), err);
		return false;
	}

	const std::size_t n = fn->fn_nparams();
	const auto& kinds = fn->param_kinds();
	const auto& names = fn->param_names();
	std::vector<::Pycp::Object*> defaults_by_param(n, nullptr);
	std::size_t di = 0;
	for (std::size_t i = 0; i < n; ++i) {
		if (i >= kinds.size()) continue;
		if (kinds[i] != static_cast<uint8_t>(::Pycp::BC::ParamKindCode::Optional)) continue;
		defaults_by_param[i] = (di < fn->defaults().size())
		                           ? fn->defaults()[di] : ::Pycp::None::instance;
		++di;
	}

	const auto& slots = fn->arg_table_slot_params();
	for (std::size_t si = 0; si < slots.size(); ++si) {
		const std::size_t pi = slots[si];
		if (defaults_by_param[pi] == nullptr || pi >= names.size()) continue;
		if (!out.result.given(names[pi].c_str())) {
			out.result.set_value(si, defaults_by_param[pi]);
		}
	}

	std::vector<::Pycp::Object*> full(n, nullptr);
	for (std::size_t si = 0; si < slots.size(); ++si) {
		const std::size_t pi = slots[si];
		if (pi < n) full[pi] = out.result[si];
	}
	out.argv = std::move(full);
	return true;
}

inline bool bind_native_args(::Pycp::Object* function_object,
                             ::Pycp::Object* receiver,
                             ::Pycp::FixedList* args,
                             ::Pycp::Map* kwargs,
                             NativeBindResult& out) {
	return bind_native_args_impl(function_object, receiver, args, kwargs, out);
}

// **kwargs 专用入口：共用 ArgTable/ArgResult，只显式强调 kwargs 路径。
inline bool bind_native_args_kwargs(::Pycp::Object* function_object,
                                    ::Pycp::Object* receiver,
                                    ::Pycp::FixedList* args,
                                    ::Pycp::Map* kwargs,
                                    NativeBindResult& out) {
	return bind_native_args_impl(function_object, receiver, args, kwargs, out);
}

// 快路径栈：编译期定容、栈上分配，暴露 std::vector 所需的子集。
template <std::size_t N>
struct FastStack {
	Owned slots[N > 0 ? N : 1];
	std::size_t sp = 0;

	void reserve(std::size_t) {}
	void emplace_back(::Pycp::Object* p) { slots[sp++] = Owned(p); }
	void emplace_back(Owned&& v) { slots[sp++] = std::move(v); }
	void push_back(const Owned& v) { slots[sp++] = v; }
	void push_back(Owned&& v) { slots[sp++] = std::move(v); }
	Owned& back() { return slots[sp - 1]; }
	void pop_back() { slots[--sp] = Owned(); }
	std::size_t size() const { return sp; }
	bool empty() const { return sp == 0; }
	Owned& operator[](std::size_t i) { return slots[i]; }
};

template <typename S>
inline void push(S& st, ::Pycp::Object* p) {
	if (p != nullptr) ::Pycp::Incref(p);
	st.emplace_back(p);
}

template <typename S>
inline void push_owned(S& st, ::Pycp::Object* p) {
	st.emplace_back(p);
}

template <typename S>
inline Owned pop(S& st) {
	Owned v = std::move(st.back());
	st.pop_back();
	return v;
}

// structured 快路径不再持有 Environment，纯全局名直接查模块命名空间。
template <typename S>
inline void push_global(S& st, NamespaceMap* ns, const char* name,
                        const char* src, int line) {
	if (ns == nullptr) {
		throw ::Pycp::NameError(src, line,
		                        std::string("name '") + name + "' is not defined");
	}
	auto it = ns->find(name);
	if (it == ns->end() || it->second == nullptr) {
		throw ::Pycp::NameError(src, line,
		                        std::string("name '") + name + "' is not defined");
	}
	::Pycp::Incref(it->second);
	st.emplace_back(it->second);
}

inline ::Pycp::Object* capi_obj(PycpHandle h) {
	return reinterpret_cast<::Pycp::Object*>(h);
}

inline PycpHandle capi_handle(::Pycp::Object* p) {
	return reinterpret_cast<PycpHandle>(p);
}

template <typename... A>
inline ::Pycp::Object* call_attr(::Pycp::Object* obj, const char* name, A... args) {
	::Pycp::Capi::Handle fn = ::Pycp::Capi::get_attr(capi_handle(obj), name);
	PycpHandle argv[sizeof...(args) > 0 ? sizeof...(args) : 1] = { capi_handle(args)... };
	return capi_obj(::Pycp::Capi::call(fn.get(), argv, sizeof...(args)).release());
}

// range-for 适配器：把 Pycp 迭代器协议桥接成 C++ begin/end。
// 名称显式标注 Cpp，避免与 Pycp 语言层 iterable / in / __contains__ 混淆。
class CppIterableAdapter {
public:
	explicit CppIterableAdapter(::Pycp::Object* obj)
	    : it_(::Pycp::Capi::unwrap(PycpCAPI_Iterator(capi_handle(obj)))) {}

	struct Iter {
		::Pycp::Capi::Handle it_;
		::Pycp::Capi::Handle cur_;
		bool done_ = false;

		::Pycp::Object* operator*() const { return capi_obj(cur_.get()); }

		Iter& operator++() {
			Pycp_Result r = PycpCAPI_Next(it_.get());
			if (r.code == PYCP_ERR_STOP_ITERATION) {
				done_ = true;
				return *this;
			}
			cur_ = ::Pycp::Capi::unwrap(r);
			return *this;
		}

		bool operator!=(const Iter&) const { return !done_; }
	};

	Iter begin() {
		Iter i;
		i.it_ = std::move(it_);
		++i;
		return i;
	}

	Iter end() { return Iter{}; }

private:
	::Pycp::Capi::Handle it_;
};

inline void release_frame(std::shared_ptr<::Pycp::BC::Environment>& env) {
	::Pycp::Env::ReleaseFrame(env.get());
}

} // namespace AotSupport
} // namespace Pycp

// 具名 helper：生成代码只调用这些函数，不依赖类型别名或 using namespace。
template <typename S>
inline void pycp_push(S& st, ::Pycp::Object* p) {
	Pycp::AotSupport::push(st, p);
}

template <typename S>
inline void pycp_push_owned(S& st, ::Pycp::Object* p) {
	Pycp::AotSupport::push_owned(st, p);
}

template <typename S>
inline ::Pycp::AotSupport::Owned pycp_pop(S& st) {
	return Pycp::AotSupport::pop(st);
}

template <typename S>
inline void pycp_push_global(S& st, Pycp::AotSupport::NamespaceMap* ns,
                             const char* name, const char* src, int line) {
	Pycp::AotSupport::push_global(st, ns, name, src, line);
}

inline bool pycp_bind_native_args(::Pycp::Object* function_object,
                                  ::Pycp::Object* receiver,
                                  ::Pycp::FixedList* args,
                                  ::Pycp::Map* kwargs,
                                  ::Pycp::AotSupport::NativeBindResult& out) {
	return Pycp::AotSupport::bind_native_args(function_object, receiver,
	                                           args, kwargs, out);
}

inline bool pycp_bind_native_args_kwargs(::Pycp::Object* function_object,
                                         ::Pycp::Object* receiver,
                                         ::Pycp::FixedList* args,
                                         ::Pycp::Map* kwargs,
                                         ::Pycp::AotSupport::NativeBindResult& out) {
	return Pycp::AotSupport::bind_native_args_kwargs(function_object, receiver,
	                                                  args, kwargs, out);
}

inline bool pycp_has_kwargs(::Pycp::Object* function_object) {
	auto* fn = dynamic_cast<::Pycp::BytecodeFunction*>(function_object);
	return fn != nullptr && fn->has_kwargs();
}

inline ::Pycp::Object* pycp_capi_obj(PycpHandle h) {
	return Pycp::AotSupport::capi_obj(h);
}

inline PycpHandle pycp_capi_handle(::Pycp::Object* p) {
	return Pycp::AotSupport::capi_handle(p);
}

template <typename... A>
inline ::Pycp::Object* pycp_call_attr(::Pycp::Object* obj, const char* name, A... args) {
	return Pycp::AotSupport::call_attr(obj, name, args...);
}

inline void pycp_release_frame(std::shared_ptr<::Pycp::BC::Environment>& env) {
	Pycp::AotSupport::release_frame(env);
}

// =====================================================================
// 新 AOT 生成代码公共 helper（全部 header-only，不新增导出符号）
// =====================================================================

// 扩展形态的一行绑定：失败抛语言层文案（与解释器一致），并补上源码位置。
inline ::Pycp::Extension::ArgResult pycp_bind(::Pycp::FixedList* args,
                                              ::Pycp::Map* kwargs,
                                              const ::Pycp::Extension::ArgTable& spec,
                                              const char* src = nullptr, int line = 0) {
	try {
		return spec.BindLanguage(args, kwargs);
	} catch (const ::Pycp::Exception&) {
		::Pycp::RethrowWithPosition(src != nullptr ? src : "", line);
		throw;
	}
}

// 把 ArgResult 槽位提升为 Owned（槽位为 Borrowed，仅调用期有效）。
inline ::Pycp::AotSupport::Owned pycp_own(::Pycp::Object* borrowed) {
	if (borrowed != nullptr) ::Pycp::Incref(borrowed);
	return ::Pycp::AotSupport::Owned(borrowed);
}

// 逻辑 and / or：保持 Pycp 语义（短路、返回操作数本身）。
// 两个操作数先求值（生成代码把它们存成 Owned），此处只做真值分派。
inline ::Pycp::AotSupport::Owned pycp_and(const ::Pycp::AotSupport::Owned& a, const ::Pycp::AotSupport::Owned& b) {
	if (::Pycp::is_true(a.get())) return b;
	return a;
}
inline ::Pycp::AotSupport::Owned pycp_or(const ::Pycp::AotSupport::Owned& a, const ::Pycp::AotSupport::Owned& b) {
	if (::Pycp::is_true(a.get())) return a;
	return b;
}

// 成员访问：obj.attr -> Owned（GetAttr 统一走 ABI）。
inline ::Pycp::AotSupport::Owned pycp_getattr(::Pycp::Object* obj, const char* name) {
	return ::Pycp::AotSupport::Owned(::Pycp::GetAttr(obj, name));
}

// 模块方法调用：GetAttr(mod, name) -> Call（传统路径，不用 view/facade）。
template <typename... A>
inline ::Pycp::AotSupport::Owned pycp_call_method(::Pycp::Object* mod, const char* name, A... args) {
	::Pycp::AotSupport::Owned fn = pycp_getattr(mod, name);
	::Pycp::Object* raw_argv[sizeof...(args) > 0 ? sizeof...(args) : 1] = {
	    ::Pycp::interop_detail::as_object_ptr(args)...};
	// 用 CallKw（空 kwargs）：同时支持 Function 与 Class 构造器（Call 不支持 Class）。
	return ::Pycp::AotSupport::Owned(::Pycp::CallKw(fn.get(), raw_argv, sizeof...(args),
	                                 ::Pycp::Extension::EmptyKwargs()));
}

// 带位置信息的模块方法调用（属性不存在时补源码位置）。
template <typename... A>
inline ::Pycp::AotSupport::Owned pycp_call_method_at(::Pycp::Object* mod, const char* name,
                                     const char* src, int line, A... args) {
	::Pycp::Object* fn = nullptr;
	try {
		fn = ::Pycp::GetAttr(mod, name);
	} catch (const ::Pycp::Exception&) {
		::Pycp::RethrowWithPosition(src, line);
		throw;
	}
	::Pycp::AotSupport::Owned fn_own(fn);
	::Pycp::Object* raw_argv[sizeof...(args) > 0 ? sizeof...(args) : 1] = {
	    ::Pycp::interop_detail::as_object_ptr(args)...};
	return ::Pycp::AotSupport::Owned(::Pycp::CallKw(fn_own.get(), raw_argv, sizeof...(args),
	                                 ::Pycp::Extension::EmptyKwargs()));
}

// 通用调用（callee 可能是 Function / Class）：同样走 CallKw。
inline ::Pycp::AotSupport::Owned pycp_call(::Pycp::Object* callee, ::Pycp::Object** argv, std::size_t argc) {
	return ::Pycp::AotSupport::Owned(::Pycp::CallKw(callee, argv, argc,
	                                 ::Pycp::Extension::EmptyKwargs()));
}

// 名字解析兜底：先查帧（闭包捕获），再查模块命名空间（顶层绑定 / match 绑定）。
inline ::Pycp::AotSupport::Owned pycp_lookup(::Pycp::Object* self, ::Pycp::Object* mod,
                             const char* name, const char* src, int line) {
	auto* frame = dynamic_cast<::Pycp::FrameContext*>(self);
	if (frame != nullptr) {
		::Pycp::Object* v = frame->get(name);
		if (v != nullptr) return pycp_own(v);
	}
	if (mod != nullptr) {
		auto* m = static_cast<::Pycp::Module*>(mod);
		if (::Pycp::Object* v = m->TryGetAttr(name)) return pycp_own(v);
	}
	throw ::Pycp::NameError(std::string(src), line,
	    std::string("name '") + name + "' is not defined");
}

inline void pycp_frame_set(::Pycp::Object* frame, const char* name,
                           ::Pycp::Object* value) {
	auto* f = dynamic_cast<::Pycp::FrameContext*>(frame);
	if (f != nullptr) f->set(name, value);
}

// 构造编译函数对象：扩展形态 native 函数指针 + 可选捕获帧（BoundMethod 注入 self）。
inline ::Pycp::Object* pycp_new_compiled(const char* name, ::Pycp::PycpCFunction fn,
                                         ::Pycp::Object* frame) {
	::Pycp::Function* base = ::Pycp::New<::Pycp::Function>(name, fn);
	if (frame == nullptr) return base;
	return ::Pycp::New<::Pycp::BoundMethod>(frame, base);
}

// 闭包帧条目 + 一句话构造：生成的闭包表达式为
//   pycp_make_closure("f", &pycp_fn_N, {{"n", n.get()}, ...})
struct FrameEntry {
	const char* name;
	::Pycp::Object* value;
};

inline ::Pycp::Object* pycp_make_closure(
    const char* name, ::Pycp::PycpCFunction fn,
    std::initializer_list<FrameEntry> entries) {
	::Pycp::FrameContext* frame = ::Pycp::FrameContext::New();
	for (const auto& e : entries) frame->set(e.name, e.value);
	return pycp_new_compiled(name, fn, frame);
}

// 全局名访问（模块命名空间）：直接查命名空间，未定义统一抛 NameError（带位置）。
inline ::Pycp::AotSupport::Owned pycp_global(::Pycp::Object* mod, const char* name,
                             const char* src, int line) {
	auto* m = static_cast<::Pycp::Module*>(mod);
	if (m != nullptr) {
		if (::Pycp::Object* v = m->TryGetAttr(name)) return pycp_own(v);
	}
	throw ::Pycp::NameError(std::string(src), line,
	    std::string("name '") + name + "' is not defined");
}

// =====================================================================
// C++17 观感层：Scope / OwnedScope / 两态函数与调用薄重载
// =====================================================================
namespace Pycp {

// AOT 生成函数的声明形态标志（与 Function::set_flags 对应）。
enum class FnFlags : unsigned {
	None = 0u,
	HasSelf = 1u << 0,
	HasKeywords = 1u << 1,
};

constexpr FnFlags operator|(FnFlags a, FnFlags b) noexcept {
	return static_cast<FnFlags>(static_cast<unsigned>(a) | static_cast<unsigned>(b));
}

constexpr bool HasFlag(FnFlags value, FnFlags bit) noexcept {
	return (static_cast<unsigned>(value) & static_cast<unsigned>(bit)) != 0u;
}

// 命名空间代理：self["name"] 读写外部变量。
// 读：FrameContext/Module 走非抛出查找（Borrowed）；其余对象走 GetAttr（Owned，
//     缓存在 Scope 内，析构时统一释放）。
// 写：FrameContext 走 set()；其余对象走 SetAttr（借用 + 内部增持）。
// 注意：不能命名为 Pycp::Scope——object/PycpScope.hpp 已有脚本侧 Scope 类，
// static AOT 单二进制下同名类会触发 ODR 冲突（析构函数按错误布局解释 state_）。
class AotScope {
public:
	explicit AotScope(Object* ns) : ns_(ns) {}
	AotScope(const AotScope&) = delete;
	AotScope& operator=(const AotScope&) = delete;

	~AotScope() {
		for (Object* v : owned_) Decref(v);
	}

	operator Object*() const noexcept { return ns_; }
	Object* raw() const noexcept { return ns_; }

	class Slot {
	public:
		Slot(AotScope* scope, std::string_view name) : scope_(scope), name_(name) {}

		operator Object*() const { return scope_->get(name_); }

		Slot& operator=(Object* value) {
			scope_->set(name_, value);
			return *this;
		}

	private:
		AotScope* scope_;
		std::string_view name_;
	};

	Slot operator[](std::string_view name) { return Slot(this, name); }

	Object* get(std::string_view name) {
		const std::string key(name);
		if (auto* frame = dynamic_cast<FrameContext*>(ns_)) {
			if (Object* v = frame->get(key)) return v;
			throw NameError("name '" + key + "' is not defined");
		}
		if (auto* mod = dynamic_cast<Module*>(ns_)) {
			if (Object* v = mod->TryGetAttr(key)) return v;
			// members_ / 包钩子路径：返回 Owned，缓存到 Scope。
			try {
				Object* v = mod->__get_attribute__(key);
				owned_.push_back(v);
				return v;
			} catch (const AttributeError&) {
				throw NameError("name '" + key + "' is not defined");
			}
		}
		Object* v = Pycp::GetAttr(ns_, key);   // Owned
		owned_.push_back(v);
		return v;
	}

	// 裸赋值检查：局部帧 / 捕获帧 / 模块命名空间中是否已存在该绑定。
	bool has(std::string_view name) const {
		const std::string key(name);
		if (auto* frame = dynamic_cast<FrameContext*>(ns_)) {
			return frame->get(key) != nullptr;
		}
		if (auto* mod = dynamic_cast<Module*>(ns_)) {
			return mod->TryGetAttr(key) != nullptr;
		}
		return false;
	}

	void set(std::string_view name, Object* value) {
		const std::string key(name);
		if (auto* frame = dynamic_cast<FrameContext*>(ns_)) {
			frame->set(key, value);
			return;
		}
		if (auto* mod = dynamic_cast<Module*>(ns_)) {
			// 模块顶层名字落在 namespace_（与 Module::set_variable 的 adopt 语义
			// 一致）：这里先 Incref，池析构时释放自己那一份。
			if (value != nullptr) {
				Incref(value);
				mod->set_variable(key.c_str(), value);
			}
			return;
		}
		Pycp::SetAttr(ns_, key, value);
	}

private:
	Object* ns_;
	std::vector<Object*> owned_;   // GetAttr(Owned) 的读取缓存
};

// 裸赋值检查（模块顶层）：名字必须已在模块命名空间中声明。
// 位置参数在 release 传空文件 / -1，只保留错误类型与简述。
inline void RequireModuleBinding(Object* mod, const char* name,
                                 const char* src, int line) {
	auto* m = dynamic_cast<Module*>(mod);
	if (m != nullptr && m->TryGetAttr(name) != nullptr) return;
	throw NameError(std::string(src != nullptr ? src : ""), line,
	                std::string("name '") + name + "' is not defined");
}

// 裸赋值检查（函数体）：先确认绑定存在，再写入；位置参数在 release
// 传空文件 / -1，只保留错误类型与简述。
inline void AotAssignExisting(AotScope& self, std::string_view name, Object* value,
                              const char* src, int line) {
	const std::string key(name);
	if (!self.has(name)) {
		throw NameError(std::string(src != nullptr ? src : ""), line,
		                "name '" + key + "' is not defined");
	}
	self[name] = value;
}

// 函数内所有权池：生成代码中的值一律是 Object*，注册后统一释放。
class OwnedScope {
public:
	OwnedScope() = default;
	OwnedScope(const OwnedScope&) = delete;
	OwnedScope& operator=(const OwnedScope&) = delete;

	~OwnedScope() {
		for (Object* v : owned_) Decref(v);
	}

	[[nodiscard]] Object* own(Object* v) {
		if (v != nullptr) owned_.push_back(v);
		return v;
	}

	[[nodiscard]] Object* own(::Pycp::Owned<Object>&& v) {
		return own(v.release());
	}

	// 借用值 → Owned（Incref 后进池）。
	[[nodiscard]] Object* retain(Object* borrowed) {
		if (borrowed != nullptr) {
			Incref(borrowed);
			owned_.push_back(borrowed);
		}
		return borrowed;
	}

	// 从池中取出并移交所有权（用于 return）。
	[[nodiscard]] Object* result(Object* v) {
		auto it = std::find(owned_.begin(), owned_.end(), v);
		if (it != owned_.end()) owned_.erase(it);
		return v;
	}

	template <class... Args>
	Object* call(Object* ns, std::string_view name, Args... args) {
		return own(Pycp::Call(ns, name, args...));
	}

private:
	std::vector<Object*> owned_;
};

// 调用薄重载：GetAttr + 已有 ABI Call/CallKw。
// std::string_view 参与重载，避免与 Call(Object*, Object**, size_t) 混淆。
template <class... Args>
[[nodiscard]] inline Object* Call(Object* ns, std::string_view name, Args... args) {
	Owned callee(Pycp::GetAttr(ns, std::string(name)));   // Owned，异常路径自动释放
	std::array<Object*, sizeof...(Args) ? sizeof...(Args) : 1> argv{
	    static_cast<Object*>(args)...};
	return ::Pycp::Call(callee.get(), argv.data(), sizeof...(Args));
}

template <class... Args>
[[nodiscard]] inline Object* CallKw(Object* ns, std::string_view name, Map* kwargs,
                                    Args... args) {
	Owned callee(Pycp::GetAttr(ns, std::string(name)));   // Owned，异常路径自动释放
	std::array<Object*, sizeof...(Args) ? sizeof...(Args) : 1> argv{
	    static_cast<Object*>(args)...};
	return ::Pycp::CallKw(callee.get(), argv.data(), sizeof...(Args), kwargs);
}

// 逻辑 and / or：返回操作数本身（Python 语义），结果为新 Owned 引用。
inline Object* And(Object* a, Object* b) {
	if (is_true(a)) { Incref(b); return b; }
	Incref(a);
	return a;
}

inline Object* Or(Object* a, Object* b) {
	if (is_true(a)) { Incref(a); return a; }
	Incref(b);
	return b;
}

// 两态函数工厂。
inline Function* NewFunction(std::string_view name, PycpPlainFunction fn,
                             FnFlags flags) {
	auto* f = New<Function>(std::string(name).c_str(), fn);
	f->set_flags(HasFlag(flags, FnFlags::HasSelf), false);
	return f;
}

inline Function* NewFunction(std::string_view name, PycpCFunction fn,
                             FnFlags flags) {
	auto* f = New<Function>(std::string(name).c_str());
	f->set_keyword_entry(fn);
	f->set_flags(HasFlag(flags, FnFlags::HasSelf), true);
	return f;
}

// 闭包函数：以 FrameContext 作为 self，不依赖 BytecodeFunction。
class FrameFunction final : public Function {
public:
	FrameFunction(std::string_view name, PycpPlainFunction fn, FrameContext* frame)
	    : Function(std::string(name).c_str(), fn), frame_(frame) {
		if (frame_ != nullptr) Incref(frame_);
		set_flags(true, false);
	}

	~FrameFunction() override {
		if (frame_ != nullptr) Decref(frame_);
	}

	Object* invoke(Object* self, FixedList* args, Map* kwargs) override {
		(void)self;
		return Function::invoke(frame_, args, kwargs);
	}

	void foreach_ref(const std::function<void(Object*)>& visit) override {
		Function::foreach_ref(visit);
		if (frame_ != nullptr) visit(frame_);
	}

private:
	FrameContext* frame_;
};

inline Object* NewClosure(std::string_view name, PycpPlainFunction fn,
                          FrameContext* frame) {
	return New<FrameFunction>(name, fn, frame);
}

// 带关键字参数的闭包函数。
class FrameFunctionKw final : public Function {
public:
	FrameFunctionKw(std::string_view name, PycpCFunction fn, FrameContext* frame)
	    : Function(std::string(name).c_str(), static_cast<PycpCFunction>(nullptr)),
	      frame_(frame) {
		set_keyword_entry(fn);
		if (frame_ != nullptr) Incref(frame_);
		set_flags(true, true);
	}

	~FrameFunctionKw() override {
		if (frame_ != nullptr) Decref(frame_);
	}

	Object* invoke(Object* self, FixedList* args, Map* kwargs) override {
		(void)self;
		return Function::invoke(frame_, args, kwargs);
	}

	void foreach_ref(const std::function<void(Object*)>& visit) override {
		Function::foreach_ref(visit);
		if (frame_ != nullptr) visit(frame_);
	}

private:
	FrameContext* frame_;
};

inline Object* NewClosureKw(std::string_view name, PycpCFunction fn,
                            FrameContext* frame) {
	return New<FrameFunctionKw>(name, fn, frame);
}

// =============================================================
// 异常处理支撑（AOT 生成的 try / catch / throw 代码使用）
// -------------------------------------------------------------
// 生成代码用原生 C++ try/catch 实现异常处理，本段提供四类桥接：
//   1) 类型匹配（按 Pycp::Exception::error_name() 名字）；
//   2) 异常 → 脚本侧实例（`catch ... as e` 的绑定值）；
//   3) 脚本侧实例 → C++ 异常（`throw <expr>`）；
//   4) 函数级帧记录（AOT 回溯只有「文件 + 函数名」，无行号，见文档）。
// =============================================================
namespace AotSupport {

// 异常类型路径匹配：完整点分路径（如 pycp.exceptions.ValueError）按 Class
// 身份与继承链匹配；单段名兼容原生 C++ 异常的 type_chain 匹配。
inline bool ExceptionNameIs(const ::Pycp::Exception& e, const char* name) {
	return ::Pycp::ExceptionMatchesTypePath(e, name != nullptr ? name : "");
}

// 联合匹配：任一名字命中即可（`catch (A | B) as e`）。
inline bool ExceptionNamesIn(const ::Pycp::Exception& e,
                             std::initializer_list<const char*> names) {
	for (const char* n : names) {
		if (ExceptionNameIs(e, n)) return true;
	}
	return false;
}

// 异常 → 脚本侧实例（Owned，调用方负责用 __scope.own 接管）。
inline ::Pycp::Object* BindException(const ::Pycp::Exception& e) {
	return ::Pycp::MakeExceptionInstance(e);
}

// `throw <expr>`：借用一个引用（生成代码里的表达式结果都由 __scope 持有），
// 内部 +1 后交给 RaiseFromInstance 消费，故作用域退出时的释放仍然配对。
[[noreturn]] inline ::Pycp::Object* RaiseInstance(::Pycp::Object* borrowed,
                                                  const char* file, int line) {
	if (borrowed != nullptr) ::Pycp::Incref(borrowed);
	::Pycp::RaiseFromInstance(borrowed, file != nullptr ? file : "", line);
}

namespace detail {

// 当前活跃的帧（FrameGuard 压栈/弹栈）与已展开帧（异常传播时记录）。
// 均为 thread_local：多线程各自独立，互不干扰。
// 与 scopes::Stack() 一样在运行时 TU 中导出定义，保证跨 DLL 单一 TLS 实例。
PYCP_API std::vector<::Pycp::Exception::TraceFrame>& LiveFrames();
PYCP_API std::vector<::Pycp::Exception::TraceFrame>& PendingFrames();

inline ::Pycp::Exception::TraceFrame MakeFrame(const char* file, const char* func,
                                               int line = -1) {
	::Pycp::Exception::TraceFrame f;
	f.file = file != nullptr ? file : "";
	f.line = line;   // release 保持 -1；debug 由生成代码逐语句更新
	f.func = func != nullptr ? func : "";
	return f;
}

} // namespace detail

// 函数级帧守卫：生成函数体开头构造，返回/抛出处自动析构。
// 异常展开（uncaught_exceptions > 0）时把本帧追加到「已展开帧」列表，
// 供 try! 与顶层未捕获处理输出函数级回溯。debug 模式下生成代码会在
// 每条语句前调用 set_line()，把源码行号同步到活跃帧。
struct FrameGuard {
	::Pycp::Exception::TraceFrame frame_;
	std::size_t live_index_ = 0;

	FrameGuard(const char* file, const char* func, int line = -1)
			: frame_(detail::MakeFrame(file, func, line)) {
		live_index_ = detail::LiveFrames().size();
		detail::LiveFrames().push_back(frame_);
	}
	~FrameGuard() {
		auto& live = detail::LiveFrames();
		if (!live.empty()) live.pop_back();
		if (std::uncaught_exceptions() > 0) {
			detail::PendingFrames().push_back(frame_);
		}
	}
	void set_line(int line) noexcept {
		frame_.line = line;
		auto& live = detail::LiveFrames();
		if (live_index_ < live.size()) live[live_index_].line = line;
	}
	FrameGuard(const FrameGuard&) = delete;
	FrameGuard& operator=(const FrameGuard&) = delete;
};

// release 诊断：只输出异常类型与消息，不访问 traceback / file / lineno。
inline std::string FormatReleaseException(const ::Pycp::Exception& e) {
	const std::string msg = e.what();
	if (msg.empty()) return e.error_name();
	const std::string prefix = e.error_name() + ": ";
	if (msg.compare(0, prefix.size(), prefix) == 0) return msg;
	return prefix + msg;
}

// 回溯帧格式化（最外层在前）；无帧时返回空串。
// include_live=true 时把尚未展开的活跃帧（try! 所在帧）也并入，
// 用于 fatal 路径补齐当前模块帧。release 的帧 line 为 -1，输出保持不变。
inline std::string FormatPendingTraceback(bool include_live = false) {
	std::vector<::Pycp::Exception::TraceFrame> frames;
	if (include_live) {
		const auto& live = detail::LiveFrames();
		for (const auto& f : live) frames.push_back(f);
	}
	const auto& pending = detail::PendingFrames();
	for (std::size_t i = pending.size(); i > 0; --i) frames.push_back(pending[i - 1]);

	std::string out;
	for (const auto& f : frames) {
		out += "  File \"" + f.file + "\"";
		if (f.line >= 0) out += ", line " + std::to_string(f.line);
		out += ", in " + (f.func.empty() ? std::string("<module>") : f.func) + "\n";
	}
	return out;
}

// 异常被某个 catch 子句处理掉后清理已展开帧，避免污染后续错误输出。
inline void ClearPendingTraceback() {
	detail::PendingFrames().clear();
}

// `try! expr` 的兜底：打印回溯（若有）与消息后以退出码 1 终止进程。
// 生成代码在 catch 块内调用本函数，异常不会被外层 catch 捕获。
// debug 模式传 include_live=true，把 try! 所在的当前帧也列入回溯。
[[noreturn]] inline void FatalException(const ::Pycp::Exception& e,
                                        bool include_live = false) {
	if (!include_live) {
		std::cerr << FormatReleaseException(e) << std::endl;
		std::exit(1);
	}
	const std::string tb = FormatPendingTraceback(include_live);
	if (!tb.empty()) {
		std::cerr << "Traceback (most recent call last):\n" << tb << e.what()
		          << std::endl;
	} else {
		const std::string em = e.format();
		if (!em.empty()) std::cerr << em << std::endl;
	}
	std::exit(1);
}

} // namespace AotSupport

} // namespace Pycp

#endif /* PYCP_AOT_SUPPORT_HPP */
