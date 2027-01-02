# =====================================================================
# sstream 标准库构建脚本（动态库）
# ---------------------------------------------------------------------
# 提供 C++ std::stringstream 的等价物：
#   sstream.StringStream([init])：可变字符串流，用 `<<` 追加文本（支持链式），
#   配 str() / clear() / length() / empty() 与 __string__。
#
# 产物：
#   动态库 sstream（sstream.so / sstream.dll / sstream.dylib），输出到 build/stdlib/。
#     入口：导出符号 PycpModule_sstream（按模块名命名，extern "C"），
#           import sstream 时动态加载。
#   静态库 PycpExt_sstream（libPycpExt_sstream.a / PycpExt_sstream.lib），输出到 build/lib/。
#     供 AOT 的 --static 模式链接进产物 exe。
# 依赖：PycpRuntime。
#
# 说明：类型实现（StringStream）在 runtime 的 src/object/PycpStringStream.cpp，
#       本模块只做构造器与 set_type 注册（与 pycp 模块注册 range 同构）。
# =====================================================================

# 本库源文件与头文件
set(SSTREAM_LIB_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/src/PycpModule.cpp
)

set(SSTREAM_LIB_HEADERS
    ${CMAKE_CURRENT_SOURCE_DIR}/include/sstream_stdlib.hpp
)

# OBJECT 库（编译期统一，供动态库聚合）
add_library(PycpBuiltin_sstream_obj OBJECT ${SSTREAM_LIB_SOURCES} ${SSTREAM_LIB_HEADERS})
# 动态模块目标：入口 PycpModule_sstream 经 PYCP_MODULE_EXPORT 导出（静态目标不定义）。
target_compile_definitions(PycpBuiltin_sstream_obj PRIVATE PYCP_BUILDING_MODULE)
target_include_directories(PycpBuiltin_sstream_obj PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
set_target_properties(PycpBuiltin_sstream_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)

# 复用 stdlib/common 的头（visibility.hpp：private/public/readonly 实现）。
target_link_libraries(PycpBuiltin_sstream_obj PUBLIC PycpCommon)

# 动态库
add_library(PycpBuiltin_sstream_shared SHARED $<TARGET_OBJECTS:PycpBuiltin_sstream_obj>)
set_target_properties(PycpBuiltin_sstream_shared PROPERTIES
    OUTPUT_NAME "sstream"
    PREFIX ""
    LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/stdlib
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/stdlib
)

# 依赖 PycpRuntime（头文件与链接接口均来自 runtime）。
# 构建了 shared 运行时就统一动态链接：全进程只存在一份运行时状态（GC 池、
# 小整数池、扩展句柄缓存），避免每个扩展 .so 内嵌一份副本。
if(BUILD_RUNTIME_SHARED)
    target_link_libraries(PycpBuiltin_sstream_shared PUBLIC PycpRuntime_shared)
    # rpath：dist/ 与 build/ 下运行时在 pycp 同级（<origin>/../），
    # 安装布局 bin/stdlib/*.so 需 <origin>/../../lib 指向 <prefix>/lib。
    set_target_properties(PycpBuiltin_sstream_shared PROPERTIES
        BUILD_RPATH "${PYCP_RPATH_ORIGIN}/../;${PYCP_RPATH_ORIGIN}/../backend"
        INSTALL_RPATH "${PYCP_RPATH_ORIGIN}/../../lib;${PYCP_RPATH_ORIGIN}/../"
    )
else()
    target_link_libraries(PycpBuiltin_sstream_shared PUBLIC PycpRuntime_static)
endif()

if(MSVC)
    target_compile_options(PycpBuiltin_sstream_obj PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(PycpBuiltin_sstream_obj PRIVATE -Wall -Wextra -O2)
endif()

# =====================================================================
# 静态库（AOT --static 模式用）
# ---------------------------------------------------------------------
# 不能复用上面的 OBJECT 库：PYCP_API 在 Windows 下默认 dllimport，
# 动态库版必须保持 dllimport，静态库版必须定义 PYCP_STATIC（详见
# stdlib/io/CMakeLists.txt 中的同名段落说明）。
# =====================================================================
add_library(PycpBuiltin_sstream_obj_static OBJECT ${SSTREAM_LIB_SOURCES} ${SSTREAM_LIB_HEADERS})
target_include_directories(PycpBuiltin_sstream_obj_static PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
)
target_compile_definitions(PycpBuiltin_sstream_obj_static PUBLIC PYCP_STATIC)
target_link_libraries(PycpBuiltin_sstream_obj_static PUBLIC PycpCommon)

add_library(PycpBuiltin_sstream_static STATIC $<TARGET_OBJECTS:PycpBuiltin_sstream_obj_static>)
target_compile_definitions(PycpBuiltin_sstream_static PUBLIC PYCP_STATIC)
set_target_properties(PycpBuiltin_sstream_static PROPERTIES
    OUTPUT_NAME "PycpExt_sstream"
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
)
target_link_libraries(PycpBuiltin_sstream_static PUBLIC PycpRuntime_static)

if(MSVC)
    target_compile_options(PycpBuiltin_sstream_obj_static PRIVATE /W4 /EHsc /utf-8)
else()
    target_compile_options(PycpBuiltin_sstream_obj_static PRIVATE -Wall -Wextra -O2)
endif()

# 注册到全局标准库目标清单（供 pycp-dist 收集到 <dist>/stdlib/）。
set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_TARGETS PycpBuiltin_sstream_shared)
# 静态库清单（供 pycp-dist 收集到 <dist>/lib/）。
set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_STATIC_TARGETS PycpBuiltin_sstream_static)

# Windows + shared runtime 下作为静态模块链接时使用：对象不定义 PYCP_STATIC，
# 数据符号按 __declspec(dllimport) 引用共享 Runtime DLL（与共享导入库匹配）；
# 若与 PYCP_STATIC 编译的 PycpExt_* 混用共享导入库，MSVC 会缺普通数据符号。
if(WIN32 AND TARGET PycpRuntime_shared)
    add_library(PycpBuiltin_sstream_obj_shr OBJECT ${SSTREAM_LIB_SOURCES} ${SSTREAM_LIB_HEADERS})
    target_include_directories(PycpBuiltin_sstream_obj_shr PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/../..
    )
    target_link_libraries(PycpBuiltin_sstream_obj_shr PUBLIC PycpCommon)
    set_target_properties(PycpBuiltin_sstream_obj_shr PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(MSVC)
        target_compile_options(PycpBuiltin_sstream_obj_shr PRIVATE /W4 /EHsc /utf-8)
    else()
        target_compile_options(PycpBuiltin_sstream_obj_shr PRIVATE -Wall -Wextra -O2)
    endif()

    add_library(PycpBuiltin_sstream_shr_static STATIC $<TARGET_OBJECTS:PycpBuiltin_sstream_obj_shr>)
    set_target_properties(PycpBuiltin_sstream_shr_static PROPERTIES
        OUTPUT_NAME "PycpExtShr_sstream"
        ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib
    )
    target_link_libraries(PycpBuiltin_sstream_shr_static PUBLIC PycpRuntime_shared)
    set_property(GLOBAL APPEND PROPERTY PYCP_STDLIB_STATIC_TARGETS PycpBuiltin_sstream_shr_static)
endif()
