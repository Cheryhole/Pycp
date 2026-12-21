#ifndef PYCP_STRING_HPP
#define PYCP_STRING_HPP

#include "object/PycpObject.hpp"
#include "object/PycpMethodTable.hpp"   // MethodEntry / MethodTableFn
#include <string>

namespace Pycp{

class PYCP_API String : public Object{
	private:
		std::string _value;

	public:
		String();
		String(const std::string&);
		String(String*);
		String(Object*);
		~String() override;

		std::string get_value() const;

		// 静态工厂：从 C 字符串构造 String（返回 Owned，refcount_=1；遇 NUL 截断，
		// 适用于 C API / 命令行等零结尾外部边界）。
		static Object* FromCString(const char* value);
		// 静态工厂：长度感知构造（二进制安全，保留内嵌 NUL；内部路径统一用此）。
		static Object* FromString(const std::string& value);
		// 静态工厂：给定字节缓冲区 + 长度构造（供 AOT 生成含 NUL 的字符串常量）。
		static Object* FromString(const char* data, std::size_t len);

		Object* __integer__() override;
		Object* __string__() override;
		// 原始字符串形式（repr）：返回带双引号并完整转义的新 String（Owned）。
		Object* __raw_string__() override;
		Object* __equal__(Object* other) override;
		// 值不等与字典序比较（对齐 Python：仅 String 之间可比较，跨类型抛 TypeError）。
		Object* __not_equal__(Object* other) override;
		Object* __less_than__(Object* other) override;
		Object* __less_equal__(Object* other) override;
		Object* __greater_than__(Object* other) override;
		Object* __greater_equal__(Object* other) override;
		Object* __boolean__() override;
		Object* __addition__(Object*) override;
		Object* __multiplication__(Object*) override;
		Object* __get_item__(Object* key) override;
	Object* __list__() override;
	Object* __iterator__() override;
	// 成员测试（`sub in s`）：子串语义（左操作数须为 String）。
	Object* __contains__(Object* value) override;
	Object* __inspect__() override;
	Object* __hash__() override;

	// 通用方法分派（见 Object::method_table()）：返回 String 方法表。
	MethodTableFn method_table() const override;

	static void Initialize();
		static void Finalize();

};

// 取对象的字符串形式（__string__）的值。借用语义：内部以 Incref/Decref
// 包围，不接管所有权（__string__ 可能返回 Borrowed 或 Owned）。
std::string AsString(Object*);

// 取对象的原始字符串形式（__raw_string__）的值。借用语义同上。
std::string AsRawString(Object*);

// CPython repr 风格转义：外层加双引号，转义 \\ 与 \"，把 \n / \r / \t 转成
// 可读形式，其余 < 0x20 与 0x7f 的字节写作 \xHH；>= 0x80 的字节原样保留
// （不破坏 UTF-8 中文）。
std::string EscapeForRepr(const std::string& value);

// String 全部方法（全部魔术方法）的唯一权威清单。
// 类型类注册（register_object）与实例 __inspect__ 均从它派生。
const std::vector<MethodEntry>& String_method_table();

// 类型萃取特化：String（str 族，无子类）。
template <> struct TypeTraits<String> {
	static constexpr PycpTypeId   id            = PycpTypeId::String;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::StringSubclass | PycpTypeFlag::Hashable | PycpTypeFlag::Iterable;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::None;
};

} // namespace Pycp

#endif // PYCP_STRING_HPP