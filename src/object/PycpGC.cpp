#include "object/PycpGC.hpp"

#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <iostream>

namespace Pycp {

// =============================================================
// GC 内部状态
// =============================================================

namespace {

// 存活对象登记集合（用于诊断与标记-清除遍历）
std::unordered_set<Object*> g_tracked;

// 显式 GC root 表：对象 -> 根登记计数。
// 采用计数而非集合，使多处对同一对象 AddRoot 时，单个 RemoveRoot
// 不会撤销其它所有者的保护（只在计数归零时才真正移除根）。
std::unordered_map<Object*, std::size_t> g_roots;

// 单线程阶段状态；析构/Finalize 期间再次调用 Collect 时直接跳过。
GC::Phase g_phase = GC::Phase::Idle;

// 标记阶段辅助：迭代标记从 root 出发可达的对象（避免深对象图递归过深）。
void mark_reachable(Object* root){
	if (root == nullptr) return;
	std::vector<Object*> work;
	work.push_back(root);
	while (!work.empty()) {
		Object* obj = work.back();
		work.pop_back();
		if (obj == nullptr) continue;
		// 防御：对象必须仍被登记（未被 delete）。若不在 g_tracked 中则为悬空指针。
		// 必须在解引用 obj（访问 _gc_flags / foreach_ref）之前检查。
		if (g_tracked.find(obj) == g_tracked.end()) continue;
		if ((obj->_gc_flags() & GCFlag::MARKED) == GCFlag::MARKED) continue;
		// 注意：PERMANENT 对象同样需要标记并遍历其子引用——「永久」只表示
		// 自身不被回收，不代表它持有的子对象永久可达（GC-001）。
		obj->_set_gc_flags(obj->_gc_flags() | GCFlag::MARKED);
		obj->foreach_ref([&](Object* child) {
			if (child == nullptr) return;
			if (g_tracked.find(child) == g_tracked.end()) return;
			if ((child->_gc_flags() & GCFlag::MARKED) == GCFlag::MARKED) return;
			work.push_back(child);
		});
	}
}

} // anonymous namespace

// =============================================================
// 引用计数核心
// =============================================================

void Incref(Object* obj){
	if (obj == nullptr) return;
	obj->_set_refcount(obj->_refcount() + 1);
}

void Decref(Object* obj){
	if (obj == nullptr) return;
	// 防御：若 obj 已被 GC 兜底回收（不在 g_tracked），其内存已释放，
	// 再次 Decref 会访问悬垂内存并可能二次 delete。此时直接跳过
	// （不递减、不释放），避免 corrupted double-linked list / double free。
	// 典型场景：被多个不可达对象共享的子对象，被 GC 删除后，其余引用者
	// 析构时对同一指针 Decref。
	if (g_tracked.count(obj) == 0) return;

	obj->_set_refcount(obj->_refcount() - 1);
	if (obj->_refcount() > 0) return;

	// refcount_ 归零：释放对象（其持有的子引用由各子类析构函数负责
	// Decref，不在此处经 foreach_ref 重复释放，避免双重 Decref）。
	if ((obj->_gc_flags() & GCFlag::PERMANENT) == GCFlag::PERMANENT){
		// 常驻对象仅恢复引用计数，不释放
		obj->_set_refcount(1);
		return;
	}

	GC::Untrack(obj);
	delete obj;
}

// =============================================================
// 分配登记 / 注销
// =============================================================

void GC::Track(Object* obj){
	if (obj == nullptr) return;
	obj->_set_refcount(1);  // 创建即 Owned（refcount_ = 1）
	obj->_set_gc_flags(GCFlag::NONE | GCFlag::TRACKED);
	g_tracked.insert(obj);
}

void GC::Untrack(Object* obj){
	if (obj == nullptr) return;
	g_tracked.erase(obj);
	// 同步标志：Decref 仍以 g_tracked 为准（悬垂指针不能读对象字段），
	// 此位供 GC 遍历/调试与未来快速路径使用。
	obj->_set_gc_flags(obj->_gc_flags() & ~GCFlag::TRACKED);
}

// =============================================================
// root 管理
// =============================================================

void GC::AddRoot(Object* obj){
	if (obj == nullptr) return;
	auto it = g_roots.find(obj);
	if (it == g_roots.end()) {
		g_roots.emplace(obj, static_cast<std::size_t>(1));
	} else {
		++it->second;
	}
}

void GC::RemoveRoot(Object* obj){
	if (obj == nullptr) return;
	auto it = g_roots.find(obj);
	if (it == g_roots.end()) return;
	if (it->second <= 1) {
		g_roots.erase(it);
	} else {
		--it->second;
	}
}

// =============================================================
// 引用计数辅助的循环回收（trial-deletion 式可达性分析）
// -------------------------------------------------------------
// 目标：既不能误回收仍有外部引用的对象（refcount_ > 内部引用数），
// 又能回收不可达的循环引用（互相引用使 refcount_ 不归零）。
//   1) 候选集 = 所有 tracked 且非 PERMANENT 对象；
//   2) 统计候选对象间的内部引用数 internal[o]（按 foreach_ref 的每次
//      返回计数，同一子引用出现多次就计多次，与 refcount_ 增量对齐）；
//   3) 外部引用数 external(o) = refcount_(o) - internal[o]；
//      根 = 显式 Root 表 ∪ PERMANENT 对象 ∪ external(o) > 0 的候选对象；
//   4) 从根出发标记可达对象；
//   5) 未标记的候选对象即不可达环，删除之。
// =============================================================
bool GC::IsIdle(){
	return g_phase == GC::Phase::Idle;
}

GC::PhaseGuard::PhaseGuard(Phase phase)
	: prev_(g_phase), entered_(g_phase == GC::Phase::Idle) {
	if (entered_) g_phase = phase;
}

GC::PhaseGuard::~PhaseGuard(){
	if (entered_) g_phase = prev_;
}

void GC::Collect(){
	// 重入保护：析构/回调/Finalize 期间再次触发 GC 时直接返回。
	GC::PhaseGuard guard(GC::Phase::Collecting);
	if (!guard.entered()) return;

	// 1. 清除所有对象的 MARKED 位（保留 PERMANENT）
	for (Object* o : g_tracked){
		o->_clear_mark();
	}

	// 2. 统计候选集内部引用数
	std::unordered_map<Object*, std::size_t> internal;
	internal.reserve(g_tracked.size());
	for (Object* o : g_tracked){
		if ((o->_gc_flags() & GCFlag::PERMANENT) == GCFlag::PERMANENT) continue;
		internal.emplace(o, static_cast<std::size_t>(0));
	}
	for (Object* o : g_tracked){
		if ((o->_gc_flags() & GCFlag::PERMANENT) == GCFlag::PERMANENT) continue;
		o->foreach_ref([&](Object* child){
			if (child == nullptr) return;
			auto it = internal.find(child);
			if (it != internal.end()) ++it->second;
		});
	}

	// 3. 从根出发标记可达对象
	for (const auto& kv : g_roots){
		mark_reachable(kv.first);
	}
	for (Object* o : g_tracked){
		if ((o->_gc_flags() & GCFlag::PERMANENT) == GCFlag::PERMANENT){
			mark_reachable(o);
			continue;
		}
		// 仍有外部引用（C++ 栈/全局表/永久对象/容器等持有）的对象不是垃圾。
		auto it = internal.find(o);
		const std::size_t in = (it != internal.end()) ? it->second : 0;
		const std::size_t rc = static_cast<std::size_t>(o->_refcount());
		if (rc > in) mark_reachable(o);
	}

	// 4. 清除未标记且非永久对象（不可达环）
	std::vector<Object*> to_free;
	for (Object* o : g_tracked){
		if ((o->_gc_flags() & GCFlag::MARKED) != GCFlag::MARKED &&
			(o->_gc_flags() & GCFlag::PERMANENT) != GCFlag::PERMANENT){
			to_free.push_back(o);
		}
	}
	for (Object* o : to_free){
		// 若 o 已被其他待删对象的析构经引用计数连锁释放（如被多个不可达
		// 对象共享的子对象），其已从 g_tracked 移除，此处跳过，避免对同一
		// 内存二次 delete（否则 corrupted double-linked list / double free）。
		if (g_tracked.count(o) == 0) continue;
		GC::Untrack(o);
		delete o;
	}
}

std::size_t GC::LiveCount(){
	return g_tracked.size();
}

} // namespace Pycp
