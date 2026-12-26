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
                                     std::vector<std::string> type_chain,
                                     Class* logical_type)
		: Object("Exception"), error_type_(type), message_(message),
		  traceback_text_(traceback_text),
		  type_chain_(type_chain.empty() ? BuiltinExceptionChain(type)
		                                 : std::move(type_chain)),
		  logical_type_(logical_type) {
	if (logical_type_ != nullptr) Incref(logical_type_);
	// 成员通过 members_ 暴露给脚本侧（e.type / e.message / e.file / e.line）。
	// 写入时对象为 Owned（refcount_ 1），Object 析构统一 Decref members_ 中的值。
	members_["type"] = String::FromString(error_type_);
	members_["message"] = String::FromString(message_);
	members_["file"] = String::FromString(file);
	members_["line"] = Integer::FromLong(line);
}

ExceptionInstance::~ExceptionInstance() {
	if (logical_type_ != nullptr) Decref(logical_type_);
}

Class* ExceptionInstance::get_type_class() {
	if (logical_type_ != nullptr) return logical_type_;
	if (Class* builtin = LookupExceptionClass("Exception")) return builtin;
	return LookupTypeClass("Exception");
}

void ExceptionInstance::foreach_ref(const std::function<void(Object*)>& visit) {
	Object::foreach_ref(visit);
	if (logical_type_ != nullptr) visit(logical_type_);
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
	Class* logical_type = e.logical_type_class();
	if (logical_type == nullptr) logical_type = LookupExceptionClass(e.error_name());
	return New<ExceptionInstance>(e.error_name(),
	                              StripTypePrefix(e.error_name(), e.what()),
	                              e.file, e.lineno,
	                              FormatTraceback(e.traceback), e.type_chain,
	                              logical_type);
}

bool ExceptionInstance::matches_type_path(const std::string& path) const {
	Exception e(error_type_, "", -1, error_type_ + ": " + message_);
	e.type_chain = type_chain_;
	e.set_logical_type_class(logical_type_);
	return ExceptionMatchesTypePath(e, path);
}

[[noreturn]] void RaiseFromInstance(Object* inst, const std::string& file, int line) {
	if (inst == nullptr) {
		throw TypeError(file, line, "cannot throw a null exception object.");
	}
	OwnedObject owned(inst); // 消费调用方移交的 Owned 引用，所有异常路径自动释放

	// 可调用对象（Class / Function）：无参调用一次，期望得到异常实例。
	if ((owned.get()->type_flags() & PycpTypeFlag::Callable) != PycpTypeFlag::None) {
		OwnedObject made(Call(owned.get(), nullptr, 0)); // 返回 Owned
		owned = std::move(made);
	}

	std::string name;
	std::string message;
	std::vector<std::string> chain;
	Class* logical_type = nullptr;
	if (ExceptionInstance* ei = dynamic_cast<ExceptionInstance*>(owned.get())) {
		name = ei->error_type();
		message = ei->message();
		chain = ei->type_chain();
		logical_type = ei->logical_type_class();
	} else if (Instance* user = dynamic_cast<Instance*>(owned.get())) {
		chain = UserExceptionChain(user->get_class());
		if (chain.empty()) {
			const std::string got = owned.get()->type_name();
			throw TypeError(file, line,
			                "exceptions must derive from Exception, got '" + got + "'.");
		}
		name = chain.front();
		logical_type = user->get_class();
		OwnedObject field(Pycp::GetAttr(user, "message")); // Owned / nullptr
		if (field.get() != nullptr && field.get() != None::instance) {
			message = ObjectMessage(field.get());
		} else if (field.get() == nullptr) {
			if (HasCustomString(user->get_class())) {
				message = ObjectMessage(user);
			}
		}
	} else {
		const std::string got = owned.get()->type_name();
		throw TypeError(file, line,
		                "exceptions must derive from Exception, got '" + got + "'.");
	}

	Exception e(name, file, line, name + ": " + message);
	e.set_logical_type_class(logical_type); // 在 owned 释放前增持类对象
	e.type_chain = std::move(chain);
	throw e;
}

} // namespace Pycp
