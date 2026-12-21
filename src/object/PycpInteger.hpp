#ifndef PYCP_INTEGER_HPP
#define PYCP_INTEGER_HPP

// 小整数池：缓存 [0, PYCP_INTEGER_INSTANCES) 的 Integer 对象。
// instances[0] == 0、instances[1] == 1 的索引映射是全仓约定（Boolean /
// Float / Decimal / File / None 等直接取这两个槽），不可改变；扩大池只需
// 增大上界。FromLong 命中池可显著降低整数密集循环的装箱开销。
#define PYCP_INTEGER_INSTANCES 257

#include "object/PycpObject.hpp"
#include "object/PycpMethodTable.hpp"   // MethodEntry / MethodTableFn
#include <cstdint>
#include <string>

namespace Pycp{

// 真值判定（实现于 ABI，统一经 __boolean__；此处前置声明以避免头文件循环）。
PYCP_API bool IsFalse(Object* v);

class PYCP_API Integer : public Object{
	private:
		int64_t _value;

	public:
		Integer();
		Integer(int64_t);
		Integer(const std::string&);
		Integer(Integer*);
		Integer(Object*);
		~Integer() override;

		int64_t get_value() const;

		// 静态工厂：从 long long 构造 Integer（返回 Owned，refcount_=1）。
		static Object* FromLong(long long value);

		Object* __integer__() override;
		// 浮点转换：Integer 提升为 Float（double）。
		Object* __float__() override;
		Object* __string__() override;
		// repr：与 __string__ 一致（数值不带引号）。经虚分派，Boolean 覆写的
		// __string__（True/False）同样生效。
		Object* __raw_string__() override;
		Object* __boolean__() override;
		Object* __negation__() override;
		Object* __addition__(Object*) override;
		Object* __subtraction__(Object*) override;
		Object* __multiplication__(Object*) override;
		Object* __division__(Object*) override;
		Object* __power__(Object*) override;
		Object* __left_shift__(Object*) override;
		Object* __right_shift__(Object*) override;
		Object* __or__(Object*) override;
		Object* __xor__(Object*) override;
		Object* __and__(Object*) override;

		// 比较运算符：仅支持同类型 Integer，返回 Owned Boolean。
		Object* __less_than__(Object*) override;
		Object* __less_equal__(Object*) override;
		Object* __equal__(Object*) override;
		Object* __not_equal__(Object*) override;
		Object* __greater_than__(Object*) override;
		Object* __greater_equal__(Object*) override;
		Object* __inspect__() override;
		Object* __hash__() override;

		// 通用方法分派：返回 Integer 方法表（Boolean 继承复用）。
		MethodTableFn method_table() const override;

		static void Initialize();
		static void Finalize();
		// default constructed for commonly used integers, count from 0, [0] -> 0, [1] -> 1, [2] -> 2, ...
		static Integer* instances[PYCP_INTEGER_INSTANCES];
};

// Integer 全部方法（一元/算术/比较等魔术方法）的唯一权威清单。
// Boolean 继承 Integer，复用同一方法表。
const std::vector<MethodEntry>& Integer_method_table();

// 严格十进制整数解析（INT-002）：可选 +/−，至少一位十进制数字，整串必须被
// 消费；拒绝空串、前后空白、尾随字符、进制前缀。失败抛 ValueError。
int64_t ParseIntegerStrict(const std::string& value);

// 类型萃取特化：Integer（int 族，Boolean 是其子类）。
template <> struct TypeTraits<Integer> {
	static constexpr PycpTypeId   id            = PycpTypeId::Integer;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::IntegerSubclass | PycpTypeFlag::Hashable;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::IntegerSubclass;
};

} // namespace Pycp

// 对象相等判定辅助：调用 a->__equal__(b)，按 Pycp 真值协议解释返回值后
// 释放临时结果（避免每次比较泄漏，也避免用户返回非 Integer 时错误强转）。
// 放在 Integer 完整类型可见处定义，调用方无需手动 Decref。
inline bool Pycp::object_equal(Pycp::Object* a, Pycp::Object* b) {
	Pycp::Object* r = a->__equal__(b);
	if (r == nullptr) return false;
	const bool eq = !IsFalse(r);
	Pycp::Decref(r);
	return eq;
}

#endif //PYCP_INTEGER_HPP