#ifndef PYCP_CAPI_H
#define PYCP_CAPI_H

/* =====================================================================
 * Pycp 规范 C API（C89/C99 兼容）
 * ---------------------------------------------------------------------
 * 设计约定：
 *   1) 所有对象以不透明句柄 PycpHandle 表示，C 端不接触 C++ 类布局；
 *   2) 可能失败的操作返回 Pycp_Result，正常路径零错误对象构造；
 *   3) C++ 异常在 CAPI 边界统一 catch，转换为错误码 + 固定缓冲描述，
 *      绝不跨 extern "C" 外泄（对 C / FFI 是 UB）；
 *   4) value 为 Owned（调用方负责 PycpCAPI_Decref 或 Pycp_Result_Discard）；
 *      入参为 Borrowed（调用方保留自己的引用）；
 *   5) 旧 PYCP_* C 符号保留兼容，语义不变但内部转发到本 CAPI。
 *
 * 本头与 src/abi/PycpABI.hpp 的 namespace Pycp C++ ABI 并存：后者签名
 * 不变，供 VM / 存量 AOT 产物 / stdlib 原生扩展使用。
 * ===================================================================== */

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- 导出宏（与 PycpConfig.hpp 的 PYCP_C_API 语义一致，但不依赖 C++ 头） ---- */
#if defined(_WIN32)
	#ifdef PYCP_STATIC
		#define PYCP_CAPI_EXPORT
	#elif defined(PYCP_BUILD_DLL)
		#define PYCP_CAPI_EXPORT __declspec(dllexport)
	#else
		#define PYCP_CAPI_EXPORT __declspec(dllimport)
	#endif
#else
	#define PYCP_CAPI_EXPORT __attribute__((visibility("default")))
#endif

/* 所有导出入口在 C++ 侧均为 noexcept；C 侧为空宏。 */
#ifdef __cplusplus
	#define PYCP_CAPI_NOEXCEPT noexcept
#else
	#define PYCP_CAPI_NOEXCEPT
#endif

/* ---- 不透明句柄 ---- */
typedef struct PycpObjectHandle* PycpHandle;
/* 执行环境不是 Object，使用独立的不透明句柄。 */
typedef struct PycpEnvironmentHandle* PycpEnvHandle;

/* ---- 状态与错误码 ---- */
typedef enum {
	PYCP_OK = 0,
	PYCP_ERR_TYPE = 1,
	PYCP_ERR_NAME = 2,
	PYCP_ERR_ATTRIBUTE = 3,
	PYCP_ERR_IMPORT = 4,
	PYCP_ERR_SYNTAX = 5,
	PYCP_ERR_IO = 6,
	PYCP_ERR_FILE_NOT_FOUND = 7,
	PYCP_ERR_INDEX = 8,
	PYCP_ERR_VALUE = 9,
	PYCP_ERR_RUNTIME = 10,
	PYCP_ERR_MATCH = 11,
	PYCP_ERR_STOP_ITERATION = 12,
	PYCP_ERR_UNKNOWN = 127
} PycpStatus;

/* 固定缓冲错误描述：避免慢路径以外的堆分配。 */
#define PYCP_ERROR_STR_SIZE 256
#define PYCP_ERROR_FILE_SIZE 256

typedef struct {
	int32_t code;                       /* PycpStatus */
	char type[PYCP_ERROR_STR_SIZE];     /* 异常类名（如 TypeError） */
	char message[PYCP_ERROR_STR_SIZE];  /* 错误文案（不含位置块） */
	char file[PYCP_ERROR_FILE_SIZE];    /* 出错文件（可为空） */
	int32_t line;                       /* 出错行号（-1 表示未知） */
} PycpError;

typedef struct {
	PycpHandle value;   /* Owned；调用方负责释放 */
	PycpStatus code;    /* PYCP_OK 时 error 内容未定义 */
	PycpError error;
} Pycp_Result;

/* ---- Result 工具 ---- */
PYCP_CAPI_EXPORT int PycpCAPI_IsOk(const Pycp_Result* result) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_Discard(Pycp_Result* result) PYCP_CAPI_NOEXCEPT;  /* 释放 value 并清零 */
PYCP_CAPI_EXPORT const char* PycpCAPI_ErrorMessage(const Pycp_Result* result) PYCP_CAPI_NOEXCEPT;

/* ---- 生命周期 ---- */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_InitializeEx(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_FinalizeEx(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT const PycpError* PycpCAPI_LastError(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_Initialize(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_Finalize(void) PYCP_CAPI_NOEXCEPT;

/* ---- 引用计数与 GC（入参 Borrowed） ---- */
PYCP_CAPI_EXPORT void PycpCAPI_Incref(PycpHandle h) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_Decref(PycpHandle h) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_GC_Track(PycpHandle h) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_GC_Untrack(PycpHandle h) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_GC_AddRoot(PycpHandle h) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_GC_RemoveRoot(PycpHandle h) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_GC_Collect(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT size_t PycpCAPI_GC_LiveCount(void) PYCP_CAPI_NOEXCEPT;

/* ---- 工厂（返回 Owned） ---- */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Integer(long long value) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Float(double value) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_String(const char* utf8) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_None(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Boolean(int truthy) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_List(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Map(void) PYCP_CAPI_NOEXCEPT;

/* ---- 运算（入参 Borrowed，返回 Owned） ---- */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Add(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Sub(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Mul(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Div(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Pow(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_LShift(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_RShift(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_BitOr(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_BitXor(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_BitAnd(PycpHandle lhs, PycpHandle rhs) PYCP_CAPI_NOEXCEPT;

/* op: 0=LT 1=LE 2=EQ 3=NE 4=GT 5=GE */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Compare(PycpHandle lhs, PycpHandle rhs, int op) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Contains(PycpHandle container, PycpHandle value) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Not(PycpHandle value) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT int PycpCAPI_IsFalse(PycpHandle value) PYCP_CAPI_NOEXCEPT;  /* 不抛异常 */

/* ---- 调用 ---- */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Call(PycpHandle callable, PycpHandle* argv, size_t argc) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_CallKw(PycpHandle callable, PycpHandle* argv,
                                             size_t argc, PycpHandle kwargs) PYCP_CAPI_NOEXCEPT;

/* ---- 属性 / 下标 ---- */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_GetAttr(PycpHandle obj, const char* name) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_SetAttr(PycpHandle obj, const char* name, PycpHandle value) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_GetItem(PycpHandle obj, PycpHandle key) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_SetItem(PycpHandle obj, PycpHandle key, PycpHandle value) PYCP_CAPI_NOEXCEPT;

/* ---- 迭代协议：返回 PYCP_OK 表示拿到一个元素；PYCP_ERR_STOP_ITERATION 表示结束 ---- */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Iterator(PycpHandle obj) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Next(PycpHandle iterator) PYCP_CAPI_NOEXCEPT;

/* ---- 模块 ---- */
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_ImportModule(const char* name) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_SetModuleSearchDir(const char* dir) PYCP_CAPI_NOEXCEPT;

/* ---- 执行环境（快路径可选使用） ---- */
PYCP_CAPI_EXPORT PycpEnvHandle PycpCAPI_Env_New(void) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_Env_Free(PycpEnvHandle env) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT Pycp_Result PycpCAPI_Env_Lookup(PycpEnvHandle env, const char* name) PYCP_CAPI_NOEXCEPT;
PYCP_CAPI_EXPORT void PycpCAPI_Env_Store(PycpEnvHandle env, const char* name, PycpHandle value) PYCP_CAPI_NOEXCEPT;

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* PYCP_CAPI_H */
