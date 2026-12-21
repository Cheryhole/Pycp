#include "object/PycpFixedList.hpp"
#include "object/PycpClass.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpException.hpp"
#include "object/PycpIterator.hpp"
#include "object/PycpMagic.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpExtension.hpp"   // Extension::CompileArgs / Arg 规范框架
#include "abi/PycpABI.hpp"            // Compare / IsFalse（元素相等）

#include <sstream>
#include <vector>

namespace Pycp {

namespace {

// length 方法的原生实现：返回 Integer(元素个数)。
// 容器形态：接收者经 self 注入，实参已收集为 FixedList；个数由规范表校验。
Object* _fixedlist_length(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("length", {});
	spec.Bind(args, kwargs);
	FixedList* l = static_cast<FixedList*>(self);
	return Integer::FromLong(static_cast<long long>(l->size()));
}

// 元素相等（用 ABI Compare 的 EQ=2）。
bool _fixedlist_elem_eq(Object* a, Object* b) {
	Object* r = Compare(a, b, 2);
	bool eq = !IsFalse(r);
	Decref(r);
	return eq;
}

Object* _fixedlist_index(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"index", { Extension::Arg::Required("value") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	FixedList* l = static_cast<FixedList*>(self);
	for (std::size_t i = 0; i < l->size(); ++i) {
		if (_fixedlist_elem_eq(l->at(i), r["value"])) {
			return Integer::FromLong(static_cast<long long>(i));
		}
	}
	throw ValueError("index(): value not in FixedList.");
}

Object* _fixedlist_count(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"count", { Extension::Arg::Required("value") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	FixedList* l = static_cast<FixedList*>(self);
	long long c = 0;
	for (std::size_t i = 0; i < l->size(); ++i) {
		if (_fixedlist_elem_eq(l->at(i), r["value"])) ++c;
	}
	return Integer::FromLong(c);
}

// 成员判定（值语义）：遍历元素，以 == 语义比较。
// 供普通方法 contains 与魔术方法 __contains__ 共用。
bool _fixedlist_contains_value(const FixedList* l, Object* value) {
	for (std::size_t i = 0; i < l->size(); ++i) {
		if (_fixedlist_elem_eq(l->at(i), value)) return true;
	}
	return false;
}

Object* _fixedlist_contains(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"contains", { Extension::Arg::Required("value") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	FixedList* l = static_cast<FixedList*>(self);
	return _fixedlist_contains_value(l, r["value"]) ? Boolean::True()
	                                               : Boolean::False();
}

} // anonymous namespace

// FixedList 全部方法的方法表（公开方法 length + 全部魔术方法）。
// 不可变：不含 __set_item__ / __delete_item__。
const std::vector<MethodEntry>& FixedList_method_table() {
	static const std::vector<MethodEntry> table = {
		{"length",               _fixedlist_length},
		{"index",                _fixedlist_index},
		{"count",                _fixedlist_count},
		{"contains",             _fixedlist_contains},
		{"__iterator__",         nullptr},
		{"__boolean__",          nullptr},
		{"__addition__",         nullptr},
		{"__equal__",            nullptr},
		{"__not_equal__",        nullptr},
		{"__less_than__",        nullptr},
		{"__less_equal__",       nullptr},
		{"__greater_than__",     nullptr},
		{"__greater_equal__",    nullptr},
		{"__string__",           nullptr},
		{"__raw_string__",       nullptr},
		{"__hash__",             nullptr},
		{"__get_item__",         nullptr},
		{"__map__",              nullptr},
		{"__inspect__",          nullptr},
		{"__get_attribute__",    nullptr},
		{"__set_attribute__",    nullptr},
		{"__delete_attribute__", nullptr},
		{"__contains__",         nullptr},
	};
	return table;
}

// 通用方法分派入口（见 Object::__get_attribute__）。
MethodTableFn FixedList::method_table() const {
	return FixedList_method_table;
}

FixedList* FixedList::New(Object** items, std::size_t n) {
	std::vector<Object*> v;
	v.reserve(n);
	for (std::size_t i = 0; i < n; ++i) v.push_back(items[i]);
	return New(v);
}

FixedList* FixedList::New(const std::vector<Object*>& items) {
	return Pycp::New<FixedList>(items);
}

FixedList::FixedList(std::vector<Object*> items) : Object("FixedList") {
	set_type_info(PycpTypeId::FixedList,
	              PycpTypeFlag::SequenceSubclass | PycpTypeFlag::Iterable | PycpTypeFlag::Hashable);
	// 接管元素引用（不 Incref）：调用方须为每个元素转移一个 Owned 引用
	// （自有/Borrowed 对象需先 Incref；String::FromCString 等返回的 Owned 直接传入）。
	size_ = items.size();
	if (size_ > 0) {
		items_ = new Object*[size_];
		for (std::size_t i = 0; i < size_; ++i) {
			items_[i] = items[i];
		}
	}
}

FixedList::~FixedList() {
	if (length_fn_ != nullptr) Decref(length_fn_);
	length_fn_ = nullptr;
	if (items_ != nullptr) {
		for (std::size_t i = 0; i < size_; ++i) {
			if (items_[i] != nullptr) Decref(items_[i]);
		}
		delete[] items_;
		items_ = nullptr;
	}
	size_ = 0;
}

Object* FixedList::at(std::size_t idx) const {
	if (idx >= size_) {
		throw IndexError("FixedList index out of range.");
	}
	return items_[idx];
}

std::size_t FixedList::normalize_index(Object* key) const {
	if (key == nullptr || !IsIntegerExact(key)) {
		throw TypeError("FixedList indices must be integers.");
	}
	int64_t i = static_cast<Integer*>(key)->get_value();
	int64_t n = static_cast<int64_t>(size_);
	// 负索引归一化（对齐 Python：-1 为末元素）。
	if (i < 0) i += n;
	if (i < 0 || i >= n) {
		throw IndexError("FixedList index out of range.");
	}
	return static_cast<std::size_t>(i);
}

Object* FixedList::__get_item__(Object* key) {
	return items_[normalize_index(key)];
}

Object* FixedList::__boolean__() {
	// 非空为 True，空为 False。
	return size_ == 0 ? Boolean::False() : Boolean::True();
}

Object* FixedList::__contains__(Object* value) {
	// 成员测试（`value in fixedlist`）：遍历元素以 == 语义判定。
	return _fixedlist_contains_value(this, value) ? Boolean::True()
	                                             : Boolean::False();
}

Object* FixedList::__iterator__() {
	// 每次调用返回全新的独立迭代器实例。
	return Pycp::New<FixedListIterator>(this);
}

Object* FixedList::__addition__(Object* other) {
	// FixedList + FixedList：浅拷贝元素，返回新 FixedList。
	if (other == nullptr || !IsType(other, PycpTypeId::FixedList)) {
		throw TypeError("can only concatenate FixedList (not other) to FixedList.");
	}
	FixedList* rhs = static_cast<FixedList*>(other);
	std::vector<Object*> items;
	items.reserve(size_ + rhs->size_);
	for (std::size_t i = 0; i < size_; ++i) {
		Incref(items_[i]);   // 为结果转移一个引用
		items.push_back(items_[i]);
	}
	for (std::size_t i = 0; i < rhs->size_; ++i) {
		Incref(rhs->items_[i]);
		items.push_back(rhs->items_[i]);
	}
	return FixedList::New(items);
}

namespace {

// 逐元素字典序比较：首个不等元素决定方向，全部相等时长度决胜。
int _fixedlist_order(FixedList* a, FixedList* b) {
	const std::size_t n = a->size() < b->size() ? a->size() : b->size();
	for (std::size_t i = 0; i < n; ++i) {
		if (_fixedlist_elem_eq(a->at(i), b->at(i))) continue;
		Object* lt = Compare(a->at(i), b->at(i), 0);
		const bool less = !IsFalse(lt);
		Decref(lt);
		return less ? -1 : 1;
	}
	if (a->size() == b->size()) return 0;
	return a->size() < b->size() ? -1 : 1;
}

} // namespace

Object* FixedList::__equal__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::FixedList))
		return Boolean::False();
	FixedList* rhs = static_cast<FixedList*>(other);
	if (size() != rhs->size()) return Boolean::False();
	for (std::size_t i = 0; i < size(); ++i) {
		if (!_fixedlist_elem_eq(at(i), rhs->at(i))) return Boolean::False();
	}
	return Boolean::True();
}

Object* FixedList::__not_equal__(Object* other) {
	Object* eq = __equal__(other);
	const bool same = !IsFalse(eq);
	Decref(eq);
	return same ? Boolean::False() : Boolean::True();
}

Object* FixedList::__less_than__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::FixedList))
		throw TypeError("'<' not supported between FixedList and non-FixedList.");
	return _fixedlist_order(this, static_cast<FixedList*>(other)) < 0
		? Boolean::True() : Boolean::False();
}

Object* FixedList::__less_equal__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::FixedList))
		throw TypeError("'<=' not supported between FixedList and non-FixedList.");
	return _fixedlist_order(this, static_cast<FixedList*>(other)) <= 0
		? Boolean::True() : Boolean::False();
}

Object* FixedList::__greater_than__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::FixedList))
		throw TypeError("'>' not supported between FixedList and non-FixedList.");
	return _fixedlist_order(this, static_cast<FixedList*>(other)) > 0
		? Boolean::True() : Boolean::False();
}

Object* FixedList::__greater_equal__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::FixedList))
		throw TypeError("'>=' not supported between FixedList and non-FixedList.");
	return _fixedlist_order(this, static_cast<FixedList*>(other)) >= 0
		? Boolean::True() : Boolean::False();
}

Object* FixedList::__hash__() {
	// 元素哈希组合（对齐 Python tuple 语义的简化实现：FNV 风格混合）。
	// 任一元素不可哈希时其 __hash__ 抛 TypeError（对齐 Python）。
	uint64_t h = 1469598103934665603ULL;
	for (std::size_t i = 0; i < size_; ++i) {
		Object* hi = items_[i]->__hash__();
		int64_t v = static_cast<Integer*>(hi)->get_value();
		Decref(hi);
		h ^= static_cast<uint64_t>(v);
		h *= 1099511628211ULL;
	}
	return Integer::FromLong(static_cast<long long>(h));
}

Object* FixedList::__map__() {
	// 返回绑定本对象的成员字典视图（仅含动态 members_）。
	return Map::NewView(this);
}

Object* FixedList::__inspect__() {
	// 收集基类 members_ 名 + 方法表方法名 + 通用属性名，定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	for (const MethodEntry& e : FixedList_method_table()) collect_unique_name(names, e.name);
	for (const std::string& n : common_inspect_names()) collect_unique_name(names, n);
	return FixedList::New(names);
}

Object* FixedList::__string__() {
	// 元素经各自的 __raw_string__（repr）渲染：字符串元素带引号并转义，
	// 数值/None 等保持无引号形式。
	std::ostringstream oss;
	oss << "Fixed[";
	for (std::size_t i = 0; i < size_; ++i) {
		if (i > 0) oss << ", ";
		Object* o = items_[i];
		if (o != nullptr) {
			oss << AsRawString(o);
		} else {
			oss << "None";
		}
	}
	if (size_ == 1) oss << ",";
	oss << "]";
	return String::FromString(oss.str());
}

Object* FixedList::__raw_string__() {
	// tuple 的 repr 与 str 同形（对齐 Python）：嵌套在容器中时显示自身形状。
	return __string__();
}

Object* FixedList::__get_attribute__(const std::string& name) {
	// 0) 内建只读属性 __name__：返回类型名对应的 String。
	if (name == "__name__") {
		return get_name_attribute(this);
	}
	// 0.1) 只读 __class__：返回类型类对象（Owned）。
	if (name == "__class__") {
		Class* c = get_type_class();
		Incref(c);
		return c;
	}
	// 1) 成员字典。
	auto it = members_.find(name);
	if (it != members_.end() && it->second != nullptr) {
		Incref(it->second);
		return it->second;
	}
	// 2) 暴露方法（length）与支持的魔术方法（以 Owned 返回）。
	if (name == "length") {
		if (length_fn_ == nullptr) {
			length_fn_ = Pycp::New<Function>("length", _fixedlist_length);
		}
		Incref(length_fn_);
		return length_fn_;
	}
	// 2.1) 方法表分派：本类型的公开方法。
	if (Object* method = get_table_method_function(FixedList_method_table(), name)) {
		Incref(method);
		return method;
	}
	// 3) 魔术方法：回退到通用分派。
	if (Object* magic = get_magic_method_function(name)) {
		Incref(magic);
		return magic;
	}
	throw AttributeError("FixedList has no attribute '" + name + "'");
}

void FixedList::foreach_ref(const std::function<void(Object*)>& visit) {
	Object::foreach_ref(visit);
	if (length_fn_ != nullptr) visit(length_fn_);
	for (std::size_t i = 0; i < size_; ++i) {
		if (items_[i] != nullptr) visit(items_[i]);
	}
}

} // namespace Pycp
