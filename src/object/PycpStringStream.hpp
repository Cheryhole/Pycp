#ifndef PYCP_STRING_STREAM_HPP
#define PYCP_STRING_STREAM_HPP

#include "object/PycpObject.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpException.hpp"
#include "object/PycpMethodTable.hpp"

#include <cstdint>
#include <string>

namespace Pycp {

// =============================================================
// StringStream（sstream.StringStream）
//
// C++ `std::stringstream` 的 Pycp 等价物：一个**可变**的字符缓冲，
// 用 `<<` 运算符把任意对象的文本形式追加到流尾。
//
// 设计要点：
//   * 内部以 std::string 累积，append 均摊 O(1)——避免 pycp 侧用不可变
//     String 反复拼接的 O(n²)（这也是本类型必须是原生实现的根本原因）。
//   * `<<`（__left_shift__）**返回流自身**（Borrowed this），从而支持
//     `ss << "a" << 1 << "b"` 链式，与 C++ `operator<<` 返回 `ostream&` 一致。
//   * 接受任意对象：直接取其 `__string__()` 的文本；未返回 String 时抛 TypeError。
//   * 读取侧（`>>` 提取）本轮不做：Pycp 无引用传参，`ss >> x` 无法像 C++
//     那样写回调用方变量。
//   * 不持有任何 Object* 子引用（纯 std::string），故无需 foreach_ref 覆写。
//   * length() 为**字节数**（与 String::length 一致；UTF-8 多字节非字符数）。
// =============================================================
class PYCP_API StringStream : public Object {
private:
	std::string buf_;

public:
	StringStream();                              // 空流
	explicit StringStream(const std::string& init); // 以初始内容构造
	~StringStream() override;

	const char* get_name() const override { return "StringStream"; }

	// 只读访问（供方法表与 __string__ 使用）。
	const std::string& buffer() const { return buf_; }

	// 清空内容（供 clear() 方法使用）。
	void clear() { buf_.clear(); }

	// 写入：追加 rhs 的文本形式，返回自身（Borrowed）以支持链式。
	Object* __left_shift__(Object* rhs) override;

	// 通用方法分派（见 Object::method_table()）：返回 StringStream 方法表，
	// 使 `ss.str()` 等普通方法可经 __get_attribute__ 解析。
	// 注意：新增类型**必须**覆写 method_table()，否则方法不可见。
	MethodTableFn method_table() const override;

	// 字符串化：返回**新建**的 String（Owned）= 当前全部内容。
	// 与 String::__string__() 返回 this（Borrowed）相反，切勿混淆。
	Object* __string__() override;
	Object* __raw_string__() override;

	// 非空为 True（对齐空 String / List / Map 为假）。
	Object* __boolean__() override;

	// 身份语义：流对象按指针相等、可哈希。
	Object* __equal__(Object* other) override;
	Object* __not_equal__(Object* other) override;
	Object* __hash__() override;

	Object* __inspect__() override;
};

// 方法表（供 sstream 模块 set_type 注册）。
// 魔术方法项 native = nullptr（统一分派），必须罗列，否则 __inspect__
// 列不出、`ss.__left_shift__(x)` 也无法经属性访问解析。
const std::vector<MethodEntry>& StringStream_method_table();

// 类型萃取特化：StringStream（不可迭代、不可哈希）。
template <> struct TypeTraits<StringStream> {
	static constexpr PycpTypeId   id            = PycpTypeId::StringStream;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::None;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::None;
};

} // namespace Pycp

#endif // PYCP_STRING_STREAM_HPP
