#ifndef PYCP_EXCEPTION_INSTANCE_HPP
#define PYCP_EXCEPTION_INSTANCE_HPP

// =============================================================
// Pycp 侧的异常实例（脚本可见对象）
// -------------------------------------------------------------
// 三处用到同一个表示，保证 VM 与 AOT 语义一致：
//   1) `catch <T> as e` 的绑定对象（e.type / e.message / e.file / e.line）；
//   2) `throw pycp.ValueError("bad")` 的实参（pycp 模块的异常构造器产物）；
//   3) 解释器把内部 C++ 异常下发给 catch 子句时的载荷。
//
// 注意：C++ 侧仍沿用既有 `Pycp::Exception` 体系（低侵入路线），本类只做
// 「异常 → 脚本对象」的载体，不参与堆栈展开。
// =============================================================

#include "object/PycpObject.hpp"
#include "object/PycpException.hpp"

namespace Pycp {

class PYCP_API ExceptionInstance : public Object {
	public:
		// type    : 异常类型名（"ValueError" 等，用于 catch 按名匹配）
		// message : 不含 "<Type>: " 前缀的纯消息文本
		// file/line: 抛出位置（未知时为空 / -1）
		ExceptionInstance(const std::string& type, const std::string& message,
		                  const std::string& file = "", int line = -1,
		                  const std::string& traceback_text = "",
		                  std::vector<std::string> type_chain = {},
		                  Class* logical_type = nullptr);
		~ExceptionInstance() override;

		const std::string& error_type() const { return error_type_; }
		const std::string& message() const { return message_; }
		const std::vector<std::string>& type_chain() const { return type_chain_; }
		bool matches_type(const std::string& want) const {
			return ExceptionChainMatches(type_chain_, want);
		}
		// 完整点分路径匹配（类身份 + 继承链，见 abi/PycpABI.cpp）。
		bool matches_type_path(const std::string& path) const;
		// 已格式化的回溯帧文本（每帧一行 "  File ..."，最外层在前）；
		// 空表示无回溯信息（`try!` 输出时不打印 Traceback 标题）。
		const std::string& traceback_text() const { return traceback_text_; }

		// str(e) -> 消息本身；repr(e) -> ValueError('msg')（与 Python 一致）。
		Object* __string__() override;
		Object* __raw_string__() override;

		// 脚本层实际异常类型（Owned 成员）；不暴露 Runtime 包装类型。
		Class* get_type_class() override;
		Class* logical_type_class() const { return logical_type_; }
		void foreach_ref(const std::function<void(Object*)>& visit) override;

	private:
		std::string error_type_;
		std::string message_;
		std::string traceback_text_;
		std::vector<std::string> type_chain_;
		Class* logical_type_ = nullptr;
};

// 由 C++ 异常构造脚本侧实例（Owned：调用方负责 Decref）。
// 消息中的 "<Type>: " 前缀会被剥离，`e.message` 得到干净文本。
PYCP_API Object* MakeExceptionInstance(const Exception& e);

// 把脚本侧对象转成 C++ 异常并抛出（不返回）：
//   - ExceptionInstance : 按其 type 重建异常（保留用户消息）；
//   - 可调用对象（Class/Function）：无参调用一次，期望得到 ExceptionInstance
//     （对齐 `throw ValueError` 这类「传类即实例化」写法）；
//   - 其他对象          : 抛 TypeError（与 Python 的 “exceptions must derive
//                         from BaseException” 对齐）。
//
// 所有权约定：调用方移交 1 个引用（Owned，通常是刚从值栈弹出的对象），
// 本函数在所有路径上消费该引用（包括抛出路径），调用方不得再 Decref。
[[noreturn]] PYCP_API void RaiseFromInstance(Object* inst,
                                             const std::string& file, int line);

} // namespace Pycp

#endif // PYCP_EXCEPTION_INSTANCE_HPP
