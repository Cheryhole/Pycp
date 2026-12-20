#include "object/PycpNumeric.hpp"

#include "object/PycpBoolean.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpInteger.hpp"

#include <mpdecimal.h>

#include <cmath>
#include <cstring>

namespace Pycp {

namespace {

// 64 位混合（splitmix64 终混）：double 位模式 -> 稳定的 int64 哈希。
std::int64_t mix_bits(std::uint64_t x) {
	x += 0x9e3779b97f4a7c15ULL;
	x = (x ^ (x >> 30)) * 0xbf58476d1ce4e5b9ULL;
	x = (x ^ (x >> 27)) * 0x94d049bb133111ebULL;
	x = x ^ (x >> 31);
	return static_cast<std::int64_t>(x);
}

// double 哈希：
//   - 0.0 / -0.0 -> 0（数值相等）；
//   - int64 范围内可精确表示的整数值 -> 整数本身（与 Integer/Decimal 整数值一致）；
//   - 其余（小数、超范围、Inf、NaN）-> 位模式混合 / 固定常量。
std::int64_t hash_double(double d) {
	if (std::isnan(d)) return 0x7ff8000000000000LL;
	if (std::isinf(d)) {
		return d > 0 ? 0x7ff0000000000000LL : -0x7ff0000000000000LL;
	}
	if (d == 0.0) return 0;
	// [-2^63, 2^63) 内的整数值：直接取整数值。
	if (std::trunc(d) == d &&
	    d >= -9223372036854775808.0 && d < 9223372036854775808.0) {
		return static_cast<std::int64_t>(d);
	}
	std::uint64_t bits = 0;
	std::memcpy(&bits, &d, sizeof(bits));
	return mix_bits(bits);
}

std::int64_t hash_decimal(const Decimal* dec) {
	const mpd_t* d = dec->get_value();
	if (d != nullptr && mpd_isinteger(d)) {
		uint32_t status = 0;
		std::int64_t v = mpd_qget_i64(d, &status);
		if ((status & MPD_Errors) == 0) return v;
	}
	return hash_double(dec->to_double());
}

} // anonymous namespace

bool is_numeric_object(Object* o) {
	if (o == nullptr) return false;
	return dynamic_cast<Integer*>(o) != nullptr ||
	       dynamic_cast<Float*>(o) != nullptr ||
	       dynamic_cast<Decimal*>(o) != nullptr;
}

bool is_numeric_nan(Object* o) {
	if (o == nullptr) return false;
	if (auto* f = dynamic_cast<Float*>(o)) {
		return std::isnan(f->get_value());
	}
	if (auto* d = dynamic_cast<Decimal*>(o)) {
		return mpd_isnan(d->get_value()) != 0;
	}
	return false;
}

bool numeric_equal(Object* a, Object* b) {
	if (a == nullptr || b == nullptr) return a == b;
	// 数值族各类型都实现了对称的跨类型 __equal__（Boolean 继承 Integer）。
	return object_equal(a, b);
}

std::int64_t numeric_hash(Object* o) {
	if (o == nullptr) return 0;
	if (auto* i = dynamic_cast<Integer*>(o)) {
		// Boolean 继承 Integer，get_value() 即 0/1。
		return i->get_value();
	}
	if (auto* f = dynamic_cast<Float*>(o)) {
		return hash_double(f->get_value());
	}
	if (auto* d = dynamic_cast<Decimal*>(o)) {
		return hash_decimal(d);
	}
	return 0;
}

int compare_int64_double(std::int64_t i, double d) {
	if (std::isnan(d)) return 2;
	if (std::isinf(d)) return d > 0.0 ? -1 : 1;
	// 2^63 = 9223372036854775808.0 与 -2^63 = -9223372036854775808.0
	// 均可被 double 精确表示；INT64_MAX = 2^63 - 1 < 2^63。
	constexpr double kMin = -9223372036854775808.0;
	constexpr double kMax = 9223372036854775808.0;
	if (d < kMin) return 1;   // d < INT64_MIN <= i
	if (d >= kMax) return -1; // d >= 2^63 > INT64_MAX >= i
	const double ip = std::trunc(d);
	const std::int64_t di = static_cast<std::int64_t>(ip); // 范围内安全
	if (i < di) return -1;
	if (i > di) return 1;
	const double frac = d - ip; // 与 d 同号的小数部分
	if (frac > 0.0) return -1;
	if (frac < 0.0) return 1;
	return 0;
}

int compare_double_int64(double d, std::int64_t i) {
	if (std::isnan(d)) return 2;
	const int c = compare_int64_double(i, d);
	if (c == 2) return 2;
	return -c;
}

} // namespace Pycp
