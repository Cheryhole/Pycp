# =====================================================================
# macOS 安装后 ad-hoc 重签脚本（install(SCRIPT) 在安装期执行）
# ---------------------------------------------------------------------
# CMake 安装规则会用 install_name_tool 把构建期 rpath 改为 @loader_path，
# 这会破坏 Apple Silicon 要求的 Mach-O 代码签名，未重签的 pycp/dylib 会被
# 内核拒绝启动。此处对全部已安装二进制执行 ad-hoc 重签。
# =====================================================================

set(_pycp_prefix "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}")
set(_pycp_sign_files "")
foreach(_pattern
        "/bin/pycp"
        "/lib/*.dylib"
        "/bin/stdlib/*.dylib")
    file(GLOB _matched "${_pycp_prefix}${_pattern}")
    if(_matched)
        list(APPEND _pycp_sign_files ${_matched})
    endif()
endforeach()

list(LENGTH _pycp_sign_files _pycp_sign_count)
if(_pycp_sign_count EQUAL 0)
    message(WARNING "Pycp codesign: no installed Mach-O binaries found under ${_pycp_prefix}")
endif()

foreach(_f IN LISTS _pycp_sign_files)
    if(IS_SYMLINK "${_f}")
        continue()
    endif()
    execute_process(
        COMMAND /usr/bin/codesign --force --sign - "${_f}"
        RESULT_VARIABLE _rc
        ERROR_VARIABLE _err
    )
    if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Pycp codesign failed for ${_f}: ${_err}")
    endif()
endforeach()
