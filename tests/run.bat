@echo off
setlocal EnableExtensions
rem =====================================================================
rem run.bat - Windows native build / test launcher
rem   Builds with CMake + MinGW Makefiles (UCRT64), then runs the unified
rem   test suite, VM/AOT consistency check and debug/release AOT
rem   equivalence when MSYS2 / Git Bash is available.
rem
rem Usage:
rem   run.bat                 full build + tests (falls back to smoke test
rem                           when bash is not present)
rem   run.bat --build-only    configure + build only
rem   run.bat --smoke         configure + build + `pycp.exe --help`
rem
rem Optional environment variables:
rem   MSYS2_ROOT              MSYS2 install root (default C:\msys64)
rem   CMAKE_GENERATOR         CMake generator (default "MinGW Makefiles")
rem   BISON_EXECUTABLE        explicit path to bison.exe
rem   FLEX_EXECUTABLE         explicit path to flex.exe
rem   JOBS                    parallel build jobs (default NUMBER_OF_PROCESSORS)
rem =====================================================================

rem run.bat lives next to tests/run.sh; ROOT is the repository root.
set "ROOT=%~dp0.."
for %%I in ("%ROOT%") do set "ROOT=%%~fI"
cd /d "%ROOT%" || goto :fail

set "MODE=full"
if /i "%~1"=="--build-only" set "MODE=build"
if /i "%~1"=="--smoke" set "MODE=smoke"
if "%JOBS%"=="" set "JOBS=%NUMBER_OF_PROCESSORS%"
if "%JOBS%"=="" set "JOBS=2"
if "%CMAKE_GENERATOR%"=="" set "CMAKE_GENERATOR=MinGW Makefiles"
if "%MSYS2_ROOT%"=="" set "MSYS2_ROOT=C:\msys64"

rem MSYS2 UCRT64 toolchain + built binaries on PATH (native Windows).
set "PATH=%MSYS2_ROOT%\ucrt64\bin;%MSYS2_ROOT%\usr\bin;%ROOT%\build;%ROOT%\build\dist;%ROOT%\build\dist\lib;%ROOT%\build\backend;%PATH%"

set "CMAKE_ARGS=-S . -B build -G "%CMAKE_GENERATOR%" -DCMAKE_BUILD_TYPE=Release -DPYCP_INSTALL_ENV=OFF"
if defined BISON_EXECUTABLE set "CMAKE_ARGS=%CMAKE_ARGS% -DBISON_EXECUTABLE=%BISON_EXECUTABLE%"
if defined FLEX_EXECUTABLE set "CMAKE_ARGS=%CMAKE_ARGS% -DFLEX_EXECUTABLE=%FLEX_EXECUTABLE%"

echo [run.bat] Configure: cmake %CMAKE_ARGS%
cmake %CMAKE_ARGS% || goto :fail

echo [run.bat] Build (jobs=%JOBS%)
cmake --build build --parallel %JOBS% || goto :fail
if not exist "build\pycp.exe" (
    echo [run.bat] ERROR: build\pycp.exe not found.
    goto :fail
)

set "RC=0"
if /i "%MODE%"=="build" goto :done

echo [run.bat] Smoke: pycp.exe --help
"build\pycp.exe" --help >nul || goto :fail
if /i "%MODE%"=="smoke" goto :done

rem Locate bash for tests/run.sh (MSYS2 UCRT64 first, then Git Bash, then PATH).
set "BASH="
if exist "%MSYS2_ROOT%\usr\bin\bash.exe" set "BASH=%MSYS2_ROOT%\usr\bin\bash.exe"
if not defined BASH if exist "C:\Program Files\Git\bin\bash.exe" set "BASH=C:\Program Files\Git\bin\bash.exe"
if not defined BASH for %%B in (bash.exe) do if not "%%~$PATH:B"=="" set "BASH=%%~$PATH:B"

if not defined BASH (
    echo [run.bat] Bash not found; skipped unified tests / equivalence.
    echo [run.bat] Install MSYS2 UCRT64 or Git Bash to run the full suite.
    goto :done
)

echo [run.bat] Bash: %BASH%
set "ROOT_MSYS=%ROOT:\=/%"
for /f "usebackq delims=" %%P in (`"%BASH%" -lc "cygpath -u '%ROOT%'"`) do set "ROOT_MSYS=%%P"

set "PYCP_TEST_LOG_DIR=%ROOT%\build\test-logs"
if not exist "%PYCP_TEST_LOG_DIR%" mkdir "%PYCP_TEST_LOG_DIR%"

echo [run.bat] Unified test suite
"%BASH%" -lc "cd '%ROOT_MSYS%' && bash tests/run.sh" || goto :fail

echo [run.bat] VM/AOT semantic consistency
"%BASH%" -lc "cd '%ROOT_MSYS%' && bash tests/fixtures/object_centric/run.sh" || goto :fail

echo [run.bat] AOT equivalence (debug)
cmake -S . -B build -DPYCP_EQUIV_JOBS=1 || goto :fail
cmake --build build --parallel %JOBS% --target pycp-aot-equiv || goto :fail

echo [run.bat] AOT equivalence (release)
cmake --build build --parallel %JOBS% --target pycp-aot-equiv-release || goto :fail

goto :done

:fail
set "RC=1"
echo [run.bat] FAILED (rc=%RC%)

:done
endlocal & exit /b %RC%
