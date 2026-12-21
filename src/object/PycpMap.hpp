#ifndef PYCP_MAP_HPP
#define PYCP_MAP_HPP

// =============================================================
// Pycp Map 对象（Map）
//
// 对应 Python 的 dict 对象，行为尽可能对齐 Python dict：
//   - Pycp.Map() 构造空映射
//   - Pycp.Map(other) 转换（对齐 Python dict(x)）：
//       * other 为 Map（含 __map__ 视图）-> 独立浅拷贝/材料化
//       * other 提供 keys() 与 __get_item__(k) -> 按键取值构造
//         （自定义类同样适用）
//       * other 为二元组 List（[[k, v], ...]）-> 逐对构造
//       * 其余类型 -> TypeError
//   - keys() 返回含全部键的 List（视图模式返回成员名）
//   - 下标设置 self[key] = value（__set_item__）
//   - 下标获取 self[key]（__get_item__）；键不存在抛 KeyError
//   - length() 方法获取键值对个数
//   - Map 本身不可哈希（未 override __hash__，继承 Object 默认抛
//     "unhashable type: Map"），故 Map 不能作为另一 Map 的键
//   - 字符串表示 "{k: v, ...}"（键与值经各自的 __raw_string__ 渲染，
//     字符串键/值带引号并转义，形如 {'a': 1}）
//
// 存储：以 Object* 为键的原生哈希表 std::unordered_map<Object*, Object*,
// MapKeyHash, MapKeyEqual>。键/值对象由 Map 持有引用（插入 Incref，
// 替换/删除/析构 Decref）。支持任意可哈希对象做键（依赖键对象的 __hash__
// / __equal__ 虚方法，如 Integer/String），对齐 Python dict 的哈希语义。
// =============================================================

#include "object/PycpObject.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpList.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpMethodTable.hpp"   // MethodEntry / MethodTableFn / PycpCFunction
#include "object/PycpNumeric.hpp"

#include <functional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Pycp {

class Function;

// 键哈希：调用键对象的 __hash__() 取 Integer 值。
struct MapKeyHash {
	std::size_t operator()(Object* k) const {
		Object* h = k->__hash__();
		int64_t v = static_cast<Integer*>(h)->get_value();
		Decref(h);   // __hash__ 返回 Owned Integer，用完释放
		return static_cast<std::size_t>(v);
	}
};

// 键相等：数值族（Boolean/Integer/Float/Decimal）跨类型按数值相等（MAP-002，
// 与 1 == True == 1.0 == Decimal("1") 的语义及统一哈希契约一致）；其余类型
// 类型名不同直接判不等（1 == "x" -> False 且不抛异常），同类型调用 __equal__。
struct MapKeyEqual {
	bool operator()(Object* a, Object* b) const {
		if (a == nullptr || b == nullptr) return a == b;
		if (is_numeric_object(a) && is_numeric_object(b)) return numeric_equal(a, b);
		if (a->type_name() != b->type_name()) return false;
		return object_equal(a, b);
	}
};

class Map : public Object {
private:
	// 键值对表：Map 持有键与值的引用。
	std::unordered_map<Object*, Object*, MapKeyHash, MapKeyEqual> items_;
	// length / keys 方法对象（懒创建，析构 Decref）。
	Function* length_fn_ = nullptr;
	Function* keys_fn_ = nullptr;

	// 视图模式：当 is_view_ 为真，本 Map 为某对象 owner_ 的成员字典视图
	// （类似 Python 的 __dict__）。读写/删除操作转发到 owner_ 的属性系统
	// （__get_attribute__ / __set_attribute__ / __delete_attribute__），
	// 遍历/length/字符串化合并 owner_ 的 fields_（仅 Instance）+ members_。
	Object* owner_ = nullptr;
	bool is_view_ = false;
	// 视图读取缓存：entries()/lookup() 解析成员（可能返回 Owned 属性/绑定方法）
	// 时暂存的 Owned 引用，供返回的 Borrowed 指针在本次调用期间有效。
	mutable std::vector<Object*> view_cache_;

	// 释放并清空视图缓存。所有会改变视图映射关系的操作在完成自身工作后
	// 必须调用；清理前不得继续使用缓存中的 Borrowed 指针。
	void clear_view_cache() const;

public:
	Map();
	~Map() override;

	// 静态工厂：创建空 Map（返回 Owned，refcount_=1）。
	static Map* New();

	// 静态工厂：创建绑定 owner 的成员字典视图（owner 被引用，返回 Owned）。
	static Map* NewView(Object* owner);

	// 元素个数（视图模式返回 owner 合并成员数）。
	std::size_t size() const;

	// 键列表（返回 Owned FixedList，refcount_=1；不可变快照）：
	//   - 普通 Map：items_ 的全部键（顺序为哈希表序）
	//   - 视图模式：owner_ 的成员名（String），顺序与 member_pairs() 一致
	FixedList* keys() const;

	// 浅拷贝（返回 Owned Map，refcount_=1）：
	//   - 普通 Map：复制 items_ 的键值对（键/值各自 Incref）
	//   - 视图模式：按 owner_ 的成员材料化为独立 Map（不再同步 owner）
	Map* copy_shallow() const;

	// —— 供方法表实现使用的访问器/操作（针对普通 Map；视图模式 items_ 为空）——
	// 键值对只读视图（Borrowed 键/值指针）。
	// 契约：下一次 entries()/lookup()、任意缓存失效操作或 view 析构后，
	// 返回的指针全部失效；需要跨调用保存时必须改用 entries_owned()。
	std::vector<std::pair<Object*, Object*>> entries() const;
	// 查找：命中写 *found=true 返回 Borrowed 值；未命中 *found=false 返回 nullptr。
	// 契约：下一次查询、任意缓存失效操作或 view 析构后，返回指针失效；
	// 需要跨调用保存时必须改用 lookup_owned()。
	Object* lookup(Object* key, bool* found) const;
	// Owned 快照：返回独立强引用，调用方负责逐一 Decref()。
	std::vector<std::pair<Object*, Object*>> entries_owned() const;
	// Owned 查询：命中时返回独立强引用，调用方负责 Decref()。
	Object* lookup_owned(Object* key, bool* found) const;
	// 删除并返回被删值（Owned，引用自表转移）；未命中返回 nullptr。
	Object* remove_item(Object* key);
	// 清空并释放全部键值引用。
	void clear_items();
	// 插入或替换（key/value 均为 Borrowed，内部 Incref）。
	void put_item(Object* key, Object* value);

	// 通用方法分派（见 Object::method_table()）：返回 Map 方法表。
	MethodTableFn method_table() const override;

	// 魔术方法。
	Object* __get_item__(Object* key) override;
	Object* __set_item__(Object* key, Object* value) override;
	Object* __delete_item__(Object* key) override;
	// 键成员测试（`k in m`，对齐 Python 的 dict 语义）。
	Object* __contains__(Object* key) override;
	// 值语义相等：键集合与对应值全部相等（不比较顺序）。
	Object* __equal__(Object* other) override;
	Object* __not_equal__(Object* other) override;
	Object* __map__() override;
	Object* __boolean__() override;
	Object* __string__() override;
	// repr：与 __string__ 同形（"{k: v, ...}"），故嵌套容器显示为自身形状。
	Object* __raw_string__() override;
	Object* __get_attribute__(const std::string& name) override;
	Object* __inspect__() override;

	// GC 子引用遍历：枚举所有键与值，以及视图 owner_。
	void foreach_ref(const std::function<void(Object*)>& visit) override;
};

// Map 全部方法（公开方法 length/keys + 全部魔术方法）的唯一权威清单。
// 类型类注册（register_object）与实例 __inspect__ 均从它派生。
const std::vector<MethodEntry>& Map_method_table();

// 类型萃取特化：Map（映射族，可变；不可哈希）。
template <> struct TypeTraits<Map> {
	static constexpr PycpTypeId   id            = PycpTypeId::Map;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::MappingSubclass | PycpTypeFlag::Mutable;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::None;
};

} // namespace Pycp

#endif // PYCP_MAP_HPP
