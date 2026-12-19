#ifndef PYCP_FRAME_CONTEXT_HPP
#define PYCP_FRAME_CONTEXT_HPP

// =====================================================================
// PycpFrameContext —— AOT 结构化闭包的作用域对象（header-only）
// ---------------------------------------------------------------------
// 生成代码为每个「有捕获」的外层函数创建一个 FrameContext，把需要被内层
// 函数引用的局部变量按名字写入它；内层函数把它作为 self 收到，并按名读取。
// 这样闭包被拆成两个普通 C++ 函数：外层装配帧，内层只从帧取变量，
// 不再需要 BytecodeFunction + shared_ptr<Environment> 捕获链。
//
// 帧对象继承 Object，纳入引用计数与 GC 遍历；其 slots_ 持有子引用。
// 生成代码通过 frame_set / frame_get 辅助函数读写（见 PycpAotSupport.hpp）。
// =====================================================================

#include "object/PycpObject.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpList.hpp"
#include "object/PycpString.hpp"

#include <functional>
#include <string>
#include <unordered_map>

namespace Pycp {

class PYCP_API FrameContext : public Object {
public:
	FrameContext() : Object("FrameContext") {
		set_type_info(PycpTypeId::Unknown, PycpTypeFlag::None);
	}

	static FrameContext* New() { return Pycp::New<FrameContext>(); }

	// Borrowed：仅帧存活期间有效；生成代码通常在读取后立即 Incref 进 Owned。
	Object* get(const std::string& name) const {
		auto it = slots_.find(name);
		return it == slots_.end() ? nullptr : it->second;
	}

	// 接管引用：内部 Incref，覆盖旧值时 Decref。
	void set(const std::string& name, Object* value) {
		if (value != nullptr) Incref(value);
		auto it = slots_.find(name);
		if (it != slots_.end() && it->second != nullptr) Decref(it->second);
		slots_[name] = value;
	}

	void foreach_ref(const std::function<void(Object*)>& visit) override {
		for (auto& kv : slots_) {
			if (kv.second != nullptr) visit(kv.second);
		}
	}

	// 当前帧里显式登记的名字（Owned List[String]）。
	List* keys() const {
		List* out = List::New();
		for (const auto& kv : slots_) {
			out->append(String::FromCString(kv.first.c_str()));
		}
		return out;
	}

private:
	std::unordered_map<std::string, Object*> slots_;
};

} // namespace Pycp

#endif /* PYCP_FRAME_CONTEXT_HPP */
