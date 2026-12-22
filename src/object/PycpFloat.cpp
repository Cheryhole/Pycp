#include "object/PycpFloat.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpString.hpp"
#include "object/PycpException.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpMagic.hpp"   // collect_unique_name / common_inspect_names
#include "object/PycpFixedList.hpp"
#include "object/PycpNumeric.hpp"

#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <system_error>

namespace Pycp {

// ------------------------------------------------------------
// 内部辅助：把 double 渲染为最短往返字符串（对齐 Python float 的显示习惯：
// 整数值带 ".0" 后缀，如 1.0；非整数值取最短可往返表示，如 1.23）。
// ------------------------------------------------------------
static std::string float_to_string(double v){
	// 非有限值特殊处理（Python 语义）。
	if (std::isnan(v))   return "nan";
	if (std::isinf(v))   return v > 0 ? "inf" : "-inf";

	// std::to_chars 最短往返表示（MSVC / 新版 libstdc++ 均支持浮点重载）。
	char buf[64];
	auto res = std::to_chars(buf, buf + sizeof(buf), v);
	if (res.ec != std::errc()){
		// 兜底：理论上不会走到（缓冲区足够容纳 double 最短表示）。
		std::snprintf(buf, sizeof(buf), "%g", v);
		return std::string(buf);
	}
	std::string s(buf, res.ptr);
	// 无 '.' 且无 'e'/'E' 时补 ".0"，保持浮点字面量的显示形式。
	if (s.find('.') == std::string::npos &&
	    s.find('e') == std::string::npos &&
	    s.find('E') == std::string::npos){
		s += ".0";
	}
	return s;
}

// 字符串解析辅助（Float(const std::string&) 与 Float(Object*) 共用）。
// 只接受十进制浮点语法：可选符号、整数/小数部分、可选指数；不接受 C 十六进制、
// 空白或 locale 相关格式。inf/nan 按 Python 风格保留。
static bool is_decimal_float_syntax(const std::string& s){
	std::size_t i = 0;
	if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
	bool digits = false;
	while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
		digits = true; ++i;
	}
	if (i < s.size() && s[i] == '.') {
		++i;
		while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
			digits = true; ++i;
		}
	}
	if (!digits) return false;
	if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
		++i;
		if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
		bool exp_digits = false;
		while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
			exp_digits = true; ++i;
		}
		if (!exp_digits) return false;
	}
	return i == s.size();
}

static double parse_float_string(const std::string& value){
	if (value.empty()) {
		throw ValueError("Invalid literal for float: \"" + value + "\"");
	}
	if (value == "inf" || value == "+inf" || value == "infinity" || value == "+infinity") {
		return std::numeric_limits<double>::infinity();
	}
	if (value == "-inf" || value == "-infinity") {
		return -std::numeric_limits<double>::infinity();
	}
	if (value == "nan" || value == "+nan" || value == "-nan") {
		return std::numeric_limits<double>::quiet_NaN();
	}
	if (!is_decimal_float_syntax(value)) {
		throw ValueError("Invalid literal for float: \"" + value + "\"");
	}
	double v = 0.0;
	auto res = std::from_chars(value.data(), value.data() + value.size(), v);
	if (res.ec == std::errc::result_out_of_range) {
		return value[0] == '-' ? -std::numeric_limits<double>::infinity()
		                       : std::numeric_limits<double>::infinity();
	}
	if (res.ec != std::errc() || res.ptr != value.data() + value.size()) {
		throw ValueError("Invalid literal for float: \"" + value + "\"");
	}
	return v;
}

Float::Float() : Float(0.0){}

Float::Float(double value) : Object("Float"){
	set_type_info(PycpTypeId::Float, PycpTypeFlag::Hashable);
	this->_value = value;
}

Float::Float(const std::string& value) : Object("Float"){
	set_type_info(PycpTypeId::Float, PycpTypeFlag::Hashable);
	this->_value = parse_float_string(value);
}

Float::Float(Float* value)
	: Float(value != nullptr ? value->get_value()
	                         : throw TypeError("Cannot construct Float from null object.")) {}

Float::Float(Object* obj) : Object("Float"){
	set_type_info(PycpTypeId::Float, PycpTypeFlag::Hashable);
	if (obj == nullptr){
		throw TypeError("Cannot construct Float from null object.");
	}
	// String 入口直接解析（String 无 __float__；对齐 Python float("2.5")）。
	if (IsString(obj)){
		this->_value = parse_float_string(static_cast<String*>(obj)->get_value());
		return;
	}
	// 其余对象经 __float__ 提升为 Float（Integer/Decimal override）。
	// 非 self 的返回值由本构造负责释放（OWN-001），self 借用不可 Decref。
	Object* conv = obj->__float__();
	if (conv == nullptr){
		throw TypeError("Cannot convert object to Float.");
	}
	if (dynamic_cast<Float*>(conv) == nullptr){
		if (conv != obj) Decref(conv);
		throw TypeError("__float__ did not return a Float object.");
	}
	this->_value = static_cast<Float*>(conv)->get_value();
	if (conv != obj) Decref(conv);
}

Float::~Float(){}

double Float::get_value() const{
	return this->_value;
}

Object* Float::FromDouble(double value){
	return New<Float>(value);
}

Object* Float::__integer__(){
	// 截断为 Integer；NaN/Inf 或超出 int64 范围时报错（对齐 Python OverflowError）。
	// 边界用 ±2^63 判定（double 可精确表示），INT64_MAX 本身不能被 double 精确表示。
	if (std::isnan(this->_value) || std::isinf(this->_value) ||
	    this->_value < -9223372036854775808.0 ||
	    this->_value >= 9223372036854775808.0){
		throw ValueError("Cannot convert Float to Integer: value out of range.");
	}
	return Integer::FromLong(static_cast<int64_t>(this->_value));
}

Object* Float::__float__(){
	return this;  // 幂等：Float 转 Float 返回自身
}

Object* Float::__string__(){
	return New<String>(float_to_string(this->_value));
}

Object* Float::__raw_string__(){
	return __string__();
}

Object* Float::__hash__(){
	// 统一数值哈希：整数值与 Integer/Decimal 一致，非整数按位模式混合（NUM-002）。
	return Integer::FromLong(numeric_hash(this));
}

Object* Float::__boolean__(){
	// 非零为 True，零为 False（NaN 为真，与 Python 一致）。
	return this->_value == 0.0 ? Boolean::False() : Boolean::True();
}

Object* Float::__negation__(){
	return New<Float>(-(this->_value));
}

// 右操作数数值提升辅助：Integer / Boolean / Decimal 提升为 double。
// Decimal 转 double 有精度损失（用户确认的提升规则：Float 与 Decimal
// 运算时结果为 Float）。
static bool float_operand(Object* other, double* out){
	if (other == nullptr) return false;
	if (IsInteger(other)){
		*out = static_cast<double>(static_cast<Integer*>(other)->get_value());
		return true;
	}
	if (IsExact<Float>(other)){
		*out = static_cast<Float*>(other)->get_value();
		return true;
	}
	if (IsExact<Decimal>(other)){
		*out = static_cast<Decimal*>(other)->to_double();
		return true;
	}
	return false;
}

Object* Float::__addition__(Object* other){
	double r;
	if (!float_operand(other, &r)){
		throw TypeError("Unsupported to add.");
	}
	return New<Float>(this->_value + r);
}

Object* Float::__subtraction__(Object* other){
	double r;
	if (!float_operand(other, &r)){
		throw TypeError("Unsupported to subtract.");
	}
	return New<Float>(this->_value - r);
}

Object* Float::__multiplication__(Object* other){
	double r;
	if (!float_operand(other, &r)){
		throw TypeError("Unsupported to multiply.");
	}
	return New<Float>(this->_value * r);
}

Object* Float::__division__(Object* other){
	double r;
	if (!float_operand(other, &r)){
		throw TypeError("Unsupported to divide.");
	}
	if (r == 0.0){
		throw ValueError("Division by zero.");
	}
	return New<Float>(this->_value / r);
}

Object* Float::__power__(Object* other){
	double r;
	if (!float_operand(other, &r)){
		throw TypeError("Unsupported to power.");
	}
	// 0 的负指数次幂：除零语义（对齐 Integer 的除零检查习惯）。
	if (this->_value == 0.0 && r < 0.0){
		throw ValueError("Division by zero.");
	}
	return New<Float>(std::pow(this->_value, r));
}

// 比较运算：仅支持数值族（Integer/Boolean/Float/Decimal）。返回 Owned
// Boolean（True/False）。
// 精确比较：与 Integer 比较时不能让 Integer 先转 double（会丢失 53 位以上
// 精度，NUM-003），改走 compare_double_int64；与 Float/Decimal 仍按 double。
// 返回值：-1/0/1 为顺序，2 表示无序（NaN），3 表示不支持的类型。
static int compare_float_rhs(double lhs, Object* other){
	if (other == nullptr) return 3;
	if (Integer* i = dynamic_cast<Integer*>(other)){
		return compare_double_int64(lhs, i->get_value());
	}
	if (IsExact<Float>(other)){
		const double r = static_cast<Float*>(other)->get_value();
		if (std::isnan(lhs) || std::isnan(r)) return 2;
		return lhs < r ? -1 : (lhs > r ? 1 : 0);
	}
	if (IsExact<Decimal>(other)){
		const int c = static_cast<Decimal*>(other)->compare_double(lhs);
		if (c == 2) return 2;
		return -c;
	}
	return 3;
}

Object* Float::__less_than__(Object* other){
	const int c = compare_float_rhs(this->_value, other);
	if (c == 3){
		throw TypeError("Unsupported to compare.");
	}
	return c == -1 ? Boolean::True() : Boolean::False();
}

Object* Float::__less_equal__(Object* other){
	const int c = compare_float_rhs(this->_value, other);
	if (c == 3){
		throw TypeError("Unsupported to compare.");
	}
	return (c != 2 && c <= 0) ? Boolean::True() : Boolean::False();
}

Object* Float::__equal__(Object* other){
	const int c = compare_float_rhs(this->_value, other);
	if (c == 3){
		// 不同类型直接判不等（对齐 Python: 1.5 == "x" -> False）。
		return Boolean::False();
	}
	return c == 0 ? Boolean::True() : Boolean::False();
}

Object* Float::__not_equal__(Object* other){
	const int c = compare_float_rhs(this->_value, other);
	if (c == 3){
		throw TypeError("Unsupported to compare.");
	}
	// NE 与 __equal__ 一致返回 Boolean（旧实现返回 Integer 1/0）。
	return c != 0 ? Boolean::True() : Boolean::False();
}

Object* Float::__greater_than__(Object* other){
	const int c = compare_float_rhs(this->_value, other);
	if (c == 3){
		throw TypeError("Unsupported to compare.");
	}
	return c == 1 ? Boolean::True() : Boolean::False();
}

Object* Float::__greater_equal__(Object* other){
	const int c = compare_float_rhs(this->_value, other);
	if (c == 3){
		throw TypeError("Unsupported to compare.");
	}
	return (c != 2 && c >= 0) ? Boolean::True() : Boolean::False();
}

// Float 全部方法的方法表（一元/算术/比较等魔术方法，native 为 nullptr）。
const std::vector<MethodEntry>& Float_method_table() {
	static const std::vector<MethodEntry> table = {
		{"__integer__",          nullptr},
		{"__float__",            nullptr},
		{"__string__",           nullptr},
		{"__raw_string__",       nullptr},
		{"__boolean__",          nullptr},
		{"__negation__",         nullptr},
		{"__addition__",         nullptr},
		{"__subtraction__",      nullptr},
		{"__multiplication__",   nullptr},
		{"__division__",         nullptr},
		{"__power__",            nullptr},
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

MethodTableFn Float::method_table() const {
	return Float_method_table;
}

Object* Float::__inspect__() {
	// 收集基类 members_ 名 + 方法表方法名 + 通用属性名，定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	for (const MethodEntry& e : Float_method_table()) collect_unique_name(names, e.name);
	for (const std::string& n : common_inspect_names()) collect_unique_name(names, n);
	return FixedList::New(names);
}

void Float::Initialize(){
	// 无常驻池（浮点值域大，池化无意义）；预留：类型级初始化钩子。
}

void Float::Finalize(){
	// 与 Initialize 对称，当前无资源需释放。
}

} // namespace Pycp
