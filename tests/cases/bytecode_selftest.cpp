// docx 二次审计 C++ 自测：BC-001/BC-002 字节码校验/LEB128、
// STR-001 字节码字符串常量 NUL 往返、PARSER-002 解析入口状态隔离。
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "abi/Pycp.hpp"
#include "abi/PycpNativeExt.hpp"
#include "bytecode/PycpBytecode.hpp"
#include "object/PycpManager.hpp"
#include "object/PycpGC.hpp"
#include "object/PycpString.hpp"

using namespace Pycp;
using namespace Pycp::BC;

static int g_fail = 0;
static void check(bool cond, const char* what) {
	if (!cond) {
		std::cerr << "[FAIL] " << what << std::endl;
		++g_fail;
	}
}

static bool deserialize_throws(const std::vector<uint8_t>& bytes) {
	try {
		BC::Module m = Deserialize(bytes.data(), bytes.size());
		(void)m;
		return false;
	} catch (const Exception&) {
		return true;
	}
}

static BC::Module base_module() {
	BC::Module m;
	m.source_path = "test.pycp";
	m.symtab.push_back("f");
	CodeObject co;
	co.name = "f";
	co.nparams = 0;
	co.nlocals = 0;
	Instruction a;
	a.op = Op::LOAD_TRUE;
	a.operand = 0;
	Instruction b;
	b.op = Op::HALT;
	b.operand = 0;
	co.code.push_back(a);
	co.code.push_back(b);
	co.linenos.push_back(-1);
	co.linenos.push_back(-1);
	m.code_objects.push_back(std::move(co));
	return m;
}

int main() {
	Initialize();

	// 1) LEB128 边界往返
	{
		const uint64_t uvals[] = {0, 1, 127, 128, 255, 16383, 16384,
		                          0xFFFFFFFFULL, 0x7FFFFFFFFFFFFFFFULL,
		                          0x8000000000000000ULL,
		                          0xFFFFFFFFFFFFFFFFULL};
		bool ok = true;
		for (uint64_t v : uvals) {
			std::vector<uint8_t> out;
			WriteULEB128(out, v);
			std::size_t off = 0;
			try {
				const uint64_t r = ReadULEB128(out.data(), out.size(), off);
				if (r != v || off != out.size()) ok = false;
			} catch (const Exception&) {
				ok = false;
			}
		}
		check(ok, "ULEB128 roundtrip boundaries");

		const int64_t svals[] = {0, 1, -1, 63, 64, -64, -65, 127, 128,
		                         -123456789012345LL,
		                         INT64_MAX, INT64_MIN};
		bool sok = true;
		for (int64_t v : svals) {
			std::vector<uint8_t> out;
			WriteSLEB128(out, v);
			std::size_t off = 0;
			try {
				const int64_t r = ReadSLEB128(out.data(), out.size(), off);
				if (r != v || off != out.size()) sok = false;
			} catch (const Exception&) {
				sok = false;
			}
		}
		check(sok, "SLEB128 roundtrip boundaries");

		// 写入端必须产生最短编码（避免过度编码导致语义分歧）。
		std::vector<uint8_t> z, s64, sm1, umax;
		WriteULEB128(z, 0);
		WriteSLEB128(s64, 64);
		WriteSLEB128(sm1, -1);
		WriteULEB128(umax, UINT64_MAX);
		check(z == std::vector<uint8_t>{0x00}, "ULEB canonical zero");
		check(s64 == std::vector<uint8_t>{0xC0, 0x00}, "SLEB canonical 64");
		check(sm1 == std::vector<uint8_t>{0x7F}, "SLEB canonical -1");
		check(umax.size() == 10 && umax[9] == 0x01, "ULEB canonical uint64 max");
	}

	// 2) 非法/截断 LEB128
	{
		auto throws_uleb = [](std::vector<uint8_t> b) {
			std::size_t off = 0;
			try { (void)ReadULEB128(b.data(), b.size(), off); return false; }
			catch (const Exception&) { return true; }
		};
		auto throws_sleb = [](std::vector<uint8_t> b) {
			std::size_t off = 0;
			try { (void)ReadSLEB128(b.data(), b.size(), off); return false; }
			catch (const Exception&) { return true; }
		};
		check(throws_uleb({0x80}), "ULEB truncated rejected");
		check(throws_uleb({0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x02}),
		      "ULEB 10th payload > 1 rejected");
		check(throws_uleb({0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x81}),
		      "ULEB 10th continuation rejected");
		check(throws_sleb({0x80}), "SLEB truncated rejected");
		check(throws_sleb({0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x01}),
		      "SLEB invalid 10th byte rejected");
		check(throws_sleb({0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80}),
		      "SLEB 10th continuation rejected");
	}

	// 2b) section 长度边界与尾随数据
	{
		const BC::Module m = base_module();
		const std::vector<uint8_t> good = Serialize(m);
		check(good.size() > 16, "base module serialized");

		std::vector<uint8_t> zero_len = good;
		zero_len[12] = zero_len[13] = zero_len[14] = zero_len[15] = 0;
		check(deserialize_throws(zero_len), "zero section length rejected");

		std::vector<uint8_t> huge_len = good;
		huge_len[12] = huge_len[13] = huge_len[14] = huge_len[15] = 0xFF;
		check(deserialize_throws(huge_len), "oversized section length rejected");

		std::vector<uint8_t> trailing = good;
		trailing.push_back(0x00);
		check(deserialize_throws(trailing), "trailing data rejected");
		check(!deserialize_throws(good), "valid module accepted");
	}

	// 2c) 固定种子伪随机畸形输入：安全拒绝，不崩溃。
	{
		const BC::Module m = base_module();
		const std::vector<uint8_t> good = Serialize(m);
		uint64_t seed = 0x9E3779B97F4A7C15ULL;
		int rejected = 0;
		for (int i = 0; i < 256; ++i) {
			std::vector<uint8_t> bad = good;
			seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
			std::size_t pos = 12 + static_cast<std::size_t>((seed >> 33) % (bad.size() - 12));
			bad[pos] = static_cast<uint8_t>(seed >> 56);
			if (deserialize_throws(bad)) ++rejected;
		}
		check(rejected > 0, "random malformed inputs rejected safely");
	}

	// 3) 正常序列化/反序列化 + 字符串常量内嵌 NUL 往返（STR-001）
	{
		BC::Module m = base_module();
		Constant c;
		c.kind = ConstKind::STRING;
		c.str_value = std::string("a\0b", 3);
		m.const_pool.push_back(c);
		// 指令改为 LOAD_CONST 0 / HALT
		m.code_objects[0].code[0].op = Op::LOAD_CONST;
		m.code_objects[0].code[0].operand = 0;

		const std::vector<uint8_t> bytes = Serialize(m);
		try {
			BC::Module dm = Deserialize(bytes.data(), bytes.size());
			check(dm.runtime_consts.size() == 1, "roundtrip const count");
			if (dm.runtime_consts.size() == 1) {
				Object* o = dm.runtime_consts[0];
				const bool is_str = o != nullptr && o->is_type("String");
				check(is_str, "roundtrip string constant type");
				if (is_str) {
					const std::string got = static_cast<String*>(o)->get_value();
					check(got.size() == 3 && got[1] == '\0',
					      "roundtrip string constant preserves NUL");
				}
				GC::RemoveRoot(o);
				Decref(o);
			}
		} catch (const Exception& e) {
			check(false, "valid bytecode roundtrip threw");
			std::cerr << e.what() << std::endl;
		}
	}

	// 4) 畸形字节码：版本 / 截断 / 非法 opcode / 非法索引 / 非法跳转
	{
		const BC::Module m = base_module();
		const std::vector<uint8_t> good = Serialize(m);

		std::vector<uint8_t> bad_magic = good;
		bad_magic[0] ^= 0xFF;
		check(deserialize_throws(bad_magic), "bad magic rejected");

		std::vector<uint8_t> bad_minor = good;
		bad_minor[6] = 0xFF;
		bad_minor[7] = 0x7F;
		check(deserialize_throws(bad_minor), "future minor version rejected");

		std::vector<uint8_t> truncated = good;
		truncated.resize(truncated.size() - 1);
		check(deserialize_throws(truncated), "truncated bytecode rejected");

		BC::Module badop = base_module();
		badop.code_objects[0].code[0].op = static_cast<Op>(0xFE);
		check(deserialize_throws(Serialize(badop)), "invalid opcode rejected");

		BC::Module badidx = base_module();
		badidx.code_objects[0].code[0].op = Op::LOAD_CONST;
		badidx.code_objects[0].code[0].operand = 0; // const_pool 为空
		check(deserialize_throws(Serialize(badidx)), "invalid const index rejected");

		BC::Module badjump = base_module();
		badjump.code_objects[0].code[0].op = Op::JUMP;
		badjump.code_objects[0].code[0].operand = 100;
		check(deserialize_throws(Serialize(badjump)), "invalid jump target rejected");

		BC::Module badkind = base_module();
		Constant c;
		c.kind = static_cast<ConstKind>(99);
		badkind.const_pool.push_back(c);
		check(deserialize_throws(Serialize(badkind)), "invalid constant kind rejected");

		BC::Module badlocals = base_module();
		badlocals.symtab.push_back("x");
		badlocals.code_objects[0].names.push_back("x");
		check(deserialize_throws(Serialize(badlocals)), "local name/slot mismatch rejected");

		// 栈/控制流验证（Verifier）：下溢、汇合点栈深不一致、CALL_KW 负操作数、
		// 异常处理器未配对、MATCH_EXCEPT 越界使用。
		BC::Module underflow = base_module();
		underflow.code_objects[0].code = {
			{ Op::POP_TOP, 0 }, { Op::HALT, 0 },
		};
		check(deserialize_throws(Serialize(underflow)), "stack underflow rejected");

		BC::Module badmerge = base_module();
		badmerge.code_objects[0].code = {
			{ Op::LOAD_TRUE, 0 }, { Op::JUMP_IF_FALSE, 2 },
			{ Op::LOAD_TRUE, 0 }, { Op::HALT, 0 },
		};
		check(deserialize_throws(Serialize(badmerge)), "inconsistent merge stack rejected");

		BC::Module badcallkw = base_module();
		badcallkw.code_objects[0].code = {
			{ Op::CALL_KW, -1 }, { Op::HALT, 0 },
		};
		check(deserialize_throws(Serialize(badcallkw)), "negative CALL_KW operand rejected");

		BC::Module badhandler = base_module();
		badhandler.code_objects[0].code = {
			{ Op::POP_HANDLER, 0 }, { Op::HALT, 0 },
		};
		check(deserialize_throws(Serialize(badhandler)), "unmatched POP_HANDLER rejected");

		BC::Module badmatch = base_module();
		badmatch.symtab.push_back("ValueError");
		badmatch.code_objects[0].code = {
			{ Op::MATCH_EXCEPT, 0 }, { Op::HALT, 0 },
		};
		check(deserialize_throws(Serialize(badmatch)), "MATCH_EXCEPT outside handler rejected");

		BC::Module badconst = base_module();
		Constant good_str;
		good_str.kind = ConstKind::STRING;
		good_str.str_value = "leak-check";
		badconst.const_pool.push_back(good_str);
		Constant bad_decimal;
		bad_decimal.kind = ConstKind::DECIMAL;
		bad_decimal.str_value = "not-a-decimal";
		badconst.const_pool.push_back(bad_decimal);
		const std::size_t before = GC::LiveCount();
		check(deserialize_throws(Serialize(badconst)), "invalid decimal constant rejected");
		GC::Collect();
		check(GC::LiveCount() == before, "failed deserialize does not leak roots");
	}

	// 5) 解析入口状态隔离（PARSER-002）：不同语法阶段错误后仍可解析合法源码
	{
		bool ok = true;
		const char* bad_sources[] = {
			"let x = (",          // 表达式中途
			"func f(",            // 函数参数
			"let m = {\"a\":",    // 容器字面量
			"if True {",          // 代码块
		};
		for (const char* bad_src : bad_sources) {
			for (int i = 0; i < 2; ++i) {
				try {
					Object* bad = ParseSourceString(bad_src, "<bad>");
					if (bad != nullptr) Decref(bad);
					ok = false;
				} catch (const Exception&) {
					// 预期语法错误
				}
				try {
					Object* ast = ParseSourceString("let y = 1\n", "<good>");
					if (ast == nullptr || !ast->is_type("Program")) ok = false;
					if (ast != nullptr) Decref(ast);
				} catch (const Exception&) {
					ok = false;
				}
			}
		}
		check(ok, "parser state isolated after errors");
	}

	Finalize();
	if (g_fail == 0) {
		std::cout << "BYTECODE SELFTEST PASS" << std::endl;
		return 0;
	}
	std::cerr << g_fail << " check(s) failed" << std::endl;
	return 1;
}
