@echo off
setlocal EnableExtensions
rem =====================================================================
rem tests/run.bat - Windows native build / test launcher (no bash, no run.sh)
rem
rem Uses native CMake + MinGW Makefiles (UCRT64), pycp.exe, and the CMake
rem AOT equivalence targets. VM entry cases are driven from
rem tests/equiv_manifest.txt; optional C/C++ selftests run when g++/gcc is
rem available.
rem
rem Usage:
rem   run.bat                 full build + native tests
rem   run.bat --build-only    configure + build only
rem   run.bat --smoke         configure + build + pycp.exe --help
rem
rem Optional environment variables:
rem   MSYS2_ROOT              MSYS2 install root (default C:\msys64)
rem   CMAKE_GENERATOR         CMake generator (default "MinGW Makefiles")
rem   BISON_EXECUTABLE        explicit path to bison.exe
rem   FLEX_EXECUTABLE         explicit path to flex.exe
rem   JOBS                    parallel build jobs (default NUMBER_OF_PROCESSORS)
rem   PYCP_SKIP_EQUIV=1       skip cmake AOT equivalence targets
rem =====================================================================

rem run.bat lives in tests/; ROOT is the repository root.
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

set "PATH=%MSYS2_ROOT%\ucrt64\bin;%MSYS2_ROOT%\usr\bin;%ROOT%\build;%ROOT%\build\dist;%ROOT%\build\dist\lib;%ROOT%\build\backend;%PATH%"

set "CMAKE_ARGS=-S . -B build -G "%CMAKE_GENERATOR%" -DCMAKE_BUILD_TYPE=Release -DPYCP_INSTALL_ENV=OFF"
if defined BISON_EXECUTABLE set "CMAKE_ARGS=%CMAKE_ARGS% -DBISON_EXECUTABLE=%BISON_EXECUTABLE%"
if defined FLEX_EXECUTABLE set "CMAKE_ARGS=%CMAKE_ARGS% -DFLEX_EXECUTABLE=%FLEX_EXECUTABLE%"

if not exist "build\test-logs" mkdir "build\test-logs"
set "PYCP_TEST_LOG_DIR=%ROOT%\build\test-logs"
set "PASS=0"
set "FAIL=0"

echo [run.bat] Configure: cmake %CMAKE_ARGS%
cmake %CMAKE_ARGS% || goto :fail

echo [run.bat] Build (jobs=%JOBS%)
cmake --build build --parallel %JOBS% || goto :fail
if not exist "build\pycp.exe" (
    echo [run.bat] ERROR: build\pycp.exe not found.
    goto :fail
)

echo [run.bat] Smoke: pycp.exe --help
"build\pycp.exe" --help >"build\test-logs\help.log" 2>&1
if errorlevel 1 (
    echo [FAIL] pycp.exe --help
    set /a FAIL+=1
) else (
    echo [PASS] pycp.exe --help
    set /a PASS+=1
)
if /i "%MODE%"=="build" goto :summary
if /i "%MODE%"=="smoke" goto :summary

rem ---- VM entry cases from tests/equiv_manifest.txt ----
echo [run.bat] VM entry cases
for /f "tokens=1,2 eol=#" %%A in (tests\equiv_manifest.txt) do (
    if /i "%%A"=="entry" (
        "build\pycp.exe" "tests\%%B" >"build\test-logs\vm_%%~nB.log" 2>&1
        if errorlevel 1 (
            echo [FAIL] VM %%B
            set /a FAIL+=1
        ) else (
            echo [PASS] VM %%B
            set /a PASS+=1
        )
    )
)

rem ---- REPL ----
echo [run.bat] REPL
"build\pycp.exe" <"tests\cases\repl_input.txt" >"build\test-logs\repl.log" 2>&1
findstr /C:"REPL PASS" "build\test-logs\repl.log" >nul
if errorlevel 1 (
    echo [FAIL] REPL
    set /a FAIL+=1
) else (
    echo [PASS] REPL
    set /a PASS+=1
)

rem ---- Bytecode compile/run ----
echo [run.bat] Bytecode compile/run
"build\pycp.exe" -c "tests\cases\language.pycp" -o "build\test-logs\language.cpycp" >"build\test-logs\bytecode_compile.log" 2>&1
if errorlevel 1 (
    echo [FAIL] bytecode compile
    set /a FAIL+=1
) else (
    "build\pycp.exe" "build\test-logs\language.cpycp" >"build\test-logs\bytecode_run.log" 2>&1
    findstr /C:"LANGUAGE PASS" "build\test-logs\bytecode_run.log" >nul
    if errorlevel 1 (
        echo [FAIL] bytecode run
        set /a FAIL+=1
    ) else (
        echo [PASS] bytecode compile/run
        set /a PASS+=1
    )
)

rem ---- Optional C / C++ selftests (native MinGW compilers) ----
where gcc >nul 2>&1
if not errorlevel 1 (
    echo [run.bat] C/C++ selftests
    gcc -std=c11 -Wall -Wextra -I "build\dist\include" "tests\cases\capi.c" -L "build\dist\lib" -lPycpRuntime -o "build\test-logs\capi.exe" >"build\test-logs\capi_build.log" 2>&1
    if errorlevel 1 (
        echo [FAIL] CAPI build
        set /a FAIL+=1
    ) else (
        "build\test-logs\capi.exe" >"build\test-logs\capi_run.log" 2>&1
        findstr /C:"CAPI PASS" "build\test-logs\capi_run.log" >nul
        if errorlevel 1 (
            echo [FAIL] CAPI run
            set /a FAIL+=1
        ) else (
            echo [PASS] CAPI
            set /a PASS+=1
        )
    )
    g++ -std=c++17 -Wall -Wextra -I "src" "tests\cases\import_cache_selftest.cpp" -L "build\dist\lib" -lPycpRuntime -o "build\test-logs\import_cache.exe" >"build\test-logs\import_cache_build.log" 2>&1
    if errorlevel 1 (
        echo [FAIL] import cache selftest build
        set /a FAIL+=1
    ) else (
        "build\test-logs\import_cache.exe" >"build\test-logs\import_cache_run.log" 2>&1
        findstr /C:"IMPORT CACHE SELFTEST PASS" "build\test-logs\import_cache_run.log" >nul
        if errorlevel 1 (
            echo [FAIL] import cache selftest run
            set /a FAIL+=1
        ) else (
            echo [PASS] import cache selftest
            set /a PASS+=1
        )
    )
) else (
    echo [SKIP] C/C++ selftests (gcc not found in PATH)
)

rem ---- AOT native generation / build / run ----
echo [run.bat] AOT projects
call :aot_case aot_entry.pycp aot_entry aot_entry "AOT PASS" ""
call :aot_case aot_module_state.pycp aot_module_state aot_module_state "MODULE STATE PASS" ""
call :aot_case circular_import.pycp aot_circular circular_import "CIRCULAR IMPORT PASS" ""
call :aot_case aot_pkg/main.pycp aot_pkg main "AOT PKG PASS" ""
call :aot_case exception_typeof.pycp aot_exception_typeof exception_typeof "EXCEPTION TYPEOF PASS" "--compile-modules=static"

rem ---- CMake AOT equivalence (native cmake -P, no bash) ----
if not "%PYCP_SKIP_EQUIV%"=="1" (
    echo [run.bat] AOT equivalence (debug / release)
    cmake -S . -B build -DPYCP_EQUIV_JOBS=1 || goto :fail
    cmake --build build --parallel %JOBS% --target pycp-aot-equiv || goto :fail
    cmake --build build --parallel %JOBS% --target pycp-aot-equiv-release || goto :fail
)

goto :summary

:aot_case
set "SRC=%~1"
set "OUT=%~2"
set "EXE=%~3"
set "MARKER=%~4"
set "EXTRA=%~5"
set "PROJ=build\test-logs\%OUT%"
if exist "%PROJ%" rmdir /s /q "%PROJ%"
"build\pycp.exe" -m aot "tests\cases\%SRC%" "%PROJ%" %EXTRA% >"build\test-logs\aot_%OUT%_gen.log" 2>&1
if errorlevel 1 (
    echo [FAIL] AOT generate %OUT%
    set /a FAIL+=1
    exit /b 0
)
cmake -S "%PROJ%" -B "%PROJ%\bld" "-DPYCP_DIST=%ROOT%\build\dist" -DCMAKE_BUILD_TYPE=Release >"build\test-logs\aot_%OUT%_cfg.log" 2>&1
if errorlevel 1 (
    echo [FAIL] AOT configure %OUT%
    set /a FAIL+=1
    exit /b 0
)
cmake --build "%PROJ%\bld" --parallel %JOBS% >"build\test-logs\aot_%OUT%_build.log" 2>&1
if errorlevel 1 (
    echo [FAIL] AOT build %OUT%
    set /a FAIL+=1
    exit /b 0
)
"%PROJ%\bld\%EXE%.exe" >"build\test-logs\aot_%OUT%_run.log" 2>&1
findstr /C:"%MARKER%" "build\test-logs\aot_%OUT%_run.log" >nul
if errorlevel 1 (
    echo [FAIL] AOT run %OUT%
    set /a FAIL+=1
) else (
    echo [PASS] AOT %OUT%
    set /a PASS+=1
)
exit /b 0

:fail
set /a FAIL+=1
echo [run.bat] FAILED

:summary
echo [run.bat] RESULT: pass=%PASS% fail=%FAIL%
if %FAIL% GTR 0 exit /b 1
endlocal & exit /b 0
