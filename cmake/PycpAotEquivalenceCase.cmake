# =====================================================================
# PycpAotEquivalenceCase - 单个 (case, mode, aot_mode) 等价性断言
# 由 CTest 逐用例调度；内部覆盖 shared/static 两种链接模式，输出/退出码
# 归一化规则与历史 PycpAotEquivalence.cmake 保持一致。
# XFAIL=1 时：有差异视为通过，无差异视为 XPASS 失败（与既有治理一致）。
# =====================================================================

include("${CMAKE_CURRENT_LIST_DIR}/PycpTestEnv.cmake")

foreach(_req IN ITEMS PYCP PYCP_DIST CASE_ABS MODE AOT_MODE OUT_DIR LOG_DIR)
	if(NOT DEFINED ${_req} OR "${${_req}}" STREQUAL "")
		message(FATAL_ERROR "PycpAotEquivalenceCase: ${_req} is required.")
	endif()
endforeach()
if(NOT PYCP_CONFIG)
	set(PYCP_CONFIG "Release")
endif()
file(MAKE_DIRECTORY "${LOG_DIR}")

get_filename_component(_case_dir "${CASE_ABS}" DIRECTORY)
get_filename_component(_case_name "${CASE_ABS}" NAME_WE)

function(_pycp_normalize out_var text)
	string(REGEX REPLACE "\r\n" "\n" _t "${text}")
	string(REGEX REPLACE "\r" "\n" _t "${_t}")
	string(REGEX REPLACE "0x[0-9a-fA-F]+" "0xADDR" _t "${_t}")
	set(${out_var} "${_t}" PARENT_SCOPE)
endfunction()

# 解释器基准
execute_process(
	COMMAND "${PYCP}" "${CASE_ABS}"
	WORKING_DIRECTORY "${_case_dir}"
	RESULT_VARIABLE _vm_rc
	OUTPUT_VARIABLE _vm_out
	ERROR_VARIABLE _vm_err
	TIMEOUT 120
)
_pycp_normalize(_vm_out_n "${_vm_out}")
_pycp_normalize(_vm_err_n "${_vm_err}")

pycp_subproject_config_args(_cfg_args)

get_filename_component(_out_parent "${OUT_DIR}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_parent}")
file(REMOVE_RECURSE "${OUT_DIR}")
set(_emit_args "--compile-runtime=${MODE}" "--mode=${AOT_MODE}")
if(MODE STREQUAL "static")
	list(APPEND _emit_args "--compile-modules=static")
endif()

execute_process(
	COMMAND "${PYCP}" -m aot "${CASE_ABS}" "${OUT_DIR}" ${_emit_args}
	WORKING_DIRECTORY "${_case_dir}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _gen_out
	ERROR_VARIABLE _gen_err
	TIMEOUT 180
)
if(LOG_NAME)
	set(_log_name "${LOG_NAME}")
else()
	set(_log_name "equiv_${_case_name}_${MODE}_${AOT_MODE}")
endif()
string(REGEX REPLACE "[^A-Za-z0-9_.-]" "_" _log_name "${_log_name}")
set(_log "${LOG_DIR}/${_log_name}.log")
file(WRITE "${_log}" "case=${CASE_ABS} mode=${MODE} aot_mode=${AOT_MODE}\n== VM (rc=${_vm_rc}) ==\n${_vm_out}\n${_vm_err}\n== generate (rc=${_rc}) ==\n${_gen_out}\n${_gen_err}\n")
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpAotEquivalenceCase: AOT generate failed (${CASE_ABS} ${MODE})\n${_gen_out}\n${_gen_err}")
endif()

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
	message(FATAL_ERROR "PycpAotEquivalenceCase: configure failed\n${_out}\n${_err}")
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
	message(FATAL_ERROR "PycpAotEquivalenceCase: build failed\n${_out}\n${_err}")
endif()

pycp_find_built_exe(_exe "${_bld}" "${_case_name}" "${PYCP_CONFIG}")
if(NOT _exe)
	message(FATAL_ERROR "PycpAotEquivalenceCase: executable not found (${_case_name})")
endif()

execute_process(
	COMMAND "${_exe}"
	WORKING_DIRECTORY "${_bld}"
	RESULT_VARIABLE _aot_rc
	OUTPUT_VARIABLE _aot_out
	ERROR_VARIABLE _aot_err
	TIMEOUT 120
)
file(APPEND "${_log}" "== run (rc=${_aot_rc}) ==\n${_aot_out}\n${_aot_err}\n")
_pycp_normalize(_aot_out_n "${_aot_out}")
_pycp_normalize(_aot_err_n "${_aot_err}")

set(_diff FALSE)
if(NOT _vm_rc EQUAL _aot_rc OR NOT _vm_out_n STREQUAL _aot_out_n OR NOT _vm_err_n STREQUAL _aot_err_n)
	set(_diff TRUE)
endif()

if(XFAIL)
	if(_diff)
		message(STATUS "[XFAIL] ${_case_name} [${MODE}/${AOT_MODE}]")
	else()
		message(FATAL_ERROR "PycpAotEquivalenceCase: XPASS (difference disappeared) for ${CASE_ABS} [${MODE}/${AOT_MODE}]")
	endif()
elseif(_diff)
	message(FATAL_ERROR
		"PycpAotEquivalenceCase: mismatch for ${CASE_ABS} [${MODE}/${AOT_MODE}]\n"
		"  rc: vm=${_vm_rc} aot=${_aot_rc}\n"
		"  stdout vm:\n${_vm_out_n}\n  stdout aot:\n${_aot_out_n}\n"
		"  stderr vm:\n${_vm_err_n}\n  stderr aot:\n${_aot_err_n}\n"
		"  log: ${_log}")
else()
	message(STATUS "[PASS] ${_case_name} [${MODE}/${AOT_MODE}]")
endif()
