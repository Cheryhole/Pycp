#ifndef PYCP_AOT_STDLIB_MODULE_VIEW_BASE_HPP
#define PYCP_AOT_STDLIB_MODULE_VIEW_BASE_HPP

// =====================================================================
// aot-preview 模块视图公共基类
// ---------------------------------------------------------------------
// 视图继承 Pycp::Object，但不是真实 Pycp 模块：它只作为 C++ 侧代理，
// 内部持有真实 Module*。函数成员优先走 native 注册表直连，未登记时
// 回退到 CAPI get_attr + call；类型/常量/变量从真实模块读取属性。
// 视图对象必须用 Pycp::New 分配并加入 GC root，不能放在栈上。
// =====================================================================

#include "abi/PycpAotSupport.hpp"
#include "object/PycpModuleNativeRegistry.hpp"

#include <vector>

namespace Pycp {
namespace AotStdlib {

class ModuleViewBase : public Object {
public:
	ModuleViewBase(Object* module, const std::string& view_name)
	    : Object(view_name), module_(module) {
		// 不伪装成真实 Module；类型名由 view_name 表达具体视图身份。
		set_type_info(PycpTypeId::Unknown, PycpTypeFlag::None);
	}

	Object* module() const { return module_; }

protected:
	// 类型 / 常量 / 变量：从真实模块读取，返回 Owned 指针。
	Object* attr(const char* name) const {
		return ::Pycp::AotSupport::capi_obj(::Pycp::Capi::get_attr(::Pycp::AotSupport::capi_handle(module_), name).release());
	}

	// CAPI 动态调用兜底。
	template <typename... A>
	Object* call(const char* name, A... args) const {
		return pycp_call_attr(module_, name, args...);
	}

	// native 注册表直连；未登记时回退 CAPI。
	template <typename... A>
	Object* native_call(const char* module_name, const char* name,
	                    A... args) const {
		PycpCFunction fn = FindModuleNativeFunction(module_name, name);
		if (fn == nullptr) return call(name, args...);
		std::vector<Object*> items = {args...};
		FixedList* packed = Extension::MakeArgs(items.data(), items.size());
		Object* result = fn(module_, packed, Extension::EmptyKwargs());
		Pycp::Decref(packed);
		return result;
	}

	// 带关键字参数的 native 直连；未登记时回退 CAPI CallKw。
	template <typename... A>
	Object* native_call_kw(const char* module_name, const char* name,
	                       Map* kwargs, A... args) const {
		PycpCFunction fn = FindModuleNativeFunction(module_name, name);
		if (fn == nullptr) return call_kw(name, kwargs, args...);
		std::vector<Object*> items = {args...};
		FixedList* packed = Extension::MakeArgs(items.data(), items.size());
		Object* result = fn(module_, packed,
		                    kwargs != nullptr ? kwargs : Extension::EmptyKwargs());
		Pycp::Decref(packed);
		return result;
	}

	template <typename... A>
	Object* call_kw(const char* name, Map* kwargs, A... args) const {
		PycpHandle fn = PycpCAPI_GetAttr(::Pycp::AotSupport::capi_handle(module_), name).value;
		PycpHandle argv[sizeof...(args) > 0 ? sizeof...(args) : 1] = {::Pycp::AotSupport::capi_handle(args)...};
		Pycp_Result r = PycpCAPI_CallKw(fn, argv, sizeof...(args), ::Pycp::AotSupport::capi_handle(kwargs));
		return ::Pycp::AotSupport::capi_obj(::Pycp::Capi::unwrap(r).release());
	}

	Object* module_;
};

} // namespace AotStdlib
} // namespace Pycp

// 生成/手写视图宏：函数走 native 注册表，类型/常量走模块属性。
#define PYCP_VIEW_FN(mod, name)                                                   \
	template <typename... A> ::Pycp::Object* name(A... args) const {              \
		return native_call(#mod, #name, args...);                                 \
	}                                                                             \
	template <typename... A> ::Pycp::Object* name##_kw(::Pycp::Map* kwargs,        \
	                                                   A... args) const {          \
		return native_call_kw(#mod, #name, kwargs, args...);                      \
	}

#define PYCP_VIEW_ATTR(name)                                                      \
	::Pycp::Object* name() const { return attr(#name); }

// 类型成员本身是构造器：读模块属性后调用；name_type() 返回类型对象本身。
#define PYCP_VIEW_TYPE(name)                                                      \
	template <typename... A> ::Pycp::Object* name(A... args) const {              \
		return call(#name, args...);                                              \
	}                                                                             \
	::Pycp::Object* name##_type() const { return attr(#name); }

#endif /* PYCP_AOT_STDLIB_MODULE_VIEW_BASE_HPP */
