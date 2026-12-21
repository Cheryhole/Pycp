#include "object/PycpNone.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpString.hpp"
#include "object/PycpList.hpp"
#include "object/PycpMagic.hpp"
#include "object/PycpGC.hpp"

namespace Pycp {

None* None::instance = nullptr;

void None::Initialize(){
	None::instance = New<None>();
	// None 对象为常驻 root，永不参与回收
	None::instance->_set_gc_flags(None::instance->_gc_flags() | GCFlag::PERMANENT);
	GC::AddRoot(None::instance);
}

void None::Finalize(){
	if (None::instance != nullptr){
		GC::RemoveRoot(None::instance);
		None::instance->_set_gc_flags(None::instance->_gc_flags() & ~GCFlag::PERMANENT);
		Decref(None::instance);
		None::instance = nullptr;
	}
}

None::None() : Object("None"){
	set_type_info(PycpTypeId::None, PycpTypeFlag::Hashable);
	// New<String> 返回 Owned（refcount_=1），直接由成员持有；不可再 Incref，
	// 否则析构只 Decref 一次会泄漏一个 String（GC-002 生命周期回归）。
	none_str_ = New<String>("None");
}

None::~None(){
	// 析构由 Decref 统一驱动，子引用在此释放
	Decref(none_str_);
}

Object* None::__integer__(){
	// 防御：确保小整数池已初始化（避免初始化顺序问题导致野指针）
	if (Integer::instances[0] == nullptr){
		Integer::Initialize();
	}
	return Integer::instances[0];
}

Object* None::__string__(){
	return none_str_;
}

Object* None::__raw_string__(){
	// repr(None) == "None"：不带引号，且不同于基类默认的 <name at 0xADDR>。
	return String::FromCString("None");
}

Object* None::__boolean__(){
	// Python 语义：None 为假值。
	return Boolean::False();
}

Object* None::__hash__(){
	// 稳定常量（对齐"可哈希且各次运行一致"的契约）。
	return Integer::FromLong(0x4E6F6E65LL);
}

Object* None::__equal__(Object* other){
	// 单例身份比较：只有 None 自身与 None 相等。
	return other == this ? Boolean::True() : Boolean::False();
}

Object* None::__not_equal__(Object* other){
	return other == this ? Boolean::False() : Boolean::True();
}

Object* None::__inspect__() {
	// None 支持的魔术方法（含继承自 Object 的属性钩子/通用钩子）。
	std::vector<std::string> names = {
		"__string__", "__raw_string__", "__integer__", "__boolean__",
		"__hash__", "__equal__", "__not_equal__",
		"__get_attribute__", "__set_attribute__", "__delete_attribute__",
		"__inspect__", "__class__",
	};
	return build_name_list(names);
}

void None::foreach_ref(const std::function<void(Object*)>& visit){
	Object::foreach_ref(visit);
	if (none_str_ != nullptr) visit(none_str_);
}

} // namespace Pycp
