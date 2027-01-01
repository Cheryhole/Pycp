#include "abi/PycpInterop.hpp"

#include <string>
#include <vector>

namespace Pycp {

// =============================================================
// ModuleRef：模块代理（第一层）
// =============================================================

ModuleRef::ModuleRef(const char* name)
		: name_(name != nullptr ? name : "") {}

Module* ModuleRef::resolve() {
	if (mod_ != nullptr) return mod_;
	// out_source 留空：源码 / 字节码形态需宿主注册编译器钩子，C++ 与 AOT 产物
	// 均无钩子，命中这两种形态时按「未命中」处理（由调用方抛 ImportError），
	// 与 AOT 独立程序「不识别未转译源码」的语义一致。
	std::string diag;
	bool is_package = false;
	Module* m = ImportModule(name_, nullptr, &diag, &is_package);
	if (m == nullptr) {
		std::string msg = "No module named '" + name_ + "'.";
		if (!diag.empty()) msg += "\n" + diag;
		throw ImportError(msg);
	}
	// 模块对象由 GC 常驻（ImportModule 内部 GC::AddRoot + Incref），故可直接
	// 缓存裸指针而不持引用；进程级缓存不按内容失效，重解析用 clear_local_cache()。
	mod_ = m;
	return mod_;
}

Ref<Object> ModuleRef::attr(const char* name) {
	// Module::GetAttr 返回 Borrowed；未找到抛 AttributeError。
	return Ref<Object>(Module::GetAttr(resolve(), name));
}

Owned<Object> ModuleRef::call(const char* name,
                              std::initializer_list<Object*> args,
                              Map* kwargs) {
	Ref<Object> fn = attr(name);
	const std::size_t argc = args.size();
	if (argc == 0) {
		if (kwargs == nullptr) return Owned<Object>(Call(fn.get(), nullptr, 0));
		return Owned<Object>(CallKw(fn.get(), nullptr, 0, kwargs));
	}
	std::vector<Object*> argv(args.begin(), args.end());
	if (kwargs == nullptr) return Owned<Object>(Call(fn.get(), argv.data(), argc));
	return Owned<Object>(CallKw(fn.get(), argv.data(), argc, kwargs));
}

} // namespace Pycp
