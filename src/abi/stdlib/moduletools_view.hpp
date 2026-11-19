#ifndef PYCP_AOT_STDLIB_MODULETOOLS_VIEW_HPP
#define PYCP_AOT_STDLIB_MODULETOOLS_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// moduletools 模块独立视图：this 是 C++ 关键字，成员名为 this_()。
class moduletools_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit moduletools_view(Pycp::Object* module)
	    : ModuleViewBase(module, "moduletools_view") {}

	template <typename... A> Pycp::Object* this_(A... args) const {
		return native_call("moduletools", "this", args...);
	}
	PYCP_VIEW_FN(moduletools, as_program)
	PYCP_VIEW_FN(moduletools, as_library)
	PYCP_VIEW_FN(moduletools, role)
	PYCP_VIEW_FN(moduletools, is_program)
	PYCP_VIEW_FN(moduletools, is_library)

	PYCP_VIEW_TYPE(Project)
	PYCP_VIEW_ATTR(__name__)
};

#endif /* PYCP_AOT_STDLIB_MODULETOOLS_VIEW_HPP */
