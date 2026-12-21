#ifndef PYCP_EXCEPTION_HPP
#define PYCP_EXCEPTION_HPP

#include <stdexcept>
#include <string>
#include <vector>

#include "object/PycpConfig.hpp"

namespace Pycp{

class Object;
class Class;

// 内置异常类型类注册表：保存脚本语言层真实异常类型身份。
// Register 接管一份强引用，Lookup 返回 Borrowed。
void RegisterExceptionClass(const std::string& name, Class* cls);
Class* LookupExceptionClass(const std::string& name);
void ClearExceptionClassRegistry();

// 脚本可见的异常继承链。链首是实际类型名，其后依次为父类型，
// 末尾固定为 "Exception"。catch 按整条链匹配，因此父类型可捕获子类型。
inline bool IsBuiltinExceptionName(const std::string& name) {
	static const char* const kNames[] = {
		"Exception", "TypeError", "ValueError", "OverflowError", "NameError",
		"IndexError", "KeyError", "AttributeError", "RuntimeError",
		"TimeoutError", "ImportError", "IOError", "FileNotFoundError",
		"MatchError", "VMError", "StopIteration", "BytecodeError",
		"NativeExtensionError",
	};
	for (const char* n : kNames) {
		if (name == n) return true;
	}
	return false;
}

inline std::string BuiltinExceptionParent(const std::string& name) {
	if (name == "Exception") return "";
	if (name == "FileNotFoundError" || name == "TimeoutError") return "IOError";
	return "Exception";
}

inline std::vector<std::string> BuiltinExceptionChain(const std::string& name) {
	std::vector<std::string> chain;
	std::string cur = name;
	while (!cur.empty()) {
		bool seen = false;
		for (const std::string& n : chain) {
			if (n == cur) { seen = true; break; }
		}
		if (seen) break;
		chain.push_back(cur);
		cur = BuiltinExceptionParent(cur);
	}
	if (chain.empty()) chain.push_back("Exception");
	return chain;
}

inline bool ExceptionChainMatches(const std::vector<std::string>& chain,
                                  const std::string& want) {
	if (want == "Exception") return true;
	for (const std::string& n : chain) {
		if (n == want) return true;
	}
	return false;
}

// =============================================================
// Pycp 统一异常体系
//
// 所有 Pycp 抛出的错误均继承自 Exception。Exception 除携带错误
// 描述（msg）外，可选携带出错文件路径（file）与行号（lineno），
// 用于按 Python 风格输出：
//
//   File "<file>", line <lineno>
//       <出错行源码原文>
//       ^
//   <error>
//
// 其中 <file> 为出错文件路径，<lineno> 为行号，<error> 为具体描述。
// what() 仅返回错误描述（不带任何前缀）；format() 负责拼装位置块
// （实现见 PycpDiagnostics.cpp，与编译期报错共用 Diag::FormatLocation）。
// 源码不可得（AOT 独立进程 / .cpycp / 原生模块）时自动回退为两行格式；
// what() 为空时返回空串（错误已由解析层直接打印，不重复输出）。
// =============================================================
// 标记 PYCP_API：Windows shared 运行时下导出，保证跨 DLL 抛出/捕获异常时
// RTTI 一致（MSVC 跨 DLL catch 自定义异常类型须该类导出）。
class PYCP_API Exception : public std::runtime_error{
	public:
		// 异常回溯帧：仅在异常向未捕获方向展开时逐帧追加（VM 由解释器循环追加，
		// AOT 由生成的 FrameGuard 记录），用于 Python 风格 traceback 输出。
		struct TraceFrame {
			std::string file;
			int line = -1;
			std::string func;
		};

		std::string file;   // 出错文件路径（空表示无位置信息）
		int lineno = -1;    // 出错行号（-1 表示未知）
		// 是否显示位置块。文件级错误（如 FileNotFoundError）置 false：
		// 它们没有「出错行源码」可回显，且不应被调用点位置污染文案。
		bool show_location = true;
		// 回溯帧（从最外层到最内层）。为空时 format() 保持原有单帧格式，
		// 因此编译期诊断与无回溯的运行时错误输出完全不变。
		std::vector<TraceFrame> traceback;
		// 脚本可见的异常类型链：链首为实际类型，其后为父类型，末尾为 Exception。
		std::vector<std::string> type_chain;

		// 脚本层逻辑类型身份。与 type_chain 分离：前者用于 typeof/__class__，
		// 后者继续负责 catch 的继承链匹配。
		Class* logical_type_class_ = nullptr;

		explicit Exception(const std::string& msg)
				: std::runtime_error(msg) {
			error_name_ = ExtractErrorName(msg);
			type_chain = BuiltinExceptionChain(error_name_);
		}

		Exception(const std::string& file_, int lineno_, const std::string& msg)
				: std::runtime_error(msg), file(file_), lineno(lineno_) {
			error_name_ = ExtractErrorName(msg);
			type_chain = BuiltinExceptionChain(error_name_);
		}

		// 显式指定异常类型名（用户 throw / 跨帧重抛 / Pycp 侧异常实例转 C++）。
		// 消息仍按 "<Name>: <msg>" 约定由调用方拼好，故输出格式与内置错误一致。
		Exception(const std::string& name, const std::string& file_, int lineno_,
		          const std::string& msg, bool show_location_ = true)
				: std::runtime_error(msg), file(file_), lineno(lineno_),
				  show_location(show_location_),
				  type_chain(BuiltinExceptionChain(name)), error_name_(name) {}

		Exception(const Exception& other);
		Exception& operator=(const Exception& other);
		Exception(Exception&& other);
		Exception& operator=(Exception&& other);
		~Exception() override;

		// 异常类型名（供 catch 按名匹配与 `as e` 绑定）：默认从消息前缀
		// "<Name>: " 提取（各内置子类均按该约定拼消息），无前缀时为 "Exception"。
		const std::string& error_name() const { return error_name_; }

		// 逻辑类型身份（Borrowed）。未设置时返回 nullptr。
		Class* logical_type_class() const { return logical_type_class_; }
		// 接管一份强引用；nullptr 合法。
		void set_logical_type_class(Class* cls);

		// 继承链匹配：父类型可捕获子类型；"Exception" 始终匹配。
		bool matches_type(const std::string& want) const {
			return ExceptionChainMatches(type_chain, want);
		}

		// 输出 Python 风格位置块 + 错误描述；空消息返回空串（不重复输出）。
		// 存在 traceback 时输出多帧回溯 + 错误描述。
		// 实现位于 PycpDiagnostics.cpp，与编译期报错共用同一格式化入口。
		std::string format() const;

	private:
		std::string error_name_;

		// 解析消息前缀提取类型名：仅当前缀为单个纯字母单词时采纳，
		// 否则回退 "Exception"（避免把 "cannot open file: x" 之类误判为类型名）。
		static std::string ExtractErrorName(const std::string& msg) {
			const std::size_t pos = msg.find(": ");
			if (pos == std::string::npos || pos == 0) return "Exception";
			for (std::size_t i = 0; i < pos; ++i) {
				const char c = msg[i];
				const bool alpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
				if (!alpha) return "Exception";
			}
			return msg.substr(0, pos);
		}
		};

// 类型错误：对不支持的类型的对象执行运算、调用非可调用对象等
class TypeError : public Exception {
	public:
		explicit TypeError(const std::string& msg)
				: Exception("TypeError: " + msg) {}
		TypeError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "TypeError: " + msg) {}
};

// 值错误：除零、负指数、非法字面量等
class ValueError : public Exception {
	public:
		explicit ValueError(const std::string& msg)
				: Exception("ValueError: " + msg) {}
		ValueError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "ValueError: " + msg) {}
};

// 算术溢出：Integer 运算/位移结果超出 64 位有符号范围
class OverflowError : public Exception {
	public:
		explicit OverflowError(const std::string& msg)
				: Exception("OverflowError: " + msg) {}
		OverflowError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "OverflowError: " + msg) {}
};

// 迭代结束：迭代器耗尽后调用 __next__ 抛出。仅 foreach（FOR_ITER opcode）
// 内部捕捉作为循环结束信号，其他场景不捕捉（照常向外传播）。
class StopIteration : public Exception {
	public:
		explicit StopIteration(const std::string& msg = "iterating over a depleted iterator")
				: Exception("StopIteration: " + msg) {}
		StopIteration(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "StopIteration: " + msg) {}
};

// 名称错误：引用未定义的变量
class NameError : public Exception {
	public:
		explicit NameError(const std::string& msg)
				: Exception("NameError: " + msg) {}
		NameError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "NameError: " + msg) {}
};

// 字节码格式错误：.cpycp 序列化 / 反序列化 / 格式校验失败
class BytecodeError : public Exception {
	public:
		explicit BytecodeError(const std::string& msg)
				: Exception("BytecodeError: " + msg) {}
		BytecodeError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "BytecodeError: " + msg) {}
};

// VM 运行时错误：栈下溢、索引越界、未知操作码、跳转越界等
class VMError : public Exception {
	public:
		explicit VMError(const std::string& msg)
				: Exception("VMError: " + msg) {}
		VMError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "VMError: " + msg) {}
};

// 通用运行期错误：语义层面「用法不匹配」但不属于上述任何具体类别。
// 例：以 `pycp -m pkg` 直接运行一个被声明为库（as_library）的包。
class RuntimeError : public Exception {
	public:
		explicit RuntimeError(const std::string& msg)
				: Exception("RuntimeError: " + msg) {}
		RuntimeError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "RuntimeError: " + msg) {}
};

// 超时错误：os.run(timeout=...) 等限时操作到期
class TimeoutError : public Exception {
	public:
		explicit TimeoutError(const std::string& msg)
				: Exception("TimeoutError: " + msg) {}
		TimeoutError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "TimeoutError: " + msg) {}
};

// 导入错误：import 目标模块不存在或加载失败
class ImportError : public Exception {
	public:
		explicit ImportError(const std::string& msg)
				: Exception("ImportError: " + msg) {}
		ImportError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "ImportError: " + msg) {}
};

// 索引错误：下标越界 / 非法索引
class IndexError : public Exception {
	public:
		explicit IndexError(const std::string& msg)
				: Exception("IndexError: " + msg) {}
		IndexError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "IndexError: " + msg) {}
};

// 键错误：映射（Map）键不存在
class KeyError : public Exception {
	public:
		explicit KeyError(const std::string& msg)
				: Exception("KeyError: " + msg) {}
		KeyError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "KeyError: " + msg) {}
};

// 匹配错误：match 表达式没有任何分支命中，且不存在默认（裸标识符恒真）分支
class MatchError : public Exception {
	public:
		explicit MatchError(const std::string& msg)
				: Exception("MatchError: " + msg) {}
		MatchError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "MatchError: " + msg) {}
};

// 属性错误：对象不存在指定属性 / 方法
class AttributeError : public Exception {
	public:
		explicit AttributeError(const std::string& msg)
				: Exception("AttributeError: " + msg) {}
		AttributeError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "AttributeError: " + msg) {}
};

// 原生扩展错误：动态库加载 / 符号解析 / 原生扩展初始化失败
class NativeExtensionError : public Exception {
	public:
		explicit NativeExtensionError(const std::string& msg)
				: Exception("NativeExtensionError: " + msg) {}
		NativeExtensionError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "NativeExtensionError: " + msg) {}
};

// IO错误：文件打开 / 读写 / 关闭失败
class IOError : public Exception {
	public:
		explicit IOError(const std::string& msg)
				: Exception("IOError: " + msg) {}
		IOError(const std::string& file_, int lineno_, const std::string
& msg)
				: Exception(file_, lineno_, "IOError: " + msg) {}
};

// 文件不存在 / 不可读：入口 .pycp 打不开、预处理 # expand 目标缺失等。
// 对齐 Python 的 FileNotFoundError 文案（不带位置，因为无源码行可回显）。
class FileNotFoundError : public Exception {
	public:
		explicit FileNotFoundError(const std::string& msg)
				: Exception("FileNotFoundError: " + msg) { show_location = false; }
		FileNotFoundError(const std::string& file_, int lineno_, const std::string& msg)
				: Exception(file_, lineno_, "FileNotFoundError: " + msg) {
			show_location = false;
		}
};

} // namespace Pycp

#endif // PYCP_EXCEPTION_HPP
