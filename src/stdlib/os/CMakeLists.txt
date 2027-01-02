# =====================================================================
# Pycp os 标准库构建脚本（动态库 + 静态库）
# ---------------------------------------------------------------------
# 文件系统、进程环境与命令执行原语：mkdir / listdir / join / basename /
# dirname / exists / is_file / is_dir / getenv / getcwd / chdir / exe_dir /
# stdlib_dir / remove / rmdir / rename / copy / move / stat / size / mtime /
# chmod / system / run + File。
# File 与 io.File 为同一类型（实现位于运行时 object/PycpFile.cpp）。
#
# 产物：
#   动态库 os（os.so / .dll / .dylib），输出到 build/stdlib/。
#     入口：导出符号 PycpModule_os（extern "C"）。
#   静态库 PycpExt_os（libPycpExt_os.a），输出到 build/lib/。
# 依赖：PycpRuntime。
# =====================================================================

set(OS_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PycpOsModule.cpp
)

set(OS_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/include/os_stdlib.hpp
)

add_library(PycpBuiltin_os_obj OBJECT ${OS_SOURCES} ${OS_HEADERS})
# 动态模块目标：入口 PycpModule_os 经 PYCP_MODULE_EXPORT 导出（静态目标不定义）。
target_compile_definitions(PycpBuiltin_os_obj PRIVATE PYCP_BUILDING_MODULE)
target_include_directories(PycpBuiltin_os_obj PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
set_target_properties(PycpBuiltin_os_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)

# 复用 stdlib/common 的头（file_common.hpp：File 类型类绑定样板）。
target_link_libraries(PycpBuiltin_os_obj PUBLIC PycpCommon)

add_library(PycpBuiltin_os_shared SHARED $<TARGET_OBJECTS:PycpBuiltin_os_obj>)
set_target_properties(PycpBuiltin_os_shared PROPERTIES
    OUTPUT_NAME "os"
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/stdlib
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/stdlib
)

if(BUILD_RUNTIME_SHARED)
    target_link_libraries(PycpBuiltin_os_shared PUBLIC PycpRuntime_shared)
    set_target_properties(PycpBuiltin_os_shared PROPERTIES
        BUILD_RPATH "${PYCP_RPATH_ORIGIN}/../;${PYCP_RPATH_ORIGIN}/../backend"
        INSTALL_RPATH "${PYCP_RPATH_ORIGIN}/../../lib;${PYCP_RPATH_ORIGIN}/../"
    )
else()
    target_link_libraries(PycpBuiltin_os_shared PUBLIC PycpRuntime_static)
endif()

if(MSVC)
    target_compile_options(PycpBuiltin_os_obj PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(PycpBuiltin_os_obj PRIVATE -Wall -Wextra -O2)
endif()

# 静态库（AOT --static 模式用；静态版须定义 PYCP_STATIC）
add_library(PycpBuiltin_os_obj_static OBJECT ${OS_SOURCES} ${OS_HEADERS})
target_include_directories(PycpBuiltin_os_obj_static PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
target_compile_definitions(PycpBuiltin_os_obj_static PUBLIC PYCP_STATIC)
target_link_libraries(PycpBuiltin_os_obj_static PUBLIC PycpCommon)

add_library(PycpBuiltin_os_static STATIC $<TARGET_OBJECTS:PycpBuiltin_os_obj_static>)
target_compile_definitions(PycpBuiltin_os_static PUBLIC PYCP_STATIC)
set_target_properties(PycpBuiltin_os_static PROPERTIES
    OUTPUT_NAME "PycpExt_os"
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
)
target_link_libraries(PycpBuiltin_os_static PUBLIC PycpRuntime_static)

if(MSVC)
    target_compile_options(PycpBuiltin_os_obj_static PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(PycpBuiltin_os_obj_static PRIVATE -Wall -Wextra -O2)
endif()

set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_TARGETS PycpBuiltin_os_shared)
set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_STATIC_TARGETS PycpBuiltin_os_static)

# Windows + shared runtime 下作为静态模块链接时使用：对象不定义 PYCP_STATIC，
# 数据符号按 __declspec(dllimport) 引用共享 Runtime DLL（与共享导入库匹配）；
# 若与 PYCP_STATIC 编译的 PycpExt_* 混用共享导入库，MSVC 会缺普通数据符号。
if(WIN32 AND TARGET PycpRuntime_shared)
    add_library(PycpBuiltin_os_obj_shr OBJECT ${OS_SOURCES} ${OS_HEADERS})
    target_include_directories(PycpBuiltin_os_obj_shr PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
    )
    target_link_libraries(PycpBuiltin_os_obj_shr PUBLIC PycpCommon)
    set_target_properties(PycpBuiltin_os_obj_shr PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(PycpBuiltin_os_obj_shr PRIVATE /W4 /EHsc /utf-8)
    else()
        target_compile_options(PycpBuiltin_os_obj_shr PRIVATE -Wall -Wextra -O2)
    endif()

    add_library(PycpBuiltin_os_shr_static STATIC $<TARGET_OBJECTS:PycpBuiltin_os_obj_shr>)
    set_target_properties(PycpBuiltin_os_shr_static PROPERTIES
        OUTPUT_NAME "PycpExtShr_os"
        ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
    )
    target_link_libraries(PycpBuiltin_os_shr_static PUBLIC PycpRuntime_shared)
    set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_STATIC_TARGETS PycpBuiltin_os_shr_static)
endif()
