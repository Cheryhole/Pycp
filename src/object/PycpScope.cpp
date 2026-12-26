#include "object/PycpScope.hpp"
#include "abi/PycpScope.hpp"

#include "object/PycpBoolean.hpp"
#include "object/PycpException.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpString.hpp"

namespace Pycp {

// 单一运行时 TLS 实体：所有 VM / AOT / 原生扩展经 PYCP_API 访问同一份栈。
namespace scopes {
PYCP_API std::vector<Frame>& Stack() {
	static thread_local std::vector<Frame> stack;
	return stack;
}
} // namespace scopes

namespace {

Object* require_key(Object* key, std::string& out) {
	if (key == nullptr || !IsString(key)) {
		throw TypeError("scope key must be a String.");
	}
	out = AsString(key);
	return key;
}

Object* _scope_keys(Object* self, FixedList*, Map*) {
	auto* s = static_cast<Scope*>(self);
	if (s == nullptr || !s->state() || !s->state()->valid) {
		throw RuntimeError("scope is no longer active.");
	}
	return s->state()->keys();
}

} // namespace

Scope::Scope(scopes::Ptr state) : Object("Scope"), state_(std::move(state)) {
	set_type_info(PycpTypeId::Unknown, PycpTypeFlag::None);
}

Scope* Scope::New(scopes::Ptr state) {
	return Pycp::New<Scope>(std::move(state));
}

Object* Scope::__get_item__(Object* key) {
	if (state_ == nullptr || !state_->valid) {
		throw RuntimeError("scope is no longer active.");
	}
	std::string name;
	require_key(key, name);
	Object* v = state_->get(name);
	if (v == nullptr) throw NameError("name '" + name + "' is not defined in scope.");
	return v; // Borrowed
}

Object* Scope::__set_item__(Object* key, Object* value) {
	if (state_ == nullptr || !state_->valid) {
		throw RuntimeError("scope is no longer active.");
	}
	std::string name;
	require_key(key, name);
	if (value == nullptr) throw TypeError("cannot assign null to scope value.");
	Incref(value); // State::set 接管一份引用
	state_->set(name, value);
	return None::instance;
}

Object* Scope::__contains__(Object* key) {
	if (state_ == nullptr || !state_->valid) {
		throw RuntimeError("scope is no longer active.");
	}
	std::string name;
	require_key(key, name);
	return state_->get(name) != nullptr ? Boolean::True() : Boolean::False();
}

FixedList* Scope::__inspect__() {
	std::vector<Object*> names;
	if (state_ != nullptr && state_->valid) {
		List* ks = state_->keys();
		for (std::size_t i = 0; i < ks->size(); ++i) {
			Object* k = ks->at(i);
			Incref(k); // FixedList::New 接管引用：先增持，避免 Decref(ks) 后悬垂
			names.push_back(k);
		}
		Decref(ks);
	}
	return FixedList::New(names);
}

Object* Scope::__string__() {
	const std::string text = std::string("<scope: ") + label() + ">";
	return String::FromString(text);
}

Object* Scope::__raw_string__() {
	return __string__();
}

MethodTableFn Scope::method_table() const {
	return Scope_method_table;
}

const std::vector<MethodEntry>& Scope_method_table() {
	static const std::vector<MethodEntry> table = {
		{"keys", _scope_keys},
		{"__get_item__", nullptr},
		{"__set_item__", nullptr},
		{"__contains__", nullptr},
		{"__string__", nullptr},
		{"__raw_string__", nullptr},
		{"__inspect__", nullptr},
	};
	return table;
}

} // namespace Pycp
