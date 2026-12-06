#include "object/PycpExceptionInstance.hpp"

#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpGC.hpp"
#include "abi/PycpABI.hpp"

namespace Pycp {

namespace {

// 剥离 "<Type>: " 前缀：内置错误的消息都带类型前缀（见 PycpException.hpp），
// 脚本侧 `e.message` 只应看到纯文本。
std::string StripTypePrefix(const std::string& type, const std::string& msg) {
	const std::string prefix = type + ": ";
	if (msg.compare(0, prefix.size(), prefix) == 0) {
		return msg.substr(prefix.size());
	}
	return msg;
}

// 把回溯帧格式化为 Python 风格文本（最外层在前）。异常展开时帧按
// 「内层先入列」顺序追加，故此处逆序输出。
std::string FormatTraceback(const std::vector<Exception::TraceFrame>& frames) {
	std::string out;
	for (std::size_t i = frames.size(); i > 0; --i) {
		const Exception::TraceFrame& f = frames[i - 1];
		out += "  File \"" + f.file + "\", line " + std::to_string(f.line) +
		       ", in " + (f.func.empty() ? std::string("<module>") : f.func) + "\n";
	}
	return out;
}

} // anonymous namespace

ExceptionInstance::ExceptionInstance(const std::string& type,
                                     const std::string& message,
                                     const std::string& file, int line,
                                     const std::string& traceback_text)
		: Object("Exception"), error_type_(type), message_(message),
		  traceback_text_(traceback_text) {
	// 成员通过 members_ 暴露给脚本侧（e.type / e.message / e.file / e.line）。
	// 写入时对象为 Owned（refcount 1），Object 析构统一 Decref members_ 中的值。
	members_["type"] = String::FromCString(error_type_.c_str());
	members_["message"] = String::FromCString(message_.c_str());
	members_["file"] = String::FromCString(file.c_str());
	members_["line"] = Integer::FromLong(line);
}

Object* ExceptionInstance::__string__() {
	return String::FromCString(message_.c_str());
}

Object* ExceptionInstance::__raw_string__() {
	// repr(e)：ValueError('bad input')，与 Python 的可读形式一致。
	// 消息中的单引号做简单转义，避免 repr 不可再次读取。
	std::string quoted;
	for (const char c : message_) {
		if (c == '\'') {
			quoted += "\\'";
		} else {
			quoted += c;
		}
	}
	const std::string text = error_type_ + "('" + quoted + "')";
	return String::FromCString(text.c_str());
}

Object* MakeExceptionInstance(const Exception& e) {
	return New<ExceptionInstance>(e.error_name(),
	                              StripTypePrefix(e.error_name(), e.what()),
	                              e.file, e.lineno,
	                              FormatTraceback(e.traceback));
}

[[noreturn]] void RaiseFromInstance(Object* inst, const std::string& file, int line) {
	if (inst == nullptr) {
		throw TypeError(file, line, "cannot throw a null exception object.");
	}

	// 可调用对象（Class / Function）：无参调用一次，期望得到异常实例。
	if ((inst->type_flags() & PycpTypeFlag::Callable) != PycpTypeFlag::None) {
		Object* made = Call(inst, nullptr, 0);
		if (made != inst) Decref(inst); // 调用方移交的引用由本函数消费
		inst = made;
	}

	ExceptionInstance* ei = dynamic_cast<ExceptionInstance*>(inst);
	if (ei == nullptr) {
		const std::string got = inst->type_name();
		Decref(inst);
		throw TypeError(file, line,
		                "exceptions must derive from Exception, got '" + got + "'.");
	}

	// 统一抛基类 Exception 并显式带上类型名：catch 按 error_name() 匹配，
	// 因此 VM 与 AOT 都无需 instanceof 具体 C++ 子类。
	const std::string name = ei->error_type();
	const std::string message = ei->message();
	Decref(inst);
	throw Exception(name, file, line, name + ": " + message);
}

} // namespace Pycp
