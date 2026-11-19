#ifndef PYCP_AOT_STDLIB_SSTREAM_VIEW_HPP
#define PYCP_AOT_STDLIB_SSTREAM_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// sstream 模块独立视图：该模块当前只注册 StringStream 类型构造器。
class sstream_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit sstream_view(Pycp::Object* module)
	    : ModuleViewBase(module, "sstream_view") {}

	PYCP_VIEW_TYPE(StringStream)
};

#endif /* PYCP_AOT_STDLIB_SSTREAM_VIEW_HPP */
