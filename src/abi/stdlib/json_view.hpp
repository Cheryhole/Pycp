#ifndef PYCP_AOT_STDLIB_JSON_VIEW_HPP
#define PYCP_AOT_STDLIB_JSON_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// json 模块独立视图。
class json_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit json_view(Pycp::Object* module)
	    : ModuleViewBase(module, "json_view") {}

	PYCP_VIEW_FN(json, load)
	PYCP_VIEW_FN(json, dump)
	PYCP_VIEW_ATTR(__name__)
};

#endif /* PYCP_AOT_STDLIB_JSON_VIEW_HPP */
