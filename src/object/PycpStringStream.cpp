#include "object/PycpStringStream.hpp"

#include "object/PycpString.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpMagic.hpp"      // CollectUniqueName / CommonInspectNames
#include "object/PycpExtension.hpp" // 参数规范框架

#include <string>

namespace Pycp {

namespace {

// =============================================================
// 普通方法（原生实现）
// =============================================================

// str()：取回当前全部内容（新 String，Owned）。
Object* _ss_str(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("str", {});
	spec.Bind(args, kwargs);
	StringStream* ss = static_cast<StringStream*>(self);
	return String::FromCString(ss->buffer().c_str());
}

// clear()：清空并返回自身（Borrowed），便于 `ss.clear().str()`。
Object* _ss_clear(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("clear", {});
	spec.Bind(args, kwargs);
	StringStream* ss = static_cast<StringStream*>(self);
	ss->clear();
	Incref(ss);
	return ss;
}

// length()：当前字节数（与 String::length 一致）。
Object* _ss_length(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("length", {});
	spec.Bind(args, kwargs);
	StringStream* ss = static_cast<StringStream*>(self);
	return Integer::FromLong(static_cast<long long>(ss->buffer().size()));
}

// empty()：当前是否为空的 Boolean。
Object* _ss_empty(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("empty", {});
	spec.Bind(args, kwargs);
	StringStream* ss = static_cast<StringStream*>(self);
	return ss->buffer().empty() ? Boolean::True() : Boolean::False();
}

} // anonymous namespace

// =============================================================
// StringStream
// =============================================================

StringStream::StringStream() : Object("StringStream") {
	set_type_info(PycpTypeId::StringStream, PycpTypeFlag::None);
}

StringStream::StringStream(const std::string& init) : Object("StringStream"), buf_(init) {
	set_type_info(PycpTypeId::StringStream, PycpTypeFlag::None);
}

StringStream::~StringStream() {
	// 纯 std::string 字段，无子引用需释放。
}

Object* StringStream::__left_shift__(Object* rhs) {
	if (rhs == nullptr) throw TypeError("Unsupported to left shift.");
	// 所有权安全模式（复刻 io.print 的「任意对象转文本」）：
	//   String::__string__() 返回 this（Borrowed，绝不能 Decref）；
	//   Integer 等返回新建 String（Owned，必须 Decref）。
	// 故以 `s != rhs` 判定是否持有新引用。
	Object* s = rhs->__string__();
	if (s == nullptr || !s->is_type("String")) {
		if (s != rhs) Decref(s);
		throw TypeError("StringStream <<: __string__ did not return a String.");
	}
	buf_.append(static_cast<String*>(s)->get_value());
	if (s != rhs) Decref(s);
	// 返回自身（Borrowed）：调用方 push 时已 Incref，此处再 Incref 一份供
	// 表达式结果持有，链式 `ss << a << b` 由此成立。
	Incref(this);
	return this;
}

MethodTableFn StringStream::method_table() const {
	return StringStream_method_table;
}

Object* StringStream::__string__() {
	// 返回**新建** String（Owned）——与 String::__string__() 返回 this 不同。
	return String::FromCString(buf_.c_str());
}

Object* StringStream::__raw_string__() {
	// 与 __string__ 同形：流内容无「repr 需加引号」的语义。
	return __string__();
}

Object* StringStream::__boolean__() {
	// 非空为 True（对齐空 String / List / Map 为假）。
	return buf_.empty() ? Boolean::False() : Boolean::True();
}

Object* StringStream::__equal__(Object* other) {
	return other == this ? Boolean::True() : Boolean::False();
}

Object* StringStream::__not_equal__(Object* other) {
	return other == this ? Boolean::False() : Boolean::True();
}

Object* StringStream::__hash__() {
	return Integer::FromLong(
	    static_cast<long long>(reinterpret_cast<uintptr_t>(this)));
}

Object* StringStream::__inspect__() {
	// 定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) CollectUniqueName(names, kv.first);
	for (const MethodEntry& e : StringStream_method_table()) CollectUniqueName(names, e.name);
	for (const std::string& n : CommonInspectNames()) CollectUniqueName(names, n);
	return FixedList::New(names);
}

// =============================================================
// 方法表
// =============================================================

const std::vector<MethodEntry>& StringStream_method_table() {
	static const std::vector<MethodEntry> table = {
		{"str",                   _ss_str},
		{"clear",                 _ss_clear},
		{"length",                _ss_length},
		{"empty",                 _ss_empty},
		{"__left_shift__",        nullptr},
		{"__string__",            nullptr},
		{"__raw_string__",        nullptr},
		{"__boolean__",           nullptr},
		{"__equal__",             nullptr},
		{"__not_equal__",         nullptr},
		{"__hash__",              nullptr},
		{"__inspect__",           nullptr},
		{"__get_attribute__",     nullptr},
		{"__set_attribute__",     nullptr},
		{"__delete_attribute__",  nullptr},
	};
	return table;
}

} // namespace Pycp
