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
	std::strncpy(dst, src, cap - 1);
	dst[cap - 1] = '\0';
}

/* 异常类 -> 错误码。按「最具体优先」排列。 */
PycpStatus classify(const Pycp::Exception& e) {
	const std::string w = e.what();
	if (w.rfind("TypeError:", 0) == 0) return PYCP_ERR_TYPE;
	if (w.rfind("NameError:", 0) == 0) return PYCP_ERR_NAME;
	if (w.rfind("AttributeError:", 0) == 0) return PYCP_ERR_ATTRIBUTE;
	if (w.rfind("ImportError:", 0) == 0) return PYCP_ERR_IMPORT;
	if (w.rfind("SyntaxError:", 0) == 0) return PYCP_ERR_SYNTAX;
	if (w.rfind("IOError:", 0) == 0) return PYCP_ERR_IO;
	if (w.rfind("FileNotFoundError:", 0) == 0) return PYCP_ERR_FILE_NOT_FOUND;
	if (w.rfind("IndexError:", 0) == 0 || w.rfind("KeyError:", 0) == 0) return PYCP_ERR_INDEX;
	if (w.rfind("ValueError:", 0) == 0 || w.rfind("BytecodeError:", 0) == 0) return PYCP_ERR_VALUE;
	if (w.rfind("MatchError:", 0) == 0) return PYCP_ERR_MATCH;
	if (w.rfind("StopIteration:", 0) == 0) return PYCP_ERR_STOP_ITERATION;
	return PYCP_ERR_RUNTIME;
}

/* 从 "TypeError: xxx" 中拆出类名与消息（不含前缀）。 */
void split_what(const std::string& w, char* type_out, char* msg_out, size_t cap) {
	const size_t colon = w.find(':');
	if (colon == std::string::npos) {
		copy_str(type_out, cap, "Exception");
		copy_str(msg_out, cap, w.c_str());
		return;
	}
	copy_str(type_out, cap, w.substr(0, colon).c_str());
	const size_t start = (colon + 1 < w.size() && w[colon + 1] == ' ') ? colon + 2 : colon + 1;
	copy_str(msg_out, cap, w.substr(start).c_str());
}

Pycp_Result make_error(const Pycp::Exception& e) {
	Pycp_Result r;
	std::memset(&r, 0, sizeof(r));
	r.code = classify(e);
	r.error.code = static_cast<int32_t>(r.code);
	split_what(e.what(), r.error.type, r.error.message, PYCP_ERROR_STR_SIZE);
	copy_str(r.error.file, PYCP_ERROR_FILE_SIZE, e.file.c_str());
	r.error.line = static_cast<int32_t>(e.lineno);
	return r;
}

Pycp_Result make_error(PycpStatus code, const char* type, const char* msg) {
	Pycp_Result r;
	std::memset(&r, 0, sizeof(r));
	r.code = code;
	r.error.code = static_cast<int32_t>(code);
	copy_str(r.error.type, PYCP_ERROR_STR_SIZE, type);
	copy_str(r.error.message, PYCP_ERROR_STR_SIZE, msg);
	r.error.line = -1;
	return r;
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
int PycpCAPI_IsOk(const Pycp_Result* result) {
	return result != nullptr && result->code == PYCP_OK;
}

void PycpCAPI_Discard(Pycp_Result* result) {
	if (result == nullptr) return;
	if (result->value != nullptr) {
		Pycp::Decref(from_handle(result->value));
		result->value = nullptr;
	}
	result->code = PYCP_OK;
}

const char* PycpCAPI_ErrorMessage(const Pycp_Result* result) {
	if (result == nullptr || result->code == PYCP_OK) return "";
	return result->error.message;
}

/* ---- 生命周期（no-throw：C++ 异常不得跨 C ABI 边界） ---- */
void PycpCAPI_Initialize(void) { try { Pycp::Initialize(); } catch (...) {} }
void PycpCAPI_Finalize(void) { try { Pycp::Finalize(); } catch (...) {} }

/* ---- 引用计数与 GC ---- */
void PycpCAPI_Incref(PycpHandle h) { try { Pycp::Incref(from_handle(h)); } catch (...) {} }
void PycpCAPI_Decref(PycpHandle h) { try { Pycp::Decref(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_Track(PycpHandle h) { try { Pycp::GC::Track(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_Untrack(PycpHandle h) { try { Pycp::GC::Untrack(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_AddRoot(PycpHandle h) { try { Pycp::GC::AddRoot(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_RemoveRoot(PycpHandle h) { try { Pycp::GC::RemoveRoot(from_handle(h)); } catch (...) {} }
void PycpCAPI_GC_Collect(void) { try { Pycp::GC::Collect(); } catch (...) {} }
size_t PycpCAPI_GC_LiveCount(void) { try { return Pycp::GC::LiveCount(); } catch (...) { return 0; } }

/* ---- 工厂 ---- */
Pycp_Result PycpCAPI_Integer(long long value) {
	return guard([&]() { return Pycp::Integer::FromLong(value); });
}
Pycp_Result PycpCAPI_Float(double value) {
	return guard([&]() { return static_cast<Object*>(Pycp::Float::FromDouble(value)); });
}
Pycp_Result PycpCAPI_String(const char* utf8) {
	if (utf8 == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null string pointer");
	return guard([&]() { return static_cast<Object*>(Pycp::String::FromCString(utf8)); });
}
Pycp_Result PycpCAPI_None(void) {
	return guard([]() { return static_cast<Object*>(Pycp::None::instance); });
}
Pycp_Result PycpCAPI_Boolean(int truthy) {
	return guard([&]() {
		return static_cast<Object*>(truthy ? Pycp::Boolean::True() : Pycp::Boolean::False());
	});
}
Pycp_Result PycpCAPI_List(void) {
	return guard([]() { return static_cast<Object*>(Pycp::List::New()); });
}
Pycp_Result PycpCAPI_Map(void) {
	return guard([]() { return static_cast<Object*>(Pycp::Map::New()); });
}

/* ---- 运算 ---- */
#define PYCP_CAPI_BINARY(name, abi) \
	Pycp_Result PycpCAPI_##name(PycpHandle lhs, PycpHandle rhs) { \
		return guard([&]() { return Pycp::abi(from_handle(lhs), from_handle(rhs)); }); \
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

Pycp_Result PycpCAPI_Compare(PycpHandle lhs, PycpHandle rhs, int op) {
	return guard([&]() { return Pycp::Compare(from_handle(lhs), from_handle(rhs), op); });
}
Pycp_Result PycpCAPI_Contains(PycpHandle container, PycpHandle value) {
	return guard([&]() { return Pycp::Contains(from_handle(container), from_handle(value)); });
}
Pycp_Result PycpCAPI_Not(PycpHandle value) {
	return guard([&]() { return Pycp::Not(from_handle(value)); });
}
int PycpCAPI_IsFalse(PycpHandle value) {
	/* IsFalse 走 __boolean__ 理论上可抛，但 CAPI 约定不抛：异常返回 1（视为假）。 */
	try {
		return Pycp::IsFalse(from_handle(value)) ? 1 : 0;
	} catch (...) {
		return 1;
	}
}

/* ---- 调用 ---- */
Pycp_Result PycpCAPI_Call(PycpHandle callable, PycpHandle* argv, size_t argc) {
	return guard([&]() {
		::Pycp::Object* target = from_handle(callable);
		if (::Pycp::Class* cls = dynamic_cast<::Pycp::Class*>(target)) {
			return cls->instantiate(reinterpret_cast<::Pycp::Object**>(argv), argc);
		}
		return Pycp::Call(target, reinterpret_cast<Object**>(argv), argc);
	});
}
Pycp_Result PycpCAPI_CallKw(PycpHandle callable, PycpHandle* argv,
                            size_t argc, PycpHandle kwargs) {
	return guard([&]() {
		return Pycp::CallKw(from_handle(callable),
		                    reinterpret_cast<Object**>(argv), argc,
		                    static_cast<Pycp::Map*>(from_handle(kwargs)));
	});
}

/* ---- 属性 / 下标 ---- */
Pycp_Result PycpCAPI_GetAttr(PycpHandle obj, const char* name) {
	if (name == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null attribute name");
	return guard([&]() { return Pycp::GetAttr(from_handle(obj), std::string(name)); });
}
void PycpCAPI_SetAttr(PycpHandle obj, const char* name, PycpHandle value) {
	if (name == nullptr) return;
	try {
		Pycp::SetAttr(from_handle(obj), std::string(name), from_handle(value));
	} catch (...) {
		/* C void 入口无法返回错误：与旧 PYCP_SetAttr 一致，静默忽略。 */
	}
}
Pycp_Result PycpCAPI_GetItem(PycpHandle obj, PycpHandle key) {
	return guard([&]() { return Pycp::GetItem(from_handle(obj), from_handle(key)); });
}
Pycp_Result PycpCAPI_SetItem(PycpHandle obj, PycpHandle key, PycpHandle value) {
	return guard([&]() { return Pycp::SetItem(from_handle(obj), from_handle(key), from_handle(value)); });
}

/* ---- 迭代协议 ---- */
Pycp_Result PycpCAPI_Iterator(PycpHandle obj) {
	return guard([&]() { return from_handle(obj)->__iterator__(); });
}
Pycp_Result PycpCAPI_Next(PycpHandle iterator) {
	return guard([&]() { return from_handle(iterator)->__next__(); });
}

/* ---- 模块 ---- */
Pycp_Result PycpCAPI_ImportModule(const char* name) {
	if (name == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null module name");
	return guard([&]() { return static_cast<Object*>(Pycp::ImportModule(std::string(name))); });
}
void PycpCAPI_SetModuleSearchDir(const char* dir) {
	if (dir == nullptr) return;
	Pycp::SetModuleSearchDir(std::string(dir));
}

/* ---- 执行环境 ---- */
inline Pycp::BC::Environment* env_from(PycpEnvHandle h) {
	return reinterpret_cast<Pycp::BC::Environment*>(h);
}
PycpEnvHandle PycpCAPI_Env_New(void) {
	return reinterpret_cast<PycpEnvHandle>(Pycp::Env::New());
}
void PycpCAPI_Env_Free(PycpEnvHandle h) {
	Pycp::Env::Free(env_from(h));
}
Pycp_Result PycpCAPI_Env_Lookup(PycpEnvHandle env, const char* name) {
	if (name == nullptr) return make_error(PYCP_ERR_VALUE, "ValueError", "null variable name");
	return guard([&]() { return Pycp::Env::Lookup(env_from(env), std::string(name)); });
}
void PycpCAPI_Env_Store(PycpEnvHandle env, const char* name, PycpHandle value) {
	if (name == nullptr) return;
	try {
		Pycp::Env::Store(env_from(env), std::string(name), from_handle(value));
	} catch (...) {
		/* void 入口与旧 PYCP_SetAttr 一致：不跨 C 边界抛异常。 */
	}
}

} /* extern "C" */
