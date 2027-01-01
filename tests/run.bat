@echo off
setlocal EnableExtensions
rem Thin wrapper: CMake/CTest is the single source of truth for all tests.
rem Extra arguments are forwarded to ctest (e.g. -R language -L runtime).
set "ROOT=%~dp0.."
for %%I in ("%ROOT%") do set "ROOT=%%~fI"
if "%PYCP_BUILD_DIR%"=="" set "PYCP_BUILD_DIR=%ROOT%\build"
set "BUILD_DIR=%PYCP_BUILD_DIR%"
if "%PYCP_CONFIG%"=="" set "PYCP_CONFIG=Release"
echo [run.bat] build dir: %BUILD_DIR%
echo [run.bat] config   : %PYCP_CONFIG%
if not exist "%BUILD_DIR%\CTestTestfile.cmake" (
    echo ERROR: %BUILD_DIR% is not configured; run cmake -S . -B build first. 1>&2
    exit /b 2
)
cmake --build "%BUILD_DIR%" --config %PYCP_CONFIG% --parallel %NUMBER_OF_PROCESSORS%
if errorlevel 1 exit /b 1
pushd "%BUILD_DIR%"
ctest -C %PYCP_CONFIG% --output-on-failure %*
set "RC=%ERRORLEVEL%"
popd
endlocal & exit /b %RC%
