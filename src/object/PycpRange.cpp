#include "object/PycpRange.hpp"

#include "object/PycpInteger.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpString.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpMagic.hpp"      // CollectUniqueName / CommonInspectNames
#include "object/PycpExtension.hpp" // 参数规范框架（length 方法）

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

Object* Range::__boolean__() {
	// 非空范围为 True（对齐 Python）。
	return len_ != 0 ? Boolean::True() : Boolean::False();
}

Object* Range::__string__() {
	// Python repr 形态：range(start, stop[, step])，step 为 1 时省略。
	std::string s = "range(" + std::to_string(start_) + ", " + std::to_string(stop_);
	if (step_ != 1) s += ", " + std::to_string(step_);
	s += ")";
	return String::FromCString(s.c_str());
}

Object* Range::__raw_string__() {
	// repr 与 str 同形（不可变对象无其它展示形式）。
	return __string__();
}

Object* Range::__inspect__() {
	// 定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) CollectUniqueName(names, kv.first);
	for (const MethodEntry& e : Range_method_table()) CollectUniqueName(names, e.name);
	for (const std::string& n : CommonInspectNames()) CollectUniqueName(names, n);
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
	for (const auto& kv : members_) CollectUniqueName(names, kv.first);
	CollectUniqueName(names, "__next__");
	CollectUniqueName(names, "__iterator__");
	CollectUniqueName(names, "__get_attribute__");
	CollectUniqueName(names, "__set_attribute__");
	CollectUniqueName(names, "__delete_attribute__");
	CollectUniqueName(names, "__inspect__");
	for (const std::string& n : CommonInspectNames()) CollectUniqueName(names, n);
	return FixedList::New(names);
}

void RangeIterator::foreach_ref(const std::function<void(Object*)>& visit) {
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
