#ifndef PYCP_AOT_STDLIB_MATHS_VIEW_HPP
#define PYCP_AOT_STDLIB_MATHS_VIEW_HPP

#include "stdlib/module_view_base.hpp"

// maths 模块独立视图：45 个函数 + pi/e/tau/inf/nan/__name__。
class maths_view : public Pycp::AotStdlib::ModuleViewBase {
public:
	explicit maths_view(Pycp::Object* module)
	    : ModuleViewBase(module, "maths_view") {}

	PYCP_VIEW_FN(maths, abs)
	PYCP_VIEW_FN(maths, floor)
	PYCP_VIEW_FN(maths, ceil)
	PYCP_VIEW_FN(maths, round)
	PYCP_VIEW_FN(maths, pow)
	PYCP_VIEW_FN(maths, divmod)
	PYCP_VIEW_FN(maths, trunc)
	PYCP_VIEW_FN(maths, fabs)
	PYCP_VIEW_FN(maths, copysign)
	PYCP_VIEW_FN(maths, fmod)
	PYCP_VIEW_FN(maths, modf)
	PYCP_VIEW_FN(maths, frexp)
	PYCP_VIEW_FN(maths, ldexp)
	PYCP_VIEW_FN(maths, isnan)
	PYCP_VIEW_FN(maths, isinf)
	PYCP_VIEW_FN(maths, isfinite)
	PYCP_VIEW_FN(maths, isclose)
	PYCP_VIEW_FN(maths, sqrt)
	PYCP_VIEW_FN(maths, exp)
	PYCP_VIEW_FN(maths, log)
	PYCP_VIEW_FN(maths, log2)
	PYCP_VIEW_FN(maths, log10)
	PYCP_VIEW_FN(maths, sin)
	PYCP_VIEW_FN(maths, cos)
	PYCP_VIEW_FN(maths, tan)
	PYCP_VIEW_FN(maths, asin)
	PYCP_VIEW_FN(maths, acos)
	PYCP_VIEW_FN(maths, atan)
	PYCP_VIEW_FN(maths, atan2)
	PYCP_VIEW_FN(maths, sinh)
	PYCP_VIEW_FN(maths, cosh)
	PYCP_VIEW_FN(maths, tanh)
	PYCP_VIEW_FN(maths, hypot)
	PYCP_VIEW_FN(maths, degrees)
	PYCP_VIEW_FN(maths, radians)
	PYCP_VIEW_FN(maths, fsum)
	PYCP_VIEW_FN(maths, prod)
	PYCP_VIEW_FN(maths, bit_length)
	PYCP_VIEW_FN(maths, conjugate)
	PYCP_VIEW_FN(maths, gcd)
	PYCP_VIEW_FN(maths, lcm)
	PYCP_VIEW_FN(maths, isqrt)
	PYCP_VIEW_FN(maths, factorial)
	PYCP_VIEW_FN(maths, is_integer)
	PYCP_VIEW_FN(maths, as_integer_ratio)

	PYCP_VIEW_ATTR(pi)
	PYCP_VIEW_ATTR(e)
	PYCP_VIEW_ATTR(tau)
	PYCP_VIEW_ATTR(inf)
	PYCP_VIEW_ATTR(nan)
	PYCP_VIEW_ATTR(__name__)
};

#endif /* PYCP_AOT_STDLIB_MATHS_VIEW_HPP */
