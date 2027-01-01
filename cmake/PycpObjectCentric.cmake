# =====================================================================
# PycpObjectCentric - VM/AOT 语义一致性专项（纯 cmake -P，无 sed/diff/bash）
# 比较退出码、归一化 stdout 与归一化 stderr，并要求 VM 输出 SEMANTICS PASS。
# =====================================================================

include("${CMAKE_CURRENT_LIST_DIR}/PycpTestEnv.cmake")

foreach(_req IN ITEMS PYCP CASE OUT_DIR PYCP_DIST WORK_DIR)
	if(NOT DEFINED ${_req} OR "${${_req}}" STREQUAL "")
		message(FATAL_ERROR "PycpObjectCentric: ${_req} is required.")
	endif()
endforeach()
if(NOT PYCP_CONFIG)
	set(PYCP_CONFIG "Release")
endif()
if(NOT LOG_DIR)
	set(LOG_DIR "${CMAKE_BINARY_DIR}/test-logs")
endif()
file(MAKE_DIRECTORY "${LOG_DIR}")
set(_log "${LOG_DIR}/vm_aot_consistency.log")

function(_pycp_normalize out_var text)
	string(REGEX REPLACE "\r\n" "\n" _t "${text}")
	string(REGEX REPLACE "\r" "\n" _t "${_t}")
	string(REGEX REPLACE "0x[0-9a-fA-F]+" "0xADDR" _t "${_t}")
	set(${out_var} "${_t}" PARENT_SCOPE)
endfunction()

# 1) VM 运行
execute_process(
	COMMAND "${PYCP}" "${CASE}"
	WORKING_DIRECTORY "${WORK_DIR}"
	RESULT_VARIABLE _vm_rc
	OUTPUT_VARIABLE _vm_out
	ERROR_VARIABLE _vm_err
	TIMEOUT 120
)
if(NOT _vm_rc EQUAL 0)
	message(FATAL_ERROR "PycpObjectCentric: VM failed (rc=${_vm_rc})\n${_vm_out}\n${_vm_err}")
endif()
string(FIND "${_vm_out}" "SEMANTICS PASS" _pos)
if(_pos EQUAL -1)
	message(FATAL_ERROR "PycpObjectCentric: VM output missing SEMANTICS PASS\n${_vm_out}")
endif()
_pycp_normalize(_vm_out_n "${_vm_out}")
_pycp_normalize(_vm_err_n "${_vm_err}")

# 2) AOT 生成 / 配置 / 构建 / 运行
get_filename_component(_out_parent "${OUT_DIR}" DIRECTORY)
file(MAKE_DIRECTORY "${_out_parent}")
file(REMOVE_RECURSE "${OUT_DIR}")
execute_process(
	COMMAND "${PYCP}" -m aot "${CASE}" "${OUT_DIR}"
	WORKING_DIRECTORY "${WORK_DIR}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _gen_out
	ERROR_VARIABLE _gen_err
	TIMEOUT 180
)
file(WRITE "${_log}" "== VM ==\nrc=${_vm_rc}\n${_vm_out}\n${_vm_err}\n== AOT generate (rc=${_rc}) ==\n${_gen_out}\n${_gen_err}\n")
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpObjectCentric: AOT generate failed\n${_gen_out}\n${_gen_err}")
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
file(APPEND "${_log}" "== AOT configure (rc=${_rc}) ==\n${_out}\n${_err}\n")
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpObjectCentric: AOT configure failed\n${_out}\n${_err}")
endif()

pycp_aot_build_jobs(_aot_jobs)
execute_process(
	COMMAND "${CMAKE_COMMAND}" --build "${_bld}" --config "${PYCP_CONFIG}" --parallel "${_aot_jobs}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _out
	ERROR_VARIABLE _err
	TIMEOUT 240
)
file(APPEND "${_log}" "== AOT build (rc=${_rc}) ==\n${_out}\n${_err}\n")
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpObjectCentric: AOT build failed\n${_out}\n${_err}")
endif()

get_filename_component(_case_name "${CASE}" NAME_WE)
pycp_find_built_exe(_exe "${_bld}" "${_case_name}" "${PYCP_CONFIG}")
if(NOT _exe)
	message(FATAL_ERROR "PycpObjectCentric: AOT executable not found (${_case_name})")
endif()

execute_process(
	COMMAND "${_exe}"
	WORKING_DIRECTORY "${_bld}"
	RESULT_VARIABLE _aot_rc
	OUTPUT_VARIABLE _aot_out
	ERROR_VARIABLE _aot_err
	TIMEOUT 120
)
file(APPEND "${_log}" "== AOT run (rc=${_aot_rc}) ==\n${_aot_out}\n${_aot_err}\n")
if(NOT _aot_rc EQUAL 0)
	message(FATAL_ERROR "PycpObjectCentric: AOT run failed (rc=${_aot_rc})\n${_aot_out}\n${_aot_err}")
endif()
_pycp_normalize(_aot_out_n "${_aot_out}")
_pycp_normalize(_aot_err_n "${_aot_err}")

if(NOT _vm_out_n STREQUAL _aot_out_n)
	message(FATAL_ERROR "PycpObjectCentric: stdout mismatch\nVM:\n${_vm_out_n}\nAOT:\n${_aot_out_n}")
endif()
if(NOT _vm_err_n STREQUAL _aot_err_n)
	message(FATAL_ERROR "PycpObjectCentric: stderr mismatch\nVM:\n${_vm_err_n}\nAOT:\n${_aot_err_n}")
endif()
