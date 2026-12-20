// features.md 相等语义审计 C++ 自测：哈希合同、NaN 比较与 ABI Compare。
#include <cmath>
#include <iostream>
#include <string>

#include "abi/Pycp.hpp"
#include "abi/PycpABI.hpp"
#include "object/PycpBoolean.hpp"
#include "object/PycpDecimal.hpp"
#include "object/PycpFloat.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpInteger.hpp"
#include "object/PycpManager.hpp"

using namespace Pycp;

static int g_fail = 0;
static void check(bool cond, const char* what) {
	if (!cond) {
		std::cerr << "[FAIL] " << what << std::endl;
		++g_fail;
	}
}

static int64_t hash_value(Object* o) {
	Object* h = o->__hash__();
	if (h == nullptr) {
		check(false, "__hash__ returned null");
		return 0;
	}
	const int64_t v = static_cast<Integer*>(h)->get_value();
	Decref(h);
	return v;
}

static bool compare_eq(Object* a, Object* b, int op) {
	Object* r = Compare(a, b, op);
	if (r == nullptr) {
		check(false, "Compare returned null");
		return false;
	}
	const bool truth = !IsFalse(r);
	Decref(r);
	return truth;
}

int main() {
	Initialize();

	// 1) 数值哈希合同：1 / True / 1.0 / Decimal("1.00") 同哈希。
	{
		Integer* one = New<Integer>(static_cast<int64_t>(1));
		Float* fone = New<Float>(1.0);
		Decimal* done = New<Decimal>(std::string("1.00"));
		check(hash_value(one) == hash_value(Boolean::True()),
		      "Integer 1 and True share hash");
		check(hash_value(one) == hash_value(fone),
		      "Integer 1 and Float 1.0 share hash");
		check(hash_value(one) == hash_value(done),
		      "Integer 1 and Decimal 1.00 share hash");
		check(hash_value(New<Decimal>(std::string("1.0"))) ==
		          hash_value(New<Decimal>(std::string("1.00"))),
		      "equal Decimal representations share hash");
		check(hash_value(New<Float>(0.0)) == hash_value(New<Float>(-0.0)),
		      "±0.0 share hash");
		check(hash_value(New<Decimal>(std::string("NaN"))) ==
		          hash_value(New<Decimal>(std::string("NaN"))),
		      "Decimal NaN hash stable");
		Decref(one);
		Decref(fone);
		Decref(done);
	}

	// 2) NaN：== False、!= True，同一对象与不同对象一致；有序比较 False。
	{
		Decimal* n1 = New<Decimal>(std::string("NaN"));
		Decimal* n2 = New<Decimal>(std::string("NaN"));
		Float* f1 = New<Float>(std::nan(""));
		check(!compare_eq(n1, n1, 2), "Decimal NaN self EQ false");
		check(compare_eq(n1, n1, 3), "Decimal NaN self NE true");
		check(!compare_eq(n1, n2, 2), "Decimal NaN EQ false");
		check(compare_eq(n1, n2, 3), "Decimal NaN NE true");
		for (int op : {0, 1, 4, 5}) {
			check(!compare_eq(n1, n2, op), "Decimal NaN ordered false");
		}
		check(!compare_eq(f1, f1, 2), "Float NaN self EQ false");
		check(compare_eq(f1, f1, 3), "Float NaN self NE true");
		check(!compare_eq(f1, n1, 2), "Float/Decimal NaN EQ false");
		check(compare_eq(f1, n1, 3), "Float/Decimal NaN NE true");
		Decref(n1);
		Decref(n2);
		Decref(f1);
	}

	// 2b) 表驱动：等值组同哈希，Inf/±0 规则稳定。
	{
		struct Row {
			int64_t int_value;
			double float_value;
			const char* decimal_text;
		};
		const Row rows[] = {
			{0, 0.0, "0.000"},
			{42, 42.0, "42.0"},
			{9007199254740992LL, 9007199254740992.0, "9007199254740992"},
		};
		bool ok = true;
		for (const Row& r : rows) {
			Integer* i = New<Integer>(r.int_value);
			Float* f = New<Float>(r.float_value);
			Decimal* d = New<Decimal>(std::string(r.decimal_text));
			const int64_t hi = hash_value(i);
			ok = ok && hi == hash_value(f) && hi == hash_value(d);
			ok = ok && compare_eq(i, f, 2) && compare_eq(f, d, 2);
			Decref(i); Decref(f); Decref(d);
		}
		check(ok, "equal numeric groups share hash");

		Float* inf = New<Float>(INFINITY);
		Decimal* dec_inf = New<Decimal>(std::string("Infinity"));
		check(compare_eq(inf, dec_inf, 2), "Float/Decimal +Infinity equal");
		check(hash_value(inf) == hash_value(dec_inf), "+Infinity hash stable");
		Decref(inf); Decref(dec_inf);

		Integer* big = New<Integer>(INT64_C(9007199254740993));
		Float* bigf = New<Float>(9007199254740992.0);
		check(!compare_eq(big, bigf, 2), "2^53+1 != neighboring double");
		Decref(big); Decref(bigf);
	}

	// 3) 跨类型数值相等仍走统一协议。
	{
		Integer* one = New<Integer>(static_cast<int64_t>(1));
		Float* fone = New<Float>(1.0);
		Decimal* done = New<Decimal>(std::string("1"));
		check(compare_eq(one, Boolean::True(), 2), "1 == True");
		check(compare_eq(one, fone, 2), "1 == 1.0");
		check(compare_eq(fone, done, 2), "1.0 == Decimal(1)");
		check(compare_eq(done, one, 2), "Decimal(1) == 1");
		Decref(one);
		Decref(fone);
		Decref(done);
	}

	Finalize();
	if (g_fail == 0) {
		std::cout << "EQUALITY SELFTEST PASS" << std::endl;
		return 0;
	}
	std::cerr << g_fail << " check(s) failed" << std::endl;
	return 1;
}
