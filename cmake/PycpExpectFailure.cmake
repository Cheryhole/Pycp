# =====================================================================
# PycpExpectFailure - CTest 失败断言辅助（纯 cmake -P，无 shell 依赖）
# 断言非零退出码（或 EXPECT_RC）+ 必须包含 EXPECT + 禁止包含 FORBID。
# 参数同 PycpExpectSuccess，ARGS 使用 '|' 分隔。
# =====================================================================

if(NOT PYCP)
	message(FATAL_ERROR "PycpExpectFailure: PYCP is required.")
endif()
if(NOT WORK_DIR)
	set(WORK_DIR "${CMAKE_CURRENT_BINARY_DIR}")
endif()
if(NOT TIMEOUT)
	set(TIMEOUT 120)
endif()

set(_args "")
if(NOT "${ARGS}" STREQUAL "")
	string(REPLACE "|" ";" _args "${ARGS}")
endif()

if(PRE_COPY_SRC AND PRE_COPY_DST)
	get_filename_component(_dst_dir "${PRE_COPY_DST}" DIRECTORY)
	file(MAKE_DIRECTORY "${_dst_dir}")
	if(NOT EXISTS "${PRE_COPY_SRC}")
		message(FATAL_ERROR "PycpExpectFailure: PRE_COPY_SRC missing: ${PRE_COPY_SRC}")
	endif()
	execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PRE_COPY_SRC}" "${PRE_COPY_DST}" RESULT_VARIABLE _copy_rc)
	if(NOT _copy_rc EQUAL 0)
		message(FATAL_ERROR "PycpExpectFailure: PRE_COPY failed (${_copy_rc})")
	endif()
endif()

execute_process(
	COMMAND "${PYCP}" ${_args}
	WORKING_DIRECTORY "${WORK_DIR}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _out
	ERROR_VARIABLE _err
	TIMEOUT ${TIMEOUT}
)
set(_all "${_out}\n${_err}")

if(LOG_DIR)
	file(MAKE_DIRECTORY "${LOG_DIR}")
	if(LOG_NAME)
		set(_case_name "${LOG_NAME}")
	else()
		get_filename_component(_case_name "${ARGS}" NAME)
		if(_case_name STREQUAL "" OR _case_name STREQUAL ".")
			set(_case_name "failure")
		endif()
	endif()
	# 使用稳定且 Windows 合法的测试标识作为日志名，保留原始命令行参数在内容中。
	string(REGEX REPLACE "[^A-Za-z0-9_.-]" "_" _case_name "${_case_name}")
	file(WRITE "${LOG_DIR}/${_case_name}.log"
		"rc=${_rc}\n--- args ---\n${ARGS}\n--- stdout ---\n${_out}\n--- stderr ---\n${_err}\n")
endif()

if(EXPECT_RC)
	if(NOT _rc EQUAL EXPECT_RC)
		message(FATAL_ERROR "PycpExpectFailure: expected rc=${EXPECT_RC}, got ${_rc}\n${_all}")
	endif()
elseif(_rc EQUAL 0)
	message(FATAL_ERROR "PycpExpectFailure: expected non-zero exit code, got 0\n${_all}")
endif()

set(_expects "")
if(NOT "${EXPECT}" STREQUAL "")
	string(REPLACE "|" ";" _expects "${EXPECT}")
endif()
foreach(_needle IN LISTS _expects)
	string(FIND "${_all}" "${_needle}" _pos)
	if(_pos EQUAL -1)
		message(FATAL_ERROR "PycpExpectFailure: expected substring not found: '${_needle}'\n${_all}")
	endif()
endforeach()

set(_forbids "")
if(NOT "${FORBID}" STREQUAL "")
	string(REPLACE "|" ";" _forbids "${FORBID}")
endif()
foreach(_bad IN LISTS _forbids)
	string(FIND "${_all}" "${_bad}" _pos)
	if(NOT _pos EQUAL -1)
		message(FATAL_ERROR "PycpExpectFailure: forbidden substring found: '${_bad}'\n${_all}")
	endif()
endforeach()
