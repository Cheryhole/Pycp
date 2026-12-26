# Post-install user environment setup for Pycp.
# Runs only when PYCP_INSTALL_ENV=ON (fixed into cmake_install.cmake at configure
# time by install(CODE)) and DESTDIR is not set.

if(NOT PYCP_INSTALL_ENV)
    return()
endif()

if(DEFINED ENV{DESTDIR} AND NOT "$ENV{DESTDIR}" STREQUAL "")
    message(STATUS "Pycp: DESTDIR is set; skipping user PATH modification.")
    return()
endif()

set(_pycp_prefix "${CMAKE_INSTALL_PREFIX}")
get_filename_component(_pycp_prefix "${_pycp_prefix}" ABSOLUTE)
set(_pycp_bin "${_pycp_prefix}/bin")

if(WIN32)
    file(TO_NATIVE_PATH "${_pycp_bin}" _pycp_bin)
    # Windows 下统一为反斜杠路径，避免 C:/prefix\bin 这类混合分隔符导致
    # 去重失配或误判。
    string(REGEX REPLACE "\\\\+$" "" _pycp_bin "${_pycp_bin}")

    find_program(PYCP_POWERSHELL NAMES powershell pwsh
        PATHS "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0"
              "$ENV{ProgramFiles}/PowerShell/7"
    )
    if(NOT PYCP_POWERSHELL)
        set(PYCP_POWERSHELL "$ENV{SystemRoot}/System32/WindowsPowerShell/v1.0/powershell.exe")
    endif()
    if(NOT EXISTS "${PYCP_POWERSHELL}")
        message(WARNING "Pycp: PowerShell not found; user PATH was not updated.")
        return()
    endif()

    # 通过环境变量传入目标目录，避免把带空格/反斜杠的路径嵌进 PowerShell 代码。
    set(ENV{PYCP_INSTALL_BIN} "${_pycp_bin}")
    set(_ps_script [==[
$bin = ([string]$env:PYCP_INSTALL_BIN).TrimEnd('\')
$cur = [string][Environment]::GetEnvironmentVariable('Path', 'User')
$segs = @($cur -split ';' | Where-Object { $_ })
$exists = @($segs | Where-Object { $_.TrimEnd('\') -ieq $bin }).Count -gt 0
if ($exists) {
    Write-Output 'UNCHANGED'
    exit 0
}
$segs += $bin
$newPath = ($segs -join ';')
[Environment]::SetEnvironmentVariable('Path', $newPath, 'User')
Add-Type -Namespace Pycp -Name EnvNotify -ErrorAction SilentlyContinue -MemberDefinition '[DllImport("user32.dll", SetLastError=true, CharSet=CharSet.Auto)] public static extern IntPtr SendMessageTimeout(IntPtr hWnd, uint Msg, IntPtr wParam, string lParam, uint fuFlags, uint uTimeout, out IntPtr lpdwResult);'
if ('Pycp.EnvNotify' -as [type]) {
    $res = [IntPtr]::Zero
    [void][Pycp.EnvNotify]::SendMessageTimeout([IntPtr]0xffff, 0x001A, [IntPtr]::Zero, 'Environment', 2, 1000, [ref]$res)
}
Write-Output 'CHANGED'
]==])
    execute_process(
        COMMAND "${PYCP_POWERSHELL}" -NoProfile -ExecutionPolicy Bypass -Command "${_ps_script}"
        RESULT_VARIABLE _env_result
        OUTPUT_VARIABLE _env_output
        ERROR_QUIET
    )
    unset(ENV{PYCP_INSTALL_BIN})
    string(STRIP "${_env_output}" _env_output)

    if(_env_result EQUAL 0 AND _env_output STREQUAL "CHANGED")
        message(STATUS "Pycp: added ${_pycp_bin} to the user PATH. Reopen the terminal to use it.")
    elseif(_env_result EQUAL 0 AND _env_output STREQUAL "UNCHANGED")
        message(STATUS "Pycp: ${_pycp_bin} is already in the user PATH.")
    else()
        message(WARNING "Pycp: failed to update user PATH; install completed anyway.")
    endif()
    return()
endif()

set(_home "$ENV{HOME}")
if(_home STREQUAL "")
    message(WARNING "Pycp: HOME is not set; user PATH was not updated.")
    return()
endif()

# 对写入 shell 双引号字符串的路径做转义，避免特殊字符破坏配置或被展开。
function(_pycp_escape_dq input output)
    set(_s "${input}")
    string(REPLACE "\\" "\\\\" _s "${_s}")
    string(REPLACE "\"" "\\\"" _s "${_s}")
    string(REPLACE "$" "\\$" _s "${_s}")
    string(REPLACE "`" "\\`" _s "${_s}")
    set(${output} "${_s}" PARENT_SCOPE)
endfunction()

get_filename_component(_shell_name "$ENV{SHELL}" NAME)
set(_is_fish FALSE)
if(_shell_name STREQUAL "zsh")
    set(_profile "${_home}/.zshrc")
elseif(_shell_name STREQUAL "bash")
    if(EXISTS "${_home}/.bash_profile")
        set(_profile "${_home}/.bash_profile")
    else()
        set(_profile "${_home}/.bashrc")
    endif()
elseif(_shell_name STREQUAL "fish")
    set(_is_fish TRUE)
    set(_profile "${_home}/.config/fish/config.fish")
else()
    set(_profile "${_home}/.profile")
endif()

_pycp_escape_dq("${_pycp_prefix}" _prefix_esc)
_pycp_escape_dq("${_pycp_bin}" _bin_esc)
if(_is_fish)
    set(_home_line "set -gx PYCP_HOME \"${_prefix_esc}\"")
    set(_path_line "set -gx PATH \"${_bin_esc}\" \$PATH")
else()
    set(_home_line "export PYCP_HOME=\"${_prefix_esc}\"")
    set(_path_line "export PATH=\"${_bin_esc}:\$PATH\"")
endif()

# 精确行去重：不做路径正则匹配，避免元字符误判或重复追加。
set(_has_home FALSE)
set(_has_path FALSE)
if(EXISTS "${_profile}")
    file(STRINGS "${_profile}" _lines)
    foreach(_line IN LISTS _lines)
        string(STRIP "${_line}" _trim)
        if(_trim STREQUAL _home_line)
            set(_has_home TRUE)
        endif()
        if(_trim STREQUAL _path_line)
            set(_has_path TRUE)
        endif()
    endforeach()
endif()

if(_has_home AND _has_path)
    message(STATUS "Pycp: ${_pycp_bin} is already configured in ${_profile}.")
    return()
endif()

if(_is_fish)
    get_filename_component(_fish_dir "${_profile}" DIRECTORY)
    file(MAKE_DIRECTORY "${_fish_dir}")
endif()

file(APPEND "${_profile}" "\n# Pycp SDK\n")
if(NOT _has_home)
    file(APPEND "${_profile}" "${_home_line}\n")
endif()
if(NOT _has_path)
    file(APPEND "${_profile}" "${_path_line}\n")
endif()
message(STATUS "Pycp: added PATH and PYCP_HOME to ${_profile}. Reopen the terminal to use it.")
