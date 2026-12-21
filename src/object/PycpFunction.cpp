#include "object/PycpFunction.hpp"
#include "object/PycpFixedList.hpp"   // FixedList：_builtin_print 的可变参数容器
#include "object/PycpMap.hpp"         // Map：关键字参数容器
#include "object/PycpInteger.hpp"     // __hash__ 返回值
#include "object/PycpBoolean.hpp"     // __boolean__ 返回值
#include "object/PycpExtension.hpp"   // Extension::MakeArgs / EmptyArgs / EmptyKwargs
#include "object/PycpMagic.hpp"   // build_name_list / __call__ 等魔术方法名

namespace Pycp {

// 将指针格式化为十六进制地址字符串（0x...）。
static std::string ptr_address(const void* p) {
	std::ostringstream oss;
	oss << "0x" << std::hex << reinterpret_cast<uintptr_t>(p);
	return oss.str();
}

Function* BuiltinFunction::print = nullptr;

// 支持多参数：以空格分隔打印全部实参，末尾换行。
// 容器形态：全部位置实参已收集为 FixedList，本函数只负责遍历打印。
Object* _builtin_print([[maybe_unused]] Object* self,
                       FixedList* args,
                       [[maybe_unused]] Map* kwargs){
	for (std::size_t i = 0; i < args->size(); ++i){
		if (i > 0) std::cout << " ";
		std::cout << AsString(args->at(i));
	}
	std::cout << std::endl;
	return None::instance;
}

Function::Function()
	: Function("", static_cast<PycpCFunction>(nullptr)) {}

Function::Function(const char* name)
		: Object("Function"), kind(FunctionKind::Native), name(name), native(nullptr){
	set_type_info(PycpTypeId::Function, PycpTypeFlag::Callable);
}

Function::Function(const char* name, PycpCFunction func)
		: Object("Function"), kind(FunctionKind::Native), name(name), native(func){
	set_type_info(PycpTypeId::Function, PycpTypeFlag::Callable);
}

Function::Function(const char* name, PycpPlainFunction func)
		: Object("Function"), kind(FunctionKind::Native), name(name), native(nullptr),
		  plain_(func){
	set_type_info(PycpTypeId::Function, PycpTypeFlag::Callable);
}

Object* Function::__string__(){
	// 匿名函数沿用与普通函数完全相同的格式，仅名字位置显示 @anonymous：
	//   <function "@anonymous" at 0xADDR>
	// 空名亦归一化为 @anonymous：BoundMethod 的底层方法为 nullptr 时以空串
	// 构造 Function（见 PycpClass.cpp），否则会输出 <function "" at ...>。
	const bool anon = name.empty() || name == ANONYMOUS_FUNCTION;
	const std::string display = anon ? ANONYMOUS_FUNCTION : name;
	// 普通函数："<function \"name\" at 0xADDR>"。
	return String::FromString(("<function \"" + display +
	                          "\" at " + ptr_address(this) + ">"));
}

Object* Function::__raw_string__(){
	// repr 与 str 同形：<function "name" at 0xADDR>。
	return __string__();
}

Object* Function::__inspect__() {
	// Function / BoundMethod 支持的魔术方法（属性钩子继承自 Object）。
	std::vector<std::string> names = {
		"__string__", "__raw_string__", "__call__",
		"__equal__", "__not_equal__", "__hash__", "__boolean__",
		"__get_attribute__", "__set_attribute__", "__delete_attribute__",
		"__inspect__", "__class__",
	};
	return build_name_list(names);
}

Object* Function::__equal__(Object* other) {
	// 函数对象按身份比较（对齐 Python：两个不同函数永不相等）。
	return other == this ? Boolean::True() : Boolean::False();
}

Object* Function::__not_equal__(Object* other) {
	return other == this ? Boolean::False() : Boolean::True();
}

Object* Function::__hash__() {
	// 身份哈希：指针值稳定且各次运行内唯一。
	return Integer::FromLong(static_cast<long long>(reinterpret_cast<uintptr_t>(this)));
}

Object* Function::__boolean__() {
	return Boolean::True();
}

Object* Function::invoke(Object* self, FixedList* args, Map* kwargs){
	// AOT 两态签名优先；保留 native 作为扩展函数兼容路径。
	if (this->keyword_ != nullptr){
		return this->keyword_(self, args, kwargs);
	}
	if (this->plain_ != nullptr){
		// plain 签名不接收 Map*：跨模块/直接 ABI 以关键字调用时必须显式拒绝，
		// 不能静默丢弃 kwargs（同模块调用点已由生成器改用 keyword 签名）。
		if (kwargs != nullptr && kwargs->size() > 0) {
			throw TypeError("function does not accept keyword arguments.");
		}
		return this->plain_(self, args);
	}
	if (this->native != nullptr){
		return this->native(self, args, kwargs);
	}
	return None::instance;
}

// 数组形态便捷重载：打包位置实参为 FixedList 后转调容器形态入口。
// 「未绑定方法调用」（Class.method(obj, ...)）：self 缺省时把首个实参提升为
// 接收者——语义与旧实现中 BoundMethod 之外的手工 argv[0] 约定一致。
Object* Function::invoke(Object* self, Object** argv, std::size_t argc, Map* kwargs){
	const bool no_args = (argv == nullptr || argc == 0);
	Extension::OwnedArgsGuard args(
	    no_args ? Extension::EmptyArgs() : Extension::MakeArgs(argv, argc),
	    !no_args);
	FixedList* tail = nullptr;

	if (self == nullptr && owner_class_ != nullptr && args.get()->size() > 0) {
		self = args.get()->at(0);
		std::vector<Object*> rest;
		rest.reserve(args.get()->size() - 1);
		for (std::size_t i = 1; i < args.get()->size(); ++i) {
			Incref(args.get()->at(i));   // FixedList 接管引用（不 Incref）
			rest.push_back(args.get()->at(i));
		}
		tail = FixedList::New(rest);
	}

	Extension::OwnedArgsGuard tail_guard(tail, tail != nullptr);
	Object* result = invoke(self, tail != nullptr ? tail : args.get(),
	                        kwargs != nullptr ? kwargs : Extension::EmptyKwargs());
	return result;
}

Object* Function::invoke(Object* self, Object** argv, std::size_t argc){
	return invoke(self, argv, argc, Extension::EmptyKwargs());
}

// 兼容旧 tree-walking 解释器：单参数形态转调统一入口（无实参调用）。
Object* Function::__call__([[maybe_unused]] Object* args){
	return this->invoke(nullptr, static_cast<Object**>(nullptr), 0);
}

void Function::Initialize(){
	// 内建打印：容器形态原生函数，实参已在调用门收集完毕。
	BuiltinFunction::print = New<Function>(BUILTIN_PRINT, &_builtin_print);
	GC::AddRoot(BuiltinFunction::print);
}

void Function::Finalize(){
	if (BuiltinFunction::print != nullptr){
		GC::RemoveRoot(BuiltinFunction::print);
		Decref(BuiltinFunction::print);
		BuiltinFunction::print = nullptr;
	}
}

} // namespace Pycp
