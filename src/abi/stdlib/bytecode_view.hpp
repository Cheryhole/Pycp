#ifndef PYCP_AOT_STDLIB_BYTECODE_VIEW_HPP
#define PYCP_AOT_STDLIB_BYTECODE_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// bytecode 模块独立视图：完整暴露 bytecode 模块公开符号。
class bytecode_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit bytecode_view(Pycp::Object* module)
	    : ModuleViewBase(module, "bytecode_view") {}

	PYCP_VIEW_FN(bytecode, compile)
	PYCP_VIEW_FN(bytecode, dump)
	PYCP_VIEW_FN(bytecode, sanitize_module_name)
	PYCP_VIEW_FN(bytecode, aot_config)
	PYCP_VIEW_FN(bytecode, load_set)
	PYCP_VIEW_FN(bytecode, eval_manifest)
	PYCP_VIEW_FN(bytecode, char_code)
	PYCP_VIEW_FN(bytecode, code_char)
};

#endif /* PYCP_AOT_STDLIB_BYTECODE_VIEW_HPP */
