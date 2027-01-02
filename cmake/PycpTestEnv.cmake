# =====================================================================
# PycpTestEnv - CTest 统一运行环境与工具链参数
# ---------------------------------------------------------------------
# 集中管理动态库搜索路径、日志目录与 AOT 子项目继承的工具链信息，
# 避免每个测试各自维护 PATH 或硬编码平台脚本。
# =====================================================================

# 生成 CTest ENVIRONMENT 属性列表（分号分隔的 VAR=value 项）。
function(pycp_test_env out_var)
	set(_env "PYCP_TEST_LOG_DIR=${CMAKE_BINARY_DIR}/test-logs")
	file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/test-logs")

	set(_dist_root "${PYCP_DIST_DIR}")
	if(PYCP_DIST_PLATFORM_SUBDIR)
		string(TOLOWER "${CMAKE_SYSTEM_NAME}" _env_sys)
		string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _env_arch)
		set(_dist_root "${_dist_root}/${_env_sys}-${_env_arch}")
	endif()
	# 配置期展开所有配置目录，兼容 CMake 3.15（ENVIRONMENT 属性不依赖 genex）。
	set(_dist_dirs "")
	set(_build_dirs "")
	if(PYCP_IS_MULTI_CONFIG)
		foreach(_cfg IN LISTS CMAKE_CONFIGURATION_TYPES)
			# 多配置目录规则：Release 分发目录位于分发根，其他配置位于
			# <分发根>/<配置>/（与 CMakeLists 的包目录 genex 保持一致）。
			if(_cfg STREQUAL "Release")
				list(APPEND _dist_dirs "${_dist_root}/${PYCP_PACKAGE_NAME}" "${_dist_root}/${PYCP_PACKAGE_NAME}/lib")
			else()
				list(APPEND _dist_dirs "${_dist_root}/${_cfg}/${PYCP_PACKAGE_NAME}" "${_dist_root}/${_cfg}/${PYCP_PACKAGE_NAME}/lib")
			endif()
			list(APPEND _build_dirs "${CMAKE_BINARY_DIR}/${_cfg}" "${CMAKE_BINARY_DIR}/backend/${_cfg}")
		endforeach()
	else()
		list(APPEND _dist_dirs "${_dist_root}/${PYCP_PACKAGE_NAME}" "${_dist_root}/${PYCP_PACKAGE_NAME}/lib")
		list(APPEND _build_dirs "${CMAKE_BINARY_DIR}" "${CMAKE_BINARY_DIR}/backend")
	endif()

	if(WIN32)
		# PE/COFF 无 rpath：windows 下用 PATH 定位 dist 中的 PycpRuntime.dll 与 stdlib 扩展。
		set(_dirs ${_dist_dirs} ${_build_dirs})
		set(_win_path "")
		foreach(_d IN LISTS _dirs)
			if(_win_path STREQUAL "")
				set(_win_path "${_d}")
			else()
				set(_win_path "${_win_path};${_d}")
			endif()
		endforeach()
		if(DEFINED ENV{PATH} AND NOT "$ENV{PATH}" STREQUAL "")
			set(_win_path "${_win_path};$ENV{PATH}")
		endif()
		# ENVIRONMENT 属性各项以分号分隔，因此值内的分号需转义。
		string(REPLACE ";" "\\;" _win_path "${_win_path}")
		list(APPEND _env "PATH=${_win_path}")
	else()
		# POSIX 优先依赖目标 RPATH（$ORIGIN / @loader_path）；额外提供
		# LD_LIBRARY_PATH 兜底（Linux）。macOS 不依赖 DYLD_LIBRARY_PATH。
		if(UNIX AND NOT APPLE)
			set(_ld_list "")
			foreach(_d IN LISTS _dist_dirs _build_dirs)
				if(_d MATCHES "/lib$" OR _d MATCHES "/backend(/[^/]+)?$")
					list(APPEND _ld_list "${_d}")
				endif()
			endforeach()
			string(REPLACE ";" ":" _ld "${_ld_list}")
			if(DEFINED ENV{LD_LIBRARY_PATH} AND NOT "$ENV{LD_LIBRARY_PATH}" STREQUAL "")
				set(_ld "${_ld}:$ENV{LD_LIBRARY_PATH}")
			endif()
			list(APPEND _env "LD_LIBRARY_PATH=${_ld}")
		endif()
	endif()

	set(${out_var} "${_env}" PARENT_SCOPE)
endfunction()

# 生成传给 cmake -P 辅助脚本的工具链参数（在 add_test 中展开为命令行参数）。
# AOT 子项目必须使用与主构建相同的编译器/生成器/配置，避免跨 CRT/ABI 混用。
function(pycp_toolchain_test_args out_var config)
	set(_args "-DPYCP_CONFIG=${config}" "-DCMAKE_BUILD_TYPE=${config}")
	if(CMAKE_GENERATOR)
		list(APPEND _args "-DPYCP_SUB_GENERATOR=${CMAKE_GENERATOR}")
	endif()
	if(CMAKE_GENERATOR_PLATFORM)
		list(APPEND _args "-DPYCP_SUB_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}")
	endif()
	if(CMAKE_GENERATOR_TOOLSET)
		list(APPEND _args "-DPYCP_SUB_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}")
	endif()
	if(CMAKE_C_COMPILER)
		list(APPEND _args "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}")
	endif()
	if(CMAKE_CXX_COMPILER)
		list(APPEND _args "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")
	endif()
	if(CMAKE_MAKE_PROGRAM)
		list(APPEND _args "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
	endif()
	# 交叉编译 / 自定义工具链仅在变量确有定义时透传，避免产生空缓存项。
	foreach(_tool_var IN ITEMS
			CMAKE_TOOLCHAIN_FILE CMAKE_SYSROOT CMAKE_C_COMPILER_TARGET
			CMAKE_CXX_COMPILER_TARGET CMAKE_OSX_ARCHITECTURES
			CMAKE_C_COMPILER_LAUNCHER CMAKE_CXX_COMPILER_LAUNCHER)
		if(DEFINED ${_tool_var} AND NOT "${${_tool_var}}" STREQUAL "")
			list(APPEND _args "-D${_tool_var}=${${_tool_var}}")
		endif()
	endforeach()
	if(WIN32 AND BUILD_RUNTIME_STATIC AND NOT BUILD_RUNTIME_SHARED)
		list(APPEND _args "-DPYCP_STATIC=1")
	endif()
	set(${out_var} "${_args}" PARENT_SCOPE)
endfunction()

# 在 cmake -P 脚本中把上述参数整理为子项目 cmake 配置参数。
function(pycp_subproject_config_args out_var)
	set(_args "-DPYCP_DIST=${PYCP_DIST}")
	if(PYCP_CONFIG)
		list(APPEND _args "-DCMAKE_BUILD_TYPE=${PYCP_CONFIG}")
	endif()
	if(PYCP_SUB_GENERATOR)
		list(APPEND _args "-G${PYCP_SUB_GENERATOR}")
	endif()
	if(PYCP_SUB_GENERATOR_PLATFORM)
		list(APPEND _args "-A${PYCP_SUB_GENERATOR_PLATFORM}")
	endif()
	if(PYCP_SUB_GENERATOR_TOOLSET)
		list(APPEND _args "-T${PYCP_SUB_GENERATOR_TOOLSET}")
	endif()
	if(CMAKE_C_COMPILER)
		list(APPEND _args "-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}")
	endif()
	if(CMAKE_CXX_COMPILER)
		list(APPEND _args "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}")
	endif()
	if(CMAKE_MAKE_PROGRAM)
		list(APPEND _args "-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}")
	endif()
	# 交叉编译 / 自定义工具链仅在变量确有定义时透传，避免产生空缓存项。
	foreach(_tool_var IN ITEMS
			CMAKE_TOOLCHAIN_FILE CMAKE_SYSROOT CMAKE_C_COMPILER_TARGET
			CMAKE_CXX_COMPILER_TARGET CMAKE_OSX_ARCHITECTURES
			CMAKE_C_COMPILER_LAUNCHER CMAKE_CXX_COMPILER_LAUNCHER)
		if(DEFINED ${_tool_var} AND NOT "${${_tool_var}}" STREQUAL "")
			list(APPEND _args "-D${_tool_var}=${${_tool_var}}")
		endif()
	endforeach()
	set(${out_var} "${_args}" PARENT_SCOPE)
endfunction()

# 查找 AOT 生成的可执行文件（兼容单配置与 Visual Studio 多配置目录）。
function(pycp_find_built_exe out_var build_dir exe_name config)
	# 只接受当前配置下的产物或单配置根目录产物，避免误用其它配置的陈旧可执行文件。
	set(_candidates
		"${build_dir}/${config}/${exe_name}"
		"${build_dir}/${config}/${exe_name}.exe"
		"${build_dir}/${exe_name}"
		"${build_dir}/${exe_name}.exe"
	)
	foreach(_c IN LISTS _candidates)
		if(EXISTS "${_c}")
			set(${out_var} "${_c}" PARENT_SCOPE)
			return()
		endif()
	endforeach()
	set(${out_var} "" PARENT_SCOPE)
endfunction()

# AOT 子项目构建并行度：默认 1，避免与 ctest --parallel 相乘造成过载；
# 可用 -DPYCP_AOT_BUILD_JOBS=N 或环境变量 PYCP_AOT_BUILD_JOBS 覆盖。
function(pycp_aot_build_jobs out_var)
	set(_jobs "${PYCP_AOT_BUILD_JOBS}")
	if(DEFINED ENV{PYCP_AOT_BUILD_JOBS} AND NOT "$ENV{PYCP_AOT_BUILD_JOBS}" STREQUAL "")
		set(_jobs "$ENV{PYCP_AOT_BUILD_JOBS}")
	endif()
	if(NOT _jobs)
		set(_jobs 1)
	endif()
	set(${out_var} "${_jobs}" PARENT_SCOPE)
endfunction()
