#include "object/PycpRange.hpp"

#include "object/PycpInteger.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpString.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpMagic.hpp"      // collect_unique_name / common_inspect_names
#include "object/PycpExtension.hpp" // 参数规范框架（length 方法）
#include "abi/PycpABI.hpp"          // Compare / IsFalse（序列比较）

#include <string>

namespace Pycp {

namespace {

// 元素个数：方向匹配时的 ceil(|stop-start| / |step|)，否则 0。
// 用 (span - 1) / step + 1 而非 (span + step - 1) / step 以避免加法溢出。
// 注：step 恒非零（调用方已拒绝 step == 0）。
int64_t compute_len(int64_t start, int64_t stop, int64_t step) {
	if (step > 0) {
		if (stop <= start) return 0;
		return (stop - start - 1) / step + 1;
	}
	if (stop >= start) return 0;
	const int64_t mag = -step;
	return (start - stop - 1) / mag + 1;
}

} // anonymous namespace

// =============================================================
// Range
// =============================================================

Range::Range(int64_t start, int64_t stop, int64_t step)
	: Object("Range"), start_(start), stop_(stop), step_(step) {
	set_type_info(PycpTypeId::Range, PycpTypeFlag::Iterable);
	len_ = compute_len(start_, stop_, step_);
}

Range::~Range() {
	// 纯数值字段，无子引用需释放。
}

MethodTableFn Range::method_table() const {
	return Range_method_table;
}

Object* Range::__iterator__() {
	// 每次返回**全新**迭代器 → 同一 range 可被多个 for 独立遍历
	//（对齐 Python：range 对象可重复迭代）。
	return New<RangeIterator>(this);
}

Object* Range::__get_item__(Object* key) {
	if (key == nullptr || !IsInteger(key)) {
		throw TypeError("range indices must be integers.");
	}
	int64_t i = static_cast<Integer*>(key)->get_value();
	// 负索引归一化（对齐 Python：-1 为末元素）。
	if (i < 0) i += len_;
	if (i < 0 || i >= len_) {
		throw IndexError("range index out of range.");
	}
	return Integer::FromLong(static_cast<long long>(value_at(i)));
}

Object* Range::__contains__(Object* value) {
	if (value == nullptr) return Boolean::False();
	if (Integer* n = dynamic_cast<Integer*>(value)) {
		const int64_t v = n->get_value();
		if (len_ == 0) return Boolean::False();
		if (step_ > 0) {
			if (v < start_ || v >= stop_) return Boolean::False();
		} else {
			if (v > start_ || v <= stop_) return Boolean::False();
		}
		return ((v - start_) % step_ == 0) ? Boolean::True()
		                                   : Boolean::False();
	}
	// 非整数：逐元素 ==（对齐 Python range_contains 的回退路径）。
	for (int64_t i = 0; i < len_; ++i) {
		Object* elem = Integer::FromLong(static_cast<long long>(value_at(i)));
		Object* eq = Compare(elem, value, 2);
		const bool same = !IsFalse(eq);
		Decref(eq);
		Decref(elem);
		if (same) return Boolean::True();
	}
	return Boolean::False();
}

Object* Range::__equal__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::Range))
		return Boolean::False();
	Range* rhs = static_cast<Range*>(other);
	// 序列语义：空范围彼此相等；非空时长度、起点、步长一致即相等
	//（对齐 Python 3：range(0,3,2) == range(0,4,2)）。
	if (len_ != rhs->len_) return Boolean::False();
	if (len_ == 0) return Boolean::True();
	return (start_ == rhs->start_ && step_ == rhs->step_)
		? Boolean::True() : Boolean::False();
}

Object* Range::__not_equal__(Object* other) {
	Object* eq = __equal__(other);
	const bool same = !IsFalse(eq);
	Decref(eq);
	return same ? Boolean::False() : Boolean::True();
}

namespace {

// 序列字典序比较：逐元素到较短长度，之后长度决胜。
int _range_order(Range* a, Range* b) {
	const int64_t n = a->length() < b->length() ? a->length() : b->length();
	for (int64_t i = 0; i < n; ++i) {
		const int64_t x = a->value_at(i);
		const int64_t y = b->value_at(i);
		if (x == y) continue;
		return x < y ? -1 : 1;
	}
	if (a->length() == b->length()) return 0;
	return a->length() < b->length() ? -1 : 1;
}

} // namespace

Object* Range::__less_than__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::Range))
		throw TypeError("'<' not supported between Range and non-Range.");
	return _range_order(this, static_cast<Range*>(other)) < 0
		? Boolean::True() : Boolean::False();
}

Object* Range::__less_equal__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::Range))
		throw TypeError("'<=' not supported between Range and non-Range.");
	return _range_order(this, static_cast<Range*>(other)) <= 0
		? Boolean::True() : Boolean::False();
}

Object* Range::__greater_than__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::Range))
		throw TypeError("'>' not supported between Range and non-Range.");
	return _range_order(this, static_cast<Range*>(other)) > 0
		? Boolean::True() : Boolean::False();
}

Object* Range::__greater_equal__(Object* other) {
	if (other == nullptr || !IsType(other, PycpTypeId::Range))
		throw TypeError("'>=' not supported between Range and non-Range.");
	return _range_order(this, static_cast<Range*>(other)) >= 0
		? Boolean::True() : Boolean::False();
}

Object* Range::__hash__() {
	// 与 Python 一致的思路：由 (len, start, step) 组合（等值范围同哈希）。
	uint64_t h = 1469598103934665603ULL;
	auto mix = [&h](uint64_t v) {
		h ^= v;
		h *= 1099511628211ULL;
	};
	mix(static_cast<uint64_t>(len_));
	mix(static_cast<uint64_t>(start_));
	mix(static_cast<uint64_t>(step_));
	return Integer::FromLong(static_cast<long long>(h));
}

Object* Range::__boolean__() {
	// 非空范围为 True（对齐 Python）。
	return len_ != 0 ? Boolean::True() : Boolean::False();
}

Object* Range::__string__() {
	// Python repr 形态：range(start, stop[, step])，step 为 1 时省略。
	std::string s = "range(" + std::to_string(start_) + ", " + std::to_string(stop_);
	if (step_ != 1) s += ", " + std::to_string(step_);
	s += ")";
	return String::FromString(s);
}

Object* Range::__raw_string__() {
	// repr 与 str 同形（不可变对象无其它展示形式）。
	return __string__();
}

Object* Range::__inspect__() {
	// 定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	for (const MethodEntry& e : Range_method_table()) collect_unique_name(names, e.name);
	for (const std::string& n : common_inspect_names()) collect_unique_name(names, n);
	return FixedList::New(names);
}

// =============================================================
// RangeIterator
// =============================================================

RangeIterator::RangeIterator(Range* source)
	: Object("RangeIterator"), source_(source), index_(0) {
	set_type_info(PycpTypeId::RangeIterator, PycpTypeFlag::Iterable);
	if (source_ != nullptr) Incref(source_);
}

RangeIterator::~RangeIterator() {
	if (source_ != nullptr) Decref(source_);
	source_ = nullptr;
}

Object* RangeIterator::__next__() {
	if (source_ == nullptr) throw StopIteration();
	const int64_t n = source_->length();
	if (index_ >= n) throw StopIteration();
	const int64_t v = source_->value_at(index_);
	++index_;
	return Integer::FromLong(static_cast<long long>(v));
}

Object* RangeIterator::__inspect__() {
	// 定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	collect_unique_name(names, "__next__");
	collect_unique_name(names, "__iterator__");
	collect_unique_name(names, "__get_attribute__");
	collect_unique_name(names, "__set_attribute__");
	collect_unique_name(names, "__delete_attribute__");
	collect_unique_name(names, "__inspect__");
	for (const std::string& n : common_inspect_names()) collect_unique_name(names, n);
	return FixedList::New(names);
}

void RangeIterator::foreach_ref(const std::function<void(Object*)>& visit) {
	Object::foreach_ref(visit);
	if (source_ != nullptr) visit(source_);
}

// =============================================================
// 方法表
// =============================================================

// length()：元素个数（普通方法，非魔术方法——本项目无 __length__）。
static Object* _range_length(Object* self, FixedList* args, Map* kwargs) {
	static const Extension::ArgTable spec = Extension::CompileArgs("length", {});
	spec.Bind(args, kwargs);
	Range* range = static_cast<Range*>(self);
	return Integer::FromLong(static_cast<long long>(range->length()));
}

const std::vector<MethodEntry>& Range_method_table() {
	static const std::vector<MethodEntry> table = {
		{"length",               _range_length},
		{"__iterator__",         nullptr},
		{"__get_item__",         nullptr},
		{"__contains__",         nullptr},
		{"__equal__",            nullptr},
		{"__not_equal__",        nullptr},
		{"__less_than__",        nullptr},
		{"__less_equal__",       nullptr},
		{"__greater_than__",     nullptr},
		{"__greater_equal__",    nullptr},
		{"__hash__",             nullptr},
		{"__boolean__",          nullptr},
		{"__string__",           nullptr},
		{"__raw_string__",       nullptr},
		{"__inspect__",          nullptr},
		{"__get_attribute__",    nullptr},
		{"__set_attribute__",    nullptr},
		{"__delete_attribute__", nullptr},
	};
	return table;
}

} // namespace Pycp
