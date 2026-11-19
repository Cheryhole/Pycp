#include "sstream_stdlib.hpp"
#include "object/PycpModule.hpp"       // runtime 的 Module 完整定义
#include "object/PycpString.hpp"       // String / String_method_table
#include "object/PycpStringStream.hpp" // StringStream / StringStream_method_table
#include "object/PycpGC.hpp"
#include "object/PycpException.hpp"
#include "object/PycpExtension.hpp"    // 扩展唯一对外头（导出宏 + set_* + 参数规范框架）
#include "object/PycpModuleNativeRegistry.hpp"

#include <string>

namespace Pycp {

namespace {

// =============================================================
// StringStream 构造器
// -------------------------------------------------------------
//   StringStream()          -> 空流
//   StringStream("abc")     -> 以初始内容构造
// 形参个数/类型校验风格与 pycp 模块的 _builtin_range_ctor 一致
// （Arg::Rest + 手工校验，避免依赖未核实的 Optional 语义）。
// =============================================================
Object* _builtin_stringstream_ctor(Object*, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"StringStream", { Extension::Arg::Rest("args") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	FixedList* rest = static_cast<FixedList*>(r["args"]);
	const std::size_t n = (rest != nullptr) ? rest->size() : 0;
	if (n > 1) {
		throw TypeError("StringStream expected 0 to 1 arguments, got " +
		                std::to_string(n) + ".");
	}
	std::string init;
	if (n == 1) {
		Object* a = rest->at(0);
		if (a == nullptr || !IsString(a)) {
			throw TypeError("StringStream(): argument must be a String.");
		}
		init = AsString(a);
	}
	return Pycp::New<StringStream>(init);
}

} // anonymous namespace

Module* make_sstream_module() {
	Module* mod = Module::New(MODULE_NAME);

	// 内置类型类：一次性完整注册（方法表驱动，含类型类登记）。
	// 调用时走类实例化路径（BuiltinTypeClass::instantiate），把参数传给
	// 构造回调并返回内置对象。
	mod->set_type("StringStream", _builtin_stringstream_ctor,
	              /*initialize=*/nullptr, StringStream_method_table);

	return mod;
}

// 必须走 PYCP_EXPORT_MODULE：Windows 下没有 __declspec(dllexport) 时，
// 只有"整库无任何显式导出"才会被 MinGW 自动全导出，一旦本 TU 出现任何
// 其它导出符号，GetProcAddress 就找不到入口，import sstream 会静默失效。
PYCP_EXPORT_MODULE(sstream) {
	return make_sstream_module();
}

} // namespace Pycp
