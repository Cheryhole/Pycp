#ifndef PYCP_AOT_STDLIB_OS_VIEW_HPP
#define PYCP_AOT_STDLIB_OS_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// os 模块独立视图：完整暴露 os 模块公开符号。
class os_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit os_view(Pycp::Object* module)
	    : ModuleViewBase(module, "os_view") {}

	PYCP_VIEW_FN(os, mkdir)
	PYCP_VIEW_FN(os, listdir)
	PYCP_VIEW_FN(os, join)
	PYCP_VIEW_FN(os, basename)
	PYCP_VIEW_FN(os, dirname)
	PYCP_VIEW_FN(os, exists)
	PYCP_VIEW_FN(os, is_file)
	PYCP_VIEW_FN(os, is_dir)
	PYCP_VIEW_FN(os, getenv)
	PYCP_VIEW_FN(os, getcwd)
	PYCP_VIEW_FN(os, chdir)
	PYCP_VIEW_FN(os, exe_dir)
	PYCP_VIEW_FN(os, stdlib_dir)
	PYCP_VIEW_FN(os, remove)
	PYCP_VIEW_FN(os, rmdir)
	PYCP_VIEW_FN(os, rename)
	PYCP_VIEW_FN(os, copy)
	PYCP_VIEW_FN(os, move)
	PYCP_VIEW_FN(os, stat)
	PYCP_VIEW_FN(os, size)
	PYCP_VIEW_FN(os, mtime)
	PYCP_VIEW_FN(os, chmod)
	PYCP_VIEW_FN(os, system)
	PYCP_VIEW_FN(os, run)

	PYCP_VIEW_TYPE(File)
};

#endif /* PYCP_AOT_STDLIB_OS_VIEW_HPP */
