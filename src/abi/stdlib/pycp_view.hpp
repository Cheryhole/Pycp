#ifndef PYCP_AOT_STDLIB_PYCP_VIEW_HPP
#define PYCP_AOT_STDLIB_PYCP_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// pycp 模块独立视图：private/public 是 C++ 关键字，成员名加 _ 后缀。
class pycp_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit pycp_view(Pycp::Object* module)
	    : ModuleViewBase(module, "pycp_view") {}

	PYCP_VIEW_FN(pycp, insp)
	PYCP_VIEW_FN(pycp, typeof)
	PYCP_VIEW_FN(pycp, exec)

	template <typename... A> Pycp::Object* private_(A... args) const {
		return native_call("pycp", "private", args...);
	}
	template <typename... A> Pycp::Object* public_(A... args) const {
		return native_call("pycp", "public", args...);
	}
	template <typename... A> Pycp::Object* readonly(A... args) const {
		return native_call("pycp", "readonly", args...);
	}

	PYCP_VIEW_TYPE(String)
	PYCP_VIEW_TYPE(Integer)
	PYCP_VIEW_TYPE(Boolean)
	PYCP_VIEW_TYPE(Float)
	PYCP_VIEW_TYPE(Decimal)
	PYCP_VIEW_TYPE(List)
	PYCP_VIEW_TYPE(FixedList)
	PYCP_VIEW_TYPE(Map)
	PYCP_VIEW_TYPE(range)
	PYCP_VIEW_TYPE(Object)
	PYCP_VIEW_ATTR(argv)
};

#endif /* PYCP_AOT_STDLIB_PYCP_VIEW_HPP */
