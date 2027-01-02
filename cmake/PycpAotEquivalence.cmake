# =====================================================================
# PycpAotEquivalence - 兼容入口（纯 cmake -P，无 sh/cmd worker）
# ---------------------------------------------------------------------
# 逐用例委托 cmake/PycpAotEquivalenceCase.cmake 执行；CTest 是权威调度器
# （tests/CMakeLists.txt 逐用例注册），本脚本仅保留给直接 cmake -P 调用。
# 参数：PYCP, CASES('|'), MODES('|', 默认 shared), AOT_MODE(debug/release),
#       WORK_DIR, XFAIL('|'), PYCP_DIST, 及 PycpTestEnv 工具链参数。
# =====================================================================

cmake_minimum_required(VERSION 3.15)
include("${CMAKE_CURRENT_LIST_DIR}/PycpTestEnv.cmake")

foreach(_req IN ITEMS PYCP CASES)
	if(NOT DEFINED ${_req} OR "${${_req}}" STREQUAL "")
		message(FATAL_ERROR "PycpAotEquivalence: ${_req} is required.")
	endif()
endforeach()
if(NOT MODES)
	set(MODES "shared")
endif()
if(NOT AOT_MODE)
	set(AOT_MODE "release")
endif()
if(NOT WORK_DIR)
	set(WORK_DIR "${CMAKE_CURRENT_BINARY_DIR}/aot-equiv")
endif()
if(NOT PYCP_DIST)
	get_filename_component(_pycp_dir "${PYCP}" DIRECTORY)
	get_filename_component(_pycp_dir_name "${_pycp_dir}" NAME)
	if(_pycp_dir_name MATCHES "^pycp-")
		# 运行命名分发目录中的 pycp 时，其所在目录即 SDK 根。
		set(PYCP_DIST "${_pycp_dir}")
	else()
		# 构建树 pycp：在构建目录下寻找命名分发目录（pycp-<version>-*）。
		set(PYCP_DIST "")
		file(GLOB _pycp_dist_candidates "${_pycp_dir}/pycp-*")
		foreach(_cand IN LISTS _pycp_dist_candidates)
			if(IS_DIRECTORY "${_cand}")
				set(PYCP_DIST "${_cand}")
				break()
			endif()
		endforeach()
		if(NOT PYCP_DIST)
			message(FATAL_ERROR
				"PycpAotEquivalence: distribution package directory (pycp-*) not found in ${_pycp_dir}; "
				"pass -DPYCP_DIST=<named distribution directory> explicitly.")
		endif()
	endif()
endif()
if(NOT LOG_DIR)
	set(LOG_DIR "${CMAKE_BINARY_DIR}/test-logs")
endif()
if(NOT PYCP_CONFIG)
	set(PYCP_CONFIG "Release")
endif()

string(REPLACE "|" ";" _cases "${CASES}")
string(REPLACE "|" ";" _modes "${MODES}")
string(REPLACE "|" ";" _xfails "${XFAIL}")

set(_total 0)
set(_failed 0)
file(MAKE_DIRECTORY "${WORK_DIR}")

foreach(_case IN LISTS _cases)
	if(_case STREQUAL "")
		continue()
	endif()
	get_filename_component(_abs "${_case}" ABSOLUTE)
	if(NOT EXISTS "${_abs}")
		message(FATAL_ERROR "PycpAotEquivalence: case not found: ${_abs}")
	endif()
	get_filename_component(_name "${_abs}" NAME_WE)
	set(_is_xfail FALSE)
	foreach(_pat IN LISTS _xfails)
		if(_case MATCHES "${_pat}" OR _abs MATCHES "${_pat}")
			set(_is_xfail TRUE)
		endif()
	endforeach()

	foreach(_mode IN LISTS _modes)
		if(_mode STREQUAL "")
			continue()
		endif()
		math(EXPR _total "${_total} + 1")
		set(_proj "${WORK_DIR}/${_name}_${_mode}_${AOT_MODE}")
		set(_xflag "0")
		if(_is_xfail)
			set(_xflag "1")
		endif()
		execute_process(
			COMMAND "${CMAKE_COMMAND}"
				"-DPYCP=${PYCP}"
				"-DPYCP_DIST=${PYCP_DIST}"
				"-DCASE_ABS=${_abs}"
				"-DMODE=${_mode}"
				"-DAOT_MODE=${AOT_MODE}"
				"-DOUT_DIR=${_proj}"
				"-DLOG_DIR=${LOG_DIR}"
				"-DXFAIL=${_xflag}"
				"-DPYCP_CONFIG=${PYCP_CONFIG}"
				"-DCMAKE_BUILD_TYPE=${PYCP_CONFIG}"
				"-DPYCP_SUB_GENERATOR=${PYCP_SUB_GENERATOR}"
				"-DPYCP_SUB_GENERATOR_PLATFORM=${PYCP_SUB_GENERATOR_PLATFORM}"
				"-DPYCP_SUB_GENERATOR_TOOLSET=${PYCP_SUB_GENERATOR_TOOLSET}"
				"-DCMAKE_C_COMPILER=${CMAKE_C_COMPILER}"
				"-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
				"-DCMAKE_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
				-P "${CMAKE_CURRENT_LIST_DIR}/PycpAotEquivalenceCase.cmake"
			RESULT_VARIABLE _rc
		)
		if(NOT _rc EQUAL 0)
			math(EXPR _failed "${_failed} + 1")
		endif()
	endforeach()
endforeach()

message(STATUS "-- Total           : ${_total}")
message(STATUS "-- Failed          : ${_failed}")
if(_total EQUAL 0 OR _failed GREATER 0)
	message(FATAL_ERROR "pycp-aot-equiv: ${_failed} case(s) failed")
endif()
