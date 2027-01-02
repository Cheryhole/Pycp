# =====================================================================
# Pycp io 标准库构建脚本（动态库 + 静态库）
# ---------------------------------------------------------------------
# 提供标准输入输出对象（stdin/stdout/stderr 为 File，
# 支持 .write / .readline 方法）。
#
# 产物：
#   动态库 io（io.so / io.dll / io.dylib），输出到 build/stdlib/。
#     入口：导出符号 PycpModule_io（按模块名命名，extern "C"），
#           import io 时动态加载。
#   静态库 PycpExt_io（libPycpExt_io.a / PycpExt_io.lib），输出到 build/lib/。
#     供 AOT 的 --static 模式链接进产物 exe：扩展与主程序同处一份
#     运行时状态，不存在跨 DLL 边界，也不需要部署 stdlib/ 目录。
# 依赖：PycpRuntime。
# =====================================================================

# 本库源文件与头文件
set(IO_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/io.cpp
)

set(IO_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/include/io.hpp
)

# OBJECT 库（编译期统一，供动态库聚合）
add_library(PycpBuiltin_io_obj OBJECT ${IO_SOURCES} ${IO_HEADERS})
# 动态模块目标：入口 PycpModule_io 经 PYCP_MODULE_EXPORT 导出（静态目标不定义）。
target_compile_definitions(PycpBuiltin_io_obj PRIVATE PYCP_BUILDING_MODULE)
target_include_directories(PycpBuiltin_io_obj PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
set_target_properties(PycpBuiltin_io_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)

# 复用 stdlib/common 的头（file_common.hpp：File 类型类绑定样板）。
target_link_libraries(PycpBuiltin_io_obj PUBLIC PycpCommon)

# 动态库
add_library(PycpBuiltin_io_shared SHARED $<TARGET_OBJECTS:PycpBuiltin_io_obj>)
set_target_properties(PycpBuiltin_io_shared PROPERTIES
    OUTPUT_NAME "io"
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/stdlib
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/stdlib
)

# 依赖 PycpRuntime（头文件与链接接口均来自 runtime）。
# 构建了 shared 运行时就统一动态链接：全进程只存在一份运行时状态（GC 池、
# 小整数池、扩展句柄缓存），避免每个扩展 .so 内嵌一份副本。
if(BUILD_RUNTIME_SHARED)
    target_link_libraries(PycpBuiltin_io_shared PUBLIC PycpRuntime_shared)
    # rpath：${PYCP_RPATH_ORIGIN}/../ 覆盖 dist/ 与 build/（运行时在 pycp 同级），
    # ${PYCP_RPATH_ORIGIN}/../backend 覆盖构建树 backend/；安装布局为
    # bin/stdlib/*.so -> <prefix>/lib，故 INSTALL_RPATH 使用 <origin>/../../lib。
    # BUILD_RPATH 排在 CMake 自动追加的链接目录之前，故 dist 产物不会被
    # 构建树里的旧 .so 抢先命中，保证自包含。
    set_target_properties(PycpBuiltin_io_shared PROPERTIES
        # 运行时 libPycpRuntime.so 置于 pycp 可执行文件同级目录（dist/ / build/），
        # 安装后在 <prefix>/lib；两条 rpath 分别覆盖两种布局。
        BUILD_RPATH "${PYCP_RPATH_ORIGIN}/../;${PYCP_RPATH_ORIGIN}/../backend"
        INSTALL_RPATH "${PYCP_RPATH_ORIGIN}/../../lib;${PYCP_RPATH_ORIGIN}/../"
    )
else()
    target_link_libraries(PycpBuiltin_io_shared PUBLIC PycpRuntime_static)
endif()

if(MSVC)
    target_compile_options(PycpBuiltin_io_obj PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(PycpBuiltin_io_obj PRIVATE -Wall -Wextra -O2)
endif()

# =====================================================================
# 静态库（AOT --static 模式用）
# ---------------------------------------------------------------------
# 不能复用上面的 PycpBuiltin_io_obj：PYCP_API 在 Windows 下默认是
# __declspec(dllimport)（见 backend/include/PycpConfig.hpp），动态库版
# 必须保持 dllimport 才能链接 PycpRuntime_shared；静态库版必须定义
# PYCP_STATIC 才能改为无导入属性、链接 PycpRuntime_static。
# 两套 OBJECT 库的编译产物不兼容，故各建一套。
# =====================================================================
add_library(PycpBuiltin_io_obj_static OBJECT ${IO_SOURCES} ${IO_HEADERS})
target_include_directories(PycpBuiltin_io_obj_static PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
target_compile_definitions(PycpBuiltin_io_obj_static PUBLIC PYCP_STATIC)
target_link_libraries(PycpBuiltin_io_obj_static PUBLIC PycpCommon)

add_library(PycpBuiltin_io_static STATIC $<TARGET_OBJECTS:PycpBuiltin_io_obj_static>)
target_compile_definitions(PycpBuiltin_io_static PUBLIC PYCP_STATIC)
set_target_properties(PycpBuiltin_io_static PROPERTIES
    OUTPUT_NAME "PycpExt_io"
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
)
# 静态链接静态运行时：全进程只有一份运行时状态（GC 池 / 扩展句柄缓存）。
target_link_libraries(PycpBuiltin_io_static PUBLIC PycpRuntime_static)

if(MSVC)
    target_compile_options(PycpBuiltin_io_obj_static PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(PycpBuiltin_io_obj_static PRIVATE -Wall -Wextra -O2)
endif()

# 注册到全局标准库目标清单：顶层 CMakeLists 的 pycp-dist 目标据此把
# 本动态库收集到 <dist>/stdlib/。新增 stdlib 子库时照此注册即可，
# 无需改动顶层构建脚本。
set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_TARGETS PycpBuiltin_io_shared)
# 静态库清单：pycp-dist 据此收集到 <dist>/lib/，供 AOT --static 链接。
set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_STATIC_TARGETS PycpBuiltin_io_static)

# Windows + shared runtime 下作为静态模块链接时使用：对象不定义 PYCP_STATIC，
# 数据符号按 __declspec(dllimport) 引用共享 Runtime DLL（与共享导入库匹配）；
# 若与 PYCP_STATIC 编译的 PycpExt_* 混用共享导入库，MSVC 会缺普通数据符号。
if(WIN32 AND TARGET PycpRuntime_shared)
    add_library(PycpBuiltin_io_obj_shr OBJECT ${IO_SOURCES} ${IO_HEADERS})
    target_include_directories(PycpBuiltin_io_obj_shr PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
    )
    target_link_libraries(PycpBuiltin_io_obj_shr PUBLIC PycpCommon)
    set_target_properties(PycpBuiltin_io_obj_shr PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(PycpBuiltin_io_obj_shr PRIVATE /W4 /EHsc /utf-8)
    else()
        target_compile_options(PycpBuiltin_io_obj_shr PRIVATE -Wall -Wextra -O2)
    endif()

    add_library(PycpBuiltin_io_shr_static STATIC $<TARGET_OBJECTS:PycpBuiltin_io_obj_shr>)
    set_target_properties(PycpBuiltin_io_shr_static PROPERTIES
        OUTPUT_NAME "PycpExtShr_io"
        ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
    )
    target_link_libraries(PycpBuiltin_io_shr_static PUBLIC PycpRuntime_shared)
    set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_STATIC_TARGETS PycpBuiltin_io_shr_static)
endif()
