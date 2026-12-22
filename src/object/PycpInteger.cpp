#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpList.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpException.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpMagic.hpp"   // collect_unique_name / common_inspect_names
#include "object/PycpFixedList.hpp"
#include "object/PycpNumeric.hpp"

#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>

namespace Pycp {

Integer* Integer::instances[PYCP_INTEGER_INSTANCES] = {0};

// ------------------------------------------------------------
// 混合运算提升辅助（用户确认的规则）：
//   Integer op Float   -> Float（double 运算）
//   Integer op Decimal -> Decimal（精确运算）
// 左操作数为 Integer 时，把左值提升为对应类型后转调其实现：
//   - Float：直接按 double 计算；
//   - Decimal：构造临时 Decimal（精确承载 int64）后转调其魔术方法，
//     异常路径上同样释放临时对象。
// ------------------------------------------------------------

// Integer op Decimal 的统一转调入口。
static Object* int_op_decimal(int64_t lhs, Object* other,
                              Object* (Decimal::* op)(Object*)){
	Decimal* tmp = static_cast<Decimal*>(New<Decimal>(lhs));
	try {
		Object* r = (tmp->*op)(other);
		Decref(tmp);
		return r;
	} catch (...) {
		Decref(tmp);
		throw;
	}
}

// 右操作数是否为 Float（用于算术提升分支）。
static Float* as_float(Object* other){
	return (other != nullptr) ? dynamic_cast<Float*>(other) : nullptr;
}

// 右操作数是否为 Decimal（用于算术提升分支）。
static Decimal* as_decimal(Object* other){
	return (other != nullptr) ? dynamic_cast<Decimal*>(other) : nullptr;
}

// ------------------------------------------------------------
// 整数溢出检查辅助（NUM-001）：溢出一律抛 OverflowError，
// 不允许依赖 C++ 有符号整数溢出的未定义行为。
// GCC/Clang 走 __builtin_*_overflow；其余编译器用可移植判定。
// ------------------------------------------------------------
#if !defined(__GNUC__) && !defined(__clang__)
static bool mul_overflow_manual(int64_t a, int64_t b, int64_t* out) {
	if (a == 0 || b == 0) { *out = 0; return false; }
	if (a == INT64_MIN && b == -1) return true;
	if (b == INT64_MIN && a == -1) return true;
	if (a > 0) {
		if (b > 0) {
			if (a > INT64_MAX / b) return true;
		} else {
			if (b < INT64_MIN / a) return true;
		}
	} else {
		if (b > 0) {
			if (a < INT64_MIN / b) return true;
		} else {
			if (a < INT64_MAX / b) return true;
		}
	}
	*out = a * b;
	return false;
}
#endif

static int64_t checked_add(int64_t a, int64_t b) {
	int64_t r = 0;
#if defined(__GNUC__) || defined(__clang__)
	if (__builtin_add_overflow(a, b, &r)) {
		throw OverflowError("Integer addition overflow.");
	}
#else
	if ((b > 0 && a > INT64_MAX - b) || (b < 0 && a < INT64_MIN - b)) {
		throw OverflowError("Integer addition overflow.");
	}
	r = a + b;
#endif
	return r;
}

static int64_t checked_sub(int64_t a, int64_t b) {
	int64_t r = 0;
#if defined(__GNUC__) || defined(__clang__)
	if (__builtin_sub_overflow(a, b, &r)) {
		throw OverflowError("Integer subtraction overflow.");
	}
#else
	if ((b < 0 && a > INT64_MAX + b) || (b > 0 && a < INT64_MIN + b)) {
		throw OverflowError("Integer subtraction overflow.");
	}
	r = a - b;
#endif
	return r;
}

static int64_t checked_mul(int64_t a, int64_t b) {
	int64_t r = 0;
#if defined(__GNUC__) || defined(__clang__)
	if (__builtin_mul_overflow(a, b, &r)) {
		throw OverflowError("Integer multiplication overflow.");
	}
#else
	if (mul_overflow_manual(a, b, &r)) {
		throw OverflowError("Integer multiplication overflow.");
	}
#endif
	return r;
}

static int64_t checked_neg(int64_t a) {
	if (a == INT64_MIN) {
		throw OverflowError("Integer negation overflow.");
	}
	return -a;
}

Integer::Integer() : Integer(INT64_C(0)){}

Integer::Integer(int64_t value) : Object("Integer"){
	set_type_info(PycpTypeId::Integer, PycpTypeFlag::IntegerSubclass | PycpTypeFlag::Hashable);
	this->_value = value;
}

int64_t ParseIntegerStrict(const std::string& value){
	if (value.empty()){
		throw ValueError("Invalid literal for integer: \"" + value + "\"");
	}
	std::size_t i = 0;
	bool neg = false;
	if (value[i] == '+' || value[i] == '-'){
		neg = (value[i] == '-');
		++i;
	}
	if (i == value.size()){
		throw ValueError("Invalid literal for integer: \"" + value + "\"");
	}
	const uint64_t limit = neg ? (static_cast<uint64_t>(INT64_MAX) + 1u)
	                           : static_cast<uint64_t>(INT64_MAX);
	uint64_t acc = 0;
	for (; i < value.size(); ++i){
		const char c = value[i];
		if (c < '0' || c > '9'){
			throw ValueError("Invalid literal for integer: \"" + value + "\"");
		}
		const uint64_t d = static_cast<uint64_t>(c - '0');
		if (acc > (limit - d) / 10u){
			throw ValueError("Integer literal out of range: \"" + value + "\"");
		}
		acc = acc * 10u + d;
	}
	if (neg){
		if (acc == limit) return INT64_MIN;
		return -static_cast<int64_t>(acc);
	}
	return static_cast<int64_t>(acc);
}

Integer::Integer(const std::string& value) : Object("Integer"){
	set_type_info(PycpTypeId::Integer, PycpTypeFlag::IntegerSubclass | PycpTypeFlag::Hashable);
	this->_value = ParseIntegerStrict(value);
}

Integer::Integer(Integer* value)
	: Integer(value != nullptr ? value->get_value()
	                           : throw TypeError("Cannot construct Integer from null object.")) {}

Integer::Integer(Object* obj) : Object("Integer"){
	set_type_info(PycpTypeId::Integer, PycpTypeFlag::IntegerSubclass | PycpTypeFlag::Hashable);
	if (obj == nullptr){
		throw TypeError("Cannot construct Integer from null object.");
	}
	// 转换结果可能是 Owned（新对象）或 Borrowed（__integer__ 返回自身）：
	// 非 self 的返回值由本构造负责释放（OWN-001），self 借用不可 Decref。
	Object* conv = obj->__integer__();
	if (conv == nullptr){
		throw TypeError("Cannot convert object to Integer.");
	}
	if (dynamic_cast<Integer*>(conv) == nullptr){
		if (conv != obj) Decref(conv);
		throw TypeError("__integer__ did not return an Integer object.");
	}
	this->_value = static_cast<Integer*>(conv)->get_value();
	if (conv != obj) Decref(conv);
}

Integer::~Integer(){}

int64_t Integer::get_value() const{
	return this->_value;
}

Object* Integer::FromLong(long long value){
	// 小整数池命中：返回 PERMANENT 单例，避免每次运算都 New<Integer>。
	// 池对象由 Initialize 创建并 GC::AddRoot，Refcount 由 Decref 复位为 1。
	if (value >= 0 && value < PYCP_INTEGER_INSTANCES && instances[value] != nullptr) {
		return instances[value];
	}
	return New<Integer>(static_cast<int64_t>(value));
}

Object* Integer::__integer__(){
	return this;
}

Object* Integer::__float__(){
	return New<Float>(static_cast<double>(this->_value));
}

Object* Integer::__string__(){
	return New<String>(std::to_string(this->_value));
}

Object* Integer::__raw_string__(){
	// 与 __string__ 保持一致（数值不带引号）。走虚分派，故 Boolean 子类
	// 覆写的 __string__（True / False）在此同样生效，无需另写一份。
	return __string__();
}

Object* Integer::__hash__(){
	// 统一数值哈希（与 Boolean / Float / Decimal 整数一致，MAP-001/002）。
	return Integer::FromLong(numeric_hash(this));
}

Object* Integer::__boolean__(){
	// 非零为 True，零为 False。
	return this->_value == 0 ? Boolean::False() : Boolean::True();
}

Object* Integer::__negation__(){
	return New<Integer>(checked_neg(this->_value));
}

Object* Integer::__addition__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to add.");
	// 数值提升：Integer op Float -> Float。
	if (Float* f = as_float(other)){
		return New<Float>(static_cast<double>(this->_value) + f->get_value());
	}
	// 数值提升：Integer op Decimal -> Decimal（精确）。
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__addition__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to add.");
	}
	Integer* i = static_cast<Integer*>(other);
	return New<Integer>(checked_add(this->_value, i->_value));
}

Object* Integer::__subtraction__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to subtract.");
	if (Float* f = as_float(other)){
		return New<Float>(static_cast<double>(this->_value) - f->get_value());
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__subtraction__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to subtract.");
	}
	Integer* i = static_cast<Integer*>(other);
	return New<Integer>(checked_sub(this->_value, i->_value));
}

Object* Integer::__multiplication__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to multiply.");

	if (Float* f = as_float(other)){
		return New<Float>(static_cast<double>(this->_value) * f->get_value());
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__multiplication__);
	}
	if (dynamic_cast<Integer*>(other) != nullptr){
		Integer* i = static_cast<Integer*>(other);
		return New<Integer>(checked_mul(this->_value, i->_value));
	}
	else if (other->is_type("String")){
		String* s = static_cast<String*>(other);
		std::string str = s->get_value();
		std::string res;
		for (int64_t i = 0; i < this->_value; i++){
			res += str;
		}
		return New<String>(res);
	}

	throw TypeError("Unsupported to multiply.");
}

Object* Integer::__division__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to divide.");
	if (Float* f = as_float(other)){
		if (f->get_value() == 0.0){
			throw ValueError("Division by zero.");
		}
		return New<Float>(static_cast<double>(this->_value) / f->get_value());
	}
	if (Decimal* d = as_decimal(other)){
		// 除零检查在 Decimal::__division__ 内部完成。
		return int_op_decimal(this->_value, d, &Decimal::__division__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to divide.");
	}
	Integer* i = static_cast<Integer*>(other);
	if (i->_value == 0){
		throw ValueError("Division by zero.");
	}
	if (this->_value == INT64_MIN && i->_value == -1){
		throw OverflowError("Integer division overflow.");
	}
	return New<Integer>(this->_value / i->_value);
}

Object* Integer::__power__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to power.");
	if (Float* f = as_float(other)){
		if (this->_value == 0 && f->get_value() < 0.0){
			throw ValueError("Division by zero.");
		}
		return New<Float>(std::pow(static_cast<double>(this->_value), f->get_value()));
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__power__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to power.");
	}
	Integer* i = static_cast<Integer*>(other);
	if (i->_value < 0){
		throw ValueError("Negative exponent is not supported.");
	}
	// 整数幂：exponentiation by squaring，每步检查乘法溢出（避免 std::pow 的
	// double 精度损失与未定义截断）。
	int64_t exp = i->_value;
	int64_t base = this->_value;
	int64_t result = 1;
	while (exp > 0){
		if ((exp & 1) != 0) result = checked_mul(result, base);
		exp >>= 1;
		if (exp > 0) base = checked_mul(base, base);
	}
	return New<Integer>(result);
}

static int64_t int64_from_bits(uint64_t bits);

// 位移运算（<< / >>）：仅支持 Integer 移位数，语义对齐 Python
// 并严格规避 C++ 未定义/实现定义行为：
//   * 负移位数                  -> ValueError；
//   * 左移结果超出 int64 范围     -> OverflowError（含 1 << 63）；
//   * 0 << n                   -> 0（任意非负 n）；
//   * 右移用「逻辑右移 + 高位掩码」 实现算术右移（n >= 64 -> 0 / -1）。
// 不做数值提升：混型（如 Integer << Float）直接 TypeError（对齐 Python）。
Object* Integer::__left_shift__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to left shift.");
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to left shift.");
	}
	const int64_t v = this->_value;
	const int64_t n = static_cast<Integer*>(other)->_value;
	if (n < 0){
		throw ValueError("Negative shift count is not supported.");
	}
	if (v == 0){
		return New<Integer>(0);
	}
	if (n >= 64){
		throw OverflowError("Integer left shift overflow.");
	}
	int64_t result;
	if (n == 63){
		// 仅 -1 << 63 == INT64_MIN 在范围内
		if (v != -1){
			throw OverflowError("Integer left shift overflow.");
		}
		result = INT64_MIN;
	} else {
		const int64_t factor = int64_t(1) << static_cast<unsigned>(n);
		result = checked_mul(v, factor);
	}
	return New<Integer>(result);
}

Object* Integer::__right_shift__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to right shift.");
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to right shift.");
	}
	const int64_t v = this->_value;
	const int64_t n = static_cast<Integer*>(other)->_value;
	if (n < 0){
		throw ValueError("Negative shift count is not supported.");
	}
	if (n >= 64){
		return New<Integer>(v < 0 ? -1 : 0);
	}
	// 可移植算术右移：先做无符号逻辑右移，再按符号补高位。
	std::uint64_t r = static_cast<std::uint64_t>(v) >> static_cast<unsigned>(n);
	if (v < 0 && n > 0){
		r |= (~std::uint64_t(0)) << (64 - static_cast<unsigned>(n));
	}
	return New<Integer>(int64_from_bits(r));
}

// 可移植位模式 -> int64_t 转换（SHIFT-001）：避免把 > INT64_MAX 的 uint64
// 直接 static_cast<int64_t>（C++17 实现定义）；按二补码数值计算。
static int64_t int64_from_bits(uint64_t bits){
	if (bits <= static_cast<uint64_t>(INT64_MAX)){
		return static_cast<int64_t>(bits);
	}
	const uint64_t magnitude = ~bits; // bits 对应负值 -(magnitude+1)
	return -static_cast<int64_t>(magnitude) - 1;
}

// 按位运算：仅接受整数族（Boolean 继承 Integer），返回 Integer。
// Float / Decimal 走 Object 默认实现并抛 TypeError（与 Python 一致）。
Object* Integer::__or__(Object* other){
	auto* rhs = dynamic_cast<Integer*>(other);
	if (rhs == nullptr) throw TypeError("Unsupported to bit-or.");
	return New<Integer>(this->_value | rhs->_value);
}

Object* Integer::__xor__(Object* other){
	auto* rhs = dynamic_cast<Integer*>(other);
	if (rhs == nullptr) throw TypeError("Unsupported to bit-xor.");
	return New<Integer>(this->_value ^ rhs->_value);
}

Object* Integer::__and__(Object* other){
	auto* rhs = dynamic_cast<Integer*>(other);
	if (rhs == nullptr) throw TypeError("Unsupported to bit-and.");
	return New<Integer>(this->_value & rhs->_value);
}

// 比较运算符：支持数值族（Integer/Boolean/Float/Decimal）。返回 Owned
// Boolean（True/False），与相等/不等及 ABI Compare 的结果类型一致。
Object* Integer::__less_than__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to compare.");
	if (Float* f = as_float(other)){
		return compare_int64_double(this->_value, f->get_value()) == -1
			? Boolean::True() : Boolean::False();
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__less_than__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to compare.");
	}
	return this->_value < static_cast<Integer*>(other)->_value
		? Boolean::True() : Boolean::False();
}

Object* Integer::__less_equal__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to compare.");
	if (Float* f = as_float(other)){
		const int c = compare_int64_double(this->_value, f->get_value());
		return (c != 2 && c <= 0) ? Boolean::True() : Boolean::False();
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__less_equal__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to compare.");
	}
	return this->_value <= static_cast<Integer*>(other)->_value
		? Boolean::True() : Boolean::False();
}

Object* Integer::__equal__(Object* other){
	if (other == nullptr){
		// 不同类型直接判不等（对齐 Python: 42 == "x" -> False）。
		return Boolean::False();
	}
	if (Float* f = as_float(other)){
		return compare_int64_double(this->_value, f->get_value()) == 0
			? Boolean::True() : Boolean::False();
	}
	if (Decimal* d = as_decimal(other)){
		// __equal__ 永不抛错，临时对象无需 try/catch。
		Decimal* tmp = static_cast<Decimal*>(New<Decimal>(this->_value));
		Object* r = tmp->__equal__(d);
		Decref(tmp);
		return r;
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		return Boolean::False();
	}
	return this->_value == static_cast<Integer*>(other)->_value
		? Boolean::True() : Boolean::False();
}

Object* Integer::__not_equal__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to compare.");
	if (Float* f = as_float(other)){
		// EQ / NE 统一返回 Boolean（与 __equal__ 一致）：旧实现返回小整数
		// 池的 1/0，导致同一类型内 == 得 False、!= 得 1 的混搭结果。
		return compare_int64_double(this->_value, f->get_value()) != 0
			? Boolean::True() : Boolean::False();
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__not_equal__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to compare.");
	}
	return this->_value != static_cast<Integer*>(other)->_value
		? Boolean::True() : Boolean::False();
}

Object* Integer::__greater_than__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to compare.");
	if (Float* f = as_float(other)){
		return compare_int64_double(this->_value, f->get_value()) == 1
			? Boolean::True() : Boolean::False();
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__greater_than__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to compare.");
	}
	return this->_value > static_cast<Integer*>(other)->_value
		? Boolean::True() : Boolean::False();
}

Object* Integer::__greater_equal__(Object* other){
	if (other == nullptr) throw TypeError("Unsupported to compare.");
	if (Float* f = as_float(other)){
		const int c = compare_int64_double(this->_value, f->get_value());
		return (c != 2 && c >= 0) ? Boolean::True() : Boolean::False();
	}
	if (Decimal* d = as_decimal(other)){
		return int_op_decimal(this->_value, d, &Decimal::__greater_equal__);
	}
	if (dynamic_cast<Integer*>(other) == nullptr){
		throw TypeError("Unsupported to compare.");
	}
	return this->_value >= static_cast<Integer*>(other)->_value
		? Boolean::True() : Boolean::False();
}

// Integer 全部方法的方法表（一元/算术/比较等魔术方法，native 为 nullptr）。
// Boolean 继承 Integer，复用本表。
const std::vector<MethodEntry>& Integer_method_table() {
	static const std::vector<MethodEntry> table = {
		{"__integer__",          nullptr},
		{"__string__",           nullptr},
		{"__raw_string__",       nullptr},
		{"__boolean__",          nullptr},
		{"__negation__",         nullptr},
		{"__addition__",         nullptr},
		{"__subtraction__",      nullptr},
		{"__multiplication__",   nullptr},
		{"__division__",         nullptr},
		{"__power__",            nullptr},
		{"__left_shift__",       nullptr},
		{"__right_shift__",      nullptr},
		{"__or__",               nullptr},
		{"__xor__",              nullptr},
		{"__and__",              nullptr},
		{"__float__",            nullptr},
		{"__less_than__",        nullptr},
		{"__less_equal__",       nullptr},
		{"__equal__",            nullptr},
		{"__not_equal__",        nullptr},
		{"__greater_than__",     nullptr},
		{"__greater_equal__",    nullptr},
		{"__map__",              nullptr},
		{"__hash__",             nullptr},
		{"__get_attribute__",    nullptr},
		{"__set_attribute__",    nullptr},
		{"__delete_attribute__", nullptr},
		{"__inspect__",          nullptr},
	};
	return table;
}

MethodTableFn Integer::method_table() const {
	return Integer_method_table;
}

Object* Integer::__inspect__() {
	// 收集基类 members_ 名 + 方法表方法名 + 通用属性名，定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	for (const MethodEntry& e : Integer_method_table()) collect_unique_name(names, e.name);
	for (const std::string& n : common_inspect_names()) collect_unique_name(names, n);
	return FixedList::New(names);
}

void Integer::Initialize(){
	for (int i = 0; i < PYCP_INTEGER_INSTANCES; i++){
		Integer::instances[i] = New<Integer>(i);
		// 小整数池为常驻对象，永不参与回收
		Integer::instances[i]->_set_gc_flags(
			Integer::instances[i]->_gc_flags() | GCFlag::PERMANENT);
		GC::AddRoot(Integer::instances[i]);
	}
}

void Integer::Finalize(){
	for (int i = 0; i < PYCP_INTEGER_INSTANCES; i++){
		if (Integer::instances[i] != nullptr){
			GC::RemoveRoot(Integer::instances[i]);
			Integer::instances[i]->_set_gc_flags(
				Integer::instances[i]->_gc_flags() & ~GCFlag::PERMANENT);
			Decref(Integer::instances[i]);
			Integer::instances[i] = nullptr;
		}
	}
}

} // namespace Pycp