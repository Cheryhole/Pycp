#ifndef PYCP_ELLIPSIS_HPP
#define PYCP_ELLIPSIS_HPP

#include "object/PycpObject.hpp"
#include "object/PycpString.hpp"

namespace Pycp {

// `...` 的运行时单例。语义上区别于 None：真值为 True，字符串/repr 为
// "Ellipsis"，仅与自身相等。仅用于占位与注释性类型标注。
class PYCP_API Ellipsis : public Object {
private:
	String* text_;

public:
	PYCP_API_DATA static Ellipsis* instance;

	static void Initialize();
	static void Finalize();

	Ellipsis();
	~Ellipsis() override;

	Object* __string__() override;
	Object* __raw_string__() override;
	Object* __boolean__() override;
	Object* __hash__() override;
	Object* __equal__(Object* other) override;
	Object* __not_equal__(Object* other) override;
	Object* __inspect__() override;

	void foreach_ref(const std::function<void(Object*)>& visit) override;
};

template <> struct TypeTraits<Ellipsis> {
	static constexpr PycpTypeId   id            = PycpTypeId::Ellipsis;
	static constexpr PycpTypeFlag flags         = PycpTypeFlag::Hashable;
	static constexpr PycpTypeFlag subclass_flag = PycpTypeFlag::None;
};

} // namespace Pycp

#endif // PYCP_ELLIPSIS_HPP
