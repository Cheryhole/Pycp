# =====================================================================
# PycpAotCase - 单个 AOT 项目的生成/配置/构建/运行断言（纯 cmake -P）
# 参数：
#   PYCP, ENTRY, OUT_DIR, EXE_NAME, PYCP_DIST, WORK_DIR, LOG_NAME
#   EXTRA_ARGS ('|' 分隔), EXPECT, EXPECT_FAIL
#   REQUIRE_SOURCE_CONTAINS / REQUIRE_SOURCE_NOT_CONTAINS ('|' 分隔)
#   REQUIRE_GENERATED_CMAKE_CONTAINS ('|' 分隔)
#   CMAKE_GENERATOR / CMAKE_C(XX)_COMPILER / PYCP_CONFIG 等由测试入口透传
# =====================================================================

include("${CMAKE_CURRENT_LIST_DIR}/PycpTestEnv.cmake")

foreach(_req IN ITEMS PYCP ENTRY OUT_DIR EXE_NAME PYCP_DIST WORK_DIR)
	if(NOT DEFINED ${_req} OR "${${_req}}" STREQUAL "")
		message(FATAL_ERROR "PycpAotCase: ${_req} is required.")
	endif()
endforeach()
if(NOT LOG_DIR)
	set(LOG_DIR "${CMAKE_BINARY_DIR}/test-logs")
endif()
if(NOT PYCP_CONFIG)
	set(PYCP_CONFIG "Release")
endif()
file(MAKE_DIRECTORY "${LOG_DIR}")
set(_log "${LOG_DIR}/${LOG_NAME}.log")

set(_gen_args "-m|aot|${ENTRY}|${OUT_DIR}")
if(EXTRA_ARGS)
	string(REPLACE "|" ";" _extra "${EXTRA_ARGS}")
	list(APPEND _gen_args ${_extra})
endif()
string(REPLACE "|" ";" _gen_args "${_gen_args}")

get_filename_component(_out_parent "${OUT_DIR}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_parent}")
file(REMOVE_RECURSE "${OUT_DIR}")
execute_process(
	COMMAND "${PYCP}" ${_gen_args}
	WORKING_DIRECTORY "${WORK_DIR}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _out
	ERROR_VARIABLE _err
	TIMEOUT 180
)
file(WRITE "${_log}" "== generate (rc=${_rc}) ==\n${_out}\n${_err}\n")
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpAotCase: generate failed (${ENTRY})\n${_out}\n${_err}")
endif()

# 生成代码 / 生成 CMakeLists 文本断言（如 Reset 入口、静态模块直接初始化、模式注释）
if(REQUIRE_SOURCE_CONTAINS OR REQUIRE_SOURCE_NOT_CONTAINS)
	set(_main_gen "${OUT_DIR}/__pycp_main.gen.cpp")
	if(NOT EXISTS "${_main_gen}")
		message(FATAL_ERROR "PycpAotCase: missing ${_main_gen}")
	endif()
	file(READ "${_main_gen}" _main_src)
	if(REQUIRE_SOURCE_CONTAINS)
		string(REPLACE "|" ";" _needles "${REQUIRE_SOURCE_CONTAINS}")
		foreach(_s IN LISTS _needles)
			string(FIND "${_main_src}" "${_s}" _pos)
			if(_pos EQUAL -1)
				message(FATAL_ERROR "PycpAotCase: generated source missing '${_s}'")
			endif()
		endforeach()
	endif()
	if(REQUIRE_SOURCE_NOT_CONTAINS)
		string(REPLACE "|" ";" _forbids "${REQUIRE_SOURCE_NOT_CONTAINS}")
		foreach(_s IN LISTS _forbids)
			string(FIND "${_main_src}" "${_s}" _pos)
			if(NOT _pos EQUAL -1)
				message(FATAL_ERROR "PycpAotCase: generated source contains forbidden '${_s}'")
			endif()
		endforeach()
	endif()
endif()
if(REQUIRE_GENERATED_CMAKE_CONTAINS)
	file(READ "${OUT_DIR}/CMakeLists.txt" _cmake_src)
	string(REPLACE "|" ";" _needles "${REQUIRE_GENERATED_CMAKE_CONTAINS}")
	foreach(_s IN LISTS _needles)
		string(FIND "${_cmake_src}" "${_s}" _pos)
		if(_pos EQUAL -1)
			message(FATAL_ERROR "PycpAotCase: generated CMakeLists missing '${_s}'")
		endif()
	endforeach()
endif()

pycp_subproject_config_args(_cfg_args)
set(_bld "${OUT_DIR}/bld")
execute_process(
	COMMAND "${CMAKE_COMMAND}" -S "${OUT_DIR}" -B "${_bld}" ${_cfg_args}
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _out
	ERROR_VARIABLE _err
	TIMEOUT 180
)
file(APPEND "${_log}" "== configure (rc=${_rc}) ==\n${_out}\n${_err}\n")
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpAotCase: configure failed (${ENTRY})\n${_out}\n${_err}")
endif()

pycp_aot_build_jobs(_aot_jobs)
execute_process(
	COMMAND "${CMAKE_COMMAND}" --build "${_bld}" --config "${PYCP_CONFIG}" --parallel "${_aot_jobs}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _out
	ERROR_VARIABLE _err
	TIMEOUT 240
)
file(APPEND "${_log}" "== build (rc=${_rc}) ==\n${_out}\n${_err}\n")
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpAotCase: build failed (${ENTRY})\n${_out}\n${_err}")
endif()

pycp_find_built_exe(_exe "${_bld}" "${EXE_NAME}" "${PYCP_CONFIG}")
if(NOT _exe)
	message(FATAL_ERROR "PycpAotCase: executable not found for ${EXE_NAME} in ${_bld}")
endif()

execute_process(
	COMMAND "${_exe}"
	WORKING_DIRECTORY "${_bld}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _out
	ERROR_VARIABLE _err
	TIMEOUT 120
)
file(APPEND "${_log}" "== run (rc=${_rc}) ==\n${_out}\n${_err}\n")
set(_all "${_out}\n${_err}")

if(EXPECT_FAIL)
	if(_rc EQUAL 0)
		message(FATAL_ERROR "PycpAotCase: expected failure but rc=0 (${ENTRY})\n${_all}")
	endif()
	string(REPLACE "|" ";" _needles "${EXPECT_FAIL}")
	foreach(_needle IN LISTS _needles)
		string(FIND "${_all}" "${_needle}" _pos)
		if(_pos EQUAL -1)
			message(FATAL_ERROR "PycpAotCase: expected failure text '${_needle}' not found\n${_all}")
		endif()
	endforeach()
	if(EXPECT_FAIL_FORBID)
		string(REPLACE "|" ";" _bad_list "${EXPECT_FAIL_FORBID}")
		foreach(_bad IN LISTS _bad_list)
			string(FIND "${_err}" "${_bad}" _pos)
			if(NOT _pos EQUAL -1)
				message(FATAL_ERROR "PycpAotCase: forbidden stderr text '${_bad}' found\n${_err}")
			endif()
		endforeach()
	endif()
else()
	if(NOT _rc EQUAL 0)
		message(FATAL_ERROR "PycpAotCase: unexpected exit code ${_rc} (${ENTRY})\n${_all}")
	endif()
	if(EXPECT)
		string(FIND "${_all}" "${EXPECT}" _pos)
		if(_pos EQUAL -1)
			message(FATAL_ERROR "PycpAotCase: expected '${EXPECT}' not found\n${_all}")
		endif()
	endif()
endif()
