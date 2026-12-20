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
#  include <sys/wait.h>
#  include <csignal>
#  include <unistd.h>
#endif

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
		fs::create_directories(path, ec);
	} else {
		fs::create_directory(path, ec);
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
	if (!fs::is_directory(path, ec)) {
		throw RuntimeError("listdir: not a directory: '" + path + "'.");
	}
	List* out = List::New();
	for (const fs::directory_entry& entry : fs::directory_iterator(path, ec)) {
		Object* name = String::FromString(entry.path().filename().string());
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
		p /= AsString(e);
	}
	return String::FromString(p.generic_string());
}

// basename(path) -> String
Object* _builtin_basename(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("basename", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("basename", "path", r["path"]);
	return String::FromString(fs::path(path).filename().string());
}

// dirname(path) -> String（无父目录时返回 "."）
Object* _builtin_dirname(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("dirname", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("dirname", "path", r["path"]);
	std::string parent = fs::path(path).parent_path().generic_string();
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
	return BoolObj(fs::exists(path, ec));
}

Object* _builtin_is_file(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("is_file", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("is_file", "path", r["path"]);
	std::error_code ec;
	return BoolObj(fs::is_regular_file(path, ec));
}

Object* _builtin_is_dir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("is_dir", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("is_dir", "path", r["path"]);
	std::error_code ec;
	return BoolObj(fs::is_directory(path, ec));
}

// getenv(name [, default]) -> String 或 default（未给出时 None）
Object* _builtin_getenv(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("getenv", {
		Extension::Arg::Required("name"),
		Extension::Arg::Optional("default"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string name = require_string("getenv", "name", r["name"]);

	if (const char* v = std::getenv(name.c_str())) {
		return String::FromCString(v);
	}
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
	return String::FromString(fs::current_path(ec).generic_string());
}

// chdir(path) -> None
Object* _builtin_chdir(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("chdir", {
		Extension::Arg::Required("path"),
	});
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const std::string path = require_string("chdir", "path", r["path"]);
	std::error_code ec;
	fs::current_path(path, ec);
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
	if (fs::is_directory(path, ec)) {
		throw RuntimeError("remove: '" + path + "' is a directory; use rmdir.");
	}
	if (!fs::remove(path, ec) || ec) {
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
	if (!fs::is_directory(path, ec)) {
		throw RuntimeError("rmdir: '" + path + "' is not a directory.");
	}
	if (!fs::remove(path, ec) || ec) {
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
	fs::rename(from, to, ec);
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
	fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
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
	const auto n = fs::file_size(path, ec);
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
	const fs::file_time_type ft = fs::last_write_time(path, ec);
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
	const fs::file_status st = fs::status(path, ec);
	if (ec) {
		throw RuntimeError("stat: cannot stat '" + path + "': " + ec.message());
	}

	std::uintmax_t sz = 0;
	if (fs::is_regular_file(st)) {
		std::error_code sec;
		sz = fs::file_size(path, sec);
		if (sec) sz = 0;
	}
	int64_t mt = 0;
	{
		std::error_code mec;
		const fs::file_time_type ft = fs::last_write_time(path, mec);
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
	fs::permissions(path, static_cast<fs::perms>(mode),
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

// 生成唯一临时文件路径（在系统临时目录下）。
std::string make_temp_path(const char* tag) {
	std::error_code ec;
	fs::path base = fs::temp_directory_path(ec);
	if (ec || base.empty()) base = fs::current_path(ec);
	static std::atomic<unsigned long long> seq{0};
	const unsigned long long n = seq.fetch_add(1);
	const auto ticks = static_cast<unsigned long long>(
		std::chrono::steady_clock::now().time_since_epoch().count());
	std::ostringstream oss;
	oss << "pycp_" << tag << "_" << ticks << "_" << n << ".tmp";
	return (base / oss.str()).string();
}

// 读取整个文件为字符串（不存在/读取失败返回空串）。
std::string read_all(const std::string& path) {
	std::ifstream in(path, std::ios::binary);
	if (!in) return std::string();
	std::ostringstream ss;
	ss << in.rdbuf();
	return ss.str();
}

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
	if (!ok) {
		throw TypeError("run: 'timeout' must be a non-negative number of seconds.");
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

// 前置声明：shell 路径现将命令交给 shell 可执行文件，复用 argv 捕获/超时逻辑。
int run_argv_capture(const std::vector<std::string>& argv, std::string& out,
                     std::string& err, double timeout_sec);

// shell 形式：命令经系统 shell 执行，stdout/stderr 由统一捕获路径重定向读回。
int run_shell_capture(const std::string& command, std::string& out,
                      std::string& err, double timeout_sec) {
#ifdef _WIN32
	const char* comspec = std::getenv("COMSPEC");
	const std::vector<std::string> argv = {
	    comspec != nullptr ? comspec : "cmd.exe", "/C", command};
#else
	const std::vector<std::string> argv = {"/bin/sh", "-c", command};
#endif
	return run_argv_capture(argv, out, err, timeout_sec);
}

#ifdef _WIN32
// Windows 无 argv 版 exec：按 list2cmdline 规则把 argv 拼成命令行后 CreateProcess。
std::string windows_quote_arg(const std::string& a) {
	if (!a.empty() && a.find_first_of(" \t\n\v\"") == std::string::npos) return a;
	std::string r = "\"";
	for (std::size_t i = 0; i < a.size(); ++i) {
		std::size_t bs = 0;
		while (i < a.size() && a[i] == '\\') { ++bs; ++i; }
		if (i == a.size()) {
			r.append(bs * 2, '\\');
		} else if (a[i] == '"') {
			r.append(bs * 2 + 1, '\\');
			r.push_back('"');
		} else {
			r.append(bs, '\\');
			r.push_back(a[i]);
		}
	}
	r.push_back('"');
	return r;
}

std::string windows_join_args(const std::vector<std::string>& argv) {
	std::string cmd;
	for (std::size_t i = 0; i < argv.size(); ++i) {
		if (i > 0) cmd.push_back(' ');
		cmd += windows_quote_arg(argv[i]);
	}
	return cmd;
}

int run_argv_capture(const std::vector<std::string>& argv,
                     std::string& out, std::string& err, double timeout_sec) {
	const std::string op = make_temp_path("out");
	const std::string ep = make_temp_path("err");

	SECURITY_ATTRIBUTES sa{};
	sa.nLength = sizeof(sa);
	sa.bInheritHandle = TRUE;
	sa.lpSecurityDescriptor = nullptr;
	HANDLE hOut = ::CreateFileA(op.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
	                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	HANDLE hErr = ::CreateFileA(ep.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &sa,
	                            CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
	if (hOut == INVALID_HANDLE_VALUE || hErr == INVALID_HANDLE_VALUE) {
		if (hOut != INVALID_HANDLE_VALUE) ::CloseHandle(hOut);
		if (hErr != INVALID_HANDLE_VALUE) ::CloseHandle(hErr);
		std::error_code ec;
		fs::remove(op, ec);
		fs::remove(ep, ec);
		throw RuntimeError("run: cannot create temporary files for output capture.");
	}

	STARTUPINFOA si{};
	si.cb = sizeof(si);
	si.dwFlags = STARTF_USESTDHANDLES;
	si.hStdInput = ::GetStdHandle(STD_INPUT_HANDLE);
	si.hStdOutput = hOut;
	si.hStdError = hErr;

	PROCESS_INFORMATION pi{};
	std::string cmdline = windows_join_args(argv);
	std::vector<char> buf(cmdline.begin(), cmdline.end());
	buf.push_back('\0');

	const BOOL ok = ::CreateProcessA(nullptr, buf.data(), nullptr, nullptr, TRUE,
	                                 0, nullptr, nullptr, &si, &pi);
	::CloseHandle(hOut);
	::CloseHandle(hErr);
	if (!ok) {
		std::error_code ec;
		fs::remove(op, ec);
		fs::remove(ep, ec);
		throw RuntimeError("run: cannot start process '" + argv[0] +
		                   "' (not found or not executable).");
	}
	DWORD wait_ms = INFINITE;
	if (timeout_sec >= 0.0) {
		wait_ms = static_cast<DWORD>(std::min(timeout_sec * 1000.0,
		                                      static_cast<double>(INFINITE - 1)));
	}
	if (::WaitForSingleObject(pi.hProcess, wait_ms) == WAIT_TIMEOUT) {
		::TerminateProcess(pi.hProcess, 1);
		::WaitForSingleObject(pi.hProcess, INFINITE);
		::CloseHandle(pi.hProcess);
		::CloseHandle(pi.hThread);
		std::error_code ec;
		fs::remove(op, ec);
		fs::remove(ep, ec);
		raise_run_timeout(timeout_sec);
	}
	DWORD code = 0;
	::GetExitCodeProcess(pi.hProcess, &code);
	::CloseHandle(pi.hProcess);
	::CloseHandle(pi.hThread);

	out = read_all(op);
	err = read_all(ep);
	std::error_code ec;
	fs::remove(op, ec);
	fs::remove(ep, ec);
	return static_cast<int>(code);
}
#else
// POSIX：fork + dup2 到临时文件 + execvp（不经 shell）。
int run_argv_capture(const std::vector<std::string>& argv,
                     std::string& out, std::string& err, double timeout_sec) {
	const std::string op = make_temp_path("out");
	const std::string ep = make_temp_path("err");

	const int ofd = ::open(op.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
	const int efd = ::open(ep.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0600);
	if (ofd < 0 || efd < 0) {
		if (ofd >= 0) ::close(ofd);
		if (efd >= 0) ::close(efd);
		std::error_code ec;
		fs::remove(op, ec);
		fs::remove(ep, ec);
		throw RuntimeError("run: cannot create temporary files for output capture.");
	}

	std::vector<char*> cargv;
	cargv.reserve(argv.size() + 1);
	for (const std::string& s : argv) cargv.push_back(const_cast<char*>(s.c_str()));
	cargv.push_back(nullptr);

	::fflush(nullptr);
	const pid_t pid = ::fork();
	if (pid < 0) {
		::close(ofd);
		::close(efd);
		std::error_code ec;
		fs::remove(op, ec);
		fs::remove(ep, ec);
		throw RuntimeError("run: fork failed.");
	}
	if (pid == 0) {
		::dup2(ofd, STDOUT_FILENO);
		::dup2(efd, STDERR_FILENO);
		::close(ofd);
		::close(efd);
		::execvp(cargv[0], cargv.data());
		::_exit(127);   // exec 失败（约等于 shell 的 127）
	}

	::close(ofd);
	::close(efd);
	int status = 0;
	bool timed_out = false;
	if (timeout_sec < 0.0) {
		while (::waitpid(pid, &status, 0) < 0) { /* 被信号打断则重试 */ }
	} else {
		// 限时等待：WNOHANG 轮询 + 5ms 休眠；到期先 SIGTERM，宽限期后 SIGKILL，
		// 最终一定 waitpid 回收，避免僵尸进程。
		const auto deadline = std::chrono::steady_clock::now() +
		                      std::chrono::duration<double>(timeout_sec);
		for (;;) {
			const pid_t r = ::waitpid(pid, &status, WNOHANG);
			if (r == pid) break;
			if (r < 0 && errno != EINTR) break;
			if (std::chrono::steady_clock::now() >= deadline) {
				timed_out = true;
				::kill(pid, SIGTERM);
				const auto grace = std::chrono::steady_clock::now() +
				                   std::chrono::milliseconds(100);
				for (;;) {
					const pid_t r2 = ::waitpid(pid, &status, WNOHANG);
					if (r2 == pid) break;
					if (r2 < 0 && errno != EINTR) break;
					if (std::chrono::steady_clock::now() >= grace) {
						::kill(pid, SIGKILL);
						break;
					}
					std::this_thread::sleep_for(std::chrono::milliseconds(5));
				}
				while (::waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
				break;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(5));
		}
	}

	out = read_all(op);
	err = read_all(ep);
	std::error_code ec;
	fs::remove(op, ec);
	fs::remove(ep, ec);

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
	const int rc = std::system(cmd.c_str());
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
