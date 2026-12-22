// features.md GC / 所有权 C++ 自测（tests/run.sh 编译并运行）。
// 覆盖：GC-001 永久对象子引用、GC-002 Finalize 清 PERMANENT、
//       GC-003 外部引用对象不被回收 / 不可达环被回收、
//       GC-004 Root 计数保护、OWN-001 转换构造不泄漏。
#include <cstdlib>
#include <iostream>
#include <utility>

#include "abi/Pycp.hpp"
#include "object/PycpClass.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpList.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpManager.hpp"
#include "object/PycpObject.hpp"
#include "object/PycpString.hpp"

using namespace Pycp;

static int g_fail = 0;
static void check(bool cond, const char* what) {
	if (!cond) {
		std::cerr << "[FAIL] " << what << std::endl;
		++g_fail;
	}
}

int main() {
	Initialize();

	// 1) GC-001：PERMANENT 对象持有的子对象在 Collect 后仍存活
	{
		List* parent = List::New();
		Object* child = String::FromCString("permanent-child");
		parent->append(child);      // Incref
		Decref(child);              // 仅由 parent 持有
		parent->_set_gc_flags(parent->_gc_flags() | GCFlag::PERMANENT);
		GC::Collect();
		Object* got = parent->size() > 0 ? parent->at(0) : nullptr;
		check(got != nullptr && got->is_type("String"), "permanent child survives GC");
		parent->_set_gc_flags(parent->_gc_flags() & ~GCFlag::PERMANENT);
		Decref(parent);
	}

	// 2) GC-003：仍被外部 Owned 引用持有的对象不被回收
	{
		List* owned = List::New();
		GC::Collect();
		check(owned->is_type("List"), "externally referenced object survives GC");
		Decref(owned);
	}

	// 3) GC-003：不可达的对象环可被回收
	{
		const std::size_t before = GC::LiveCount();
		List* a = List::New();
		List* b = List::New();
		a->append(b);
		b->append(a);
		Decref(a); // 仅剩互引用（refcount 各 1）
		Decref(b);
		GC::Collect();
		const std::size_t after = GC::LiveCount();
		check(after == before, "unreachable cycle collected by GC");
	}

	// 3b) 自环与多对象环：均应在无外部引用时回收
	{
		const std::size_t before = GC::LiveCount();
		List* self = List::New();
		self->append(self);
		Decref(self);
		List* a = List::New();
		List* b = List::New();
		List* c = List::New();
		a->append(b);
		b->append(c);
		c->append(a);
		Decref(a);
		Decref(b);
		Decref(c);
		GC::Collect();
		check(GC::LiveCount() == before, "self and multi-object cycles collected");
	}

	// 3c) 动态属性自环：members_ 中的强引用也必须计入内部引用图
	{
		const std::size_t before = GC::LiveCount();
		List* self = List::New();
		self->__set_attribute__("self", self);
		Decref(self); // 仅剩 members_["self"] 自引用
		GC::Collect();
		check(GC::LiveCount() == before, "dynamic attribute self-cycle collected");
	}

	// 3d) Map view 缓存环：view.owner_ / view_cache_ BoundMethod / owner.members_
	{
		// 预热：首次 __inspect__/__class__ 访问会惰性创建类型类与共享方法函数，
		// 它们由运行时全局表持有，不属于本次待回收环。
		List* warm = List::New();
		Map* wv = Map::NewView(warm);
		(void)wv->entries();
		Decref(wv);
		Decref(warm);
		GC::Collect();

		const std::size_t before = GC::LiveCount();
		List* owner = List::New();
		Map* view = Map::NewView(owner);
		owner->__set_attribute__("v", view); // owner -> view
		(void)view->entries();               // view_cache_ 缓存 BoundMethod（持有 owner）
		Decref(owner);
		Decref(view);
		GC::Collect();
		check(GC::LiveCount() == before, "Map view cache cycle collected");
	}

	// 3e) Map view Owned 查询：跨查询与缓存失效后仍持有独立强引用
	{
		List* owner = List::New();
		Map* view = Map::NewView(owner);
		owner->__set_attribute__("first", String::FromCString("one"));
		owner->__set_attribute__("second", String::FromCString("two"));

		Object* key1 = String::FromCString("first");
		Object* key2 = String::FromCString("second");
		bool found = false;
		Object* first = view->lookup_owned(key1, &found);
		check(found && first != nullptr && AsString(first) == "one",
		      "lookup_owned returns usable value");
		Object* second = view->lookup_owned(key2, &found);
		check(found && second != nullptr && AsString(second) == "two",
		      "second lookup_owned succeeds");
		check(AsString(first) == "one", "first owned value survives next lookup");

		auto snapshot = view->entries_owned();
		owner->__delete_attribute__("first");
		owner->__delete_attribute__("second");
		check(AsString(first) == "one", "owned value survives view mutation");
		check(!snapshot.empty(), "entries_owned snapshot survives clear");

		Decref(first);
		Decref(second);
		Decref(key1);
		Decref(key2);
		for (const auto& kv : snapshot) {
			if (kv.first != nullptr) Decref(kv.first);
			if (kv.second != nullptr) Decref(kv.second);
		}
		Decref(view);
		Decref(owner);
	}

	// 3f) Class 属性读取统一 Owned：重复读取不应泄漏引用
	{
		// 预热类型类与共享方法函数。
		Class* warm = Class::New("WarmClass");
		Function* warm_fn = New<Function>("warm");
		warm->add_method("warm", warm_fn);
		Decref(warm_fn);
		Object* w = GetAttr(warm, "__name__"); Decref(w);
		w = GetAttr(warm, "__class__"); Decref(w);
		w = GetAttr(warm, "__inspect__"); Decref(w);
		Decref(warm);
		GC::Collect();

		const std::size_t before = GC::LiveCount();
		Class* cls = Class::New("AttrOwnerTest");
		Function* fn = New<Function>("f");
		cls->add_method("f", fn);
		Decref(fn);
		for (int i = 0; i < 100; ++i) {
			Object* name = GetAttr(cls, "__name__"); Decref(name);
			Object* type_class = GetAttr(cls, "__class__"); Decref(type_class);
			Object* method = GetAttr(cls, "f"); Decref(method);
			Object* magic = GetAttr(cls, "__inspect__"); Decref(magic);
		}
		Decref(cls);
		GC::Collect();
		check(GC::LiveCount() == before, "Class attribute reads are Owned");
	}

	// 4) GC-004：同一对象重复 AddRoot，单次 RemoveRoot 不撤销保护
	{
		const std::size_t before = GC::LiveCount();
		List* a = List::New();
		List* b = List::New();
		a->append(b);
		b->append(a);
		GC::AddRoot(a);
		GC::AddRoot(a);
		GC::RemoveRoot(a); // 仍剩 1 次根保护
		Decref(a);
		Decref(b);
		GC::Collect();
		check(GC::LiveCount() == before + 2, "root counting keeps object alive");
		GC::RemoveRoot(a); // 第二次（也是最后一次）移除
		GC::Collect();
		check(GC::LiveCount() == before, "cycle collected after last root removed");
	}

	// 5b) ROOT-001：GC::RootHandle 强引用 RAII + 多所有者
	{
		const std::size_t before = GC::LiveCount();
		List* a = List::New();
		List* b = List::New();
		a->append(b);
		b->append(a);
		{
			GC::RootHandle h1(a);
			GC::RootHandle h2(a);
			Decref(a); // 仅剩互引用 + 两个 RootHandle 的强引用
			Decref(b);
			GC::Collect();
			check(GC::LiveCount() == before + 2, "RootHandle keeps cycle alive");
			h1.reset();
			GC::Collect();
			check(GC::LiveCount() == before + 2, "RootHandle second owner still alive");
		}
		GC::Collect();
		check(GC::LiveCount() == before, "RootHandle release allows cycle collection");
	}

	// 5b1) RootHandle 自重置不改变持有对象
	{
		const std::size_t before = GC::LiveCount();
		List* obj = List::New();
		{
			GC::RootHandle h(obj);
			Decref(obj); // 仅 RootHandle 持有
			Object* raw = h.get();
			h.reset(h.get());
			check(h.get() == raw, "RootHandle self reset keeps object");
			GC::Collect();
			check(GC::LiveCount() == before + 1, "self reset keeps object alive");
		}
		GC::Collect();
		check(GC::LiveCount() == before, "self reset object released on scope exit");
	}

	// 5b2) RootHandle 移动与异常作用域
	{
		const std::size_t before = GC::LiveCount();
		List* obj = List::New();
		{
			GC::RootHandle h1(obj);
			GC::RootHandle h2(std::move(h1));
			check(h1.get() == nullptr && h2.get() == obj,
			      "RootHandle move transfers ownership");
			Decref(obj); // 仅 RootHandle 持有
			GC::Collect();
			check(GC::LiveCount() == before + 1, "moved RootHandle keeps object alive");
		}
		GC::Collect();
		check(GC::LiveCount() == before, "moved RootHandle releases on scope exit");
		List* obj2 = List::New();
		try {
			GC::RootHandle h(obj2);
			Decref(obj2);
			throw ValueError("scope exit");
		} catch (const ValueError&) {
			// RootHandle 必须在异常展开时析构并释放 Root
		}
		GC::Collect();
		check(GC::LiveCount() == before, "RootHandle releases on exception");
	}

	// 5b3) GC 单线程重入保护：Collecting/Finalizing 期间再次 Collect 直接返回
	{
		check(GC::IsIdle(), "GC initially idle");
		GC::PhaseGuard outer(GC::Phase::Collecting);
		check(outer.entered() && !GC::IsIdle(), "PhaseGuard enters Collecting");
		GC::Collect(); // 重入：应直接返回，不改变状态
		check(!GC::IsIdle(), "reentrant Collect skipped");
	}
	check(GC::IsIdle(), "PhaseGuard restores idle state");

	// 5b4) Finalize 重入：GC Collecting 期间拒绝卸载并保持运行时可重试
	{
		GC::PhaseGuard phase(GC::Phase::Collecting);
		Finalize();
		check(!GC::IsIdle(), "reentrant Finalize skipped");
		Object* s = String::FromCString("still-alive");
		check(s != nullptr && s->is_type("String"), "runtime usable after rejected Finalize");
		if (s != nullptr) Decref(s);
	}
	check(GC::IsIdle(), "Finalize reentrancy leaves phase idle");

	// 5c) DEC-002：mpdecimal 异常路径（除零等）不崩溃/不泄漏结果
	{
		Object* a = New<Decimal>(static_cast<int64_t>(10));
		Object* zero = New<Decimal>(static_cast<int64_t>(0));
		Object* izero = Integer::FromLong(0);
		int caught = 0;
		for (int i = 0; i < 1000; ++i) {
			try {
				Object* r = static_cast<Decimal*>(a)->__division__(zero);
				if (r != nullptr) Decref(r);
			} catch (const Exception&) {
				++caught;
			}
			try {
				Object* r = static_cast<Decimal*>(a)->__division__(izero);
				if (r != nullptr) Decref(r);
			} catch (const Exception&) {
				++caught;
			}
		}
		check(caught == 2000, "Decimal division-by-zero exceptions handled");
		Decref(a);
		Decref(zero);
		// izero 是小整数池借用，不应 Decref。
	}

	// 6) GC-002：多轮 Finalize / Initialize 不遗留永久对象
	Finalize();
	const std::size_t live0 = GC::LiveCount();
	Initialize();
	Finalize();
	const std::size_t live1 = GC::LiveCount();
	Initialize();
	Finalize();
	const std::size_t live2 = GC::LiveCount();
	check(live1 == live0, "Finalize clears PERMANENT (round 1)");
	check(live2 == live1, "Finalize clears PERMANENT (round 2)");

	if (g_fail == 0) {
		std::cout << "GC SELFTEST PASS" << std::endl;
		return 0;
	}
	std::cerr << g_fail << " check(s) failed" << std::endl;
	return 1;
}
