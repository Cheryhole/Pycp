#include "object/PycpModule.hpp"
#include "object/PycpException.hpp"
#include "object/PycpList.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpMagic.hpp"
#include "object/PycpClass.hpp"
#include "object/PycpFunction.hpp"
#include "abi/PycpABI.hpp"     // Pycp::Call（脚本钩子调用）
#include "object/PycpGC.hpp"

namespace Pycp {

Module* Module::New(const std::string& name) {
	return Pycp::New<Module>(name);
}

// =============================================================
// 显式绑定 API（替代旧 PYCP_SET_FUNC 宏与手工写命名空间）
// =============================================================
namespace {

// 把对象放入命名空间并移交一份引用：命名空间持有 1 份，本地 Owned 引用释放。
void put_into_namespace(std::unordered_map<std::string, Object*>* ns,
                        const char* name, Object* obj) {
	// 覆盖同名绑定时释放旧值；同一对象重绑时跳过，避免 Decref 后立即 Incref
	// 造成引用计数瞬间归零。
	auto it = ns->find(name);
	if (it != ns->end() && it->second != nullptr && it->second != obj) {
		Decref(it->second);
	}
	(*ns)[name] = obj;
	Incref(obj);
	Decref(obj);
}

} // anonymous namespace

void Module::set_function(const char* name, PycpCFunction fn, bool with_keywords) {
	if (name == nullptr || fn == nullptr) {
		throw TypeError("set_function: name and function must be non-null.");
	}
	// 注：必须写 Pycp::New —— 类内存在同名静态成员 Module::New，未限定会被
	// 解析为「Module::New 作为模板」而编译失败。
	Function* f = Pycp::New<Function>(name, fn);
	f->set_flags(false, with_keywords);
	put_into_namespace(&namespace_, name, f);
}

void Module::set_function(const char* name, Function* fn) {
	if (name == nullptr || fn == nullptr) {
		throw TypeError("set_function: name and function must be non-null.");
	}
	put_into_namespace(&namespace_, name, fn);
}

void Module::set_variable(const char* name, Object* value) {
	if (name == nullptr || value == nullptr) {
		throw TypeError("set_variable: name and value must be non-null.");
	}
	put_into_namespace(&namespace_, name, value);
}

void Module::set_constant(const char* name, Object* value) {
	if (name == nullptr || value == nullptr) {
		throw TypeError("set_constant: name and value must be non-null.");
	}
	put_into_namespace(&namespace_, name, value);
	mark_binding(name, AccessAttrs{false, true});   // readonly = true
}

void Module::set_object(const char* name, Object* obj) {
	if (name == nullptr || obj == nullptr) {
		throw TypeError("set_object: name and object must be non-null.");
	}
	put_into_namespace(&namespace_, name, obj);
	// 类型对象：同步登记运行时类型类注册表（typeof / __class__ 解析用）。
	if (Class* cls = dynamic_cast<Class*>(obj)) {
		RegisterTypeClass(name, cls);
	}
}

Class* Module::set_type(const char* name, PycpCFunction ctor,
                        PycpCFunction initialize, MethodTableFn table) {
	if (name == nullptr) {
		throw TypeError("set_type: name must be non-null.");
	}

	// 1) 创建类型对象（普通 Class 或内置类型类），Owned（refcount_=1）。
	Class* cls = (ctor != nullptr)
		? static_cast<Class*>(Pycp::New<BuiltinTypeClass>(name, ctor))
		: static_cast<Class*>(Pycp::New<Class>(name));

	// 2) 放入本模块命名空间（转入命名空间持有）。
	put_into_namespace(&namespace_, name, cls);

	// 3) 方法表：公开方法包装 Function，魔术方法经统一分派解析。
	if (table != nullptr) {
		for (const MethodEntry& e : table()) {
			Function* fn = (e.native != nullptr)
				? Pycp::New<Function>(e.name, e.native)
				: static_cast<Function*>(get_magic_method_function(e.name));
			if (fn == nullptr) continue;
			fn->set_owner_class(cls);
			cls->add_method(e.name, fn);
			if (e.native != nullptr) Decref(fn);   // 魔术方法来自常驻缓存
		}
	}

	// 4) 对象自身的 __initialize__（随对象一次性注册）。
	if (initialize != nullptr) {
		Function* init = Pycp::New<Function>("__initialize__", initialize);
		init->set_owner_class(cls);
		cls->add_method("__initialize__", init);
		Decref(init);   // add_method 已 Incref
	}

	// 5) 登记到运行时类型类注册表。
	RegisterTypeClass(name, cls);
	return cls;
}

// 全局「当前正在执行的模块」：VM / AOT 在执行某模块顶层前设置、后恢复。
PYCP_API_DATA Module* current_module_ = nullptr;

// pycp.__name__ 的来源：当前文件的名称。返回 Owned。
Object* GetCurrentModuleName() {
	if (current_module_ == nullptr) return String::FromCString("__main__");
	return current_module_->resolve_name_value(); // 无递归（resolve 不走 pycp 回退）
}

// =============================================================
// 包（模块文件夹）运行期状态
// =============================================================
namespace {
PackageRole g_package_role = PackageRole::kLibrary;
bool g_package_role_declared = false;
AotMode g_aot_mode = AotMode::kRelease;
bool g_aot_mode_declared = false;
Module* g_current_package = nullptr;
} // anonymous namespace

void SetPackageRole(PackageRole role, bool declared) {
	g_package_role = role;
	g_package_role_declared = declared;
}

PackageRole GetPackageRole() { return g_package_role; }

bool IsPackageRoleDeclared() { return g_package_role_declared; }

void ResetPackageRole() {
	g_package_role = PackageRole::kLibrary;
	g_package_role_declared = false;
}

void SetAotMode(AotMode mode, bool declared) {
	g_aot_mode = mode;
	g_aot_mode_declared = declared;
}

AotMode GetAotMode() { return g_aot_mode; }

bool IsAotModeDeclared() { return g_aot_mode_declared; }

void ResetAotMode() {
	g_aot_mode = AotMode::kRelease;
	g_aot_mode_declared = false;
}

void SetCurrentPackage(Module* pkg) { g_current_package = pkg; }

Module* GetCurrentPackage() { return g_current_package; }

Class* Module::get_type_class() {
	// Module 的 type_name_ 是模块名，不能按名查表，固定使用 "Module" 类型类。
	return LookupTypeClass("Module");
}

Module::Module(const std::string& name)
	: Object(name), name_(name), module_name_(name) {
	set_type_info(PycpTypeId::Module, PycpTypeFlag::None);
}

Module::~Module() {
	// put_into_namespace 只保存 Borrowed 指针（Incref/Decref 净 0），
	// namespace_ 中对象的所有权由调用方/运行时全局表负责，此处不得 Decref。
	namespace_.clear();
}

Object* Module::GetAttr(Module* mod, const std::string& name) {
	if (mod == nullptr) throw AttributeError("cannot get attribute from null module.");
	return mod->__get_attribute__(name);
}

Object* Module::TryGetAttr(const std::string& name) const {
	auto it = namespace_.find(name);
	if (it == namespace_.end()) return nullptr;
	return it->second;   // Borrowed
}

Object* Module::resolve_name_value() {
	// members_ 覆盖 -> namespace_["__name__"] -> 回退 module_name_（无递归）。
	auto itm = members_.find("__name__");
	if (itm != members_.end() && itm->second != nullptr) {
		Incref(itm->second);
		return itm->second;
	}
	auto it = namespace_.find("__name__");
	if (it != namespace_.end() && it->second != nullptr) {
		Incref(it->second);
		return it->second;
	}
	return String::FromString(module_name_); // Owned
}

// =============================================================
// 脚本层属性钩子（仅包模块）
// =============================================================
// 分派条件：包模块 && 未重入 && 命名空间中存在同名 Function。
// 返回 Owned（可能为 None）；不满足条件或未定义时返回 nullptr。
//
// 重入保护：钩子函数体内的一切属性 / 下标访问都会再次进入
// __get_attribute__，若无守卫会无限递归（典型场景：钩子内用
// moduletools.this()[name] 取真实值）。
Object* Module::dispatch_package_hook(const std::string& name,
                                      const std::vector<Object*>& argv) {
	if (!package_ || hook_depth_ > 0) return nullptr;
	auto it = namespace_.find(name);
	if (it == namespace_.end() || it->second == nullptr) return nullptr;
	if (!it->second->is_type("Function")) return nullptr;

	Object* fn = it->second;
	// 模块命名空间里的函数是普通函数（不带 self，与 io.print 一致），
	// 故直接按实参调用。argv 为借用：元素由调用方持有。
	// 钩子执行期间把「当前包」切换为自身：钩子可能在包顶层执行【之后】
	// （如外部访问 module.x）才被触发，此时 GetCurrentPackage() 已恢复为
	// 上层值，this() 会拿到错误的模块。
	Module* saved_package = GetCurrentPackage();
	SetCurrentPackage(this);
	++hook_depth_;
	Object* result = nullptr;
	try {
		result = Pycp::Call(fn, const_cast<Object**>(argv.data()), argv.size());
	} catch (...) {
		--hook_depth_;
		SetCurrentPackage(saved_package);
		throw;
	}
	--hook_depth_;
	SetCurrentPackage(saved_package);
	return result; // Owned
}

// 下标协议：moduletools.this()[name]，语义与属性访问完全一致
// （含钩子分派与 private 过滤）。非字符串键报 TypeError。
Object* Module::__get_item__(Object* key) {
	if (key == nullptr || !IsString(key)) {
		throw TypeError("module indices must be strings.");
	}
	return __get_attribute__(AsString(key)); // 已 Owned
}

Object* Module::__get_attribute__(const std::string& name) {
	// 0) __name__：members_ / namespace_ 命中即用；都不命中回退全局当前模块名
	//    （即 pycp.__name__，对应规则 1：入口文件经回退得 "__main__"）。
	if (name == "__name__") {
		auto itm = members_.find(name);
		if (itm != members_.end() && itm->second != nullptr) {
			Incref(itm->second);
			return itm->second;
		}
		auto it = namespace_.find(name);
		if (it != namespace_.end() && it->second != nullptr) {
			Incref(it->second);
			return it->second;
		}
		return GetCurrentModuleName();
	}
	// 0.1) 只读 __class__：返回 Module 类型类对象（Owned）。
	if (name == "__class__") {
		Class* c = get_type_class();
		Incref(c);
		return c;
	}
	// 1) 先从成员字典中查找（支持动态 set attribute）。
	auto itm = members_.find(name);
	if (itm != members_.end() && itm->second != nullptr) {
		Incref(itm->second);
		return itm->second;
	}
	// 1.1) 包模块的脚本层 __get_attribute__ 钩子（重入时自动跳过）。
	{
		std::vector<Object*> argv{ String::FromString(name) }; // Owned
		Object* hooked = dispatch_package_hook("__get_attribute__", argv);
		Decref(argv[0]);
		if (hooked != nullptr) return hooked; // Owned，钩子完全接管
	}
	// 2) 从模块命名空间中查找。
	auto it = namespace_.find(name);
	if (it == namespace_.end()) {
		// 3) 魔术方法回退（与 Object/List/Instance 一致）：允许通过
		//    属性访问调用 __inspect__ 等内建魔术方法。将其包装为
		//    BoundMethod（self = 模块对象），使调用时 receiver 自动绑定，
		//    与 GetAttr 的 Module 分支（不绑定普通模块函数）区分开。
		if (Object* magic = get_magic_method_function(name)) {
			if (Function* fn = dynamic_cast<Function*>(magic)) {
				return Pycp::New<BoundMethod>(this, fn);
			}
			Incref(magic);
			return magic;
		}
		throw AttributeError("module '" + name_ + "' has no attribute '" + name + "'");
	}
	// 文件级导出：private 符号对其他文件（跨模块 import / module.x 访问）
	// 不可见。以绑定级属性为权威（@private 声明经 MARK_BINDING 登记），
	// 不使用值级 is_private()，避免对共享池化值（小整数等）打标造成误伤。
	// 模块自身内部顶层符号读取走 LOAD_VAR（直接查 globals namespace），
	// 不经过 __get_attribute__，故此过滤不会误伤模块内部访问。
	if (binding_attrs(name).priv) {
		throw AttributeError("module '" + name_ + "' attribute '" + name +
		                     "' is private");
	}
	// 返回 Owned：__get_attribute__ 的调用方（Pycp::GetAttr / Module::GetAttr）
	// 不再额外 Incref，统一在此将借用语义的命名空间成员转为 Owned。
	Incref(it->second);
	return it->second;
}

void Module::__set_attribute__(const std::string& name, Object* value) {
	// 只读常量绑定（@readonly）：禁止经 module.attr = v 覆盖（含跨模块）。
	if (binding_attrs(name).readonly) {
		if (value != nullptr) Decref(value); // 消费待写引用（对齐 STORE_ATTR）
		throw AttributeError("cannot reassign read-only binding '" + name + "'.");
	}
	// 包模块的脚本层 __set_attribute__ 钩子：命中即完全接管（钩子自行决定
	// 是否落值），未定义时回退通用动态成员写入。
	{
		std::vector<Object*> argv{ String::FromString(name), value };
		Object* hooked = dispatch_package_hook("__set_attribute__", argv);
		Decref(argv[0]);
		if (hooked != nullptr) {
			// 钩子接管：消费 value 的待写引用（与 Object::__set_attribute__
			// 的增持相对）。
			Decref(hooked);
			if (value != nullptr) Decref(value);
			return;
		}
	}
	Object::__set_attribute__(name, value);
}

Object* Module::__inspect__() {
	// 成员字典 members_ 名 + 命名空间中可被外部访问的公开名称 +
	// 模块支持的魔术方法（定型为 FixedList）。
	std::vector<Object*> names;
	for (const auto& kv : members_) collect_unique_name(names, kv.first);
	for (const auto& kv : namespace_) {
		if (kv.second == nullptr) continue;
		// 与 __get_attribute__ 过滤一致：仅以绑定级属性判定。
		if (binding_attrs(kv.first).priv) continue;
		collect_unique_name(names, kv.first);
	}
	// Module 豁免 __get_attribute__/__set_attribute__/__delete_attribute__，
	// 仅暴露其真实支持的魔术方法。
	collect_unique_name(names, "__string__");
	collect_unique_name(names, "__raw_string__");
	collect_unique_name(names, "__equal__");
	collect_unique_name(names, "__not_equal__");
	collect_unique_name(names, "__hash__");
	collect_unique_name(names, "__boolean__");
	collect_unique_name(names, "__inspect__");
	collect_unique_name(names, "__name__");
	collect_unique_name(names, "__class__");
	return FixedList::New(names);
}

Object* Module::__string__(){
	// 包模块的脚本层 __string__ 钩子（重入时自动跳过）。
	if (Object* hooked = dispatch_package_hook("__string__", {})) {
		return hooked;
	}
	// 用 __name__ 渲染：值为 String 直接嵌入；否则调用其 __string__()。
	Object* no = resolve_name_value();
	std::string repr;
	if (no->is_type("String")) {
		repr = static_cast<String*>(no)->get_value();
	} else {
		Object* s = no->__string__();   // 返回 Owned
		repr = static_cast<String*>(s)->get_value();
		Decref(s);
	}
	return String::FromString(("<module \"" + repr + "\">"));
}

Object* Module::__raw_string__(){
	// 包模块的脚本层 __raw_string__ 钩子；未定义时与 __string__ 同形
	// （<module "name">，可能已被 __string__ 钩子改写）。
	if (Object* hooked = dispatch_package_hook("__raw_string__", {})) {
		return hooked;
	}
	return __string__();
}

Object* Module::__equal__(Object* other){
	// 身份语义：同一模块对象才相等。
	return other == this ? Boolean::True() : Boolean::False();
}

Object* Module::__not_equal__(Object* other){
	return other == this ? Boolean::False() : Boolean::True();
}

Object* Module::__hash__(){
	return Integer::FromLong(static_cast<long long>(reinterpret_cast<uintptr_t>(this)));
}

Object* Module::__boolean__(){
	return Boolean::True();
}

void Module::foreach_ref(const std::function<void(Object*)>& visit) {
	Object::foreach_ref(visit);
	for (auto& kv : namespace_) {
		if (kv.second != nullptr) visit(kv.second);
	}
}

} // namespace Pycp