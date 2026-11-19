#ifndef PYCP_RANGE_HPP
#define PYCP_RANGE_HPP

#include "object/PycpObject.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpException.hpp"
#include "object/PycpMethodTable.hpp"

#include <cstdint>
#include <vector>

namespace Pycp {

// =============================================================
// Range（pycp.range）
//
// 语义与 Python 的 range 一致。三种调用形式由调用方（pycp 模块的
// 构造器）分派后归一为三元组传入：
//   range(stop)          -> Range(0, stop, 1)
//   range(start, stop)   -> Range(start, stop, 1)
//   range(start, stop, step)
// 要点：
//   * step == 0 由调用方拒绝（ValueError），本类只接受非零 step。
//   * 元素个数 = 方向匹配时的 |ceil((stop-start)/step)|；方向不匹配为 0
//     （空范围，如 range(5, 1) / range(1, 5, -1)）。
//   * 可重复迭代：__iterator__ 每次返回全新迭代器（对齐 Python，
//     同一 range 可被多个 for 独立遍历）。
//   * 下标支持负索引（-1 为末元素），非整数键抛 TypeError、越界抛
//     IndexError（与 List/FixedList 的 normalize_index 约定一致）。
//   * 不持有任何 Object* 子引用（纯数值），故无需 foreach_ref 覆写。
// =============================================================
class PYCP_API Range : public Object {
private:
	int64_t start_;
	int64_t stop_;
	int64_t step_;
	int64_t len_;   // 元素个数（非负）

public:
	Range(int64_t start, int64_t stop, int64_t step);
	~Range() override;

	const char* get_name() const override { return "Range"; }

	// 只读访问（供 pycp.range 构造器、迭代器与方法表使用）。
	int64_t start() const { return start_; }
	int64_t stop() const { return stop_; }
	int64_t step() const { return step_; }
	int64_t length() const { return len_; }

	// 第 i 个元素的值（i 须已归一化为 [0, len_)）。
	int64_t value_at(int64_t i) const { return start_ + i * step_; }

	// 通用方法分派（见 Object::method_table()）：返回 Range 方法表，
	// 使 `r.length()` 等普通方法可经 __get_attribute__ 解析。
	MethodTableFn method_table() const override;

	Object* __iterator__() override;    // 每次返回新迭代器（可重复迭代）
	Object* __get_item__(Object* key) override;
	// 成员测试（`x in range`）：整数走算术判定，非整数回退逐元素 ==。
	Object* __contains__(Object* value) override;
	// 序列语义比较（对齐 Python 3：range(0,3,2) == range(0,4,2)）。
	Object* __equal__(Object* other) override;
	Object* __not_equal__(Object* other) override;
	Object* __less_than__(Object* other) override;
	Object* __less_equal__(Object* other) override;
	Object* __greater_than__(Object* other) override;
	Object* __greater_equal__(Object* other) override;
	Object* __hash__() override;
	Object* __boolean__() override;
	Object* __string__() override;
	Object* __raw_string__() override;
	Object* __inspect__() override;
};

// =============================================================
// RangeIterator：Range 的游标迭代器。
// 持有 Range 源引用（Incref）与游标，__next__ 依次产出元素，耗尽后
// 抛 StopIteration。一次性语义同 ListIterator。
// =============================================================
class PYCP_API RangeIterator : public Object {
private:
	Range* source_;    // 被迭代的 Range（Incref 持有）
	int64_t index_;    // 当前游标（0 .. source_->length()）

public:
	explicit RangeIterator(Range* source);
	~RangeIterator() override;

	const char* get_name() const override { return "RangeIterator"; }

	Object* __next__() override;
	Object* __iterator__() override { Incref(this); return this; }
	Object* __inspect__() override;

	// GC 子引用：遍历持有的 source。
	void foreach_ref(const std::function<void(Object*)>& visit) override;
};

// 方法表（供 pycp 模块 set_type 注册）。
// 注意：length 是**普通方法**（本项目无 __length__ 魔术方法）。
const std::vector<MethodEntry>& Range_method_table();

// 类型萃取特化：Range / RangeIterator（均为可迭代）。
template <> struct TypeTraits<Range> {
	static constexpr PycpTypeId   id            = PycpTypeId::Range;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::Iterable;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::None;
};
template <> struct TypeTraits<RangeIterator> {
	static constexpr PycpTypeId   id            = PycpTypeId::RangeIterator;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::Iterable;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::None;
};

} // namespace Pycp

#endif // PYCP_RANGE_HPP
