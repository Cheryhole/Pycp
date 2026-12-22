#include "object/PycpDecimal.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpString.hpp"
#include "object/PycpException.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpMagic.hpp"   // collect_unique_name / common_inspect_names
#include "object/PycpFixedList.hpp"
#include "object/PycpNumeric.hpp"

#include <mpdecimal.h>

#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>

namespace Pycp {

namespace {

// ------------------------------------------------------------
// mpdecimal 上下文与生命周期管理
// ------------------------------------------------------------
// 默认上下文：精度 28 位有效数字（对齐 Python decimal.getcontext() 默认值），
// 舍入模式 ROUND_HALF_EVEN（mpd_maxcontext 默认）。加减乘在该精度内精确，
// 除法除不尽按上下文舍入。
// 注意：不能用 mpd_defaultcontext（其 prec=38、HALF_UP），需在 maxcontext
// 基础上覆盖精度。
mpd_context_t& dec_ctx(){
	static mpd_context_t ctx = []{
		mpd_context_t c;
		mpd_maxcontext(&c);
		c.prec = 28;
		return c;
	}();
	return ctx;
}

// 字符串构造上下文：不限制精度，保留输入有效数字与指数；运算仍使用 dec_ctx()。
mpd_context_t& dec_parse_ctx(){
	static mpd_context_t ctx = []{
		mpd_context_t c;
		mpd_maxcontext(&c);
		return c;
	}();
	return ctx;
}

mpd_t* dec_new(){
	mpd_t* d = mpd_qnew();
	if (d == nullptr){
		throw ValueError("Decimal allocation failed.");
	}
	return d;
}

void dec_free(mpd_t* d){
	if (d != nullptr) mpd_del(d);
}

// mpdecimal 临时对象的 RAII 句柄（DEC-002）：异常路径自动 mpd_del，
// 成功移交所有权时调用 release()。
struct MpdDeleter {
	void operator()(mpd_t* d) const {
		if (d != nullptr) mpd_del(d);
	}
};
using MpdHandle = std::unique_ptr<mpd_t, MpdDeleter>;

// 从 int64 构造（精确，无舍入）。
mpd_t* dec_from_i64(int64_t v){
	mpd_t* d = dec_new();
	uint32_t status = 0;
	mpd_qset_i64_exact(d, v, &status);
	// int64 全域可精确表示，理论上不会失败；防御性检查。
	if (status & MPD_Errors){
		dec_free(d);
		throw ValueError("Cannot construct Decimal from integer value.");
	}
	return d;
}

// 从字符串构造；解析失败抛 ValueError（对齐 Integer(const std::string&)）。
mpd_t* dec_from_string(const std::string& s){
	mpd_t* d = dec_new();
	uint32_t status = 0;
	mpd_qset_string(d, s.c_str(), &dec_parse_ctx(), &status);
	if (status & MPD_Errors){
		dec_free(d);
		throw ValueError("Invalid literal for decimal: \"" + s + "\"");
	}
	return d;
}

// 从 double 构造：以 "%.17g"（17 位有效数字，可保证 double 往返，但**不是
// 最短表示**）经字符串导入；libmpdec 的 C API 不提供直接的 double 转换。
mpd_t* dec_from_double(double v){
	char buf[64];
	std::snprintf(buf, sizeof(buf), "%.17g", v);
	return dec_from_string(buf);
}

// 科学计数法字符串（调用方负责 mpd_free 释放）。
char* dec_sci(const mpd_t* d){
	return mpd_to_sci(d, 0);
}

// 统一的结果状态检查：除零与运算错误转为 Pycp 异常；舍入（Inexact/Rounded）
// 属正常行为，不报错。
void dec_check_status(uint32_t status, const char* op){
	if (status & MPD_Division_by_zero){
		throw ValueError("Division by zero.");
	}
	if (status & MPD_Errors){
		throw ValueError(std::string("Decimal ") + op + " failed.");
	}
}

// 二元算术辅助：op(a, b) -> result（结果已按上下文 finalize）。
using DecOp = void (*)(mpd_t*, const mpd_t*, const mpd_t*,
                       const mpd_context_t*, uint32_t*);

Object* dec_binop(const mpd_t* a, const mpd_t* b, DecOp op, const char* opname){
	MpdHandle r(dec_new());
	uint32_t status = 0;
	op(r.get(), a, b, &dec_ctx(), &status);
	dec_check_status(status, opname); // 抛异常时 r 由 RAII 释放
	return New<Decimal>(r.release());
}

// mpd_qcmp 返回 -1/0/1；NaN 参与比较时返回 INT_MAX 并置
// MPD_Invalid_operation（无序）。
constexpr int DEC_CMP_UNORDERED = INT_MAX;

// 三方比较：返回 -1/0/1；NaN 参与比较时返回 2（无序），与 Float 侧
// compare_float_rhs 的约定一致，所有有序比较据此返回 False，EQ/NE 分别
// 为 False/True，而不是抛 ValueError。
int dec_compare(const mpd_t* a, const mpd_t* b){
	if (mpd_isnan(a) || mpd_isnan(b)) return DEC_CMP_UNORDERED;
	uint32_t status = 0;
	int r = mpd_qcmp(a, b, &status);
	if (r == DEC_CMP_UNORDERED || (status & MPD_Errors)){
		return DEC_CMP_UNORDERED;
	}
	return r;
}

} // anonymous namespace

// ------------------------------------------------------------
// 构造 / 析构
// ------------------------------------------------------------
Decimal::Decimal() : Decimal(INT64_C(0)){}

Decimal::Decimal(const std::string& value) : Object("Decimal"){
	set_type_info(PycpTypeId::Decimal, PycpTypeFlag::Hashable);
	this->_value = dec_from_string(value);
}

Decimal::Decimal(int64_t value) : Object("Decimal"){
	set_type_info(PycpTypeId::Decimal, PycpTypeFlag::Hashable);
	this->_value = dec_from_i64(value);
}

Decimal::Decimal(double value) : Object("Decimal"){
	set_type_info(PycpTypeId::Decimal, PycpTypeFlag::Hashable);
	this->_value = dec_from_double(value);
}

Decimal::Decimal(Decimal* value) : Object("Decimal"){
	set_type_info(PycpTypeId::Decimal, PycpTypeFlag::Hashable);
	if (value == nullptr){
		throw TypeError("Cannot construct Decimal from null object.");
	}
	this->_value = dec_new();
	uint32_t status = 0;
	mpd_qcopy(this->_value, value->_value, &status);
	if (status & MPD_Errors){
		dec_free(this->_value);
		this->_value = nullptr;
		throw ValueError("Cannot construct Decimal from Decimal object.");
	}
}

Decimal::Decimal(Object* obj) : Object("Decimal"){
	set_type_info(PycpTypeId::Decimal, PycpTypeFlag::Hashable);
	if (obj == nullptr){
		throw TypeError("Cannot construct Decimal from null object.");
	}
	// 经 __string__ 拿到文本形式再解析（Integer/String/Float 通用，
	// 对齐 Python Decimal(obj) 的 str(obj) 语义）。
	// 注意所有权：String::__string__ 返回 Borrowed（this），其余类型返回
	// Owned（New<String>）。String 入口直接取值，避免误 Decref 常量池
	// 对象（LOAD_CONST 推入的字符串为借用引用）。
	if (IsString(obj)){
		this->_value = dec_from_string(static_cast<String*>(obj)->get_value());
		return;
	}
	Object* s = obj->__string__();
	if (s == nullptr){
		throw TypeError("Cannot construct Decimal from object without string representation.");
	}
	// 非 self 的返回值由本构造负责释放（OWN-001），self 借用不可 Decref。
	if (dynamic_cast<String*>(s) == nullptr){
		if (s != obj) Decref(s);
		throw TypeError("__string__ did not return a String object.");
	}
	std::string text = static_cast<String*>(s)->get_value();
	if (s != obj) Decref(s);
	this->_value = dec_from_string(text);
}

Decimal::~Decimal(){
	dec_free(this->_value);
	this->_value = nullptr;
}

// 内部构造：接管 mpd_t 所有权（refcount_=1，Owned）。
Decimal::Decimal(mpd_t* value) : Object("Decimal"){
	set_type_info(PycpTypeId::Decimal, PycpTypeFlag::Hashable);
	this->_value = value;
}

const mpd_t* Decimal::get_value() const{
	return this->_value;
}

double Decimal::to_double() const{
	char* s = dec_sci(this->_value);
	if (s == nullptr) return 0.0;
	double v = std::strtod(s, nullptr);
	mpd_free(s);
	return v;
}

int Decimal::compare_double(double d) const{
	if (std::isnan(d) || mpd_isnan(this->_value)) return 2;
	const bool self_inf = mpd_isinfinite(this->_value) != 0;
	const bool d_inf = std::isinf(d);
	if (self_inf || d_inf){
		if (self_inf && d_inf){
			const bool self_neg = mpd_isnegative(this->_value) != 0;
			const bool d_neg = d < 0;
			if (self_neg == d_neg) return 0;
			return self_neg ? -1 : 1;
		}
		if (self_inf) return mpd_isnegative(this->_value) ? -1 : 1;
		return d > 0 ? -1 : 1;
	}
	// 有限值：把 double 按 17 位有效数字十进制表示（可保证往返、非最短）
	// 转为 Decimal 后精确比较
	char buf[64];
	std::snprintf(buf, sizeof(buf), "%.17g", d);
	MpdHandle rhs(dec_from_string(buf));
	return dec_compare(this->_value, rhs.get());
}

std::string Decimal::to_string() const{
	char* s = dec_sci(this->_value);
	std::string out(s);
	mpd_free(s);
	return out;
}

Object* Decimal::FromString(const std::string& value){
	return New<Decimal>(value);
}

// ------------------------------------------------------------
// 转换 / 一元运算
// ------------------------------------------------------------
Object* Decimal::__integer__(){
	uint32_t status = 0;
	int64_t v = mpd_qget_i64(this->_value, &status);
	if (status & MPD_Errors){
		throw ValueError("Cannot convert Decimal to Integer: value out of range.");
	}
	return Integer::FromLong(v);
}

Object* Decimal::__float__(){
	return New<Float>(this->to_double());
}

Object* Decimal::__string__(){
	return New<String>(this->to_string());
}

Object* Decimal::__raw_string__(){
	return __string__();
}

Object* Decimal::__hash__(){
	// 统一数值哈希：整数值与 Integer/Float 一致；非整数按 double 位模式混合
	// （与 Decimal/Float 通过 to_double 比较的相等路径保持一致，MAP-001）。
	return Integer::FromLong(numeric_hash(this));
}

Object* Decimal::__boolean__(){
	// 非零为 True，零为 False（NaN 为真，与 Python 一致）。
	return mpd_iszero(this->_value) ? Boolean::False() : Boolean::True();
}

Object* Decimal::__negation__(){
	MpdHandle r(dec_new());
	uint32_t status = 0;
	mpd_qcopy_negate(r.get(), this->_value, &status);
	dec_check_status(status, "negation");
	return New<Decimal>(r.release());
}

// ------------------------------------------------------------
// 二元算术
// ------------------------------------------------------------
// 右操作数数值提升辅助：
//   Integer / Boolean -> 精确 int64 路径
//   Decimal           -> 本类型路径
//   Float             -> 提升为 Float 结果（Decimal 转 double，有精度损失）
enum class DecRhs { kNone, kDecimal, kInteger, kFloat };

static DecRhs classify_rhs(Object* other, const mpd_t** dec, int64_t* i){
	if (other == nullptr) return DecRhs::kNone;
	if (IsExact<Decimal>(other)){
		*dec = static_cast<Decimal*>(other)->get_value();
		return DecRhs::kDecimal;
	}
	if (IsInteger(other)){
		*i = static_cast<Integer*>(other)->get_value();
		return DecRhs::kInteger;
	}
	if (IsExact<Float>(other)){
		return DecRhs::kFloat;
	}
	return DecRhs::kNone;
}

Object* Decimal::__addition__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: return dec_binop(this->_value, d, mpd_qadd, "addition");
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			return dec_binop(this->_value, b.get(), mpd_qadd, "addition");
		}
		case DecRhs::kFloat:
			return New<Float>(this->to_double() + static_cast<Float*>(other)->get_value());
		default:
			throw TypeError("Unsupported to add.");
	}
}

Object* Decimal::__subtraction__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: return dec_binop(this->_value, d, mpd_qsub, "subtraction");
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			return dec_binop(this->_value, b.get(), mpd_qsub, "subtraction");
		}
		case DecRhs::kFloat:
			return New<Float>(this->to_double() - static_cast<Float*>(other)->get_value());
		default:
			throw TypeError("Unsupported to subtract.");
	}
}

Object* Decimal::__multiplication__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: return dec_binop(this->_value, d, mpd_qmul, "multiplication");
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			return dec_binop(this->_value, b.get(), mpd_qmul, "multiplication");
		}
		case DecRhs::kFloat:
			return New<Float>(this->to_double() * static_cast<Float*>(other)->get_value());
		default:
			throw TypeError("Unsupported to multiply.");
	}
}

Object* Decimal::__division__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: return dec_binop(this->_value, d, mpd_qdiv, "division");
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			return dec_binop(this->_value, b.get(), mpd_qdiv, "division");
		}
		case DecRhs::kFloat: {
			double rf = static_cast<Float*>(other)->get_value();
			if (rf == 0.0){
				throw ValueError("Division by zero.");
			}
			return New<Float>(this->to_double() / rf);
		}
		default:
			throw TypeError("Unsupported to divide.");
	}
}

Object* Decimal::__power__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: return dec_binop(this->_value, d, mpd_qpow, "power");
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			return dec_binop(this->_value, b.get(), mpd_qpow, "power");
		}
		case DecRhs::kFloat:
			return New<Float>(std::pow(this->to_double(), static_cast<Float*>(other)->get_value()));
		default:
			throw TypeError("Unsupported to power.");
	}
}

// ------------------------------------------------------------
// 比较运算（返回 Owned Boolean）
// ------------------------------------------------------------
Object* Decimal::__less_than__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: return dec_compare(this->_value, d) < 0 ? Boolean::True() : Boolean::False();
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			bool r = dec_compare(this->_value, b.get()) < 0;
			return r ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kFloat:
			return this->compare_double(static_cast<Float*>(other)->get_value()) == -1
				? Boolean::True() : Boolean::False();
		default:
			throw TypeError("Unsupported to compare.");
	}
}

Object* Decimal::__less_equal__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: {
			const int c = dec_compare(this->_value, d);
			return (c != DEC_CMP_UNORDERED && c <= 0) ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			const int c = dec_compare(this->_value, b.get());
			bool r = (c != DEC_CMP_UNORDERED && c <= 0);
			return r ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kFloat: {
			const int c = this->compare_double(static_cast<Float*>(other)->get_value());
			return (c != 2 && c <= 0) ? Boolean::True() : Boolean::False();
		}
		default:
			throw TypeError("Unsupported to compare.");
	}
}

Object* Decimal::__equal__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: {
			return dec_compare(this->_value, d) == 0
				? Boolean::True() : Boolean::False();
		}
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			bool r = (dec_compare(this->_value, b.get()) == 0);
			return r ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kFloat:
			return this->compare_double(static_cast<Float*>(other)->get_value()) == 0
				? Boolean::True() : Boolean::False();
		default:
			// 不同类型直接判不等（对齐 Python: Decimal("1") == "x" -> False）。
			return Boolean::False();
	}
}

Object* Decimal::__not_equal__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		// NE 与 __equal__ 一致返回 Boolean（旧实现返回 Integer 1/0）。
		case DecRhs::kDecimal: {
			return dec_compare(this->_value, d) != 0 ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			bool r = (dec_compare(this->_value, b.get()) != 0);
			return r ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kFloat:
			return this->compare_double(static_cast<Float*>(other)->get_value()) != 0
				? Boolean::True() : Boolean::False();
		default:
			throw TypeError("Unsupported to compare.");
	}
}

Object* Decimal::__greater_than__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: return dec_compare(this->_value, d) > 0 ? Boolean::True() : Boolean::False();
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			bool r = dec_compare(this->_value, b.get()) > 0;
			return r ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kFloat:
			return this->compare_double(static_cast<Float*>(other)->get_value()) == 1
				? Boolean::True() : Boolean::False();
		default:
			throw TypeError("Unsupported to compare.");
	}
}

Object* Decimal::__greater_equal__(Object* other){
	const mpd_t* d; int64_t i;
	switch (classify_rhs(other, &d, &i)){
		case DecRhs::kDecimal: {
			const int c = dec_compare(this->_value, d);
			return (c != DEC_CMP_UNORDERED && c >= 0) ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kInteger: {
			MpdHandle b(dec_from_i64(i));
			const int c = dec_compare(this->_value, b.get());
			bool r = (c != DEC_CMP_UNORDERED && c >= 0);
			return r ? Boolean::True() : Boolean::False();
		}
		case DecRhs::kFloat: {
			const int c = this->compare_double(static_cast<Float*>(other)->get_value());
			return (c != 2 && c >= 0) ? Boolean::True() : Boolean::False();
		}
		default:
			throw TypeError("Unsupported to compare.");
	}
}

// Decimal 全部方法的方法表（一元/算术/比较等魔术方法，native 为 nullptr）。
const std::vector<MethodEntry>& Decimal_method_table() {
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

MethodTableFn Decimal::method_table() const {
	return Decimal_method_table;
}

Object* Decimal::__inspect__() {
	// 收集基类 members_ 名 + 方法表方法名 + 通用属性名，定型为 FixedList。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	for (const MethodEntry& e : Decimal_method_table()) collect_unique_name(names, e.name);
	for (const std::string& n : common_inspect_names()) collect_unique_name(names, n);
	return FixedList::New(names);
}

void Decimal::Initialize(){
	// mpdecimal 无需全局初始化；预留：上下文/陷阱配置钩子。
}

void Decimal::Finalize(){
	// 与 Initialize 对称，当前无资源需释放。
}

} // namespace Pycp
