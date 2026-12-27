#include "codegen/PycpCodegen.hpp"
#include "object/PycpException.hpp"
#include "object/PycpConfig.hpp"

#include <cstdint>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace Pycp::Codegen {

using namespace Pycp::Ast;
using namespace Pycp::BC;

namespace {

// =============================================================
// 编译上下文
// =============================================================

// 一层已进入编译的循环的上下文：
//   breaks          : 本层 break 占位指令索引（循环编译完回填到 loop_end）
//   continues       : 本层 continue 占位指令索引（回填到 continue_target）
//   continue_target : continue 的回填目标（下一轮入口）；未设置为哨兵值
//   value_loop      : 该层是否允许 break 带返回值（仅无限循环表达式 `loop { }` 为 true）
struct LoopCtx {
	std::vector<std::size_t> breaks;
	std::vector<std::size_t> continues;
	std::size_t continue_target;
	bool value_loop;
	// 进入本层循环时的处理器深度：break / continue 跳出 try 块时据差值补
	// POP_HANDLER，保证异常处理器栈与运行期栈一致。
	int handler_depth;
};

// 函数体（独立代码对象）编译期间临时清空 loop_stack：
// break/continue 不得穿到外层循环——否则占位指令的相对偏移属于外层代码对象，
// 运行期几乎必然触发 VM 的 "jump out of range"（既有潜在 bug，2026-10-24 修）。
// 修后循环内定义的函数中写 break/continue 走编译期报错（与 Python 一致）。
struct LoopStackGuard {
	std::vector<LoopCtx>& stack;
	std::vector<LoopCtx> saved;
	explicit LoopStackGuard(std::vector<LoopCtx>& s) : stack(s), saved(s) {
		stack.clear();
	}
	~LoopStackGuard() { stack = saved; }
};

class Emitter {
public:
	BC::Module module;

	// ---- 符号表去重 ----
	std::size_t intern_name(const std::string& name) {
		for (std::size_t i = 0; i < module.symtab.size(); ++i)
			if (module.symtab[i] == name) return i;
		module.symtab.push_back(name);
		return module.symtab.size() - 1;
	}

	// ---- 常量池去重 ----
	std::size_t intern_int(int64_t v) {
		for (std::size_t i = 0; i < module.const_pool.size(); ++i)
			if (module.const_pool[i].kind == ConstKind::INTEGER &&
			    module.const_pool[i].int_value == v) return i;
		Constant c; c.kind = ConstKind::INTEGER; c.int_value = v;
		module.const_pool.push_back(std::move(c));
		return module.const_pool.size() - 1;
	}
	std::size_t intern_string(const std::string& s) {
		for (std::size_t i = 0; i < module.const_pool.size(); ++i)
			if (module.const_pool[i].kind == ConstKind::STRING &&
			    module.const_pool[i].str_value == s) return i;
		Constant c; c.kind = ConstKind::STRING; c.str_value = s;
		module.const_pool.push_back(std::move(c));
		return module.const_pool.size() - 1;
	}
	std::size_t intern_none() {
		for (std::size_t i = 0; i < module.const_pool.size(); ++i)
			if (module.const_pool[i].kind == ConstKind::NONE) return i;
		Constant c; c.kind = ConstKind::NONE;
		module.const_pool.push_back(std::move(c));
		return module.const_pool.size() - 1;
	}
	std::size_t intern_float(double v) {
		for (std::size_t i = 0; i < module.const_pool.size(); ++i)
			if (module.const_pool[i].kind == ConstKind::FLOAT &&
			    module.const_pool[i].float_value == v) return i;
		Constant c; c.kind = ConstKind::FLOAT; c.float_value = v;
		module.const_pool.push_back(std::move(c));
		return module.const_pool.size() - 1;
	}
	std::size_t intern_decimal(const std::string& s) {
		for (std::size_t i = 0; i < module.const_pool.size(); ++i)
			if (module.const_pool[i].kind == ConstKind::DECIMAL &&
			    module.const_pool[i].str_value == s) return i;
		Constant c; c.kind = ConstKind::DECIMAL; c.str_value = s;
		module.const_pool.push_back(std::move(c));
		return module.const_pool.size() - 1;
	}

	// 登记被导入模块名，返回其在 module.imports 中的索引（LOAD_MODULE 操作数）。
	// 同时记录 import 语句行号（当前 current_lineno），供 ImportError 报错位置。
	std::size_t intern_import(const std::string& name) {
		for (std::size_t i = 0; i < module.imports.size(); ++i)
			if (module.imports[i] == name) return i;
		module.imports.push_back(name);
		module.import_linenos.push_back(current_lineno);
		return module.imports.size() - 1;
	}

	// 登记一个类定义，返回其在 module.classes 中的索引（MAKE_CLASS 操作数）。
	std::size_t intern_class(const ClassDef& cd) {
		module.classes.push_back(cd);
		return module.classes.size() - 1;
	}

	// ---- 指令发射 ----
	std::size_t emit(Op op, int32_t operand = 0) {
		CodeObject* co = &module.code_objects[co_stack.back()];
		co->code.push_back({op, operand});
		co->linenos.push_back(current_lineno);
		return co->code.size() - 1;
	}

	// 设置当前编译节点行号（进入节点编译前调用）
	void set_lineno(int line) { current_lineno = line; }
	CodeObject* current() { return &module.code_objects[co_stack.back()]; }
	std::size_t here() { return current()->code.size(); }

	// 构造带位置信息的编译错误（供 Codegen 抛 Pycp::Exception 时携带文件名/行号）。
	Pycp::Exception make_error(int line, const std::string& msg) {
		if (line < 0) return Pycp::Exception(msg);
		return Pycp::Exception(module.source_path, line, msg);
	}

	void patch_jump(std::size_t ins_idx, std::size_t target) {
		// VM 语义：JUMP/JUMP_IF_* 执行 `pc = pc + operand - 1`，循环 `++pc`
		// 后新 pc = ins_idx + operand。故 operand = target - ins_idx。
		current()->code[ins_idx].operand = static_cast<int32_t>(
			static_cast<int64_t>(target) - static_cast<int64_t>(ins_idx));
	}

	// 新建代码对象并压栈（返回其全局索引）
	std::size_t push_code_object(const std::string& name) {
		CodeObject co;
		co.name = name;
		module.code_objects.push_back(std::move(co));
		co_stack.push_back(module.code_objects.size() - 1);
		return co_stack.back();
	}
	// 弹出当前代码对象（回到父级）
	void pop_code_object() {
		co_stack.pop_back();
	}

	// 编译循环时维护的"循环栈"：每层循环记录其 break 占位指令索引与该层是否
	// 允许带值 break。遇到 BreakStatement 时将 emit(Op::BREAK) 的索引压入
	// loop_stack.back().breaks；循环编译完成时把这些占位 patch 到循环 end，
	// 再 pop。嵌套循环各层 break 自然归位，正确实现"仅退出当前一层"。
	std::vector<LoopCtx> loop_stack;

	// 当前已登记、尚未弹出的异常处理器层数（编译期计数）。
	// break / continue 跳出 try 块时按「当前深度 - 循环入口深度」补 POP_HANDLER。
	int handler_depth = 0;

	// 正在编译的 catch 子句持有的隐藏异常槽名（裸 `throw` 重抛时取栈顶）。
	std::vector<std::string> exc_stack;

	// 生成唯一临时变量名（供范围循环缓存 end/step），避免嵌套循环冲突。
	int next_temp_id = 0;
	std::string new_temp(const std::string& hint) {
		return "$tmp_" + std::to_string(next_temp_id++) + "_" + hint;
	}

// 比较运算符 -> 字节码（二元与链式比较共用）。
static void emit_compare_op(Emitter& em, BinaryOp op) {
	switch (op) {
		case BinaryOp::LESS_THAN:    em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::LT)); break;
		case BinaryOp::GREATER_THAN: em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::GT)); break;
		case BinaryOp::LESS_EQUAL:   em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::LE)); break;
		case BinaryOp::GREATER_EQUAL:em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::GE)); break;
		case BinaryOp::EQUAL:        em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::EQ)); break;
		case BinaryOp::NOT_EQUAL:    em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::NE)); break;
		case BinaryOp::IS_IN:        em.emit(Op::CONTAINS_OP); break;
		default: throw Pycp::Exception("Codegen: unknown comparison op.");
	}
}

private:
	std::vector<std::size_t> co_stack;
	int current_lineno = -1; // 当前正在编译的 AST 节点行号
};

// =============================================================
// 函数编译的局部变量上下文
// =============================================================

// 编译一个函数体时，需要一个"局部变量名 -> 槽索引"的映射。
// 顶层模块没有局部变量（全部走 globals）。
struct Scope {
	// 局部变量名（含参数），顺序即槽索引
	std::vector<std::string> names;
	// 是否有局部作用域（函数体为 true，顶层为 false）
	bool has_locals = false;
	// 词法遮蔽别名栈：源码名 -> 当前分支私有局部槽名（内层在后）。
	// 使 match 分支绑定拥有独立槽位，离开分支后原名自动恢复可见。
	std::vector<std::unordered_map<std::string, std::string>> alias_stack;

	std::size_t index_of(const std::string& name) const {
		for (std::size_t i = 0; i < names.size(); ++i)
			if (names[i] == name) return i;
		return static_cast<std::size_t>(-1);
	}
	void add(const std::string& name) {
		if (index_of(name) == static_cast<std::size_t>(-1))
			names.push_back(name);
	}
	std::string resolve(const std::string& name) const {
		for (std::size_t i = alias_stack.size(); i > 0; --i) {
			auto it = alias_stack[i - 1].find(name);
			if (it != alias_stack[i - 1].end()) return it->second;
		}
		return name;
	}
	void push_alias(const std::string& name, const std::string& slot) {
		alias_stack.emplace_back();
		alias_stack.back()[name] = slot;
	}
	void pop_alias() {
		if (!alias_stack.empty()) alias_stack.pop_back();
	}
};

// RAII：编译分支体/守卫时压入绑定别名，离开分支（含异常路径）自动恢复外层名字。
struct ScopeAliasGuard {
	Scope& scope;
	ScopeAliasGuard(Scope& s, const std::string& name, const std::string& slot)
		: scope(s) { scope.push_alias(name, slot); }
	~ScopeAliasGuard() { scope.pop_alias(); }
	ScopeAliasGuard(const ScopeAliasGuard&) = delete;
	ScopeAliasGuard& operator=(const ScopeAliasGuard&) = delete;
};

// 把形参声明写入函数代码对象：局部名（声明顺序，占 slots[0..nparams)）、
// nparams、default_count 与 param_kinds。
// 裸 `*` 没有名字：分配一个源码不可达的占位槽（`$bare_star_N`），使 names
// 与 param_kinds 逐项对齐——绑定内核靠 BareStar 字节判定「其后均为
// 关键字-only」，同时该占位槽保证多余的裸 `*` 也会被识别而是被拒绝。
static void write_param_info(Scope& scope, CodeObject* co,
                             const std::vector<Param>& params) {
	std::vector<uint8_t> kinds;
	kinds.reserve(params.size());
	uint16_t default_count = 0;
	std::size_t bare = 0;
	for (const Param& prm : params) {
		if (prm.kind == ParamKind::BareStar) {
			// 仅占位：源码无法引用该名字，绑定内核见到 BareStar 即转为
			// 关键字-only 段。
			scope.add("$bare_star_" + std::to_string(bare++));
			kinds.push_back(static_cast<uint8_t>(ParamKindCode::BareStar));
			continue;
		}
		// 形参名按声明顺序占据 slots[0..nparams)，与 param_kinds 逐项对齐。
		scope.add(*prm.name);
		switch (prm.kind) {
		case ParamKind::VarPositional:
			kinds.push_back(static_cast<uint8_t>(ParamKindCode::Rest));
			break;
		case ParamKind::VarKeyword:
			kinds.push_back(static_cast<uint8_t>(ParamKindCode::RestKeywords));
			break;
		case ParamKind::KeywordOnly:
		case ParamKind::Positional:
		default:
			// 位置段/关键字-only 段共用 Required|Optional 编码，段归属由
			// 声明位置（是否在 Rest / BareStar 之后）决定。
			kinds.push_back(static_cast<uint8_t>(
				prm.default_value != nullptr ? ParamKindCode::Optional
				                             : ParamKindCode::Required));
			break;
		}
		if (prm.default_value != nullptr) ++default_count;
	}
	co->nparams = static_cast<uint16_t>(params.size());
	co->default_count = default_count;
	co->param_kinds = std::move(kinds);
}

// 预扫描函数体，收集所有赋值目标标识符作为局部变量
static void collect_assignment_targets(Program* p, std::unordered_set<std::string>& out) {
	for (Statement* s : *(p->statements)) {
		if (s->get_type() == NodeType::ASSIGNMENT_STATEMENT) {
			AssignmentStatement* as = static_cast<AssignmentStatement*>(s);
			if (as->target->get_type() == NodeType::IDENTIFIER_EXPRESSION) {
				IdentifierExpression* id = static_cast<IdentifierExpression*>(as->target);
				out.insert(*id->name);
			}
		} else if (s->get_type() == NodeType::LET_STATEMENT) {
			LetStatement* ls = static_cast<LetStatement*>(s);
			if (ls->name != nullptr) out.insert(*ls->name);
		} else if (s->get_type() == NodeType::IF_STATEMENT) {
			IfStatement* is = static_cast<IfStatement*>(s);
			collect_assignment_targets(is->if_branch->body, out);
			for (IfBranch* br : *(is->elif_branches))
				collect_assignment_targets(br->body, out);
			if (is->else_body) collect_assignment_targets(is->else_body, out);
		} else if (s->get_type() == NodeType::TRY_STATEMENT) {
			// try 体 / 各 catch 体 / else 体中的声明与赋值同样是本帧局部；
			// `as e` 的绑定名也算赋值目标（catch 分支内可见）。
			TryStatement* ts = static_cast<TryStatement*>(s);
			collect_assignment_targets(ts->body, out);
			for (TryClause* c : *(ts->clauses)) {
				if (c->as_name != nullptr) out.insert(*c->as_name);
				collect_assignment_targets(c->body, out);
			}
			if (ts->else_body != nullptr)
				collect_assignment_targets(ts->else_body, out);
		}
	}
}

// =============================================================
// 前向声明
// =============================================================

static void compile_expr(Emitter& em, Expression* e, Scope& scope);
static void compile_stmt(Emitter& em, Statement* s, Scope& scope, bool top_level = true);
static void compile_program(Emitter& em, Program* p, Scope& scope, bool top_level = true);
static void compile_class_def(Emitter& em, ClassDefinition* cd, Scope& scope);
static void compile_class_expr(Emitter& em, ClassExpression* ce, Scope& scope);
// 通用类编译：根据类名/父类名/成员/方法构造 ClassDef 并发射 MAKE_CLASS。
static void compile_class_body(Emitter& em, const std::string& name,
                               const std::string* parent_name,
                               std::vector<Statement*>* member_variables,
                               std::vector<Statement*>* methods,
                               Scope& scope);
// match 表达式编译；as_expression 为 false 时按语句模式发射（分支值被丢弃）。
static void compile_match(Emitter& em, MatchExpression* m, Scope& scope,
                          bool as_expression);

// =============================================================
// 表达式编译
// =============================================================

// 访问控制装饰器的「直接调用」识别（@ 语法糖的等价形式）：
//   `pycp.readonly(a)` / `pycp.private(f)` / `pycp.public(x)`
//   （classtools 同名函数、from 导入后的裸名调用、模块别名形式 p.readonly 均可）
// 这些函数把实参对象标记后原样返回，@ 语法糖依赖紧随的 MARK_BINDING 把标记
// 落到「名字」上。直接调用时由编译器在 CALL 后补发同一条 MARK_BINDING，使两者
// 对模块顶层绑定的效果一致。仅当唯一实参是裸标识符且不是当前作用域的局部名时
// 适用（局部变量不涉及模块绑定；属性/下标/调用结果等无名字可登记，仅保留值级
// 效果；把函数先赋给别的名字再调用也退化为值级效果）。
static bool is_access_flag_function_name(const std::string& name) {
	return name == "readonly" || name == "private" || name == "public";
}

// 取标识符/属性访问路径的末段名（a、a.b.c → c）；其他表达式返回空串。
static std::string expr_last_name(Expression* e) {
	if (e == nullptr) return std::string();
	switch (e->get_type()) {
		case NodeType::IDENTIFIER_EXPRESSION:
			return *static_cast<IdentifierExpression*>(e)->name;
		case NodeType::ATTRIBUTE_EXPRESSION:
			return *static_cast<AttributeExpression*>(e)->attr;
		default:
			return std::string();
	}
}

// 若 ce 是「访问控制装饰器函数 + 单个模块顶层标识符实参」的直接调用，
// 返回该实参名；否则返回空串（表示无需补发 MARK_BINDING）。
static std::string access_flag_binding_target(CallExpression* ce, const Scope& scope) {
	if (ce == nullptr || ce->arguments.size() != 1) return std::string();
	if (!is_access_flag_function_name(expr_last_name(ce->callee))) return std::string();
	Expression* arg = ce->arguments[0];
	if (arg == nullptr || arg->get_type() != NodeType::IDENTIFIER_EXPRESSION)
		return std::string();
	const std::string& name = *static_cast<IdentifierExpression*>(arg)->name;
	// 同名局部变量会遮蔽模块绑定，此时不做绑定级登记。
	if (scope.index_of(name) != static_cast<std::size_t>(-1)) return std::string();
	return name;
}

static void compile_expr(Emitter& em, Expression* e, Scope& scope) {
	if (e->lineno >= 0) em.set_lineno(e->lineno);
	switch (e->get_type()) {
		case NodeType::INTEGER_LITERAL: {
			IntegerLiteral* lit = static_cast<IntegerLiteral*>(e);
			em.emit(Op::LOAD_CONST, static_cast<int32_t>(em.intern_int(std::stoll(*lit->value))));
			break;
		}
		case NodeType::FLOAT_LITERAL: {
			FloatLiteral* lit = static_cast<FloatLiteral*>(e);
			// 小数字面量 -> PycpFloat（double，8 字节）
			em.emit(Op::LOAD_CONST,
			        static_cast<int32_t>(em.intern_float(std::stod(*lit->value))));
			break;
		}
		case NodeType::DECIMAL_LITERAL: {
			DecimalLiteral* lit = static_cast<DecimalLiteral*>(e);
			// d/D 后缀字面量 -> PycpDecimal（原文文本经常量池 DECIMAL 通道）
			em.emit(Op::LOAD_CONST,
			        static_cast<int32_t>(em.intern_decimal(*lit->value)));
			break;
		}
		case NodeType::STRING_LITERAL: {
			StringLiteral* lit = static_cast<StringLiteral*>(e);
			em.emit(Op::LOAD_CONST, static_cast<int32_t>(em.intern_string(*lit->value)));
			break;
		}
		case NodeType::FSTRING_LITERAL: {
			// f-string 降级：纯字面量折叠为单条常量；含插值时发射
			//   ss = sstream.StringStream()
			//   ss << <片段> ...          （每片段：LOAD_VAR ss; 值; LSHIFT; POP_TOP）
			//   ss.str()                  （表达式结果）
			// `<<` 返回流自身且持有新引用，故每步 POP_TOP 配对释放。
			// 流对象用帧内临时量（$ 前缀，源码不可见），与 for 循环临时量同策略。
			FStringLiteral* fs = static_cast<FStringLiteral*>(e);
			std::string folded;
			bool only_text = true;
			if (fs->parts != nullptr) {
				for (const FStringPart& part : *fs->parts) {
					if (!part.is_text) { only_text = false; break; }
					if (part.text != nullptr) folded += *part.text;
				}
			}
			if (only_text) {
				em.emit(Op::LOAD_CONST,
				        static_cast<int32_t>(em.intern_string(folded)));
				break;
			}
			const std::string ss = em.new_temp("fstr");
			scope.add(ss);
			const std::size_t ss_idx = em.intern_name(ss);
			em.emit(Op::LOAD_MODULE,
			        static_cast<int32_t>(em.intern_import("sstream")));
			em.emit(Op::LOAD_ATTR,
			        static_cast<int32_t>(em.intern_name("StringStream")));
			em.emit(Op::CALL, 0);
			em.emit(Op::STORE_VAR, static_cast<int32_t>(ss_idx));
			if (fs->parts != nullptr) {
				for (const FStringPart& part : *fs->parts) {
					em.emit(Op::LOAD_VAR, static_cast<int32_t>(ss_idx));
					if (part.is_text) {
						em.emit(Op::LOAD_CONST, static_cast<int32_t>(
							em.intern_string(part.text != nullptr ? *part.text
							                                      : std::string())));
					} else if (part.expr != nullptr) {
						compile_expr(em, part.expr, scope);
					} else {
						em.emit(Op::LOAD_NONE);
					}
					em.emit(Op::BINARY_LSHIFT);
					em.emit(Op::POP_TOP);
				}
			}
			em.emit(Op::LOAD_VAR, static_cast<int32_t>(ss_idx));
			em.emit(Op::LOAD_ATTR, static_cast<int32_t>(em.intern_name("str")));
			em.emit(Op::CALL, 0);
			break;
		}
		case NodeType::NONE_LITERAL: {
			em.emit(Op::LOAD_CONST, static_cast<int32_t>(em.intern_none()));
			break;
		}
		case NodeType::ELLIPSIS_LITERAL: {
			// `...` 复用 pycp 模块的 Ellipsis 单例，避免新增常量池种类。
			em.emit(Op::LOAD_MODULE,
			        static_cast<int32_t>(em.intern_import("pycp")));
			em.emit(Op::LOAD_ATTR,
			        static_cast<int32_t>(em.intern_name("Ellipsis")));
			break;
		}
		case NodeType::BOOLEAN_LITERAL: {
			BooleanLiteral* lit = static_cast<BooleanLiteral*>(e);
			if (lit->value) {
				em.emit(Op::LOAD_TRUE);
			} else {
				em.emit(Op::LOAD_FALSE);
			}
			break;
		}
		case NodeType::IDENTIFIER_EXPRESSION: {
			IdentifierExpression* id = static_cast<IdentifierExpression*>(e);
			// 变量引用统一走 LOAD_VAR（VM 按 局部->捕获->全局 查找）；
			// 若处于 match 分支绑定作用域内，解析到该分支的私有槽名。
			em.emit(Op::LOAD_VAR,
			        static_cast<int32_t>(em.intern_name(scope.resolve(*id->name))));
			break;
		}
		case NodeType::UNARY_EXPRESSION: {
			UnaryExpression* ue = static_cast<UnaryExpression*>(e);
			compile_expr(em, ue->operand, scope);
			if (ue->op == UnaryOp::UMINUS) em.emit(Op::UNARY_NEG);
			else if (ue->op == UnaryOp::NOT) em.emit(Op::UNARY_NOT);
			break;
		}
		case NodeType::BINARY_EXPRESSION: {
			BinaryExpression* be = static_cast<BinaryExpression*>(e);
			// 逻辑与/或：短路求值，结果为操作数本身（Python 语义）。
			// 右侧操作数不能预先编译——它是否求值取决于左侧的运行时真值。
			// 实现：DUP_TOP 复制一份左值供 JUMP_IF_FALSE 消费（VM 会 pop+Decref），
			// 原值留在栈上作为结果。零新增操作码。
			if (be->op == BinaryOp::LOGICAL_OR || be->op == BinaryOp::LOGICAL_AND) {
				compile_expr(em, be->left, scope);
				em.emit(Op::DUP_TOP);
				std::size_t test = em.emit(Op::JUMP_IF_FALSE);
				if (be->op == BinaryOp::LOGICAL_OR) {
					// 左为真 -> 结果为左：跳到末尾
					std::size_t to_end = em.emit(Op::JUMP);
					em.patch_jump(test, em.here());   // 左为假 -> 丢弃左值，改求右值
					em.emit(Op::POP_TOP);
					compile_expr(em, be->right, scope);
					em.patch_jump(to_end, em.here());
				} else {
					// 左为假 -> 结果为左：直接跳到末尾（左值已在栈上）
					em.emit(Op::POP_TOP);
					compile_expr(em, be->right, scope);
					em.patch_jump(test, em.here());
				}
				break;
			}
			compile_expr(em, be->left, scope);
			compile_expr(em, be->right, scope);
			switch (be->op) {
				case BinaryOp::PLUS:        em.emit(Op::BINARY_ADD); break;
				case BinaryOp::MINUS:       em.emit(Op::BINARY_SUB); break;
				case BinaryOp::MULTIPLY:    em.emit(Op::BINARY_MUL); break;
				case BinaryOp::DIVIDE:      em.emit(Op::BINARY_DIV); break;
				case BinaryOp::POWER:       em.emit(Op::BINARY_POW); break;
				case BinaryOp::LESS_THAN:    em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::LT)); break;
				case BinaryOp::GREATER_THAN: em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::GT)); break;
				case BinaryOp::LESS_EQUAL:   em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::LE)); break;
				case BinaryOp::GREATER_EQUAL:em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::GE)); break;
				case BinaryOp::EQUAL:        em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::EQ)); break;
				case BinaryOp::NOT_EQUAL:    em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::NE)); break;
				case BinaryOp::IS_IN:        em.emit(Op::CONTAINS_OP); break;
				case BinaryOp::LSHIFT:       em.emit(Op::BINARY_LSHIFT); break;
				case BinaryOp::RSHIFT:       em.emit(Op::BINARY_RSHIFT); break;
				case BinaryOp::BIT_OR:       em.emit(Op::BINARY_BIT_OR); break;
				case BinaryOp::BIT_XOR:      em.emit(Op::BINARY_BIT_XOR); break;
				case BinaryOp::BIT_AND:      em.emit(Op::BINARY_BIT_AND); break;
				default: throw Pycp::Exception("Codegen: unknown binary op.");
			}
			break;
		}
		case NodeType::COMPARISON_CHAIN_EXPRESSION: {
			// Python 风格链式比较：first 求值一次存入隐藏槽，后续每个操作数
			// 与前一个操作数比较，失败即短路返回 False，全部成功返回 True。
			ComparisonChainExpression* cc = static_cast<ComparisonChainExpression*>(e);
			compile_expr(em, cc->first, scope);
			const std::string prev = em.new_temp("cmp");
			scope.add(prev);
			em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(prev)));
			std::vector<std::size_t> false_jumps;
			std::size_t n = 0;
			if (cc->ops != nullptr && cc->operands != nullptr) {
				n = std::min(cc->ops->size(), cc->operands->size());
			}
			for (std::size_t i = 0; i < n; ++i) {
				em.emit(Op::LOAD_VAR, static_cast<int32_t>(em.intern_name(prev)));
				compile_expr(em, (*cc->operands)[i], scope);
				// 复制当前操作数到隐藏槽 prev，供下一轮比较复用（只求值一次）。
				em.emit(Op::DUP_TOP);
				em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(prev)));
				Emitter::emit_compare_op(em, (*cc->ops)[i]);
				// 假 → 短路到统一 LOAD_FALSE；真 → 继续下一轮比较。
				false_jumps.push_back(em.emit(Op::JUMP_IF_FALSE));
			}
			std::size_t done_jump = 0;
			if (n == 0) {
				false_jumps.push_back(em.emit(Op::JUMP));
			} else {
				em.emit(Op::LOAD_TRUE);
				done_jump = em.emit(Op::JUMP);
			}
			const std::size_t false_target = em.here();
			for (std::size_t j : false_jumps) em.patch_jump(j, false_target);
			em.emit(Op::LOAD_FALSE);
			if (n > 0) em.patch_jump(done_jump, em.here());
			break;
		}
		case NodeType::FUNCTION_EXPRESSION: {
			FunctionExpression* fe = static_cast<FunctionExpression*>(e);

			// 新代码对象（压栈，成为 current）
			std::size_t co_idx = em.push_code_object(fe->name);

			// 构造函数局部作用域：参数 + 函数体内赋值目标
			Scope fn_scope;
			fn_scope.has_locals = true;
			write_param_info(fn_scope, em.current(), fe->params);
			std::unordered_set<std::string> targets;
			collect_assignment_targets(fe->body, targets);
			for (const auto& t : targets) fn_scope.add(t);

			// 函数体是独立代码对象：不得继承外层循环的 break/continue 上下文。
			LoopStackGuard loop_guard(em.loop_stack);
			compile_program(em, fe->body, fn_scope, false);
			// 局部名清单必须在编译【之后】回填：编译期间还会追加 for 循环变量、
			// match 的 scrutinee/绑定临时量，以及循环/分支体内的赋值目标
			// （collect_assignment_targets 只覆盖函数体顶层与 if 分支）。
			// 漏掉它们的后果：这些名字运行期被 Env::Store 落到模块 globals，
			// 递归重入时子调用覆盖父调用（迭代器/循环变量被踩），递归失效。
			em.current()->names = fn_scope.names;
			em.current()->nlocals = static_cast<uint16_t>(fn_scope.names.size());
			// 末尾补 RETURN_NONE
			if (em.current()->code.empty() ||
			    (em.current()->code.back().op != Op::RETURN &&
			     em.current()->code.back().op != Op::RETURN_NONE)) {
				em.emit(Op::RETURN_NONE);
			}

			// 弹回父代码对象。
			em.pop_code_object();

			// 装饰器与默认值在【定义处作用域】求值，紧邻 MAKE_FUNCTION 之前
			// 压栈（Python 语义：函数定义执行时求值一次）。多个装饰器按源码
			// 自上而下依次压栈，故栈布局为 [d0, d1, ..., dN-1, 默认值...]；
			// VM/AOT 的 MAKE_FUNCTION 处理器弹出 default_count 个栈顶值后把
			// 新建函数压栈（[d0..dN-1, fn]），随后连续 N 次 CALL 1：第一次调用
			// dN-1（最靠近函数的装饰器），最后一次调用 d0，最终得到
			// d0(d1(...dN-1(fn)))，与 Python 叠加语义一致。
			const std::size_t deco_n = (fe->decorators != nullptr)
			                               ? fe->decorators->size() : 0;
			for (std::size_t i = 0; i < deco_n; ++i) {
				compile_expr(em, (*fe->decorators)[i], scope);
			}
			for (const Param& prm : fe->params) {
				if (prm.default_value != nullptr) {
					em.set_lineno(prm.default_value->lineno >= 0
					                  ? prm.default_value->lineno : e->lineno);
					compile_expr(em, prm.default_value, scope);
				}
			}

			em.emit(Op::MAKE_FUNCTION, static_cast<int32_t>(co_idx));
			for (std::size_t i = 0; i < deco_n; ++i) {
				em.emit(Op::CALL, 1);
			}
			break;
		}
		case NodeType::CALL_EXPRESSION: {
			CallExpression* ce = static_cast<CallExpression*>(e);
			// 直接调用访问控制装饰器（@ 语法糖的等价形式）：CALL 之后补发
			// MARK_BINDING，使 `pycp.readonly(a)` 与 `@pycp.readonly a = ...`
			// 对模块顶层绑定的效果一致（详见 access_flag_binding_target）。
			const std::string flag_target = access_flag_binding_target(ce, scope);
			compile_expr(em, ce->callee, scope);
			for (Expression* arg : ce->arguments)
				compile_expr(em, arg, scope);
			if (ce->keyword_arguments.empty()) {
				em.emit(Op::CALL, static_cast<int32_t>(ce->arguments.size()));
			} else {
				// 带关键字实参：栈布局
				//   [callee][pos...][name0][val0] ... [nameN][valN]
				// 名字用字符串常量压栈（VM/AOT 弹出后作为 Map 键）。
				const std::size_t nkw  = ce->keyword_arguments.size();
				const std::size_t npos = ce->arguments.size();
				if (nkw > 0xFFFFu || npos > 0xFFFFu) {
					throw Pycp::Exception("Codegen: too many call arguments.");
				}
				for (const auto& kv : ce->keyword_arguments) {
					em.emit(Op::LOAD_CONST,
					        static_cast<int32_t>(em.intern_string(*kv.first)));
					compile_expr(em, kv.second, scope);
				}
				em.emit(Op::CALL_KW,
				        static_cast<int32_t>((nkw << 16) | npos));
			}
			if (!flag_target.empty()) {
				em.emit(Op::MARK_BINDING,
				        static_cast<int32_t>(em.intern_name(flag_target)));
			}
			break;
		}
		case NodeType::ATTRIBUTE_EXPRESSION: {
			AttributeExpression* ae = static_cast<AttributeExpression*>(e);
			compile_expr(em, ae->target, scope);
			em.emit(Op::LOAD_ATTR, static_cast<int32_t>(em.intern_name(*ae->attr)));
			break;
		}
		case NodeType::CLASS_EXPRESSION: {
			ClassExpression* ce = static_cast<ClassExpression*>(e);
			compile_class_expr(em, ce, scope);
			break;
		}
		case NodeType::LIST_LITERAL: {
			ListLiteral* ll = static_cast<ListLiteral*>(e);
			// 元素依次求值压栈（保持书写顺序），最后 BUILD_LIST n。
			std::size_t n = (ll->elements != nullptr) ? ll->elements->size() : 0;
			if (ll->elements != nullptr) {
				for (Expression* el : *(ll->elements)) {
					compile_expr(em, el, scope);
				}
			}
			em.emit(Op::BUILD_LIST, static_cast<int32_t>(n));
			break;
		}
		case NodeType::FIXED_LIST_LITERAL: {
			// `#[...]`：先按 `[...]` 构造 List，再经 pycp.FixedList(...) 转换。
			// 元素按书写顺序求值；不新增操作码（沿用 BUILD_LIST + CALL）。
			FixedListLiteral* fl = static_cast<FixedListLiteral*>(e);
			em.emit(Op::LOAD_MODULE,
			        static_cast<int32_t>(em.intern_import("pycp")));
			em.emit(Op::LOAD_ATTR,
			        static_cast<int32_t>(em.intern_name("FixedList")));
			const std::size_t n = (fl->elements != nullptr) ? fl->elements->size() : 0;
			if (fl->elements != nullptr) {
				for (Expression* el : *(fl->elements)) {
					compile_expr(em, el, scope);
				}
			}
			em.emit(Op::BUILD_LIST, static_cast<int32_t>(n));
			em.emit(Op::CALL, 1);
			break;
		}
		case NodeType::MAP_LITERAL: {
			MapLiteral* ml = static_cast<MapLiteral*>(e);
			// 每对键值先压 key 再压 value（栈序 ... k1 v1 k2 v2），
			// 最后 BUILD_MAP n（VM 按 v=pop(); k=pop(); 逆序还原）。
			std::size_t n = (ml->pairs != nullptr) ? ml->pairs->size() : 0;
			if (ml->pairs != nullptr) {
				for (auto& kv : *(ml->pairs)) {
					compile_expr(em, kv.first, scope);
					compile_expr(em, kv.second, scope);
				}
			}
			em.emit(Op::BUILD_MAP, static_cast<int32_t>(n));
			break;
		}
		case NodeType::LOOP_EXPRESSION: {
			// 无限循环表达式 `loop { ... }`：等价 while true，永不 fall-through。
			// 该表达式的值即本层 break 压入栈的值（带值 break 压该值；无值 break
			// 压 None，见 BREAK_STATEMENT），故 loop_end 处栈上恰好留 1 个值。
			LoopExpression* le = static_cast<LoopExpression*>(e);
			std::size_t loop_start = em.here();
			em.loop_stack.push_back(LoopCtx{{}, {}, static_cast<std::size_t>(-1), /*value_loop=*/true,
			                                 em.handler_depth});
			em.loop_stack.back().continue_target = loop_start;
			compile_program(em, le->body, scope, false);
			// 回跳到循环起点（无限循环，不存在正常出口）
			em.patch_jump(em.emit(Op::JUMP), loop_start);
			// 循环结束位置：所有 break 跳到这里；栈上留 1 个值作为表达式结果
			std::size_t loop_end = em.here();
			for (std::size_t b : em.loop_stack.back().breaks) {
				em.patch_jump(b, loop_end);
			}
			// 回填本层所有 continue 占位到下一轮入口（loop_start）
			for (std::size_t c : em.loop_stack.back().continues) {
				em.patch_jump(c, em.loop_stack.back().continue_target);
			}
			em.loop_stack.pop_back();
			break;
		}
		case NodeType::INDEX_EXPRESSION: {
			IndexExpression* ie = static_cast<IndexExpression*>(e);
			compile_expr(em, ie->target, scope);
			compile_expr(em, ie->index, scope);
			em.emit(Op::GET_ITEM);
			break;
		}
		case NodeType::TRY_EXPRESSION: {
			TryExpression* te = static_cast<TryExpression*>(e);
			// 透明前缀 `try expr`：零语义，直接求值 operand（不产生指令）。
			if (te->kind == TryExprKind::PREFIX) {
				compile_expr(em, te->operand, scope);
				break;
			}
			std::size_t push_idx = em.emit(Op::PUSH_HANDLER);
			++em.handler_depth;
			compile_expr(em, te->operand, scope);
			em.emit(Op::POP_HANDLER);
			--em.handler_depth;
			std::size_t end_jump = em.emit(Op::JUMP);

			// 处理器入口：栈顶为异常实例（两种糖都不需要它本身）
			em.patch_jump(push_idx, em.here());
			if (te->kind == TryExprKind::NONE) {
				em.emit(Op::POP_TOP);    // 丢弃异常实例
				em.emit(Op::LOAD_NONE);  // `try?` 的求值结果为 None
			} else {
				// `try!`：FATAL 弹出异常实例、打印回溯与消息后终止进程。
				em.emit(Op::FATAL);
			}
			std::size_t end = em.here();
			em.patch_jump(end_jump, end);
			break;
		}
		case NodeType::MATCH_EXPRESSION: {
			// 表达式位置：要求所有分支都是表达式分支，否则报错。
			MatchExpression* me = static_cast<MatchExpression*>(e);
			compile_match(em, me, scope, /*as_expression=*/true);
			break;
		}
		default:
			throw Pycp::Exception("Codegen: unsupported expression type.");
	}
}

// =============================================================
// match 表达式编译
// -------------------------------------------------------------
//   as_expression == true ：所有分支必须是表达式分支（含语句块则编译期报错），
//                            match 末尾栈上留下唯一一个分支值（作为表达式结果）。
//   as_expression == false：语句模式；表达式分支求值后 POP 丢弃、语句块分支
//                            原样执行；无匹配时同样抛 MatchError。
// scrutinee 只求值一次（存入唯一临时变量），常量比较/守卫/绑定都读该临时变量。
// =============================================================
static bool match_has_block_branch(MatchExpression* m) {
	if (m == nullptr || m->branches == nullptr) return false;
	for (MatchBranch* b : *(m->branches)) {
		if (b != nullptr && b->rhs_is_block) return true;
	}
	return false;
}

static void compile_match(Emitter& em, MatchExpression* m, Scope& scope,
                          bool as_expression) {
	if (m == nullptr) throw Pycp::Exception("Codegen: null match expression.");
	if (as_expression && match_has_block_branch(m)) {
		throw Pycp::Exception(
			em.make_error(m->lineno,
				"match with statement branches cannot be used as an expression."));
	}

	// scrutinee 只求值一次
	std::string tmp = em.new_temp("match");
	// 临时量必须是本帧局部，否则会落到模块 globals，递归重入时互相覆盖。
	scope.add(tmp);
	compile_expr(em, m->scrutinee, scope);
	em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(tmp)));

	// 分支 RHS 统一发射（表达式模式留值，语句模式求值后丢弃）
	auto emit_rhs = [&](MatchBranch* b) {
		if (b->rhs_is_block) {
			compile_program(em, b->rhs_block, scope, false);
		} else {
			compile_expr(em, b->rhs_expr, scope);
			if (!as_expression) em.emit(Op::POP_TOP);
		}
	};

	std::vector<std::size_t> to_end;
	if (m->branches != nullptr) {
		for (MatchBranch* b : *(m->branches)) {
			if (b == nullptr) continue;
			if (b->kind == MatchPatternKind::Constants) {
				// 常量（或常量 or 列表）：逐项 == 比较，命中任一即执行 RHS
				if (b->constants == nullptr || b->constants->empty()) {
					throw Pycp::Exception(
						em.make_error(b->line, "match branch has no constant pattern."));
				}
				for (Expression* c : *(b->constants)) {
					em.emit(Op::LOAD_VAR, static_cast<int32_t>(em.intern_name(tmp)));
					compile_expr(em, c, scope);
					em.emit(Op::COMPARE_OP, static_cast<int32_t>(CompareOp::EQ));
					std::size_t miss = em.emit(Op::JUMP_IF_FALSE);
					emit_rhs(b);
					to_end.push_back(em.emit(Op::JUMP));
					em.patch_jump(miss, em.here());
				}
			} else if (b->kind == MatchPatternKind::BindGuard) {
				// 绑定 scrutinee 到该分支私有槽，再求值守卫；守卫为假则落到下一分支。
				// 私有槽 + 别名栈保证分支绑定遮蔽外层同名变量且不污染后续分支。
				if (b->bind_name == nullptr) {
					throw Pycp::Exception(
						em.make_error(b->line, "match guard branch has no binding name."));
				}
				const std::string slot = em.new_temp("bind");
				scope.add(slot);
				em.emit(Op::LOAD_VAR, static_cast<int32_t>(em.intern_name(tmp)));
				em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(slot)));
				{
					ScopeAliasGuard alias(scope, *b->bind_name, slot);
					compile_expr(em, b->guard, scope);
					std::size_t miss = em.emit(Op::JUMP_IF_FALSE);
					emit_rhs(b);
					to_end.push_back(em.emit(Op::JUMP));
					em.patch_jump(miss, em.here());
				}
			} else {
				// Bind：裸标识符绑定，恒真（默认分支）；同样使用分支私有槽。
				if (b->bind_name == nullptr) {
					throw Pycp::Exception(
						em.make_error(b->line, "match binding branch has no name."));
				}
				const std::string slot = em.new_temp("bind");
				scope.add(slot);
				em.emit(Op::LOAD_VAR, static_cast<int32_t>(em.intern_name(tmp)));
				em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(slot)));
				{
					ScopeAliasGuard alias(scope, *b->bind_name, slot);
					emit_rhs(b);
					to_end.push_back(em.emit(Op::JUMP));
				}
			}
		}
	}

	// 无默认分支：任何分支都未命中时抛 MatchError（行号定位到 match 本身）
	if (!m->has_default) {
		em.set_lineno(m->lineno);
		em.emit(Op::MATCH_ERROR);
	}

	const std::size_t end = em.here();
	for (std::size_t j : to_end) em.patch_jump(j, end);
}

// =============================================================
// 语句编译
// =============================================================

static void compile_stmt(Emitter& em, Statement* s, Scope& scope, bool top_level) {
	if (s->lineno >= 0) em.set_lineno(s->lineno);
	switch (s->get_type()) {
		case NodeType::LET_STATEMENT: {
			// `let x [: T] [= v]`：声明变量。
			// 省略初值时绑定 None；type_hint 仅作元数据，
			// 不参与运行期校验（与函数形参 / 返回值的标注语义一致）。
			LetStatement* ls = static_cast<LetStatement*>(s);
			if (ls->value != nullptr) {
				compile_expr(em, ls->value, scope);
			} else {
				em.emit(Op::LOAD_DEFAULT_OBJECT);
			}
			const std::string target = scope.resolve(*ls->name);
			em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(target)));
			// 函数体内的声明属于本帧局部；顶层 has_locals == false → 模块全局。
			if (scope.has_locals) scope.add(target);
			break;
		}
		case NodeType::ASSIGNMENT_STATEMENT: {
			AssignmentStatement* as = static_cast<AssignmentStatement*>(s);
			const std::size_t as_deco_n = (as->decorators != nullptr)
			                                  ? as->decorators->size() : 0;
			if (as_deco_n > 0 &&
			    as->target->get_type() != NodeType::IDENTIFIER_EXPRESSION) {
				throw Pycp::Exception(
					"Codegen: decorator only allowed on variable declaration assignment.");
			}
			if (as->target->get_type() == NodeType::IDENTIFIER_EXPRESSION) {
				IdentifierExpression* id = static_cast<IdentifierExpression*>(as->target);
				// 变量装饰 @d0 @d1 ... x = expr：按源码顺序自顶向下求值装饰器
				// （作 callee）压栈，再求值 RHS，随后连续 CALL 1（第一次调用
				// 最靠近值的装饰器），STORE 绑定，最后 MARK_BINDING 依据结果的
				// is_private/is_readonly 登记模块绑定级属性（访问控制权威）。
				for (std::size_t i = 0; i < as_deco_n; ++i) {
					compile_expr(em, (*as->decorators)[i], scope);
				}
				compile_expr(em, as->value, scope);
				for (std::size_t i = 0; i < as_deco_n; ++i) {
					em.emit(Op::CALL, 1);
				}
				// 声明语义（语法糖 `func f(){}`、装饰器声明 `@deco x = v`）：
				// 无条件绑定；普通裸赋值要求名字已声明（STORE_VAR_ASSIGN）。
				const bool decl_semantics = as->declaration || as_deco_n > 0;
				const std::string target = scope.resolve(*id->name);
				em.emit(decl_semantics ? Op::STORE_VAR : Op::STORE_VAR_ASSIGN,
				        static_cast<int32_t>(em.intern_name(target)));
				// 函数体内任何位置的赋值目标都属于本帧局部（Python 语义）。
				// 顶层 has_locals == false，赋值仍是模块全局，语义不变。
				if (scope.has_locals) scope.add(target);
				// 顶层函数定义 @deco func f(){}：装饰器内嵌于 FunctionExpression，
				// 值已由 FUNCTION_EXPRESSION 分支应用装饰器，此处同样登记绑定属性。
				bool decorated = (as_deco_n > 0);
				if (as->value != nullptr &&
				    as->value->get_type() == NodeType::FUNCTION_EXPRESSION) {
					FunctionExpression* fe = static_cast<FunctionExpression*>(as->value);
					if (has_decorators(fe->decorators)) decorated = true;
				}
				if (decorated) {
					em.emit(Op::MARK_BINDING, static_cast<int32_t>(em.intern_name(target)));
				}
			} else if (as->target->get_type() == NodeType::ATTRIBUTE_EXPRESSION) {
				// 成员赋值：obj.attr = value
				AttributeExpression* ae = static_cast<AttributeExpression*>(as->target);
				compile_expr(em, ae->target, scope);
				compile_expr(em, as->value, scope);
				em.emit(Op::STORE_ATTR, static_cast<int32_t>(em.intern_name(*ae->attr)));
			} else if (as->target->get_type() == NodeType::INDEX_EXPRESSION) {
				// 下标赋值：obj[key] = value
				IndexExpression* ie = static_cast<IndexExpression*>(as->target);
				compile_expr(em, ie->target, scope);
				compile_expr(em, ie->index, scope);
				compile_expr(em, as->value, scope);
				em.emit(Op::SET_ITEM);
			} else {
				throw Pycp::Exception("Codegen: unsupported assignment target.");
			}
			break;
		}
		case NodeType::EXPRESSION_STATEMENT: {
			ExpressionStatement* es = static_cast<ExpressionStatement*>(s);
			// 含语句块分支的 match 只能作为语句出现：走语句模式（分支值被丢弃）。
			// 全表达式分支的 match 仍按普通表达式求值，由下面的 POP_TOP 丢弃。
			if (es->expression != nullptr &&
			    es->expression->get_type() == NodeType::MATCH_EXPRESSION) {
				MatchExpression* me = static_cast<MatchExpression*>(es->expression);
				if (match_has_block_branch(me)) {
					compile_match(em, me, scope, /*as_expression=*/false);
					break;
				}
			}
			compile_expr(em, es->expression, scope);
			// REPL 求值模式下，顶层表达式语句保留栈顶值作为模块返回值，
			// 供 REPL 回显结果（与 Python 一致）；函数体/分支内的表达式
			// 语句（top_level=false）或非 REPL 模块仍丢弃栈顶。
			if (em.module.repl_eval && top_level) {
				em.emit(Op::RETURN);
			} else {
				em.emit(Op::POP_TOP);
			}
			break;
		}
		case NodeType::IMPORT_STATEMENT: {
			ImportStatement* is = static_cast<ImportStatement*>(s);
			const std::string& full = *is->module_name;
			const std::size_t dot = full.find('.');
			const std::string root =
			    (dot == std::string::npos) ? full : full.substr(0, dot);
			// LOAD_MODULE <import_idx> 加载模块对象压栈
			em.emit(Op::LOAD_MODULE,
			        static_cast<int32_t>(em.intern_import(full)));
			if (dot != std::string::npos && is->alias == nullptr) {
				// 点号路径 + 无别名：按 Python 语义只绑定首段，且绑定值是
				// **根模块**（完整名解析出的是子模块，绑定它会让
				// `pycp.range` 这类根模块成员不可见）。故先丢弃子模块引用，
				// 再单独加载根模块——POP_TOP 与 LOAD_MODULE 的压栈引用严格配对。
				em.emit(Op::POP_TOP);
				em.emit(Op::LOAD_MODULE,
				        static_cast<int32_t>(em.intern_import(root)));
			}
			// 绑定名：alias 优先（有别名时指向完整模块，含子模块），否则首段
			const std::string& bind_name =
			    (is->alias != nullptr) ? *is->alias : root;
			em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(bind_name)));
			break;
		}
		case NodeType::FROM_IMPORT_STATEMENT: {
			FromImportStatement* fis = static_cast<FromImportStatement*>(s);
			// from module import a, b, ...：加载模块，逐个从模块命名空间
			// 取属性并绑定到当前命名空间（super/private/public 等均为普通
			// 运行时对象，走同一路径）。
			em.emit(Op::LOAD_MODULE,
			        static_cast<int32_t>(em.intern_import(*fis->module_name)));
			for (std::string* n : *(fis->names)) {
				em.emit(Op::DUP_TOP);
				em.emit(Op::LOAD_ATTR, static_cast<int32_t>(em.intern_name(*n)));
				em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(*n)));
			}
			em.emit(Op::POP_TOP); // 丢弃模块对象
			break;
		}
		case NodeType::CLASS_DEFINITION: {
			ClassDefinition* cd = static_cast<ClassDefinition*>(s);
			compile_class_def(em, cd, scope);
			break;
		}
		case NodeType::RETURN_STATEMENT: {
			ReturnStatement* rs = static_cast<ReturnStatement*>(s);
			compile_expr(em, rs->expression, scope);
			em.emit(Op::RETURN);
			break;
		}
		case NodeType::TRY_STATEMENT: {
			TryStatement* ts = static_cast<TryStatement*>(s);

			// 隐藏异常槽：处理器命中后异常实例落在栈顶，先存入该槽，供类型
			// 匹配、`as` 绑定与兜底重抛复用（函数体内登记为本帧局部）。
			const std::string exc = em.new_temp("exc");
			if (scope.has_locals) scope.add(exc);
			const std::size_t exc_idx = em.intern_name(exc);

			std::size_t push_idx = em.emit(Op::PUSH_HANDLER);
			++em.handler_depth;
			compile_program(em, ts->body, scope, false);
			em.emit(Op::POP_HANDLER);
			--em.handler_depth;
			// else：仅在 try 体正常结束时执行。此时处理器已弹出，故 else 内
			// 抛出的异常不会被本 try 的 catch 捕获（对齐 Python 语义）。
			if (ts->else_body != nullptr) {
				compile_program(em, ts->else_body, scope, false);
			}
			std::size_t end_jump = em.emit(Op::JUMP);

			// ---- 分派代码（异常实例已在栈顶）----
			em.patch_jump(push_idx, em.here());
			em.emit(Op::STORE_VAR, static_cast<int32_t>(exc_idx));

			std::vector<std::size_t> clause_end_jumps;  // 子句正常结束 → end
			std::vector<std::size_t> miss_jumps;        // 当前子句未命中 → 下一子句
			for (TryClause* c : *(ts->clauses)) {
				const bool catch_all =
					(c->type_names == nullptr || c->type_names->empty());
				if (!catch_all) {
					// 逐个类型试探：任一命中即进入本子句体；全部未命中则
					// 落到下面的 JUMP（跳往下一子句）。单类型与联合匹配
					// 共用同一布局，避免两套回填逻辑。
					std::vector<std::size_t> matched_jumps;
					for (std::size_t i = 0; i < c->type_names->size(); ++i) {
						em.emit(Op::LOAD_VAR, static_cast<int32_t>(exc_idx));
						em.emit(Op::MATCH_EXCEPT,
						        static_cast<int32_t>(em.intern_name(
						            *((*c->type_names)[i]))));
						matched_jumps.push_back(em.emit(Op::JUMP_IF_TRUE));
					}
					miss_jumps.push_back(em.emit(Op::JUMP));
					std::size_t hit = em.here();
					for (std::size_t j : matched_jumps) em.patch_jump(j, hit);
				}
				// 命中：可选的 `as e` 绑定（声明语义，函数内为本帧局部）
				if (c->as_name != nullptr) {
					em.emit(Op::LOAD_VAR, static_cast<int32_t>(exc_idx));
					em.emit(Op::STORE_VAR,
					        static_cast<int32_t>(em.intern_name(*c->as_name)));
					if (scope.has_locals) scope.add(*c->as_name);
				}
				// 子句体：裸 `throw` 重抛当前异常，故登记隐藏槽名
				em.exc_stack.push_back(exc);
				compile_program(em, c->body, scope, false);
				em.exc_stack.pop_back();
				clause_end_jumps.push_back(em.emit(Op::JUMP));

				std::size_t next_clause = em.here();
				for (std::size_t j : miss_jumps) em.patch_jump(j, next_clause);
				miss_jumps.clear();
			}
			// 所有子句都未命中：原样重抛
			em.emit(Op::LOAD_VAR, static_cast<int32_t>(exc_idx));
			em.emit(Op::THROW);

			std::size_t end = em.here();
			em.patch_jump(end_jump, end);
			for (std::size_t j : clause_end_jumps) em.patch_jump(j, end);
			break;
		}
		case NodeType::THROW_STATEMENT: {
			ThrowStatement* ts = static_cast<ThrowStatement*>(s);
			if (ts->value != nullptr) {
				compile_expr(em, ts->value, scope);
				em.emit(Op::THROW);
				break;
			}
			// 裸重抛：只在 catch 块内有意义（无活动异常属静态错误）
			if (em.exc_stack.empty()) {
				throw em.make_error(
					ts->lineno,
					"bare 'throw' is only allowed inside a 'catch' block.");
			}
			em.emit(Op::LOAD_VAR,
			        static_cast<int32_t>(em.intern_name(em.exc_stack.back())));
			em.emit(Op::THROW);
			break;
		}
		case NodeType::IF_STATEMENT: {
			IfStatement* is = static_cast<IfStatement*>(s);

			// 收集所有需要回填到 end 的"分支结束跳转"
			std::vector<std::size_t> end_jumps;
			// 收集所有条件为假时需要回填的 JUMP_IF_FALSE 占位
			std::vector<std::size_t> false_patches;

			// if 分支
			compile_expr(em, is->if_branch->condition, scope);
			false_patches.push_back(em.emit(Op::JUMP_IF_FALSE));
			compile_program(em, is->if_branch->body, scope, false);
			end_jumps.push_back(em.emit(Op::JUMP));

			// elif 分支
			for (IfBranch* br : *(is->elif_branches)) {
				std::size_t branch_start = em.here();
				// 回填上一个 false 占位到本分支起始
				em.patch_jump(false_patches.back(), branch_start);
				false_patches.pop_back();

				compile_expr(em, br->condition, scope);
				false_patches.push_back(em.emit(Op::JUMP_IF_FALSE));
				compile_program(em, br->body, scope, false);
				end_jumps.push_back(em.emit(Op::JUMP));
			}

			// else 分支
			if (is->else_body != nullptr) {
				std::size_t else_start = em.here();
				em.patch_jump(false_patches.back(), else_start);
				false_patches.pop_back();
				compile_program(em, is->else_body, scope, false);
			}

			// 回填最后一个未回填的 false 占位（无 else 时跳到 end）
			std::size_t end = em.here();
			while (!false_patches.empty()) {
				em.patch_jump(false_patches.back(), end);
				false_patches.pop_back();
			}
			// 回填所有分支末尾跳转到 end
			for (std::size_t j : end_jumps) {
				em.patch_jump(j, end);
			}
			break;
		}
		case NodeType::LOOP_STATEMENT: {
			LoopStatement* ls = static_cast<LoopStatement*>(s);
			// 循环起始标签（body 前）
			std::size_t loop_start = em.here();
			// 新建一层循环栈（条件循环不允许带值 break）
			em.loop_stack.push_back(LoopCtx{{}, {}, static_cast<std::size_t>(-1), /*value_loop=*/false,
			                                 em.handler_depth});
			em.loop_stack.back().continue_target = loop_start;

			// `loop if <cond> { }`（while 语义）：每轮 body 前先判断 cond，为假则退出。
			compile_expr(em, ls->cond_expr, scope);
			std::size_t end_jump = em.emit(Op::JUMP_IF_FALSE);
			compile_program(em, ls->body, scope, false);
			em.patch_jump(em.emit(Op::JUMP), loop_start);

			// 循环结束位置
			std::size_t loop_end = em.here();

			// 回填条件假跳转（循环退出）
			em.patch_jump(end_jump, loop_end);

			// 回填本层所有 break 占位到 loop_end（天然仅退出一层）
			for (std::size_t b : em.loop_stack.back().breaks) {
				em.patch_jump(b, loop_end);
			}
			// 回填本层所有 continue 占位到下一轮入口（loop_start，即条件判断处）
			for (std::size_t c : em.loop_stack.back().continues) {
				em.patch_jump(c, em.loop_stack.back().continue_target);
			}
			em.loop_stack.pop_back();
			break;
		}
		case NodeType::BREAK_STATEMENT: {
			BreakStatement* bs = static_cast<BreakStatement*>(s);
			if (em.loop_stack.empty()) {
				throw Pycp::Exception(
					em.make_error(bs->lineno,
						"break is only allowed inside a loop."));
			}
			LoopCtx& ctx = em.loop_stack.back();
			if (bs->value != nullptr) {
				// 带值 break（Rust 风格）：仅无限循环表达式 `loop { }` 允许。
				if (!ctx.value_loop) {
					throw Pycp::Exception(
						em.make_error(bs->lineno,
							"break with a value is only allowed inside a 'loop { }' loop."));
				}
				// 值先求值留在栈上，再跳到 loop_end 作为该 loop 表达式的值。
				compile_expr(em, bs->value, scope);
			} else if (ctx.value_loop) {
				// 无值 break 落到 `loop { }`：压 None，保证所有 break 路径在
				// loop_end 处栈一致（各留 1 个值）。
				em.emit(Op::LOAD_CONST, static_cast<int32_t>(em.intern_none()));
			}
			// break 跳出 try 块时，必须先弹出那些已登记的异常处理器，
			// 否则处理器栈会保留指向本循环体内部的分派地址（下次抛出异常
			// 将跳回已退出区域）。按「当前深度 - 循环入口深度」补齐。
			for (int d = em.handler_depth; d > ctx.handler_depth; --d) {
				em.emit(Op::POP_HANDLER);
			}
			// emit 占位，循环编译完成时回填到本层 loop_end
			std::size_t bidx = em.emit(Op::BREAK);
			ctx.breaks.push_back(bidx);
			break;
		}
		case NodeType::CONTINUE_STATEMENT: {
			// continue：跳到当前最内层循环的下一轮。
			// 无值（continue 不是表达式），故不与 `loop { }` 的带值 break 交互，
			// 也不改变栈；由各循环收尾时回填到本层 continue_target。
			ContinueStatement* cs = static_cast<ContinueStatement*>(s);
			if (em.loop_stack.empty()) {
				throw Pycp::Exception(
					em.make_error(cs->lineno,
						"continue is only allowed inside a loop."));
			}
			// 同 break：continue 跳回循环入口前必须弹出 try 块留下的处理器，
			// 使处理器栈与「每轮进入时」的深度一致。
			for (int d = em.handler_depth; d > em.loop_stack.back().handler_depth; --d) {
				em.emit(Op::POP_HANDLER);
			}
			std::size_t cidx = em.emit(Op::CONTINUE);
			em.loop_stack.back().continues.push_back(cidx);
			break;
		}
		case NodeType::FOREACH_STATEMENT: {
			// for var in iterable { body }
			ForeachStatement* fs = static_cast<ForeachStatement*>(s);
			std::string it_tmp = em.new_temp("iter"); // 迭代器临时变量（唯一名）
			// 迭代器必须是本帧局部：否则递归时子调用会覆盖父循环的迭代器，
			// 父循环随后取到已部分消费的迭代器 → 提前结束/条目丢失。
			scope.add(it_tmp);
			scope.add(*fs->var_name);

			// setup: it = iterable.__iterator__()（返回全新迭代器；不可迭代抛 TypeError）
			compile_expr(em, fs->iterable, scope);
			em.emit(Op::GET_ITER);
			em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(it_tmp)));

			// 新建一层循环栈（for 循环不允许带值 break）
			em.loop_stack.push_back(LoopCtx{{}, {}, static_cast<std::size_t>(-1), /*value_loop=*/false,
			                                 em.handler_depth});

			std::size_t loop_start = em.here();
			// continue 的回填目标：FOR_ITER 指令位置（重新 LOAD_VAR it + FOR_ITER，
			// 天然实现「取下一元素」）。注意 loop_start 在 push_back 之后才算得。
			em.loop_stack.back().continue_target = loop_start;
			// 每轮: elem = it.__next__()；StopIteration 时 FOR_ITER 按操作数跳转退出
			em.emit(Op::LOAD_VAR, static_cast<int32_t>(em.intern_name(it_tmp)));
			std::size_t end_jump = em.emit(Op::FOR_ITER);
			// var = elem
			em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(*fs->var_name)));
			compile_program(em, fs->body, scope, false);
			// 回跳 loop_start
			em.patch_jump(em.emit(Op::JUMP), loop_start);

			// 循环结束位置
			std::size_t loop_end = em.here();
			em.patch_jump(end_jump, loop_end);
			// 回填本层所有 break 占位到 loop_end（仅退出一层）
			for (std::size_t b : em.loop_stack.back().breaks) {
				em.patch_jump(b, loop_end);
			}
			// 回填本层所有 continue 占位到下一轮入口（FOR_ITER 处）
			for (std::size_t c : em.loop_stack.back().continues) {
				em.patch_jump(c, em.loop_stack.back().continue_target);
			}
			em.loop_stack.pop_back();
			break;
			}
		case NodeType::DELETE_STATEMENT: {
			// delete 语句三种形态：
			//   delete obj        -> obj.__delete__()
			//   delete obj.attr   -> obj.__delete_attribute__("attr")
			//   delete obj[key]   -> obj.__delete_item__(key)
			DeleteStatement* ds = static_cast<DeleteStatement*>(s);
			Expression* t = ds->target;
			if (t->get_type() == NodeType::ATTRIBUTE_EXPRESSION) {
				AttributeExpression* ae = static_cast<AttributeExpression*>(t);
				compile_expr(em, ae->target, scope);
				em.emit(Op::LOAD_ATTR,
				        static_cast<int32_t>(em.intern_name("__delete_attribute__")));
				// 属性名作为字符串实参压栈。
				em.emit(Op::LOAD_CONST,
				        static_cast<int32_t>(em.intern_string(*ae->attr)));
				em.emit(Op::CALL, 1);
			} else if (t->get_type() == NodeType::INDEX_EXPRESSION) {
				IndexExpression* ie = static_cast<IndexExpression*>(t);
				compile_expr(em, ie->target, scope);
				em.emit(Op::LOAD_ATTR,
				        static_cast<int32_t>(em.intern_name("__delete_item__")));
				compile_expr(em, ie->index, scope);
				em.emit(Op::CALL, 1);
			} else {
				// 标识符/其他表达式：delete obj -> obj.__delete__()
				compile_expr(em, t, scope);
				em.emit(Op::LOAD_ATTR,
				        static_cast<int32_t>(em.intern_name("__delete__")));
				em.emit(Op::CALL, 0);
			}
			em.emit(Op::POP_TOP); // 丢弃返回值（None）
			break;
		}
		default:
			throw Pycp::Exception("Codegen: unsupported statement type.");
	}
}

// =============================================================
// 类定义编译
// =============================================================

// 命名类定义：class name [inherits parent]{...}，绑定到类名。
// @d0 @d1 ... class name{...}：装饰器按源码顺序先于类对象压栈（作 callee），
// MAKE_CLASS 后连续 N 次 CALL 1 用装饰器返回值替换类对象（最靠近类的装饰器
// 最先应用，如 @readonly 置只读标志）。
static void compile_class_def(Emitter& em, ClassDefinition* cd, Scope& scope) {
	const std::size_t deco_n = (cd->decorators != nullptr)
	                               ? cd->decorators->size() : 0;
	for (std::size_t i = 0; i < deco_n; ++i) {
		compile_expr(em, (*cd->decorators)[i], scope);
	}
	compile_class_body(em, *cd->name, cd->parent_name,
	                   cd->member_variables, cd->methods, scope);
	for (std::size_t i = 0; i < deco_n; ++i) {
		em.emit(Op::CALL, 1);
	}
	em.emit(Op::STORE_VAR, static_cast<int32_t>(em.intern_name(*cd->name)));
	// 类装饰 @deco class B{}：依据装饰器结果登记绑定级属性（@private/@readonly）。
	if (deco_n > 0) {
		em.emit(Op::MARK_BINDING, static_cast<int32_t>(em.intern_name(*cd->name)));
	}
}

// 匿名类表达式：class [inherits parent]{...}，内部名用 config 常量。
static void compile_class_expr(Emitter& em, ClassExpression* ce, Scope& scope) {
	compile_class_body(em, Pycp::ANONYMOUS_CLASS, ce->parent_name,
	                   ce->member_variables, ce->methods, scope);
	// 匿名类作为表达式值：结果留在栈上（不 STORE_VAR）。
}

// 通用类编译：构造 ClassDef 并发射 MAKE_CLASS。
static void compile_class_body(Emitter& em, const std::string& name,
                               const std::string* parent_name,
                               std::vector<Statement*>* member_variables,
                               std::vector<Statement*>* methods,
                               Scope& scope) {
	ClassDef cdef;
	cdef.name = name;
	cdef.parent_name = (parent_name != nullptr) ? *parent_name : "";

	// 装饰器栈槽计数器：带装饰器的成员依次编号 0,1,2...，其装饰器对象
	// 在 MAKE_CLASS 之前按「先成员变量、后方法」顺序求值压栈。
	uint32_t deco_idx = 0;

	// 方法参数默认值（pass 0）：在类定义处为每个带默认值的方法把默认值
	// 对象求值压栈（连续段，位于装饰器对象【之下】，即先压栈）。栈布局
	// 自栈底向上：[[全部方法的默认值段：方法顺序×形参顺序]][成员变量/
	// 方法装饰器段]。MAKE_CLASS 处理器遍历 cdef.methods 时按对应 code
	// object 的 default_count 从默认值段依次取用（顺序与 cdef.methods 中
	// 方法声明顺序一致；合成方法 __init_defaults__ default_count 为 0）。
	for (Statement* ms : *methods) {
		MethodDefinition* md = static_cast<MethodDefinition*>(ms);
		FunctionExpression* fe = md->function;
		for (const Param& prm : fe->params) {
			if (prm.default_value != nullptr) {
				em.set_lineno(prm.default_value->lineno >= 0
				                  ? prm.default_value->lineno : fe->lineno);
				compile_expr(em, prm.default_value, scope);
			}
		}
	}

	// 成员变量名 + 装饰器（声明顺序）。每个成员的装饰器按源码顺序求值压栈，
	// 记录其【连续】栈槽序号分组；无装饰器记为空组。
	for (Statement* mv : *member_variables) {
		MemberVariable* m = static_cast<MemberVariable*>(mv);
		cdef.member_names.push_back(*m->name);
		std::vector<uint32_t> slots;
		if (m->decorators != nullptr) {
			slots.reserve(m->decorators->size());
			for (Expression* d : *m->decorators) {
				compile_expr(em, d, scope);
				slots.push_back(deco_idx++);
			}
		}
		cdef.member_decorators.push_back(std::move(slots));
	}

	// 方法：编译每个方法为独立代码对象，记录 (方法名, code_idx) + 装饰器。
	for (Statement* ms : *methods) {
		MethodDefinition* md = static_cast<MethodDefinition*>(ms);
		FunctionExpression* fe = md->function;

		std::size_t co_idx = em.push_code_object(fe->name);

		// 构造方法局部作用域：参数（含 self）+ 方法体内赋值目标。
		Scope fn_scope;
		fn_scope.has_locals = true;
		write_param_info(fn_scope, em.current(), fe->params);
		std::unordered_set<std::string> targets;
		collect_assignment_targets(fe->body, targets);
		for (const auto& t : targets) fn_scope.add(t);

		// 方法体是独立代码对象：不得继承外层循环的 break/continue 上下文。
		LoopStackGuard loop_guard(em.loop_stack);
		compile_program(em, fe->body, fn_scope, false);
		// 局部名清单必须在编译【之后】回填（原因同 FUNCTION_EXPRESSION）：
		// 编译期间追加的 for 变量、match 临时量、循环/分支体内赋值目标都要计入，
		// 否则它们运行期落到模块 globals，递归重入时互相覆盖。
		em.current()->names = fn_scope.names;
		em.current()->nlocals = static_cast<uint16_t>(fn_scope.names.size());
		if (em.current()->code.empty() ||
		    (em.current()->code.back().op != Op::RETURN &&
		     em.current()->code.back().op != Op::RETURN_NONE)) {
			em.emit(Op::RETURN_NONE);
		}

		em.pop_code_object();

		cdef.methods.emplace_back(fe->name, static_cast<uint32_t>(co_idx));
		// 回到外层 code object 后按源码顺序求值各装饰器表达式压栈，
		// 记录该方法的【连续】栈槽序号分组；无装饰器记为空组。
		std::vector<uint32_t> method_slots;
		if (md->decorators != nullptr) {
			method_slots.reserve(md->decorators->size());
			for (Expression* d : *md->decorators) {
				compile_expr(em, d, scope);
				method_slots.push_back(deco_idx++);
			}
		}
		cdef.method_decorators.push_back(std::move(method_slots));
	}

	// 成员变量初始值：若存在带初始值的成员（var = expr），生成隐式方法
	// __init_defaults__，方法体为 self.<name> = <expr> 序列，实例化时在
	// __initialize__ 之前执行，完成字段默认值赋值。
	{
		// 收集带初始值的成员。
		std::vector<std::pair<std::string, Expression*>> inits;
		for (Statement* mv : *member_variables) {
			MemberVariable* m = static_cast<MemberVariable*>(mv);
			if (m->value != nullptr) inits.emplace_back(*m->name, m->value);
		}

		if (!inits.empty()) {
			std::size_t co_idx = em.push_code_object("__init_defaults__");

			// 方法作用域：仅 self 参数。
			Scope fn_scope;
			fn_scope.has_locals = true;
			fn_scope.add("self");

			em.current()->nparams = 1;
			em.current()->default_count = 0;
			em.current()->param_kinds = {static_cast<uint8_t>(ParamKindCode::Required)};

			// 依次发射 self.<name> = <expr>。
			// 同为独立代码对象：不得继承外层循环上下文（默认值是表达式，
			// 本不会含 break/continue，此处保持一致以免后续引入语句时踩坑）。
			LoopStackGuard loop_guard(em.loop_stack);
			for (const auto& [iname, value] : inits) {
				em.emit(Op::LOAD_VAR, static_cast<int32_t>(em.intern_name("self")));
				compile_expr(em, value, fn_scope);
				em.emit(Op::STORE_ATTR, static_cast<int32_t>(em.intern_name(iname)));
			}
			em.emit(Op::RETURN_NONE);

			// 局部名清单在编译后回填：默认值表达式可能含 match（引入临时量），
			// 那些名字同样必须是本帧局部。
			em.current()->names = fn_scope.names;
			em.current()->nlocals = static_cast<uint16_t>(fn_scope.names.size());

			em.pop_code_object();

			cdef.methods.emplace_back("__init_defaults__", static_cast<uint32_t>(co_idx));
			// __init_defaults__ 无装饰器（public）。
			cdef.method_decorators.push_back(std::vector<uint32_t>());
			}
	}

	// 装饰器对象总数（MAKE_CLASS 据此从栈上取装饰器并弹出）。
	cdef.decorator_count = deco_idx;

	// 登记类定义，发射 MAKE_CLASS。
	std::size_t cidx = em.intern_class(cdef);
	em.emit(Op::MAKE_CLASS, static_cast<int32_t>(cidx));
}

static void compile_program(Emitter& em, Program* p, Scope& scope, bool top_level) {
	for (Statement* s : *(p->statements)) {
		compile_stmt(em, s, scope, top_level);
	}
}

} // anonymous namespace

// =============================================================
// 顶层入口
// =============================================================

BC::Module Compile(Program* program, bool repl_eval) {
	Emitter em;
	em.module.repl_eval = repl_eval; // 须在编译语句前设定，影响顶层表达式语句的 RETURN

	// 顶层代码对象 MODULE_TOP_NAME：无局部变量（全部走 globals）
	// 将顶层代码对象名 intern 进符号表，保证序列化时能正确解析其名称。
	em.intern_name(Pycp::MODULE_TOP_NAME);
	em.push_code_object(Pycp::MODULE_TOP_NAME);
	Scope top_scope;
	top_scope.has_locals = false;

	compile_program(em, program, top_scope);
	em.emit(Op::HALT);

	em.current()->nparams = 0;
	em.current()->nlocals = 0;
	em.current()->names.clear();

	// 派生数据：计算每个代码对象的自由变量名，供闭包捕获时在帧退出后保留
	// 被外层闭包引用的局部槽位（否则闭包会持有已释放对象）。
	ComputeFreeNames(em.module);

	return std::move(em.module);
}

} // namespace Pycp::Codegen
