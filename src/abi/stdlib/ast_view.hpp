#ifndef PYCP_AOT_STDLIB_AST_VIEW_HPP
#define PYCP_AOT_STDLIB_AST_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// ast 模块独立视图：完整暴露 ast 模块公开符号。
class ast_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit ast_view(Pycp::Object* module)
	    : ModuleViewBase(module, "ast_view") {}

	PYCP_VIEW_FN(ast, parse)
	PYCP_VIEW_FN(ast, dump)
	PYCP_VIEW_FN(ast, type_of)
};

#endif /* PYCP_AOT_STDLIB_AST_VIEW_HPP */
