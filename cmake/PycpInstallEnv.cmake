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

set(_pycp_bin "${CMAKE_INSTALL_PREFIX}/bin")
get_filename_component(_pycp_bin "${_pycp_bin}" ABSOLUTE)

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

set(_shell "$ENV{SHELL}")
if(_shell MATCHES "zsh")
    set(_profile "${_home}/.zshrc")
elseif(_shell MATCHES "bash")
    set(_profile "${_home}/.bashrc")
else()
    set(_profile "${_home}/.profile")
endif()

set(_path_line "export PATH=\"${_pycp_bin}:\$PATH\"")
set(_home_line "export PYCP_HOME=\"${CMAKE_INSTALL_PREFIX}\"")

set(_content "")
if(EXISTS "${_profile}")
    file(READ "${_profile}" _content)
endif()
if(_content MATCHES "${_pycp_bin}")
    message(STATUS "Pycp: ${_pycp_bin} is already configured in ${_profile}.")
    return()
endif()

file(APPEND "${_profile}" "\n# Pycp SDK\n${_home_line}\n${_path_line}\n")
message(STATUS "Pycp: added PATH and PYCP_HOME to ${_profile}. Reopen the terminal to use it.")
