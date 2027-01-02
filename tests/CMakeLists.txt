# =====================================================================
# Pycp 统一测试注册（CTest 为唯一权威测试定义）
# ---------------------------------------------------------------------
# 所有测试由 CMake 生成并在 ctest 中执行；不依赖 bash / cmd / MinGW。
# 辅助脚本均为 cmake -P（cmake/Pycp*.cmake）。
# =====================================================================

include("${CMAKE_SOURCE_DIR}/cmake/PycpTestEnv.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/PycpAotEquivalenceCases.cmake")

set(PYCP_TEST_SCRIPT_DIR "${CMAKE_SOURCE_DIR}/cmake")
set(PYCP_TEST_CASES "${CMAKE_CURRENT_SOURCE_DIR}/cases")
set(PYCP_TEST_WORK "${CMAKE_CURRENT_BINARY_DIR}/work")
set(PYCP_DIAG_CASES "${CMAKE_CURRENT_BINARY_DIR}/diag_cases")
set(PYCP_TEST_LOGS "${CMAKE_BINARY_DIR}/test-logs")
# CTest 完全使用 dist 中的解释器与 SDK（多配置下 dist 按 $<CONFIG> 隔离）；
# 单配置与多配置均通过生成器表达式求值，兼容 CMake 3.15。
set(PYCP_TEST_DIST "${PYCP_DIST_OUT_DIR}")
set(PYCP_TEST_EXE "${PYCP_TEST_DIST}/pycp$<TARGET_FILE_SUFFIX:pycp>")
file(MAKE_DIRECTORY "${PYCP_TEST_WORK}" "${PYCP_DIAG_CASES}" "${PYCP_TEST_LOGS}")

set(PYCP_AOT_BUILD_JOBS 1 CACHE STRING
    "Parallel jobs for each AOT subproject build (default 1; override via -DPYCP_AOT_BUILD_JOBS=N or env)")
set(PYCP_AOT_TEST_PROCESSORS 2 CACHE STRING
    "CTest processor slots reserved by each AOT-heavy test (default 2)")

pycp_test_env(PYCP_TEST_ENV)
pycp_toolchain_test_args(PYCP_TOOLCHAIN_ARGS "$<CONFIG>")

# 统一设置测试属性（环境、超时、标签、工作目录）
function(pycp_test_props name wd timeout labels)
	cmake_parse_arguments(P "" "RUN_SERIAL;PROCESSORS" "" ${ARGN})
	string(REPLACE "," ";" _label_list "${labels}")
	set(_extra_props "")
	if(P_RUN_SERIAL)
		list(APPEND _extra_props RUN_SERIAL TRUE)
	endif()
	if(P_PROCESSORS)
		list(APPEND _extra_props PROCESSORS ${P_PROCESSORS})
	endif()
	set_tests_properties(${name} PROPERTIES
		ENVIRONMENT "${PYCP_TEST_ENV}"
		WORKING_DIRECTORY "${wd}"
		TIMEOUT ${timeout}
		LABELS "${_label_list}"
		${_extra_props}
	)
endfunction()

# 注册成功断言测试（cmake -P PycpExpectSuccess.cmake）
function(pycp_add_success name args expect labels)
	cmake_parse_arguments(T "" "WORK_DIR;TIMEOUT;STDIN_FILE;FIRST_ARGS;EXPECT_EXACT;EXPECT_FILE;EXPECT_FILE_CONTAINS;FORBID;PRE_COPY_SRC;PRE_COPY_DST;LOG_NAME;RUN_SERIAL;PROCESSORS" "" ${ARGN})
	if(NOT T_WORK_DIR)
		set(T_WORK_DIR "${PYCP_TEST_WORK}")
	endif()
	if(NOT T_TIMEOUT)
		set(T_TIMEOUT 60)
	endif()
	if(NOT T_LOG_NAME)
		set(T_LOG_NAME "${name}")
	endif()
	set(_cmd
		"${CMAKE_COMMAND}"
		"-DPYCP=${PYCP_TEST_EXE}"
		"-DCMD_ARGS=${args}"
		"-DEXPECT=${expect}"
		"-DWORK_DIR=${T_WORK_DIR}"
		"-DLOG_DIR=${PYCP_TEST_LOGS}"
		"-DLOG_NAME=${T_LOG_NAME}"
	)
	if(T_FIRST_ARGS)
		list(APPEND _cmd "-DFIRST_ARGS=${T_FIRST_ARGS}")
	endif()
	if(T_STDIN_FILE)
		list(APPEND _cmd "-DSTDIN_FILE=${T_STDIN_FILE}")
	endif()
	if(T_EXPECT_EXACT)
		list(APPEND _cmd "-DEXPECT_EXACT=${T_EXPECT_EXACT}")
	endif()
	if(T_EXPECT_FILE)
		list(APPEND _cmd "-DEXPECT_FILE=${T_EXPECT_FILE}")
	endif()
	if(T_EXPECT_FILE_CONTAINS)
		list(APPEND _cmd "-DEXPECT_FILE_CONTAINS=${T_EXPECT_FILE_CONTAINS}")
	endif()
	if(T_FORBID)
		list(APPEND _cmd "-DFORBID=${T_FORBID}")
	endif()
	if(T_PRE_COPY_SRC)
		list(APPEND _cmd "-DPRE_COPY_SRC=${T_PRE_COPY_SRC}" "-DPRE_COPY_DST=${T_PRE_COPY_DST}")
	endif()
	add_test(NAME ${name} COMMAND ${_cmd} -P "${PYCP_TEST_SCRIPT_DIR}/PycpExpectSuccess.cmake")
	pycp_test_props(${name} "${T_WORK_DIR}" ${T_TIMEOUT} "${labels}"
		RUN_SERIAL "${T_RUN_SERIAL}" PROCESSORS "${T_PROCESSORS}")
endfunction()

# 注册失败断言测试（cmake -P PycpExpectFailure.cmake）
function(pycp_add_failure name args expect labels)
	cmake_parse_arguments(T "" "WORK_DIR;TIMEOUT;FORBID;EXPECT_RC;LOG_NAME;PRE_COPY_SRC;PRE_COPY_DST;RUN_SERIAL;PROCESSORS" "" ${ARGN})
	if(NOT T_WORK_DIR)
		set(T_WORK_DIR "${PYCP_TEST_WORK}")
	endif()
	if(NOT T_TIMEOUT)
		set(T_TIMEOUT 60)
	endif()
	if(NOT T_LOG_NAME)
		set(T_LOG_NAME "${name}")
	endif()
	set(_cmd
		"${CMAKE_COMMAND}"
		"-DPYCP=${PYCP_TEST_EXE}"
		"-DARGS=${args}"
		"-DEXPECT=${expect}"
		"-DWORK_DIR=${T_WORK_DIR}"
		"-DLOG_DIR=${PYCP_TEST_LOGS}"
		"-DLOG_NAME=${T_LOG_NAME}"
	)
	if(T_FORBID)
		list(APPEND _cmd "-DFORBID=${T_FORBID}")
	endif()
	if(T_EXPECT_RC)
		list(APPEND _cmd "-DEXPECT_RC=${T_EXPECT_RC}")
	endif()
	if(T_PRE_COPY_SRC)
		list(APPEND _cmd "-DPRE_COPY_SRC=${T_PRE_COPY_SRC}" "-DPRE_COPY_DST=${T_PRE_COPY_DST}")
	endif()
	add_test(NAME ${name} COMMAND ${_cmd} -P "${PYCP_TEST_SCRIPT_DIR}/PycpExpectFailure.cmake")
	pycp_test_props(${name} "${T_WORK_DIR}" ${T_TIMEOUT} "${labels}"
		RUN_SERIAL "${T_RUN_SERIAL}" PROCESSORS "${T_PROCESSORS}")
endfunction()

# 注册 AOT 生成/配置/构建/运行测试
function(pycp_add_aot_case name entry exe expect labels)
	cmake_parse_arguments(T "" "EXTRA_ARGS;EXPECT_FAIL;EXPECT_FAIL_STAGE;EXPECT_FAIL_FORBID;REQUIRE_SOURCE_CONTAINS;REQUIRE_SOURCE_NOT_CONTAINS;REQUIRE_GENERATED_CMAKE_CONTAINS;TIMEOUT;RUN_SERIAL;PROCESSORS" "" ${ARGN})
	if(NOT T_TIMEOUT)
		set(T_TIMEOUT 300)
	endif()
	if(NOT T_PROCESSORS)
		set(T_PROCESSORS "${PYCP_AOT_TEST_PROCESSORS}")
	endif()
	set(_cmd
		"${CMAKE_COMMAND}"
		"-DPYCP=${PYCP_TEST_EXE}"
		"-DENTRY=${entry}"
		"-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/aot/${name}"
		"-DEXE_NAME=${exe}"
		"-DEXPECT=${expect}"
		"-DPYCP_DIST=${PYCP_TEST_DIST}"
		"-DWORK_DIR=${PYCP_TEST_CASES}"
		"-DLOG_DIR=${PYCP_TEST_LOGS}"
		"-DLOG_NAME=${name}"
		"-DPYCP_AOT_BUILD_JOBS=${PYCP_AOT_BUILD_JOBS}"
		${PYCP_TOOLCHAIN_ARGS}
	)
	if(T_EXTRA_ARGS)
		list(APPEND _cmd "-DEXTRA_ARGS=${T_EXTRA_ARGS}")
	endif()
	if(T_EXPECT_FAIL)
		list(APPEND _cmd "-DEXPECT_FAIL=${T_EXPECT_FAIL}")
	endif()
	if(T_EXPECT_FAIL_STAGE)
		list(APPEND _cmd "-DEXPECT_FAIL_STAGE=${T_EXPECT_FAIL_STAGE}")
	endif()
	if(T_EXPECT_FAIL_FORBID)
		list(APPEND _cmd "-DEXPECT_FAIL_FORBID=${T_EXPECT_FAIL_FORBID}")
	endif()
	if(T_REQUIRE_SOURCE_CONTAINS)
		list(APPEND _cmd "-DREQUIRE_SOURCE_CONTAINS=${T_REQUIRE_SOURCE_CONTAINS}")
	endif()
	if(T_REQUIRE_SOURCE_NOT_CONTAINS)
		list(APPEND _cmd "-DREQUIRE_SOURCE_NOT_CONTAINS=${T_REQUIRE_SOURCE_NOT_CONTAINS}")
	endif()
	if(T_REQUIRE_GENERATED_CMAKE_CONTAINS)
		list(APPEND _cmd "-DREQUIRE_GENERATED_CMAKE_CONTAINS=${T_REQUIRE_GENERATED_CMAKE_CONTAINS}")
	endif()
	add_test(NAME ${name} COMMAND ${_cmd} -P "${PYCP_TEST_SCRIPT_DIR}/PycpAotCase.cmake")
	pycp_test_props(${name} "${PYCP_TEST_CASES}" ${T_TIMEOUT} "${labels}"
		RUN_SERIAL "${T_RUN_SERIAL}" PROCESSORS "${T_PROCESSORS}")
endfunction()

# =====================================================================
# 1) VM 语言 / 运行时 / 对象 / 导入用例（36 个，与 tests/run.sh 一致）
# 格式：name|file|marker|labels
# =====================================================================
set(_vm_cases
	"language_basic|language.pycp|LANGUAGE PASS|language"
	"language_match_case|match_case.pycp|MATCH CASE PASS|language"
	"language_loop_value|loop_value.pycp|LOOP VALUE PASS|language"
	"language_fstring|fstring.pycp|FSTRING PASS|language"
	"language_fixedlist|fixedlist.pycp|FIXEDLIST PASS|language"
	"language_container_literals|container_literals.pycp|CONTAINER LITERALS PASS|language"
	"language_preproc_hash|preproc_hash.pycp|PREPROC HASH PASS|language"
	"language_comparison_chain|comparison_chain.pycp|COMPARISON CHAIN PASS|language"
	"language_string_nul|string_nul.pycp|STRING NUL PASS|language"
	"language_integer_parse|integer_parse.pycp|INTEGER PARSE PASS|language"
	"language_operators|operators.pycp|OPERATORS PASS|language"
	"language_bare_return|bare_return.pycp|BARE RETURN PASS|language"
	"language_multiline_callback|multiline_callback.pycp|CALLBACK PASS|language"
	"runtime_pycp_scope|pycp_scope.pycp|SCOPE PASS|runtime"
	"runtime_exception_safety|exception_safety.pycp|EXCEPTION SAFETY PASS|runtime"
	"runtime_numeric_semantics|numeric_semantics.pycp|NUMERIC SEMANTICS PASS|runtime"
	"runtime_map_view|map_view.pycp|MAP VIEW PASS|runtime"
	"runtime_gc_lifecycle|gc_lifecycle.pycp|GC LIFECYCLE PASS|runtime,object"
	"runtime_equality_semantics|equality_semantics.pycp|EQUALITY SEMANTICS PASS|runtime,object"
	"runtime_objects|objects.pycp|OBJECTS PASS|runtime,object"
	"runtime_catch_path|catch_path.pycp|CATCH PATH PASS|runtime,import"
	"runtime_exceptions|exceptions.pycp|EXCEPTIONS PASS|runtime"
	"runtime_exception_typeof|exception_typeof.pycp|EXCEPTION TYPEOF PASS|runtime"
	"runtime_frame_raii|frame_raii.pycp|FRAME RAII PASS|runtime"
	"runtime_exception_inheritance|exception_inheritance.pycp|EXCEPTION INHERITANCE PASS|runtime"
	"runtime_time_stdlib|time_stdlib.pycp|TIME PASS|runtime"
	"runtime_os_timeout|os_timeout.pycp|OS TIMEOUT PASS|runtime"
	"runtime_modules_stdlib|modules_stdlib.pycp|MODULES PASS|runtime,import"
	"import_circular|circular_import.pycp|CIRCULAR IMPORT PASS|import"
	"import_order|import_order.pycp|IMPORT ORDER PASS|import"
	"import_shadow|shadow_import.pycp|SHADOW IMPORT PASS|import"
	"import_init_failure|init_failure.pycp|INIT FAILURE ROLLBACK PASS|import"
	"vm_aot_issue_fixes|aot_issue_fixes.pycp|AOT ISSUES PASS|aot"
	"vm_aot_module_state|aot_module_state.pycp|MODULE STATE PASS|aot,object"
	"vm_aot_pkg|aot_pkg/main.pycp|AOT PKG PASS|aot,import"
)
foreach(_item IN LISTS _vm_cases)
	string(REPLACE "|" ";" _parts "${_item}")
	list(GET _parts 0 _name)
	list(GET _parts 1 _file)
	list(GET _parts 2 _marker)
	list(GET _parts 3 _labels)
	set(_wd "${PYCP_TEST_CASES}")
	set(_extra "")
	if(_name STREQUAL "runtime_platform_integration")
		set(_wd "${PYCP_TEST_WORK}/platform_integration")
		file(MAKE_DIRECTORY "${_wd}")
		list(APPEND _extra RUN_SERIAL TRUE TIMEOUT 120)
	elseif(_name STREQUAL "runtime_os_timeout" OR _name STREQUAL "runtime_time_stdlib")
		list(APPEND _extra RUN_SERIAL TRUE TIMEOUT 120)
	endif()
	pycp_add_success(${_name} "${_file}" "${_marker}" "${_labels}" WORK_DIR "${_wd}" ${_extra})
endforeach()

# platform_integration 使用独占可写工作目录，避免污染 cases/。
pycp_add_success(runtime_platform_integration "${PYCP_TEST_CASES}/platform_integration.pycp"
	"PLATFORM INTEGRATION PASS" "runtime"
	WORK_DIR "${PYCP_TEST_WORK}/platform_integration" RUN_SERIAL TRUE TIMEOUT 120)
file(MAKE_DIRECTORY "${PYCP_TEST_WORK}/platform_integration")
set_tests_properties(runtime_platform_integration PROPERTIES
	WORKING_DIRECTORY "${PYCP_TEST_WORK}/platform_integration")

# =====================================================================
# 2) 预处理 / REPL / 字节码 compile+run
# =====================================================================
pycp_add_success(preprocessor_output
	"" "" "language"
	FIRST_ARGS "-p|${PYCP_TEST_CASES}/preprocessor.pycp|-o|${PYCP_TEST_WORK}/preprocessed.pycp"
	EXPECT_FILE "${PYCP_TEST_WORK}/preprocessed.pycp"
	EXPECT_FILE_CONTAINS "# 100 \"virtual.pycp\"|Pycp")

pycp_add_success(repl_basic "" "REPL PASS" "language"
	STDIN_FILE "${PYCP_TEST_CASES}/repl_input.txt")

pycp_add_success(bytecode_compile_run
	"${PYCP_TEST_WORK}/language.cpycp" "LANGUAGE PASS" "runtime"
	FIRST_ARGS "-c|${PYCP_TEST_CASES}/language.pycp|-o|${PYCP_TEST_WORK}/language.cpycp")

# =====================================================================
# 3) 诊断 / 负例（内联夹具写在构建树，禁止写入 tests/）
# =====================================================================
pycp_add_failure(diag_syntax_format "${PYCP_TEST_CASES}/diagnostics_bad.pycp"
	"File|SyntaxError" "language,diagnostics")
pycp_add_failure(diag_undeclared_assign "${PYCP_TEST_CASES}/undeclared_assign.pycp"
	"NameError|'y' is not defined" "language,diagnostics")
pycp_add_failure(diag_uncaught_exception "${PYCP_TEST_CASES}/exceptions_uncaught.pycp"
	"Traceback (most recent call last):|in inner|ValueError: deep" "runtime,diagnostics")
pycp_add_failure(diag_try_fatal "${PYCP_TEST_CASES}/exceptions_fatal.pycp"
	"Traceback (most recent call last):|ValueError: fatal boom" "runtime,diagnostics"
	EXPECT_RC 1 FORBID "MUST NOT PRINT")
pycp_add_failure(diag_bare_throw "${PYCP_TEST_CASES}/exceptions_bad_throw.pycp"
	"bare 'throw'" "runtime,diagnostics")

# 内联负例源：id|source|expect
set(_diag_inline
	[==[bare_hash|let x = #|'#' must be followed by]==]
	[==[fixedlist_unclosed|let x = __HASH____LB__1, 2|SyntaxError]==]
	[==[map_unclosed|let x = #{"a": 1|SyntaxError]==]
	[==[args_default|func f(*args: List = 10) {}|*args cannot have a default value]==]
	[==[kwargs_default|func g(**kwargs: Map = #{}) {}|**kwargs cannot have a default value]==]
	[==[bare_star_empty|func h(*, **kwargs) {}|named arguments must follow bare *]==]
	[==[import_diag_path|import nonexistent_pkg_mod|./nonexistent_pkg_mod.pycp or ./nonexistent_pkg_mod.cpycp]==]
	[==[match_no_case|match 1 { 1 => 100 }|KW_CASE]==]
	[==[match_no_pattern|match 1 { case => 100 }|SyntaxError]==]
	[==[match_no_body|match 1 { case 1 }|unexpected OP_RBRACE]==]
	[==[match_no_rhs|match 1 { case 1 => }|SyntaxError]==]
	[==[match_bad_or|match 1 { case 1 or => 100 }|SyntaxError]==]
)
foreach(_item IN LISTS _diag_inline)
	string(REPLACE "|" ";" _parts "${_item}")
	list(GET _parts 0 _id)
	list(GET _parts 1 _src)
	list(GET _parts 2 _expect)
	set(_f "${PYCP_DIAG_CASES}/diag_${_id}.pycp")
	string(REPLACE "__HASH__" "#" _src "${_src}")
	string(REPLACE "__LB__" "[" _src "${_src}")
	file(WRITE "${_f}" "${_src}\n")
	pycp_add_failure(diag_${_id} "${_f}" "${_expect}" "language,diagnostics"
		WORK_DIR "${PYCP_DIAG_CASES}")
endforeach()

# 多行 match 负例（解释器与 AOT 共享 Parser）
set(_match_mixed_src "match 1 {\n    case 1 => 100\n    case x { io.print(x) }\n}\n")
set(_match_default_src "match 1 {\n    case other => 1\n    case 2 => 2\n}\n")
file(WRITE "${PYCP_DIAG_CASES}/diag_match_mixed.pycp" "${_match_mixed_src}")
file(WRITE "${PYCP_DIAG_CASES}/diag_match_default_mid.pycp" "${_match_default_src}")
pycp_add_failure(diag_match_mixed "${PYCP_DIAG_CASES}/diag_match_mixed.pycp"
	"cannot mix statement and expression branches" "language,diagnostics"
	WORK_DIR "${PYCP_DIAG_CASES}")
pycp_add_failure(diag_match_default_mid "${PYCP_DIAG_CASES}/diag_match_default_mid.pycp"
	"default binding branch must be the last" "language,diagnostics"
	WORK_DIR "${PYCP_DIAG_CASES}")
pycp_add_failure(diag_match_mixed_aot
	"-m|aot|${PYCP_DIAG_CASES}/diag_match_mixed.pycp|${PYCP_TEST_WORK}/diag_match_mixed_aot"
	"cannot mix statement and expression branches" "language,diagnostics,aot"
	WORK_DIR "${PYCP_DIAG_CASES}")
pycp_add_failure(diag_match_default_mid_aot
	"-m|aot|${PYCP_DIAG_CASES}/diag_match_default_mid.pycp|${PYCP_TEST_WORK}/diag_match_default_mid_aot"
	"default binding branch must be the last" "language,diagnostics,aot"
	WORK_DIR "${PYCP_DIAG_CASES}")

# break 带值（VM 与 AOT 生成期）
file(WRITE "${PYCP_DIAG_CASES}/bad_break_value.pycp" "loop if True {\n    break 1\n}\n")
pycp_add_failure(diag_break_value_vm "${PYCP_DIAG_CASES}/bad_break_value.pycp"
	"break with a value is only allowed" "language,diagnostics"
	WORK_DIR "${PYCP_DIAG_CASES}")
pycp_add_failure(diag_break_value_aot
	"-m|aot|${PYCP_DIAG_CASES}/bad_break_value.pycp|${PYCP_TEST_WORK}/bad_break_value_aot"
	"break with a value is only allowed" "language,diagnostics,aot"
	WORK_DIR "${PYCP_DIAG_CASES}")

# f-string 负例：id|source|expect
set(_fstr_cases
	[==[unterminated|io.print(f"{1")|unterminated f-string interpolation.]==]
	[==[empty_expr|io.print(f"{}")|empty expression in f-string interpolation.]==]
	[==[conversion|let a = 1
io.print(f"{a!s}")|conversion specifiers (!s / !r) are not supported]==]
	[==[format_spec|let a = 1
io.print(f"{a:d}")|format specifiers are not supported]==]
	[==[single_rbrace|io.print(f"}")|single '}' in f-string]==]
	[==[nested|io.print(f"{f"x"}")|nested f-strings are not supported.]==]
	[==[multiline|io.print(f"a
b")|f-string literals must be single-line.]==]
	[==[block_expr|io.print(f"{loop { break 1 }}")|block expressions]==]
)
foreach(_item IN LISTS _fstr_cases)
	string(REPLACE "|" ";" _parts "${_item}")
	list(GET _parts 0 _id)
	list(GET _parts 1 _src)
	list(GET _parts 2 _expect)
	set(_f "${PYCP_DIAG_CASES}/fstr_bad_${_id}.pycp")
	file(WRITE "${_f}" "${_src}\n")
	pycp_add_failure(fstr_diag_${_id} "${_f}" "${_expect}" "language,diagnostics"
		WORK_DIR "${PYCP_DIAG_CASES}")
endforeach()

# =====================================================================
# 4) 动态导入与包角色
# =====================================================================
file(MAKE_DIRECTORY "${PYCP_TEST_WORK}/cpycp_mod")
file(WRITE "${PYCP_DIAG_CASES}/bytevalue_src.pycp" "let value = 41\n")
file(WRITE "${PYCP_TEST_WORK}/cpycp_mod/main.pycp" "import io\nimport bytevalue\nio.print(bytevalue.value)\n")
pycp_add_success(import_dynamic_cpycp "main.pycp" "" "import"
	FIRST_ARGS "-c|${PYCP_DIAG_CASES}/bytevalue_src.pycp|-o|${PYCP_TEST_WORK}/cpycp_mod/bytevalue.cpycp"
	EXPECT_EXACT "41"
	WORK_DIR "${PYCP_TEST_WORK}/cpycp_mod")

if(WIN32)
	set(_io_ext "dll")
elseif(APPLE)
	set(_io_ext "dylib")
else()
	set(_io_ext "so")
endif()
file(MAKE_DIRECTORY "${PYCP_TEST_WORK}/badmod")
file(WRITE "${PYCP_TEST_WORK}/badmod/main.pycp" "import badmod\n")
# 由构建目标直接提供 PRE_COPY_SRC，并显式建立构建依赖，避免 MSVC 下路径假设错误。
add_custom_target(pycp_test_fixtures ALL
	COMMAND ${CMAKE_COMMAND} -E make_directory "${PYCP_TEST_WORK}/badmod"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different
		"$<TARGET_FILE:PycpBuiltin_io_shared>"
		"${PYCP_TEST_WORK}/badmod/badmod.${_io_ext}"
	DEPENDS PycpBuiltin_io_shared pycp-dist
)
pycp_add_failure(import_bad_native_entry "main.pycp" "has no entry symbol" "import"
	WORK_DIR "${PYCP_TEST_WORK}/badmod"
	PRE_COPY_SRC "$<TARGET_FILE:PycpBuiltin_io_shared>"
	PRE_COPY_DST "${PYCP_TEST_WORK}/badmod/badmod.${_io_ext}")

pycp_add_success(package_role_library
	"${PYCP_TEST_CASES}/import_lib.pycp" "" "import"
	WORK_DIR "${PYCP_TEST_CASES}/packages" FORBID "Error")
pycp_add_failure(package_role_program_import
	"${PYCP_TEST_CASES}/import_prog.pycp" "declared as a program" "import"
	WORK_DIR "${PYCP_TEST_CASES}/packages")
pycp_add_failure(package_role_library_as_program
	"-m|lib_pkg" "cannot be run as a program" "import"
	WORK_DIR "${PYCP_TEST_CASES}/packages")

# =====================================================================
# 5) 安装环境脚本转义与去重（POSIX，zsh 存在时注册）
# =====================================================================
if(NOT WIN32)
	find_program(PYCP_ZSH_EXECUTABLE zsh)
	if(PYCP_ZSH_EXECUTABLE)
		set(_env_home "${PYCP_TEST_WORK}/install_env/home")
		set(_env_prefix "${PYCP_TEST_WORK}/install_env/a\"b\$c\`d")
		file(MAKE_DIRECTORY "${_env_home}")
		add_test(NAME install_env_script_escape
			COMMAND "${CMAKE_COMMAND}"
				"-DPYCP=${CMAKE_COMMAND}"
				"-DFIRST_ARGS=-DPYCP_INSTALL_ENV=ON|-DCMAKE_INSTALL_PREFIX=${_env_prefix}|-P|${CMAKE_SOURCE_DIR}/cmake/PycpInstallEnv.cmake"
				"-DEXPECT_FILE=${_env_home}/.zshrc"
				"-DEXPECT_FILE_CONTAINS=export PYCP_HOME=|export PATH="
				"-DWORK_DIR=${PYCP_TEST_WORK}"
				"-DLOG_DIR=${PYCP_TEST_LOGS}"
				"-DLOG_NAME=install_env_script_escape"
				"-P" "${PYCP_TEST_SCRIPT_DIR}/PycpExpectSuccess.cmake")
		pycp_test_props(install_env_script_escape "${PYCP_TEST_WORK}" 60 "runtime,install")
		set_tests_properties(install_env_script_escape PROPERTIES
			RUN_SERIAL TRUE
			ENVIRONMENT "${PYCP_TEST_ENV};HOME=${_env_home};SHELL=${PYCP_ZSH_EXECUTABLE}")
	endif()
endif()

# =====================================================================
# 6) C / C++ 自测目标与 CTest 注册（使用 CMake 目标，不调用 gcc/c++）
# =====================================================================
set(_cpp_selftests
	"pycp_selftest_capi|${CMAKE_CURRENT_SOURCE_DIR}/cases/capi.c|CAPI PASS"
	"pycp_selftest_gc|${CMAKE_CURRENT_SOURCE_DIR}/cases/gc_selftest.cpp|GC SELFTEST PASS"
	"pycp_selftest_bytecode|${CMAKE_CURRENT_SOURCE_DIR}/cases/bytecode_selftest.cpp|BYTECODE SELFTEST PASS"
	"pycp_selftest_equality|${CMAKE_CURRENT_SOURCE_DIR}/cases/equality_selftest.cpp|EQUALITY SELFTEST PASS"
	"pycp_selftest_import_cache|${CMAKE_CURRENT_SOURCE_DIR}/cases/import_cache_selftest.cpp|IMPORT CACHE SELFTEST PASS"
	"pycp_selftest_interop|${CMAKE_SOURCE_DIR}/src/abi/PycpInteropSelfTest.cpp|INTEROP OK"
)
foreach(_item IN LISTS _cpp_selftests)
	string(REPLACE "|" ";" _parts "${_item}")
	list(GET _parts 0 _target)
	list(GET _parts 1 _src)
	list(GET _parts 2 _marker)
	add_executable(${_target} "${_src}")
	target_include_directories(${_target} PRIVATE "${CMAKE_SOURCE_DIR}/src")
	target_link_libraries(${_target} PRIVATE ${PYCP_RUNTIME_TARGET})
	if(NOT BUILD_RUNTIME_SHARED)
		target_compile_definitions(${_target} PRIVATE PYCP_STATIC)
	endif()
	if(_src MATCHES "\\.c$")
		set_source_files_properties("${_src}" PROPERTIES LANGUAGE C C_STANDARD 11)
	endif()
	add_test(NAME ${_target}
		COMMAND "${CMAKE_COMMAND}"
			"-DPYCP=$<TARGET_FILE:${_target}>"
			"-DRUN_MAIN=1"
			"-DEXPECT=${_marker}"
			"-DWORK_DIR=${PYCP_TEST_WORK}"
			"-DLOG_DIR=${PYCP_TEST_LOGS}"
			"-DLOG_NAME=${_target}"
			"-P" "${PYCP_TEST_SCRIPT_DIR}/PycpExpectSuccess.cmake")
	pycp_test_props(${_target} "${PYCP_TEST_WORK}" 60 "runtime;cpp-api")
endforeach()

# BUILD_TEST=ON 的内部运行时自测同样纳入 CTest
if(TARGET pycp-selftest)
	add_test(NAME runtime_pycp_selftest
		COMMAND "${CMAKE_COMMAND}"
			"-DPYCP=$<TARGET_FILE:pycp-selftest>"
			"-DRUN_MAIN=1"
			"-DWORK_DIR=${PYCP_TEST_WORK}"
			"-DLOG_DIR=${PYCP_TEST_LOGS}"
			"-DLOG_NAME=runtime_pycp_selftest"
			"-P" "${PYCP_TEST_SCRIPT_DIR}/PycpExpectSuccess.cmake")
	pycp_test_props(runtime_pycp_selftest "${PYCP_TEST_WORK}" 60 "runtime;cpp-api")
endif()
if(TARGET pycp-hooks-test)
	add_test(NAME runtime_hooks_selftest
		COMMAND "${CMAKE_COMMAND}"
			"-DPYCP=$<TARGET_FILE:pycp-hooks-test>"
			"-DRUN_MAIN=1"
			"-DEXPECT=HOOKS OK"
			"-DWORK_DIR=${PYCP_TEST_WORK}"
			"-DLOG_DIR=${PYCP_TEST_LOGS}"
			"-DLOG_NAME=runtime_hooks_selftest"
			"-P" "${PYCP_TEST_SCRIPT_DIR}/PycpExpectSuccess.cmake")
	pycp_test_props(runtime_hooks_selftest "${PYCP_TEST_WORK}" 60 "runtime;cpp-api")
endif()
if(TARGET pycp-interop-test)
	add_test(NAME runtime_interop_selftest
		COMMAND "${CMAKE_COMMAND}"
			"-DPYCP=$<TARGET_FILE:pycp-interop-test>"
			"-DRUN_MAIN=1"
			"-DEXPECT=INTEROP OK"
			"-DWORK_DIR=${PYCP_TEST_WORK}"
			"-DLOG_DIR=${PYCP_TEST_LOGS}"
			"-DLOG_NAME=runtime_interop_selftest"
			"-P" "${PYCP_TEST_SCRIPT_DIR}/PycpExpectSuccess.cmake")
	pycp_test_props(runtime_interop_selftest "${PYCP_TEST_WORK}" 60 "runtime;cpp-api")
endif()

# =====================================================================
# 7) AOT 生成/构建/运行（21 个正常 + 负例/诊断/源码断言）
# =====================================================================
pycp_add_success(aot_help "-m|aot|--help" "usage: pycp -m aot" "aot")

pycp_add_aot_case(aot_entry "aot_entry.pycp" "aot_entry" "AOT PASS" "aot,build"
	EXTRA_ARGS "--show-imports")
pycp_add_aot_case(aot_project_expect_fail "project/main.pycp" "main" "" "aot,build"
	EXTRA_ARGS "--compile-modules=static" EXPECT_FAIL "name 's' is not defined"
	EXPECT_FAIL_STAGE "run")
pycp_add_aot_case(aot_exceptions "aot_exceptions.pycp" "aot_exceptions" "AOT EXCEPTIONS PASS" "aot,build")
pycp_add_aot_case(aot_exception_inheritance "exception_inheritance.pycp" "exception_inheritance" "EXCEPTION INHERITANCE PASS" "aot,build")
pycp_add_aot_case(aot_exception_typeof_static "exception_typeof.pycp" "exception_typeof" "EXCEPTION TYPEOF PASS" "aot,build"
	EXTRA_ARGS "--compile-modules=static")
pycp_add_aot_case(aot_issue_fixes "aot_issue_fixes.pycp" "aot_issue_fixes" "AOT ISSUES PASS" "aot,build")
pycp_add_aot_case(aot_module_state "aot_module_state.pycp" "aot_module_state" "MODULE STATE PASS" "aot,build")
pycp_add_aot_case(aot_objects "objects.pycp" "objects" "OBJECTS PASS" "aot,build")
pycp_add_aot_case(aot_pkg_run "aot_pkg/main.pycp" "main" "AOT PKG PASS" "aot,build")
pycp_add_aot_case(aot_circular_import "circular_import.pycp" "circular_import" "CIRCULAR IMPORT PASS" "aot,build")
pycp_add_aot_case(aot_circular_import_static "circular_import.pycp" "circular_import" "CIRCULAR IMPORT PASS" "aot,build"
	EXTRA_ARGS "--compile-modules=static")
pycp_add_aot_case(aot_import_order "import_order.pycp" "import_order" "IMPORT ORDER PASS" "aot,build")
pycp_add_aot_case(aot_shadow_import "shadow_import.pycp" "shadow_import" "SHADOW IMPORT PASS" "aot,build")
pycp_add_aot_case(aot_container_literals "container_literals.pycp" "container_literals" "CONTAINER LITERALS PASS" "aot,build")
pycp_add_aot_case(aot_match_case "match_case.pycp" "match_case" "MATCH CASE PASS" "aot,build")
pycp_add_aot_case(aot_comparison_chain "comparison_chain.pycp" "comparison_chain" "COMPARISON CHAIN PASS" "aot,build")
pycp_add_aot_case(aot_catch_path "catch_path.pycp" "catch_path" "CATCH PATH PASS" "aot,build")
pycp_add_aot_case(aot_rebind_from_import "aot_rebind_from_import.pycp" "aot_rebind_from_import" "fake" "aot,build"
	REQUIRE_SOURCE_CONTAINS "PycpModule_aot_rebind_from_import_Reset|g_c[1]"
	REQUIRE_SOURCE_NOT_CONTAINS "g_c[0]")
pycp_add_aot_case(aot_rebind_static "aot_rebind_from_import.pycp" "aot_rebind_from_import" "fake" "aot,build"
	EXTRA_ARGS "--compile-modules=static"
	REQUIRE_SOURCE_CONTAINS "Pycp::InitStaticModule(\"aot_rebind_helper\", &PycpModule_aot_rebind_helper)"
	REQUIRE_SOURCE_NOT_CONTAINS "ImportModule(\"aot_rebind_helper\")")
pycp_add_aot_case(aot_mode_pkg_debug "aot_mode_pkg" "aot_mode_pkg" "AOT MODE PASS" "aot,build"
	REQUIRE_GENERATED_CMAKE_CONTAINS "# AOT mode     : debug")
pycp_add_aot_case(aot_mode_pkg_release "aot_mode_pkg" "aot_mode_pkg" "AOT MODE PASS" "aot,build"
	EXTRA_ARGS "--mode=release"
	REQUIRE_GENERATED_CMAKE_CONTAINS "# AOT mode     : release")

pycp_add_failure(aot_compile_fail_import_in_func
	"-m|aot|${PYCP_TEST_CASES}/aot_bad_import_in_func.pycp|${PYCP_TEST_WORK}/aot_cfail_import_in_func"
	"AOT unsupported" "aot,diagnostics")
pycp_add_failure(aot_compile_fail_delete
	"-m|aot|${PYCP_TEST_CASES}/aot_bad_delete.pycp|${PYCP_TEST_WORK}/aot_cfail_delete"
	"AOT unsupported" "aot,diagnostics")

pycp_add_aot_case(aot_diag_release "aot_error.pycp" "aot_error" "" "aot,diagnostics"
	EXTRA_ARGS "--mode=release" EXPECT_FAIL "ValueError: bad input"
	EXPECT_FAIL_FORBID "Traceback|File \"|line")
pycp_add_aot_case(aot_diag_debug "aot_error.pycp" "aot_error" "" "aot,diagnostics"
	EXTRA_ARGS "--mode=debug" EXPECT_FAIL
	"Traceback (most recent call last):|File|line|ValueError: bad input")

# =====================================================================
# 8) Object-centric VM/AOT 语义一致性专项
# =====================================================================
add_test(NAME vm_aot_consistency
	COMMAND "${CMAKE_COMMAND}"
		"-DPYCP=${PYCP_TEST_EXE}"
		"-DCASE=${CMAKE_CURRENT_SOURCE_DIR}/fixtures/object_centric/short_circuit.pycp"
		"-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/aot/vm_aot_consistency"
		"-DPYCP_DIST=${PYCP_TEST_DIST}"
		"-DWORK_DIR=${PYCP_TEST_CASES}"
		"-DLOG_DIR=${PYCP_TEST_LOGS}"
		"-DPYCP_AOT_BUILD_JOBS=${PYCP_AOT_BUILD_JOBS}"
		${PYCP_TOOLCHAIN_ARGS}
		-P "${PYCP_TEST_SCRIPT_DIR}/PycpObjectCentric.cmake")
pycp_test_props(vm_aot_consistency "${PYCP_TEST_CASES}" 300 "aot,semantic,object"
	PROCESSORS "${PYCP_AOT_TEST_PROCESSORS}")

# =====================================================================
# 9) AOT 等价性：逐用例注册（debug / release），由 CTest 并行调度
# =====================================================================
string(REPLACE "|" ";" _pycp_equiv_cases_list "${_pycp_equiv_case_list}")
foreach(_aot_mode IN ITEMS debug release)
	if(_aot_mode STREQUAL "debug")
		set(_xfail_list "${_pycp_equiv_xfail_debug}")
	else()
		set(_xfail_list "${_pycp_equiv_xfail_release}")
	endif()
	foreach(_case IN LISTS _pycp_equiv_cases_list)
		if(_case STREQUAL "")
			continue()
		endif()
		get_filename_component(_case_abs "${_case}" ABSOLUTE)
		get_filename_component(_case_dir "${_case_abs}" DIRECTORY)
		get_filename_component(_case_we "${_case_abs}" NAME_WE)
		set(_rel "${_case_abs}")
		string(REPLACE "${CMAKE_CURRENT_SOURCE_DIR}/" "" _rel "${_rel}")
		set(_xfail 0)
		if(_rel IN_LIST _xfail_list)
			set(_xfail 1)
		endif()
		string(REPLACE "/" "_" _rel_id "${_rel}")
		string(REPLACE "." "_" _rel_id "${_rel_id}")
		set(_name "equiv_${_rel_id}_${_aot_mode}")
		set(_labels "aot,equivalence,${_aot_mode},equivalence_${_aot_mode}")
		if(_xfail)
			list(APPEND _labels "aot,xfail")
		endif()
		foreach(_mode IN ITEMS shared static)
			# skip-static：仅跳过 static 模式，shared 模式仍必须执行并通过。
			if(_mode STREQUAL "static" AND _rel IN_LIST _pycp_equiv_skip_static)
				continue()
			endif()
			add_test(NAME "${_name}_${_mode}"
				COMMAND "${CMAKE_COMMAND}"
					"-DPYCP=${PYCP_TEST_EXE}"
					"-DPYCP_DIST=${PYCP_TEST_DIST}"
					"-DCASE_ABS=${_case_abs}"
					"-DMODE=${_mode}"
					"-DAOT_MODE=${_aot_mode}"
					"-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/equiv/${_rel_id}_${_mode}_${_aot_mode}"
					"-DLOG_DIR=${PYCP_TEST_LOGS}"
					"-DLOG_NAME=${_name}_${_mode}"
					"-DXFAIL=${_xfail}"
					"-DPYCP_AOT_BUILD_JOBS=${PYCP_AOT_BUILD_JOBS}"
					${PYCP_TOOLCHAIN_ARGS}
					-P "${PYCP_TEST_SCRIPT_DIR}/PycpAotEquivalenceCase.cmake")
			pycp_test_props("${_name}_${_mode}" "${_case_dir}" 300 "${_labels}"
				PROCESSORS "${PYCP_AOT_TEST_PROCESSORS}")
		endforeach()
	endforeach()
endforeach()
