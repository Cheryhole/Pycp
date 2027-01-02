# =====================================================================
# PycpPackage - 将命名分发目录打包为平台归档并生成 SHA256（纯 cmake -P）
# 参数：
#   PACKAGE_DIR     分发目录（pycp-<version>-<platform>-<arch>-<compiler>）
#   PACKAGE_ARCHIVE 归档完整路径；为空表示本配置不打包（多配置 Debug）
#   PACKAGE_FORMAT  zip | gz
#   PACKAGE_SHA256  SHA256 校验文件输出路径
# 归档内部顶层目录与分发目录同名；不依赖 GNU/BSD tar 特有参数。
# =====================================================================

cmake_minimum_required(VERSION 3.15)

if(NOT PACKAGE_ARCHIVE)
	message(STATUS "pycp-package: no archive for this configuration; skip packaging.")
	return()
endif()

foreach(_req IN ITEMS PACKAGE_DIR PACKAGE_FORMAT PACKAGE_SHA256)
	if(NOT DEFINED ${_req} OR "${${_req}}" STREQUAL "")
		message(FATAL_ERROR "PycpPackage: ${_req} is required.")
	endif()
endforeach()

foreach(_must IN ITEMS stdlib BUILD_INFO.txt)
	if(NOT EXISTS "${PACKAGE_DIR}/${_must}")
		message(FATAL_ERROR "PycpPackage: distribution directory is incomplete, missing '${_must}' in ${PACKAGE_DIR}")
	endif()
endforeach()
if(NOT EXISTS "${PACKAGE_DIR}/pycp" AND NOT EXISTS "${PACKAGE_DIR}/pycp.exe")
	message(FATAL_ERROR "PycpPackage: distribution directory is incomplete, missing pycp executable in ${PACKAGE_DIR}")
endif()

get_filename_component(_pkg_name "${PACKAGE_DIR}" NAME)
get_filename_component(_pkg_parent "${PACKAGE_DIR}" DIRECTORY)
get_filename_component(_archive_name "${PACKAGE_ARCHIVE}" NAME)

# 旧产物一律重建：失败或被删除前不允许存在看似成功的旧归档。
if(EXISTS "${PACKAGE_ARCHIVE}")
	file(REMOVE "${PACKAGE_ARCHIVE}")
endif()
if(EXISTS "${PACKAGE_SHA256}")
	file(REMOVE "${PACKAGE_SHA256}")
endif()

if(PACKAGE_FORMAT STREQUAL "zip")
	set(_tar_args cf "--format=zip")
else()
	set(_tar_args czf)
endif()

message(STATUS "pycp-package: creating ${_archive_name} (top-level: ${_pkg_name}/)")
execute_process(
	COMMAND "${CMAKE_COMMAND}" -E tar ${_tar_args} "${PACKAGE_ARCHIVE}" "${_pkg_name}"
	WORKING_DIRECTORY "${_pkg_parent}"
	RESULT_VARIABLE _rc
	OUTPUT_VARIABLE _out
	ERROR_VARIABLE _err
)
if(NOT _rc EQUAL 0)
	message(FATAL_ERROR "PycpPackage: archive creation failed (rc=${_rc})\n${_out}\n${_err}")
endif()
if(NOT EXISTS "${PACKAGE_ARCHIVE}")
	message(FATAL_ERROR "PycpPackage: archive was not created: ${PACKAGE_ARCHIVE}")
endif()

file(SHA256 "${PACKAGE_ARCHIVE}" _sum)
# 兼容 `shasum -a 256 -c` / `sha256sum -c`：两空格 + 归档文件名。
file(WRITE "${PACKAGE_SHA256}" "${_sum}  ${_archive_name}\n")
message(STATUS "pycp-package: ${_archive_name} OK (sha256=${_sum})")
