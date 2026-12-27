#ifndef PYCP_ABI_UTF8_HPP
#define PYCP_ABI_UTF8_HPP

// Pycp 内部字符串一律为 UTF-8；Windows 系统 API 边界显式转换为 UTF-16。
// 转换失败必须抛错，不静默替换字符或依赖系统 ANSI 代码页。
#include <string>

#include "object/PycpException.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Pycp::winutf8 {

#ifdef _WIN32
inline std::wstring Utf8ToWide(const std::string& s) {
	if (s.empty()) return std::wstring();
	int n = ::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
	                              s.data(), static_cast<int>(s.size()),
	                              nullptr, 0);
	if (n <= 0) {
		throw ValueError("invalid UTF-8 string on Windows Unicode boundary.");
	}
	std::wstring w(static_cast<std::size_t>(n), L'\0');
	if (::MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS,
	                          s.data(), static_cast<int>(s.size()),
	                          w.data(), n) != n) {
		throw ValueError("invalid UTF-8 string on Windows Unicode boundary.");
	}
	return w;
}

inline std::string WideToUtf8(const std::wstring& w) {
	if (w.empty()) return std::string();
	int n = ::WideCharToMultiByte(CP_UTF8, 0,
	                              w.data(), static_cast<int>(w.size()),
	                              nullptr, 0, nullptr, nullptr);
	if (n <= 0) {
		throw ValueError("cannot convert Windows UTF-16 string to UTF-8.");
	}
	std::string s(static_cast<std::size_t>(n), '\0');
	if (::WideCharToMultiByte(CP_UTF8, 0,
	                          w.data(), static_cast<int>(w.size()),
	                          s.data(), n, nullptr, nullptr) != n) {
		throw ValueError("cannot convert Windows UTF-16 string to UTF-8.");
	}
	return s;
}
#endif

} // namespace Pycp::winutf8

#endif // PYCP_ABI_UTF8_HPP
