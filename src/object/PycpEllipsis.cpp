#include "object/PycpEllipsis.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpMagic.hpp"

namespace Pycp {

Ellipsis* Ellipsis::instance = nullptr;

void Ellipsis::Initialize() {
	if (instance != nullptr) return;
	instance = New<Ellipsis>();
	instance->_set_gc_flags(instance->_gc_flags() | GCFlag::PERMANENT);
	GC::AddRoot(instance);
}

void Ellipsis::Finalize() {
	if (instance == nullptr) return;
	GC::RemoveRoot(instance);
	instance->_set_gc_flags(instance->_gc_flags() & ~GCFlag::PERMANENT);
	Decref(instance);
	instance = nullptr;
}

Ellipsis::Ellipsis() : Object("Ellipsis") {
	set_type_info(PycpTypeId::Ellipsis, PycpTypeFlag::Hashable);
	// New<String> 返回 Owned（refcount_=1），直接由成员持有（见 None::None 注释）。
	text_ = New<String>("Ellipsis");
}

Ellipsis::~Ellipsis() {
	Decref(text_);
}

Object* Ellipsis::__string__() {
	return text_;
}

Object* Ellipsis::__raw_string__() {
	return String::FromCString("Ellipsis");
}

Object* Ellipsis::__boolean__() {
	return Boolean::True();
}

Object* Ellipsis::__hash__() {
	return Integer::FromLong(0x454C4C4950534953LL);
}

Object* Ellipsis::__equal__(Object* other) {
	return other == this ? Boolean::True() : Boolean::False();
}

Object* Ellipsis::__not_equal__(Object* other) {
	return other == this ? Boolean::False() : Boolean::True();
}

Object* Ellipsis::__inspect__() {
	std::vector<std::string> names = {
		"__string__", "__raw_string__", "__boolean__", "__hash__",
		"__equal__", "__not_equal__", "__get_attribute__",
		"__set_attribute__", "__delete_attribute__", "__inspect__", "__class__",
	};
	return build_name_list(names);
}

void Ellipsis::foreach_ref(const std::function<void(Object*)>& visit) {
	Object::foreach_ref(visit);
	if (text_ != nullptr) visit(text_);
}

} // namespace Pycp
