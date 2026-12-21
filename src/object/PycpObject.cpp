#include "object/PycpObject.hpp"
#include "object/PycpString.hpp"
#include "object/PycpList.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpMap.hpp"
#include "object/PycpClass.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpMagic.hpp"
#include "abi/PycpABI.hpp"   // Compare / IsFalse（成员回退遍历的相等判定）

#include <sstream>
#include <unordered_set>

namespace Pycp{

// 将指针格式化为十六进制地址字符串（0x...）。
static std::string ptr_address(const void* p) {
	std::ostringstream oss;
	oss << "0x" << std::hex << reinterpret_cast<uintptr_t>(p);
	return oss.str();
}

Object::Object(const std::string& type_name)
	: type_name_(type_name){
	this->refcount_ = 0;
	this->gc_flags_ = GCFlag::NONE;
	this->private_ = false;
}

Object::~Object(){
	// 释放成员字典中持有的引用。
	for (auto& kv : members_) {
		if (kv.second != nullptr) Decref(kv.second);
	}
	members_.clear();
}

Object* Object::__integer__(){
  throw TypeError("Unsupported to convert to integer.");
}

Object* Object::__float__(){
  throw TypeError("Unsupported to convert to float.");
}

const char* Object::get_name() const {
  return ANONYMOUS_FUNCTION;
}

Class* Object::get_type_class() {
  // 按运行时类型名查注册表（String/Integer/.../None/Function/File），
  // 未登记则惰性合成一个同名普通 Class（如 <class "None">）。
  return LookupTypeClass(type_name_);
}

Object* Object::__string__(){
  // 默认表示："<name at 0xADDR>"（作为所有未显式定义 __string__ 的
  // 对象的兜底输出；匿名对象 name 为 @anonymous）。
  return String::FromString(("<" + std::string(get_name()) +
                            " at " + ptr_address(this) + ">"));
}

Object* Object::__raw_string__(){
  // repr 兜底：固定 "<name at 0xADDR>"。
  // 注意：此处不调用虚 __string__() —— repr 与 str 相互独立，用户覆写
  // __string__ 不应改变默认 repr（与 Python 中 __repr__ 不回退到 __str__ 一致）。
  return String::FromString(("<" + std::string(get_name()) +
                            " at " + ptr_address(this) + ">"));
}

Object* Object::__negation__(){
  throw TypeError("Unsupported to negate.");
}

Object* Object::__boolean__(){
  // 基类默认：视为真（true）。
  return Boolean::True();
}

Object* Object::__get_attribute__(const std::string& name){
  // 0) 内建只读属性 __name__：返回类型名（type_name()）对应的 String。
  if (name == "__name__") {
    return get_name_attribute(this);
  }
  // 0.1) 只读 __class__：返回所属类型类对象（Owned）。
  if (name == "__class__") {
    Class* c = get_type_class();
    Incref(c);
    return c;
  }
  // 1) 先从成员字典中查找。
  auto it = members_.find(name);
  if (it != members_.end() && it->second != nullptr) {
    Incref(it->second);
    return it->second;
  }
  // 2) 方法表分派：命中本类型的「公开方法」（native != nullptr）时返回其
  //    共享缓存的 Function（以 Owned 返回；GetAttr 负责包装 BoundMethod）。
  if (MethodTableFn table = method_table()) {
    if (Object* method = get_table_method_function(table(), name)) {
      Incref(method);
      return method;
    }
  }
  // 3) 魔术方法：回退到通用分派（可调用 C++ 虚方法）。非魔术方法名抛错。
  if (Object* magic = get_magic_method_function(name)) {
    Incref(magic);
    return magic;
  }
  throw AttributeError("Unsupported attribute access.");
}

void Object::__set_attribute__(const std::string& name, Object* value){
  // __class__ 只读：拒绝赋值（消费 value 引用，与调用方所有权约定一致）。
  if (name == "__class__") {
    if (value != nullptr) Decref(value);
    throw AttributeError("'__class__' is read-only.");
  }
  // 对象冻结（readonly 装饰器）：拒绝任何动态属性写入。
  if (is_readonly()) {
    if (value != nullptr) Decref(value);
    throw AttributeError("'" + name + "' is read-only on a readonly object.");
  }
  // 写入成员字典：若已存在则释放旧引用。
  auto it = members_.find(name);
  if (it != members_.end()) {
    if (it->second != nullptr) Decref(it->second);
    it->second = value;
  } else {
    members_[name] = value;
  }
  if (value != nullptr) Incref(value);
}

Object* Object::__call__([[maybe_unused]] Object* args){
  throw TypeError("Unsupported to call.");
}

Object* Object::__addition__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to add.");
}

Object* Object::__subtraction__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to subtract.");
}

Object* Object::__multiplication__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to multiply.");
}

Object* Object::__division__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to divide.");
}

Object* Object::__power__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to power.");
}

Object* Object::__left_shift__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to left shift.");
}

Object* Object::__right_shift__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to right shift.");
}

Object* Object::__or__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to bit-or.");
}

Object* Object::__xor__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to bit-xor.");
}

Object* Object::__and__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to bit-and.");
}

Object* Object::__less_than__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to compare.");
}

Object* Object::__less_equal__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to compare.");
}

Object* Object::__equal__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to compare.");
}

Object* Object::__not_equal__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to compare.");
}

Object* Object::__greater_than__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to compare.");
}

Object* Object::__greater_equal__([[maybe_unused]] Object* other){
  throw TypeError("Unsupported to compare.");
}

Object* Object::__get_item__([[maybe_unused]] Object* key){
  throw TypeError("Unsupported to get item.");
}

Object* Object::__set_item__([[maybe_unused]] Object* key,
                             [[maybe_unused]] Object* value){
  throw TypeError("Unsupported to set item.");
}

Object* Object::__list__(){
  throw TypeError("Unsupported to convert to list.");
}

Object* Object::__map__(){
  // 返回绑定本对象的成员字典视图（仅含 members_）。
  return Map::NewView(this);
}

std::vector<std::pair<std::string, Object*>> Object::member_pairs() const {
	// 合并数据成员（members_）与方法名（来自 __inspect__()，含魔术方法
	// 与类型特有方法），使 __map__ 视图同时包含属性与方法（对齐 Instance/Class）。
	// 方法名对应 value 填 nullptr，视图读取时经 __get_attribute__ 动态取可调用对象。
	std::vector<std::pair<std::string, Object*>> out;
	std::unordered_set<std::string> seen;
	out.reserve(members_.size());
	for (const auto& kv : members_) {
		if (kv.second == nullptr) continue;
		if (seen.insert(kv.first).second) {
			out.emplace_back(kv.first, kv.second);
		}
	}
	// 收集方法名：__inspect__() 为虚调用，子类已正确枚举各自方法名。
	Object* mlist = const_cast<Object*>(this)->__inspect__();
	if (mlist != nullptr) {
		FixedList* lst = static_cast<FixedList*>(mlist);
		for (std::size_t i = 0; i < lst->size(); ++i) {
			Object* name_obj = lst->at(i);
			if (name_obj == nullptr) continue;
			std::string name = AsString(name_obj);
			if (seen.insert(name).second) {
				out.emplace_back(name, nullptr);
			}
		}
		Decref(mlist);
	}
	return out;
}

Object* Object::__hash__(){
  throw TypeError("unhashable type: " + type_name_);
}

Object* Object::__delete__(){
  throw TypeError("object does not support deletion.");
}

void Object::__delete_attribute__(const std::string& name){
  // 对象冻结（readonly 装饰器）：拒绝属性删除。
  if (is_readonly()) {
    throw AttributeError("'" + name + "' is read-only on a readonly object.");
  }
  // 默认从成员字典删除（释放旧引用）；不存在抛 AttributeError。
  auto it = members_.find(name);
  if (it == members_.end() || it->second == nullptr) {
    throw AttributeError("'" + name + "' not found.");
  }
  Decref(it->second);
  members_.erase(it);
}

Object* Object::__delete_item__([[maybe_unused]] Object* key) {
  throw TypeError("object does not support item deletion.");
}

Object* Object::__contains__(Object* value){
  // 默认成员协议（需求：未实现 __contains__ 且有 __iterator__ 时遍历回退）：
  // 尝试取得迭代器并逐元素以 == 语义比较；不可迭代则报错。
  // 各内置类型（List/FixedList/String/Instance）覆写以获得精确语义。
  Object* iter = nullptr;
  try {
    iter = __iterator__();   // Owned；基类默认抛 TypeError 表示不可迭代
  } catch (const TypeError&) {
    iter = nullptr;
  }
  if (iter == nullptr) {
    throw TypeError("argument of type '" + type_name_ + "' is not iterable.");
  }
  bool found = false;
  try {
    for (;;) {
      Object* elem = nullptr;
      try {
        elem = iter->__next__();
      } catch (const StopIteration&) {
        break;
      }
      Object* eq = Compare(elem, value, 2);   // op 2 == EQ
      found = !IsFalse(eq);
      Decref(eq);
      Decref(elem);
      if (found) break;
    }
  } catch (...) {
    Decref(iter);
    throw;
  }
  Decref(iter);
  return found ? Boolean::True() : Boolean::False();
}

Object* Object::__iterator__(){
  throw TypeError("object is not iterable");
}

Object* Object::__next__(){
  throw TypeError("object is not an iterator");
}

Object* Object::__inspect__(){
  // 默认返回成员字典中所有 key 的名称列表（含已设置的成员，可能含方法）。
  // 返回 FixedList（不可变）。
  std::vector<Object*> names;
  for (const auto& kv : members_) collect_unique_name(names, kv.first);
  return FixedList::New(names);
}

void Object::foreach_ref([[maybe_unused]] const std::function<void(Object*)>& visit){
  // 默认遍历成员字典中的引用。
  for (auto& kv : members_) {
    if (kv.second != nullptr) visit(kv.second);
  }
}

}