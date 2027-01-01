#ifndef PYCP_GC_HPP
#define PYCP_GC_HPP

// =============================================================
// Pycp 统一垃圾回收 / 内存管理层
//
// 设计（混合方案，见路线图第 2 / 18 步）：
//   1. 引用计数 (RC) 为主：
//        - 每个对象对象头内含 refcount_，创建时 =1（Owned 语义）
//        - Incref / Decref 维护引用，refcount_==0 即释放
//        - 释放确定性好、对 Native Compiler 友好
//   2. 标记-清除 (Cycle GC) 兜底：
//        - 维护 root 集合（全局对象、调用栈局部、显式 AddRoot）
//        - GC::Collect() 从 root 出发标记可达对象，清除不可达者
//        - 专门回收循环引用（RC 单独无法处理）
//
// 生命周期三态语义（头注释约定）：
//   Owned    : 调用方需负责 Decref（工厂函数返回值默认为此态）
//   Borrowed : 仅借用，不增加引用，调用方不可跨作用域持有
//   Rooted   : 被登记为 GC root，存活至 RemoveRoot
//
// 命名约定（见 PycpConfig.hpp）：本头位于 namespace Pycp 内部，
// 故符号不加 PYCP 前缀；若需 C 链接请使用 PycpGC_C.hpp 的 PYCP_* 别名。
// =============================================================

#include "object/PycpConfig.hpp"
#include "object/PycpObject.hpp"

#include <cstddef>
#include <vector>

namespace Pycp {

// 引用计数操作（唯一合法的引用维护入口）
//   Incref : refcount_++（传入 nullptr 安全忽略）
//   Decref : refcount_--；归零时递归 Decref 子引用并 delete
// Decref 的唯一声明见 PycpObject.hpp（本头已包含，供 OwnedObject 内联析构使用）。
PYCP_API void Incref(Object* obj);

namespace GC {

// 对象分配登记 / 注销（构造后由工厂函数调用）
PYCP_API void Track(Object* obj);
PYCP_API void Untrack(Object* obj);

// GC root 管理（标记-清除的起始集合）。
// 注意：AddRoot/RemoveRoot 是**计数的非所有权保护**（不额外 Incref），
// 调用方必须保证登记期间对象仍有有效的 Owned 引用；重复 AddRoot 需要
// 相同次数的 RemoveRoot 才会真正移除根。需要强引用 RAII 时使用 RootHandle。
PYCP_API void AddRoot(Object* obj);
PYCP_API void RemoveRoot(Object* obj);

// 强引用 Root 的 RAII 句柄（ROOT-001）：
//   构造：Incref(obj) + AddRoot(obj)；析构/重置：RemoveRoot + Decref。
// 仅可移动，不可复制；reset() 可替换或清空所持对象。
class RootHandle {
public:
	explicit RootHandle(Object* obj = nullptr) : obj_(nullptr) {
		if (obj != nullptr) {
			Incref(obj);
			AddRoot(obj);
			obj_ = obj;
		}
	}
	~RootHandle() { reset(); }
	RootHandle(const RootHandle&) = delete;
	RootHandle& operator=(const RootHandle&) = delete;
	RootHandle(RootHandle&& o) noexcept : obj_(o.obj_) { o.obj_ = nullptr; }
	RootHandle& operator=(RootHandle&& o) noexcept {
		if (this != &o) {
			reset();
			obj_ = o.obj_;
			o.obj_ = nullptr;
		}
		return *this;
	}
	void reset(Object* obj = nullptr) {
		if (obj == obj_) return; // reset(handle.get()) 必须保持对象不变
		if (obj_ != nullptr) {
			RemoveRoot(obj_);
			Decref(obj_);
			obj_ = nullptr;
		}
		if (obj != nullptr) {
			Incref(obj);
			AddRoot(obj);
			obj_ = obj;
		}
	}
	Object* get() const { return obj_; }
	explicit operator bool() const { return obj_ != nullptr; }
private:
	Object* obj_;
};

// 单线程 GC 阶段状态（防止同一线程在析构/Finalize 期间递归进入 Collect）。
// 这不是线程锁；运行时仍为单线程合同。
enum class Phase { Idle, Collecting, Finalizing };
PYCP_API bool IsIdle();

// 进入某个 GC 阶段；仅当当前为 Idle 时进入（entered() == true），
// 否则为空操作。析构时自动恢复上一阶段。
class PYCP_API PhaseGuard {
public:
	explicit PhaseGuard(Phase phase);
	~PhaseGuard();
	bool entered() const { return entered_; }
	PhaseGuard(const PhaseGuard&) = delete;
	PhaseGuard& operator=(const PhaseGuard&) = delete;
private:
	Phase prev_;
	bool entered_;
};

// 标记-清除兜底回收（仅回收不可达对象，不影响热路径）。
// 若已在 Collecting/Finalizing 阶段则直接返回，避免递归清扫。
PYCP_API void Collect();

// 诊断：返回当前存活对象数量（含 root）
PYCP_API std::size_t LiveCount();

} // namespace GC

// 统一分配辅助：构造即 refcount_=1 并登记（Owned）
//   用法：auto* p = New<Integer>(42);
template <typename T, typename... Args>
T* New(Args&&... args) {
	Object* obj = new T(static_cast<Args&&>(args)...);
	GC::Track(obj);
	return static_cast<T*>(obj);
}

} // namespace Pycp

#endif // PYCP_GC_HPP
