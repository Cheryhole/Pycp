# Post-install user environment setup for Pycp.
# Runs only when PYCP_INSTALL_ENV=ON and DESTDIR is not set.

if(NOT PYCP_INSTALL_ENV)
    return()
endif()

if(DEFINED ENV{DESTDIR} AND NOT "$ENV{DESTDIR}" STREQUAL "")
    message(STATUS "Pycp: DESTDIR is set; skipping user PATH modification.")
    return()
endif()

set(_pycp_bin "${CMAKE_INSTALL_PREFIX}/bin")
if(WIN32)
    set(_pycp_bin "${CMAKE_INSTALL_PREFIX}\\bin")
endif()

if(WIN32)
    find_program(PYCP_POWERSHELL NAMES powershell pwsh)
    if(NOT PYCP_POWERSHELL)
        message(WARNING "Pycp: PowerShell not found; user PATH was not updated.")
        return()
    endif()
    execute_process(
        COMMAND "${PYCP_POWERSHELL}" -NoProfile -Command
            "$p=[Environment]::GetEnvironmentVariable('Path','User'); if ($p -notlike '*${_pycp_bin}*') { [Environment]::SetEnvironmentVariable('Path', ($p + ';${_pycp_bin}'), 'User') }"
        RESULT_VARIABLE _env_result
        OUTPUT_QUIET
        ERROR_QUIET
    )
    if(_env_result EQUAL 0)
        message(STATUS "Pycp: added ${_pycp_bin} to the user PATH. Reopen the terminal to use it.")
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
