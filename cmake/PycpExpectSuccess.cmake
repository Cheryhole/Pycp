# =====================================================================
# PycpExpectSuccess - CTest 成功断言辅助（纯 cmake -P，无 shell 依赖）
# 参数：
#   PYCP                 解释器绝对路径
#   CMD_ARGS             主命令参数（'|' 分隔，如 "-m|aot|--help"）
#   FIRST_ARGS            可选前置命令参数（如 "-c|case.pycp|-o|out.cpycp"）
#   WORK_DIR             工作目录（默认当前目录）
#   STDIN_FILE            可选 stdin 重定向文件
#   EXPECT                可选必须出现的子串（stdout+stderr 合并）
#   EXPECT_EXACT          可选 stdout 精确匹配（去除尾部换行）
#   EXPECT_FILE           可选读取该文件检查 EXPECT_FILE_CONTAINS
#   EXPECT_FILE_CONTAINS  可选文件内容必须包含的子串
#   FORBID                可选禁止出现的子串（'|' 分隔）
#   TIMEOUT               可选超时秒数（默认 120）
#   LOG_DIR               可选日志目录
# =====================================================================

if(NOT PYCP)
	message(FATAL_ERROR "PycpExpectSuccess: PYCP is required.")
endif()
if(NOT WORK_DIR)
	set(WORK_DIR "${CMAKE_CURRENT_BINARY_DIR}")
endif()
if(NOT TIMEOUT)
	set(TIMEOUT 120)
endif()

function(_pycp_split out_var value)
	set(_items "")
	if(NOT "${value}" STREQUAL "")
		string(REPLACE "|" ";" _items "${value}")
	endif()
	set(${out_var} "${_items}" PARENT_SCOPE)
endfunction()

function(_pycp_run exe args stdin_file out_var err_var rc_var)
	set(_input_arg "")
	if(NOT "${stdin_file}" STREQUAL "")
		set(_input_arg "INPUT_FILE;${stdin_file}")
	endif()
	execute_process(
		COMMAND "${exe}" ${args}
		WORKING_DIRECTORY "${WORK_DIR}"
		${_input_arg}
		RESULT_VARIABLE _rc
		OUTPUT_VARIABLE _out
		ERROR_VARIABLE _err
		TIMEOUT ${TIMEOUT}
	)
	set(${out_var} "${_out}" PARENT_SCOPE)
	set(${err_var} "${_err}" PARENT_SCOPE)
	set(${rc_var} "${_rc}" PARENT_SCOPE)
endfunction()

_pycp_split(_first_args "${FIRST_ARGS}")
_pycp_split(_main_args "${CMD_ARGS}")

set(_out "")
set(_err "")
set(_rc 0)
if(_first_args)
	_pycp_run("${PYCP}" "${_first_args}" "" _out _err _rc)
	if(NOT _rc EQUAL 0)
		message(FATAL_ERROR "PycpExpectSuccess: first command failed (rc=${_rc})\n${_out}\n${_err}")
	endif()
endif()

if(PRE_COPY_SRC AND PRE_COPY_DST)
	get_filename_component(_dst_dir "${PRE_COPY_DST}" DIRECTORY)
	file(MAKE_DIRECTORY "${_dst_dir}")
	if(NOT EXISTS "${PRE_COPY_SRC}")
		message(FATAL_ERROR "PycpExpectSuccess: PRE_COPY_SRC missing: ${PRE_COPY_SRC}")
	endif()
	execute_process(COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${PRE_COPY_SRC}" "${PRE_COPY_DST}" RESULT_VARIABLE _copy_rc)
	if(NOT _copy_rc EQUAL 0)
		message(FATAL_ERROR "PycpExpectSuccess: PRE_COPY failed (${_copy_rc})")
	endif()
endif()

if(_main_args OR STDIN_FILE OR RUN_MAIN)
	_pycp_run("${PYCP}" "${_main_args}" "${STDIN_FILE}" _out _err _rc)
endif()

set(_all "${_out}\n${_err}")
if(LOG_DIR)
	file(MAKE_DIRECTORY "${LOG_DIR}")
	if(LOG_NAME)
		set(_case_name "${LOG_NAME}")
	else()
		get_filename_component(_case_name "${CMD_ARGS}" NAME)
		if(_case_name STREQUAL "" OR _case_name STREQUAL ".")
			set(_case_name "case")
		endif()
	endif()
	# Windows 文件名禁用 |、:、*、?、"、<、>、\ 等字符；只保留安全字符集，
	# 原始 CMD_ARGS / FIRST_ARGS 完整记录在日志内容中，不丢失诊断信息。
	string(REGEX REPLACE "[^A-Za-z0-9_.-]" "_" _case_name "${_case_name}")
	file(WRITE "${LOG_DIR}/${_case_name}.log"
		"rc=${_rc}\n--- args ---\n${CMD_ARGS}\n--- first args ---\n${FIRST_ARGS}\n--- stdout ---\n${_out}\n--- stderr ---\n${_err}\n")
endif()

if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpExpectSuccess: unexpected exit code ${_rc}\n${_all}")
endif()

if(EXPECT)
	string(FIND "${_all}" "${EXPECT}" _pos)
	if(_pos EQUAL -1)
		message(FATAL_ERROR "PycpExpectSuccess: expected substring not found: '${EXPECT}'\n${_all}")
	endif()
endif()

if(EXPECT_EXACT)
	string(STRIP "${_out}" _out_trimmed)
	if(NOT _out_trimmed STREQUAL EXPECT_EXACT)
		message(FATAL_ERROR "PycpExpectSuccess: expected exact stdout '${EXPECT_EXACT}', got '${_out_trimmed}'")
	endif()
endif()

if(EXPECT_FILE_CONTAINS)
	if(NOT EXPECT_FILE)
		message(FATAL_ERROR "PycpExpectSuccess: EXPECT_FILE required for EXPECT_FILE_CONTAINS.")
	endif()
	file(READ "${EXPECT_FILE}" _file_content)
	string(REPLACE "|" ";" _file_needles "${EXPECT_FILE_CONTAINS}")
	foreach(_needle IN LISTS _file_needles)
		string(FIND "${_file_content}" "${_needle}" _pos)
		if(_pos EQUAL -1)
			message(FATAL_ERROR "PycpExpectSuccess: expected '${_needle}' in ${EXPECT_FILE}")
		endif()
	endforeach()
endif()

_pycp_split(_forbid_list "${FORBID}")
foreach(_bad IN LISTS _forbid_list)
	string(FIND "${_all}" "${_bad}" _pos)
	if(NOT _pos EQUAL -1)
		message(FATAL_ERROR "PycpExpectSuccess: forbidden substring found: '${_bad}'\n${_all}")
	endif()
endforeach()
