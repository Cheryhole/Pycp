#include "bytecode/PycpBytecode.hpp"

#include <climits>
#include <functional>
#include <map>
#include <queue>
#include <tuple>
#include <unordered_set>

namespace Pycp::BC {

// =============================================================
// 文件头常量定义（值统一来自 Pycp::config 常量，见 PycpConfig.hpp）
// =============================================================

// 魔数 "CYCP" 从 config 字符串常量逐字节派生（保持 extern 数组定义）。
const uint8_t MAGIC[4] = {
	static_cast<uint8_t>(Pycp::BYTECODE_MAGIC[0]),
	static_cast<uint8_t>(Pycp::BYTECODE_MAGIC[1]),
	static_cast<uint8_t>(Pycp::BYTECODE_MAGIC[2]),
	static_cast<uint8_t>(Pycp::BYTECODE_MAGIC[3]),
};
const uint16_t FORMAT_VERSION_MAJOR = Pycp::BYTECODE_VERSION_MAJOR;
const uint16_t FORMAT_VERSION_MINOR = Pycp::BYTECODE_VERSION_MINOR;

// =============================================================
// 小端读写辅助
// =============================================================

namespace {

inline void put_u8(std::vector<uint8_t>& out, uint8_t v) { out.push_back(v); }

inline void put_u16(std::vector<uint8_t>& out, uint16_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
}

inline void put_u32(std::vector<uint8_t>& out, uint32_t v) {
	out.push_back(static_cast<uint8_t>(v & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
	out.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
}

inline uint8_t get_u8(const uint8_t* data, std::size_t size, std::size_t& off) {
	if (off + 1 > size) throw BytecodeError("unexpected end of data.");
	return data[off++];
}

inline uint16_t get_u16(const uint8_t* data, std::size_t size, std::size_t& off) {
	if (off + 2 > size) throw BytecodeError("unexpected end of data.");
	uint16_t v = static_cast<uint16_t>(data[off] | (data[off + 1] << 8));
	off += 2;
	return v;
}

inline uint32_t get_u32(const uint8_t* data, std::size_t size, std::size_t& off) {
	if (off + 4 > size) throw BytecodeError("unexpected end of data.");
	uint32_t v = static_cast<uint32_t>(data[off]) |
	             (static_cast<uint32_t>(data[off + 1]) << 8) |
	             (static_cast<uint32_t>(data[off + 2]) << 16) |
	             (static_cast<uint32_t>(data[off + 3]) << 24);
	off += 4;
	return v;
}

inline void put_bytes(std::vector<uint8_t>& out, const uint8_t* p, std::size_t n) {
	out.insert(out.end(), p, p + n);
}


inline int64_t bits_to_int64(uint64_t bits) {
	if (bits <= static_cast<uint64_t>(INT64_MAX)) {
		return static_cast<int64_t>(bits);
	}
	return -static_cast<int64_t>(~bits) - 1;
}

} // anonymous namespace

// =============================================================
// LEB128 实现
// =============================================================

void WriteULEB128(std::vector<uint8_t>& out, uint64_t value) {
	do {
		uint8_t byte = static_cast<uint8_t>(value & 0x7F);
		value >>= 7;
		if (value != 0) byte |= 0x80;
		out.push_back(byte);
	} while (value != 0);
}

uint64_t ReadULEB128(const uint8_t* data, std::size_t size, std::size_t& offset) {
	uint64_t result = 0;
	for (unsigned i = 0; i < 10; ++i) {
		if (offset >= size) throw BytecodeError("truncated LEB128.");
		const uint8_t byte = data[offset++];
		const uint8_t payload = static_cast<uint8_t>(byte & 0x7F);
		if (i == 9) {
			if ((byte & 0x80) != 0) throw BytecodeError("LEB128 overflow.");
			if (payload > 1) throw BytecodeError("LEB128 overflow.");
			result |= static_cast<uint64_t>(payload) << 63;
			return result;
		}
		result |= static_cast<uint64_t>(payload) << (7 * i);
		if ((byte & 0x80) == 0) return result;
	}
	throw BytecodeError("LEB128 overflow.");
}

void WriteSLEB128(std::vector<uint8_t>& out, int64_t value) {
	// 以 uint64_t 逻辑右移 + 显式符号填充实现，避免负数有符号右移的实现定义行为。
	const bool negative = value < 0;
	uint64_t v = static_cast<uint64_t>(value);
	bool more = true;
	while (more) {
		uint8_t byte = static_cast<uint8_t>(v & 0x7F);
		v = (v >> 7) | (negative ? (~uint64_t(0) << 57) : 0);
		const bool sign = (byte & 0x40) != 0;
		more = !((v == 0 && !sign) ||
		         (v == ~uint64_t(0) && sign));
		if (more) byte |= 0x80;
		out.push_back(byte);
	}
}

int64_t ReadSLEB128(const uint8_t* data, std::size_t size, std::size_t& offset) {
	uint64_t result = 0;
	uint8_t byte = 0;
	for (unsigned i = 0; i < 10; ++i) {
		if (offset >= size) throw BytecodeError("truncated SLEB128.");
		byte = data[offset++];
		const uint8_t payload = static_cast<uint8_t>(byte & 0x7F);
		if (i == 9) {
			// 第 10 字节只承载 bit63 与符号扩展位：正数 0x00、负数 0x7F；
			// 其余位组合属于溢出/非法编码，且不得继续带 continuation 位。
			if ((byte & 0x80) != 0) throw BytecodeError("SLEB128 overflow.");
			if (payload != 0x00 && payload != 0x7F) {
				throw BytecodeError("SLEB128 overflow.");
			}
			result |= static_cast<uint64_t>(payload & 0x01) << 63;
			return bits_to_int64(result);
		}
		result |= static_cast<uint64_t>(payload) << (7 * i);
		if ((byte & 0x80) == 0) {
			const unsigned shift = 7 * (i + 1);
			if ((byte & 0x40) != 0 && shift < 64) {
				result |= (~uint64_t(0)) << shift;
			}
			return bits_to_int64(result);
		}
	}
	throw BytecodeError("SLEB128 overflow.");
}

// =============================================================
// 序列化
// =============================================================

std::vector<uint8_t> Serialize(const Module& module) {
	std::vector<uint8_t> out;

	// ---- 文件头 ----
	put_bytes(out, MAGIC, 4);
	put_u16(out, FORMAT_VERSION_MAJOR);
	put_u16(out, FORMAT_VERSION_MINOR);
	put_u32(out, 0); // flags 预留

	// ---- 源文件路径段 ----
	{
		std::vector<uint8_t> seg;
		WriteULEB128(seg, module.source_path.size());
		put_bytes(seg, reinterpret_cast<const uint8_t*>(module.source_path.data()),
		          module.source_path.size());
		put_u32(out, static_cast<uint32_t>(seg.size()));
		put_bytes(out, seg.data(), seg.size());
	}

	// ---- 常量池段 ----
	{
		std::vector<uint8_t> seg;
		WriteULEB128(seg, module.const_pool.size());
		for (const auto& c : module.const_pool) {
			seg.push_back(static_cast<uint8_t>(c.kind));
			if (c.kind == ConstKind::INTEGER) {
				WriteSLEB128(seg, c.int_value);
			} else if (c.kind == ConstKind::STRING) {
				WriteULEB128(seg, c.str_value.size());
				put_bytes(seg, reinterpret_cast<const uint8_t*>(c.str_value.data()),
				          c.str_value.size());
			} else if (c.kind == ConstKind::FLOAT) {
				// 8 字节 IEEE 754 bit pattern，小端逐字节写入
				uint64_t bits = 0;
				static_assert(sizeof(bits) == sizeof(c.float_value),
				              "double must be 64-bit");
				std::memcpy(&bits, &c.float_value, sizeof(bits));
				for (int b = 0; b < 8; ++b) {
					seg.push_back(static_cast<uint8_t>((bits >> (8 * b)) & 0xFF));
				}
			} else if (c.kind == ConstKind::DECIMAL) {
				// 文本形式（科学计数法），长度前缀 + 字节串（同 STRING）
				WriteULEB128(seg, c.str_value.size());
				put_bytes(seg, reinterpret_cast<const uint8_t*>(c.str_value.data()),
				          c.str_value.size());
			}
			// NONE 无附加数据
		}
		put_u32(out, static_cast<uint32_t>(seg.size()));
		put_bytes(out, seg.data(), seg.size());
	}

	// ---- 符号表段 ----
	// 注意：代码对象名 / 函数局部名 / 类名 / 父类名 / 成员名 / 方法名都以
	// 「符号表索引」形式写入，而编译器只 intern 了指令操作数实际用到的名字。
	// 诸如类方法名 __initialize__、隐式生成的 __init_defaults__、成员变量名、
	// 未被引用的形参名等可能不在 module.symtab 中；若按索引 0 兜底，反序列化
	// 后这些名字会退化为 "<module>"（曾导致 .cpycp 加载的类丢失 __initialize__，
	// 实例属性永不初始化）。此处先构造符号表副本并补齐所有待写名字：只在末尾
	// 追加新名字，既有索引保持不变，故 LOAD_VAR/LOAD_ATTR 等操作数仍然有效。
	std::vector<std::string> symtab = module.symtab;
	auto name_index = [&symtab](const std::string& n) -> std::size_t {
		for (std::size_t i = 0; i < symtab.size(); ++i) {
			if (symtab[i] == n) return i;
		}
		symtab.push_back(n);
		return symtab.size() - 1;
	};
	// 预扫描（顺序稳定）：先补代码对象相关名，再补类相关名。
	for (const auto& co : module.code_objects) {
		name_index(co.name);
		for (const auto& n : co.names) name_index(n);
	}
	for (const auto& cd : module.classes) {
		name_index(cd.name);
		if (!cd.parent_name.empty()) name_index(cd.parent_name);
		for (const auto& mn : cd.member_names) name_index(mn);
		for (const auto& m : cd.methods) name_index(m.first);
	}
	{
		std::vector<uint8_t> seg;
		WriteULEB128(seg, symtab.size());
		for (const auto& name : symtab) {
			WriteULEB128(seg, name.size());
			put_bytes(seg, reinterpret_cast<const uint8_t*>(name.data()), name.size());
		}
		put_u32(out, static_cast<uint32_t>(seg.size()));
		put_bytes(out, seg.data(), seg.size());
	}

	// ---- 导入表段（imports）----
	{
		std::vector<uint8_t> seg;
		WriteULEB128(seg, module.imports.size());
		for (std::size_t i = 0; i < module.imports.size(); ++i) {
			const auto& name = module.imports[i];
			WriteULEB128(seg, name.size());
			put_bytes(seg, reinterpret_cast<const uint8_t*>(name.data()), name.size());
			// 行号（缺失时以 -1 补齐）
			int lineno = (i < module.import_linenos.size()) ? module.import_linenos[i] : -1;
			WriteSLEB128(seg, lineno);
		}
		put_u32(out, static_cast<uint32_t>(seg.size()));
		put_bytes(out, seg.data(), seg.size());
	}

	// ---- 代码对象表段 ----
	{
		std::vector<uint8_t> seg;
		WriteULEB128(seg, module.code_objects.size());
		for (const auto& co : module.code_objects) {
			// name（符号索引）
			WriteULEB128(seg, name_index(co.name));
			WriteULEB128(seg, co.nparams);
			WriteULEB128(seg, co.default_count); // format minor >= 1
			// 形参种类（format minor >= 3）：声明顺序、每形参 1 字节。
			WriteULEB128(seg, co.param_kinds.size());
			for (uint8_t kind : co.param_kinds) {
				put_u8(seg, kind);
			}
			WriteULEB128(seg, co.nlocals);

			// 局部变量名表（符号索引序列）
			WriteULEB128(seg, co.names.size());
			for (const auto& n : co.names) {
				WriteULEB128(seg, name_index(n));
			}

			// 指令流
			WriteULEB128(seg, co.code.size());
			for (const auto& ins : co.code) {
				seg.push_back(static_cast<uint8_t>(ins.op));
				WriteSLEB128(seg, ins.operand);
			}

			// 行号表（与指令流逐条对齐，缺失时以 -1 补齐）
			WriteULEB128(seg, co.linenos.size());
			for (int ln : co.linenos) {
				WriteSLEB128(seg, ln);
			}
		}
		put_u32(out, static_cast<uint32_t>(seg.size()));
		put_bytes(out, seg.data(), seg.size());
	}

	// ---- 类定义表段 ----
	{
		std::vector<uint8_t> seg;
		WriteULEB128(seg, module.classes.size());
		for (const auto& cd : module.classes) {
			// 类名（符号索引）
			WriteULEB128(seg, name_index(cd.name));

			// 父类名（符号索引 + 1，0 表示无父类）
			if (cd.parent_name.empty()) {
				WriteULEB128(seg, 0);
			} else {
				WriteULEB128(seg, name_index(cd.parent_name) + 1);
			}

			// 成员变量名表（符号索引序列）
			WriteULEB128(seg, cd.member_names.size());
			for (const auto& mn : cd.member_names) {
				WriteULEB128(seg, name_index(mn));
			}

			// 成员装饰器栈槽序号分组（与 member_names 对齐；空组表示无装饰器）。
			// 每组编码为「组内槽数 + 各槽位」，支持叠加装饰器。
			WriteULEB128(seg, cd.member_decorators.size());
			for (const auto& slots : cd.member_decorators) {
				WriteULEB128(seg, slots.size());
				for (uint32_t d : slots) {
					WriteULEB128(seg, d);
				}
			}

			// 方法表：方法名（符号索引）+ 方法代码对象索引
			WriteULEB128(seg, cd.methods.size());
			for (const auto& m : cd.methods) {
				WriteULEB128(seg, name_index(m.first));
				WriteULEB128(seg, m.second);
			}

			// 方法装饰器栈槽序号分组（与 methods 对齐；空组表示无装饰器）。
			WriteULEB128(seg, cd.method_decorators.size());
			for (const auto& slots : cd.method_decorators) {
				WriteULEB128(seg, slots.size());
				for (uint32_t d : slots) {
					WriteULEB128(seg, d);
				}
			}

			// 装饰器对象总数
			WriteULEB128(seg, cd.decorator_count);
		}
		put_u32(out, static_cast<uint32_t>(seg.size()));
		put_bytes(out, seg.data(), seg.size());
	}

	return out;
}

// =============================================================
// 自由变量名计算（闭包捕获用）
// =============================================================

void ComputeFreeNames(Module& module) {
	const std::size_t n = module.code_objects.size();
	if (n == 0) return;

	// 1) 直接自由名：指令引用了（LOAD_VAR/STORE_VAR）但不属于自身局部名的名字。
	//    这些名字在运行期只能经 captured 链或 globals 解析；若由外层函数的
	//    局部槽提供，则外层帧退出时必须保留该槽位。
	std::vector<std::unordered_set<std::string>> direct(n);
	for (std::size_t i = 0; i < n; ++i) {
		const CodeObject& co = module.code_objects[i];
		std::unordered_set<std::string> locals(co.names.begin(), co.names.end());
		for (const Instruction& ins : co.code) {
			if (ins.op != Op::LOAD_VAR && ins.op != Op::STORE_VAR) continue;
			const std::size_t idx = static_cast<std::size_t>(ins.operand);
			if (idx >= module.symtab.size()) continue;
			const std::string& name = module.symtab[idx];
			if (locals.find(name) == locals.end()) direct[i].insert(name);
		}
	}

	// 2) 嵌套关系：MAKE_FUNCTION 操作数指向本代码对象内创建的函数。
	std::vector<std::vector<std::size_t>> nested(n);
	for (std::size_t i = 0; i < n; ++i) {
		for (const Instruction& ins : module.code_objects[i].code) {
			if (ins.op != Op::MAKE_FUNCTION) continue;
			const std::size_t f = static_cast<std::size_t>(ins.operand);
			if (f < n) nested[i].push_back(f);
		}
	}

	// 3) 后序 DFS 求传递闭包（state 防递归函数造成的环）。
	std::vector<int> state(n, 0); // 0=未访问 1=进行中 2=已完成
	std::function<void(std::size_t)> dfs = [&](std::size_t i) {
		if (state[i] == 1) return; // 环（自递归）：直接返回，后续仍会并集
		if (state[i] == 2) return;
		state[i] = 1;
		for (std::size_t child : nested[i]) {
			dfs(child);
			for (const std::string& name : module.code_objects[child].free_names) {
				direct[i].insert(name);
			}
		}
		state[i] = 2;
		CodeObject& co = module.code_objects[i];
		co.free_names.assign(direct[i].begin(), direct[i].end());
	};
	for (std::size_t i = 0; i < n; ++i) dfs(i);
}

// =============================================================
// 反序列化
// =============================================================

namespace {

uint16_t narrow_u16(uint64_t v, const char* what) {
	if (v > 0xFFFFu) throw BytecodeError(std::string(what) + " out of range.");
	return static_cast<uint16_t>(v);
}
uint32_t narrow_u32(uint64_t v, const char* what) {
	if (v > 0xFFFFFFFFu) throw BytecodeError(std::string(what) + " out of range.");
	return static_cast<uint32_t>(v);
}
int32_t narrow_i32(int64_t v, const char* what) {
	if (v < INT32_MIN || v > INT32_MAX) {
		throw BytecodeError(std::string(what) + " out of range.");
	}
	return static_cast<int32_t>(v);
}
int narrow_int(int64_t v, const char* what) {
	if (v < INT_MIN || v > INT_MAX) {
		throw BytecodeError(std::string(what) + " out of range.");
	}
	return static_cast<int>(v);
}

// 绑定到单个 section [begin, end) 的读取器（BC-001）：所有读取均检查段边界。
class SectionReader {
public:
	SectionReader(const uint8_t* data, std::size_t begin, std::size_t end)
	    : data_(data), pos_(begin), end_(end) {}

	std::size_t pos() const { return pos_; }
	std::size_t end() const { return end_; }
	std::size_t remaining() const { return end_ - pos_; }

	uint8_t u8(const char* what) {
		if (pos_ >= end_) throw BytecodeError(std::string(what) + " truncated.");
		return data_[pos_++];
	}
	uint16_t u16(const char* what) {
		if (remaining() < 2) throw BytecodeError(std::string(what) + " truncated.");
		uint16_t v = static_cast<uint16_t>(data_[pos_] |
		                                   (data_[pos_ + 1] << 8));
		pos_ += 2;
		return v;
	}
	uint32_t u32(const char* what) {
		if (remaining() < 4) throw BytecodeError(std::string(what) + " truncated.");
		uint32_t v = static_cast<uint32_t>(data_[pos_]) |
		             (static_cast<uint32_t>(data_[pos_ + 1]) << 8) |
		             (static_cast<uint32_t>(data_[pos_ + 2]) << 16) |
		             (static_cast<uint32_t>(data_[pos_ + 3]) << 24);
		pos_ += 4;
		return v;
	}
	uint64_t u64(const char* what) {
		if (remaining() < 8) throw BytecodeError(std::string(what) + " truncated.");
		uint64_t v = 0;
		for (int b = 0; b < 8; ++b) {
			v |= static_cast<uint64_t>(data_[pos_ + b]) << (8 * b);
		}
		pos_ += 8;
		return v;
	}
	uint64_t uleb() { return ReadULEB128(data_, end_, pos_); }
	int64_t sleb() { return ReadSLEB128(data_, end_, pos_); }
	std::string str(const char* what) {
		const uint64_t len = uleb();
		if (len > remaining()) throw BytecodeError(std::string(what) + " truncated.");
		std::string s(reinterpret_cast<const char*>(data_ + pos_),
		              static_cast<std::size_t>(len));
		pos_ += static_cast<std::size_t>(len);
		return s;
	}
	void check_count(uint64_t count, const char* what) const {
		// 每个元素至少占 1 字节；count 超过段剩余字节说明必损坏/恶意。
		if (count > remaining()) {
			throw BytecodeError(std::string(what) + " count exceeds section size.");
		}
	}
	void require_end(const char* what) const {
		if (pos_ != end_) throw BytecodeError(std::string(what) + " has trailing bytes.");
	}
private:
	const uint8_t* data_;
	std::size_t pos_;
	std::size_t end_;
};

bool is_known_op(Op op) {
	switch (op) {
		case Op::LOAD_CONST: case Op::LOAD_VAR: case Op::STORE_VAR:
		case Op::LOAD_NONE: case Op::POP_TOP: case Op::DUP_TOP:
		case Op::LOAD_TRUE: case Op::LOAD_FALSE:
		case Op::BINARY_ADD: case Op::BINARY_SUB: case Op::BINARY_MUL:
		case Op::BINARY_DIV: case Op::BINARY_POW: case Op::UNARY_NEG:
		case Op::UNARY_NOT: case Op::COMPARE_OP: case Op::CONTAINS_OP:
		case Op::JUMP: case Op::JUMP_IF_FALSE: case Op::JUMP_IF_TRUE:
		case Op::BREAK: case Op::GET_ITER: case Op::FOR_ITER:
		case Op::MAKE_FUNCTION: case Op::CALL: case Op::RETURN:
		case Op::RETURN_NONE: case Op::LOAD_MODULE: case Op::GET_ATTR:
		case Op::MAKE_CLASS: case Op::LOAD_ATTR: case Op::STORE_ATTR:
		case Op::BUILD_LIST: case Op::GET_ITEM: case Op::SET_ITEM:
		case Op::BUILD_MAP: case Op::MARK_BINDING: case Op::CALL_KW:
		case Op::HALT: case Op::MATCH_ERROR: case Op::BINARY_LSHIFT:
		case Op::BINARY_RSHIFT: case Op::CONTINUE: case Op::BINARY_BIT_OR:
		case Op::BINARY_BIT_XOR: case Op::BINARY_BIT_AND:
		case Op::LOAD_DEFAULT_OBJECT: case Op::STORE_VAR_ASSIGN:
		case Op::PUSH_HANDLER: case Op::POP_HANDLER: case Op::MATCH_EXCEPT:
		case Op::THROW: case Op::FATAL:
			return true;
		default:
			return false;
	}
}

// 反序列化后的结构校验（BC-001）：在重建运行时常量前拒绝畸形模块。
// =============================================================
// Bytecode Verifier：栈深度与控制流（CFG）数据流验证
// -------------------------------------------------------------
// 基于 VM 的精确栈语义，对每个 CodeObject 做 worklist 抽象解释：
//   * 检查栈下溢、汇合点栈深一致性、最大栈深上限；
//   * 检查 CALL_KW 打包操作数、PUSH_HANDLER/POP_HANDLER 配对与
//     MATCH_EXCEPT 位于异常处理器区域；
//   * 检查操作数栈在终止指令处的合法性。
// 注意：Verifier 降低非法字节码破坏运行时状态的风险，不等于沙箱。
// =============================================================
constexpr std::size_t kMaxCodeSize = 1u << 20;
constexpr std::size_t kMaxStackDepth = 1u << 20;
constexpr std::size_t kMaxVerifyStates = 200000;

struct VerifyState {
	std::size_t pc;
	std::size_t depth;
	std::size_t handlers;
};

void VerifyCodeObject(const Module& module, const CodeObject& co,
                      const std::string& label) {
	if (co.code.size() > kMaxCodeSize) {
		throw BytecodeError("code object too large: " + label);
	}
	if (co.code.empty()) return;

	auto fail = [&](std::size_t pc, const char* reason) {
		throw BytecodeError(label + " pc=" + std::to_string(pc) + ": " + reason);
	};

	// MAKE_CLASS 消耗的装饰器 + 方法默认值为运行时栈上预压的值。
	auto make_class_pops = [&](int32_t operand, std::size_t pc) -> std::size_t {
		const auto idx = static_cast<std::size_t>(operand);
		if (idx >= module.classes.size()) fail(pc, "invalid class index.");
		const ClassDef& cd = module.classes[idx];
		std::size_t defaults = 0;
		for (const auto& m : cd.methods) {
			const std::size_t mi = static_cast<std::size_t>(m.second);
			if (mi < module.code_objects.size()) {
				defaults += module.code_objects[mi].default_count;
			}
		}
		return static_cast<std::size_t>(cd.decorator_count) + defaults;
	};

	// 指令栈效果：pops / pushes / fallthrough / jump / terminator
	struct Effect {
		std::size_t pops = 0;
		std::size_t pushes = 0;
		bool fallthrough = true;
		bool has_jump = false;
		std::size_t jump_target = 0;
		bool is_exception_target = false; // 从 PUSH_HANDLER 进入的分派路径
		bool terminator = false;
		bool push_handler = false;
		bool pop_handler = false;
		bool match_except = false;
	};

	auto effect_of = [&](std::size_t pc) -> Effect {
		const Instruction& ins = co.code[pc];
		Effect e;
		const auto target = [&]() -> std::size_t {
			const int64_t t = static_cast<int64_t>(pc) + ins.operand;
			if (t < 0 || t >= static_cast<int64_t>(co.code.size()))
				fail(pc, "invalid jump target.");
			return static_cast<std::size_t>(t);
		};
		switch (ins.op) {
			case Op::LOAD_CONST: case Op::LOAD_NONE: case Op::LOAD_DEFAULT_OBJECT:
			case Op::LOAD_TRUE: case Op::LOAD_FALSE: case Op::LOAD_VAR:
			case Op::LOAD_MODULE: case Op::MAKE_FUNCTION:
				e.pushes = 1; break;
			case Op::STORE_VAR: case Op::STORE_VAR_ASSIGN: case Op::POP_TOP:
			case Op::THROW: case Op::FATAL:
				e.pops = 1; break;
			case Op::DUP_TOP:
				e.pops = 1; e.pushes = 2; break;
			case Op::MATCH_EXCEPT:
				e.pops = 1; e.pushes = 1; e.match_except = true; break;
			case Op::MARK_BINDING:
				break;
			case Op::PUSH_HANDLER:
				e.push_handler = true; e.has_jump = true;
				e.jump_target = target(); e.is_exception_target = true;
				break;
			case Op::POP_HANDLER:
				e.pop_handler = true; break;
			case Op::BINARY_ADD: case Op::BINARY_SUB: case Op::BINARY_MUL:
			case Op::BINARY_DIV: case Op::BINARY_POW: case Op::BINARY_LSHIFT:
			case Op::BINARY_RSHIFT: case Op::BINARY_BIT_OR: case Op::BINARY_BIT_XOR:
			case Op::BINARY_BIT_AND: case Op::COMPARE_OP: case Op::CONTAINS_OP:
			case Op::GET_ITEM:
				e.pops = 2; e.pushes = 1; break;
			case Op::UNARY_NEG: case Op::UNARY_NOT: case Op::GET_ITER:
			case Op::GET_ATTR: case Op::LOAD_ATTR:
				e.pops = 1; e.pushes = 1; break;
			case Op::STORE_ATTR:
				e.pops = 2; break;
			case Op::SET_ITEM:
				e.pops = 3; break;
			case Op::MAKE_CLASS:
				e.pops = make_class_pops(ins.operand, pc); e.pushes = 1; break;
			case Op::CALL:
				if (ins.operand < 0) fail(pc, "negative call argc.");
				e.pops = static_cast<std::size_t>(ins.operand) + 1; e.pushes = 1; break;
			case Op::CALL_KW: {
				if (ins.operand < 0) fail(pc, "negative CALL_KW operand.");
				const std::size_t nkw = static_cast<std::size_t>(ins.operand) >> 16;
				const std::size_t npos = static_cast<std::size_t>(ins.operand) & 0xFFFFu;
				e.pops = npos + 2 * nkw + 1; e.pushes = 1; break;
			}
			case Op::BUILD_LIST:
				if (ins.operand < 0) fail(pc, "negative BUILD_LIST operand.");
				e.pops = static_cast<std::size_t>(ins.operand); e.pushes = 1; break;
			case Op::BUILD_MAP:
				if (ins.operand < 0) fail(pc, "negative BUILD_MAP operand.");
				e.pops = 2 * static_cast<std::size_t>(ins.operand); e.pushes = 1; break;
			case Op::JUMP:
				e.fallthrough = false; e.has_jump = true; e.jump_target = target(); break;
			case Op::JUMP_IF_FALSE: case Op::JUMP_IF_TRUE:
				e.pops = 1; e.has_jump = true; e.jump_target = target(); break;
			case Op::FOR_ITER:
				// 正常路径消耗迭代器并压入元素；StopIteration 跳转到目标时栈已弹出迭代器。
				e.pops = 1; e.pushes = 1; e.has_jump = true; e.jump_target = target(); break;
			case Op::BREAK: case Op::CONTINUE:
				e.fallthrough = false; e.has_jump = true; e.jump_target = target(); break;
			case Op::RETURN:
				e.pops = 1; e.fallthrough = false; e.terminator = true; break;
			case Op::RETURN_NONE: case Op::HALT: case Op::MATCH_ERROR:
				e.fallthrough = false; e.terminator = true; break;
			default:
				fail(pc, "unhandled opcode in verifier.");
		}
		return e;
	};

	// 预计算每 pc 的栈效果（同时校验动态操作数）。
	std::vector<Effect> effects(co.code.size());
	for (std::size_t pc = 0; pc < co.code.size(); ++pc) effects[pc] = effect_of(pc);

	// 汇合点状态：pc -> (depth, handlers)；同一 pc 出现不同栈深即拒绝。
	std::map<std::size_t, std::pair<std::size_t, std::size_t>> seen;
	std::queue<VerifyState> work;
	auto push_state = [&](std::size_t pc, std::size_t depth, std::size_t handlers) {
		if (depth > kMaxStackDepth) fail(pc, "stack depth limit exceeded.");
		auto it = seen.find(pc);
		if (it != seen.end()) {
			if (it->second.first != depth || it->second.second != handlers) {
				fail(pc, "inconsistent stack/handler state at control-flow merge.");
			}
			return;
		}
		if (seen.size() >= kMaxVerifyStates) fail(pc, "verifier state limit exceeded.");
		seen[pc] = {depth, handlers};
		work.push({pc, depth, handlers});
	};
	push_state(0, 0, 0);

	while (!work.empty()) {
		const VerifyState st = work.front();
		work.pop();
		const Effect& e = effects[st.pc];
		if (e.match_except && st.handlers == 0) {
			fail(st.pc, "MATCH_EXCEPT outside exception handler.");
		}
		if (e.pop_handler && st.handlers == 0) {
			fail(st.pc, "POP_HANDLER without matching PUSH_HANDLER.");
		}
		if (e.pops > st.depth) fail(st.pc, "operand stack underflow.");
		const std::size_t depth = st.depth - e.pops + e.pushes;
		const std::size_t handlers = st.handlers +
			(e.push_handler ? 1u : 0u) - (e.pop_handler ? 1u : 0u);
		if (e.terminator) continue;
		if (e.fallthrough && st.pc + 1 < co.code.size()) {
			push_state(st.pc + 1, depth, handlers);
		} else if (e.fallthrough) {
			fail(st.pc, "control flow falls off end of code object.");
		}
		if (e.has_jump) {
			// 异常分派路径的栈深 = PUSH_HANDLER 时的栈深 + 1（异常实例）；
			// FOR_ITER 的 StopIteration 路径只弹出迭代器，不压入元素。
			const std::size_t jdepth = e.is_exception_target ? st.depth + 1
			    : (co.code[st.pc].op == Op::FOR_ITER ? st.depth - 1 : depth);
			push_state(e.jump_target, jdepth, handlers);
		}
	}
}

void ValidateModule(const Module& module) {
	for (std::size_t i = 0; i < module.const_pool.size(); ++i) {
		const uint8_t k = static_cast<uint8_t>(module.const_pool[i].kind);
		if (k < 1 || k > 5) throw BytecodeError("unknown constant kind.");
	}
	for (std::size_t ci = 0; ci < module.code_objects.size(); ++ci) {
		const CodeObject& co = module.code_objects[ci];
		if (co.nparams > co.nlocals) {
			throw BytecodeError("parameter count exceeds local slot count.");
		}
		if (co.names.size() != co.nlocals) {
			throw BytecodeError("local name table size mismatch.");
		}
		if (co.default_count > co.nparams) {
			throw BytecodeError("default count exceeds parameter count.");
		}
		if (co.param_kinds.size() != co.nparams) {
			throw BytecodeError("parameter kinds size mismatch.");
		}
		for (uint8_t k : co.param_kinds) {
			if (k > static_cast<uint8_t>(ParamKindCode::BareStar)) {
				throw BytecodeError("invalid parameter kind.");
			}
		}
		if (!co.linenos.empty() && co.linenos.size() != co.code.size()) {
			throw BytecodeError("line number table size mismatch.");
		}
		for (std::size_t pc = 0; pc < co.code.size(); ++pc) {
			const Instruction& ins = co.code[pc];
			if (!is_known_op(ins.op)) {
				throw BytecodeError("invalid opcode.");
			}
			auto check_index = [&](std::size_t limit, const char* what) {
				if (ins.operand < 0 ||
				    static_cast<uint64_t>(ins.operand) >= limit) {
					throw BytecodeError(std::string("invalid ") + what + " index.");
				}
			};
			auto check_jump = [&]() {
				const int64_t target = static_cast<int64_t>(pc) + ins.operand;
				if (target < 0 || target >= static_cast<int64_t>(co.code.size())) {
					throw BytecodeError("invalid jump target.");
				}
			};
			switch (ins.op) {
				case Op::LOAD_CONST:
					check_index(module.const_pool.size(), "constant");
					break;
				case Op::LOAD_VAR:
				case Op::STORE_VAR:
				case Op::STORE_VAR_ASSIGN:
				case Op::GET_ATTR:
				case Op::LOAD_ATTR:
				case Op::STORE_ATTR:
				case Op::MATCH_EXCEPT:
				case Op::MARK_BINDING:
					check_index(module.symtab.size(), "symbol");
					break;
				case Op::LOAD_MODULE:
					check_index(module.imports.size(), "import");
					break;
				case Op::MAKE_FUNCTION:
					check_index(module.code_objects.size(), "code object");
					break;
				case Op::MAKE_CLASS:
					check_index(module.classes.size(), "class");
					break;
				case Op::COMPARE_OP:
					if (ins.operand < 0 || ins.operand > 5) {
						throw BytecodeError("invalid compare operator.");
					}
					break;
				case Op::JUMP:
				case Op::JUMP_IF_FALSE:
				case Op::JUMP_IF_TRUE:
				case Op::BREAK:
				case Op::CONTINUE:
				case Op::FOR_ITER:
				case Op::PUSH_HANDLER:
					check_jump();
					break;
				case Op::CALL:
				case Op::BUILD_LIST:
				case Op::BUILD_MAP:
					if (ins.operand < 0) {
						throw BytecodeError("negative instruction operand.");
					}
					break;
				default:
					break;
			}
		}
		VerifyCodeObject(module, co, co.name);
	}
	for (std::size_t i = 0; i < module.classes.size(); ++i) {
		const ClassDef& cd = module.classes[i];
		if (!cd.member_decorators.empty() &&
		    cd.member_decorators.size() != cd.member_names.size()) {
			throw BytecodeError("member decorator table size mismatch.");
		}
		if (!cd.method_decorators.empty() &&
		    cd.method_decorators.size() != cd.methods.size()) {
			throw BytecodeError("method decorator table size mismatch.");
		}
		uint64_t slot_count = 0;
		for (const auto& group : cd.member_decorators) slot_count += group.size();
		for (const auto& group : cd.method_decorators) slot_count += group.size();
		if (slot_count != cd.decorator_count) {
			throw BytecodeError("decorator count mismatch.");
		}
		for (const auto& group : cd.member_decorators) {
			for (uint32_t slot : group) {
				if (slot >= cd.decorator_count) {
					throw BytecodeError("invalid decorator slot index.");
				}
			}
		}
		for (const auto& group : cd.method_decorators) {
			for (uint32_t slot : group) {
				if (slot >= cd.decorator_count) {
					throw BytecodeError("invalid decorator slot index.");
				}
			}
		}
		for (const auto& m : cd.methods) {
			if (m.second >= module.code_objects.size()) {
				throw BytecodeError("invalid method code object index.");
			}
		}
	}
}

} // anonymous namespace

Module Deserialize(const uint8_t* data, std::size_t size) {
	if (data == nullptr || size < 12) {
		throw BytecodeError("file too small.");
	}

	std::size_t off = 0;

	// ---- 文件头校验 ----
	for (int i = 0; i < 4; ++i) {
		if (get_u8(data, size, off) != MAGIC[i]) {
			throw BytecodeError("bad magic (not a .cpycp file).");
		}
	}
	const uint16_t major = get_u16(data, size, off);
	const uint16_t minor = get_u16(data, size, off);
	if (major != FORMAT_VERSION_MAJOR) {
		throw BytecodeError("unsupported version " +
		                std::to_string(major) + "." + std::to_string(minor) +
		                " (expected " + std::to_string(FORMAT_VERSION_MAJOR) + ").");
	}
	if (minor > FORMAT_VERSION_MINOR) {
		throw BytecodeError("unsupported minor version " +
		                std::to_string(major) + "." + std::to_string(minor) +
		                " (max supported " + std::to_string(FORMAT_VERSION_MINOR) + ").");
	}
	const bool has_default_count = (minor >= 1);
	const bool has_grouped_decorators = (minor >= 2);
	const bool has_param_kinds = (minor >= 3);
	(void)get_u32(data, size, off); // flags 预留

	auto read_section = [&](const char* what) -> SectionReader {
		const uint32_t seg_len = get_u32(data, size, off);
		if (seg_len > size - off) {
			throw BytecodeError(std::string(what) + " truncated.");
		}
		const std::size_t begin = off;
		off += seg_len;
		return SectionReader(data, begin, off);
	};

	Module module;

	// ---- 源文件路径段 ----
	{
		SectionReader r = read_section("source path");
		module.source_path = r.str("source path");
		r.require_end("source path segment");
	}

	// ---- 常量池段 ----
	{
		SectionReader r = read_section("constant pool");
		const uint64_t count = r.uleb();
		r.check_count(count, "constant pool");
		module.const_pool.reserve(static_cast<std::size_t>(count));
		for (uint64_t i = 0; i < count; ++i) {
			Constant c;
			const uint8_t kind = r.u8("constant kind");
			if (kind < 1 || kind > 5) throw BytecodeError("unknown constant kind.");
			c.kind = static_cast<ConstKind>(kind);
			switch (c.kind) {
				case ConstKind::INTEGER:
					c.int_value = r.sleb();
					break;
				case ConstKind::STRING:
					c.str_value = r.str("string constant");
					break;
				case ConstKind::FLOAT: {
					const uint64_t bits = r.u64("float constant");
					std::memcpy(&c.float_value, &bits, sizeof(c.float_value));
					break;
				}
				case ConstKind::DECIMAL:
					c.str_value = r.str("decimal constant");
					break;
				case ConstKind::NONE:
					break;
			}
			module.const_pool.push_back(std::move(c));
		}
		r.require_end("constant pool segment");
	}

	// ---- 符号表段 ----
	{
		SectionReader r = read_section("symbol table");
		const uint64_t count = r.uleb();
		r.check_count(count, "symbol table");
		module.symtab.reserve(static_cast<std::size_t>(count));
		for (uint64_t i = 0; i < count; ++i) {
			module.symtab.push_back(r.str("symbol"));
		}
		r.require_end("symbol table segment");
	}

	// ---- 导入表段 ----
	{
		SectionReader r = read_section("imports");
		const uint64_t count = r.uleb();
		r.check_count(count, "imports");
		module.imports.reserve(static_cast<std::size_t>(count));
		module.import_linenos.reserve(static_cast<std::size_t>(count));
		for (uint64_t i = 0; i < count; ++i) {
			module.imports.push_back(r.str("import name"));
			module.import_linenos.push_back(narrow_int(r.sleb(), "import line number"));
		}
		r.require_end("imports segment");
	}

	// ---- 代码对象表段 ----
	{
		SectionReader r = read_section("code objects");
		const uint64_t count = r.uleb();
		r.check_count(count, "code objects");
		module.code_objects.reserve(static_cast<std::size_t>(count));
		for (uint64_t i = 0; i < count; ++i) {
			CodeObject co;
			const uint64_t name_idx = r.uleb();
			if (name_idx >= module.symtab.size())
				throw BytecodeError("invalid symbol index.");
			co.name = module.symtab[static_cast<std::size_t>(name_idx)];
			co.nparams = narrow_u16(r.uleb(), "parameter count");
			if (has_default_count) {
				co.default_count = narrow_u16(r.uleb(), "default count");
			}
			if (has_param_kinds) {
				const uint64_t kcount = r.uleb();
				r.check_count(kcount, "parameter kinds");
				if (kcount != co.nparams) {
					throw BytecodeError("parameter kinds size mismatch.");
				}
				co.param_kinds.reserve(static_cast<std::size_t>(kcount));
				for (uint64_t k = 0; k < kcount; ++k) {
					const uint8_t kind = r.u8("parameter kind");
					if (kind > static_cast<uint8_t>(ParamKindCode::BareStar)) {
						throw BytecodeError("invalid parameter kind.");
					}
					co.param_kinds.push_back(kind);
				}
			} else {
				co.param_kinds = SynthesizeParamKinds(co.nparams, co.default_count);
			}
			co.nlocals = narrow_u16(r.uleb(), "local count");

			const uint64_t ncount = r.uleb();
			r.check_count(ncount, "local names");
			co.names.reserve(static_cast<std::size_t>(ncount));
			for (uint64_t k = 0; k < ncount; ++k) {
				const uint64_t nidx = r.uleb();
				if (nidx >= module.symtab.size())
					throw BytecodeError("invalid local name index.");
				co.names.push_back(module.symtab[static_cast<std::size_t>(nidx)]);
			}

			const uint64_t icount = r.uleb();
			r.check_count(icount, "instructions");
			co.code.reserve(static_cast<std::size_t>(icount));
			for (uint64_t k = 0; k < icount; ++k) {
				Instruction ins;
				ins.op = static_cast<Op>(r.u8("instruction opcode"));
				if (!is_known_op(ins.op)) throw BytecodeError("invalid opcode.");
				ins.operand = narrow_i32(r.sleb(), "instruction operand");
				co.code.push_back(ins);
			}

			const uint64_t lcount = r.uleb();
			r.check_count(lcount, "line numbers");
			co.linenos.reserve(static_cast<std::size_t>(lcount));
			for (uint64_t k = 0; k < lcount; ++k) {
				co.linenos.push_back(narrow_int(r.sleb(), "line number"));
			}
			if (co.linenos.size() != co.code.size()) {
				throw BytecodeError("line number table size mismatch.");
			}
			module.code_objects.push_back(std::move(co));
		}
		r.require_end("code objects segment");
	}

	// ---- 类定义表段 ----
	{
		SectionReader r = read_section("classes");
		const uint64_t count = r.uleb();
		r.check_count(count, "classes");
		module.classes.reserve(static_cast<std::size_t>(count));
		for (uint64_t i = 0; i < count; ++i) {
			ClassDef cd;
			const uint64_t name_idx = r.uleb();
			if (name_idx >= module.symtab.size())
				throw BytecodeError("invalid class name index.");
			cd.name = module.symtab[static_cast<std::size_t>(name_idx)];

			const uint64_t pidx = r.uleb();
			if (pidx == 0) {
				cd.parent_name.clear();
			} else {
				if (pidx - 1 >= module.symtab.size())
					throw BytecodeError("invalid parent name index.");
				cd.parent_name = module.symtab[static_cast<std::size_t>(pidx - 1)];
			}

			const uint64_t mcount = r.uleb();
			r.check_count(mcount, "member names");
			cd.member_names.reserve(static_cast<std::size_t>(mcount));
			for (uint64_t k = 0; k < mcount; ++k) {
				const uint64_t nidx = r.uleb();
				if (nidx >= module.symtab.size())
					throw BytecodeError("invalid member name index.");
				cd.member_names.push_back(module.symtab[static_cast<std::size_t>(nidx)]);
			}

			const uint64_t mvcount = r.uleb();
			r.check_count(mvcount, "member decorators");
			if (mvcount != cd.member_names.size()) {
				throw BytecodeError("member decorator table size mismatch.");
			}
			cd.member_decorators.reserve(static_cast<std::size_t>(mvcount));
			for (uint64_t k = 0; k < mvcount; ++k) {
				std::vector<uint32_t> slots;
				if (has_grouped_decorators) {
					const uint64_t n = r.uleb();
					r.check_count(n, "decorator group");
					slots.reserve(static_cast<std::size_t>(n));
					for (uint64_t j = 0; j < n; ++j) {
						slots.push_back(narrow_u32(r.uleb(), "decorator slot"));
					}
				} else {
					const uint32_t d = narrow_u32(r.uleb(), "decorator slot");
					if (d != 0xFFFFFFFFu) slots.push_back(d);
				}
				cd.member_decorators.push_back(std::move(slots));
			}

			const uint64_t mtd_count = r.uleb();
			r.check_count(mtd_count, "methods");
			cd.methods.reserve(static_cast<std::size_t>(mtd_count));
			for (uint64_t k = 0; k < mtd_count; ++k) {
				const uint64_t nidx = r.uleb();
				if (nidx >= module.symtab.size())
					throw BytecodeError("invalid method name index.");
				const uint64_t co_idx = r.uleb();
				if (co_idx >= module.code_objects.size()) {
					throw BytecodeError("invalid method code object index.");
				}
				cd.methods.emplace_back(
					module.symtab[static_cast<std::size_t>(nidx)],
					narrow_u32(co_idx, "method code object index"));
			}

			const uint64_t mtvcount = r.uleb();
			r.check_count(mtvcount, "method decorators");
			if (mtvcount != cd.methods.size()) {
				throw BytecodeError("method decorator table size mismatch.");
			}
			cd.method_decorators.reserve(static_cast<std::size_t>(mtvcount));
			for (uint64_t k = 0; k < mtvcount; ++k) {
				std::vector<uint32_t> slots;
				if (has_grouped_decorators) {
					const uint64_t n = r.uleb();
					r.check_count(n, "decorator group");
					slots.reserve(static_cast<std::size_t>(n));
					for (uint64_t j = 0; j < n; ++j) {
						slots.push_back(narrow_u32(r.uleb(), "decorator slot"));
					}
				} else {
					const uint32_t d = narrow_u32(r.uleb(), "decorator slot");
					if (d != 0xFFFFFFFFu) slots.push_back(d);
				}
				cd.method_decorators.push_back(std::move(slots));
			}

			cd.decorator_count = narrow_u32(r.uleb(), "decorator count");
			module.classes.push_back(std::move(cd));
		}
		r.require_end("classes segment");
	}

	// 所有 section 必须正好消费输入，拒绝尾随垃圾数据。
	if (off != size) {
		throw BytecodeError("trailing data after module.");
	}

	ValidateModule(module);

	// ---- 重建运行时常量对象（GC root 保护）----
	// 失败时必须回滚已登记的根，否则局部 Module 析构不会自动清理。
	struct ConstantRootGuard {
		std::vector<Object*>& consts;
		std::size_t rooted = 0;
		bool armed = true;
		explicit ConstantRootGuard(std::vector<Object*>& v) : consts(v) {}
		~ConstantRootGuard() {
			if (!armed) return;
			for (std::size_t i = 0; i < rooted; ++i) {
				GC::RemoveRoot(consts[i]);
				Decref(consts[i]);
			}
		}
		void disarm() { armed = false; }
	};

	module.runtime_consts.reserve(module.const_pool.size());
	ConstantRootGuard root_guard(module.runtime_consts);
	for (const auto& c : module.const_pool) {
		OwnedObject value;
		switch (c.kind) {
			case ConstKind::INTEGER:
				value = OwnedObject(Integer::FromLong(c.int_value));
				break;
			case ConstKind::STRING:
				value = OwnedObject(String::FromString(c.str_value));
				break;
			case ConstKind::FLOAT:
				value = OwnedObject(New<Float>(c.float_value));
				break;
			case ConstKind::DECIMAL:
				try {
					value = OwnedObject(New<Decimal>(c.str_value));
				} catch (const Pycp::Exception&) {
					throw BytecodeError("invalid decimal constant: \"" +
					                    c.str_value + "\"");
				}
				break;
			case ConstKind::NONE:
				value = OwnedObject(None::instance);
				break;
			default:
				throw BytecodeError("unknown constant kind.");
		}
		module.runtime_consts.push_back(value.get());
		GC::AddRoot(value.get());
		++root_guard.rooted;
		value.release();
	}

	// 派生数据：计算闭包自由变量名（不参与序列化，反序列化后需重建）。
	ComputeFreeNames(module);
	root_guard.disarm();

	return module;
}
} // namespace Pycp::BC
