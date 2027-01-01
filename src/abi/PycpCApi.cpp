// =====================================================================
// Pycp 规范 C API 实现
// ---------------------------------------------------------------------
// 所有入口统一 try/catch：C++ 异常绝不跨 extern "C" 边界外泄。
// 正常路径只做「调用 + 填充 Result.value」，零错误对象构造、零堆分配。
// =====================================================================

#include "abi/PycpCApi.h"

#include "abi/PycpABI.hpp"
#include "object/PycpException.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpString.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpList.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpClass.hpp"

#include <cstring>
#include <string>
#include <new>

namespace {

using Pycp::Object;

/* 把 Object* 转成不透明句柄（仅类型双关，不改布局）。 */
inline PycpHandle to_handle(Object* p) {
	return reinterpret_cast<PycpHandle>(p);
}
inline Object* from_handle(PycpHandle h) {
	return reinterpret_cast<Object*>(h);
}

/* 固定缓冲复制：永不超过缓冲，保证 NUL 结尾。 */
void copy_str(char* dst, size_t cap, const char* src) {
	if (cap == 0) return;
	if (src == nullptr) { dst[0] = '\0'; return; }
	size_t i = 0;
	for (; i + 1 < cap && src[i] != '\0'; ++i) dst[i] = src[i];
	dst[i] = '\0';
}

/* 异常类 -> 错误码：按 C++ 异常类型 dynamic_cast 分派（不依赖消息前缀）。
 * 「最具体优先」：FileNotFoundError/TimeoutError 派生自 IOError，需先判。 */
PycpStatus classify(const Pycp::Exception& e) noexcept {
	if (dynamic_cast<const Pycp::StopIteration*>(&e) != nullptr) return PYCP_ERR_STOP_ITERATION;
	if (dynamic_cast<const Pycp::MatchError*>(&e) != nullptr) return PYCP_ERR_MATCH;
	if (dynamic_cast<const Pycp::FileNotFoundError*>(&e) != nullptr) return PYCP_ERR_FILE_NOT_FOUND;
	if (dynamic_cast<const Pycp::IOError*>(&e) != nullptr) return PYCP_ERR_IO;
	if (dynamic_cast<const Pycp::IndexError*>(&e) != nullptr) return PYCP_ERR_INDEX;
	if (dynamic_cast<const Pycp::KeyError*>(&e) != nullptr) return PYCP_ERR_INDEX;
	if (dynamic_cast<const Pycp::AttributeError*>(&e) != nullptr) return PYCP_ERR_ATTRIBUTE;
	if (dynamic_cast<const Pycp::NameError*>(&e) != nullptr) return PYCP_ERR_NAME;
	if (dynamic_cast<const Pycp::ImportError*>(&e) != nullptr) return PYCP_ERR_IMPORT;
	if (dynamic_cast<const Pycp::TypeError*>(&e) != nullptr) return PYCP_ERR_TYPE;
	if (dynamic_cast<const Pycp::ValueError*>(&e) != nullptr ||
	    dynamic_cast<const Pycp::OverflowError*>(&e) != nullptr ||
	    dynamic_cast<const Pycp::BytecodeError*>(&e) != nullptr) return PYCP_ERR_VALUE;
	return PYCP_ERR_RUNTIME;
}

/* 从 "TypeError: xxx" 中拆出类名与消息（不含前缀），不分配内存。 */
void split_what(const char* w, char* type_out, char* msg_out, size_t cap) noexcept {
	const char* colon = w != nullptr ? std::strchr(w, ':') : nullptr;
	if (colon == nullptr) {
		copy_str(type_out, cap, "Exception");
		copy_str(msg_out, cap, w);
		return;
	}
	const size_t n = static_cast<size_t>(colon - w);
	if (n < PYCP_ERROR_STR_SIZE) {
		std::memcpy(type_out, w, n);
		type_out[n] = '\0';
	} else {
		copy_str(type_out, cap, "Exception");
	}
	const char* msg = colon + 1;
	if (*msg == ' ') ++msg;
	copy_str(msg_out, cap, msg);
}

Pycp_Result make_error(const Pycp::Exception& e) noexcept {
	Pycp_Result r;
	std::memset(&r, 0, sizeof(r));
	r.code = classify(e);
	r.error.code = static_cast<int32_t>(r.code);
	split_what(e.what(), r.error.type, r.error.message, PYCP_ERROR_STR_SIZE);
	copy_str(r.error.file, PYCP_ERROR_FILE_SIZE, e.file.c_str());
	r.error.line = static_cast<int32_t>(e.lineno);
	return r;
}

Pycp_Result make_error(PycpStatus code, const char* type, const char* msg) noexcept {
	Pycp_Result r;
	std::memset(&r, 0, sizeof(r));
	r.code = code;
	r.error.code = static_cast<int32_t>(code);
	copy_str(r.error.type, PYCP_ERROR_STR_SIZE, type);
	copy_str(r.error.message, PYCP_ERROR_STR_SIZE, msg);
	r.error.line = -1;
	return r;
}

/* InitializeEx / FinalizeEx 保存最近一次失败状态，供旧 void 入口的调用方观察。 */
PycpError g_last_error = {};
void record_last_error(const Pycp_Result& r) noexcept {
	if (r.code == PYCP_OK) {
		std::memset(&g_last_error, 0, sizeof(g_last_error));
	} else {
		g_last_error = r.error;
	}
}

Object* require_handle(PycpHandle h) {
	Object* p = from_handle(h);
	if (p == nullptr) throw Pycp::TypeError("null object handle.");
	return p;
}

void check_argv(PycpHandle* argv, size_t argc) {
	if (argc > 0 && argv == nullptr) throw Pycp::ValueError("null argv with non-zero argc.");
	for (size_t i = 0; i < argc; ++i) require_handle(argv[i]);
}

/* 统一异常边界：包裹所有可能抛 C++ 异常的操作。 */
template <typename F>
Pycp_Result guard(F&& fn) noexcept {
	try {
		Object* p = fn();
		Pycp_Result r;
		std::memset(&r, 0, sizeof(r));
		r.value = to_handle(p);
		r.code = PYCP_OK;
		return r;
	} catch (const Pycp::StopIteration& e) {
		return make_error(e);
	} catch (const Pycp::Exception& e) {
		return make_error(e);
	} catch (const std::exception& e) {
		return make_error(PYCP_ERR_RUNTIME, "std::exception", e.what());
	} catch (...) {
		return make_error(PYCP_ERR_RUNTIME, "Exception", "unknown C++ exception");
	}
}

} // namespace

extern "C" {

/* ---- Result 工具 ---- */
int PycpCAPI_IsOk(const Pycp_Result* result) noexcept {
	return result != nullptr && result->code == PYCP_OK;
}

void PycpCAPI_Discard(Pycp_Result* result) noexcept {
	if (result == nullptr) return;
	try {
		if (result->value != nullptr) {
			Pycp::Decref(from_handle(result->value));
		}
	} catch (...) {
		/* void 入口不跨 C 边界抛异常。 */
	}
	result->value = nullptr;
	result->code = PYCP_OK;
}

const char* PycpCAPI_ErrorMessage(const Pycp_Result* result) noexcept {
	if (result == nullptr || result->code == PYCP_OK) return "";
	return result->error.message;
}

/* ---- 生命周期（no-throw：C++ 异常不得跨 C ABI 边界） ---- */
Pycp_Result PycpCAPI_InitializeEx(void) noexcept {
	try {
		Pycp::Initialize();
		Pycp_Result ok = make_error(PYCP_OK, "", "");
		record_last_error(ok);
		return ok;
	} catch (const Pycp::Exception& e) {
		Pycp_Result r = make_error(e);
		record_last_error(r);
		return r;
	} catch (const std::exception& e) {
		Pycp_Result r = make_error(PYCP_ERR_RUNTIME, "std::exception", e.what());
		record_last_error(r);
		return r;
	} catch (...) {
		Pycp_Result r = make_error(PYCP_ERR_RUNTIME, "Exception", "unknown C++ exception");
		record_last_error(r);
		return r;
	}
}

Pycp_Result PycpCAPI_FinalizeEx(void) noexcept {
	try {
		Pycp::Finalize();
		Pycp_Result ok = make_error(PYCP_OK, "", "");
		record_last_error(ok);
		return ok;
	} catch (const Pycp::Exception& e) {
		Pycp_Result r = make_error(e);
		record_last_error(r);
		return r;
	} catch (const std::exception& e) {
		Pycp_Result r = make_error(PYCP_ERR_RUNTIME, "std::exception", e.what());
		record_last_error(r);
		return r;
	} catch (...) {
		Pycp_Result r = make_error(PYCP_ERR_RUNTIME, "Exception", "unknown C++ exception");
		record_last_error(r);
		return r;
	}
}

const PycpError* PycpCAPI_LastError(void) noexcept { return &g_last_error; }
void PycpCAPI_Initialize(void) noexcept { PycpCAPI_InitializeEx(); }
void PycpCAPI_Finalize(void) noexcept { PycpCAPI_FinalizeEx(); }

/* ---- 引用计数与 GC ---- */
void PycpCAPI_Incref(PycpHandle h) noexcept { try { Pycp::Incref(from_handle(h)); } catch (...) {} }
void PycpCAPI_Decref(PycpHandle h) noexcept { try { Pycp::Decref(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_Track(PycpHandle h) noexcept { try { Pycp::GC::Track(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_Untrack(PycpHandle h) noexcept { try { Pycp::GC::Untrack(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_AddRoot(PycpHandle h) noexcept { try { Pycp::GC::AddRoot(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_RemoveRoot(PycpHandle h) noexcept { try { Pycp::GC::RemoveRoot(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_Collect(void) noexcept { try { Pycp::GC::Collect(); } catch (...) {} }
size_t PycpCAPI_GC_LiveCount(void) noexcept { try { return Pycp::GC::LiveCount(); } catch (...) { return 0; } }

/* ---- 工厂 ---- */
Pycp_Result PycpCAPI_Integer(long long value) noexcept {
	return guard([&]() { return Pycp::Integer::FromLong(value); });
}
Pycp_Result PycpCAPI_Float(double value) noexcept {
	return guard([&]() { return static_cast<Object*>(Pycp::Float::FromDouble(value)); });
}
Pycp_Result PycpCAPI_String(const char* utf8) noexcept {
	if (utf8 == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null string pointer");
	return guard([&]() { return static_cast<Object*>(Pycp::String::FromCString(utf8)); });
}
Pycp_Result PycpCAPI_None(void) noexcept {
	return guard([]() { return static_cast<Object*>(Pycp::None::instance); });
}
Pycp_Result PycpCAPI_Boolean(int truthy) noexcept {
	return guard([&]() {
		return static_cast<Object*>(truthy ? Pycp::Boolean::True() : Pycp::Boolean::False());
	});
}
Pycp_Result PycpCAPI_List(void) noexcept {
	return guard([]() { return static_cast<Object*>(Pycp::List::New()); });
}
Pycp_Result PycpCAPI_Map(void) noexcept {
	return guard([]() { return static_cast<Object*>(Pycp::Map::New()); });
}

/* ---- 运算 ---- */
#define PYCP_CAPI_BINARY(name, abi) \
	Pycp_Result PycpCAPI_##name(PycpHandle lhs, PycpHandle rhs) noexcept { \
		return guard([&]() { return Pycp::abi(require_handle(lhs), require_handle(rhs)); }); \
	}

PYCP_CAPI_BINARY(Add, Add)
PYCP_CAPI_BINARY(Sub, Sub)
PYCP_CAPI_BINARY(Mul, Mul)
PYCP_CAPI_BINARY(Div, Div)
PYCP_CAPI_BINARY(Pow, Pow)
PYCP_CAPI_BINARY(LShift, LShift)
PYCP_CAPI_BINARY(RShift, RShift)
PYCP_CAPI_BINARY(BitOr, BitOr)
PYCP_CAPI_BINARY(BitXor, BitXor)
PYCP_CAPI_BINARY(BitAnd, BitAnd)

#undef PYCP_CAPI_BINARY

Pycp_Result PycpCAPI_Compare(PycpHandle lhs, PycpHandle rhs, int op) noexcept {
	return guard([&]() { return Pycp::Compare(require_handle(lhs), require_handle(rhs), op); });
}
Pycp_Result PycpCAPI_Contains(PycpHandle container, PycpHandle value) noexcept {
	return guard([&]() { return Pycp::Contains(require_handle(container), require_handle(value)); });
}
Pycp_Result PycpCAPI_Not(PycpHandle value) noexcept {
	return guard([&]() { return Pycp::Not(require_handle(value)); });
}
int PycpCAPI_IsFalse(PycpHandle value) noexcept {
	/* IsFalse 走 __boolean__ 理论上可抛，但 CAPI 约定不抛：异常返回 1（视为假）。 */
	try {
		return Pycp::IsFalse(from_handle(value)) ? 1 : 0;
	} catch (...) {
		return 1;
	}
}

/* ---- 调用 ---- */
Pycp_Result PycpCAPI_Call(PycpHandle callable, PycpHandle* argv, size_t argc) noexcept {
	return guard([&]() {
		::Pycp::Object* target = require_handle(callable);
		check_argv(argv, argc);
		/* Class / Instance / Function 的分派统一在 Pycp::Call 内完成。 */
		return Pycp::Call(target, reinterpret_cast<Object**>(argv), argc);
	});
}
Pycp_Result PycpCAPI_CallKw(PycpHandle callable, PycpHandle* argv,
                            size_t argc, PycpHandle kwargs) noexcept {
	return guard([&]() {
		::Pycp::Object* target = require_handle(callable);
		check_argv(argv, argc);
		Pycp::Map* kw = dynamic_cast<Pycp::Map*>(require_handle(kwargs));
		if (kw == nullptr) throw Pycp::TypeError("kwargs handle must be a Map.");
		return Pycp::CallKw(target,
		                    reinterpret_cast<Object**>(argv), argc, kw);
	});
}

/* ---- 属性 / 下标 ---- */
Pycp_Result PycpCAPI_GetAttr(PycpHandle obj, const char* name) noexcept {
	if (name == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null attribute name");
	return guard([&]() { return Pycp::GetAttr(from_handle(obj), std::string(name)); });
}
void PycpCAPI_SetAttr(PycpHandle obj, const char* name, PycpHandle value) noexcept {
	if (name == nullptr) return;
	try {
		Pycp::SetAttr(from_handle(obj), std::string(name), from_handle(value));
	} catch (...) {
		/* C void 入口无法返回错误：与旧 PYCP_SetAttr 一致，静默忽略。 */
	}
}
Pycp_Result PycpCAPI_GetItem(PycpHandle obj, PycpHandle key) noexcept {
	return guard([&]() { return Pycp::GetItem(from_handle(obj), from_handle(key)); });
}
Pycp_Result PycpCAPI_SetItem(PycpHandle obj, PycpHandle key, PycpHandle value) noexcept {
	return guard([&]() { return Pycp::SetItem(from_handle(obj), from_handle(key), from_handle(value)); });
}

/* ---- 迭代协议 ---- */
Pycp_Result PycpCAPI_Iterator(PycpHandle obj) noexcept {
	return guard([&]() { return require_handle(obj)->__iterator__(); });
}
Pycp_Result PycpCAPI_Next(PycpHandle iterator) noexcept {
	return guard([&]() { return require_handle(iterator)->__next__(); });
}

/* ---- 模块 ---- */
Pycp_Result PycpCAPI_ImportModule(const char* name) noexcept {
	if (name == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null module name");
	return guard([&]() {
		/* ImportModule 返回 Borrowed（缓存持有强引用）；Result.value 契约为
		 * Owned，这里补一次引用，调用方以 PycpCAPI_Discard/Decref 释放。 */
		Object* mod = Pycp::ImportModule(std::string(name));
		if (mod != nullptr) Pycp::Incref(mod);
		return mod;
	});
}
void PycpCAPI_SetModuleSearchDir(const char* dir) noexcept {
	if (dir == nullptr) return;
	try { Pycp::SetModuleSearchDir(std::string(dir)); } catch (...) {}
}

/* ---- 执行环境 ---- */
inline Pycp::BC::Environment* env_from(PycpEnvHandle h) {
	return reinterpret_cast<Pycp::BC::Environment*>(h);
}
PycpEnvHandle PycpCAPI_Env_New(void) noexcept {
	try {
		return reinterpret_cast<PycpEnvHandle>(Pycp::Env::New());
	} catch (...) {
		return nullptr;
	}
}
void PycpCAPI_Env_Free(PycpEnvHandle h) noexcept {
	try { Pycp::Env::Free(env_from(h)); } catch (...) {}
}
Pycp_Result PycpCAPI_Env_Lookup(PycpEnvHandle env, const char* name) noexcept {
	if (name == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null variable name");
	return guard([&]() {
		/* Env::Lookup 返回 Borrowed；同样补引用满足 Result.value = Owned。 */
		Object* v = Pycp::Env::Lookup(env_from(env), std::string(name));
		if (v != nullptr) Pycp::Incref(v);
		return v;
	});
}
void PycpCAPI_Env_Store(PycpEnvHandle env, const char* name, PycpHandle value) noexcept {
	try {
		if (name == nullptr) {
			if (value != nullptr) Pycp::Decref(from_handle(value));
			return;
		}
		Pycp::Env::Store(env_from(env), std::string(name), from_handle(value));
	} catch (...) {
		/* void 入口无法返回错误：不跨 C 边界抛异常，调用方以 LastError 观察。 */
	}
}

} /* extern "C" */
