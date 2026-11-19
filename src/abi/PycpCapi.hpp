#ifndef PYCP_CAPI_HPP
#define PYCP_CAPI_HPP

// =====================================================================
// C++ 侧 CAPI 包装（供 aot-preview 生成代码使用）
// ---------------------------------------------------------------------
// 所有操作经 extern "C" 的 PycpCAPI_* 进入，错误码在 C++ 侧转回异常，
// 以适配生成 main 的 catch (const Pycp::Exception&) 与诊断位置块。
// 不新增运行时导出符号：本头是 inline / template，随生成代码编译。
// =====================================================================

#include "abi/PycpCApi.h"
#include "object/PycpException.hpp"

#include <string>
#include <utility>

namespace Pycp {
namespace Capi {

// 轻量 RAII 句柄：析构 Decref（Owned 语义）。
class Handle {
public:
	Handle() noexcept : h_(nullptr) {}
	explicit Handle(PycpHandle h) noexcept : h_(h) {}
	Handle(const Handle&) = delete;
	Handle& operator=(const Handle&) = delete;
	Handle(Handle&& o) noexcept : h_(o.h_) { o.h_ = nullptr; }
	Handle& operator=(Handle&& o) noexcept {
		if (this != &o) {
			reset();
			h_ = o.h_;
			o.h_ = nullptr;
		}
		return *this;
	}
	~Handle() { reset(); }

	PycpHandle get() const noexcept { return h_; }
	explicit operator bool() const noexcept { return h_ != nullptr; }

	void reset(PycpHandle h = nullptr) noexcept {
		if (h_ != nullptr) PycpCAPI_Decref(h_);
		h_ = h;
	}
	PycpHandle release() noexcept {
		PycpHandle h = h_;
		h_ = nullptr;
		return h;
	}

private:
	PycpHandle h_;
};

// 把 Result 转为 RAII 句柄；失败时按错误码抛对应的 C++ 异常。
inline Handle unwrap(Pycp_Result r) {
	if (r.code == PYCP_OK) return Handle(r.value);
	const std::string msg = r.error.message;
	const int line = r.error.line;
	const std::string file = r.error.file;
	switch (r.code) {
		case PYCP_ERR_TYPE:      throw TypeError(msg);
		case PYCP_ERR_NAME:      throw NameError(msg);
		case PYCP_ERR_ATTRIBUTE: throw AttributeError(msg);
		case PYCP_ERR_IMPORT:    throw ImportError(msg);
		case PYCP_ERR_SYNTAX:    throw RuntimeError(msg); // 编译期不抛异常对象，折为运行期错误
		case PYCP_ERR_IO:        throw IOError(msg);
		case PYCP_ERR_FILE_NOT_FOUND: throw FileNotFoundError(msg);
		case PYCP_ERR_INDEX:     throw IndexError(msg);
		case PYCP_ERR_VALUE:     throw ValueError(msg);
		case PYCP_ERR_MATCH:     throw MatchError(msg);
		case PYCP_ERR_STOP_ITERATION: throw StopIteration(msg);
		default:                 throw RuntimeError(msg);
	}
}

// 运算包装：入参 Borrowed，返回 Owned（经 unwrap 转 C++ 异常）。
#define PYCP_CAPI_WRAP1(name) \
	inline Handle name(PycpHandle a) { return unwrap(PycpCAPI_##name(a)); }

#define PYCP_CAPI_WRAP2(name) \
	inline Handle name(PycpHandle a, PycpHandle b) { return unwrap(PycpCAPI_##name(a, b)); }

PYCP_CAPI_WRAP2(Add)
PYCP_CAPI_WRAP2(Sub)
PYCP_CAPI_WRAP2(Mul)
PYCP_CAPI_WRAP2(Div)
PYCP_CAPI_WRAP2(Pow)
PYCP_CAPI_WRAP2(LShift)
PYCP_CAPI_WRAP2(RShift)
PYCP_CAPI_WRAP2(Contains)
PYCP_CAPI_WRAP1(Not)

#undef PYCP_CAPI_WRAP1
#undef PYCP_CAPI_WRAP2

inline Handle compare(PycpHandle a, PycpHandle b, int op) {
	return unwrap(PycpCAPI_Compare(a, b, op));
}
inline bool is_false(PycpHandle v) { return PycpCAPI_IsFalse(v) != 0; }

inline Handle call(PycpHandle fn, PycpHandle* argv, std::size_t argc) {
	return unwrap(PycpCAPI_Call(fn, argv, argc));
}
inline Handle get_attr(PycpHandle obj, const char* name) {
	return unwrap(PycpCAPI_GetAttr(obj, name));
}
inline Handle get_item(PycpHandle obj, PycpHandle key) {
	return unwrap(PycpCAPI_GetItem(obj, key));
}

// 迭代辅助：body(PycpHandle) 返回 false 表示提前 break。
template <typename F>
void for_each(PycpHandle iterable, F&& body) {
	Handle it = unwrap(PycpCAPI_Iterator(iterable));
	for (;;) {
		Pycp_Result r = PycpCAPI_Next(it.get());
		if (r.code == PYCP_ERR_STOP_ITERATION) break;
		Handle item = unwrap(r);
		if (!body(item.get())) break;
	}
}

} // namespace Capi
} // namespace Pycp

#endif /* PYCP_CAPI_HPP */
