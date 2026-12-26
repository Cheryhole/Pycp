#ifndef PYCP_ABI_SCOPE_HPP
#define PYCP_ABI_SCOPE_HPP

// =====================================================================
// 作用域桥接层（VM / AOT / pycp 原生模块共用）
// ---------------------------------------------------------------------
//   - State : 作用域活视图的后端（VM 局部 / VM 全局 / AOT FrameContext|Module）
//   - Stack : thread_local 当前作用域栈；native 函数从中拿到调用点作用域
//
// 生命周期：State 由 shared_ptr 持有；帧守卫（VM::execute / AOT ScopeGuard）
// 在创建时压栈、析构时置 valid=false 并出栈。脚本侧 Scope 对象共享同一 State，
// 帧退出后再访问会抛 RuntimeError，而不是访问悬垂指针。
// =====================================================================

#include "abi/PycpABI.hpp"
#include "object/PycpFrameContext.hpp"
#include "object/PycpList.hpp"
#include "object/PycpModule.hpp"
#include "object/PycpString.hpp"
#include "vm/PycpEnvironment.hpp"

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace Pycp {
namespace scopes {

struct State {
	enum class Kind { VMLocal, VMGlobal, Aot } kind = Kind::VMGlobal;

	BC::Environment* env = nullptr;                    // VMLocal
	std::unordered_map<std::string, Object*>* globals = nullptr; // VMGlobal
	Object* ns = nullptr;                              // Aot: FrameContext / Module
	bool valid = true;
	std::string label = "global";

	// Borrowed：只在作用域存活期间有效。
	Object* get(const std::string& name) const {
		switch (kind) {
			case Kind::VMLocal:
				return Env::Lookup(env, name);
			case Kind::VMGlobal: {
				if (globals == nullptr) return nullptr;
				auto it = globals->find(name);
				return it == globals->end() ? nullptr : it->second;
			}
			case Kind::Aot: {
				if (ns == nullptr) return nullptr;
				if (auto* frame = dynamic_cast<FrameContext*>(ns)) {
					return frame->get(name);
				}
				if (auto* mod = dynamic_cast<Module*>(ns)) {
					return mod->TryGetAttr(name);
				}
				return nullptr;
			}
		}
		return nullptr;
	}

	// 接管传入引用（内部按需 Incref/Decref）。
	void set(const std::string& name, Object* value) {
		switch (kind) {
			case Kind::VMLocal:
				Env::Store(env, name, value);
				return;
			case Kind::VMGlobal: {
				if (globals == nullptr) {
					if (value != nullptr) Decref(value);
					return;
				}
				auto it = globals->find(name);
				if (it != globals->end() && it->second != nullptr) Decref(it->second);
				(*globals)[name] = value; // 接管传入的一份引用
				return;
			}
			case Kind::Aot: {
				if (ns == nullptr) {
					if (value != nullptr) Decref(value);
					return;
				}
				if (auto* frame = dynamic_cast<FrameContext*>(ns)) {
					// FrameContext::set 内部 Incref：这里释放传入的那份引用，
					// 使所有后端统一为「接管一份引用」。
					frame->set(name, value);
					if (value != nullptr) Decref(value);
					return;
				}
				if (auto* mod = dynamic_cast<Module*>(ns)) {
					if (value != nullptr) {
						Incref(value);
						mod->set_variable(name.c_str(), value);
						Decref(value);
					}
					return;
				}
				if (value != nullptr) Decref(value);
				return;
			}
		}
	}

	List* keys() const {
		List* out = List::New();
		std::unordered_set<std::string> seen;
		auto add = [&](const std::string& n) {
			if (seen.insert(n).second) out->append(String::FromString(n));
		};
		switch (kind) {
			case Kind::VMLocal: {
				if (env != nullptr) {
					for (const auto& n : env->local_names) add(n);
					for (auto cap = env->captured; cap; cap = cap->captured) {
						for (const auto& n : cap->local_names) add(n);
					}
				}
				if (globals != nullptr) {
					for (const auto& kv : *globals) add(kv.first);
				}
				break;
			}
			case Kind::VMGlobal:
				if (globals != nullptr) {
					for (const auto& kv : *globals) add(kv.first);
				}
				break;
			case Kind::Aot:
				if (ns != nullptr) {
					if (auto* frame = dynamic_cast<FrameContext*>(ns)) {
						List* ks = frame->keys(); // Owned
						for (std::size_t i = 0; i < ks->size(); ++i) {
							add(AsString(ks->at(i)));
						}
						Decref(ks);
					} else if (auto* mod = dynamic_cast<Module*>(ns)) {
						for (const auto& kv : *mod->get_namespace()) add(kv.first);
					}
				}
				break;
		}
		return out;
	}
};

using Ptr = std::shared_ptr<State>;

struct Frame {
	Ptr local;
	Ptr global;
};

// 由运行时 TU 导出定义（PYCP_API）：PE/COFF 不跨 DLL 合并 inline 函数内的
// thread_local，若放在头文件会导致 pycp.dll 与 PycpRuntime.dll 各持一份栈。
PYCP_API std::vector<Frame>& Stack();

inline Frame* Current() {
	auto& s = Stack();
	return s.empty() ? nullptr : &s.back();
}

struct Guard {
	Ptr local;
	Ptr global;

	Guard(Ptr l, Ptr g) : local(std::move(l)), global(std::move(g)) {
		if (local != nullptr && global != nullptr) Stack().push_back({local, global});
	}
	~Guard() {
		if (local != nullptr && global != nullptr) {
			local->valid = false;
			global->valid = false;
			if (!Stack().empty()) Stack().pop_back();
		}
	}
	Guard(const Guard&) = delete;
	Guard& operator=(const Guard&) = delete;
};

inline Ptr MakeVMLocal(BC::Environment* env) {
	auto s = std::make_shared<State>();
	s->kind = State::Kind::VMLocal;
	s->env = env;
	s->globals = env != nullptr ? env->globals : nullptr;
	s->label = "local";
	return s;
}

inline Ptr MakeVMGlobal(std::unordered_map<std::string, Object*>* globals) {
	auto s = std::make_shared<State>();
	s->kind = State::Kind::VMGlobal;
	s->globals = globals;
	s->label = "global";
	return s;
}

inline Ptr MakeAot(Object* ns, const char* label) {
	auto s = std::make_shared<State>();
	s->kind = State::Kind::Aot;
	s->ns = ns;
	s->label = label != nullptr ? label : "scope";
	return s;
}

// AOT 生成代码用：把当前函数的局部/全局作用域压栈（与 FrameGuard 同生命周期）。
struct ScopeGuard {
	Ptr local;
	Ptr global;

	ScopeGuard(Object* local_ns, Object* global_ns)
	    : local(MakeAot(local_ns, "local")),
	      global(MakeAot(global_ns, "global")) {
		if (local != nullptr && global != nullptr) {
			Stack().push_back({local, global});
		}
	}
	~ScopeGuard() {
		if (local != nullptr) local->valid = false;
		if (global != nullptr) global->valid = false;
		if (!Stack().empty()) Stack().pop_back();
	}
	ScopeGuard(const ScopeGuard&) = delete;
	ScopeGuard& operator=(const ScopeGuard&) = delete;
};

} // namespace scopes
} // namespace Pycp

#endif // PYCP_ABI_SCOPE_HPP
