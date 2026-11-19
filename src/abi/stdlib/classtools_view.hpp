#ifndef PYCP_AOT_STDLIB_CLASSTOOLS_VIEW_HPP
#define PYCP_AOT_STDLIB_CLASSTOOLS_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// classtools 模块独立视图：private/public 是 C++ 关键字，成员名加 _ 后缀。
class classtools_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit classtools_view(Pycp::Object* module)
	    : ModuleViewBase(module, "classtools_view") {}

	PYCP_VIEW_FN(classtools, super)

	template <typename... A> Pycp::Object* private_(A... args) const {
		return native_call("classtools", "private", args...);
	}
	template <typename... A> Pycp::Object* public_(A... args) const {
		return native_call("classtools", "public", args...);
	}
	template <typename... A> Pycp::Object* readonly(A... args) const {
		return native_call("classtools", "readonly", args...);
	}

	PYCP_VIEW_ATTR(__name__)
};

#endif /* PYCP_AOT_STDLIB_CLASSTOOLS_VIEW_HPP */
