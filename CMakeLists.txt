# =====================================================================
# Pycp 项目总构建脚本
# ---------------------------------------------------------------------
# 统一构建入口。源码按组件分层组织在 src/ 下：
#   src/object   对象系统 + GC + 类型系统
#   src/bytecode 字节码格式 + 序列化 + dump
#   src/vm       执行引擎
#   src/abi      稳定 ABI + 原生扩展加载
#   src/parser   AST + 词法/语法 + 预处理
#   src/codegen  字节码代码生成
#   src/loader   模块加载器
#   src/main     可执行入口
#   src/stdlib   原生标准库扩展 + 纯 Pycp AOT 生成器
#
# 两个库：
#   PycpRuntime  = object + bytecode + vm + abi（静态库 + 动态库）
#   PycpFrontend = parser + codegen + loader（静态库，由宿主链接）
#
# 用法：
#   cmake -S . -B build
#   cmake --build build
#
# 常用配置：
#   -DPYCP_DIST_DIR=<path>           改最终输出目录位置
#   -DPYCP_DIST_PLATFORM_SUBDIR=ON   按 <system>-<arch> 分层放置产物
#   -DBUILD_RUNTIME_SHARED=ON        动态链接运行时（Windows 默认）
# =====================================================================

cmake_minimum_required(VERSION 3.15)

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/PycpWarnings.cmake)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(PYCP_INSTALL_ENV "Update user PATH after install" ON)

project(Pycp
    VERSION 1.0.0
    LANGUAGES C CXX
)

# CTest 统一管理全部测试；BUILD_TESTING 控制是否注册测试（默认 ON），
# 普通 cmake --build 不会执行测试。
include(CTest)

# 平台相关的相对 rpath 原点：
#   macOS dyld 只识别 @loader_path / @executable_path，不展开 Linux 的 $ORIGIN；
#   Linux ELF 使用 $ORIGIN；Windows 靠 DLL 搜索路径，不使用 rpath。
if(APPLE)
    set(PYCP_RPATH_ORIGIN "@loader_path")
else()
    set(PYCP_RPATH_ORIGIN "$ORIGIN")
endif()

if(WIN32 AND CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "$ENV{ProgramFiles}/Pycp" CACHE PATH "Install prefix" FORCE)
endif()

# =====================================================================
# 基础编译配置
# =====================================================================
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# 多配置生成器（Visual Studio / Xcode）通过 --config
# 选择配置，不得人为设置 CMAKE_BUILD_TYPE，否则会与实际构建配置脱节。
get_property(PYCP_IS_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT PYCP_IS_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Debug)
endif()
# 统一构建树配置目录：多配置生成器输出至 <build>/<Config>/，单配置保持 <build>/。
# 含生成器表达式的路径仅用于构建期命令与 add_test，不参与配置期文件操作。
if(PYCP_IS_MULTI_CONFIG)
    set(PYCP_CFG_SUBDIR "/$<CONFIG>")
else()
    set(PYCP_CFG_SUBDIR "")
endif()
set(PYCP_BUILD_BIN_DIR "${CMAKE_BINARY_DIR}${PYCP_CFG_SUBDIR}")

if(MSVC)
    # 源码含 UTF-8 中文注释；MSVC 默认按本地代码页（如 936）解析会产生 C4819，
    # 并可能破坏注释后的语法令牌（如 PycpAstNode.hpp 的 enum class）。
    add_compile_options(/utf-8)
endif()

# =====================================================================
# 可选 Sanitizer 构建（独立于主 CI 的验证配置）
#   -DPYCP_SANITIZE_ADDRESS=ON -DPYCP_SANITIZE_UNDEFINED=ON
# ASan 下 libfl 符号可能冲突，故自动跳过可选 Flex 库链接。
# =====================================================================
option(PYCP_SANITIZE_ADDRESS "Build with AddressSanitizer" OFF)
option(PYCP_SANITIZE_UNDEFINED "Build with UndefinedBehaviorSanitizer" OFF)
if(PYCP_SANITIZE_ADDRESS OR PYCP_SANITIZE_UNDEFINED)
    if(MSVC)
        message(FATAL_ERROR "Sanitizer options require Clang or GCC (not MSVC).")
    endif()
    set(_pycp_san_flags "")
    if(PYCP_SANITIZE_ADDRESS)
        list(APPEND _pycp_san_flags -fsanitize=address)
    endif()
    if(PYCP_SANITIZE_UNDEFINED)
        list(APPEND _pycp_san_flags -fsanitize=undefined)
    endif()
    list(APPEND _pycp_san_flags -fno-omit-frame-pointer)
    add_compile_options(${_pycp_san_flags})
    add_link_options(${_pycp_san_flags})
    set(PYCP_SKIP_FLEX_LINK ON)
endif()

# =====================================================================
# Flex & Bison
# ---------------------------------------------------------------------
# Windows 下系统通常不自带 bison/flex，需安装 win_flex_bison
# （https://sourceforge.net/projects/winflexbison/）并将其 bin 目录加入 PATH，
# 或显式指定 -DBISON_EXECUTABLE=... -DFLEX_EXECUTABLE=...。
# 找不到时给出明确提示而非晦涩的 fatal。
# =====================================================================
find_package(BISON)
find_package(FLEX)
if(NOT BISON_FOUND OR NOT FLEX_FOUND)
    if(WIN32)
        message(FATAL_ERROR
            "Bison/Flex not found on Windows. Install win_flex_bison and add its "
            "bin directory to PATH, or specify them explicitly:\n"
            "  cmake -S . -B build -DBISON_EXECUTABLE=<path>/win_bison.exe "
            "-DFLEX_EXECUTABLE=<path>/win_flex.exe")
    else()
        message(FATAL_ERROR "Bison/Flex not found. Install them first (e.g. apt install bison flex).")
    endif()
endif()

message(STATUS "Bison : ${BISON_EXECUTABLE}")
message(STATUS "Flex  : ${FLEX_EXECUTABLE}")

# =====================================================================
# 运行时库形态（静态 / 动态，可在构建时选择）
# ---------------------------------------------------------------------
# 默认同时构建静态库与动态库（static ON、shared ON），pycp 与 stdlib
# 扩展统一【动态链接】运行时：全进程只存在一份运行时状态（GC 池、小整数池、
# 扩展句柄缓存），避免每个扩展 .so 内嵌一份副本。静态库仍产出，供 AOT 生成
# 代码选择静态链接。想退回纯静态，配置 -DBUILD_RUNTIME_SHARED=OFF。
# 所有产物最终由 pycp-dist 目标收集到命名分发目录（pycp-<版本>-<平台>-<架构>-<编译器>）。
# =====================================================================
set(BUILD_RUNTIME_STATIC ON CACHE BOOL "Build static PycpRuntime library")
# 全平台默认构建 shared 运行时。Windows 下更是刚需：内置扩展 DLL
# （io/Pycp/classtools）需解析运行时 C++ 符号，而 Windows 不导出可执行文件
# 符号，必须靠 PycpRuntime_shared.dll 导出。
set(BUILD_RUNTIME_SHARED ON CACHE BOOL "Build shared PycpRuntime library")
# 运行时自测程序（pycp-selftest）：默认关闭。
set(BUILD_TEST OFF CACHE BOOL "Build legacy internal runtime self-test executables (separate from CTest BUILD_TESTING)")

# 合法性校验：至少构建一种库，否则无链接目标
if(NOT BUILD_RUNTIME_STATIC AND NOT BUILD_RUNTIME_SHARED)
    message(FATAL_ERROR "At least one of BUILD_RUNTIME_STATIC / BUILD_RUNTIME_SHARED must be ON.")
endif()

# 纯静态运行时（BUILD_RUNTIME_SHARED=OFF）：所有目标都消费静态运行时。
# 全局定义 PYCP_STATIC，使 Windows 下 PYCP_API 展开为空，避免默认的
# dllimport 分支在链接静态库时产生 `__imp_` 未定义引用。
if(NOT BUILD_RUNTIME_SHARED)
    add_compile_definitions(PYCP_STATIC)
endif()

# =====================================================================
# 路径与目标选择
# =====================================================================
# 源根：所有组件前缀 include（如 "object/PycpObject.hpp"）均以它为搜索根。
set(PYCP_SRC_DIR ${CMAKE_CURRENT_SOURCE_DIR}/src)
set(PYCP_GENERATED_DIR ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${PYCP_GENERATED_DIR})

# 运行时库目标：shared 优先（默认），否则静态。PycpFrontend 与 pycp 均链接它。
if(BUILD_RUNTIME_SHARED)
    set(PYCP_RUNTIME_TARGET PycpRuntime_shared)
else()
    set(PYCP_RUNTIME_TARGET PycpRuntime_static)
endif()

# 运行时头文件目录（组件分层）。dist 时【扁平】收集到 dist/include，
# 以匹配 AOT 生成代码的扁平 #include（如 "PycpABI.hpp"）。
set(PYCP_RUNTIME_INCLUDE_DIRS
    ${PYCP_SRC_DIR}/object
    ${PYCP_SRC_DIR}/bytecode
    ${PYCP_SRC_DIR}/vm
    ${PYCP_SRC_DIR}/abi
    ${PYCP_SRC_DIR}/abi/stdlib
)

# 行编辑库（提供 REPL 方向键/历史，仅用于无参数 REPL 路径）。
# 统一使用 cpp-linenoise（C++17 头文件库，跨平台，原生支持 Windows 控制台）。
set(LINENOISE_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/cpp-linenoise)
message(STATUS "Line editing: cpp-linenoise (header-only)")

# =====================================================================
# 组件分层（PycpRuntime + PycpFrontend + Flex/Bison 生成）
# =====================================================================
# 在 src/CMakeLists.txt 中定义两个库目标，并完成解析器/词法器的生成。
add_subdirectory(src)

# =====================================================================
# 标准库动态库（io / Pycp / classtools / moduletools）
# ---------------------------------------------------------------------
# 在 src 之后引入，使动态库可链接 PycpRuntime。产物输出到
# ${CMAKE_BINARY_DIR}/stdlib/，运行时可执行文件旁的 stdlib/ 目录加载。
# =====================================================================
add_subdirectory(src/stdlib)

# 取出各 stdlib 子库注册的全局目标清单（安装与 dist 收集共用）。
# 新增 stdlib 子库只需在其 CMakeLists 中 set_property 注册，此处无需改动。
get_property(PYCP_STDLIB_TARGETS GLOBAL PROPERTY PYCP_STDLIB_TARGETS)
# 静态版 stdlib 扩展（AOT --static 模式用，收集到 dist/lib/）。
get_property(PYCP_STDLIB_STATIC_TARGETS GLOBAL PROPERTY PYCP_STDLIB_STATIC_TARGETS)

# 纯 pycp 实现的标准库包（模块文件夹：aot / argparse / typehints）。
# 安装到 <prefix>/bin/stdlib/<包名>/，dist 收集到 dist/stdlib/<包名>/。
set(PYCP_STDLIB_PACKAGE_DIRS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stdlib/aot"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stdlib/argparse"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/stdlib/typehints")

# =====================================================================
# 可执行文件
# ---------------------------------------------------------------------
# 主程序入口（src/main/PycpMain.cpp）链接运行时 + 前端两个库。
# =====================================================================
add_executable(pycp
    ${PYCP_SRC_DIR}/main/PycpMain.cpp
)

# 前端已并入 PycpRuntime（自包含运行时），pycp 仅链接运行时库即可获得
# parser/codegen/loader 与源码解析钩子（Pycp::Initialize 自动注册）。
target_include_directories(pycp
    PRIVATE
    ${PYCP_SRC_DIR}
    ${PYCP_GENERATED_DIR}
    ${LINENOISE_INCLUDE_DIR}
)

if(WIN32)
    # CommandLineToArgvW 位于 shell32（UTF-8 命令行入口）。
    target_link_libraries(pycp PRIVATE shell32)
endif()

pycp_target_warnings(pycp)
if(MSVC)
    # 第三方 cpp-linenoise 头文件在 MSVC 下触发 CRT 安全弃用警告（getenv/sscanf），
    # 仅对消费该头的主程序目标关闭，不修改第三方源码。
    target_compile_definitions(pycp PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()

# =====================================================================
# 链接 Flex 库（仅 Linux）与运行时 / 前端库
# =====================================================================
if(UNIX AND NOT APPLE)
    # flex 库（libfl）提供 yywrap/main，但本工程 lexer 已 noyywrap 且自带
    # main，故通常无需链接；仅当 find_package 显式给出且非空时才链接，
    # 且允许通过 -DPYCP_SKIP_FLEX_LINK=ON 跳过（ASan 下 libfl 符号异常）。
    if(FLEX_LIBRARIES AND NOT PYCP_SKIP_FLEX_LINK)
        target_link_libraries(pycp PRIVATE ${FLEX_LIBRARIES})
    endif()
endif()

# io/Pycp 等库已改为动态库（src/stdlib/），import 时通过 LoadNativeModule
# 动态加载，不再静态链接进 pycp。pycp 链接自包含的运行时（已含前端）。
target_link_libraries(pycp PRIVATE ${PYCP_RUNTIME_TARGET})

# 原生扩展（dlopen/LoadLibrary 加载的 .so/.dll）需解析运行时 C++ 符号
# （Module::New/New 等）。POSIX 下以 -rdynamic 导出全局符号；Windows 下
# 采用 shared 运行时（PycpRuntime_shared.dll），由 DLL 自身导出符号，
# 主程序无需导出，因此不添加 -rdynamic（MSVC 亦无此选项）。
if(UNIX AND NOT APPLE)
    target_link_options(pycp PRIVATE -rdynamic)
endif()

# 动态链接运行时时，将 libPycpRuntime.so（libPycpRuntime.dll）复制到 pycp 可执行
# 文件所在目录，使其启动即可在自身同级目录定位运行时（POSIX 免去对 lib/ 的 rpath
# 依赖；Windows 加载 DLL 本就不搜索 lib/）。lib/ 仍保留一份供 AOT 链接。
if(BUILD_RUNTIME_SHARED)
    add_custom_command(TARGET pycp POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:PycpRuntime_shared>"
                "$<TARGET_FILE_DIR:pycp>/"
    )
endif()

# 动态链接时确保 shared 运行时被构建（pycp 静态链接时不依赖该目标），
# 并设置 rpath（${PYCP_RPATH_ORIGIN} 在 macOS 为 @loader_path，Linux 为 $ORIGIN）：
#   <origin>/lib      -> dist/pycp 与安装目录（库在 <前缀>/lib 下）
#   <origin>/backend  -> 构建树（build/pycp 对应 build/backend/libPycpRuntime.so）
# BUILD_RPATH 排在 CMake 自动追加的链接目录之前，故 dist 中的 pycp 不会被
# 构建树里的旧 .so 抢先命中，dist 保持自包含。
if(BUILD_RUNTIME_SHARED)
    add_dependencies(pycp PycpRuntime_shared)
    set_target_properties(pycp PROPERTIES
        # <origin>：运行时 .so 已复制到 pycp 同级，优先在此定位（可直接携带
        # dist/ 整体运行）；其后两项为兼容回退（构建树 backend、安装布局 lib/）。
        BUILD_RPATH "${PYCP_RPATH_ORIGIN};${PYCP_RPATH_ORIGIN}/lib;${PYCP_RPATH_ORIGIN}/backend"
        INSTALL_RPATH "${PYCP_RPATH_ORIGIN}/../lib"
    )
endif()

# =====================================================================
# 调试宏：始终由实际构建配置（$<CONFIG>）决定，兼容多配置生成器
# =====================================================================
target_compile_definitions(pycp PRIVATE
    "$<$<CONFIG:Debug>:DEBUG=1>"
    "$<$<NOT:$<CONFIG:Debug>>:NDEBUG=1>"
)

# =====================================================================
# 安装
# ---------------------------------------------------------------------
# 布局与 dist 保持一致：bin/pycp、bin/stdlib/*.so（必须与 exe 同级）、
# lib/libPycpRuntime.*、lib/libPycpFrontend.a、include/*.h*。
# rpath 均为 ${PYCP_RPATH_ORIGIN}/../lib（macOS @loader_path，Linux $ORIGIN）。
# =====================================================================
install(TARGETS pycp
    RUNTIME DESTINATION bin
)

if(BUILD_RUNTIME_SHARED)
    install(TARGETS PycpRuntime_shared
        LIBRARY DESTINATION lib
        RUNTIME DESTINATION bin   # Windows：DLL 需与 exe 同级才能被找到
        ARCHIVE DESTINATION lib   # Windows 导入库 / MinGW .dll.a（AOT 链接必需）
    )
endif()

if(BUILD_RUNTIME_STATIC)
    install(TARGETS PycpRuntime_static
        ARCHIVE DESTINATION lib
    )
endif()

# 标准库原生扩展：运行时按可执行文件同级 stdlib/ 查找，必须装在 bin/stdlib
if(PYCP_STDLIB_TARGETS)
    install(TARGETS ${PYCP_STDLIB_TARGETS}
        LIBRARY DESTINATION bin/stdlib
        RUNTIME DESTINATION bin/stdlib
        ARCHIVE DESTINATION lib   # Windows 导入库，供安装型 SDK 使用
    )
endif()

# 纯 pycp 标准库包（aot / argparse / typehints）：保持包目录层级安装到 bin/stdlib
install(DIRECTORY ${PYCP_STDLIB_PACKAGE_DIRS}
    DESTINATION bin/stdlib
)

# 静态版标准库扩展与 mpdecimal：供安装型 SDK 执行 AOT --compile-runtime=static
if(BUILD_RUNTIME_STATIC AND PYCP_STDLIB_STATIC_TARGETS)
    install(TARGETS ${PYCP_STDLIB_STATIC_TARGETS}
        ARCHIVE DESTINATION lib
    )
endif()
if(TARGET mpdec)
    install(TARGETS mpdec
        ARCHIVE DESTINATION lib
    )
endif()

# AOT / 原生扩展编译所需的运行时头文件：保留组件子目录（object/ bytecode/
# vm/ abi/），与源码分层及 dist/include 同构。
foreach(_include_dir IN LISTS PYCP_RUNTIME_INCLUDE_DIRS)
    get_filename_component(_include_component ${_include_dir} NAME)
    install(DIRECTORY ${_include_dir}/
        DESTINATION include/${_include_component}
        FILES_MATCHING PATTERN "*.h" PATTERN "*.hpp"
    )
endforeach()

include(CMakePackageConfigHelpers)
configure_package_config_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PycpConfig.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/PycpConfig.cmake"
    INSTALL_DESTINATION lib/cmake/Pycp
)
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/PycpConfig.cmake"
    DESTINATION lib/cmake/Pycp
)
# install(SCRIPT) 由 `cmake -P cmake_install.cmake` 在脚本模式执行，不加载
# CMakeCache.txt，故配置期选项 PYCP_INSTALL_ENV 不会自动可见。这里用
# install(CODE) 在生成阶段把该选项的取值固化进 cmake_install.cmake，再包含
# 安装脚本；CMAKE_INSTALL_PREFIX / DESTDIR 仍保持安装期动态取值。
install(CODE
    "set(PYCP_INSTALL_ENV \"${PYCP_INSTALL_ENV}\")\ninclude(\"${CMAKE_CURRENT_SOURCE_DIR}/cmake/PycpInstallEnv.cmake\")"
)

# macOS：install_name_tool 改写 rpath 后必须重签，否则 Apple Silicon 拒绝启动。
if(APPLE)
    install(SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PycpInstallCodesign.cmake")
endif()

# =====================================================================
# 最终产物收集（dist）
# ---------------------------------------------------------------------
# 把散落在构建树各处的产物（build/pycp、build/backend/libPycpRuntime.*、
# build/stdlib/*.so、运行时头文件）统一收集到一个自包含目录，
# 开箱即可运行与部署，无需再拼接其它路径：
#
#   <PYCP_DIST_DIR>/pycp                主程序
#   <PYCP_DIST_DIR>/stdlib/             标准库原生扩展（运行时按可执行文件
#                                       同级目录的 stdlib/ 查找，不可改名）
#   <PYCP_DIST_DIR>/lib/                运行时库（动态库 + 静态库 + 导入库）
#   <PYCP_DIST_DIR>/include/            AOT / 原生扩展所需的头文件
#
# 触发：默认随 ALL 自动执行；也可单独执行（幂等，仅覆盖同名文件、不清空目录）：
#   cmake --build build --target pycp-dist
# 自定义：
#   -DPYCP_DIST_DIR=<path>              改分发根目录（默认 <build>）
#   -DPYCP_DIST_PLATFORM_SUBDIR=ON      在分发根目录下先分 <system>-<arch>/ 层
#   -DPYCP_DIST_WRITE_BUILD_INFO=OFF    不生成 BUILD_INFO.txt
# =====================================================================
set(PYCP_DIST_DIR "${CMAKE_BINARY_DIR}" CACHE PATH
    "Root directory that holds the named distribution package")
option(PYCP_DIST_PLATFORM_SUBDIR
    "Place the package under <PYCP_DIST_DIR>/<system>-<arch>" OFF)
option(PYCP_DIST_WRITE_BUILD_INFO
    "Write BUILD_INFO.txt into the distribution directory" ON)

# 规范化分发根目录（含平台分层子目录）
file(TO_CMAKE_PATH "${PYCP_DIST_DIR}" PYCP_DIST_DIR)

# ---------------------------------------------------------------------
# 包名：pycp-<version>-<platform>-<arch>-<compiler>
# 版本取 PROJECT_VERSION；平台/架构/编译器按目标环境归一化，未知即报错。
# ---------------------------------------------------------------------
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    set(PYCP_PACKAGE_PLATFORM "windows")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(PYCP_PACKAGE_PLATFORM "linux")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(PYCP_PACKAGE_PLATFORM "macos")
else()
    message(FATAL_ERROR
        "pycp-package: unsupported target platform '${CMAKE_SYSTEM_NAME}'.")
endif()

# 架构：优先 CMake 生成器平台（MSVC -A），其次 macOS 目标切片，
# 最后回退 CMAKE_SYSTEM_PROCESSOR；统一归一化，不做宿主/目标混猜。
set(_pkg_arch_raw "")
if(CMAKE_GENERATOR_PLATFORM)
    set(_pkg_arch_raw "${CMAKE_GENERATOR_PLATFORM}")
elseif(CMAKE_OSX_ARCHITECTURES)
    list(GET CMAKE_OSX_ARCHITECTURES 0 _pkg_arch_raw)
else()
    set(_pkg_arch_raw "${CMAKE_SYSTEM_PROCESSOR}")
endif()
string(TOUPPER "${_pkg_arch_raw}" _pkg_arch_upper)
if(_pkg_arch_upper MATCHES "^(X86_64|AMD64)$")
    set(PYCP_PACKAGE_ARCH "x86_64")
elseif(_pkg_arch_upper MATCHES "^(ARM64|AARCH64)$")
    set(PYCP_PACKAGE_ARCH "arm64")
else()
    message(FATAL_ERROR
        "pycp-package: unsupported target architecture '${_pkg_arch_raw}'.")
endif()

# 编译器段：AppleClang 优先于 Clang；MinGW 需确认 UCRT 工具链。
if(PYCP_PACKAGE_COMPILER_SUFFIX)
    set(PYCP_PACKAGE_COMPILER "${PYCP_PACKAGE_COMPILER_SUFFIX}")
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "AppleClang")
    set(PYCP_PACKAGE_COMPILER "appleclang")
elseif(MSVC)
    set(PYCP_PACKAGE_COMPILER "msvc")
elseif(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    include(CheckCXXSourceCompiles)
    check_cxx_source_compiles("
        #ifdef _UCRT
        int main() { return 0; }
        #else
        #error not ucrt
        #endif
    " PYCP_MINGW_UCRT_DETECTED)
    if(PYCP_MINGW_UCRT_DETECTED)
        set(PYCP_PACKAGE_COMPILER "mingw-ucrt")
    else()
        message(FATAL_ERROR
            "pycp-package: MinGW toolchain is not UCRT64; set "
            "-DPYCP_PACKAGE_COMPILER_SUFFIX=mingw to name the package explicitly.")
    endif()
elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(PYCP_PACKAGE_COMPILER "gcc")
elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    set(PYCP_PACKAGE_COMPILER "clang")
else()
    message(FATAL_ERROR
        "pycp-package: unsupported compiler '${CMAKE_CXX_COMPILER_ID}'; set "
        "-DPYCP_PACKAGE_COMPILER_SUFFIX=<name> to name the package explicitly.")
endif()

set(PYCP_PACKAGE_NAME "pycp-${PROJECT_VERSION}-${PYCP_PACKAGE_PLATFORM}-${PYCP_PACKAGE_ARCH}-${PYCP_PACKAGE_COMPILER}"
    CACHE STRING "Distribution package name (directory and archive base)")

if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
    set(PYCP_PACKAGE_ARCHIVE_FORMAT "zip")
    set(PYCP_PACKAGE_ARCHIVE_EXT ".zip")
else()
    set(PYCP_PACKAGE_ARCHIVE_FORMAT "gz")
    set(PYCP_PACKAGE_ARCHIVE_EXT ".tar.gz")
endif()

# 分发目录与归档：单配置直接位于分发根；多配置 Release 与分发根同级，
# Debug 位于 <root>/Debug/（仅 Release 产出归档）。
if(PYCP_DIST_PLATFORM_SUBDIR)
    string(TOLOWER "${CMAKE_SYSTEM_NAME}" _dist_system)
    string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" _dist_arch)
    set(PYCP_DIST_DIR "${PYCP_DIST_DIR}/${_dist_system}-${_dist_arch}")
endif()
if(PYCP_IS_MULTI_CONFIG)
    set(PYCP_DIST_OUT_DIR "${PYCP_DIST_DIR}$<$<CONFIG:Debug>:/Debug>/${PYCP_PACKAGE_NAME}")
    set(PYCP_PACKAGE_ARCHIVE "${PYCP_DIST_DIR}$<$<CONFIG:Debug>:/Debug>/${PYCP_PACKAGE_NAME}${PYCP_PACKAGE_ARCHIVE_EXT}")
else()
    set(PYCP_DIST_OUT_DIR "${PYCP_DIST_DIR}/${PYCP_PACKAGE_NAME}")
    set(PYCP_PACKAGE_ARCHIVE "${PYCP_DIST_DIR}/${PYCP_PACKAGE_NAME}${PYCP_PACKAGE_ARCHIVE_EXT}")
endif()

# 标准库目标清单：各子库经 GLOBAL 属性注册，新增子库无需改动此处
set(PYCP_DIST_STDLIB_FILES "")
foreach(_stdlib_target IN LISTS PYCP_STDLIB_TARGETS)
    string(APPEND PYCP_DIST_STDLIB_FILES "$<TARGET_FILE:${_stdlib_target}>|")
endforeach()

# 静态版 stdlib 扩展（libPycpExt_<name>.a）-> dist/lib，供 AOT --static 链接。
set(PYCP_DIST_STDLIB_STATIC_FILES "")
foreach(_stdlib_target IN LISTS PYCP_STDLIB_STATIC_TARGETS)
    string(APPEND PYCP_DIST_STDLIB_STATIC_FILES "$<TARGET_FILE:${_stdlib_target}>|")
endforeach()

# 运行时库（静态库 / 动态库 / Windows 导入库）-> dist/lib
set(PYCP_DIST_RUNTIME_TARGETS "")
set(PYCP_DIST_RUNTIME_FILES "")
if(BUILD_RUNTIME_STATIC)
    list(APPEND PYCP_DIST_RUNTIME_TARGETS PycpRuntime_static)
    string(APPEND PYCP_DIST_RUNTIME_FILES "$<TARGET_FILE:PycpRuntime_static>|")
endif()
if(BUILD_RUNTIME_SHARED)
    list(APPEND PYCP_DIST_RUNTIME_TARGETS PycpRuntime_shared)
    string(APPEND PYCP_DIST_RUNTIME_FILES "$<TARGET_FILE:PycpRuntime_shared>|")
    # Windows 导入库（MinGW: libPycpRuntime.dll.a；MSVC: PycpRuntime.lib），
    # 否则 g++ -lPycpRuntime 会回退选中静态库 .a，导致 __imp_ 符号 undefined reference。
    if(WIN32)
        string(APPEND PYCP_DIST_RUNTIME_FILES "$<TARGET_LINKER_FILE:PycpRuntime_shared>|")
    endif()
endif()

# 精确小数依赖（mpdecimal）静态库：AOT --static 链接时需要，随静态运行时
# 一并收进 dist/lib。
if(TARGET mpdec)
    string(APPEND PYCP_DIST_RUNTIME_FILES "$<TARGET_FILE:mpdec>|")
endif()

# 需与可执行文件同级的运行时文件：libPycpRuntime.so（libPycpRuntime.dll）复制到
# pycp 同级目录，使其启动即可定位（POSIX 免去对 lib/ 的 rpath 依赖；Windows 加载
# DLL 不搜索 lib/）。lib/ 仍保留一份供 AOT 链接，二者同源。
set(PYCP_DIST_ROOT_FILES "")
if(BUILD_RUNTIME_SHARED)
    string(APPEND PYCP_DIST_ROOT_FILES "$<TARGET_FILE:PycpRuntime_shared>|")
endif()

# dist 收集的 include 目录：组件分层目录以 '|' 连接（脚本按 '|' 拆分）。
set(PYCP_DIST_INCLUDE_DIRS "")
foreach(_include_dir IN LISTS PYCP_RUNTIME_INCLUDE_DIRS)
    string(APPEND PYCP_DIST_INCLUDE_DIRS "${_include_dir}|")
endforeach()

# 纯 pycp 实现的标准库包（模块文件夹）-> dist/stdlib/<包名>/
# 运行期由 GetStdlibDir() 按名查找，故必须保持包目录层级。
# 多包以 '|' 分隔（见 cmake/PycpDist.cmake 的 pycp_dist_split）。
set(PYCP_DIST_STDLIB_PACKAGE_DIRS "")
foreach(_pkg_dir IN LISTS PYCP_STDLIB_PACKAGE_DIRS)
    if(NOT PYCP_DIST_STDLIB_PACKAGE_DIRS STREQUAL "")
        string(APPEND PYCP_DIST_STDLIB_PACKAGE_DIRS "|")
    endif()
    string(APPEND PYCP_DIST_STDLIB_PACKAGE_DIRS "${_pkg_dir}")
endforeach()

# 构建树 pycp 旁也部署完整 stdlib，使直接运行 build/pycp 与 dist/pycp 行为一致；
# 多配置下路径以 $<TARGET_FILE_DIR:pycp> 为基准，绝不与其它配置混用。
set(_pycp_exe_stdlib_cmds
    COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:pycp>/stdlib"
)
foreach(_stdlib_target IN LISTS PYCP_STDLIB_TARGETS)
    list(APPEND _pycp_exe_stdlib_cmds
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "$<TARGET_FILE:${_stdlib_target}>"
                "$<TARGET_FILE_DIR:pycp>/stdlib/")
endforeach()
foreach(_pkg aot argparse typehints)
    list(APPEND _pycp_exe_stdlib_cmds
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                "${CMAKE_CURRENT_SOURCE_DIR}/src/stdlib/${_pkg}"
                "$<TARGET_FILE_DIR:pycp>/stdlib/${_pkg}")
endforeach()
add_custom_command(TARGET pycp POST_BUILD ${_pycp_exe_stdlib_cmds})
add_dependencies(pycp ${PYCP_STDLIB_TARGETS})

# 收集动作由独立脚本执行（建目录 / 覆盖复制 / 路径规范化 / 缺失即报错），
# 多值参数以 '|' 分隔，避免路径中的分号被 CMake 列表吞掉。
add_custom_target(pycp-dist ALL
    COMMAND ${CMAKE_COMMAND}
        -DBASE_DIR=${CMAKE_BINARY_DIR}
        -DDIST_DIR=${PYCP_DIST_OUT_DIR}
        -DLIB_DIR=${PYCP_DIST_OUT_DIR}/lib
        -DINCLUDE_DIR=${PYCP_DIST_OUT_DIR}/include
        -DEXE_FILE=$<TARGET_FILE:pycp>
        -DROOT_FILES=${PYCP_DIST_ROOT_FILES}
        -DRUNTIME_FILES=${PYCP_DIST_RUNTIME_FILES}
        -DSTDLIB_FILES=${PYCP_DIST_STDLIB_FILES}
        -DSTDLIB_STATIC_FILES=${PYCP_DIST_STDLIB_STATIC_FILES}
        -DSTDLIB_PACKAGE_DIRS=${PYCP_DIST_STDLIB_PACKAGE_DIRS}
        -DINCLUDE_DIRS=${PYCP_DIST_INCLUDE_DIRS}
        -DWRITE_BUILD_INFO=${PYCP_DIST_WRITE_BUILD_INFO}
        -DBUILD_INFO_SYSTEM=${CMAKE_SYSTEM_NAME}
        -DBUILD_INFO_ARCH=${CMAKE_SYSTEM_PROCESSOR}
        -DBUILD_INFO_TYPE=$<CONFIG>
        -DBUILD_INFO_COMPILER=${CMAKE_CXX_COMPILER_ID}
        -DBUILD_INFO_VERSION=${PROJECT_VERSION}
        -DTARGET_APPLE=${APPLE}
        -DBUILD_BACKEND_DIR=${CMAKE_BINARY_DIR}/backend${PYCP_CFG_SUBDIR}
        -DPACKAGE_ARCHIVE=${PYCP_PACKAGE_ARCHIVE}
        -DPACKAGE_SHA256=${PYCP_PACKAGE_ARCHIVE}.sha256
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/PycpDist.cmake
    COMMENT "Collecting final artifacts into ${PYCP_DIST_OUT_DIR}"
    VERBATIM
)

# 依赖全部产物目标：保证并行构建下收集发生在所有库编译完成之后。
# 缺少该依赖时，首次并行构建会出现“收集时 .so 尚未生成”的 FATAL_ERROR。
add_dependencies(pycp-dist
    pycp
    mpdec
    ${PYCP_STDLIB_TARGETS}
    ${PYCP_STDLIB_STATIC_TARGETS}
    ${PYCP_DIST_RUNTIME_TARGETS}
)

# 默认构建结束后自动打包：生成与分发目录同名的平台归档与 SHA256。
# 多配置 Debug（PACKAGE_ARCHIVE 为空）由 PycpPackage.cmake 内部跳过。
add_custom_target(pycp-package ALL
    COMMAND ${CMAKE_COMMAND}
        -DPACKAGE_DIR=${PYCP_DIST_OUT_DIR}
        -DPACKAGE_ARCHIVE=${PYCP_PACKAGE_ARCHIVE}
        -DPACKAGE_FORMAT=${PYCP_PACKAGE_ARCHIVE_FORMAT}
        -DPACKAGE_SHA256=${PYCP_PACKAGE_ARCHIVE}.sha256
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/PycpPackage.cmake
    DEPENDS pycp-dist
    COMMENT "Packaging distribution archive for ${PYCP_PACKAGE_NAME}"
    VERBATIM
)

# =====================================================================
# AOT / 解释器等价性：CTest 逐用例注册（tests/CMakeLists.txt），
# 以下两个目标仅作为便捷入口调用 CTest，不挂 ALL。
# =====================================================================
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/PycpAotEquivalenceCases.cmake)

add_custom_target(pycp-aot-equiv
    COMMAND ${CMAKE_CTEST_COMMAND} -C $<CONFIG> -L equivalence_debug
            --output-on-failure
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Run debug AOT equivalence tests via CTest"
    VERBATIM
)
add_custom_target(pycp-aot-equiv-release
    COMMAND ${CMAKE_CTEST_COMMAND} -C $<CONFIG> -L equivalence_release
            --output-on-failure
    WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
    COMMENT "Run release AOT equivalence tests via CTest"
    VERBATIM
)
add_dependencies(pycp-aot-equiv pycp pycp-dist)
add_dependencies(pycp-aot-equiv-release pycp pycp-dist)

# =====================================================================
# Low-noise quality gates (only enabled when tools are available)
# =====================================================================
set(PYCP_FIRST_PARTY_SOURCE_DIRS
    object bytecode vm abi codegen parser loader stdlib
)
set(PYCP_FORMAT_SOURCES "")
set(PYCP_TIDY_SOURCES "")
foreach(_dir IN LISTS PYCP_FIRST_PARTY_SOURCE_DIRS)
    file(GLOB_RECURSE _fmt_files CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/${_dir}/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/${_dir}/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/${_dir}/*.h"
    )
    list(APPEND PYCP_FORMAT_SOURCES ${_fmt_files})
    file(GLOB_RECURSE _tidy_files CONFIGURE_DEPENDS
        "${CMAKE_CURRENT_SOURCE_DIR}/src/${_dir}/*.cpp"
    )
    list(APPEND PYCP_TIDY_SOURCES ${_tidy_files})
endforeach()

find_program(PYCP_CLANG_FORMAT NAMES clang-format)
if(PYCP_CLANG_FORMAT)
    add_custom_target(format-check
        COMMAND ${PYCP_CLANG_FORMAT} --dry-run --Werror ${PYCP_FORMAT_SOURCES}
        COMMENT "Checking first-party C++ formatting"
        VERBATIM
    )
else()
    add_custom_target(format-check
        COMMAND ${CMAKE_COMMAND} -E echo clang-format-not-found-skipping
    )
endif()

find_program(PYCP_CLANG_TIDY NAMES clang-tidy)
if(PYCP_CLANG_TIDY)
    add_custom_target(clang-tidy-check
        COMMAND ${PYCP_CLANG_TIDY} -p ${CMAKE_BINARY_DIR} ${PYCP_TIDY_SOURCES}
        COMMENT "Running low-noise clang-tidy on first-party C++ sources"
        VERBATIM
    )
else()
    add_custom_target(clang-tidy-check
        COMMAND ${CMAKE_COMMAND} -E echo clang-tidy-not-found-skipping
    )
endif()

# =====================================================================
# 构建信息
# =====================================================================
if(BUILD_RUNTIME_SHARED)
    set(_runtime_link_mode "shared (dynamic)")
else()
    set(_runtime_link_mode "static")
endif()

message(STATUS "================================================")
message(STATUS "Project: Pycp v${PROJECT_VERSION}")
message(STATUS "Output executable: ${CMAKE_BINARY_DIR}/pycp")
message(STATUS "Runtime link mode: ${_runtime_link_mode}")
message(STATUS "Dist directory   : ${PYCP_DIST_OUT_DIR}")
message(STATUS "Compiler: ${CMAKE_CXX_COMPILER_ID}")
message(STATUS "================================================")

# =====================================================================
# 统一测试注册（CTest）
# =====================================================================
if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
