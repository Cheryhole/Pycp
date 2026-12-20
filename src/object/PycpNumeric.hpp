#ifndef PYCP_NUMERIC_HPP
#define PYCP_NUMERIC_HPP

// =============================================================
// 数值族统一语义（Boolean / Integer / Float / Decimal）
// -------------------------------------------------------------
//   - is_numeric_object : 是否属于数值族
//   - numeric_equal     : 跨类型相等（保证 a == b 时哈希一致）
//   - numeric_hash      : 统一哈希（int64_t，经 Integer 返回）
//   - compare_int64_double / compare_double_int64 :
//     精确比较 int64 与 double（不把整数转 double，避免 53 位精度丢失）；
//     返回 -1/0/1，2 表示无序（NaN 参与比较）。
// =============================================================

#include "object/PycpObject.hpp"

#include <cstdint>

namespace Pycp {

bool is_numeric_object(Object* o);
// NaN 判定（Float/Decimal；Integer 恒 false）。用于比较入口优先于身份短路。
bool is_numeric_nan(Object* o);
bool numeric_equal(Object* a, Object* b);
int64_t numeric_hash(Object* o);

// 精确比较 int64 与 double：-1 表示 i < d，0 表示相等，1 表示 i > d；
// 2 表示无序（d 为 NaN）。
int compare_int64_double(int64_t i, double d);
int compare_double_int64(double d, int64_t i);

} // namespace Pycp

#endif // PYCP_NUMERIC_HPP
