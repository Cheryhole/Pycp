#ifndef PYCP_OBJECT_SCOPE_HPP
#define PYCP_OBJECT_SCOPE_HPP

// 脚本可见的作用域活视图：s["name"] 读写直接作用于底层作用域。

#include "abi/PycpScope.hpp"
#include "object/PycpFixedList.hpp"
#include "object/PycpMethodTable.hpp"
#include "object/PycpObject.hpp"

namespace Pycp {

class PYCP_API Scope : public Object {
public:
	explicit Scope(scopes::Ptr state);
	static Scope* New(scopes::Ptr state);

	scopes::Ptr state() const { return state_; }
	const char* label() const { return state_ ? state_->label.c_str() : "scope"; }

	Object* __get_item__(Object* key) override;
	Object* __set_item__(Object* key, Object* value) override;
	Object* __contains__(Object* key) override;
	FixedList* __inspect__() override;
	Object* __string__() override;
	Object* __raw_string__() override;
	MethodTableFn method_table() const override;

private:
	scopes::Ptr state_;
};

const std::vector<MethodEntry>& Scope_method_table();

} // namespace Pycp

#endif // PYCP_OBJECT_SCOPE_HPP
