#include "abi/PycpABI.hpp"
#include "abi/PycpScope.hpp"

#include "object/PycpScope.hpp"

#include "bytecode/PycpBytecode.hpp"
#include "vm/PycpBytecodeVM.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpString.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpException.hpp"

#include <string>
#include <unordered_map>

namespace Pycp {

// 执行字节码模块的顶层，支持可选的 Map globals（预置 + 写回）。
// 供宿主源码执行钩子与 stdlib compile 模块共用，避免 globals 桥接逻辑重复。
Object* RunBytecodeModule(BC::Module* module, Object* globals) {
	if (module == nullptr) {
		throw TypeError("exec: module is null.");
	}

	Map* gmap = nullptr;
	if (globals != nullptr && !globals->is_type("None")) {
		if (!globals->is_type("Map")) {
			throw TypeError("exec: globals must be a Map or None.");
		}
		gmap = static_cast<Map*>(globals);
	}

	BC::VM vm(module); // 无注册表：模块内 import 在运行时报 ImportError
	std::unordered_map<std::string, Object*>* g = vm.get_globals();

	// ---- 预置：Map 内容 -> VM 全局命名空间 ----
	FixedList* seed_keys = nullptr;
	if (gmap != nullptr) {
		seed_keys = gmap->keys(); // Owned
		if (seed_keys != nullptr) {
			for (std::size_t i = 0; i < seed_keys->size(); ++i) {
				Object* k = seed_keys->at(i);
				if (k == nullptr || !IsString(k)) continue;
				const std::string name = AsString(k);
				Object* v = gmap->__get_item__(k); // Borrowed
				if (v == nullptr) continue;
				Incref(v); // 交由 VM 全局命名空间持有
				(*g)[name] = v;
			}
		}
	}

	// ---- 执行 ----
	Object* result = nullptr;
	try {
		result = vm.run(); // Owned（顶层无返回值时为 nullptr）
	} catch (...) {
		if (seed_keys != nullptr) Decref(seed_keys);
		throw;
	}

	// ---- 写回：VM 全局命名空间 -> Map（新增或覆盖）----
	if (gmap != nullptr) {
		for (auto& kv : *g) {
			if (kv.second == nullptr) continue;
			Object* key = String::FromCString(kv.first.c_str()); // Owned
			Object* old = gmap->__set_item__(key, kv.second);    // 内部 Incref value
			if (old != nullptr) Decref(old);
			Decref(key);
		}
	}
	if (seed_keys != nullptr) Decref(seed_keys);

	if (result != nullptr) return result;
	return None::instance;
}

// 双作用域版本：locals / globals 均为活视图 Scope 对象。
// 先把全局、局部名字按序（局部覆盖全局）复制进 VM 的全局命名空间，执行后
// 按名字归属写回：局部已有的名字 + 新增名字写 locals，其余写 globals。
Object* RunBytecodeModuleScoped(BC::Module* module, Object* locals,
                                 Object* globals) {
	if (module == nullptr) throw TypeError("exec: module is null.");
	auto* ls = dynamic_cast<Scope*>(locals);
	auto* gs = dynamic_cast<Scope*>(globals);
	if (ls == nullptr || gs == nullptr || !ls->state() || !gs->state() ||
	    !ls->state()->valid || !gs->state()->valid) {
		throw TypeError("exec: 'l' and 'g' must be active Scope objects.");
	}

	BC::VM vm(module);
	std::unordered_map<std::string, Object*>* g = vm.get_globals();

	std::unordered_set<std::string> lnames;
	std::unordered_set<std::string> gnames;
	List* lk = ls->state()->keys();  // Owned
	List* gk = gs->state()->keys();  // Owned
	for (std::size_t i = 0; i < lk->size(); ++i) {
		lnames.insert(AsString(lk->at(i)));
	}
	for (std::size_t i = 0; i < gk->size(); ++i) {
		gnames.insert(AsString(gk->at(i)));
	}
	auto seed = [&](const scopes::Ptr& s,
	                const std::unordered_set<std::string>& names) {
		for (const auto& name : names) {
			Object* v = s->get(name); // Borrowed
			if (v == nullptr) continue;
			Incref(v); // 交由 VM 全局命名空间持有
			(*g)[name] = v;
		}
	};
	seed(gs->state(), gnames);
	seed(ls->state(), lnames); // 局部覆盖同名全局

	Object* result = nullptr;
	try {
		result = vm.run(); // Owned（顶层无返回值时为 nullptr）
	} catch (...) {
		Decref(lk);
		Decref(gk);
		throw;
	}

	for (auto& kv : *g) {
		if (kv.second == nullptr) continue;
		const bool to_local = lnames.count(kv.first) != 0 ||
		                      (ls != gs && gnames.count(kv.first) == 0);
		const scopes::Ptr& target = to_local ? ls->state() : gs->state();
		Incref(kv.second); // target->set 接管一份引用
		target->set(kv.first, kv.second);
	}
	Decref(lk);
	Decref(gk);

	return result != nullptr ? result : None::instance;
}

} // namespace Pycp
