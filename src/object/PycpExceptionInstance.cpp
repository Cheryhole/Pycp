#include "object/PycpExceptionInstance.hpp"

#include "object/PycpClass.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpString.hpp"
#include "object/PycpGC.hpp"
#include "abi/PycpABI.hpp"

#include <utility>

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
bool ChainContains(const std::vector<std::string>& chain, const std::string& name) {
	for (const std::string& n : chain) {
		if (n == name) return true;
	}
	return false;
}

// 沿普通 Class 的 parent 链收集异常类型名；链中必须出现 Exception 或某个
// 内置异常名，否则不是异常类。遇到内置异常时直接用统一层级表补齐父链。
std::vector<std::string> UserExceptionChain(Class* cls) {
	std::vector<std::string> chain;
	Class* cur = cls;
	while (cur != nullptr) {
		const std::string name = cur->get_name();
		if (name.empty() || name == "Object" || ChainContains(chain, name)) break;
		chain.push_back(name);
		if (name == "Exception") return chain;
		if (IsBuiltinExceptionName(name)) {
			for (const std::string& n : BuiltinExceptionChain(name)) {
				if (!ChainContains(chain, n)) chain.push_back(n);
			}
			return chain;
		}
		cur = cur->get_parent();
	}
	return {};
}

bool HasCustomString(Class* cls) {
	for (Class* c = cls; c != nullptr; c = c->get_parent()) {
		if (c->find_method("__string__") != nullptr) return true;
	}
	return false;
}

std::string ObjectMessage(Object* raw) {
	if (raw == nullptr || raw == None::instance) return "";
	Object* text = raw->__string__();
	std::string msg;
	if (text != nullptr && IsString(text)) msg = AsString(text);
	if (text != nullptr && text != raw) Decref(text);
	return msg;
}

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
                                     const std::string& traceback_text,
                                     std::vector<std::string> type_chain)
		: Object("Exception"), error_type_(type), message_(message),
		  traceback_text_(traceback_text),
		  type_chain_(type_chain.empty() ? BuiltinExceptionChain(type)
		                                 : std::move(type_chain)) {
	// 成员通过 members_ 暴露给脚本侧（e.type / e.message / e.file / e.line）。
	// 写入时对象为 Owned（refcount_ 1），Object 析构统一 Decref members_ 中的值。
	members_["type"] = String::FromString(error_type_);
	members_["message"] = String::FromString(message_);
	members_["file"] = String::FromString(file);
	members_["line"] = Integer::FromLong(line);
}

Object* ExceptionInstance::__string__() {
	return String::FromString(message_);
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
	return String::FromString(text);
}

Object* MakeExceptionInstance(const Exception& e) {
	return New<ExceptionInstance>(e.error_name(),
	                              StripTypePrefix(e.error_name(), e.what()),
	                              e.file, e.lineno,
	                              FormatTraceback(e.traceback), e.type_chain);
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

	std::string name;
	std::string message;
	std::vector<std::string> chain;
	if (ExceptionInstance* ei = dynamic_cast<ExceptionInstance*>(inst)) {
		name = ei->error_type();
		message = ei->message();
		chain = ei->type_chain();
	} else if (Instance* user = dynamic_cast<Instance*>(inst)) {
		chain = UserExceptionChain(user->get_class());
		if (chain.empty()) {
			const std::string got = inst->type_name();
			Decref(inst);
			throw TypeError(file, line,
			                "exceptions must derive from Exception, got '" + got + "'.");
		}
		name = chain.front();
		Object* field = Pycp::GetAttr(user, "message");  // Owned / nullptr
		if (field != nullptr && field != None::instance) {
			message = ObjectMessage(field);
			Decref(field);
		} else if (field != nullptr) {
			Decref(field);
		} else if (HasCustomString(user->get_class())) {
			message = ObjectMessage(user);
		}
	} else {
		const std::string got = inst->type_name();
		Decref(inst);
		throw TypeError(file, line,
		                "exceptions must derive from Exception, got '" + got + "'.");
	}

	Decref(inst);
	Exception e(name, file, line, name + ": " + message);
	e.type_chain = std::move(chain);
	throw e;
}

} // namespace Pycp
