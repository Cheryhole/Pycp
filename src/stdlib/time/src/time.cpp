// =============================================================
// time 标准库实现
//
// 语义约定：
//   - time() / monotonic() 返回 Float 秒；
//   - sleep(sec) 接受非负 Integer/Float（或其它可 __float__ 的数值），
//     负数抛 ValueError，使用平台休眠而非忙等。
// =============================================================

#include "time_stdlib.hpp"

#include "object/PycpInteger.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpException.hpp"
#include "object/PycpExtension.hpp"
#include "object/PycpModuleNativeRegistry.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpGC.hpp"

#include <chrono>
#include <cmath>
#include <thread>

namespace Pycp {

namespace {

const char* kModuleName = "time";

// 统一取秒数：Integer/Float 直接取值，其它类型经 __float__ 转换。
double as_seconds(Object* o, const char* fn) {
	if (o == nullptr) {
		throw TypeError(std::string(fn) + ": expected a number, got None.");
	}
	if (IsExact<Integer>(o)) {
		return static_cast<double>(static_cast<Integer*>(o)->get_value());
	}
	if (IsExact<Float>(o)) {
		return static_cast<Float*>(o)->get_value();
	}
	Object* f = o->__float__();
	double v = 0.0;
	bool ok = (f != nullptr && IsExact<Float>(f));
	if (ok) v = static_cast<Float*>(f)->get_value();
	if (f != nullptr && f != o) Decref(f);
	if (!ok) {
		throw TypeError(std::string(fn) + ": expected a number, got '" +
		                o->type_name() + "'.");
	}
	return v;
}

Object* _builtin_time(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec =
		Extension::CompileArgs("time", {});
	spec.Bind(args, kwargs);
	const double sec =
	    std::chrono::duration<double>(
	        std::chrono::system_clock::now().time_since_epoch()).count();
	return Float::FromDouble(sec);
}

Object* _builtin_monotonic(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec =
		Extension::CompileArgs("monotonic", {});
	spec.Bind(args, kwargs);
	const double sec =
	    std::chrono::duration<double>(
	        std::chrono::steady_clock::now().time_since_epoch()).count();
	return Float::FromDouble(sec);
}

Object* _builtin_sleep(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"sleep", { Extension::Arg::Required("seconds") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	const double sec = as_seconds(r["seconds"], "sleep");
	if (sec < 0.0) {
		throw ValueError("sleep: seconds must be non-negative.");
	}
	if (std::isnan(sec)) {
		throw ValueError("sleep: seconds must not be NaN.");
	}
	// duration_cast 对超大 double 不安全，先夹到 1e6 秒（约 11.5 天）。
	const double clamped = (sec > 1000000.0) ? 1000000.0 : sec;
	const auto duration =
	    std::chrono::duration_cast<std::chrono::nanoseconds>(
	        std::chrono::duration<double>(clamped));
	std::this_thread::sleep_for(duration);
	return None::instance;
}

} // anonymous namespace

Module* make_time_module() {
	Module* mod = Module::New(kModuleName);
	mod->set_function("time", _builtin_time);
	mod->set_function("monotonic", _builtin_monotonic);
	mod->set_function("sleep", _builtin_sleep, /*with_keywords=*/true);
	RegisterModuleNativeFunctions(kModuleName, {
	    {"time", _builtin_time},
	    {"monotonic", _builtin_monotonic},
	    {"sleep", _builtin_sleep},
	});
	return mod;
}

} // namespace Pycp

// 动态库入口（符号名 PycpModule_time，按模块名导出）。
PYCP_EXPORT_MODULE(time) {
	return Pycp::make_time_module();
}
