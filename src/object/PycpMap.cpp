#include "object/PycpMap.hpp"
#include "object/PycpClass.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpNone.hpp"
#include "object/PycpFunction.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpException.hpp"
#include "object/PycpMagic.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpExtension.hpp"   // Extension::CompileArgs / Arg 规范框架
#include "abi/PycpABI.hpp"            // Compare / IsFalse（值相等）

#include <sstream>

namespace Pycp {

namespace {

// Owned 快照守卫：entries_owned() 返回的每个 key/value 都是独立强引用。
struct OwnedSnapshotGuard {
	std::vector<std::pair<Object*, Object*>>& snapshot;
	bool armed = true;
	explicit OwnedSnapshotGuard(std::vector<std::pair<Object*, Object*>>& s) : snapshot(s) {}
	~OwnedSnapshotGuard() {
		if (!armed) return;
		for (const auto& kv : snapshot) {
			if (kv.first != nullptr) Decref(kv.first);
			if (kv.second != nullptr) Decref(kv.second);
		}
	}
	void disarm() { armed = false; }
};

// length 方法的原生实现：返回 Integer(键值对个数)。
// 容器形态：接收者经 self 传入，实参已收集为 FixedList；个数由规范表校验。
Object* _map_length(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("length", {});
	spec.Bind(args, kwargs);
	Map* m = static_cast<Map*>(self);
	return Integer::FromLong(static_cast<long long>(m->size()));
}

// keys 方法的原生实现：返回含全部键的 FixedList（视图模式返回成员名）。
Object* _map_keys(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("keys", {});
	spec.Bind(args, kwargs);
	Map* m = static_cast<Map*>(self);
	return m->keys();
}

Object* _map_values(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("values", {});
	spec.Bind(args, kwargs);
	Map* m = static_cast<Map*>(self);
	OwnedObject out(Pycp::New<List>());
	std::vector<std::pair<Object*, Object*>> snapshot = m->entries_owned();
	OwnedSnapshotGuard guard(snapshot);
	for (const auto& kv : snapshot) {
		if (kv.second != nullptr) static_cast<List*>(out.get())->append(kv.second); // List::append 增持
	}
	return out.release();
}

Object* _map_items(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("items", {});
	spec.Bind(args, kwargs);
	Map* m = static_cast<Map*>(self);
	OwnedObject out(Pycp::New<List>());
	std::vector<std::pair<Object*, Object*>> snapshot = m->entries_owned();
	OwnedSnapshotGuard guard(snapshot);
	for (const auto& kv : snapshot) {
		std::vector<Object*> pair;
		pair.reserve(2);
		if (kv.first != nullptr) { Incref(kv.first); pair.push_back(kv.first); }
		if (kv.second != nullptr) { Incref(kv.second); pair.push_back(kv.second); }
		OwnedObject fixed(FixedList::New(pair)); // 接管元素引用
		static_cast<List*>(out.get())->append(fixed.get());
	}
	return out.release();
}

Object* _map_get(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"get", { Extension::Arg::Required("key"),
		         Extension::Arg::Optional("default") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Map* m = static_cast<Map*>(self);
	bool found = false;
	Object* v = m->lookup_owned(r["key"], &found);
	if (found && v != nullptr) {
		return v; // Owned
	}
	Object* d = r["default"];
	if (d == nullptr) return None::instance;
	Incref(d);
	return d;
}

Object* _map_has(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"has", { Extension::Arg::Required("key") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	bool found = false;
	OwnedObject value(static_cast<Map*>(self)->lookup_owned(r["key"], &found));
	return found ? Boolean::True() : Boolean::False();
}

Object* _map_remove(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"remove", { Extension::Arg::Required("key") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* v = static_cast<Map*>(self)->remove_item(r["key"]);  // Owned 或 nullptr
	if (v == nullptr) throw KeyError("remove(): key not found.");
	return v;
}

Object* _map_update(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs(
		"update", { Extension::Arg::Required("other") });
	Extension::ArgResult r = spec.Bind(args, kwargs);
	Object* o = r["other"];
	if (o == nullptr || !o->is_type("Map")) {
		throw TypeError("update(): 'other' must be a Map.");
	}
	Map* m = static_cast<Map*>(self);
	std::vector<std::pair<Object*, Object*>> snapshot = static_cast<Map*>(o)->entries_owned();
	OwnedSnapshotGuard guard(snapshot);
	for (const auto& kv : snapshot) {
		m->put_item(kv.first, kv.second);
	}
	return None::instance;
}

Object* _map_clear(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("clear", {});
	spec.Bind(args, kwargs);
	static_cast<Map*>(self)->clear_items();
	return None::instance;
}

Object* _map_copy(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("copy", {});
	spec.Bind(args, kwargs);
	return static_cast<Map*>(self)->copy_shallow();   // Owned
}

} // anonymous namespace

// Map 全部方法的方法表（公开方法 length/keys + 全部魔术方法）。
// 公开方法指向本文件 anonymous namespace 内的实现；魔术方法 native 为
// nullptr，注册时经 get_magic_method_function 统一分派。
const std::vector<MethodEntry>& Map_method_table() {
	static const std::vector<MethodEntry> table = {
		{"length",               _map_length},
		{"keys",                 _map_keys},
		{"values",               _map_values},
		{"items",                _map_items},
		{"get",                  _map_get},
		{"has",                  _map_has},
		{"remove",               _map_remove},
		{"update",               _map_update},
		{"clear",                _map_clear},
		{"copy",                 _map_copy},
		{"__map__",              nullptr},
		{"__boolean__",          nullptr},
		{"__string__",           nullptr},
		{"__raw_string__",       nullptr},
		{"__get_item__",         nullptr},
		{"__set_item__",         nullptr},
		{"__delete_item__",      nullptr},
		{"__contains__",         nullptr},
		{"__equal__",            nullptr},
		{"__not_equal__",        nullptr},
		{"__get_attribute__",    nullptr},
		{"__set_attribute__",    nullptr},
		{"__delete_attribute__", nullptr},
		{"__inspect__",          nullptr},
	};
	return table;
}

// 通用方法分派入口（见 Object::__get_attribute__）。
MethodTableFn Map::method_table() const {
	return Map_method_table;
}

// —— 方法表实现所需的访问器/操作 ——

void Map::clear_view_cache() const {
	if (is_view_ && owner_ != nullptr) {
		if (Map* owner_map = dynamic_cast<Map*>(owner_)) {
			owner_map->clear_view_cache();
			return;
		}
	}
	for (Object* cached : view_cache_) {
		if (cached != nullptr) Decref(cached);
	}
	view_cache_.clear();
}

std::vector<std::pair<Object*, Object*>> Map::entries() const {
	std::vector<std::pair<Object*, Object*>> out;
	if (is_view_ && owner_ != nullptr) {
		// 嵌套视图：owner 本身也是 Map 视图时直接转发其 entries()。
		if (Map* om = dynamic_cast<Map*>(owner_)) return om->entries();
		// 释放上一次调用缓存，重新按 owner 成员解析（含方法名 -> 绑定方法）。
		clear_view_cache();
		const auto pairs = owner_->member_pairs();
		out.reserve(pairs.size());
		for (const auto& kv : pairs) {
			Object* k = String::FromString(kv.first); // Owned
			Object* v = kv.second;
			if (v == nullptr) {
				// 方法名项：经 GetAttr 取真实对象（Owned）。
				try {
					v = GetAttr(owner_, kv.first);
				} catch (const Exception&) {
					v = nullptr;
				}
				if (v == nullptr) {
					Decref(k);
					continue;
				}
				view_cache_.push_back(v);
			} else {
				Incref(v);
				view_cache_.push_back(v);
			}
			view_cache_.push_back(k);
			out.emplace_back(k, v);
		}
		return out;
	}
	out.reserve(items_.size());
	for (const auto& kv : items_) out.emplace_back(kv.first, kv.second);
	return out;
}

Object* Map::lookup(Object* key, bool* found) const {
	if (is_view_ && owner_ != nullptr) {
		if (Map* om = dynamic_cast<Map*>(owner_)) return om->lookup(key, found);
		if (found != nullptr) *found = false;
		if (key == nullptr || !key->is_type("String")) return nullptr;
		const std::string name = AsString(key);
		clear_view_cache();
		// 直接走统一 Owned 属性读取，避免每次 lookup 都重建 member_pairs()；
		// 结果缓存到 view_cache_ 并以 Borrowed 返回（与普通 Map 一致）。
		Object* v = nullptr;
		try {
			v = GetAttr(owner_, name);
		} catch (const Exception&) {
			v = nullptr;
		}
		if (v == nullptr) return nullptr;
		view_cache_.push_back(v);
		if (found != nullptr) *found = true;
		return v;
	}
	auto it = items_.find(key);
	if (it == items_.end()) {
		if (found != nullptr) *found = false;
		return nullptr;
	}
	if (found != nullptr) *found = true;
	return it->second;
}

std::vector<std::pair<Object*, Object*>> Map::entries_owned() const {
	if (is_view_ && owner_ != nullptr) {
		if (Map* owner_map = dynamic_cast<Map*>(owner_)) {
			return owner_map->entries_owned();
		}
	}
	std::vector<std::pair<Object*, Object*>> snapshot = entries();
	for (auto& kv : snapshot) {
		if (kv.first != nullptr) Incref(kv.first);
		if (kv.second != nullptr) Incref(kv.second);
	}
	return snapshot;
}

Object* Map::lookup_owned(Object* key, bool* found) const {
	if (is_view_ && owner_ != nullptr) {
		if (Map* owner_map = dynamic_cast<Map*>(owner_)) {
			return owner_map->lookup_owned(key, found);
		}
	}
	Object* value = lookup(key, found);
	if (value != nullptr) Incref(value); // 脱离 view_cache_ 的独立强引用
	return value;
}

// 将视图键转换为字符串属性名（仅支持 String 键）。
static std::string _view_key_name(Object* key) {
	if (key == nullptr) {
		throw TypeError("map view key must be a String.");
	}
	if (key->is_type("String")) {
		return AsString(key);
	}
	throw TypeError("map view only supports String keys.");
}

Object* Map::remove_item(Object* key) {
	if (is_view_ && owner_ != nullptr) {
		if (Map* om = dynamic_cast<Map*>(owner_)) return om->remove_item(key);
		const std::string name = _view_key_name(key);
		// 方法成员只读展示：删除直接报明确错误，避免先生成 BoundMethod 再泄漏。
		bool found_data = false;
		bool found_method = false;
		for (const auto& kv : owner_->member_pairs()) {
			if (kv.first != name) continue;
			if (kv.second == nullptr) { found_method = true; } else { found_data = true; }
			break;
		}
		if (found_method) {
			throw AttributeError("cannot delete method '" + name + "' from map view.");
		}
		if (!found_data) return nullptr;
		// 先通过统一 Owned 接口取得强引用，再删除 owner 字段；即使删除抛异常，
		// OwnedObject 也会自动释放临时引用。
		OwnedObject v(GetAttr(owner_, name));
		if (v.get() == nullptr) return nullptr;
		owner_->__delete_attribute__(name);
		clear_view_cache(); // v 持有独立强引用，可安全清理缓存
		return v.release();
	}
	auto it = items_.find(key);
	if (it == items_.end()) return nullptr;
	Object* k = it->first;
	Object* v = it->second;
	items_.erase(it);
	if (k != nullptr) Decref(k);   // 键引用丢弃；值引用转移给调用方
	return v;
}

void Map::clear_items() {
	if (is_view_ && owner_ != nullptr) {
		if (Map* om = dynamic_cast<Map*>(owner_)) { om->clear_items(); return; }
		// 只清空可写数据属性；方法成员保持只读，不尝试删除。
		std::vector<std::string> names;
		for (const auto& kv : owner_->member_pairs()) {
			if (kv.second != nullptr) names.push_back(kv.first);
		}
		for (const std::string& name : names) {
			owner_->__delete_attribute__(name);
		}
		clear_view_cache();
		return;
	}
	for (auto& kv : items_) {
		if (kv.first != nullptr) Decref(kv.first);
		if (kv.second != nullptr) Decref(kv.second);
	}
	items_.clear();
}

void Map::put_item(Object* key, Object* value) {
	if (key == nullptr || value == nullptr) {
		throw TypeError("cannot use null key/value in Map.");
	}
	if (is_view_ && owner_ != nullptr) {
		if (Map* om = dynamic_cast<Map*>(owner_)) { om->put_item(key, value); return; }
		owner_->__set_attribute__(_view_key_name(key), value);
		clear_view_cache();
		return;
	}
	auto it = items_.find(key);
	if (it == items_.end()) {
		Incref(key);
		Incref(value);
		items_[key] = value;
	} else {
		Incref(value);
		if (it->second != nullptr) Decref(it->second);
		it->second = value;
	}
}

Map* Map::New() {
	return Pycp::New<Map>();
}

Map* Map::NewView(Object* owner) {
	Map* m = Pycp::New<Map>();
	m->owner_ = owner;
	m->is_view_ = true;
	if (owner != nullptr) Incref(owner);
	return m;
}

Map::Map() : Object("Map") {
	set_type_info(PycpTypeId::Map, PycpTypeFlag::MappingSubclass | PycpTypeFlag::Mutable);
}

Map::~Map() {
	for (Object* o : view_cache_) {
		if (o != nullptr) Decref(o);
	}
	view_cache_.clear();
	if (length_fn_ != nullptr) Decref(length_fn_);
	length_fn_ = nullptr;
	if (keys_fn_ != nullptr) Decref(keys_fn_);
	keys_fn_ = nullptr;
	for (auto& kv : items_) {
		if (kv.first != nullptr) Decref(kv.first);
		if (kv.second != nullptr) Decref(kv.second);
	}
	items_.clear();
	if (owner_ != nullptr) Decref(owner_);
	owner_ = nullptr;
}

Object* Map::__set_item__(Object* key, Object* value) {
	if (value == nullptr) {
		throw TypeError("cannot assign null to map value.");
	}
	if (is_view_) {
		if (Map* om = dynamic_cast<Map*>(owner_)) return om->__set_item__(key, value);
		// 视图写：转发到 owner 的属性系统（实时同步）。
		owner_->__set_attribute__(_view_key_name(key), value);
		clear_view_cache();
		return None::instance;
	}
	if (key == nullptr) {
		throw TypeError("cannot use null as map key.");
	}
	// 可哈希性由 MapKeyHash（调用 __hash__）隐式校验。
	auto it = items_.find(key);
	if (it != items_.end()) {
		// 键已存在：替换旧值，持有新值引用。
		if (it->second != nullptr) Decref(it->second);
		it->second = value;
		Incref(value);
	} else {
		// 新键：同时持有键与值的引用。
		Incref(key);
		Incref(value);
		items_.emplace(key, value);
	}
	return None::instance;
}

Object* Map::__get_item__(Object* key) {
	// 契约：返回 Owned；调用方负责 Decref()。
	bool found = false;
	Object* value = lookup_owned(key, &found);
	if (!found || value == nullptr) throw KeyError("Map key not found.");
	return value;
}

Object* Map::__delete_item__(Object* key) {
	if (is_view_) {
		if (Map* om = dynamic_cast<Map*>(owner_)) return om->__delete_item__(key);
		Object* removed = remove_item(key);
		if (removed == nullptr) throw KeyError("Map key not found.");
		Decref(removed);
		return None::instance;
	}
	if (key == nullptr) {
		throw TypeError("cannot use null as map key.");
	}
	auto it = items_.find(key);
	if (it == items_.end()) {
		throw KeyError("Map key not found.");
	}
	if (it->first != nullptr) Decref(it->first);
	if (it->second != nullptr) Decref(it->second);
	items_.erase(it);
	return None::instance;
}

Object* Map::__map__() {
	// 返回成员视图（含属性与方法名），对齐 Object/Instance 的语义。
	return Map::NewView(this);
}

FixedList* Map::keys() const {
	// 返回不可变键快照（FixedList）：普通模式为 items_ 全部键，
	// 视图模式为 owner 的成员名（与 member_pairs() 同源、同序）。
	// 元素引用转移给结果（自有键先 Incref；FromCString 返回的 Owned 直接传入）。
	std::vector<Object*> keys;
	if (is_view_ && owner_ != nullptr) {
		if (Map* om = dynamic_cast<Map*>(owner_)) return om->keys();
		for (const auto& kv : owner_->member_pairs()) {
			keys.push_back(String::FromString(kv.first));
		}
	} else {
		for (const auto& kv : items_) {
			if (kv.first != nullptr) {
				Incref(kv.first);
				keys.push_back(kv.first);
			}
		}
	}
	return FixedList::New(keys);
}

Map* Map::copy_shallow() const {
	Map* out = Map::New();
	if (is_view_ && owner_ != nullptr) {
		// 视图材料化：按 owner 成员逐个写入独立 Map，此后不再与 owner 同步。
		for (const auto& kv : owner_->member_pairs()) {
			OwnedObject k(String::FromString(kv.first)); // Owned
			OwnedObject v(GetAttr(owner_, kv.first));     // 统一 Owned
			if (v.get() == nullptr) continue;
			Object* r = out->__set_item__(k.get(), v.get());
			if (r != nullptr) Decref(r); // __set_item__ 返回 Owned None
		}
	} else {
		for (const auto& kv : items_) {
			if (kv.first == nullptr || kv.second == nullptr) continue;
			Object* r = out->__set_item__(kv.first, kv.second);
			if (r != nullptr) Decref(r);
		}
	}
	return out;
}

std::size_t Map::size() const {
	if (is_view_) {
		if (owner_ == nullptr) return 0;
		// 合并 owner 数据成员（Instance 合并 fields_+动态成员，其他仅 members_）。
		return owner_->member_pairs().size();
	}
	return items_.size();
}

Object* Map::__boolean__() {
	// 非空映射为 True，空映射为 False（视图含成员即非空）。
	return size() == 0 ? Boolean::False() : Boolean::True();
}

Object* Map::__contains__(Object* key) {
	if (is_view_) {
		// 视图按属性名（String 键）判定。
		if (key == nullptr || !key->is_type("String")) return Boolean::False();
		const std::string nm = AsString(key);
		for (const auto& kv : owner_->member_pairs()) {
			if (kv.first == nm) return Boolean::True();
		}
		return Boolean::False();
	}
	if (key == nullptr) return Boolean::False();
	bool found = false;
	OwnedObject value(lookup_owned(key, &found));
	return found ? Boolean::True() : Boolean::False();
}

namespace {

// 值相等（经 ABI Compare，支持数值跨类型提升与容器递归）。
bool _map_value_eq(Object* a, Object* b) {
	Object* r = Compare(a, b, 2);
	const bool eq = !IsFalse(r);
	Decref(r);
	return eq;
}

} // namespace

Object* Map::__equal__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::Map))
		return Boolean::False();
	Map* rhs = static_cast<Map*>(other);
	if (size() != rhs->size()) return Boolean::False();
	std::vector<std::pair<Object*, Object*>> snapshot = entries_owned();
	OwnedSnapshotGuard guard(snapshot);
	for (const auto& kv : snapshot) {
		bool found = false;
		OwnedObject v(rhs->lookup_owned(kv.first, &found));
		if (!found) return Boolean::False();
		// 视图中的方法项每次解析都会产生新的绑定方法对象（不同实例/不同次
		// 调用不满足身份相等），故视图比较时跳过可调用方法项，只比较数据成员。
		if ((is_view_ || rhs->is_view_) && kv.second != nullptr &&
		    dynamic_cast<Function*>(kv.second) != nullptr) {
			continue;
		}
		if (!_map_value_eq(kv.second, v.get())) return Boolean::False();
	}
	return Boolean::True();
}

Object* Map::__not_equal__(Object* other) {
	Object* eq = __equal__(other);
	const bool same = !IsFalse(eq);
	Decref(eq);
	return same ? Boolean::False() : Boolean::True();
}

Object* Map::__string__() {
	// "{k: v, ...}"：键与值均经各自的 __raw_string__（repr）渲染，字符串
	// 键/值带引号并转义，形如 {'a': 1}（对齐 Python 的 dict repr）。
	std::ostringstream oss;
	oss << "{";
	bool first = true;
	if (is_view_ && owner_ != nullptr) {
		// 合并 owner 数据成员（含动态属性，实时同步）。
		// 不调用 __get_attribute__（避免返回 Borrowed 方法），也不 Decref
		// 值（值由 owner 持有，此处仅只读字符串化）。
		for (const auto& kv : owner_->member_pairs()) {
			const std::string& name = kv.first;
			Object* v = kv.second;
			if (!first) oss << ", ";
			first = false;
			// 成员名是 C++ 字符串，直接按 repr 规则加引号并转义。
			oss << EscapeForRepr(name) << ": ";
			// 方法项（value == nullptr）：经统一 Owned 的 GetAttr 取真实对象，
			// 由 OwnedObject 负责释放；数据项直接借用 owner 持有的值。
			if (v == nullptr) {
				OwnedObject dyn(GetAttr(owner_, name));
				if (dyn.get() != nullptr) {
					oss << AsRawString(dyn.get());
				} else {
					oss << "None";
				}
			} else {
				oss << AsRawString(v);
			}
		}
	} else {
		for (auto& kv : items_) {
			if (!first) oss << ", ";
			first = false;
			Object* k = kv.first;
			Object* v = kv.second;
			oss << (k != nullptr ? AsRawString(k) : std::string("None"));
			oss << ": ";
			oss << (v != nullptr ? AsRawString(v) : std::string("None"));
		}
	}
	oss << "}";
	return String::FromString(oss.str());
}

Object* Map::__raw_string__() {
	// dict 的 repr 与 str 同形（对齐 Python）：嵌套在容器中时显示自身形状。
	return __string__();
}

Object* Map::__get_attribute__(const std::string& name) {
	// 0) 内建只读属性 __name__：返回类型名（type_name()）对应的 String。
	if (name == "__name__") {
		return get_name_attribute(this);
	}
	// 0.1) 只读 __class__：返回类型类对象（Owned）。
	if (name == "__class__") {
		Class* c = get_type_class();
		Incref(c);
		return c;
	}
	// 1) 先从成员字典中查找（支持动态 set attribute）。
	auto it = members_.find(name);
	if (it != members_.end() && it->second != nullptr) {
		Incref(it->second);
		return it->second;
	}
	// 2) 暴露方法（length / keys）与支持的魔术方法（__set_item__ 等）。
	// 方法与魔术方法以 Owned 返回；GetAttr 负责包装成 BoundMethod。
	if (name == "length") {
		if (length_fn_ == nullptr) {
			length_fn_ = Pycp::New<Function>("length", _map_length);
		}
		Incref(length_fn_);
		return length_fn_;
	}
	if (name == "keys") {
		if (keys_fn_ == nullptr) {
			keys_fn_ = Pycp::New<Function>("keys", _map_keys);
		}
		Incref(keys_fn_);
		return keys_fn_;
	}
	// 2.1) 方法表分派：本类型的公开方法。
	if (Object* method = get_table_method_function(Map_method_table(), name)) {
		Incref(method);
		return method;
	}
	// 3) 魔术方法：回退到通用分派（可调用 C++ 虚方法）。
	if (Object* magic = get_magic_method_function(name)) {
		Incref(magic);
		return magic;
	}
	throw AttributeError("map has no attribute '" + name + "'");
}

Object* Map::__inspect__() {
	// 收集基类 members_ 名 + 方法表方法名 + 通用属性名，定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	for (const MethodEntry& e : Map_method_table()) collect_unique_name(names, e.name);
	for (const std::string& n : common_inspect_names()) collect_unique_name(names, n);
	return FixedList::New(names);
}

void Map::foreach_ref(const std::function<void(Object*)>& visit) {
	Object::foreach_ref(visit);
	if (length_fn_ != nullptr) visit(length_fn_);
	if (keys_fn_ != nullptr) visit(keys_fn_);
	if (is_view_ && owner_ != nullptr) visit(owner_);
	for (auto& kv : items_) {
		if (kv.first != nullptr) visit(kv.first);
		if (kv.second != nullptr) visit(kv.second);
	}
	// entries()/lookup() 解析出的 Owned 值缓存（含键与值）。
	for (Object* o : view_cache_) {
		if (o != nullptr) visit(o);
	}
}

} // namespace Pycp
