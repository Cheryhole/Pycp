#include "os_stdlib.hpp"
#include "file_common.hpp"            // common：File 类型类模块绑定样板

#include "object/PycpModule.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpString.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpFloat.hpp"       // run(timeout=) 接受 Float 秒
#include "object/PycpList.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpExtension.hpp"   // 参数规范框架 / PYCP_EXPORT_MODULE
#include "object/PycpModuleNativeRegistry.hpp"
#include "object/PycpFile.hpp"        // File / File_method_table（已上提至运行时）
#include "object/PycpException.hpp"
#include "object/PycpGC.hpp"          // Decref

#include "abi/PycpNativeExt.hpp"      // GetExeDir / GetStdlibDir
#include "abi/PycpABI.hpp"            // IsFalse（真值判定）

#include <atomic>
#include <chrono>
#include <algorithm>
#include <cerrno>
#include <cmath>
#include <csignal>
#include <thread>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
   // MinGW libstdc++ 的 <os_defines.h> 已定义 NOMINMAX，重复定义会告警。
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#else
#  include <fcntl.h>
#  include <poll.h>
#  include <sys/wait.h>
#  include <csignal>
#  include <unistd.h>
#endif

#include "abi/PycpUtf8.hpp"

namespace Pycp {

namespace {

namespace fs = std::filesystem;

// ---------------------------------------------------------------------
// 通用小工具
// ---------------------------------------------------------------------

std::string require_string(const char* fn, const char* param, Object* v) {
	if (v == nullptr || !IsString(v)) {
		throw TypeError(std::string(fn) + ": argument '" + param +
		                "' expects a string, got '" +
		                (v != nullptr ? v->type_name() : std::string("None")) + "'.");
	}
	return AsString(v);
}

// Pycp 路径字符串为 UTF-8；Windows 下显式转换为 UTF-16 构造 fs::path，
// 回传时再显式转回 UTF-8，不依赖 ACP 或标准库窄路径的隐式编码假设。
fs::path Utf8ToPath(const std::string& s) {
#ifdef _WIN32
	return fs::path(winutf8::Utf8ToWide(s));
#else
	return fs::path(s);
#endif
}

std::string PathToUtf8(const fs::path& p) {
#ifdef _WIN32
	return winutf8::WideToUtf8(p.wstring());
#else
	return p.string();
#endif
}

std::string PathToUtf8Generic(const fs::path& p) {
#ifdef _WIN32
	return winutf8::WideToUtf8(p.generic_wstring());
#else
	return p.generic_string();
#endif
}

Object* BoolObj(bool b) {
	return b ? static_cast<Object*>(Boolean::True())
	         : static_cast<Object*>(Boolean::False());
}

// 向 Map 写入一项（key 为 C 字符串，value 为 Owned；内部 Incref，本函数释放 Owned）。
void map_put(Map* m, const char* key, Object* value) {
	Object* k = String::FromCString(key);
	Object* r = m->__set_item__(k, value);   // 返回 Owned（通常为 None）
	Decref(k);
	if (r != nullptr) Decref(r);
	Decref(value);
}

// 文件 mtime（epoch 秒）。用可移植写法避免 file_time_type 与 system_clock 的
// 平台 epoch 差异：以两者“当前时刻”之差做换算。
int64_t to_epoch_seconds(fs::file_time_type ft) {
	const auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
		ft - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
	return static_cast<int64_t>(std::chrono::system_clock::to_time_t(sctp));
}

// ---------------------------------------------------------------------
// 目录 / 路径（既有 API）
// ---------------------------------------------------------------------

// mkdir(path [, parents])
Object* _builtin_mkdir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("mkdir", {
		Extension::Arg::Required("path"),
		Extension::Arg::Optional("parents"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("mkdir", "path", r["path"]);
	const bool parents = !IsFalse(r["parents"]);

	std::error_code ec;
	if (parents) {
		fs::create_directories(Utf8ToPath(path), ec);
	} else {
		fs::create_directory(Utf8ToPath(path), ec);
	}
	if (ec) {
		throw RuntimeError("mkdir: cannot create directory '" + path +
		                   "': " + ec.message());
	}
	return None::instance;
}

// listdir(path) -> List[String]
Object* _builtin_listdir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("listdir", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("listdir", "path", r["path"]);

	std::error_code ec;
	if (!fs::is_directory(Utf8ToPath(path), ec)) {
		throw RuntimeError("listdir: not a directory: '" + path + "'.");
	}
	List* out = List::New();
	for (const fs::directory_entry& entry : fs::directory_iterator(Utf8ToPath(path), ec)) {
		Object* name = String::FromString(PathToUtf8(entry.path().filename()));
		out->append(name);
		Decref(name);
	}
	return out;
}

// join(*parts) -> String（绝对分量会重置，语义同 os.path.join）
Object* _builtin_join(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("join", {
		Extension::Arg::Rest("parts"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* parts_obj = r["parts"];
	if (parts_obj == nullptr) return String::FromCString("");
	FixedList* parts = static_cast<FixedList*>(parts_obj);

	fs::path p;
	for (std::size_t i = 0; i < parts->size(); ++i) {
		Object* e = parts->at(i);
		if (!IsString(e)) throw TypeError("join: all parts must be strings.");
		p /= Utf8ToPath(AsString(e));
	}
	return String::FromString(PathToUtf8Generic(p));
}

// basename(path) -> String
Object* _builtin_basename(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("basename", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("basename", "path", r["path"]);
	return String::FromString(PathToUtf8(fs::path(Utf8ToPath(path)).filename()));
}

// dirname(path) -> String（无父目录时返回 "."）
Object* _builtin_dirname(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("dirname", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("dirname", "path", r["path"]);
	std::string parent = PathToUtf8Generic(fs::path(Utf8ToPath(path)).parent_path());
	if (parent.empty()) parent = ".";
	return String::FromString(parent);
}

// exists / is_file / is_dir
Object* _builtin_exists(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("exists", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("exists", "path", r["path"]);
	std::error_code ec;
	return BoolObj(fs::exists(Utf8ToPath(path), ec));
}

Object* _builtin_is_file(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("is_file", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("is_file", "path", r["path"]);
	std::error_code ec;
	return BoolObj(fs::is_regular_file(Utf8ToPath(path), ec));
}

Object* _builtin_is_dir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("is_dir", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("is_dir", "path", r["path"]);
	std::error_code ec;
	return BoolObj(fs::is_directory(Utf8ToPath(path), ec));
}

// getenv(name [, default]) -> String 或 default（未给出时 None）
Object* _builtin_getenv(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("getenv", {
		Extension::Arg::Required("name"),
		Extension::Arg::Optional("default"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string name = require_string("getenv", "name", r["name"]);

#ifdef _WIN32
	DWORD n = ::GetEnvironmentVariableW(winutf8::Utf8ToWide(name).c_str(), nullptr, 0);
	if (n > 0) {
		std::wstring val(n, L'\0');
		DWORD got = ::GetEnvironmentVariableW(winutf8::Utf8ToWide(name).c_str(), val.data(), n);
		if (got > 0 && got < n) val.resize(got);
		return String::FromString(winutf8::WideToUtf8(val));
	}
#else
	if (const char* v = std::getenv(name.c_str())) {
		return String::FromCString(v);
	}
#endif
	Object* def = r["default"];
	if (def == nullptr) def = None::instance;
	Incref(def); // 以 Owned 语义返回
	return def;
}

// getcwd() -> String（对齐 Python 的 os.getcwd）
Object* _builtin_getcwd(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("getcwd", {});
	spec.Bind(args, kwargs);
	std::error_code ec;
	return String::FromString(PathToUtf8Generic(fs::current_path(ec)));
}

// chdir(path) -> None
Object* _builtin_chdir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("chdir", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("chdir", "path", r["path"]);
	std::error_code ec;
	fs::current_path(Utf8ToPath(path), ec);
	if (ec) {
		throw RuntimeError("chdir: cannot change directory to '" + path +
		                   "': " + ec.message());
	}
	return None::instance;
}

// exe_dir() / stdlib_dir()
Object* _builtin_exe_dir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("exe_dir", {});
	spec.Bind(args, kwargs);
	return String::FromString(GetExeDir());
}

Object* _builtin_stdlib_dir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("stdlib_dir", {});
	spec.Bind(args, kwargs);
	return String::FromString(GetStdlibDir());
}

// ---------------------------------------------------------------------
// 文件管理（基本，非递归）
// ---------------------------------------------------------------------

// remove(path)：仅删除文件（目录时报错提示用 rmdir）
Object* _builtin_remove(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("remove", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("remove", "path", r["path"]);

	std::error_code ec;
	if (fs::is_directory(Utf8ToPath(path), ec)) {
		throw RuntimeError("remove: '" + path + "' is a directory; use rmdir.");
	}
	if (!fs::remove(Utf8ToPath(path), ec) || ec) {
		throw RuntimeError("remove: cannot remove '" + path + "': " +
		                   (ec ? ec.message() : std::string("no such file")));
	}
	return None::instance;
}

// rmdir(path)：删除空目录
Object* _builtin_rmdir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("rmdir", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("rmdir", "path", r["path"]);

	std::error_code ec;
	if (!fs::is_directory(Utf8ToPath(path), ec)) {
		throw RuntimeError("rmdir: '" + path + "' is not a directory.");
	}
	if (!fs::remove(Utf8ToPath(path), ec) || ec) {
		throw RuntimeError("rmdir: cannot remove directory '" + path + "': " +
		                   (ec ? ec.message() : std::string("not empty")));
	}
	return None::instance;
}

// rename(old, new)：重命名 / 同卷移动（move 复用同一实现）
Object* do_rename(const char* fn, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(fn, {
		Extension::Arg::Required("old"),
		Extension::Arg::Required("new"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string from = require_string(fn, "old", r["old"]);
	const std::string to = require_string(fn, "new", r["new"]);

	std::error_code ec;
	fs::rename(Utf8ToPath(from), Utf8ToPath(to), ec);
	if (ec) {
		throw RuntimeError(std::string(fn) + ": cannot rename '" + from +
		                   "' to '" + to + "': " + ec.message());
	}
	return None::instance;
}

Object* _builtin_rename(Object*, FixedList* args, Map* kwargs) {
	return do_rename("rename", args, kwargs);
}

Object* _builtin_move(Object*, FixedList* args, Map* kwargs) {
	return do_rename("move", args, kwargs);
}

// copy(src, dst)：复制文件（覆盖已有目标；不做目录递归）
Object* _builtin_copy(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("copy", {
		Extension::Arg::Required("src"),
		Extension::Arg::Required("dst"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string src = require_string("copy", "src", r["src"]);
	const std::string dst = require_string("copy", "dst", r["dst"]);

	std::error_code ec;
	fs::copy_file(Utf8ToPath(src), Utf8ToPath(dst), fs::copy_options::overwrite_existing, ec);
	if (ec) {
		throw RuntimeError("copy: cannot copy '" + src + "' to '" + dst +
		                   "': " + ec.message());
	}
	return None::instance;
}

// ---------------------------------------------------------------------
// 元数据 / 权限
// ---------------------------------------------------------------------

// size(path) -> Integer
Object* _builtin_size(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("size", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("size", "path", r["path"]);

	std::error_code ec;
	const auto n = fs::file_size(Utf8ToPath(path), ec);
	if (ec) {
		throw RuntimeError("size: cannot stat '" + path + "': " + ec.message());
	}
	return Integer::FromLong(static_cast<long long>(n));
}

// mtime(path) -> Integer（epoch 秒）
Object* _builtin_mtime(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("mtime", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("mtime", "path", r["path"]);

	std::error_code ec;
	const fs::file_time_type ft = fs::last_write_time(Utf8ToPath(path), ec);
	if (ec) {
		throw RuntimeError("mtime: cannot stat '" + path + "': " + ec.message());
	}
	return Integer::FromLong(static_cast<long long>(to_epoch_seconds(ft)));
}

// stat(path) -> Map{size, is_file, is_dir, mtime}
Object* _builtin_stat(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("stat", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("stat", "path", r["path"]);

	std::error_code ec;
	const fs::file_status st = fs::status(Utf8ToPath(path), ec);
	if (ec) {
		throw RuntimeError("stat: cannot stat '" + path + "': " + ec.message());
	}

	std::uintmax_t sz = 0;
	if (fs::is_regular_file(st)) {
		std::error_code sec;
		sz = fs::file_size(Utf8ToPath(path), sec);
		if (sec) sz = 0;
	}
	int64_t mt = 0;
	{
		std::error_code mec;
		const fs::file_time_type ft = fs::last_write_time(Utf8ToPath(path), mec);
		if (!mec) mt = to_epoch_seconds(ft);
	}

	Map* m = Map::New();
	map_put(m, "size", Integer::FromLong(static_cast<long long>(sz)));
	map_put(m, "is_file", BoolObj(fs::is_regular_file(st)));
	map_put(m, "is_dir", BoolObj(fs::is_directory(st)));
	map_put(m, "mtime", Integer::FromLong(static_cast<long long>(mt)));
	return m;
}

// chmod(path, mode)：设置权限位（Windows 仅“只读”位有效）
Object* _builtin_chmod(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("chmod", {
		Extension::Arg::Required("path"),
		Extension::Arg::Required("mode"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("chmod", "path", r["path"]);
	Object* mo = r["mode"];
	if (mo == nullptr || !IsInteger(mo)) {
		throw TypeError("chmod: 'mode' must be an Integer.");
	}
	const int mode = static_cast<int>(static_cast<Integer*>(mo)->get_value());

	std::error_code ec;
	fs::permissions(Utf8ToPath(path), static_cast<fs::perms>(mode),
	                fs::perm_options::replace, ec);
	if (ec) {
		throw RuntimeError("chmod: cannot change permissions of '" + path +
		                   "': " + ec.message());
	}
	return None::instance;
}

// ---------------------------------------------------------------------
// 命令执行（subprocess 风格）
// ---------------------------------------------------------------------

// ---------------------------------------------------------------------
// 命令执行（subprocess 风格）：匿名管道 + 有界尾部缓冲 + 进程树回收
// ---------------------------------------------------------------------

// 单流输出上限：超出时保留最后 kMaxCaptureBytes 字节，并继续排空管道
// 以免子进程因写满管道而阻塞；不产生临时文件，消除符号链接覆盖风险。
constexpr std::size_t kMaxCaptureBytes = 1u << 20; // 1 MiB

struct TailBuffer {
	std::string data;
	void append(const char* p, std::size_t n) {
		if (n >= kMaxCaptureBytes) {
			data.assign(p + n - kMaxCaptureBytes, kMaxCaptureBytes);
			return;
		}
		if (data.size() + n > kMaxCaptureBytes) {
			data.erase(0, data.size() + n - kMaxCaptureBytes);
		}
		data.append(p, n);
	}
};

// 把 timeout 实参转成秒；未指定 / None 表示无限等待（-1）。
double as_timeout_seconds(Object* v) {
	if (v == nullptr || v == None::instance) return -1.0;
	double value = 0.0;
	bool ok = false;
	if (IsExact<Integer>(v)) {
		value = static_cast<double>(static_cast<Integer*>(v)->get_value());
		ok = true;
	} else {
		Object* f = v->__float__();
		if (f != nullptr && IsExact<Float>(f)) {
			value = static_cast<Float*>(f)->get_value();
			ok = true;
		}
		if (f != nullptr && f != v) Decref(f);
	}
	if (!ok || !std::isfinite(value)) {
		throw TypeError("run: 'timeout' must be a finite non-negative number of seconds.");
	}
	if (value < 0.0) {
		throw ValueError("run: 'timeout' must be non-negative.");
	}
	return value;
}

[[noreturn]] void raise_run_timeout(double timeout_sec) {
	std::ostringstream oss;
	oss << "run: command did not finish within " << timeout_sec << " seconds.";
	throw TimeoutError(oss.str());
}

// 把 std::system 的返回值规整为“退出码”。
int exit_code_from_system(int rc) {
#ifdef _WIN32
	return rc;
#else
	if (rc == -1) return -1;
	if (WIFEXITED(rc)) return WEXITSTATUS(rc);
	if (WIFSIGNALED(rc)) return 128 + WTERMSIG(rc);
	return rc;
#endif
}

#ifdef _WIN32
// 统一底层：接收 UTF-16 命令行，保留管道、句柄白名单、Job Object 与超时回收。
int run_windows_command(const std::wstring& cmdline, const std::string& prog_label,
                        std::string& out, std::string& err, double timeout_sec);

// cmd.exe /C 与 CRT argv 解析规则不同：/S /C 只剥离首尾一对引号，
// 中间的命令文本（含重定向与内层引号）交由 cmd.exe 自身解析，不做 \" 转义。
std::wstring BuildWindowsShellCommandLine(const std::wstring& comspec,
                                          const std::wstring& command) {
	std::wstring inner = command;
	if (!inner.empty() && inner[0] == L'"') inner.insert(inner.begin(), L' ');
	return L"\"" + comspec + L"\" /S /C \"" + inner + L"\"";
}

// 直接执行程序：按 list2cmdline 规则把 UTF-16 argv 拼成命令行。
std::wstring windows_quote_arg_w(const std::wstring& a) {
	if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
	std::wstring r = L"\"";
	for (std::size_t i = 0; i < a.size(); ++i) {
		std::size_t bs = 0;
		while (i < a.size() && a[i] == L'\\') { ++bs; ++i; }
		if (i == a.size()) {
			r.append(bs * 2, L'\\');
		} else if (a[i] == L'"') {
			r.append(bs * 2 + 1, L'\\');
			r.push_back(L'"');
		} else {
			r.append(bs, L'\\');
			r.push_back(a[i]);
		}
	}
	r.push_back(L'"');
	return r;
}

std::wstring windows_join_args_w(const std::vector<std::wstring>& argv) {
	std::wstring cmd;
	for (std::size_t i = 0; i < argv.size(); ++i) {
		if (i > 0) cmd.push_back(L' ');
		cmd += windows_quote_arg_w(argv[i]);
	}
	return cmd;
}
#endif

#ifndef _WIN32
int run_argv_capture(const std::vector<std::string>& argv, std::string& out,
                     std::string& err, double timeout_sec);
#endif

// shell 形式：命令经系统 shell 执行，stdout/stderr 由统一捕获路径重定向读回。
int run_shell_capture(const std::string& command, std::string& out,
                      std::string& err, double timeout_sec) {
#ifdef _WIN32
	// 从 Unicode 环境取 COMSPEC，避免 ACP 窄字符串破坏系统目录路径。
	std::wstring comspec;
	DWORD len = ::GetEnvironmentVariableW(L"COMSPEC", nullptr, 0);
	if (len > 0) {
		comspec.resize(len);
		DWORD got = ::GetEnvironmentVariableW(L"COMSPEC", comspec.data(), len);
		if (got > 0 && got < len) comspec.resize(got);
		else comspec.clear();
	}
	if (comspec.empty()) comspec = L"cmd.exe";
	std::wstring cmdline = BuildWindowsShellCommandLine(
	    comspec, winutf8::Utf8ToWide(command));
	return run_windows_command(cmdline, "cmd.exe", out, err, timeout_sec);
#else
	const std::vector<std::string> argv = {"/bin/sh", "-c", command};
	return run_argv_capture(argv, out, err, timeout_sec);
#endif
}

#ifdef _WIN32
struct HandleGuard {
	HANDLE h = nullptr;
	~HandleGuard() { close(); }
	void close() {
		if (h != nullptr && h != INVALID_HANDLE_VALUE) ::CloseHandle(h);
		h = nullptr;
	}
	HandleGuard() = default;
	explicit HandleGuard(HANDLE v) : h(v) {}
	HandleGuard(const HandleGuard&) = delete;
	HandleGuard& operator=(const HandleGuard&) = delete;
};

// 单轮管道排空预算（32 个 8192 字节块）：避免每 5ms 只读一块造成的吞吐瓶颈，
// 同时给 stdout/stderr 公平切换与超时检查留出回合边界。
constexpr std::size_t kDrainBudgetPerPipe = 256u * 1024u;

enum class DrainResult { Active, Eof, Error };

// 有界排空管道中当前可用字节，更新尾部缓冲。
// hit_budget 表示触及单轮预算而返回；bytes_read 为本轮读取字节数；
// err_code 在 Error 时保存 Win32 错误码。
DrainResult drain_pipe(HANDLE hRead, TailBuffer& buf, std::size_t budget,
                       bool& hit_budget, std::size_t& bytes_read,
                       DWORD& err_code) {
	hit_budget = false;
	bytes_read = 0;
	err_code = 0;
	if (hRead == nullptr || hRead == INVALID_HANDLE_VALUE) {
		err_code = ERROR_INVALID_HANDLE;
		return DrainResult::Error;
	}
	char chunk[8192];
	while (bytes_read < budget) {
		DWORD avail = 0;
		if (!::PeekNamedPipe(hRead, nullptr, 0, nullptr, &avail, nullptr)) {
			err_code = ::GetLastError();
			return (err_code == ERROR_BROKEN_PIPE || err_code == ERROR_NO_DATA)
			    ? DrainResult::Eof : DrainResult::Error;
		}
		if (avail == 0) return DrainResult::Active;
		const std::size_t remain = budget - bytes_read;
		const DWORD want = static_cast<DWORD>(std::min<std::size_t>(
		    std::min<std::size_t>(avail, sizeof(chunk)), remain));
		DWORD got = 0;
		if (!::ReadFile(hRead, chunk, want, &got, nullptr)) {
			err_code = ::GetLastError();
			return (err_code == ERROR_BROKEN_PIPE || err_code == ERROR_NO_DATA)
			    ? DrainResult::Eof : DrainResult::Error;
		}
		if (got == 0) return DrainResult::Eof;
		buf.append(chunk, got);
		bytes_read += got;
	}
	hit_budget = true;
	return DrainResult::Active;
}

int run_argv_capture(const std::vector<std::string>& argv,
                     std::string& out, std::string& err, double timeout_sec) {
	std::vector<std::wstring> wargv;
	wargv.reserve(argv.size());
	for (const std::string& a : argv) wargv.push_back(winutf8::Utf8ToWide(a));
	return run_windows_command(windows_join_args_w(wargv), argv[0],
	                           out, err, timeout_sec);
}

int run_windows_command(const std::wstring& cmdline, const std::string& prog_label,
                        std::string& out, std::string& err, double timeout_sec) {
	SECURITY_ATTRIBUTES sa{};
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = FALSE; // 先创建不可继承的管道端，再仅复制写端给子进程
	sa.lpSecurityDescriptor = nullptr;

	HANDLE rOut = nullptr, wOut = nullptr, rErr = nullptr, wErr = nullptr;
	if (!::CreatePipe(&rOut, &wOut, &sa, 0) ||
	    !::CreatePipe(&rErr, &wErr, &sa, 0)) {
		HandleGuard g1(rOut), g2(wOut), g3(rErr), g4(wErr);
		throw RuntimeError("run: cannot create output capture pipes.");
	}
	HandleGuard grOut(rOut), grErr(rErr), gwOut(wOut), gwErr(wErr);

	HANDLE wOutChild = nullptr, wErrChild = nullptr;
	const BOOL dup1 = ::DuplicateHandle(::GetCurrentProcess(), wOut,
	                                    ::GetCurrentProcess(), &wOutChild,
	                                    0, TRUE, DUPLICATE_SAME_ACCESS);
	const BOOL dup2r = ::DuplicateHandle(::GetCurrentProcess(), wErr,
	                                     ::GetCurrentProcess(), &wErrChild,
	                                     0, TRUE, DUPLICATE_SAME_ACCESS);
	if (!dup1 || !dup2r) {
		HandleGuard g1(wOutChild), g2(wErrChild);
		throw RuntimeError("run: cannot inherit output capture pipes.");
	}
	HandleGuard gwOutChild(wOutChild), gwErrChild(wErrChild);

	// STARTUPINFOEX + 句柄白名单：子进程只继承两个管道写端。
	std::vector<char> attr_buf;
	STARTUPINFOEXW si{};
	si.StartupInfo.cb = sizeof(si);
	si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	si.StartupInfo.hStdInput = nullptr;
	si.StartupInfo.hStdOutput = wOutChild;
	si.StartupInfo.hStdError = wErrChild;
	SIZE_T attr_size = 0;
	::InitializeProcThreadAttributeList(nullptr, 1, 0, &attr_size);
	attr_buf.resize(attr_size);
	LPPROC_THREAD_ATTRIBUTE_LIST attrs =
	    reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attr_buf.data());
	if (!::InitializeProcThreadAttributeList(attrs, 1, 0, &attr_size)) {
		throw RuntimeError("run: cannot initialize process attribute list.");
	}
	HANDLE inherit_list[2] = { wOutChild, wErrChild };
	if (!::UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
	                                 inherit_list, sizeof(inherit_list),
	                                 nullptr, nullptr)) {
		::DeleteProcThreadAttributeList(attrs);
		throw RuntimeError("run: cannot configure inherited handles.");
	}

	// Job Object 覆盖子进程树，超时一并终止。
	HandleGuard job(::CreateJobObjectW(nullptr, nullptr));
	if (job.h == nullptr) {
		::DeleteProcThreadAttributeList(attrs);
		throw RuntimeError("run: cannot create job object.");
	}
	JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli{};
	jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
	if (!::SetInformationJobObject(job.h, JobObjectExtendedLimitInformation,
	                               &jeli, sizeof(jeli))) {
		::DeleteProcThreadAttributeList(attrs);
		throw RuntimeError("run: cannot configure job object.");
	}

	PROCESS_INFORMATION pi{};
	// CreateProcessW 可能就地修改 lpCommandLine，必须使用可写缓冲区。
	std::wstring buf = cmdline;
	const DWORD flags = CREATE_NEW_PROCESS_GROUP | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT;
	const BOOL ok = ::CreateProcessW(nullptr, buf.data(), nullptr, nullptr, TRUE,
	                                 flags, nullptr, nullptr,
	                                 &si.StartupInfo, &pi);
	const DWORD start_err = ok ? 0 : ::GetLastError();
	::DeleteProcThreadAttributeList(attrs);
	if (!ok) {
		std::ostringstream oss;
		oss << "run: cannot start process '" << prog_label
		    << "' (not found or not executable, GetLastError=" << start_err << ").";
		throw RuntimeError(oss.str());
	}
	HandleGuard hProc(pi.hProcess), hThread(pi.hThread);
	if (!::AssignProcessToJobObject(job.h, hProc.h) || ::ResumeThread(hThread.h) == static_cast<DWORD>(-1)) {
		throw RuntimeError("run: cannot attach process to job object.");
	}

	// 子进程已继承写端副本；父进程尽早关闭自己的写端，使读端在子进程树退出后
	// 能通过 ERROR_BROKEN_PIPE 观察到真实 EOF。
	gwOut.close();
	gwOutChild.close();
	gwErr.close();
	gwErrChild.close();

	TailBuffer out_buf, err_buf;
	const auto deadline = timeout_sec < 0.0
	    ? std::chrono::steady_clock::time_point::max()
	    : std::chrono::steady_clock::now() + std::chrono::duration<double>(timeout_sec);
	bool timed_out = false;
	bool out_eof = false, err_eof = false;
	const auto idle_wait_ms = [&]() -> DWORD {
		if (timeout_sec < 0.0) return 5u;
		return static_cast<DWORD>(std::min(
		    std::max(std::chrono::duration<double>(
		        deadline - std::chrono::steady_clock::now()).count(), 0.0) * 1000.0,
		    5.0));
	};
	const auto check_pipe = [](DrainResult r, DWORD err_code, const char* which) {
		if (r == DrainResult::Error) {
			std::ostringstream oss;
			oss << "run: failed reading child " << which
			    << " (GetLastError=" << err_code << ").";
			throw RuntimeError(oss.str());
		}
	};
	auto terminate_tree = [&]() {
		// 保留 Job Object 进程树终止；有界等待进程退出，避免无限挂起。
		// 即使终止失败，job 关闭时 JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE 仍兜底回收。
		(void)::TerminateJobObject(job.h, 1);
		const auto stop_at = std::chrono::steady_clock::now() + std::chrono::seconds(2);
		while (std::chrono::steady_clock::now() < stop_at) {
			const DWORD wr = ::WaitForSingleObject(hProc.h, 50);
			if (wr == WAIT_OBJECT_0 || wr == WAIT_FAILED) break;
		}
	};

	for (;;) {
		bool o_budget = false, e_budget = false;
		std::size_t o_read = 0, e_read = 0;
		DWORD o_err = 0, e_err = 0;
		// 每轮先排空 stdout，再排空 stderr（各自有界），保证两个管道公平推进。
		if (!out_eof) {
			const DrainResult r = drain_pipe(rOut, out_buf, kDrainBudgetPerPipe,
			                                 o_budget, o_read, o_err);
			check_pipe(r, o_err, "stdout");
			if (r == DrainResult::Eof) out_eof = true;
		}
		if (!err_eof) {
			const DrainResult r = drain_pipe(rErr, err_buf, kDrainBudgetPerPipe,
			                                 e_budget, e_read, e_err);
			check_pipe(r, e_err, "stderr");
			if (r == DrainResult::Eof) err_eof = true;
		}
		// 本轮有数据或触及预算时直接进入下一轮，不再固定等待 5ms；
		// 无数据时最多等待 5ms（或剩余超时），每轮都检查截止时间。
		const DWORD wait_ms = (o_budget || e_budget || o_read > 0 || e_read > 0)
		    ? 0u : idle_wait_ms();
		const DWORD wr = ::WaitForSingleObject(hProc.h, wait_ms);
		if (wr == WAIT_OBJECT_0) break;
		if (wr == WAIT_FAILED) {
			throw RuntimeError("run: failed while waiting for process.");
		}
		if (timeout_sec >= 0.0 && std::chrono::steady_clock::now() >= deadline) {
			timed_out = true;
			terminate_tree();
			break;
		}
	}
	// 最后排空管道中剩余输出：循环至两路 EOF 或连续零进展，
	// 防止单次 8192 字节读取丢失管道内超过 8192 字节的尾部数据。
	int idle_rounds = 0;
	int rounds = 0;
	while ((!out_eof || !err_eof) && idle_rounds < 4 && rounds < 1024) {
		++rounds;
		bool o_budget = false, e_budget = false;
		std::size_t o_read = 0, e_read = 0;
		DWORD o_err = 0, e_err = 0;
		if (!out_eof) {
			const DrainResult r = drain_pipe(rOut, out_buf, kDrainBudgetPerPipe,
			                                 o_budget, o_read, o_err);
			check_pipe(r, o_err, "stdout");
			if (r == DrainResult::Eof) out_eof = true;
		}
		if (!err_eof) {
			const DrainResult r = drain_pipe(rErr, err_buf, kDrainBudgetPerPipe,
			                                 e_budget, e_read, e_err);
			check_pipe(r, e_err, "stderr");
			if (r == DrainResult::Eof) err_eof = true;
		}
		if (o_read + e_read > 0) idle_rounds = 0;
		else ++idle_rounds;
	}
	out = std::move(out_buf.data);
	err = std::move(err_buf.data);
	if (timed_out) raise_run_timeout(timeout_sec);
	DWORD code = 0;
	if (!::GetExitCodeProcess(hProc.h, &code)) return -1;
	return static_cast<int>(code);
}
#else
struct FdGuard {
	int fd = -1;
	~FdGuard() { if (fd >= 0) ::close(fd); }
	FdGuard() = default;
	explicit FdGuard(int v) : fd(v) {}
	FdGuard(const FdGuard&) = delete;
	FdGuard& operator=(const FdGuard&) = delete;
	FdGuard(FdGuard&& o) noexcept : fd(o.fd) { o.fd = -1; }
	FdGuard& operator=(FdGuard&& o) noexcept {
		if (this != &o) {
			if (fd >= 0) ::close(fd);
			fd = o.fd;
			o.fd = -1;
		}
		return *this;
	}
	int release() { int v = fd; fd = -1; return v; }
};

bool set_nonblock_cloexec(int fd, bool nonblock, bool cloexec) {
	int flags = ::fcntl(fd, F_GETFD);
	if (flags < 0) return false;
	if (cloexec) flags |= FD_CLOEXEC;
	if (::fcntl(fd, F_SETFD, flags) < 0) return false;
	if (nonblock) {
		int fl = ::fcntl(fd, F_GETFL);
		if (fl < 0 || ::fcntl(fd, F_SETFL, fl | O_NONBLOCK) < 0) return false;
	}
	return true;
}

// 非阻塞读取管道；EOF/错误时返回 false。
bool drain_fd(int fd, TailBuffer& buf) {
	if (fd < 0) return false;
	char chunk[8192];
	for (;;) {
		const ssize_t n = ::read(fd, chunk, sizeof(chunk));
		if (n > 0) {
			buf.append(chunk, static_cast<std::size_t>(n));
			continue;
		}
		if (n == 0) return false; // EOF
		if (errno == EINTR) continue;
		if (errno == EAGAIN || errno == EWOULDBLOCK) return true;
		return false;
	}
}

// POSIX：fork + 匿名管道 + 独立进程组 + poll 排空 + killpg 进程树超时。
int run_argv_capture(const std::vector<std::string>& argv,
                     std::string& out, std::string& err, double timeout_sec) {
	int op[2] = { -1, -1 }, ep[2] = { -1, -1 };
	if (::pipe(op) != 0) throw RuntimeError("run: cannot create stdout pipe.");
	FdGuard ro(op[0]), wo(op[1]);
	if (::pipe(ep) != 0) throw RuntimeError("run: cannot create stderr pipe.");
	FdGuard re(ep[0]), we(ep[1]);
	if (!set_nonblock_cloexec(op[0], true, true) ||
	    !set_nonblock_cloexec(ep[0], true, true) ||
	    !set_nonblock_cloexec(op[1], false, true) ||
	    !set_nonblock_cloexec(ep[1], false, true)) {
		throw RuntimeError("run: cannot configure output capture pipes.");
	}

	std::vector<char*> cargv;
	cargv.reserve(argv.size() + 1);
	for (const std::string& s : argv) cargv.push_back(const_cast<char*>(s.c_str()));
	cargv.push_back(nullptr);

	::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid < 0) throw RuntimeError("run: fork failed.");
	if (pid == 0) {
		::setpgid(0, 0);
		::dup2(op[1], STDOUT_FILENO);
		::dup2(ep[1], STDERR_FILENO);
		long maxfd = ::sysconf(_SC_OPEN_MAX);
		if (maxfd < 0 || maxfd > 4096) maxfd = 4096;
		for (long fd = 3; fd < maxfd; ++fd) ::close(static_cast<int>(fd));
		::execvp(cargv[0], cargv.data());
		::_exit(127);   // exec 失败（约等于 shell 的 127）
	}
	wo = FdGuard(); // 父进程关闭写端
	we = FdGuard();
	::setpgid(pid, pid); // 父侧同步设置，消除子进程 exec 前的竞态

	TailBuffer out_buf, err_buf;
	const auto deadline = timeout_sec < 0.0
	    ? std::chrono::steady_clock::time_point::max()
	    : std::chrono::steady_clock::now() + std::chrono::duration<double>(timeout_sec);
	int status = 0;
	bool timed_out = false;
	bool child_done = false;
	for (;;) {
		struct pollfd pfds[2] = {
			{ ro.fd, POLLIN, 0 },
			{ re.fd, POLLIN, 0 },
		};
		int wait_ms = 5;
		if (timeout_sec >= 0.0) {
			const double remain = std::chrono::duration<double>(
				deadline - std::chrono::steady_clock::now()).count();
			wait_ms = static_cast<int>(std::min(std::max(remain, 0.0) * 1000.0, 5.0));
		}
		::poll(pfds, 2, wait_ms);
		if (pfds[0].revents) drain_fd(ro.fd, out_buf);
		if (pfds[1].revents) drain_fd(re.fd, err_buf);
		const pid_t r = ::waitpid(pid, &status, WNOHANG);
		if (r == pid) { child_done = true; break; }
		if (r < 0 && errno != EINTR) { child_done = true; break; }
		if (timeout_sec >= 0.0 && std::chrono::steady_clock::now() >= deadline) {
			timed_out = true;
			::killpg(pid, SIGTERM);
			const auto grace = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
			for (;;) {
				const pid_t r2 = ::waitpid(pid, &status, WNOHANG);
				if (r2 == pid) { child_done = true; break; }
				if (r2 < 0 && errno != EINTR) { child_done = true; break; }
				if (std::chrono::steady_clock::now() >= grace) {
					::killpg(pid, SIGKILL);
					break;
				}
				::poll(pfds, 2, 5);
				if (pfds[0].revents) drain_fd(ro.fd, out_buf);
				if (pfds[1].revents) drain_fd(re.fd, err_buf);
			}
			if (!child_done) {
				while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
			}
			// 超时后不再阻塞排空：可能有脱离进程组的孙进程仍持有写端。
			drain_fd(ro.fd, out_buf);
			drain_fd(re.fd, err_buf);
			out = std::move(out_buf.data);
			err = std::move(err_buf.data);
			raise_run_timeout(timeout_sec);
		}
	}
	if (child_done) {
		// 子进程已退出：排空剩余缓冲直到 EOF（最多等待写端关闭）。
		drain_fd(ro.fd, out_buf);
		drain_fd(re.fd, err_buf);
	}
	out = std::move(out_buf.data);
	err = std::move(err_buf.data);
	if (timed_out) raise_run_timeout(timeout_sec);
	if (WIFEXITED(status)) return WEXITSTATUS(status);
	if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
	return -1;
}
#endif

// 构造 run 的结果 Map：{"code","stdout","stderr"}
Object* make_run_result(int code, const std::string& out, const std::string& err) {
	Map* m = Map::New();
	map_put(m, "code", Integer::FromLong(static_cast<long long>(code)));
	map_put(m, "stdout", String::FromString(out));
	map_put(m, "stderr", String::FromString(err));
	return m;
}

// system(command) -> Integer（走 shell、继承终端，返回退出码）
Object* _builtin_system(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("system", {
		Extension::Arg::Required("command"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string cmd = require_string("system", "command", r["command"]);
#ifdef _WIN32
	const int rc = ::_wsystem(winutf8::Utf8ToWide(cmd).c_str());
#else
	const int rc = std::system(cmd.c_str());
#endif
	return Integer::FromLong(static_cast<long long>(exit_code_from_system(rc)));
}

// run(command)：
//   String        -> shell 形式（捕获输出）；
//   List/FixedList -> argv 形式（不经 shell）；
//   返回 Map{"code","stdout","stderr"}。
Object* _builtin_run(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("run", {
		Extension::Arg::Required("command"),
		Extension::Arg::Optional("timeout"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* a = r["command"];
	// 不传 timeout 时为 -1（无限等待），保持原有的阻塞语义。
	const double timeout_sec = as_timeout_seconds(r["timeout"]);

	std::string out;
	std::string err;
	int code = 0;

	if (IsString(a)) {
		code = run_shell_capture(AsString(a), out, err, timeout_sec);
	} else if (IsType(a, PycpTypeId::List) || IsType(a, PycpTypeId::FixedList)) {
		std::vector<std::string> argv;
		if (IsType(a, PycpTypeId::List)) {
			List* l = static_cast<List*>(a);
			argv.reserve(l->size());
			for (std::size_t i = 0; i < l->size(); ++i) {
				Object* e = l->at(i);
				if (!IsString(e)) {
					throw TypeError("run: all elements of the argv list must be strings.");
				}
				argv.push_back(AsString(e));
			}
		} else {
			FixedList* l = static_cast<FixedList*>(a);
			argv.reserve(l->size());
			for (std::size_t i = 0; i < l->size(); ++i) {
				Object* e = l->at(i);
				if (!IsString(e)) {
					throw TypeError("run: all elements of the argv list must be strings.");
				}
				argv.push_back(AsString(e));
			}
		}
		if (argv.empty()) {
			throw ValueError("run: argv list must not be empty.");
		}
		code = run_argv_capture(argv, out, err, timeout_sec);
	} else {
		throw TypeError("run: argument must be a String or a List of Strings.");
	}

	return make_run_result(code, out, err);
}

Module* make_os_module() {
	Module* mod = Module::New(MODULE_NAME);

	// 目录 / 路径 / 环境（既有）
	mod->set_function("mkdir", _builtin_mkdir, /*with_keywords=*/true);
	mod->set_function("listdir", _builtin_listdir, /*with_keywords=*/true);
	mod->set_function("join", _builtin_join, /*with_keywords=*/true);
	mod->set_function("basename", _builtin_basename, /*with_keywords=*/true);
	mod->set_function("dirname", _builtin_dirname, /*with_keywords=*/true);
	mod->set_function("exists", _builtin_exists, /*with_keywords=*/true);
	mod->set_function("is_file", _builtin_is_file, /*with_keywords=*/true);
	mod->set_function("is_dir", _builtin_is_dir, /*with_keywords=*/true);
	mod->set_function("getenv", _builtin_getenv, /*with_keywords=*/true);
	mod->set_function("getcwd", _builtin_getcwd, /*with_keywords=*/true);
	mod->set_function("chdir", _builtin_chdir, /*with_keywords=*/true);
	mod->set_function("exe_dir", _builtin_exe_dir, /*with_keywords=*/true);
	mod->set_function("stdlib_dir", _builtin_stdlib_dir, /*with_keywords=*/true);

	// 文件管理（基本，非递归）
	mod->set_function("remove", _builtin_remove, /*with_keywords=*/true);
	mod->set_function("rmdir", _builtin_rmdir, /*with_keywords=*/true);
	mod->set_function("rename", _builtin_rename, /*with_keywords=*/true);
	mod->set_function("copy", _builtin_copy, /*with_keywords=*/true);
	mod->set_function("move", _builtin_move, /*with_keywords=*/true);

	// 元数据 / 权限
	mod->set_function("stat", _builtin_stat, /*with_keywords=*/true);
	mod->set_function("size", _builtin_size, /*with_keywords=*/true);
	mod->set_function("mtime", _builtin_mtime, /*with_keywords=*/true);
	mod->set_function("chmod", _builtin_chmod, /*with_keywords=*/true);

	// 命令执行
	mod->set_function("system", _builtin_system, /*with_keywords=*/true);
	mod->set_function("run", _builtin_run, /*with_keywords=*/true);

	// File：绑定运行时唯一的 File 类型类——与 io.File 指向同一对象
	// （别名）；样板已上提到 stdlib/common/file_common.hpp。
	BindFileType(mod);

	RegisterModuleNativeFunctions(MODULE_NAME, {
	    {"mkdir", _builtin_mkdir}, {"listdir", _builtin_listdir}, {"join", _builtin_join},
	    {"basename", _builtin_basename}, {"dirname", _builtin_dirname},
	    {"exists", _builtin_exists}, {"is_file", _builtin_is_file}, {"is_dir", _builtin_is_dir},
	    {"getenv", _builtin_getenv}, {"getcwd", _builtin_getcwd}, {"chdir", _builtin_chdir},
	    {"exe_dir", _builtin_exe_dir}, {"stdlib_dir", _builtin_stdlib_dir},
	    {"remove", _builtin_remove}, {"rmdir", _builtin_rmdir}, {"rename", _builtin_rename},
	    {"copy", _builtin_copy}, {"move", _builtin_move}, {"stat", _builtin_stat},
	    {"size", _builtin_size}, {"mtime", _builtin_mtime}, {"chmod", _builtin_chmod},
	    {"system", _builtin_system}, {"run", _builtin_run},
	});
	return mod;
}

} // anonymous namespace

// 动态库入口（符号名 PycpModule_os）。
PYCP_EXPORT_MODULE(os) {
	return make_os_module();
}

} // namespace Pycp
