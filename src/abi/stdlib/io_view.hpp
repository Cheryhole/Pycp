#ifndef PYCP_AOT_STDLIB_IO_VIEW_HPP
#define PYCP_AOT_STDLIB_IO_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// io 模块独立视图：函数走 native 注册表，类型/流常量读真实模块属性。
class io_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit io_view(Pycp::Object* module)
	    : ModuleViewBase(module, "io_view") {}

	PYCP_VIEW_FN(io, print)
	PYCP_VIEW_FN(io, input)

	PYCP_VIEW_TYPE(File)
	PYCP_VIEW_ATTR(stdin)
	PYCP_VIEW_ATTR(stdout)
	PYCP_VIEW_ATTR(stderr)
	PYCP_VIEW_ATTR(__name__)
};

#endif /* PYCP_AOT_STDLIB_IO_VIEW_HPP */
